#pragma once

#include "settings_schema.h"
#include "native_client.h"

namespace NorthlightSettings {
inline bool availableVulkanSetting(Field& field, const NorthlightNativeClient::VulkanSettingsHost& host){
    const std::string_view key=field.key;
    if(field.file==1){
        if(key=="HDRColorSpace")return host.hdr10Supported;
        if(key=="NativeMoreLights")return host.nativeModelLights||host.nativeTerrainLights;
        if(key=="NativeModelLightLimit")return host.nativeModelLights;
        if(key=="NativeTerrainLightLimit")return host.nativeTerrainLights;
        return key=="NativeGraphicsApi"||key==NativeFarClipOverride||key=="NativeLightStay"||key=="ExperimentalHDR"||key.rfind("HDR",0)==0;
    }
    if(field.file==2)return true;
    if(field.file==3)return key=="terrain_radius";
    if(field.file==WaterHostFile){
        if(key!="Enable")return false;
        field.inherited="1";
        if(field.overrideValue=="~")field.saved=field.inherited;
        return true;
    }
    // The embedded Tideglass loader consumes the shared water settings schema.
    if(field.file==WaterFile){
        if(field.section=="RegionalSlime")return host.tideglassExtendedConfig;
        if(key=="FineHighlights")return host.tideglassFineHighlights;
        if(key=="ReflectionDistance"||key=="ReflectionSceneryDetails")return host.tideglassExtendedConfig;
        if(key=="ShortReflectionDistance")return !host.tideglassExtendedConfig;
        return true;
    }
    if(field.file!=0)return false;
    if(key=="SpellLayer"||key=="SpellFog"||key=="SpellLayerClasses"||key=="DepthFuncAware")return host.spellFog;
    if(key=="TreeCanopy"||key=="TreeCrown")return host.canopy;
    constexpr std::string_view materialKeys[]={"AutoBump","AutoBumpStrength","AutoBumpDistance",
        "AutoNormalFilter","AutoHeightPolarity","AutoHeightDetails","AutoHeightBalance","AutoParallaxDepth",
        "AutoParallaxDistance","AutoParallaxSteps","AutoParallaxShadows","AutoParallaxShadowStrength",
        "AutoParallaxShadowSteps","AutoCavity","AutoCavityStrength","AutoMaterialOcclusionDistance"};
    if(key=="AutoBumpModelMinPixels")return host.modelRelief;
    if(key=="AutoDisplacementStrength"||key=="AutoDisplacementDistance"||key=="AutoDisplacementDetail")
        return host.wallDisplacement||host.terrainDisplacement||host.grassDisplacement;
    if(key=="AutoModelDisplacementStrength"||key=="AutoModelDisplacementDistance"||key=="AutoModelDisplacementDetail")
        return host.modelDisplacement;
    if(key=="AutoBumpWalls"||key=="AutoBumpTerrain"||key=="AutoBumpGrass"||key=="AutoBumpModels"){
        const bool available=key=="AutoBumpWalls"?host.wallRelief:key=="AutoBumpTerrain"?host.terrainRelief:
            key=="AutoBumpGrass"?host.grassRelief:host.modelRelief;
        const bool displacement=key=="AutoBumpWalls"?host.wallDisplacement:key=="AutoBumpTerrain"?host.terrainDisplacement:
            key=="AutoBumpGrass"?host.grassDisplacement:host.modelDisplacement;
        if(available&&!displacement){
            field.high="2";
            if(field.active=="3")field.active="2";
        }
        return available;
    }
    if(std::find(std::begin(materialKeys),std::end(materialKeys),key)!=std::end(materialKeys))
        return host.wallRelief||host.terrainRelief||host.grassRelief||host.modelRelief;
    constexpr std::string_view keys[]={"Preset","Effects","WorldShadows","WorldFog","LocalLights","LocalLightLimit","EquipmentLights",
        "PointShadows","PointShadowLimit","PointShadowDistance","PointShadowFacesPerFrame",
        "PointShadowRefreshMs","PointShadowAdaptiveRefresh","AttachedLightShadows","AttachedShadowInner",
        "HeatShimmerCampfires","HeatShimmerForges","HeatShimmerBonfires","HeatShimmerBurningScenery",
        "HeatShimmerVolcanic","HeatShimmerBraziers","HeatShimmerLava",
        "ShadowProvider","ContactShadows","ShadowStrength","SoftShadows","ShadowSoftness","ShadowContactRadius",
        "NearShadowInterval","FarShadowInterval","ShadowDirectionSteps","ShadowRefreshCpuMs","StaticCacheSlices","ShadowPivotCorrection",
        "ActorShadows","ActorShadowDetail","ActorShadowRadius","ActorShadowCpuMs","ActorShadowBudgetMiB","MinSkinnedTriangles","GrassShadows","CaptureBudgetMiB",
        "BlobShadows","BlobShadowStrength","DisableOriginalTerrainShadows",
        "GI","GIStrength","GIBrightness","GIPrelitMix","GIRoomLightRetention","GIPreserveRigidRoomLight","GIRays","GIBounces","GIThreads","GIFastBVH","GIDistance","GIProbeMoveStep","GIProbeAhead","GIChunkRadius","GIDynamicProbes",
        "ContactAO","AOMethod","AOQuality","AOStrength","AORadius","NightBrightness","GpuBudgetMs",
        "HorizonHaze","HorizonHazeStart","HorizonHazeBand","HorizonHazeTerrain","CelestialEffects","CelestialStyle","SkyCloudCoverage","AuroraStrength",
        "Diagnostics","RenderProfile","DiagReplayProbe","ShadowFateDiagnostics","SpellTrace","MemMap","FrameDrawGates",
        "ReplayJobs","CommandStream","StreamFramesAhead","StreamOcclusionLocal","StreamFrameSkip",
        "NameMask","NameMaskDebug","Godrays","PointLightFogScatter","FogClouds","FogCloudDensity","Weather","WeatherMemory","RainFog","RainDropSize","SnowFlakeSize","RainLens","RainLensStrength","RainLensSize",
        "RainRivulets","SnowLens","SnowLensStrength","SnowLensSize","SnowFrost","SnowFrostStrength",
        "SandLens","SandLensStrength","SandLensSize","WeatherWindDirection","WeatherWindStrength","WeatherCameraMotion"};
    return std::find(std::begin(keys),std::end(keys),key)!=std::end(keys);
}
}
