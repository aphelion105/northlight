#pragma once
#include "native_client.h"
#include "performance_monitor.h"

namespace NorthlightNativeClient {
struct VulkanTimingLabel {
    VulkanEffectStage stage;
    NorthlightPerformance::Family family;
    const char* key;
    const char* name;
};

// Keep the benchmark keys stable. The UI describes what the timed interval
// actually includes. Shared draws stay together and are counted once.
inline constexpr auto vulkanTimingLabels=[] {
    using F=NorthlightPerformance::Family;
    using S=VulkanEffectStage;
    return std::array<VulkanTimingLabel,static_cast<unsigned>(S::Count)>{{
        {S::DirectionalShadows,F::Shadows,"directional-shadows","Directional shadow maps"},
        {S::OpaqueLighting,F::Other,"opaque-lighting","Opaque setup and combined lighting"},
        {S::LocalLighting,F::Lights,"local-lighting","Point lights and emitters"},
        {S::ContactAO,F::AoBloom,"contact-ao","Contact AO, filtering and composite"},
        {S::Atmosphere,F::Fog,"atmosphere","Atmosphere and light shafts"},
        {S::LiquidCapture,F::Tideglass,"liquid-capture","Liquid capture and masks"},
        {S::LiquidSurface,F::Tideglass,"liquid-surface","Liquid surfaces and reflections"},
        {S::Underwater,F::Tideglass,"underwater","Underwater lighting"},
        {S::WeatherLens,F::ScreenWeather,"weather-lens","Weather lens"},
        {S::Bloom,F::AoBloom,"bloom","SDR bloom"},
        {S::HDR,F::Hdr,"hdr","HDR decode and exposure"},
        {S::SkyDiscs,F::Sky,"sky-discs","Sky discs"},
        {S::ProbeGI,F::Gi,"probe-gi","Probe acquisition and irradiance"},
        {S::ShadowResolve,F::Shadows,"shadow-resolve","Soft shadow resolve"},
        {S::SurfaceWeather,F::Materials,"surface-weather","Surface weather"},
        {S::LocalShadows,F::Lights,"local-shadows","Point light shadows"},
        {S::HorizonHaze,F::Sky,"horizon-haze","Horizon haze"},
        {S::RegionalFog,F::Fog,"regional-fog","Regional fog"},
        {S::LocalFog,F::Fog,"local-fog","Lamp fog"},
        {S::HdrBloom,F::AoBloom,"hdr-bloom","HDR bloom"},
        {S::HdrGrade,F::Hdr,"hdr-grade","HDR grading and bloom composite"},
        {S::HdrAppearance,F::Sky,"hdr-appearance","Regional colour grading"},
        {S::HdrInterface,F::Hdr,"hdr-interface","HDR interface and presentation"},
    }};
}();
static_assert([] {
    for(unsigned i=0;i<vulkanTimingLabels.size();++i)
        if(unsigned(vulkanTimingLabels[i].stage)!=i||!vulkanTimingLabels[i].key)return false;
    return true;
}());

inline void publishVulkanCosts(NorthlightPerformance::Frame& frame,const VulkanEffectsTiming& timing){
    namespace P=NorthlightPerformance;
    P::EffectCpuCosts cpu;
    P::EffectGpuCosts gpu;
    cpu.totalMs=timing.cpuMs;
    gpu.totalMs=timing.gpuMs;
    cpu.byFamilyMs.fill(-1);
    gpu.byFamilyMs.fill(-1);
    const bool cpuReady=timing.serial&&cpu.totalMs>=0;
    const bool gpuReady=timing.serial&&gpu.totalMs>=0;
    const auto charge=[](double& total,double ms){total=std::max(0.0,total)+ms;};
    double measuredCpu=0,measuredGpu=0;
    for(const auto& label:vulkanTimingLabels){
        const auto& stage=timing.stages[unsigned(label.stage)];
        if(!stage.intervals)continue;
        const auto index=unsigned(label.family);
        if(cpuReady){charge(cpu.byFamilyMs[index],stage.cpuMs);measuredCpu+=stage.cpuMs;}
        if(gpuReady){charge(gpu.byFamilyMs[index],stage.gpuMs);measuredGpu+=stage.gpuMs;}
        frame.details.add(label.family,label.name,cpuReady?stage.cpuMs:-1,gpuReady?stage.gpuMs:-1);
    }
    // The total is authoritative, including any intervals without a stage.
    constexpr auto other=unsigned(P::Family::Other);
    if(cpuReady&&cpu.totalMs-measuredCpu>1e-6)charge(cpu.byFamilyMs[other],cpu.totalMs-measuredCpu);
    if(gpuReady&&gpu.totalMs-measuredGpu>1e-6)charge(gpu.byFamilyMs[other],gpu.totalMs-measuredGpu);
    P::setFamilyCosts(frame,cpuReady?&cpu:nullptr,gpuReady?&gpu:nullptr);
}
}
