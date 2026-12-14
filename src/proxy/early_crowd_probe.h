#pragma once
#include "crowd_camera_bounds.h"
#include <d3d9.h>
#include <array>
#include <chrono>
#include <cstdlib>

// Profile-only look-ahead test. Learn screen bounds, test them individually
// the next frame and pack the surviving proposals on the third frame.
// Every decision is checked against the real draw. Never suppress a draw.
class NorthlightEarlyCrowdProbe {
    using Box=NorthlightCrowdCamera::Box;
    static constexpr unsigned Stride=8, Lead=128, Batch=384, Capacity=768, Group=8;
    static constexpr unsigned Plan=6, Individual=7, Packed=8, Period=31;
    static_assert(Lead%Stride==0&&Batch%Stride==0);
    using Clock=std::chrono::steady_clock;
    struct Timer {
        unsigned long long& total;
        Clock::time_point start=Clock::now();
        ~Timer(){total+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();}
    };
    struct Slot {
        IDirect3DQuery9 *query=nullptr,*actual=nullptr;
        Box proposal;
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
        unsigned long long issueNs=0,checkNs=0;
    };
    struct Pass {
        std::array<Slot,Capacity> slots{};
        Counts stats;
        unsigned source=0;
    } individual,packed;
    unsigned source=0,ordinal=0,epoch=0;
    bool enabled=std::getenv("NORTHLIGHT_CROWD_VISIBILITY")!=nullptr;
    NorthlightReplayBounds::EnvelopeCache envelopes;
    NorthlightReplayMetadata::Cache<NorthlightReplayBounds::Prepared,IDirect3DVertexShader9,IDirect3DVertexDeclaration9> metadata;
    NorthlightReplayBounds::Budget budget;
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
        if(!vertices&&FAILED(d->CreateVertexBuffer(sizeof(Vertex)*6*(Batch/Stride),
            D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&vertices,nullptr)))return false;
        return true;
    }
    bool issue(IDirect3DDevice9* d,unsigned first,Pass& pass){
        auto& slots=pass.slots;auto& stats=pass.stats;
        Timer timer{stats.issueNs};
        const unsigned end=std::min(Capacity,first+Batch/Stride);
        while(first<end&&!slots[first].proposal.valid())++first;
        if(first>=end)return true;
        D3DVIEWPORT9 viewport;
        UINT offset=0,stride=0,freq=0;
        using NorthlightDrawSnapshot::Ref;
        Ref<IDirect3DVertexBuffer9> stream;
        Ref<IDirect3DVertexShader9> oldVS;
        Ref<IDirect3DPixelShader9> oldPS;
        Ref<IDirect3DVertexDeclaration9> decl;
        if(!geometry(d)||FAILED(d->GetViewport(&viewport))||!viewport.Width||!viewport.Height||
           !(viewport.MaxZ>viewport.MinZ)||FAILED(d->GetStreamSourceFreq(0,&freq))||freq!=1||
           FAILED(d->GetStreamSource(0,stream.out(),&offset,&stride))||!stream.p||
           FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p||FAILED(d->GetVertexShader(oldVS.out()))||
           !oldVS.p||FAILED(d->GetPixelShader(oldPS.out())))return true;
        unsigned indices[Batch/Stride],used=0;
        for(unsigned i=first;i<end;++i){
            const auto& b=slots[i].proposal;
            if(b.valid()&&b.z>viewport.MinZ&&b.z<viewport.MaxZ&&b.left>=viewport.X&&b.top>=viewport.Y&&
               b.right<=viewport.X+viewport.Width&&b.bottom<=viewport.Y+viewport.Height)indices[used++]=i;
        }
        if(!used)return true;
        void* data=nullptr;
        if(FAILED(vertices->Lock(0,used*6*sizeof(Vertex),&data,D3DLOCK_DISCARD))){++stats.errors;return true;}
        for(unsigned i=0;i<used;++i){
            const auto b=slots[indices[i]].proposal;
            const auto point=[&](float x,float y){return Vertex{2*(x-viewport.X)/viewport.Width-1,
                1-2*(y-viewport.Y)/viewport.Height,(b.z-viewport.MinZ)/(viewport.MaxZ-viewport.MinZ),1};};
            const Vertex a=point(b.left,b.top),r=point(b.right,b.top);
            const Vertex l=point(b.left,b.bottom),c=point(b.right,b.bottom);
            const Vertex quad[]={a,r,l,l,r,c};
            std::memcpy(static_cast<Vertex*>(data)+6*i,quad,sizeof quad);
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
        const auto step=&pass==&packed?Group:1u;
        if(prepare())for(unsigned i=0;i<used;i+=step){
            const auto n=std::min(step,used-i);
            auto* &q=slots[indices[i]].query;
            if(!start(d,q)){++stats.errors;continue;}
            const auto result=d->DrawPrimitive(D3DPT_TRIANGLELIST,6*i,2*n);
            const auto finish=q->Issue(D3DISSUE_END);
            if(FAILED(result)||FAILED(finish)){++stats.errors;continue;}
            ++stats.queries;stats.issued+=n;
            // Each rectangle in this group is covered by the same zero proof.
            for(unsigned j=i;j<i+n;++j){
                auto& slot=slots[indices[j]];
                slot.leader=indices[i];slot.epoch=epoch;
            }
        }else ++stats.errors;
        bool ok=SUCCEEDED(d->SetStreamSource(0,stream.p,offset,stride));
        ok&=SUCCEEDED(d->SetVertexDeclaration(decl.p));
        ok&=SUCCEEDED(d->SetPixelShader(oldPS.p));
        ok&=SUCCEEDED(d->SetVertexShader(oldVS.p));
        for(auto& s:states)if(s.before!=s.value)ok&=SUCCEEDED(d->SetRenderState(s.key,s.before));
        return ok;
    }
    Pass& active(){return source%Period==Packed?packed:individual;}
    static bool raster(IDirect3DDevice9* d){
        DWORD bias=0,slope=0,func=0;
        return SUCCEEDED(d->GetRenderState(D3DRS_ZFUNC,&func))&&
               (func==D3DCMP_LESS||func==D3DCMP_LESSEQUAL||func==D3DCMP_EQUAL)&&
               SUCCEEDED(d->GetRenderState(D3DRS_DEPTHBIAS,&bias))&&!(bias&0x7fffffffu)&&
               SUCCEEDED(d->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS,&slope))&&!(slope&0x7fffffffu);
    }
