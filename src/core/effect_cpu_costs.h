#pragma once
#include "effect_detail_costs.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

namespace NorthlightPerformance {
using FamilyCpuTotals=std::array<std::atomic<std::int64_t>,FamilyCostCount>;   // nanoseconds

// Recording threads share a device. Never wait for another thread to publish
// a breakdown. Family totals stay complete even when a detail sample is lost.
class CpuDetailCollector {
    std::mutex lock_;
    EffectDetails pending_;
    std::atomic<bool> missed_{false};
public:
    void add(Family family,const char* name,double ms){
        std::unique_lock<std::mutex> guard(lock_,std::try_to_lock);
        if(!guard){missed_.store(true,std::memory_order_relaxed);return;}
        pending_.add(family,name?name:"Preparation and shared work",ms);
    }
    void take(EffectDetails& out){
        std::lock_guard<std::mutex> guard(lock_);
        out=pending_;pending_.clear();
        out.partial|=missed_.exchange(false,std::memory_order_relaxed);
    }
};

// Elapsed time on one thread, charged to one family at a time. Time outside any CpuFamilyScope goes to Other.
// A clock made while the thread already has one stays off, the outer clock counts that time.
class FamilyCpuClock {
    inline static thread_local FamilyCpuClock* active_=nullptr;
    FamilyCpuTotals& totals_;
    const bool enabled_;
    bool running_=false;
    Family family_=Family::Other;
    CpuDetailCollector* details_;
    const char* name_=nullptr;
    std::int64_t start_=0;
    friend class CpuFamilyScope;

    static std::int64_t nowNs(){
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void charge(){
        if(!running_)return;
        const auto now=nowNs();
        totals_[unsigned(family_)].fetch_add(now-start_,std::memory_order_relaxed);
        if(details_)details_->add(family_,name_,double(now-start_)*1e-6);
        start_=now;
    }
    void change(Family family,const char* name){
        if(family!=family_||name!=name_){charge();family_=family;name_=name;}
    }
public:
    FamilyCpuClock(FamilyCpuTotals& totals,bool enabled,CpuDetailCollector* details=nullptr)
        :totals_(totals),enabled_(enabled&&!active_),details_(details){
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
    const char* name_=nullptr;
public:
    explicit CpuFamilyScope(Family family,const char* name=nullptr){
        if(clock_){
            previous_=clock_->family_;name_=clock_->name_;
            clock_->change(family,name?name:(previous_==family?name_:nullptr));
        }
    }
    CpuFamilyScope(const CpuFamilyScope&)=delete;
    CpuFamilyScope& operator=(const CpuFamilyScope&)=delete;
    ~CpuFamilyScope(){if(clock_)clock_->change(previous_,name_);}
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
