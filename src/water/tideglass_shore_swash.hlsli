// Tideglass shoreline model. Include after the water constants and ShoreFoam helpers.

static const float kShoreSwashMaxDistance = 3.0;
static const float kShoreSwashEdgeSoftness = 0.035;
static const float kShoreSwashRetreat = 0.08;
static const float kShoreSwashRunup = 0.16;
static const float kShoreSwashWobble = 0.025;
static const float kShoreSwashLipWidth = 0.045;
static const float kShoreSwashWetDecay = 0.75;
static const float kShoreSwashMaxWetHeight = 0.35;
static const float kShoreSwashFadeStart = 35.0;
static const float kShoreSwashFadeEnd = 70.0;
static const float kShoreSwashOnGroundNear = 0.15;
static const float kShoreSwashOnGroundFar = 0.40;
static const float kShoreSwashSlopeFlat = 0.25;
static const float kShoreSwashSlopeSteep = 0.45;
static const float kShoreSwashWetDarken = 0.35;
static const float kShoreSwashWetF0 = 0.04;
static const float kShoreSwashWetMirror = 0.35;
static const float kShoreSwashWetGlint = 420.0;
static const float kShoreSwashWetGlintStrength = 0.35;

struct ShoreSwashState
{
    bool valid;
    float distance;
    float waterHeight;
    float distanceFade;
    float swashHeight;
    float coverage;
    float swashFoamLip;
    float wetMemory;
    float highWaterMark;
    float wash;
    float surge;
};

// Sample fine sShore.ba (bounded dry-side distance and source water height) at terrain XY.
// Rejects any invalid corner (distance < 0) before bilinear interpolation so invalid stretches never bleed.
bool SampleShoreSwashField(float2 p, out float distance, out float waterHeight, out float distanceFade)
{
    distance = -1.0;
    waterHeight = 0.0;
    distanceFade = 0.0;
    float2 uv = RippleUv(p);
    float texel = 4.0 * cRippleGrid.x;
    if (texel <= 0.0 || !InsideRippleArea(uv) ||
        uv.x < 0.5 * texel || uv.x > 1.0 - 0.5 * texel ||
        uv.y < 0.5 * texel || uv.y > 1.0 - 0.5 * texel)
        return false;
    float edge = saturate(min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y)) * kSeabedEdgeFade);
    if (edge <= 0.0)
        return false;

    float2 grid = uv / texel - 0.5;
    float2 base = floor(grid);
    float2 fracUv = saturate(grid - base);
    float2 s00 = tex2Dlod(sShore, float4((base + float2(0.5, 0.5)) * texel, 0, 0)).ba;
    float2 s10 = tex2Dlod(sShore, float4((base + float2(1.5, 0.5)) * texel, 0, 0)).ba;
    float2 s01 = tex2Dlod(sShore, float4((base + float2(0.5, 1.5)) * texel, 0, 0)).ba;
    float2 s11 = tex2Dlod(sShore, float4((base + float2(1.5, 1.5)) * texel, 0, 0)).ba;
    if (s00.x < 0.0 || s10.x < 0.0 || s01.x < 0.0 || s11.x < 0.0)
        return false;

    float2 s = lerp(lerp(s00, s10, fracUv.x), lerp(s01, s11, fracUv.x), fracUv.y);
    distance = s.x;
    waterHeight = s.y;
    float cell = max(GroundCellSize(), 1.0e-3);
    distanceFade = (1.0 - smoothstep(kShoreSwashMaxDistance - cell, kShoreSwashMaxDistance, distance)) * edge;
    return distanceFade > 0.0;
}

