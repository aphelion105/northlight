// Separate shoreline water-coverage and opaque-depth view for Contact AO.
// Wet side: uses opaque terrain depth (sOpaqueDepth) on exposed sand so AO continues smoothly across the static line.
// Dry side: marks advancing swash sheet water coverage so AO skips fully covered water and weights partial edges once.
#include "water_common.hlsli"

[[vk::binding(10, 0)]] sampler2D sShoreAoWater;
[[vk::binding(11, 0)]] sampler2D sShoreAoOpaqueActor;
[[vk::binding(12, 0)]] sampler2D sShoreAoOpaqueTerrain;
[[vk::binding(13, 0)]] sampler2D sShoreAoVisibleActor;
[[vk::binding(14, 0)]] sampler2D sShoreAoVisibleTerrain;
[[vk::binding(15, 0)]] sampler2D sShoreAoEffect;

struct ShoreAoOutput
{
    float4 coverage : SV_Target0;
    float4 depth : SV_Target1;
};

ShoreAoOutput main(float4 raster : SV_Position)
{
    const float2 pixel = floor(raster.xy);
    const float2 uv = (pixel + 0.5) * cTexelGrid.xy;
    const float4 at = float4(uv, 0.0, 0.0);

    const float finalDepth = SampleRawDepth(sDepth, pixel);
    const float origWater = tex2Dlod(sShoreAoWater, at).r;

    ShoreAoOutput result;
    result.coverage = float4(origWater > 0.5 ? 1.0 : 0.0, 0.0, 0.0, 1.0);
    result.depth = float4(finalDepth, 0.0, 0.0, 1.0);

    if (origWater > 0.5)
    {
        const float opaqueRaw = SampleRawDepth(sOpaqueDepth, pixel);
        if (BeyondFarClip(opaqueRaw) || opaqueRaw >= kSkyDepth)
            return result;
        // Actor and terrain masks: < 0.5 on hit, >= 0.5 clear.
        if (tex2Dlod(sShoreAoOpaqueActor, at).r < 0.5 ||
            tex2Dlod(sShoreAoOpaqueTerrain, at).r >= 0.5)
            return result;
        const float3 met = WorldPosition(ViewPosition(pixel, ViewZ(opaqueRaw)));
        const float2 mapUv = RippleUv(met.xy);
        const float4 map = InsideRippleArea(mapUv) ? tex2Dlod(sSeabed, float4(mapUv, 0.0, 0.0)) : 0.0;
        if (map.g <= 0.5 || met.z - map.r > kOnGround)
            return result;
        ShoreSwashState swash;
        if (!ReadShoreSwash(met.xy, met.z, swash))
            return result;
        float3 terrainNormal;
        const float weight = ShoreSurfaceWeight(met, swash.distanceFade, terrainNormal);
        if (weight <= 0.0)
            return result;
        const float cov = saturate(lerp(1.0, swash.coverage, weight));
        result.coverage = float4(cov, 0.0, 0.0, 1.0);
        if (cov < 0.995)
            result.depth = float4(opaqueRaw, 0.0, 0.0, 1.0);
        return result;
    }

    const float4 effect = tex2Dlod(sShoreAoEffect, at);
    const float uncovered = 1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (tex2Dlod(sShoreAoVisibleActor, at).r < 0.5 ||
        tex2Dlod(sShoreAoVisibleTerrain, at).r >= 0.5 ||
        uncovered <= 0.0 ||
        IsTrueSky(finalDepth) || BeyondFarClip(finalDepth))
        return result;

    const float3 view = ViewPosition(pixel, ViewZ(finalDepth));
    if (length(view) >= kShoreSwashFadeEnd)
        return result;
    const float3 world = WorldPosition(view);

    ShoreSwashState swash;
    if (!ReadShoreSwash(world.xy, world.z, swash))
        return result;
    const float heightAbove = world.z - swash.waterHeight;
    if (heightAbove < -0.02 || heightAbove > kShoreSwashMaxWetHeight)
        return result;

    float3 terrainNormal;
    const float weight = ShoreSurfaceWeight(world, swash.distanceFade, terrainNormal);
    if (weight <= 0.0)
        return result;

    const float cov = saturate(swash.coverage * weight * uncovered);
    result.coverage = float4(cov, 0.0, 0.0, 1.0);
    return result;
}
