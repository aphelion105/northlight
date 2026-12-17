#pragma once
#include "crowd_camera_bounds.h"
#include "actor_draw_policy.h"
#include "crowd_coverage_plan.h"
#include "job_system.h"
#include <d3d9.h>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <vector>

// Automatic mode learns resident geometry once and issues bounded groups.
// The profiling trial also has an individual discovery and an audit pass.
class NorthlightEarlyCrowdProbe {
    using Box=NorthlightCrowdCamera::Box;
    static constexpr unsigned Stride=8, Lead=128, Batch=384, Capacity=4608, Group=8;
    static constexpr unsigned Plan=6, Individual=7, Packed=8, Period=31;
    static_assert(Lead%Stride==0&&Batch%Stride==0);
    using Clock=std::chrono::steady_clock;
    struct Timer {
        unsigned long long& total;
        Clock::time_point start=Clock::now();
        explicit Timer(unsigned long long& ns):total(ns){}
        ~Timer(){total+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();}
    };
    struct Slot {
        IDirect3DQuery9 *query=nullptr,*actual=nullptr;
        Box proposal;
        NorthlightCrowdCamera::Root root;
        unsigned epoch=0,leader=Capacity;
        bool checked=false,candidate=false,projected=false;
        bool answered=false,occluded=false;
        void clear(){
            if(query)query->Release();
            if(actual)actual->Release();
            *this={};
        }
        void reuse(){
            auto* q=query;auto* a=actual;
            *this={};query=q;actual=a;
        }
    };
    struct Counts {
        unsigned eligible=0,sampled=0,captured=0,bounded=0,projected=0;
        unsigned issued=0,queries=0,ready=0,hidden=0,contained=0,candidates=0,errors=0;
        unsigned verified=0,visible=0,unknown=0,original=0,zero=0,projectedZero=0,repeated=0;
        unsigned deferred=0,deferredProposals=0;
        unsigned long long issueNs=0,checkNs=0;
    };
    struct Pass {
        std::vector<Slot> slots;
        Counts stats;
        unsigned source=0;
    } individual,packed;
    unsigned source=0,ordinal=0,epoch=0;
    using Demand=NorthlightCrowdCamera::Demand;
    Demand demand;
    bool discovery()const{return automatic()&&demand.age==1;}
    bool issued=false;
    struct Totals {
        unsigned frames=0,draws=0,queried=0,queries=0,ready=0,skips=0,kept=0,errors=0;
    } totals;
    enum class Trial {Off,Verify,Cull,Automatic};
    static Trial trialMode(){
#ifdef NORTHLIGHT_PROFILE_BUILD
        const auto* value=std::getenv("NORTHLIGHT_CROWD_ENTRY");
        if(sizeof(void*)==4&&value){
            if(!std::strcmp(value,"verify"))return Trial::Verify;
            if(!std::strcmp(value,"cull"))return Trial::Cull;
        }
        // Profiling controls and the visibility survey keep their original baseline.
        return Trial::Off;
#else
        return NorthlightActorDraw::cameraCulling()?Trial::Automatic:Trial::Off;
#endif
    }
    const Trial trial=trialMode();
    using Coverage=NorthlightCrowdCamera::CoverageBatch<Batch,Group>;
    // The worker sees only copied boxes and translation hints. If the next
    // frame starts before it finishes, the render thread uses scalar packing.
    struct Planner {
        std::array<Coverage,(Capacity+Batch-1)/Batch> batches;
        NorthlightJobs::Counter counter;
        NorthlightJobs::System jobs;
        unsigned planned=0;
        bool pending=false,usable=false;
        void begin(unsigned frame){
            usable=pending&&planned+1==frame&&counter.done()&&!counter.failed();
            pending=false;
        }
        void schedule(unsigned frame,const Pass& pass){
            if(!counter.done())return;
            counter.clearFailure();
            for(unsigned k=0;k<batches.size();++k){
                auto& b=batches[k];b.size=0;
                const unsigned first=k*Batch+Lead;
                for(unsigned j=first;j<std::min(first+Batch,Capacity);++j){
                    const auto& s=pass.slots[j];
                    if(s.proposal.valid()){
                        const bool retry=s.leader<Capacity&&!pass.slots[s.leader].occluded;
                        b.entries[b.size++]={s.proposal,s.root,j,retry?Coverage::retryOrder(j,frame):0u};
                    }
                }
            }
            planned=frame;pending=true;
            for(auto& b:batches)if(b.size)
                jobs.kick(counter,[](void* data){static_cast<Coverage*>(data)->build();},&b);
        }
    };
    std::unique_ptr<Planner> planner;
    unsigned plannedBatches=0,removedRects=0,sharedRoots=0,poseTransfers=0;
    unsigned edgeBoxes=0,edgeHits=0;
    unsigned proposalCount=0,missingBatch=0,missDepth=0,missScreen=0,headBoxes=0;
    const unsigned stride=trial==Trial::Off?Stride:1;
    unsigned phase=0,pending=0,expected=0,retained=0,skipped=0;
    std::vector<unsigned> checked;
    unsigned singles=0,weighted=0;
#ifdef NORTHLIGHT_PROFILE_BUILD
    bool enabled=std::getenv("NORTHLIGHT_CROWD_VISIBILITY")!=nullptr;
#else
    static constexpr bool enabled=false;
#endif
    NorthlightReplayBounds::EnvelopeCache envelopes;
    NorthlightReplayMetadata::Cache<NorthlightReplayBounds::Prepared,IDirect3DVertexShader9,IDirect3DVertexDeclaration9> metadata;
    NorthlightReplayBounds::Budget budget;
    struct Identity {
        std::weak_ptr<const NorthlightDrawSnapshot::Mesh> mesh;
        std::shared_ptr<const NorthlightReplayBounds::Prepared> program;
        std::shared_ptr<const NorthlightReplayBounds::SkinEnvelope> skin;
        NorthlightReplayBounds::EnvelopeCache::SingleView single;
        NorthlightDrawSnapshot::Draw draw;
        NorthlightCaptureMetadata::IndexedSource source;
        template<class Cache> void remember(const NorthlightDrawSnapshot::Draw& drawNow,IDirect3DVertexDeclaration9* decl,
                     const std::shared_ptr<const NorthlightDrawSnapshot::Mesh>& owner,NorthlightDrawSnapshot::Frame& resident,
                     const std::shared_ptr<const NorthlightReplayBounds::Prepared>& prepared,Cache& envelopes){
            if(!resident.indexedSource(*owner,decl,source)){program.reset();return;}
            program=prepared;draw=drawNow;mesh=owner;skin=envelopes.cameraSkin(*prepared,owner);
            if(skin)single={};else envelopes.singleView(*prepared,owner,single);
        }
        bool matches(const DeviceMirror& m,const NorthlightDrawSnapshot::Draw& a)const{
            const auto& stream=m.streams[0];
            if(!program||draw.topology!=a.topology||draw.indexed!=a.indexed||draw.base!=a.base||
               draw.start!=a.start||draw.primitives!=a.primitives||draw.minimum!=a.minimum||draw.vertices!=a.vertices||
               source.buffers[0].buffer!=stream.buffer||source.buffers[1].buffer!=m.indices||
               source.offset!=stream.offset||source.stride!=stream.stride)return false;
            NorthlightCaptureMetadata::Info live[2]{};
            NorthlightTrackedBuffers::captureMetadata(source.buffers,live,2);
            return live[0].known&&live[1].known&&live[0].identity==source.identity[0]&&live[1].identity==source.identity[1]&&
                   live[0].revision==source.revision[0]&&live[1].revision==source.revision[1];
        }
    };
    std::vector<Identity> history;
    template<class Source> bool ready(Identity& id,IDirect3DDevice9* d,IDirect3DVertexShader9* vs,const DeviceMirror& mirror,
            const NorthlightDrawSnapshot::Draw& draw,NorthlightReplayBounds::Bounds& view,Source& reuse){
        if(!id.program||!mirror.knownIndexedStreamZero(vs,mirror.declaration)||!mirror.declaration||
           !id.matches(mirror,draw)||metadata.find(vs,mirror.declaration)!=id.program||d->GetNPatchMode()!=0)return false;
        const auto owner=id.mesh.lock();if(!owner)return false;
        float bank[1024];const float* constants=nullptr;
        unsigned first=0,count=256;
        if(id.skin){first=31;count=3*id.skin->paletteEnd;}
        if(!id.single.parts.empty()){first=id.single.begin;count=id.single.end-first;}
        if(!count||first+count>256)return false;
        if(mirror.borrowKnownVertexFloats(first,count))constants=mirror.vsFloat[0];
        else{
            if(FAILED(d->GetVertexShaderConstantF(first,bank+4*first,count)))return false;
            constants=bank;
        }
        static constexpr float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        if(!id.single.parts.empty()){
            if(!id.single.evaluate(constants,view))return false;
            ++singles;
        }else if(id.skin){
            if(!id.skin->evaluate(constants,identity,view))return false;
            ++weighted;
        }else if(envelopes.calculatePrepared(*id.program,*owner,owner,constants,identity,budget,view,
            NorthlightReplayBounds::EnvelopeCache::Stage::Cheap)!=NorthlightReplayBounds::Status::Valid)return false;
        reuse.setGeometry(owner,mirror.declaration);return true;
    }
    static bool start(IDirect3DDevice9* d,IDirect3DQuery9*& q){
        if(!q&&FAILED(d->CreateQuery(D3DQUERYTYPE_OCCLUSION,&q)))return false;
        return q&&SUCCEEDED(q->Issue(D3DISSUE_BEGIN));
    }
    IDirect3DVertexShader9* vsBox=nullptr;
    IDirect3DPixelShader9* psBox=nullptr;
    IDirect3DVertexDeclaration9* declBox=nullptr;
    IDirect3DVertexBuffer9* vertices=nullptr;
    struct Vertex {float x,y,z,w;};
    bool geometry(IDirect3DDevice9* d){
        // Pass clip space through unchanged. No fixed-function draws or
        // changes to the game constant bank, stream frequency or viewport.
        static constexpr DWORD vs[]={0xfffe0200,0x0200001f,0x80000000,0x900f0000,
                                      0x02000001,0xc00f0000,0x90e40000,0x0000ffff};
        static constexpr DWORD ps[]={0xffff0200,0x05000051,0xa00f0000,0,0,0,0x3f800000,
                                      0x02000001,0x800f0800,0xa0e40000,0x0000ffff};
        static constexpr D3DVERTEXELEMENT9 layout[]={{0,0,D3DDECLTYPE_FLOAT4,0,D3DDECLUSAGE_POSITION,0},D3DDECL_END()};
        if(!vsBox&&FAILED(d->CreateVertexShader(vs,&vsBox)))return false;
        if(!psBox&&FAILED(d->CreatePixelShader(ps,&psBox)))return false;
        if(!declBox&&FAILED(d->CreateVertexDeclaration(layout,&declBox)))return false;
        if(!vertices&&FAILED(d->CreateVertexBuffer(sizeof(Vertex)*6*Batch,
            D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&vertices,nullptr)))return false;
        return true;
    }
    bool issue(IDirect3DDevice9* d,unsigned first,Pass& pass){
        auto& slots=pass.slots;auto& stats=pass.stats;
        const auto step=discovery()?1u:(&pass==&packed?Group:1u);
        double areaTested=0;
        Timer timer{stats.issueNs};
        const unsigned end=std::min(unsigned(slots.size()),first+Batch/stride);
        while(first<end&&!slots[first].proposal.valid())++first;
        if(first>=end)return true;
        if(phase==Individual)for(auto i=first;i<end;++i)proposalCount+=slots[i].proposal.valid();
        D3DVIEWPORT9 viewport;
        UINT offset=0,streamStride=0,freq=0;
        using NorthlightDrawSnapshot::Ref;
        Ref<IDirect3DVertexBuffer9> stream;
        Ref<IDirect3DVertexShader9> oldVS;
        Ref<IDirect3DPixelShader9> oldPS;
        Ref<IDirect3DVertexDeclaration9> decl;
        if(!geometry(d)||FAILED(d->GetViewport(&viewport))||!viewport.Width||!viewport.Height||
           !(viewport.MaxZ>viewport.MinZ)||FAILED(d->GetStreamSourceFreq(0,&freq))||freq!=1||
           FAILED(d->GetStreamSource(0,stream.out(),&offset,&streamStride))||!stream.p||
           FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p||FAILED(d->GetVertexShader(oldVS.out()))||
           !oldVS.p||FAILED(d->GetPixelShader(oldPS.out()))){++missingBatch;return true;}
        const auto batch=first<Lead?0:(first-Lead)/Batch;
        const auto* plan=planner&&planner->usable&&phase==Packed?&planner->batches[batch]:nullptr;
        unsigned indices[Batch],used=0;
        for(unsigned i=first;i<end;++i){
            const auto& b=slots[i].proposal;
            if(b.valid()&&b.z>viewport.MinZ&&b.z<viewport.MaxZ&&b.left>=viewport.X&&b.top>=viewport.Y&&
               b.right<=viewport.X+viewport.Width&&b.bottom<=viewport.Y+viewport.Height){
                if(automatic()){
                    if(used>=Demand::MaxQueries*step)break;
                    const double area=(b.right-b.left)*(b.bottom-b.top);
                    const double pixels=double(viewport.Width)*viewport.Height;
                    if(area>pixels/256||areaTested+area>.25*pixels)continue;
                    areaTested+=area;
                }
                indices[used++]=i;
            }
            else if(phase==Individual&&b.valid()){
                if(b.z<=viewport.MinZ||b.z>=viewport.MaxZ)++missDepth;else ++missScreen;
            }
        }
        if(!used)return true;
        // A viewport change or a lost proposal invalidates the entire group.
        // Compare in source order before using any of the worker's decisions.
        if(plan&&plan->size==used){
            for(unsigned i=0;i<used;++i){
                const auto& entry=plan->entries[i];
                const auto& actual=slots[indices[i]].proposal;
                if(entry.index!=indices[i]||!entry.box.contains(actual)||!actual.contains(entry.box)){plan=nullptr;break;}
            }
        }else plan=nullptr;
        if(plan){
            for(unsigned i=0;i<used;++i)indices[i]=plan->entries[plan->order[i]].index;
            ++plannedBatches;sharedRoots+=plan->shared;removedRects+=plan->removed;
        }
        const unsigned emitted=used-(plan?plan->removed:0);
        void* data=nullptr;
        if(FAILED(vertices->Lock(0,emitted*6*sizeof(Vertex),&data,D3DLOCK_DISCARD))){++stats.errors;return true;}
        for(unsigned i=0,written=0;i<used;++i){
            if(plan&&!plan->emit[i])continue;
            const auto b=slots[indices[i]].proposal;
            const auto point=[&](float x,float y){return Vertex{2*(x-viewport.X)/viewport.Width-1,
                1-2*(y-viewport.Y)/viewport.Height,(b.z-viewport.MinZ)/(viewport.MaxZ-viewport.MinZ),1};};
            const Vertex a=point(b.left,b.top),r=point(b.right,b.top);
            const Vertex l=point(b.left,b.bottom),c=point(b.right,b.bottom);
            const Vertex quad[]={a,r,l,l,r,c};
            std::memcpy(static_cast<Vertex*>(data)+6*written++,quad,sizeof quad);
        }
        if(FAILED(vertices->Unlock())){++stats.errors;return true;}
        struct State {D3DRENDERSTATETYPE key;DWORD value,before=0;};
        State states[]={{D3DRS_COLORWRITEENABLE,0},{D3DRS_COLORWRITEENABLE1,0},{D3DRS_COLORWRITEENABLE2,0},
            {D3DRS_COLORWRITEENABLE3,0},{D3DRS_ALPHATESTENABLE,0},{D3DRS_ALPHABLENDENABLE,0},
            {D3DRS_SCISSORTESTENABLE,0},{D3DRS_CLIPPLANEENABLE,0},{D3DRS_STENCILENABLE,0},
            {D3DRS_ZWRITEENABLE,0},{D3DRS_DEPTHBIAS,0},{D3DRS_SLOPESCALEDEPTHBIAS,0},
            {D3DRS_ZENABLE,D3DZB_TRUE},{D3DRS_ZFUNC,D3DCMP_LESSEQUAL},{D3DRS_CULLMODE,D3DCULL_NONE},
            {D3DRS_FILLMODE,D3DFILL_SOLID},{D3DRS_MULTISAMPLEMASK,~0u}};
        for(auto& s:states)if(FAILED(d->GetRenderState(s.key,&s.before))){++stats.errors;return true;}
        const auto prepare=[&]{
            for(auto& s:states)if(s.before!=s.value&&FAILED(d->SetRenderState(s.key,s.value)))return false;
            return SUCCEEDED(d->SetVertexShader(vsBox))&&SUCCEEDED(d->SetPixelShader(psBox))&&
                SUCCEEDED(d->SetVertexDeclaration(declBox))&&SUCCEEDED(d->SetStreamSource(0,vertices,0,sizeof(Vertex)));
        };
        if(prepare())for(unsigned i=0,offsetRect=0;i<used;i+=step){
            const auto n=std::min(step,used-i);
            const auto beginRect=offsetRect;
            for(unsigned j=i;j<i+n;++j)offsetRect+=!plan||plan->emit[j];
            auto* &q=slots[indices[i]].query;
            if(!start(d,q)){++stats.errors;continue;}
            const auto result=d->DrawPrimitive(D3DPT_TRIANGLELIST,6*beginRect,2*(offsetRect-beginRect));
            const auto finish=q->Issue(D3DISSUE_END);
            if(FAILED(result)||FAILED(finish)){++stats.errors;continue;}
            ++stats.queries;stats.issued+=n;issued=true;
            // Each rectangle in this group is covered by the same zero proof.
            for(unsigned j=i;j<i+n;++j){
                auto& slot=slots[indices[j]];
                slot.leader=indices[i];slot.epoch=epoch;
            }
        }else ++stats.errors;
        bool ok=SUCCEEDED(d->SetStreamSource(0,stream.p,offset,streamStride));
        ok&=SUCCEEDED(d->SetVertexDeclaration(decl.p));
        ok&=SUCCEEDED(d->SetPixelShader(oldPS.p));
        ok&=SUCCEEDED(d->SetVertexShader(oldVS.p));
        for(auto& s:states)if(s.before!=s.value)ok&=SUCCEEDED(d->SetRenderState(s.key,s.before));
        return ok;
    }
    Pass& active(){return automatic()||phase==Packed?packed:individual;}
    bool currentZero(Pass& pass,const Slot& slot){
        if(slot.leader>=Capacity||slot.epoch!=epoch)return false;
        auto& leader=pass.slots[slot.leader];
        if(!leader.answered){
            DWORD pixels=0;
            leader.answered=leader.query->GetData(&pixels,sizeof pixels,0)==S_OK;
            leader.occluded=leader.answered&&pixels==0;
        }
        pass.stats.ready+=leader.answered;
        pass.stats.hidden+=leader.occluded;
        return leader.occluded;
    }
    static bool raster(IDirect3DDevice9* d){
        DWORD bias=0,slope=0,func=0;
        return SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC,&func))&&
               (func==D3DCMP_LESS||func==D3DCMP_LESSEQUAL||func==D3DCMP_EQUAL)&&
               SUCCEEDED(d->GetRenderState(D3DRS_DEPTHBIAS,&bias))&&!(bias&0x7fffffffu)&&
               SUCCEEDED(d->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS,&slope))&&!(slope&0x7fffffffu);
    }