// Evaluate shared shoreline swash state from terrain XY and signed heightAbove = terrainZ - waterHeight.
ShoreSwashState EvaluateShoreSwash(float2 p, float heightAbove, float edgeSoftness = kShoreSwashEdgeSoftness)
{
    ShoreSwashState state;
    state.valid = false;
    state.distance = -1.0;
    state.waterHeight = 0.0;
    state.distanceFade = 0.0;
    state.swashHeight = 0.0;
    state.coverage = 0.0;
    state.swashFoamLip = 0.0;
    state.wetMemory = 0.0;
    state.highWaterMark = 0.0;
    state.wash = 0.0;
    state.surge = 0.0;

    float waveStrength = WaveStrength();
    if (waveStrength <= 1.0e-4)
        return state;

    float t = Seconds();
    // Reuse ReadShoreWaves along-shore warp so swash arrives in phase with breaking shore waves.
    float along = ValueNoise(p * 0.07 + float2(t * 0.01, 0.0)) * 2.0 + ValueNoise(p * 0.19) * 0.8;
    float arriving = WavePhase(0.0, along);
    float sinceBreak = frac(arriving);
    float size = WaveSize(arriving - 1.0, along);
    float prevSize = WaveSize(arriving - 2.0, along);

    // Symmetric wash envelope: 0 at both ends of the cycle (common trough across WaveSize wrap), 1 at crest.
    float drained = exp(-1.0 / kWashFade);
    float washPeak = (exp(-kWashRise / kWashFade) - drained) / (1.0 - drained);
    float rawWash = smoothstep(0.0, kWashRise, sinceBreak) *
                    saturate((exp(-sinceBreak / kWashFade) - drained) / (1.0 - drained));
    float wash = saturate(rawWash / max(washPeak, 1.0e-4));

    // Fine scalloped micro-wobble scaled by wash so the trough stays continuous at phase wrap.
    float wobbleNoise = (ValueNoise(p * 1.4 + float2(t * 0.12, -t * 0.09)) - 0.5) * 0.65 +
                        (ValueNoise(p * 3.5 - float2(t * 0.18, t * 0.14)) - 0.5) * 0.35;
    float wobble = wobbleNoise * kShoreSwashWobble * wash;

    float swashHeight = waveStrength * (lerp(-kShoreSwashRetreat, kShoreSwashRunup * size, wash) + wobble);
    float softness = max(edgeSoftness, 1.0e-4);
    float coverage = smoothstep(0.0, softness, swashHeight - heightAbove);

    // Surge peaks during fast rise and returns to 0 at both ends of the cycle for wrap continuity.
    float surge = smoothstep(0.0, kWashRise * 0.35, sinceBreak) *
                  (1.0 - smoothstep(kWashRise * 0.8, kWashRise * 3.0, sinceBreak));
    float lipBand = 1.0 - smoothstep(0.0, kShoreSwashLipWidth, abs(heightAbove - swashHeight));
    float lipBreakup = smoothstep(0.28, 0.78, ValueNoise(p * 2.3 + float2(t * 0.15, -t * 0.11))) * FoamGrain(p);
    float swashFoamLip = saturate(lipBand * lerp(0.35, 1.0, surge) * lipBreakup * FoamStrength() * saturate(waveStrength));

    // Continuous wet-sand memory across phase wraps: current wave refreshes up to currHigh while
    // previous wave residual drains seamlessly from sinceBreak = 1 of the prior cycle.
    float currHigh = max(waveStrength * kShoreSwashRunup * size, 1.0e-4);
    float prevHigh = max(waveStrength * kShoreSwashRunup * prevSize, 1.0e-4);
    float currDecay = exp(-max(sinceBreak - kWashRise, 0.0) / kShoreSwashWetDecay);
    float currWetEnv = max(wash, smoothstep(0.0, kWashRise, sinceBreak) * currDecay);
    float prevDecay = exp(-(1.0 + sinceBreak - kWashRise) / kShoreSwashWetDecay) *
                      (1.0 - smoothstep(0.8, 1.0, sinceBreak));
    float currWet = (1.0 - smoothstep(currHigh * 0.7, currHigh, heightAbove)) * currWetEnv;
    float prevWet = (1.0 - smoothstep(prevHigh * 0.7, prevHigh, heightAbove)) * prevDecay;

    state.valid = true;
    state.swashHeight = swashHeight;
    state.coverage = coverage;
    state.swashFoamLip = swashFoamLip;
    state.wetMemory = saturate(max(currWet, prevWet));
    state.highWaterMark = max(currHigh, prevHigh);
    state.wash = wash;
    state.surge = surge;
    return state;
}

