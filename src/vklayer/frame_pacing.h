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
    // Outer parts never nest on one thread. The others run inside one: SubmitDriver in SubmitHook, the LampActor steps
    // in LampActorsCpu, that in PointShadowCpu, and that and the gi parts in WorldPassRecord. Only outer parts may be subtracted from the interval.
    enum Part{SubmitHook,SubmitDriver,PresentPrep,PresentCall,Acquire,FenceWait,GiFrame,GiLatest,
              WorldPassRecord,PointShadowCpu,LampActorsCpu,
              LampActorVisit,LampActorCulled,LampActorRoots,LampActorTests,LampActorDraw,Parts};
    static constexpr bool outer(Part part){
        return part==SubmitHook||part==PresentPrep||part==PresentCall||part==Acquire||part==FenceWait||part==WorldPassRecord;
    }
    // Point shadow work recorded into command buffers, and work left out. Totals per summary window.
    enum Work{ShadowPasses,SlotsRecorded,FacesRecorded,SlotsWithoutCasters,SlotsNotDue,SlotsHeld,FacesNotScheduled,
              ActorFacesReached,ActorFacesMerged,ActorFacesOverLimit,
              ActorDraws,ActorInstances,ActorCulledItems,ActorPlacementTests,Works};
    struct Report{std::string spike,summary,pointShadows,lampActors;};
    static constexpr double SpikeFloorMs=12.0,SpikeRatio=2.5;
    static constexpr unsigned SummaryFrames=600,MaxSpikeLines=1000;

    static uint64_t nowNs(){
        return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    // Keep an inclusive call and its exclusive stages together. A concurrent
    // present must not consume sub-intervals from a call that has not returned.
    class Present {
    public:
        enum Stage{Panel,Order,Fences,Record,Submit,Driver,Other,Count};
        explicit Present(FramePacing& pacing):pacing_(pacing){
            if(NorthlightDiagnostics::enabled()){
                start_=last_=nowNs();
                pacing_.begin(PresentCall);
            }
        }
        Present(const Present&)=delete;
        Present& operator=(const Present&)=delete;
        void next(Stage stage){
            if(!start_)return;
            const auto now=nowNs();
            elapsed_[stage_]+=now-last_;
            last_=now;
            stage_=stage;
        }
        ~Present(){
            if(!start_)return;
            next(Other);
            std::lock_guard<std::mutex> guard(pacing_.lock_);
            --pacing_.open_;
            pacing_.add(PresentCall,last_-start_);
            for(unsigned i=0;i<Count;++i)pacing_.presentNs_[i]+=elapsed_[i];
        }
    private:
        FramePacing& pacing_;
        Stage stage_=Other;
        uint64_t start_=0,last_=0;
        std::array<uint64_t,Count> elapsed_{};
    };
    void add(Part part,uint64_t ns){
        ns_[part].fetch_add(ns,std::memory_order_relaxed);
        calls_[part].fetch_add(1,std::memory_order_relaxed);
    }
    // Off with Diagnostics=0.
    void count(Work work,unsigned amount=1){
        if(NorthlightDiagnostics::enabled())work_[work].fetch_add(amount,std::memory_order_relaxed);
    }
    // Every begin() needs an end(). Outer parts open at the same time on two threads count the same wall time twice, and one
    // still open at a present lands whole in a later interval. Both make the residuals unreliable, so they are flagged.
    void begin(Part part){
        if(!outer(part))return;
        std::lock_guard<std::mutex> guard(lock_);
        overlap_|=open_>0;
        ++open_;
    }
    void end(Part part,uint64_t ns){
        if(!outer(part)){add(part,ns);return;}
        std::lock_guard<std::mutex> guard(lock_);
        --open_;
        add(part,ns);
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
        std::array<double,Present::Count> stages;
        for(unsigned i=0;i<Present::Count;++i)stages[i]=double(presentNs_[i])/1e6;
        presentNs_.fill(0);
        uint64_t work[Works];
        for(unsigned i=0;i<Works;++i)work[i]=work_[i].exchange(0,std::memory_order_relaxed);
        const bool overlap=overlap_,spans=spans_||open_>0;
        carryOpen();
        Report report;
        const uint64_t before=last_;
        last_=now;
        if(!before)return report;
        const double interval=double(now-before)/1e6;
        const bool spike=average_>0&&interval>=SpikeFloorMs&&interval>=SpikeRatio*average_;
        const double layer=ms[SubmitHook]+ms[PresentPrep]+ms[PresentCall];
        const double rest=interval-layer-ms[Acquire]-ms[FenceWait];
        const double elsewhere=std::max(0.0,rest),unexplained=std::max(0.0,rest-ms[WorldPassRecord]);
        if(spike){
            ++spikes_;
            if(lines_<MaxSpikeLines){
                ++lines_;
                char since[48]="first";
                if(lastSpikeNs_)std::snprintf(since,sizeof since,"%llu presents, %.0f ms",frame-lastSpikeFrame_,double(now-lastSpikeNs_)/1e6);
                char gpu[32]="n/a";
                if(layerGpuMs>=0)std::snprintf(gpu,sizeof gpu,"%.2f ms",double(layerGpuMs));
                char line[1280];
                std::snprintf(line,sizeof line,
                    "PACING spike present=%llu interval=%.1f ms avg=%.1f ms since last spike %s | submit %.2f ms (driver %.2f ms, %u calls) present prep %.2f ms call %.2f ms acquire %.2f ms app fence waits %.2f ms elsewhere %.1f ms"
                    " | world pass gi %.2f ms (latest %.2f ms) | layer gpu %s"
                    " | world record %.2f ms (point shadows %.2f ms, lamp actors %.2f ms) unexplained %.1f ms%s%s"
                    " | present stages: panel %.2f order %.2f fences %.2f HDR record %.2f submit %.2f driver %.2f other %.2f ms",
                    frame,interval,average_,since,ms[SubmitHook],ms[SubmitDriver],calls[SubmitHook],ms[PresentPrep],ms[PresentCall],ms[Acquire],ms[FenceWait],
                    elsewhere,ms[GiFrame],ms[GiLatest],gpu,
                    ms[WorldPassRecord],ms[PointShadowCpu],ms[LampActorsCpu],unexplained,overlap?" [overlap]":"",spans?" [spans present]":"",
                    stages[Present::Panel],stages[Present::Order],stages[Present::Fences],stages[Present::Record],
                    stages[Present::Submit],stages[Present::Driver],stages[Present::Other]);
                report.spike=line;
            }else ++suppressed_;
            lastSpikeFrame_=frame;lastSpikeNs_=now;
        }
        average_=average_>0?average_+(std::min(interval,SpikeRatio*average_)-average_)/32.0:interval;
        samples_.push_back(float(interval));
        for(unsigned i=0;i<Parts;++i)sums_[i]+=ms[i];
        for(unsigned i=0;i<Works;++i)workSums_[i]+=work[i];
        for(unsigned i=0;i<Present::Count;++i)presentSums_[i]+=stages[i];
        if(!overlap&&!spans){
            elsewhereSum_+=elsewhere;unexplainedSum_+=unexplained;
            ++residualFrames_;
        }
        overlapFrames_+=overlap;spanFrames_+=spans;
        if(samples_.size()>=SummaryFrames){
            std::sort(samples_.begin(),samples_.end());
            const auto at=[&](double q){return double(samples_[std::min(samples_.size()-1,size_t(q*double(samples_.size())))]);};
            double total=0;
            for(float s:samples_)total+=double(s);
            const double n=double(samples_.size());
            char residual[128]="elsewhere n/a unexplained n/a";
            if(residualFrames_)std::snprintf(residual,sizeof residual,"elsewhere %.3f unexplained %.3f",
                                              elsewhereSum_/residualFrames_,unexplainedSum_/residualFrames_);
            char line[1280];
            std::snprintf(line,sizeof line,
                "PACING summary present=%llu frames=%u avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f ms spikes=%u unlogged spikes=%u"
                " | per frame: submit %.3f ms (driver %.3f) present prep %.3f call %.3f acquire %.3f fence waits %.3f gi %.3f (latest %.3f)"
                " world record %.3f (point shadows %.3f lamp actors %.3f) %s | overlap frames=%u spanning frames=%u residual frames=%u"
                " | present stages: panel %.3f order %.3f fences %.3f HDR record %.3f submit %.3f driver %.3f other %.3f ms",
                frame,unsigned(samples_.size()),total/n,at(.5),at(.95),at(.99),double(samples_.back()),spikes_,suppressed_,
                sums_[SubmitHook]/n,sums_[SubmitDriver]/n,sums_[PresentPrep]/n,sums_[PresentCall]/n,sums_[Acquire]/n,sums_[FenceWait]/n,sums_[GiFrame]/n,sums_[GiLatest]/n,
                sums_[WorldPassRecord]/n,sums_[PointShadowCpu]/n,sums_[LampActorsCpu]/n,residual,overlapFrames_,spanFrames_,residualFrames_,
                presentSums_[Present::Panel]/n,presentSums_[Present::Order]/n,presentSums_[Present::Fences]/n,presentSums_[Present::Record]/n,
                presentSums_[Present::Submit]/n,presentSums_[Present::Driver]/n,presentSums_[Present::Other]/n);
            report.summary=line;
            const auto total64=[&](Work item){return static_cast<unsigned long long>(workSums_[item]);};
            std::snprintf(line,sizeof line,
                "PACING point shadows present=%llu frames=%u passes=%llu | recorded slots=%llu faces=%llu"
                " | skipped slots: no casters=%llu not due=%llu held=%llu, faces not scheduled=%llu"
                " | lamp actor faces: reached=%llu merged=%llu over limit=%llu",
                frame,unsigned(samples_.size()),total64(ShadowPasses),total64(SlotsRecorded),total64(FacesRecorded),
                total64(SlotsWithoutCasters),total64(SlotsNotDue),total64(SlotsHeld),total64(FacesNotScheduled),
                total64(ActorFacesReached),total64(ActorFacesMerged),total64(ActorFacesOverLimit));
            report.pointShadows=line;
            std::snprintf(line,sizeof line,
                "PACING lamp actors present=%llu frames=%u"
                " | per frame: visit %.3f culled list %.3f roots %.3f lamp tests %.3f draw %.3f of %.3f ms"
                " | draws=%llu instances=%llu culled items=%llu placed models tested=%llu",
                frame,unsigned(samples_.size()),sums_[LampActorVisit]/n,sums_[LampActorCulled]/n,sums_[LampActorRoots]/n,
                sums_[LampActorTests]/n,sums_[LampActorDraw]/n,sums_[LampActorsCpu]/n,
                total64(ActorDraws),total64(ActorInstances),total64(ActorCulledItems),total64(ActorPlacementTests));
            report.lampActors=line;
            clearWindow();
        }
        return report;
    }
    // The next present() starts the clock again and drops hook time from before it.
    void pause(){
        std::lock_guard<std::mutex> guard(lock_);
        if(!last_)return;
        last_=0;average_=0;lastSpikeNs_=0;
        clearWindow();
    }

private:
    void carryOpen(){overlap_=open_>1;spans_=open_>0;}
    void clearWindow(){
        samples_.clear();
        sums_.fill(0.0);
        presentSums_.fill(0.0);
        workSums_.fill(0);
        elsewhereSum_=unexplainedSum_=0;
        spikes_=overlapFrames_=spanFrames_=residualFrames_=0;
    }

    std::array<std::atomic<uint64_t>,Parts> ns_{},calls_{};
    std::array<std::atomic<uint64_t>,Works> work_{};
    std::mutex lock_;
    uint64_t last_=0;
    double average_=0;
    std::vector<float> samples_;
    std::array<double,Parts> sums_{};
    std::array<uint64_t,Present::Count> presentNs_{};
    std::array<double,Present::Count> presentSums_{};
    unsigned residualFrames_=0;
    std::array<uint64_t,Works> workSums_{};
    double elsewhereSum_=0,unexplainedSum_=0;
    unsigned open_=0,overlapFrames_=0,spanFrames_=0;   // open_: outer parts running now, on any thread
    bool overlap_=false,spans_=false;                  // seen in the interval that is running
    uint64_t lastSpikeNs_=0;
    unsigned long long lastSpikeFrame_=0;
    unsigned spikes_=0,lines_=0,suppressed_=0;   // spikes_ per summary window; lines_ and suppressed_ for the session
};

