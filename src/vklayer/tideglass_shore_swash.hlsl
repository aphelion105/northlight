// Dry-beach swash sheet and wet-sand band for the Vulkan Tideglass pipeline.
// Shares ShoreSwashState, sShore.ba lookup, slope guard, and wet-sand shading with the wet-side composite.
#define NORTHLIGHT_SHORE_OVERLAY 1
#include "water_common.hlsli"

[[vk::binding(12, 0)]] sampler2D sShoreTerrainCoverage;
[[vk::binding(13, 0)]] sampler2D sShoreActorCoverage;
[[vk::binding(14, 0)]] sampler2D sShoreLiquidCoverage;
[[vk::binding(15, 0)]] sampler2D sShoreEffectCoverage;

float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 pixel = floor(raster.xy);
    const float2 uv = (pixel + 0.5) * cTexelGrid.xy;
    const float4 at = float4(uv, 0.0, 0.0);

    const float4 effect = tex2Dlod(sShoreEffectCoverage, at);
    const float uncovered = 1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    // Actor mask: < 0.5 on actor hit. Terrain mask: < 0.5 on terrain hit (>= 0.5 clear).
    if (tex2Dlod(sShoreActorCoverage, at).r < 0.5 ||
        tex2Dlod(sShoreTerrainCoverage, at).r >= 0.5 ||
        tex2Dlod(sShoreLiquidCoverage, at).r > 0.0 ||
        uncovered <= 0.0)
        discard;

    const float rawDepth = SampleRawDepth(sDepth, pixel);
    if (IsTrueSky(rawDepth) || BeyondFarClip(rawDepth))
        discard;

    const float3 view = ViewPosition(pixel, ViewZ(rawDepth));
    if (length(view) >= kShoreSwashFadeEnd)
        discard;
    const float3 world = WorldPosition(view);

    ShoreSwashState swash;
    if (!ReadShoreSwash(world.xy, world.z, swash))
        discard;

    const float heightAbove = world.z - swash.waterHeight;
    if (heightAbove < -0.02 || heightAbove > kShoreSwashMaxWetHeight)
        discard;

    float3 terrainNormal;
    const float weight = ShoreSurfaceWeight(world, swash.distanceFade, terrainNormal);
    if (weight <= 0.0)
        discard;

    const float3 scene = tex2Dlod(sSceneBefore, at).rgb;
    const float4 overlay = ShoreSwashOverlay(scene, swash, world, terrainNormal, rawDepth, false,
                                            weight * uncovered, nlRegisters[WATER_SLOT_cStyleExtras].w);
    const float3 finalColor = overlay.rgb + scene * (1.0 - overlay.a);
    if (all(abs(finalColor - scene) < 1.0e-4))
        discard;
    return float4(finalColor, 1.0);
}
