#pragma once
// 0.3.192 (CS): StreamDevice, the IDirect3DDevice9 the game sees while the command stream runs. Game thread only:
// every call is recorded (record/state), answered from StreamState or the creation arguments (get/local), or made
// synchronously (sync). The replay thread executes the queue against the Target (the unchanged Device). The generated
// NORTHLIGHT_STREAM_DEVICE_METHODS cover every method of those classes; the `custom` ones are written below.
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include "replay_thread.h"
#include "game_snapshot.h"
#include "shader_tags.h"
#include "native_shadow_control_windows.h"
#include "native_view_distance.h"
#include "m2_draw_12340.h"
#if defined(_WIN32) && defined(__i386__)
#include "particle_head_mode.h"
#include "particle_group_mode.h"
#include "m2_light_mode.h"
#endif
#include "world_batch_12340.h"
#include "replay_constants.h"
#include "dxvk_legacy_target.h"

// Redundant-state filtering (a repeated Set of the value the game last set is not recorded) can be compiled out for the tests that need
// the exact backend trace: -DNORTHLIGHT_STREAM_FILTER=0.
#ifndef NORTHLIGHT_STREAM_FILTER
#define NORTHLIGHT_STREAM_FILTER 1
#endif

namespace NorthlightStream {
constexpr bool kFilterRedundantState=NORTHLIGHT_STREAM_FILTER!=0;
// The stream the process runs, for the opaque-pointer hook (celestial identities the game stored in its own memory).
inline std::atomic<StreamCore*> activeCore{nullptr};
inline std::uintptr_t activeTextureIdentity(const void* proxy){
#ifdef NORTHLIGHT_REPLAY_STAND
    // Recorded pointers require the snapshot's generation-checked aliases.
    (void)proxy;return 0;
#else
    auto* c=activeCore.load(std::memory_order_acquire);
    return c?c->reg.textureIdentity(proxy):0;
#endif
}
#ifdef NORTHLIGHT_REPLAY_STAND
inline bool captureTextureAliasGeneration(std::uintptr_t pointer,std::uint64_t& generation){
    auto* context=StandInputs::currentContext();auto* core=activeCore.load(std::memory_order_acquire);
    return context&&context->valid()&&core&&core->reg.textureGeneration(reinterpret_cast<const void*>(pointer),generation);
}
inline const void* innerOfActive(const void* p){
    if(!p)return nullptr;
    auto* context=StandInputs::currentContext();auto* core=activeCore.load(std::memory_order_acquire);
    if(context&&context->valid()&&core&&activeSnapshot&&activeSnapshot->mode==GameSnapshot::Mode::Playing){
        const auto& table=activeSnapshot->textureAliases();
        if(table.sealed&&table.count<=GameSnapshot::MaxTextureAliases)for(unsigned i=0;i<table.count;++i){
            const auto& alias=table.entries[i];if(alias.oldId!=reinterpret_cast<std::uintptr_t>(p))continue;
            if(const auto* inner=core->reg.textureInner(reinterpret_cast<const void*>(std::uintptr_t(alias.proxy)),alias.generation))return inner;
            break;
        }
    }
    if(context)context->missing();return nullptr;
}
#else
inline const void* innerOfActive(const void* p){StreamCore* c=activeCore.load(std::memory_order_acquire);return c?c->reg.innerOf(p):p;}
#endif

// The Win32 calls DXVK's hardware cursor makes (d3d9_cursor.cpp), behind function pointers so the host tests can observe them. Plain Win32 on
// the calling thread's input queue: the stream does them on the GAME thread, at the call, exactly as DXVK would on the direct path.
struct CursorApi {
    BOOL (*getPos)(POINT*)=nullptr;BOOL (*setPos)(int,int)=nullptr;
    void* (*create)(UINT hotX,UINT hotY,const unsigned char* bgra32x32)=nullptr;   // CreateBitmap mask + colour, CreateIconIndirect, DeleteObject x2
    void (*destroy)(void*)=nullptr;void (*set)(void*)=nullptr;                     // DestroyCursor, ::SetCursor
#ifdef _WIN32
    static CursorApi native(){
        CursorApi a;
        a.getPos=[](POINT* p){return ::GetCursorPos(p);};a.setPos=[](int x,int y){return ::SetCursorPos(x,y);};
        a.create=[](UINT hx,UINT hy,const unsigned char* bits)->void*{
            // gdi32 is resolved at run time: the DLL links user32 only, and the game process has gdi32 loaded anyway.
            using CreateBitmapFn=HBITMAP(WINAPI*)(int,int,UINT,UINT,const void*);using DeleteObjectFn=BOOL(WINAPI*)(HGDIOBJ);
            static const HMODULE gdi=::LoadLibraryW(L"gdi32.dll");
            static const auto createBitmap=gdi?reinterpret_cast<CreateBitmapFn>(reinterpret_cast<void*>(::GetProcAddress(gdi,"CreateBitmap"))):nullptr;
            static const auto deleteObject=gdi?reinterpret_cast<DeleteObjectFn>(reinterpret_cast<void*>(::GetProcAddress(gdi,"DeleteObject"))):nullptr;
            if(!createBitmap||!deleteObject)return nullptr;
            DWORD mask[32];std::memset(mask,~0,sizeof mask);ICONINFO info={};info.fIcon=FALSE;info.xHotspot=hx;info.yHotspot=hy;
            info.hbmMask=createBitmap(32,32,1,1,mask);info.hbmColor=createBitmap(32,32,1,32,bits);
            HCURSOR h=::CreateIconIndirect(&info);deleteObject(info.hbmMask);deleteObject(info.hbmColor);return h;};
        a.destroy=[](void* h){::DestroyCursor(static_cast<HCURSOR>(h));};a.set=[](void* h){::SetCursor(static_cast<HCURSOR>(h));};
        return a;
    }
#else
    static CursorApi native(){CursorApi a;a.getPos=[](POINT*){return BOOL(0);};a.setPos=[](int,int){return BOOL(0);};a.create=[](UINT,UINT,const unsigned char*)->void*{return nullptr;};a.destroy=[](void*){};a.set=[](void*){};return a;}
#endif
};

class StreamDevice final:public IDirect3DDevice9 {
public:
    // Opt-in capture transport only. The owner outlives this device; the
    // noexcept callback must copy before returning and must not wait or do IO.
    using SnapshotCompleted=void(*)(void*,const GameSnapshot&,std::uintptr_t,std::uint64_t,std::uint32_t,std::uint32_t) noexcept;
    // Separate explicit trace observation: an external recorder may serialize
    // here. This is outside the allocation/IO/wait-free completion contract.
    using SnapshotObserved=SnapshotCompleted;
    struct Options {
#if defined(_WIN32) && !defined(_WIN64)
        NorthlightLegacyTarget legacyTarget;
#endif
#ifdef NORTHLIGHT_WATER
        std::function<WaterHostFrameRef(const D3DVIEWPORT9&)> captureWater;
#ifdef _WIN64
        std::function<std::shared_ptr<const NorthlightTideglassX64::Inputs>()> captureWater64;
#endif
#endif
#ifdef NORTHLIGHT_NATIVE_GX
        bool exFactory=false;
#endif
        bool creatorLifecycle=false;
        // Owner-affine extension resources must bracket a creator-thread Reset
        // on replay. The callback also runs after a failed Reset.
        std::function<void()> beforeCreatorReset;
        std::function<void(HRESULT)> afterCreatorReset;
        std::function<void()> beforeCreatorRelease;
        bool (*canReserveVertex)(UINT)=nullptr;
        bool (*prepareVertexReuse)(IDirect3DVertexBuffer9*,UINT,UINT,DWORD)=nullptr;
        std::size_t budget=BudgetBytes;
        bool (*capture)(GameSnapshot&,Trigger,std::uint64_t)=nullptr;   // game_snapshot.h capture() in the DLL; null = no snapshots
        SnapshotCompleted snapshotCompleted=nullptr;void* snapshotSink=nullptr;
        SnapshotObserved snapshotObserved=nullptr;
        std::function<void()> threadStart;                              // runs on the replay thread first (owner handoff)
        std::function<void(const char*)> log;
        std::function<bool(bool,bool,bool)> indexedPair;
        const bool* indexedPairAllowed=nullptr;
        std::function<bool(const NorthlightOrderedParticles::Window*)> particlePair;
        bool indexedRanges=false;
        bool quadUploads=false;
        MirrorGate* packetGate=nullptr;
        bool allowDrawPackets=false;
        const bool* groupModels=nullptr;
        void (*queryCaller)(std::uint64_t,void*,void*)=nullptr;
        // Direct replay: the ExtensionDevice (same real device and mirror as the Device) and the resolver of a Device-level object to the backend
        // object the Device would unwrap it to (null: not provably a pure unwrap). Both null / directReplay off: everything goes through the Device.
        IDirect3DDevice9* extension=nullptr;std::function<IUnknown*(IUnknown*,unsigned)> rawOf;bool directReplay=true;
        const CursorApi* cursorApi=nullptr;                             // null: the real Win32 calls
        bool filterRedundant=true;                                      // see redundant(); off: every Set is recorded
        DWORD (*readBackLock)()=nullptr;                                // NorthlightUpload::readBackLock in the DLL: READONLY, plus NOOVERWRITE on DXVK >= 3
        bool (*allowSurfaceLock)(std::uint64_t)=nullptr;
        bool (*diagnostics)()=nullptr;                                  // NorthlightDiagnostics::enabled in the DLL
        bool (*idleProfiling)()=nullptr;                                // RenderProfile, latched before start
        const char* (*callerModule)(void* address)=nullptr;             // 0.3.204 (task 21): "module+0xoffset" of a TestCooperativeLevel caller's return address (Windows only); null = no caller line. 0.3.206 (task 31): also names a texture lock's caller in the TEXREADBACK lines
        // 0.3.200 (pipeline): StreamFramesAhead (clamped to 1..kMaxFramesAhead): Present waits for the Present this many frames back; the snapshot pool follows
        // (SnapshotPool::capFor). 1 = the 0.3.199 pacing. The queue budget is `budget` (the DLL passes budgetForFramesAhead).
        unsigned framesAhead=1;
        // 0.3.200 (frame skip): StreamFrameSkip. 1: a replay two complete frames behind replays the older one without its draws and real Present (Replayer::beginFrame);
        // 0 (the default here, so every test keeps its exact trace): every frame is drawn, as before.
        unsigned frameSkip=0;
        // StreamOcclusionLocal (default on): GetData(FLUSH) on an occlusion query answers the latest polled result without a sync (StreamQuery::GetData); false = every FLUSH is a SyncGetData as before.
        bool occlusionLocal=true;
    };
    // Builds the stream around `target` (the Device). On success the replay thread owns the target; on failure nothing
    // was handed over (nullptr, reason filled) and the caller keeps using the target directly.
    static StreamDevice* make(IDirect3DDevice9* target,IDirect3D9* parent,const D3DPRESENT_PARAMETERS* pp,Options opt,const char** reason){
        std::unique_ptr<StreamDevice> d;
        try{d.reset(new StreamDevice(target,parent,pp,std::move(opt)));}catch(...){
#ifdef NORTHLIGHT_REPLAY_STAND
            if(auto* context=StandInputs::currentContext())context->reject();
#endif
            if(reason)*reason="allocation";return nullptr;}
        // Any failure from here: the Target's implicit objects (back buffers, depth buffer, swap chain) are released on the replay thread
        // before it stops (no Destroy commands into a queue nobody replays), the proxies are deleted, and the owner callback runs again on
        // this thread so the Device's gate names a live thread, not the joined replay thread.
        auto fail=[&](const char* why)->StreamDevice*{
            if(reason)*reason=why;
            const bool ran=d->replayer.running();
            if(ran){runTask(d->core,[](StreamCore& c){c.reg.releaseInners();},Cmd::SyncInit);d->replayer.stop();}
            d->abandon();if(ran&&d->restoreOwner)d->restoreOwner();
#ifdef NORTHLIGHT_REPLAY_STAND
            if(auto* context=StandInputs::currentContext())context->reject();
#endif
            return nullptr;};
        if(!d->replayer.start())return fail("thread");
        bool ok=false;
        const bool ran=runTask(d->core,[&](StreamCore& c){
            D3DDEVICE_CREATION_PARAMETERS cp{};c.target->GetCreationParameters(&cp);d->creation=cp;c.target->GetDeviceCaps(&d->caps);
            c.availableTextureMem.store(c.target->GetAvailableTextureMem());
            IDirect3DSwapChain9* sc=nullptr;
            if(SUCCEEDED(c.target->GetSwapChain(0,&sc))&&sc){c.reg.bindInner(d->sc0,sc);sc->GetPresentParameters(&d->sc0->pp);d->pp=d->sc0->pp;d->ensureBackBuffers(c);}
            else d->sc0->dead.store(true);
            d->st.loadDefaults(c.target);ok=!d->sc0->dead.load();},Cmd::SyncInit);
        if(!ran||!ok)return fail("init");
        gameTid.store(Replayer::currentTid());activeCore.store(&d->core,std::memory_order_release);innerOf=&innerOfActive;
#ifdef NORTHLIGHT_REPLAY_STAND
        StandInputs::textureAliasGeneration=&captureTextureAliasGeneration;
#endif
        return d.release();
    }
    ~StreamDevice(){
#ifdef NORTHLIGHT_M2_PRODUCER
        if(NorthlightModelGroup::available&&NorthlightModelGroup::state.device==this)
            NorthlightModelGroup::state.clear();
#endif
    }

    NORTHLIGHT_STREAM_DEVICE_METHODS

    // ---- hooks the generated bodies call ----
    Queue& streamQueue(){return core.q;}
    CallScope callScope(std::uint16_t id){return CallScope(core,id);}   // 0.3.204 (task 21): sampled recording timer, see CallScope
    template<Cmd C,class... A> void observe(CmdTag<C>,A&&...){}
    template<Cmd C,class... A> typename MethodTraits<C>::Ret syncCall(CmdTag<C> t,A... a){noteSync(t,a...);return runSync(streamQueue(),t,a...);}
    template<Cmd C,class... A> typename MethodTraits<C>::Ret syncGet(CmdTag<C> t,A... a){own(core.q.stats.stateSynced);return runSync(streamQueue(),t,a...);}
    // 0.3.204 (task 21): the synchronous TestCooperativeLevel (device not D3D_OK yet). A task, so the replay thread stays the only writer of coopState (a game-side store could
    // overwrite the result of a Present replayed from a pumped wait); census name, syncCalls and the nested fallback as runSync.
    // D3D9 ties Reset and cooperative-level queries to the CreateDevice thread.
    // Let replay release and reacquire its references on either side of that call.
    template<class Replay,class Middle>
    bool lifecycleTask(Cmd label,Replay replay,Middle middle,bool cooperativeCheck=false){
        if(!core.creatorLifecycle)return runTask(core,[&](StreamCore& c){replay(c,middle);},label);
        if(inPumpedWait||std::this_thread::get_id()!=gameThread)return false;
        Event parked,resume;
        if(!parked.valid()||!resume.valid())return false;
        auto worker=[&](StreamCore& c){
            replay(c,[&]{
                parked.set();
                while(!resume.waitPumped().signaled){}
                if(restoreOwner)restoreOwner();
            });
        };
        bool completed=false;
        const auto caller=[&]{
            while(!parked.waitPumped().signaled){}
            try{
                if(restoreOwner)restoreOwner();
                middle();
                completed=true;
            }catch(...){}
            resume.set();
        };
        if(cooperativeCheck){
            // Present can change the cooperative state. Work recorded since
            // the last published Present need not finish before this query.
            const auto priorPresent=core.frameNo?presentHist[(core.frameNo-1)%framesAhead_].seq:0;
            auto replayAtBoundary=[&]{worker(core);};
            struct Work {decltype(replayAtBoundary)& replay;decltype(caller)& onCaller;};
            Work work{replayAtBoundary,caller};
            own(core.q.stats.census[(std::size_t)label]);own(core.q.stats.syncCalls);
            core.q.runExpress([](void* p){static_cast<Work*>(p)->replay();},&work,nullptr,ExpressKind::Lifecycle,
                              nullptr,priorPresent,[](void* p){static_cast<Work*>(p)->onCaller();},cmdName(label));
        }else{
            Task task{[](void* fn,StreamCore& c){(*static_cast<decltype(worker)*>(fn))(c);},&worker,label};
            const auto seq=queueTask(core,task);
            core.q.publish();
            caller();
            core.q.waitReplayed(seq,WaitKind::Sync,cmdName(label));
        }
        return completed;
    }
    HRESULT syncGet(CmdTag<Cmd::Device_TestCooperativeLevel>){
        own(core.q.stats.stateSynced);HRESULT hr=D3DERR_INVALIDCALL;
        if(inPumpedWait)own(core.q.stats.census[(std::size_t)Cmd::Device_TestCooperativeLevel]);   // runTask counts nestedSyncs; runSync also counted the census
        const bool trace=callerLog&&traceD3D9Queue();
        const auto start=trace?nowNs():0;
        std::uint64_t driverStart=0,driverEnd=0;
        const bool ran=lifecycleTask(Cmd::Device_TestCooperativeLevel,
            [&](StreamCore& c,auto query){query();c.coopState.store(hr);},
            [&]{
                PumpScope nested;
                if(trace)driverStart=nowNs();
                hr=core.target->TestCooperativeLevel();
                if(trace)driverEnd=nowNs();
            },true);
        if(trace&&ran){
            const auto end=nowNs();
            if(end-start>=2'000'000){
                char line[320];
                std::snprintf(line,sizeof line,"D3D9 QUEUE producer command=TestCooperativeLevel frame=%llu startNs=%llu endNs=%llu beforeMs=%.4f driverMs=%.4f afterMs=%.4f status=0x%08lx",
                    (unsigned long long)core.frameNo,(unsigned long long)start,(unsigned long long)end,
                    double(driverStart-start)/1e6,double(driverEnd-driverStart)/1e6,double(end-driverEnd)/1e6,(unsigned long)hr);
                callerLog(line);
            }
        }
        return ran?hr:D3DERR_INVALIDCALL;}


