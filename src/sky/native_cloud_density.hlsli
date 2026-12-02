// Native sky density shared by both Vulkan renderers. Position and wind are in km.

static const float kShapeScale = 1.0 / 12.0;
static const float kDetailScale = 1.0 / 1.6;
static const float kCoverScale = 1.0 / 30.0;
// The wind's heading (SkyAtmosphere.cpp moves cWind.xy along 0.95, 0.31). The shear: how far (km) the top of the layer
// is carried downwind of its base, so the clouds lean. The rise: how fast (km of noise per km of wind) the shape's noise
// slides down through the layer, so its puffs climb as they drift, as heated air does: they round out from the flat base,
// swell and dissolve at the top in a few minutes (about 6 m/s at the default wind). The detail rises as fast again on top
// of it, so the edges churn and billow rather than ride along fixed. 360 / 684 is a whole number of shape (12 km) and
// detail (1.6 km) periods per wrap of the wind (684 km in x). The erosion: how deep the fine detail cuts into the edges.
// The weather evolves too: its broad regions and its patches drift through their own noise's third axis (2 and 8 whole
// periods per wrap), so over tens of minutes clear stretches fill in and fields of cloud break up, instead of the same
// map sliding by.
// shortcut: with skyCloudScatter off its default the wind's 684 km wrap is no longer a whole number of shape periods, so the clouds jump once every ~17 hours of play; make the wrap a multiple of the scaled period if that shows.
static const float2 kWindDir = float2(0.9507, 0.3102);
static const float kShear = 0.5;
static const float kRise = 360.0 / 684.0;
static const float kDetailRise = 360.0 / 684.0;
static const float kBroadEvolve = 2.0 / 684.0;
static const float kPatchEvolve = 8.0 / 684.0;
static const float kErosion = 0.3;

// Not in the original binary. The fringe: where the cover thins, the cut is still normalised by at least this share of the
// layer's fullest cover, so the last noise peaks there thin out with it instead of standing as small dense puffs between
// the clouds. The wisp cut: density under this share is dropped, so what thins out goes away rather than lingering as
// specks. shortcut: both hand-picked; raise them for fewer small clouds, lower them if the big ones lose their edges.
static const float kFringeSpan = 0.7;
static const float kWispCut = 0.12;

float Remap(float v, float a, float b, float c, float d)
{
    return c + (v - a) / (b - a) * (d - c);
}

// The weather over a point: x how much of the layer is cloud there, 0..1; y how high its clouds may climb, 0..1 of the
// layer. Regions of tens of km: some stretches of sky stay clear, others gather the clouds into fields and banks, with
// patches in between, so the sky is never evenly spread; the zone's cover sets how much there is overall. Where the
// cover is heavier (moister air, stronger lift) the cells climb higher, varied region to region. Drifts with the wind.
float2 Weather(float2 xy)
{
    float2 w = (xy + cWind.xy) * kCoverScale;
    float broad = tex3Dlod(tCloudShape, float4(float3(w, 0.37 + cWind.x * kBroadEvolve), 2)).g;
    float patch = tex3Dlod(tCloudShape, float4(float3(w * 2.7, 0.71 + cWind.x * kPatchEvolve), 1)).b;
    float region = smoothstep(0.3, 0.75, broad * 0.75 + patch * 0.25);
    // Toward overcast the clear stretches close up too, so a rainy sky is one deck rather than banks with gaps.
    region = lerp(region, 1, smoothstep(0.6, 1.0, cClouds.x));
    float cover = saturate(cClouds.x * region * 1.4);
    float top = saturate(0.5 + 0.7 * cover + (patch - 0.5) * 0.3);
    return float2(cover, top);
}

// Cloud density at p (world x, y in km; z the altitude in km), h the height within the layer 0..1. The Nubis model
// (Schneider, "The real-time volumetric cloudscapes of Horizon Zero Dawn", SIGGRAPH 2015; GPU Pro 7; Nubis 2017):
//   1. the base shape: the Perlin-Worley dilated by the Worley fBm (a remap, not a product, which would hollow the cores);
//   2. a cumulus height gradient: a crisp, flat base (the condensation level), full low down, falling off toward the
//      column's top;
//   3. the cover: only the share of shape * gradient above 1 - cover is cloud, remapped so the inside stays dense and
//      the edges soft; the falling gradient turns that cut into domes, wide at the base and rounded on top;
//   4. the detail: finer Worley erodes the edges only (a remap again), wispy at the base and billowy above, its lookup
//      swirled near the base by the shape's own noise;
//   5. the water: a cumulus holds more water the higher above its base (adiabatic), so the bases are thinner and
//      greyer than the sunlit tops.
// Every noise channel is spread evenly over 0..1 (SkyAtmosphere.cpp), so the cut at 1 - cover tracks the cover.
float Density(float3 p, float h, float lodShape, float lodDetail, bool detail)
{
    if (h <= 0 || h >= 1) { return 0; }

    float2 weather = Weather(p.xy);
    float cover = weather.x;
    // Fade the cover out with distance from the player so the clouds gather overhead, not in a wall at the horizon.
    cover *= 1 - smoothstep(cCloudTint.w * 0.4, cCloudTint.w, length(p.xy - cCamera.xy));
    float top = weather.y;

    if (cover < 0.01 || h >= top) { return 0; }

    float3 q = float3(p.xy + cWind.xy + kWindDir * (h * kShear), p.z - cWind.x * kRise);
    float4 s = tex3Dlod(tCloudShape, float4(q * (kShapeScale * cCloudShape.x), lodShape));
    float fbm = s.g * 0.625 + s.b * 0.25 + s.a * 0.125;
    float shape = saturate(Remap(s.r, fbm - 1, 1, 0, 1));
    float gradient = smoothstep(0, 0.07, h) * (1 - smoothstep(top * 0.4, top, h));
    // The layer's fullest cover (Weather's at the heart of a region) sets how thin the fringe's peaks are cut.
    float span = max(cover, saturate(cClouds.x * 1.4) * kFringeSpan);
    float cloud = saturate((shape * gradient - (1 - cover)) / span);

    if (cloud <= 0) { return 0; }

    if (detail)
    {
        float2 swirl = (s.ba - 0.5) * 0.3 * (1 - h);
        float3 dq = float3(q.xy + cWind.xy * 0.6 + swirl, q.z - cWind.x * kDetailRise);
        float4 d = tex3Dlod(tCloudDetail, float4(dq * (kDetailScale * cCloudShape.x), lodDetail));
        float fine = d.r * 0.625 + d.g * 0.25 + d.b * 0.125;
        fine = lerp(fine, 1 - fine, saturate(h * 6));
        cloud = saturate(Remap(cloud, fine * kErosion, 1, 0, 1));
    }

    cloud = saturate(Remap(cloud, kWispCut, 1, 0, 1));

    return cloud * lerp(0.5, 1, saturate(h / top));
}
