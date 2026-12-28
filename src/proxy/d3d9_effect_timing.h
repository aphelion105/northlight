#pragma once
#include "gpu_profile.h"
#include "performance_monitor.h"
#include "effect_cpu_costs.h"
#include <cstring>

namespace NorthlightD3D9Timing {
namespace P=NorthlightPerformance;
using P::Family;

struct Pass {Family family;const char* name;};
// Only leaf intervals are counted. The "FogMarch" and "WorldComposite"
// diagnostic aggregates repeat the same queries and are never submitted here.
inline Pass describe(const char* label){
    struct Entry {const char* label;Family family;const char* name;};
    static constexpr Entry passes[]={
        {"DepthResolve",Family::Other,"Scene setup and depth resolve"},
        {"MaterialCapture",Family::Materials,"Material capture"},
        {"ModelNormals",Family::Materials,"Model normals"},
        {"RainMask",Family::Materials,"Rain mask and colour"},
        {"WaterMask",Family::Tideglass,"Water masks and preparation"},
        {"TideglassPuddles",Family::Tideglass,"Puddles"},
        {"TideglassCausticBounce",Family::Tideglass,"Caustic bounce"},
        {"Tideglass",Family::Tideglass,"Water surface"},
        {"WaterShimmer",Family::Tideglass,"Lava heat shimmer"},
        {"HeatShimmer",Family::Lights,"Heat shimmer"},
        {"PreCelestial",Family::Other,"Scene preparation"},
        {"CelestialDiscs",Family::Sky,"Celestial discs and clouds"},
        {"HDRCelestial",Family::Sky,"HDR celestial discs and clouds"},
        {"CelestialVeil",Family::Sky,"Celestial veil"},
        {"WorldAppearance",Family::Sky,"Scene colour grade"},
        {"SceneCopy",Family::Other,"Scene colour copy"},
        {"AOClear",Family::AoBloom,"Clear occlusion"},
        {"AOActorPrepare",Family::AoBloom,"Actor occlusion preparation"},
        {"AO",Family::AoBloom,"Ambient occlusion"},
        {"AOBlurSetup",Family::AoBloom,"Occlusion filter setup"},
        {"AOBlur",Family::AoBloom,"Occlusion filter"},
        {"AOComposite",Family::AoBloom,"Occlusion and bloom composite"},
        {"ContactBloom",Family::AoBloom,"Contact bloom"},
        {"WorldUpload",Family::Other,"World upload"},
        {"WorldSetup",Family::Other,"World setup"},
        {"StaticCasterUpload",Family::Shadows,"Static caster upload"},
        {"SunNear",Family::Shadows,"Sun near cascade"},
        {"SunNearReplays",Family::Shadows,"Sun near replays"},
        {"SunNearLoop",Family::Shadows,"Sun near loop"},
        {"SunFar",Family::Shadows,"Sun far cascade"},
        {"MoonNear",Family::Shadows,"Moon near cascade"},
        {"MoonNearReplays",Family::Shadows,"Moon near replays"},
        {"MoonFar",Family::Shadows,"Moon far cascade"},
        {"ShadowHistory",Family::Shadows,"Shadow history"},
        {"SunActor",Family::Shadows,"Sun actor casters"},
        {"MoonActor",Family::Shadows,"Moon actor casters"},
        {"ActorTiles",Family::Shadows,"Actor shadow tiles"},
        {"ActorShadow",Family::Shadows,"Actor shadows"},
        {"ShadowFilter",Family::Shadows,"Shadow filter"},
        {"ContactShadows",Family::Shadows,"Contact shadows"},
        {"WorldNormals",Family::Materials,"World normals"},
        {"WorldNormalsView",Family::Settings,"World normals preview"},
        {"LocalCasterUpload",Family::Lights,"Local caster upload"},
        {"PointShadow",Family::Lights,"Point light shadows"},
        {"LocalLights",Family::Lights,"Local light resolve"},
        {"PointLight",Family::Lights,"Point lighting"},
        {"WorldLightingGI",Family::Gi,"Directional lighting + GI (fused)"},
        {"WorldLighting",Family::Shadows,"Directional lighting"},
        {"GI",Family::Gi,"Indirect lighting"},
        {"RemovalSmooth",Family::Other,"Light removal smoothing"},
        {"TemporalLight",Family::Other,"Temporal lighting"},
        {"FogAtlasInject",Family::Fog,"Fog volume injection"},
        {"FogAtlasTemporal",Family::Fog,"Fog volume history"},
        {"FogAtlasResolve",Family::Fog,"Fog volume resolve"},
        {"FogMarch",Family::Fog,"Fog ray march"},
        {"FogClouds",Family::Fog,"Volumetric clouds"},
        {"FogTemporal",Family::Fog,"Temporal fog"},
        {"FogBlur",Family::Fog,"Fog filter"},
        {"Fog",Family::Fog,"Atmospheric fog"},
        {"WorldCompositeMain",Family::Other,"World composite (fused)"},
        {"WorldCompositeRooms",Family::Other,"Room composite (fused)"},
        {"WorldCompositeUnlit",Family::Other,"Unlit composite (fused)"},
        {"MaterialDetail",Family::Materials,"Surface detail"},
        {"Spells",Family::Other,"Deferred spell replay"},
        {"Precipitation",Family::ScreenWeather,"Precipitation"},
        {"WeatherLens",Family::ScreenWeather,"Weather lens"},
        {"HDRBase",Family::Hdr,"Legacy HDR decode"},
        {"HDRNameContrast",Family::Hdr,"Name contrast"},
        {"HDRPrepare",Family::Hdr,"HDR preparation"},
        {"HDRResolve",Family::Hdr,"HDR scene resolve"},
        {"HDRExposure",Family::Hdr,"Exposure adaptation"},
        {"HDRBloom",Family::Hdr,"HDR bloom"},
        {"HDROutput",Family::Hdr,"HDR grade and output"},
        {"HDRFinish",Family::Hdr,"HDR state restore"},
        {"HDRInterface",Family::Hdr,"Interface resolve"},
        {"Overlay",Family::Settings,"Settings and HUD"},
        {"ReplayProbe",Family::Settings,"Replay probe"},
        {"EffectsFinish",Family::Other,"Effects cleanup"},
        {"WeatherFinish",Family::ScreenWeather,"Weather cleanup"}
    };
    if(std::strncmp(label,"FogAtlasPrefix",14)==0)return {Family::Fog,"Fog volume integration"};
    for(const auto& item:passes)if(std::strcmp(label,item.label)==0)return {item.family,item.name};
    return {Family::Other,label};
}

// Only created while the live panel or HUD has a monitor lease. The scene
// profiler keeps its diagnostic cadence and its optional nested timestamps.
class Recorder final:public NorthlightGpuProfile::PassObserver {
    NorthlightGpuProfile ring_;
    uint64_t (*clock_)();
    uint64_t serial_=0,resolved_=0,start_=0,received_=0;
    bool started_=false,active_=false;
    P::EffectCpuCosts cpu_{};
    P::EffectGpuCosts gpu_{};
    P::EffectDetails gpuDetails_{};
    void start(){
        // Resuming after game UI or ordinary scene work must exclude that gap.
        if(started_)ring_.mark("Gap");
        else{ring_.beginFrame(++serial_,true);started_=true;}
        active_=true;start_=clock_();
    }
    void resolved(uint64_t frame,const char (*labels)[40],const uint64_t* ticks,
                  unsigned marks,uint64_t frequency,bool overflow) override{
        if(frame<=resolved_)return; // slots can become readable out of order
        resolved_=frame;received_=clock_();gpu_={};gpu_.partial=overflow;gpuDetails_.clear();
        for(unsigned i=0;i<marks;++i){
            if(!std::strcmp(labels[i],"Gap"))continue;
            const auto pass=describe(labels[i]);
            const double ms=double(ticks[i+1]-ticks[i])*1000./double(frequency);
            gpu_.add(pass.family,ms);gpuDetails_.add(pass.family,pass.name,-1,ms);
        }
    }
public:
    P::Frame sample;
    int64_t tick=0;
    bool eligible=false;
    Recorder(IDirect3DDevice9* device,uint64_t (*clock)()):ring_(device,"GPU monitor",0,this),clock_(clock){}
    ~Recorder()override{ring_.endFrame();}
    void stage(const char* label) override{
        if(!active_)return;
        const auto now=clock_();
        ring_.mark(label);
        const auto pass=describe(label);
        const double ms=now>=start_?double(now-start_)*1e-6:0;
        cpu_.totalMs+=ms;cpu_.byFamilyMs[unsigned(pass.family)]+=ms;
        sample.details.add(pass.family,pass.name,ms);
        start_=clock_();
    }
    class Scope {
        Recorder* recorder_;
        NorthlightGpuProfile* source_;
        const char* tail_;
    public:
        Scope(Recorder* recorder,const char* tail,NorthlightGpuProfile* source=nullptr)
            :recorder_(recorder),source_(source),tail_(tail){
            if(!recorder_)return;
            recorder_->start();
            if(source_)source_->observeStages(recorder_);
        }
        Scope(const Scope&)=delete;
        ~Scope(){
            if(!recorder_)return;
            if(source_)source_->observeStages(nullptr);
            recorder_->stage(tail_);recorder_->active_=false;
        }
        void mark(const char* label){if(recorder_)recorder_->stage(label);}
    };
    void finish(){
        ring_.endFrame();ring_.poll();
        const auto now=clock_();
        const bool available=gpu_.totalMs>=0&&now>=received_&&now-received_<1000000000;
        // Preserve the original effects-only interval and CPU budget span.
        const double cpu=sample.effectsCpuMs,gpu=sample.effectsGpuMs;
        P::setFamilyCosts(sample,started_?&cpu_:nullptr,available?&gpu_:nullptr);
        sample.effectsCpuMs=cpu;sample.effectsGpuMs=gpu;
        if(available)sample.details.merge(gpuDetails_);
        started_=false;cpu_={};
    }
};
}
