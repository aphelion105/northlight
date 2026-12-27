#define main TideglassWaterPixel
#include "water_ps.hlsl"
#undef main
#include "tideglass_reflection_cell.hlsli"
#ifdef REFLECTED_CLOUDS
#include "world_effects_transfer.hlsl"
#endif

[[vk::binding(15, 0)]] sampler2D sMirrorReceiver;

// How far (yards) a sample may lie off the pixel's own surface, plus a share of its distance for curved water.
static const float kSameSurface = .05;
static const float kSurfaceCurve = .01;

float4 resolved(float4 ray)
{
#ifdef REFLECTED_CLOUDS
    // Linear fog into the game's display colours, premultiplied like the scenery it covers.
    return ray.a > 0 ? float4(hdrEncode(ray.rgb / ray.a) * ray.a, ray.a) : 0;
#elif defined(REFLECTION_HIT)
    if (ray.z <= 0) return 0;
    return float4(ray.y < -2.5 ? 6 : ray.y < -1.5 ? 4 : ray.y < 0 ? 5 : 3, ray.z, 0, 0);
#else
    if (ray.z <= 0) return 0;
    if (ray.y >= 0) return float4(tex2Dlod(sSceneBefore, float4(ray.xy, 0, 0)).rgb, 1) * ray.w;
    const uint packed = uint(ray.x);
    return float4(float3(packed & 255, (packed >> 8) & 255, packed >> 16) / 255.0, 1) * ray.w;
#endif
}

// The rays fill the first cReflectionGrid.xy texels of a full-size target.
float4 rayAt(float2 texel)
{
    return tex2Dlod(sReflection, float4((texel + .5) * cTexelGrid.xy, 0, 0));
}

float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 pixel = raster.xy - .5;
    if (!any(cResolvePixel.xy > 0)) return resolved(rayAt(pixel));
    if (!VisibleWater(pixel)) return 0;

    const float depth = SampleRawDepth(sDepth, pixel);
    const float3 world = WorldPosition(ViewPosition(pixel, ViewZ(depth)));
    const float3 normal = LiquidGeometryNormal(pixel, depth);
    const float2 at = TexturePixelFromScreen(pixel, cReflectionGrid.xy);
    const float2 corner = floor(at), f = at - corner;
    float4 sum = 0, strongest = 0;
    float weight = 0, most = 0;
    [loop] for (int k = 0; k < 4; ++k)
    {
        const float2 offset = float2(k & 1, k >> 1);
        const float2 share = lerp(1 - f, f, offset);
        const float tap = share.x * share.y;
        const float2 texel = clamp(corner + offset, 0, cReflectionGrid.xy - 1);
        const float2 source = ReflectionSourcePixel(texel);
        const float sourceDepth = SampleRawDepth(sDepth, source);
        const float3 apart = WorldPosition(ViewPosition(source, ViewZ(sourceDepth))) - world;
        if (tap <= 0 || !VisibleWater(source) || abs(dot(apart, normal)) > kSameSurface + kSurfaceCurve * length(apart)) continue;
        // Even adjacent water surfaces close enough to blend may straddle the verified plane.
        const float4 ray = rayAt(texel);
        if (ray.y < -2.5 && tex2Dlod(sMirrorReceiver, float4(raster.xy * cTexelGrid.xy, 0, 0)).r < .5) continue;
        const float4 value = resolved(ray);
        sum += value * tap;
        weight += tap;
        if (tap > most) { most = tap; strongest = value; }
    }
#ifdef REFLECTION_HIT
    return strongest;   // a blend of two hits would name neither
#else
    return sum / max(weight, 1e-5);
#endif
}
