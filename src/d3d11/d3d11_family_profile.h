#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include "effect_cpu_costs.h"
#include "performance_monitor.h"

namespace nl11 {
using CostFamily=NorthlightPerformance::Family;
class FamilyPass;

// Only the immediate context records Northlight draws. Keep one disjoint
// interval per sampled frame and never wait for the GPU or flush the driver.
class FamilyProfile {
    static constexpr unsigned Capacity=96,Depth=3;
    using Query=Microsoft::WRL::ComPtr<ID3D11Query>;
    using Clock=std::chrono::steady_clock;
    struct Range {
        Query start,stop;
        CostFamily family{};
        const char *name=nullptr; // All labels are string literals.
    };
    struct Sample {
        struct Count {
            const char *last=nullptr;
            unsigned repeats=0,total=0;
        };
        Query disjoint;
        Range ranges[Capacity];
        unsigned count=0;
        std::array<Count,NorthlightPerformance::FamilyCostCount> perFamily{};
        bool partial=false,eligible=true;
    };
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Sample samples_[Depth];
    unsigned oldest_=0,pending_=0;
    Sample *writing_=nullptr;
    NorthlightPerformance::EffectCpuCosts cpu_;
    NorthlightPerformance::EffectDetails details_;
    friend class FamilyPass;
    FamilyPass *active_=nullptr;

    Range *start(CostFamily family,const char *name) {
        if (!writing_) return nullptr;
        auto &sample=*writing_;
        // A long run of material draws must not exhaust the timestamps
        // needed for later fog, postprocessing and presentation passes.
        auto &count=sample.perFamily[unsigned(family)];
        if (count.last!=name) {count.last=name;count.repeats=0;}
        if (sample.count==Capacity || count.total>=16 || count.repeats>=4) {
            sample.partial=true;
            return nullptr;
        }
        ++count.repeats;
        ++count.total;
        if (!sample.count) context_->Begin(sample.disjoint.Get());
        auto &range=sample.ranges[sample.count++];
        range.family=family; range.name=name;
        context_->End(range.start.Get());
        return &range;
    }

    bool read(NorthlightPerformance::EffectGpuCosts &gpu) {
        if (!pending_) return false;
        const auto &sample=samples_[oldest_];
        constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clocks{};
        const auto status=context_->GetData(sample.disjoint.Get(),&clocks,sizeof clocks,flags);
        if (status==S_FALSE) return false;
        bool valid=sample.eligible && status==S_OK && !clocks.Disjoint && clocks.Frequency;
        UINT64 ticks[Capacity][2]{};
        for (unsigned i=0;valid && i<sample.count;++i) {
            const auto &range=sample.ranges[i];
            const auto a=context_->GetData(range.start.Get(),&ticks[i][0],sizeof(UINT64),flags);
            const auto b=context_->GetData(range.stop.Get(),&ticks[i][1],sizeof(UINT64),flags);
            if (a==S_FALSE || b==S_FALSE) return false;
            valid=a==S_OK && b==S_OK && ticks[i][1]>=ticks[i][0];
        }
        oldest_=(oldest_+1)%Depth;
        --pending_;
        if (!valid) return false;
        gpu.partial=sample.partial;
        for (unsigned i=0;i<sample.count;++i) {
            const auto &range=sample.ranges[i];
            const double ms=1000.0*(ticks[i][1]-ticks[i][0])/clocks.Frequency;
            gpu.add(range.family,ms);
            details_.add(range.family,range.name,-1,ms);
        }
        return true;
    }
public:
    // The existing opt-in diagnostic profilers own their own disjoint
    // intervals. Keep CPU measurements available while they run.
    FamilyProfile(ID3D11Device *device,ID3D11DeviceContext *context,bool gpu):context_(context) {
        if (!gpu) return;
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT,0}, stamp{D3D11_QUERY_TIMESTAMP,0};
        for (auto &sample:samples_) {
            if (FAILED(device->CreateQuery(&span,&sample.disjoint))) return;
            for (auto &range:sample.ranges)
                if (FAILED(device->CreateQuery(&stamp,&range.start)) ||
                    FAILED(device->CreateQuery(&stamp,&range.stop))) return;
        }
        writing_=&samples_[0];
    }
    ~FamilyProfile() {
        if (writing_ && writing_->count) context_->End(writing_->disjoint.Get());
    }
    void present(NorthlightPerformance::Frame &frame,bool eligible=true) {
        NorthlightPerformance::EffectGpuCosts gpu;
        const bool available=read(gpu);
        if (writing_ && writing_->count) {
            // GPU timestamps from a capture must not enter the next eligible frame.
            writing_->eligible=eligible;
            context_->End(writing_->disjoint.Get());
            ++pending_;
        }
        if (writing_ || pending_) {
            writing_=pending_==Depth?nullptr:&samples_[(oldest_+pending_)%Depth];
            if (writing_) {
                writing_->count=0;
                writing_->perFamily={};
                writing_->partial=false;
            }
        }
        NorthlightPerformance::setFamilyCosts(frame,&cpu_,available?&gpu:nullptr);
        frame.at=NorthlightPerformance::nowMs();
        frame.details=details_;
        cpu_={};
        details_.clear();
    }
};

// Pause the parent while a nested stage runs. Each CPU interval and each
// pair of GPU timestamps belongs to exactly one pass, including early exits.
class FamilyPass {
    FamilyProfile *profile_;
    FamilyPass *parent_=nullptr;
    CostFamily family_;
    const char *name_;
    bool gpu_;
    FamilyProfile::Range *range_=nullptr;
    FamilyProfile::Clock::time_point start_;
    void resume() {
        range_=gpu_?profile_->start(family_,name_):nullptr;
        start_=FamilyProfile::Clock::now();
    }
    void pause() {
        const double ms=std::chrono::duration<double,std::milli>(FamilyProfile::Clock::now()-start_).count();
        if (range_) profile_->context_->End(range_->stop.Get());
        profile_->cpu_.add(family_,ms);
        profile_->details_.add(family_,name_,ms);
    }
public:
    FamilyPass(FamilyProfile *profile,CostFamily family,const char *name,bool gpu=true):
        profile_(profile),family_(family),name_(name),gpu_(gpu) {
        if (!profile_) return;
        parent_=profile_->active_;
        if (parent_) parent_->pause();
        profile_->active_=this;
        resume();
    }
    FamilyPass(const FamilyPass&)=delete;
    FamilyPass& operator=(const FamilyPass&)=delete;
    ~FamilyPass() {
        if (!profile_) return;
        pause();
        profile_->active_=parent_;
        if (parent_) parent_->resume();
    }
    void next(CostFamily family,const char *name,bool gpu=true) {
        if (!profile_) return;
        pause();
        family_=family; name_=name; gpu_=gpu;
        resume();
    }
};
}
