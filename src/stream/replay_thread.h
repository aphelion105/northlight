#pragma once
// 0.3.192 (CS): the replay thread. It owns the Target (the real Device) after the handoff: it executes the queue in
// order (generated dispatch plus the hand-written commands below), runs the game thread's tasks and sync calls,
// polls pending queries, keeps the Present bookkeeping and stops on a Stop command. Every Target call the game made
// happens here, at the stream position the game made it, with every stream proxy translated to its inner object.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <thread>
#include <vector>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif
#include "../proxy/mirror_guard.h"
#include "stream_proxies.h"
#include "worker_description_windows.h"
#include "stream_state.h"
#include "shader_row_copy.h"
#include "snapshot_store.h"
#include "stream_hooks.h"
#include "unlock_source.h"
#include "../core/mrt_run_profile.h"
#include "../proxy/ordered_particle_indices.h"
#ifdef NORTHLIGHT_REPLAY_STAND
#include "stand_inputs.h"
#endif

namespace NorthlightStream {
inline bool traceD3D9Queue(){
    static const bool enabled=[] {
        const char* value=std::getenv("NORTHLIGHT_PROFILE_D3D9_QUEUE");
        return value&&value[0]=='1'&&!value[1];
    }();
    return enabled;
}
// ---- implicit proxies: objects the game never created (back buffers, the default depth buffer, objects the mod bound) ----
template<class T> inline T* StreamCore::toProxy(T* r){
    if(!r)return nullptr;
    return static_cast<T*>(static_cast<IUnknown*>(proxyFor(r,false)->unk));
}
template<class T> inline ProxyBase* StreamCore::proxyFor(T* r,bool bound){
    IUnknown* u=r;
    if(ProxyBase* b=reg.findInner(u)){   // already known: the proxy holds its own reference, drop the one the Target just added
        u->Release();
        if(!bound)b->comAddRef();   // bound: StreamState::bind adds the use itself
        return b;
    }
    ProxyBase* p=makeImplicit(u);
    if(!bound){p->pinDevice();return p;}   // handed to the game with its one public reference
    p->refs.store(0);p->use.store(0);   // no game reference and no use yet: StreamState::bind adds the bind
    return p;
}
inline ProxyBase* StreamCore::makeImplicit(IUnknown* u){
    ProxyBase* p=nullptr;
    // The kind comes from the object itself: QueryInterface on the Target-level pointer (no reference kept).
    auto has=[&](auto* tag)->bool{using I=std::remove_pointer_t<decltype(tag)>;void* out=nullptr;if(u->QueryInterface(__uuidof(I),&out)==S_OK&&out){static_cast<IUnknown*>(out)->Release();return true;}return false;};
    if(has(static_cast<IDirect3DSurface9*>(nullptr))){
        auto* s=static_cast<IDirect3DSurface9*>(u);D3DSURFACE_DESC d{};s->GetDesc(&d);
        Info i;i.w=d.Width;i.h=d.Height;i.fmt=unsigned(d.Format);i.usage=d.Usage;i.pool=unsigned(d.Pool);i.ms=unsigned(d.MultiSampleType);i.msq=d.MultiSampleQuality;
        p=new StreamSurface(this,i);static_cast<StreamSurface*>(p)->own.written=true;
    }else if(has(static_cast<IDirect3DVertexBuffer9*>(nullptr))){
        D3DVERTEXBUFFER_DESC d{};static_cast<IDirect3DVertexBuffer9*>(u)->GetDesc(&d);
        auto* v=new StreamVertexBuffer(this,d.Size,d.Usage,d.FVF,unsigned(d.Pool),false);v->buf.written=true;p=v;
    }else if(has(static_cast<IDirect3DIndexBuffer9*>(nullptr))){
        D3DINDEXBUFFER_DESC d{};static_cast<IDirect3DIndexBuffer9*>(u)->GetDesc(&d);
        auto* v=new StreamIndexBuffer(this,d.Size,d.Usage,unsigned(d.Format),unsigned(d.Pool),false);v->buf.written=true;p=v;
    }else if(has(static_cast<IDirect3DTexture9*>(nullptr))){
        auto* t=static_cast<IDirect3DTexture9*>(u);D3DSURFACE_DESC d{};t->GetLevelDesc(0,&d);
        auto* v=new StreamTexture(this,d.Width,d.Height,t->GetLevelCount(),d.Usage,unsigned(d.Format),unsigned(d.Pool));for(auto& s:v->subs)s.written=true;p=v;
    }else if(has(static_cast<IDirect3DCubeTexture9*>(nullptr))){
        auto* t=static_cast<IDirect3DCubeTexture9*>(u);D3DSURFACE_DESC d{};t->GetLevelDesc(0,&d);
        auto* v=new StreamCubeTexture(this,d.Width,t->GetLevelCount(),d.Usage,unsigned(d.Format),unsigned(d.Pool));for(auto& s:v->subs)s.written=true;p=v;
    }else if(has(static_cast<IDirect3DVolumeTexture9*>(nullptr))){
        auto* t=static_cast<IDirect3DVolumeTexture9*>(u);D3DVOLUME_DESC d{};t->GetLevelDesc(0,&d);
        auto* v=new StreamVolumeTexture(this,d.Width,d.Height,d.Depth,t->GetLevelCount(),d.Usage,unsigned(d.Format),unsigned(d.Pool));for(auto& s:v->subs)s.written=true;p=v;
    }else if(has(static_cast<IDirect3DVertexShader9*>(nullptr))){
        auto* v=new StreamVertexShader(this);UINT n=0;auto* s=static_cast<IDirect3DVertexShader9*>(u);
        if(SUCCEEDED(s->GetFunction(nullptr,&n))&&n){v->code.resize((n+3)/4);s->GetFunction(v->code.data(),&n);}p=v;
    }else if(has(static_cast<IDirect3DPixelShader9*>(nullptr))){
        auto* v=new StreamPixelShader(this);UINT n=0;auto* s=static_cast<IDirect3DPixelShader9*>(u);
        if(SUCCEEDED(s->GetFunction(nullptr,&n))&&n){v->code.resize((n+3)/4);s->GetFunction(v->code.data(),&n);}p=v;
    }else if(has(static_cast<IDirect3DVertexDeclaration9*>(nullptr))){
        auto* v=new StreamVertexDeclaration(this);UINT n=0;auto* s=static_cast<IDirect3DVertexDeclaration9*>(u);
        if(SUCCEEDED(s->GetDeclaration(nullptr,&n))&&n){v->elements.resize(n);s->GetDeclaration(v->elements.data(),&n);}p=v;
    }else{   // a swap chain (the only other object a Get returns)
        auto* v=new StreamSwapChain(this);static_cast<IDirect3DSwapChain9*>(u)->GetPresentParameters(&v->pp);p=v;
    }
    reg.bindInner(p,u);
    return p;
}

struct Translator {
    StreamCore& c;
    bool succeeded=false;
    HRESULT queryIssue=D3DERR_INVALIDCALL;
    IDirect3DDevice9* device(){return c.target;}
    template<class T> T* inner(T* p){return c.inner(p);}
    template<class T> T* toProxy(T* p){return c.toProxy(p);}
    void result(Cmd id,HRESULT hr){
        succeeded=SUCCEEDED(hr);
        if(id==Cmd::Query_Issue)queryIssue=hr;
        if(!succeeded&&cmdSetsState(id))c.replayFailureOnFail(hr);
    }
    void skipped(Cmd){add(c.q.stats.deadCreates);}
    IDirect3DDevice9* ext(){return c.ext;}
    template<class T> T* raw(T* proxy,bool& ok){
        if(!proxy)return nullptr;
        ProxyBase* b=ProxyBase::of(static_cast<IUnknown*>(proxy));
        if(!b||b->dead.load(std::memory_order_relaxed)||!b->raw){ok=false;return nullptr;}
        return static_cast<T*>(b->raw);
    }
    void direct(){own(c.q.stats.directCalls);}
};

inline void StreamState::loadDefaults(IDirect3DDevice9* dev){
    StreamCore& c=*core;
    for(unsigned s=1;s<kRS;++s){DWORD v=0;if(SUCCEEDED(dev->GetRenderState((D3DRENDERSTATETYPE)s,&v)))rs[s].learn(v);}
    for(unsigned idx=0;idx<kSamplers;++idx){
        const DWORD number=idx<16?idx:DWORD(256+(idx-16));
        for(unsigned t=1;t<14;++t){DWORD v=0;if(SUCCEEDED(dev->GetSamplerState(number,(D3DSAMPLERSTATETYPE)t,&v)))samp[idx][t].learn(v);}
        bind(tex[idx],nullptr);texKnown[idx]=true;texSet[idx]=false;   // a fresh or reset device has nothing bound
    }
    for(unsigned st=0;st<kTSStages;++st)for(unsigned t=1;t<kTSTypes;++t){DWORD v=0;if(SUCCEEDED(dev->GetTextureStageState(st,(D3DTEXTURESTAGESTATETYPE)t,&v)))tss[st][t].learn(v);}
    D3DVIEWPORT9 vp{};if(SUCCEEDED(dev->GetViewport(&vp)))viewport.learn(vp);
    RECT sc{};if(SUCCEEDED(dev->GetScissorRect(&sc)))scissor.learn(sc);
    DWORD f=0;if(SUCCEEDED(dev->GetFVF(&f)))fvf.learn(f);
    swvp.learn(dev->GetSoftwareVertexProcessing());npatch.learn(dev->GetNPatchMode());
    for(unsigned t:{2u,3u,256u}){D3DMATRIX m{};if(SUCCEEDED(dev->GetTransform((D3DTRANSFORMSTATETYPE)t,&m)))xf[t].learn(m);}
    for(auto& st:streams){bind(st.vb,nullptr);st.known=true;st.fromSet=false;}
    bind(indices,nullptr);indicesKnown=true;indicesSet=false;bind(vs,nullptr);vsKnown=true;vsSet=false;bind(ps,nullptr);psKnown=true;psSet=false;bind(decl,nullptr);declKnown=true;declSet=false;
    for(unsigned i=0;i<kRTs;++i){
        IDirect3DSurface9* s=nullptr;
        const HRESULT hr=dev->GetRenderTarget(i,&s);
        rtNotFound[i]=hr==D3DERR_NOTFOUND&&!s;
        if(SUCCEEDED(hr)&&s){bind(rt[i],c.toProxyBound(s));}
        else bind(rt[i],nullptr);
        rtKnown[i]=true;
    }
    IDirect3DSurface9* z=nullptr;
    if(SUCCEEDED(dev->GetDepthStencilSurface(&z))&&z)bind(ds,c.toProxyBound(z));else bind(ds,nullptr);
    dsKnown=true;
}

// ---- hand-written commands ----
struct CreateArgs {ProxyBase* p;UINT v[8];UINT extraBytes;};   // v: the create call's scalar arguments in order; extra follows (bytecode, elements)
struct PresentArgs {ProxyBase* swapChain;HWND window;DWORD flags;UINT hasSrc,hasDst,dirtyBytes;RECT src,dst;};   // dirty region bytes follow
struct DrawUPArgs {UINT type,primCount,stride,vertexBytes,flat;const void* gameVertices;};                   // vertices follow (flat) or in the Block
struct DrawIUPArgs {UINT type,minIndex,numVertices,primCount,indexFormat,stride,indexBytes,vertexBytes;const void* gameVertices;};   // indices then vertices
struct StateBlockArgs {ProxyBase* p;UINT type;};

// A packet starts with an ordinary triangle-list draw. The rest is an
// ordered sequence of identical-size draw records or inline float uploads.
// Upload tags lie above all D3DPRIMITIVETYPE values used here. No references
// to the game, its bone bank or another queue entry survive publication.
struct M2Batch {
    using Draw=Args_Device_DrawIndexedPrimitive;
    struct Upload {std::uint32_t tag,count;};
    static constexpr std::uint32_t Vs=256,Limit=16384;
    static constexpr std::uint16_t Id=std::uint16_t(Cmd::Device_DrawIndexedPrimitive);
    static_assert(sizeof(Draw)==24&&sizeof(Upload)==8&&offsetof(Draw,arg0)==0);
    static bool record(Queue& q,const Draw& a,std::uint16_t flags){
        assert(a.arg0==D3DPT_TRIANGLELIST&&(flags&kFlagM2Run)&&!(flags&(kFlagBlock|kFlagWaitTarget)));
        if(q.extendInline(Id,flags,Limit,sizeof(a),[&](void* p){std::memcpy(p,&a,sizeof a);}))return true;
        std::memcpy(q.reserve(Id,sizeof a,flags),&a,sizeof a);
        q.commit();
        return false;
    }
    static bool upload(Queue& q,std::uint16_t flags,UINT first,const float* data,UINT count,float* mirror=nullptr){
        if(!(flags&kFlagM2Run)||!data||first>=Vs||!count||count>Vs-first)return false;
        return q.extendInline(Id,flags,Limit,sizeof(Upload)+16*count,[&](void* p){
            auto* values=static_cast<Upload*>(p);
            *values={Vs+first,count};
            // Fill the unpublished packet and its CPU mirror from a single read.
            NorthlightShaderRows::copy(values+1,data,count,mirror);
        });
    }
    template<class Submit,class Write>
    static void visit(const CommandHeader* h,Submit submit,Write write){
        auto* p=reinterpret_cast<const unsigned char*>(h+1);
        const auto* end=reinterpret_cast<const unsigned char*>(h)+h->size;
        while(p<end){
            std::uint32_t tag;
            std::memcpy(&tag,p,sizeof tag);
            if(tag==D3DPT_TRIANGLELIST){
                assert(end-p>=int(sizeof(Draw)));
                submit(*reinterpret_cast<const Draw*>(p));
                p+=sizeof(Draw);
            }else{
                const auto& u=*reinterpret_cast<const Upload*>(p);
                assert(tag>=Vs&&tag<2*Vs&&u.count&&u.count<=2*Vs-tag&&end-p>=int(sizeof(u)+16*u.count));
                write(tag-Vs,reinterpret_cast<const float*>(p+sizeof(u)),u.count);
                p+=sizeof(u)+16*u.count;
            }
        }
    }
};

class Replayer {
    friend struct ReplayUploadTestAccess;
public:
    StreamCore& core;
    SnapshotPool snapshots;
    std::function<void()> threadStart;                  // runs on the replay thread before the first command (owner handoff)
    std::function<void(const char*)> log;               // diagnostics line sink; may be empty
    std::function<bool(bool,bool,bool)> indexedPair;     // false leaves the lookahead window on the ordinary path
    const bool* indexedPairAllowed=nullptr;              // latched by the device on this replay thread
    std::function<bool(const NorthlightOrderedParticles::Window*)> particlePair;
    bool indexedRanges=false;
    bool quadUploads=false;
    bool packetInstances=false;
    bool measurePackets=false; // fixed before thread start
#if defined(_WIN32) && defined(__i386__)
    template<class Sink> static void packetCpu(const Sink& sink,const char* owner,std::uint64_t frame){
        FILETIME c,e,k,u;
        ULONG64 cycles=0;
        if(!sink||!GetThreadTimes(GetCurrentThread(),&c,&e,&k,&u)||!QueryThreadCycleTime(GetCurrentThread(),&cycles))return;
        auto ticks=[](FILETIME t){return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
        char s[160];
        std::snprintf(s,sizeof s,"PACKET_CPU frame=%llu thread=%s ticks=%llu cycles=%llu",
            (unsigned long long)frame,owner,(unsigned long long)(ticks(k)+ticks(u)),(unsigned long long)cycles);
        sink(s);
    }
#endif
    MirrorGate* packetGate=nullptr;
    const bool* groupModels=nullptr;
    bool (*canReserveVertex)(UINT)=nullptr;
    bool (*prepareVertexReuse)(IDirect3DVertexBuffer9*,UINT,UINT,DWORD)=nullptr;
    bool (*diagnostics)()=nullptr;                      // Diagnostics on: per-call timers and the sync-only audit (asked per frame)
    bool (*idleProfiling)()=nullptr;                    // RenderProfile: latched before the replay thread starts
    unsigned sampleEvery=600;
    // 0.3.200 (frame skip): StreamFrameSkip (set before start()). A frame is replayed in SKIP MODE when, at its first command, it and at least one later frame are
    // completely recorded (presentsRecorded >= ordinal+2: the replay is two frames behind and the game would soon wait for it), the game marked it hazard-free
    // (StreamCore::FrameHazard) and fewer than kMaxSkipRun frames before it were skipped in a row. Skip mode drops only the frame's draws (indexed, UP, patches)
    // and Clears, which land in the back buffer and a standalone depth surface (the hazard rule), and its real Present: Northlight's draw hooks, capture,
    // effects and frame finish (renderer.cpp finishFrame) never see the frame, as if the game had made one longer frame. Everything else runs as recorded:
    // creates and Destroys, Lock/Unlock data, Update*/StretchRect/ColorFill/ProcessVertices, every Set (the device mirror and StreamState stay exact), state
    // blocks, Begin/EndScene, query Issues (event queries only, polled as usual), snapshots (activated and released in order). The Present retires with D3D_OK
    // in presentRing and counts as a replayed frame (endFrame), so the game's Present wait is released. A frame with a sync call cannot be complete at its first
    // command (the game waited inside it), so it is never skipped. Temporal history stays valid: it is tagged with the view it was drawn with.
    static constexpr unsigned kMaxSkipRun=2;   // at least every third frame is drawn
    bool frameSkip=false;
    std::uint64_t skippedFrames()const{return get(core.q.stats.skippedFrames);}
    // 0.3.192 (CS): replay time is accounted by what it is NOT doing: idleNs is the time spent waiting for commands (written by the replay
    // thread around its blocking wait only, no clock read per command). Busy = wall - idle; the CSTREAM line's replayBusyMs/frame is that
    // difference per window, so it now excludes the per-command timer overhead it used to include.
    Counter& idleNs;
    std::uint64_t wallNs()const{const auto s=startNs_.load(std::memory_order_relaxed);return s?nowNs()-s:0;}
    std::uint64_t busyNsTotal()const{const auto w=wallNs(),i=idleNs.load(std::memory_order_relaxed);return w>i?w-i:0;}
    // Diagnostics bookkeeping (the audit's value mirror and touched list) runs only while diagnostics were on at the last frame boundary.
    std::uint64_t auditSets()const{return get(auditSets_);}   // audited Sets recorded by the replay thread (0 while diagnostics are off)
    explicit Replayer(StreamCore& c,std::size_t snapshotCap=SnapshotPool::DefaultCap):core(c),snapshots(snapshotCap),idleNs(c.q.stats.replayIdleNs){}   // 0.3.200 (pipeline): SnapshotPool::capFor(StreamFramesAhead)
    ~Replayer(){join();}
    Replayer(const Replayer&)=delete;Replayer& operator=(const Replayer&)=delete;

    // Starts the thread; false (and no thread) when it cannot be created. The creating thread's x87/MXCSR control
    // state is copied: DXVK sets single precision on the CreateDevice thread, and hook float math must match.
    bool start(){
        try{
#ifdef NORTHLIGHT_REPLAY_STAND
            const auto imported=StandInputs::shareForPlayback();if(!imported)return false;
#endif
            idleTracking_=idleProfiling&&idleProfiling();core.q.trackIdlePublications(idleTracking_);core.idleImages.enable(idleTracking_);producerCpu_.start(idleTracking_);core.idleLog=idleTracking_?&log:nullptr;
            core.q.syncLog=core.idleLog;core.q.syncFrame=&core.frameNo;
            unsigned short cw=0;unsigned csr=0;captureFpu(cw,csr);
            std::atomic<int> ready{0};
            startNs_.store(nowNs(),std::memory_order_relaxed);lastWall_=startNs_.load(std::memory_order_relaxed);
            th_=std::thread([this,cw,csr,&ready
#ifdef NORTHLIGHT_REPLAY_STAND
                ,imported
#endif
            ]{
#ifdef NORTHLIGHT_REPLAY_STAND
                StandInputs::PlaybackScope context(imported);
                if(!context.entered()){imported->reject();ready.store(-1);return;}
                try{
#endif
                NorthlightWorker::describe(L"Northlight replay");
                applyFpu(cw,csr);if(threadStart)threadStart();replayTid.store(currentTid());
                raisePriority();diag_=diagnostics&&diagnostics();idleProfile_.enable(idleTracking_&&diag_);
#ifdef NORTHLIGHT_REPLAY_STAND
                }catch(...){imported->reject();ready.store(-1);return;}
#endif
                ready.store(1);loop();
                clearVertexBacking();
                // 0.3.192 (CS): the playback scope writes this thread's thread_local activeSnapshot and reads current_'s counters: it ends here, on the thread that began it,
                // before stop() releases current_ to the pool (the destructor, on the game thread, must find nothing to run)
                playback_.reset();});
            while(!ready.load())std::this_thread::yield();   // the handoff is complete before CreateDevice returns to the game
#ifdef NORTHLIGHT_REPLAY_STAND
            if(ready.load()<0){th_.join();core.q.syncLog=nullptr;core.q.syncFrame=nullptr;core.idleLog=nullptr;producerCpu_.reset();return false;}
#endif
            return true;
        }catch(...){
#ifdef NORTHLIGHT_REPLAY_STAND
            if(auto* context=StandInputs::currentContext())context->reject();
#endif
            core.q.syncLog=nullptr;core.q.syncFrame=nullptr;core.idleLog=nullptr;producerCpu_.reset();return false;}
    }
    // Stops after everything recorded so far has run. Game thread; call once.
    void stop(){
        if(!th_.joinable())return;
        core.q.reserve((std::uint16_t)Cmd::Stop,0);core.q.commit();core.q.publish();
        th_.join();
        producerCpu_.reset();
        core.q.syncLog=nullptr;core.q.syncFrame=nullptr;core.idleLog=nullptr;
        if(current_){snapshots.release(current_);current_=nullptr;}
    }
    void join(){if(th_.joinable()){core.q.interrupt();stopNow_.store(true);th_.join();}producerCpu_.reset();core.q.syncLog=nullptr;core.q.syncFrame=nullptr;core.idleLog=nullptr;}
    bool running()const{return th_.joinable();}
    // Everything the stream holds from the process, for the CSTREAM line and the memory-guard transitions: queue chunks and Blocks (in use and
    // pooled), buffer shadows, texture shadows, snapshots.
    struct Memory {std::size_t queue,bufferShadows,textureShadows,snapshots;std::size_t total()const{return queue+bufferShadows+textureShadows+snapshots;}};
    Memory memory()const{
        const auto& s=core.q.stats;const auto bs=s.shadowBytes.load(std::memory_order_relaxed)+s.largeShadowBytes.load(std::memory_order_relaxed)+s.ringBytes.load(std::memory_order_relaxed)+s.retiredBytes.load(std::memory_order_relaxed)+s.zcPatchBytes.load(std::memory_order_relaxed)+s.rangeShadowBytes.load(std::memory_order_relaxed),ts=s.texShadowBytes.load(std::memory_order_relaxed);
        return {core.q.reservedBytes(),bs>0?std::size_t(bs):0,ts>0?std::size_t(ts):0,snapshots.reservedBytes()};
    }
    // The background workers (GI, geometry builder, static shadow streamer) run BELOW_NORMAL; the replay thread is the critical path and
    // must not be preempted by them. Win32 only; one log line if it fails.
    void raisePriority(){
#ifdef _WIN32
        if(!SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL)&&log){char b[96];std::snprintf(b,sizeof b,"CSTREAM SetThreadPriority(ABOVE_NORMAL) failed error=%lu",(unsigned long)GetLastError());log(b);}
#endif
    }
    // No AttachThreadInput: it was only ever for the cursor, and it merges the two threads' input state. The cursor is Win32 state of the GAME
    // thread's input queue, so StreamDevice does ShowCursor / SetCursorPosition / the hardware cursor itself, immediately, and records none of them.
    static unsigned long currentTid(){
#ifdef _WIN32
        return GetCurrentThreadId();
#else
        return (unsigned long)std::hash<std::thread::id>()(std::this_thread::get_id());
#endif
    }

private:
    std::thread th_;std::atomic<bool> stopNow_{false};
    std::vector<StreamQuery*> pending_;
    GameSnapshot* current_=nullptr;std::optional<ScopedPlayback> playback_;
    std::uint64_t draws_=0;
    std::atomic<std::uint64_t> startNs_{0};
    bool frameOpen_=false,skipping_=false;unsigned skipRun_=0;   // 0.3.200 (frame skip): replay thread only, see frameSkip
    bool diag_=false;Counter auditSets_{0};   // diag_: diagnostics() as of the last frame boundary (asked once per frame, not per command)
    ReplayFrameProfile replayProfile_;
    std::uint64_t lastWaterSnapNs_=0;
#ifdef NORTHLIGHT_PROFILE_BUILD
    NorthlightMrtRuns::Census mrtRuns_;
    void recordMrtCommand(const CommandHeader* h){
        using namespace NorthlightMrtRuns;
        switch(Cmd(h->id)){
        case Cmd::Device_DrawIndexedPrimitive:{
            Draw draw;
            active=&draw;
            const auto start=nowNs();
            execute(h);
            const auto elapsed=nowNs()-start;
            active=nullptr;
            mrtRuns_.finishDraw(*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(h+1),draw,elapsed);
            return;
        }
        case Cmd::Device_SetVertexShaderConstantF:
            mrtRuns_.gap|=reinterpret_cast<const Args_Device_SetVertexShaderConstantF*>(h+1)->reg_idx<31?Fixed:Pose;break;
        case Cmd::Device_SetTexture:mrtRuns_.gap|=Texture;break;
        case Cmd::Device_SetVertexShader:case Cmd::Device_SetPixelShader:mrtRuns_.gap|=Shader;break;
        case Cmd::Device_SetStreamSource:case Cmd::Device_SetIndices:case Cmd::Device_SetVertexDeclaration:
        case Cmd::Device_SetFVF:case Cmd::Device_SetStreamSourceFreq:mrtRuns_.gap|=Geometry;break;
        case Cmd::Device_SetPixelShaderConstantF:mrtRuns_.gap|=PixelConstants;break;
        case Cmd::Device_SetRenderState:case Cmd::Device_SetTextureStageState:case Cmd::Device_SetSamplerState:mrtRuns_.gap|=Raster;break;
        case Cmd::Device_SetRenderTarget:case Cmd::Device_SetDepthStencilSurface:mrtRuns_.gap|=Target;break;
        case Cmd::Present:case Cmd::SwapPresent:mrtRuns_.present();break;
        default:mrtRuns_.gap|=Other;break;
        }
        execute(h);
    }
#endif
    bool idleTracking_=false;IdleGapProfile idleProfile_;IdleProducerCpu producerCpu_;
    // audit: the values the game last set this frame, replay side
    DWORD auditRS_[StreamState::kRS]={},auditSamp_[StreamState::kSamplers][StreamState::kSampTypes]={},auditTss_[StreamState::kTSStages][StreamState::kTSTypes]={};
    std::vector<unsigned> touched_;std::vector<bool> touchedFlag_=std::vector<bool>(StreamState::kBits,false);
    struct Avg {double depth=0,bytes=0;unsigned n=0;std::uint64_t maxDepth=0,maxBytes=0;} avg_;
    std::uint64_t lastIdle_=0,lastPubs_=0,lastSleeps_=0,lastWall_=0,lastPass_=0,lastGameNs_=0,lastGameWait_=0,lastGameFrames_=0,lastPresentNs_=0,lastSyncNs_=0,lastBpNs_=0,lastCmds_=0,lastAnswered_=0,lastCoop_=0,lastSyncCalls_=0,lastFiltered_=0,lastDirect_=0,lastBufRbD_=0,lastBufRbS_=0,lastBufEv_=0,lastBufHot_=0,lastBufRef_=0,lastTexSkip_=0,lastRbFresh_=0,lastRbRelocked_=0,lastRbNever_=0,lastRbSkip_=0,lastExpress_=0,lastExpressNs_=0,lastLockNs_=0,lastRecordNs_=0,lastSnapNs_=0,lastPresentBookNs_=0,lastLockBytes_=0;unsigned deadLogged_=0;

