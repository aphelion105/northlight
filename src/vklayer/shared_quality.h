#pragma once

#include "vklayer_logic.h"
#include "../core/quality_settings.h"
#include "../core/gpu_budget.h"

namespace nlvk {
// GpuBudgetMs level -> atmosphere volume register c[7].w (AtmosphereVolume.frag: 40 selects 40 march steps, anything else 48).
inline float fogStepsRegister(unsigned level){return float(NorthlightGpuBudget::fogSteps(level));}
// The three water.ini [Water] controls the gated Tideglass switches need (defaults: settings_schema.h).
struct SharedWater {bool underwater=true,lava=true;float reflection=.7f;};

enum class TerrainSheen {None,Auto};
// Gated features that are not AoSettings fields.
struct GatedExtras {TerrainSheen terrainWeather=TerrainSheen::None;bool spellFog=false,regionalAppearance=false;};
inline GatedExtras gatedExtras(const NorthlightQuality::Settings& q,Evidence evidence){
    const bool active=q.effects!=0;
    GatedExtras e;
    if(familyOn(Family::Materials,evidence)&&active&&q.weather)e.terrainWeather=TerrainSheen::Auto;
    e.spellFog=familyOn(Family::Fog,evidence)&&active&&q.spellLayer&&q.spellFog;
    e.regionalAppearance=familyOn(Family::Sky,evidence)&&active;
    return e;
}

// Derives every feature field of AoSettings from the shared settings. The incoming value of a feature field is
// never read; the diagnostic fields (nearZ, farZ, fov, depthMax, live, debug, hideClasses, masks,
// equipmentFogTrace, tideglassMagmaBracket) are left alone. Gated rows need their family accepted or evidence.
inline void applySharedQuality(AoSettings& s,const NorthlightQuality::Settings& q,const SharedWater& w,Evidence evidence){
    const bool active=q.effects!=0;
    const bool worldFog=active&&q.worldFog;
    const bool weather=active&&q.weather;
    auto on=[&](Family f){return active&&familyOn(f,evidence);};
    s.radius=q.aoRadius*.01f;
    s.strength=active&&q.contactAO?.6f*q.aoStrength/100.f:0.f;
    s.method=q.aoMethod;
    s.quality=q.aoQuality;
    s.fog=true;
    s.bloom=active;
    s.nameMask=active&&q.nameMask;
    s.nameMaskDebug=s.nameMask&&q.nameMaskDebug;
    s.haze=worldFog?q.horizonHaze:0;
    s.hazeStart=q.horizonHazeStart;
    s.hazeBand=q.horizonHazeBand;
    s.hazeTerrain=q.horizonHazeTerrain!=0;
    s.hazeEdge=true;
    s.hazeSolar=true;
    s.worldFog=worldFog;
    s.fogTerrain=true;
    s.fogNoise=true;
    s.fogClouds=worldFog&&q.fogClouds;
    s.fogCloudDensity=q.fogCloudDensity;
    s.godrays=worldFog&&q.godrays;
    s.rainFog=weather?q.rainFog:0;
    s.nightBrightness=active?q.nightBrightness:0;
    s.weatherMemory=weather&&q.weatherMemory;
    s.rainLens=weather&&q.rainLens;
    s.rainRivulets=q.rainRivulets!=0;
    s.rainLensStrength=q.rainLensStrength*.01f;
    s.rainLensSize=q.rainLensSize*.01f;
    s.snowLens=weather&&q.snowLens;
    s.snowLensStrength=q.snowLensStrength*.01f;
    s.snowLensSize=q.snowLensSize*.01f;
    s.snowFrost=weather&&q.snowFrost;
    s.snowFrostStrength=q.snowFrostStrength*.01f;
    s.sandLens=weather&&q.sandLens;
    s.sandLensStrength=q.sandLensStrength*.01f;
    s.sandLensSize=q.sandLensSize*.01f;
    s.weatherWindDirection=q.weatherWindDirection;
    s.weatherWindStrength=q.weatherWindStrength;
    s.weatherCameraMotion=q.weatherCameraMotion!=0;
    // Gated: Fog
    s.regionalFog=on(Family::Fog)&&q.worldFog;
    // Gated: Sky
    s.skyClouds=on(Family::Sky)&&q.skyClouds;
    s.skyCloudCoverage=q.skyCloudCoverage;
    s.skyCloudVolume=s.skyClouds;
    s.celestialEffects=on(Family::Sky)&&q.celestialEffects;
    s.foreverCelestial=NorthlightQuality::foreverCelestial(q);
    s.aurora=on(Family::Sky)?q.auroraStrength:0;
    // Gated: Shadows
    const bool shadows=on(Family::Shadows);
    const bool provider=shadows&&q.shadowProvider;   // ShadowProvider=0 leaves the client's own shadows alone
    s.staticShadows=provider&&q.worldShadows?q.shadowStrength:0;
    s.staticShadowSoftness=shadows?q.shadowSoftness:50;
    s.staticShadowContactRadius=shadows?q.shadowContactRadius:100;
    s.staticShadowFar=true;
    s.actorShadows=provider&&q.worldShadows&&q.actorShadows;
    s.shadow=AoSettings::ShadowSettings{};
    if(shadows){
        auto& d=s.shadow;
        d.provider=q.shadowProvider!=0;
        d.soft=q.softShadows!=0;
        d.directionSteps=q.shadowDirectionSteps;
        d.cacheSlices=q.staticCacheSlices;
        d.farInterval=q.farShadowInterval;
        d.nearInterval=q.nearShadowInterval;
        d.pivotCorrection=q.shadowPivotCorrection!=0;
        d.actorDetail=q.actorShadowDetail!=0;
        d.actorRadius=q.actorShadowRadius;
        d.actorBudgetMiB=q.actorShadowBudgetMiB;
        d.actorCpuMs=q.actorShadowCpuMs;
        d.minSkinnedTriangles=q.minSkinnedTriangles;
        d.blobShadows=q.blobShadows!=0;
        d.blobStrength=q.blobShadowStrength;
        d.disableOriginalTerrain=d.provider&&q.disableOriginalTerrainShadows!=0;
    }
    // Gated: LightsGi
    const bool lights=on(Family::LightsGi)&&q.localLights;
    s.catalogueLamps=lights;
    s.catalogueLampLimit=std::min(q.localLightLimit,64u);
    s.catalogueFog=lights&&worldFog;
    s.equipmentFog=lights&&worldFog&&q.equipmentLights;
    s.cataloguePointShadows=lights&&q.worldShadows&&q.pointShadows&&q.pointShadowLimit;
    s.cataloguePointShadowDistance=q.pointShadowDistance;
    s.probeGi=on(Family::LightsGi)&&q.gi;
    s.probeGiStrength=q.giStrength;
    s.probeGiRays=q.giRays;
    s.probeGiBounces=q.giBounces;
    s.probeGiFast=q.giFastBVH!=0;
    // Gated: Materials
    s.wmoCavity=on(Family::Materials)&&q.autoCavity;
    // Gated: Tideglass
    const bool tg=on(Family::Tideglass);
    s.tideglassSurface=tg;
    s.tideglassReflections=tg&&w.reflection>0;
    s.tideglassStaticMirror=tg&&w.reflection>0;
    s.tideglassActorMirror=tg&&w.reflection>0;
    s.tideglassWakes=tg;
    s.tideglassUnderwater=tg&&w.underwater;
    s.tideglassMagma=tg&&w.lava;
    s.tideglassMagmaShade=tg&&w.lava;
    s.tideglassMagmaGlow=tg&&w.lava;
}

// DisableOriginalTerrainShadows: the stock terrain shadow term is hidden unless the shared rule shows it.
// directionalRequested is staticShadows>0 (provider && WorldShadows && ShadowStrength), so WorldShadows=0 alone does
// not bring the stock term back, as on D3D9.
inline bool hideOriginalTerrainShadows(const AoSettings& s,bool ownsDirectional){
    NorthlightQuality::Settings q{};
    q.shadowProvider=s.shadow.provider;
    q.disableOriginalTerrainShadows=s.shadow.disableOriginalTerrain;
    return !NorthlightQuality::showOriginalTerrainShadows(q,s.staticShadows>0,ownsDirectional);
}
} // namespace nlvk
