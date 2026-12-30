// The SM3 composite already uses all sixteen samplers. Reuse its pre-liquid
// colour, the exact paired opaque depth and the saved ground grid after glints.
#include "water_common.hlsli"
#define NORTHLIGHT_SHORE_OVERLAY 1
#include "../../src/water/tideglass_shore_swash.hlsli"

float4 cStyleExtras : WATER_C_REGISTER(WATER_SLOT_cStyleExtras);
float4 cShoreMasks : register(c91); // actor, effects (1 red, 2 emission), rain, host (1 ordinary, 2 puddles since snapshot)
sampler2D sShoreActors : register(s12);
sampler2D sShoreBeforeDepth : register(s13);
sampler2D sShoreEffects : register(s14);
sampler2D sShoreRain : register(s15);

struct ShoreOutput { float4 color : COLOR0; float4 diffuse : COLOR1; };

float4 ShorePixel(float2 pixel)
{
    float4 uv = float4((pixel + .5) * cTexelGrid.xy, 0, 0);
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    [branch] if (IsTrueSky(raw) || BeyondFarClip(raw)) return 0;
    float3 view = ViewPosition(pixel, ViewZ(raw));
    [branch] if (length(view) >= kShoreSwashFadeEnd) return 0;
    float3 world = WorldPosition(view);
    float2 cell = RippleUv(world.xy);
    [branch] if (!InsideRippleArea(cell)) return 0;
    float4 bed = tex2Dlod(sSeabed, float4(cell, 0, 0));
    // The host can supply masks in addition to this depth test. An object
    // above the bed, or a discontinuity behind it, must never become sand.
    [branch] if (bed.g < .999 || abs(world.z - bed.r) > .10) return 0;
    float2 shore = tex2Dlod(sShore, float4(cell, 0, 0)).ba;
    [branch] if (shore.x < 0 || abs(world.z - shore.y) > .4 * max(1.0, WaveStrength())) return 0;
    // The host supplies final opaque depth for ordinary water. Never
    // replace a later depth writer with the pre-liquid beach, even when
    // puddles changed its colour or the AO actor texture is unavailable.
    [branch] if (SampleRawDepth(sShoreBeforeDepth, pixel) != raw) return 0;
    float depth = SampleRawDepth(sDepth, pixel);
    bool wet = depth < raw;
    [branch] if (depth > raw) return 0;
    [branch] if (!wet && !cShoreMasks.x && cShoreMasks.w < 1.5 &&
                 any(abs(tex2Dlod(sSceneBefore, uv).rgb - tex2Dlod(sSceneWithWater, uv).rgb) > .004)) return 0;
    float4 effects = tex2Dlod(sShoreEffects, uv);
    float covered = cShoreMasks.y > 1.5 ? max(max(effects.r, effects.g), max(effects.b, effects.a)) : effects.r;
    [branch] if ((cShoreMasks.x && tex2Dlod(sShoreActors, uv).r > 0) ||
        (cShoreMasks.y && covered > 0) ||
        (cShoreMasks.z && tex2Dlod(sShoreRain, uv).r > 0)) return 0;

    ShoreSwashState swash;
    [branch] if (!ReadShoreSwash(world.xy, world.z, swash)) return 0;
    if (wet && abs(WorldPosition(ViewPosition(pixel, ViewZ(depth))).z - swash.waterHeight) > .4) return 0;
    float3 normal;
    float weight = ShoreSurfaceWeight(world, swash.distanceFade, normal);
    // On dry sand composite against the original terrain if puddles have
    // since been drawn. Inland, foreground and liquid pixels keep their
    // normal passes. Missing host masks keep the conservative colour test.
    float3 scene = !wet && cShoreMasks.w == 1 ? tex2Dlod(sSceneWithWater, uv).rgb
                                             : tex2Dlod(sSceneBefore, uv).rgb;
    float4 overlay = ShoreSwashOverlay(scene, swash, world, normal, raw, wet, weight, cStyleExtras.w);
    if (!wet && cShoreMasks.w && overlay.a > .0001)
        return float4(overlay.rgb + scene * (1.0 - overlay.a), 1.0);
    return overlay;
}

ShoreOutput main(float2 pixel : VPOS)
{
    ShoreOutput result;
    result.color = ShorePixel(pixel);
    clip(result.color.a - .0001);
    // Attenuate water-only illumination on the same pixels as the overlay.
    result.diffuse = float4(0, 0, 0, result.color.a);
    return result;
}