    // ---- redundant-state filtering ----
    // A repeated Set of the value the game last SET is not recorded (and not observed): D3D9 treats it as a no-op. Filtered only when the
    // slot is known AND its value came from a game Set (never from the defaults batch or a Get), the call is not between Begin/EndStateBlock,
    // and the value is bit-identical. Never filtered: SetRenderTarget, SetDepthStencilSurface, SetViewport, SetLight, draws, and the vendor
    // trigger states D3DRS_POINTSIZE (154) and D3DRS_ADAPTIVETESS_Y (181), whose every Set acts.
    //
    // SAFETY AUDIT. Filtering is correct only while the real device state equals StreamState at every point where the game could Set, i.e.
    // while Northlight's own work on the replay thread leaves no state changed. Audited (0.3.192):
    //  * every multi-state mod pass runs inside a SavedState scope (D3DSBT_ALL block captured at entry and Applied at exit, plus the render
    //    targets, depth buffer and viewport restored explicitly): resolveDepth (renderer.cpp, RESZ and its dummy draw), renderEffects (AO,
    //    composite, sky discs, glare, veil), the static/terrain shadow pass (world_renderer.h shadow render), celestial_disc_renderer,
    //    water_renderer, world_replay_probe. replay_draw_state.h (model replay), world_point_rendering.inl, static_shadow_draw_state.h and
    //    RestoreFrequency (static_shadow_gpu.h) are only called inside those scopes.
    //  * terrainShadowDraw swaps the pixel shader around one draw and sets the original back at once (renderer.cpp:669).
    //  * Device::SetStreamSource forwards the game's call; the remaining ext->Set* sites are the passes above.
    //  * The WoW engine itself caches state and only sets changes, so the mod already has to restore everything for the direct path.
    // In the default configuration (Diagnostics=0) filter correctness rests on this SavedState audit alone: the sync-only audit below runs only
    // with Diagnostics=1 (replay_thread.h, at Present).
    // Safety net: the Diagnostics audit at Present compares the last game-set render/sampler/stage values with the Target; a mismatch sets the
    // slot's sync-only bit, and a sync-only slot is never filtered. Anything that changes device state behind the stream's back must either
    // run inside a SavedState scope or call core.replayFailure.store(true) (which drops every fromSet bit through invalidate()).
    // 0.3.192 (CS): a replay failure (a setter the Target rejected) leaves the real device state unknown: the flag is consumed where filtering is
    // decided (one relaxed load per Set), not only at a Get, so a game that never Gets still records the next identical Set. Present consumes it too.
    void takeReplayFailure(){if(core.replayFailure.load(std::memory_order_relaxed)&&core.replayFailure.exchange(false)){st.invalidate();add(core.q.stats.replayFailures);}}
    bool filterOn(){takeReplayFailure();return kFilterRedundantState&&filter&&!recording;}
    bool filtered(){own(core.q.stats.filteredCalls);return true;}
    template<Cmd C,class... A> bool redundant(CmdTag<C>,A&&...){return false;}
    bool redundant(CmdTag<Cmd::Device_SetRenderState>,D3DRENDERSTATETYPE s,DWORD v){
        if(!filterOn()||unsigned(s)>=StreamState::kRS||s==154||s==181)return false;const auto& x=st.rs[s];
        return x.known&&x.fromSet&&x.v==v&&!syncOnly(StreamState::bitRS(unsigned(s)))&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetSamplerState>,DWORD s,D3DSAMPLERSTATETYPE t,DWORD v){
        unsigned idx;if(!filterOn()||!StreamState::sampIndex(s,idx)||unsigned(t)>=StreamState::kSampTypes)return false;const auto& x=st.samp[idx][t];
        return x.known&&x.fromSet&&x.v==v&&!syncOnly(StreamState::bitSamp(idx,unsigned(t)))&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetTextureStageState>,DWORD s,D3DTEXTURESTAGESTATETYPE t,DWORD v){
        if(!filterOn()||s>=StreamState::kTSStages||unsigned(t)>=StreamState::kTSTypes)return false;const auto& x=st.tss[s][t];
        return x.known&&x.fromSet&&x.v==v&&!syncOnly(StreamState::bitTss(s,unsigned(t)))&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetTexture>,DWORD stage,IDirect3DBaseTexture9* t){
        unsigned idx;if(!filterOn()||!StreamState::sampIndex(stage,idx))return false;
        return st.texKnown[idx]&&st.texSet[idx]&&st.tex[idx]==ProxyBase::of(t)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetStreamSource>,UINT i,IDirect3DVertexBuffer9* vb,UINT off,UINT stride){
        if(!filterOn()||i>=StreamState::kStreams)return false;const auto& s=st.streams[i];
        return s.known&&s.fromSet&&s.vb==ProxyBase::of(vb)&&s.offset==off&&s.stride==stride&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetStreamSourceFreq>,UINT i,UINT f){
        if(!filterOn()||i>=StreamState::kStreams)return false;const auto& x=st.streams[i].freq;return x.known&&x.fromSet&&x.v==f&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetIndices>,IDirect3DIndexBuffer9* ib){return filterOn()&&st.indicesKnown&&st.indicesSet&&st.indices==ProxyBase::of(ib)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetVertexShader>,IDirect3DVertexShader9* s){return filterOn()&&st.vsKnown&&st.vsSet&&st.vs==ProxyBase::of(s)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetPixelShader>,IDirect3DPixelShader9* s){return filterOn()&&st.psKnown&&st.psSet&&st.ps==ProxyBase::of(s)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetVertexDeclaration>,IDirect3DVertexDeclaration9* d){return filterOn()&&st.declKnown&&st.declSet&&st.decl==ProxyBase::of(d)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetFVF>,DWORD f){return filterOn()&&st.fvf.known&&st.fvf.fromSet&&st.fvf.v==f&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetPixelShaderConstantF>,UINT r,const float* d,UINT n){return sameFloats(st.psF,r,d,n);}
    bool redundant(CmdTag<Cmd::Device_SetVertexShaderConstantI>,UINT r,const int* d,UINT n){return sameConstants(st.vsI,16,r,d,n);}
    bool redundant(CmdTag<Cmd::Device_SetPixelShaderConstantI>,UINT r,const int* d,UINT n){return sameConstants(st.psI,16,r,d,n);}
    bool redundant(CmdTag<Cmd::Device_SetVertexShaderConstantB>,UINT r,const WINBOOL* d,UINT n){return sameBools(st.vsB,r,d,n);}
    bool redundant(CmdTag<Cmd::Device_SetPixelShaderConstantB>,UINT r,const WINBOOL* d,UINT n){return sameBools(st.psB,r,d,n);}
    bool redundant(CmdTag<Cmd::Device_SetTransform>,D3DTRANSFORMSTATETYPE s,const D3DMATRIX* m){
        if(!filterOn()||!m||unsigned(s)>=StreamState::kXforms)return false;const auto& x=st.xf[s];return x.known&&x.fromSet&&!std::memcmp(&x.v,m,sizeof *m)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetMaterial>,const D3DMATERIAL9* m){return filterOn()&&m&&st.material.known&&st.material.fromSet&&!std::memcmp(&st.material.v,m,sizeof *m)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_LightEnable>,DWORD i,WINBOOL e){
        if(!filterOn()||i>=st.lights.size())return false;const auto& x=st.lights[i].enabled;return x.known&&x.fromSet&&x.v==e&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetScissorRect>,const RECT* r){return filterOn()&&r&&st.scissor.known&&st.scissor.fromSet&&!std::memcmp(&st.scissor.v,r,sizeof *r)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetClipPlane>,DWORD i,const float* p){
        if(!filterOn()||!p||i>=StreamState::kClip)return false;const auto& c=st.clip[i];return c.known&&!std::memcmp(c.p,p,16)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetNPatchMode>,float n){return filterOn()&&st.npatch.known&&st.npatch.fromSet&&!std::memcmp(&st.npatch.v,&n,sizeof n)&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetSoftwareVertexProcessing>,WINBOOL b){return filterOn()&&st.swvp.known&&st.swvp.fromSet&&st.swvp.v==b&&filtered();}
    bool redundant(CmdTag<Cmd::Device_SetCurrentTexturePalette>,UINT n){return filterOn()&&st.palette.known&&st.palette.fromSet&&st.palette.v==n&&filtered();}
    // the whole range known (from a game Set) and bytewise equal: one bitmask test and one memcmp
    bool sameFloats(const StreamState::FloatBank& b,UINT r,const float* d,UINT n){
        if(!filterOn()||!d||r>=StreamState::FloatBank::kRegs||n>StreamState::FloatBank::kRegs-r||!n)return false;   // (r+n could wrap)
        if(!b.allKnown(r,n)||std::memcmp(b.at(r),d,std::size_t(n)*16))return false;
        return filtered();}
    template<class Reg,class T> bool sameConstants(const Reg* regs,UINT count,UINT r,const T* d,UINT n){
        if(!filterOn()||!d||r>=count||n>count-r||!n)return false;   // (r+n could wrap)
        for(UINT i=0;i<n;++i)if(!regs[r+i].known||std::memcmp(regs[r+i].v,d+4*i,16))return false;   // known only ever comes from a game Set for constants
        return filtered();}
    bool sameBools(const Slot<BOOL>* regs,UINT r,const WINBOOL* d,UINT n){
        if(!filterOn()||!d||r>=16||n>16-r||!n)return false;
        for(UINT i=0;i<n;++i)if(!regs[r+i].known||!regs[r+i].fromSet||regs[r+i].v!=d[i])return false;
        return filtered();}
    // state class: StreamState follows the game's calls (not while a state block records)
    void observe(CmdTag<Cmd::Device_SetRenderTarget>,DWORD i,IDirect3DSurface9* s){if(s&&(i||!backBuffer(ProxyBase::of(s))))core.frameHazards|=StreamCore::kHazardTarget;if(recording||i>=StreamState::kRTs)return;StreamState::bind(st.rt[i],ProxyBase::of(s));st.rtKnown[i]=true;st.afterRenderTarget();}
    void observe(CmdTag<Cmd::Device_SetDepthStencilSurface>,IDirect3DSurface9* s){if(textureLevel(ProxyBase::of(s)))core.frameHazards|=StreamCore::kHazardTarget;if(recording)return;StreamState::bind(st.ds,ProxyBase::of(s));st.dsKnown=true;}
    void observe(CmdTag<Cmd::Device_SetTransform>,D3DTRANSFORMSTATETYPE s,const D3DMATRIX* m){if(recording||unsigned(s)>=StreamState::kXforms)return;if(m)st.xf[s].set(*m);else st.xf[s].known=false;}
    void observe(CmdTag<Cmd::Device_MultiplyTransform>,D3DTRANSFORMSTATETYPE s,const D3DMATRIX*){if(!recording&&unsigned(s)<StreamState::kXforms)st.xf[s].known=false;}
    void observe(CmdTag<Cmd::Device_SetViewport>,const D3DVIEWPORT9* v){if(recording)return;if(v)st.viewport.set(*v);else st.viewport.known=false;}
    void observe(CmdTag<Cmd::Device_SetMaterial>,const D3DMATERIAL9* m){if(recording)return;if(m)st.material.set(*m);else st.material.known=false;}
    void observe(CmdTag<Cmd::Device_SetLight>,DWORD i,const D3DLIGHT9* l){if(!recording&&l)st.setLight(i,*l);}
    void observe(CmdTag<Cmd::Device_LightEnable>,DWORD i,WINBOOL e){if(!recording)st.enableLight(i,e);}
    void observe(CmdTag<Cmd::Device_SetClipPlane>,DWORD i,const float* p){if(recording||i>=StreamState::kClip||!p)return;st.clip[i].known=true;std::memcpy(st.clip[i].p,p,16);}
    void observe(CmdTag<Cmd::Device_SetRenderState>,D3DRENDERSTATETYPE s,DWORD v){if(!recording&&unsigned(s)<StreamState::kRS)st.rs[s].set(v);}
    void observe(CmdTag<Cmd::Device_SetTexture>,DWORD stage,IDirect3DBaseTexture9* t){
        unsigned idx;if(recording||!StreamState::sampIndex(stage,idx))return;StreamState::bind(st.tex[idx],ProxyBase::of(t));st.texKnown[idx]=true;st.texSet[idx]=true;}
    void observe(CmdTag<Cmd::Device_SetTextureStageState>,DWORD stage,D3DTEXTURESTAGESTATETYPE t,DWORD v){if(!recording&&stage<StreamState::kTSStages&&unsigned(t)<StreamState::kTSTypes)st.tss[stage][t].set(v);}
    void observe(CmdTag<Cmd::Device_SetSamplerState>,DWORD s,D3DSAMPLERSTATETYPE t,DWORD v){unsigned idx;if(!recording&&StreamState::sampIndex(s,idx)&&unsigned(t)<StreamState::kSampTypes)st.samp[idx][t].set(v);}
    void observe(CmdTag<Cmd::Device_SetCurrentTexturePalette>,UINT n){if(!recording)st.palette.set(n);}
    void observe(CmdTag<Cmd::Device_SetScissorRect>,const RECT* r){if(recording)return;if(r)st.scissor.set(*r);else st.scissor.known=false;}
    void observe(CmdTag<Cmd::Device_SetSoftwareVertexProcessing>,WINBOOL b){if(!recording)st.swvp.set(b);}
    void observe(CmdTag<Cmd::Device_SetNPatchMode>,float n){if(!recording)st.npatch.set(n);}
    void observe(CmdTag<Cmd::Device_SetVertexDeclaration>,IDirect3DVertexDeclaration9* d){if(recording)return;StreamState::bind(st.decl,ProxyBase::of(d));st.declKnown=true;st.declSet=true;st.fvf.known=false;}
    void observe(CmdTag<Cmd::Device_SetFVF>,DWORD f){if(recording)return;st.fvf.set(f);st.declKnown=false;st.declSet=false;}   // the Target builds an implicit declaration: a Get of it syncs
    void observe(CmdTag<Cmd::Device_SetVertexShader>,IDirect3DVertexShader9* s){if(recording)return;StreamState::bind(st.vs,ProxyBase::of(s));st.vsKnown=true;st.vsSet=true;}
    void observe(CmdTag<Cmd::Device_SetPixelShader>,IDirect3DPixelShader9* s){if(recording)return;StreamState::bind(st.ps,ProxyBase::of(s));st.psKnown=true;st.psSet=true;}
#ifdef NORTHLIGHT_M2_PRODUCER
    bool canGroupModels()const{
        // capture is the normal per-scene snapshot callback. A diagnostic
        // recording owns a sink and must see the original calls.
        return kDirectReplay&&core.ext&&!recording&&!core.timing&&!snapshotSink&&!snapshotCompleted&&
               !core.creatorLifecycle&&!replayer.particlePair&&!batchActive&&!rotateBatches&&
               (!core.q.packDraws||replayer.packetInstances);
    }
    bool submitPrepared(const NorthlightGx12340::Range& a){
        if(!canGroupModels())return false;
        auto& t=NorthlightModelGroup::state;
        onDraw(a.triangles);
        const M2Batch::Draw draw{D3DPT_TRIANGLELIST,a.base,a.minimum,a.vertices,a.start,a.triangles};
        if(core.q.packDraws){
            const auto packets=core.q.draws.packets;
            record_Device_DrawIndexedPrimitive(core.q,draw.arg0,draw.BaseVertexIndex,draw.MinVertexIndex,
                                               draw.NumVertices,draw.startIndex,draw.primCount);
            if(core.q.draws.packets==packets)++t.stats.joined;
        }else if(M2Batch::record(streamQueue(),draw,kFlagM2Run))++t.stats.joined;
        NorthlightModelGroup::observe(a,st.vsF);
        return true;
    }
#endif
    void queueVertexConstants(UINT reg,const float* data,UINT count,float* mirror){
#ifdef NORTHLIGHT_M2_PRODUCER
        if(NorthlightModelGroup::available){
            auto& t=NorthlightModelGroup::state;
            if(t.packing&&t.device==this&&canGroupModels()&&
               (core.q.packDraws?recordDrawRows(core.q,Cmd::Device_SetVertexShaderConstantF,reg,data,count,mirror):
                                  M2Batch::upload(streamQueue(),kFlagM2Run,reg,data,count,mirror))){
                ++t.stats.uploads;
                return;
            }
        }
#endif
        if(packetFlags&&!recording&&!core.timing&&M2Batch::upload(streamQueue(),packetFlags,reg,data,count,mirror)){
            ++joinedUploads;
            return;
        }
        if(core.q.packDraws&&recordDrawRows(core.q,Cmd::Device_SetVertexShaderConstantF,reg,data,count,mirror))return;
        // A failed extension writes neither destination. Keep the mirror
        // current even if the ordinary record path has to flush the queue.
        if(mirror)NorthlightShaderRows::copy(mirror,data,count);
        record_Device_SetVertexShaderConstantF(streamQueue(),reg,data,count);
    }
    HRESULT recordVertexConstants(UINT reg,const float* data,UINT count){
        const UINT limit=caps.MaxVertexShaderConst;
        const bool validRange=reg<StreamState::FloatBank::kRegs&&count<=StreamState::FloatBank::kRegs-reg&&
            (!limit||(reg<limit&&count<=limit-reg));
        if(filterOn()&&data&&count&&validRange&&st.vsF.allKnown(reg,count)){
            // State-block recording and unknown slots keep their full writes.
            // Trim only valid hardware ranges, keeping invalid calls intact.
            if(limit){
                const auto dirty=NorthlightReplayConstants::Detail::knownFloatSpan(st.vsF.at(reg),data,count);
                if(!dirty.count){filtered();return D3D_OK;}
                if(core.timing&&dirty.count!=count)own(core.q.stats.vertexConstantBytesSaved,16ull*(count-dirty.count));
                reg+=dirty.first;data+=4*dirty.first;count=dirty.count;
#ifndef NORTHLIGHT_REPLAY_STAND
                // A model draw often changes both ends of a long float bank.
                // Only split a fully known hardware range. Keep ordinary queue
                // commands so replay and its constant epochs see both writes.
                if(count>=96){
                    const auto gap=NorthlightReplayConstants::Detail::interiorFloatRun(st.vsF.at(reg),data,count);
                    if(gap.count){
                        const unsigned tail=gap.first+gap.count;
                        if(core.timing)own(core.q.stats.vertexConstantBytesSaved,16ull*gap.count);
                        queueVertexConstants(reg,data,gap.first,st.vsF.at(reg));
                        queueVertexConstants(reg+tail,data+4*tail,count-tail,st.vsF.at(reg+tail));
                        return D3D_OK;
                    }
                }
#endif
            }else if(!std::memcmp(st.vsF.at(reg),data,std::size_t(count)*16)){
                filtered();return D3D_OK;
            }
        }
        float* mirror=nullptr;
        if(!recording&&data&&count){
            if(validRange){mirror=st.vsF.at(reg);st.vsF.setKnown(reg,count);}
            else st.vsF.forget();
        }
        queueVertexConstants(reg,data,count,mirror);
        return D3D_OK;
    }
    void observe(CmdTag<Cmd::Device_SetPixelShaderConstantF>,UINT r,const float* d,UINT n){constF(st.psF,r,d,n);}
    void observe(CmdTag<Cmd::Device_SetVertexShaderConstantI>,UINT r,const int* d,UINT n){constI(st.vsI,r,d,n);}
    void observe(CmdTag<Cmd::Device_SetPixelShaderConstantI>,UINT r,const int* d,UINT n){constI(st.psI,r,d,n);}
    void observe(CmdTag<Cmd::Device_SetVertexShaderConstantB>,UINT r,const WINBOOL* d,UINT n){constB(st.vsB,r,d,n);}
    void observe(CmdTag<Cmd::Device_SetPixelShaderConstantB>,UINT r,const WINBOOL* d,UINT n){constB(st.psB,r,d,n);}
    void observe(CmdTag<Cmd::Device_SetStreamSource>,UINT i,IDirect3DVertexBuffer9* vb,UINT off,UINT stride){
        if(recording||i>=StreamState::kStreams)return;auto& s=st.streams[i];StreamState::bind(s.vb,ProxyBase::of(vb));s.offset=off;s.stride=stride;s.known=true;s.fromSet=true;}
    void observe(CmdTag<Cmd::Device_SetStreamSourceFreq>,UINT i,UINT f){if(!recording&&i<StreamState::kStreams)st.streams[i].freq.set(f);}
    void observe(CmdTag<Cmd::Device_SetIndices>,IDirect3DIndexBuffer9* ib){if(recording)return;StreamState::bind(st.indices,ProxyBase::of(ib));st.indicesKnown=true;st.indicesSet=true;}
    void observe(CmdTag<Cmd::Device_DrawPrimitive>,D3DPRIMITIVETYPE,UINT,UINT n){onDraw(n);}
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE type,INT base,UINT minimum,UINT vertices,UINT start,UINT primitives) override {
        [[maybe_unused]] auto timing=callScope((std::uint16_t)Cmd::Device_DrawIndexedPrimitive);
        onDraw(primitives);
#ifdef NORTHLIGHT_M2_PRODUCER
        if(NorthlightModelGroup::available&&NorthlightModelGroup::state.submitting&&
           type==D3DPT_TRIANGLELIST&&canGroupModels()){
            auto& t=NorthlightModelGroup::state;
            NorthlightModelGroup::observe({base,minimum,vertices,start,primitives},st.vsF);
            t.device=this;
            t.submit=[](IDirect3DDevice9* self,const NorthlightGx12340::Range& a){
                return static_cast<StreamDevice*>(self)->submitPrepared(a);
            };
        }
#endif
        if(batchActive&&!recording&&!core.timing&&type==D3DPT_TRIANGLELIST&&NorthlightM2Draw::drawBatch(__builtin_frame_address(0))){
            const auto& alpha=st.rs[D3DRS_ALPHATESTENABLE];
            const auto& blend=st.rs[D3DRS_ALPHABLENDENABLE];
            const auto& depth=st.rs[D3DRS_ZWRITEENABLE];
            const bool writer=alpha.known&&blend.known&&!blend.v&&depth.known&&depth.v;
            packetFlags=kFlagM2Run;
            if(writer&&alpha.v)packetFlags|=kFlagBatchAlpha;
            ++batchDraws;
            if(M2Batch::record(streamQueue(),{type,base,minimum,vertices,start,primitives},packetFlags))++joinedDraws;
            return D3D_OK;
        }
        NorthlightM2Draw::Section section;
        const NorthlightM2Draw::Section* matched=nullptr;
        NorthlightAdtBounds::Evidence terrain;
        bool terrainMatched=false;
        if(nativeM2Requested&&!recording&&type==D3DPT_TRIANGLELIST){
            const auto& alpha=st.rs[D3DRS_ALPHATESTENABLE];
            const auto& blend=st.rs[D3DRS_ALPHABLENDENABLE];
            const bool bindings=st.vsKnown&&st.vs&&st.streams[0].known&&st.streams[0].vb&&st.indicesKnown&&st.indices;
            const auto* frame=__builtin_frame_address(0);
            NorthlightM2Draw::observeGrouped(frame,{base,minimum,vertices,start,primitives},
                                             bindings,alpha.known&&alpha.v,st.vsF,m2Grouped);
            const unsigned worldTags=st.vsKnown&&st.vs&&st.vs->kind==Kind::VertexShader?
                static_cast<const StreamVertexShader*>(st.vs)->tags&NorthlightShaderTags::kTriggerWorld:0;
            terrainMatched=NorthlightWorldBatch12340::observe(frame,{base,minimum,vertices,start,primitives},worldTags,bindings,worldBatches,terrain);
            if(terrainMatched)terrain.producerFrame=core.frameNo;
            else if(bindings&&blend.known&&!blend.v&&alpha.known&&!alpha.v){
                const bool audit=m2Sections.ordinary%16==0;
                const auto begin=nowNs();
                if(NorthlightM2Draw::readSection(frame,base,minimum,vertices,start,primitives,st.vsF,audit,section,m2Sections)){
                    section.producerFrame=core.frameNo;
                    matched=&section;
                }
                m2Sections.decodeNs+=nowNs()-begin;
            }
        }
        record_Device_DrawIndexedPrimitive(streamQueue(),type,base,minimum,vertices,start,primitives,matched,terrainMatched?&terrain:nullptr);
        return D3D_OK;
    }
    // GPU-side writes: the destination's CPU-side lock knowledge no longer holds
    void observe(CmdTag<Cmd::Device_UpdateSurface>,IDirect3DSurface9*,const RECT*,IDirect3DSurface9* dst,const POINT*){written(ProxyBase::of(dst));}
    void observe(CmdTag<Cmd::Device_UpdateTexture>,IDirect3DBaseTexture9*,IDirect3DBaseTexture9* dst){written(ProxyBase::of(dst));}
    void observe(CmdTag<Cmd::Device_StretchRect>,IDirect3DSurface9* src,const RECT*,IDirect3DSurface9* dst,const RECT*,D3DTEXTUREFILTERTYPE){
        {ProxyBase* p=ProxyBase::of(src);if(backBuffer(p)||(p&&(p->info.usage&D3::kUsageDS)))core.frameHazards|=StreamCore::kHazardCopy;}   // 0.3.200 (frame skip): copies what this frame drew
        written(ProxyBase::of(dst));}
    void observe(CmdTag<Cmd::Device_ColorFill>,IDirect3DSurface9* s,const RECT*,D3DCOLOR){written(ProxyBase::of(s));}
    void observe(CmdTag<Cmd::Device_ProcessVertices>,UINT,UINT,UINT,IDirect3DVertexBuffer9* dst,IDirect3DVertexDeclaration9*,DWORD){written(ProxyBase::of(dst));}
    template<class... A> void noteSync(A&&...){}
    void noteSync(CmdTag<Cmd::Device_GetRenderTargetData>,IDirect3DSurface9*,IDirect3DSurface9* dst){written(ProxyBase::of(dst));}
    void noteSync(CmdTag<Cmd::Device_GetFrontBufferData>,UINT,IDirect3DSurface9* dst){written(ProxyBase::of(dst));}