public:
    // Reject even potential oDepth operands. An immediate or a comment
    // matching the register encoding only costs an optimization.
    static bool rasterDepth(const std::vector<DWORD>& words){
        if(words.size()<2||(words.front()>>16)!=0xffff||words.back()!=D3DSIO_END)return false;
        for(size_t i=1;i<words.size();++i){
            const auto v=words[i];
            if((v&0x80000000u)&&(((v>>28)&7)|((v>>8)&24))==D3DSPR_DEPTHOUT)return false;
        }
        return true;
    }
    NorthlightEarlyCrowdProbe(){
        if(automatic()||(!enabled&&!full()))return;
        for(auto* pass:{&individual,&packed})pass->slots.resize(full()?Capacity:768);
        if(full()){history.resize(Capacity);checked.reserve(Capacity);}
        if(full()&&std::getenv("NORTHLIGHT_CROWD_PLAN")){
            planner.reset(new(std::nothrow) Planner);
            if(planner&&!planner->jobs.start(4))planner.reset();
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            if(planner)envelopes.enableCameraSupport();
#endif
        }
    }
    bool full()const{return trial!=Trial::Off;}
    bool automatic()const{return trial==Trial::Automatic;}
    bool culling()const{return automatic()||trial==Trial::Cull;}
    bool eligible(){
        if(!automatic())return true;
        return demand.visit();
    }
    template<class Log> void finish(unsigned frame,bool trace,Log log){
        issued=false;
        if(!automatic())return;
        const bool current=source==frame&&phase==Packed;
        const auto& s=packed.stats;
        if(trace){
            ++totals.frames;totals.draws+=demand.seen;
            if(current){
                totals.queried+=s.issued;totals.queries+=s.queries;totals.ready+=s.ready;
                totals.skips+=skipped;totals.kept+=retained;totals.errors+=s.errors;
            }
            if(frame%120==0){
                if(totals.queries||totals.errors||demand.active)
                    log("CROWD_CULL frame=%u frames=%u draws=%u queries=%u tested=%u ready=%u skipped=%u retained=%u errors=%u",
                        frame,totals.frames,totals.draws,totals.queries,totals.queried,totals.ready,totals.skips,totals.kept,totals.errors);
                totals={};
            }
        }
        demand.finish(current?s.queries:0,current?skipped:0,current?s.errors:0);
    }
    bool hasQueries()const{return issued;}
    bool dense()const{return activeCount()>=3000;}
    unsigned activeCount()const{return phase==Packed?packed.stats.eligible:individual.stats.eligible;}
    bool take(unsigned frame)const{return full()||(enabled&&frame%Period>=Plan&&frame%Period<=Packed);}
    void noteSkip(bool captured,bool pose){++skipped;retained+=captured;poseTransfers+=pose;}
    void invalidate(){++epoch;issued=false;}
    void reset(){
        if(planner){planner->pending=planner->usable=false;planner->jobs.wait(planner->counter);}
        const auto drop=[](auto*& ptr){if(ptr)ptr->Release();ptr=nullptr;};
        drop(vsBox);drop(psBox);drop(declBox);drop(vertices);
        for(auto* pass:{&individual,&packed}){
            for(auto& slot:pass->slots)slot.clear();
            pass->stats={};pass->source=0;
        }
        checked.clear();pending=expected=phase=0;issued=false;demand={};totals={};
        for(auto& id:history)id={};
        metadata.clear();envelopes.clear();ordinal=source=epoch=0;
    }
    struct Sample {
        unsigned index=Capacity;
        bool active()const{return index<Capacity;}
        bool beforeCapture=false,zero=false;
    };
    template<class InWorld> bool begin(IDirect3DDevice9* d,unsigned frame,Sample& sample,InWorld inWorld){
        if(source!=frame||!phase){
            if(automatic()&&packed.slots.empty()){
                history.resize(Demand::Window);
                packed.slots.resize(Demand::Window);
            }
            phase=automatic()?(!phase||source+1!=frame||!demand.age?Plan:Packed):full()?(!phase||source+1!=frame||frame%128==0?Plan:phase==Plan?Individual:Packed):frame%Period;
            if(phase==Plan||source+1!=frame){
                for(auto* pass:{&individual,&packed}){
                    for(auto& slot:pass->slots)slot.reuse();
                    pass->stats={};pass->source=0;
                }
            }else if(full()&&phase==Packed){
                // Query objects can survive. A zero result never does.
                for(auto& slot:packed.slots){
                    // Keep the successful individual proposals together.
                    // Even these must pass another query in the new frame.
                    const auto prev=automatic()&&demand.age==2&&!slot.candidate?Box{}:slot.proposal;
                    const auto root=slot.root;
                    slot.reuse();slot.proposal=prev;slot.root=root;
                }
            }
            source=frame;ordinal=retained=skipped=singles=weighted=0;
            plannedBatches=removedRects=sharedRoots=poseTransfers=edgeBoxes=edgeHits=0;
            proposalCount=missingBatch=missDepth=missScreen=headBoxes=0;
            if(planner)planner->begin(frame);
            auto& pass=active();pass.stats={};
            if(phase!=Plan)pass.source=frame;
            metadata.beginFrame();envelopes.beginFrame(false,4096,true,true,true);
            budget={0,0,full()?131072u:65536u,4194304};
        }
        auto& pass=active();
        ++pass.stats.eligible;
        // The first actor-shaped shader can belong to a different depth
        // band. Do not spend the first query batch on that viewport.
        unsigned n;
        if(automatic()){
            static_assert(Demand::Window==Batch);
            if(!inWorld())return true;
            if(demand.seen-1==demand.issueAt)return phase==Plan||issue(d,0,pass);
            n=demand.seen-1-demand.first;
            if(n+1==Demand::Window)issued=false;
        }else{
            if(planner&&!ordinal&&!inWorld())return true;
            n=ordinal++;
            if(phase!=Plan&&n%Batch==0&&n<pass.slots.size()*stride&&!issue(d,(n+Lead)/stride,pass))return false;
        }
        if(n>=pass.slots.size()*stride)return true;
        if(n%stride==(frame/Period)%stride){
            ++pass.stats.sampled;
            if(phase!=Packed||pass.slots[n/stride].leader<Capacity){
                // Skip even the world/material eligibility walk for a late
                // or positive query. These calls take the full draw path.
                if((planner||automatic())&&phase==Packed){
                    if(!currentZero(pass,pass.slots[n/stride]))return true;
                    sample.zero=true;
                }
                sample.index=n/stride;
                // Learn from the normal capture. Only that path can build cold
                // envelopes. The packed check can consume ready entries only.
                sample.beforeCapture=phase==Packed;
            }
        }
        return true;
    }
    template<class World,class Source> void observe(IDirect3DDevice9* d,World& world,const Sample& sample,size_t before,IDirect3DVertexShader9* vs,
                                       NorthlightDrawSnapshot::Frame& resident,const NorthlightDrawSnapshot::Draw& draw,Source* reuse,const DeviceMirror& mirror){
        auto& pass=active();auto& stats=pass.stats;
        std::optional<Timer> timer;
        if(!full())timer.emplace(stats.checkNs);
        auto& slot=pass.slots[sample.index];
        const bool hidden=sample.zero||currentZero(pass,slot);
        if(!hidden&&(phase==Packed||(full()&&phase==Individual)))return;
        const bool captured=!sample.beforeCapture&&world.crowdCaptureCount()==before+1;
        stats.captured+=captured;
        NorthlightReplayBounds::Bounds view;
        auto* id=full()&&phase!=Plan?&history[sample.index]:nullptr;
        if(!(reuse&&id&&ready(*id,d,vs,mirror,draw,view,*reuse))&&
           !world.crowdCaptureBounds(vs,envelopes,metadata,budget,view,captured,resident,draw,reuse,id))return;
        ++stats.bounded;
        float rows[16];D3DVIEWPORT9 vp;
        const auto* projection=mirror.borrowKnownVertexFloats(2,4);
        if(!projection&&FAILED(d->GetVertexShaderConstantF(2,rows,4)))return;
        if(mirror.active()&&mirror.viewportKnown)vp=mirror.viewport;
        else if(FAILED(d->GetViewport(&vp)))return;
        const auto box=NorthlightCrowdCamera::project(view,projection?projection[0]:rows,vp,automatic()||bool(planner));
        if(!box.valid())return;
        ++stats.projected;
        const auto expanded=box.predict();
        const auto proposal=automatic()||planner?expanded.clipped(vp):expanded;
        const bool atEdge=planner&&proposal.valid()&&!proposal.contains(expanded);
        edgeBoxes+=atEdge;
        if(phase==Plan){
            slot.proposal=proposal;
            headBoxes+=sample.index<Lead&&proposal.valid();
            if(planner){
                const auto* rows=mirror.borrowKnownVertexFloats(31,3);
                slot.root=NorthlightCrowdCamera::Root::read(rows?rows[0]:nullptr);
            }
            return;
        }
        slot.projected=true;
        if(slot.leader==Capacity||slot.epoch!=epoch||!slot.proposal.contains(box))return;
        ++stats.contained;
        if(!hidden||(!full()&&!raster(d)))return;
        if(planner){
            const auto* root=mirror.borrowKnownVertexFloats(31,3);
            packed.slots[sample.index].root=NorthlightCrowdCamera::Root::read(root?root[0]:nullptr);
            // Only single-transform packets keep exactly the ordinary view bound.
            if(id&&!id->single.parts.empty()&&reuse&&reuse->mesh&&reuse->declaration&&mirror.heldByThisThread()&&mirror.active()){
                auto stamp=mirror.constantEpoch.stamp(true);stamp.held=true;
                if(reuse->pose.bind(stamp,reuse->mesh.get(),vs,reuse->declaration))reuse->pose.bounds=view;
            }
        }
        slot.candidate=true;
        edgeHits+=atEdge;
        if(!full())++stats.candidates;
        if(phase==Individual||full())packed.slots[sample.index].proposal=proposal;
    }
    template<class State> bool reject(const Sample& sample,State state){
        const auto& s=active().slots[sample.index];
        if(!s.candidate||phase!=Packed)return false;
        DWORD z,func,bias,slope,stencil,two,fail,zfail,fill;
        if(!state(D3DRS_FILLMODE,fill)||fill!=D3DFILL_SOLID||
           !state(D3DRS_ZENABLE,z)||!state(D3DRS_ZFUNC,func)||!state(D3DRS_DEPTHBIAS,bias)||
           !state(D3DRS_SLOPESCALEDEPTHBIAS,slope)||!state(D3DRS_STENCILENABLE,stencil))return false;
        const bool sideEffects=stencil&&(!state(D3DRS_TWOSIDEDSTENCILMODE,two)||two||
            !state(D3DRS_STENCILFAIL,fail)||fail!=D3DSTENCILOP_KEEP||
            !state(D3DRS_STENCILZFAIL,zfail)||zfail!=D3DSTENCILOP_KEEP);
        const NorthlightActorDraw::CameraDepth depth{z==D3DZB_TRUE,true,sideEffects,false};
        if(!depth.hidden(s.epoch==epoch,s.candidate,!((bias|slope)&0x7fffffffu),
                         func==D3DCMP_LESS||func==D3DCMP_LESSEQUAL))return false;
        ++packed.stats.candidates;
        if(auditing()){pending=source;++expected;}
        return true;
    }
    bool auditing()const{return trial==Trial::Verify&&source%13==3&&(!pending||pending==source);}
    template<class Draw> HRESULT audit(IDirect3DDevice9* d,const Sample& sample,bool worldDepth,Draw draw){
        if(!auditing())return draw();
        auto& s=packed.slots[sample.index];
        if(s.checked||s.epoch!=epoch||!worldDepth||!raster(d)||!start(d,s.actual)){
            ++packed.stats.errors;return draw();
        }
        auto result=draw();
        if(FAILED(s.actual->Issue(D3DISSUE_END))||FAILED(result))++packed.stats.errors;
        else {s.checked=true;checked.push_back(sample.index);}
        return result;
    }
    template<class Log> void pollTrial(unsigned frame,Log log,unsigned seeded){
        if(pending&&frame-pending>=3){
            unsigned verified=0,visible=0,unknown=0;
            for(unsigned index:checked){
                DWORD pixels=0;
                if(packed.slots[index].actual->GetData(&pixels,sizeof pixels,0)!=S_OK)++unknown;
                else if(pixels)++visible;
                else ++verified;
            }
            log("CROWD_AUDIT frame=%u expected=%u verified=%u visible=%u unknown=%u errors=%u",
                pending,expected,verified,visible,unknown,unsigned(checked.size()!=expected));
            checked.clear();pending=expected=0;
        }
        if(frame==source){
            const auto& s=active().stats;
            if(planner){
                // A late answer may propose work for the next 126 frames.
                // It can never authorize a skip, even in the current frame.
                if(phase==Individual)for(unsigned i=Lead;i<Capacity;++i){
                    const auto& old=individual.slots[i];
                    if(old.leader!=i||old.answered||old.epoch!=epoch)continue;
                    DWORD pixels=0;
                    if(old.query->GetData(&pixels,sizeof pixels,0)==S_OK&&!pixels){
                        packed.slots[i].proposal=old.proposal;
                        packed.slots[i].root=old.root;
                    }
                }
                if(phase==Individual||phase==Packed)planner->schedule(source,packed);
                if(phase!=Packed)log("CROWD_DISTRIBUTION frame=%u phase=%u projected=%u head=%u available=%u missedBatch=%u depth=%u screen=%u issued=%u",
                      source,phase,s.projected,headBoxes,proposalCount,missingBatch,missDepth,missScreen,s.issued);
                log("CROWD_PLAN frame=%u batches=%u sharedRoots=%u removedRects=%u poseTransfers=%u seededBounds=%u projected=%u edgeBoxes=%u edgeHits=%u",
                    source,plannedBatches,sharedRoots,removedRects,poseTransfers,seeded,s.projected,edgeBoxes,edgeHits);
            }
            log("CROWD_ENTRY frame=%u eligible=%u queries=%u issued=%u ready=%u hidden=%u bounded=%u candidates=%u skipped=%u retained=%u single=%u weighted=%u errors=%u",
                source,s.eligible,s.queries,s.issued,s.ready,s.hidden,s.bounded,s.candidates,skipped,retained,singles,weighted,s.errors);
        }
    }
    // A deferred spell executes later against a different depth transaction.
    // It cannot supply an immediate occlusion witness or seed a packed skip.
    void deferredSpell(const Sample& sample){
        if(phase==Plan||full())return;
        auto& pass=active();auto& s=pass.slots[sample.index];
        if(s.checked){++pass.stats.errors;return;}
        ++pass.stats.deferred;
        if(!s.candidate)return;
        ++pass.stats.deferredProposals;
        s.candidate=false;--pass.stats.candidates;
        if(&pass==&individual)packed.slots[sample.index].proposal={};
    }
    template<class Draw> HRESULT verify(IDirect3DDevice9* d,const Sample& sample,bool worldDepth,Draw draw){
        if(phase==Plan)return draw();
        auto& pass=active();auto& s=pass.slots[sample.index];
        if(&pass==&packed&&!s.candidate)return draw();
        // A single logical draw can make multiple physical submissions.
        // One zero cannot certify all passes. Keep it out of the result.
        if(s.candidate&&(s.checked||!worldDepth||s.epoch!=epoch||!raster(d))){
            s.candidate=false;--pass.stats.candidates;
            if(&pass==&individual)packed.slots[sample.index].proposal={};
        }
        if(s.checked){++pass.stats.repeated;return draw();}
        if(!start(d,s.actual)){++pass.stats.errors;return draw();}
        const auto result=draw();
        s.checked=SUCCEEDED(s.actual->Issue(D3DISSUE_END))&&SUCCEEDED(result);
        return result;
    }
    template<class Log> void poll(unsigned frame,Log log,unsigned seeded){
        if(full()){pollTrial(frame,log,seeded);return;}
        for(auto* pass:{&individual,&packed}){
            if(!pass->source||frame-pass->source<3)continue;
            auto& stats=pass->stats;
            for(auto& s:pass->slots)if(s.checked){
                DWORD pixels=0;
                if(s.actual->GetData(&pixels,sizeof pixels,0)!=S_OK)++stats.unknown;
                else{
                    ++stats.original;stats.zero+=pixels==0;stats.projectedZero+=!pixels&&s.projected;
                    if(s.candidate){
                        if(pixels){
                            ++stats.visible;
                            log("CROWD_MISS frame=%u slot=%u pixels=%lu",pass->source,unsigned(&s-pass->slots.data()),pixels);
                        }else ++stats.verified;
                    }
                }
            }
            log("%s frame=%u eligible=%u sampled=%u captured=%u bounded=%u projected=%u issued=%u queries=%u ready=%u hidden=%u contained=%u candidates=%u verified=%u visible=%u unknown=%u errors=%u original=%u zero=%u projectedZero=%u issueNs=%llu checkNs=%llu repeated=%u deferred=%u deferredProposals=%u",
                pass==&packed?"CROWD_PACKED":"CROWD_EARLY",pass->source,stats.eligible,stats.sampled,stats.captured,stats.bounded,stats.projected,
                stats.issued,stats.queries,stats.ready,stats.hidden,stats.contained,stats.candidates,stats.verified,stats.visible,
                stats.unknown,stats.errors,stats.original,stats.zero,stats.projectedZero,stats.issueNs,stats.checkNs,stats.repeated,
                stats.deferred,stats.deferredProposals);
            pass->source=0;
        }
    }
};
