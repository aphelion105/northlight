// Dry-beach swash sheet and wet-sand band for the Vulkan Tideglass pipeline.
// Shares ShoreSwashState, sShore.ba lookup, slope guard, and wet-sand shading with the wet-side composite.
#include "water_common.hlsli"

[[vk::binding(12, 0)]] sampler2D sShoreTerrainCoverage;
[[vk::binding(13, 0)]] sampler2D sShoreActorCoverage;
[[vk::binding(14, 0)]] sampler2D sShoreLiquidCoverage;
[[vk::binding(15, 0)]] sampler2D sShoreEffectCoverage;

static const float kSwashFoamDirect = 0.7;
static const float kSwashFoamAmbient = 0.9;
static const float kSwashFoamBrightness = 1.05;
static const float kSwashNightWaterLight = 0.33;
static const float kSwashHorizonFogHeight = 40.0;
static const float kSwashStirScale = 2.5;
static const float kSwashStir = 0.025;
static const float kSwashSheetF0 = 0.03;
static const float kSwashSheetMirror = 0.85;
static const float kSwashSheetGlint = 512.0;
static const float kSwashSheetGlintStrength = 0.6;

float3 ShoreFoamLight()
{
    float direct = cToLight.w * SunVisibility();
    return saturate(cAmbientColor.rgb * Unfolded(kSwashFoamAmbient) +
                    cDirectColor.rgb * (Unfolded(kSwashFoamDirect) * direct)) * Unfolded(kSwashFoamBrightness);
}

float3 ShoreMissedReflection(float3 reflected)
{
    float3 sky = SkyColor(reflected);
    float fogEnd = cFogRange.y;
    float band = fogEnd > max(cFogRange.x, 0.0) ? kSwashHorizonFogHeight / fogEnd : 0.0;
    float fogged = band > 0.0 ? 1.0 - smoothstep(0.25 * band, band, reflected.z) : 0.0;
    return lerp(sky, cFogColor.rgb, fogged);
}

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

    const float wetBand = swash.wetMemory * weight;
    const float sheet = swash.coverage * weight;
    const float foamLip = swash.swashFoamLip * weight;
    if (wetBand <= 1.0e-4 && sheet <= 1.0e-4 && foamLip <= 1.0e-4)
        discard;

    const float3 scene = tex2Dlod(sSceneBefore, at).rgb;
    const float3 wetSand = ShoreWetSandColor(scene, world, terrainNormal, wetBand, rawDepth);
    const float fog = GameFog(rawDepth);

    float3 color = wetSand;
    if (sheet > 1.0e-4)
    {
        const float3 toCamera = normalize(cViewToWorld3.xyz - world);
        const float2 stir = NoiseSlope(world.xy * kSwashStirScale + Seconds() * float2(0.3, 0.2)) * kSwashStir;
        const float3 waterNormal = normalize(lerp(terrainNormal, float3(0.0, 0.0, 1.0), 0.7) + float3(-stir, 0.0));
        const float facing = saturate(dot(waterNormal, toCamera));
        const float fresnel = lerp(kSwashSheetF0, kSwashSheetMirror, pow(1.0 - facing, 5.0)) *
                              saturate(ReflectionStrength());
        const float3 reflected = reflect(-toCamera, waterNormal);
        const float3 skyRefl = ShoreMissedReflection(reflected);
        const float glint = pow(saturate(dot(reflected, cToLight.xyz)), kSwashSheetGlint) *
                            SunVisibility() * cToLight.w * SpecularStrength() * kSwashSheetGlintStrength;

        const float sheetDepth = max(swash.swashHeight - heightAbove, 0.0);
        const float3 light = saturate(cAmbientColor.rgb + cDirectColor.rgb * (cToLight.w * SunVisibility()));
        const float3 shallowTint = cShallowColor.rgb * light * lerp(kSwashNightWaterLight, 1.0, saturate(nlRegisters[WATER_SLOT_cStyleExtras].w));
        const float tintWeight = saturate(cLookingDown.y * (1.0 - exp(-sheetDepth / 0.15)) + sheetDepth * 1.2);
        const float3 sheetUnder = lerp(wetSand, shallowTint, tintWeight * 0.45);
        const float3 sheetColor = lerp(lerp(sheetUnder, skyRefl, fresnel) + cSunColor.rgb * glint, cFogColor.rgb, fog);
        color = lerp(color, sheetColor, sheet);
    }

    if (foamLip > 1.0e-4)
    {
        const float3 foamColour = cFoamColor.rgb * lerp(1.0, kFoamTintColour, kFoamTint);
        const float3 foamLit = lerp(ShoreFoamLight() * foamColour, cFogColor.rgb, fog);
        color = lerp(color, foamLit, foamLip);
    }

    const float3 finalColor = lerp(scene, color, uncovered);
    if (all(abs(finalColor - scene) < 1.0e-4))
        discard;
    return float4(finalColor, 1.0);
}
