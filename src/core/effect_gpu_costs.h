#pragma once
#include <array>

namespace NorthlightPerformance {
// Count is the number of configurable families. The extra timing bucket covers shared work.
enum class Family : unsigned {AoBloom,Sky,Fog,Shadows,Lights,Gi,Materials,ScreenWeather,Tideglass,Hdr,Settings,Count,Other=Count};
inline constexpr unsigned FamilyCostCount=unsigned(Family::Count)+1;
using FamilyGpuTimes=std::array<double,FamilyCostCount>;

inline const char* familyName(Family family){
    static constexpr const char* names[FamilyCostCount]={"AO and bloom","Sky, haze, celestial and colour","Fog and atmosphere",
        "Directional shadows","Local lights","GI","Materials and surface weather","Screen weather","Tideglass",
        "HDR and presentation","Settings, overlay and diagnostics","Other"};
    return names[unsigned(family)];
}

struct EffectGpuCosts {
    // Sum of measured pass durations. GPU execution can overlap between passes.
    double totalMs=-1;
    FamilyGpuTimes byFamilyMs{};
    bool partial=false;

    void add(Family family,double ms){
        if(totalMs<0)totalMs=0;
        totalMs+=ms;
        byFamilyMs[unsigned(family)]+=ms;
    }
};
}