public:
    bool dense()const{return individual.stats.eligible>=3000;}
    bool take(unsigned frame)const{return enabled&&frame%Period>=Plan&&frame%Period<=Packed;}
    void invalidate(){++epoch;}
    void reset(){
        const auto drop=[](auto*& ptr){if(ptr)ptr->Release();ptr=nullptr;};
        drop(vsBox);drop(psBox);drop(declBox);drop(vertices);
        for(auto* pass:{&individual,&packed}){
            for(auto& slot:pass->slots)slot.clear();
            pass->stats={};pass->source=0;
        }
        metadata.clear();envelopes.clear();ordinal=source=epoch=0;
    }
    struct Sample {
        unsigned index=Capacity;
        bool active()const{return index<Capacity;}
        bool beforeCapture=false;
    };
    bool begin(IDirect3DDevice9* d,unsigned frame,Sample& sample){
        const unsigned phase=frame%Period;
        if(source!=frame){
            if(phase==Plan||source+1!=frame){
                for(auto* pass:{&individual,&packed}){
                    for(auto& slot:pass->slots)slot.reuse();
                    pass->stats={};pass->source=0;
                }
            }
            source=frame;ordinal=0;
            auto& pass=active();pass.stats={};
            if(phase!=Plan)pass.source=frame;
            metadata.beginFrame();envelopes.beginFrame(false,4096,true,true,true);
            budget={0,0,65536,4194304};
        }
        auto& pass=active();
        const unsigned n=ordinal++;
        ++pass.stats.eligible;
        if(n>=Capacity*Stride)return true;
        if(phase!=Plan&&n%Batch==0&&!issue(d,(n+Lead)/Stride,pass))return false;
        if(n%Stride==(frame/Period)%Stride){
            ++pass.stats.sampled;
            if(phase!=Packed||pass.slots[n/Stride].leader<Capacity){
                sample.index=n/Stride;
                sample.beforeCapture=phase==Packed;
            }
        }
        return true;
    }
    template<class World> void observe(IDirect3DDevice9* d,World& world,const Sample& sample,size_t before,IDirect3DVertexShader9* vs,
                                       NorthlightDrawSnapshot::Frame& resident,const NorthlightDrawSnapshot::Draw& draw){
        auto& pass=active();auto& stats=pass.stats;
        Timer timer{stats.checkNs};
        auto& slot=pass.slots[sample.index];
        bool hidden=false;
        if(slot.leader<Capacity&&slot.epoch==epoch){
            auto& leader=pass.slots[slot.leader];
            if(!leader.answered){
                DWORD pixels=0;
                leader.answered=leader.query->GetData(&pixels,sizeof pixels,0)==S_OK;
                leader.occluded=leader.answered&&pixels==0;
            }
            stats.ready+=leader.answered;hidden=leader.occluded;stats.hidden+=hidden;
        }
        if(&pass==&packed&&!hidden)return;
        // The grouped decision must be available before material and normal
        // admission. Do not rely on a mesh or palette published by this draw.
        const bool captured=!sample.beforeCapture&&world.crowdCaptureCount()==before+1;
        stats.captured+=captured;
        NorthlightReplayBounds::Bounds view;
        if(!world.crowdCaptureBounds(vs,envelopes,metadata,budget,view,captured,resident,draw,sample.beforeCapture))return;
        ++stats.bounded;
        float rows[16];D3DVIEWPORT9 vp;
        if(FAILED(d->GetVertexShaderConstantF(2,rows,4))||FAILED(d->GetViewport(&vp)))return;
        const auto box=NorthlightCrowdCamera::project(view,rows,vp);
        if(!box.valid())return;
        ++stats.projected;
        if(source%Period==Plan){slot.proposal=box.predict();return;}
        slot.projected=true;
        if(slot.leader==Capacity||slot.epoch!=epoch||!slot.proposal.contains(box))return;
        ++stats.contained;
        if(!hidden||!raster(d))return;
        slot.candidate=true;++stats.candidates;
        if(&pass==&individual)packed.slots[sample.index].proposal=box.predict();
    }
    template<class Draw> HRESULT verify(IDirect3DDevice9* d,const Sample& sample,bool worldDepth,Draw draw){
        if(source%Period==Plan)return draw();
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
    template<class Log> void poll(unsigned frame,Log log){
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
            log("%s frame=%u eligible=%u sampled=%u captured=%u bounded=%u projected=%u issued=%u queries=%u ready=%u hidden=%u contained=%u candidates=%u verified=%u visible=%u unknown=%u errors=%u original=%u zero=%u projectedZero=%u issueNs=%llu checkNs=%llu repeated=%u",
                pass==&packed?"CROWD_PACKED":"CROWD_EARLY",pass->source,stats.eligible,stats.sampled,stats.captured,stats.bounded,stats.projected,
                stats.issued,stats.queries,stats.ready,stats.hidden,stats.contained,stats.candidates,stats.verified,stats.visible,
                stats.unknown,stats.errors,stats.original,stats.zero,stats.projectedZero,stats.issueNs,stats.checkNs,stats.repeated);
            pass->source=0;
        }
    }
};
