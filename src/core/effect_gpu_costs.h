#pragma once
#include <array>
#include <cmath>

namespace NorthlightPerformance {
// Count is the number of configurable families. The extra timing bucket covers shared work.
enum class Family : unsigned {AoBloom,Sky,Fog,Shadows,Lights,Gi,Materials,ScreenWeather,Tideglass,Hdr,Settings,Count,Other=Count};
inline constexpr unsigned FamilyCostCount=unsigned(Family::Count)+1;
using FamilyTimes=std::array<double,FamilyCostCount>;

inline const char* familyName(Family family){
    static constexpr const char* names[FamilyCostCount]={"AO and bloom","Sky, haze, celestial and colour","Fog and atmosphere",
        "Directional shadows","Local lights","GI","Materials and surface weather","Screen weather","Tideglass",
        "HDR and presentation","Settings, overlay and diagnostics","Other"};
    return names[unsigned(family)];
}

// An absent interval and an interval below timer resolution are distinct.
// Each host uses the same accumulator, even when GPU results arrive late.
struct FamilyCosts {
    double totalMs;
    FamilyTimes byFamilyMs;

    explicit FamilyCosts(double total):totalMs(total){byFamilyMs.fill(-1);}
    void add(Family family,double ms){
        if(unsigned(family)>=FamilyCostCount||ms<0||!std::isfinite(ms))return;
        auto& value=byFamilyMs[unsigned(family)];
        value=(value<0?0:value)+ms;
        totalMs=(totalMs<0?0:totalMs)+ms;
    }
};

struct EffectGpuCosts:FamilyCosts {
    // GPU execution can overlap between passes.
    bool partial=false;
    EffectGpuCosts():FamilyCosts(-1){}
};
}
