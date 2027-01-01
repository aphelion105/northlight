#pragma once
// User quality settings (northlight-quality.ini), read once at startup. Portable:
// no device or Win32 calls. Quality (and a missing/empty file) is exactly the
// 0.3.136 behaviour; every other value only removes optional CPU/GPU work,
// except the picture-only keys (GIStrength, HorizonHaze*).
#include <algorithm>
#include <cctype>
#include <array>
#include <cstdlib>
#include <istream>
#include <sstream>
#include <string>
#include <vector>

namespace NorthlightQuality {
enum class Preset { Quality, Balanced, Performance };
#ifdef NORTHLIGHT_OVERLAY_VULKAN
inline constexpr unsigned DefaultLocalLights=128,MaxLocalLights=256,DefaultPointShadowDistance=70;
#else
inline constexpr unsigned DefaultLocalLights=64,MaxLocalLights=128,DefaultPointShadowDistance=48;
#endif
struct Settings {
    Preset preset=Preset::Quality;
    unsigned effects=1,worldShadows=1,worldFog=1,localLights=1;
    unsigned minSkinnedTriangles=0,captureBudgetMiB=32,actorShadowBudgetMiB=0;
    unsigned farShadowInterval=4,nearShadowInterval=1,localLightLimit=DefaultLocalLights,pointShadows=1,pointShadowLimit=64,pointShadowRefreshMs=0,shadowDirectionSteps=2048;
    // Camera distance to the light's influence sphere, in yards.
    unsigned pointShadowDistance=DefaultPointShadowDistance;
    unsigned pointShadowAdaptiveRefresh=0;
    // AttachedLightShadows: 1 = held/attached native M2 lights (an NPC's torch, weapon glows) may take a point
    // shadow cube like world fixtures; 0 = fixtures only, as before. AttachedShadowInner: casters closer than this many
    // hundredths of a yard to such a light are skipped, so the holder's hand and the torch shaft do not shadow the scene.
    unsigned attachedLightShadows=0,attachedShadowInner=40;
    unsigned shadowRefreshCpuMs=3;
    // Where each value in Keys order came from: 'd' code default (Quality), 'p' Balanced/Performance
    // preset, 'l' legacy shadow-experiment.ini, 'f' northlight-quality.ini key. Not part of ==.
    // 0.3.138 GI: worker probe solve (rays, bounces, request step), actor/dynamic probes, solver threads.
    unsigned gi=1,giRays=64,giBounces=3,giProbeMoveStep=8,giDynamicProbes=1,giThreads=1,giFastBVH=1,giRayQuery=0;
    // 60 retains the legacy half blend; 120 replaces native ambient, 240 doubles the correction.
    unsigned giStrength=120,giPrelitMix=100,auroraStrength=100;
    unsigned giPreserveRigidRoomLight=1,giRoomLightRetention=20;
    unsigned celestialStyle=0; // 0 = native placement/size; 1 = Forever orbit and size curves.
    unsigned celestialEffects=1,godrays=1; // Sky replacement and directional fog scattering have independent owners.
    unsigned skyClouds=0,skyCloudCoverage=32;
    unsigned treeCanopy=1,treeCrown=1;
    int giBrightness=0; // Signed percent of measured indirect radiance; -100 = none, +100 = double.
    // 0.3.141: shadow fate tracker (diagnostic log only; never changes the image).
    // Diagnostics=0: periodic logs, diagnostic counters and pure measurement off
    // (diagnostics_switch.h); it also forces the fate tracker off.
    unsigned shadowFateDiagnostics=0,diagnostics=0,qaSceneCapture=0;
    // 0.3.149 render-thread instrumentation (render_thread_probe.h), never a rendering decision.
    // RenderProfile=1 (needs Diagnostics=1): profiler sampler, per-frame times, replay loop split,
    // call counts. DiagReplayProbe=1 (needs RenderProfile): the sun near replays issued again into
    // a private target in alternating windows (world_replay_probe.inl). Both 0: the 0.3.148 paths.
    unsigned renderProfile=0,diagReplayProbe=0;
    // ActorShadowRadius: characters/creatures farther than this many yards from the
    // player cast no shadow (actor_shadow_selection.h Radius). 0 = no limit (0.3.144).
    unsigned actorShadowRadius=40;
    // 0.3.151 spike spreading. PointShadowFacesPerFrame: lamp cube faces refreshed per frame
    // (6 = all six in one frame, 0.3.150). StaticCacheSlices: a sun/moon static cache rect
    // redraw is spread over this many frames (1 = one frame, 0.3.150).
    unsigned pointShadowFacesPerFrame=6,staticCacheSlices=1;
    // 0.3.153 GIDistance: yards of solved GI around the probe window centre; snaps down
    // to 36,44,..,156 (giProbeGrid). 52 = the 0.3.151 14-cell window and 16^3 atlas.
    unsigned giDistance=76,giChunkRadius=1;
    // 0.3.153 GIProbeAhead: yards the probe window centre moves ahead of the eye along the
    // horizontal view direction; geometry, fog and everything else stay on the eye. 0 = eye.
    unsigned giProbeAhead=0;
    // Horizon haze (picture only, horizon_haze.h). HorizonHaze: strength in percent,
    // 50 = optical depth .7, 0 = the 0.3.153 image. HorizonHazeStart: % of the game's fog end
    // where terrain haze begins. HorizonHazeBand: degrees the sky band climbs. HorizonHazeTerrain
    // 0 = sky band only.
    unsigned horizonHaze=50,horizonHazeStart=75,horizonHazeBand=6,horizonHazeTerrain=1;
    // 0.3.158 ActorShadows: 0 = static mod shadows only (terrain, world-cache models): no replay
    // (character, creature, server object) shadows, and model capture runs only for GI actor
    // packets (0.3.193: the game's blob shadows show with both values). Forces the replay-derived
    // keys off (effective()).
    unsigned actorShadows=1;
    // Native detail-doodad casters (Quality only). Read once with the other quality
    // keys; requires ActorShadows and the shadows toggle. Receiver census is independent.
    unsigned grassShadows=1;
    // 0.3.187 FrameDrawGates: 1 = the draw hooks skip the sky, blob and terrain shadow work in frames
    // where its per-frame preconditions are off (draw_gates.h); 0 = the 0.3.184 per-draw work. Same image.
    unsigned frameDrawGates=1;
    // 0.3.190 ShadowPivotCorrection: 1 = the cascade pivot's distance follows a camera zoom or collision snap and
    // the player's own position (shadow_pivot.h); 0 = the orbit estimate alone, as before 0.3.190.
    unsigned shadowPivotCorrection=1;
    // 0.3.192 CommandStream: 1 = the game thread records every D3D9 call into a bounded queue and a replay thread runs
    // the renderer (src/stream/); 0 = the direct path, bit-identical to 0.3.191. Read before the device exists
    // (stream_hooks.h commandStreamRequested), so it is a creation-time key.
    unsigned commandStream=1;
    // 0.3.193 BlobShadowStrength: how strongly the game's own round blob shadow under characters shows while the mod draws
    // actor shadows: 100 = the game's texture unchanged (no filter work), 0 = hidden, 1..99 = drawn with a lighter texture.
    unsigned blobShadowStrength=50;
    // Independent visibility of the native round ground decal; detailed shadows are unchanged.
    unsigned blobShadows=1;
    // Suppress the original baked/client terrain shadow term; Northlight shadows are independent.
    unsigned disableOriginalTerrainShadows=1;
    unsigned shadowProvider=1; // 0: native directional shadows; 1: Northlight cascades.
    // Weather 1 = Northlight's effects follow detected rain, snow and sand; 0 = nothing reacts.
    // RainFog 0..2 scales the haze/fog/shafts/sun/shadow/GI/lamp couplings (1 = the tuned look).
    unsigned weather=1,rainFog=1;
    unsigned rainLens=1,snowLens=1,rainLensStrength=60,snowLensStrength=60;
    unsigned rainDropSize=100,snowFlakeSize=100,rainLensSize=100,snowLensSize=100;
    unsigned rainRivulets=1,snowFrost=1,snowFrostStrength=70,sandLens=1,sandLensStrength=60,sandLensSize=100;
    unsigned weatherWindDirection=360,weatherWindStrength=100,weatherCameraMotion=1;
    // 0.3.199 (fog clouds): FogClouds 1 = low fog banks that drift with the wind (own half-resolution raymarch pass, sky/fog_clouds.h);
    // 0 = none. FogCloudDensity 0..200 percent scales how much of the ground they cover (100 = the tuned look; thicker and faster in rain).
    unsigned fogClouds=1,fogCloudDensity=100;
    unsigned pointLightFogScatter=100;
    // 0.3.199: the fog's temporal accumulation and the rain's alpha blend (with the rain-only mist skip) are always on (game-tested; no keys).
    // 0.3.200 (gpu budget): GpuBudgetMs 0 = off (the full image, no GPU timing); 1..20 = Northlight's own GPU time per frame (measured, read back a few
    // frames late) is kept near this many ms by lighter fog clouds, fog and lamps while it is over (gpu_budget.h); under it the image is the full one.
    unsigned gpuBudgetMs=4;
    // task 45 (cpu budget): ActorShadowCpuMs 0 = off; 1..20 = Northlight's own CPU ms per frame on the renderer thread (the effects span) is kept near
    // this by a smaller actor shadow radius (30, 20, 12 yards, capped by ActorShadowRadius) while it is over and the frame is not GPU-bound (gpu_budget.h).
    unsigned actorShadowCpuMs=3;
    // 0.3.200 (pipeline): StreamFramesAhead 1..3 = how many frames the game thread may record ahead of the replay thread (CommandStream=1): Present
    // waits for the Present that many frames back. 1 = the 0.3.199 behaviour. Read with CommandStream before the device exists (creation-time key).
    unsigned streamFramesAhead=2;
    // 0.3.200 (jobs): ReplayJobs 1 = the renderer thread hands its D3D-free per-frame CPU work (local light selection and scissor rects,
    // fog clouds and the veil's fog samples, terrain shadow candidates, the later cascades' replay culling) to a small worker pool and
    // joins each result right before the D3D calls that need it (core/job_system.h); the same code, the same results. 0 = all of it
    // inline on the renderer thread, exactly as before.
    unsigned replayJobs=1;
    // 0.3.200 (frame skip): StreamFrameSkip 1 = when the replay thread is two complete frames behind (CommandStream=1), it replays the older frame without
    // its draws and Present (state and resources still applied; frames that render to textures, issue occlusion queries or copy the back buffer are always
    // drawn), so the game thread does not wait for it; 0 = every frame is drawn. Creation-time key, read with CommandStream.
    unsigned streamFrameSkip=1;
    // 0.3.201 (task 18) ContactAO: 1 = the screen-space contact AO (AO pass and its AOBlur denoise) runs; 0 = neither runs (bloom stays, no contact shading in creases and corners).
    // Creation-time key (the renderer reads it once with the device).
    unsigned contactAO=1;
    unsigned aoMethod=5,aoQuality=0,aoStrength=100,aoRadius=200; // Live AO method/quality, percent, hundredths of a yard.
    unsigned autoBump=1,autoBumpStrength=75,autoBumpDistance=48,autoBumpTerrain=3,autoBumpWalls=3,autoBumpGrass=3;
    unsigned autoParallaxDepth=100,autoParallaxDistance=20,autoParallaxSteps=16;
    unsigned autoParallaxShadows=1,autoParallaxShadowStrength=70,autoParallaxShadowSteps=8,autoCavity=1,autoCavityStrength=35;
    unsigned autoMaterialOcclusionDistance=8;
    // NightBrightness (0..100): how much of the art layer's darker night ambient is given back, as added light; 0 = Northlight's night, 100 = the original game's night ambient (shadows stay); default 50. Ramped by the sun below the horizon.
    unsigned nightBrightness=50;
    // 0.3.209 (task 29) ActorShadowDetail: 1 = a dedicated 4x finer shadow map around the player holds the moving casters (characters, mounts) and a
    // contact-hardening soft filter pass reads it (sharp at the feet, softer further from the caster); 0 = the 0.3.207 shadows (near cascade, 5x5 tent). ActorShadows=0 disables it too.
    unsigned actorShadowDetail=1;
    unsigned contactShadows=1;
    unsigned shadowStrength=125,shadowSoftness=50,shadowContactRadius=100;
    unsigned softShadows=1; // PCSS filtering only; does not change caster capture or shadow-map updates.
    // task 34 SpellLayer: 1 = translucent M2 draws without a depth write (particles, ribbons, spell batches, projected ground effects) are deferred and
    // drawn right after the world effects, so fog, haze, shadow and AO act on the world behind them and not on them; 0 = the old path (no classification).
    // SpellLayerClasses: bit mask of the blends deferred (1 additive, 2 alpha, 4 modulate/mod2x, 8 other). SpellTrace: frames of the SPELLTRACE draw-order log
    // (diagnostic, 0 = off). Creation-time keys (the renderer reads them once with the device). SpellLayerClasses and SpellTrace are developer/diagnostic keys: still parsed and
    // logged on the QUALITY line, intentionally NOT in the player docs (README.md, README.txt, northlight-quality.ini).
    unsigned spellLayer=1,spellLayerClasses=15,spellTrace=0,spellFog=1; // SpellFog: 1 = replayed spell draws get Northlight's fog through the game's own fog constants (a creation-time key; 0 = the recorded values unchanged)
    // 0.3.212 (task 32) NameMask: 1 = floating unit names (world text) mark a stencil bit and WorldComposite leaves the marked pixels as the game drew them, so relight, shadows, AO, bloom and fog do not darken
    // them; 0 = off, exactly the game's path before 0.3.212 (no marks, no stencil clears, no composite stencil test).
    // NameMaskDebug: 1 = the marked pixels are drawn 50 percent magenta over the finished effects. Creation-time keys.
    unsigned nameMask=1;
    unsigned nameMaskDebug=0;
    // task 42 MemMap: 1 = the MEMMAP address-space snapshots (backend-loaded, pre-create, create, baseline-frame300, world-entry,
    // memory-deferred, periodic, destroy-begin/end; address_space_snapshot.h) run; 0 = none: no walks, no log lines, no queued work.
    // Read before the device exists (memory_switches.h).
    unsigned memMap=0;
    // StreamOcclusionLocal: 1 = with CommandStream, GetData(FLUSH) on the game's occlusion query (sun/moon glare) is answered from the latest result without waiting for the renderer thread; 0 = always wait (as before). Creation-time key.
    unsigned streamOcclusionLocal=1;
    // Experimental bridge: native M2 point lights, never guessed from an additive draw.
    unsigned equipmentLights=1;
    // DepthFuncAware: 1 = a draw counts as depth tested only with ZENABLE on and ZFUNC not ALWAYS (the client never turns ZENABLE off: its "depth test off" is ZFUNC ALWAYS), so the spell layer holds back (Order hazard) draws that ignore depth
    // and the UI-boundary fallback requires the UI's ZFUNC ALWAYS; 0 = ZENABLE only, as before. Creation-time key.
    unsigned depthFuncAware=1;
    // WeatherMemory: 1 = the game's own weather state (kind incl. sand, intensity), read from memory, drives the weather effects on frames where the world drew a sky-band draw (the client skips weather
    // while the viewer is inside a building); 0 = the texture/draw detector only, as before.
    unsigned weatherMemory=1;
    unsigned autoDisplacementStrength=100,autoDisplacementDistance=16,autoDisplacementDetail=4;
    unsigned autoBumpModelMinPixels=0;
    unsigned autoBumpModels=3,autoModelDisplacementStrength=25,autoModelDisplacementDistance=8,autoModelDisplacementDetail=2;
    unsigned autoHeightPolarity=0,autoHeightDetails=75,autoHeightBalance=50;
    unsigned autoNormalFilter=1;
    unsigned coldLampBounds=0;
    unsigned modelNormalSampleGrid=0;
    unsigned heatShimmerCampfires=1,heatShimmerForges=1,heatShimmerBonfires=1,heatShimmerBurningScenery=1;
    unsigned heatShimmerVolcanic=1,heatShimmerBraziers=1,heatShimmerLava=1;
    unsigned worldShadowResolution=1024;
    char origin[151]={'d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d','d'};
};
struct Key {
    const char* name;unsigned Settings::*field=nullptr;int Settings::*signedField=nullptr;
    int low,high;std::array<int,3> preset;
    constexpr Key(const char* n,unsigned Settings::*f,int lo,int hi,std::array<int,3> p):name(n),field(f),low(lo),high(hi),preset(p){}
    constexpr Key(const char* n,int Settings::*f,int lo,int hi,std::array<int,3> p):name(n),signedField(f),low(lo),high(hi),preset(p){}
    int get(const Settings& s)const{return signedField?s.*signedField:int(s.*field);}
    void set(Settings& s,int v)const{if(signedField)s.*signedField=v;else s.*field=unsigned(v);}
};
// preset[] = Quality, Balanced, Performance. Quality must equal Settings{}.
inline const Key Keys[]={
    {"MinSkinnedTriangles",&Settings::minSkinnedTriangles,0,500,{0,0,180}},
    {"CaptureBudgetMiB",&Settings::captureBudgetMiB,1,32,{32,32,32}},
    {"ActorShadowBudgetMiB",&Settings::actorShadowBudgetMiB,0,32,{0,16,8}},
    {"FarShadowInterval",&Settings::farShadowInterval,1,16,{4,5,6}},
    {"NearShadowInterval",&Settings::nearShadowInterval,1,16,{1,2,2}},
    {"LocalLightLimit",&Settings::localLightLimit,0,MaxLocalLights,{DefaultLocalLights,40,24}},
    {"PointShadows",&Settings::pointShadows,0,1,{1,1,1}},
    {"PointShadowRefreshMs",&Settings::pointShadowRefreshMs,0,100,{0,33,66}},
    {"ShadowDirectionSteps",&Settings::shadowDirectionSteps,256,2048,{2048,2048,2048}},
    {"GI",&Settings::gi,0,1,{1,1,1}},
    {"GIRays",&Settings::giRays,16,64,{64,48,32}},
    {"GIBounces",&Settings::giBounces,1,3,{3,3,2}},
    {"GIProbeMoveStep",&Settings::giProbeMoveStep,8,16,{8,8,16}},
    {"GIDynamicProbes",&Settings::giDynamicProbes,0,1,{1,0,0}},
    {"GIThreads",&Settings::giThreads,1,4,{1,1,1}},
    {"GIFastBVH",&Settings::giFastBVH,0,1,{1,1,1}},
    {"GIStrength",&Settings::giStrength,0,240,{120,120,120}},
    {"ShadowFateDiagnostics",&Settings::shadowFateDiagnostics,0,1,{0,0,0}},
    {"Diagnostics",&Settings::diagnostics,0,1,{0,0,0}},
    {"RenderProfile",&Settings::renderProfile,0,1,{0,0,0}},
    {"DiagReplayProbe",&Settings::diagReplayProbe,0,1,{0,0,0}},
    {"ActorShadowRadius",&Settings::actorShadowRadius,0,200,{40,35,20}},
    {"PointShadowFacesPerFrame",&Settings::pointShadowFacesPerFrame,1,6,{6,6,6}},
    {"StaticCacheSlices",&Settings::staticCacheSlices,1,4,{1,1,1}},
    {"GIDistance",&Settings::giDistance,36,156,{76,52,36}},
    {"GIProbeAhead",&Settings::giProbeAhead,0,48,{0,0,0}},
    {"HorizonHaze",&Settings::horizonHaze,0,100,{50,50,50}},
    {"HorizonHazeStart",&Settings::horizonHazeStart,50,95,{75,75,75}},
    {"HorizonHazeBand",&Settings::horizonHazeBand,2,15,{6,6,6}},
    {"HorizonHazeTerrain",&Settings::horizonHazeTerrain,0,1,{1,1,1}},
    {"ActorShadows",&Settings::actorShadows,0,1,{1,1,1}},
    {"FrameDrawGates",&Settings::frameDrawGates,0,1,{1,1,1}},
    {"ShadowPivotCorrection",&Settings::shadowPivotCorrection,0,1,{1,1,1}},
    {"CommandStream",&Settings::commandStream,0,1,{1,1,1}},
    {"BlobShadowStrength",&Settings::blobShadowStrength,0,100,{50,50,50}},
    {"Weather",&Settings::weather,0,1,{1,1,1}},
    {"RainFog",&Settings::rainFog,0,2,{1,1,1}},
    {"FogClouds",&Settings::fogClouds,0,1,{1,1,0}},
    {"FogCloudDensity",&Settings::fogCloudDensity,0,200,{100,75,50}},
    {"GpuBudgetMs",&Settings::gpuBudgetMs,0,20,{4,3,2}},
    {"StreamFramesAhead",&Settings::streamFramesAhead,1,3,{2,2,2}}, /* 0.3.200 (pipeline) */
    {"ReplayJobs",&Settings::replayJobs,0,1,{1,1,1}},
    {"StreamFrameSkip",&Settings::streamFrameSkip,0,1,{1,1,1}}, /* 0.3.200 (frame skip) */
    {"ContactAO",&Settings::contactAO,0,1,{1,1,1}}, /* 0.3.201 (task 18) */
    {"NightBrightness",&Settings::nightBrightness,0,100,{50,50,50}}, /* task 23 (night brightness) */
    {"ActorShadowDetail",&Settings::actorShadowDetail,0,1,{1,1,0}}, /* 0.3.209 (task 29) */
    {"SpellLayer",&Settings::spellLayer,0,1,{1,1,1}}, /* task 34 */
    {"SpellLayerClasses",&Settings::spellLayerClasses,1,15,{15,15,15}},
    {"SpellTrace",&Settings::spellTrace,0,16,{0,0,0}},
    {"SpellFog",&Settings::spellFog,0,1,{1,1,0}},
    {"NameMask",&Settings::nameMask,0,1,{1,1,1}}, /* 0.3.212 (task 32) */
    {"NameMaskDebug",&Settings::nameMaskDebug,0,1,{0,0,0}}, /* 0.3.212 (task 32) */
    {"MemMap",&Settings::memMap,0,1,{0,0,0}}, /* task 42 */
    {"StreamOcclusionLocal",&Settings::streamOcclusionLocal,0,1,{1,1,1}},
    {"DepthFuncAware",&Settings::depthFuncAware,0,1,{1,1,1}},
    {"WeatherMemory",&Settings::weatherMemory,0,1,{1,1,1}},
    {"ActorShadowCpuMs",&Settings::actorShadowCpuMs,0,20,{3,3,2}}, /* task 45 */
    {"GrassShadows",&Settings::grassShadows,0,1,{1,0,0}},
    {"EquipmentLights",&Settings::equipmentLights,0,1,{1,0,0}},
    {"CelestialStyle",&Settings::celestialStyle,0,1,{0,0,0}},
    {"AOMethod",&Settings::aoMethod,0,5,{5,2,0}},
    {"AOStrength",&Settings::aoStrength,0,200,{100,100,100}},
    {"AORadius",&Settings::aoRadius,10,1000,{200,200,200}},
    {"PointShadowLimit",&Settings::pointShadowLimit,1,128,{64,40,16}},
    {"AutoBump",&Settings::autoBump,0,1,{1,1,0}},
    {"AutoBumpStrength",&Settings::autoBumpStrength,0,150,{75,60,40}},
    {"AutoBumpDistance",&Settings::autoBumpDistance,8,96,{48,36,24}},
    {"AutoBumpTerrain",&Settings::autoBumpTerrain,0,3,{3,2,0}},
    {"AutoBumpWalls",&Settings::autoBumpWalls,0,3,{3,2,0}},
    {"AutoBumpGrass",&Settings::autoBumpGrass,0,3,{3,2,0}},
    {"AutoParallaxDepth",&Settings::autoParallaxDepth,0,200,{100,75,50}},
    {"AutoParallaxDistance",&Settings::autoParallaxDistance,4,32,{20,12,8}},
    {"AutoParallaxSteps",&Settings::autoParallaxSteps,8,32,{16,12,8}},
    {"AutoDisplacementStrength",&Settings::autoDisplacementStrength,0,1000,{100,75,50}},
    {"AutoDisplacementDistance",&Settings::autoDisplacementDistance,4,24,{16,8,6}},
    {"AutoDisplacementDetail",&Settings::autoDisplacementDetail,1,5,{4,3,2}},
    {"AutoBumpModels",&Settings::autoBumpModels,0,3,{3,2,0}},
    {"AutoBumpModelMinPixels",&Settings::autoBumpModelMinPixels,0,256,{0,0,0}},
    {"AutoModelDisplacementStrength",&Settings::autoModelDisplacementStrength,0,100,{25,15,10}},
    {"AutoModelDisplacementDistance",&Settings::autoModelDisplacementDistance,2,16,{8,6,4}},
    {"AutoModelDisplacementDetail",&Settings::autoModelDisplacementDetail,1,4,{2,2,1}},
    {"AutoHeightPolarity",&Settings::autoHeightPolarity,0,2,{0,0,0}},
    {"AutoHeightDetails",&Settings::autoHeightDetails,0,100,{75,60,45}},
    {"AutoHeightBalance",&Settings::autoHeightBalance,0,100,{50,50,50}},
    {"AutoNormalFilter",&Settings::autoNormalFilter,0,1,{1,1,1}},
    {"AutoParallaxShadows",&Settings::autoParallaxShadows,0,1,{1,0,0}},
    {"AutoParallaxShadowStrength",&Settings::autoParallaxShadowStrength,0,100,{70,60,50}},
    {"AutoParallaxShadowSteps",&Settings::autoParallaxShadowSteps,4,16,{8,6,4}},
    {"AutoCavity",&Settings::autoCavity,0,1,{1,1,0}},
    {"AutoCavityStrength",&Settings::autoCavityStrength,0,100,{35,30,25}},
    {"AutoMaterialOcclusionDistance",&Settings::autoMaterialOcclusionDistance,2,16,{8,6,4}},
    {"AOQuality",&Settings::aoQuality,0,2,{0,1,2}},
    {"BlobShadows",&Settings::blobShadows,0,1,{1,1,1}},
    {"RainLens",&Settings::rainLens,0,1,{1,1,0}},
    {"SnowLens",&Settings::snowLens,0,1,{1,1,0}},
    {"RainLensStrength",&Settings::rainLensStrength,0,100,{60,60,60}},
    {"SnowLensStrength",&Settings::snowLensStrength,0,100,{60,60,60}},
    {"RainDropSize",&Settings::rainDropSize,25,300,{100,100,100}},
    {"SnowFlakeSize",&Settings::snowFlakeSize,25,300,{100,100,100}},
    {"RainLensSize",&Settings::rainLensSize,25,300,{100,100,100}},
    {"SnowLensSize",&Settings::snowLensSize,25,300,{100,100,100}},
    {"RainRivulets",&Settings::rainRivulets,0,1,{1,1,0}},
    {"SnowFrost",&Settings::snowFrost,0,1,{1,1,0}},
    {"SnowFrostStrength",&Settings::snowFrostStrength,0,100,{70,70,70}},
    {"SandLens",&Settings::sandLens,0,1,{1,1,0}},
    {"SandLensStrength",&Settings::sandLensStrength,0,100,{60,60,60}},
    {"SandLensSize",&Settings::sandLensSize,25,300,{100,100,100}},
    {"WeatherWindDirection",&Settings::weatherWindDirection,0,360,{360,360,360}},
    {"WeatherWindStrength",&Settings::weatherWindStrength,0,300,{100,100,100}},
    {"WeatherCameraMotion",&Settings::weatherCameraMotion,0,1,{1,1,0}},
    {"PointShadowDistance",&Settings::pointShadowDistance,8,192,{DefaultPointShadowDistance,36,24}},
    {"PointShadowAdaptiveRefresh",&Settings::pointShadowAdaptiveRefresh,0,1,{0,0,0}},
    {"AttachedLightShadows",&Settings::attachedLightShadows,0,1,{0,0,0}},
    {"AttachedShadowInner",&Settings::attachedShadowInner,0,200,{40,40,40}},
    {"SoftShadows",&Settings::softShadows,0,1,{1,1,0}},
    {"ShadowStrength",&Settings::shadowStrength,0,200,{125,125,125}},
    {"ShadowSoftness",&Settings::shadowSoftness,0,200,{50,50,50}},
    {"ShadowContactRadius",&Settings::shadowContactRadius,50,250,{100,100,100}},
    {"Effects",&Settings::effects,0,1,{1,1,1}},
    {"WorldShadows",&Settings::worldShadows,0,1,{1,1,1}},
    {"WorldFog",&Settings::worldFog,0,1,{1,1,1}},
    {"LocalLights",&Settings::localLights,0,1,{1,1,1}},
    {"DisableOriginalTerrainShadows",&Settings::disableOriginalTerrainShadows,0,1,{1,1,1}},
    {"ShadowProvider",&Settings::shadowProvider,0,1,{1,1,1}},
    {"GIBrightness",&Settings::giBrightness,-100,200,{0,0,0}},
    {"AuroraStrength",&Settings::auroraStrength,0,200,{100,100,100}},
    {"GIChunkRadius",&Settings::giChunkRadius,1,3,{1,1,1}},
    {"GIPrelitMix",&Settings::giPrelitMix,0,100,{100,100,100}},
    {"GIRoomLightRetention",&Settings::giRoomLightRetention,0,100,{20,20,20}},
    {"GIPreserveRigidRoomLight",&Settings::giPreserveRigidRoomLight,0,1,{1,1,1}},
    {"CelestialEffects",&Settings::celestialEffects,0,1,{1,1,1}},
    {"SkyClouds",&Settings::skyClouds,0,1,{0,0,0}},
    {"SkyCloudCoverage",&Settings::skyCloudCoverage,0,100,{32,32,0}},
    {"Godrays",&Settings::godrays,0,1,{1,1,0}},
    {"TreeCanopy",&Settings::treeCanopy,0,1,{1,1,0}},
    {"TreeCrown",&Settings::treeCrown,0,1,{1,0,0}},
    {"ShadowRefreshCpuMs",&Settings::shadowRefreshCpuMs,0,20,{3,3,2}},
    {"ColdLampBounds",&Settings::coldLampBounds,0,1,{0,0,0}},
    {"ModelNormalSampleGrid",&Settings::modelNormalSampleGrid,0,1,{0,0,0}},
    {"QaSceneCapture",&Settings::qaSceneCapture,0,1,{0,0,0}},
    {"PointLightFogScatter",&Settings::pointLightFogScatter,0,200,{100,75,0}},
    {"ContactShadows",&Settings::contactShadows,0,1,{1,0,0}},
    {"HeatShimmerCampfires",&Settings::heatShimmerCampfires,0,1,{1,1,0}},
    {"HeatShimmerForges",&Settings::heatShimmerForges,0,1,{1,1,0}},
    {"HeatShimmerBonfires",&Settings::heatShimmerBonfires,0,1,{1,1,0}},
    {"HeatShimmerBurningScenery",&Settings::heatShimmerBurningScenery,0,1,{1,1,0}},
    {"HeatShimmerVolcanic",&Settings::heatShimmerVolcanic,0,1,{1,1,0}},
    {"HeatShimmerBraziers",&Settings::heatShimmerBraziers,0,1,{1,1,0}},
    {"HeatShimmerLava",&Settings::heatShimmerLava,0,1,{1,1,0}},
    {"WorldShadowResolution",&Settings::worldShadowResolution,512,4096,{1024,1024,1024}},
    {"GIRayQuery",&Settings::giRayQuery,0,1,{0,0,0}},
};
// Sky replacement is a consumer in its own right. Godrays need the fog medium.
// Presentation/HDR and the settings overlay remain available like F10.
// Keep accepting legacy INIs. SkyCloudCoverage still drives projected shadows.
inline constexpr bool visibleSkyClouds(const Settings&){return false;}
inline bool pipelineWork(const Settings& s){return s.effects&&(s.gi||s.worldShadows||s.worldFog||(s.localLights&&s.localLightLimit)||s.contactAO||s.autoBump||s.weather||s.celestialEffects||
    visibleSkyClouds(s)||s.nightBrightness||s.auroraStrength||s.heatShimmerBurningScenery||s.heatShimmerLava);}
inline bool foreverCelestial(const Settings& s){return s.celestialEffects&&s.celestialStyle;}
inline bool treeLighting(const Settings& s){
#if defined(_WIN32) && !defined(_WIN64)
    return foreverCelestial(s)&&(s.treeCanopy||s.treeCrown);
#else
    return s.celestialEffects&&(s.treeCanopy||s.treeCrown);
#endif
}
// ShadowProvider only selects the directional source. A held light or a
// street lamp can still cast a shadow in a scene with no directional map.
inline bool directionalShadowWork(const Settings& s){
    return s.effects&&s.worldShadows&&s.shadowProvider&&s.shadowStrength;
}
// Each backend also checks that a directional map is available for this frame.
inline bool contactShadowWork(const Settings& s){
    return directionalShadowWork(s)&&s.contactShadows;
}
inline bool showOriginalTerrainShadows(const Settings& s,bool directionalRequested,bool ownsDirectional){
    return !s.shadowProvider||!s.disableOriginalTerrainShadows||(directionalRequested&&!ownsDirectional);
}
inline unsigned localShadowLimit(const Settings& s){return std::min(s.localLightLimit,s.pointShadowLimit);}
inline bool localShadowWork(const Settings& s){
    return s.effects&&s.worldShadows&&s.localLights&&s.pointShadows&&localShadowLimit(s);
}
inline bool operator==(const Settings& a,const Settings& b){for(const auto& k:Keys)if(k.get(a)!=k.get(b))return false;return true;}
inline bool operator!=(const Settings& a,const Settings& b){return !(a==b);}
// Probe work actually requested: GI=0 also removes actor capture and dynamic probes.
inline bool giActorCapture(const Settings& s){return s.gi&&s.giDynamicProbes;}
// F8 can only hide GI; GI=0 keeps the pass off whatever F8 requests.
inline bool giPass(const Settings& s,bool requested){return requested&&s.gi;}
// Hidden or zero-weight transport has no probe/actor consumer. Retain its cache.
inline bool giWork(const Settings& s,bool requested){return giPass(s,requested)&&s.giStrength!=0;}
// Solver threads actually used: GIThreads, never more than cores-1 (the game
// thread keeps a core); 0 cores (unknown) means 1. 1 = the original serial loop.
inline unsigned giSolverThreads(const Settings& s,unsigned cores){
    if(!s.gi)return 0;const unsigned limit=cores>1?cores-1:1;return s.giThreads<limit?s.giThreads:limit;}
// Effective fate tracker: Diagnostics=0 wins over ShadowFateDiagnostics=1.
inline bool shadowFate(const Settings& s){return s.diagnostics&&s.shadowFateDiagnostics;}
// Effective 0.3.149 instrumentation: Diagnostics=0 wins; the probe needs RenderProfile.
inline bool renderProfile(const Settings& s){return s.diagnostics&&s.renderProfile;}
inline bool replayProbe(const Settings& s){return renderProfile(s)&&s.diagReplayProbe;}
// Horizontal probe window cells for GIDistance: d = 4N-4 with N even, snapped down
// (36..156 -> 10..40; 52 -> 14). The vertical extent stays 14 cells.
inline unsigned giProbeGrid(const Settings& s){
    const unsigned d=s.giDistance<36?36:s.giDistance>156?156:s.giDistance;return 2*((d+4)/8);}
// GI geometry coverage grows only when requested, under the existing build guards.
inline unsigned giChunkSide(const Settings& s){return 2*std::clamp(s.giChunkRadius,1u,3u)+1;}
inline float giGeometryRadius(const Settings& s){return 288.f*std::clamp(s.giChunkRadius,1u,3u);}
// Shader GI intensity (GridInfo.y): GIStrength=60 gives exactly the 0.3.141 constant 0.5.
inline float giIntensity(const Settings& s){return .5f*float(s.giStrength)/60.f;}
// 0.3.158 ActorShadows=0: keys that only act on replay (actor) shadows are forced to 0.
struct ForcedKey { const char* name; unsigned Settings::*field; };
inline const ForcedKey ActorShadowForced[]={
    {"ShadowFateDiagnostics",&Settings::shadowFateDiagnostics},{"DiagReplayProbe",&Settings::diagReplayProbe}};
// Keys of earlier versions that no longer exist: a line setting one is ignored with a
// "retired" note instead of "unknown key". The persistent casters (PersistentCasters,
// PersistentRigidProps): rigid_memory.h replaces the rigid-prop part.
struct RetiredKey { const char* name; const char* version; };
inline const RetiredKey Retired[]={{"PersistentCasters","0.3.172"},{"PersistentRigidProps","0.3.172"},
    {"Water","PR93 withdrawal"},{"WaterSSR","PR93 withdrawal"},{"WaterSSRResolution","PR93 withdrawal"},
    {"WaterSSRSteps","PR93 withdrawal"},{"WaterSSRDistance","PR93 withdrawal"},{"WaterSSRThickness","PR93 withdrawal"},
    {"WaterSSRRefineSteps","PR93 withdrawal"},{"WaterSSRStrength","PR93 withdrawal"},{"WaterRefraction","PR93 withdrawal"},
    {"WaterGlints","PR93 withdrawal"},{"WaterPointLights","PR93 withdrawal"}};
inline Settings effective(Settings s){if(!s.actorShadows)for(const auto& k:ActorShadowForced)s.*k.field=0;return s;}
// Names of the keys effective() turned off (requested non-zero), space separated; "none" if nothing.
inline std::string forcedOff(const Settings& requested){
    std::string out;const Settings e=effective(requested);
    for(const auto& k:ActorShadowForced)if(requested.*k.field&&!(e.*k.field)){if(!out.empty())out+=' ';out+=k.name;}
    return out.empty()?"none":out;}
// Replay shadow work actually requested: shadows on (F9) and ActorShadows=1.
inline bool actorShadowWork(const Settings& s,bool shadows){return shadows&&s.actorShadows&&(s.shadowProvider||(s.localLights&&s.localLightLimit&&s.pointShadows&&s.pointShadowLimit));}
inline bool grassShadowWork(const Settings& s,bool shadows){return s.grassShadows&&actorShadowWork(s,shadows);}
// 0.3.209 (task 29): the dedicated actor shadow map is drawn and read.
inline bool actorShadowMap(const Settings& s,bool shadows){return s.shadowProvider&&actorShadowWork(s,shadows)&&s.actorShadowDetail;}
inline const char* name(Preset p){return p==Preset::Balanced?"Balanced":p==Preset::Performance?"Performance":"Quality";}
static_assert(sizeof(Keys)/sizeof(Keys[0])==sizeof(Settings::origin),"one origin per key");
inline Settings preset(Preset p){Settings s;s.preset=p;unsigned i=0;
    for(const auto& k:Keys){k.set(s,k.preset[unsigned(p)]);s.origin[i++]=p==Preset::Quality?'d':'p';}return s;}
inline std::string lower(std::string s){for(auto& c:s)c=char(std::tolower((unsigned char)c));return s;}
inline std::string trim(const std::string& s){
    size_t a=s.find_first_not_of(" \t\r\n"),b=s.find_last_not_of(" \t\r\n");
    return a==std::string::npos?std::string():s.substr(a,b-a+1);
}
// Decimal digits only (GetPrivateProfileInt-style "50abc" or "-1" is rejected).
inline bool number(const std::string& text,unsigned& out){
    if(text.empty()||text.size()>6||text.find_first_not_of("0123456789")!=std::string::npos)return false;
    out=unsigned(std::strtoul(text.c_str(),nullptr,10));return true;
}
// Bounded decimal parser; signs are accepted only for signed quality fields.
inline bool signedNumber(const std::string& text,int& out){
    const bool sign=!text.empty()&&(text[0]=='-'||text[0]=='+');unsigned magnitude=0;
    if(!number(text.substr(sign?1:0),magnitude))return false;
    out=sign&&text[0]=='-'?-int(magnitude):int(magnitude);return true;
}
inline const char* aoName(unsigned method){const char* names[]={"SSAO","HDAO","HBAOPlus-D3D9","GTAO","ASSAO","VBAO"};return names[method<6?method:0];}
inline bool aoNumber(const std::string& text,unsigned& out){
    const auto value=lower(text);
    if(value=="ssao")out=0;else if(value=="hdao")out=1;
    else if(value=="hbaoplus"||value=="hbao+")out=2;else if(value=="gtao")out=3;else if(value=="assao")out=4;
    else if(value=="vbao"||value=="ssaovb")out=5;
    else return number(text,out);return true;
}
inline const char* celestialStyleName(unsigned style){return style?"Forever":"Default";}
inline bool celestialStyleNumber(const std::string& text,unsigned& out){
    const auto value=lower(text);if(value=="default")out=0;else if(value=="forever")out=1;else return number(text,out);return true;
}
inline const char* aoQualityName(unsigned quality){const char* names[]={"High","Medium","Low"};return names[quality<3?quality:0];}
inline bool aoQualityNumber(const std::string& text,unsigned& out){
    const auto value=lower(text);
    if(value=="high")out=0;else if(value=="medium")out=1;else if(value=="low")out=2;
    else return number(text,out);return true;
}
inline bool worldShadowResolutionNumber(const std::string& text,unsigned& out){
    unsigned value=0;if(!number(text,value))return false;
    if(value!=512&&value!=1024&&value!=2048&&value!=4096)return false;
    out=value;return true;
}
// Explicit key values of one INI section, in file order. Unrecognised
// sections are skipped; comments start with ';' or '#', also after a value.
struct Entry { std::string key,value;unsigned line=0; };
inline std::vector<Entry> section(std::istream& in,const char* wanted,std::vector<std::string>& problems){
    std::vector<Entry> out;std::string line,current;unsigned n=0;const std::string target=lower(wanted);
    while(std::getline(in,line)&&n<4096){++n;
        if(n==1&&line.size()>=3&&line.compare(0,3,"\xEF\xBB\xBF")==0)line.erase(0,3); /* Notepad UTF-8 BOM */
        line=trim(line.substr(0,line.find_first_of(";#")));if(line.empty())continue;
        if(line.front()=='['){
            if(line.back()!=']'){problems.push_back("line "+std::to_string(n)+": malformed section ignored");current.clear();continue;}
            current=lower(trim(line.substr(1,line.size()-2)));continue;
        }
        if(current!=target)continue;
        const size_t eq=line.find('=');
        if(eq==std::string::npos){problems.push_back("line "+std::to_string(n)+": expected Key=Value");continue;}
        out.push_back({trim(line.substr(0,eq)),trim(line.substr(eq+1)),n});
    }
    return out;
}
// Apply explicit keys over `s`. Invalid or out-of-range values keep the value
// already in `s` (the preset or legacy value) and are reported, never guessed.
inline void apply(const std::vector<Entry>& entries,Settings& s,const char* source,char origin,std::vector<std::string>& problems,bool allowPreset){
    const bool hasSkyCloudCoverage=std::any_of(entries.begin(),entries.end(),[](const Entry& entry){return lower(entry.key)=="skycloudcoverage";});
    for(const auto& e:entries){
        std::string key=lower(e.key);const std::string where=std::string(source)+" line "+std::to_string(e.line)+": ";
        if(key=="mooncloudcoverage"){if(hasSkyCloudCoverage)continue;key="skycloudcoverage";}
        if(key=="preset"){if(!allowPreset)problems.push_back(where+"Preset ignored here");continue;}
        if(key=="locallightlimitsversion"){unsigned version=0;if(!number(e.value,version))problems.push_back(where+"Invalid LocalLightLimitsVersion ignored");continue;}
        const Key* match=nullptr;unsigned index=0;for(unsigned i=0;i<sizeof(Keys)/sizeof(Keys[0]);++i)if(lower(Keys[i].name)==key){match=&Keys[i];index=i;}
        const RetiredKey* retired=nullptr;for(const auto& r:Retired)if(lower(r.name)==key)retired=&r;
        if(retired){problems.push_back(where+retired->name+" retired in "+retired->version+" (ignored)");continue;}
        if(!match){problems.push_back(where+"unknown key "+e.key+" ignored");continue;}
        int v=0;unsigned u=0;bool valid=false;
        if(match->signedField)valid=signedNumber(e.value,v);
        else {valid=match->field==&Settings::celestialStyle?celestialStyleNumber(e.value,u):match->field==&Settings::aoMethod?aoNumber(e.value,u):match->field==&Settings::aoQuality?aoQualityNumber(e.value,u):match->field==&Settings::worldShadowResolution?worldShadowResolutionNumber(e.value,u):number(e.value,u);v=int(u);}
        if(!valid||v<match->low||v>match->high){
            problems.push_back(where+e.key+"="+e.value+" invalid (allowed "+std::to_string(match->low)+".."+std::to_string(match->high)+"); kept "+std::to_string(match->get(s)));continue;}
        match->set(s,match->field==&Settings::skyClouds?0:v);s.origin[index]=origin;
    }
}
inline Preset presetOf(const std::vector<Entry>& entries,std::vector<std::string>& problems){
    Preset p=Preset::Quality;
    for(const auto& e:entries){if(lower(e.key)!="preset")continue;const std::string v=lower(e.value);
        if(v=="quality")p=Preset::Quality;else if(v=="balanced")p=Preset::Balanced;else if(v=="performance")p=Preset::Performance;
        else problems.push_back("northlight-quality.ini line "+std::to_string(e.line)+": Preset="+e.value+" unknown; using "+name(p));}
    return p;
}
// Notepad "Unicode" (UTF-16LE with BOM) -> bytes; the keys and values are ASCII.
inline bool bigEndianUtf16(const std::string& raw){return raw.size()>=2&&(unsigned char)raw[0]==0xFE&&(unsigned char)raw[1]==0xFF;}
inline std::string narrow(const std::string& raw){
    if(raw.size()<2||(unsigned char)raw[0]!=0xFF||(unsigned char)raw[1]!=0xFE)return raw;
    std::string out;for(size_t i=2;i+1<raw.size();i+=2){const unsigned c=(unsigned char)raw[i]|unsigned((unsigned char)raw[i+1])<<8;out.push_back(c<128?char(c):'?');}
    return out;
}
// Precedence:
//   Quality (or no file): code defaults < legacy shadow-experiment.ini, i.e. each machine exactly as 0.3.136.
//   Balanced/Performance: the preset's values win over the legacy file (it is not applied).
//   Explicit northlight-quality.ini keys win over everything.
// Either stream may be null (file absent). Both absent gives Settings{}.
inline bool currentLightLimits(const std::vector<Entry>& entries){unsigned version=0;for(const auto& e:entries)if(lower(e.key)=="locallightlimitsversion"){unsigned value=0;if(number(e.value,value))version=value;}return version>=2;}
inline Settings load(std::istream* quality,std::istream* legacy,std::vector<std::string>& problems){
    std::vector<Entry> own;if(quality)own=section(*quality,"Quality",problems);
    Settings s=preset(presetOf(own,problems));
    const bool oldLimits=!own.empty()&&!currentLightLimits(own);
    if(oldLimits){const unsigned defaults[]={48,32,24};s.localLightLimit=defaults[unsigned(s.preset)];}
    if(legacy&&s.preset!=Preset::Quality)problems.push_back(std::string("shadow-experiment.ini not applied: Preset=")+name(s.preset)+" sets these values");
    else if(legacy){auto old=section(*legacy,"ShadowExperiment",problems);
        // The legacy file only ever held these three keys.
        std::vector<Entry> kept;for(auto& e:old){const auto k=lower(e.key);
            if(k=="minskinnedtriangles"||k=="capturebudgetmib"||k=="actorshadowbudgetmib")kept.push_back(e);
            else problems.push_back("shadow-experiment.ini line "+std::to_string(e.line)+": unknown key "+e.key+" ignored");}
        apply(kept,s,"shadow-experiment.ini",'l',problems,false);}
    apply(own,s,"northlight-quality.ini",'f',problems,true);
    // Preserve the old effective pool once; shadow maps no longer expand it.
    if(oldLimits&&s.localLightLimit&&s.worldShadows&&s.pointShadows)s.localLightLimit=std::max(s.localLightLimit,s.pointShadowLimit);
    return s;
}
// Far cascade or near environment: retain a complete depth map with the
// matrix it was rendered with. begin() is called before a render writes anything,
// so a render that fails part-way is never reused; commit() only after success.
struct ShadowMapReuse {
    float matrix[16]={};unsigned pass=0;bool valid=false;
    void invalidate(){valid=false;}
    /* Reusable at pass `now` if nothing else forces a render (the capture-skip prediction). */
    bool fresh(unsigned interval,unsigned now)const{return interval>1&&valid&&now-pass<interval;}
    bool canSkip(unsigned interval,unsigned now,bool cacheReusable,bool diagnostic)const{
        return cacheReusable&&!diagnostic&&fresh(interval,now);}
    void begin(unsigned interval){if(interval>1)valid=false;}
    void commit(unsigned interval,unsigned now,const float* rendered){
        if(interval<=1)return;for(int i=0;i<16;++i)matrix[i]=rendered[i];pass=now;valid=true;}
};
using FarShadowReuse=ShadowMapReuse;
// One cascade on one frame. Defer: this frame's model capture was skipped, so a
// complete map is kept one frame past its schedule (the caller demands a capture);
// Render on such a frame draws no replays and must not commit().
enum class CascadeAction {Render,Reuse,Defer};
inline CascadeAction cascadeAction(const ShadowMapReuse& r,unsigned interval,unsigned now,bool cacheReusable,bool diagnostic,bool freshReplays){
    if(r.canSkip(interval,now,cacheReusable,diagnostic))return CascadeAction::Reuse;
    return !freshReplays&&interval>1&&r.valid&&!diagnostic?CascadeAction::Defer:CascadeAction::Render;
}
// Alignment: a far map that would be over age at the next near render is refreshed
// now, on this capture frame, instead of forcing a capture of its own later (e.g.
// Near 2 / Far 3 renders far every 2). Only ever fresher; never with Near 1.
inline bool pullFar(unsigned nearInterval,unsigned farInterval,unsigned now,const ShadowMapReuse& farMap,bool nearRenderedFresh){
    return nearRenderedFresh&&nearInterval>1&&farMap.valid&&now-farMap.pass+nearInterval>farInterval;}
// Moving shadows need fresh model poses every frame. Without that work, only
// GI actor packets, a capture demand or a diagnostic need model capture.
struct CaptureInputs {
    bool shadows=true,actorDue=false,demand=false,diagnostic=false,pointDue=false;
    bool sourceActive[2]={};unsigned nextPass=0;
};
// Near intervals retain environment depth, never old caster poses.
inline bool captureSkipPossible(const Settings&,bool shadows){return !shadows;}
inline bool skipModelCapture(const Settings&,const CaptureInputs& in,const ShadowMapReuse*,const ShadowMapReuse*){
    return !in.shadows&&!in.actorDue&&!in.demand&&!in.diagnostic;
}
inline std::string describe(const Settings& s){
    std::ostringstream o;o<<"preset="<<name(s.preset);
    unsigned i=0;for(const auto& k:Keys){const char c=s.origin[i++];
        o<<' '<<k.name<<'='<<k.get(s)<<'('<<(c=='f'?"file":c=='l'?"legacy":c=='p'?"preset":"default")<<')';}
    o<<" shadowFateEffective="<<(shadowFate(s)?1:0)<<" renderProfileEffective="<<(renderProfile(s)?1:0)<<" replayProbeEffective="<<(replayProbe(s)?1:0)<<" codeDefaults="<<(s==Settings{}?1:0);
    return o.str();
}
} // namespace NorthlightQuality