    static void captureFpu(unsigned short& cw,unsigned& csr){
        cw=0;csr=0;
#if defined(__i386__)||defined(__x86_64__)
        asm volatile("fnstcw %0":"=m"(cw));
#endif
#if defined(__SSE__)
        csr=_mm_getcsr();
#endif
    }
    static void applyFpu(unsigned short cw,unsigned csr){
#if defined(__i386__)||defined(__x86_64__)
        asm volatile("fldcw %0"::"m"(cw));
#endif
#if defined(__SSE__)
        _mm_setcsr(csr);
#endif
        (void)cw;(void)csr;
    }

    void note(unsigned bit){own(auditSets_);if(!touchedFlag_[bit]){touchedFlag_[bit]=true;touched_.push_back(bit);}}
    // Sets recorded in a state block leave the live state alone.
    bool recordingBlock_=false;
    void clearTouched(){
        for(unsigned bit:touched_)touchedFlag_[bit]=false;
        touched_.clear();
    }
    void issueQuery(StreamQuery* q,DWORD flags,HRESULT status){
        if(q->dead.load())return;
        const auto epoch=core.queryEpoch.load(std::memory_order_relaxed);
        if(!(flags&D3::kIssueEnd)){
            if(flags&D3::kIssueBegin){
                q->beginSeen=true;q->issueStatus=status;q->issueSeenEpoch=epoch;
            }
            return;
        }
        // A successful END cannot recover a missing BEGIN for a paired query.
        const bool paired=q->type==D3::kQOcclusion||q->type==D3::kQDisjoint||
                          (q->type>=D3::kQPipelineTimings&&q->type<=D3::kQCacheUtilization);
        if(paired&&q->beginSeen&&q->issueSeenEpoch==epoch&&FAILED(q->issueStatus)&&!FAILED(status))
            status=q->issueStatus;
        q->beginSeen=false;q->issueStatus=status;
        q->eventSpinHistory.next(q->issueSeenEpoch==epoch,q->eventWaitExpired);
        // The producer counted this END even on failure. Native GetData may
        // still describe the preceding issue, so never poll this generation.
        ++q->issueSeen;q->issueSeenEpoch=epoch;q->eventWaitExpired=false;
        if(FAILED(status)){
            if(q->type==D3::kQEvent)q->completeEvent(status,nullptr);
            else q->failedGen.store(q->issueSeen,std::memory_order_release);
        }else if(!q->inPending){q->inPending=true;pending_.push_back(q);}
    }
    void pollQueries(){
        for(std::size_t i=0;i<pending_.size();){
            StreamQuery* q=pending_[i];bool done=false;
            if(q->dead.load()||!q->inner||q->dataSize>sizeof q->result)done=true;   // oversized results are never cached: the game reads the real query
            else if(q->beginSeen||FAILED(q->issueStatus))done=true; // Superseded while pending.
            else if(q->type!=8&&q->issueSeen&&q->issueSeenEpoch==core.queryEpoch.load(std::memory_order_relaxed)&&
                    q->readyGen.load(std::memory_order_acquire)==q->issueSeen)done=true;
            else{
                unsigned char buf[sizeof q->result]={};HRESULT hr;
                // A FLUSH batch may already have completed this EVENT generation.
                // Reuse that terminal result; a new END still takes the real poll.
                if(q->type==8&&q->issueSeen&&q->issueSeenEpoch==core.queryEpoch.load(std::memory_order_relaxed)&&
                   q->eventDoneGen.load(std::memory_order_acquire)==q->issueSeen){
                    hr=q->eventStatus.load(std::memory_order_relaxed);
                    if(hr==S_OK){const BOOL value=q->eventValue.load(std::memory_order_relaxed);std::memcpy(buf,&value,sizeof value);}
                }else{
                    add(core.q.stats.queryPolls);
                    hr=static_cast<IDirect3DQuery9*>(q->inner)->GetData(buf,q->dataSize,0);
                }
                if(q->type==8)q->completeEvent(hr,buf);
                if(hr==S_OK){q->writeResult(buf,q->dataSize);q->readyGen.store(q->issueSeen,std::memory_order_release);done=true;}
                else if(FAILED(hr)){   // terminal: stop polling; the game reads this generation's error from the real query
                    if(q->type!=8)q->failedGen.store(q->issueSeen,std::memory_order_release);
                    done=true;
                }
            }
            if(done){q->inPending=false;pending_[i]=pending_.back();pending_.pop_back();}else ++i;
        }
    }
    void verify(ProxyBase* p){
        bool bad=false;
        switch(p->kind){
        case Kind::Texture:{auto* t=static_cast<IDirect3DTexture9*>(p->inner);D3DSURFACE_DESC d{};t->GetLevelDesc(0,&d);
            bad=d.Width!=p->info.w||d.Height!=p->info.h||unsigned(d.Format)!=p->info.fmt||(!(p->info.usage&D3::kUsageAutoGen)&&t->GetLevelCount()!=p->info.levels);break;}
        case Kind::Surface:{D3DSURFACE_DESC d{};static_cast<IDirect3DSurface9*>(p->inner)->GetDesc(&d);bad=d.Width!=p->info.w||d.Height!=p->info.h||unsigned(d.Format)!=p->info.fmt;break;}
        case Kind::VertexBuffer:{D3DVERTEXBUFFER_DESC d{};static_cast<IDirect3DVertexBuffer9*>(p->inner)->GetDesc(&d);bad=d.Size!=p->info.length||d.FVF!=p->info.fvf;break;}
        case Kind::IndexBuffer:{D3DINDEXBUFFER_DESC d{};static_cast<IDirect3DIndexBuffer9*>(p->inner)->GetDesc(&d);bad=d.Size!=p->info.length;break;}
        default:break;
        }
        if(bad){add(core.q.stats.proxyMismatch);if(log&&deadLogged_<8){++deadLogged_;log("CSTREAM proxy answer differs from the real object (creation arguments)");}}
    }
    // A single spare bounds the extra backing to 32 MiB per device. The
    // exposed proxy owns the current backing; this slot owns the other one.
    static constexpr UINT kVertexBackingBytes=32u*1024*1024;
    struct VertexBacking {
        ProxyBase* owner=nullptr;
        IDirect3DVertexBuffer9* spare=nullptr;
        IDirect3DVertexBuffer9* raw=nullptr;
        IDirect3DQuery9* retired=nullptr;
        UINT streams=0;
        bool pending=false;
    } vertexBacking_;
    struct VertexBinding {
        UINT stream,offset,stride;
    };
    void traceVertexBacking(const char* action,ProxyBase* owner,double lockMs=0){
        if(!log||!traceD3D9Queue())return;
        char line[256];
        std::snprintf(line,sizeof line,"D3D9 VB POOL action=%s frame=%llu buffer=%p capacity=%u lockMs=%.4f qpcNs=%llu",action,
            (unsigned long long)core.framesReplayed.load(std::memory_order_relaxed),(void*)owner,owner->info.length,lockMs,
            (unsigned long long)nowNs());
        log(line);
    }
    void prepareVertexBacking(ProxyBase* p,bool shared){
        if(shared||vertexBacking_.owner||!core.ext||!p->raw||!prepareVertexReuse||core.q.pressure()||
           p->info.length>kVertexBackingBytes||p->info.length<(sizeof(void*)==4?8u*1024*1024:kVertexBackingBytes)||
           p->info.pool!=D3DPOOL_DEFAULT||
           (p->info.usage&(D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY))!=(D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY))return;
        if(canReserveVertex&&!canReserveVertex(p->info.length))return;
        D3DCAPS9 caps{};
        if(FAILED(core.target->GetDeviceCaps(&caps))||!caps.MaxStreams||caps.MaxStreams>16)return;
        IDirect3DQuery9* query=nullptr;
        if(FAILED(core.target->CreateQuery(D3DQUERYTYPE_EVENT,&query))||!query)return;
        IDirect3DVertexBuffer9* spare=nullptr;
        const HRESULT hr=core.target->CreateVertexBuffer(p->info.length,p->info.usage,p->info.fvf,D3DPOOL_DEFAULT,&spare,nullptr);
        auto* raw=SUCCEEDED(hr)&&spare?static_cast<IDirect3DVertexBuffer9*>(core.reg.rawOf(spare,Kind::VertexBuffer)):nullptr;
        if(!raw){if(spare)spare->Release();query->Release();return;}
        vertexBacking_={p,spare,raw,query,caps.MaxStreams,false};
        traceVertexBacking("reserve",p);
    }
    bool findVertexBindings(VertexBinding* bindings,unsigned& count){
        const auto& pool=vertexBacking_;
        count=0;
        for(UINT stream=0;stream<pool.streams;++stream){
            IDirect3DVertexBuffer9* bound=nullptr;
            UINT offset=0,stride=0;
            const HRESULT hr=core.ext->GetStreamSource(stream,&bound,&offset,&stride);
            const bool match=bound==pool.owner->raw;
            if(bound)bound->Release();
            if(FAILED(hr))return false;
            if(match)bindings[count++]={stream,offset,stride};
        }
        return true;
    }
    void preserveStateBlockVertexBinding(){
        if(!vertexBacking_.owner)return;
        VertexBinding bindings[16];unsigned count=0;
        // A persistent game state block may keep the underlying COM pointer.
        // Leave the current backing in place once such a block can capture it.
        if(!findVertexBindings(bindings,count)||count){
            traceVertexBacking("state-block",vertexBacking_.owner);
            clearVertexBacking();
        }
    }
    bool rotateVertexBacking(ProxyBase* p,UINT off,UINT size,const unsigned char* data){
        auto& pool=vertexBacking_;
        if(pool.owner!=p||recordingBlock_||core.coopState.load(std::memory_order_relaxed)!=D3D_OK)return false;
        if(pool.pending){
            BOOL done=FALSE;
            if(pool.retired->GetData(&done,sizeof done,0)!=S_OK||!done){
                traceVertexBacking("pending",p);
                return false;
            }
            pool.pending=false;
        }
        auto* current=static_cast<IDirect3DVertexBuffer9*>(p->inner);
        if(!prepareVertexReuse(pool.spare,0,0,0)||!prepareVertexReuse(current,off,size,D3DLOCK_DISCARD)){
            traceVertexBacking("guarded",p);
            return false;
        }
        VertexBinding bindings[16];unsigned count=0;
        if(!findVertexBindings(bindings,count))return false;
        const bool trace=log&&traceD3D9Queue();
        const auto start=trace?nowNs():0;
        void* dst=nullptr;
        NorthlightReplayCopies::UnlockSourceScope source(data,off,size,pool.spare,true);
        const HRESULT hr=pool.spare->Lock(off,size,&dst,D3DLOCK_DISCARD);
        const auto lockEnd=trace?nowNs():0;
        if(FAILED(hr))return false;
        if(dst)std::memcpy(dst,data,size);
        if(FAILED(pool.spare->Unlock())||!dst){clearVertexBacking();return false;}
        unsigned rebound=0;
        for(;rebound<count;++rebound){
            const auto& b=bindings[rebound];
            if(FAILED(core.ext->SetStreamSource(b.stream,pool.raw,b.offset,b.stride))){
                // Roll back successful setters before using the original DISCARD path.
                while(rebound){
                    const auto& previous=bindings[--rebound];
                    core.replayFailureOnFail(core.ext->SetStreamSource(previous.stream,
                        static_cast<IDirect3DVertexBuffer9*>(p->raw),previous.offset,previous.stride));
                }
                clearVertexBacking();
                return false;
            }
        }
        auto* previousRaw=static_cast<IDirect3DVertexBuffer9*>(p->raw);
        core.reg.switchVertexBacking(p,pool.spare,pool.raw);
        pool.spare=current;
        pool.raw=previousRaw;
        traceVertexBacking("rotate-nooverwrite",p,double(lockEnd-start)/1e6);
        // All prior draws are in queue order. No later draw can use this
        // unbound slot. Poll its fence only when another DISCARD needs it.
        if(SUCCEEDED(pool.retired->Issue(D3DISSUE_END)))pool.pending=true;
        else clearVertexBacking();
        return true;
    }
    HRESULT create(const CreateArgs& a,Cmd id,const void* extra){
        StreamCore& c=core;IDirect3DDevice9* dev=c.target;ProxyBase* p=a.p;IUnknown* made=nullptr;HRESULT hr=D3DERR_INVALIDCALL;const UINT* v=a.v;
        switch(id){
        case Cmd::CreateTexture:{IDirect3DTexture9* o=nullptr;hr=dev->CreateTexture(v[0],v[1],v[2],v[3],(D3DFORMAT)v[4],(D3DPOOL)v[5],&o,nullptr);made=o;break;}
        case Cmd::CreateVolumeTexture:{IDirect3DVolumeTexture9* o=nullptr;hr=dev->CreateVolumeTexture(v[0],v[1],v[2],v[3],v[4],(D3DFORMAT)v[5],(D3DPOOL)v[6],&o,nullptr);made=o;break;}
        case Cmd::CreateCubeTexture:{IDirect3DCubeTexture9* o=nullptr;hr=dev->CreateCubeTexture(v[0],v[1],v[2],(D3DFORMAT)v[3],(D3DPOOL)v[4],&o,nullptr);made=o;break;}
        case Cmd::CreateVertexBuffer:{IDirect3DVertexBuffer9* o=nullptr;hr=dev->CreateVertexBuffer(v[0],v[1],v[2],(D3DPOOL)v[3],&o,nullptr);made=o;break;}
        case Cmd::CreateIndexBuffer:{IDirect3DIndexBuffer9* o=nullptr;hr=dev->CreateIndexBuffer(v[0],v[1],(D3DFORMAT)v[2],(D3DPOOL)v[3],&o,nullptr);made=o;break;}
        case Cmd::CreateRenderTarget:{IDirect3DSurface9* o=nullptr;hr=dev->CreateRenderTarget(v[0],v[1],(D3DFORMAT)v[2],(D3DMULTISAMPLE_TYPE)v[3],v[4],v[5],&o,nullptr);made=o;break;}
        case Cmd::CreateDepthStencilSurface:{IDirect3DSurface9* o=nullptr;hr=dev->CreateDepthStencilSurface(v[0],v[1],(D3DFORMAT)v[2],(D3DMULTISAMPLE_TYPE)v[3],v[4],v[5],&o,nullptr);made=o;break;}
        case Cmd::CreateOffscreenPlainSurface:{IDirect3DSurface9* o=nullptr;hr=dev->CreateOffscreenPlainSurface(v[0],v[1],(D3DFORMAT)v[2],(D3DPOOL)v[3],&o,nullptr);made=o;break;}
        case Cmd::CreateVertexDeclaration:{IDirect3DVertexDeclaration9* o=nullptr;hr=dev->CreateVertexDeclaration(static_cast<const D3DVERTEXELEMENT9*>(extra),&o);made=o;break;}
        case Cmd::CreateVertexShader:{IDirect3DVertexShader9* o=nullptr;hr=dev->CreateVertexShader(static_cast<const DWORD*>(extra),&o);made=o;break;}
        case Cmd::CreatePixelShader:{IDirect3DPixelShader9* o=nullptr;hr=dev->CreatePixelShader(static_cast<const DWORD*>(extra),&o);made=o;break;}
        case Cmd::CreateQuery:{IDirect3DQuery9* o=nullptr;hr=dev->CreateQuery((D3DQUERYTYPE)v[0],&o);made=o;break;}
        case Cmd::CreateStateBlock:{IDirect3DStateBlock9* o=nullptr;hr=dev->CreateStateBlock((D3DSTATEBLOCKTYPE)v[0],&o);made=o;break;}
        case Cmd::EndStateBlock:{IDirect3DStateBlock9* o=nullptr;hr=dev->EndStateBlock(&o);made=o;if(SUCCEEDED(hr))recordingBlock_=false;break;}
        default:break;
        }
        if(SUCCEEDED(hr)&&made){
            c.reg.bindInner(p,made);verify(p);
            if(id==Cmd::CreateVertexBuffer)prepareVertexBacking(p,v[4]!=0);
            else if(id==Cmd::CreateStateBlock&&v[0]!=D3DSBT_PIXELSTATE)preserveStateBlockVertexBinding();
        }
        else{
            p->dead.store(true);add(c.q.stats.deadCreates);add(c.q.stats.createFailures);
            if(log&&deadLogged_<8){++deadLogged_;char b[128];std::snprintf(b,sizeof b,"CSTREAM dead create %s hr=0x%08lx",cmdName(id),(unsigned long)hr);log(b);}
        }
        return hr;
    }
    void unlockImage(const CommandHeader* h){
        const auto* a=reinterpret_cast<const UnlockImageArgs*>(Queue::payload(h));Block* b=Queue::blockOf(h);
        applyImageUnlock(core,*a,b?b->data():nullptr);
    }
    // The client streams each UI quad through two small, inline NOOVERWRITE
    // locks. Only gather complete, byte-adjacent pairs from this published
    // chunk. The draw ranges end before the next pair and no draw moves.
    struct QuadRun {
        static constexpr unsigned Limit=16;
        const CommandHeader* pending[2*Limit]{};
        unsigned begin=0,end=0;
        static const UnlockBufferArgs* part(const CommandHeader* h,Kind kind){
            if(!h||h->id!=unsigned(Cmd::UnlockBuffer))return nullptr;
            const auto* a=reinterpret_cast<const UnlockBufferArgs*>(Queue::payload(h));
            const auto& info=a->proxy->info;
            constexpr DWORD usage=D3::kUsageDynamic|D3::kUsageWriteOnly;
            if(!a->inlineData||a->proxy->kind!=kind||a->flags!=D3::kLockNoOverwrite||
               info.pool!=D3::kPoolDefault||(info.usage&usage)!=usage||!a->size||
               a->off>info.length||a->size>info.length-a->off)return nullptr;
            return a;
        }
        static bool state(unsigned id){
            switch(Cmd(id)){
            case Cmd::Device_SetTexture:case Cmd::Device_SetSamplerState:
            case Cmd::Device_SetTextureStageState:case Cmd::Device_SetRenderState:
            case Cmd::Device_SetVertexShaderConstantF:case Cmd::Device_SetPixelShaderConstantF:
            case Cmd::Device_SetScissorRect:return true;
            default:return false;
            }
        }
    } quads_;
    bool gatherQuads(const CommandHeader* h){
        if(quads_.begin<quads_.end){
            if(h!=quads_.pending[quads_.begin])return false;
            ++quads_.begin;
            return true;
        }
        const auto* vb=QuadRun::part(h,Kind::VertexBuffer);
        if(!vb||vb->size%96||vb->size>3072||skipping_||recordingBlock_)return false;
        auto& q=core.q;
        const auto* ib=QuadRun::part(q.publishedAfter(h),Kind::IndexBuffer);
        if(!ib||ib->proxy->info.fmt!=D3::kFmtIndex16)return false;
        unsigned count=0,bytes=0;
        const CommandHeader* vertices[QuadRun::Limit];
        const CommandHeader* indices[QuadRun::Limit];
        for(;count<QuadRun::Limit&&h;){
            const auto* v=QuadRun::part(h,Kind::VertexBuffer);
            if(!v||v->proxy!=vb->proxy||v->size%96||v->off!=vb->off+bytes||v->size>3072-bytes)break;
            auto* next=q.publishedAfter(h);
            const auto* i=QuadRun::part(next,Kind::IndexBuffer);
            if(!i||i->proxy!=ib->proxy||i->size!=v->size/8||i->off!=ib->off+bytes/8)break;
            const auto* draw=q.publishedAfter(next);
            for(unsigned s=0;draw&&s<6&&QuadRun::state(draw->id);++s)draw=q.publishedAfter(draw);
            if(!draw||(draw->flags&kFlagM2Run)||draw->id!=unsigned(Cmd::Device_DrawIndexedPrimitive))break;
            const auto& d=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(draw+1);
            if(d.arg0!=D3DPT_TRIANGLELIST||d.NumVertices!=v->size/24||d.primCount!=i->size/6||
               std::uint64_t(d.startIndex)*2!=i->off||(std::int64_t(d.BaseVertexIndex)+d.MinVertexIndex)*24!=v->off)break;
            vertices[count]=h;indices[count]=next;
            ++count;bytes+=v->size;
            h=q.publishedAfter(draw);
        }
        if(count<2)return false;
        unsigned char data[3072+384];
        for(unsigned j=0;j<count;++j){
            const auto* v=QuadRun::part(vertices[j],Kind::VertexBuffer);
            const auto* i=QuadRun::part(indices[j],Kind::IndexBuffer);
            std::memcpy(data+(v->off-vb->off),v+1,v->size);
            std::memcpy(data+bytes+(i->off-ib->off),i+1,i->size);
        }
        if(!writeBuffer(vb->proxy,vb->off,bytes,vb->flags,data,0,true))return false;
        const bool joined=writeBuffer(ib->proxy,ib->off,bytes/8,ib->flags,data+bytes,0,true);
        quads_.begin=quads_.end=0;
        for(unsigned j=0;j<count;++j){
            if(j)quads_.pending[quads_.end++]=vertices[j];
            if(joined)quads_.pending[quads_.end++]=indices[j];
        }
        if(replayProfile_.enabled)replayProfile_.upload.coalesced+=(count-1)*(1+unsigned(joined));
        return true;
    }
    void unlockBuffer(const CommandHeader* h){
        if(quadUploads&&gatherQuads(h))return;
        const auto* a=reinterpret_cast<const UnlockBufferArgs*>(Queue::payload(h));
        writeBuffer(a->proxy,a->off,a->size,a->flags,a->inlineData?reinterpret_cast<const unsigned char*>(a+1):Queue::blockOf(h)->data());
    }
    // 0.3.204 (task 21): the zero-copy unlock: the bytes are read straight from the game-side slice (it stays untouched until this command retires).
    void unlockBufferRef(const CommandHeader* h){
        const auto* a=reinterpret_cast<const UnlockBufferRefArgs*>(Queue::payload(h));
        writeBuffer(a->proxy,a->off,a->size,a->flags,a->src+a->off,a->firstSize,false,a);
    }
    bool writeBuffer(ProxyBase* p,UINT off,UINT size,DWORD fl,const unsigned char* data,UINT firstSize=0,bool optional=false,[[maybe_unused]] const UnlockBufferRefArgs* ref=nullptr){
        if(!p->inner||p->dead.load()){if(!optional)add(core.q.stats.replayFailures);return false;}
        void* dst=nullptr;const DWORD flags=fl&~D3::kLockReadOnly;
        if(flags==D3DLOCK_DISCARD&&rotateVertexBacking(p,off,size,data))return true;
        NorthlightReplayCopies::UnlockSourceScope source(data,off,size,p->inner);
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
        if(ref&&ref->loan){
            auto& u=NorthlightReplayCopies::unlockSource;
            u.loan=ref->loan;u.audit=core.geometry==NorthlightGeometry::Mode::Audit;
        }
#endif
        const bool timed=replayProfile_.enabled,trace=log&&traceD3D9Queue();
        const auto start=timed||trace?nowNs():0;
        const HRESULT hr=p->kind==Kind::VertexBuffer?static_cast<IDirect3DVertexBuffer9*>(p->inner)->Lock(off,size,&dst,flags):static_cast<IDirect3DIndexBuffer9*>(p->inner)->Lock(off,size,&dst,flags);
        const auto locked=timed||trace?nowNs():0;
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(timed){
            auto& sample=replayProfile_.locks[p->kind==Kind::IndexBuffer][flags&D3::kLockNoOverwrite?2:flags&D3::kLockDiscard?1:0];
            const auto elapsed=locked-start;
            ++sample.calls;sample.ns+=elapsed;sample.bytes+=size;sample.capacityBytes+=p->info.length;
            if(elapsed>sample.maxNs){
                sample.maxNs=elapsed;sample.slowBytes=size;sample.slowCapacity=p->info.length;
                sample.slowFlags=flags;sample.slowUsage=p->info.usage;sample.slowPool=p->info.pool;
            }
        }
#endif
        if(FAILED(hr)||!dst){
            if(optional&&FAILED(hr))return false;
            if(timed)replayProfile_.recordUpload(size,locked-start,0,0,false,true,2);
            if(firstSize&&FAILED(hr)){
                writeBuffer(p,off,firstSize,fl,data);
                writeBuffer(p,off+firstSize,size-firstSize,fl,data+firstSize);
            }else add(core.q.stats.replayFailures);
            return false;
        }
        if(timed&&firstSize)++replayProfile_.upload.coalesced;
        if(source.skipped()){if(timed)replayProfile_.recordUpload(size,locked-start,0,0,true,false,2);return true;}
#ifdef NORTHLIGHT_REPLAY_UPLOAD
        if(!source.deferCopy(dst))
#endif
            std::memcpy(dst,data,size);
        const auto copied=timed||trace?nowNs():0;
        const HRESULT unlocked=p->kind==Kind::VertexBuffer?static_cast<IDirect3DVertexBuffer9*>(p->inner)->Unlock():static_cast<IDirect3DIndexBuffer9*>(p->inner)->Unlock();
        if(FAILED(unlocked))add(core.q.stats.replayFailures);
        const auto ended=timed||trace?nowNs():0;
        if(timed)replayProfile_.recordUpload(size,locked-start,copied-locked,ended-copied,false,FAILED(unlocked),4);
        if(trace&&(ended-start>=2'000'000||
                   (p->kind==Kind::VertexBuffer&&p->info.length>=32u*1024*1024&&(flags&D3::kLockDiscard)))){
            char line[480];
            std::snprintf(line,sizeof line,"D3D9 BUFFER UPLOAD frame=%llu seq=%llu kind=%s buffer=%p capacity=%u offset=%u size=%u flags=0x%x lockMs=%.4f copyMs=%.4f unlockMs=%.4f startNs=%llu endNs=%llu",
                (unsigned long long)core.framesReplayed.load(std::memory_order_relaxed),(unsigned long long)(core.q.replayedSeq()+1),
                p->kind==Kind::VertexBuffer?"VB":"IB",(void*)p,
                p->info.length,off,size,unsigned(flags),double(locked-start)/1e6,
                double(copied-locked)/1e6,double(ended-copied)/1e6,(unsigned long long)start,(unsigned long long)ended);
            log(line);
        }
        return SUCCEEDED(unlocked);
    }
    void derive(const DeriveArgs& a){
        IUnknown* got=nullptr;HRESULT hr=D3DERR_INVALIDCALL;IUnknown* in=a.parent->inner;
        if(in&&!a.parent->dead.load())switch(a.op){
        case DeriveSurfaceLevel:{IDirect3DSurface9* o=nullptr;hr=static_cast<IDirect3DTexture9*>(in)->GetSurfaceLevel(a.a,&o);got=o;break;}
        case DeriveCubeFace:{IDirect3DSurface9* o=nullptr;hr=static_cast<IDirect3DCubeTexture9*>(in)->GetCubeMapSurface((D3DCUBEMAP_FACES)a.a,a.b,&o);got=o;break;}
        case DeriveVolumeLevel:{IDirect3DVolume9* o=nullptr;hr=static_cast<IDirect3DVolumeTexture9*>(in)->GetVolumeLevel(a.a,&o);got=o;break;}
        default:{IDirect3DSurface9* o=nullptr;hr=static_cast<IDirect3DSwapChain9*>(in)->GetBackBuffer(a.a,(D3DBACKBUFFER_TYPE)a.b,&o);got=o;break;}
        }
        if(SUCCEEDED(hr)&&got)core.reg.bindInner(a.child,got);
        else{a.child->dead.store(true);add(core.q.stats.deadCreates);}
    }
    void destroy(ProxyBase* p){
        if(p->pendingDestroy.fetch_sub(1)!=1||p->inUse()>0)return;   // a later Destroy is queued, or the proxy was handed out again
        if(vertexBacking_.owner==p)clearVertexBacking();
        core.reg.erase(p);
        NorthlightAtlasProof::cache().erase(p->raw,p);
        for(ProxyBase* k:p->kids)if(k){core.reg.erase(k);if(k->inner)k->inner->Release();delete k;}
        if(p->inner)p->inner->Release();
        if(p->kind==Kind::Query){auto* q=static_cast<StreamQuery*>(static_cast<ProxyBase*>(p));if(q->inPending)pending_.erase(std::find(pending_.begin(),pending_.end(),q));}
        delete p;
    }
    static unsigned primVertices(unsigned type,unsigned n){switch(type){case 1:return n;case 2:return n*2;case 3:return n+1;case 4:return n*3;default:return n+2;}}
    void present(const CommandHeader* h,bool swap){
        const auto* a=reinterpret_cast<const PresentArgs*>(Queue::payload(h));
        const RGNDATA* dirty=a->dirtyBytes?reinterpret_cast<const RGNDATA*>(a+1):nullptr;
        HRESULT hr;
        if(swap){IDirect3DSwapChain9* s=a->swapChain->dead.load()?nullptr:static_cast<IDirect3DSwapChain9*>(a->swapChain->inner);
                 hr=s?s->Present(a->hasSrc?&a->src:nullptr,a->hasDst?&a->dst:nullptr,a->window,dirty,a->flags):D3DERR_INVALIDCALL;}
        else hr=core.target->Present(a->hasSrc?&a->src:nullptr,a->hasDst?&a->dst:nullptr,a->window,dirty);
        if(hr==D3DERR_DEVICELOST)core.coopState.store(hr);
        else if(!core.creatorLifecycle)core.coopState.store(core.target->TestCooperativeLevel());   // 0.3.204 (task 21): before presentResult/presentRing/endFrame, so a game that read LOST from Present never reads OK from TestCooperativeLevel; skipped frames never get here
        core.presentResult.store(hr);{const std::uint64_t seq=core.q.replayedSeq()+1;auto& e=core.presentRing[core.framesReplayed.load(std::memory_order_relaxed)%StreamCore::kRing];e.hr.store(hr);e.seq.store(seq);}   // 0.3.200 (pipeline): by ordinal (endFrame counts it next)
        endFrame();
    }
    // 0.3.200 (frame skip): the decision at a frame's first command (see frameSkip). Two atomic loads a frame.
    void beginFrame(){
        frameOpen_=true;skipping_=false;
        replayProfile_.begin(diag_,core.framesReplayed.load(std::memory_order_relaxed)+1);
#ifdef NORTHLIGHT_PROFILE_BUILD
        mrtRuns_.begin(core.framesReplayed.load(std::memory_order_relaxed)+1);
#endif
        if(!frameSkip||skipRun_>=kMaxSkipRun)return;
        const std::uint64_t k=core.framesReplayed.load(std::memory_order_relaxed);
        if(core.presentsRecorded.load(std::memory_order_acquire)<k+2)return;
        const auto& f=core.frameRing[k%StreamCore::kRing];
        skipping_=f.tag.load(std::memory_order_acquire)==k+1&&f.hazards.load(std::memory_order_relaxed)==0;
    }
    // A command skip mode drops (true), or the skipped Present: its seq retires with D3D_OK and the frame is counted.
    bool skipCommand(const CommandHeader* h){
        switch((Cmd)h->id){
        case Cmd::Device_DrawPrimitive:case Cmd::Device_DrawIndexedPrimitive:case Cmd::DrawPrimitiveUP:case Cmd::DrawIndexedPrimitiveUP:
        case Cmd::Device_DrawRectPatch:case Cmd::Device_DrawTriPatch:case Cmd::Device_Clear:own(core.q.stats.skippedCommands);return true;
        case Cmd::Present:case Cmd::SwapPresent:{
            if(!core.creatorLifecycle)core.coopState.store(core.target->TestCooperativeLevel());   // 0.3.204: a skipped Present refreshes the cooperative level too (as present() does), before the ring entry, so a loss is not delayed further
            {const std::uint64_t seq=core.q.replayedSeq()+1;auto& e=core.presentRing[core.framesReplayed.load(std::memory_order_relaxed)%StreamCore::kRing];e.hr.store(D3D_OK);e.seq.store(seq);}
            own(core.q.stats.skippedFrames);
            if(get(core.q.stats.skippedFrames)==1&&log){char b[200];std::snprintf(b,sizeof b,"CSTREAM frame skip: first skipped frame=%llu (the replay was two frames behind; draws and Present dropped, state and resources applied)",(unsigned long long)core.framesReplayed.load());log(b);}
            endFrame();return true;}
        default:return false;
        }
    }
    void endFrame(){
        if(frameOpen_){skipRun_=skipping_?skipRun_+1:0;frameOpen_=false;skipping_=false;}   // 0.3.200 (frame skip): the next command opens the next frame
        core.availableTextureMem.store(core.target->GetAvailableTextureMem());
        pollQueries();
        const std::uint64_t frames=core.framesReplayed.fetch_add(1)+1;
#if defined(_WIN32) && defined(__i386__)
        if(measurePackets)packetCpu(log,"replay",frames);
#endif
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
        NorthlightGeometry::present(core.geometry,frames,false,log);
#endif
        const std::uint64_t depth=core.q.depth(),bytes=core.q.liveBytes();
        avg_.depth+=double(depth);avg_.bytes+=double(bytes);++avg_.n;if(depth>avg_.maxDepth)avg_.maxDepth=depth;if(bytes>avg_.maxBytes)avg_.maxBytes=bytes;
        const bool diag=diagnostics&&diagnostics();
        const bool audit=diag_;diag_=diag;   // the next frame records the audit state iff diagnostics are on now; switched on mid-frame: starts clean next frame
        if(idleTracking_){
#if defined(_WIN32) && defined(__i386__)
            if(log&&audit&&diag)if(const auto* idle=idleProfile_.pressured())logProducerWait(frames,*idle);
#endif
            if(idleProfile_.presented(frames))logIdleGaps();
            idleProfile_.enable(diag);
        }
        if(audit&&diag&&frames%sampleEvery==1)runAudit();
        if(diag&&log&&frames%sampleEvery==0)cstreamLine(frames);
        if(log&&diag&&frames%sampleEvery==0){
            const auto& texture=NorthlightParticleTextures::cache();const auto& t=texture.counts;char line[800];
            std::snprintf(line,sizeof line,"PTEX frame=%llu source=replay-cpu entries=%u bytes=%llu uploads=%llu retained=%llu decoded=%llu hits=%llu misses=%llu (never=%llu evicted=%llu large=%llu invalidated=%llu partial=%llu failed=%llu unsupported=%llu released=%llu) partial=%llu failed=%llu unsupported=%llu large=%llu invalidations=%llu evictions=%llu releases=%llu",
                (unsigned long long)frames,texture.size(),(unsigned long long)texture.bytes(),(unsigned long long)t.uploads,(unsigned long long)t.retained,(unsigned long long)t.decoded,
                (unsigned long long)t.hits,(unsigned long long)t.misses,(unsigned long long)t.missWhy[0],(unsigned long long)t.missWhy[3],(unsigned long long)t.missWhy[2],(unsigned long long)t.missWhy[4],(unsigned long long)t.missWhy[5],(unsigned long long)t.missWhy[6],(unsigned long long)t.missWhy[7],(unsigned long long)t.missWhy[8],(unsigned long long)t.partial,(unsigned long long)t.failed,(unsigned long long)t.unsupported,
                (unsigned long long)t.large,(unsigned long long)t.invalidations,(unsigned long long)t.evictions,(unsigned long long)t.releases);log(line);
        }
        clearTouched();
#ifdef NORTHLIGHT_NATIVE_GX
        drawLiquid={};
#endif
#if (defined(_WIN64) || defined(NORTHLIGHT_NATIVE_GX)) && !defined(NORTHLIGHT_REPLAY_STAND)
        clearFrameSnapshot();
#endif
    }
    IdlePoint idlePoint()const{
        const auto epoch=core.queryEpoch.load(std::memory_order_acquire);const auto cooperative=core.coopState.load(std::memory_order_acquire);
        auto p=core.q.idlePoint();p.frame=core.framesReplayed.load(std::memory_order_relaxed);p.presents=core.presentsRecorded.load(std::memory_order_acquire);
        p.epoch=epoch;p.cooperative=cooperative;p.contextKnown=epoch==core.queryEpoch.load(std::memory_order_acquire)&&cooperative==core.coopState.load(std::memory_order_acquire);return p;
    }
    IdleCpuSample producerCpuSample()const{
        const auto before=nowNs();auto p=producerCpu_.sample();p.readBeforeNs=before;p.readAfterNs=nowNs();return p;
    }
    void finishIdle(std::uint64_t end,const IdlePoint& last,std::uint16_t after,bool interrupted=false){
        if(!idleProfile_.open())return;
        const auto start=idleProfile_.startNs();
        if((end>=start&&end-start>=IdleGapProfile::ThresholdNs)||idleProfile_.sampleShortMaximum(end))
            idleProfile_.finish(end,last,after,interrupted,producerCpuSample(),core.idleImages.select(start,end),true);
        else idleProfile_.finish(end,last,after,interrupted);
    }
    void logProducerWait(std::uint64_t frames,const IdleFrame& f){
        const auto& g=f.largest;const auto& p=f.producer;char line[1536];
        const auto& a=g.first;const auto& b=g.last;
        const bool pending=a.consistent&&a.recorded>a.published&&a.pendingSinceNs&&a.pendingSinceNs<=g.startNs;
        const bool released=b.consistent&&b.lastPublishedNs>=g.startNs&&b.lastPublishedNs<=g.endNs;
        const bool cpu=g.cpuFirst.known&&g.cpuLast.known;
        const auto cpuStart=g.cpuFirst.kernelNs+g.cpuFirst.userNs,cpuEnd=g.cpuLast.kernelNs+g.cpuLast.userNs;
        std::snprintf(line,sizeof line,"CSTREAM PRODUCER_WAIT streamFrameEnd=%llu firstNs=%llu lastNs=%llu waitMs=%.3f gaps=%u segments=%u emptyMs=%.3f unpublishedMs=%.3f publishedMs=%.3f unknownMs=%.3f commands=%llu publishes=%llu invalidDeltas=%u producerDeltaNonexclusiveMs[sync=%.3f present=%.3f backpressure=%.3f recordSampled=%.3f lock=%.3f snapshot=%.3f] largestStartNs=%llu largestEndNs=%llu largestWaitMs=%.3f before=%s after=%s queueStart=%s queueEnd=%s streamDomain=replay pendingAtGapMs=%.4f lastBatchMs=%.4f lastPublishNs=%llu earlyPublishesTotal=%llu largestProducerCpuMs=%.3f",
            (unsigned long long)frames,(unsigned long long)f.firstNs,(unsigned long long)f.lastNs,double(f.waitNs)/1e6,f.gaps,f.segments,
            double(p.empty)/1e6,double(p.unpublished)/1e6,double(p.published)/1e6,double(p.unknown)/1e6,
            (unsigned long long)p.commands,(unsigned long long)p.publications,p.resets,double(p.sync)/1e6,double(p.present)/1e6,double(p.backpressure)/1e6,
            double(p.record)/1e6,double(p.lock)/1e6,double(p.snapshot)/1e6,
            (unsigned long long)g.startNs,(unsigned long long)g.endNs,double(g.waitNs)/1e6,
            g.before==kExpressIdle?"idle":cmdName((Cmd)g.before),g.after==kExpressIdle?"none":cmdName((Cmd)g.after),g.first.queueState(),g.last.queueState(),
            pending?double(g.startNs-a.pendingSinceNs)/1e6:-1.,released?double(b.lastBatchNs)/1e6:-1.,
            (unsigned long long)b.lastPublishedNs,(unsigned long long)b.earlyPublishes,
            cpu&&cpuEnd>=cpuStart?double(cpuEnd-cpuStart)/1e6:-1.);
        log(line);
    }
    void logIdleGaps(){
        const auto report=idleProfile_.take();if(!log||!diag_)return;
        for(unsigned i=0;i<report.frameCount;++i){
            const auto& f=report.worstFrames[i];const auto& g=f.largest;const auto& a=g.first;const auto& b=g.last;char line[1800];
            const bool cpuKnown=g.cpuFirst.known&&g.cpuLast.known&&g.cpuFirst.readBeforeNs<=g.cpuFirst.readAfterNs&&g.cpuFirst.readAfterNs<=g.cpuLast.readBeforeNs&&g.cpuLast.readBeforeNs<=g.cpuLast.readAfterNs;
            std::snprintf(line,sizeof line,"CSTREAM IDLE_FRAME streamFrameEnd=%llu windowFrames=%u slowFrames=%u retainedFrames=%u totalWaitMs=%.6f gaps=%u segments=%u firstWaitNs=%llu lastWaitNs=%llu largestWallMs=%.6f largestWaitMs=%.6f largestStartNs=%llu largestEndNs=%llu before=%s after=%s queueStart=%s queueEnd=%s producerDeltaNonexclusiveNs[sync=%lld,present=%lld,backpressure=%lld,recordSampled=%lld,lock=%lld,snapshot=%lld] producerKernelNs=%lld producerUserNs=%lld producerScope=largest-gap-boundary imageSampled=%u selectedImage=%u imageOverlapNs=%llu imageStable=%u imageScope=active-or-retained-ge20ms frameDomain=stream-replayed applicationPhase=unknown",
                (unsigned long long)f.streamFrame,report.frames,report.slowFrames,report.frameCount,double(f.waitNs)*1e-6,f.gaps,f.segments,(unsigned long long)f.firstNs,(unsigned long long)f.lastNs,double(g.wallNs())*1e-6,double(g.waitNs)*1e-6,(unsigned long long)g.startNs,(unsigned long long)g.endNs,
                g.before==kExpressIdle?"idle":cmdName((Cmd)g.before),g.after==kExpressIdle?"none":cmdName((Cmd)g.after),a.queueState(),b.queueState(),
                IdleGapProfile::delta(a.syncNs,b.syncNs),IdleGapProfile::delta(a.presentNs,b.presentNs),IdleGapProfile::delta(a.backpressureNs,b.backpressureNs),IdleGapProfile::delta(a.recordNs,b.recordNs),IdleGapProfile::delta(a.lockNs,b.lockNs),IdleGapProfile::delta(a.snapshotNs,b.snapshotNs),
                cpuKnown?IdleGapProfile::delta(g.cpuFirst.kernelNs,g.cpuLast.kernelNs):-1,cpuKnown?IdleGapProfile::delta(g.cpuFirst.userNs,g.cpuLast.userNs):-1,unsigned(g.imageSampled),unsigned(g.image.lock.id!=0),(unsigned long long)g.image.overlapNs,unsigned(g.image.stable));log(line);
        }
        for(unsigned i=0;i<report.count;++i){
            const auto& g=report.worst[i];const auto& a=g.first;const auto& b=g.last;char line[2300],cpuText[40];
            const bool cpuKnown=g.cpuFirst.known&&g.cpuLast.known&&g.cpuFirst.readBeforeNs<=g.cpuFirst.readAfterNs&&g.cpuFirst.readAfterNs<=g.cpuLast.readBeforeNs&&g.cpuLast.readBeforeNs<=g.cpuLast.readAfterNs;
            const auto kernel=cpuKnown?IdleGapProfile::delta(g.cpuFirst.kernelNs,g.cpuLast.kernelNs):-1;
            const auto user=cpuKnown?IdleGapProfile::delta(g.cpuFirst.userNs,g.cpuLast.userNs):-1;
            if(kernel>=0&&user>=0)std::snprintf(cpuText,sizeof cpuText,"%.6f",(double(kernel)+double(user))/1e6);else std::snprintf(cpuText,sizeof cpuText,"unknown");
            std::snprintf(line,sizeof line,"CSTREAM IDLE_GAP frameStart=%llu frameEnd=%llu windowFrames=%u longGaps=%u wallMs=%.6f queueWaitMs=%.6f segments=%u before=%s after=%s interrupted=%u queueStart=%s queueEnd=%s recorded=%llu/%llu published=%llu/%llu replayed=%llu/%llu waitSeq=%llu/%llu backpressure=%u/%u express=%u/%u waitsSeen=%u producerDeltaNonexclusiveNs[sync=%lld,present=%lld,backpressure=%lld,recordSampled=%lld,lock=%lld,snapshot=%lld] publishesDelta=%lld presents=%llu/%llu epoch=%u/%u cooperative=%08lx/%08lx contextKnown=%u/%u frameDomain=stream-replayed producerCpuMs=%s applicationPhase=unknown monotonicStartNs=%llu monotonicEndNs=%llu producerKernelNs=%lld producerUserNs=%lld cpuReadFirstNs=%llu/%llu cpuReadLastNs=%llu/%llu cpuScope=boundary-counter-delta",
                (unsigned long long)a.frame,(unsigned long long)b.frame,report.frames,report.gaps,double(g.wallNs())/1e6,double(g.waitNs)/1e6,g.segments,g.before==kExpressIdle?"idle":cmdName((Cmd)g.before),g.after==kExpressIdle?"none":cmdName((Cmd)g.after),unsigned(g.interrupted),a.queueState(),b.queueState(),
                (unsigned long long)a.recorded,(unsigned long long)b.recorded,(unsigned long long)a.published,(unsigned long long)b.published,(unsigned long long)a.replayed,(unsigned long long)b.replayed,(unsigned long long)a.waitSeq,(unsigned long long)b.waitSeq,unsigned(a.backpressure),unsigned(b.backpressure),unsigned(a.express),unsigned(b.express),g.waitsSeen,
                IdleGapProfile::delta(a.syncNs,b.syncNs),IdleGapProfile::delta(a.presentNs,b.presentNs),IdleGapProfile::delta(a.backpressureNs,b.backpressureNs),IdleGapProfile::delta(a.recordNs,b.recordNs),IdleGapProfile::delta(a.lockNs,b.lockNs),IdleGapProfile::delta(a.snapshotNs,b.snapshotNs),IdleGapProfile::delta(a.publishes,b.publishes),
                (unsigned long long)a.presents,(unsigned long long)b.presents,a.epoch,b.epoch,(unsigned long)std::uint32_t(a.cooperative),(unsigned long)std::uint32_t(b.cooperative),unsigned(a.contextKnown),unsigned(b.contextKnown),cpuText,
                (unsigned long long)g.startNs,(unsigned long long)g.endNs,kernel,user,
                (unsigned long long)g.cpuFirst.readBeforeNs,(unsigned long long)g.cpuFirst.readAfterNs,(unsigned long long)g.cpuLast.readBeforeNs,(unsigned long long)g.cpuLast.readAfterNs);log(line);
            const auto& p=g.image.lock;
            const auto fillStart=p.returnedNs?std::max(g.startNs,p.returnedNs):g.endNs;
            const auto fillEnd=std::min(g.endNs,p.unlockNs?p.unlockNs:g.endNs);
            std::snprintf(line,sizeof line,"CSTREAM IDLE_IMAGE_LOCK monotonicStartNs=%llu monotonicEndNs=%llu stable=%u overflow=%llu selected=%u id=%llu entryNs=%llu returnedNs=%llu unlockEntryNs=%llu overlapNs=%llu fillOverlapNs=%llu caller=0x%llx callerResolution=raw gameFrame=%llu epoch=%u fmt=%u size=%ux%ux%u level=%u face=%u pool=%u usage=0x%x flags=0x%x route=%u mode=%u retainedCompleted=%u scope=observed-lock-interval-not-cpu-work",
                (unsigned long long)g.startNs,(unsigned long long)g.endNs,unsigned(g.image.stable),(unsigned long long)g.image.overflow,unsigned(p.id!=0),(unsigned long long)p.id,
                (unsigned long long)p.entryNs,(unsigned long long)p.returnedNs,(unsigned long long)p.unlockNs,(unsigned long long)g.image.overlapNs,(unsigned long long)(p.mode!=4&&fillEnd>fillStart?fillEnd-fillStart:0),
                (unsigned long long)p.caller,(unsigned long long)p.frame,p.epoch,p.fmt,p.w,p.h,p.d,p.level,p.face,p.pool,p.usage,p.flags,p.route,p.mode,IdleImageLocks::Completed);log(line);
        }
    }
    // Scalar slots set this frame must read back from the Target as set; a mismatch (a backend that normalizes) makes the slot sync-only for good.
    void runAudit(){
        IDirect3DDevice9* dev=core.target;
        for(unsigned bit:touched_){
            DWORD got=0,want=0;bool ok=false;
            if(bit<StreamState::kRS){ok=SUCCEEDED(dev->GetRenderState((D3DRENDERSTATETYPE)bit,&got));want=auditRS_[bit];}
            else if(bit<StreamState::kRS+StreamState::kSamplers*StreamState::kSampTypes){
                const unsigned k=bit-StreamState::kRS,idx=k/StreamState::kSampTypes,t=k%StreamState::kSampTypes;
                ok=SUCCEEDED(dev->GetSamplerState(idx<16?idx:256+(idx-16),(D3DSAMPLERSTATETYPE)t,&got));want=auditSamp_[idx][t];}
            else{const unsigned k=bit-StreamState::kRS-StreamState::kSamplers*StreamState::kSampTypes,st=k/StreamState::kTSTypes,t=k%StreamState::kTSTypes;
                ok=SUCCEEDED(dev->GetTextureStageState(st,(D3DTEXTURESTAGESTATETYPE)t,&got));want=auditTss_[st][t];}
            if(ok&&got!=want&&!(core.syncOnly[bit/64].load()&(1ull<<(bit%64)))){
                core.syncOnly[bit/64].fetch_or(1ull<<(bit%64));add(core.q.stats.syncOnlySlots);
                if(log){char b[128];std::snprintf(b,sizeof b,"CSTREAM sync-only slot=%u set=%lu read=%lu",bit,(unsigned long)want,(unsigned long)got);log(b);}
            }
        }
    }
    // Appends to the CSTREAM line, never past the buffer (n stays below kLine).
    static constexpr int kLine=3072;   // 0.3.216: was 2000, which cut the pass[...] reasons off the line during pressure episodes
    __attribute__((format(printf,3,4))) static void put(char* buf,int& n,const char* fmt,...){
        if(n<0||n>=kLine-1)return;va_list ap;va_start(ap,fmt);const int w=std::vsnprintf(buf+n,size_t(kLine-n),fmt,ap);va_end(ap);
        if(w>0)n=n+w<kLine-1?n+w:kLine-1;
    }
    void cstreamLine(std::uint64_t frames){
        const Counters& s=core.q.stats;char buf[kLine];int n=std::snprintf(buf,sizeof buf,"CSTREAM ");   // the prefix the log is searched by
        {char part[700];formatCounters(part,sizeof part,s);put(buf,n,"%s",part);}
        put(buf,n," diag=%u",unsigned(diag_));
        put(buf,n," eventTrips=%llu",(unsigned long long)get(s.eventWaitTrips));
        put(buf,n," eventBatches=%llu eventPolls=%llu eventRequests=%llu eventLocal=%llu eventPending=%llu",(unsigned long long)get(s.eventPollBatches),(unsigned long long)get(s.eventPollCalls),(unsigned long long)get(s.eventRequests),(unsigned long long)get(s.eventLocal),(unsigned long long)get(s.eventPending));
        put(buf,n," eventCompleted=%llu eventPendingMs=%.3f",(unsigned long long)get(s.eventCompleted),get(s.eventPendingNs)/1e6);
        const double inv=avg_.n?1.0/avg_.n:0.0;
        const std::uint64_t wall=nowNs(),idle=idleNs.load(std::memory_order_relaxed),dWall=wall-lastWall_,dIdle=idle-lastIdle_,dBusy=dWall>dIdle?dWall-dIdle:0;lastWall_=wall;lastIdle_=idle;
        const std::uint64_t pubs=get(s.publishes),sleeps=get(s.consumerSleeps),dPubs=pubs-lastPubs_,dSleeps=sleeps-lastSleeps_;lastPubs_=pubs;lastSleeps_=sleeps;
        put(buf,n," skipped=%llu",(unsigned long long)get(s.skippedFrames));   // 0.3.200 (frame skip)
        put(buf,n," frames=%llu depthAvg=%.0f depthMax=%llu bytesAvg=%.0f bytesMax=%llu replayBusyMs/frame=%.3f sleeps=%.2f publishes=%.1f dead=%llu answered=%llu synced=%llu syncOnly=%llu snap=%llu/%llu/%llu/%llu",
            (unsigned long long)frames,avg_.depth*inv,(unsigned long long)avg_.maxDepth,avg_.bytes*inv,(unsigned long long)avg_.maxBytes,sampleEvery?dBusy/1e6/sampleEvery:0.0,sampleEvery?double(dSleeps)/sampleEvery:0.0,sampleEvery?double(dPubs)/sampleEvery:0.0,
            (unsigned long long)get(s.deadCreates),(unsigned long long)get(s.stateAnswered),(unsigned long long)get(s.stateSynced),(unsigned long long)get(s.syncOnlySlots),
            SnapshotStats::hits.load(),SnapshotStats::misses.load(),SnapshotStats::triggers.load(),SnapshotStats::overflow.load());
        std::uint64_t pass=0;for(unsigned r=0;r<Counters::kPassReasons;++r)pass+=get(s.passThrough[r]);
        const std::uint64_t dPass=pass-lastPass_;lastPass_=pass;
        put(buf,n," shadowRefused=%llu/%.1fMB shadowLate=%llu passPerFrame=%.2f",(unsigned long long)get(s.shadowRefused),get(s.shadowRefusedBytes)/1048576.0,(unsigned long long)get(s.shadowLate),sampleEvery?double(dPass)/sampleEvery:0.0);
        // Per window (deltas since the previous line, per frame): the game thread's own time (Present to Present minus its waits),
        // its waits, and how many D3D calls it made (recorded, answered locally, synchronous).
        {const std::uint64_t gf=get(s.gameFrames)-lastGameFrames_;lastGameFrames_+=gf;const double inv2=gf?1.0/double(gf):0.0;
         const std::uint64_t gNs=get(s.gameNs),gW=get(s.gameWaitNs),pNs=get(s.presentNs),sNs=get(s.syncNs),bNs=get(s.backpressureNs),cm=get(s.commands),fl=get(s.filteredCalls),dr=get(s.directCalls),an=get(s.stateAnswered),co=get(s.coopAnswered),sc=get(s.syncCalls);
         put(buf,n," game[per frame]: ms=%.3f(excl waits) syncMs=%.3f presentWaitMs=%.3f bpMs=%.3f recorded=%.1f filtered=%.1f answered=%.1f coop=%.1f sync=%.2f direct=%.1f",
             double(gNs-lastGameNs_-(gW-lastGameWait_))/1e6*inv2,double(sNs-lastSyncNs_)/1e6*inv2,double(pNs-lastPresentNs_)/1e6*inv2,double(bNs-lastBpNs_)/1e6*inv2,
             double(cm-lastCmds_)*inv2,double(fl-lastFiltered_)*inv2,double(an-lastAnswered_)*inv2,double(co-lastCoop_)*inv2,double(sc-lastSyncCalls_)*inv2,double(dr-lastDirect_)*inv2);
         // 0.3.204 (task 21, Diagnostics on only): where the game thread's time goes: Lock/Unlock work (waits excluded) and the MB they queued, generated-call recording (sampled 1 in 16, waits excluded), snapshot capture, Present bookkeeping.
         {const std::uint64_t lk=get(s.lockNs),rc=get(s.recordSampledNs),sn=get(s.snapNs),pb=get(s.presentBookNs),lb=get(s.lockRecordedBytes);
          if(lk|rc|sn|pb)put(buf,n," split[per frame]: lockMs=%.3f lockMB=%.2f recordMs~=%.3f(1/16) snapMs=%.3f presentMs=%.3f clockNs=%llu",double(lk-lastLockNs_)/1e6*inv2,double(lb-lastLockBytes_)/1048576.0*inv2,double(rc-lastRecordNs_)/1e6*inv2,double(sn-lastSnapNs_)/1e6*inv2,double(pb-lastPresentBookNs_)/1e6*inv2,(unsigned long long)core.clockNs);
          const auto water=get(s.waterSnapNs);
          if(water)put(buf,n," waterSnapMs=%.3f",double(water-lastWaterSnapNs_)/1e6*inv2);
          lastWaterSnapNs_=water;
          lastLockNs_=lk;lastRecordNs_=rc;lastSnapNs_=sn;lastPresentBookNs_=pb;lastLockBytes_=lb;}
         lastGameNs_=gNs;lastGameWait_=gW;lastPresentNs_=pNs;lastSyncNs_=sNs;lastBpNs_=bNs;lastCmds_=cm;lastFiltered_=fl;lastDirect_=dr;lastAnswered_=an;lastCoop_=co;lastSyncCalls_=sc;}
        {const Memory m=memory();put(buf,n," memMB=%.1f(queue %.1f, bufShadow %.1f, texShadow %.1f, snapshots %.2f)",m.total()/1048576.0,m.queue/1048576.0,m.bufferShadows/1048576.0,m.textureShadows/1048576.0,m.snapshots/1048576.0);}
        put(buf,n," texShadow=%.1f/%.0fMB hits=%llu fresh=%llu readbacks=%llu evicted=%llu freshUseful=%llu refused=%llu/%.1fMB spared=%llu/%llu",double(std::max<std::int64_t>(0,s.texShadowBytes.load()))/1048576.0,double(core.q.texShadowCap())/1048576.0,
            (unsigned long long)get(s.texShadowHits),(unsigned long long)get(s.texShadowFresh),(unsigned long long)get(s.texShadowReadbacks),(unsigned long long)get(s.texShadowEvicted),(unsigned long long)get(s.texShadowFreshUseful),(unsigned long long)get(s.texShadowRefused),get(s.texShadowRefusedBytes)/1048576.0,
            (unsigned long long)get(s.texShadowSpared),(unsigned long long)get(s.texShadowSpareReuses));   // 0.3.200 (pipeline): spared=kept/reused
        // 0.3.196 (task 12): fresh keeps skipped for lack of room, readbacks by cause (fresh drop + re-locked evict + never shadowed); total and per frame in this window.
        {const std::uint64_t sk=get(s.texShadowFreshSkipped),rf2=get(s.readbackAfterFreshDrop),rr=get(s.readbackAfterRelockedEvict),rn=get(s.readbackNeverShadowed),rs=get(s.readbackAfterFreshSkip),ex=get(s.expressReadbacks),exNs=get(s.readbackExpressNs);const double f=sampleEvery?1.0/double(sampleEvery):0.0;
         put(buf,n," texFreshSkipped=%llu(%.2f/frame) texReadbackCause[freshDrop=%llu(%.2f) relockedEvict=%llu(%.2f) neverShadowed=%llu(%.2f) freshSkip=%llu(%.2f)] express=%llu(%.2f/frame) expressMs=%.3f/frame",(unsigned long long)sk,double(sk-lastTexSkip_)*f,(unsigned long long)rf2,double(rf2-lastRbFresh_)*f,
             (unsigned long long)rr,double(rr-lastRbRelocked_)*f,(unsigned long long)rn,double(rn-lastRbNever_)*f,(unsigned long long)rs,double(rs-lastRbSkip_)*f,(unsigned long long)ex,double(ex-lastExpress_)*f,double(exNs-lastExpressNs_)*f/1e6);
         put(buf,n," queryExpressPosts=%llu queryExpressHits=%llu queryExpressFallbacks=%llu queryExpressTotalMs=%.3f",(unsigned long long)get(s.expressQueries),(unsigned long long)get(s.expressQueryHits),(unsigned long long)get(s.expressQueryFallbacks),double(get(s.queryExpressNs))/1e6);
         lastExpress_=ex;lastExpressNs_=exNs;lastTexSkip_=sk;lastRbFresh_=rf2;lastRbRelocked_=rr;lastRbNever_=rn;lastRbSkip_=rs;}
        {const std::uint64_t rbD=get(s.dynShadowReadbacks),rbS=get(s.stShadowReadbacks),evD=get(s.dynShadowEvicted),evS=get(s.stShadowEvicted),evH=get(s.hotShadowEvicted),rf=get(s.relockRefused);
         const double f=sampleEvery?1.0/double(sampleEvery):0.0;
         put(buf,n," bufShadow=%.1f/%.0fMB readbacks/frame=%.2f+%.2f evicted/frame=%.2f(hot %.2f) refused/frame=%.2f grows=%llu large=%.1f/%.0fMB(%llu,%llu) total[readbacks=%llu+%llu evicted=%llu+%llu hot=%llu refused=%llu/%.1fMB]",
             double(std::max<std::int64_t>(0,s.shadowBytes.load()))/1048576.0,double(core.q.shadowCap())/1048576.0,double(rbD-lastBufRbD_)*f,double(rbS-lastBufRbS_)*f,double(evD+evS-lastBufEv_)*f,double(evH-lastBufHot_)*f,double(rf-lastBufRef_)*f,
             (unsigned long long)get(s.shadowCapGrows),double(core.q.largeBytes())/1048576.0,double(LargeShadowBudgetBytes)/1048576.0,(unsigned long long)get(s.largeShadowGrants),(unsigned long long)get(s.largeShadowDrops),(unsigned long long)rbD,(unsigned long long)rbS,(unsigned long long)evD,(unsigned long long)evS,(unsigned long long)evH,(unsigned long long)rf,get(s.relockRefusedBytes)/1048576.0);
         lastBufRbD_=rbD;lastBufRbS_=rbS;lastBufEv_=evD+evS;lastBufHot_=evH;lastBufRef_=rf;}
        put(buf,n," rangeShadow=%.2f/%.0fMB hits=%llu stores=%llu refused=%llu",double(std::max<std::int64_t>(0,s.rangeShadowBytes.load()))/1048576.0,double(RangeShadowBudgetBytes)/1048576.0,(unsigned long long)get(s.rangeShadowHits),(unsigned long long)get(s.rangeShadowStores),(unsigned long long)get(s.rangeShadowRefused));
        put(buf,n," syncStorms=%llu",(unsigned long long)get(s.syncStorms));
        put(buf,n," pass[");
        for(unsigned r=0;r<Counters::kPassReasons;++r)put(buf,n,"%s%s=%llu",r?",":"",passReasonName(r),(unsigned long long)get(s.passThrough[r]));
        put(buf,n,"] census[");
        std::vector<std::pair<std::uint64_t,unsigned>> top;
        for(unsigned i=0;i<(unsigned)Cmd::Count;++i)if(get(s.census[i]))top.push_back({get(s.census[i]),i});
        std::sort(top.rbegin(),top.rend());
        for(std::size_t i=0;i<top.size()&&i<8;++i)put(buf,n,"%s%s=%llu",i?",":"",cmdName((Cmd)top[i].second),(unsigned long long)top[i].first);
        put(buf,n,"]");
        log(buf);avg_=Avg();
        if(const auto saved=get(s.vertexConstantBytesSaved)){
            std::snprintf(buf,sizeof buf,"CSTREAM VSC_UPLOAD frame=%llu savedBytes=%llu",
                (unsigned long long)frames,(unsigned long long)saved);
            log(buf);
        }
        if(idleTracking_&&diag_){
            const auto wake=core.q.wakePublicationDiagnostics();char line[384];
            std::snprintf(line,sizeof line,"CSTREAM WAKE_PUBLICATIONS streamFrame=%llu heldBatches=%llu heldCommands=%llu heldBytes=%llu wakeSignals=%llu partialBatches=%llu partialCommands=%llu scope=cumulative-independent-counters duration=unmeasured",
                (unsigned long long)frames,(unsigned long long)wake.heldBatches,(unsigned long long)wake.heldCommands,(unsigned long long)wake.heldBytes,(unsigned long long)wake.wakeSignals,(unsigned long long)wake.partialBatches,(unsigned long long)wake.partialCommands);
            log(line);
        }
        logZeroCopy();
        const auto& uploadStats=core.q.stats;
        if(const auto trims=get(uploadStats.particleUploadTrims)){
            char particle[208];std::snprintf(particle,sizeof particle,"CSTREAM PARTICLE_UPLOAD frames=%llu trims=%llu bytesSaved=%llu empty=%llu stagedTrims=%llu",
                (unsigned long long)core.framesReplayed.load(),(unsigned long long)trims,
                (unsigned long long)get(uploadStats.particleUploadBytesSaved),(unsigned long long)get(uploadStats.particleUploadEmpty),
                (unsigned long long)get(uploadStats.particleStagedTrims));log(particle);
        }
        logCallTop();
    }
    // 0.3.204 (task 21, Diagnostics only): the generated calls that cost the game thread the most since the previous line (sampled 1 in 16), per frame:
    // "CSTREAM top[per frame]: Device::SetRenderState=0.812ms/4980 ..." (time, calls). Nothing while the timers are off.
    // 0.3.204 (task 21): the zero-copy buffer unlocks on a line of their own (the main CSTREAM line is capped): per frame since the previous line, and the live bytes of retired and spare slices. Nothing until the first zero-copy unlock or rename.
    std::uint64_t lastZcUnlocks_=0,lastZcBytes_=0,lastRenames_=0,lastRenameWaits_=0,lastRenameWaitNs_=0,lastWriteWaits_=0,lastWriteWaitNs_=0,lastRenameAllocs_=0,lastZcFrames_=0,lastOvLocks_=0,lastOvWaits_=0,lastOvWaitNs_=0,lastOvCopies_=0,lastOvCopyBytes_=0;
    void logZeroCopy(){
        const Counters& s=core.q.stats;const std::uint64_t un=get(s.zeroCopyUnlocks),by=get(s.zeroCopyBytes),rn=get(s.renames),rw=get(s.renameWaits),rwn=get(s.renameWaitNs),ww=get(s.writeWaits),wwn=get(s.writeWaitNs),ra=get(s.renameAllocs),ol=get(s.zcOverlapLocks),ow=get(s.zcOverlapWaits),ovWn=get(s.zcOverlapWaitNs),oc=get(s.zcOverlapStaged),ocb=get(s.zcOverlapCopyBytes),gf=get(s.gameFrames)-lastZcFrames_;lastZcFrames_+=gf;
        const double inv=gf?1.0/double(gf):0.0;
        if(log&&(un|rn|rw|ww|get(s.zcSkipPool)|get(s.zcSkipNoShadow)|get(s.zcSkipSmall)|get(s.zcSkipPressure)|get(s.zcSkipOther)|ol|oc)){
            char buf[kLine];
            std::snprintf(buf,sizeof buf,"CSTREAM zerocopy[per frame]: unlocks=%.1f MB=%.2f renames=%.2f allocs=%.2f renameWaits=%.2f renameWaitMs=%.3f writeWaits=%.2f writeWaitMs=%.3f retiredMB=%.1f ringMB=%.1f slices=%lld maxRing=%llu maxDiscards=%llu waitWhy[max=%llu budget=%llu drain=%llu alloc=%llu] copyUnderPressure[unlocks=%llu MB=%.1f] notZeroCopy[pool=%llu noShadow=%llu small=%llu pressure=%llu other=%llu overlap=%llu] overlap[locks=%.2f waits=%.2f waitMs=%.3f copies=%.2f copyMB=%.2f patchMB=%.1f] stagedDiscardsTotal=%llu",
                double(un-lastZcUnlocks_)*inv,double(by-lastZcBytes_)/1048576.0*inv,double(rn-lastRenames_)*inv,double(ra-lastRenameAllocs_)*inv,double(rw-lastRenameWaits_)*inv,double(rwn-lastRenameWaitNs_)/1e6*inv,double(ww-lastWriteWaits_)*inv,double(wwn-lastWriteWaitNs_)/1e6*inv,
                double(std::max<std::int64_t>(0,s.retiredBytes.load()))/1048576.0,double(std::max<std::int64_t>(0,s.ringBytes.load()))/1048576.0,(long long)std::max<std::int64_t>(0,s.ringSlices.load()),(unsigned long long)get(s.maxRing),(unsigned long long)core.q.stats.maxDiscards.exchange(0),(unsigned long long)get(s.waitMax),(unsigned long long)get(s.waitBudget),(unsigned long long)get(s.waitDrain),(unsigned long long)get(s.waitAlloc),(unsigned long long)get(s.copyPressureUnlocks),double(get(s.copyPressureBytes))/1048576.0,
                (unsigned long long)get(s.zcSkipPool),(unsigned long long)get(s.zcSkipNoShadow),(unsigned long long)get(s.zcSkipSmall),(unsigned long long)get(s.zcSkipPressure),(unsigned long long)get(s.zcSkipOther),(unsigned long long)get(s.zcSkipOverlap),
                double(ol-lastOvLocks_)*inv,double(ow-lastOvWaits_)*inv,double(ovWn-lastOvWaitNs_)/1e6*inv,double(oc-lastOvCopies_)*inv,double(ocb-lastOvCopyBytes_)/1048576.0*inv,double(std::max<std::int64_t>(0,s.zcPatchBytes.load()))/1048576.0,(unsigned long long)get(s.stagedDiscards));
            log(buf);
        }
        lastZcUnlocks_=un;lastZcBytes_=by;lastRenames_=rn;lastRenameWaits_=rw;lastRenameWaitNs_=rwn;lastWriteWaits_=ww;lastWriteWaitNs_=wwn;lastRenameAllocs_=ra;lastOvLocks_=ol;lastOvWaits_=ow;lastOvWaitNs_=ovWn;lastOvCopies_=oc;lastOvCopyBytes_=ocb;
    }
    std::uint64_t lastCmdNs_[kMaxCmdIds]={},lastCmdSamples_[kMaxCmdIds]={},lastTopFrames_=0;
    void logCallTop(){
        const Counters& s=core.q.stats;const std::uint64_t gf=get(s.gameFrames)-lastTopFrames_;lastTopFrames_+=gf;const double perFrame=gf?1.0/double(gf):0.0;std::vector<std::pair<std::uint64_t,unsigned>> top;std::uint64_t calls[kMaxCmdIds]={};
        for(unsigned i=0;i<(unsigned)Cmd::Count&&i<kMaxCmdIds;++i){
            const std::uint64_t ns=get(s.cmdSampledNs[i]),k=get(s.cmdSamples[i]);
            if(ns>lastCmdNs_[i])top.push_back({ns-lastCmdNs_[i],i});
            calls[i]=k-lastCmdSamples_[i];lastCmdNs_[i]=ns;lastCmdSamples_[i]=k;}
        if(top.empty()||!log)return;
        std::sort(top.rbegin(),top.rend());
        char buf[kLine];int n=std::snprintf(buf,sizeof buf,"CSTREAM top[per frame]:");
        for(std::size_t i=0;i<top.size()&&i<12;++i)put(buf,n," %s=%.3fms/%.0f",cmdName((Cmd)top[i].second),double(top[i].first)/1e6*perFrame,double(calls[top[i].second])*16.0*perFrame);
        log(buf);
    }
    void logReplayProfile(){
        if(!log||!diag_||!replayProfile_.enabled)return;
        const auto& p=replayProfile_;unsigned top[5]={};unsigned count=0;
        for(unsigned id=0;id<kMaxCmdIds;++id){if(!p.entries[id].calls)continue;
            unsigned pos=0;while(pos<count&&p.entries[top[pos]].ns>=p.entries[id].ns)++pos;
            if(pos>=5)continue;const unsigned end=count<5?count++:4;
            for(unsigned i=end;i>pos;--i)top[i]=top[i-1];top[pos]=id;
        }
        char buf[kLine];int n=std::snprintf(buf,sizeof buf,"CSTREAM REPLAY frame=%llu calls=%u measuredMs=%.4f clockReads=%llu maxMs=%.4f maxCmd=%s observedCalls=%u stateStride=%u scope=measured-subset-not-extrapolated top=",
            (unsigned long long)p.frame,p.calls,double(p.totalNs)/1e6,(unsigned long long)p.calls*2,
            double(p.maxNs)/1e6,cmdName((Cmd)p.maxId),p.observed,ReplayFrameProfile::StateStride);
        for(unsigned i=0;i<count;++i)put(buf,n,"%s%s:%.4fms/%u/%u",i?",":"",cmdName((Cmd)top[i]),double(p.entries[top[i]].ns)/1e6,p.entries[top[i]].calls,p.entries[top[i]].observed);
        log(buf);
        const auto& u=p.upload;if(u.calls){std::snprintf(buf,sizeof buf,"CSTREAM UPLOAD frame=%llu calls=%u bytes=%llu skipped=%u failed=%u lockMs=%.4f copyMs=%.4f unlockMs=%.4f maxLockMs=%.4f maxCopyMs=%.4f maxUnlockMs=%.4f clockReads=%u coalesced=%u",
            (unsigned long long)p.frame,u.calls,(unsigned long long)u.bytes,u.skipped,u.failed,double(u.lockNs)/1e6,double(u.copyNs)/1e6,double(u.unlockNs)/1e6,double(u.maxLockNs)/1e6,double(u.maxCopyNs)/1e6,double(u.maxUnlockNs)/1e6,u.clockReads,u.coalesced);log(buf);}
#ifdef NORTHLIGHT_PROFILE_BUILD
        constexpr const char* modes[]={"plain","discard","nooverwrite"};
        for(unsigned kind=0;kind<2;++kind)for(unsigned mode=0;mode<3;++mode){
            const auto& a=p.locks[kind][mode];if(!a.calls)continue;
            std::snprintf(buf,sizeof buf,"CSTREAM LOCK frame=%llu kind=%s mode=%s calls=%u ms=%.4f bytes=%llu capacityBytes=%llu maxMs=%.4f slowBytes=%u slowCapacity=%u slowFlags=0x%x slowUsage=0x%x slowPool=%u",
                (unsigned long long)p.frame,kind?"ib":"vb",modes[mode],a.calls,double(a.ns)/1e6,
                (unsigned long long)a.bytes,(unsigned long long)a.capacityBytes,double(a.maxNs)/1e6,a.slowBytes,a.slowCapacity,a.slowFlags,a.slowUsage,a.slowPool);log(buf);
        }
        for(unsigned group=0;group<10;++group){
            const auto& a=p.indexed[group];if(!a.calls)continue;
            std::snprintf(buf,sizeof buf,"CSTREAM INDEXED frame=%llu group=%u calls=%u primitives=%llu ms=%.4f originalSubmits=%u originalSubmitMs=%.4f",
                (unsigned long long)p.frame,group,a.calls,(unsigned long long)a.primitives,double(a.ns)/1e6,a.submits,double(a.submitNs)/1e6);log(buf);
        }
#endif
    }
    void activateSnapshot(GameSnapshot* s){
        playback_.reset();
        if(current_)snapshots.release(current_);
        current_=s;if(s)playback_.emplace(*s);
    }
    static void invalidateParticleWrite(const CommandHeader* h){
        IUnknown* destination=nullptr;
        switch((Cmd)h->id){
        case Cmd::Device_UpdateSurface:destination=reinterpret_cast<const Args_Device_UpdateSurface*>(h+1)->dst_surface;break;
        case Cmd::Device_UpdateTexture:destination=reinterpret_cast<const Args_Device_UpdateTexture*>(h+1)->pDestinationTexture;break;
        case Cmd::Device_StretchRect:destination=reinterpret_cast<const Args_Device_StretchRect*>(h+1)->dst_surface;break;
        case Cmd::Device_ColorFill:destination=reinterpret_cast<const Args_Device_ColorFill*>(h+1)->surface;break;
        case Cmd::Texture_GenerateMipSubLevels:{auto* proxy=particleTextureRoot(ProxyBase::of(reinterpret_cast<const Args_Texture_GenerateMipSubLevels*>(h+1)->self));if(proxy){SkyMipHash::managedMips().written(proxy->raw);NorthlightParticleTextures::cache().invalidate(proxy->raw);NorthlightTreeCanopy::forget(proxy->raw);NorthlightParticleTextures::View view;if(NorthlightMaterialTextures::cache().lookup(proxy->raw,view)&&view.mip)NorthlightMaterialTextures::cache().invalidate(proxy->raw);}return;}
        default:return;
        }
        // Full-copy material snapshots are compared after the real HRESULT in
        // Device::UpdateTexture/UpdateSurface. Dropping them here forced a new
        // height/mesh version even when the GPU copy contained identical bytes.
        invalidateParticleTexture(ProxyBase::of(destination),h->id!=(unsigned)Cmd::Device_UpdateTexture&&h->id!=(unsigned)Cmd::Device_UpdateSurface);
    }
    void noteSceneDraw(){
        ++draws_;
        if(current_&&(draws_&31)==0){
            SnapshotStats::ageDraws.fetch_add(draws_>=current_->triggerDraw?draws_-current_->triggerDraw:0,std::memory_order_relaxed);
            SnapshotStats::ageSamples.fetch_add(1,std::memory_order_relaxed);
        }
    }
    void execute(const CommandHeader* h){
        if(skipping_&&skipCommand(h))return;   // 0.3.200 (frame skip)
        invalidateParticleWrite(h); // replay position, never the producer's future resource state
        if(core.creatorLifecycle&&h->id==std::uint16_t(Cmd::Texture_PreLoad)){
            // Managed textures become resident when used. A PreLoad hint can
            // block replay even if the producer has not yet published its next batch.
            static const bool keepBusyPreloads=[] {
                const char* value=std::getenv("NORTHLIGHT_PROFILE_KEEP_BUSY_PRELOADS");
                return value&&value[0]=='1'&&!value[1];
            }();
            if(!keepBusyPreloads)return;
        }
        if(h->id==std::uint16_t(Cmd::StateBlock_Capture))preserveStateBlockVertexBinding();
        else if(recordingBlock_&&vertexBacking_.owner&&h->id==std::uint16_t(Cmd::Device_SetStreamSource)){
            const auto* a=reinterpret_cast<const Args_Device_SetStreamSource*>(h+1);
            if(ProxyBase::of(a->pStreamData)==vertexBacking_.owner){
                traceVertexBacking("recorded-binding",vertexBacking_.owner);
                clearVertexBacking();
            }
        }
        Translator tr{core};
        if(dispatchGenerated(h,tr)){
            if(diag_&&tr.succeeded){
                if(h->id==(std::uint16_t)Cmd::StateBlock_Apply)clearTouched();
                else if(!recordingBlock_){
                    switch((Cmd)h->id){
                    case Cmd::Device_SetRenderState:{
                        const auto* a=reinterpret_cast<const Args_Device_SetRenderState*>(h+1);
                        if(unsigned(a->State)<StreamState::kRS){auditRS_[a->State]=a->Value;note(unsigned(a->State));}
                        break;
                    }
                    case Cmd::Device_SetSamplerState:{
                        const auto* a=reinterpret_cast<const Args_Device_SetSamplerState*>(h+1);unsigned idx;
                        if(StreamState::sampIndex(a->Sampler,idx)&&unsigned(a->Type)<StreamState::kSampTypes){auditSamp_[idx][a->Type]=a->Value;note(StreamState::bitSamp(idx,unsigned(a->Type)));}
                        break;
                    }
                    case Cmd::Device_SetTextureStageState:{
                        const auto* a=reinterpret_cast<const Args_Device_SetTextureStageState*>(h+1);
                        if(a->Stage<StreamState::kTSStages&&unsigned(a->Type)<StreamState::kTSTypes){auditTss_[a->Stage][a->Type]=a->Value;note(StreamState::bitTss(a->Stage,unsigned(a->Type)));}
                        break;
                    }
                    default:break;
                    }
                }
            }
            if(h->id==(std::uint16_t)Cmd::Query_Issue){const auto* a=reinterpret_cast<const Args_Query_Issue*>(h+1);
                issueQuery(static_cast<StreamQuery*>(a->self),a->dwIssueFlags,tr.queryIssue);}
            else if(h->id==(std::uint16_t)Cmd::Device_DrawPrimitive||h->id==(std::uint16_t)Cmd::Device_DrawIndexedPrimitive){
                noteSceneDraw();
            }
            return;
        }
        switch((Cmd)h->id){
        case Cmd::Sync:{SyncCall* sc;std::memcpy(&sc,h+1,sizeof sc);
            if(sc->id==Cmd::Device_GetRenderTargetData){auto& args=*static_cast<MethodTraits<Cmd::Device_GetRenderTargetData>::Tuple*>(sc->args);invalidateParticleTexture(ProxyBase::of(std::get<1>(args)));}
            else if(sc->id==Cmd::Device_GetFrontBufferData){auto& args=*static_cast<MethodTraits<Cmd::Device_GetFrontBufferData>::Tuple*>(sc->args);invalidateParticleTexture(ProxyBase::of(std::get<1>(args)));}
            else if(sc->id==Cmd::Surface_ReleaseDC){
                auto& args=*static_cast<MethodTraits<Cmd::Surface_ReleaseDC>::Tuple*>(sc->args);
                invalidateParticleTexture(ProxyBase::of(std::get<0>(args)));
            }
            if(!executeSync(*sc,tr))sc->done.store(2);return;}
        case Cmd::PollEventQuery:{
            const auto& request=*reinterpret_cast<const StreamQuery::PollRequest*>(h+1);
            auto* query=request.query;
            if(!query->beginSeen&&!FAILED(query->issueStatus)&&query->issueSeen==request.generation&&
               query->eventDoneGen.load(std::memory_order_acquire)!=request.generation){
                unsigned char buf[64]={};HRESULT hr=D3DERR_INVALIDCALL;
                if(!query->dead.load()&&query->inner){
                    unsigned calls=0;
                    hr=pollEventQueryBriefly([&]{return static_cast<IDirect3DQuery9*>(query->inner)->GetData(buf,query->dataSize,D3::kGetDataFlush);},nowNs,calls);
                    own(core.q.stats.eventPollBatches);own(core.q.stats.eventPollCalls,calls);
                }
                query->completeEvent(hr,buf);
            }
            query->eventPollQueued.store(false,std::memory_order_release);return;
        }
        case Cmd::Quiesce:{Task* t;std::memcpy(&t,h+1,sizeof t);t->fn(t->arg,core);return;}
        case Cmd::Destroy:{ProxyBase* p;std::memcpy(&p,h+1,sizeof p);destroy(p);return;}
        case Cmd::Derive:derive(*reinterpret_cast<const DeriveArgs*>(h+1));return;
        case Cmd::Snapshot:{GameSnapshot* s;std::memcpy(&s,h+1,sizeof s);activateSnapshot(s);return;}
#ifdef NORTHLIGHT_NATIVE_GX
        case Cmd::LinkedLiquid:std::memcpy(&drawLiquid,h+1,sizeof drawLiquid);return;
#endif
        case Cmd::Present:present(h,false);return;
        case Cmd::SwapPresent:present(h,true);return;
        case Cmd::BeginStateBlock:{
            const HRESULT hr=core.target->BeginStateBlock();
            if(SUCCEEDED(hr))recordingBlock_=true;
            core.replayFailureOnFail(hr);return;
        }
        case Cmd::UnlockBuffer:unlockBuffer(h);return;
        case Cmd::UnlockBufferRef:unlockBufferRef(h);return;
        case Cmd::UnlockRect:case Cmd::UnlockBox:unlockImage(h);return;
        case Cmd::DrawPrimitiveUP:{
            const auto* a=reinterpret_cast<const DrawUPArgs*>(Queue::payload(h));const void* data=a->flat?static_cast<const void*>(a+1):Queue::blockOf(h)->data();
            ++draws_;upIdentity=a->gameVertices;core.target->DrawPrimitiveUP((D3DPRIMITIVETYPE)a->type,a->primCount,data,a->stride);upIdentity=nullptr;return;}
        case Cmd::DrawIndexedPrimitiveUP:{
            const auto* a=reinterpret_cast<const DrawIUPArgs*>(Queue::payload(h));const unsigned char* base=(h->flags&kFlagBlock)?Queue::blockOf(h)->data():reinterpret_cast<const unsigned char*>(a+1);
            ++draws_;upIdentity=a->gameVertices;core.target->DrawIndexedPrimitiveUP((D3DPRIMITIVETYPE)a->type,a->minIndex,a->numVertices,a->primCount,base,(D3DFORMAT)a->indexFormat,base+((a->indexBytes+7u)&~7u),a->stride);upIdentity=nullptr;return;}
        case Cmd::CreateTexture:case Cmd::CreateVolumeTexture:case Cmd::CreateCubeTexture:case Cmd::CreateVertexBuffer:case Cmd::CreateIndexBuffer:
        case Cmd::CreateRenderTarget:case Cmd::CreateDepthStencilSurface:case Cmd::CreateOffscreenPlainSurface:case Cmd::CreateVertexDeclaration:
        case Cmd::CreateVertexShader:case Cmd::CreatePixelShader:case Cmd::CreateQuery:case Cmd::CreateStateBlock:case Cmd::EndStateBlock:{
            const auto* a=reinterpret_cast<const CreateArgs*>(h+1);create(*a,(Cmd)h->id,a+1);return;}
        case Cmd::Nop:return;
        default:add(core.q.stats.replayFailures);return;
        }
    }
    const CommandHeader* openParticlePair(const CommandHeader* head){
        using NorthlightOrderedParticles::Draw;
        using NorthlightOrderedParticles::Window;
        const auto& first=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(head+1);
        if(first.arg0!=D3DPT_TRIANGLELIST||first.startIndex||first.MinVertexIndex)return nullptr;
        const Draw a{first.BaseVertexIndex,first.NumVertices,first.primCount};
        if(!a.quadList())return nullptr;
        const auto* next=core.q.publishedAfter(head);
        if(!next)return nullptr;
        Window window{a,{}};
        if(next->id==unsigned(Cmd::UnlockBuffer)||next->id==unsigned(Cmd::UnlockBufferRef)){
            const bool ref=next->id==unsigned(Cmd::UnlockBufferRef);
            const auto* upload=reinterpret_cast<const UnlockBufferArgs*>(Queue::payload(next));
            const auto* source=reinterpret_cast<const UnlockBufferRefArgs*>(Queue::payload(next));
            const auto* proxy=ref?source->proxy:upload->proxy;
            if(proxy->kind!=Kind::VertexBuffer||!proxy->raw||(ref?source->flags:upload->flags)!=D3::kLockNoOverwrite)
                return nullptr;
            window.uploadBuffer=proxy->raw;
            window.uploadOffset=ref?source->off:upload->off;
            window.uploadBytes=ref?source->size:upload->size;
            next=core.q.publishedAfter(next);
        }
        if(next&&next->id==unsigned(Cmd::Device_SetVertexShaderConstantF)){
            const auto& values=*reinterpret_cast<const Args_Device_SetVertexShaderConstantF*>(next+1);
            if(values.reg_idx>=256||!values.count||values.count>256-values.reg_idx)return nullptr;
            window.firstConstant=values.reg_idx;
            window.constantCount=values.count;
            if(values.data!=kNoPayload)
                window.nextConstants=reinterpret_cast<const float*>(reinterpret_cast<const unsigned char*>(&values)+values.data);
            next=core.q.publishedAfter(next);
        }
        if(next&&next->id==unsigned(Cmd::Device_SetTexture)){
            const auto& texture=*reinterpret_cast<const Args_Device_SetTexture*>(next+1);
            if(texture.Stage>=16)return nullptr;
            window.textureStage=texture.Stage;
            if(texture.Stage==0&&texture.pTexture){
                const auto* proxy=ProxyBase::of(texture.pTexture);
                if(proxy&&proxy->kind==Kind::Texture)window.nextTexture=proxy->raw;
            }
            next=core.q.publishedAfter(next);
        }
        if(!next||(next->flags&kFlagM2Run)||next->id!=head->id)return nullptr;
        const auto& second=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(next+1);
        if(second.arg0!=first.arg0||second.startIndex||second.MinVertexIndex)return nullptr;
        window.second={second.BaseVertexIndex,second.NumVertices,second.primCount};
        return (a.follows(window.second)||(window.nextTexture&&window.second.quadList()))&&particlePair(&window)?next:nullptr;
    }
    // A configured pair callback can be dormant while the material pass owns
    // indexed draws. Its permission is latched on this thread. Stop a group
    // immediately if dispatch switches back to lookahead.
    bool indexedLookahead()const{
        // The paired control must keep direct scalar replay. Packed instance
        // windows are opened only inside the packet, never across its boundary.
        return !packetInstances&&indexedPair&&(!indexedPairAllowed||*indexedPairAllowed);
    }
    // Keep the device mirror held across short runs of published work.
    // Each command still executes and retires individually. Never carry the
    // guard across an express callback, a chunk boundary or a queue wait.
    static bool canGroup(const CommandHeader* h){
        if(!h||(h->flags&(kFlagBlock|kFlagWaitTarget|kFlagM2Run)))return false;
        return drawPacketMember(Cmd(h->id));
    }
    void replayDrawPacket(const CommandHeader* packet,std::uint16_t& lastCmd){
        const auto* p=reinterpret_cast<const unsigned char*>(packet+1);
        const auto* end=reinterpret_cast<const unsigned char*>(packet)+packet->size;
        // A copied particle upload is always first. Map outside the mirror
        // guard and consume its own bytes before replaying any draw state.
        const auto* head=reinterpret_cast<const CommandHeader*>(p);
        if(head->id==unsigned(Cmd::UnlockBuffer)){
            const auto* a=reinterpret_cast<const UnlockBufferArgs*>(head+1);
            assert(!head->flags&&a->inlineData&&sizeof(*head)+sizeof(*a)+a->size<=head->size&&p+head->size<=end);
            writeBuffer(a->proxy,a->off,a->size,a->flags,reinterpret_cast<const unsigned char*>(a+1));
            lastCmd=head->id;
            p+=head->size;
            if(p==end)return;
        }
        if(packetGate){MirrorGuard held(*packetGate);replayDrawBody(p,end,lastCmd);}
        else replayDrawBody(p,end,lastCmd);
    }
    void replayDrawBody(const unsigned char* p,const unsigned char* end,std::uint16_t& lastCmd){
        Translator tr{core};
        // A state block or diagnostic toggle may have arrived after recording.
        // Keep the full command path then. Compact float writes are identical
        // in both paths and have no state-block or diagnostic side effects.
        const bool full=skipping_||recordingBlock_||diag_;
        const bool models=packetInstances&&!full&&indexedPair&&indexedPairAllowed&&*indexedPairAllowed;
        const CommandHeader *tail=nullptr,*declined=nullptr;
        while(p<end){
            const auto* h=reinterpret_cast<const CommandHeader*>(p);
            assert(h->size>=sizeof(*h)&&!(h->size&7)&&h->size<=end-p&&drawPacketMember(Cmd(h->id)));
            const auto cmd=Cmd(h->id);
            if(models&&!tail&&!declined&&cmd==Cmd::Device_DrawIndexedPrimitive){
                // Nested headers belong to a single acquired entry. FIFO
                // lookahead would mistake the next outer packet for a member.
                scanIndexedWindow<true>(h,tail,declined,[&](const CommandHeader* current){
                    const auto* next=reinterpret_cast<const unsigned char*>(current)+current->size;
                    return next<end?reinterpret_cast<const CommandHeader*>(next):nullptr;
                });
            }
            if(h->flags&kDrawRows){
                const unsigned reg=h->flags^kDrawRows,count=(h->size-sizeof(*h))/16;
                assert(reg<256&&count&&count<=256-reg&&!(h->size-sizeof(*h)-count*16));
                assert(cmd==Cmd::Device_SetVertexShaderConstantF||cmd==Cmd::Device_SetPixelShaderConstantF);
                auto* d=kDirectReplay?tr.ext():nullptr;
                if(d)tr.direct();else d=tr.device();
                auto* data=reinterpret_cast<const float*>(h+1);
                tr.result(cmd,cmd==Cmd::Device_SetVertexShaderConstantF?
                    d->SetVertexShaderConstantF(reg,data,count):d->SetPixelShaderConstantF(reg,data,count));
            }else if(full)execute(h);
            else{
                const bool sent=dispatchGenerated(h,tr);
                assert(sent);(void)sent;
                if(cmd==Cmd::Device_DrawIndexedPrimitive)noteSceneDraw();
            }
            if(h==tail){indexedPair(false,false,false);tail=nullptr;}
            if(h==declined)declined=nullptr;
            lastCmd=h->id;
            p+=h->size;
        }
        assert(!tail&&!declined);
    }
    // Each draw still passes through the camera, caster and material hooks.
    // Only the backend may collapse identical geometry, after its independent
    // palette, shader, stencil and source checks. Never span a queue boundary.
    void replayM2(const CommandHeader* h){
        using Draw=M2Batch::Draw;
        bool paired=false;
        if(!skipping_&&indexedPair&&(h->flags&kFlagBatchAlpha)&&h->size>=sizeof(*h)+2*sizeof(Draw)){
            const auto& first=*reinterpret_cast<const Draw*>(h+1);
            bool same=true,mixed=false;
            unsigned n=0;
            M2Batch::visit(h,[&](const Draw& a){
                ++n;same&=!std::memcmp(&a,&first,sizeof a);
            },[&](unsigned reg,const float*,unsigned){mixed|=reg<31;});
            if(same&&n>=2)paired=indexedPair(true,mixed,false);
        }
        Translator tr{core};
        NorthlightM2Draw::Scope native(nullptr);
        NorthlightAdtBounds::Scope terrain(nullptr);
        auto* device=tr.device();
        M2Batch::visit(h,[&](const Draw& a){
            if(skipping_){own(core.q.stats.skippedCommands);return;}
            tr.result(Cmd::Device_DrawIndexedPrimitive,device->DrawIndexedPrimitive(
                a.arg0,a.BaseVertexIndex,a.MinVertexIndex,a.NumVertices,a.startIndex,a.primCount));
            noteSceneDraw();
        },[&](unsigned reg,const float* data,unsigned count){
            auto* target=device;
            if constexpr(kDirectReplay)if(auto* e=tr.ext()){target=e;tr.direct();}
            tr.result(Cmd::Device_SetVertexShaderConstantF,target->SetVertexShaderConstantF(reg,data,count));
        });
        if(paired)indexedPair(false,false,false);
    }
    void openIndexedWindow(const CommandHeader* h,const CommandHeader*& indexedTail,const CommandHeader*& declinedTail){
        scanIndexedWindow<false>(h,indexedTail,declinedTail,[this](const CommandHeader* c){return core.q.publishedAfter(c);});
    }
    template<bool Packed,class Next>
    void scanIndexedWindow(const CommandHeader* h,const CommandHeader*& indexedTail,
                           const CommandHeader*& declinedTail,Next followingCommand){
        const auto id=h->id;
        const auto& draw=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(h+1);
        if(draw.arg0==D3DPT_TRIANGLELIST){
            const auto* tail=h;
            bool mixedConstants=false,joinRanges=false;
            unsigned instances=1;
            for(;instances<32;++instances){
                const auto* next=followingCommand(tail);
                bool mixedGap=false;
                const bool noStateCommands=next&&next->id==id;
                while(!joinRanges&&next&&next->id==(unsigned)Cmd::Device_SetVertexShaderConstantF){
                    if constexpr(Packed){
                        if(next->flags&kDrawRows){
                            mixedGap|=(next->flags^kDrawRows)<31;
                            next=followingCommand(next);
                            continue;
                        }
                    }
                    const auto& constants=*reinterpret_cast<const Args_Device_SetVertexShaderConstantF*>(next+1);
                    if(constants.reg_idx>=256||!constants.count||constants.count>256-constants.reg_idx)break;
                    mixedGap|=constants.reg_idx<31;
                    next=followingCommand(next);
                }
                if(!next||(next->flags&kFlagM2Run)||next->id!=id)break;
                const auto& following=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(next+1);
                if(draw.arg0!=following.arg0||draw.BaseVertexIndex!=following.BaseVertexIndex)break;
                const bool sameRange=draw.MinVertexIndex==following.MinVertexIndex&&draw.NumVertices==following.NumVertices&&
                    draw.startIndex==following.startIndex&&draw.primCount==following.primCount;
                if(!Packed&&indexedRanges&&instances==1&&!sameRange&&noStateCommands){
                    // A packed index buffer needs a bind and a restore.
                    // Two adjacent ranges can instead keep the game's buffer.
                    const bool contiguous=std::uint64_t(draw.startIndex)+3ull*draw.primCount==following.startIndex;
                    const auto* third=followingCommand(next);
                    if(contiguous)joinRanges=true;
                    else if(third&&!(third->flags&kFlagM2Run)&&third->id==id){
                        const auto& thirdDraw=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(third+1);
                        joinRanges=thirdDraw.arg0==draw.arg0&&thirdDraw.BaseVertexIndex==draw.BaseVertexIndex;
                    }
                }
                if(!joinRanges&&!sameRange)break;
                tail=next;mixedConstants|=mixedGap;
            }
            if(tail!=h){
                // A rejected constant-only window still executes normally.
                // Avoid scanning each suffix again for opaque MRT draws.
                // Short material runs rarely amortize palette setup and restore.
                // Keep unrelated indexed replay modes at their original threshold.
                if(Packed?instances<6:(groupModels&&*groupModels&&instances<4))declinedTail=tail;
                else if(indexedPair(true,mixedConstants,joinRanges))indexedTail=tail;
                else declinedTail=tail;
            }
        }
    }
    template<bool Models=false> void replayGroup(const CommandHeader* h,std::uint16_t& lastCmd){
        auto& q=core.q;
        MirrorGuard held(*packetGate);
        // Keep ordinary state commands on the grouped fast path. Open a
        // physical window only for published draws with the same range.
        const CommandHeader *tail=nullptr,*declined=nullptr;
        for(unsigned n=1;;++n){
            if constexpr(Models){
                if(!tail&&!declined&&h->id==unsigned(Cmd::Device_DrawIndexedPrimitive))
                    openIndexedWindow(h,tail,declined);
            }
            // Only generated draw/state commands with no resource write,
            // state-block, query or diagnostic work are admitted here.
            Translator tr{core};
            const bool dispatched=dispatchGenerated(h,tr);
            assert(dispatched);
            if(!dispatched){
                if constexpr(Models)if(tail){indexedPair(false,false,false);tail=nullptr;}
                execute(h);lastCmd=h->id;q.retire(h);break;
            }
            lastCmd=h->id;
            if(lastCmd==unsigned(Cmd::Device_DrawIndexedPrimitive))noteSceneDraw();
            if constexpr(Models){
                if(h==tail){indexedPair(false,false,false);tail=nullptr;}
                if(h==declined)declined=nullptr;
            }
            const auto* more=(n<24||(Models&&tail))&&tr.succeeded&&held.elided()&&!packetGate->foreignActive.load(std::memory_order_relaxed)?
                q.publishedAfter(h):nullptr;
            q.retire(h);
            if(!canGroup(more)||q.expressDue()||(Models?!indexedLookahead():indexedLookahead()))break;
            h=more;
        }
        if constexpr(Models)if(tail)indexedPair(false,false,false);
    }
    void loop(){
        Queue& q=core.q;
        const bool trace=log&&traceD3D9Queue();
        const auto reportSlow=[&](const char* command,std::uint64_t started,std::uint64_t ended){
            if(ended-started<2'000'000)return;
            char line[256];
            std::snprintf(line,sizeof line,"D3D9 QUEUE replay command=%s frame=%llu startNs=%llu endNs=%llu wallMs=%.4f",
                command,(unsigned long long)core.framesReplayed.load(std::memory_order_relaxed),
                (unsigned long long)started,(unsigned long long)ended,double(ended-started)/1e6);
            log(line);
        };
        const CommandHeader* indexedTail=nullptr;
        const CommandHeader* declinedTail=nullptr;
        const CommandHeader* particleTail=nullptr;
        const auto endPair=[&]{
#ifdef NORTHLIGHT_PROFILE_BUILD
            if(mrtRuns_.sampled)mrtRuns_.gap|=NorthlightMrtRuns::Publication;
#endif
            declinedTail=nullptr;
            if(indexedTail){indexedPair(false,false,false);indexedTail=nullptr;}
            if(particleTail){particlePair(nullptr);particleTail=nullptr;}
        };
        std::uint16_t lastCmd=kExpressIdle;   // the id of the last command executed (an express readback records what it waited behind), kExpressIdle after an idle wait
        std::uint16_t lastIdleCmd=kExpressIdle;
        const auto idleCommand=[](const CommandHeader* header){
            if(header->id!=std::uint16_t(Cmd::Quiesce))return header->id;
            Task* task;
            std::memcpy(&task,header+1,sizeof task);
            return std::uint16_t(task->diagnosticLabel);
        };
        for(;;){
            const CommandHeader* h=q.next(false);
            if(!h){
                endPair();
                const auto before=lastIdleCmd;
                lastCmd=kExpressIdle;
                lastIdleCmd=kExpressIdle;
                q.serveExpress(lastCmd);
                // Pending queries keep the original 1 ms wait; publication wakes
                // either path. Profiling reuses this wait's existing clock pair.
                const bool profile=idleTracking_&&diag_;
                const bool timedWait=!pending_.empty();if(timedWait)pollQueries();
                if(profile){
                    const auto first=idlePoint();const auto t0=nowNs();const auto cpu=idleProfile_.open()?IdleCpuSample{}:producerCpuSample();h=timedWait?q.nextTimed(1):q.next(true);
                    const auto waitEnd=nowNs();own(idleNs,waitEnd-t0);const auto last=idlePoint();
                    idleProfile_.wait(t0,waitEnd,first,last,before,cpu);if(h)finishIdle(waitEnd,last,idleCommand(h));
                    else if(stopNow_.load()){finishIdle(waitEnd,last,kExpressIdle,true);logIdleGaps();return;}
                }else{const auto t0=nowNs();h=timedWait?q.nextTimed(1):q.next(true);own(idleNs,nowNs()-t0);}
                if(!h){if(stopNow_.load())return;continue;}
            }
            else if(idleTracking_&&diag_&&idleProfile_.open())finishIdle(nowNs(),idlePoint(),idleCommand(h));
            // The batch that published this command has already been acquired.
            // A future END cannot pass an earlier posted query task.
            const auto expressStart=trace?nowNs():0;
            q.serveExpress(lastCmd,endPair);
            if(trace)reportSlow("Express",expressStart,nowNs());
            if(h->id==(std::uint16_t)Cmd::Stop){q.retire(h);if(idleTracking_)logIdleGaps();return;}
            if(!frameOpen_)beginFrame();   // 0.3.200 (frame skip)
            const unsigned id=h->id;bool stateOnly=false;
            if(id==unsigned(Cmd::DrawPacket)){
                assert(!indexedTail&&!declinedTail&&!particleTail);
                replayDrawPacket(h,lastCmd);
                lastIdleCmd=lastCmd;
                q.retire(h);
                continue;
            }
            if(h->flags&kFlagM2Run){
                assert(!indexedTail&&!declinedTail&&!particleTail);
                if(packetGate){MirrorGuard held(*packetGate);replayM2(h);}
                else replayM2(h);
                lastCmd=lastIdleCmd=h->id;
                q.retire(h);
                continue;
            }
            if(packetGate&&!diag_&&!replayProfile_.enabled&&!trace&&!skipping_&&!recordingBlock_&&
#ifdef NORTHLIGHT_PROFILE_BUILD
               !mrtRuns_.sampled&&
#endif
               !indexedTail&&!declinedTail&&!particlePair&&(!indexedLookahead()||(groupModels&&*groupModels))&&
               canGroup(h)&&packetGate->exclusive.load(std::memory_order_relaxed)){
                if(indexedLookahead())replayGroup<true>(h,lastCmd);
                else replayGroup(h,lastCmd);
                continue;
            }
            if(particlePair&&!indexedTail&&!particleTail&&!skipping_&&id==(unsigned)Cmd::Device_DrawIndexedPrimitive)
                particleTail=openParticlePair(h);
            if(!indexedTail&&!declinedTail&&!particleTail&&!skipping_&&id==(unsigned)Cmd::Device_DrawIndexedPrimitive&&
               indexedLookahead()){
                openIndexedWindow(h,indexedTail,declinedTail);
            }
            if(replayProfile_.enabled)switch(Cmd(id)){
                case Cmd::Device_SetTexture:case Cmd::Device_SetTextureStageState:case Cmd::Device_SetSamplerState:
                case Cmd::Device_SetRenderState:case Cmd::Device_SetVertexShader:case Cmd::Device_SetPixelShader:
                case Cmd::Device_SetVertexShaderConstantF:case Cmd::Device_SetPixelShaderConstantF:
                case Cmd::Device_SetStreamSource:case Cmd::Device_SetIndices:case Cmd::Device_SetFVF:
                case Cmd::Device_SetVertexDeclaration:stateOnly=true;break;
                default:break;
            }
            const bool timed=replayProfile_.sample(id,stateOnly);
            const auto started=(timed||trace)?nowNs():0;
            const auto label=trace?idleCommand(h):id;
#ifdef NORTHLIGHT_PROFILE_BUILD
            if(timed&&id==(unsigned)Cmd::Device_DrawIndexedPrimitive)sampledIndexedReplay=&replayProfile_;
            if(mrtRuns_.sampled)recordMrtCommand(h);else
#endif
            execute(h);
#ifdef NORTHLIGHT_PROFILE_BUILD
            sampledIndexedReplay=nullptr;
#endif
            if(h==declinedTail)declinedTail=nullptr;
            if(h==indexedTail||h==particleTail)endPair();
            if(timed||trace){
                const auto ended=nowNs();
                if(timed)replayProfile_.record(id,ended>=started?ended-started:0);
                if(trace)reportSlow(cmdName((Cmd)label),started,ended);
            }
            lastCmd=h->id;
            if(idleTracking_&&diag_)lastIdleCmd=idleCommand(h);
            q.retire(h);
            if(id==(unsigned)Cmd::Present||id==(unsigned)Cmd::SwapPresent)logReplayProfile();
        }
    }
public:
#if (defined(_WIN64) || defined(NORTHLIGHT_NATIVE_GX)) && !defined(NORTHLIGHT_REPLAY_STAND)
    // Replay owner only. Device Reset and Present end the snapshot's frame.
    void clearFrameSnapshot(){activateSnapshot(nullptr);}
#endif
    // Replay thread only, inside a SyncCreate task (memory pressure, shared handles): the same create the queue would run.
    HRESULT createNow(const CreateArgs& a,Cmd id,const void* extra){return create(a,id,extra);}
    // Release the extra DEFAULT-pool buffer on the owner thread before Reset or teardown.
    void clearVertexBacking(){
        if(vertexBacking_.retired)vertexBacking_.retired->Release();
        if(vertexBacking_.spare)vertexBacking_.spare->Release();
        vertexBacking_={};
    }
    // The old audit no longer describes the device after Reset.
    void resetAudit(HRESULT hr){if(SUCCEEDED(hr))recordingBlock_=false;clearTouched();}
};
}