    // get class: answered from StreamState when the slot is known (and not sync-only); false = sync call
    // A locally answered Get needs nothing from the replay thread; it still publishes now and then so a game that polls Gets never leaves
    // commands unpublished for long (GetData publishes on every call). The failure flag is read before the (locked) exchange.
    bool begin(){
        if((++getsSincePublish&7)==0)streamQueue().publish();
        takeReplayFailure();
        return true;}
    bool hit(){own(core.q.stats.stateAnswered);return true;}
    // 0.3.204 (task 21): TestCooperativeLevel from the replay-published cooperative state while it is D3D_OK (a game may call it ~100 times a frame). Deliberately no begin():
    // its publish every 8th call would wake the replay thread each time and the sync wait it replaces would only move; lost / not reset -> false = the exact synchronous path.
    // always_inline: __builtin_return_address(0) then names the return address of the game-facing TestCooperativeLevel, i.e. the caller (no stack walk: the x86 DLL omits frame pointers).
    inline __attribute__((always_inline)) bool answer(CmdTag<Cmd::Device_TestCooperativeLevel>,HRESULT& r){
        if(core.creatorLifecycle||core.coopState.load(std::memory_order_acquire)!=D3D_OK)return false;
        r=D3D_OK;own(core.q.stats.coopAnswered);
        if(core.callerModule&&callerLogs<2&&core.frameNo>=callerNextFrame)logCaller(__builtin_return_address(0));
        return true;}
    // Diagnostics: who calls it. The first locally answered call with Diagnostics on, and once more 600 frames later; with Diagnostics off it looks again every 600 frames.
    unsigned callerLogs=0;std::uint64_t callerNextFrame=0;std::function<void(const char*)> callerLog;bool (*callerDiag)()=nullptr;
    unsigned resetTraceCount=0;
    void logCaller(void* address){
        callerNextFrame=core.frameNo+600;if(!callerLog||!callerDiag||!callerDiag())return;
        ++callerLogs;char b[300];std::snprintf(b,sizeof b,"CSTREAM TestCooperativeLevel caller=%s",core.callerModule(address));callerLog(b);}
    template<class I> static void give(ProxyBase* p,I** out){if(!p){*out=nullptr;return;}p->comAddRef();*out=static_cast<I*>(p->unk);}
    bool syncOnly(unsigned bit){return core.syncOnly[bit/64].load(std::memory_order_relaxed)&(1ull<<(bit%64));}
    bool answer(CmdTag<Cmd::Device_GetRenderState>,D3DRENDERSTATETYPE s,DWORD* v,HRESULT& hr){
        begin();if(!v||unsigned(s)>=StreamState::kRS||!st.rs[s].known||syncOnly(StreamState::bitRS(s)))return false;*v=st.rs[s].v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetSamplerState>,DWORD s,D3DSAMPLERSTATETYPE t,DWORD* v,HRESULT& hr){
        begin();unsigned idx;if(!v||!StreamState::sampIndex(s,idx)||unsigned(t)>=StreamState::kSampTypes||!st.samp[idx][t].known||syncOnly(StreamState::bitSamp(idx,unsigned(t))))return false;
        *v=st.samp[idx][t].v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetTextureStageState>,DWORD s,D3DTEXTURESTAGESTATETYPE t,DWORD* v,HRESULT& hr){
        begin();if(!v||s>=StreamState::kTSStages||unsigned(t)>=StreamState::kTSTypes||!st.tss[s][t].known||syncOnly(StreamState::bitTss(s,unsigned(t))))return false;
        *v=st.tss[s][t].v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetTransform>,D3DTRANSFORMSTATETYPE s,D3DMATRIX* m,HRESULT& hr){
        begin();if(!m||unsigned(s)>=StreamState::kXforms||!st.xf[s].known)return false;*m=st.xf[s].v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetViewport>,D3DVIEWPORT9* v,HRESULT& hr){begin();if(!v||!st.viewport.known)return false;*v=st.viewport.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetMaterial>,D3DMATERIAL9* m,HRESULT& hr){begin();if(!m||!st.material.known)return false;*m=st.material.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetLight>,DWORD i,D3DLIGHT9* l,HRESULT& hr){begin();if(!l||i>=st.lights.size()||!st.lights[i].l.known)return false;*l=st.lights[i].l.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetLightEnable>,DWORD i,WINBOOL* e,HRESULT& hr){begin();if(!e||i>=st.lights.size()||!st.lights[i].enabled.known)return false;*e=st.lights[i].enabled.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetClipPlane>,DWORD i,float* p,HRESULT& hr){begin();if(!p||i>=StreamState::kClip||!st.clip[i].known)return false;std::memcpy(p,st.clip[i].p,16);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetScissorRect>,RECT* r,HRESULT& hr){begin();if(!r||!st.scissor.known)return false;*r=st.scissor.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetSoftwareVertexProcessing>,WINBOOL& r){begin();if(!st.swvp.known)return false;r=st.swvp.v;return hit();}
    bool answer(CmdTag<Cmd::Device_GetNPatchMode>,float& r){begin();if(!st.npatch.known)return false;r=st.npatch.v;return hit();}
    bool answer(CmdTag<Cmd::Device_GetCurrentTexturePalette>,UINT* n,HRESULT& hr){begin();if(!n||!st.palette.known)return false;*n=st.palette.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetFVF>,DWORD* f,HRESULT& hr){begin();if(!f||!st.fvf.known)return false;*f=st.fvf.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetPaletteEntries>,UINT,PALETTEENTRY*,HRESULT&){begin();return false;}   // palettes are not shadowed
    bool answer(CmdTag<Cmd::Device_GetVertexShaderConstantF>,UINT r,float* d,UINT n,HRESULT& hr){begin();return getF(st.vsF,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetPixelShaderConstantF>,UINT r,float* d,UINT n,HRESULT& hr){begin();return getF(st.psF,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetVertexShaderConstantI>,UINT r,int* d,UINT n,HRESULT& hr){begin();return getI(st.vsI,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetPixelShaderConstantI>,UINT r,int* d,UINT n,HRESULT& hr){begin();return getI(st.psI,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetVertexShaderConstantB>,UINT r,WINBOOL* d,UINT n,HRESULT& hr){begin();return getB(st.vsB,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetPixelShaderConstantB>,UINT r,WINBOOL* d,UINT n,HRESULT& hr){begin();return getB(st.psB,r,d,n,hr);}
    bool answer(CmdTag<Cmd::Device_GetRenderTarget>,DWORD i,IDirect3DSurface9** pp,HRESULT& hr){
        begin();
        if(!pp||i>=StreamState::kRTs||!st.rtKnown[i])return false;
        if(st.rt[i]){give(st.rt[i],pp);hr=D3D_OK;return hit();}
        if(!i||!st.rtNotFound[i]||core.coopState.load(std::memory_order_acquire)!=D3D_OK)return false;
        streamQueue().publish();
        // Replay initializes the output to null even if the backend leaves it untouched.
        *pp=nullptr;hr=D3DERR_NOTFOUND;return hit();}
    bool answer(CmdTag<Cmd::Device_GetDepthStencilSurface>,IDirect3DSurface9** pp,HRESULT& hr){begin();if(!pp||!st.dsKnown||!st.ds)return false;give(st.ds,pp);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetTexture>,DWORD s,IDirect3DBaseTexture9** pp,HRESULT& hr){
        begin();unsigned idx;if(!pp||!StreamState::sampIndex(s,idx)||!st.texKnown[idx])return false;give(st.tex[idx],pp);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetVertexDeclaration>,IDirect3DVertexDeclaration9** pp,HRESULT& hr){begin();if(!pp||!st.declKnown)return false;give(st.decl,pp);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetVertexShader>,IDirect3DVertexShader9** pp,HRESULT& hr){begin();if(!pp||!st.vsKnown)return false;give(st.vs,pp);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetPixelShader>,IDirect3DPixelShader9** pp,HRESULT& hr){begin();if(!pp||!st.psKnown)return false;give(st.ps,pp);hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetStreamSource>,UINT i,IDirect3DVertexBuffer9** pp,UINT* off,UINT* stride,HRESULT& hr){
        begin();if(!pp||!off||!stride||i>=StreamState::kStreams||!st.streams[i].known)return false;auto& s=st.streams[i];give(s.vb,pp);*off=s.offset;*stride=s.stride;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetStreamSourceFreq>,UINT i,UINT* f,HRESULT& hr){begin();if(!f||i>=StreamState::kStreams||!st.streams[i].freq.known)return false;*f=st.streams[i].freq.v;hr=D3D_OK;return hit();}
    bool answer(CmdTag<Cmd::Device_GetIndices>,IDirect3DIndexBuffer9** pp,HRESULT& hr){begin();if(!pp||!st.indicesKnown)return false;give(st.indices,pp);hr=D3D_OK;return hit();}

    // local class
    UINT local(CmdTag<Cmd::Device_GetAvailableTextureMem>){return core.availableTextureMem.load();}
    HRESULT local(CmdTag<Cmd::Device_GetDirect3D>,IDirect3D9** pp){if(!pp)return D3DERR_INVALIDCALL;*pp=parent;parent->AddRef();return D3D_OK;}
    HRESULT local(CmdTag<Cmd::Device_GetDeviceCaps>,D3DCAPS9* c){if(!c)return D3DERR_INVALIDCALL;*c=caps;return D3D_OK;}
    HRESULT local(CmdTag<Cmd::Device_GetCreationParameters>,D3DDEVICE_CREATION_PARAMETERS* c){if(!c)return D3DERR_INVALIDCALL;*c=creation;return D3D_OK;}
    HRESULT local(CmdTag<Cmd::Device_GetSwapChain>,UINT i,IDirect3DSwapChain9** pp){if(!pp)return D3DERR_INVALIDCALL;*pp=nullptr;if(i!=0)return D3DERR_INVALIDCALL;sc0->comAddRef();*pp=sc0;return D3D_OK;}
    UINT local(CmdTag<Cmd::Device_GetNumberOfSwapChains>){return 1;}

    // ---- custom methods ----
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        if(!out)return E_POINTER;*out=nullptr;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDirect3DDevice9)){*out=static_cast<IDirect3DDevice9*>(this);AddRef();return S_OK;}
        add(core.q.stats.qiMisses);return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef() override{return ULONG(refs.fetch_add(1)+1);}
    ULONG STDMETHODCALLTYPE Release() override{
        const LONG n=refs.fetch_sub(1)-1;
        if(n==0)finalRelease();
        return n<0?0:ULONG(n);}
    // ---- the cursor: Win32 state of the calling thread's input queue, so never recorded ----
    // DXVK's hardware cursor is plain Win32 (GetCursorPos/SetCursorPos, ::SetCursor, CreateIconIndirect). Replayed a frame late on another thread
    // it warped the mouse back to a stale position and fought the game thread's WM_SETCURSOR, so the game thread does it, at the call. A foreign
    // thread does it on its own thread (pure Win32; only the handle and the visibility flag are shared, under cursorMutex).
    // Handoff: our HCURSOR is the only hardware cursor. SetCursorProperties of a software cursor (fullscreen and larger than 32 pixels, which DXVK
    // does not implement either) is still forwarded through the queue; in the backend it does nothing, as on the direct path, and leaves ours alone.
    // The handle survives Reset (DXVK keeps it) and is destroyed with the device.
    BOOL STDMETHODCALLTYPE ShowCursor(BOOL show) override{
        if(std::this_thread::get_id()!=gameThread)add(core.q.stats.foreignEntries);
        std::lock_guard<std::mutex> l(cursorMutex);
        if(hCursor)cursor.set(show?hCursor:nullptr);
        const BOOL prev=cursorVisible;cursorVisible=show;return prev;}
    void STDMETHODCALLTYPE SetCursorPosition(int x,int y,DWORD) override{
        if(std::this_thread::get_id()!=gameThread)add(core.q.stats.foreignEntries);
        POINT now{};if(cursor.getPos(&now)&&now.x==x&&now.y==y)return;
        cursor.setPos(x,y);}
    HRESULT STDMETHODCALLTYPE SetCursorProperties(UINT hotX,UINT hotY,IDirect3DSurface9* bitmap) override{
        if(!bitmap)return D3DERR_INVALIDCALL;
        ProxyBase* b=ProxyBase::of(bitmap);if(!b||b->kind!=Kind::Surface)return D3DERR_INVALIDCALL;
        auto* sf=static_cast<StreamSurface*>(b);
        if(sf->info.fmt!=21)return D3DERR_INVALIDCALL;   // A8R8G8B8 only, as DXVK
        const UINT w=sf->info.w,h=sf->info.h;
        if(!(pp.Windowed||w<=32||h<=32)){record_Device_SetCursorProperties(streamQueue(),hotX,hotY,bitmap);return D3D_OK;}   // software cursor: forwarded, see above
        // Hardware cursor: a 32x32 A8R8G8B8 bitmap (pitch 128) from the surface's current bytes, never stale ones.
        unsigned char bits[32*32*4]={};const UINT rows=h<32?h:32,rowBytes=(w<32?w:32)*4;
        SubRes& sub=*sf->subp;
        if(sub.mode!=SubRes::Free)return D3DERR_INVALIDCALL;
        if(sub.shadowOn&&sub.levelRowBytes==w*4){for(UINT y=0;y<rows;++y)std::memcpy(bits+y*128,sub.shadow.data()+std::size_t(y)*sub.levelRowBytes,rowBytes);}   // the level's CPU copy is current
        else{   // no copy: one synchronous readback (cursor shapes change rarely)
            HRESULT hr=D3DERR_INVALIDCALL;
            const bool ran=runTask(core,[&](StreamCore&){
                if(!sf->inner||sf->dead.load())return;
                D3DLOCKED_RECT lr{};hr=static_cast<IDirect3DSurface9*>(sf->inner)->LockRect(&lr,nullptr,D3::kLockReadOnly);if(FAILED(hr))return;
                for(UINT y=0;y<rows;++y)std::memcpy(bits+y*128,static_cast<const unsigned char*>(lr.pBits)+std::ptrdiff_t(y)*lr.Pitch,rowBytes);
                static_cast<IDirect3DSurface9*>(sf->inner)->UnlockRect();},Cmd::SyncLock);
            if(!ran)return D3DERR_INVALIDCALL;if(FAILED(hr))return hr;
        }
        std::lock_guard<std::mutex> l(cursorMutex);
        if(hCursor)cursor.destroy(hCursor);   // DXVK destroys the old cursor before it creates the new one
        hCursor=cursor.create(hotX,hotY,bits);
        if(hCursor)cursor.set(cursorVisible?hCursor:nullptr);
        return D3D_OK;}

    HRESULT STDMETHODCALLTYPE Present(const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty) override{return presentCommon(nullptr,src,dst,window,dirty,0);}
    HRESULT presentCommon(StreamSwapChain* swap,const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty,DWORD flags){
        Queue& q=streamQueue();
        const auto presentNumber=core.frameNo+1;
#if defined(_WIN32) && defined(__i386__)
        if(replayer.measurePackets)Replayer::packetCpu(callerLog,"game",presentNumber);
        if(callerLog&&(replayer.measurePackets||(drawPackets&&presentNumber%120==0))){
            const auto& d=q.draws;
            char s[320];
            std::snprintf(s,sizeof s,"DRAW_PACKET frame=%llu mode=%u commands=%llu bytes=%llu packets=%u ops=%u rows=%u indexed=%u quads=%u uploads=%u",
                (unsigned long long)presentNumber,unsigned(q.packDraws),(unsigned long long)get(q.stats.commands),
                (unsigned long long)get(q.stats.bytes),d.packets,d.ops,d.rows,d.indexed,d.quads,d.uploads);
            callerLog(s);
        }
        q.draws={};
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
        if(core.geometry==NorthlightGeometry::Mode::Rotate||core.geometry==NorthlightGeometry::Mode::Audit){
            const auto elapsed=frameEnd?nowNs()-frameEnd:0;
            const auto waits=get(q.stats.syncNs)+get(q.stats.backpressureNs)-waitsAtFrameEnd;
            NorthlightGeometry::present(core.geometry,presentNumber,true,callerLog,elapsed,waits);
        }
#endif
#ifdef NORTHLIGHT_M2_PRODUCER
        if(NorthlightModelGroup::available)
            NorthlightModelGroup::present(unsigned(presentNumber),callerLog,frameEnd?nowNs()-frameEnd:0,
                get(q.stats.syncNs)+get(q.stats.backpressureNs)-waitsAtFrameEnd,replayer.busyNsTotal());
#endif
        if(NorthlightParticleGroups::measuring()){
            const auto elapsed=frameEnd?nowNs()-frameEnd:0;
            const auto waits=get(q.stats.syncNs)+get(q.stats.backpressureNs)-waitsAtFrameEnd;
            LARGE_INTEGER hz;
            QueryPerformanceFrequency(&hz);
            NorthlightParticleGroups::present(presentNumber,callerLog,elapsed,waits,hz.QuadPart);
        }else if(NorthlightParticleHeads::mode==NorthlightParticleHeads::Mode::Rotate){
            const auto elapsed=frameEnd?nowNs()-frameEnd:0;
            const auto waits=get(q.stats.syncNs)+get(q.stats.backpressureNs)-waitsAtFrameEnd;
            NorthlightParticleHeads::present(presentNumber,callerLog,elapsed,waits);
        }else if(NorthlightM2LightMode::mode==NorthlightM2LightMode::Mode::Rotate){
            const auto elapsed=frameEnd?nowNs()-frameEnd:0;
            const auto waits=get(q.stats.syncNs)+get(q.stats.backpressureNs)-waitsAtFrameEnd;
            LARGE_INTEGER hz;
            QueryPerformanceFrequency(&hz);
            NorthlightM2LightMode::present(presentNumber,callerLog,elapsed,waits,hz.QuadPart);
        }
#endif
        if(callerLog&&(rotateBatches?presentNumber%16==8:batchActive&&presentNumber%120==0)){
            char msg[196];
            std::snprintf(msg,sizeof msg,"DRAW_BATCH frame=%llu mode=%u ordinary=%u packets=%u joined=%u uploads=%u",
                (unsigned long long)presentNumber,unsigned(batchActive),batchDraws,batchDraws-joinedDraws,joinedDraws,joinedUploads);
            callerLog(msg);
        }
        batchDraws=joinedDraws=joinedUploads=packetFlags=0;
        const bool timingWas=core.timing;
        core.timing=replayer.diagnostics&&replayer.diagnostics();   // 0.3.204 (task 21): the split timers follow Diagnostics, asked once per frame on the game thread
        if(core.timing!=timingWas)core.clearQueryWait();
        if(core.timing!=timingWas){if(core.timing)core.texDiag.resume(core.frameNo);else core.texDiag.suspend();}   // 0.3.206 (task 31): Diagnostics off or on again: no stale data, no gap across the off period
        if(core.timing&&!core.clockNs){std::uint64_t sum=0;for(int i=0;i<1024;++i){const std::uint64_t a=nowNs(),b=nowNs();sum+=b-a;}core.clockNs=sum/1024?sum/1024:1;}   // one clock read, as a timed span sees it: the mean of 1024 back-to-back pairs (the mean, not the min: the clock may tick in 100 ns steps)
        std::uint64_t nowAtPresent=0;const std::uint64_t waits0=core.timing?gameWaitsNs(q.stats):0;
        {   // the game thread's own time this frame: from the previous Present's return to here, minus the waits it spent (sync, backpressure)
            nowAtPresent=nowNs();const std::uint64_t now=nowAtPresent;auto& st2=q.stats;
            if(frameEnd){own(st2.gameNs,now-frameEnd);own(st2.gameWaitNs,get(st2.syncNs)+get(st2.backpressureNs)-waitsAtFrameEnd);own(st2.gameFrames);}
        }
        if(core.timing&&callerLog&&core.frameNo%127==0){
            char msg[256];
            std::snprintf(msg,sizeof msg,"NATIVE_M2 producerFrame=%llu gxDraws=%u ordinary=%u matched=%u rangeMismatch=%u paletteChecks=%u paletteMismatch=%u decodeUs=%.3f",
                (unsigned long long)core.frameNo,m2Sections.candidates,m2Sections.ordinary,m2Sections.matched,m2Sections.mismatch,m2Sections.paletteChecks,m2Sections.paletteMismatch,
                double(m2Sections.decodeNs)/1000.0);
            callerLog(msg);
            if(nativeM2Requested&&NorthlightM2Draw::verifiedGroupedClient){
                char grouped[320];
                std::snprintf(grouped,sizeof grouped,
                    "NATIVE_M2 grouped producerFrame=%llu shaderDraws=%u softwareDraws=%u alphaTested=%u matched=%u multiInstance=%u instances=%u triangles=%llu rangeMismatch=%u paletteUnavailable=%u paletteMismatch=%u",
                    (unsigned long long)core.frameNo,m2Grouped.shaderDraws,m2Grouped.softwareDraws,m2Grouped.alphaTested,
                    m2Grouped.matched,m2Grouped.multiInstance,m2Grouped.instances,(unsigned long long)m2Grouped.triangles,
                    m2Grouped.rangeMismatch,m2Grouped.paletteUnavailable,m2Grouped.paletteMismatch);
                callerLog(grouped);
            }
            if(nativeM2Requested&&(NorthlightWorldBatch12340::verifiedWmo||NorthlightWorldBatch12340::verifiedAdt)){
                char world[240];
                std::snprintf(world,sizeof world,
                    "NATIVE_WORLD_BATCH producerFrame=%llu wmo=%u wmoRanges=%u wmoBounds=%u adt=%u adtRanges=%u adtOrigins=%u unattributed=%u adtBounds=%u",
                    (unsigned long long)core.frameNo,worldBatches.wmo,worldBatches.wmoRanges,worldBatches.wmoBounds,
                    worldBatches.adt,worldBatches.adtRanges,worldBatches.adtOrigins,worldBatches.unattributed,worldBatches.adtBounds);
                callerLog(world);
                if(worldBatches.adt!=worldBatches.adtBounds&&NorthlightWorldBatch12340::verifiedAdtBounds){
                    using Reject=NorthlightWorldBatch12340::AdtRejection;
                    const auto& reasons=worldBatches.adtRejected;
                    std::snprintf(world,sizeof world,"NATIVE_ADT_REJECT producerFrame=%llu draw=%u sources=%u mcvt=%u finite=%u origin=%u height=%u",
                        (unsigned long long)core.frameNo,reasons[unsigned(Reject::Draw)],reasons[unsigned(Reject::Sources)],
                        reasons[unsigned(Reject::Mcvt)],reasons[unsigned(Reject::Finite)],reasons[unsigned(Reject::Origin)],reasons[unsigned(Reject::Height)]);
                    callerLog(world);
                    if(reasons[unsigned(Reject::Height)]){
                        const auto& height=worldBatches.adtHeightMismatch;
                        std::snprintf(world,sizeof world,"NATIVE_ADT_HEIGHT_MISMATCH producerFrame=%llu origin=(%.9g %.9g %.9g) native=(%.9g %.9g) mcvt=(%.9g %.9g)",
                            (unsigned long long)core.frameNo,height.x,height.y,height.altitude,height.low,height.high,height.minOffset,height.maxOffset);
                        callerLog(world);
                    }
                }
            }
        }
        m2Sections={};
        m2Grouped={};
        worldBatches={};
        policy.onPresent();takeReplayFailure();
#ifdef NORTHLIGHT_NATIVE_GX
        // Device::Present runs on replay. Retire the producer's publication
        // here too, before another frame can enter a menu or loading screen.
        publishedScene.publish(nullptr,nullptr);
        drawLiquid=recordedLiquid={};
#endif
#ifdef NORTHLIGHT_WATER
        worldWaterFrame={};
#ifdef _WIN64
        worldWater64.reset();
#endif
#endif
        UINT dirtyBytes=0;
        if(dirty){dirtyBytes=dirty->rdh.dwSize+dirty->rdh.nCount*UINT(sizeof(RECT));if(sizeof(PresentArgs)+dirtyBytes>MaxInlinePayload)dirtyBytes=0;}
        auto* a=static_cast<PresentArgs*>(q.reserve((std::uint16_t)(swap?Cmd::SwapPresent:Cmd::Present),std::uint32_t(sizeof(PresentArgs)+dirtyBytes),kFlagWaitTarget));   // 0.3.196 (task 12): the next Present waits for this one's seq
        a->swapChain=swap;a->window=window;a->flags=flags;a->hasSrc=src!=nullptr;a->hasDst=dst!=nullptr;a->dirtyBytes=dirtyBytes;
        if(src)a->src=*src;else a->src=RECT{};
        if(dst)a->dst=*dst;else a->dst=RECT{};
        if(dirtyBytes)std::memcpy(a+1,dirty,dirtyBytes);
        // 0.3.200 (frame skip): this frame's hazards to its ring slot (tag last); the next frame starts with the targets this one leaves bound
        {auto& f=core.frameRing[core.frameNo%StreamCore::kRing];f.hazards.store(core.frameHazards,std::memory_order_relaxed);f.tag.store(core.frameNo+1,std::memory_order_release);
         core.frameHazards=offscreenTargets()?StreamCore::kHazardTarget:0;}
        q.commit();q.publish();core.presentsRecorded.store(core.frameNo+1,std::memory_order_release);   // 0.3.200 (frame skip): complete frames, before the wait below
        // 0.3.200 (pipeline): presentHist holds the last framesAhead_ Presents (seq, ordinal = frameNo when recorded); the slot reused now is the one framesAhead_ back
        // (framesAhead_=1: always slot 0, the previous Present, as before)
        PresentMark& slot=presentHist[core.frameNo%framesAhead_];const PresentMark prev=slot;slot=PresentMark{q.recordedSeq(),core.frameNo};
        HRESULT result=D3D_OK;
        if(prev.seq){q.waitReplayed(prev.seq,WaitKind::Present);result=presentResult(prev);}   // framesAhead_ frames ahead: that frame's real HRESULT
        NorthlightNativeShadowControl::producerPresent();
        NorthlightNativeViewDistance::producerPresent();
        const bool pressureAsked=core.memoryPressure.load(std::memory_order_relaxed)||NorthlightStream::memoryPressure.load(std::memory_order_relaxed);
        q.setPressure(pressureAsked);stormWatch(q,pressureAsked,nowAtPresent);
        frameEnd=nowNs();
        if(core.timing){const std::uint64_t e=frameEnd-nowAtPresent,w=gameWaitsNs(q.stats)-waits0;own(q.stats.presentBookNs,e>w?e-w:0);}   // 0.3.204 (task 21): Present bookkeeping, waits excluded (no extra clock reads)
        waitsAtFrameEnd=get(q.stats.syncNs)+get(q.stats.backpressureNs);
        ++core.frameNo;
        if(rotateBatches)batchActive=((core.frameNo+1)&16)!=0;
#if defined(_WIN32) && defined(__i386__)
        const bool pairedBlock=(((core.frameNo+1)/16+1)&2)!=0; // A B B A, sixteen presents each
        q.packDraws=!core.timing&&(drawPackets||(replayer.measurePackets&&pairedBlock));
#endif
        // Section provenance is sampled for the diagnostic report. A same-draw
        // constant handoff is independently certified by the device mirror.
        nativeM2Requested=core.timing&&callerLog&&core.frameNo%127==0&&NorthlightM2Draw::verifiedClient&&NorthlightM2Draw::requested.load(std::memory_order_relaxed);
        if(core.timing)core.reportQueryFrame(callerLog);
        if(core.timing){++core.queryWaitFrames;if(core.frameNo%600==0)core.reportQueryWait(callerLog);}
        if(core.timing&&core.frameNo%600==0){if(callerLog)core.texDiag.report(callerLog,core.callerModule,core.frameNo,[](unsigned c){return cmdName((Cmd)c);});else core.texDiag.restart(core.frameNo);}   // 0.3.206 (task 31): the texture readback report, one window per 600 Presents (Diagnostics only); without a log sink the window still restarts (tables and old histories must not grow)
        tuner.sample(q);   // idle pool memory goes back after a quiet window
        trimIdleRings(core);   // 0.3.204 (task 21): ring slices free for kLargeIdleFrames frames go
        trimRetired(core);   // 0.3.204 (task 21): large-buffer slices dropped while the replay thread still read them are freed once it has passed (it just retired a Present)
        const bool pressureNow=q.pressure();
        if(pressureNow&&(!pressureApplied||core.frameNo%60==0))releaseUnderPressure();   // the memory guard asked: give memory back now, not only stop growing
        if(pressureApplied!=pressureNow){
            pressureApplied=pressureNow;
            if(replayer.log){char b[128];std::snprintf(b,sizeof b,"CSTREAM memory pressure %s memMB=%.1f",pressureNow?"on":"off",replayer.memory().total()/1048576.0);replayer.log(b);}
        }
        return result;
    }
    // 0.3.216 (issue #66 follow-up): the sync-storm detector, a logged diagnostic for any cause. The game thread's synchronous round trips (SyncLock and the other tasks, plus the
    // express texture readbacks, which also wait for the replay thread) are counted (the storm test); the slice waits (rename, write, overlap) and backpressure waits are counted apart and only shown ("waits"), not part of the test. They are counted over kStormWindowNs; kStormSyncPerFrame (100) or more per frame is a storm: start and end are
    // logged with the pressure state, and each start counts in syncStorms. It changes nothing: removing the storms is done by design (no shadow is dropped under pressure).
    static constexpr std::uint64_t kStormWindowNs=2000000000ull;static constexpr unsigned kStormSyncPerFrame=100;
    void stormWatch(Queue& q,bool pressureAsked,std::uint64_t now){
        if(stormStartNs_&&now-stormStartNs_<kStormWindowNs)return;
        const std::uint64_t sync=get(q.stats.syncCalls)+get(q.stats.expressReadbacks),waits=get(q.stats.renameWaits)+get(q.stats.writeWaits)+get(q.stats.zcOverlapWaits)+get(q.stats.backpressureWaits);
        const std::uint64_t kinds[]={get(q.stats.census[(std::size_t)Cmd::SyncLock]),get(q.stats.census[(std::size_t)Cmd::SyncUnlock]),get(q.stats.census[(std::size_t)Cmd::SyncGetData]),get(q.stats.expressReadbacks),get(q.stats.dynShadowReadbacks)+get(q.stats.stShadowReadbacks),get(q.stats.texShadowReadbacks)};
        if(!stormStartNs_){stormStartNs_=now;stormSyncAt_=sync;stormWaitAt_=waits;stormFrameAt_=core.frameNo;std::copy(kinds,kinds+6,stormKindsAt_);return;}
        const std::uint64_t frames=core.frameNo-stormFrameAt_;const double perFrame=frames?double(sync-stormSyncAt_)/double(frames):0.0;
        const double waitsPerFrame=frames?double(waits-stormWaitAt_)/double(frames):0.0;
        const double scale=frames?1.0/double(frames):0.0;
        std::uint64_t delta[6];for(unsigned i=0;i<6;++i){delta[i]=kinds[i]-stormKindsAt_[i];stormKindsAt_[i]=kinds[i];}
        const std::uint64_t classified=delta[0]+delta[1]+delta[2]+delta[3],total=sync-stormSyncAt_,other=total>classified?total-classified:0;
        stormStartNs_=now;stormSyncAt_=sync;stormWaitAt_=waits;stormFrameAt_=core.frameNo;
        const bool storm=perFrame>=double(kStormSyncPerFrame);
        if(storm==stormSeen_)return;
        stormSeen_=storm;if(storm)add(q.stats.syncStorms);
        if(replayer.log){char b[640];std::snprintf(b,sizeof b,"CSTREAM sync-storm %s: %.0f syncs/frame (+%.0f slice/backpressure waits/frame) over %llu frames pressure=%d storms=%llu syncKinds/frame[lock=%.3f unlock=%.3f query=%.3f other=%.3f textureExpress=%.3f] readbacks/frame[buffer=%.3f texture=%.3f]",storm?"begins":"ends",perFrame,waitsPerFrame,(unsigned long long)frames,int(pressureAsked),(unsigned long long)get(q.stats.syncStorms),delta[0]*scale,delta[1]*scale,delta[2]*scale,other*scale,delta[3]*scale,delta[4]*scale,delta[5]*scale);replayer.log(b);}
    }
    // The real result of a recorded Present (its command sequence number and ordinal), recorded by the replay thread.
    struct PresentMark {std::uint64_t seq=0,ordinal=0;};
    HRESULT presentResult(const PresentMark& m){const auto& e=core.presentRing[m.ordinal%core.kRing];return e.seq.load()==m.seq?e.hr.load():D3D_OK;}
    unsigned framesAhead()const{return framesAhead_;}

    HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* p) override{
#ifdef NORTHLIGHT_M2_PRODUCER
        if(NorthlightModelGroup::available)NorthlightModelGroup::state.clear();
#endif
        if(!p)return D3DERR_INVALIDCALL;
        const bool profile=callerLog&&callerDiag&&callerDiag();
        const auto start=profile?nowNs():0;
        if(profile){
#ifdef _WIN32
            if(resetTraceCount<32){
                ++resetTraceCount;
                void* stack[12]={};const USHORT count=CaptureStackBackTrace(0,12,stack,nullptr);
                char detail[768];std::snprintf(detail,sizeof detail,"CSTREAM RESET_DETAIL frame=%llu tick=%lu sequence=%u focus=%p active=%p foreground=%p oldWindow=%p newWindow=%p oldSwap=%u newSwap=%u oldAutoDepth=%u newAutoDepth=%u oldDepthFormat=%u newDepthFormat=%u oldFlags=0x%08lx newFlags=0x%08lx oldRefresh=%u newRefresh=%u oldInterval=%u newInterval=%u stackCount=%u",
                    (unsigned long long)core.frameNo,(unsigned long)GetTickCount(),resetTraceCount,GetFocus(),GetActiveWindow(),GetForegroundWindow(),pp.hDeviceWindow,p->hDeviceWindow,unsigned(pp.SwapEffect),unsigned(p->SwapEffect),unsigned(pp.EnableAutoDepthStencil),unsigned(p->EnableAutoDepthStencil),unsigned(pp.AutoDepthStencilFormat),unsigned(p->AutoDepthStencilFormat),(unsigned long)pp.Flags,(unsigned long)p->Flags,pp.FullScreen_RefreshRateInHz,p->FullScreen_RefreshRateInHz,pp.PresentationInterval,p->PresentationInterval,unsigned(count));callerLog(detail);
                for(unsigned i=0;i<count;++i){char entry[384];std::snprintf(entry,sizeof entry,"CSTREAM RESET_STACK frame=%llu sequence=%u index=%u address=%p module=%s",(unsigned long long)core.frameNo,resetTraceCount,i,stack[i],core.callerModule?core.callerModule(stack[i]):"unknown");callerLog(entry);}
            }else if(resetTraceCount==32){++resetTraceCount;callerLog("CSTREAM RESET_STACK suppressed after=32 reason=limit");}
#endif
            // Capture the client caller before crossing to the replay thread.
            char line[768];std::snprintf(line,sizeof line,"CSTREAM RESET begin frame=%llu caller=%s coop=0x%08lx previous=%ux%u/%u windowed=%u msaa=%u/%lu buffers=%u interval=%u requested=%ux%u/%u windowed=%u msaa=%u/%lu buffers=%u interval=%u refresh=%u flags=0x%08lx",
                (unsigned long long)core.frameNo,core.callerModule?core.callerModule(__builtin_return_address(0)):"unknown",(unsigned long)std::uint32_t(core.coopState.load()),
                pp.BackBufferWidth,pp.BackBufferHeight,unsigned(pp.BackBufferFormat),unsigned(pp.Windowed),unsigned(pp.MultiSampleType),(unsigned long)pp.MultiSampleQuality,pp.BackBufferCount,pp.PresentationInterval,
                p->BackBufferWidth,p->BackBufferHeight,unsigned(p->BackBufferFormat),unsigned(p->Windowed),unsigned(p->MultiSampleType),(unsigned long)p->MultiSampleQuality,p->BackBufferCount,p->PresentationInterval,p->FullScreen_RefreshRateInHz,(unsigned long)p->Flags);callerLog(line);
        }
        if(core.creatorLifecycle&&(inPumpedWait||std::this_thread::get_id()!=gameThread))return D3DERR_INVALIDCALL;
        st.clear();recording=false;core.queryBackendThreads.clear();
        HRESULT hr=D3DERR_INVALIDCALL;
        std::uint64_t replayStart=0,replayEnd=0;
        HRESULT cooperative=D3DERR_DEVICELOST;
        const bool ran=lifecycleTask(Cmd::SyncReset,[&](StreamCore& c,auto reset){
            if(profile)replayStart=nowNs();
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
            replayer.clearFrameSnapshot();
#endif
            for(ProxyBase* k:sc0->kids)if(k&&k->inner&&k->refs.load()==0){c.reg.unbindInner(k);k->inner->Release();k->inner=nullptr;}   // one the game still holds keeps its object, as in D3D9   // back buffers must not outlive the swap chain's reset
            replayer.clearVertexBacking();
            c.queryEpoch.fetch_add(1); // invalidate EVENT cache across Reset
            if(beforeCreatorReset)beforeCreatorReset();
            reset();c.coopState.store(cooperative);
            if(afterCreatorReset)afterCreatorReset(hr);
            replayer.resetAudit(hr);
            if(SUCCEEDED(hr)){IDirect3DSwapChain9* sc=nullptr;if(SUCCEEDED(c.target->GetSwapChain(0,&sc))&&sc){sc->GetPresentParameters(&sc0->pp);sc->Release();}}
            ensureBackBuffers(c);
            st.loadDefaults(c.target);c.replayFailure.store(false);if(profile)replayEnd=nowNs();},
            [&]{hr=core.target->Reset(p);PumpScope nested;cooperative=core.target->TestCooperativeLevel();});
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
        policy.beginFrame();
#endif
        if(profile){const auto end=nowNs();char line[384];std::snprintf(line,sizeof line,"CSTREAM RESET end frame=%llu ran=%u result=0x%08lx coop=0x%08lx totalMs=%.3f beforeReplayMs=%.3f replayMs=%.3f afterReplayMs=%.3f",
            (unsigned long long)core.frameNo,unsigned(ran),(unsigned long)std::uint32_t(hr),(unsigned long)std::uint32_t(core.coopState.load()),double(end-start)/1e6,
            replayStart?double(replayStart-start)/1e6:0.0,replayEnd?double(replayEnd-replayStart)/1e6:0.0,replayEnd?double(end-replayEnd)/1e6:0.0);callerLog(line);}
        NorthlightNativeShadowControl::producerPresent();
        if(!ran)return D3DERR_INVALIDCALL;
        if(SUCCEEDED(hr))pp=sc0->pp;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT swapChain,UINT index,D3DBACKBUFFER_TYPE type,IDirect3DSurface9** out) override{
        if(swapChain!=0)return D3DERR_INVALIDCALL;return sc0->GetBackBuffer(index,type,out);}
    HRESULT STDMETHODCALLTYPE CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS*,IDirect3DSwapChain9** out) override{
        if(out)*out=nullptr;add(core.q.stats.createFailures);return D3DERR_NOTAVAILABLE;}   // not supported while streaming (the game never uses it)

    // Pressure used to drain the queue for every streamed asset. Bound the
    // outstanding payload instead. Producer only. A retired tail proves that
    // every create charged to this batch has finished, even across Presents.
    std::uint64_t pressureCreateTail=0;
    unsigned pressureCreateBytes=0,pressureCreateCount=0;
    static unsigned streamingBytes(Cmd id,const CreateArgs& a){
        const auto* v=a.v;
        if(id==Cmd::CreateVertexBuffer||id==Cmd::CreateIndexBuffer)
            return v[0]<=512*1024&&v[3]<=D3::kPoolManaged?v[0]:0;
        if(id!=Cmd::CreateTexture||v[5]!=D3::kPoolManaged||v[3]||v[0]>512||v[1]>512)return 0;
        const auto f=D3::formatInfo(v[4]);if(!f.ok)return 0;
        unsigned w=v[0],h=v[1],bytes=0;
        for(unsigned level=1;;++level){
            bytes+=((w+f.bw-1)/f.bw)*((h+f.bh-1)/f.bh)*f.bytes;
            if(level==v[2]||(w==1&&h==1))break;
            w=w>1?w/2:1;h=h>1?h/2:1;
        }
        return bytes;
    }
    bool admitPressureCreate(Queue& q,unsigned bytes){
        if(!bytes||get(q.stats.createFailures))return false;
        if(q.replayedSeq()>=pressureCreateTail)pressureCreateBytes=pressureCreateCount=0;
        return pressureCreateCount<64&&bytes<=(4u<<20)-pressureCreateBytes;
    }
    template<class P> HRESULT finishCreate(P* proxy,Cmd id,CreateArgs& a,const void* extra,UINT extraBytes,bool forceSync,void** out){
#ifdef NORTHLIGHT_NATIVE_GX
        // Gx retries managed buffers in the default pool on INVALIDCALL.
        // An asynchronous success would leave a proxy without a backing buffer.
        if(exFactory&&proxy->info.pool==D3::kPoolManaged){
            discard(proxy);*out=nullptr;return D3DERR_INVALIDCALL;
        }
#endif
        Queue& q=streamQueue();
        const bool pressure=q.pressure();
        const unsigned charge=pressure?streamingBytes(id,a):0;
        if(forceSync||(pressure&&!admitPressureCreate(q,charge))){
            HRESULT hr=D3DERR_INVALIDCALL;
            const bool ran=runTask(core,[&](StreamCore&){hr=replayer.createNow(a,id,extra);if(SUCCEEDED(hr))afterSyncCreate(proxy);},Cmd::SyncCreate);
            if(!ran||FAILED(hr)){discard(proxy);*out=nullptr;return ran?hr:D3DERR_INVALIDCALL;}
            proxy->readySeq=q.recordedSeq();   // 0.3.206 (task 31): the create ran (the task is the last recorded command)
            proxy->pinDevice();*out=static_cast<typename std::remove_pointer<decltype(firstIface(proxy))>::type*>(proxy);return D3D_OK;
        }
        a.extraBytes=extraBytes;
        auto* p=static_cast<CreateArgs*>(q.reserve((std::uint16_t)id,std::uint32_t(sizeof(CreateArgs)+((extraBytes+7u)&~7u))));
        *p=a;if(extraBytes)std::memcpy(p+1,extra,extraBytes);q.commit();proxy->readySeq=q.recordedSeq();   // 0.3.206 (task 31)
        if(pressure){pressureCreateTail=proxy->readySeq;pressureCreateBytes+=charge;++pressureCreateCount;}
        proxy->pinDevice();*out=static_cast<typename std::remove_pointer<decltype(firstIface(proxy))>::type*>(proxy);
        // Prepare the resource while the caller fills/decodes its data; a lone
        // create must not wait for the next 64-command batch.
        q.publish();return D3D_OK;
    }
    static IDirect3DTexture9* firstIface(StreamTexture*);static IDirect3DCubeTexture9* firstIface(StreamCubeTexture*);static IDirect3DVolumeTexture9* firstIface(StreamVolumeTexture*);
    static IDirect3DVertexBuffer9* firstIface(StreamVertexBuffer*);static IDirect3DIndexBuffer9* firstIface(StreamIndexBuffer*);static IDirect3DSurface9* firstIface(StreamSurface*);
    static IDirect3DVertexDeclaration9* firstIface(StreamVertexDeclaration*);static IDirect3DVertexShader9* firstIface(StreamVertexShader*);static IDirect3DPixelShader9* firstIface(StreamPixelShader*);
    static IDirect3DQuery9* firstIface(StreamQuery*);static IDirect3DStateBlock9* firstIface(StreamStateBlock*);
    template<class P> void afterSyncCreate(P*){}
    void afterSyncCreate(StreamQuery* p){if(p->inner&&!p->dataSize)p->dataSize=static_cast<IDirect3DQuery9*>(p->inner)->GetDataSize();}
    template<class P> void discard(P* p){core.reg.erase(p);delete p;}

    HRESULT STDMETHODCALLTYPE CreateTexture(UINT w,UINT h,UINT levels,DWORD usage,D3DFORMAT fmt,D3DPOOL pool,IDirect3DTexture9** out,HANDLE* shared) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!w||!h)return D3DERR_INVALIDCALL;
        bool synchronous=shared&&(*shared||streamQueue().pressure());
#if defined(_WIN32) && !defined(_WIN64)
        // Choose before constructing the proxy so GetLevelDesc, pitch and
        // the replay command all describe the same texture. Propagate a real
        // allocation failure synchronously instead of returning a dead proxy.
        const bool promoted=legacyTarget.matches(w,h,levels,usage,fmt,pool,shared);
        if(promoted){fmt=D3DFMT_A8R8G8B8;synchronous=true;}
#endif
        StreamTexture* p;try{p=new StreamTexture(&core,w,h,levels,usage,unsigned(fmt),DWORD(pool));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{w,h,levels,usage,unsigned(fmt),unsigned(pool),0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateTexture,a,nullptr,0,synchronous,&o);
#if defined(_WIN32) && !defined(_WIN64)
        if(promoted&&callerLog&&callerDiag&&callerDiag()){
            ++legacyTargets;
            if((legacyTargets&(legacyTargets-1))==0){
                char text[512];std::snprintf(text,sizeof text,"CSTREAM DXVK target 2048x2048 A4R4G4B4 -> A8R8G8B8 count=%u hr=0x%08lx caller=%s",
                    legacyTargets,(unsigned long)hr,core.callerModule?core.callerModule(__builtin_return_address(0)):"unknown");
                callerLog(text);
            }
        }
#endif
        *out=static_cast<IDirect3DTexture9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT w,UINT h,UINT d,UINT levels,DWORD usage,D3DFORMAT fmt,D3DPOOL pool,IDirect3DVolumeTexture9** out,HANDLE* shared) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!w||!h||!d)return D3DERR_INVALIDCALL;
        StreamVolumeTexture* p;try{p=new StreamVolumeTexture(&core,w,h,d,levels,usage,unsigned(fmt),DWORD(pool));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{w,h,d,levels,usage,unsigned(fmt),unsigned(pool),0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateVolumeTexture,a,nullptr,0,shared&&*shared,&o);*out=static_cast<IDirect3DVolumeTexture9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT edge,UINT levels,DWORD usage,D3DFORMAT fmt,D3DPOOL pool,IDirect3DCubeTexture9** out,HANDLE* shared) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!edge)return D3DERR_INVALIDCALL;
        StreamCubeTexture* p;try{p=new StreamCubeTexture(&core,edge,levels,usage,unsigned(fmt),DWORD(pool));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{edge,levels,usage,unsigned(fmt),unsigned(pool),0,0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateCubeTexture,a,nullptr,0,shared&&*shared,&o);*out=static_cast<IDirect3DCubeTexture9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateVertexBuffer(UINT length,DWORD usage,DWORD fvf,D3DPOOL pool,IDirect3DVertexBuffer9** out,HANDLE* shared) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!length)return D3DERR_INVALIDCALL;
        StreamVertexBuffer* p;try{p=new StreamVertexBuffer(&core,length,usage,fvf,DWORD(pool));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{length,usage,fvf,unsigned(pool),shared?1u:0u,0,0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateVertexBuffer,a,nullptr,0,shared&&(*shared||streamQueue().pressure()),&o);*out=static_cast<IDirect3DVertexBuffer9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateIndexBuffer(UINT length,DWORD usage,D3DFORMAT fmt,D3DPOOL pool,IDirect3DIndexBuffer9** out,HANDLE* shared) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!length)return D3DERR_INVALIDCALL;
        StreamIndexBuffer* p;try{p=new StreamIndexBuffer(&core,length,usage,unsigned(fmt),DWORD(pool));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{length,usage,unsigned(fmt),unsigned(pool),0,0,0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateIndexBuffer,a,nullptr,0,shared&&(*shared||streamQueue().pressure()),&o);*out=static_cast<IDirect3DIndexBuffer9*>(o);return hr;}
    HRESULT createSurface(Cmd id,UINT w,UINT h,D3DFORMAT fmt,UINT ms,DWORD msq,UINT sixth,DWORD usage,DWORD pool,IDirect3DSurface9** out,HANDLE* shared){
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!w||!h)return D3DERR_INVALIDCALL;
        Info i;i.w=w;i.h=h;i.fmt=unsigned(fmt);i.usage=usage;i.pool=pool;i.ms=ms;i.msq=msq;
        StreamSurface* p;try{p=new StreamSurface(&core,i);}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{w,h,id==Cmd::CreateOffscreenPlainSurface?unsigned(fmt):unsigned(fmt),id==Cmd::CreateOffscreenPlainSurface?unsigned(pool):ms,msq,sixth,0,0},0};
        if(id==Cmd::CreateOffscreenPlainSurface){a.v[2]=unsigned(fmt);a.v[3]=pool;}
        void* o=nullptr;const HRESULT hr=finishCreate(p,id,a,nullptr,0,shared&&*shared,&o);*out=static_cast<IDirect3DSurface9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateRenderTarget(UINT w,UINT h,D3DFORMAT fmt,D3DMULTISAMPLE_TYPE ms,DWORD msq,WINBOOL lockable,IDirect3DSurface9** out,HANDLE* shared) override{
        return createSurface(Cmd::CreateRenderTarget,w,h,fmt,unsigned(ms),msq,lockable?1u:0u,D3::kUsageRT,D3::kPoolDefault,out,shared);}
    HRESULT STDMETHODCALLTYPE CreateDepthStencilSurface(UINT w,UINT h,D3DFORMAT fmt,D3DMULTISAMPLE_TYPE ms,DWORD msq,WINBOOL discard,IDirect3DSurface9** out,HANDLE* shared) override{
        return createSurface(Cmd::CreateDepthStencilSurface,w,h,D3DFORMAT(NorthlightStream::upgradedDepthFormat(unsigned(fmt))),unsigned(ms),msq,discard?1u:0u,D3::kUsageDS,D3::kPoolDefault,out,shared);}
    HRESULT STDMETHODCALLTYPE CreateOffscreenPlainSurface(UINT w,UINT h,D3DFORMAT fmt,D3DPOOL pool,IDirect3DSurface9** out,HANDLE* shared) override{
        return createSurface(Cmd::CreateOffscreenPlainSurface,w,h,fmt,0,0,0,0,DWORD(pool),out,shared);}
    HRESULT STDMETHODCALLTYPE CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements,IDirect3DVertexDeclaration9** out) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!elements)return D3DERR_INVALIDCALL;
        UINT n=0;while(n<256&&elements[n].Stream!=0xFF)++n;if(n>=256)return D3DERR_INVALIDCALL;++n;   // including the end element
        StreamVertexDeclaration* p;try{p=new StreamVertexDeclaration(&core);p->elements.assign(elements,elements+n);}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{},0};void* o=nullptr;const HRESULT hr=finishCreate(p,Cmd::CreateVertexDeclaration,a,elements,n*UINT(sizeof(D3DVERTEXELEMENT9)),false,&o);*out=static_cast<IDirect3DVertexDeclaration9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD* code,IDirect3DVertexShader9** out) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;const std::size_t tokens=shaderTokens(code);if(!tokens)return D3DERR_INVALIDCALL;
        StreamVertexShader* p;try{p=new StreamVertexShader(&core);p->code.assign(code,code+tokens);}catch(...){return E_OUTOFMEMORY;}
        p->hash=NorthlightShaderTags::fnv1a(code,tokens*4);p->tags=NorthlightShaderTags::triggerTags(p->hash,code,tokens*4);   // from the bytes the game passed: the same ones GetFunction returns
        CreateArgs a{p,{},0};void* o=nullptr;const HRESULT hr=finishCreate(p,Cmd::CreateVertexShader,a,code,UINT(tokens*4),false,&o);*out=static_cast<IDirect3DVertexShader9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreatePixelShader(const DWORD* code,IDirect3DPixelShader9** out) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;const std::size_t tokens=shaderTokens(code);if(!tokens)return D3DERR_INVALIDCALL;
        StreamPixelShader* p;try{p=new StreamPixelShader(&core);p->code.assign(code,code+tokens);}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{},0};void* o=nullptr;const HRESULT hr=finishCreate(p,Cmd::CreatePixelShader,a,code,UINT(tokens*4),false,&o);*out=static_cast<IDirect3DPixelShader9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE CreateQuery(D3DQUERYTYPE type,IDirect3DQuery9** out) override{
        if(!out){   // the D3D9 support probe CreateQuery(type,NULL): the Target's own answer (D3D_OK / D3DERR_NOTAVAILABLE)
            HRESULT hr=D3DERR_INVALIDCALL;
            runTask(core,[&](StreamCore& c){hr=c.target->CreateQuery(type,nullptr);},Cmd::SyncCreate);return hr;}
        *out=nullptr;
        StreamQuery* p;try{p=new StreamQuery(&core,unsigned(type));}catch(...){return E_OUTOFMEMORY;}
        CreateArgs a{p,{unsigned(type),0,0,0,0,0,0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateQuery,a,nullptr,0,p->dataSize==0,&o);*out=static_cast<IDirect3DQuery9*>(o);return hr;}   // unknown query types create synchronously (the data size is the real one)
    HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type,IDirect3DStateBlock9** out) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;
        StreamStateBlock* p;try{p=new StreamStateBlock(&core);}catch(...){return E_OUTOFMEMORY;}
        hookBlock(p);CreateArgs a{p,{unsigned(type),0,0,0,0,0,0,0},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::CreateStateBlock,a,nullptr,0,false,&o);*out=static_cast<IDirect3DStateBlock9*>(o);return hr;}
    HRESULT STDMETHODCALLTYPE BeginStateBlock() override{
        if(recording)return D3DERR_INVALIDCALL;recording=true;Queue& q=streamQueue();q.reserve((std::uint16_t)Cmd::BeginStateBlock,0);q.commit();return D3D_OK;}
    HRESULT STDMETHODCALLTYPE EndStateBlock(IDirect3DStateBlock9** out) override{
        if(!out)return D3DERR_INVALIDCALL;*out=nullptr;if(!recording)return D3DERR_INVALIDCALL;recording=false;
        StreamStateBlock* p;try{p=new StreamStateBlock(&core);}catch(...){return E_OUTOFMEMORY;}
        hookBlock(p);CreateArgs a{p,{},0};void* o=nullptr;
        const HRESULT hr=finishCreate(p,Cmd::EndStateBlock,a,nullptr,0,false,&o);*out=static_cast<IDirect3DStateBlock9*>(o);return hr;}
    void hookBlock(StreamStateBlock* p){p->hook=[this](ProxyBase&,bool apply){if(apply)st.invalidate();};}

    // ---- user-pointer draws: the data is copied (the game's memory is reused at once); the replay sets upIdentity to the game's pointer ----
    // Readers in the mod index UP data from the base pointer and may overread a little: whole vertices (count*stride) are copied
    // and kUpSlack zeroed bytes follow each payload.
    static constexpr std::size_t kUpSlack=64;
    static std::size_t vertexBytes(unsigned count,unsigned stride){return std::size_t(count)*stride;}
    HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE type,UINT primCount,const void* data,UINT stride) override{
        if(!data||!stride||!primCount)return D3DERR_INVALIDCALL;
        onDraw(primCount);Queue& q=streamQueue();
        const std::size_t bytes=vertexBytes(primVerts(unsigned(type),primCount),stride);
        if(sizeof(DrawUPArgs)+bytes+kUpSlack<=MaxInlinePayload){
            auto* a=static_cast<DrawUPArgs*>(q.reserve((std::uint16_t)Cmd::DrawPrimitiveUP,std::uint32_t(sizeof(DrawUPArgs)+bytes+kUpSlack)));
            *a=DrawUPArgs{unsigned(type),primCount,stride,UINT(bytes),1,data};std::memcpy(a+1,data,bytes);std::memset(reinterpret_cast<unsigned char*>(a+1)+bytes,0,kUpSlack);q.commit();st.afterUserPointerDraw(false);return D3D_OK;}
        if(Block* b=q.tryAllocBlock(bytes+kUpSlack)){
            auto* a=static_cast<DrawUPArgs*>(q.reserveWithBlock((std::uint16_t)Cmd::DrawPrimitiveUP,sizeof(DrawUPArgs),b));
            *a=DrawUPArgs{unsigned(type),primCount,stride,UINT(bytes),0,data};b->used=std::uint32_t(bytes);std::memcpy(b->data(),data,bytes);std::memset(b->data()+bytes,0,kUpSlack);q.commit();st.afterUserPointerDraw(false);return D3D_OK;}
        add(q.stats.passThrough[unsigned(PassReason::Budget)]);
        HRESULT hr=D3DERR_INVALIDCALL;
        runTask(core,[&](StreamCore& c){upIdentity=data;hr=c.target->DrawPrimitiveUP(type,primCount,data,stride);upIdentity=nullptr;},Cmd::SyncUpDraw);
        st.afterUserPointerDraw(false);return hr;}
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type,UINT minIndex,UINT numVertices,UINT primCount,const void* indices,D3DFORMAT indexFormat,const void* data,UINT stride) override{
        if(!data||!indices||!stride||!primCount)return D3DERR_INVALIDCALL;
        onDraw(primCount);Queue& q=streamQueue();
        const std::size_t indexBytes=std::size_t(primVerts(unsigned(type),primCount))*(unsigned(indexFormat)==D3::kFmtIndex32?4:2),
                          vbytes=vertexBytes(minIndex+numVertices,stride),total=((indexBytes+7u)&~std::size_t(7))+vbytes+kUpSlack;
        auto fill=[&](unsigned char* base){std::memcpy(base,indices,indexBytes);std::memcpy(base+((indexBytes+7u)&~std::size_t(7)),data,vbytes);std::memset(base+((indexBytes+7u)&~std::size_t(7))+vbytes,0,kUpSlack);};
        DrawIUPArgs args{unsigned(type),minIndex,numVertices,primCount,unsigned(indexFormat),stride,UINT(indexBytes),UINT(vbytes),data};
        if(sizeof(DrawIUPArgs)+total<=MaxInlinePayload){
            auto* a=static_cast<DrawIUPArgs*>(q.reserve((std::uint16_t)Cmd::DrawIndexedPrimitiveUP,std::uint32_t(sizeof(DrawIUPArgs)+total)));
            *a=args;fill(reinterpret_cast<unsigned char*>(a+1));q.commit();st.afterUserPointerDraw(true);return D3D_OK;}
        if(Block* b=q.tryAllocBlock(total)){
            auto* a=static_cast<DrawIUPArgs*>(q.reserveWithBlock((std::uint16_t)Cmd::DrawIndexedPrimitiveUP,sizeof(DrawIUPArgs),b));
            *a=args;b->used=std::uint32_t(total);fill(b->data());q.commit();st.afterUserPointerDraw(true);return D3D_OK;}
        add(q.stats.passThrough[unsigned(PassReason::Budget)]);
        HRESULT hr=D3DERR_INVALIDCALL;
        runTask(core,[&](StreamCore& c){upIdentity=data;hr=c.target->DrawIndexedPrimitiveUP(type,minIndex,numVertices,primCount,indices,indexFormat,data,stride);upIdentity=nullptr;},Cmd::SyncUpDraw);
        st.afterUserPointerDraw(true);return hr;}
    static unsigned primVerts(unsigned type,unsigned n){switch(type){case 1:return n;case 2:return n*2;case 3:return n+1;case 4:return n*3;default:return n+2;}}

    // ---- accessors for the DLL wiring and the tests ----
    StreamCore& streamCore(){return core;}
    Replayer& replayerOf(){return replayer;}
    StreamState& stateOf(){return st;}
    StreamSwapChain* swapChain0(){return sc0;}
    std::uint64_t draws()const{return drawOrdinal;}

