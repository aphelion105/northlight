#pragma once
// Shared page membership, terminology and search rules. Hosts decide which
// settings exist and how they are stored. No graphics API or ImGui dependencies.
#include "settings_index.h"
#include <cctype>
#include <map>
#include <utility>

namespace NorthlightIndex {
inline const std::map<std::string,const char*> Labels={
    {"Palette","Whole-world appearance"},{"day_vibrance","Vibrance"},{"dusk_vibrance","Vibrance"},{"night_vibrance","Vibrance"},{"tone_curve_strength","Tone curve strength"},{"day_shadow_level","Shadows (25%)"},{"day_midtone_level","Midtones (50%)"},{"day_highlight_level","Highlights (75%)"},
    {"night_shadow_level","Shadows (25%)"},{"night_midtone_level","Midtones (50%)"},{"night_highlight_level","Highlights (75%)"},{"day_fog_tint","Fog colour"},{"day_fog_tint_strength","Fog tint strength"},{"day_fog_brightness","Fog brightness"},{"dusk_fog_tint","Fog colour"},{"dusk_fog_tint_strength","Fog tint strength"},{"dusk_fog_brightness","Fog brightness"},{"night_fog_tint","Fog colour"},{"night_fog_tint_strength","Fog tint strength"},{"night_fog_brightness","Fog brightness"},{"shadow_contrast","Shadow contrast"},{"fog_strength","Fog strength"},
    {"RainRingStrength","Rain ring strength"},{"ScreenReflections","Screen reflections"},{"ReflectionProducer","Reflection source"},{"RegionalSlimeStrength","Regional slime strength"},{"WaveStrength","Wave strength"},{"WaveSpeed","Wave speed"},{"WaveCrestShape","Crest shape"},
    {"Enable","Use Tideglass"},{"Ripples","Contact ripples"},
    {"WaveCrestSharpness","Crest sharpness"},{"RippleStrength","Ripple strength"},
    {"FoamStrength","Foam strength"},{"OpenWaterCrestFoam","Foam on open-water crests"},
    {"Caustics","Caustics strength"},{"ShoreWaves","Shore waves"},{"SlimeShoreWaves","Slime shore waves"},
    {"Puddles","Puddle strength"},{"PuddleFillSeconds","Fill time (seconds)"},{"PuddleDrySeconds","Dry time (seconds)"},
    {"ReflectionScenery","Reflect scenery"},{"ReflectionResolution","Reflection resolution"},{"ShortReflectionDistance","Reflection distance"},{"ReflectionDistance","Reflection distance"},{"ReflectionSceneryDetails","Reflect nearby details"},{"Clarity","Water clarity"},{"SurfaceBlur","Depth blur"},{"FineHighlights","Fine water and slime highlights"},{"Reflection","Reflection strength"},{"NearReflection","Near reflection strength"},{"AntiAliasing","Tideglass edge smoothing"},
    {"Underwater","Underwater effects"},{"UnderwaterVisibility","Visibility (yards)"},{"UnderwaterScenery","Underwater scenery"},{"UnderwaterDaylight","Underwater daylight"},
    {"Slime","Slime surface"},{"Lava","Magma and fel magma surfaces"},
    {"CelestialStyle","Sky style"},
    {"CelestialEffects","Enhanced sun, moon & sky"},{"SkyClouds","Show procedural sky clouds"},{"SkyCloudCoverage","Sky cloud cover (%)"},{"Godrays","Sun & moon godrays"},
    {"TreeCanopy","Canopy directional lighting"},{"TreeCrown","Crown backlighting"},
    {"NativeFarClipOverride","Draw distance (yards)"},
    {"EngineMode","Client engine optimizations"},
    {"NativeLightStay","Keep off-screen lights"},
    {"NativeMoreLights","Expand native light slots"},{"NativeModelLightLimit","Lights per model / building"},{"NativeTerrainLightLimit","Lights per terrain chunk"},
    {"RainRivulets","Merge drops into rivulets"},{"SnowFrost","Frost at screen edges"},{"SnowFrostStrength","Frost strength (%)"},
    {"WeatherWindDirection","Wind heading (world degrees)"},{"WeatherWindStrength","Wind strength (%)"},{"WeatherCameraMotion","React to camera movement"},
    {"SandLens","Sand on lens"},{"SandLensStrength","Sand strength (%)"},{"SandLensSize","Sand grain size (%)"},
    {"RainDropSize","Rain particle size (%)"},{"SnowFlakeSize","Snow particle size (%)"},{"RainLensSize","Camera droplet size (%)"},{"SnowLensSize","Camera snow clump size (%)"},
    {"AutoBump","Material detail"},{"AutoBumpStrength","Normal map strength (%)"},{"AutoBumpDistance","Normal map distance (yards)"},
    {"AutoBumpTerrain","Ground and roads"},{"AutoBumpWalls","Walls and floors"},{"AutoBumpGrass","Grass tufts"},
    {"AutoParallaxDepth","POM depth (%)"},{"AutoParallaxDistance","POM distance (yards)"},{"AutoParallaxSteps","POM trace steps"},
    {"AutoParallaxShadows","POM self-shadowing"},{"AutoParallaxShadowStrength","Self-shadow strength (%)"},{"AutoParallaxShadowSteps","Self-shadow trace steps"},
    {"AutoCavity","Cavity shading"},{"AutoCavityStrength","Cavity strength (%)"},
    {"AutoHeightPolarity","Height interpretation"},{"AutoHeightDetails","Automatic height detail (%)"},{"AutoNormalFilter","Material normal filter"},
    {"Preset","Quality preset"},{"Effects","All Northlight effects"},{"WorldShadows","World shadows"},{"WorldFog","Atmospheric fog"},{"LocalLights","Local light illumination"},{"GI","Global illumination"},{"GIStrength","GI influence (120 = full)"},{"GIBrightness","GI brightness adjustment (%)"},{"GIPrelitMix","GI / baked lighting blend (%)"},{"AuroraStrength","Northrend aurora (%)"},
    {"ShadowStrength","Shadow strength (%)"},{"ShadowSoftness","Penumbra size (%)"},{"ShadowContactRadius","Contact filter radius (0.01 texel)"},{"WorldShadowResolution","Shadow map resolution"},
    {"SoftShadows","Contact-hardening shadows (PCSS)"},{"ActorShadows","Character shadows"},{"ContactShadows","Contact Shadows"},{"ActorShadowDetail","Detailed character shadows"},{"GrassShadows","Grass shadows"},{"ActorShadowRadius","Character shadow distance"},
    {"ContactAO","Ambient occlusion"},{"AOMethod","AO method"},{"AOQuality","AO quality"},{"AutoBumpModels","M2 models (all types)"},{"AutoBumpModelMinPixels","Minimum model size (pixels)"},{"AutoMaterialOcclusionDistance","Cavity and self-shadow distance (yards)"},{"AutoModelDisplacementDistance","Model geometry distance (yards)"},{"AutoModelDisplacementDetail","Model subdivision"},{"AutoModelDisplacementStrength","Model height (%)"},{"AutoDisplacementDistance","Terrain and object geometry distance (yards)"},{"AutoDisplacementStrength","Terrain and object height (%)"},{"AutoDisplacementDetail","Terrain and object subdivision"},{"AutoHeightBalance","Height balance (%)"},{"AOStrength","AO strength (%)"},{"AORadius","AO radius (0.01 yd)"},
    {"Weather","Enhanced weather"},{"WeatherMemory","Read native weather state"},{"RainFog","Weather fog strength"},{"RainLens","Rain on camera"},{"RainLensStrength","Rain on camera strength (%)"},{"SnowLens","Snow on camera"},{"SnowLensStrength","Snow on camera strength (%)"},{"FogClouds","Drifting fog banks"},{"FogCloudDensity","Fog density (%)"},{"PointLightFogScatter","Point light scatter (%)"},
    {"HorizonHaze","Horizon haze (%)"},{"HorizonHazeStart","Haze start (%)"},{"HorizonHazeBand","Haze height (degrees)"},{"HorizonHazeTerrain","Haze over terrain"},
    {"Backend","Graphics backend"},{"NativeGraphicsApi","Startup graphics backend"},{"ExperimentalHDR","Enable HDR"},{"HDRPaperWhite","White point (nits)"},{"HDRUIWhite","UI brightness (nits)"},{"HDRMaxNits","Manual peak (nits)"},{"HDRContrast","Contrast"},{"HDRExposure","Exposure / compensation (EV)"},
    {"HDRDeband","Reduce color banding"},{"HDRLightBoost","Emitter lighting (EV)"},{"HDRColorSpace","HDR color space"},{"HDRExposureMode","Exposure mode"},{"HDRPeakMode","Peak mode"},{"HDRWideBloom","Wide soft bloom"},{"HDRBloomStrength","Bloom strength"},{"HDRLegacyExpansion","Legacy highlight expansion (EV)"},
    {"HDRAutoMinEV","Auto exposure minimum (EV)"},{"HDRAutoMaxEV","Auto exposure maximum (EV)"},{"HDRLightAdaptation","Bright adaptation T90 (s)"},{"HDRDarkAdaptation","Dark adaptation T90 (s)"},
    {"NightBrightness","Night brightness (%)"},{"EquipmentLights","Equipment and effect lights"},
    {"GIRoomLightRetention","Retained room light (%)"},
    {"GIPreserveRigidRoomLight","Preserve baked room light on static props"},
    {"ShadowRefreshCpuMs","Shadow map refresh target (ms)"},
    {"CaptureBudgetMiB","Capture memory (MiB)"},{"ActorShadowBudgetMiB","Character shadow memory (MiB)"},{"MinSkinnedTriangles","Minimum character triangles"},{"LocalLightLimit","Total local lights (0 = off)"},{"GpuBudgetMs","GPU effect budget (ms)"},{"ActorShadowCpuMs","Shadow CPU budget (ms)"},
    {"CommandStream","Separate render thread"},{"StreamFramesAhead","Buffered frames"},{"StreamFrameSkip","Skip delayed frames"},{"StreamOcclusionLocal","Local occlusion results"},{"ReplayJobs","Parallel effect preparation"},{"FrameDrawGates","Skip inactive draw work"},{"ColdLampBounds","Experimental lamp-shadow warm-up"},
    {"ModelNormalSampleGrid","Skip unused model-normal pixels"},
    {"PointShadowLimit","Maximum shadowed lights"},{"PointShadowDistance","Shadow distance (yd)"},{"PointShadows","Local light shadows"},{"PointShadowRefreshMs","Shadow update interval (ms)"},{"PointShadowFacesPerFrame","Faces updated per light"},{"PointShadowAdaptiveRefresh","Adaptive lamp shadow updates"},{"AttachedLightShadows","Held light shadows"},{"AttachedShadowInner","Held light caster gap (cyd)"},{"BlobShadows","Round ground shadows"},{"ShadowProvider","Directional shadow renderer"},{"DisableOriginalTerrainShadows","Disable original terrain shadows"},{"BlobShadowStrength","Round shadow strength (%)"},
    {"FarShadowInterval","Distant shadow interval (frames)"},{"NearShadowInterval","Near environment shadow interval (frames)"},{"StaticCacheSlices","Static cache update slices"},{"ShadowDirectionSteps","Shadow direction precision"},{"ShadowPivotCorrection","Correct shadow pivot"},
    {"GIDistance","GI distance (yards)"},{"GIChunkRadius","GI geometry chunk radius"},{"GIProbeAhead","GI look-ahead (yards)"},{"GIRays","GI rays per probe"},{"GIBounces","GI light bounces"},{"GIThreads","GI solver threads"},{"GIFastBVH","Fast geometry tracing"},{"GIRayQuery","Hardware ray-traced GI"},{"GIProbeMoveStep","GI update movement step"},{"GIDynamicProbes","Dynamic GI probes"},
    {"SpellLayer","Separate spell effects"},{"SpellLayerClasses","Spell blend types"},{"SpellFog","Fog on spell effects"},{"NameMask","Protect unit names"},{"DepthFuncAware","Respect draw depth tests"},{"terrain_radius","Terrain shadow reach (yards)"},
    {"QaSceneCapture","Record QA scene (15 seconds)"},{"Diagnostics","Diagnostic logging"},{"RenderProfile","Render profiling"},{"DiagReplayProbe","Shadow replay probe"},{"ShadowFateDiagnostics","Shadow lifetime diagnostics"},{"SpellTrace","Spell trace frames"},{"NameMaskDebug","Show name protection mask"},{"MemMap","Address space diagnostics"},
    {"HeatShimmerCampfires","Campfires"},
    {"HeatShimmerForges","Forges"},
    {"HeatShimmerBonfires","Bonfires"},
    {"HeatShimmerBurningScenery","Burning scenery"},
    {"HeatShimmerVolcanic","Volcanic effects"},
    {"HeatShimmerBraziers","Braziers"},
    {"HeatShimmerLava","Tideglass lava"},
    {"local_surface_specular","Lamplight highlights"},
};

struct Group { const char* id; const char* title; const char* master; const char* fields; const char* advanced; };
struct Section { const char* id; std::vector<Group> groups; };
inline const std::vector<Section> QualitySections={
    {"lighting",{
        {"gi","Global illumination","GI","GIStrength",
            "GIBrightness GIPrelitMix GIRoomLightRetention GIBounces GIPreserveRigidRoomLight GIDistance GIChunkRadius GIRays GIProbeMoveStep GIDynamicProbes GIThreads GIFastBVH GIRayQuery GIProbeAhead"},
        {"ao","Ambient occlusion","ContactAO","AOStrength","AOMethod AOQuality AORadius"},
        {"local","Environment and local lights",nullptr,"NightBrightness LocalLights","LocalLightLimit EquipmentLights"},
        {"filter","World shadows","WorldShadows","WorldShadowResolution SoftShadows ShadowStrength ShadowSoftness ContactShadows",
            "ShadowProvider DisableOriginalTerrainShadows ShadowContactRadius NearShadowInterval FarShadowInterval ShadowRefreshCpuMs ShadowDirectionSteps StaticCacheSlices ShadowPivotCorrection"},
        {"actors","Characters and ground",nullptr,"ActorShadows GrassShadows",
            "ActorShadowRadius BlobShadows BlobShadowStrength ActorShadowDetail ActorShadowBudgetMiB ActorShadowCpuMs MinSkinnedTriangles CaptureBudgetMiB"},
        {"point","Local light shadows","PointShadows","",
            "PointShadowLimit PointShadowDistance AttachedLightShadows PointShadowRefreshMs PointShadowFacesPerFrame PointShadowAdaptiveRefresh AttachedShadowInner"}}},
    {"atmosphere",{
        {"sky","Sky & foliage",nullptr,"CelestialStyle CelestialEffects SkyClouds TreeCanopy TreeCrown","SkyCloudCoverage"},
        {"weather","Weather and wind","Weather","WeatherWindStrength","AuroraStrength WeatherWindDirection WeatherCameraMotion WeatherMemory"},
        {"precipitation","Rain and snow",nullptr,"RainFog SnowFrost","SnowFrostStrength RainDropSize SnowFlakeSize"},
        {"lens","Camera effects",nullptr,"RainLens SnowLens SandLens",
            "RainLensStrength SnowLensStrength SandLensStrength RainRivulets RainLensSize SnowLensSize SandLensSize"},
        {"atmosphere","Global fog and haze",nullptr,"WorldFog Godrays PointLightFogScatter HorizonHaze",
            "FogClouds FogCloudDensity HorizonHazeStart HorizonHazeTerrain HorizonHazeBand"}}},
    {"materials",{
        {"heatShimmer","Heat shimmer",nullptr,
            "HeatShimmerCampfires HeatShimmerForges HeatShimmerBonfires HeatShimmerBurningScenery "
            "HeatShimmerVolcanic HeatShimmerBraziers HeatShimmerLava",nullptr},
        {"bump","Material modes","AutoBump","AutoBumpStrength",
            "AutoBumpTerrain AutoBumpWalls AutoBumpGrass AutoBumpModels AutoBumpDistance AutoNormalFilter AutoBumpModelMinPixels"},
        {"parallax","Parallax mapping",nullptr,"AutoParallaxDepth",
            "AutoParallaxDistance AutoParallaxShadows AutoParallaxShadowStrength AutoParallaxSteps AutoParallaxShadowSteps"},
        {"geometry","Displacement",nullptr,"",
            "AutoDisplacementStrength AutoDisplacementDistance AutoModelDisplacementStrength AutoModelDisplacementDistance AutoDisplacementDetail AutoModelDisplacementDetail"},
        {"height","Height maps",nullptr,"","AutoHeightBalance AutoHeightPolarity AutoHeightDetails"},
        {"cavity","Cavity shading",nullptr,"","AutoCavity AutoCavityStrength AutoMaterialOcclusionDistance"}}},
    {"spells",{
        {"spells","Effects and name protection",nullptr,"SpellLayer SpellFog NameMask","SpellLayerClasses"}}},
    {"rendering",{
        {"execution","Frame scheduling",nullptr,"","CommandStream GpuBudgetMs StreamFramesAhead ReplayJobs StreamFrameSkip"}}},
    {"diagnostics",{
        {"logging","Logging & debug views",nullptr,"Diagnostics RenderProfile NameMaskDebug DepthFuncAware",""}}},
};
inline const std::vector<Group> RendererGroups={
    {"display","Renderer & distance",nullptr,"Backend NativeGraphicsApi NativeFarClipOverride",
            "NativeLightStay NativeMoreLights NativeModelLightLimit NativeTerrainLightLimit"},
    {"hdr","HDR output",nullptr,"ExperimentalHDR HDRPaperWhite HDRUIWhite",
            "HDRExposureMode HDRExposure HDRBloomStrength HDRColorSpace HDRPeakMode HDRMaxNits HDRContrast HDRWideBloom HDRLegacyExpansion HDRLightBoost HDRDeband HDRAutoMinEV HDRAutoMaxEV HDRLightAdaptation HDRDarkAdaptation"}
};
inline const std::vector<Group> CelestialGroups={
    {"sun","Sun",nullptr,"sun_light_strength",
            "sun_disc_size sun_disc_gain sun_disc sun_light sun_light_mix sun_fog_gain sun_fog_height_scale sun_fog_density sun_horizon_haze sun_glow_strength sun_glow sun_glow_mix sun_surface_specular sun_wet_stone_specular sun_terrain_ice sun_terrain_snow sun_foliage_transmission"},
    {"moon","Moon",nullptr,"moon_light_strength",
            "moon_disc_size moon_disc_gain moon_disc moon_light moon_light_mix moon_fog_gain moon_fog_height_scale moon_fog_density moon_horizon_haze moon_glow_strength moon_glow moon_glow_mix moon_terrain_specular moon_foliage_transmission"}
};
inline const std::vector<Group> WaterGroups={
    {"surface","Water surface",nullptr,"Enable Ripples WaveStrength ShoreWaves FoamStrength Puddles",
            "FineHighlights AntiAliasing RainRingStrength WaveSpeed RippleStrength WaveCrestShape WaveCrestSharpness OpenWaterCrestFoam PuddleFillSeconds PuddleDrySeconds Caustics"},
    {"reflections","Reflections",nullptr,"ScreenReflections ReflectionScenery ReflectionResolution",
            "ReflectionProducer ReflectionSceneryDetails ReflectionDistance ShortReflectionDistance Reflection NearReflection"},
    {"liquids","Underwater and other liquids",nullptr,"Underwater Clarity",
            "UnderwaterScenery UnderwaterDaylight Slime SlimeShoreWaves RegionalSlimeStrength Lava UnderwaterVisibility SurfaceBlur"}
};
// A water.ini may hold a source the panel does not offer. Show it without making it a choice.
inline std::string reflectionSourceLabel(const std::string& value){
    return value=="0"?"Host view":value=="2"?"Sky":value=="3"?"World":"Set in file ("+value+")";
}
inline constexpr const char* LocalHighlight="local_surface_specular";
inline constexpr const char* QuickKeys="GI WorldShadows ContactAO Enable Weather";
// Keep implementation switches in the INI schema, including the QA launcher flag.
// Never expose or reset them through a fallback group, pin, search or preset.
inline bool configOnly(const std::string& key){
    return key=="FrameDrawGates"||key=="StreamOcclusionLocal"||key=="ColdLampBounds"||
        key=="ModelNormalSampleGrid"||key=="DiagReplayProbe"||key=="ShadowFateDiagnostics"||
        key=="MemMap"||key=="SpellTrace"||key=="QaSceneCapture";
}

inline std::vector<std::string> words(const char* text){
    std::vector<std::string> out;if(!text)return out;std::string w;
    for(const char* c=text;;++c){if(*c==' '||*c==0){if(!w.empty())out.push_back(w);w.clear();if(!*c)break;}else w+=*c;}
    return out;
}
inline const Section* qualitySection(const char* id){if(id)for(const auto& s:QualitySections)if(std::string(s.id)==id)return &s;return nullptr;}
// The same ordered groups drive the catalog, search and both ImGui hosts.
inline std::vector<std::string> sectionKeys(const Section& s){
    std::vector<std::string> out;
    for(const auto& g:s.groups)for(const char* list:{g.master,g.fields,g.advanced})for(auto& k:words(list))if(std::find(out.begin(),out.end(),k)==out.end())out.push_back(k);
    return out;
}

inline std::vector<std::string> qualityKeys(Page page){
    if(page==Page::Overview)return {"Preset","Effects"};
    if(const auto* section=qualitySection(info(page).quality))return sectionKeys(*section);
    return {};
}

inline bool inList(const char* list,const std::string& key){
    if(!list||key.empty())return false;
    const auto keys=words(list);
    return std::find(keys.begin(),keys.end(),key)!=keys.end();
}
inline const Group* groupFor(Page page,const std::string& key){
    const Section* section=qualitySection(info(page).quality);
    auto match=[&](const std::vector<Group>& groups)->const Group*{
        for(const auto& group:groups)
            if((group.master&&key==group.master)||inList(group.fields,key)||inList(group.advanced,key))return &group;
        return nullptr;
    };
    if(section)if(const auto* group=match(section->groups))return group;
    if(page==Page::Renderer)return match(RendererGroups);
    if(page==Page::Water)return match(WaterGroups);
    if(page==Page::Atmosphere)return match(CelestialGroups);
    return nullptr;
}

// Regional field keys are generated by the profile schema. Only vibrance and
// grade strength are exposed without Advanced. Unknown fields default to Advanced.
inline bool basicField(Page page,const std::string& key){
    if(page==Page::Overview)return key=="Effects"||key=="Preset"||key=="Palette"||key=="EngineMode";
    if(page==Page::Diagnostics||page==Page::Performance)return false;
    if(page==Page::Grading&&(key=="tone_curve_strength"||key=="day_vibrance"||
       key=="dusk_vibrance"||key=="night_vibrance"))return true;
    const auto* group=groupFor(page,key);
    return group&&((group->master&&key==group->master)||inList(group->fields,key));
}

inline std::string folded(std::string text){
    for(std::size_t i=0;i<text.size();++i){
        const auto c=static_cast<unsigned char>(text[i]);
        if(c<128){text[i]=char(std::tolower(c));continue;}
        if(i+1>=text.size())break;
        const auto next=static_cast<unsigned char>(text[i+1]);
        if(c==0xd0&&next>=0x90&&next<0xa0)text[++i]=char(next+0x20);
        else if(c==0xd0&&next>=0xa0&&next<=0xaf){text[i]=char(0xd1);text[++i]=char(next-0x20);}
        else if((c==0xd0&&next==0x81)||(c==0xd1&&next==0x91)){text[i]=char(0xd0);text[++i]=char(0xb5);}
    }
    return text;
}
inline std::string searchWords(std::string text){
    for(char& c:text){const auto byte=static_cast<unsigned char>(c);if(byte<128&&!std::isalnum(byte))c=' ';}
    return folded(std::move(text));
}

inline int matchScore(const std::vector<std::string>& tokens,const std::string& query,
                      const std::string& terms,const std::string& key,const std::string& title){
    if(tokens.empty())return -1;
    int score=(key==query?150:0)+(title==query?125:0)+(title.rfind(query,0)==0?50:0);
    for(const auto& token:tokens){
        if(terms.find(token)==std::string::npos)return -1;
        score+=(title.find(token)!=std::string::npos?10:0)+(key.find(token)!=std::string::npos?7:0);
    }
    return score;
}

inline const std::map<std::string,std::vector<const char*>> Help={
    {"CelestialEffects",{"Replaces the sun, moon, glare and sky background independently of AO, shadows and other effects. Off preserves the native sky and skips Northlight sky capture and composition. HDR output remains separate."}},
    {"SkyClouds",{"Draws the procedural cloud layer in the sky. Native skybox clouds and cloud shadows still work when this is off."}},
#ifdef _WIN64
    {"TreeCanopy",{"Angle-dependent highlights and transmission on tree leaves. Works with both sky styles."}},
    {"TreeCrown",{"Broad transmission when the sun or moon is behind a tree crown. Works with both sky styles."}},
#else
    {"TreeCanopy",{"Angle-dependent highlights and transmission on tree leaves. Requires the Forever sky style."}},
    {"TreeCrown",{"Broad transmission when the sun or moon is behind a tree crown. Requires the Forever sky style."}},
#endif
    {"PointLightFogScatter",{"Adjusts how brightly fog glows around torches, lanterns and other local lights. 100% is normal. 0% removes the glow while keeping surfaces lit."}},
    {"Godrays",{"Directional sunlight and moonlight scattered through atmospheric fog. Off skips directional fog shading, shadow sampling and extra source passes while retaining fog density, ambient scattering and local lights. Requires Atmospheric fog."}},
    {"CelestialStyle",{"Default uses the game's sky colors and celestial placement. Forever uses imported colors in Eastern Kingdoms and Kalimdor and approximated regional sky colors in Northrend and Outland. Northrend shares the Forever sun and moon curves. Outland keeps its native sun visibility and skybox planets."}},
    {"ReflectionScenery",{"Reflect scenery as well as the sky. When off, only the sky is reflected."}},
    {"Ripples",{"Show ripples from swimmers and moving objects. Turning this off keeps the configured ripple strength."}},
    {"RainRivulets",{"Falling drops and their wet trails collect nearby beads into longer curved streams, conserving water. Off keeps drops independent."}},
    {"SnowFrost",{"Crystalline ice grows from the screen edges with accumulated snow and storm intensity. Nearby fire melts it. Independent of Snow on camera; requires Enhanced weather."}},
    {"SandLens",{"Dust grains and sparse deposits on the camera lens. They stay in glass coordinates, ignore scene geometry and receive optional inertial forces during camera turns. Shelter hides the effect."}},
    {"RainDropSize",{"Size of Northlight's supplemental rain particles; 100% keeps the original look. Native game particles are unchanged."}},
    {"SnowFlakeSize",{"Size of Northlight's supplemental snowflakes; 100% keeps the original look. Native game particles are unchanged."}},
    {"RainLensSize",{"Scales the camera droplets, including their collision and merging radius."}},
    {"SnowLensSize",{"Scales the camera snow masses, including their collision and merging radius."}},
    {"Effects",{"Stops scene effects, capture and background world/GI work together. Keeps your individual settings for reactivation. Uses the same bypass as Ctrl+Shift+F10. HDR output and this menu remain available."}},
    {"WorldShadows",{"Enables Northlight world and character shadows. Ctrl+Shift+F9 remains an independent temporary switch."}},
    {"WorldFog",{"Enables Northlight regional fog, atmospheric scattering, fog banks and horizon haze. Native game fog is preserved. Ctrl+Shift+F7 remains independent."}},
    {"HeatShimmerCampfires",{"Distorts the air above campfires. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerForges",{"Distorts the air above forges. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBonfires",{"Distorts the air above bonfires. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBurningScenery",{"Distorts the air above burning scenery. Fixed heat sources such as Ironforge Hot Coals also work with local lights off."}},
    {"HeatShimmerVolcanic",{"Distorts the air above volcanic effects. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBraziers",{"Distorts the air above braziers. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerLava",{"Distorts the air above visible Tideglass lava. Turning this off keeps lava shading and glow."}},
    {"Caustics",{"Moving lines of sunlight that the waves gather on everything under water, and faintly on walls, docks and bridges beside it. World shadows and storms hide them, and passing sky clouds dim them. 0 turns them off."}},
    {"LocalLights",{"Enables direct lighting and fog scattering from lamps, torches and equipment. Off skips their capture and selection without changing your saved light limit."}},
    {"AutoBump",{"Generates and caches normal maps from installed textures. Directional detail is applied at full screen resolution. MPQs remain unchanged. Supports MSAA."}},
    {"AutoBumpStrength",{"Higher values make details more pronounced and can exaggerate painted shadows. Start at 75%."}},
    {"AutoBumpTerrain",{"Includes grass, dirt and stone painted on the ground.","Off: original material. Normal maps: detailed light response. Normal maps + POM: shifts the original diffuse lookup to show depth at an angle. Displacement + normals: changes nearby geometry and keeps surface normal detail."}},
    {"AutoBumpWalls",{"Off: original material. Normal maps: detailed light response. Normal maps + POM: shifts the original diffuse lookup to show depth at an angle. Displacement + normals: changes nearby geometry and keeps surface normal detail."}},
    {"AutoBumpGrass",{"Applies to separate native grass tufts and respects their fade."}},
    {"AutoParallaxSteps",{"More steps improve grazing angles and cost more GPU time. POM fades out at its distance limit; grass tufts use normals only."}},
    {"AutoParallaxShadows",{"Relief blocks the dominant sunlight or moonlight. Requires Normal maps + POM for the material. Cavity and self-shadowing share the near material shading distance. More shadow steps cost more GPU time. Local lights retain their existing shadows."}},
    {"AutoCavity",{"Reduces ambient light inside small cracks inferred from the texture. Works with normal maps and POM; fog and direct light are preserved. Painted shadows can become too dark at high strength."}},
    {"PointShadows",{"Torches, candles, lamps and compact fires cast shadows. Diffuse glows and short-lived effects do not.","Only nearby eligible sources allocate maps (about 3.5 MiB each). More sources increase rendering cost."}},
    {"ShadowStrength",{"Controls sun and moon shadow contrast. 100% keeps physical visibility; higher values darken partial coverage and allow deeper shadow removal. GI and local lights retain their illumination."}},
    {"ShadowSoftness",{"Scales contact-hardening penumbrae for directional and character shadows. Zero keeps the contact filter. Distant cascades use a compact fixed filter."}},
    {"ContactShadows",{"Trace short sun and moon shadows against visible surfaces near feet and props. Objects outside the view cannot cast these shadows."}},
    {"ShadowContactRadius",{"Minimum directional filter radius in hundredths of a shadow texel. Lower values preserve leaves and thin branches; higher values reduce shimmer."}},
    {"WorldShadowResolution",{"Texture size in pixels for directional sun and moon shadow maps (512 to 4096). Higher resolutions sharpen shadow edges at higher GPU memory and rendering cost. Applies immediately."}},
    {"SoftShadows",{"Softens sun, moon and local-light shadow edges with distance from the caster. Covers captured characters, grass and world geometry. Off keeps ordinary filtered shadows and their existing range."}},
    {"BlobShadows",{"Shows the game's round shadow directly below characters, creatures and mounts. Off removes only this decal; detailed sun, moon and local light shadows remain enabled. Takes effect immediately while Northlight effects are on."}},
    {"BlobShadowStrength",{"Adjusts the native round shadow when detailed character shadows are composited. Turning Round ground shadows off hides it independently and preserves this strength for later."}},
    {"DisableOriginalTerrainShadows",{"In Northlight shadow mode, removes the original terrain shadow layer, including shadows baked into the map that remain at the game's lowest Shadow Quality. Works while Northlight scene effects are active, independently of World shadows. Applies immediately without restarting the game. Northlight sun, moon, character and local-light shadows keep their own controls. Baked lighting or darkness painted into textures and vertex colors remains. Turning all Northlight effects off restores the original game shading."}},
    {"RainLens",{"Moving refractive droplets; Merge drops into rivulets lets them collect water along their wet paths. Heavier rain increases their speed. Requires Enhanced weather; the effect disappears under shelter."}},
    {"SnowLens",{"Crystalline snowflakes adhere and collect into clumps. Nearby classified flames melt them into moving droplets; walls block this heat. Requires Enhanced weather; the effect disappears under shelter."}},
    {"PointShadowLimit",{"Of the total local lights, how many eligible lamps may cast shadows. The smaller of this value and Total local lights is used; this never adds more lights. Higher limits increase shadow rendering and map memory. Extra static maps can be retained in unused slots of this same budget."}},
    {"PointShadowAdaptiveRefresh",{"Alternate whole-cube updates for small lamps when the light stays still or moves slightly. Shadows can briefly lag."}},
    {"AttachedLightShadows",{"Adds shadows to light from held torches and glowing gear. Up to 24 held lights share the shadow budget with lamps. Leave off to keep the light without its shadows."}},
    {"AttachedShadowInner",{"Casters closer than this to a held light (hundredths of a yard) are skipped, so the holder's hand does not shadow the scene."}},
    {"PointShadowDistance",{"How far from the camera local lights can cast shadows: 8 to 192 yards; 48 by default. Measured to the edge of each light's influence, so large lights can cast shadows from farther away.",
        "Higher distances can increase rendering cost; Of these, shadowed lights still limits how many lights cast shadows."}},
    {"HDRContrast",{"1.00 is neutral. Adjusts world contrast around middle grey; UI brightness is unchanged."}},
    {"HDRExposure",{"0 EV is neutral. +1 EV doubles world light; -1 EV halves it. UI brightness is unchanged."}},
    {"HDRMaxNits",{"Limits world HDR output. UI brightness remains independent; this does not raise SDR highlights to the chosen peak."}},
    {"ExperimentalHDR",{"HDR requires a windowed game and Windows HDR on this display. Turning it off uses the game's SDR sRGB / Rec.709 output."}},
    {"HDRColorSpace",{"scRGB uses linear Rec.709 primaries in a floating-point swapchain. HDR10 converts the final frame to Rec.2020 primaries with PQ in a 10-bit swapchain. The renderer uses scRGB when HDR10 presentation is unavailable."}},
    {"HDRDeband",{"Smooths small brightness steps in world gradients before the interface is drawn. Disable to save four texture samples per pixel."}},
    {"HDRLightBoost",{"Adds up to two stops of light from flames, lamps and nearby luminous effects. Each stop doubles their contribution to illuminated surfaces."}},
    {"HDRLegacyExpansion",{"Up to +2 EV lifts legacy highlights and native aurora emission. At 0, auroras keep their base HDR emission and other legacy details stay unexpanded. UI and Northlight's added twilight emission are excluded. Clipped SDR detail cannot be restored."}},
    {"HDRExposureMode",{"Auto meters the world before bloom and UI. Exposure becomes compensation. Manual uses only the selected EV."}},
    {"HDRPeakMode",{"Auto follows Windows calibration / display metadata, with a 1000 nit fallback. Manual uses your saved per-display peak."}},
    {"HDRWideBloom",{"Adds a wider, softer glow around bright world light. Uses more GPU arithmetic and extra memory. Falls back to compact bloom if resources are unavailable. UI brightness is unchanged."}},
    {"HDRBloomStrength",{"Bloom reads unclipped HDR radiance. Setting 0 removes its halo while preserving the source's brightness."}},
    {"Backend",{"Which Direct3D 9 implementation the renderer runs on. Takes effect after a game restart."}},
    {"NativeGraphicsApi",{"Selects the game's built-in graphics backend after restart. Launch arguments override this setting."}},
    {"NativeFarClipOverride",{"Choose Game default or set the world draw distance in 250-yard steps up to 10,000 yards. Increasing draw distance can increase terrain streaming and rendering work."}},
    {"EngineMode",{"Standard keeps the usual optimizations. Accelerated can also prepare particles in parallel and reuse model data on supported DXVK clients. Off skips engine patches and native shadow and distance overrides. Save and restart the game to apply."}},
    {"NativeLightStay",{"Keeps nearby torch and lamp lighting when their models leave the view. Takes effect after a game restart."}},
    {"NativeMoreLights",{"Raises supported native shaders to eight point-light slots. Takes effect after a game restart."}},
    {"NativeModelLightLimit",{"Maximum native point lights affecting each model or building. Applies live. Separate from Northlight's total light and shadow budgets."}},
    {"NativeTerrainLightLimit",{"Maximum native point lights affecting each terrain chunk. Applies live. More slots improve coverage near groups of lamps. The minimum limit can use the original shader; partial limits retain eight-light arithmetic."}},
    {"terrain_radius",{"How far terrain casts shadows in this region. Larger values cost more GPU time."}},
    {"GI",{"Adds indirect sky light, bounced colors and occlusion from surrounding geometry. Turning it off stops the background lighting solver and leaves the game's ambient lighting."}},
    {"GIStrength",{"Influence of measured sky light, bounced color and occlusion on terrain and objects. 120 fully replaces native ambient; 60 restores the old half blend; up to 240 strengthens the contrast. 0 suspends GI work."}},
    {"GIBrightness",{"Adjusts measured indirect light: negative values darken, positive values brighten. -100 removes it, 0 keeps it unchanged, +100 doubles it. Missing probes keep native lighting; direct sun and lamps are unchanged."}},
    {"GIPrelitMix",{"Scale GI bounce and occlusion on baked surfaces and the visible bottom under water. 0% keeps the original lighting. 100% uses the full probe response. The static prop checkbox controls which props allow occlusion. Direct lamps are independent."}},
    {"GIRoomLightRetention",{"Minimum baked fill kept in fully occluded rooms and under water at full baked lighting blend. At 20%, GI can remove up to 80% of that fill. This leaves GI bounce, direct lamps and water reflections unchanged."}},
    {"GIPreserveRigidRoomLight",{"Protect the distinct baked lighting of rigid props from probe occlusion. Clear this to blend that lighting with probes. Props carrying the room's own lightmap always follow the room light retention setting."}},
    {"AuroraStrength",{"Scales all native Northrend aurora emission and its light: 0 turns it off, 100 is normal, 200 doubles it. Extra green/purple emission strengthens it between sunset and moonrise. Surface illumination requires GI and resident probes; roofs and walls occlude it. Independent of enhanced rain/snow and fog."}},
    {"GIRays",{"Samples the surroundings in more directions for each lighting probe. More rays improve indirect lighting stability and detail, but increase background CPU work."}},
    {"GIBounces",{"How many times indirect light can reflect between surfaces. More bounces carry light farther into enclosed spaces and cost more background CPU time."}},
    {"GIProbeMoveStep",{"Camera movement in yards before the lighting grid moves. Smaller steps follow movement sooner but trigger more frequent background updates."}},
    {"GIDynamicProbes",{"Lets captured characters and other animated geometry affect indirect lighting. Turning it off reduces capture and lighting work; direct character shadows have a separate switch."}},
    {"GIThreads",{"CPU threads available to the background lighting solver. More threads can update lighting sooner, but compete with the game for CPU time. The solver also limits itself to available cores."}},
    {"GIFastBVH",{"Uses the faster geometry traversal path for indirect lighting rays. Leave enabled for normal play; disable to compare against the older tracing path when troubleshooting."}},
    {"GIRayQuery",{"Use Vulkan hardware ray tracing to calculate indirect lighting for static scenery. Requires a restart."}},
    {"GIChunkRadius",{"Geometry tile rings loaded for GI: 1 = 3 x 3 tiles (9), 2 = 5 x 5 (25), 3 = 7 x 7 (49). More tiles let distant probes trace real walls and blockers, at a higher background CPU and memory cost. Save and restart to apply."}},
    {"GIDistance",{"Size of the area covered by indirect lighting around the camera. A larger distance covers more scenery, but needs more memory and background CPU work and takes longer to populate."}},
    {"GIProbeAhead",{"Shifts the indirect lighting grid toward the camera's horizontal viewing direction. Helps prepare lighting ahead of you without enlarging the grid. 0 keeps it centered on the camera."}},
    {"NightBrightness",{"Restores some of the game's ambient light during outdoor nights. 0 keeps Northlight's darker night; 100 restores the native ambient level. Does not brighten daytime, interiors, the sky or water."}},
    {"ContactAO",{"Adds contact shading around corners, creases and overlapping surfaces using the visible scene depth. Turn off if this shading is too heavy or to save its GPU work."}},
    {"AOMethod",{"Chooses how contact shading is calculated. Methods differ in fine detail, halos and GPU cost. Compare them in the same scene; use Strength and Radius to adjust the chosen method's appearance."}},
    {"AOQuality",{"Controls the detail and sampling cost of ambient occlusion. Lower settings reduce GPU work but can lose fine contacts or appear noisier. The difference depends on the AO method."}},
    {"AOStrength",{"Darkness of ambient occlusion: 100 is the normal strength, 0 hides it. Lower this if creases look too dark. Disable Ambient occlusion to skip the effect's processing."}},
    {"AORadius",{"Size of the neighborhood used for contact shading, in hundredths of a yard: 200 means 2 yards. Larger values produce broader shading and can create halos around objects."}},
    {"LocalLightLimit",{"Total budget for nearby lights illuminating the scene and fog, including shadowed lights and equipment. Shadow settings cannot increase this value. Higher values increase rendering work. Outgoing lights can briefly remain while fading out. 0 disables local illumination and its capture."}},
    {"EquipmentLights",{"Adds local lighting from supported equipped items, mounts and effects. Uses their light records and supported particle emitters; a glowing texture alone does not guarantee a light. Shares the local light limit."}},
    {"AutoBumpDistance",{"How far generated surface normals remain visible. Larger distances add detail to more surfaces and increase the number of pixels that need material shading."}},
    {"AutoNormalFilter",{"Selects how normals are generated from diffuse textures on terrain, walls, grass and models. Both choices work with the selected material modes."}},
    {"AutoBumpModels",{"Applies material detail to model objects, including characters, creatures and props. Normal maps change lighting; POM adds apparent texture depth; displacement changes nearby geometry. Higher modes can exaggerate painted texture details."}},
    {"AutoParallaxDepth",{"Apparent depth of texture relief when using Normal maps + POM. 0 looks flat; high values can stretch or distort textures at shallow viewing angles. Does not change the object's silhouette."}},
    {"AutoParallaxDistance",{"How far POM texture relief remains visible before fading out. Larger distances shade more pixels with POM and cost more GPU time. Normal map distance is controlled separately."}},
    {"AutoDisplacementStrength",{"Height of generated relief on terrain and object geometry in displacement mode. Larger values make silhouettes more pronounced, but can distort surfaces whose textures contain painted shadows."}},
    {"AutoDisplacementDistance",{"Distance within which terrain and object geometry receives displacement. Larger distances process more geometry and increase CPU, GPU and memory costs."}},
    {"AutoDisplacementDetail",{"Subdivides terrain and object surfaces to resolve smaller displaced details. Higher levels add many more triangles and can substantially increase geometry work and memory use."}},
    {"AutoModelDisplacementStrength",{"Height of generated relief on model objects in displacement mode. Lower values keep characters and props closer to their original shape; high values can distort thin or painted details."}},
    {"AutoModelDisplacementDistance",{"Distance within which model geometry receives displacement. A larger distance includes more characters and props, increasing geometry work and memory use."}},
    {"AutoModelDisplacementDetail",{"Subdivides model geometry for finer displacement. Higher levels add more triangles, increasing CPU, GPU and memory costs, especially around many characters."}},
    {"AutoHeightPolarity",{"How texture brightness becomes height: 0 uses automatic interpretation, 1 raises bright areas, 2 raises dark areas. Try the opposite polarity if relief looks inverted; this also changes the polarity of model relief."}},
    {"AutoHeightDetails",{"Adjusts the depth of muted surface details and colored accents in automatic mode. Set to 0 for a linear brightness response. Model relief is unaffected."}},
    {"AutoHeightBalance",{"Offsets the generated height profile: 50 is neutral, higher values raise it and lower values recess it. Does not change model displacement."}},
    {"AutoParallaxShadowStrength",{"Darkness of shadows cast by POM relief onto itself. Lower values soften the effect if painted textures look too dark. Requires POM self-shadowing and a material using POM."}},
    {"AutoParallaxShadowSteps",{"Samples used to trace sunlight or moonlight across texture relief. More steps improve self-shadow detail and reduce missed blockers, at a higher GPU cost."}},
    {"AutoCavityStrength",{"Amount of ambient darkening inside texture cracks. Higher values emphasize small recesses, but can double-darken details already painted into the texture. 0 hides cavity shading."}},
    {"AutoMaterialOcclusionDistance",{"Shared range for cavity shading and POM self-shadowing. Larger distances show these details farther away but increase GPU work. Normal maps and POM relief have their own distance settings."}},
    {"ActorShadows",{"Captures characters and other animated objects for detailed shadows, including your own character. Turning it off reduces capture and shadow rendering work; static world shadows remain controlled separately."}},
    {"ActorShadowDetail",{"Adds a dedicated nearby shadow map for finer character detail. Costs extra GPU time and memory. Turning it off keeps the ordinary character shadows."}},
    {"GrassShadows",{"Lets nearby native grass tufts cast shadows. Adds geometry capture and shadow rendering work, most noticeable in dense grass. Requires character shadow capture."}},
    {"ActorShadowRadius",{"Distance from the player focus within which animated objects are selected for shadows. Lower values reduce crowd-related work. 0 removes this distance cap; capture and memory budgets still apply."}},
    {"ActorShadowBudgetMiB",{"Memory budget for selecting character shadow geometry, prioritizing nearby objects. Lower values can omit distant or less important casters. 0 removes this selection cap; the overall capture budget still applies."}},
    {"CaptureBudgetMiB",{"Per-frame limit for captured animated geometry. Lower values reduce capture memory but can omit geometry used by effects. This is not a limit on the game's total RAM usage."}},
    {"MinSkinnedTriangles",{"Ignores animated draws smaller than this triangle count when capturing geometry. Higher values reduce work but can omit small weapons or attachments from effects. 0 keeps small draws eligible."}},
    {"FarShadowInterval",{"Frames between updates of distant world shadows. Higher values save GPU work but make changes in distant shadows take longer to appear."}},
    {"NearShadowInterval",{"Frames between updates of nearby environment shadows. Character shadows still refresh each frame, and camera changes can force an environment refresh. Values above 1 reuse cached results and need extra scratch memory."}},
    {"ShadowDirectionSteps",{"Precision of cached sun and moon directions. Higher values follow the moving light more smoothly but refresh cached shadows more often. Lower values can make shadow direction changes more noticeable."}},
    {"StaticCacheSlices",{"Spreads static shadow cache updates across this many frames. More slices reduce work per update frame but take longer to finish a changed cache. 1 updates it together."}},
    {"ShadowPivotCorrection",{"Keeps nearby shadows aligned when camera zoom or collision moves the view. Leave enabled for normal play; disable only to compare the older shadow positioning."}},
    {"ShadowProvider",{"Northlight uses its own directional cascades and suspends the game's shadow-map preparation and rendering while they are available. Game uses the client's directional shadows and skips Northlight directional passes. AO, GI and local-light shadows keep their own controls. The game's saved Shadow Quality is restored on switching, reset, or leaving the world."}},
    {"ShadowRefreshCpuMs",{"CPU time target shared by directional and lamp shadow maps. When exceeded, a stationary lamp can keep its previous complete shadow for one extra update. 0 disables this scheduling."}},
    {"PointShadowRefreshMs",{"Minimum interval between ordinary local-light shadow updates. Higher values save rendering work but can make moving shadows lag. 0 allows updates every frame; moved or replaced lights can force a refresh."}},
    {"PointShadowFacesPerFrame",{"Directions updated per local-light shadow cube, out of six. Fewer faces spread the work over more frames but can briefly show different shadow ages across directions. Moved or replaced lights require a full refresh."}},
    {"Weather",{"Enhances the game's current rain, snow and sand weather with Northlight effects. Does not force a storm. Turning it off leaves native game weather and disables the related Northlight enhancements."}},
    {"WeatherMemory",{"Reads the game's weather state directly for more reliable intensity and shelter transitions. Off uses texture-based detection as a fallback. Leave enabled unless troubleshooting weather detection."}},
    {"RainFog",{"Strength of the weather-driven atmosphere and lighting response, including fog and storm dimming. 1 is the tuned amount; 0 removes this response and 2 intensifies it. Lens effects have separate controls."}},
    {"FogClouds",{"Adds drifting, low fog banks where the region and weather support them. Uses an additional GPU effect; turn off to reduce its rendering cost."}},
    {"FogCloudDensity",{"Density of drifting fog banks: 100 is normal, 0 makes them invisible. Higher values hide more scenery. Use the Drifting fog banks switch to disable the effect."}},
    {"RainLensStrength",{"Visibility of rain droplets on the camera: 100 is normal, 0 hides them. Actual rain and shelter still determine when droplets appear."}},
    {"SnowLensStrength",{"Visibility of snow clumps on the camera: 100 is normal, 0 hides them. Does not change native world snow particles or the separate edge frost strength."}},
    {"SnowFrostStrength",{"Visibility of accumulated frost around the screen edges: 100 is normal, 0 hides it. Higher values make the edge frost more prominent during snow."}},
    {"SandLensStrength",{"Visibility of sand deposits on the camera: 100 is normal, 0 hides them. Sand weather and shelter still control when the effect appears."}},
    {"SandLensSize",{"Size of sand grains on the camera: 100 keeps the normal size. Larger values make individual grains coarser without changing the weather intensity."}},
    {"WeatherWindDirection",{"360 follows native precipitation. Values 0 to 359 select a world heading in degrees. Changes the direction of supported weather motion; turning the camera does not rotate the wind itself."}},
    {"WeatherWindStrength",{"Strength of wind applied to supported weather motion: 100 is normal, 0 removes this wind force. Does not turn off rain, snow or their gravity."}},
    {"WeatherCameraMotion",{"Makes droplets, snow and sand react when the camera turns or moves. Turn off to keep only wind and natural settling."}},
    {"HorizonHaze",{"Blends distant terrain and the low sky toward the region's fog color. Higher values make the horizon softer; 0 disables this haze. Requires Atmospheric fog."}},
    {"HorizonHazeStart",{"Distance where terrain haze begins, as a percentage of the region's fog end distance. Higher values keep more of the landscape clear before the haze starts."}},
    {"HorizonHazeBand",{"Height of the sky haze band above the horizon, in degrees. Higher values extend the haze farther up the sky."}},
    {"HorizonHazeTerrain",{"Applies horizon haze to distant terrain as well as the sky. Turn off to keep the landscape clearer while retaining the sky's horizon band."}},
    {"CommandStream",{"Records rendering commands on the game thread and executes them on a separate thread. Can help when CPU work limits performance, but needs spare CPU capacity. Required for HDR output."}},
    {"StreamFramesAhead",{"Number of buffered frames allowed ahead of rendering. More buffering can smooth uneven CPU work, but adds input latency and queue memory. Does not set an FPS limit."}},
    {"StreamFrameSkip",{"Drops outdated draws when the render thread falls behind, while retaining state changes and uploads. Can reduce accumulated delay, but skipped frames can make motion less smooth."}},
    {"ColdLampBounds",{"Allows more caster geometry to be scanned within the existing frame budget when a crowded view first needs lamp shadows."}},
    {"ModelNormalSampleGrid",{"Experimental on native D3D9 and packaged DXVK. Skips writes to model-normal pixels that world lighting never samples. The performance effect depends on the GPU and scene."}},
    {"StreamOcclusionLocal",{"Uses the latest completed visibility result instead of waiting for a fresh GPU query. Reduces stalls, but some visibility-dependent effects can react later. Disable when troubleshooting those effects."}},
    {"ReplayJobs",{"Prepares effect work on helper CPU threads. Can help with CPU-heavy scenes when spare cores are available; the intended image is unchanged."}},
    {"FrameDrawGates",{"Skips per-draw checks for effects that are inactive in the current frame. Reduces CPU work without changing enabled effects. Leave on unless troubleshooting."}},
    {"GpuBudgetMs",{"Target GPU time for adaptive effect quality, including fog. A lower budget reduces supported effect detail under load. 0 disables this adaptation. This is not an FPS limiter or a guaranteed cap on total frame time."}},
    {"ActorShadowCpuMs",{"Target CPU time for character shadow work. When exceeded, the adaptive budget reduces the character shadow radius. 0 disables adaptation. Does not cap the game's total CPU time."}},
    {"SpellLayer",{"Preserves supported particles, ribbons and projected spell effects when Northlight shades the world. Keeps casts from being darkened by world lighting. Requires extra draw tracking; disable only to compare or troubleshoot."}},
    {"SpellLayerClasses",{"Which blend types receive spell protection: 1 additive, 2 alpha, 4 multiply, 8 other. Add values to combine them; 15 includes all. Keep 15 for normal play; narrower masks are for troubleshooting."}},
    {"SpellFog",{"Applies Northlight distance fog to supported spell shaders so effects blend with the scene. Coverage depends on the spell shader. Off leaves their native fog behavior."}},
    {"NameMask",{"Protects floating unit names from Northlight world lighting and fog. Does not control HUD brightness. Leave enabled to keep names readable while scene effects are active."}},
    {"DepthFuncAware",{"Respects draw depth-test behavior when deciding which draws receive scene effects. Helps preserve overlays and effects that intentionally ignore depth. Leave enabled unless troubleshooting draw classification."}},
    {"QaSceneCapture",{"Restart to keep the last 15 seconds of D3D9 calls and game snapshots. Ctrl+Alt+F12 saves one replay per session in the background. Requires the x86 QA helper and Command stream. Uses temporary memory and disk space."}},
    {"Diagnostics",{"Writes periodic renderer diagnostics to the log for troubleshooting. Adds logging overhead; normally leave off unless collecting a report."}},
    {"RenderProfile",{"Collects per-pass CPU and GPU timings for the diagnostic log. Requires Diagnostic logging and adds measurement overhead. Enable while investigating performance, then turn off."}},
    {"DiagReplayProbe",{"Repeats nearby character shadow draws on a hidden target to measure their cost. Does not change the scene, but adds GPU work. Use only for a requested diagnostic run."}},
    {"ShadowFateDiagnostics",{"Logs why captured shadow geometry is kept or discarded during budget selection. Useful for missing character shadows; leave off for normal play to avoid extra diagnostic work."}},
    {"SpellTrace",{"Number of frames of detailed spell-draw logging to collect. 0 disables the trace. Use a short trace while reproducing a spell issue; verbose logging adds CPU and disk work."}},
    {"NameMaskDebug",{"Displays the protected unit-name area in magenta. Diagnostic visualization only; turn off for normal play."}},
    {"MemMap",{"Logs snapshots of the game's virtual address space to investigate allocation failures. Adds diagnostic overhead."}},
    {"HDRPaperWhite",{"Brightness of ordinary white world surfaces, in nits. Raise it for a brighter HDR baseline; peak highlights and UI brightness have separate controls. Saved for the current display."}},
    {"HDRUIWhite",{"Brightness of HUD elements and text in HDR, in nits. Independent of world exposure and contrast. Saved for the current display."}},
    {"HDRAutoMinEV",{"Lowest exposure the automatic meter may choose before compensation. A lower value lets bright scenes darken further. Only used in Auto exposure mode."}},
    {"HDRAutoMaxEV",{"Highest exposure the automatic meter may choose before compensation. A higher value lets dark scenes brighten further. Only used in Auto exposure mode."}},
    {"HDRLightAdaptation",{"Seconds to complete 90% of an exposure change when entering brighter scenery. Lower values react faster but can make brightness changes more noticeable. Only used in Auto exposure mode."}},
    {"HDRDarkAdaptation",{"Seconds to complete 90% of an exposure change when entering darker scenery. Lower values reveal dark areas sooner; higher values give a slower eye-adaptation effect. Only used in Auto exposure mode."}},
    // Sun and moon share these controls; their saved values remain independent.
    {"disc",{"Color of the visible sun or moon disc. Changes its appearance in the sky; surface lighting has a separate tint."}},
    {"disc_size",{"Scale of the visible disc and its glow. 1 uses the size from Sky style."}},
    {"disc_gain",{"Brightness multiplier for the visible disc: 1 is unscaled, 0 hides it. Does not change the strength of light falling on surfaces."}},
    {"light",{"Tint for sunlight or moonlight on surfaces. Light tint mix controls how much of this color replaces the region's authored hue while preserving its brightness."}},
    {"light_mix",{"Blends surface light color from the region's authored hue at 0 to the chosen Light tint at 1. Use Light strength to change brightness."}},
    {"light_strength",{"Strength multiplier for sunlight or moonlight on surfaces: 1 is normal. Lower values weaken this lighting; higher values intensify it. Disc brightness and fog illumination are separate."}},
    {"fog_gain",{"Amount of sunlight or moonlight scattered through atmospheric fog. Higher values make illuminated air more prominent without increasing surface light or disc brightness."}},
    {"fog_height_scale",{"Vertical reach of this body's fog illumination. Higher values extend the illuminated atmosphere farther upward. Requires Atmospheric fog."}},
    {"fog_strength",{"Density of this region's fog: 1 is normal, 0 removes it, higher values hide more scenery. Scales ground fog and air together. Air density, rain, fog banks and horizon haze keep their own controls."}},
    {"fog_density",{"Density of atmospheric air: higher values obscure distant scenery and strengthen scattered light together. Blends between the sun and moon profiles over the day. Ground fog and rain keep their own density."}},
    {"horizon_haze",{"Multiplier for horizon haze under this sun or moon profile: 1 uses the global haze strength, 0 removes this contribution. Requires Atmospheric fog and a nonzero global Horizon haze setting."}},
    {"glow_strength",{"Strength of the atmospheric glow around the sun or moon direction. 0 removes this glow. Surface lighting and disc brightness remain separately controlled."}},
    {"glow",{"Custom tint for the atmospheric glow. Glow tint mix controls how much of this color replaces the light's hue."}},
    {"glow_mix",{"Blends glow color from the light's tint at 0 to the chosen Glow tint at 1, preserving brightness. Use Glow strength to change its intensity."}},
    {"Preset",{"Applies a curated quality level across Northlight effects and supported water reflections. Sky style, display and engine settings are kept."}},
    {"SkyCloudCoverage",{"Controls how much ground is shaded by moving clouds in sunlight and moonlight. Set to 0% to remove this extra shading. Requires Enhanced sun, moon & sky."}},
    {"AutoBumpModelMinPixels",{"Skips generated material detail on models smaller than this screen size in pixels. Higher values reduce shading work on distant props."}},
    {"Palette",{"Selects the whole-world appearance and colour grading profile. Regional overrides still apply on top of the selected preset."}},
    {"shadow_contrast",{"Adjusts shadow depth and contrast in this region. Higher values darken shaded areas without changing lit highlights."}},
    {"tone_curve_strength",{"Blends this region's colour grading and tone curve: 0 disables grading here, 1 applies it at full strength."}},
    {"fog_tint",{"Custom colour tint applied to this region's fog at this time of day."}},
    {"fog_tint_strength",{"How strongly the custom fog tint replaces the region's native fog colour at this time of day. 0 keeps the native fog colour."}},
    {"fog_brightness",{"Multiplier for fog brightness in this region at this time of day. 1 keeps the default brightness."}},
    {"vibrance",{"Boosts muted colours more than already saturated ones at this time of day. 0 is neutral."}},
    {"curve",{"Custom control points shaping the tone response for this channel at this time of day."}},
    {"low_input",{"Input brightness where the lower shadow curve bend begins for this channel."}},
    {"low_bend",{"Curvature of the lower shadow toe for this channel. Adjusts how deep shadows roll off."}},
    {"shadow_level",{"Output level at the 25% shadow point on this channel's tone curve."}},
    {"midtone_level",{"Output level at the 50% midtone point on this channel's tone curve."}},
    {"highlight_level",{"Output level at the 75% highlight point on this channel's tone curve."}},
    {"hue_shift",{"Rotates the hue of this colour range in degrees without changing other colours."}},
    {"saturation",{"Adjusts colour intensity within this hue range. Negative values desaturate; positive values enrich."}},
    {"lightness",{"Adjusts brightness within this hue range without shifting other colours."}},
    {"surface_specular",{"Strength of direct sunlight specular highlights on surfaces in this region."}},
    {"wet_stone_specular",{"Strength of direct sunlight specular highlights on wet stone and damp surfaces."}},
    {"terrain_ice",{"Reflective response of icy terrain surfaces to direct sunlight in this region."}},
    {"terrain_snow",{"Bright sparkle and surface response of snowy terrain to direct sunlight in this region."}},
    {"terrain_specular",{"Strength of moonlight specular highlights on terrain in this region."}},
    {"local_surface_specular",{"Strength of specular highlights cast by torches, lanterns and other local lights on surfaces."}},
    {"foliage_transmission",{"Amount of sunlight or moonlight transmitted through translucent tree leaves in this region."}},
    {"Enable",{"Enables Tideglass water, slime and lava rendering. Switching this on or off requires a game restart."}},
    {"ShoreWaves",{"Strength of waves washing up the shore. Set to 0 to turn them off without changing open water."}},
    {"SlimeShoreWaves",{"Strength of the glowing waves along outdoor slime banks. Set to 0 to disable them."}},
    {"WaveStrength",{"Amplitude of Tideglass surface waves. 0 produces calm water; higher values create steeper swells."}},
    {"WaveSpeed",{"Animation speed of Tideglass surface waves. 1 is normal speed."}},
    {"WaveCrestShape",{"Controls the profile of wave crests, shifting between broad rolling swells and sharper ridges."}},
    {"WaveCrestSharpness",{"Sharpens the peaks of Tideglass waves. Higher values create crisper, more choppy crests."}},
    {"FineHighlights",{"Adds fine specular sparkle across water and slime ripples. Turning this off saves GPU work."}},
    {"RippleStrength",{"Intensity of contact ripples created by swimmers, boats and moving objects in water."}},
    {"FoamStrength",{"Visibility of shoreline and contact foam on Tideglass water. 0 hides foam."}},
    {"OpenWaterCrestFoam",{"Amount of whitecap foam forming along open-water wave crests."}},
    {"RainRingStrength",{"Visibility of expanding splash rings on water surfaces during rain."}},
    {"ScreenReflections",{"Enables screen-space reflections on Tideglass water. Off falls back to sky reflections only."}},
    {"ReflectionProducer",{"Chooses what provides scenery reflections on Tideglass water: Host view, Sky only, or World."}},
    {"ReflectionResolution",{"Resolution scale for Tideglass water reflections. Lower percentages reduce GPU cost."}},
    {"ReflectionDistance",{"How far scenery is reflected on Tideglass water. Shorter distances reduce GPU work."}},
    {"ShortReflectionDistance",{"Limits water scenery reflections to a shorter distance to reduce GPU cost."}},
    {"ReflectionSceneryDetails",{"Includes finer scenery and props in Tideglass water reflections. Off reflects larger structures only."}},
    {"Clarity",{"Transparency of Tideglass water. Higher values let you see farther through the surface to the bottom."}},
    {"SurfaceBlur",{"Softens refracted details beneath the water surface with depth. 0 keeps underwater geometry sharp."}},
    {"Reflection",{"Overall strength of reflections on Tideglass water surfaces."}},
    {"NearReflection",{"Strength of reflections at steep viewing angles close to the camera."}},
    {"Underwater",{"Enables Tideglass underwater colour grading, fog and depth effects when submerged."}},
    {"UnderwaterVisibility",{"Maximum viewing distance in yards while submerged under Tideglass water."}},
    {"UnderwaterScenery",{"Applies Tideglass underwater tinting and scattering to submerged scenery."}},
    {"UnderwaterDaylight",{"Controls how strongly sunlight and skylight illuminate the scene while underwater."}},
    {"Slime",{"Replaces native slime liquids with Tideglass animated slime surfaces."}},
    {"Lava",{"Replaces native lava and fel magma with Tideglass glowing magma surfaces."}},
    {"AntiAliasing",{"Smooths jagged edges along Tideglass water shorelines and reflections."}},
    {"Puddles",{"Strength of rain puddles forming on ground surfaces during wet weather. 0 disables puddles."}},
    {"PuddleFillSeconds",{"Time in seconds for rain puddles to accumulate to full coverage once rain starts."}},
    {"PuddleDrySeconds",{"Time in seconds for rain puddles to evaporate after rain stops."}},
    {"RegionalSlime",{"Overrides the Tideglass slime intensity for this region."}},
    {"RegionalSlimeStrength",{"Scales the strength of regional Tideglass slime overrides across zones."}},
};

inline const std::vector<const char*>* helpText(const std::string& key,bool celestial=false,const std::string& section={}){
    if(auto it=Help.find(key);it!=Help.end())return &it->second;
    if(section=="RegionalSlime"){
        if(auto it=Help.find("RegionalSlime");it!=Help.end())return &it->second;
    }
    if(celestial){
        const auto pos=key.find('_');
        if(pos!=std::string::npos){
            const auto rest=key.substr(pos+1);
            if(auto it=Help.find(rest);it!=Help.end())return &it->second;
            const auto pos2=rest.find('_');
            if(pos2!=std::string::npos){
                if(auto it=Help.find(rest.substr(pos2+1));it!=Help.end())return &it->second;
            }
        }
    }
    return nullptr;
}
}
