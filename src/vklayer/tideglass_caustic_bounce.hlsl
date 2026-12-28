#define CAUSTIC_BOUNCE 1
#include "tideglass_caustics.hlsl"

[[vk::binding(2, 0)]] sampler2D sLiquidRanges;   // rg: the lowest and highest water in each cell around the camera
[[vk::binding(8, 0)]] sampler2D sEffectCoverage;
[[vk::binding(9, 0)]] sampler2D sLiquidCoverage;

static const float4 cCells = nlRegisters[71];        // first cell x and y, cells per side, world edge
static const float4 cBounce = nlRegisters[72];       // x: cells per yard, y: the source's own fade

static const float kBounceGain = 0.45;
static const float kBounceFade = 5.0;                // yards above the water for the light to fall to a third
static const float2 kBounceTop = float2(8.0, 14.0);
static const float2 kBounceReach = float2(10.0, 20.0);       // from the wall to the water that lights it
static const float2 kBounceDistance = float2(60.0, 110.0);   // from the camera
static const float kFootGain = 0.8;
static const float kFootFade = 2.0;                  // yards above the water for the light at the foot of a wall to fall to a third
static const float2 kFootTop = float2(2.0, 4.0);
static const float3 kFootWater = float3(0.7, 2.0, 4.0);      // yards out from the wall to the water that lights its foot
static const float kUnderGain = 2.5;
static const float kUnderSpread = 2.5;               // over 1: sun on part of the water around already gives the full light
static const float3 kUnderWater = float3(2.5, 6.0, 10.0);    // yards out to the water that lights an underside from the side
static const float3 kUnderShare = float3(0.4, 0.33, 0.27);
static const float2 kBounceScale = float2(0.5, 1.2);
static const float kBounceMean = 0.09;               // about what the pattern averages, for where pixels cannot show it
// Slopes of the waves the light comes off. They spread it, so walls beside the light's path get some and shadow edges soften.
static const float2 kBounceWaves[4] = {float2(0.2, 0.07), float2(-0.07, 0.2), float2(-0.2, -0.07), float2(0.07, -0.2)};

float2 CellOf(float2 world)
{
    return (cCells.w - world.yx) * cBounce.x - cCells.xy;
}

float2 WaterRange(float2 cell)
{
    cell = floor(cell);
    if (any(cell < 0.0) || any(cell >= cCells.z))
        return float2(1.0e9, -1.0e9);
    return tex2Dlod(sLiquidRanges, float4((cell + 0.5) / float2(cCells.z * 2.0, cCells.z), 0, 0)).rg;
}

// 1 over this water, falling to 0 across the last cell.
float WaterCover(float2 world, float height)
{
    float2 cell = CellOf(world) - 0.5;
    float2 first = floor(cell);
    float2 f = cell - first;
    float cover = 0.0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
        {
            float2 range = WaterRange(first + float2(x, y));
            float2 weight = 1.0 - abs(float2(x, y) - f);
            cover += range.x - 1.0 <= height && height <= range.y + 1.0 ? weight.x * weight.y : 0.0;
        }
    return cover;
}

float BounceLayer(float2 p, float t, float footprint)
{
    float blurred = smoothstep(0.25, 1.0, footprint);
    [branch] if (blurred >= 1.0)
        return kBounceMean;
    return lerp(CausticLayer(p, t), kBounceMean, blurred);
}

// footprint: how many yards a pixel covers.
float BouncePattern(float2 p, float footprint)
{
    float t = WaveTime() * kCausticPace;
    p += Octave(p, float2x2(1, 0, 0, 1), 0.27, float2(-0.12, 0.16), 0.5) * kCausticWarp;
    return BounceLayer(p * kBounceScale.x, t * kBounceScale.x, footprint * kBounceScale.x) * 0.7 +
           BounceLayer(p * kBounceScale.y + 5.7, t * kBounceScale.y * 0.8, footprint * kBounceScale.y) * 0.4;
}