private:
    std::unique_ptr<StreamCore> coreOwner;StreamCore& core;Replayer replayer;StreamState st;std::function<void()> restoreOwner;
    std::function<void()> beforeCreatorReset;
    std::function<void(HRESULT)> afterCreatorReset;
    std::function<void()> beforeCreatorRelease;
    IDirect3D9* parent;D3DCAPS9 caps{};D3DDEVICE_CREATION_PARAMETERS creation{};D3DPRESENT_PARAMETERS pp{};
#if defined(_WIN32) && !defined(_WIN64)
    NorthlightLegacyTarget legacyTarget;
    unsigned legacyTargets=0;
#endif
    StreamSwapChain* sc0=nullptr;std::atomic<LONG> refs{1};
    bool recording=false,pressureApplied=false,filter=true;std::uint64_t stormStartNs_=0,stormSyncAt_=0,stormWaitAt_=0,stormFrameAt_=0,stormKindsAt_[6]{};bool stormSeen_=false;BOOL cursorVisible=0;void* hCursor=nullptr;std::mutex cursorMutex;CursorApi cursor=CursorApi::native();unsigned getsSincePublish=0;std::uint64_t frameEnd=0,waitsAtFrameEnd=0;std::uint64_t drawOrdinal=0;
    unsigned framesAhead_=1;PresentMark presentHist[kMaxFramesAhead];   // 0.3.200 (pipeline): see presentCommon