// Combined fine sShore.ba lookup + shared swash evaluation for wet composite, dry swash, and puddle exclusion.
bool ReadShoreSwash(float2 p, float terrainZ, out ShoreSwashState state, float edgeSoftness = kShoreSwashEdgeSoftness)
{
    float distance;
    float waterHeight;
    float distanceFade;
    if (!SampleShoreSwashField(p, distance, waterHeight, distanceFade))
    {
        state.valid = false;
        state.distance = -1.0;
        state.waterHeight = 0.0;
        state.distanceFade = 0.0;
        state.swashHeight = 0.0;
        state.coverage = 0.0;
        state.swashFoamLip = 0.0;
        state.wetMemory = 0.0;
        state.highWaterMark = 0.0;
        state.wash = 0.0;
        state.surge = 0.0;
        return false;
    }
    state = EvaluateShoreSwash(p, terrainZ - waterHeight, edgeSoftness);
    state.distance = distance;
    state.waterHeight = waterHeight;
    state.distanceFade = distanceFade;
    return state.valid;
}

// Estimate local terrain slope and normal from sSeabed neighbours.
bool ShoreTerrainSlopeAndNormal(float2 p, out float slope, out float3 terrainNormal)
{
    slope = 0.0;
    terrainNormal = float3(0.0, 0.0, 1.0);
    float cell = GroundCellSize();
    float uvStep = cRippleArea.z * cell;
    float2 uv = RippleUv(p);
    if (cell <= 1.0e-4 || uvStep <= 0.0 ||
        uv.x < uvStep || uv.x > 1.0 - uvStep ||
        uv.y < uvStep || uv.y > 1.0 - uvStep)
        return false;
    float2 e = tex2Dlod(sSeabed, float4(uv + float2(uvStep, 0.0), 0.0, 0.0)).rg;
    float2 w = tex2Dlod(sSeabed, float4(uv - float2(uvStep, 0.0), 0.0, 0.0)).rg;
    float2 n = tex2Dlod(sSeabed, float4(uv + float2(0.0, uvStep), 0.0, 0.0)).rg;
    float2 s = tex2Dlod(sSeabed, float4(uv - float2(0.0, uvStep), 0.0, 0.0)).rg;
    if (min(min(e.y, w.y), min(n.y, s.y)) <= 0.5)
        return false;
    float2 grad = float2(e.x - w.x, n.x - s.x) / (2.0 * cell);
    slope = length(grad);
    terrainNormal = normalize(float3(-grad, 1.0));
    return true;
}

// Shared shoreline eligibility weight (ground proximity, slope guard, view fade, and field distance fade).
float ShoreSurfaceWeight(float3 terrainWorld, float distanceFade, out float3 terrainNormal)
{
    terrainNormal = float3(0.0, 0.0, 1.0);
    if (distanceFade <= 0.0)
        return 0.0;
    float2 uv = RippleUv(terrainWorld.xy);
    if (!InsideRippleArea(uv))
        return 0.0;
    float4 ground = tex2Dlod(sSeabed, float4(uv, 0.0, 0.0));
    if (ground.g <= 0.5)
        return 0.0;
    float onGround = ground.g * (1.0 - smoothstep(kShoreSwashOnGroundNear, kShoreSwashOnGroundFar,
                                                  abs(terrainWorld.z - ground.r)));
    if (onGround <= 0.0)
        return 0.0;
    float slope;
    if (!ShoreTerrainSlopeAndNormal(terrainWorld.xy, slope, terrainNormal))
        return 0.0;
    float slopeFade = 1.0 - smoothstep(kShoreSwashSlopeFlat, kShoreSwashSlopeSteep, slope);
    float viewDistance = length(terrainWorld - cViewToWorld3.xyz);
    float viewFade = 1.0 - smoothstep(kShoreSwashFadeStart, kShoreSwashFadeEnd, viewDistance);
    return saturate(distanceFade * viewFade * slopeFade * onGround);
}

