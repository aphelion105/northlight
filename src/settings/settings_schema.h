#pragma once
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <unordered_map>
#include "settings_documents.h"
#include "quality_settings.h"
#include "celestial_profiles.h"
#include "appearance_presets.h"
#include "regional_shadow_range.h"
#include "settings_regions.h"

namespace NorthlightSettings {
inline std::string migrateHdr(const std::filesystem::path& root){
    try{Store store(root,3000);const auto before=store.read();auto docs=documents(before);auto values=docs[1].values();
        if(values["renderer"]["hdrpipelineversion"]=="2")return "";
        for(const auto& section:values)for(const auto& key:section.second)
            if(section.first.rfind("hdr.",0)==0||(section.first=="renderer"&&(key.first.rfind("hdr",0)==0||key.first=="experimentalhdr")))docs[1].set(section.first,key.first,nullptr);
        setStartupHdr(docs[1]);
        auto after=before;after[1]={true,docs[1].bytes()};store.commit(before,after);return "";
    }catch(const std::exception& error){return std::string("HDR migration failed: ")+error.what();}
}
inline bool liveQuality(const std::string& key){
    static const std::set<std::string> restart={"QaSceneCapture","CommandStream","StreamFramesAhead","StreamFrameSkip","StreamOcclusionLocal","GIThreads","GIFastBVH","GIRayQuery","GIRays","GIDistance","GIChunkRadius","NameMask","SpellLayer"};
    return restart.count(key)==0;
}
inline NorthlightQuality::Settings liveQualityUpdate(NorthlightQuality::Settings current,const NorthlightQuality::Settings& next){for(const auto& k:NorthlightQuality::Keys)if(liveQuality(k.name))k.set(current,k.get(next));current.preset=next.preset;return NorthlightQuality::effective(current);}
using Values=std::map<std::string,std::map<std::string,std::string>>;
inline std::string explicitValue(const Values& v,const std::string& section,const std::string& key){auto s=v.find(lower(section));if(s==v.end())return "~";auto k=s->second.find(lower(key));return k==s->second.end()?"~":k->second;}
inline std::string explicitValue(const Document& d,const std::string& section,const std::string& key){return explicitValue(d.values(),section,key);}
inline constexpr char NativeFarClipOverride[]="NativeFarClipOverride";
inline constexpr unsigned DrawDistanceStep=250, MaxDrawDistance=10000;
inline unsigned nativeFarClipOverride(const Values& values){
    const auto value=explicitValue(values,"Renderer",NativeFarClipOverride);
    if(value=="1")return MaxDrawDistance; // Previous releases stored a checkbox.
    unsigned yards=0;
    if(!NorthlightQuality::number(value,yards)||yards>MaxDrawDistance||yards%DrawDistanceStep)return 0;
    return yards;
}
struct PuddleSettings {
    float strength=1,fillSeconds=90,drySeconds=240,testRain=-1,caustics=1;
};
struct Config{PuddleSettings puddles;NorthlightQuality::Settings quality;NorthlightCelestialProfiles::Table celestial;std::array<float,NorthlightHdrSettingsContract::Count> hdr=NorthlightHdrSettingsContract::defaults();std::array<unsigned,2> nativeLightLimits{{8,8}};unsigned drawDistanceYards=0;bool tideglassDaylight=true;};
// Only these live inputs can change the worker's GI Request. Display settings
// still apply immediately without cancelling an otherwise identical solve.
inline bool giRequestChanged(const NorthlightQuality::Settings& before,const NorthlightQuality::Settings& after,
                             const NorthlightCelestialProfiles::Table& oldProfiles,const NorthlightCelestialProfiles::Table& newProfiles){
    if(before.celestialEffects!=after.celestialEffects||before.celestialStyle!=after.celestialStyle||before.gi!=after.gi||before.auroraStrength!=after.auroraStrength||(before.giStrength==0)!=(after.giStrength==0)||before.giBounces!=after.giBounces||before.giDynamicProbes!=after.giDynamicProbes||
       before.giProbeMoveStep!=after.giProbeMoveStep||before.giProbeAhead!=after.giProbeAhead||before.shadowDirectionSteps!=after.shadowDirectionSteps)return true;
    const auto sameLight=[](const NorthlightCelestialProfiles::Profile& a,const NorthlightCelestialProfiles::Profile& b){
        for(unsigned s=0;s<2;++s){if(a.mix[s]!=b.mix[s]||a.strength[s]!=b.strength[s])return false;
            for(unsigned c=0;c<3;++c)if(a.light[s][c]!=b.light[s][c])return false;}return true;
    };
    if(!sameLight(oldProfiles.fallback,newProfiles.fallback))return true;
    for(const auto& entry:oldProfiles.zones)if(!sameLight(entry.second,newProfiles.at(entry.first.first,entry.first.second)))return true;
    for(const auto& entry:newProfiles.zones)if(!sameLight(entry.second,oldProfiles.at(entry.first.first,entry.first.second)))return true;
    return false;
}
inline NorthlightQuality::Settings qualityOf(const Document& d,const std::string& legacy){std::istringstream q(d.text()),l(legacy);std::vector<std::string> warnings;return NorthlightQuality::load(&q,&l,warnings);}
inline bool upgradeLightLimits(Document& d){
    std::istringstream input(d.text());std::vector<std::string> warnings;
    if(NorthlightQuality::currentLightLimits(NorthlightQuality::section(input,"Quality",warnings)))return false;
    const auto total=std::to_string(qualityOf(d,"").localLightLimit);const std::string version="2";
    d.set("Quality","LocalLightLimit",&total);d.set("Quality","LocalLightLimitsVersion",&version);return true;
}
inline std::string migrateLightLimits(const std::filesystem::path& root){
    try{Store store(root,3000);const auto before=store.read();if(!before[0].exists)return "";
        auto docs=documents(before);if(!upgradeLightLimits(docs[0]))return "";
        auto after=before;after[0]={true,docs[0].bytes()};store.commit(before,after);return "";
    }catch(const std::exception& error){return std::string("Local light limit migration failed: ")+error.what();}
}
inline bool applyAppearancePreset(NorthlightCelestialProfiles::Table& settings,const std::filesystem::path& directory,
                                  const NorthlightAppearancePresets::Catalog* catalog=nullptr){
    if(settings.palette.empty()||lower(settings.palette)=="default"||(!catalog&&directory.empty()))return true;
    const auto selectedCatalog=catalog?NorthlightAppearancePresets::Catalog{}:NorthlightAppearancePresets::loadSelected(directory,settings.palette);
    const auto* selected=(catalog?*catalog:selectedCatalog).find(settings.palette);
    if(!selected)return false;
    NorthlightCelestialProfiles::Table defaults;
    std::string error;
    std::istringstream factory(kSettingsFactoryCelestial);
    NorthlightCelestialProfiles::parse(factory,defaults,error);
    settings=NorthlightAppearancePresets::compose(settings,selected->table,defaults);
    return true;
}
inline auto hdrOf(const Values& renderer,const std::string& profile=""){
    namespace H=NorthlightHdrSettingsContract;
    auto values=H::defaults();
    for(unsigned i=0;i<values.size();++i){
        const auto section=!profile.empty()&&H::displayKey(i)?"hdr."+profile:"renderer";
        values[i]=H::read(H::Keys[i],explicitValue(renderer,section,H::Keys[i].name));
    }
    return values;
}
inline Config configOf(const Documents& d,const std::string& legacy,bool validate=false,const std::string& hdrProfile="",
                       const std::filesystem::path& directory={},const NorthlightAppearancePresets::Catalog* presets=nullptr){
    Config c;c.quality=qualityOf(d[0],legacy);std::string error;std::istringstream celestial(d[2].text()),shadow(d[3].text());NorthlightRegionalShadow::Table ranges;
    if(!NorthlightCelestialProfiles::parse(celestial,c.celestial,error)&&validate)throw std::runtime_error("Celestial: "+error);
    if(!applyAppearancePreset(c.celestial,directory,presets)&&validate)throw std::runtime_error("Selected appearance preset is unavailable");
    if(!NorthlightRegionalShadow::parse(shadow,ranges,error)&&validate)throw std::runtime_error("Shadow range: "+error);
    auto renderer=d[1].values();const char* limits[]={"nativemodellightlimit","nativeterrainlightlimit"};
    c.drawDistanceYards=nativeFarClipOverride(renderer);
    const auto water=d[WaterFile].values();
    const auto puddle=[&](const char* key,float& value,float low,float high){
        float parsed=0;
        if(NorthlightHdrSettingsContract::parse(explicitValue(water,"Water",key),parsed))
            value=std::clamp(parsed,low,high);
    };
    puddle("Puddles",c.puddles.strength,0,2);
    puddle("Caustics",c.puddles.caustics,0,4);
    puddle("PuddleFillSeconds",c.puddles.fillSeconds,1,3600);
    puddle("PuddleDrySeconds",c.puddles.drySeconds,1,3600);
    puddle("TestRain",c.puddles.testRain,-1,1);
    for(const char* key:{"Enable","Underwater","UnderwaterDaylight"}){
        const auto value=explicitValue(water,"Water",key);
        if(value=="~")continue;
        const auto* digits=value.c_str()+(value[0]=='+'||value[0]=='-');
        const bool hex=digits[0]=='0'&&(digits[1]=='x'||digits[1]=='X');
        char* end=nullptr;
        errno=0;
        const auto setting=std::strtol(value.c_str(),&end,hex?16:10);
        const bool on=errno!=ERANGE&&end!=value.c_str()&&*end==0&&setting!=0&&
            setting>=std::numeric_limits<int>::min()&&setting<=std::numeric_limits<int>::max();
        c.tideglassDaylight&=on;
        if(!on&&std::string_view(key)=="Enable")c.puddles.strength=c.puddles.caustics=0;
    }
    for(unsigned i=0;i<2;++i){unsigned n=8;const auto& raw=renderer["renderer"][limits[i]];
        if(!raw.empty()&&!NorthlightQuality::number(raw,n)){if(validate)throw std::runtime_error("Invalid native light limit");n=8;}
        if(validate&&(n<(i?3u:4u)||n>8))throw std::runtime_error("Native light limit out of range");c.nativeLightLimits[i]=std::clamp(n,i?3u:4u,8u);}
    c.hdr=hdrOf(renderer,hdrProfile);
    return c;
}
inline std::pair<std::string,uint32_t> region(const std::string& section){
    auto suffix=section.find("@inside");
    if(suffix!=section.npos&&suffix+7==section.size())return region(section.substr(0,suffix));
    auto colon=section.find(':');if(colon==section.npos)throw std::runtime_error("Unknown region");auto map=lower(section.substr(0,colon)),id=section.substr(colon+1);
    static const std::map<std::string,std::string> maps={{"azeroth","Azeroth"},{"kalimdor","Kalimdor"},{"expansion01","Expansion01"},{"northrend","Northrend"}};
    if(id=="default"){const auto exact=section.substr(0,colon);if(!NorthlightCelestialProfiles::safeMapName(exact))throw std::runtime_error("Invalid map fallback: "+section);return {exact,0};}
    if(id.empty()||id.size()>6||id.find_first_not_of("0123456789")!=id.npos||std::stoul(id)==0)throw std::runtime_error("Invalid region: "+section);
    if(maps.count(map))return {maps.at(map),uint32_t(std::stoul(id))};
    const auto exact=section.substr(0,colon);if(!NorthlightCelestialProfiles::safeMapName(exact))throw std::runtime_error("Invalid region: "+section);return {exact,uint32_t(std::stoul(id))};
}
inline std::string parentSection(const std::string& s){
    if(s.size()>8&&s.compare(s.size()-8,8,":default")==0)return "default";
    const auto slash=s.find('/');if(slash!=s.npos)return s.substr(0,slash);
    const auto colon=s.find(':');return colon==s.npos?"default":s.substr(0,colon)+":default";
}
inline std::string regionName(const std::string& s){
    if(s.size()>8&&s.compare(s.size()-8,8,":default")==0){const auto map=s.substr(0,s.size()-8);if(!NorthlightCelestialProfiles::safeMapName(map))throw std::runtime_error("Invalid region");return map+":default";}
    auto slash=s.find('/');auto root=region(s.substr(0,slash));
    auto name=root.first+":"+std::to_string(root.second);
    if(slash!=s.npos)name+="/"+std::to_string(region(root.first+":"+s.substr(slash+1)).second);
    if(s.size()>7&&s.compare(s.size()-7,7,"@inside")==0)name+="@inside";
    return name;
}
inline std::string liquidAreaKey(const std::string& section){
    if(section=="default")return section;
    const auto slash=section.find('/');
    if(slash==section.npos)return std::to_string(region(section).second);
    const auto suffix=section.find('@',slash+1);
    return section.substr(slash+1,suffix==section.npos?section.npos:suffix-slash-1);
}
inline const std::vector<std::string> AppearanceKeys=NorthlightAppearancePresets::keys();
inline const std::array<const char*,13> CelestialNames={"disc","disc_size","disc_gain","light","light_mix","light_strength","fog_gain","fog_height_scale","horizon_haze","glow_strength","glow","glow_mix","fog_density"};
inline constexpr const char* CelestialMaterialKeys[]={"sun_surface_specular","sun_wet_stone_specular","sun_terrain_ice",
    "sun_terrain_snow","moon_terrain_specular","local_surface_specular","sun_foliage_transmission","moon_foliage_transmission"};
inline std::string profileValue(NorthlightCelestialProfiles::Profile p,const std::string& key){
    unsigned n=0;float lo=0,hi=0;
    auto* v=NorthlightCelestialProfiles::keyTarget(p,key,n,lo,hi);
    return NorthlightCelestialProfiles::valueText(v,n);
}
inline const NorthlightCelestialProfiles::Profile& profile(const NorthlightCelestialProfiles::Table& t,const std::string& s){if(lower(s)=="default")return t.fallback;
    if(s.size()>8&&s.compare(s.size()-8,8,":default")==0){const auto map=s.substr(0,s.size()-8);const auto i=t.mapFallbacks.find(map);return i==t.mapFallbacks.end()?t.fallback:i->second;}
    auto slash=s.find('/');
    auto r=region(s.substr(0,slash));
    if(slash!=s.npos){auto child=region(r.first+":"+s.substr(slash+1));if(t.zones.count(child))return t.at(child.first,child.second);}
    return t.at(r.first,r.second);}
// The underlying values are the application mode codes in NLS1 snapshots.
enum class ApplyMode : char { FrameBoundary='F', OnSave='S', Restart='R' };

struct Field {
    unsigned file=0;std::string section,key,kind="slider",low="0",high="1",step="1",saved,active,factory,inherited,overrideValue="~",factoryOverride="~",options,origin,parentKey,unconfiguredValue;
    ApplyMode apply=ApplyMode::Restart;
    bool available=true;
    bool hidden=false; // set by a backend filter: the field is not listed at all
    std::map<std::string,std::pair<std::string,bool>> paletteValues;
    bool variesByPreset=false;
    std::array<std::string,3> presetNames{}; // Named enum defaults, independent of the list of choices.
    std::string id()const{return std::string(1,FileIds[file])+"\t"+section+"\t"+key;}
};
// Positions survive moving the snapshot from the worker to the UI. Rebuild
// after backend filtering, which can hide fields or change their order.
using FieldIndex=std::unordered_map<std::string,std::size_t>;
inline FieldIndex indexFields(const std::vector<Field>& fields){
    FieldIndex ids;
    ids.reserve(fields.size());
    for(std::size_t i=0;i<fields.size();++i)ids[fields[i].id()]=i;
    return ids;
}
struct WaterControl { const char* key; float fallback,low,high,step; };
inline constexpr WaterControl WaterControls[]={
    {"WaveStrength",1,0,4,.05f},{"WaveSpeed",1,0,10,.05f},
    {"WaveCrestShape",0,0,1,.05f},{"WaveCrestSharpness",0,0,1,.05f},{"FineHighlights",0,0,1,1},
    {"Ripples",1,0,1,1},{"RippleStrength",1.6f,0,5,.05f},{"FoamStrength",1,0,4,.05f},{"OpenWaterCrestFoam",1,0,1,.05f},
    {"ReflectionResolution",100,50,100,25},{"ReflectionDistance",0,0,2,1},{"ReflectionScenery",0,0,1,1},
    {"ReflectionSceneryDetails",0,0,1,1},{"Clarity",1,.05f,10,.05f},{"SurfaceBlur",1,0,4,.05f},
    {"Reflection",.7f,0,4,.05f},{"NearReflection",.55f,0,1,.05f},
    {"Underwater",1,0,1,1},{"UnderwaterVisibility",35,2,500,1},{"UnderwaterScenery",0,0,1,1},{"UnderwaterDaylight",1,0,1,1},
    {"Slime",1,0,1,1},{"Lava",1,0,1,1},{"AntiAliasing",1,0,1,1},
    {"Caustics",1,0,4,.05f},{"ShoreWaves",1,0,5,.05f},{"SlimeShoreWaves",1,0,2,.05f},
    {"RainRingStrength",1,0,10,.05f},
    {"RegionalSlimeStrength",1,0,1,.01f},
};
inline constexpr WaterControl PuddleControls[]={
    {"Puddles",1,0,2,.05f},
    {"PuddleFillSeconds",90,1,3600,1},
    {"PuddleDrySeconds",240,1,3600,1},
};
inline constexpr WaterControl ExtendedWaterControls[]={
    {"ScreenReflections",1,0,1,1},
    {"ReflectionProducer",0,0,3,1},
};

// Both the shared panel and the ReShade host apply these values. The host
// filters unavailable controls and handles legacy reflection distance keys.
struct WaterTier {
    const char* name; const char* scenery; const char* resolution; const char* distance;
    const char* details; const char* highlights; const char* blur; const char* surfaceEffects;

