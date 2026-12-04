#pragma once
// Which shared settings the Vulkan layer shows and honours (panel filter for NorthlightSettings::Service).
#include <set>
#include <string>
#include "../settings/settings_schema.h"

namespace nlvk {
namespace layer_fields {
// Keys of step 1's running (ungated) rows plus the settings-family keys.
inline const std::set<std::string>& running() {
    static const std::set<std::string> keys = {
        "Preset", "Effects", "GpuBudgetMs", "RenderProfile", "Diagnostics", "NameMaskDebug",
        "ContactAO", "AOStrength", "AORadius", "AOMethod", "AOQuality",
        "HorizonHaze", "HorizonHazeStart", "HorizonHazeBand", "HorizonHazeTerrain",
        "WorldFog", "FogClouds", "FogCloudDensity", "Godrays", "RainFog", "NightBrightness",
        "Weather", "RainLens", "RainLensStrength", "RainLensSize", "RainRivulets",
        "SnowLens", "SnowLensStrength", "SnowLensSize", "SnowFrost", "SnowFrostStrength",
        "SandLens", "SandLensStrength", "SandLensSize",
        "WeatherWindDirection", "WeatherWindStrength", "WeatherCameraMotion"};
    return keys;
}
// Keys the gated rows read; enabled only with the evidence switch.
inline const std::set<std::string>& gated() {
    static const std::set<std::string> keys = {
        "SkyClouds", "SkyCloudCoverage", "CelestialEffects", "CelestialStyle", "AuroraStrength",
        "WorldShadows", "ShadowStrength", "ShadowSoftness", "ShadowContactRadius", "ActorShadows",
        "LocalLights", "LocalLightLimit", "EquipmentLights", "PointShadows", "PointShadowLimit", "PointShadowDistance",
        "GI", "GIStrength", "GIRays", "GIBounces", "GIFastBVH", "AutoCavity",
        "SpellLayer", "SpellFog",
        "Underwater", "Lava", "Reflection"};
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
} // namespace layer_fields

// Hidden keys are not listed in the panel (Field::hidden); they are also reported unavailable.
inline bool availableLayerSetting(NorthlightSettings::Field& f, bool evidence) {
    if ((f.file == NorthlightSettings::WaterHostFile && f.key == "Enable") || layer_fields::hidden().count(f.key)) {
        f.hidden = true;
        return false;
    }
    if (layer_fields::running().count(f.key)) return true;
    if (evidence && layer_fields::gated().count(f.key)) return true;
    return false;
}
} // namespace nlvk
