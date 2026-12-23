// Present-to-present pacing for northlight.vulkan.log: flags intervals far above the recent average and says how much of the
// interval the layer's own hooks took. Timestamps use the log's wall-clock format, so a PACING line lines up with the host's log.
#pragma once
#include "diagnostics_switch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace nlvk {

class FramePacing {
public:
    // Submit hooks and present are separate entry points and never nest. The gi parts are recorded from the world pass,
    // so they are reported on their own and not subtracted from `elsewhere`.
    enum Part{SubmitHook,SubmitDriver,PresentPrep,PresentCall,Acquire,FenceWait,GiFrame,GiLatest,Parts};
    struct Report{std::string spike,summary;};
    static constexpr double SpikeFloorMs=12.0,SpikeRatio=2.5;
    static constexpr unsigned SummaryFrames=600,MaxSpikeLines=1000;

    static uint64_t nowNs(){
        return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    void add(Part part,uint64_t ns){
        ns_[part].fetch_add(ns,std::memory_order_relaxed);
        calls_[part].fetch_add(1,std::memory_order_relaxed);
    }

    // At the top of every present. `layerGpuMs` is the layer's last GPU pass time (negative when unmeasured). The parts
    // reported are those added since the previous present began, so they cover the interval that just ended.
    Report present(uint64_t now,unsigned long long frame,float layerGpuMs){
        std::lock_guard<std::mutex> guard(lock_);
        double ms[Parts];unsigned calls[Parts];
        for(unsigned i=0;i<Parts;++i){
            ms[i]=double(ns_[i].exchange(0,std::memory_order_relaxed))/1e6;
            calls[i]=unsigned(calls_[i].exchange(0,std::memory_order_relaxed));
        }
        Report report;
        const uint64_t before=last_;
        last_=now;
        if(!before)return report;
        const double interval=double(now-before)/1e6;
        const bool spike=average_>0&&interval>=SpikeFloorMs&&interval>=SpikeRatio*average_;
        const double layer=ms[SubmitHook]+ms[PresentPrep]+ms[PresentCall];
        if(spike){
            ++spikes_;
            if(lines_<MaxSpikeLines){
                ++lines_;
                char since[48]="first";
                if(lastSpikeNs_)std::snprintf(since,sizeof since,"%llu presents, %.0f ms",frame-lastSpikeFrame_,double(now-lastSpikeNs_)/1e6);
                char gpu[32]="n/a";
                if(layerGpuMs>=0)std::snprintf(gpu,sizeof gpu,"%.2f ms",double(layerGpuMs));
                char line[640];
                std::snprintf(line,sizeof line,
                    "PACING spike present=%llu interval=%.1f ms avg=%.1f ms since last spike %s | submit %.2f ms (driver %.2f ms, %u calls) present prep %.2f ms call %.2f ms acquire %.2f ms app fence waits %.2f ms elsewhere %.1f ms"
                    " | world pass gi %.2f ms (latest %.2f ms) | layer gpu %s",
                    frame,interval,average_,since,ms[SubmitHook],ms[SubmitDriver],calls[SubmitHook],ms[PresentPrep],ms[PresentCall],ms[Acquire],ms[FenceWait],
                    std::max(0.0,interval-layer-ms[Acquire]-ms[FenceWait]),ms[GiFrame],ms[GiLatest],gpu);
                report.spike=line;
            }else ++suppressed_;
            lastSpikeFrame_=frame;lastSpikeNs_=now;
        }
        average_=average_>0?average_+(std::min(interval,SpikeRatio*average_)-average_)/32.0:interval;
        samples_.push_back(float(interval));
        for(unsigned i=0;i<Parts;++i)sums_[i]+=ms[i];
        if(samples_.size()>=SummaryFrames){
            std::sort(samples_.begin(),samples_.end());
            const auto at=[&](double q){return double(samples_[std::min(samples_.size()-1,size_t(q*double(samples_.size())))]);};
            double total=0;
            for(float s:samples_)total+=double(s);
            const double n=double(samples_.size());
            char line[512];
            std::snprintf(line,sizeof line,
                "PACING summary present=%llu frames=%u avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f ms spikes=%u unlogged spikes=%u"
                " | per frame: submit %.3f ms (driver %.3f) present prep %.3f call %.3f acquire %.3f fence waits %.3f gi %.3f (latest %.3f)",
                frame,unsigned(samples_.size()),total/n,at(.5),at(.95),at(.99),double(samples_.back()),spikes_,suppressed_,
                sums_[SubmitHook]/n,sums_[SubmitDriver]/n,sums_[PresentPrep]/n,sums_[PresentCall]/n,sums_[Acquire]/n,sums_[FenceWait]/n,sums_[GiFrame]/n,sums_[GiLatest]/n);
            report.summary=line;
            samples_.clear();
            sums_.fill(0.0);
            spikes_=0;
        }
        return report;
    }
    // The next present() starts the clock again and drops hook time from before it.
    void pause(){
        std::lock_guard<std::mutex> guard(lock_);
        if(!last_)return;
        last_=0;average_=0;lastSpikeNs_=0;spikes_=0;
        samples_.clear();
        sums_.fill(0.0);
    }

private:
    std::array<std::atomic<uint64_t>,Parts> ns_{},calls_{};
    std::mutex lock_;
    uint64_t last_=0;
    double average_=0;
    std::vector<float> samples_;
    std::array<double,Parts> sums_{};
    uint64_t lastSpikeNs_=0;
    unsigned long long lastSpikeFrame_=0;
    unsigned spikes_=0,lines_=0,suppressed_=0;   // spikes_ per summary window; lines_ and suppressed_ for the session
};

// Adds the time from construction to destruction to one part. Off with Diagnostics=0.
class PacingScope {
public:
    PacingScope(FramePacing& pacing,FramePacing::Part part):pacing_(pacing),part_(part),start_(NorthlightDiagnostics::enabled()?FramePacing::nowNs():0){}
    ~PacingScope(){if(start_)pacing_.add(part_,FramePacing::nowNs()-start_);}
    PacingScope(const PacingScope&)=delete;
    PacingScope& operator=(const PacingScope&)=delete;
private:
    FramePacing& pacing_;
    FramePacing::Part part_;
    uint64_t start_;
};

}   // namespace nlvk