using PresentTiming=FramePacing::Present;

// Adds the time from construction to destruction to one part. Off with Diagnostics=0.
class PacingScope {
public:
    PacingScope(FramePacing& pacing,FramePacing::Part part):pacing_(pacing),part_(part),start_(NorthlightDiagnostics::enabled()?FramePacing::nowNs():0){if(start_)pacing_.begin(part_);}
    ~PacingScope(){if(start_)pacing_.end(part_,FramePacing::nowNs()-start_);}
    PacingScope(const PacingScope&)=delete;
    PacingScope& operator=(const PacingScope&)=delete;
private:
    FramePacing& pacing_;
    FramePacing::Part part_;
    uint64_t start_;
};

// Splits a scope into parts that follow each other, one clock read per change. For parts that are not outer.
class PacingSteps {
public:
    PacingSteps(FramePacing& pacing,FramePacing::Part first):pacing_(pacing),part_(first),start_(NorthlightDiagnostics::enabled()?FramePacing::nowNs():0){}
    ~PacingSteps(){next(part_);}
    PacingSteps(const PacingSteps&)=delete;
    PacingSteps& operator=(const PacingSteps&)=delete;
    void next(FramePacing::Part part){
        if(!start_)return;
        const uint64_t now=FramePacing::nowNs();
        pacing_.add(part_,now-start_);
        part_=part;start_=now;
    }
private:
    FramePacing& pacing_;
    FramePacing::Part part_;
    uint64_t start_;
};

}   // namespace nlvk
