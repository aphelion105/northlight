#pragma once
#include <d3d9.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Include after the renderer's logf(const char*, ...). The device is borrowed:
// its owner must destroy/reset this profiler before releasing/resetting it.
// All methods belong on the render thread. This never calls a renderer failure
// handler, flushes the GPU, or waits for a query. GPU timestamps measure elapsed
// command-stream intervals, including stalls; they are not CPU execution times.
class NorthlightGpuProfile {
public:
    // The live monitor observes the existing pass boundaries without enabling
    // diagnostic capture. Its separate ring consumes only the leaf intervals.
    struct PassObserver {
        virtual ~PassObserver()=default;
        virtual void stage(const char* label)=0;
        virtual void resolved(uint64_t frame,const char (*labels)[40],const uint64_t* ticks,
                              unsigned marks,uint64_t frequency,bool overflow)=0;
    };
    void observeStages(PassObserver* observer){stages_=observer;}
private:
    PassObserver *stages_=nullptr,*collector_=nullptr;
    // 0.3.149: 20 marks (was 16): room for DiagReplayProbe's SunNearLoop/ReplayProbe with both sources active.
    // 0.3.201 (task 18): 24 marks: the AOBlur pass adds one, and a folded frame the world did not composite adds AOComposite.
    // 0.3.209 (task 29): 32 marks: SunActor/MoonActor, ActorTiles, ActorShadow, WorldNormals and SunNearReplays/MoonNearReplays.
    // Task 43: 40 marks: GI splits into GI/LocalLights and PointLighting into PointLight/RemovalSmooth/TemporalLight.
    // Task 45: PreCelestial (renderer.cpp) closes the rain/water mask preparation before the celestial passes; the worst case still fits 40.
    // AOBlurSetup and FogBlur split existing intervals without adding draws.
    // HDR decode and celestial work must not be billed to WorldSetup.
    // A monitor frame can also include HDR, overlay and gaps around game draws.
    static constexpr unsigned RingSize=6,MaxMarks=56,MonitorMarks=88,StampCount=MonitorMarks+2;
    static constexpr uint64_t SamplePeriod=120;
    struct Aggregate { char label[40]={}; unsigned begin=0,end=0; };
    // Independent inner timestamps preserve the original pass boundaries and
    // aggregate totals. Saturation folds any extra work into the final interval.
    // One slot per selectable cube, selection, the end of cube submission
    // and flash shadows. Queries are created only as the high-water mark grows.
    static constexpr unsigned MaxParts=131;
    struct CubeWork {
        uint64_t source=0,triangles=0;
        unsigned slot=0,replays=0,rebuilt=0,held=0,packets=0,bounded=0;
        bool valid=false;
        const char* decision="none";
        unsigned priorReplays=0;uint64_t priorTriangles=0;
    };
    template<unsigned Capacity> struct Detail {
        IDirect3DQuery9* stamps[Capacity+1]={};
        char pass[40]={},labels[Capacity][40]={};
        uint64_t cpu[Capacity+1]={};
        int ready[Capacity]={};
        CubeWork cube[Capacity];
        unsigned count=0;
        bool open=false,complete=false,folded=false;
    };
    struct Slot {
        Detail<MaxParts> detail;
        Detail<6> farDetails[2];
        Detail<8> localDetails;
        IDirect3DQuery9* stamps[StampCount]={};
        IDirect3DQuery9* frequency=nullptr;
        IDirect3DQuery9* disjoint=nullptr;
        char labels[MonitorMarks+1][40]={};
        Aggregate aggregates[2];
        uint64_t frame=0,submission[StampCount]={};
        unsigned marks=0,aggregateCount=0;
        bool pending=false,overflow=false,candidate=false,undecided=false;
    };
    IDirect3DDevice9* device_=nullptr;
    Slot slots_[RingSize];
    uint64_t (*submissionClock_)()=nullptr;
    uint64_t (*detailClock_)()=nullptr;
    int active_=-1;
    unsigned next_=0;
    bool disabled_=false,hasSampleFrame_=false,watchSlow_=false;
    uint64_t lastSampleFrame_=0;
    unsigned maxMarks_=MaxMarks;char prefix_[32]="GPU profile";