#ifdef NORTHLIGHT_NATIVE_GX
    bool exFactory=false;
    LinkedLiquid recordedLiquid;
#endif
    std::thread::id gameThread=std::this_thread::get_id();
    PoolTuner tuner;TriggerPolicy policy;bool (*capture)(GameSnapshot&,Trigger,std::uint64_t)=nullptr;
    SnapshotCompleted snapshotCompleted=nullptr;void* snapshotSink=nullptr;
    SnapshotObserved snapshotObserved=nullptr;
    // 0.3.200 (frame skip): a swap chain's back buffer (the frame's own image); a texture level or cube face (sampled later: never a skippable depth target).
    // A frame may be skipped only while every draw and clear lands in a back buffer and a standalone depth surface.
    static bool backBuffer(const ProxyBase* p){return p&&p->parent&&p->parent->kind==Kind::SwapChain;}
    static bool textureLevel(const ProxyBase* p){return p&&p->parent&&p->parent->kind!=Kind::SwapChain;}
    bool offscreenTargets()const{
        if(!st.rtKnown[0]||!backBuffer(st.rt[0])||!st.dsKnown||textureLevel(st.ds))return true;
        for(unsigned i=1;i<StreamState::kRTs;++i)if(!st.rtKnown[i]||st.rt[i])return true;
        return false;}