// Shared wet-sand base (darkened albedo + Fresnel sky reflection + soft sun glint) for wet and dry halves.
float3 ShoreWetSandColor(float3 scene, float3 terrainWorld, float3 terrainNormal, float wetBand, float rawDepth)
{
    float band = saturate(wetBand);
    if (band <= 0.0)
        return scene;
    float3 toCamera = normalize(cViewToWorld3.xyz - terrainWorld);
    float3 reflected = reflect(-toCamera, terrainNormal);
    float facing = saturate(dot(terrainNormal, toCamera));
    float fresnel = lerp(kShoreSwashWetF0, kShoreSwashWetMirror, pow(1.0 - facing, 5.0));
    float3 darkened = scene * lerp(1.0, 1.0 - kShoreSwashWetDarken, band);
    float3 skySpec = SkyColor(reflected);
    float glint = pow(saturate(dot(reflected, cToLight.xyz)), kShoreSwashWetGlint) *
                  SunVisibility() * cToLight.w * kShoreSwashWetGlintStrength;
    float fogKeep = 1.0 - GameFog(rawDepth);
    return lerp(darkened, skySpec, fresnel * band * fogKeep) + cSunColor.rgb * (glint * band * fogKeep);
}

#ifdef NORTHLIGHT_SHORE_OVERLAY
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

float3 ShoreSheetColor(float3 wetSand, float3 world, float3 terrainNormal, float sheetDepth, float fog, float daylight)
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

    const float3 light = saturate(cAmbientColor.rgb + cDirectColor.rgb * (cToLight.w * SunVisibility()));
    const float3 shallowTint = cShallowColor.rgb * light * lerp(kSwashNightWaterLight, 1.0, saturate(daylight));
    const float tintWeight = saturate(cLookingDown.y * (1.0 - exp(-sheetDepth / 0.15)) + sheetDepth * 1.2);
    const float3 sheetUnder = lerp(wetSand, shallowTint, tintWeight * 0.45);
    const float3 sheetColor = lerp(lerp(sheetUnder, skyRefl, fresnel) + cSunColor.rgb * glint, cFogColor.rgb, fog);
    return sheetColor;
}

// Premultiplied RGB over the existing surface. Preserve destination alpha and depth.
// Only ordinary liquid can retreat. Land receives a thin sheet up to the moving crest.
float4 ShoreSwashOverlay(float3 scene, ShoreSwashState swash, float3 world, float3 terrainNormal,
                         float rawDepth, bool wet, float weight, float daylight)
{
    float heightAbove = world.z - swash.waterHeight;
    if (!swash.valid || weight <= 0.0 || (!wet && (heightAbove < -0.02 || heightAbove > kShoreSwashMaxWetHeight)))
        return 0.0;
    float band = swash.wetMemory;
    float sheet = swash.coverage;
    float lip = swash.swashFoamLip;
    float exposed = wet ? 1.0 - sheet : band;
    if (exposed <= 1.0e-4 && (wet || sheet <= 1.0e-4) && lip <= 1.0e-4)
        return 0.0;

    float fog = GameFog(rawDepth);
    float3 sand = ShoreWetSandColor(scene, world, terrainNormal, band, rawDepth);
    // Sand already includes the dry background. Remove its transmitted share before blending.
    float3 rgb = wet ? sand * exposed : sand - scene * (1.0 - exposed);
    float4 result = float4(rgb, exposed);
    if (!wet && sheet > 1.0e-4)
    {
        float depth = max(swash.swashHeight - heightAbove, 0.0);
        result = lerp(result, float4(ShoreSheetColor(sand, world, terrainNormal, depth, fog, daylight), 1.0), sheet);
    }
    if (lip > 1.0e-4)
    {
        float3 tint = cFoamColor.rgb * lerp(1.0, kFoamTintColour, kFoamTint);
        float3 foam = lerp(ShoreFoamLight() * tint, cFogColor.rgb, fog);
        result = lerp(result, float4(foam, 1.0), lip);
    }
    return result * saturate(weight);
}
#endif
