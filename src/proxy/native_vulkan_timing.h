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
        {S::HdrBloom,F::Hdr,"hdr-bloom","HDR bloom"},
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
    const bool cpuReady=timing.serial&&P::EffectDetails::valid(timing.cpuMs);
    const bool gpuReady=timing.serial&&P::EffectDetails::valid(timing.gpuMs);
    for(const auto& label:vulkanTimingLabels){
        const auto& stage=timing.stages[unsigned(label.stage)];
        if(!stage.intervals)continue;
        if(cpuReady)cpu.add(label.family,stage.cpuMs);
        if(gpuReady)gpu.add(label.family,stage.gpuMs);
        frame.details.add(label.family,label.name,cpuReady?stage.cpuMs:-1,gpuReady?stage.gpuMs:-1);
    }
    // Preserve the host totals and expose intervals without an explicit stage.
    const auto remainder=[](P::FamilyCosts& costs,double total){
        const double ms=total-std::max(0.,costs.totalMs);
        if(ms>1e-6)costs.add(P::Family::Other,ms);
        costs.totalMs=total;
        return ms>1e-6?ms:-1.;
    };
    frame.details.add(P::Family::Other,"Shared frame work",cpuReady?remainder(cpu,timing.cpuMs):-1,
                      gpuReady?remainder(gpu,timing.gpuMs):-1);
    P::setFamilyCosts(frame,cpuReady?&cpu:nullptr,gpuReady?&gpu:nullptr);
}
}