#ifdef NORTHLIGHT_WATER
    std::function<WaterHostFrameRef(const D3DVIEWPORT9&)> captureWaterFrame;
    WaterHostFrameRef worldWaterFrame;
#ifdef _WIN64
    std::shared_ptr<const NorthlightTideglassX64::Inputs> worldWater64;
    std::function<std::shared_ptr<const NorthlightTideglassX64::Inputs>()> captureWater64;
#endif
#endif
    StreamDevice(IDirect3DDevice9* target,IDirect3D9* par,const D3DPRESENT_PARAMETERS* p,Options opt)
        :coreOwner(new StreamCore(opt.budget)),core(*coreOwner),replayer(core,SnapshotPool::capFor(clampFramesAhead(opt.framesAhead))),parent(par),framesAhead_(clampFramesAhead(opt.framesAhead)),capture(opt.capture),snapshotCompleted(opt.snapshotCompleted),snapshotSink(opt.snapshotSink),snapshotObserved(opt.snapshotObserved){
#if defined(_WIN32) && !defined(_WIN64)
        legacyTarget=opt.legacyTarget;
#endif
        core.target=target;core.game=this;core.framesAhead=framesAhead_;core.logLine=nullptr;core.callerModule=opt.callerModule;core.queryCaller=opt.queryCaller;core.occlusionLocal=opt.occlusionLocal;callerLog=opt.log;callerDiag=opt.diagnostics;core.readBackLock=opt.readBackLock;st.core=&core;
        core.q.responsivePublication(true);
        core.allowSurfaceLock=opt.allowSurfaceLock;
        if(opt.cursorApi)cursor=*opt.cursorApi;
#ifdef NORTHLIGHT_WATER
        captureWaterFrame = std::move(opt.captureWater);
#ifdef _WIN64
        captureWater64 = std::move(opt.captureWater64);
#endif
#endif
#ifdef NORTHLIGHT_NATIVE_GX
        exFactory=opt.exFactory;
#endif
        core.creatorLifecycle=opt.creatorLifecycle;
        if(core.creatorLifecycle){
            beforeCreatorReset=std::move(opt.beforeCreatorReset);
            afterCreatorReset=std::move(opt.afterCreatorReset);
            beforeCreatorRelease=std::move(opt.beforeCreatorRelease);
        }
        replayer.canReserveVertex=opt.canReserveVertex;
        replayer.prepareVertexReuse=opt.prepareVertexReuse;
        core.queryThreadLog=opt.log;
        restoreOwner=opt.threadStart;replayer.frameSkip=opt.frameSkip!=0;replayer.threadStart=std::move(opt.threadStart);replayer.log=opt.log;replayer.diagnostics=opt.diagnostics;replayer.idleProfiling=opt.idleProfiling;filter=opt.filterRedundant;
        replayer.indexedPair=std::move(opt.indexedPair);
        replayer.indexedPairAllowed=opt.indexedPairAllowed;
        replayer.particlePair=std::move(opt.particlePair);
        replayer.indexedRanges=opt.indexedRanges;
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_PROFILE_BUILD)
        if(NorthlightM2Draw::verifiedClient&&replayer.indexedPair&&opt.indexedPairAllowed&&!replayer.particlePair){
            const auto* mode=std::getenv("NORTHLIGHT_M2_DRAW_BATCH");
            batchActive=mode&&!std::strcmp(mode,"1");
            rotateBatches=mode&&!std::strcmp(mode,"rotate");
        }
        if(opt.allowDrawPackets&&NorthlightM2Draw::verifiedClient&&opt.packetGate&&opt.directReplay&&!opt.creatorLifecycle&&
           !opt.frameSkip&&!replayer.particlePair&&(!replayer.indexedPair||opt.indexedPairAllowed)&&
           !batchActive&&!rotateBatches){
            const auto* mode=std::getenv("NORTHLIGHT_DRAW_PACKETS");
            drawPackets=mode&&!std::strcmp(mode,"1");
            replayer.measurePackets=mode&&!std::strcmp(mode,"rotate");
            replayer.packetInstances=(drawPackets||replayer.measurePackets)&&replayer.indexedPair&&
                opt.indexedPairAllowed&&opt.groupModels&&*opt.groupModels;
        }
