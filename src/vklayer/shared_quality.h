#pragma once

#include "vklayer_logic.h"
#include "../core/quality_settings.h"
#include "../core/gpu_budget.h"
#include "../core/replay_worker_budget.h"

namespace nlvk {
// GpuBudgetMs level -> atmosphere volume register c[7].w (AtmosphereVolume.frag: 40 selects 40 march steps, anything else 48).
inline float fogStepsRegister(unsigned level){return float(NorthlightGpuBudget::fogSteps(level));}
// GpuBudgetMs level -> whether the imported-fog froxel atlas keeps its history (the froxel analogue of fogSteps: level 3 builds the atlas every frame without reprojecting).
inline bool fogFroxelHistory(unsigned level){return NorthlightGpuBudget::fogSteps(level)==NorthlightGpuBudget::fogSteps(0);}
// The water.ini [Water] controls the gated Tideglass switches need (defaults: settings_schema.h).
struct SharedWater {bool underwater=true,lava=true,screenReflections=true;
    bool enable=true,surface=true,slime=true,ripples=true;float puddles=1.f;
    bool reflectionScenery=true,reflectedActors=true,underwaterScenery=true;};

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
    s.radius=NorthlightEffectRegisters::contactRadius(q.aoRadius);
    s.strength=active&&q.contactAO?NorthlightEffectRegisters::contactStrength(q.aoStrength):0.f;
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
    s.pointLightFogScatter=q.pointLightFogScatter;
    s.godrays=worldFog&&q.godrays;
    s.rainFog=weather?q.rainFog:0;
    s.nightBrightness=active?q.nightBrightness:0;
    s.weather=weather;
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
    const bool screenWeather=on(Family::ScreenWeather)&&q.weather;
    s.rainDropSize=screenWeather?q.rainDropSize*.01f:1.f;
    s.snowFlakeSize=screenWeather?q.snowFlakeSize*.01f:1.f;
    s.menuWeatherPerformance=q.preset==NorthlightQuality::Preset::Performance;
    // Gated: Fog
    s.fogParity=on(Family::Fog);
    s.regionalFog=s.fogParity&&q.worldFog;
    s.spellClasses=s.fogParity?q.spellLayerClasses:15;
    s.spellTrace=s.fogParity?q.spellTrace:0;
    // Gated: Sky
    s.skyParity=on(Family::Sky);
    s.skyClouds=on(Family::Sky)&&NorthlightQuality::visibleSkyClouds(q);
    s.skyCloudCoverage=q.skyCloudCoverage;
    s.skyCloudVolume=s.skyClouds;
    s.celestialEffects=on(Family::Sky)&&q.celestialEffects;
    s.foreverCelestial=on(Family::Sky)&&NorthlightQuality::foreverCelestial(q);
    s.aurora=on(Family::Sky)?q.auroraStrength:0;
    // Gated: Shadows
    const bool shadows=on(Family::Shadows);
    s.staticShadows=shadows&&NorthlightQuality::directionalShadowWork(q)?q.shadowStrength:0;
    s.staticShadowSoftness=shadows?q.shadowSoftness:50;
    s.contactShadows=shadows&&NorthlightQuality::contactShadowWork(q);
    s.staticShadowContactRadius=shadows?q.shadowContactRadius:100;
    s.staticShadowFar=true;
    // Retain the user's actor policy for blob replacement. A frame's
    // actual directional coverage is decided at submission.
    s.actorShadows=shadows&&q.shadowProvider&&q.worldShadows&&q.actorShadows;
    s.shadow=AoSettings::ShadowSettings{};
    if(shadows){
        auto& d=s.shadow;
        d.provider=q.shadowProvider!=0;
        d.soft=q.softShadows!=0;
        d.directionSteps=q.shadowDirectionSteps;
        d.cacheSlices=q.staticCacheSlices;
        d.farInterval=q.farShadowInterval;
        d.nearInterval=q.nearShadowInterval;
        d.resolution=q.worldShadowResolution;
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
    // Gated: Lights, Gi
    const bool lights=on(Family::Lights)&&q.localLights&&q.localLightLimit;
    s.shimmer=NorthlightHeat::options(q,on(Family::Lights),on(Family::Tideglass));
    const auto budget=NorthlightJobs::hostWorkerBudget(q);
    s.lights=AoSettings::LightSettings{};
    if(lights){
        auto& d=s.lights;
        d.on=true;
        d.limit=q.localLightLimit;
        d.equipment=q.equipmentLights!=0;
        d.attachedShadows=q.attachedLightShadows!=0;
        d.attachedInner=q.attachedShadowInner;
        d.pointShadows=NorthlightQuality::localShadowWork(q);
        d.shadowLimit=NorthlightQuality::localShadowLimit(q);
        d.shadowDistance=q.pointShadowDistance;
        d.refreshMs=q.pointShadowRefreshMs;
        d.facesPerFrame=q.pointShadowFacesPerFrame;
        d.adaptiveRefresh=q.pointShadowAdaptiveRefresh!=0;
        d.refreshCpuMs=q.shadowRefreshCpuMs;
        if(d.pointShadows)d.casterWorkers=budget.replayWorkers;
    }
    s.lampActorShadows=shadows&&s.lights.pointShadows&&q.actorShadows;
    s.grassShadows=s.replayShadowCasters()&&NorthlightQuality::grassShadowWork(q,shadows);
    // Lamp fog also needs the Fog family (a lamp-fog look must not ship before Fog is accepted).
    s.catalogueFog=lights&&worldFog&&on(Family::Fog);
    s.equipmentFog=lights&&worldFog&&q.equipmentLights&&on(Family::Fog);
    s.gi=AoSettings::GiSettings{};
    if(on(Family::Gi)&&q.gi&&q.giStrength){
        auto& d=s.gi;
        d.on=true;
        d.strength=q.giStrength;
        d.rays=q.giRays;
        d.bounces=q.giBounces;
        d.fastBvh=q.giFastBVH!=0;
        d.distance=q.giDistance;
        d.chunkRadius=q.giChunkRadius;
        d.moveStep=q.giProbeMoveStep;
        d.ahead=q.giProbeAhead;
        d.threads=budget.solverThreads;
        d.geometryBuildLanes=budget.geometryBuildLanes;
        d.brightness=q.giBrightness;
        d.prelitMix=q.giPrelitMix;
        d.roomLightRetention=q.giRoomLightRetention;
        d.dynamicProbes=q.giDynamicProbes!=0;
        d.preserveRigidRoomLight=q.giPreserveRigidRoomLight!=0;
    }
    // Gated: Materials
    s.wmoCavity=on(Family::Materials)&&q.autoCavity;
    s.materials=on(Family::Materials)&&(q.autoBump||NorthlightQuality::treeLighting(q))?
        std::make_shared<const NorthlightQuality::Settings>(q):nullptr;
    // Gated: Tideglass
    const bool tg=on(Family::Tideglass)&&w.enable;
    s.tideglassSurface=tg&&w.surface;
    s.tideglassSlime=tg&&w.slime;
    s.tideglassRipples=tg&&w.ripples;
    s.tideglassGround=tg&&w.puddles>0;
    s.tideglassWetness=tg;
    const bool reflections=s.tideglassSurface&&w.screenReflections;   // off: the surface still reflects the sky
    s.tideglassReflections=reflections;
    s.tideglassStaticMirror=reflections&&w.reflectionScenery;
    s.tideglassActorMirror=s.tideglassStaticMirror&&w.reflectedActors;
    s.tideglassSlimeReflections=s.tideglassSlime&&w.screenReflections;
    s.tideglassSlimeMirror=s.tideglassSlimeReflections&&w.reflectionScenery;
    s.tideglassUnderwater=tg&&w.underwater;
    s.tideglassWakes=s.tideglassSurface||s.tideglassUnderwater;
    // Only the owned world has scenery below the surface, as on D3D9.
    s.tideglassUnderwaterScenery=(s.tideglassUnderwater||s.tideglassSlime)&&w.underwaterScenery&&w.reflectionScenery&&w.reflectedActors;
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
