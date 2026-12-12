#pragma once
#include <d3d9.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "shader_draw_census.h"

// Sampled render-thread instrumentation. GPU spans surround actual work, never
// replay it. Results are asynchronous command intervals, including GPU stalls.
class NorthlightMaterialProfile {
public:
    enum Stage {Admission,Constants,Snapshot,BoundsPose,HeightRead,UV,Subdivide,GeometryUpload,
        NormalCache,NormalBuild,Mips,CaptureSetup,CaptureDraw,CaptureRestore,PomSetup,NativeDraw,FinalApply,SharedPOM,VisibilityAudit,DeferredRecord,DeferredFlush,PoseEnvelope,PoseFallback,PoseLocal,GeometryPrepare,StageCount};
    static const char* name(Stage s){static const char* names[]={"admission","constants","snapshot","boundsPose","heightRead","uv","subdivide","geometryUpload","normalCache","normalBuild","mips","captureSetup","captureDraw","captureRestore","pomSetup","nativeDraw","finalApply","sharedPOM","visibilityAudit","deferredRecord","deferredFlush","poseEnvelope","poseFallback","poseLocal","geometryPrepare"};return names[s];}
    using Clock=uint64_t(*)();
    enum Counter {Candidates,RangeRejected,NoContribution,NormalHit,NormalMiss,BoundsVertices,PoseVertices,PoseBudget,
        GeometryHit,GeometryBuilt,OcclusionDraw,OcclusionFarSkipped,KnownCaptureState,AdmissionRasterBatch,EarlyNormalRefused,CounterCount};
    struct Scope;
    enum MaterialExit { AdmissionRefused, OutsideRange, NoContributionExit, SmallModel, NormalRefused,
        NormalUnavailable, CaptureUnavailable, PlannedFused, DeferredCapture, ImmediateCapture, MaterialExitCount };
    enum FusionGate { FusionDisabled, SharedDepth, IncompatibleDraw, PlanFailed, FusionGateCount };
    struct MaterialAttempt {
        MaterialExit result=AdmissionRefused;
#ifdef NORTHLIGHT_PROFILE_BUILD
        NorthlightMaterialProfile* owner;
        uint64_t epoch;
        explicit MaterialAttempt(NorthlightMaterialProfile* profile):
            owner(profile&&profile->recordMaterialRoute()?profile:nullptr),epoch(owner?owner->epoch:0){}
        ~MaterialAttempt(){if(owner&&owner->active&&owner->epoch==epoch)++owner->materialExits[result];}
        void fusionGate(FusionGate gate){if(owner&&owner->active&&owner->epoch==epoch)++owner->fusionGates[gate];}
#else
        explicit MaterialAttempt(NorthlightMaterialProfile*){}
        void fusionGate(FusionGate){}
#endif
        MaterialAttempt(const MaterialAttempt&)=delete;
        MaterialAttempt& operator=(const MaterialAttempt&)=delete;
    };
private:
    static constexpr unsigned Tags=20,Ring=3,NativeStride=16;
    struct CPU {uint64_t exclusive=0,inclusive=0,items=0,bytes=0;unsigned calls=0;};
    using Census=NorthlightShaderDrawCensus;
    static constexpr unsigned ShaderBins=Census::Classes*Census::Routes;
    struct Pair {IDirect3DQuery9* first=nullptr,*last=nullptr;Stage stage=Admission;unsigned tag=0,shaderBin=ShaderBins;uint64_t items=0;
#ifdef NORTHLIGHT_PROFILE_BUILD
        IDirect3DQuery9 *submitBegin=nullptr,*submitEnd=nullptr,*occlusion=nullptr;
        bool havePixels=false;
        DWORD pixels=0;
        unsigned submits=0,ordinal=0,vertices=0,startIndex=0;
        uint64_t before=0,inside=0,after=0,submitTick=0,submitCpuStart=0,submitCpuNs=0;
#endif
    };
    struct Slot {std::vector<Pair> pairs;IDirect3DQuery9* frequency=nullptr,*disjoint=nullptr;uint64_t frame=0;unsigned used=0,attempted=0,targetCalls=0;std::array<unsigned,Tags> nativeVisits{};bool pending=false,sceneClosed=false;};
    IDirect3DDevice9* d;Clock clock;
    std::array<CPU,StageCount*Tags> cpu{};std::array<uint64_t,CounterCount> counts{};Slot slots[Ring];Scope* parent=nullptr;
    uint64_t frame=0,epoch=0,reads=0,queryNs=0;unsigned queryCreates=0,nativeCpuVisits=0,nativeCpuSkipped=0;int gpu=-1;
    bool active=false,gpuDisabled=false,gpuOpen=false,gpuSample=false;
    const bool fullScene=[] {const char* v=std::getenv("NORTHLIGHT_PROFILE_GAME_SCENE");return v&&v[0]=='1'&&!v[1];}();
    std::unique_ptr<Census> census=Census::configured();
    const unsigned spanLimit=fullScene?Census::MaxGpuSpans:census?census->gpuSpans:Census::DefaultGpuSpans;
    bool collectShaders=false;
#ifdef NORTHLIGHT_PROFILE_BUILD
    const bool countPixels=[] {const char* v=std::getenv("NORTHLIGHT_PROFILE_SHADER_PIXELS");return v&&v[0]=='1'&&!v[1];}();
#ifdef _WIN64
    const bool calibrateClock=[] {const char* v=std::getenv("NORTHLIGHT_PROFILE_SHADER_CLOCK");return v&&v[0]=='1'&&!v[1];}();
#else
    static constexpr bool calibrateClock=false;
#endif
    const bool logMaterialRoutes=[] {const char* v=std::getenv("NORTHLIGHT_PROFILE_SHADER_MATERIAL");return v&&v[0]=='1'&&!v[1];}();
    std::array<unsigned,MaterialExitCount> materialExits{};
    std::array<unsigned,FusionGateCount> fusionGates{};
    std::array<unsigned,5> submitFallbacks{};
    bool recordMaterialRoute()const{return logMaterialRoutes&&collectShaders&&census->matches();}
    bool gameOwnsOcclusion=false;
#endif
    uint64_t submissionFrame=0,sceneStart=0,sceneEnd=0,effectsEnd=0;
    static uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
    uint64_t tick(){++reads;return clock();}
    static void dropQuery(IDirect3DQuery9*& q){if(q)q->Release();q=nullptr;}
    void missingShaderGPU(const Slot& s,const char* reason)const{
        if(census&&census->targeting)logf("SCENE_SHADER_GPU_COVERAGE frame=%llu attempted=%u measured=0 complete=0 status=%s",
            (unsigned long long)s.frame,s.targetCalls,reason);
    }
    void releaseGPU(){gpu=-1;gpuOpen=false;for(auto& s:slots){for(auto& p:s.pairs){dropQuery(p.first);dropQuery(p.last);
#ifdef NORTHLIGHT_PROFILE_BUILD
        dropQuery(p.submitBegin);dropQuery(p.submitEnd);dropQuery(p.occlusion);
#endif
    }s.pairs.clear();dropQuery(s.frequency);dropQuery(s.disjoint);s.pending=false;s.used=s.attempted=0;}}
    void fail(const char* operation,HRESULT hr){if(!gpuDisabled)logf("MATERIAL_GPU disabled operation=%s hr=%08lx CPU_profiling_retained=1",operation,(unsigned long)uint32_t(hr));for(const auto& s:slots)if(s.pending)missingShaderGPU(s,"query-error");gpuDisabled=true;releaseGPU();}
    bool create(D3DQUERYTYPE type,IDirect3DQuery9*& q){if(q)return true;HRESULT hr=d->CreateQuery(type,&q);++queryCreates;if(FAILED(hr)||!q){fail("create",FAILED(hr)?hr:E_FAIL);return false;}return true;}
    bool issue(IDirect3DQuery9* q,DWORD flags){HRESULT hr=q->Issue(flags);if(FAILED(hr)){fail("issue",hr);return false;}return true;}
    int beginGPU(Stage stage,unsigned tag){
        if(gpu<0||gpuDisabled||(fullScene&&sceneEnd))return -1;auto& s=slots[gpu];++s.attempted;
        // Some native drivers spend milliseconds creating timestamp pairs. Stop
        // adding spans in a routine sample once the query work has spent 1 ms.
        // Explicit shader/whole-scene captures keep their requested coverage.
        if(gpuOpen||s.used>=spanLimit||(!fullScene&&!census&&queryNs>=1000000))return -1;
        try{if(s.pairs.size()==s.used)s.pairs.emplace_back();}catch(...){fail("allocation",E_FAIL);return -1;}
        const unsigned i=s.used;auto& p=s.pairs[i];
#ifdef NORTHLIGHT_PROFILE_BUILD
        p.submits=0;p.havePixels=false;p.pixels=0;
#endif
        if(!create(D3DQUERYTYPE_TIMESTAMP,p.first)||!create(D3DQUERYTYPE_TIMESTAMP,p.last))return -1;
        p.stage=stage;p.tag=tag;p.items=0;p.shaderBin=ShaderBins;if(!issue(p.first,D3DISSUE_END))return -1;++s.used;gpuOpen=true;return int(i);
    }
    void endGPU(int i,uint64_t items){if(i<0||gpu<0||gpuDisabled)return;auto& p=slots[gpu].pairs[unsigned(i)];p.items=items;gpuOpen=false;issue(p.last,D3DISSUE_END);}
public:
    struct Scope {
        NorthlightMaterialProfile* owner=nullptr;Scope* previous;Stage stage;unsigned tag;
        uint64_t start,child,items,bytes,epoch;int span=-1;
        Scope(NorthlightMaterialProfile* profile,Stage s,unsigned context=0,bool onGPU=false):stage(s){
            if(!profile||!profile->active)return;
            tag=context?context:profile->parent?profile->parent->tag:0;if(tag>=Tags)tag=0;
            // A targeted recording reserves its span budget for this pair.
            const bool targetOnly=profile->census&&profile->census->targeting&&!profile->fullScene;
            if(targetOnly)onGPU=s==NativeDraw&&profile->collectShaders&&profile->census->matches();
            // Sample CPU and GPU native-draw scopes together. Rejected visits
            // read no clocks; coverage is reported without extrapolation.
            if(s==NativeDraw){++profile->nativeCpuVisits;
                if(onGPU&&profile->gpu>=0&&!profile->fullScene&&!targetOnly){auto& slot=profile->slots[profile->gpu];
                    if(((slot.nativeVisits[tag]++)+slot.frame/127)%NativeStride){++slot.attempted;++profile->nativeCpuSkipped;return;}}}
            owner=profile;previous=owner->parent;
            child=items=bytes=0;span=-1;
            if(tag>=Tags)tag=0;epoch=owner->epoch;start=owner->tick();owner->parent=this;
            if(onGPU&&owner->gpu>=0&&!owner->gpuDisabled){uint64_t began=owner->tick();span=owner->beginGPU(s,tag);owner->queryNs+=owner->tick()-began;}
        }
        Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
        void work(uint64_t count,uint64_t size=0){if(owner){items+=count;bytes+=size;}}
        void segment(uint64_t end){uint64_t elapsed=end-start;auto& c=owner->cpu[unsigned(stage)*Tags+tag];
            ++c.calls;c.inclusive+=elapsed;c.exclusive+=elapsed>=child?elapsed-child:0;c.items+=items;c.bytes+=bytes;if(previous)previous->child+=elapsed;}
        void next(Stage s){if(owner&&owner->active&&owner->epoch==epoch){const auto at=owner->tick();segment(at);child=items=bytes=0;start=at;}stage=s;}
        ~Scope(){
            if(!owner||!owner->active||owner->epoch!=epoch)return;
            if(span>=0){uint64_t began=owner->tick();owner->endGPU(span,items);owner->queryNs+=owner->tick()-began;}
            segment(owner->tick());owner->parent=previous;
        }
    };
    explicit NorthlightMaterialProfile(IDirect3DDevice9* device,Clock source=now):d(device),clock(source),gpuDisabled(!device){}
    ~NorthlightMaterialProfile(){releaseGPU();}
    NorthlightMaterialProfile(const NorthlightMaterialProfile&)=delete;NorthlightMaterialProfile& operator=(const NorthlightMaterialProfile&)=delete;
    bool deepSceneRequested()const{return fullScene;}
    bool recording()const{return active;}
    uint64_t frameNumber()const{return frame;}
    Census* shaderCensus(){return collectShaders?census.get():nullptr;}
#ifdef NORTHLIGHT_PROFILE_BUILD
    void observeGameOcclusion(){gameOwnsOcclusion=true;}
    void materialSubmitFallback(unsigned reason){
        if(recordMaterialRoute()&&reason<submitFallbacks.size())++submitFallbacks[reason];
    }
    template<class Draw> HRESULT measureIndexedSubmit(unsigned vertices,unsigned startIndex,Draw&& draw){
        if(!gpuOpen||fullScene||!collectShaders||!census->matches())return draw();
        if(census->draw.route!=Census::Native&&census->draw.route!=Census::Immediate)return draw();
        auto& slot=slots[gpu];auto& p=slot.pairs[slot.used-1];
        if(p.stage!=NativeDraw||++p.submits!=1)return draw();
        if(!create(D3DQUERYTYPE_TIMESTAMP,p.submitBegin)||!create(D3DQUERYTYPE_TIMESTAMP,p.submitEnd)
            ||!issue(p.submitBegin,D3DISSUE_END))return draw();
        p.ordinal=census->eligible;p.vertices=vertices;p.startIndex=startIndex;
        // A game-owned occlusion query can span arbitrary draws. Only issue
        // the optional counter on devices where the game never acquired one.
        if(countPixels&&!gameOwnsOcclusion){
            if(!p.occlusion){d->CreateQuery(D3DQUERYTYPE_OCCLUSION,&p.occlusion);++queryCreates;}
            p.havePixels=p.occlusion&&!FAILED(p.occlusion->Issue(D3DISSUE_BEGIN));
        }
        p.submitCpuStart=now();const HRESULT hr=draw();p.submitCpuNs=now()-p.submitCpuStart;
        if(p.havePixels)p.havePixels=!FAILED(p.occlusion->Issue(D3DISSUE_END));
        issue(p.submitEnd,D3DISSUE_END);
        return hr;
    }
#endif
    void shaderSubmitted(int span,bool success){
        if(!collectShaders||!census->haveDraw)return;
        census->submit(success);
        if(span>=0&&gpu>=0&&census->matches())
            slots[gpu].pairs[unsigned(span)].shaderBin=census->draw.kind*Census::Routes+census->draw.route;
        census->haveDraw=false;
    }
    void sceneBoundary(){
        if(collectShaders&&gpu>=0)slots[gpu].sceneClosed=!gpuOpen;
        collectShaders=false;
        if(sceneStart&&!sceneEnd){sceneEnd=now();if(gpu>=0)slots[gpu].sceneClosed=!gpuOpen;}
    }
    void effectsBoundary(){if(sceneEnd&&!effectsEnd)effectsEnd=now();}
    void count(Counter c,uint64_t amount=1){if(active)counts[c]+=amount;}
    void beginFrame(uint64_t number,bool sample,bool timeline=true){
        endFrame();if(fullScene&&timeline){submissionFrame=number;sceneStart=now();sceneEnd=effectsEnd=0;}
#ifdef NORTHLIGHT_PROFILE_BUILD
        // The separate coverage experiment needs several samples in a ten-second
        // marker. Keep the production frame profiler's own cadence unchanged.
        if(timeline&&(countPixels||calibrateClock)&&census&&census->targeting&&!fullScene&&number%31==0)sample=true;
#endif
        if(!sample)return;active=true;frame=number;++epoch;cpu={};counts={};parent=nullptr;reads=queryNs=queryCreates=0;nativeCpuVisits=nativeCpuSkipped=0;gpuSample=false;
        collectShaders=bool(census);if(census)census->reset();
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(logMaterialRoutes){materialExits={};fusionGates={};submitFallbacks={};}
#endif
        if(gpuDisabled)return;uint64_t began=tick();
        for(unsigned i=0;i<Ring;++i){auto& s=slots[i];if(s.pending)continue;
            if(!create(D3DQUERYTYPE_TIMESTAMPFREQ,s.frequency)||!create(D3DQUERYTYPE_TIMESTAMPDISJOINT,s.disjoint))break;
            s.frame=number;s.used=s.attempted=0;s.nativeVisits={};s.sceneClosed=false;if(issue(s.disjoint,D3DISSUE_BEGIN)){gpu=int(i);gpuSample=true;}break;}
        queryNs+=tick()-began;
    }
    void endFrame(){
        if(sceneStart){const auto end=now();logf("SCENE_SUBMISSION frame=%llu startNs=%llu sceneEndNs=%llu effectsEndNs=%llu endNs=%llu",submissionFrame,sceneStart,sceneEnd,effectsEnd,end);sceneStart=0;}
        if(!active)return;
        collectShaders=false;
        if(census&&gpu>=0)slots[gpu].targetCalls=census->targetCalls;
        if(gpu>=0){auto& s=slots[gpu];if(issue(s.frequency,D3DISSUE_END)&&issue(s.disjoint,D3DISSUE_END))s.pending=true;gpu=-1;gpuOpen=false;}
        if(census){
            census->report(frame);
#ifdef NORTHLIGHT_PROFILE_BUILD
            if(logMaterialRoutes&&census->targeting)
                logf("SCENE_SHADER_MATERIAL frame=%llu vs=%016llx ps=%016llx targetCalls=%u "
                     "admission=%u range=%u noContribution=%u smallModel=%u normalRefused=%u normalUnavailable=%u "
                     "captureUnavailable=%u plannedFused=%u deferred=%u immediate=%u "
                     "fusionDisabled=%u sharedDepth=%u drawState=%u planFailed=%u "
                     "submitState=%u submitTarget=%u submitShader=%u submitRaster=%u submitBinding=%u",
                     (unsigned long long)frame,(unsigned long long)census->targetVs,(unsigned long long)census->targetPs,census->targetCalls,
                     materialExits[AdmissionRefused],materialExits[OutsideRange],materialExits[NoContributionExit],
                     materialExits[SmallModel],materialExits[NormalRefused],materialExits[NormalUnavailable],
                     materialExits[CaptureUnavailable],materialExits[PlannedFused],materialExits[DeferredCapture],
                     materialExits[ImmediateCapture],fusionGates[FusionDisabled],fusionGates[SharedDepth],
                     fusionGates[IncompatibleDraw],fusionGates[PlanFailed],submitFallbacks[0],submitFallbacks[1],
                     submitFallbacks[2],submitFallbacks[3],submitFallbacks[4]);
#endif
            if(census->targeting&&(!gpuSample||gpuDisabled))
                logf("SCENE_SHADER_GPU_COVERAGE frame=%llu attempted=%u measured=0 complete=0 status=unavailable",(unsigned long long)frame,census->targetCalls);
        }
        uint64_t sum=0;for(unsigned i=0;i<cpu.size();++i){const auto& c=cpu[i];if(!c.calls)continue;sum+=c.exclusive;
            logf("MATERIAL_CPU frame=%llu stage=%s domain=%u mode=%u calls=%u exclusiveMs=%.6f inclusiveMs=%.6f items=%llu bytes=%llu",(unsigned long long)frame,name(Stage(i/Tags)),(i%Tags)/4,i%4,c.calls,c.exclusive*1e-6,c.inclusive*1e-6,(unsigned long long)c.items,(unsigned long long)c.bytes);}
        for(unsigned stage=0;stage<StageCount;++stage){CPU total{};for(unsigned tag=0;tag<Tags;++tag){const auto& c=cpu[stage*Tags+tag];total.calls+=c.calls;total.exclusive+=c.exclusive;total.items+=c.items;total.bytes+=c.bytes;}
            logf("MATERIAL_STAGE frame=%llu stage=%s calls=%u cpuMs=%.6f items=%llu bytes=%llu nativeStride=%u",(unsigned long long)frame,name(Stage(stage)),total.calls,total.exclusive*1e-6,(unsigned long long)total.items,(unsigned long long)total.bytes,stage==NativeDraw&&gpuSample&&!fullScene&&!(census&&census->targeting)?NativeStride:1u);}
        logf("MATERIAL_PROFILE frame=%llu cpuExclusiveMs=%.6f clockReads=%llu queryCpuMs=%.6f newQueries=%u gpuRecording=%u nativeCpuVisits=%u nativeCpuSkipped=%u gpuSpanLimit=%u",(unsigned long long)frame,sum*1e-6,(unsigned long long)reads,queryNs*1e-6,queryCreates,unsigned(gpuSample&&!gpuDisabled),nativeCpuVisits,nativeCpuSkipped,spanLimit);
        static const char* counterNames[]={"candidates","rangeRejected","noContribution","normalHit","normalMiss","boundsVertices","poseVertices","poseBudget","geometryHit","geometryBuilt","occlusionDraw","occlusionFarSkipped","knownCaptureState","admissionRasterBatch","earlyNormalRefused"};
        for(unsigned i=0;i<counts.size();++i)if(counts[i])logf("MATERIAL_WORK frame=%llu counter=%s count=%llu",(unsigned long long)frame,counterNames[i],(unsigned long long)counts[i]);active=false;parent=nullptr;
    }
    void poll(){
        if(gpuDisabled)return;
        for(auto& s:slots){if(!s.pending)continue;BOOL disjoint=FALSE;HRESULT hr=s.disjoint->GetData(&disjoint,sizeof disjoint,0);if(hr==S_FALSE)continue;if(FAILED(hr)){fail("disjoint",hr);return;}
            if(disjoint){logf("MATERIAL_GPU frame=%llu discarded=disjoint",(unsigned long long)s.frame);missingShaderGPU(s,"disjoint");s.pending=false;continue;}
            uint64_t hz=0;hr=s.frequency->GetData(&hz,sizeof hz,0);if(hr==S_FALSE)continue;if(FAILED(hr)){fail("frequency",hr);return;}
            if(!hz){logf("MATERIAL_GPU frame=%llu discarded=zeroFrequency",(unsigned long long)s.frame);missingShaderGPU(s,"zero-frequency");s.pending=false;continue;}
            struct Result{double ms=0;uint64_t items=0;unsigned calls=0;};std::array<Result,StageCount*Tags> results{};std::array<Result,ShaderBins> shaderResults{};bool ready=true,valid=true;
            for(unsigned i=0;i<s.used;++i){auto& p=s.pairs[i];uint64_t a=0,b=0;
                hr=p.first->GetData(&a,sizeof a,0);if(hr==S_FALSE){ready=false;break;}if(FAILED(hr)){fail("start",hr);return;}
                hr=p.last->GetData(&b,sizeof b,0);if(hr==S_FALSE){ready=false;break;}if(FAILED(hr)){fail("end",hr);return;}
#ifdef NORTHLIGHT_PROFILE_BUILD
                if(p.submits==1){
                    uint64_t first=0,last=0;
                    hr=p.submitBegin->GetData(&first,sizeof first,0);if(hr==S_FALSE){ready=false;break;}if(FAILED(hr)){fail("submit-start",hr);return;}
                    hr=p.submitEnd->GetData(&last,sizeof last,0);if(hr==S_FALSE){ready=false;break;}if(FAILED(hr)){fail("submit-end",hr);return;}
                    if(first<a||last<first||b<last){valid=false;break;}
                    p.submitTick=first;p.before=first-a;p.inside=last-first;p.after=b-last;
                    if(p.havePixels){
                        hr=p.occlusion->GetData(&p.pixels,sizeof p.pixels,0);
                        if(hr==S_FALSE){ready=false;break;}
                        if(FAILED(hr))p.havePixels=false;
                    }
                }
#endif
                if(b<a){valid=false;break;}auto& r=results[unsigned(p.stage)*Tags+p.tag];const double ms=double(b-a)*1000/double(hz);r.ms+=ms;r.items+=p.items;++r.calls;
                if(p.shaderBin<ShaderBins){auto& shader=shaderResults[p.shaderBin];shader.ms+=ms;shader.items+=p.items;++shader.calls;}}
            if(!ready)continue;s.pending=false;
            if(!valid){logf("MATERIAL_GPU frame=%llu discarded=nonmonotonic",(unsigned long long)s.frame);missingShaderGPU(s,"nonmonotonic");continue;}
            double total=0;for(unsigned i=0;i<results.size();++i){auto& r=results[i];if(!r.calls)continue;total+=r.ms;
                logf("%s frame=%llu stage=%s domain=%u mode=%u spans=%u ms=%.6f items=%llu",fullScene?"SCENE_GPU":"MATERIAL_GPU",(unsigned long long)s.frame,name(Stage(i/Tags)),(i%Tags)/4,i%4,r.calls,r.ms,(unsigned long long)r.items);}
            logf("%s frame=%llu attempted=%u measured=%u complete=%u sumIntervalsMs=%.6f",fullScene?"SCENE_GPU_COVERAGE":"MATERIAL_GPU_COVERAGE",(unsigned long long)s.frame,s.attempted,s.used,unsigned(s.used==s.attempted&&(!fullScene||s.sceneClosed)&&(!census||!census->targeting||fullScene)),total);
            if(census&&census->targeting){
#ifdef NORTHLIGHT_PROFILE_BUILD
                for(unsigned i=0;i<s.used;++i){const auto& p=s.pairs[i];
                    if(p.shaderBin>=ShaderBins)continue;
                    const auto route=p.shaderBin%Census::Routes;
                    if(route!=Census::Native&&route!=Census::Immediate)continue;
                    if(p.submits!=1){logf("SCENE_SHADER_SUBMIT frame=%llu span=%u submits=%u route=%s",(unsigned long long)s.frame,i,p.submits,Census::routeName(route));continue;}
                    const double ms=1000.0/double(hz);
                    logf("SCENE_SHADER_SUBMIT frame=%llu span=%u submits=1 ordinal=%u vertices=%u startIndex=%u primitives=%llu beforeMs=%.6f physicalMs=%.6f afterMs=%.6f physicalCpuMs=%.6f route=%s samplesKnown=%u passingSamples=%lu gpuSubmitTicks=%llu gpuHz=%llu cpuSubmitStartNs=%llu",
                        (unsigned long long)s.frame,i,p.ordinal,p.vertices,p.startIndex,(unsigned long long)p.items,p.before*ms,p.inside*ms,p.after*ms,p.submitCpuNs*1e-6,Census::routeName(route),unsigned(p.havePixels),(unsigned long)p.pixels,
                        (unsigned long long)p.submitTick,(unsigned long long)hz,(unsigned long long)p.submitCpuStart);
                }
#endif
                unsigned measured=0;
                for(unsigned i=0;i<ShaderBins;++i){const auto& r=shaderResults[i];if(!r.calls)continue;
                    measured+=r.calls;
                    logf("SCENE_SHADER_GPU frame=%llu class=%s route=%s vs=%016llx ps=%016llx spans=%u ms=%.6f primitives=%llu",
                        (unsigned long long)s.frame,Census::className(i/Census::Routes),Census::routeName(i%Census::Routes),
                        (unsigned long long)census->targetVs,(unsigned long long)census->targetPs,r.calls,r.ms,(unsigned long long)r.items);
                }
                logf("SCENE_SHADER_GPU_COVERAGE frame=%llu attempted=%u measured=%u complete=%u status=resolved sceneClosed=%u",
                    (unsigned long long)s.frame,s.targetCalls,measured,unsigned(measured==s.targetCalls&&s.sceneClosed),unsigned(s.sceneClosed));
            }
        }
    }
    void reset(){active=false;collectShaders=false;parent=nullptr;sceneStart=sceneEnd=effectsEnd=0;++epoch;for(const auto& s:slots)if(s.pending)missingShaderGPU(s,"reset");releaseGPU();gpuDisabled=!d;}
};