#endif
#if defined(NORTHLIGHT_GEOMETRY_HANDOFF) && defined(_WIN32) && defined(__i386__)
        if(NorthlightM2Draw::verifiedClient&&opt.directReplay&&!opt.creatorLifecycle)
            core.geometry=NorthlightGeometry::parse(std::getenv("NORTHLIGHT_GEOMETRY_HANDOFF"));
#endif
        replayer.quadUploads=opt.quadUploads;
        replayer.packetGate=opt.packetGate;
        replayer.groupModels=opt.groupModels;
        if(kDirectReplay&&opt.directReplay&&opt.extension&&opt.rawOf){core.ext=opt.extension;auto f=opt.rawOf;core.reg.rawOf=[f](IUnknown* e,Kind k){return f(e,unsigned(k));};}
        if(p)pp=*p;
        sc0=new StreamSwapChain(&core);sc0->baseline=1;sc0->pp=pp;
        const UINT n=pp.BackBufferCount?pp.BackBufferCount:1;sc0->kids.assign(n,nullptr);
        parent->AddRef();
    }
    void abandon(){   // init failed and the thread is gone: free every proxy (their Target objects were released) without a queue
        st.clear();std::vector<ProxyBase*> all;core.reg.takeAll(all);for(ProxyBase* p:all)delete p;sc0=nullptr;
        if(parent)parent->Release();parent=nullptr;
    }
    // Replay thread: the swap chain's back-buffer proxies exist from the start (so a Get of the default render target returns
    // the same object GetBackBuffer does) and follow every Reset: cached, unreferenced (use 0) until the game or a bind takes one.
    void ensureBackBuffers(StreamCore& c){
        auto* sc=static_cast<IDirect3DSwapChain9*>(sc0->inner);if(!sc)return;
        const UINT n=sc0->pp.BackBufferCount?sc0->pp.BackBufferCount:1;
        if(sc0->kids.size()<n)sc0->kids.resize(n,nullptr);
        for(UINT i=0;i<UINT(sc0->kids.size());++i){
            ProxyBase* k=sc0->kids[i];
            if(!k){Info in;in.w=sc0->pp.BackBufferWidth;in.h=sc0->pp.BackBufferHeight;in.fmt=unsigned(sc0->pp.BackBufferFormat);in.usage=D3::kUsageRT;in.pool=D3::kPoolDefault;in.ms=unsigned(sc0->pp.MultiSampleType);in.msq=sc0->pp.MultiSampleQuality;
                   k=new StreamSurface(&c,in,sc0,nullptr);k->refs.store(0);k->use.store(0);sc0->kids[i]=k;}
            k->info.w=sc0->pp.BackBufferWidth;k->info.h=sc0->pp.BackBufferHeight;k->info.fmt=unsigned(sc0->pp.BackBufferFormat);
            k->info.ms=unsigned(sc0->pp.MultiSampleType);k->info.msq=sc0->pp.MultiSampleQuality;
            if(k->inner)continue;
            IDirect3DSurface9* b=nullptr;
            if(i<n&&SUCCEEDED(sc->GetBackBuffer(i,(D3DBACKBUFFER_TYPE)0,&b))&&b){c.reg.bindInner(k,b);k->dead.store(false);}else k->dead.store(true);
        }
    }
    // Under memory pressure (queue budget halved): trim every idle chunk and Block, the scratch slots, the spare level allocations and the free ring slices.
    // 0.3.216 (issue #66 follow-up): no shadow (buffer, large, texture) is dropped or capped any more: losing one costs a synchronous readback at its next lock.
    // Everything here is game-thread or pool-locked state: nothing the replay thread may read.
    void releaseUnderPressure(){
        trimIdleStorage(core);
    }
    void finalRelease(){
        st.clear();sc0->comRelease();   // binds and the swap chain's own reference go; the Destroys run before the Target's release
        if(core.creatorLifecycle){
            if(beforeCreatorRelease)runTask(core,[&](StreamCore&){beforeCreatorRelease();},Cmd::SyncRelease);
            replayer.stop();
            if(restoreOwner)restoreOwner();
            core.target->Release();core.target=nullptr;
        }else{
            runTask(core,[&](StreamCore& c){c.target->Release();c.target=nullptr;},Cmd::SyncRelease);
            replayer.stop();
        }
        NorthlightNativeShadowControl::producerPresent();
        innerOf=nullptr;activeCore.store(nullptr,std::memory_order_release);
#ifdef NORTHLIGHT_REPLAY_STAND
        StandInputs::textureAliasGeneration=nullptr;
#endif
        if(hCursor){cursor.destroy(hCursor);hCursor=nullptr;}
        IDirect3D9* p=parent;
        delete this;
        if(p)p->Release();
    }
    bool batchActive=false,rotateBatches=false;
    bool drawPackets=false;
    unsigned batchDraws=0,joinedDraws=0,joinedUploads=0;
    std::uint16_t packetFlags=0;
    NorthlightM2Draw::ProducerStats m2Sections;
    NorthlightM2Draw::GroupedStats m2Grouped;
    NorthlightWorldBatch12340::Stats worldBatches;
    bool nativeM2Requested=false;
    void onDraw(unsigned){
#ifdef NORTHLIGHT_NATIVE_GX
        // Coalesce the engine's set/reset pairs across adjacent liquid tiles.
        const auto liquid=drawLiquid;
        if(liquid.bank!=recordedLiquid.bank||liquid.id!=recordedLiquid.id){
            auto& q=core.q;
            auto* p=static_cast<LinkedLiquid*>(q.reserve(std::uint16_t(Cmd::LinkedLiquid),sizeof(LinkedLiquid)));
            *p=recordedLiquid=liquid;q.commit();
        }
#endif
        ++drawOrdinal;if(!capture)return;
        const StreamVertexShader* v=st.vs?static_cast<StreamVertexShader*>(st.vs):nullptr;
        const unsigned tags=v?drawTags(v->tags,v->hash,learnedUiVsHash.load(std::memory_order_relaxed)):0;
        bool mainWorld=false,mainMenu=false;
        if(!policy.world&&(tags&NorthlightShaderTags::kTriggerWorld)){
            // SetRenderTarget and StateBlock::Apply can invalidate cached state.
            // Recover it through the ordered device Get path, never infer defaults.
            if(!st.viewport.known){D3DVIEWPORT9 vp{};if(SUCCEEDED(GetViewport(&vp)))st.viewport.learn(vp);}
            if(st.viewport.known&&NorthlightWorldDrawDomain::classify(0.f,NorthlightWorldDrawDomain::kWorldMaxZ,st.viewport.v.MinZ,st.viewport.v.MaxZ)==NorthlightWorldDrawDomain::Band::World){
                for(auto state:{D3DRS_ZENABLE,D3DRS_ZFUNC})if(!st.rs[state].known){DWORD value=0;if(SUCCEEDED(GetRenderState(state,&value)))st.rs[state].learn(value);}
                mainWorld=st.viewport.known&&st.rs[D3DRS_ZENABLE].known&&st.rs[D3DRS_ZFUNC].known&&
                    NorthlightWorldDrawDomain::mainWorldDraw(st.rs[D3DRS_ZENABLE].v,st.rs[D3DRS_ZFUNC].v,st.viewport.v.MinZ,st.viewport.v.MaxZ);
            }
        }
        if(!policy.menu&&(tags&NorthlightShaderTags::kWorld)&&!(tags&(NorthlightShaderTags::kTriggerWorld|NorthlightShaderTags::kUi))){
            if(!st.rtKnown[0]){IDirect3DSurface9* target=nullptr;if(SUCCEEDED(GetRenderTarget(0,&target))){StreamState::bind(st.rt[0],ProxyBase::of(target));st.rtKnown[0]=true;if(target)target->Release();}}
            if(!st.viewport.known){D3DVIEWPORT9 vp{};if(SUCCEEDED(GetViewport(&vp)))st.viewport.learn(vp);}
            for(auto state:{D3DRS_ZENABLE,D3DRS_ZFUNC})if(!st.rs[state].known){DWORD value=0;if(SUCCEEDED(GetRenderState(state,&value)))st.rs[state].learn(value);}
            mainMenu=st.viewport.known&&st.rs[D3DRS_ZENABLE].known&&st.rs[D3DRS_ZFUNC].known&&
                st.rtKnown[0]&&backBuffer(st.rt[0])&&st.viewport.v.X==0&&st.viewport.v.Y==0&&
                st.viewport.v.Width==st.rt[0]->info.w&&st.viewport.v.Height==st.rt[0]->info.h&&
                NorthlightWorldDrawDomain::menuModelDraw(st.rs[D3DRS_ZENABLE].v,st.rs[D3DRS_ZFUNC].v,st.viewport.v.MinZ,st.viewport.v.MaxZ,true);
        }
        takeSnapshot(policy.onDraw(tags,mainWorld,mainMenu));
    }
    void takeSnapshot(Trigger t){
        if(t==Trigger::None||!capture)return;
        Queue& q=core.q;
        const bool detail=core.idleLog&&*core.idleLog;
        const std::uint64_t t0=core.timing||detail?nowNs():0;
        const auto stamp=[&](){return detail?nowNs():std::uint64_t(0);};
        const auto depth=detail?q.recordedSeq()-q.replayedSeq():0;
        // A short published backlog can drain during world capture. Release
        // the sealed prefix now, keeping normal draw batching elsewhere.
        // The world and water reads can outlast more than one 64-command
        // batch. Make every sealed command visible before that read starts.
        const auto snapshotBacklog=t==Trigger::World?UINT32_MAX:kAutoPublishCommands;
        const auto prefix=q.publishBeforeWork(snapshotBacklog);
        const auto prefixed=stamp();
        GameSnapshot* s=replayer.snapshots.acquire();
        const auto acquired=stamp();
        auto captured=acquired,water=acquired,observed=acquired;
        auto finish=[&](const char* result,unsigned published){
            if(!t0)return;
            const auto end=nowNs();
            if(core.timing)own(q.stats.snapNs,end-t0);
            if(!detail||end<t0||(end-t0<8000000&&core.frameNo%120!=0))return;
            try{
                char line[640];
                std::snprintf(line,sizeof line,"CSTREAM SNAPSHOT_PHASE producerFrame=%llu trigger=%s result=%s startNs=%llu endNs=%llu depth=%llu prefix=%u published=%u prefixMs=%.3f acquireMs=%.3f captureMs=%.3f waterMs=%.3f observersMs=%.3f publishMs=%.3f wallMs=%.3f",
                    (unsigned long long)core.frameNo,triggerName(t),result,(unsigned long long)t0,(unsigned long long)end,
                    (unsigned long long)depth,prefix,published,double(prefixed-t0)/1e6,double(acquired-prefixed)/1e6,
                    double(captured-acquired)/1e6,double(water-captured)/1e6,double(observed-water)/1e6,
                    double(end-observed)/1e6,double(end-t0)/1e6);
                (*core.idleLog)(line);
            }catch(...){}
        };
        if(!s){finish("no-slot",0);return;}
        if(!capture(*s,t,drawOrdinal)){
            captured=water=observed=stamp();replayer.snapshots.release(s);finish("skipped",0);return;
        }
        captured=stamp();
#ifdef NORTHLIGHT_WATER
        if(t==Trigger::World&&captureWaterFrame&&st.viewport.known){
            const auto start=t0?nowNs():0;
            worldWaterFrame=captureWaterFrame(st.viewport.v);
            if(start)own(core.q.stats.waterSnapNs,nowNs()-start);
        }
        if(t==Trigger::World||t==Trigger::Ui)s->waterFrame=worldWaterFrame;
#ifdef _WIN64
        if(t==Trigger::World&&captureWater64)worldWater64=captureWater64();
        if(t==Trigger::World||t==Trigger::Ui)s->water64=worldWater64;
#endif
#endif
        water=stamp();
        if(snapshotCompleted)snapshotCompleted(snapshotSink,*s,reinterpret_cast<std::uintptr_t>(this),core.presentsRecorded.load(std::memory_order_relaxed),core.queryEpoch.load(std::memory_order_acquire),Replayer::currentTid());
        if(snapshotObserved)snapshotObserved(snapshotSink,*s,reinterpret_cast<std::uintptr_t>(this),core.presentsRecorded.load(std::memory_order_relaxed),core.queryEpoch.load(std::memory_order_acquire),Replayer::currentTid());
        observed=stamp();
        auto* p=static_cast<GameSnapshot**>(q.reserve((std::uint16_t)Cmd::Snapshot,sizeof(GameSnapshot*)));*p=s;q.commit();
        finish("ok",q.publishBeforeWork(snapshotBacklog));
    }
    void written(ProxyBase* p){
        if(!p)return;
        switch(p->kind){
        case Kind::Surface:markGpuWritten(core,*static_cast<StreamSurface*>(p)->subp);break;
        case Kind::Texture:for(auto& s:static_cast<StreamTexture*>(p)->subs)markGpuWritten(core,s);break;
        case Kind::CubeTexture:for(auto& s:static_cast<StreamCubeTexture*>(p)->subs)markGpuWritten(core,s);break;
        case Kind::VolumeTexture:for(auto& s:static_cast<StreamVolumeTexture*>(p)->subs)markGpuWritten(core,s);break;
        case Kind::VertexBuffer:markBufferGpuWritten(*p,static_cast<StreamVertexBuffer*>(p)->buf);break;
        default:break;
        }
    }
    void constF(StreamState::FloatBank& b,UINT r,const float* d,UINT n){if(recording||!d||r>=StreamState::FloatBank::kRegs)return;if(n>StreamState::FloatBank::kRegs-r)n=StreamState::FloatBank::kRegs-r;NorthlightShaderRows::copy(b.at(r),d,n);b.setKnown(r,n);}   // 0.3.204 (task 21): one copy and word-wise bits (a range past the end is clamped, as before)
    void constI(StreamState::VsI* regs,UINT r,const int* d,UINT n){if(recording||!d)return;for(UINT i=0;i<n&&r+i<16;++i){regs[r+i].known=true;std::memcpy(regs[r+i].v,d+4*i,16);}}
    void constB(Slot<BOOL>* regs,UINT r,const WINBOOL* d,UINT n){if(recording||!d)return;for(UINT i=0;i<n&&r+i<16;++i)regs[r+i].set(d[i]);}
    bool getF(const StreamState::FloatBank& b,UINT r,float* d,UINT n,HRESULT& hr){
        if(!d||r>StreamState::FloatBank::kRegs||n>StreamState::FloatBank::kRegs-r||!b.allKnown(r,n))return false;   // (r+n could wrap)
        std::memcpy(d,b.at(r),std::size_t(n)*16);hr=D3D_OK;return hit();}
    bool getI(StreamState::VsI* regs,UINT r,int* d,UINT n,HRESULT& hr){
        if(!d||r>16||n>16-r)return false;for(UINT i=0;i<n;++i)if(!regs[r+i].known)return false;
        for(UINT i=0;i<n;++i)std::memcpy(d+4*i,regs[r+i].v,16);hr=D3D_OK;return hit();}
    bool getB(Slot<BOOL>* regs,UINT r,WINBOOL* d,UINT n,HRESULT& hr){
        if(!d||r>16||n>16-r)return false;for(UINT i=0;i<n;++i)if(!regs[r+i].known)return false;
        for(UINT i=0;i<n;++i)d[i]=regs[r+i].v;hr=D3D_OK;return hit();}
};

