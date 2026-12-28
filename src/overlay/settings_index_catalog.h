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
#ifdef NORTHLIGHT_OVERLAY_VULKAN
    {"Caustics","Caustics strength"},
#endif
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
    {"ShadowStrength","Shadow strength (%)"},{"ShadowSoftness","Penumbra size (%)"},{"ShadowContactRadius","Contact filter radius (0.01 texel)"},
    {"SoftShadows","Contact-hardening shadows (PCSS)"},{"ActorShadows","Character shadows"},{"ContactShadows","Contact Shadows"},{"ActorShadowDetail","Detailed character shadows"},{"GrassShadows","Grass shadows"},{"ActorShadowRadius","Character shadow distance"},
    {"ContactAO","Ambient occlusion"},{"AOMethod","AO method"},{"AOQuality","AO quality"},{"AutoBumpModels","M2 models (all types)"},{"AutoBumpModelMinPixels","Minimum model size (pixels)"},{"AutoMaterialOcclusionDistance","Cavity and self-shadow distance (yards)"},{"AutoModelDisplacementDistance","Model geometry distance (yards)"},{"AutoModelDisplacementDetail","Model subdivision"},{"AutoModelDisplacementStrength","Model height (%)"},{"AutoDisplacementDistance","Terrain and object geometry distance (yards)"},{"AutoDisplacementStrength","Terrain and object height (%)"},{"AutoDisplacementDetail","Terrain and object subdivision"},{"AutoHeightBalance","Height balance (%)"},{"AOStrength","AO strength (%)"},{"AORadius","AO radius (0.01 yd)"},
    {"Weather","Enhanced weather"},{"WeatherMemory","Read native weather state"},{"RainFog","Weather fog strength"},{"RainLens","Rain on camera"},{"RainLensStrength","Rain on camera strength (%)"},{"SnowLens","Snow on camera"},{"SnowLensStrength","Snow on camera strength (%)"},{"FogClouds","Drifting fog banks"},{"FogCloudDensity","Fog density (%)"},{"PointLightFogScatter","Point light scatter (%)"},
    {"HorizonHaze","Horizon haze (%)"},{"HorizonHazeStart","Haze start (%)"},{"HorizonHazeBand","Haze height (degrees)"},{"HorizonHazeTerrain","Haze over terrain"},
    {"Backend","Graphics backend"},{"NativeGraphicsApi","Startup graphics backend"},{"ExperimentalHDR","Enable HDR"},{"HDRPaperWhite","White point (nits)"},{"HDRUIWhite","UI brightness (nits)"},{"HDRMaxNits","Manual peak (nits)"},{"HDRContrast","Contrast"},{"HDRExposure","Exposure / compensation (EV)"},
    {"HDRColorSpace","HDR color space"},{"HDRExposureMode","Exposure mode"},{"HDRPeakMode","Peak mode"},{"HDRWideBloom","Wide soft bloom"},{"HDRBloomStrength","Bloom strength"},{"HDRLegacyExpansion","Legacy highlight expansion (EV)"},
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
    {"GIDistance","GI distance (yards)"},{"GIChunkRadius","GI geometry chunk radius"},{"GIProbeAhead","GI look-ahead (yards)"},{"GIRays","GI rays per probe"},{"GIBounces","GI light bounces"},{"GIThreads","GI solver threads"},{"GIFastBVH","Fast geometry tracing"},{"GIProbeMoveStep","GI update movement step"},{"GIDynamicProbes","Dynamic GI probes"},
    {"SpellLayer","Separate spell effects"},{"SpellLayerClasses","Spell blend types"},{"SpellFog","Fog on spell effects"},{"NameMask","Protect unit names"},{"DepthFuncAware","Respect draw depth tests"},{"terrain_radius","Terrain shadow reach (yards)"},
    {"QaSceneCapture","Record QA scene (15 seconds)"},{"Diagnostics","Diagnostic logging"},{"RenderProfile","Render profiling"},{"DiagReplayProbe","Shadow replay probe"},{"ShadowFateDiagnostics","Shadow lifetime diagnostics"},{"SpellTrace","Spell trace frames"},{"NameMaskDebug","Show name protection mask"},{"MemMap","Address space diagnostics"},