    template<class Apply> void visit(Apply apply)const{
        apply("ReflectionScenery",scenery);
        apply("ReflectionResolution",resolution);
        apply("ReflectionDistance",distance);
        apply("ReflectionSceneryDetails",details);
        apply("FineHighlights",highlights);
        apply("SurfaceBlur",blur);
        for(const auto* key:{"ShoreWaves","SlimeShoreWaves","Caustics","Puddles","Ripples",
                            "RainRingStrength","UnderwaterDaylight","AntiAliasing"})apply(key,surfaceEffects);
    }
};
inline constexpr WaterTier WaterTiers[]={
    {"Ultra","1","100","2","1","1","1","1"},
    {"Quality","1","100","0","0","1","1","1"},
    {"Balanced","1","75","0","0","0","1","1"},
    {"Performance","0","50","1","0","0","0","0"},
};

inline bool variesByPreset(const NorthlightQuality::Key& k){
    return k.preset[0]!=k.preset[1]||k.preset[1]!=k.preset[2];
}
inline constexpr char AoQualityOptions[]="High,Medium,Low";
inline constexpr char AoMethodOptions[]="SSAO,HDAO,HBAOPlus,GTAO,ASSAO,VBAO";
inline constexpr char WorldShadowResolutionOptions[]="512,1024,2048,4096";
// Case-insensitive match against a comma list of options; unknown values (and "~") stay as written so validation still reports them.
inline std::string canonicalOption(const std::string& value,const std::string& options){
    if(options==AoMethodOptions||options==AoQualityOptions){
        unsigned index=0;
        const bool valid=options==AoMethodOptions?NorthlightQuality::aoNumber(value,index):NorthlightQuality::aoQualityNumber(value,index);
        if(valid){
            std::istringstream input(options);std::string name;
            while(std::getline(input,name,','))if(index--==0)return name;
        }
    }
    if(options=="Default,Forever"){if(value=="0")return "Default";if(value=="1")return "Forever";}
    if(options=="Manual,Auto"){float mode=0;if(NorthlightHdrSettingsContract::parse(value,mode)&&(mode==0||mode==1))return NorthlightHdrSettingsContract::modeName(mode);}
    std::istringstream s(options);std::string o;while(std::getline(s,o,','))if(lower(o)==lower(value))return o;return value;
}
inline constexpr char NativeGraphicsApis[]="auto,vulkan,d3d9ex,d3d9";
inline std::string nativeGraphicsApi(const Values& values){
    const auto value=canonicalOption(explicitValue(values,"Renderer","NativeGraphicsApi"),NativeGraphicsApis);
    return value=="vulkan"||value=="d3d9ex"||value=="d3d9"?value:"auto";
}

// A snapshot can cover hundreds of zones. Resolve the slider metadata
// once per key and reuse only exact values within this snapshot.
struct ProfileColumn {
    std::string key,kind,low,high;
    bool visual;
    std::array<float,NorthlightTone::CurveWords> previous{};
    std::string formatted;
    explicit ProfileColumn(const std::string& name):key(name),visual(NorthlightAppearancePresets::visualKey(name)){
        NorthlightCelestialProfiles::Profile dummy;
        unsigned n=0;float lo=0,hi=0;
        NorthlightCelestialProfiles::keyTarget(dummy,key,n,lo,hi);
        kind=n==3?"rgb":n==NorthlightTone::CurveWords?"curve":"slider";
        low=number(lo);high=number(hi);
    }
    const std::string& value(NorthlightCelestialProfiles::Profile p){
        unsigned n=0;float lo=0,hi=0;
        const auto* v=NorthlightCelestialProfiles::keyTarget(p,key,n,lo,hi);
        if(!v||n>previous.size())throw std::logic_error("Invalid settings column for "+key);
        if(formatted.empty()||std::memcmp(v,previous.data(),sizeof(float)*n)){
            std::copy_n(v,n,previous.data());
            formatted=NorthlightCelestialProfiles::valueText(v,n);
        }
        return formatted;
    }
};

inline std::vector<Field> schema(const Documents& docs,const Documents& initial,const Config& active,const std::string& legacy,const std::string& backendOptions="native,dxvk,dxvk2,legacy",const std::string& hdrProfile="",bool waterInstalled=false,bool embeddedRenderer=false,const std::filesystem::path& directory={},bool waterPuddles=false,
                                 const NorthlightAppearancePresets::Catalog* catalog=nullptr,bool extendedWaterControls=false){
    auto factory=factoryDocuments();const auto available=","+backendOptions+",";
    const std::string factoryBackend=available.find(",dxvk,")!=available.npos?"dxvk":available.find(",dxvk2,")!=available.npos?"dxvk2":"native";factory[1].set("Renderer","Backend",&factoryBackend);
    const auto scanned=catalog||directory.empty()?NorthlightAppearancePresets::Catalog{}:NorthlightAppearancePresets::load(directory);
    const auto* presets=catalog?catalog:directory.empty()?nullptr:&scanned;
    const auto saved=configOf(docs,legacy,false,hdrProfile,directory,presets),defaults=configOf(factory,legacy);
    NorthlightCelestialProfiles::Table localCelestial;
    {std::istringstream input(docs[2].text());std::string error;NorthlightCelestialProfiles::parse(input,localCelestial,error);}
    std::vector<Field> out;
    std::array<Values,FileCount> savedValues,factoryValues,initialValues;
    for(unsigned i=0;i<FileCount;++i){savedValues[i]=docs[i].values();factoryValues[i]=factory[i].values();initialValues[i]=initial[i].values();}
    const auto legacyQuality=qualityOf(Document("[Quality]\nPreset=Quality\n"),legacy);
    // A file from before fog had a value per time sets one for all hours; each per-time field shows it as its own.
    auto written=[](const Values& values,const Field& f){
        auto value=explicitValue(values,f.section,f.key);
        if(value=="~"&&f.file==2)if(const auto allHours=NorthlightCelestialProfiles::allHoursFogKeyOf(f.key);!allHours.empty())value=explicitValue(values,f.section,allHours);
        return value;
    };
    auto add=[&](Field f){f.overrideValue=written(savedValues[f.file],f);f.factoryOverride=written(factoryValues[f.file],f);if(f.kind=="enum")for(auto* v:{&f.overrideValue,&f.factoryOverride,&f.saved,&f.active})*v=canonicalOption(*v,f.options); // readers accept any case; the menu compares exact spellings
        f.origin=f.overrideValue=="~"?"inherited":"override";out.push_back(std::move(f));};
    Field p;p.section="Quality";p.key="Preset";p.kind="enum";p.saved=NorthlightQuality::name(saved.quality.preset);p.active=NorthlightQuality::name(active.quality.preset);p.factory=p.inherited="Quality";p.options="Quality,Balanced,Performance";p.apply=ApplyMode::FrameBoundary;add(p);
    unsigned index=0;
    for(const auto& k:NorthlightQuality::Keys){Field f;f.section="Quality";f.key=k.name;f.kind=k.low==0&&k.high==1?"check":"slider";f.low=std::to_string(k.low);f.high=std::to_string(k.high);
        f.saved=std::to_string(k.get(saved.quality));f.active=std::to_string(k.get(active.quality));f.factory=std::to_string(k.get(defaults.quality));f.apply=liveQuality(k.name)?ApplyMode::FrameBoundary:ApplyMode::Restart;
        f.variesByPreset=variesByPreset(k);
        f.options=std::to_string(k.get(legacyQuality))+","+std::to_string(k.preset[1])+","+std::to_string(k.preset[2]);f.inherited=std::to_string(saved.quality.preset==NorthlightQuality::Preset::Quality?k.get(legacyQuality):k.preset[unsigned(saved.quality.preset)]);
        if(f.key=="AOMethod"){
            f.kind="enum";f.options=AoMethodOptions;
            f.factory=canonicalOption(f.factory,f.options); // add() normalizes saved, active and overrides.
        }
        if(f.key=="CelestialStyle"){f.kind="enum";f.saved=NorthlightQuality::celestialStyleName(saved.quality.celestialStyle);f.active=NorthlightQuality::celestialStyleName(active.quality.celestialStyle);f.factory=f.inherited="Default";f.options="Default,Forever";}
        if(f.key=="AOQuality"){f.kind="enum";f.saved=NorthlightQuality::aoQualityName(saved.quality.aoQuality);f.active=NorthlightQuality::aoQualityName(active.quality.aoQuality);f.factory=NorthlightQuality::aoQualityName(defaults.quality.aoQuality);f.options=AoQualityOptions;}
        if(f.key=="WorldShadowResolution"){
            f.kind="enum";f.options=WorldShadowResolutionOptions;
            f.available=embeddedRenderer;
        }
        if(f.key=="AOMethod"||f.key=="AOQuality"){
            for(unsigned i=0;i<3;++i)f.presetNames[i]=canonicalOption(std::to_string(k.preset[i]),f.options);
            f.inherited=f.presetNames[unsigned(saved.quality.preset)];
        }
        if(f.key=="SkyClouds")f.available=false;
        if(f.key=="QaSceneCapture"){
            f.available=!embeddedRenderer;
#if defined(_WIN64) || defined(NORTHLIGHT_REPLAY_STAND)
            f.available=false;
#endif
        }
        add(f);out.back().origin=std::string(1,saved.quality.origin[index++]);}
    if(embeddedRenderer)
        for(auto& field:out)if(field.key=="ModelNormalSampleGrid")field.available=false;
    Field b;b.file=1;b.section="Renderer";b.kind="enum";
    if(embeddedRenderer){b.key="NativeGraphicsApi";b.saved=nativeGraphicsApi(savedValues[1]);b.active=nativeGraphicsApi(initialValues[1]);b.factory=b.inherited="auto";b.options=NativeGraphicsApis;}
    else{b.key="Backend";b.saved=lower(explicitValue(savedValues[1],b.section,b.key));if(b.saved=="~")b.saved="legacy";b.active=lower(explicitValue(initialValues[1],b.section,b.key));if(b.active=="~")b.active="legacy";b.factory=factoryBackend;b.inherited="legacy";b.options=backendOptions;}
    add(b);
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
    if(!embeddedRenderer){
        Field mode;mode.file=1;mode.section="Renderer";mode.key="EngineMode";mode.kind="enum";
        mode.options="off,standard,accelerated";mode.factory=mode.inherited="standard";
        const auto readMode=[&](const auto& values){
            const auto v=lower(explicitValue(values[1],mode.section,mode.key));
            return v=="~"||v=="standard"?"standard":v=="accelerated"?"accelerated":"off";
        };
        mode.saved=readMode(savedValues);mode.active=readMode(initialValues);
        mode.apply=ApplyMode::Restart;add(mode);
    }
#endif
    Field distance;distance.file=1;distance.section="Renderer";distance.key=NativeFarClipOverride;
    distance.high=std::to_string(MaxDrawDistance);distance.step=std::to_string(DrawDistanceStep);distance.factory=distance.inherited="0";distance.apply=ApplyMode::FrameBoundary;
    distance.saved=std::to_string(saved.drawDistanceYards);distance.active=std::to_string(active.drawDistanceYards);add(distance);
    if(out.back().overrideValue!="~")out.back().overrideValue=distance.saved;
    Field lightStay;lightStay.file=1;lightStay.section="Renderer";lightStay.key="NativeLightStay";lightStay.kind="check";lightStay.factory=lightStay.inherited="1";
    lightStay.saved=explicitValue(savedValues[1],lightStay.section,lightStay.key);if(lightStay.saved=="~")lightStay.saved="1";
    lightStay.active=explicitValue(initialValues[1],lightStay.section,lightStay.key);if(lightStay.active=="~")lightStay.active="1";add(lightStay);
    Field more=lightStay;more.key="NativeMoreLights";more.saved=explicitValue(savedValues[1],more.section,more.key);if(more.saved=="~")more.saved="1";
    more.active=explicitValue(initialValues[1],more.section,more.key);if(more.active=="~")more.active="1";add(more);
    for(unsigned i=0;i<2;++i){Field f;f.file=1;f.section="Renderer";f.key=i?"NativeTerrainLightLimit":"NativeModelLightLimit";f.low=i?"3":"4";f.high="8";f.factory=f.inherited="8";f.apply=ApplyMode::FrameBoundary;
        f.saved=std::to_string(saved.nativeLightLimits[i]);f.active=std::to_string(active.nativeLightLimits[i]);add(f);}
    unsigned hdrIndex=0;for(const auto& key:NorthlightHdrSettingsContract::Keys){Field f;f.file=1;f.section="Renderer";f.key=key.name;f.kind=key.low==0&&key.high==1?"check":"slider";f.low=number(key.low);f.high=number(key.high);f.step=number(key.step);f.factory=f.inherited=number(key.value);f.apply=ApplyMode::FrameBoundary;
        if(!hdrProfile.empty()&&NorthlightHdrSettingsContract::displayKey(hdrIndex))f.section="HDR."+hdrProfile;
        f.saved=number(NorthlightHdrSettingsContract::read(key,explicitValue(savedValues[1],f.section,f.key)));
        f.active=number(active.hdr[hdrIndex]);
        if(NorthlightHdrSettingsContract::mode(key)){f.kind="enum";f.options="Manual,Auto";f.saved=NorthlightHdrSettingsContract::modeName(saved.hdr[hdrIndex]);f.active=NorthlightHdrSettingsContract::modeName(active.hdr[hdrIndex]);f.factory=f.inherited=NorthlightHdrSettingsContract::modeName(key.value);}
        if(hdrIndex==NorthlightHdrSettingsContract::ColorSpace){f.kind="enum";f.options="0,1";}
        ++hdrIndex;add(f);}
    {
        Field f;f.file=2;f.section="Appearance";f.key="Palette";f.kind="enum";f.apply=ApplyMode::FrameBoundary;
        f.factory=f.inherited="Default";f.options="Default";
        std::set<std::string> options{"default"};
        auto option=[&](const std::string& name){if(!name.empty()&&options.insert(lower(name)).second)f.options+=","+name;};
        if(presets)for(const auto& name:presets->names())option(name);
        f.saved=saved.celestial.palette.empty()?"Default":saved.celestial.palette;
        f.active=active.celestial.palette.empty()?"Default":active.celestial.palette;
        option(f.saved);option(f.active);add(std::move(f));
    }
    for(unsigned file=2;file<4;++file){std::set<std::string> sections;if(file==2)sections.insert("default");
        // Keep an existing player's section spelling when the packaged profile
        // adds a parent or interior qualifier for that same AreaTable entry.
        std::set<std::pair<std::string,std::string>> areas;
        if(file==3){sections.insert("default");for(const auto& r:Regions)sections.insert(r.first);}
        if(file==3)for(const auto* values:{&savedValues[file],&factoryValues[file]}){
            for(const auto& entry:*values){
                if(entry.first.empty()||entry.first=="default")continue;
                const auto name=regionName(entry.first);
                if(areas.emplace(name.substr(0,name.find(':')),liquidAreaKey(name)).second)sections.insert(name);
            }
        }
        if(file==2){
            std::set<std::pair<std::string,uint32_t>> listed;
            const auto collect=[&](const NorthlightCelestialProfiles::Table& table){
                for(const auto& row:table.zones){
                    if(listed.insert(row.first).second)
                        sections.insert(NorthlightAppearancePresets::section(table,row.first));
                }
                for(const auto& row:table.mapFallbacks)sections.insert(row.first+":default");
            };
            collect(localCelestial);
            collect(saved.celestial);
            collect(defaults.celestial);
            collect(active.celestial);
            if(presets)for(const auto& preset:presets->entries)collect(preset.table);
        }
        std::vector<ProfileColumn> keys;
        if(file==2){
            keys.reserve(AppearanceKeys.size()+std::size(CelestialMaterialKeys)+2*CelestialNames.size());
            for(const auto& name:AppearanceKeys)keys.emplace_back(name);
            for(const auto* name:CelestialMaterialKeys)keys.emplace_back(name);
            for(auto body:{"sun_","moon_"})for(auto name:CelestialNames)keys.emplace_back(std::string(body)+name);
            // Size the dominant zone table once, allowing for the region and
            // liquid controls that follow. Avoid doubling a near-full snapshot.
            const auto extra=savedValues[WaterFile].find("regionalslime");
            const size_t waterRows=1+std::size(WaterControls)+size_t(embeddedRenderer)+
                (waterPuddles?std::size(PuddleControls):0)+(extendedWaterControls?std::size(ExtendedWaterControls):0);
            const size_t liquid=waterInstalled?sections.size()+waterRows+(extra==savedValues[WaterFile].end()?0:extra->second.size()):0;
            out.reserve(out.size()+sections.size()*keys.size()+std::size(Regions)+1+
                        savedValues[3].size()+factoryValues[3].size()+liquid);
        }
        for(const auto& section:sections){
            if(file==2&&section!="Appearance"){
                const auto& savedZone=profile(saved.celestial,section);
                const auto& activeZone=profile(active.celestial,section);
                const auto& factoryZone=profile(defaults.celestial,section);
                const auto& inherited=section=="default"?savedZone:profile(saved.celestial,parentSection(section));
                const auto& local=profile(localCelestial,section);
                const auto& localKeys=NorthlightAppearancePresets::directKeys(localCelestial,section);
                const auto& factoryKeys=NorthlightAppearancePresets::directKeys(defaults.celestial,section);
                struct Palette {
                    const std::string& name;
                    const NorthlightCelestialProfiles::Profile& zone;
                    const std::set<std::string>& direct;
                };
                std::vector<Palette> palettes;
                if(presets)for(const auto& item:presets->entries)if(lower(item.name)!="default")
                    palettes.push_back({item.name,profile(item.table,section),NorthlightAppearancePresets::directKeys(item.table,section)});
                for(auto& column:keys){
                    Field field;field.file=2;field.section=section;field.key=column.key;field.apply=ApplyMode::FrameBoundary;
                    field.kind=column.kind;field.low=column.low;field.high=column.high;field.step="0.01";
                    field.saved=column.value(savedZone);field.active=column.value(activeZone);
                    field.factory=column.value(factoryZone);field.inherited=column.value(inherited);
                    add(std::move(field));
                    if(!column.visual)continue;
                    auto& f=out.back();
                    const bool direct=factoryKeys.count(f.key)!=0;
                    f.paletteValues["Default"]={f.factory,direct};
                    for(const auto& item:palettes)
                        f.paletteValues[item.name]={column.value(item.zone),item.direct.count(f.key)!=0};
                    if(f.overrideValue!="~"&&localKeys.count(f.key)&&direct&&
                       NorthlightAppearancePresets::sameValue(local,factoryZone,f.key)){
                        f.overrideValue="~";f.origin="inherited";
                    }
                }
            }else{Field f;f.file=3;f.section=section;f.key="terrain_radius";f.low=number(NorthlightRegionalShadow::DefaultRadius);f.high=number(NorthlightRegionalShadow::MaximumRadius);
                auto value=[&](const Values& v){auto s=explicitValue(v,section,f.key);if(s=="~"&&section!="default")s=explicitValue(v,"default",f.key);return s=="~"?f.low:s;};f.saved=value(savedValues[3]);f.active=value(initialValues[3]);f.factory=value(factoryValues[3]);const auto base=explicitValue(savedValues[3],"default",f.key);f.inherited=section=="default"||base=="~"?f.low:base;add(f);}
        }
    }
    if(waterInstalled){
        // "S" values are picked up by Tideglass's existing water.ini watcher after Save.
        // Inherited values are core defaults; factory overrides come from the packaged INIs.
        auto addWater=[&](unsigned file,const WaterControl& control){
            Field f;f.file=file;f.section=file==WaterFile?"Water":"WaterIntegration";f.key=control.key;
            f.low=number(control.low);f.high=number(control.high);f.step=number(control.step);
            f.kind=control.high==1&&control.step==1?"check":"slider";
            f.apply=file==WaterFile?ApplyMode::OnSave:ApplyMode::Restart;f.inherited=number(control.fallback);
            if(f.key=="ReflectionResolution"){f.kind="enum";f.options="100,75,50";}
            if(f.key=="ReflectionDistance"){f.kind="enum";f.options="1,0,2";}
            if(f.key=="ReflectionScenery"||f.key=="ShortReflectionDistance"){f.kind="enum";f.options="0,1";}
            // 1 is a fixed test scene: files may keep it, the panel can't pick it
            if(f.key=="ReflectionProducer"){f.kind="enum";f.options="0,2,3";}
            if(f.key=="ReflectionScenery" && explicitValue(savedValues[file],"Water","ReflectionProducer")=="3")f.inherited="1";
            auto value=[&](const Values& values){
                auto raw=explicitValue(values,f.section,f.key);
                return raw=="~"?f.inherited:raw;
            };
            f.saved=value(savedValues[file]);f.factory=value(factoryValues[file]);
            f.active=file==WaterFile?f.saved:value(initialValues[file]);
            // Hosts that list ScreenReflections as its own row show the scenery value as written.
            const bool legacyOff=!extendedWaterControls && f.key=="ReflectionScenery" && explicitValue(savedValues[file],"Water","ScreenReflections")=="0";
            add(std::move(f));
            auto& row=out.back();
            if(file==WaterFile&&row.kind=="slider"&&row.overrideValue!="~"){
                // Show the numeric value Tideglass uses without changing the saved file.
                float parsed=0;
                if(NorthlightHdrSettingsContract::parse(row.overrideValue,parsed))
                    row.saved=row.active=row.overrideValue=number(std::clamp(parsed,control.low,control.high));
            }
            if(out.back().key=="ReflectionDistance"&&out.back().overrideValue=="~"){
                const auto legacy=explicitValue(savedValues[file],"Water","ShortReflectionDistance");
                char* end=nullptr;
                const long shortDistance=std::strtol(legacy.c_str(),&end,10);
                if(end!=legacy.c_str()&&*end==0){
                    auto& distance=out.back();
                    distance.saved=distance.active=distance.overrideValue=shortDistance!=0?"1":"0";
                    distance.origin="override";
                }
            }
            if(legacyOff){
                Field& reflection=out.back();
                reflection.saved=reflection.active=reflection.overrideValue="0";
                reflection.origin="override";
            }
        };
        addWater(WaterHostFile,{"Enable",0,0,1,1});
        for(const auto& control:WaterControls)addWater(WaterFile,control);
        if(embeddedRenderer)addWater(WaterFile,{"ShortReflectionDistance",0,0,1,1});
        if(waterPuddles)for(const auto& control:PuddleControls)addWater(WaterFile,control);
        if(extendedWaterControls)for(const auto& control:ExtendedWaterControls)addWater(WaterFile,control);
        std::map<std::string,std::string> slimeParents;
        for(const auto& field:out){
            if(field.file==2&&field.key=="shadow_contrast"&&
               !(field.section.size()>8&&field.section.compare(field.section.size()-8,8,":default")==0)){
                const auto id=liquidAreaKey(field.section);
                const auto parent=parentSection(field.section);
                const auto parentId=parent=="default"||(parent.size()>8&&parent.compare(parent.size()-8,8,":default")==0)?"default":liquidAreaKey(parent);
                slimeParents.try_emplace(id,parentId);
            }
        }
        const auto& water=savedValues[WaterFile];
        if(const auto entries=water.find("regionalslime");entries!=water.end())
            for(const auto& [id,value]:entries->second)
                if(id.size()<=6&&id.find_first_not_of('0')!=id.npos&&id.find_first_not_of("0123456789")==id.npos)
                    slimeParents.try_emplace(id,"default");
        const auto general=explicitValue(water,"RegionalSlime","default");
        const auto legacy=explicitValue(water,"Water","RegionalSlimeStrength");
        for(const auto& [id,parent]:slimeParents){
            Field f;f.file=WaterFile;f.section="RegionalSlime";f.key=id;f.step="0.01";f.apply=ApplyMode::OnSave;
            f.parentKey=parent;
            f.unconfiguredValue=id=="1497"?(legacy=="~"?"1":legacy):"0";
            f.inherited=f.unconfiguredValue;
            if(id!="default"){
                if(general!="~")f.inherited=general;
                const auto localParent=explicitValue(water,f.section,parent);
                if(localParent!="~")f.inherited=localParent;
            }
            auto local=explicitValue(water,f.section,id);
            f.saved=f.active=local=="~"?f.inherited:local;
            f.factory=id=="1497"?"1":"0";add(f);
        }
    }
    return out;
}
inline void validateValue(const Field& f,const std::string& value){
    if(value.size()>(f.kind=="curve"?512u:128u)||value.find_first_of("\t\r\n\0",0,4)!=value.npos)throw std::runtime_error("Invalid settings value");
    if(value=="~"){if(f.file==1&&f.key=="Backend"&&(","+f.options+",").find(",legacy,")==std::string::npos)throw std::runtime_error("Legacy backend is not installed; select an available backend");return;}
    if(f.kind=="enum"){std::istringstream s(f.options);std::string v;while(std::getline(s,v,','))if(v==value)return;throw std::runtime_error("Unknown option for "+f.key);}
    if(f.file==2){NorthlightCelestialProfiles::Profile p;if(auto e=NorthlightCelestialProfiles::assignKey(p,f.key,value))throw std::runtime_error(f.key+": "+e);return;}
    if((f.file==1&&std::stof(f.step)<1)||(f.file==WaterFile&&f.kind=="slider")){float n=0;if(!NorthlightHdrSettingsContract::parse(value,n)||n<std::stof(f.low)||n>std::stof(f.high))throw std::runtime_error("Value outside allowed range for "+f.key);return;}
    if(f.file==0&&std::stoi(f.low)<0){int n=0;if(!NorthlightQuality::signedNumber(value,n)||n<std::stoi(f.low)||n>std::stoi(f.high))throw std::runtime_error("Value outside allowed range for "+f.key);return;}
    if(value.empty()||value.find_first_not_of("0123456789")!=value.npos)throw std::runtime_error("Expected an integer for "+f.key);
    auto n=std::stoull(value);if(f.key==NativeFarClipOverride&&n%DrawDistanceStep)throw std::runtime_error("Invalid draw distance increment");
    if(n<std::stoull(f.low)||n>std::stoull(f.high))throw std::runtime_error("Value outside allowed range for "+f.key);
}
inline Documents applyChanges(Documents docs,const std::vector<Field>& fields,const std::string& changes,const FieldIndex* index=nullptr){
    if(changes.size()>131072)throw std::runtime_error("Settings request exceeds 128 KiB");
    const auto local=index?FieldIndex{}:indexFields(fields);
    const auto& known=index?*index:local;
    upgradeLightLimits(docs[0]);
    Values::mapped_type water; // requested [Water] edits
    std::set<std::string> changed;std::istringstream in(changes);std::string line;unsigned count=0;
    while(std::getline(in,line)){if(line.empty())continue;if(++count>1024)throw std::runtime_error("Too many settings changes");auto at=line.rfind('\t');if(at==line.npos)throw std::runtime_error("Malformed settings change");
        auto id=line.substr(0,at),value=line.substr(at+1);
        const auto found=known.find(id);
        if(found==known.end()||!changed.insert(id).second)throw std::runtime_error("Unknown or duplicate setting");
        const auto& f=fields[found->second];
        if(!f.available)throw std::runtime_error(f.key+" is not supported by this renderer build");
        if(value=="@factory")value=f.factoryOverride;validateValue(f,value);
        if(f.file==2&&f.section=="default"&&value!="~"&&!docs[2].values().count("default"))
            docs[2].lines.insert(docs[2].lines.begin(),{"[default]",docs[2].newline});
        if(f.file==2)if(const auto allHours=NorthlightCelestialProfiles::allHoursFogKeyOf(f.key);!allHours.empty()){
            // Editing one time of an all-hours value: write it out as its three per-time values first, so the other
            // two times keep what they had.
            const auto old=explicitValue(docs[2],f.section,allHours);
            if(old!="~"){
                for(const auto& timeKey:NorthlightCelestialProfiles::fogTimeKeys(allHours))
                    if(explicitValue(docs[2],f.section,timeKey)=="~")docs[2].set(f.section,timeKey,&old);
                docs[2].set(f.section,allHours,nullptr);
            }
        }
        if(f.file==2&&value!="~"&&f.section.size()>8&&f.section.compare(f.section.size()-8,8,":default")==0&&!docs[2].values().count(lower(f.section))){
            const auto prefix="["+lower(f.section.substr(0,f.section.find(':')))+":";
            const auto before=std::find_if(docs[2].lines.begin(),docs[2].lines.end(),[&](const auto& item){
                return lower(Document::content(item.text)).rfind(prefix,0)==0;
            });
            if(before!=docs[2].lines.end())docs[2].lines.insert(before,{"["+f.section+"]",docs[2].newline});
        }
        docs[f.file].set(f.section,f.key,value=="~"?nullptr:&value);
        if(f.file==WaterFile&&f.section=="Water")water[f.key]=value;
        if(f.file==3&&value=="~"){
            auto values=docs[3].values();if(values[lower(f.section)].empty())for(auto i=docs[3].lines.begin();i!=docs[3].lines.end();++i)if(lower(Document::content(i->text))=="["+lower(f.section)+"]"){i->text.clear();break;}}
    }
    // These keys affect each other, so the order of the edits in the request must not matter.
    if(water.count("ReflectionDistance"))
        docs[WaterFile].set("Water","ShortReflectionDistance",nullptr);
    else if(const auto edit=water.find("ShortReflectionDistance");edit!=water.end()&&edit->second!="~"){
        // Readers of ReflectionDistance ignore the old switch when both keys are set.
        const auto distance=known.find(std::string(1,FileIds[WaterFile])+"\tWater\tReflectionDistance");
        if(distance!=known.end()&&fields[distance->second].available)
            docs[WaterFile].set("Water","ReflectionDistance",&edit->second);
    }
    // A player who explicitly enables scenery can also restore it on older INIs
    // whose master reflection switch was off. Leave that key alone on unrelated saves.
    if(const auto edit=water.find("ReflectionScenery");edit!=water.end()&&(edit->second=="1"||edit->second=="~")&&
       !water.count("ScreenReflections")&&explicitValue(docs[WaterFile],"Water","ScreenReflections")=="0")
        docs[WaterFile].set("Water","ScreenReflections",nullptr);
    return docs;
}
inline std::string wire(const std::string& value){std::string out;for(auto c:value)switch(c){case '%':out+="%25";break;case '\t':out+="%09";break;case '\r':out+="%0d";break;case '\n':out+="%0a";break;default:out+=c;}return out;}
inline std::string serialize(const std::vector<Field>& fields,const std::string& revision,const std::string& activeRevision){
    std::string out="NLS1\t"+revision+"\t"+activeRevision+"\n";
    for(const auto& f:fields){bool first=true;for(const auto& cell:{std::string("F"),std::string(1,FileIds[f.file]),f.section,f.key,f.kind,f.low,f.high,f.step,f.saved,f.active,f.factory,f.overrideValue,std::string(1,static_cast<char>(f.apply)),f.options,f.origin,f.inherited,f.factoryOverride,std::string(f.available?"1":"0")}){if(!first)out+='\t';first=false;out+=wire(cell);}out+='\n';}
    return out;
}
} // namespace NorthlightSettings