inline HRESULT STDMETHODCALLTYPE StreamSwapChain::Present(const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty,DWORD flags){
    return static_cast<StreamDevice*>(core->game)->presentCommon(this,src,dst,window,dirty,flags);}
inline HRESULT STDMETHODCALLTYPE StreamSwapChain::GetBackBuffer(UINT index,D3DBACKBUFFER_TYPE type,IDirect3DSurface9** out){
    if(!out)return D3DERR_INVALIDCALL;*out=nullptr;
    if(index>=kids.size()||unsigned(type)!=0)return D3DERR_INVALIDCALL;
    auto* kid=static_cast<StreamSurface*>(kids[index]);
    if(!kid){
        Info i;i.w=pp.BackBufferWidth;i.h=pp.BackBufferHeight;i.fmt=unsigned(pp.BackBufferFormat);i.usage=D3::kUsageRT;i.pool=D3::kPoolDefault;i.ms=unsigned(pp.MultiSampleType);i.msq=pp.MultiSampleQuality;
        try{kid=new StreamSurface(core,i,this,nullptr);}catch(...){return E_OUTOFMEMORY;}
        kids[index]=kid;adoptKid();recordDerive(*core,this,kid,DeriveBackBuffer,index,unsigned(type));
    }else kid->comAddRef();
    *out=kid;return D3D_OK;
}
}