// Multiplies the scene: sunlight off the waves on what stands beside or hangs over the water.
float4 main(float4 raster : SV_Position) : SV_Target0
{
    float2 pixel = raster.xy - 0.5;
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    if (BeyondFarClip(raw))
        discard;
    float3 view = ViewPosition(pixel, ViewZ(raw));
    float3 here = FromCamera(view);
    float distance = length(here);
    // Past the shadow maps nothing tells a sunlit canal from water indoors.
    float4 fade = nlRegisters[66];
    float2 mapped = fade.w > 0.0 ? fade.zw : fade.xy;
    float near = (1.0 - smoothstep(kBounceDistance.x, kBounceDistance.y, distance)) * (1.0 - smoothstep(mapped.x, mapped.y, distance));
    float3 light = normalize(cToLight.xyz);
    if (near <= 0.0 || light.z < 0.1)
        discard;

    float3 normal = OpaqueNormal(pixel, view);
    float4 rays[4];   // w: how squarely the ray meets the surface
    float most = 0.0;
    for (int k = 0; k < 4; ++k)
    {
        float3 ray = reflect(-light, normalize(float3(kBounceWaves[k], 1.0)));
        rays[k] = float4(ray, ray.z < 0.1 ? 0.0 : saturate(-dot(normal, ray)));
        most = max(most, rays[k].w);
    }
    // Ripples scatter light onto the foot of every wall, also one that faces away from the sun.
    float side = length(normal.xy);
    float upright = smoothstep(0.6, 0.9, side);
    float2 outward = normal.xy / max(side, 1.0e-4);
    // Under a bridge the sun only reaches the water beside it, which glitters up at the underside from there.
    float under = smoothstep(0.3, 0.7, -normal.z);
    if (max(max(most, upright), under) <= 0.0)
        discard;

    // The mirrored ray left the water somewhere towards the light. Steps of 4 yards do not skip a cell.
    float3 world = here + cViewToWorld3.xyz;
    float2 way = light.xy / max(length(light.xy), 1.0e-4);
    float water = -1.0e9;
    for (int i = 0; i <= 5; ++i)
    {
        float top = WaterRange(CellOf(world.xy + way * (i * 4.0))).y;
        if (top < world.z)
            water = max(water, top);
    }
    [branch] if (upright > 0.0)
        for (int m = 0; m < 3; ++m)
        {
            float top = WaterRange(CellOf(world.xy + outward * kFootWater[m])).y;
            if (top < world.z)
                water = max(water, top);
        }
    float height = world.z - water;
    if (height < 0.02 || height > kBounceTop.y)
        discard;

    float4 at = float4(raster.xy * cTexelGrid.xy, 0, 0);
    float4 effect = tex2Dlod(sEffectCoverage, at);
    float uncovered = 1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (uncovered <= 0.0 || tex2Dlod(sLiquidCoverage, at).r > 0.0)
        discard;

    // Without the step away from a wall, a high sun would smear the pattern into vertical stripes.
    // On a wall that faces away, the light's own shift would undo that step.
    float2 shift = light.xy / light.z;
    shift -= outward * min(dot(shift, outward), 0.0) * upright;
    float2 source = world.xy + (shift + normal.xy * 0.7) * height;
    float footprint = distance * 2.0 / (cViewportPx.w * abs(cViewToNdc.y)) / max(abs(dot(normal, here)) / distance, 0.02);
    float sun = cToLight.w * SunVisibility() * (1.0 - kCausticOvercastLoss * nlRegisters[31].w) * nlRegisters[57].x * cBounce.y * CloudLight();
    float strength = exp(-height / kBounceFade) * (1.0 - smoothstep(kBounceTop.x, kBounceTop.y, height));
    float foot = upright * exp(-height / kFootFade) * (1.0 - smoothstep(kFootTop.x, kFootTop.y, height)) * kFootGain;
    float brightness = BouncePattern(source, footprint) * sun * kBounceGain * near * uncovered;
    if (brightness * (strength * max(most, under * kUnderGain) + foot) < 0.002)
        discard;

    float reaches = 0.0;
    for (int n = 0; n < 4; ++n)
    {
        float3 back = -rays[n].xyz * (height / max(rays[n].z, 0.1));
        float reach = rays[n].w * (1.0 - smoothstep(kBounceReach.x, kBounceReach.y, length(back.xy)));
        [branch] if (reach > 0.0)
        {
            float cover = WaterCover(world.xy + back.xy, water);
            [branch] if (cover > 0.0)
                reaches += reach * cover * SourceVisibility(here + back);
        }
    }
    float lit = 0.0;
    [branch] if (foot > 0.0)
        for (int j = 0; j < 3; ++j)
        {
            float2 aside = outward * kFootWater[j];
            float cover = WaterCover(world.xy + aside, water);
            [branch] if (cover > 0.0)
                lit += cover * SourceVisibility(here + float3(aside, -height));
        }
    // Only right above water, or sunlight outside would light the ceilings of houses next to it.
    float around = 0.0;
    [branch] if (under > 0.0 && strength > 0.0)
    {
        float over = WaterCover(world.xy, water);
        [branch] if (over > 0.0)
            for (int ring = 0; ring < 3; ++ring)
                for (int a = 0; a < 8; ++a)
                {
                    float2 aside;
                    sincos((a + ring / 3.0) * 0.785398, aside.y, aside.x);
                    aside *= kUnderWater[ring];
                    float cover = WaterCover(world.xy + aside, water);
                    [branch] if (cover > 0.0)
                        around += cover * SourceVisibility(here + float3(aside, -height)) * kUnderShare[ring] * 0.125;
                }
        around = saturate(around * kUnderSpread) * over * under * kUnderGain;
    }
    return float4(((max(reaches * 0.25, around) * strength + lit / 3.0 * foot) * brightness).xxx, 0.0);
}