    static void release(IDirect3DQuery9*& q){if(q){q->Release();q=nullptr;}}
    void releaseAll(){
        active_=-1;
        for(auto& s:slots_){
            for(auto& q:s.stamps)release(q);
            for(auto& q:s.detail.stamps)release(q);
            for(auto& q:s.localDetails.stamps)release(q);
            for(auto& group:s.farDetails)for(auto& q:group.stamps)release(q);
            release(s.frequency);release(s.disjoint);
            s.pending=s.undecided=false;s.marks=0;s.overflow=false;
        }
    }
    void disable(const char* operation,HRESULT hr){
        if(!disabled_&&!collector_)logf("%s disabled: %s HRESULT=0x%08lx (rendering unaffected)",prefix_,operation,static_cast<unsigned long>(static_cast<uint32_t>(hr)));
        disabled_=true;releaseAll();
    }
    bool create(D3DQUERYTYPE type,IDirect3DQuery9** output){
        HRESULT hr=device_->CreateQuery(type,output);
        if(FAILED(hr)||!*output){disable("query creation",FAILED(hr)?hr:E_FAIL);return false;}
        return true;
    }
    bool prepare(Slot& s){
        if(s.disjoint)return true;
        // Allocate only when a free slot is first used, never allocate in poll.
        // Any partial failure releases every query and disables diagnostics only.
        for(unsigned i=0;i<maxMarks_+2;++i)if(!create(D3DQUERYTYPE_TIMESTAMP,&s.stamps[i]))return false;
        return create(D3DQUERYTYPE_TIMESTAMPFREQ,&s.frequency)&&create(D3DQUERYTYPE_TIMESTAMPDISJOINT,&s.disjoint);
    }
    bool issue(IDirect3DQuery9* query,DWORD flags,const char* operation){
        HRESULT hr=query->Issue(flags);if(FAILED(hr)){disable(operation,hr);return false;}return true;
    }
    static void label(char (&out)[40],const char* input){
        // Copy labels immediately: caller strings may not survive deferred poll.
        if(!input||!*input)input="stage";
        unsigned i=0;
        for(;i+1<sizeof out&&input[i];++i){
            unsigned char c=static_cast<unsigned char>(input[i]);
            out[i]=(c>=33&&c<=126&&c!='=')?char(c):'_';
        }
        out[i]=0;
    }
    void part(const char* name,bool last){
        if(timing())part(slots_[active_].detail,name,last);
    }
    template<unsigned N> void part(Detail<N>& a,const char* name,bool last){
        if(!a.open)return;
        if(!last&&a.count==N-1){a.folded=true;return;}
        const unsigned i=a.count;
        if(!a.stamps[i+1]&&!create(D3DQUERYTYPE_TIMESTAMP,&a.stamps[i+1]))return;
        a.cube[i]={};
        a.cpu[i+1]=detailClock_();a.ready[i]=-1;
        // A single flags=0 observation only when CPU submission itself was
        // slow. Ready means the GPU reached this interval's starting marker
        // before the CPU finished submitting it. This is not a GPU idle timer.
        if(a.cpu[i+1]>=a.cpu[i]+5000000){
            uint64_t tick=0;
            const auto hr=a.stamps[i]->GetData(&tick,sizeof tick,0);
            a.ready[i]=hr==S_OK?1:hr==S_FALSE?0:-2;
        }
        if(!issue(a.stamps[i+1],D3DISSUE_END,"detail timestamp"))return;
        label(a.labels[i],name);++a.count;
        if(last){a.open=false;a.complete=true;}
    }
    template<unsigned N> void reportDetail(const Slot& s,const Detail<N>& a,const uint64_t* ticks,uint64_t frequency){
        if(!a.complete||!a.count)return;
        for(unsigned i=0;i<a.count;++i)
            if(ticks[i+1]<ticks[i]||a.cpu[i+1]<a.cpu[i])return;
        const double gpuMs=double(ticks[a.count]-ticks[0])*1000./double(frequency);
        const double cpuMs=double(a.cpu[a.count]-a.cpu[0])*1e-6;
        if(gpuMs<4&&cpuMs<4)return;
        char summary[1024]={};size_t used=0;
        for(unsigned i=0;i<a.count;++i){
            // Per-light data is emitted separately. Keep the end markers
            // visible even for a frame with all 128 sources selected.
            if(a.cube[i].valid)continue;
            const int n=std::snprintf(summary+used,sizeof summary-used," %s%u=%.3f/%.3f/%d",a.labels[i],i,
                double(ticks[i+1]-ticks[i])*1000./double(frequency),double(a.cpu[i+1]-a.cpu[i])*1e-6,a.ready[i]);
            if(n<0||size_t(n)>=sizeof summary-used)break;
            used+=size_t(n);
        }
        logf("GPU detail frame=%llu pass=%s gpuSpanMs=%.3f cpuSubmitMs=%.3f startNs=%llu endNs=%llu folded=%u parts=gpuMs/cpuMs/startReady%s",
             (unsigned long long)s.frame,a.pass,gpuMs,cpuMs,(unsigned long long)a.cpu[0],
             (unsigned long long)a.cpu[a.count],unsigned(a.folded),summary);
        for(unsigned i=0;i<a.count;++i){
            const auto& c=a.cube[i];if(!c.valid)continue;
            const double gpu=double(ticks[i+1]-ticks[i])*1000./double(frequency);
            const double cpu=double(a.cpu[i+1]-a.cpu[i])*1e-6;
            if(!c.replays&&!c.triangles&&!c.rebuilt&&!c.held&&gpu<0.1&&cpu<0.1)continue;
            logf("GPU cube frame=%llu part=%u kind=%s slot=%u source=%016llx gpuMs=%.3f cpuMs=%.3f startReady=%d replayDraws=%u casterTriangles=%llu staticRebuiltFaces=%u held=%u boundsValid=%u boundsTotal=%u decision=%s priorReplays=%u priorTriangles=%llu",
                (unsigned long long)s.frame,i,a.labels[i],c.slot,(unsigned long long)c.source,gpu,cpu,a.ready[i],
                c.replays,(unsigned long long)c.triangles,c.rebuilt,c.held,c.bounded,c.packets,c.decision,c.priorReplays,(unsigned long long)c.priorTriangles);
        }
    }
    void report(Slot& s,const uint64_t* ticks,uint64_t frequency){
        // Reject nonmonotonic/wrapped timestamps. Never turn them into enormous
        // unsigned durations that would incorrectly implicate a rendering pass.
        const unsigned intervals=s.marks+1;
        for(unsigned i=0;i<intervals;++i)if(ticks[i+1]<ticks[i]){
            if(!collector_)logf("%s frame=%llu discarded: nonmonotonic timestamps",prefix_,static_cast<unsigned long long>(s.frame));
            return;
        }
        if(collector_){
            collector_->resolved(s.frame,s.labels,ticks,s.marks,frequency,s.overflow);
            return;
        }
        char line[1536];
        int wrote=std::snprintf(line,sizeof line,"%s frame=%llu total=%.3fms",
            s.candidate?(std::strcmp(prefix_,"GPU frame")==0?"GPU slow scene":"GPU slow effects"):prefix_,
            static_cast<unsigned long long>(s.frame),double(ticks[intervals]-ticks[0])*1000.0/double(frequency));
        size_t used=wrote>0?static_cast<size_t>(wrote):0;
        const auto append=[&](const char* name,uint64_t elapsed){
            wrote=std::snprintf(line+used,sizeof line-used," %s=%.3fms",name,double(elapsed)*1000.0/double(frequency));
            if(wrote<0)return false;
            if(static_cast<size_t>(wrote)>=sizeof line-used){used=sizeof line-1;return false;}
            used+=static_cast<size_t>(wrote);
            return true;
        };
        unsigned aggregate=0;
        for(unsigned i=0;i<intervals&&used+1<sizeof line;++i){
            if(!append(s.labels[i],ticks[i+1]-ticks[i]))break;
            if(aggregate<s.aggregateCount && i+1==s.aggregates[aggregate].end){
                const auto& group=s.aggregates[aggregate++];
                if(!append(group.label,ticks[group.end]-ticks[group.begin]))break;
            }
        }
        if(s.overflow&&used+1<sizeof line)std::snprintf(line+used,sizeof line-used," marks_truncated=1");
        logf("%s",line);
        if(submissionClock_&&!s.candidate&&!s.overflow){
            for(unsigned i=0;i<intervals;++i)
                logf("EFFECT_SUBMISSION frame=%llu pass=%s startNs=%llu endNs=%llu",
                     (unsigned long long)s.frame,s.labels[i],(unsigned long long)s.submission[i],
                     (unsigned long long)s.submission[i+1]);
        }
    }
public:
    explicit NorthlightGpuProfile(IDirect3DDevice9* device,const char* prefix="GPU profile",unsigned marks=MaxMarks,
                                  PassObserver* collector=nullptr)
        :collector_(collector),device_(device),disabled_(!device),maxMarks_(collector?MonitorMarks:marks<MaxMarks?marks:MaxMarks){
        std::snprintf(prefix_,sizeof prefix_,"%s",prefix?prefix:"GPU profile");
    }
    NorthlightGpuProfile(const NorthlightGpuProfile&)=delete;
    NorthlightGpuProfile& operator=(const NorthlightGpuProfile&)=delete;
    void setSubmissionClock(uint64_t (*clock)()){submissionClock_=clock;}
    void setDetailClock(uint64_t (*clock)()){detailClock_=clock;}
    void beginLocalDetail(){
        if(watchSlow_&&timing()&&detailClock_)startDetail(slots_[active_].localDetails,"LocalLights");
    }
    void localPart(const char* phase,bool last=false){
        if(timing())part(slots_[active_].localDetails,phase,last);
    }
    void beginDetail(const char* pass){
        if(watchSlow_&&timing()&&detailClock_)startDetail(slots_[active_].detail,pass);
    }
    void beginFar(unsigned source){
        if(source<2&&watchSlow_&&timing()&&detailClock_)
            startDetail(slots_[active_].farDetails[source],source?"MoonFar":"SunFar");
    }
    void farStep(unsigned source,const char* phase,bool last=false){
        if(source<2&&timing())part(slots_[active_].farDetails[source],phase,last);
    }
    template<unsigned N> void startDetail(Detail<N>& a,const char* pass){
        if(a.open||a.complete)return;
        if(!a.stamps[0]&&!create(D3DQUERYTYPE_TIMESTAMP,&a.stamps[0]))return;
        if(!issue(a.stamps[0],D3DISSUE_END,"detail start"))return;
        label(a.pass,pass);a.count=0;a.folded=false;a.open=true;a.cpu[0]=detailClock_();
    }
    void detailStep(const char* name){part(name,false);}
    void detailCube(const char* name,unsigned slot,uint64_t source,unsigned replays,uint64_t triangles,
                    unsigned rebuilt,bool held,size_t packets,unsigned bounded,
                    const char* decision="none",unsigned priorReplays=0,uint64_t priorTriangles=0){
        if(!timing())return;
        auto& a=slots_[active_].detail;
        if(!a.open)return;
        const unsigned i=a.count;part(name,false);
        if(i<a.count)a.cube[i]={source,triangles,slot,replays,rebuilt,unsigned(held),unsigned(packets),bounded,true,decision,priorReplays,priorTriangles};
    }
    void endDetail(const char* name){part(name,true);}
    ~NorthlightGpuProfile(){releaseAll();}

