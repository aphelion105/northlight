#pragma once
#include "effect_gpu_costs.h"
#include <atomic>
#include <chrono>
#include <cstdint>

namespace NorthlightPerformance {
using FamilyCpuTotals=std::array<std::atomic<std::int64_t>,FamilyCostCount>;   // nanoseconds

// Elapsed time on one thread, charged to one family at a time. Time outside any CpuFamilyScope goes to Other.
// A clock made while the thread already has one stays off, the outer clock counts that time.
class FamilyCpuClock {
    inline static thread_local FamilyCpuClock* active_=nullptr;
    FamilyCpuTotals& totals_;
    const bool enabled_;
    bool running_=false;
    Family family_=Family::Other;
    std::int64_t start_=0;
    friend class CpuFamilyScope;

    static std::int64_t nowNs(){
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void charge(){
        if(!running_)return;
        const auto now=nowNs();
        totals_[unsigned(family_)].fetch_add(now-start_,std::memory_order_relaxed);
        start_=now;
    }
    Family change(Family family){
        const Family previous=family_;
        if(family!=previous){charge();family_=family;}
        return previous;
    }
public:
    FamilyCpuClock(FamilyCpuTotals& totals,bool enabled):totals_(totals),enabled_(enabled&&!active_){
        if(enabled_){active_=this;resume();}
    }
    FamilyCpuClock(const FamilyCpuClock&)=delete;
    FamilyCpuClock& operator=(const FamilyCpuClock&)=delete;
    ~FamilyCpuClock(){if(enabled_){pause();active_=nullptr;}}
    void resume(){if(enabled_&&!running_){start_=nowNs();running_=true;}}
    void pause(){charge();running_=false;}
};

// Charges this thread's clock to a family until the scope ends. Does nothing without a clock.
class CpuFamilyScope {
    FamilyCpuClock* const clock_=FamilyCpuClock::active_;
    Family previous_=Family::Other;
public:
    explicit CpuFamilyScope(Family family){if(clock_)previous_=clock_->change(family);}
    CpuFamilyScope(const CpuFamilyScope&)=delete;
    CpuFamilyScope& operator=(const CpuFamilyScope&)=delete;
    ~CpuFamilyScope(){if(clock_)clock_->change(previous_);}
};

struct EffectCpuCosts {
    double totalMs=0;
    FamilyTimes byFamilyMs{};
};
inline EffectCpuCosts takeCpuCosts(FamilyCpuTotals& totals){
    EffectCpuCosts costs;
    for(unsigned i=0;i<FamilyCostCount;++i){
        costs.byFamilyMs[i]=double(totals[i].exchange(0,std::memory_order_relaxed))*1e-6;
        costs.totalMs+=costs.byFamilyMs[i];
    }
    return costs;
}
}
