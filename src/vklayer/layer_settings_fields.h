#pragma once
// Which shared settings the Vulkan layer shows and honours (panel filter for NorthlightSettings::Service).
#include <map>
#include <set>
#include <string>
#include "../settings/settings_schema.h"
#include "vklayer_logic.h"

namespace nlvk {
namespace layer_fields {
// Keys of step 1's running (ungated) rows plus the settings-family keys.
inline const std::set<std::string>& running() {
    static const std::set<std::string> keys = {
        "Preset", "Effects", "GpuBudgetMs", "RenderProfile", "Diagnostics",
        "ContactAO", "AOStrength", "AORadius", "AOMethod", "AOQuality",
        "HorizonHaze", "HorizonHazeStart", "HorizonHazeBand", "HorizonHazeTerrain",
        "WorldFog", "PointLightFogScatter", "FogClouds", "FogCloudDensity", "Godrays", "RainFog", "NightBrightness",
        "Weather", "RainLens", "RainLensStrength", "RainLensSize", "RainRivulets",
        "SnowLens", "SnowLensStrength", "SnowLensSize", "SnowFrost", "SnowFrostStrength",
        "SandLens", "SandLensStrength", "SandLensSize",
        "WeatherWindDirection", "WeatherWindStrength", "WeatherCameraMotion"};
    return keys;
}
// Keys the gated rows read -> their family; enabled only when that family has evidence.
inline const std::map<std::string, nlvk::Family>& gated() {
    using F = nlvk::Family;
    static const std::map<std::string, F> keys = {
        {"SkyClouds", F::Sky}, {"SkyCloudCoverage", F::Sky}, {"CelestialEffects", F::Sky}, {"CelestialStyle", F::Sky}, {"AuroraStrength", F::Sky},
        {"WorldShadows", F::Shadows}, {"WorldShadowResolution", F::Shadows}, {"ContactShadows", F::Shadows}, {"ShadowStrength", F::Shadows}, {"ShadowSoftness", F::Shadows}, {"ShadowContactRadius", F::Shadows}, {"ActorShadows", F::Shadows}, {"GrassShadows", F::Shadows},
        {"ShadowProvider", F::Shadows}, {"SoftShadows", F::Shadows}, {"ShadowDirectionSteps", F::Shadows}, {"StaticCacheSlices", F::Shadows},
        {"FarShadowInterval", F::Shadows}, {"NearShadowInterval", F::Shadows}, {"ShadowPivotCorrection", F::Shadows}, {"ActorShadowDetail", F::Shadows},
        {"ActorShadowRadius", F::Shadows}, {"ActorShadowBudgetMiB", F::Shadows}, {"ActorShadowCpuMs", F::Shadows}, {"MinSkinnedTriangles", F::Shadows},
        {"BlobShadows", F::Shadows}, {"BlobShadowStrength", F::Shadows}, {"DisableOriginalTerrainShadows", F::Shadows}, {"terrain_radius", F::Shadows},
        {"HeatShimmerCampfires", F::Lights},
        {"HeatShimmerForges", F::Lights},
        {"HeatShimmerBonfires", F::Lights},
        {"HeatShimmerBurningScenery", F::Lights},
        {"HeatShimmerVolcanic", F::Lights},
        {"HeatShimmerBraziers", F::Lights},
        {"HeatShimmerLava", F::Tideglass},
        {"Caustics", F::Tideglass}, {"ShoreWaves", F::Tideglass}, {"SlimeShoreWaves", F::Tideglass},
        {"LocalLights", F::Lights}, {"LocalLightLimit", F::Lights}, {"EquipmentLights", F::Lights}, {"AttachedLightShadows", F::Lights},
        {"AttachedShadowInner", F::Lights}, {"PointShadows", F::Lights}, {"PointShadowLimit", F::Lights}, {"PointShadowDistance", F::Lights},
        {"PointShadowRefreshMs", F::Lights}, {"PointShadowFacesPerFrame", F::Lights}, {"PointShadowAdaptiveRefresh", F::Lights},
        {"ShadowRefreshCpuMs", F::Lights},
        {"RainDropSize", F::ScreenWeather}, {"SnowFlakeSize", F::ScreenWeather},
        {"GI", F::Gi}, {"GIStrength", F::Gi}, {"GIRays", F::Gi}, {"GIBounces", F::Gi}, {"GIFastBVH", F::Gi}, {"GIRayQuery", F::Gi}, {"GIBrightness", F::Gi},
        {"GIChunkRadius", F::Gi}, {"GIDistance", F::Gi}, {"GIDynamicProbes", F::Gi}, {"GIPrelitMix", F::Gi}, {"GIRoomLightRetention", F::Gi}, {"GIPreserveRigidRoomLight", F::Gi},
        {"GIProbeAhead", F::Gi}, {"GIProbeMoveStep", F::Gi}, {"GIThreads", F::Gi},
        {"AutoBumpStrength", F::Materials}, {"AutoBumpDistance", F::Materials},
        {"AutoBumpTerrain", F::Materials}, {"AutoBumpGrass", F::Materials},
        {"AutoBumpModels", F::Materials}, {"AutoParallaxDepth", F::Materials},
        {"AutoParallaxDistance", F::Materials}, {"AutoParallaxSteps", F::Materials},
        {"AutoNormalFilter", F::Materials}, {"AutoMaterialOcclusionDistance", F::Materials},
        {"AutoParallaxShadows", F::Materials}, {"AutoParallaxShadowStrength", F::Materials},
        {"AutoParallaxShadowSteps", F::Materials}, {"AutoCavity", F::Materials},
        {"AutoCavityStrength", F::Materials}, {"AutoModelDisplacementStrength", F::Materials},
        {"AutoModelDisplacementDistance", F::Materials}, {"AutoModelDisplacementDetail", F::Materials},
        {"TreeCanopy", F::Materials}, {"TreeCrown", F::Materials},
        {"SpellLayer", F::Fog}, {"SpellFog", F::Fog}, {"SpellLayerClasses", F::Fog}, {"SpellTrace", F::Fog},
        {"Underwater", F::Tideglass}, {"UnderwaterVisibility", F::Tideglass}, {"UnderwaterScenery", F::Tideglass}, {"UnderwaterDaylight", F::Tideglass}, {"Lava", F::Tideglass}, {"Slime", F::Tideglass}, {"RegionalSlime", F::Tideglass}, {"RegionalSlimeStrength", F::Tideglass}, {"Reflection", F::Tideglass},
        {"WaveStrength", F::Tideglass}, {"WaveSpeed", F::Tideglass}, {"WaveCrestShape", F::Tideglass}, {"WaveCrestSharpness", F::Tideglass}, {"FineHighlights", F::Tideglass},
        {"FoamStrength", F::Tideglass}, {"OpenWaterCrestFoam", F::Tideglass}, {"Clarity", F::Tideglass}, {"SurfaceBlur", F::Tideglass}, {"AntiAliasing", F::Tideglass},
        {"Ripples", F::Tideglass}, {"RippleStrength", F::Tideglass}, {"RainRingStrength", F::Tideglass},
        {"Puddles", F::Tideglass}, {"PuddleFillSeconds", F::Tideglass}, {"PuddleDrySeconds", F::Tideglass},
        {"ScreenReflections", F::Tideglass}, {"ReflectionProducer", F::Tideglass}, {"ReflectionScenery", F::Tideglass}, {"ReflectionSceneryDetails", F::Tideglass},
        {"NearReflection", F::Tideglass}, {"ReflectionResolution", F::Tideglass}, {"ReflectionDistance", F::Tideglass}, {"ShortReflectionDistance", F::Tideglass},
        {"HDRWideBloom", F::AoBloom}, {"HDRBloomStrength", F::AoBloom},
        {"ExperimentalHDR", F::Hdr}, {"HDRColorSpace", F::Hdr}, {"HDRPaperWhite", F::Hdr}, {"HDRUIWhite", F::Hdr},
        {"HDRMaxNits", F::Hdr}, {"HDRPeakMode", F::Hdr}, {"HDRContrast", F::Hdr},
        {"HDRExposure", F::Hdr}, {"HDRExposureMode", F::Hdr}, {"HDRLegacyExpansion", F::Hdr},
        {"HDRDeband", F::Hdr}, {"HDRLightBoost", F::Hdr},
        {"HDRAutoMinEV", F::Hdr}, {"HDRAutoMaxEV", F::Hdr},
        {"HDRLightAdaptation", F::Hdr}, {"HDRDarkAdaptation", F::Hdr},
        {"NameMask", F::AoBloom}, {"NameMaskDebug", F::AoBloom}};
    return keys;
}
// Keys that make no sense for the stock client's layer (requirement 6).
inline const std::set<std::string>& hidden() {
    static const std::set<std::string> keys = {
        "NativeMoreLights", "NativeModelLightLimit", "NativeTerrainLightLimit", "NativeLightStay", "NativeFarClipOverride",
        "Backend", "CommandStream", "StreamFramesAhead", "StreamFrameSkip", "ReplayJobs", "FrameDrawGates",
        "DepthFuncAware", "StreamOcclusionLocal", "CaptureBudgetMiB", "MemMap", "DiagReplayProbe",
        "ShadowFateDiagnostics", "NativeGraphicsApi"};
    return keys;
}
// The name the sets above use. Slime areas have an area id as key, so their section names them all.
inline const std::string& nameOf(const NorthlightSettings::Field& f) {
    return f.file == NorthlightSettings::WaterFile && f.section == "RegionalSlime" ? f.section : f.key;
}
// The 7 per-zone fog medium keys of celestial-profiles.ini (Fog family).
inline bool isFogCelestialKey(const std::string& k) {
    static const std::set<std::string> fog = {
        "fog_strength", "sun_fog_density", "moon_fog_density", "sun_fog_gain", "moon_fog_gain",
        "sun_fog_height_scale", "moon_fog_height_scale"};
    return fog.count(k) != 0;
}
// Every celestial-profiles.ini key (Palette + 160 per-zone Sky keys, the 9 fog tint/brightness keys included)
// except the 7 Fog and 8 Materials keys.
inline bool isMaterialCelestialKey(const std::string& k) {
    static const std::set<std::string> materials = {
        "local_surface_specular", "moon_foliage_transmission", "moon_terrain_specular", "sun_foliage_transmission",
        "sun_surface_specular", "sun_terrain_ice", "sun_terrain_snow", "sun_wet_stone_specular"};
    return materials.count(k) != 0;
}
inline bool isSkyCelestialKey(const std::string& k) {
    return !isFogCelestialKey(k) && !isMaterialCelestialKey(k);
}
} // namespace layer_fields

// Hidden keys are not listed in the panel (Field::hidden); they are also reported unavailable.
inline bool availableLayerSetting(NorthlightSettings::Field& f, Evidence evidence) {
    if ((f.file == NorthlightSettings::WaterHostFile && f.key == "Enable") || layer_fields::hidden().count(f.key)) {
        f.hidden = true;
        return false;
    }
    if (f.file == 2u) {
        if (layer_fields::isMaterialCelestialKey(f.key)) return familyOn(Family::Materials, evidence);
        if (layer_fields::isFogCelestialKey(f.key)) return familyOn(Family::Fog, evidence);
        return layer_fields::isSkyCelestialKey(f.key) && familyOn(Family::Sky, evidence);
    }
    const auto& name = layer_fields::nameOf(f);
    // Stock WMO tessellation is selected at device creation. Changing
    // constants requires recreating the application's immutable pipelines.
    static const std::set<std::string> wall = {
        "AutoBump", "AutoBumpWalls", "AutoDisplacementStrength", "AutoDisplacementDistance",
        "AutoDisplacementDetail", "AutoHeightPolarity", "AutoHeightDetails", "AutoHeightBalance"};
    if (wall.count(name)) {
        f.apply = NorthlightSettings::ApplyMode::Restart;
        return true;
    }
    // Geometry programs are created once. Numeric parameters use the next frame row.
    if (name == "AutoCavity" || name == "ExperimentalHDR" || name == "HDRColorSpace" || name == "AutoBumpTerrain" ||
        name == "AutoBumpGrass" || name == "AutoBumpModels" || name == "AutoModelDisplacementStrength")
        f.apply = NorthlightSettings::ApplyMode::Restart;
    if (layer_fields::running().count(name)) return true;
    const auto g = layer_fields::gated().find(name);
    if (g == layer_fields::gated().end()) return false;
    return g->second == Family::Hdr ? hdrAvailable(evidence) : familyOn(g->second, evidence);
}
} // namespace nlvk