    // A long frame is known only after Present. Issue provisional timestamps
    // during profiling, but keep CPU tracing and draw audits at the normal rate.
    void watchSlowFrames(bool value){watchSlow_=value;}
    void resolveSlowFrame(uint64_t frame,bool slow){
        for(auto& s:slots_)if(s.undecided&&s.frame==frame){
            s.undecided=false;
            s.pending=slow;
        }
    }
    // A full ring drops the sample, never waits.
    bool beginFrame(uint64_t frameNumber){return beginFrame(frameNumber,frameNumber%SamplePeriod==0);}
    // 0.3.149: the caller chooses the sample frame (the renderer's rotating CPU sample).
    bool beginFrame(uint64_t frameNumber,bool sample){
        if(disabled_)return false;
        // Balance a forgotten end before a subsequent begin; normal integration
        // should still end at the last desired boundary or before Present.
        if(active_>=0)endFrame();
        // A missing Present must not strand a slot or inherit the next frame's decision.
        for(auto& s:slots_)if(s.undecided&&s.frame!=frameNumber)s.pending=s.undecided=false;
        if(disabled_||(!sample&&!watchSlow_)||(hasSampleFrame_&&frameNumber==lastSampleFrame_))return false;
        hasSampleFrame_=true;lastSampleFrame_=frameNumber;
        for(unsigned offset=0;offset<RingSize;++offset){
            unsigned index=(next_+offset)%RingSize;Slot& s=slots_[index];
            if(s.pending)continue;
            if(!prepare(s))return false;
            s.detail.open=s.detail.complete=false;
            s.localDetails.open=s.localDetails.complete=false;
            for(auto& group:s.farDetails)group.open=group.complete=false;
            s.candidate=s.undecided=!sample;
            s.frame=frameNumber;s.marks=0;s.aggregateCount=0;s.overflow=false;
            active_=int(index);next_=(index+1)%RingSize;
            if(!issue(s.disjoint,D3DISSUE_BEGIN,"disjoint begin"))return false;
            if(submissionClock_&&!s.candidate)s.submission[0]=submissionClock_();
            return issue(s.stamps[0],D3DISSUE_END,"start timestamp");
        }
        return false;
    }
    bool timing()const {return active_>=0&&!disabled_;}
    bool recording()const {return timing()&&!slots_[active_].candidate;}
    uint64_t sampledFrame()const {return recording()?slots_[active_].frame:0;}
    // label names the interval ending here (e.g. mark("AO") after the AO draw).
    // An optional aggregate covers the last span intervals, including this one,
    // using their existing timestamps. The two aggregates cover fog and world composition.
    void mark(const char* name,const char* aggregate=nullptr,unsigned span=0){
        if(stages_)stages_->stage(name);
        if(active_<0||disabled_)return;
        Slot& s=slots_[active_];
        if(s.marks>=maxMarks_){s.overflow=true;return;}
        label(s.labels[s.marks],name);
        if(!issue(s.stamps[s.marks+1],D3DISSUE_END,"stage timestamp"))return;
        ++s.marks;
        if(submissionClock_&&!s.candidate)s.submission[s.marks]=submissionClock_();
        if(aggregate&&span&&span<=s.marks&&s.aggregateCount<2){
            auto& group=s.aggregates[s.aggregateCount++];
            label(group.label,aggregate);
            group.begin=s.marks-span;
            group.end=s.marks;
        }
    }
    void endFrame(){
        if(active_<0||disabled_)return;
        Slot& s=slots_[active_];label(s.labels[s.marks],"tail");
        if(!issue(s.stamps[s.marks+1],D3DISSUE_END,"end timestamp")||
           !issue(s.frequency,D3DISSUE_END,"frequency end")||
           !issue(s.disjoint,D3DISSUE_END,"disjoint end"))return;
        if(submissionClock_&&!s.candidate)s.submission[s.marks+1]=submissionClock_();
        s.pending=true;active_=-1;
    }
    // Call once per frame (including effect-disabled frames). S_FALSE simply
    // leaves a slot pending until a later frame. Every GetData uses flags=0;
    // no D3DGETDATA_FLUSH, spin loop, sleep, Present or event wait is introduced.
    void poll(){
        if(disabled_)return;
        for(auto& s:slots_){
            if(!s.pending||s.undecided)continue;
            BOOL disjoint=FALSE;
            HRESULT hr=s.disjoint->GetData(&disjoint,sizeof disjoint,0);
            if(hr==S_FALSE)continue;
            if(FAILED(hr)){disable("disjoint read",hr);return;}
            if(disjoint){if(!collector_)logf("%s frame=%llu discarded: disjoint timestamp interval",prefix_,static_cast<unsigned long long>(s.frame));s.pending=false;continue;}
            uint64_t frequency=0;
            hr=s.frequency->GetData(&frequency,sizeof frequency,0);
            if(hr==S_FALSE)continue;
            if(FAILED(hr)){disable("frequency read",hr);return;}
            if(!frequency){if(!collector_)logf("%s frame=%llu discarded: zero timestamp frequency",prefix_,static_cast<unsigned long long>(s.frame));s.pending=false;continue;}
            uint64_t ticks[StampCount]={};bool complete=true;
            for(unsigned i=0;i<s.marks+2;++i){
                hr=s.stamps[i]->GetData(&ticks[i],sizeof ticks[i],0);
                if(hr==S_FALSE){complete=false;break;}
                if(FAILED(hr)){disable("timestamp read",hr);return;}
            }
            if(!complete)continue;
            uint64_t parts[MaxParts+1]={},farDetails[2][7]={},localDetails[9]={};
            auto read=[&](const auto& detail,auto& values){
                if(!detail.complete)return true;
                for(unsigned i=0;i<=detail.count;++i){
                    hr=detail.stamps[i]->GetData(&values[i],sizeof values[i],0);
                    if(hr!=S_OK)return false;
                }
                return true;
            };
            if(!read(s.detail,parts)||!read(s.localDetails,localDetails)||!read(s.farDetails[0],farDetails[0])||!read(s.farDetails[1],farDetails[1])){
                if(hr==S_FALSE)continue;
                disable("detail read",hr);return;
            }
            report(s,ticks,frequency);reportDetail(s,s.detail,parts,frequency);
            reportDetail(s,s.localDetails,localDetails,frequency);
            for(unsigned k=0;k<2;++k)reportDetail(s,s.farDetails[k],farDetails[k],frequency);
            s.pending=false;
        }
    }
    // Call before device Reset to release queries; next sample lazily recreates
    // them. A previously unsupported profiler may retry after a device reset.
    void reset(){releaseAll();disabled_=!device_;next_=0;hasSampleFrame_=false;lastSampleFrame_=0;}
};