#ifdef NORTHLIGHT_OVERLAY_VULKAN
    {"HeatShimmerCampfires","Campfires"},
    {"HeatShimmerForges","Forges"},
    {"HeatShimmerBonfires","Bonfires"},
    {"HeatShimmerBurningScenery","Burning scenery"},
    {"HeatShimmerVolcanic","Volcanic effects"},
    {"HeatShimmerBraziers","Braziers"},
    {"HeatShimmerLava","Tideglass lava"},
#endif
    {"local_surface_specular","Lamplight highlights"},
};

struct Group { const char* id; const char* title; const char* master; const char* fields; const char* advanced; };
struct Section { const char* id; std::vector<Group> groups; };
inline const std::vector<Section> QualitySections={
    {"lighting",{
        {"gi","Global illumination","GI","GIStrength",
            "GIBrightness GIPrelitMix GIRoomLightRetention GIBounces GIPreserveRigidRoomLight GIDistance GIChunkRadius GIRays GIProbeMoveStep GIDynamicProbes GIThreads GIFastBVH GIProbeAhead"},
        {"ao","Ambient occlusion","ContactAO","AOStrength","AOMethod AOQuality AORadius"},
        {"local","Environment and local lights",nullptr,"NightBrightness LocalLights","LocalLightLimit EquipmentLights"},
        {"filter","World shadows","WorldShadows","SoftShadows ShadowStrength ShadowSoftness ContactShadows",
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
#ifdef NORTHLIGHT_OVERLAY_VULKAN
        {"heatShimmer","Heat shimmer",nullptr,
            "HeatShimmerCampfires HeatShimmerForges HeatShimmerBonfires HeatShimmerBurningScenery "
            "HeatShimmerVolcanic HeatShimmerBraziers HeatShimmerLava",nullptr},
#endif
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
            "HDRExposureMode HDRExposure HDRBloomStrength HDRColorSpace HDRPeakMode HDRMaxNits HDRContrast HDRWideBloom HDRLegacyExpansion HDRAutoMinEV HDRAutoMaxEV HDRLightAdaptation HDRDarkAdaptation"}
};
inline const std::vector<Group> CelestialGroups={
    {"sun","Sun",nullptr,"sun_light_strength",
            "sun_disc_size sun_disc_gain sun_disc sun_light sun_light_mix sun_fog_gain sun_fog_height_scale sun_fog_density sun_horizon_haze sun_glow_strength sun_glow sun_glow_mix sun_surface_specular sun_wet_stone_specular sun_terrain_ice sun_terrain_snow sun_foliage_transmission"},
    {"moon","Moon",nullptr,"moon_light_strength",
            "moon_disc_size moon_disc_gain moon_disc moon_light moon_light_mix moon_fog_gain moon_fog_height_scale moon_fog_density moon_horizon_haze moon_glow_strength moon_glow moon_glow_mix moon_terrain_specular moon_foliage_transmission"}
};
inline const std::vector<Group> WaterGroups={
    {"surface","Water surface",nullptr,"Enable Ripples WaveStrength FoamStrength Puddles",
            "FineHighlights AntiAliasing RainRingStrength WaveSpeed RippleStrength WaveCrestShape WaveCrestSharpness OpenWaterCrestFoam PuddleFillSeconds PuddleDrySeconds"
#ifdef NORTHLIGHT_OVERLAY_VULKAN
            " Caustics"
#endif
            },
    {"reflections","Reflections",nullptr,"ScreenReflections ReflectionScenery ReflectionResolution",
            "ReflectionProducer ReflectionSceneryDetails ReflectionDistance ShortReflectionDistance Reflection NearReflection"},
    {"liquids","Underwater and other liquids",nullptr,"Underwater Clarity",
            "UnderwaterScenery UnderwaterDaylight Slime RegionalSlimeStrength Lava UnderwaterVisibility SurfaceBlur"}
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
}
