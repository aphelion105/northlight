// Client-local D3D9 extension. Signature-gated world context and BLP loop guard; no game launch code.
#define WIN32_LEAN_AND_MEAN
#include "utf8_path.h"
#include "shader_lookup_table.h"
#include "ui_draw_diagnostic.h"
#include <windows.h>
#include <d3d9.h>
#ifdef NORTHLIGHT_PROFILE_BUILD
#include "crowd_visibility_probe.h"
#endif
#include <cstdio>
#include <cstdarg>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <vector>
#include <unordered_map>
#include <chrono>
#include <future>
#include <algorithm>
#include "sky_composition_renderer.h"
#include "native_sky_flash.h"
#include "sky_material_catalog.h"
#include "sky_mip_hash.h"
#include "atlas_upload_proof.h"
#include "forwarders.h"
#include "device_mirror.h"
#include "accelerated_crowd.h"
#include "mirror_audit_schedule.h"
#include "native_local_light_probe.h"
#include "async_memory_diagnostics.h"
#include "geometry_memory.h"
#include "capture_readback_budget.h"
#include "process_memory_windows.h"
#include "mirror_guarded_device.h"
#include "mirror_resources.h"
#include "tracked_buffers.h"
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
#include "stream_cache_placement.h"
#endif
#include "game_particle_pair.h"
#include "mirror_write_hook.h"
#include "signatures.h"
#include "shader_tags.h"
#include "stream_hooks.h"
#include "settings_service.h"
#include "vulkan_hdr_status.h"
#include "settings_overlay.h"
#include "shader_warmup_overlay.h"
#include "vulkan_panel_session.h"
#include "build_identity.h"
#ifdef NORTHLIGHT_NATIVE_GX
#include "vulkan_settings_fields.h"
#endif
#include "performance_monitor.h"
#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_PROFILE_BUILD) && !defined(NORTHLIGHT_REPLAY_STAND)
#define NORTHLIGHT_M2_PRODUCER
#include "native_model_group.h"
#endif
#include "stream_device.h"
#include "compiled_shaders.h"
#include "projection.h"
#include "world_draw_domain.h"
#include "draw_world_state.h"
#include "extension_guard.h"
#include "backend_policy.h"
#ifdef NORTHLIGHT_NATIVE_GX
#include "native_client.h"
#include "native_vulkan_timing.h"
#include "shadow_counter_options.h"
#endif
#include "native_device_caps.h"
#include "upload_lock.h"
#include "lock_meter.h"
#include "cpu_simd.h"
#include "replay_copies.h"
#include "dxvk_compatibility.h"
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN64)
#include "dxvk_timestamp_calibration.h"
#endif
#include "dxvk_engine_name.h"
#include "backend_loader.h"
#include "blp_mip_guard.h"
#include "native_shadow_control_windows.h"
#include "native_view_distance.h"
#include "glue_lighting_selection.h"
#include "native_m2_palette.h"
#include "native_render_math.h"
#include "native_m2_workers.h"
#include "native_m2_sort.h"
#include "native_particle_quads.h"
#include "native_particle_step.h"
#include "native_more_lights.h"
#include "native_more_light_renderer.h"
#include "art_inputs_guard.h"
#include "frame_intervals.h"
#include "effect_switches.h"
#include "diagnostics_switch.h"
#include "diagnostic_capture_request.h"
#include "qa_scene_capture.h"
#include "render_thread_probe.h"
#include "effects_buckets.h"
#include "contact_ao_pass.h"
#include "draw_gates.h"
#include "weather_state.h"
#include "ui_boundary.h"
#include "weather_detect.h"
#include "weather_memory.h"
#include "translucent_depth.h"
#include "effect_coverage.h"
#include "name_stencil.h"
#include "unlit_receiver.h"
#include "log_rotation.h"
#include "memory_guard.h"
#include "address_space_snapshot.h"
#include "gi_texel_window.h"
#if defined(NORTHLIGHT_MEMMAP_SITES)
#include "static_shadow_alpha.h"
#include "transient_storage.h"
#endif
#include "memory_switches.h"
#include "northlight_mem.h"
#include "m2_shader_families.h"
#include "native_shadow_observation.h"
#ifndef NORTHLIGHT_REPLAY_STAND
#include "native_capture_windows.h"
#endif
#include "ao_actor_stencil.h"
#include "ao_actor_policy.h"
#include "actor_draw_policy.h"
#ifdef NORTHLIGHT_EXTERNAL_ASSETS
#include "renderer_assets.h"
#include "renderer_shader_catalog.h"
#endif

// 0.3.181 (r90): the DLL's one memcmp. This strong definition overrides zig compiler_rt's weak byte
// loop for every call site in all four TUs (libc++ included) and returns the same value for every
// input (northlight_mem.h). no_builtin: its body must not turn back into a memcmp call. Not exported.
#ifndef NORTHLIGHT_NATIVE_GX
extern "C" __attribute__((no_builtin("memcmp"),no_builtin("bcmp"))) int memcmp(const void* a,const void* b,size_t n){return NorthlightMem::compare(a,b,n);}
#endif

#ifdef NORTHLIGHT_WATER
#include "../../tideglass/integrations/northlight/water_bridge.h"
#include "tideglass_ground_wetness.h"
#ifdef _WIN64
#include "tideglass_puddle_ground.h"
#endif
#ifndef _WIN64
#include "liquid_bounds_cache.h"
#endif
#ifdef _WIN64
#include "tideglass_x64_client.h"
#include "tideglass_surface_inputs.h"
#endif
#endif
#include "renderer_startup.h"
static LONG deviceSerial=0,liveDevices=0;
static NorthlightBackend::Kind selectedBackend=NorthlightBackend::Kind::Legacy;
static std::string materialCacheBackendIdentity;
static bool materialCacheAsyncReadback=false;
static bool backendHdrBaseComposite=false,backendPointPipelinePrewarm=false,backendPointCopyClear=false;
static bool backendHdrExpandedMaterial=false,backendTemporalZeroWeight=false;
#ifndef _WIN64
static bool backendX86Dxvk32=false;
#endif
#include "renderer_log.h"
#if !defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
#define NORTHLIGHT_LIVE_QA
#include "live_qa_capture.h"
#endif
// CPU wall-time samples include driver calls but never wait on the GPU.
// 0.3.175 (S3): the clock of the effects buckets (effects_buckets.h), RenderProfile sample frames only.
static std::int64_t qpcNow(){LARGE_INTEGER t;QueryPerformanceCounter(&t);return t.QuadPart;}
static bool useWineVirtualMemoryBias(){
    static const bool wine=GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version")!=nullptr;
    return wine;
}
struct CpuScope {
    LONGLONG* elapsed;LARGE_INTEGER start={};
    static inline unsigned long long reads=0; /* clock reads of active scopes (RenderProfile: timer overhead) */
    explicit CpuScope(LONGLONG* output):elapsed(output){if(elapsed){QueryPerformanceCounter(&start);reads+=2;}}
    ~CpuScope(){if(elapsed){LARGE_INTEGER end;QueryPerformanceCounter(&end);*elapsed+=end.QuadPart-start.QuadPart;}}
};
static NorthlightMemoryDiagnostics::Sample queryMemoryDiagnostic(void*) {
    using Clock=std::chrono::steady_clock;
    const auto started=Clock::now();NorthlightMemoryDiagnostics::Sample sample;
    MEMORYSTATUSEX memory={};memory.dwLength=sizeof memory;
    if(GlobalMemoryStatusEx(&memory)){
        sample.availableVirtual=memory.ullAvailVirtual;sample.totalVirtual=memory.ullTotalVirtual;
        sample.availablePhysical=memory.ullAvailPhys;
        uintptr_t address=0,largestBase=0;MEMORY_BASIC_INFORMATION region={};
        while(VirtualQuery(reinterpret_cast<const void*>(address),&region,sizeof region)==sizeof region){
            ++sample.regions;
            if(region.State==MEM_FREE){
                sample.totalFree+=region.RegionSize;
                if(region.RegionSize>sample.largestFree){sample.largestFree=region.RegionSize;largestBase=reinterpret_cast<uintptr_t>(region.BaseAddress);}
            }
            const std::uint64_t next=std::uint64_t(reinterpret_cast<uintptr_t>(region.BaseAddress))+region.RegionSize;
            if(next<=address||next>UINTPTR_MAX)break;address=uintptr_t(next);
        }
        if(sample.largestFree)
            NorthlightMemoryAdmission::publishHint(largestBase,largestBase+uintptr_t(sample.largestFree-1));
        sample.availableVirtual=NorthlightGeometryMemory::noteWalk(sample.availableVirtual,sample.totalFree,useWineVirtualMemoryBias());
        sample.valid=true;
    }
    sample.tick=GetTickCount();
    sample.wallNanoseconds=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-started).count());
    return sample;
}
template<class T> static void drop(T*& p) { if (p) { p->Release(); p = nullptr; } }
// task 42 (MEMMAP): the log sink, the sampler thread's job entry (in-world points) and the process-level points that precede any Device.
static void memmapSink(const char* line){logf("%s",line);}
static void memmapJob(void*,const void* data,std::size_t size){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL); // idempotent; the first job may precede the first query
#if defined(_WIN32) && !defined(_WIN64)
    if(size==sizeof(NorthlightMemMap::Job)){
        const auto w=NorthlightGI::TexelWindow::stats();
        NorthlightMemMap::Job job{};std::memcpy(&job,data,sizeof job);
        char line[384];
        std::snprintf(line,sizeof line,"MEMMAP gi-window %.127s limitMiB=32 backingMiB=%.2f mappedMiB=%.2f peakMiB=%.2f maps=%u evictions=%u failures=%u",
             job.label,w.backing/1048576.,w.mapped/1048576.,w.peak/1048576.,w.maps,w.evictions,w.failures);
        memmapSink(line);
#if defined(NORTHLIGHT_MEMMAP_SITES)
        const auto& a=StaticShadow::alphaMemory;
        std::snprintf(line,sizeof line,"MEMMAP transient %.127s alphaBackingMiB=%.2f alphaMappedMiB=%.2f alphaMaps=%u alphaFailures=%u alphaFallbacks=%u privateMiB=%.2f privateBlocks=%u",
             job.label,a.backing.load()/1048576.,a.mapped.load()/1048576.,a.maps.load(),a.failures.load(),a.fallbacks.load(),
             NorthlightTransient::liveBytes.load()/1048576.,NorthlightTransient::liveBlocks.load());
        memmapSink(line);
#endif
    }
#endif
    NorthlightMemMap::runJob(&memmapSink,data,size);
}
// task 42: MemMap=0 (default) = no walk. The process-level points precede WorldRenderer::loadQuality, so the first one reads the ini itself.
static bool memmapEnabled(){
    if(!NorthlightMemorySwitches::loaded()){std::string text;const bool has=NorthlightStream::readQualityText(rootPath,text);NorthlightMemorySwitches::configureFromText(text,has);}
    return NorthlightMemorySwitches::memMap();
}
static void memmapProcess(const char* point,long device){
    if(!memmapEnabled())return;
    try{
        char label[128];std::snprintf(label,sizeof label,"device=%ld point=%s frame=0 tick=%lu",device,point,(unsigned long)GetTickCount());
        NorthlightMemMap::snapshot(&memmapSink,label,"");
    }catch(...){}
}
// Sampler thread entry: the same walk, at below-normal priority (it also feeds the memory guard).
static NorthlightMemoryDiagnostics::Sample queryAddressSpace(void* context) {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL); // one cheap call per walk (seconds apart)
    const DWORD started=GetTickCount();auto sample=queryMemoryDiagnostic(context);sample.startedTick=started;return sample;
}
static unsigned componentKeysDown(){
    using namespace NorthlightEffectSwitches;
    return ((GetAsyncKeyState(VK_F7)&0x8000)?Fog:0u)|
        ((GetAsyncKeyState(VK_F8)&0x8000)?GI:0u)|
        ((GetAsyncKeyState(VK_F9)&0x8000)?Shadows:0u);
}

template<size_t N> static bool contains(const uint64_t (&a)[N], uint64_t value) {
    for (auto x : a) if (x == value) return true;
    return false;
}
// FNV-1a over the bytecode; words keeps it for the water mask patch (no second fetch).
template<class T> static uint64_t shaderHash(T* shader, std::vector<DWORD>& words) {
    UINT size = 0;
    words.clear();
    if (!shader || FAILED(shader->GetFunction(nullptr, &size)) || size > 1024 * 1024) return 0;
    words.assign((size + 3) / 4, 0);
    if (FAILED(shader->GetFunction(words.data(), &size))) { words.clear(); return 0; }
    return NorthlightShaderTags::fnv1a(words.data(), size); // 0.3.192 (CS): shader_tags.h, shared with the stream's triggers
}

#include "saved_state.h"
#include "scene_depth_resolve.h"
#include "hdr_presentation.h"
#include "hdr_color.h"
#include "hdr_sky_foreground.h"
#include "hdr_sky_residual.h"
#include "hdr_output.h"
#include "hdr_frame.h"
#include "hdr_scene_target.h"
#include "hdr_scene_lighting.h"

#include "gpu_profile.h"
#include "d3d9_effect_timing.h"
#include "gpu_frame_timer.h" // 0.3.200 (gpu budget)
#include "gpu_budget.h"
#include "water_renderer.h"
#include "world_renderer.h"
#include "early_crowd_probe.h"
#ifdef NORTHLIGHT_PROFILE_BUILD
#ifndef _WIN64
#include "model_packet_trial.h"
#endif
#include "crowd_probe_movie.h"
#endif
#if defined(NORTHLIGHT_PROFILE_BUILD) || defined(NORTHLIGHT_OFFSCREEN_HOST)
#define NORTHLIGHT_PRIVATE_HOST 1
#include "private_d3d9_host.h"
#endif
#include "native_canopy_lighting.h"
#include "frame_parity_capture.h"
#ifdef NORTHLIGHT_REPLAY_STAND
#include "stand_api.h"
#endif
#include "surface_renderer.h"
#include "weather_diagnostics.h"
#include "auto_bump_renderer.h"
#include "model_normal_renderer.h"
#include "game_indexed_pair.h"
#include "draw_capture_route.h"
#include "client_latency_diagnostics.h"
static void logClientLatency(std::uint64_t frame,const char* reason){
    const auto s=NorthlightClientLatency::read(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),NorthlightWorldContext::readSelfLive);
    logf("CLIENT latency frame=%llu tick=%lu reason=%s verified=%d gxFixLagCvar=%d gxFixLagRuntime=%d",static_cast<unsigned long long>(frame),static_cast<unsigned long>(GetTickCount()),reason,int(s.verified),s.configured,s.runtime);
}
#include "celestial_disc_renderer.h"
#include "shadow_blob_filter.h"
#include "projected_draw_audit.h"
#include "spell_layer.h"
#include "sky_planet_draw.h"
#include "particle_light_capture.h"
#include "aurora_material_candidates.h"
#include "aurora_native_capture.h"
#include "aurora_native_registry.h"
#include "aurora_renderer.h"
#include "shader_read_set.h"
// The counter index of a raw extension method (the D3D calls line), ~0u if unknown.
static unsigned rawMethodIndex(const char* name){for(unsigned i=0;i<ExtensionDevice::RawMethods;++i)if(!std::strcmp(ExtensionDevice::rawMethodName(i),name))return i;return ~0u;}

// 0.3.154: D3DPERF_* export calls of a RenderProfile sample frame (flag set per frame by the Device).
static std::atomic<bool> perfCounting{false};static std::atomic<unsigned> perfCalls{0};
static void countPerf(){if(perfCounting.load(std::memory_order_relaxed))perfCalls.fetch_add(1,std::memory_order_relaxed);}
// 0.3.149, RenderProfile=1 only: Present entry, after the extension's frame finish,
// after the real Present (render_thread_probe.h FrameCostWindow). Off: no clock read.
struct PresentTicks {
    bool on=NorthlightRenderThreadProbe::profiling();LARGE_INTEGER entry={},finished={},done={};
    LARGE_INTEGER beforeWait={},afterWait={},afterHdr={},afterDriver={};
    bool swap=false,hdrRoute=false;
    void stamp(LARGE_INTEGER& value){if(on)QueryPerformanceCounter(&value);}
    PresentTicks(){if(on)QueryPerformanceCounter(&entry);}
    void finish(){if(on)QueryPerformanceCounter(&finished);}
    void present(){if(on)QueryPerformanceCounter(&done);}
};
static void finishDeviceFrame(IDirect3DDevice9* owner,bool implicitChain);
static bool hdrGamePresentation(IDirect3DDevice9* owner,D3DPRESENT_PARAMETERS* out);
static bool hdrGameBackBuffer(IDirect3DDevice9* owner,unsigned index,IDirect3DSurface9** out);
static void presentedDeviceFrame(IDirect3DDevice9* owner,const PresentTicks& ticks);
static void windowPresentedDeviceFrame(IDirect3DDevice9* owner,HWND window,HRESULT status,bool primary);
static bool hdrPresentDeviceFrame(IDirect3DDevice9* owner,const RECT*,const RECT*,HWND,const RGNDATA*,DWORD,HRESULT*);
class SwapChain final : public ForwardIDirect3DSwapChain9 {
    LONG refs=1;
    IDirect3DDevice9* owner;
    NorthlightMirrorResources::Registry* resources;
    bool primary;
public:
    SwapChain(IDirect3DSwapChain9* r,IDirect3DDevice9* d,NorthlightMirrorResources::Registry* registry,bool main=false):ForwardIDirect3DSwapChain9(r),owner(d),resources(registry),primary(main){owner->AddRef();}
    ~SwapChain(){real->Release();owner->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDirect3DSwapChain9)){*out=this;AddRef();return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{auto n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** out) override{if(!out)return D3DERR_INVALIDCALL;*out=owner;owner->AddRef();return D3D_OK;}
    HRESULT STDMETHODCALLTYPE GetPresentParameters(D3DPRESENT_PARAMETERS* out) override{if(!out)return D3DERR_INVALIDCALL;if(primary&&hdrGamePresentation(owner,out))return S_OK;return real->GetPresentParameters(out);}
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT index,D3DBACKBUFFER_TYPE type,IDirect3DSurface9** out) override{
        MirrorGuard lock(resources->gate(),MirrorSite::SwapChain);HRESULT hr=primary&&type==D3DBACKBUFFER_TYPE_MONO&&out&&hdrGameBackBuffer(owner,index,out)?S_OK:real->GetBackBuffer(index,type,out);if(SUCCEEDED(hr))resources->wrap(out);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetFrontBufferData(IDirect3DSurface9* surface) override{
        MirrorGuard lock(resources->gate(),MirrorSite::SwapChain);return real->GetFrontBufferData(resources->unwrap(surface));
    }
    HRESULT STDMETHODCALLTYPE Present(const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty,DWORD flags) override{
        MirrorGuard lock(resources->gate(),MirrorSite::SwapChain);resources->gate().noteFirst(resources->gate().swapPresentTid);PresentTicks ticks;finishDeviceFrame(owner,primary);ticks.finish();
        ticks.swap=true;ticks.beforeWait=ticks.afterWait=ticks.finished;
        HRESULT hr;ticks.hdrRoute=primary&&hdrPresentDeviceFrame(owner,src,dst,window,dirty,flags,&hr);ticks.stamp(ticks.afterHdr);
        if(!ticks.hdrRoute)hr=real->Present(src,dst,window,dirty,flags);
        ticks.stamp(ticks.afterDriver);windowPresentedDeviceFrame(owner,window,hr,primary);ticks.present();presentedDeviceFrame(owner,ticks);return hr;
    }
};

/* 0.3.212 (task 32) NameMask needs stencil bits in the game's depth buffer, which is D24X8. When the key is on (northlight-quality.ini, read once at CreateDevice with the stream keys by commandStreamRequested, the loader the WorldRenderer uses) and the device supports D24S8 for the back buffer format
   (CheckDeviceFormat D3DUSAGE_DEPTHSTENCIL, CheckDepthStencilMatch), the auto depth stencil in the present parameters (CreateDevice, Reset) and D24X8 CreateDepthStencilSurface are D24S8 instead (the StreamDevice does the same on the game
   thread before it records). Otherwise D24X8 stays (logged once; the mask then stays off while that surface is the world depth). */
static bool depthUpgradeSupported(IDirect3D9* d3d,UINT adapter,D3DDEVTYPE type,D3DFORMAT back){
    D3DDISPLAYMODE mode={};if(FAILED(d3d->GetAdapterDisplayMode(adapter,&mode)))return false;
    if(back==D3DFMT_UNKNOWN)back=mode.Format;
    return d3d->CheckDeviceFormat(adapter,type,mode.Format,D3DUSAGE_DEPTHSTENCIL,D3DRTYPE_SURFACE,D3DFMT_D24S8)==D3D_OK&&d3d->CheckDepthStencilMatch(adapter,type,mode.Format,back,D3DFMT_D24S8)==D3D_OK;
}
/* Upgrades the present parameters' auto depth stencil; publishes the verdict for the surfaces created later. */
static void upgradeAutoDepth(IDirect3D9* d3d,UINT adapter,D3DDEVTYPE type,D3DPRESENT_PARAMETERS* pp,bool wanted,const char* where){
    static bool unavailableLogged=false,upgradedLogged=false;
    const bool ok=wanted&&pp&&depthUpgradeSupported(d3d,adapter,type,pp->BackBufferFormat);
    NorthlightStream::depthUpgrade.store(ok,std::memory_order_relaxed);
    if(wanted&&!ok&&!unavailableLogged){unavailableLogged=true;logf("STENCIL depth upgrade unavailable where=%s: D24S8 is not supported for this back buffer format; D24X8 stays",where);}
    if(ok&&pp->EnableAutoDepthStencil&&pp->AutoDepthStencilFormat==D3DFMT_D24X8){pp->AutoDepthStencilFormat=D3DFMT_D24S8;if(!upgradedLogged){upgradedLogged=true;logf("STENCIL depth upgraded D24X8->D24S8 where=%s",where);}}
}
#include "device_effect_targets.h"
#ifdef NORTHLIGHT_NATIVE_GX
static std::atomic<const void*> d3d9OutlandPlanetOwner{nullptr};
#endif
#if defined(NORTHLIGHT_NATIVE_GX) && defined(NORTHLIGHT_WATER)
static std::atomic<const void*> d3d9TideglassDaylightOwner{nullptr};
#endif

class Device final : public GuardedMirrorDevice, private NorthlightDeviceEffectTargets {
    friend struct PipelineOffTest;
    LONG refs = 1;
    LONG diagnosticId=0;
#ifdef NORTHLIGHT_REPLAY_STAND
    uint64_t captureWorkEpoch=0;
    unsigned captureWorkRows=0,captureWorkBufferRows=0;
#endif
    NorthlightFrameIntervals::Window frameIntervals;bool intervalFocus=true; /* every frame since the last FRAME interval line had focus */
    bool extensionFault=false;
    HWND focusWindow=nullptr;bool focusWindowKnown=false;
    IDirect3D9* parent;
    DeviceMirror mirrorState;
    NorthlightMirrorResources::Registry mirrorResources;
    NorthlightDrawSnapshot::Ref<ExtensionDevice> ownedExtension;
    ExtensionDevice* ext;
    std::unique_ptr<NorthlightGameIndexedPair> gameIndexedPair;
    std::optional<MirrorGuard> indexedPairGate;
    std::unique_ptr<NorthlightGameParticlePair> gameParticlePair;
    std::optional<MirrorGuard> particlePairGate;
    bool dxvkInstanceReplay=false;
    unsigned indexedPairStencilKind=0;
    unsigned indexedPairMaterialScalar=0;
    void flushIndexedPair(const char* site="materialScalar",unsigned line=0){
        if(FAILED(gameIndexedPair->flush(site,line))){mirrorState.invalidate();failed=true;}
    }
    void flushParticlePair(bool close=false){
        if(FAILED(close?gameParticlePair->flush():gameParticlePair->barrier())){mirrorState.invalidate();failed=true;}
    }
    void noteIndexedPairSource(IDirect3DVertexShader9* shader,const NorthlightAutoDisplacement::CaptureSource& source){
        if(indexedPairGate&&!gameIndexedPair->joiningRanges())gameIndexedPair->noteSource(shader,source.declaration,source.mesh);
    }
    std::unique_ptr<NorthlightNativeMoreLightRenderer> nativeMoreLights;
    NorthlightHdr::Presentation hdr;NorthlightHdr::Color hdrColor;
    NorthlightHdr::OutputMonitor hdrMonitor;NorthlightHdr::OutputChain hdrOutput;
    const bool nativeDepthSampling;
#if defined(_WIN64)
    bool clientSceneOpen=false;
#endif
    IDirect3DTexture9* nativeSceneDepth=nullptr;
    IDirect3DPixelShader9* nativeDepthCopy=nullptr;
    bool nativeHdrPresented=false,nativeHdrOccluded=false;
    bool nativeHdrWasActive=false;
    NorthlightHdr::Frame hdrFrame;NorthlightHdr::Settings hdrFrameSettings;
    IDirect3DPixelShader9* hdrNameContrastPS=nullptr;
    bool hdrAtUiBoundary=false,hdrLegacyPrepared=false,hdrSceneReady=false,hdrWorldSeen=false,hdrPresentFallback=false,hdrLegacySynced=false;
    bool hdrSkyValid=false,hdrSkyReplaying=false,hdrSkyRejected=false,hdrSkyEmission=false;
    unsigned hdrSkyZeroSkips=0;
    LONGLONG hdrTick=0;NorthlightHdrPipeline::CameraHistory hdrCamera;
    bool hdrRequestChanged=false,hdrFormatChanged=false;
    IDirect3DSurface9* hdrLegacyBack=nullptr;IDirect3DSurface9* hdrPresentBack=nullptr;
    NorthlightHdr::SceneTarget hdrEncoded;
    NorthlightHdr::SceneLighting hdrNativeLighting;
    bool hdrLegacyWrite=false,hdrUiLegacyEdited=false;
    IDirect3DSurface9* hdrWorldBack()const{
        return !hdrLegacyWrite&&hdrEncoded.surface()?hdrEncoded.surface():hdrLegacyBack;
    }
    std::vector<IDirect3DSurface9*> hdrLegacyExtra;
    bool hdrUiPhase=false;unsigned hdrFailuresLogged=0,hdrLogicalCopies=0;
    std::string hdrCaptureDirectory;
    unsigned hdrCaptureFrame=~0u;
    const char* hdrLastBoundary=nullptr;unsigned hdrBoundaryLogs=0,hdrDeferredLogs=0,hdrDeferredFrame=~0u;
    NorthlightStateBlockPool stateBlocks;
    static void mirrorEscape(void* context,const char* reason)noexcept{static_cast<DeviceMirror*>(context)->disable(reason);}
    static void bufferEscape(IDirect3DDevice9* owner,const char* reason)noexcept{static_cast<Device*>(owner)->mirrorState.disable(reason);}
    // 0.3.180 (D0): the gate's thread census. Relaxed reads of the gate's atomics only, so any
    // thread may log it: periodic (600 frames), at destroy, and once at the first foreign entry of a class.
    static void gateForeignReport(void* context,unsigned,std::uint32_t)noexcept{static_cast<Device*>(context)->logGateThreads("first-foreign");}
    void logGateThreads(const char* event)noexcept{
        const MirrorGate& g=mirrorState.gate;const bool first=g.firstReady.load(std::memory_order_acquire);
        auto foreign=[&](MirrorSite s){return unsigned(g.foreign[unsigned(s)].load(std::memory_order_relaxed));};
        auto tid=[](const std::atomic<std::uint32_t>& t){return (unsigned long)t.load(std::memory_order_relaxed);};
        if(NorthlightDiagnostics::enabled())logf("GATE threads device=%ld owner=%lu presentTid=%lu swapPresentTid=%lu drawTid=%lu foreignDevice=%u foreignRegistry=%u foreignResource=%u foreignStateBlock=%u foreignSwapChain=%u foreignRaw=%u foreignBuffer=%u ownerLocked=%u first=%lu/%s/%u frame=%u gameTid=%lu replayTid=%lu event=%s",
            diagnosticId,(unsigned long)g.ownerTid,tid(g.presentTid),tid(g.swapPresentTid),tid(g.drawTid),foreign(MirrorSite::Device),foreign(MirrorSite::Registry),foreign(MirrorSite::Resource),
            foreign(MirrorSite::StateBlock),foreign(MirrorSite::SwapChain),foreign(MirrorSite::Raw),foreign(MirrorSite::Buffer),unsigned(g.ownerLocked.load(std::memory_order_relaxed)),
            first?(unsigned long)g.firstTid:0ul,mirrorSiteName(first?g.firstSite:MirrorGate::Sites),first?unsigned(g.firstFrame):0u,unsigned(g.frame.load(std::memory_order_relaxed)),NorthlightStream::gameTid.load(std::memory_order_relaxed),NorthlightStream::replayTid.load(std::memory_order_relaxed),event); /* 0.3.192 (CS): 0/0 on the direct path */
    }

    std::shared_ptr<NorthlightGpuScene::Scene> gpuScene;
    std::unique_ptr<WorldRenderer> world;
    std::unique_ptr<NorthlightSurfaceRenderer> surface;
    std::unique_ptr<NorthlightAutoBump> autoBump;
    std::unique_ptr<NorthlightModelNormals> modelNormals;
    unsigned waterAfterEffects=0; // native liquid draws after the effects boundary (diagnostic only)
    unsigned hdrLayerStateLogs=0; // bounded first-use diagnostics
    double surfaceTime=0;float weatherLayerGate=0;
    bool surfaceTimerOpen=false;
    std::shared_ptr<NorthlightSettings::Service> settingsService;
    std::unique_ptr<NorthlightOverlay::Overlay> overlay; /* Ctrl+Shift+F11 settings window (settings_overlay.h; [Renderer] SettingsOverlayKey) */
    HWND sizeGuardWindow=nullptr;unsigned sizeGuardWidth=0,sizeGuardHeight=0;bool sizeGuardWindowed=false;
    std::string settingsRevision;
    std::unique_ptr<NorthlightCelestialDiscRenderer> celestialDiscs;
#ifdef NORTHLIGHT_EXTERNAL_ASSETS
    static constexpr unsigned ShaderObjectCount=std::size(NorthlightAssets::Shaders);
#else
    static constexpr unsigned ShaderObjectCount=0;
#endif
    unsigned shaderWarmupCompleted=0,shaderWarmupFailed=0;
    ULONGLONG shaderWarmupStarted=0,shaderWarmupFinished=0;
    bool shaderWarmupEnabled=false;
    std::unique_ptr<NorthlightShadowBlobFilter> shadowBlobs;
    std::unique_ptr<NorthlightWaterRenderer> water;
#ifdef NORTHLIGHT_WATER
    NorthlightWaterBridge cooperativeWater;
    NorthlightSettings::PuddleSettings puddleSettings;
    NorthlightTideglass::GroundWetness puddleWetness;
    bool puddlesReported=false;
#ifdef _WIN64
    NorthlightTideglass::PuddleGround puddleGround;
    NorthlightTideglass::SurfaceInputs waterInputs;
#endif
    bool cooperativeWaterEnabled=false;
#ifndef _WIN64
    // The guard belongs to replay. Only this hint crosses to the game thread.
    std::atomic<bool> deferWaterInputs{false};
    NorthlightGeometryMemory::ReflectionPressure reflectionPressure;
    uint64_t lastWaterGap=0;
    DWORD waterBudgetAt=0;
    bool coordinatedWater=false;
    inline static std::atomic<bool> compactWaterAllowed{false};
    static unsigned __cdecl admitWaterRegion(unsigned enter) noexcept {
        using namespace NorthlightGeometryMemory;
        if(!enter){regionBudget.release(RegionBudget::Reflection);return 1;}
        MEMORYSTATUSEX m{};m.dwLength=sizeof m;
        const bool compact=enter==2;
        if(compact&&!compactWaterAllowed.load(std::memory_order_acquire))return 0;
        return GlobalMemoryStatusEx(&m)&&regionBudget.acquire(RegionBudget::Reflection,corrected(m.ullAvailVirtual),compact);
    }
#endif
    bool waterSurfacePaused()const{
#ifndef _WIN64
        if(coordinatedWater&&cooperativeWater.RegionBudgetReady())
            return reflectionPressure.mode==NorthlightGeometryMemory::ReflectionPressure::Paused;
#endif
        return memoryGuard.surfacesSuspended();
    }
    bool waterResetOnReplay=false;
#ifdef NORTHLIGHT_NATIVE_GX
    bool tideglassDaylightSetting=false;
#endif
#endif
    std::unique_ptr<NorthlightGpuProfile> gpuProfile,gpuSceneProfile;
    std::unique_ptr<NorthlightD3D9Timing::Recorder> monitorFamilies;
    std::unique_ptr<NorthlightMaterialProfile> materialProfile;
    bool gpuFrameStarted=false,gpuSceneSplit=false,gpuEffectsSplit=false;
    void gpuEffectsEnd(){
        if(gpuSceneSplit&&!gpuEffectsSplit){gpuSceneProfile->mark("Effects");gpuEffectsSplit=true;if(materialProfile)materialProfile->effectsBoundary();}
    }
    // 0.3.200 (gpu budget): GpuBudgetMs > 0 only: Northlight's GPU time on every effects frame (two timestamps, read back late, never waited on)
    // feeds the controller; its level goes to the world for the next frames. GpuBudgetMs=0: no query is created, the world stays at level 0.
    std::unique_ptr<NorthlightGpuFrameTimer> gpuTimer;NorthlightGpuBudget::Controller gpuBudget;std::int64_t gpuBudgetQpc=0;double gpuBudgetLastMs=0;bool monitorPrimary=true;
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN64)
    NorthlightDxvk::TimestampCalibration shaderClock;
    bool shaderClockReady = false;
#endif
    // task 45: the GPU-bound signal (smoothed per-frame latency wait) and the CPU budget (ActorShadowCpuMs). cpuEffectsQpc: this frame's effects span in QPC ticks
    // (0 = the effects did not run), always measured: two QueryPerformanceCounter reads per applying frame; unlike cpuEffects it is not reset by the sample logging.
    NorthlightGpuBudget::WaitSignal gpuBound,replayWait;std::uint64_t replayWaitPrevNs=0,replaySkipPrev=0,eventGpuWaitPrevNs=0;std::int64_t boundQpc=0,cpuBudgetQpc=0,cpuEffectsQpc=0;NorthlightGpuBudget::Controller cpuBudget;double cpuBudgetLastMs=0;bool boundKnown=false,gpuLimited=true,cpuLimited=true,replayKnown=false;
    std::unique_ptr<NorthlightMemoryDiagnostics::Sampler> memoryDiagnostics; /* also feeds the functional memory guard */
    NorthlightMemoryGuard::Guard memoryGuard;
    NorthlightNativeViewDistance::AddressSpaceLimit nativeViewMemory;
    IDirect3DSurface9* worldDepth=nullptr;
    D3DSURFACE_DESC worldDepthDesc={};bool worldDepthDescKnown=false; // 0.3.196 (task 12): worldDepth's desc (a held reference, so the object and its desc are fixed); cleared when worldDepth is dropped
    std::unique_ptr<NorthlightAOActorStencil> aoActorMask;
    IDirect3DPixelShader9 *aoActorPreparePS=nullptr, *aoActorPS=nullptr, *aoActorAlphaPS=nullptr;
    unsigned aoActorFrame=~0u;bool aoActorOn=false,aoActorDrawKnown=false,aoActorDrawSkin=false,aoActorDepthWrite=false,aoActorUsed=false;
    bool aoActorShaderFailed=false,aoActorStencilPrepared=false;
    LONGLONG cpuAoActorCapture=0;
    bool aoActorShaders(bool fallback){
        if(aoActorShaderFailed)return false;
        HRESULT hr=S_OK;
        if(!aoActorPreparePS)hr=ext->CreatePixelShader(kAoActorPrepareShader,&aoActorPreparePS);
        auto& shader=fallback?aoActorAlphaPS:aoActorPS;
        if(SUCCEEDED(hr)&&!shader)hr=ext->CreatePixelShader(fallback?(aoMethod==3?kGtaoActorOnlyShader:kHbaoActorOnlyShader):
            (aoMethod==3?kGtaoActorContactBloomShader:kHbaoActorContactBloomShader),&shader);
        if(SUCCEEDED(hr))return true;
        aoActorShaderFailed=true;drop(aoActorPreparePS);drop(aoActorPS);drop(aoActorAlphaPS);
        logf("AO actor shaders unavailable HRESULT=0x%08lx; original AO retained",(unsigned long)hr);return false;
    }
    void aoActorBeginFrame(){
        if(aoActorFrame==frame)return;
        const bool wasOn=aoActorOn;
        aoActorFrame=frame;aoActorOn=aoQuality==0&&NorthlightAOActorPolicy::enabled(enabled&&!failed,contactAO,aoMethod,aoStrength,aoRadius);
        if(wasOn&&!aoActorOn)aoActorMask->reset();
        aoActorMask->beginFrame(aoActorOn);aoActorUsed=aoActorStencilPrepared=false;
        cpuAoActorCapture=0;
    }
    template<class Draw> HRESULT aoActorNativeDraw(Draw draw){
        if(!aoActorOn||applied||failed||!enabled)return draw();
        // Only the native draw is marked. Geometry replays, shadow captures and
        // material captures have already finished; their stencil is untouched.
        if(!aoActorDrawKnown){
            if(!aoActorMask->valid())return draw();
            // Fixed-function glow/blob draws have no classified VS, but do not
            // change scene depth. Keep ownership through those draws; an
            // unknown writer to this depth surface must retain baseline AO.
            bool skip=false;
            {CpuScope cost(sampledDrawTimers()?&cpuAoActorCapture:nullptr);
                DWORD z=TRUE,write=TRUE;
                if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&write)))skip=true;
                else skip=z&&write&&boundDepthIs(worldDepth);
                if(skip)aoActorMask->invalidate();
            }
            if(skip)return draw();
        }
        {
            CpuScope cost(sampledDrawTimers()?&cpuAoActorCapture:nullptr);
            if(aoActorDrawSkin&&aoActorDepthWrite&&!aoActorStencilPrepared){
                aoActorStencilPrepared=true;
                // A later NameMask full-stencil clear would erase ownership. Run
                // its pending clear before the first actor stamp; both masks then
                // write only their own bits (actor 0x40, floating names 0x80).
                if(nameMask.armed()&&nameMask.needsClear()&&worldDepthDescKnown&&worldDepthDesc.Format==D3DFMT_D24S8)
                    if(!nameMaskReady()||!nameMaskClear())aoActorMask->invalidate();
            }
            aoActorMask->beginDraw(aoActorDrawSkin,aoActorDepthWrite,true,backSurface,worldDepth);
        }
        const HRESULT result=draw();
        {CpuScope cost(sampledDrawTimers()?&cpuAoActorCapture:nullptr);aoActorMask->endDraw(result);}
        return result;
    }
    // Low bits: 1 terrain, 2 UI. kWaterTag: the water renderer holds a mask shader
    // for it (set at registration, where the water map changes), so non-water
    // draws need no second hash lookup.
    // Task 34: bits 3..5 hold the M2 shader family (m2_shader_families.h, NorthlightSpellLayer::Family) of the vertex shader, set at registration.
    static constexpr int kTagMask=3,kWaterTag=4,kFamilyShift=3,kNativeShadowTag=64,kUnlitTag=128,kUiTextTag=256,kPrelitTag=512,kDetailDoodadTag=1024,kDiffuseModelTag=2048;
    NorthlightShaderLookup::Table<IDirect3DVertexShader9*, int> vsTags;
    bool drawWaterVS=false,drawUiHashVS=false; // current draw's registered VS verdict
    std::unordered_map<IDirect3DPixelShader9*, int> psTags;
    NorthlightShaderLookup::Table<IDirect3DVertexShader9*, uint64_t> vsHashes;
    NorthlightShaderLookup::Table<IDirect3DVertexShader9*, unsigned> vsMajor; // 0.3.202 (rain mask MRT): the shader model major version from the version token (0 unknown)
    // Vertex shader classification is reused across interleaved material draws. vsTags, vsHashes and the world's shader maps change only in
    // CreateVertexShader registration and verified screen-text learning, both of which bump vsGeneration
    // (nothing is ever erased, but a freed address can be registered again).
    std::unordered_map<IDirect3DVertexShader9*,NorthlightNativeShadow::Proof> nativeShadowProofs;
    NorthlightNativeShadow::Limiter nativeShadowLimiter;
    NorthlightNativeLocalLight::Probe nativeLocalLightProbe;
    bool nativeLocalDomain=false;
    NorthlightEarlyCrowdProbe earlyCrowd;
    NorthlightShaderLookup::Table<IDirect3DPixelShader9*,bool> cameraDepthSafe;
    bool cameraPixelDepthKnown()const{
        if(!mirrorState.pixelShaderKnown)return false;
        if(!mirrorState.pixelShader)return true;
        const auto it=cameraDepthSafe.find(mirrorState.pixelShader);
        return it!=cameraDepthSafe.end()&&it->second;
    }
#ifdef NORTHLIGHT_PROFILE_BUILD
    NorthlightCrowdVisibilityProbe crowdVisibility;
    NorthlightCrowdMovie crowdMovie;
#endif
    struct VsClass {IDirect3DVertexShader9* vs=nullptr;std::uint32_t gen=~0u;int entry=0;bool wmo=false,world=false,skinned=false,terrain=false,authoredLighting=false;unsigned family=0;const NorthlightNativeShadow::Proof* nativeShadow=nullptr;};
    std::uint32_t vsGeneration=0;VsClass lastVs,vsClasses[64]{};unsigned long long vsCacheHits=0,vsCacheMisses=0;
    int registerNativeShadow(IDirect3DVertexShader9* vs,const std::vector<DWORD>& words){
        NorthlightNativeShadow::Proof proof;
        if(NorthlightNativeShadow::analyze(reinterpret_cast<const uint32_t*>(words.data()),words.size(),proof)){
            nativeShadowProofs[vs]=proof;return kNativeShadowTag;
        }
        nativeShadowProofs.erase(vs);return 0;
    }
    const VsClass& classifyVs(IDirect3DVertexShader9* vs){
        if(lastVs.vs==vs&&lastVs.gen==vsGeneration){++vsCacheHits;return lastVs;}
        const auto address=reinterpret_cast<std::uintptr_t>(vs);
        auto& cached=vsClasses[((address>>3)^(address>>10))&63u];
        if(cached.vs==vs&&cached.gen==vsGeneration){++vsCacheHits;lastVs=cached;return lastVs;}
        ++vsCacheMisses;auto it=vsTags.find(vs);lastVs.vs=vs;lastVs.gen=vsGeneration;lastVs.entry=it==vsTags.end()?0:it->second;
        lastVs.nativeShadow=nullptr;if(lastVs.entry&kNativeShadowTag){auto proof=nativeShadowProofs.find(vs);if(proof!=nativeShadowProofs.end())lastVs.nativeShadow=&proof->second;}
        lastVs.wmo=world&&world->recognizesWmo(vs);lastVs.world=world&&world->isWorldShader(vs);lastVs.skinned=world&&world->isSkinnedShader(vs);lastVs.terrain=world&&world->terrainShader(vs);
        lastVs.family=unsigned(lastVs.entry>>kFamilyShift)&7u;
        lastVs.authoredLighting=world&&world->authoredLightingShader(vs,lastVs.family==3,lastVs.wmo);
        cached=lastVs;return lastVs;
    }
    NorthlightShaderLookup::Table<IDirect3DPixelShader9*, uint64_t> psHashes;
    std::unordered_map<void*, NorthlightShaderReads::ReadSet> shaderReads; // Exact API reads for spell replay, UI text identity and HDR admission; creation overwrites reused shader addresses.
    NorthlightShaderLookup::Table<IDirect3DVertexShader9*, uint8_t> vsFogProven; // vertex shaders whose fog output is provably the c30 ramp (spell_fog_proof.h, scanned at creation; SpellLayer=1 only)
    NorthlightSpellFog::Freshness spellFogFreshness; // has the world render published a new fog estimate since the last frame end?
    NorthlightShaderLookup::Table<IDirect3DPixelShader9*, int> psFogReg; // ps_3_0 shaders: the proven fog colour constant of the combiner epilogue (legacy_fog.h ps3FogColorRegister), -1 unknown (SpellLayer=1 only)
    NorthlightShaderLookup::Table<IDirect3DPixelShader9*, unsigned> psMajor; // the shader model major version from the version token (0 unknown); the spell layer admits ps_2_0 and newer only
    unsigned blobSignatureReports=0;
    NorthlightMirrorAuditSchedule mirrorAuditSchedule;bool mirrorFallbackReported=false;
    bool terrain = false, captured = false, applied = false, enabled = true,masterEnabled=true;
    bool menuScene=false;
    // 0.3.202 (rain): the Tideglass rain streak alpha mask: created on the first mask draw at the effect resources' size; the
    // flags and the cached eligibility are per frame (clearFrame), the counters are read and zeroed by the WEATHER line.
    // 0.3.202 (rain mask MRT): the mask is written by the rain draws themselves through render target 1 (rainMrtPS); rainMrtBound: RT1 holds the mask target
    // (unbound lazily, rainMrtUnbind); rainDepth: the depth at the frame's first mask draw (INTZ), compared with the final depth by rainScrubPS in renderEffects.
    IDirect3DTexture9* rainMask=nullptr;IDirect3DSurface9* rainMaskSurface=nullptr;bool rainMaskFailed=false;IDirect3DSurface9* rainMaskMS=nullptr;D3DMULTISAMPLE_TYPE rainMaskMsType=D3DMULTISAMPLE_NONE;DWORD rainMaskMsQuality=0;D3DMULTISAMPLE_TYPE rainMaskWantType=D3DMULTISAMPLE_NONE;DWORD rainMaskWantQuality=0;bool rainMaskResolveLogged=false;HRESULT rainMaskResolveHr=S_OK;
    bool rainMaskCleared=false,rainMaskDrawn=false,rainMaskFrame=false,rainMaskOk=false;unsigned rainMaskDraws=0;bool rainMaskMismatchLogged=false; /* rainMaskCleared: this frame's mask start (depth snapshot + clear) ran */
    IDirect3DTexture9* rainDepth=nullptr;IDirect3DPixelShader9 *rainMrtPS=nullptr,*rainScrubPS=nullptr;bool rainMrtBound=false,rainDepthOk=false,rainCapsChecked=false,rainCapsOk=false,rainSkipLogged=false;unsigned rainMrtRuns=0,rainMaskSkips=0;
    IDirect3DTexture9 *rainColor=nullptr,*rainForeground=nullptr;
    IDirect3DSurface9 *rainColorSurface=nullptr,*rainColorMS=nullptr,*rainForegroundSurface=nullptr;
    IDirect3DPixelShader9 *rainColorPS=nullptr,*rainForegroundPS=nullptr;
    bool rainColorCapable=false,rainColorCurrent=false,rainColorBound=false;
    DWORD rainMrtPrev[2]={};bool rainMrtPrevKnown[2]={};
    /* 0.3.203 (task 17): fallback effect boundary when the UI shaders are replaced by another module (font mods); learned from draw state, see uiFallbackDraw. */
    NorthlightUiBoundary::Arming uiFallback;bool hashBoundaryThisFrame=false,fallbackBoundaryThisFrame=false,uiFallbackNoCandidateLogged=false;unsigned uiFallbackBoundaries=0;std::uint64_t uiFallbackPublished=0; /* the value last stored in NorthlightStream::learnedUiVsHash */
    IDirect3DVertexShader9* triageVs=nullptr;IDirect3DPixelShader9* triagePs=nullptr;DWORD triageZw=0;float triageC3[4]={};unsigned triageDraws=0; /* most recent post-terrain draw rejected by zwrite or the c3/rows test while learning (identities only, never dereferenced) */
    bool failed = false, projectionValid = false, skySeen = false, key10 = false, key12=false;
    // 0.3.200 (frame markers): diagnostics only, while northlight-frame-markers.txt exists in the game folder at device creation: two 40x40
    // squares at the left edge whose colour cycles with the frame number. E (upper) is filled right after the world effects, P (lower) right
    // before the real Present, so a screen recording shows which presented images went through the effects and the replay's Present, in order.
    bool frameMarkers=false;
public:
    // 0.3.200 (pipeline): with StreamFramesAhead >= 2 the replay thread never waits for the game, so the graphics card queue filled with
    // frames (DXVK allows BackBufferCount+1 in flight) and on macOS the window showed images still being written: horizontal tear bands
    // from frames several apart, a flicker while moving (gone with d3d9.maxFrameLatency = 1). A non-Ex device cannot ask DXVK for that,
    // so the replay does it: before each Present it waits until the graphics card finished the previous frame (one EVENT query issued
    // right after every Present). The game thread is not involved; it stays its frames ahead.
    bool limitGpuLatency=false;
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
    NorthlightStream::CachePlacement cachePlacement;
#endif
    void startBufferedLog(){
        try{
            auto writer=std::make_unique<BufferedRendererLog>();
            if(writer->attach())bufferedLog=std::move(writer);
        }catch(...){}
    }
    const NorthlightStream::Counters* streamStats=nullptr; // task 45: the command stream's counters (null without CommandStream), read-only for the CPU budget
private:
    std::unique_ptr<BufferedRendererLog> bufferedLog;
    IDirect3DQuery9* latencyQuery=nullptr;bool latencyPending=false,latencyFailed=false;std::uint64_t latencyWaits=0;double latencyWaitMs=0;double latencyLastMs=0; /* task 45: the last Present's wait, not reset by logging */
    bool earlySceneSubmit=false,overlapScene=false;
    IDirect3DQuery9* sceneEvent=nullptr;
    bool scenePending=false,sceneFailed=false;
    unsigned overlapSubmits=0,overlapBusy=0,overlapErrors=0;
    bool nativeLightingSubmit=false;
    unsigned terrainSubmitDraw=0,terrainSubmitBase=0;
    bool retainM2MaterialTargets=false;
    unsigned terrainSubmitFrame=~0u;
    unsigned earlySceneSubmits=0,terrainSceneSubmits=0;
    enum class SceneBoundary {Terrain,Depth,Lighting};
    // A flush hint only. Never replace, retire or wait on the pacing fence here.
    void submitPendingScene(){
        if(!sceneEvent||sceneFailed)return;
        if(scenePending){
            const auto state=sceneEvent->GetData(nullptr,0,0);
            if(state==S_FALSE){++overlapBusy;return;}
            if(state!=S_OK){sceneFailed=true;++overlapErrors;return;}
        }
        if(!SUCCEEDED(sceneEvent->Issue(D3DISSUE_END))){sceneFailed=true;++overlapErrors;return;}
        const auto flushed=sceneEvent->GetData(nullptr,0,D3DGETDATA_FLUSH);
        if(!SUCCEEDED(flushed)){sceneFailed=true;++overlapErrors;return;}
        scenePending=flushed==S_FALSE;
        terrainSubmitFrame=frame;++overlapSubmits;
    }
    void submitSceneBeforeEffects(SceneBoundary boundary=SceneBoundary::Depth){
        if(boundary==SceneBoundary::Lighting){
            // In dense native scenes overlap AO with CPU shadow setup. Both
            // sides of the command stream must have sustained waits.
            if(!nativeLightingSubmit||hdr.active||drawCalls-frameStartDrawCalls<4096||
               !gpuBound.bound()||!replayWait.bound())return;
        }else if(!earlySceneSubmit)return;
        if(terrainSubmitFrame==frame||!latencyPending||!latencyQuery)return;
        const auto previous=latencyQuery->GetData(nullptr,0,0);
        if(previous==S_FALSE&&overlapScene&&boundary!=SceneBoundary::Terrain)submitPendingScene();
        if(previous!=S_OK)return;
        // Previous-frame pacing is complete. Submit once without polling.
        // The game's own EVENT/FLUSH still waits for the entire frame.
        latencyPending=false;
        if(SUCCEEDED(latencyQuery->Issue(D3DISSUE_END))){
            (void)latencyQuery->GetData(nullptr,0,D3DGETDATA_FLUSH);
            if(boundary==SceneBoundary::Terrain){terrainSubmitFrame=frame;++terrainSceneSubmits;}
            else ++earlySceneSubmits;
        }
    }
    void waitPreviousFrameGpu(){
        latencyLastMs=0;
        if(!latencyPending||!latencyQuery)return;latencyPending=false;
        if(latencyQuery->GetData(nullptr,0,D3DGETDATA_FLUSH)!=S_FALSE)return;
        const std::int64_t t0=qpcNow();const double perMs=cpuFrequency.QuadPart>0?1000.0/double(cpuFrequency.QuadPart):0;
        while(latencyQuery->GetData(nullptr,0,D3DGETDATA_FLUSH)==S_FALSE){if(double(qpcNow()-t0)*perMs>100.0)break;SwitchToThread();} /* a lost device or a stuck query never holds the replay */
        latencyLastMs=double(qpcNow()-t0)*perMs;++latencyWaits;latencyWaitMs+=latencyLastMs;
    }
    void markFrameGpu(){
        if(!latencyQuery&&!latencyFailed&&(FAILED(ext->CreateQuery(D3DQUERYTYPE_EVENT,&latencyQuery))||!latencyQuery)){latencyQuery=nullptr;latencyFailed=true;logf("CSTREAM GPU latency limit unavailable: no event query");}
        if(latencyQuery&&SUCCEEDED(latencyQuery->Issue(D3DISSUE_END)))latencyPending=true;
        if(latencyPending&&overlapScene&&!sceneEvent&&!sceneFailed&&
           (FAILED(ext->CreateQuery(D3DQUERYTYPE_EVENT,&sceneEvent))||!sceneEvent)){
            sceneFailed=true;++overlapErrors;
        }
    }
    void frameMarker(unsigned slot,unsigned n){
        IDirect3DSurface9* bb=nullptr;if(FAILED(ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&bb))||!bb)return;
        static const D3DCOLOR palette[2][4]={{0xffff0000,0xff00ff00,0xff0000ff,0xffffffff},{0xffffff00,0xff00ffff,0xffff00ff,0xffff8000}};
        D3DSURFACE_DESC d={};bb->GetDesc(&d);const LONG top=LONG(d.Height/2)+LONG(slot)*50;
        const RECT r{0,top,40,top+40};ext->ColorFill(bb,&r,palette[slot&1][n&3]);
        bb->Release();
    }
    int traceWorld=-1; /* 0.3.200 (frame trace): this frame's world->render result (-1 not called, 0 skipped, 1 drawn) */
    bool traceApplied=false;DWORD traceAppliedTick=0;unsigned traceAppliedCount=0;
    unsigned frame = 0, appliedFrames = 0, matchedTerrain = 0, matchedUI = 0, projectionRejects = 0;
    NorthlightFrameParityCapture frameParity;
    unsigned worldSkippedFrames=0;
    // 0.3.169: one line per run of skipped world frames, with the first and last skipReason().
    unsigned worldSkipRun=0,worldSkipEpisodes=0;DWORD worldSkipStart=0;const char* worldSkipFirst="";const char* worldSkipLast="";
    unsigned nonWorldCaptureRejects=0;
    unsigned drawCalls=0, missingVS=0, terrainDraws=0, terrainShadowDraws=0, viewportRejects=0, depthRejects=0, uiDraws=0, uiAfterTerrain=0;
    NorthlightDrawPreparation::TerrainAdmission terrainAdmission;
    NorthlightDrawSnapshot::Ref<IDirect3DSurface9> terrainAdmissionTarget;
    unsigned viewportReports=0;
    unsigned postEffectWorldDraws=0,postEffectSkinnedDraws=0,postEffectDepthWrites=0,postEffectDepthStateFailures=0;
    NorthlightDetailShadow::ReceiverCensus grassReceiverCensus;
    void observeGrassReceiver(IDirect3DVertexShader9* vs,bool late){
        const auto found=vsHashes.find(vs);
        if(found==vsHashes.end()||!NorthlightDetailShadow::shader(found->second))return;
        DWORD zw=0,blend=0,alpha=0;
        const bool states=readDrawRenderState(D3DRS_ZWRITEENABLE,zw)&&readDrawRenderState(D3DRS_ALPHABLENDENABLE,blend)&&readDrawRenderState(D3DRS_ALPHATESTENABLE,alpha);
        grassReceiverCensus.observe(late,states,zw!=0,blend!=0,alpha!=0,captured,worldDepthBound());
    }
    // 0.3.188 (task 3): per-sample-frame census of the early depth resolve, read-only, logged as TRANSLUCENT. Positions are 1-based census draw
    // indices (0 = none), over the whole frame (with a Clear(Z) between world passes read them against clearResolve): lastOpaqueZ is the last
    // non-water Z-writing draw writing RGB effectively opaque (the undo rule); clearResolve marks a Clear(Z)-triggered resolve.
    unsigned censusDraws=0,lastOpaqueZAt=0,clearResolveAt=0;
    // 0.3.188 (task 3) early depth for translucent actors (translucent_depth.h), always on: the depth resolve runs before the first translucent skinned Z-writing draw.
    // Undo: while earlyDepth.earlyCaptured and `captured`, a terrain draw (beforeDraw) or a later effectively opaque Z+RGB or water Z draw (prepareDrawImpl) clears `captured`,
    // so the UI-time resolve redoes the depth, counts earlyResolveUndone and re-arms the latch (capped at Frame::kMaxAttempts per frame). A Clear(Z) resolve sets `captured` without earlyCaptured, so it is never counted.
    unsigned earlyResolves=0,earlyResolveAt=0,earlyResolveTotal=0,earlyResolveUndone=0,earlyResolveUndoneTotal=0;NorthlightTranslucentDepth::Frame earlyDepth;
    // 0.3.212 (task 32) NameMask (name_stencil.h): a floating-name draw (UI-hash vertex shader with a perspective projection, before the boundary) is drawn by the game with stencil REPLACE 0x80 enabled (the run of
    // consecutive names keeps the states set); after the frame's first mark, later depth-final draws clear it where they land; WorldComposite (and the legacy composite) rejects marked pixels with the world depth-stencil bound, so names keep the game's colour. Creation-time keys.
    static_assert(unsigned(NorthlightNameStencil::ZEnable)==unsigned(D3DRS_ZENABLE)&&unsigned(NorthlightNameStencil::ZWriteEnable)==unsigned(D3DRS_ZWRITEENABLE)&&unsigned(NorthlightNameStencil::AlphaTestEnable)==unsigned(D3DRS_ALPHATESTENABLE)&&
                unsigned(NorthlightNameStencil::AlphaRef)==unsigned(D3DRS_ALPHAREF)&&unsigned(NorthlightNameStencil::AlphaFunc)==unsigned(D3DRS_ALPHAFUNC)&&unsigned(NorthlightNameStencil::StencilEnable)==unsigned(D3DRS_STENCILENABLE)&&
        unsigned(NorthlightNameStencil::StencilFail)==unsigned(D3DRS_STENCILFAIL)&&unsigned(NorthlightNameStencil::StencilZFail)==unsigned(D3DRS_STENCILZFAIL)&&unsigned(NorthlightNameStencil::StencilPass)==unsigned(D3DRS_STENCILPASS)&&
        unsigned(NorthlightNameStencil::StencilFunc)==unsigned(D3DRS_STENCILFUNC)&&unsigned(NorthlightNameStencil::StencilRef)==unsigned(D3DRS_STENCILREF)&&unsigned(NorthlightNameStencil::StencilMask)==unsigned(D3DRS_STENCILMASK)&&
        unsigned(NorthlightNameStencil::StencilWriteMask)==unsigned(D3DRS_STENCILWRITEMASK)&&
        unsigned(NorthlightNameStencil::TwoSidedStencilMode)==unsigned(D3DRS_TWOSIDEDSTENCILMODE),"name stencil render state ids");
    static_assert(NorthlightNameStencil::kBlendSrcAlpha==D3DBLEND_SRCALPHA&&NorthlightNameStencil::kBlendSrcColor==D3DBLEND_SRCCOLOR&&NorthlightNameStencil::kCmpGreater==D3DCMP_GREATER&&NorthlightNameStencil::kCmpNotEqual==D3DCMP_NOTEQUAL&&
        NorthlightNameStencil::kCmpAlways==D3DCMP_ALWAYS&&NorthlightNameStencil::kOpKeep==D3DSTENCILOP_KEEP&&NorthlightNameStencil::kOpReplace==D3DSTENCILOP_REPLACE&&
        NorthlightTranslucentDepth::kBlendZero==D3DBLEND_ZERO&&NorthlightNameStencil::kBit==0x80,"name stencil values");
    /* Cost of the mask on sample frames only (sampledDrawTimers), CpuScopes like the other per-draw costs: the decision (every 8th world-domain call timed, scaled by calls/timed, so the timer does not dominate a
       cheap test), the name runs (begin, alpha guard, end) and the unmark state wraps. Gross: each scope includes its two clock reads (qpcNs on the CPU timers line). The composite bind is once per frame and not timed. */
    LONGLONG cpuNameDecide=0,cpuNameMark=0,cpuNameUnmark=0;unsigned nameDecideCalls=0,nameDecideTimed=0;bool nameRun=false; /* a run of consecutive name draws keeps STENCILENABLE on (the other stencil states of kMark stay set) */
    bool unmarkRunReuse=false;
    unsigned unlitMarks=0,prelitMarks=0,authoredMarks=0,roomLevels=0;
    NorthlightNameStencil::Mask nameMask;int maskKind=0; /* maskKind: this draw is 1 a name that gets marked, 2 a depth-final draw that unmarks (set by prepareDrawImpl, consumed by nameMaskDraw) */
    IDirect3DSurface9* maskFormatFor=nullptr;unsigned long maskFormatValue=0;unsigned maskFormatLogs=0;bool maskStencil=false;const void* maskDsId=nullptr; /* identities only: the world depth the format verdict is for, and the one whose Clear(Z) also clears stencil */
    void resetTranslucentCensus(){censusDraws=lastOpaqueZAt=clearResolveAt=earlyResolves=earlyResolveAt=earlyResolveUndone=0;}
    LONGLONG cpuPrep=0,cpuCapture=0,cpuNormalCapture=0,cpuWaterCapture=0,cpuEffects=0,cpuMirrorAudit=0;
    LONGLONG cpuCleanupOwners[5]={};
    LONGLONG cpuHdrAdmission=0,cpuHdrBoundary=0,cpuHdrTransfer=0,cpuHdrFinish=0;
    unsigned hdrAdmissionCalls=0,hdrTransferCalls=0;
    NorthlightContactAO::BlurTiming cpuAOBlur;
    NorthlightEffectsBuckets::Frame effectsBuckets;bool effectsBucketed=false; /* 0.3.175 (S3): this sample frame's effects split */
    unsigned long long cpuCaptureReads=0; /* 0.3.150: timer clock reads inside cpuCapture, sample frames (an outer pair adds one) */
    LARGE_INTEGER cpuFrequency={};
    // 0.3.149 (RenderProfile=1): per-frame wall times at Present by frame kind, in windows that
    // follow the DiagReplayProbe windows, and per-type extension call counts of profile sample
    // frames (DeviceMirror::rawMethodCalls).
    NorthlightRenderThreadProbe::FrameCostWindow frameCost;uint64_t frameCostWindow=0;NorthlightRenderThreadProbe::ProbeMode frameCostMode=NorthlightRenderThreadProbe::ProbeOff;
    NorthlightFrameStalls::Tracker stallFrames;NorthlightFrameStalls::Frame stallFrame;LONGLONG stallScene=0;std::uint64_t stallSceneIdle=0;
    unsigned frameStartDrawCalls=0;std::uint64_t frameStartAnswered=0,frameStartForwarded=0;unsigned long long frameStartScopeReads=0;
    // Counters and timing scopes observe the same rendering path on every profile sample.
    bool gateFrame=false;
    struct GateCounts {unsigned prep=0,capture=0,water=0,wmo=0,fullPasses=0,audits=0,blobCalls=0,blobTextures=0,blobClaimed=0,bufferCreates=0,processVertices=0,materialViews=0,materialViewUpdates=0;};
    struct TerrainSwapCalls {unsigned getRequests=0,getNative=0,setVS=0,setPS=0,setPSConstants=0,constantRegisters=0,failures=0;};
    TerrainSwapCalls terrainSwapCalls;
    struct GateStart {unsigned missingVS=0,terrain=0,ui=0,shadowSwaps=0;std::uint64_t generations=0,vsHits=0,vsMisses=0;};
    GateCounts gateCounts;GateStart gateStart;
    LARGE_INTEGER gateSceneEnd={};LONGLONG gatePresentDone=0;unsigned gateSceneDraws=0;unsigned long long gateSceneReads=0;
    static constexpr int NormalsView=NorthlightEffectSwitches::NormalsView,SsaoView=NorthlightEffectSwitches::SsaoView;
    NorthlightUiDrawDiagnostic::Window uiDrawDiagnostic;
    bool key4=false;
    const int debugMode = 0;int worldDebug=0;bool gpuDiagnosticFrame=false,nativeCaptureDiagnostic=false;
    std::optional<NorthlightQaScene::History> qaScene;
    std::wstring qaSceneArm;
    std::uint64_t qaSceneNextPoll=0;
    void (WINAPI* qaSceneMarker)(D3DCOLOR,LPCWSTR)=nullptr;
    bool diagnosticAoRaw=false,diagnosticAo=false,diagnosticWorld=false;
    NorthlightEffectSwitches::Hotkeys effectKeys;
    float nearZ = .1f, farZ = 1000.f, scaleX = 1.f, scaleY = 1.f, fogForward = 1.f;
    float worldMinDepth=0.f,worldMaxDepth=1.f;
    UINT skyProjectionWidth=0,skyProjectionHeight=0;

    // Diagnostic sample frame (every 120th; RenderProfile=1: every 127th, which reaches
    // every Near/FarShadowInterval phase, render_thread_probe.h): timing scopes, counters,
    // periodic lines. Never a rendering decision; Diagnostics=0 turns every sample off.
    bool sampled()const{return NorthlightRenderThreadProbe::sampleFrame(frame)&&NorthlightDiagnostics::enabled();}
    static bool diagnostics(){return NorthlightDiagnostics::enabled();}
    bool hdrBackTarget(){
        IDirect3DSurface9* target=nullptr;const bool borrowed=ext->peekRenderTarget(0,target);
        if(!borrowed&&FAILED(ext->GetRenderTarget(0,&target)))return false;
        // fullViewport caches the native back buffer before SDR boundary checks.
        const bool back=target&&(hdr.active?(target==hdrWorldBack()||target==hdrPresentBack):target==backSurface);if(!borrowed)drop(target);return back;
    }
    IDirect3DSurface9* hdrSkyTarget()const{
        // The non-MSAA sky can already live in the texture the world samples.
        // MSAA keeps its original target and resolve, including edge coverage.
        return hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE?hdrFrame.surface():hdrPresentBack;
    }
    void releaseHdrTargets(){
        if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);hdrSkyValid=false;
        drop(hdrNameContrastPS);
        if(hdrLegacyBack&&hdrPresentBack){IDirect3DSurface9* target=nullptr;if(SUCCEEDED(ext->GetRenderTarget(0,&target))&&target){if(target==hdrPresentBack||target==hdrEncoded.surface())hdrBindBack(hdrLegacyBack);target->Release();}}
        mirrorResources.primarySurface=mirrorResources.cpuSurface=nullptr;
        hdrNativeLighting.reset();hdrEncoded.reset();hdrLegacyWrite=false;
        drop(hdrLegacyBack);drop(hdrPresentBack);
        for(auto*& target:hdrLegacyExtra)drop(target);hdrLegacyExtra.clear();
        hdrOutput.reset();
        nativeHdrPresented=nativeHdrOccluded=false;
    }
    HRESULT hdrBindBack(IDirect3DSurface9* target){
        D3DVIEWPORT9 vp{};RECT scissor{};HRESULT hr=ext->GetViewport(&vp);
        if(SUCCEEDED(hr))hr=ext->GetScissorRect(&scissor);
        if(SUCCEEDED(hr))hr=ext->SetRenderTarget(0,target);
        if(SUCCEEDED(hr))hr=ext->SetViewport(&vp);
        if(SUCCEEDED(hr))hr=ext->SetScissorRect(&scissor);
        return hr;
    }
    HRESULT hdrMirrorWorld(bool writing){
        auto* const encoded=hdrEncoded.surface();
        if(!encoded||hdrLegacyWrite)return S_OK;
        // A state block may record state changes, never insert a draw into it.
        HRESULT hr;
        if(mirrorState.recording)hr=ext->StretchRect(encoded,nullptr,hdrLegacyBack,nullptr,D3DTEXF_NONE);
        else{
            ExtensionDevice::RawScope raw(*ext);
            const bool ownScene=SUCCEEDED(ext->BeginScene());
            hr=hdrEncoded.mirror(ext,hdrLegacyBack,&stateBlocks);
            if(ownScene)ext->EndScene();
        }
        if(FAILED(hr)||!writing)return hr;
        return hdrLegacyWritten();
    }
    HRESULT hdrLegacyWritten(){
        if(hdrUiPhase)hdrUiLegacyEdited=true;
        if(!hdr.active||!hdrEncoded.surface()||hdrLegacyWrite)return S_OK;
        if(hdrUiPhase){hdrLegacyWrite=true;return S_OK;}
        auto* const encoded=hdrEncoded.surface();
        HRESULT hr=S_OK;
        // Preserve the untouched region of partial client writes. Subsequent
        // draws must see the actual logical buffer until the next DISCARD.
        IDirect3DSurface9* bound=nullptr;
        if(FAILED(ext->GetRenderTarget(0,&bound)))return E_FAIL;
        if(bound==encoded)hr=hdrBindBack(hdrLegacyBack);
        drop(bound);
        if(FAILED(hr))return hr;
        hdrLegacyWrite=true;hdrLegacyPrepared=hdrSkyValid=false;
        if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);
        effectCoverage.colorWrite(encoded);
        skyLayers.colorWrite(reinterpret_cast<std::uintptr_t>(encoded));
        return S_OK;
    }
    void rememberUiTextVs(){
        IDirect3DVertexShader9* vs=nullptr;const bool borrowed=ext->peekVertexShader(vs);
        if(!borrowed&&FAILED(ext->GetVertexShader(&vs))){drop(vs);return;}
        const auto& vc=classifyVs(vs);D3DSURFACE_DESC desc{};
        // Font mods can use separate shaders for scalable UI and native text.
        // Stock UI or HDR can finish before fallback learning; retain each
        // proven UI identity for next frame's names in SDR/HDR. Registration clears this bit.
        if(vs&&!(vc.entry&kUiTextTag)&&(vc.entry&kTagMask)!=2&&!vc.world&&!vc.wmo&&!vc.skinned&&!(vc.entry&kWaterTag)&&
            orthographicUiGeometry()&&fullViewport(desc,nullptr,true,false)&&hdrBackTarget()&&hdrUiInputs()){
            ++vsGeneration;vsTags[vs]|=kUiTextTag;
        }
        if(!borrowed)drop(vs);
    }
    const char* hdrBoundarySource(){
        IDirect3DVertexShader9* vs=nullptr;
        const bool borrowed=ext->peekVertexShader(vs);
        const HRESULT hr=borrowed?S_OK:ext->GetVertexShader(&vs);
        if(FAILED(hr)){
            if(!borrowed)drop(vs);
            if(hdrDeferredLogs<8&&hdrDeferredFrame!=frame){hdrDeferredFrame=frame;++hdrDeferredLogs;
                logf("HDR boundary deferred frame=%u reason=shader-query-failed VS=0x%08lx",frame,(unsigned long)hr);}
            return nullptr;
        }
        if(!vs&&fixedUiGeometry())return "fixed-ui";
        const VsClass& vc=classifyVs(vs);
        if(vc.world||vc.wmo||vc.skinned)hdrWorldSeen=true;
        // Once the world UI is known, keep that proof even with effects off.
        // prepareDraw does not establish terrain while the master switch is off.
        const char* source=(vc.entry&kTagMask)==2?"stock-ui":
            uiFallback.isBoundary(reinterpret_cast<std::uintptr_t>(vs),0)?"learned-ui":
            vs&&!vc.world&&!vc.wmo&&!vc.skinned&&!(vc.entry&kWaterTag)&&orthographicUiGeometry()?"orthographic-ui":
            !terrain&&!uiFallback.armed()&&!uiFallback.disarmed()&&!vc.world&&!vc.wmo&&!vc.skinned&&!(vc.entry&kWaterTag)?"screen-space":nullptr;
        if(!borrowed)drop(vs);return source;
    }
    HRESULT hdrLogicalCopy(const char* operation,IDirect3DSurface9* source,IDirect3DSurface9* destination){
        if(!hdr.active||(source!=hdrLegacyBack&&destination!=hdrLegacyBack))return S_OK;
        // Preserve the untouched region. Failed copies must not change the
        // physical draw target or disqualify an otherwise valid UI resolve.
        if(!hdrUiPhase)return hdrMirrorWorld(false);
        // Most frames never read the logical SDR image after UI begins. Retain
        // its exact pre-grade contents on demand, including before partial writes.
        if(!hdrLegacySynced){
            ExtensionDevice::RawScope raw(*ext);const bool ownScene=SUCCEEDED(ext->BeginScene());
            const HRESULT hr=hdrFrame.mirrorLegacy(ext,hdrLegacyBack,&stateBlocks);
            if(ownScene)ext->EndScene();if(FAILED(hr))return hr;hdrLegacySynced=true;
        }
        if(diagnostics()&&++hdrLogicalCopies<=8)logf("HDR logical copy after UI frame=%u operation=%s readLegacy=%u writeLegacy=%u count=%u",frame,operation,unsigned(source==hdrLegacyBack),unsigned(destination==hdrLegacyBack),hdrLogicalCopies);
        return S_OK;
    }
    HRESULT hdrCopyResult(HRESULT result,IDirect3DSurface9* destination){
        if(SUCCEEDED(result)&&destination&&destination==hdrLegacyBack){
            const HRESULT written=hdrLegacyWritten();
            if(FAILED(written))return written;
        }
        return result;
    }
    void hdrBoundaryLog(const char* boundary,unsigned boundaryFrame,bool effectsApplied,bool worldSeen){
        if(hdrBoundaryLogs<12||(hdrBoundaryLogs<64&&hdrLastBoundary!=boundary)){
            ++hdrBoundaryLogs;hdrLastBoundary=boundary;
            logf("HDR boundary frame=%u source=%s %s=%u terrain=%u sceneFormat=%u",boundaryFrame,boundary,std::strcmp(boundary,"present")==0?"appliedBeforeFinish":"applied",unsigned(effectsApplied),unsigned(worldSeen),unsigned(sceneFormat));
        }
    }
    HRESULT hdrBegin(bool present,const char* boundary="present"){
        if(!hdr.active||hdrUiPhase)return S_FALSE;
        const bool sampledHdr=gateFrame;CpuScope hdrTimer(sampledHdr?&cpuHdrFinish:nullptr);
        auto* const hdrProfile=gpuSceneProfile&&(gpuSceneProfile->timing()||monitorFamilies)?gpuSceneProfile.get():nullptr;
        if(hdrProfile)hdrProfile->mark("LateScene");
        NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"HDRFinish",hdrProfile);
        if(!hdrLegacyBack||!hdrPresentBack)return E_FAIL;
        D3DSURFACE_DESC desc{};HRESULT hr=hdrWorldBack()->GetDesc(&desc);
        if(SUCCEEDED(hr)&&!resources(desc.Width,desc.Height,desc.Format,true))hr=E_FAIL;
        bool ownScene=false;if(SUCCEEDED(hr)&&present)ownScene=SUCCEEDED(ext->BeginScene());
        if(SUCCEEDED(hr)){
            ExtensionDevice::RawScope raw(*ext);
            if(!hdrLegacyPrepared){
                hdrFrameSettings=effectiveHdrSettings();
                hr=ext->StretchRect(hdrWorldBack(),nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE);
                if(SUCCEEDED(hr))hr=hdrFrame.prepareLegacy(ext,scene.get(),nullptr,nullptr,desc.Width,desc.Height,0,1,hdrFrameSettings,&stateBlocks);
                hdrLegacyPrepared=SUCCEEDED(hr);
            }
            LARGE_INTEGER now{};
            if(NorthlightFrameParityClock::enabled())now.QuadPart=NorthlightFrameParityClock::counter(frame,cpuFrequency.QuadPart);
            else QueryPerformanceCounter(&now);
            const float dt=hdrTick&&cpuFrequency.QuadPart>0?float(double(now.QuadPart-hdrTick)/cpuFrequency.QuadPart):0;hdrTick=now.QuadPart;
            float reference=NorthlightHdrPipeline::ReferenceGrey,camera[3]{};std::string map;
            const bool observed=hdrWorldSeen&&!debugMode&&!worldDebug&&world&&world->hdrExposureContext(map,camera,reference);
            const NorthlightHdrPipeline::View view{observed?map.c_str():nullptr,camera[0],camera[1],camera[2],reference};
            const bool validWorld=view.valid(),cut=hdrCamera.cut(view);
            if(hdrProfile)hdrProfile->mark("HDRPrepare");
            if(SUCCEEDED(hr)&&frameParity.finalAuditFrame(frame)){
                NorthlightLightingCapture::Capture audit(ext,frameParity.outputDirectory(),frame,frame,frame,
                    desc.Width,desc.Height,"frame-parity-hdr-input");
                audit.finish(audit.imageSaved("hdr-before-finish",hdrSceneReady?hdrPresentBack:hdrFrame.surface()));
            }
            if(SUCCEEDED(hr)&&(NorthlightDiagnosticCapture::pending().load(std::memory_order_relaxed)&NorthlightDiagnosticCapture::Hdr)){
                gpuDiagnosticFrame=true;
                if(hdrCaptureFrame!=frame){
                    hdrCaptureDirectory=NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath));
                    hdrCaptureFrame=frame;
                }
                if(!hdrCaptureDirectory.empty())
                    NorthlightWorldDiagnostics::product(ext,hdrSceneReady?hdrPresentBack:hdrFrame.surface(),hdrCaptureDirectory,
                        "hdr-before-finish",1,true,desc.Width,desc.Height,D3DFMT_A16B16G16R16F,frame);
            }
            if(SUCCEEDED(hr))hr=hdrFrame.finish(ext,hdrSceneReady?hdrPresentBack:nullptr,hdrPresentBack,hdrFrameSettings,dt,validWorld,cut,reference,&stateBlocks,aoRaw,aoRawSurface,ao,aoSurface,hdr.logical.SwapEffect==D3DSWAPEFFECT_DISCARD?nullptr:hdrLegacyBack,
                hdrProfile?+[](void* context,const char* stage){static_cast<NorthlightGpuProfile*>(context)->mark(stage);}:nullptr,hdrProfile,
                sizeof(void*)==4&&hdrProfile?+[](void* context,const char* stage){
                    auto& trace=*static_cast<NorthlightGpuProfile*>(context);
                    if(!std::strcmp(stage,"begin"))trace.beginDetail("HDRBloom");
                    else if(!std::strcmp(stage,"end"))trace.endDetail("Finish");
                    else trace.detailStep(stage);
                }:nullptr,!present&&!hdrPresentFallback);
            if(SUCCEEDED(hr))hdrCamera.accept(view);
        }
        if(ownScene)ext->EndScene();
        if(SUCCEEDED(hr)&&!present)hr=hdrBindBack(hdrPresentBack);
        if(SUCCEEDED(hr)){
            hdrUiPhase=true;hdrUiLegacyEdited=false;hdrLegacySynced=hdr.logical.SwapEffect!=D3DSWAPEFFECT_DISCARD;
            if(!present)hdrBoundaryLog(boundary,frame,applied,terrain);
        }
        else{
            if(hdrFailuresLogged++<8)logf("HDR conversion failed frame=%u HRESULT=0x%08lx; using SDR",frame,(unsigned long)hr);
            hdrMirrorWorld(false);
            stateBlocks.clear();hdrFrame.reset();releaseHdrTargets();hdr.active=false;hdr.reason="hdr-frame-failed";hdr.lastStatus=hr;reportHdrStatus();
        }
        return hr;
    }
    NorthlightHdr::Settings effectiveHdrSettings()const{
        auto result=hdr.settings;
        const auto output=NorthlightHdrSettingsContract::outputNits(result.autoPeak,hdrMonitor.info.maximum,
            result.maxNits,result.paperWhite,result.uiWhite);
        result.maxNits=output.peak;result.paperWhite=output.paperWhite;result.uiWhite=output.uiWhite;return result;
    }
    NorthlightProjectedDrawAudit projectedAudit;
    NorthlightEffectCoverage::Capture effectCoverage;bool effectCoverageNative=false,hdrRainDraw=false,coverageNameDraw=false,questMarkerDraw=false;
    bool indexedCoverageEnabled=false,indexedCoverageDraw=false;
    unsigned effectCoverageShaderSkips=0;
    NorthlightHdr::SkyForeground hdrSkyForeground{true};
    template<class Draw> HRESULT nativeEffectDraw(bool rain,Draw draw){
        const bool nativeBefore=effectCoverageNative,rainBefore=hdrRainDraw;
        effectCoverageNative=true;hdrRainDraw=rain;
        struct Restore {bool& native;bool& rain;bool nativeBefore,rainBefore;
            ~Restore(){native=nativeBefore;rain=rainBefore;}} restore{effectCoverageNative,hdrRainDraw,nativeBefore,rainBefore};
        return draw();
    }
    bool hdrSkyHasEmission()const{return hdrSkyValid&&(hdrSkyEmission||(celestialDiscs&&celestialDiscs->hasHdrSkyEmission()));}
    bool hdrWorldAlphaDraw(bool replay){
        if((!effectCoverageNative&&!replay)||!hdr.active||!hdrSkyHasEmission()||hdrUiPhase||hdrAtUiBoundary||
           !enabled||failed||applied||debugMode||worldDebug)return false;
        const bool text=!replay&&drawUiHashVS;
        if((drawRenderState(D3DRS_ZWRITEENABLE)&&!text)||!(drawRenderState(D3DRS_COLORWRITEENABLE)&7))return false;
        D3DVIEWPORT9 vp{};
        // Rain and world text are foreground outside the model depth band too.
        return SUCCEEDED(ext->GetViewport(&vp))&&nameMaskFullViewport(vp)&&
           (hdrRainDraw||text||(NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,vp.MinZ,vp.MaxZ)==NorthlightWorldDrawDomain::Band::World&&
           NorthlightWorldDrawDomain::depthTested(drawRenderState(D3DRS_ZENABLE),drawRenderState(D3DRS_ZFUNC))))&&
           worldDepthBound()&&hdrBackTarget();
    }
    template<class Draw> void hdrReplayWorldAlpha(Draw submit,bool replay){
        if(!hdrWorldAlphaDraw(replay))return;
        if(spellQueryN||spellQueryUnknown||drawRenderState(D3DRS_ZWRITEENABLE)){
            // A depth-writing name may fail its own depth test on replay.
            // Preserve the complete native scene for unsupported MRT or queries.
            hdrSkyValid=false;hdrSkyRejected=true;if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);return;
        }
        // Clear depth still belongs to the sky after smoke and other native
        // layers without depth writes. Replay only unsupported MRT transfers.
        extensionWork("HDR sky foreground",[&]{hdrReplaySky(true,false,submit);});
    }
    bool hdrFixedSkyPossible()const{
        // The draw holds the mirror gate. Known programmable bindings cannot
        // use fixedDraw; unknown bindings retain its authoritative checks.
        return !mirrorState.active()||
            (!(mirrorState.pixelShaderKnown&&mirrorState.pixelShader)&&
             !(mirrorState.vertexShaderKnown&&mirrorState.vertexShader));
    }
    static HRESULT paintParticleCoverage(void* context,unsigned mode,IDirect3DPixelShader9* pixel,void* paint,HRESULT(*call)(void*)){
        auto& owner=*static_cast<Device*>(context);
        return owner.effectCoverage.draw(owner.ext,NorthlightEffectCoverage::Write(mode),[&]{return call(paint);},false,pixel);
    }
    static HRESULT paintIndexedCoverage(void* context,void* paint,HRESULT(*call)(void*)){
        auto& owner=*static_cast<Device*>(context);
        return owner.ext->indexedPairBindings([&]{
            return owner.effectCoverage.draw(owner.ext,NorthlightEffectCoverage::Write::Clear,[&]{return call(paint);});
        });
    }
    static HRESULT paintNativeLightCoverage(void* context,void* draw,WorldRenderer::NativeLightDraw call){
        auto& owner=*static_cast<Device*>(context);
        // Native light shaders compose their outputs with coverage while the
        // planes are bound. Flush the prior palette before entering that path.
        struct Restore {bool& routed;~Restore(){routed=true;}} restore{owner.indexedCoverageDraw};
        owner.indexedCoverageDraw=false;
        if(owner.gameIndexedPair->pendingCoverage())owner.flushIndexedPair("nativeCoverage");
        return owner.effectCoverage.draw(owner.ext,NorthlightEffectCoverage::Write::Clear,[&]{
            const auto* pixel=owner.effectCoverage.nativePixel();
            return call(draw,pixel,pixel?pixel->bound:nullptr);
        });
    }
    bool canDeferIndexedCoverage()const{
        if(!indexedCoverageEnabled||!indexedPairGate||gameIndexedPair->joiningRanges()||hdrUiPhase||skyPlanet.ready()||auroraDrawProven||
           spellQueryN||spellQueryUnknown||!mirrorState.active()||!mirrorState.vertexShaderKnown||!mirrorState.vertexShader||
           (autoBump&&(autoBump->active()||autoBump->nativeMaterialPending()))||
           (modelNormals&&modelNormals->mayWriteNativeMrt()))return false;
        if(!world)return true;
        const auto& settings=world->surfaceSettings();
        return !world->needsDiagnosticFallback()&&
            (!(settings.treeCanopy||settings.treeCrown)||!mirrorState.textureKnown[0]||
             !NorthlightTreeCanopy::contains(mirrorState.textures[0]));
    }
    unsigned coverageRejectLogs=0;
    void logCoverageRejection(bool replay){
        if(!diagnostics()||(coverageRejectLogs>=8&&!sampled()))return;
        ++coverageRejectLogs;
        const auto& plane=effectCoverage.rejectedPlane();
        auto stage=[&](DWORD i,D3DTEXTURESTAGESTATETYPE key){
            DWORD value=0;return SUCCEEDED(ext->GetTextureStageState(i,key,&value))?unsigned(value):~0u;
        };
        auto hash=[](auto* shader)->unsigned long long{
            if(!shader)return 0;
            DWORD code[1024];UINT bytes=sizeof(code);
            const auto ok=SUCCEEDED(shader->GetFunction(code,&bytes))&&bytes<=sizeof(code);
            const auto h=ok?NorthlightShaderTags::fnv1a(code,bytes):0;
            shader->Release();return h;
        };
        IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        ext->GetVertexShader(&vs);ext->GetPixelShader(&ps);
        DWORD fvf=0;ext->GetFVF(&fvf);
        logf("EFFECT_COVERAGE_REJECT frame=%u draw=%u primitives=%u replay=%u plane=%s slot=%u write=%u reason=%s vs=%016llx ps=%016llx fvf=%u zWrite=%u alphaTest=%u alphaFunc=%u alphaRef=%u blend=%u src=%u dst=%u op=%u fog=%u specular=%u colorStage=%u,%u,%u alphaStage=%u,%u,%u stage1=%u uv=%u transform=%u result=%u",
             frame,drawCalls,spellArgs.primCount,unsigned(replay),effectCoverage.rejectedAlpha()?"alpha":"emission",plane.rejectedSlot,unsigned(plane.rejectedWrite),plane.rejectedReason,
             hash(vs),hash(ps),unsigned(fvf),unsigned(drawRenderState(D3DRS_ZWRITEENABLE)),unsigned(drawRenderState(D3DRS_ALPHATESTENABLE)),
             unsigned(drawRenderState(D3DRS_ALPHAFUNC)),unsigned(drawRenderState(D3DRS_ALPHAREF)),unsigned(drawRenderState(D3DRS_ALPHABLENDENABLE)),
             unsigned(drawRenderState(D3DRS_SRCBLEND)),unsigned(drawRenderState(D3DRS_DESTBLEND)),unsigned(drawRenderState(D3DRS_BLENDOP)),
             unsigned(drawRenderState(D3DRS_FOGENABLE)),unsigned(drawRenderState(D3DRS_SPECULARENABLE)),
             stage(0,D3DTSS_COLOROP),stage(0,D3DTSS_COLORARG1),stage(0,D3DTSS_COLORARG2),stage(0,D3DTSS_ALPHAOP),stage(0,D3DTSS_ALPHAARG1),
             stage(0,D3DTSS_ALPHAARG2),stage(1,D3DTSS_COLOROP),stage(0,D3DTSS_TEXCOORDINDEX),stage(0,D3DTSS_TEXTURETRANSFORMFLAGS),stage(0,D3DTSS_RESULTARG));
    }
    bool hdrEncodedDraw()const{
        return hdr.active&&!hdrUiPhase&&!applied&&hdrEncoded.surface()&&!hdrLegacyWrite&&!mirrorState.recording;
    }
    template<class Draw> auto hdrSceneSubmit(bool sky,Draw draw,IDirect3DVertexShader9* preparedSource=nullptr){
        using Kind=NorthlightNativeHdrLighting::Surface;
        auto kind=Kind::None;
        if(!sky&&hdrEncodedDraw()&&!questMarkerDraw){
            IDirect3DVertexShader9* vs=nullptr;
            const bool borrowed=ext->peekVertexShader(vs);
            if(preparedSource)kind=hdrNativeLighting.kind(preparedSource);
            else{
                if(borrowed||SUCCEEDED(ext->GetVertexShader(&vs)))kind=hdrNativeLighting.kind(vs);
                if(!borrowed)drop(vs);
            }
            if(kind!=Kind::None){
                const bool write=drawRenderState(D3DRS_ZWRITEENABLE)!=FALSE;
                const bool blend=drawRenderState(D3DRS_ALPHABLENDENABLE)!=FALSE;
                const bool emission=kind==Kind::SelfLit&&blend&&!write&&drawRenderState(D3DRS_ZENABLE)&&
                    drawRenderState(D3DRS_BLENDOP)==D3DBLENDOP_ADD&&drawRenderState(D3DRS_DESTBLEND)==D3DBLEND_ONE&&
                    (drawRenderState(D3DRS_SRCBLEND)==D3DBLEND_SRCALPHA||drawRenderState(D3DRS_SRCBLEND)==D3DBLEND_ONE);
                if(((!write||blend)&&!emission)||!hdrBackTarget())kind=Kind::None;
            }
        }
        return [this,kind,draw]{
            if(kind==Kind::None||!hdrEncodedDraw())return draw();
            // The retained draw has already proved the installed MRT shader.
            // The mirror exposes the game shader here. Rebinding it would
            // discard the normal target, material state and instancing window.
            if(hybridNormalDraw&&hybridNormalDraw->resident)return draw();
#ifdef NORTHLIGHT_M2_RECEIVER
            if(mirrorState.m2Receiver&&mirrorState.m2Receiver->resident)return draw();
#endif
            return hdrNativeLighting.draw(ext,kind,draw);
        };
    }
    bool hdrEmitter(IDirect3DDevice9* device,IDirect3DVertexShader9* vs,IDirect3DPixelShader9* ps,bool additive)const{
        if(!vs||!ps)return !vs&&!ps&&particleCapture.fixedGlow(device);
        const auto tag=vsTags.find(vs);
        const unsigned family=tag==vsTags.end()?0:(unsigned(tag->second)>>kFamilyShift)&7u;
        const bool particle=family==NorthlightM2Family::kParticle||family==NorthlightM2Family::kParticleUnlit;
        if(additive&&particle)return true;
        return (particle||hdrNativeLighting.kind(vs)==NorthlightNativeHdrLighting::Surface::SelfLit)&&
               (device==ext?particleCapture.glow(ext,ps):particleCapture.glow(device,ps));
    }
    bool hdrEmitterReplay(IDirect3DDevice9* device,IDirect3DVertexShader9* vs){
        DWORD z=0,write=1,blend=0,op=0,src=0,dst=0;
        if(questMarkerDraw||hdrRainDraw||FAILED(device->GetRenderState(D3DRS_ZENABLE,&z))||!z||
           FAILED(device->GetRenderState(D3DRS_ZWRITEENABLE,&write))||write||
           FAILED(device->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||!blend||
           FAILED(device->GetRenderState(D3DRS_BLENDOP,&op))||op!=D3DBLENDOP_ADD||
           FAILED(device->GetRenderState(D3DRS_SRCBLEND,&src))||FAILED(device->GetRenderState(D3DRS_DESTBLEND,&dst))||
           !((dst==D3DBLEND_ONE&&(src==D3DBLEND_ONE||src==D3DBLEND_SRCALPHA))||
             (dst==D3DBLEND_INVSRCALPHA&&src==D3DBLEND_SRCALPHA)))return false;
        IDirect3DPixelShader9* ps=nullptr;
        if(FAILED(device->GetPixelShader(&ps)))return false;
        const bool proven=hdrEmitter(device,vs,ps,dst==D3DBLEND_ONE);
        drop(ps);return proven;
    }
    IDirect3DPixelShader9* hdrEncodedSource(bool sky){
        if(!hdrEncodedDraw()||(sky&&!hdrStarDraw)||questMarkerDraw||hdrRainDraw)return nullptr;
        const bool blended=drawRenderState(D3DRS_ALPHABLENDENABLE)!=FALSE;
        if(!blended){
            // A depth-disabled screen quad can still have a stale ZWRITE bit.
            // Modulate and other later screen blends expect the original UNORM
            // source range. A perspective world draw must retain its highlights.
            float rows[16];
            if(drawRenderState(D3DRS_ZENABLE)||!hdrBoundarySource()||
                FAILED(ext->GetVertexShaderConstantF(0,rows,4))||!NorthlightUiBoundary::screenSpaceRows(rows))return nullptr;
        }
        if(!hdrBackTarget())return nullptr;
        const auto src=blended?drawRenderState(D3DRS_SRCBLEND):0;
        const auto dst=blended?drawRenderState(D3DRS_DESTBLEND):0;
        const bool additive=blended&&dst==D3DBLEND_ONE&&(src==D3DBLEND_ONE||src==D3DBLEND_SRCALPHA)&&
            drawRenderState(D3DRS_BLENDOP)==D3DBLENDOP_ADD&&!drawRenderState(D3DRS_ZWRITEENABLE);
        const bool over=blended&&dst==D3DBLEND_INVSRCALPHA;
        if(blended&&!additive&&!over&&src!=D3DBLEND_SRCALPHA&&src!=D3DBLEND_INVSRCALPHA&&dst!=D3DBLEND_SRCALPHA)return nullptr;
        IDirect3DPixelShader9* ps=nullptr;
        const bool borrowed=ext->peekPixelShader(ps);
        if(!borrowed&&FAILED(ext->GetPixelShader(&ps)))return nullptr;
        // Stock stars fade with SRC_ALPHA and either ONE or INV_SRC_ALPHA.
        // Keep the native blend and alpha, including any second sky mask.
        const bool fadingStar=hdrStarDraw&&over&&src==D3DBLEND_SRCALPHA&&
            !drawRenderState(D3DRS_ZWRITEENABLE)&&drawRenderState(D3DRS_BLENDOP)==D3DBLENDOP_ADD;
        bool glow=hdrStarDraw&&(additive||fadingStar)&&(ps||particleCapture.fixedModulate(ext));
        if(hdrStarDraw&&!glow){if(!borrowed)drop(ps);return nullptr;}
        if(!glow&&(additive||(over&&src==D3DBLEND_SRCALPHA&&!drawRenderState(D3DRS_ZWRITEENABLE)&&
            drawRenderState(D3DRS_BLENDOP)==D3DBLENDOP_ADD))&&drawRenderState(D3DRS_ZENABLE)){
            IDirect3DVertexShader9* vs=nullptr;
            const bool known=ext->peekVertexShader(vs);
            if(known||SUCCEEDED(ext->GetVertexShader(&vs)))glow=hdrEmitter(ext,vs,ps,additive);
            if(!known)drop(vs);
        }
        // Keep source alpha in range even when the material has no emitter
        // proof. Additive and inverted-alpha draws can still carry bright RGB.
        const auto white=NorthlightHdrPipeline::ScRgbWhite;
        auto* replacement=glow?(ps?hdrColor.replacement(ext,ps,white,5,true):hdrColor.fixedEmitter(ext,true)):nullptr;
        if(!replacement&&ps)replacement=hdrColor.replacement(ext,ps,white,!blended||over?4:6,true);
        if(!borrowed)drop(ps);
        return replacement;
    }
    template<class Draw> HRESULT effectCoverageDraw(Draw submit,bool replay=false,bool sky=false,bool* skyCaptured=nullptr,
                                                     const NorthlightDrawSnapshot::Draw* ordered=nullptr){
        bool foregroundCaptured=false;
        auto native=[&]()->HRESULT{
            if(sky&&skyCaptured&&hdrSkyHasEmission()&&hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE&&hdrFixedSkyPossible()){
                ExtensionDevice::RawScope raw(*ext);bool captured=false;
                const HRESULT hr=hdrColor.fixedDraw(ext,80,submit,&stateBlocks,&hdrSkyForeground,hdrSkyTarget(),&captured);
                if(captured){*skyCaptured=true;return hr;}
            }
            if(hdrWorldAlphaDraw(replay)){
                HRESULT hr=E_FAIL;
                if(hdrSkyForeground.draw(ext,hdrSkyTarget(),NorthlightBackend::isPackagedDxvk(selectedBackend),submit,hr)){
                    foregroundCaptured=true;return hr;
                }
            }
            return submit();
        };
        auto capture=[&]()->HRESULT{
        auto finishIndexedCoverage=[&]{
            if(indexedPairGate&&gameIndexedPair->pendingCoverage())flushIndexedPair("coverageExit");
        };
        auto* const hdrSource=hdrEncodedSource(sky);
        auto fallback=[&]{
            finishIndexedCoverage();effectCoverage.endBatch();
            return hdrSource?effectCoverage.draw(ext,NorthlightEffectCoverage::Write::None,native,false,hdrSource):native();
        };
#ifdef NORTHLIGHT_PROFILE_BUILD
        static const bool measureWithoutCoverage=[] {
            const char* value=std::getenv("NORTHLIGHT_PROFILE_SCENE_ABLATION");
            return value&&std::strcmp(value,"coverage")==0;
        }();
        if(measureWithoutCoverage)return fallback();
#endif
        if((!effectCoverageNative&&!replay)||!enabled||failed||applied||!terrain||!projectionValid||debugMode||worldDebug)return fallback();
        // Rain already writes coverage and colour to RT1/RT2. The generic
        // two-plane write would run out of targets and discard foreground RGB.
        if(!replay&&hdrRainDraw&&rainColorBound)return fallback();
        const bool zWrite=drawRenderState(D3DRS_ZWRITEENABLE)!=FALSE;
        const bool blend=drawRenderState(D3DRS_ALPHABLENDENABLE)!=FALSE;
        const bool marker=!replay&&questMarkerDraw;
        if(zWrite&&!blend&&!marker&&!effectCoverage.active()){
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            if(hybridNormalDraw&&hybridNormalDraw->packet.proposed&&!replay)hybridNormalDraw->packet.coverageBypass=true;
#endif
            return fallback();
        }
        using namespace NorthlightEffectCoverage;
        unsigned entry=0;
        IDirect3DVertexShader9* coverageVertex=nullptr;
        // Blended Z writers can be faded models. Only opaque Z writers can skip the shader tag lookup.
        // An unknown binding still needs the original getter/failure path.
        if(!zWrite||blend||!mirrorState.active()||!mirrorState.vertexShaderKnown||!mirrorState.vertexShader){
            // Replay restores its own shader. Read the binding at submission.
            IDirect3DVertexShader9* vertex=nullptr;bool releaseVertex=false;
            if(!ext->peekVertexShader(vertex)){
                if(FAILED(ext->GetVertexShader(&vertex)))return fallback();
                releaseVertex=true;
            }
            const auto tag=vsTags.find(vertex);entry=tag==vsTags.end()?0u:unsigned(tag->second);
            coverageVertex=vertex; // The device retains the binding through classification.
            if(releaseVertex)drop(vertex);
        }else if(gateFrame){
            ++effectCoverageShaderSkips;
        }
        const unsigned family=(entry>>kFamilyShift)&7u;
        const DWORD src=blend?drawRenderState(D3DRS_SRCBLEND):0,dst=blend?drawRenderState(D3DRS_DESTBLEND):0,op=blend?drawRenderState(D3DRS_BLENDOP):0;
        const bool additive=blend&&op==D3DBLENDOP_ADD&&dst==D3DBLEND_ONE;
        const DWORD writes=drawRenderState(D3DRS_COLORWRITEENABLE);
        bool faded=family==unsigned(NorthlightSpellLayer::Family::Model)&&
            NorthlightForeground::fadedModel(zWrite,writes,foregroundBlend(blend,src,dst,op));
        if(faded&&coverageVertex&&world&&!(entry&kUnlitTag)){
            // A proven M2 palette supplies the bone translation in view space.
            float rows[12];
            if(world->paletteRows(coverageVertex,rows)&&
               NorthlightForeground::distantReceiver(true,rows[3],rows[7],rows[11]))faded=false;
        }
        // A lit alpha mesh (fins, crests) or ripple drawn over native water
        // must survive the later surface replacement just like particles.
        bool waterOverlay=false;
#ifdef NORTHLIGHT_WATER
        // The MRT vertex shader is a private variant without a game shader tag.
        // Saving it as foreground paints the stock water back over every tile
        // after the first. Replayed effects use their own restored bindings.
        const bool waterSurface=(entry&kWaterTag)||(!replay&&water&&water->isMrtDraw());
        waterOverlay=tideglassWaterDrawn&&(!zWrite||faded)&&!hdrRainDraw&&!waterSurface&&
            (blend||family==unsigned(NorthlightSpellLayer::Family::Ripples)||
             family==unsigned(NorthlightSpellLayer::Family::Model));
#endif
        const bool nativeOverlay=faded||waterOverlay||(entry&kUnlitTag)||family==unsigned(NorthlightSpellLayer::Family::Particle)||
            family==unsigned(NorthlightSpellLayer::Family::ParticleUnlit)||
            (additive&&(family==unsigned(NorthlightSpellLayer::Family::Model)||family==unsigned(NorthlightSpellLayer::Family::Projected)));
        const bool nameAlpha=!replay&&coverageNameDraw&&blend&&op==D3DBLENDOP_ADD&&src==D3DBLEND_SRCALPHA&&dst==D3DBLEND_INVSRCALPHA&&(writes&7)==7;
        const Write classified=nameAlpha?Write::Alpha:classify(effectCoverage.active(),zWrite&&!marker&&!faded,blend,src,dst,op,writes,nativeOverlay||marker);
        const Write write=waterLayer(classified,waterOverlay,!zWrite&&!nameAlpha&&!marker&&(entry&kDiffuseModelTag));
        if(write==Write::None)return fallback();
        const auto worldState=NorthlightDrawPreparation::readHeldWorldState(ext,mirrorState,projectionValid,worldMinDepth,worldMaxDepth);
        if(!worldState.inWorld||!nameMaskFullViewport(worldState.viewport)||!worldDepthBound())return fallback();
#ifdef NORTHLIGHT_WATER
        if(waterOverlay){
            tideglassOverlayDrawn=true;
            captureTideglassBaseline();
        }
#endif
        effectCoverage.allowMultisample(NorthlightBackend::isPackagedDxvk(selectedBackend));
        if(ordered&&!replay&&!sky&&zWrite&&!blend&&write==Write::Clear&&canDeferIndexedCoverage()){
            struct Restore {bool& routed;~Restore(){routed=false;}} restore{indexedCoverageDraw};
            indexedCoverageDraw=true;
            return native();
        }
        finishIndexedCoverage();
        if(!hdrSource&&ordered&&particlePairGate&&effectCoverage.bothPlanesActive()&&
           (family==unsigned(NorthlightSpellLayer::Family::Particle)||family==unsigned(NorthlightSpellLayer::Family::ParticleUnlit))){
            // Bind just the shader that writes the coverage targets around
            // the combined physical draw.
            return gameParticlePair->submit({ordered->base,ordered->vertices,ordered->primitives},
                !spellQueryN&&!spellQueryUnknown&&mirrorState.active(),
                [&]{return effectCoverage.draw(ext,write,native,replay);},
                {this,&Device::paintParticleCoverage,unsigned(write)});
        }
        return effectCoverage.draw(ext,write,native,replay,hdrSource);
        };
        const auto rejected=effectCoverage.rejectedErases();
        const HRESULT hr=capture();
        if(!rejected&&effectCoverage.rejectedErases())logCoverageRejection(replay);
        if(SUCCEEDED(hr)&&!foregroundCaptured)hdrReplayWorldAlpha(submit,replay);
        return hr;
    }
    template<class Draw> HRESULT projectedDraw(unsigned count,unsigned phase,Draw draw){
        if(count>256||!spellTraceFrame||!diagnostics()||!world||!NorthlightQuality::renderProfile(world->surfaceSettings())||
           !projectedAudit.canSample(frame)||
           !spellOn||spellQueryN||spellQueryUnknown||
           (enabled&&(!terrain||!projectionValid||!worldDepthBound())))return draw();
        // phase: 0 native scene, 1 native after composition, 2 early spell drain,
        // 3 spell replay after composition; bit 2 marks disabled Northlight effects.
        return projectedAudit.draw(ext,frame,phase|(enabled?0u:4u),count,draw);
    }
    static HRESULT spellProjectedDraw(void* context,IDirect3DDevice9* device,const NorthlightSpellLayer::DrawArgs& args,bool afterEffects){
        auto& owner=*static_cast<Device*>(context);
        return owner.projectedDraw(args.primCount,afterEffects?3u:2u,[&]{
            if(afterEffects&&owner.hdrSceneReady&&owner.hdrBackTarget()){
                const HRESULT hr=owner.hdrBindBack(owner.hdrPresentBack);if(FAILED(hr))return hr;
                // Replay has restored the native shaders. Only exact known
                // particle VS identities opt into the proven additive transfer.
                unsigned family=0;IDirect3DVertexShader9* vs=nullptr;
                if(SUCCEEDED(device->GetVertexShader(&vs))&&vs){
                    const auto tag=owner.vsTags.find(vs);
                    if(tag!=owner.vsTags.end())family=unsigned(tag->second>>kFamilyShift)&7u;
                }
                const bool glow=owner.hdrEmitterReplay(device,vs);
                if(vs)vs->Release();
                const auto layersBefore=owner.hdrColor.layers;
                const auto result=owner.hdrColor.draw(device,NorthlightHdrPipeline::ScRgbWhite,[&]{return args.submit(device);},glow?family:0,&owner.stateBlocks,glow);
                if(owner.hdrColor.layers!=layersBefore)owner.hdrLayerDiagnostic("particle");
                return result;
            }
            return owner.effectCoverageDraw([&]{return args.submit(device);},true);
        });
    }
    void pollProjectedAudit(){
        projectedAudit.poll([&](const NorthlightProjectedDrawAudit::Result& r){
            logf("PROJECTED_VISIBILITY frame=%u phase=%u effects=%u primitives=%u visibleSamples=%lu potentialSamples=%lu src=%lu dst=%lu zfunc=%lu depthBias=%08lx slopeBias=%08lx alphaTest=%lu fvf=%08lx vs=%p ps=%p texture=%p status=%08lx queryFlush=0 colourWritesInProbe=0",
                r.frame,r.phase&3,unsigned(!(r.phase&4)),r.primitives,(unsigned long)r.visible,(unsigned long)r.potential,(unsigned long)r.source,(unsigned long)r.destination,(unsigned long)r.depthFunction,(unsigned long)r.depthBias,(unsigned long)r.slopeBias,(unsigned long)r.alphaTest,(unsigned long)r.fvf,reinterpret_cast<void*>(r.vertex),reinterpret_cast<void*>(r.pixel),reinterpret_cast<void*>(r.texture),(unsigned long)r.status);
        });
        if(spellTraceFrame&&diagnostics()&&world&&NorthlightQuality::renderProfile(world->surfaceSettings()))
            logf("PROJECTED_AUDIT frame=%u probes=%u pending=%u disabled=%u maxPerFrame=16 maxPending=32 queryFlush=0",frame,projectedAudit.probes(frame),projectedAudit.pending(),unsigned(projectedAudit.disabled()));
    }
    void hdrLayerDiagnostic(const char* path="ui"){
        if(hdrLayerStateLogs>=12||!diagnostics())return;
        ++hdrLayerStateLogs;DWORD rs[11]={},ts[7]={};
        DWORD fvf=0;ext->GetFVF(&fvf);IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        ext->GetVertexShader(&vs);ext->GetPixelShader(&ps);
        logf("HDR_LAYER_SOURCE frame=%u path=%s fvf=%08lx vs=%u ps=%u",frame,path,(unsigned long)fvf,unsigned(vs!=nullptr),unsigned(ps!=nullptr));
        if(ps){std::vector<DWORD> words;const auto hash=shaderHash(ps,words);std::vector<NorthlightHdrUi::Instruction> ops;unsigned slots=0;D3DCAPS9 caps{};
            const bool parsed=NorthlightHdrUi::parse(reinterpret_cast<const std::uint32_t*>(words.data()),words.size(),ops,slots);ext->GetDeviceCaps(&caps);
            logf("HDR_LAYER_SHADER frame=%u version=%08lx hash=%016llx parsed=%u slots=%u sm2Slots=%d",frame,words.empty()?0ul:(unsigned long)words[0],(unsigned long long)hash,unsigned(parsed),slots,int(caps.PS20Caps.NumInstructionSlots));}
        drop(vs);drop(ps);
        const D3DRENDERSTATETYPE states[]={D3DRS_ALPHABLENDENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,D3DRS_FOGENABLE,D3DRS_COLORWRITEENABLE,D3DRS_LIGHTING,D3DRS_SPECULARENABLE,D3DRS_ALPHATESTENABLE,D3DRS_ALPHAREF,D3DRS_ALPHAFUNC};
        const D3DTEXTURESTAGESTATETYPE stages[]={D3DTSS_COLOROP,D3DTSS_COLORARG1,D3DTSS_COLORARG2,D3DTSS_ALPHAOP,D3DTSS_ALPHAARG1,D3DTSS_ALPHAARG2,D3DTSS_TEXCOORDINDEX};
        for(unsigned i=0;i<11;++i)ext->GetRenderState(states[i],rs+i);
        for(unsigned i=0;i<7;++i)ext->GetTextureStageState(0,stages[i],ts+i);
        DWORD next=0,transform=0;ext->GetTextureStageState(1,D3DTSS_COLOROP,&next);ext->GetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,&transform);
        logf("HDR_LAYER_STATE frame=%u blend=%lu src=%lu dst=%lu op=%lu fog=%lu writes=%lu color=%lu,%lu,%lu alpha=%lu,%lu,%lu coordinates=%lu next=%lu transform=%lu lighting=%lu specular=%lu alphaTest=%lu alphaRef=%lu alphaFunc=%lu",frame,(unsigned long)rs[0],(unsigned long)rs[1],(unsigned long)rs[2],(unsigned long)rs[3],(unsigned long)rs[4],(unsigned long)rs[5],(unsigned long)ts[0],(unsigned long)ts[1],(unsigned long)ts[2],(unsigned long)ts[3],(unsigned long)ts[4],(unsigned long)ts[5],(unsigned long)ts[6],(unsigned long)next,(unsigned long)transform,(unsigned long)rs[6],(unsigned long)rs[7],(unsigned long)rs[8],(unsigned long)rs[9],(unsigned long)rs[10]);
        IDirect3DBaseTexture9* first=nullptr;D3DSURFACE_DESC firstDesc{};DWORD result=0;
        ext->GetTexture(0,&first);ext->GetTextureStageState(0,D3DTSS_RESULTARG,&result);
        if(first&&first->GetType()==D3DRTYPE_TEXTURE)static_cast<IDirect3DTexture9*>(first)->GetLevelDesc(0,&firstDesc);
        logf("HDR_LAYER_TEXTURE frame=%u type=%u format=%u size=%ux%u result=%lu",frame,first?unsigned(first->GetType()):0,unsigned(firstDesc.Format),firstDesc.Width,firstDesc.Height,(unsigned long)result);drop(first);
        for(unsigned stage=1;stage<3;++stage){
            DWORD values[9]{};for(unsigned i=0;i<7;++i)ext->GetTextureStageState(stage,stages[i],values+i);
            ext->GetTextureStageState(stage,D3DTSS_TEXTURETRANSFORMFLAGS,values+7);ext->GetTextureStageState(stage,D3DTSS_RESULTARG,values+8);
            IDirect3DBaseTexture9* texture=nullptr;ext->GetTexture(stage,&texture);
            logf("HDR_LAYER_STAGE frame=%u stage=%u texture=%u color=%lu,%lu,%lu alpha=%lu,%lu,%lu coordinates=%lu transform=%lu result=%lu",frame,stage,unsigned(texture!=nullptr),(unsigned long)values[0],(unsigned long)values[1],(unsigned long)values[2],(unsigned long)values[3],(unsigned long)values[4],(unsigned long)values[5],(unsigned long)values[6],(unsigned long)values[7],(unsigned long)values[8]);drop(texture);
        }
    }
    bool orthographicUiGeometry(){
        DWORD z=1,zw=1,zf=0;float rows[16];D3DVIEWPORT9 vp{};
        return SUCCEEDED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&zw))&&!zw&&
            SUCCEEDED(ext->GetRenderState(D3DRS_ZENABLE,&z))&&SUCCEEDED(ext->GetRenderState(D3DRS_ZFUNC,&zf))&&(!z||zf==D3DCMP_ALWAYS)&&
            SUCCEEDED(ext->GetViewport(&vp))&&vp.X==0&&vp.Y==0&&
            SUCCEEDED(ext->GetVertexShaderConstantF(0,rows,4))&&NorthlightUiBoundary::fullWindowOrthoRows(rows,vp.Width,vp.Height,vp.MinZ,vp.MaxZ);
    }
    bool fixedUiGeometry(){
        DWORD z=1,write=1,function=0,fvf=0;
        if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
           FAILED(ext->GetRenderState(D3DRS_ZFUNC,&function))||(z&&(write||function!=D3DCMP_ALWAYS))||FAILED(ext->GetFVF(&fvf)))return false;
        if(fvf&D3DFVF_POSITION_MASK)return (fvf&D3DFVF_POSITION_MASK)==D3DFVF_XYZRHW;
        IDirect3DVertexDeclaration9* declaration=nullptr;
        if(FAILED(ext->GetVertexDeclaration(&declaration))||!declaration)return false;
        D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1]{};UINT count=MAXD3DDECLLENGTH+1;
        const HRESULT hr=declaration->GetDeclaration(elements,&count);drop(declaration);
        if(FAILED(hr))return false;
        for(UINT i=0;i<count&&elements[i].Stream!=0xff;++i)
            if(elements[i].Usage==D3DDECLUSAGE_POSITIONT&&elements[i].UsageIndex==0&&elements[i].Type==D3DDECLTYPE_FLOAT4)return true;
        return false;
    }
    bool hdrUiInputs(){
        // Scene passes can share UI geometry. Only the textures actually read
        // by this draw may establish the boundary, including fixed-function UI.
        auto texturesSafe=[&](unsigned samplers,bool vertex){
            for(unsigned i=0;i<(vertex?4u:16u);++i)if(samplers&(1u<<i)){
                const DWORD stage=vertex?D3DVERTEXTEXTURESAMPLER0+i:i;
                IDirect3DBaseTexture9* texture=nullptr;const HRESULT read=ext->GetTexture(stage,&texture);
                const bool sceneInput=texture&&NorthlightSpellLayer::isRenderTargetTexture(texture);drop(texture);
                if(sceneInput&&hdrDeferredLogs<8&&hdrDeferredFrame!=frame){hdrDeferredFrame=frame;++hdrDeferredLogs;
                    logf("HDR boundary deferred frame=%u reason=scene-texture stage=%s sampler=%u",frame,vertex?"vs":"ps",i);}
                if(FAILED(read)||sceneInput)return false;
            }
            return true;
        };
        auto safe=[&](void* shader,bool vertex){
            const auto found=shaderReads.find(shader);
            return found!=shaderReads.end()&&found->second.exact&&found->second.vertex==vertex&&texturesSafe(found->second.samplers,vertex);
        };
        auto fixedPixels=[&]{
            unsigned samplers=0;
            for(unsigned i=0;i<8;++i){
                DWORD color=0,alpha=0;
                if(FAILED(ext->GetTextureStageState(i,D3DTSS_COLOROP,&color)))return false;
                if(color==D3DTOP_DISABLE)break;
                if(FAILED(ext->GetTextureStageState(i,D3DTSS_ALPHAOP,&alpha)))return false;
                for(unsigned channel=0;channel<2;++channel){
                    const DWORD op=channel?alpha:color;
                    if(op==D3DTOP_DISABLE)continue;
                    if(op!=D3DTOP_SELECTARG1&&op!=D3DTOP_SELECTARG2&&op!=D3DTOP_MODULATE&&op!=D3DTOP_MODULATE2X&&op!=D3DTOP_MODULATE4X&&op!=D3DTOP_ADD)return false;
                    for(unsigned arg=1;arg<=2;++arg){
                        if((op==D3DTOP_SELECTARG1&&arg==2)||(op==D3DTOP_SELECTARG2&&arg==1))continue;
                        DWORD value=0;const auto state=channel?(arg==1?D3DTSS_ALPHAARG1:D3DTSS_ALPHAARG2):(arg==1?D3DTSS_COLORARG1:D3DTSS_COLORARG2);
                        if(FAILED(ext->GetTextureStageState(i,state,&value)))return false;
                        if((value&D3DTA_SELECTMASK)==D3DTA_TEXTURE)samplers|=1u<<i;
                    }
                }
            }
            return texturesSafe(samplers,false);
        };
        IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        const bool known=SUCCEEDED(ext->GetVertexShader(&vs))&&SUCCEEDED(ext->GetPixelShader(&ps));
        const bool ui=known&&(!vs||safe(vs,true))&&(ps?safe(ps,false):fixedPixels());
        drop(vs);drop(ps);return ui;
    }
    void armUiDrawDiagnostic(){
        try{
            const auto directory=NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath));
            if(!directory.empty()){
                uiDrawDiagnostic.arm(directory+"/ui",frame+1);
                logf("UI_DRAW diagnostic armed directory=%s",directory.c_str());
                return;
            }
        }catch(...){}
        logf("UI_DRAW diagnostic directory unavailable");
    }
    void captureUiDraw()noexcept try{
        if(!uiDrawDiagnostic.probe(frame))return;
        // Reads through the backend preserve the mirror for the comparison.
        auto* backend=ext->real;
        D3DSURFACE_DESC desc{};
        if(!fullViewport(desc,nullptr,true,false)||!hdrBackTarget())return;
        NorthlightUiDrawDiagnostic::Ref<IDirect3DVertexShader9> vs;
        if(FAILED(backend->GetVertexShader(vs.out())))return;
        if(vs.p){
            const auto& shader=classifyVs(vs.p);
            if(shader.world||shader.wmo||shader.skinned||(shader.entry&kWaterTag))return;
            if(!orthographicUiGeometry()){
                if((shader.entry&kTagMask)!=2&&!uiFallback.isBoundary(reinterpret_cast<std::uintptr_t>(vs.p),0))return;
                DWORD z=1,write=1,function=0;float rows[16];
                if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||
                   FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&write))||
                   FAILED(ext->GetRenderState(D3DRS_ZFUNC,&function))||
                   FAILED(ext->GetVertexShaderConstantF(0,rows,4))||
                   !NorthlightUiBoundary::accepts(write!=0,rows,function==D3DCMP_ALWAYS,z!=0))return;
            }
        }else if(!fixedUiGeometry())return;
        if(!hdrUiInputs())return;
        NorthlightUiDrawDiagnostic::Ref<IDirect3DBaseTexture9> texture;
        if(FAILED(backend->GetTexture(0,texture.out()))||!texture.p||texture.p->GetType()!=D3DRTYPE_TEXTURE||
           NorthlightSpellLayer::isRenderTargetTexture(texture.p)||!uiDrawDiagnostic.claim(texture.p,frame))return;
        gpuDiagnosticFrame=true;
        const auto prefix=uiDrawDiagnostic.prefix+"-"+std::to_string(uiDrawDiagnostic.captured);
        const bool saved=NorthlightUiDrawDiagnostic::capture(backend,mirrorState,spellArgs,prefix,frame,texture.p);
        logf("UI_DRAW diagnostic captured=%u rendererFrame=%u path=%s",unsigned(saved),frame,prefix.c_str());
    }catch(...){
        uiDrawDiagnostic.left=0;
        logf("UI_DRAW diagnostic capture failed");
    }
    HRESULT hdrResumeWorld(){
        if(!hdr.active||!hdrUiPhase||applied||!hdrBackTarget())return S_OK;
        DWORD z=0,function=D3DCMP_ALWAYS;D3DVIEWPORT9 viewport{};
        if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(ext->GetRenderState(D3DRS_ZFUNC,&function))||
           !NorthlightWorldDrawDomain::depthTested(z,function)||FAILED(ext->GetViewport(&viewport))||
           NorthlightWorldDrawDomain::classify(0,NorthlightWorldDrawDomain::kWorldMaxZ,viewport.MinZ,viewport.MaxZ)!=NorthlightWorldDrawDomain::Band::World)return S_OK;
        // An early font/overlay draw can look like final UI before the first
        // world draw. Resume the untouched native target BEFORE capture reads
        // its format/depth; otherwise later scene copies sample the old frame.
        const HRESULT hr=hdrBindBack(hdrWorldBack());if(FAILED(hr))return hr;
        hdrUiPhase=hdrAtUiBoundary=hdrLegacyPrepared=hdrSceneReady=hdrLegacySynced=false;
        hdrSkyValid=false;if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);
        return S_OK;
    }
    bool hdrNeedsLegacyBlend(){
        const auto usesDestinationAlpha=[](DWORD factor){
            return factor==D3DBLEND_DESTALPHA||factor==D3DBLEND_INVDESTALPHA||factor==D3DBLEND_SRCALPHASAT;
        };
        const bool alpha=drawRenderState(D3DRS_ALPHABLENDENABLE)&&
            (usesDestinationAlpha(drawRenderState(D3DRS_SRCBLEND))||usesDestinationAlpha(drawRenderState(D3DRS_DESTBLEND)));
        return alpha||drawRenderState(D3DRS_SRGBWRITEENABLE);
    }
    template<class Draw> HRESULT hdrDraw(Draw draw){
        if(hdrSkyReplaying)return draw();
        if(!hdr.active){
            if(nameMask.armed())extensionWork("UI text identity",[&]{rememberUiTextVs();});
            return draw();
        }
        bool linear=false;
        extensionWork("HDR UI preparation",[&]{
            const bool sampledHdr=gateFrame;CpuScope hdrTimer(sampledHdr?&cpuHdrAdmission:nullptr);if(sampledHdr)++hdrAdmissionCalls;
            if(!hdrUiPhase)if(const char* boundary=hdrBoundarySource()){
                D3DSURFACE_DESC desc{};float rows[16];DWORD zwrite=1,zfunc=0,z=1;
                const bool geometry=std::strcmp(boundary,"fixed-ui")==0?fixedUiGeometry():
                    SUCCEEDED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&zwrite))&&SUCCEEDED(ext->GetRenderState(D3DRS_ZFUNC,&zfunc))&&
                    SUCCEEDED(ext->GetRenderState(D3DRS_ZENABLE,&z))&&SUCCEEDED(ext->GetVertexShaderConstantF(0,rows,4))&&NorthlightUiBoundary::accepts(zwrite!=0,rows,zfunc==D3DCMP_ALWAYS,z!=0);
                if(geometry&&fullViewport(desc,nullptr,true,false)&&hdrBackTarget()&&hdrUiInputs()){
                    CpuScope boundaryTimer(sampledHdr?&cpuHdrBoundary:nullptr);
                    hdrAtUiBoundary=true;if(!applied){renderEffects();spellReplay();}hdrBegin(false,boundary);
                }
            }
            linear=hdrUiPhase&&hdrBackTarget();
            if(linear)rememberUiTextVs();
        });
        if(!linear){
            if(hdrEncodedDraw()){
                if(hdrNeedsLegacyBlend()&&hdrBackTarget()){
                    // X8 has implicit destination alpha one. Hardware sRGB
                    // conversion is also unavailable on some float targets.
                    const HRESULT status=hdrMirrorWorld(true);
                    if(FAILED(status))return status;
                }
            }
            return draw();
        }
        bool submitted=false;HRESULT hr=E_FAIL;const unsigned rejected=hdrColor.rejected;const auto previousLayers=hdrColor.layers;
        extensionWork("HDR UI draw",[&]{
            const bool sampledHdr=gateFrame;CpuScope hdrTimer(sampledHdr?&cpuHdrTransfer:nullptr);if(sampledHdr)++hdrTransferCalls;
            auto submit=[&]{submitted=true;return draw();};
            hr=hdrFrame.nativeUiActive()?hdrColor.drawNativeUi(ext,submit):hdrColor.draw(ext,hdrFrameSettings.uiWhite,submit,0,&stateBlocks);
        });
        if(hdrColor.layers!=previousLayers)hdrLayerDiagnostic();
        if(hdrColor.rejected!=rejected&&hdrFailuresLogged++<8)logf("HDR legacy compatibility layer frame=%u shaderPatchFallbacks=%u",frame,hdrColor.rejected);
        return submitted?hr:draw();
    }
    bool hdrScreenshot(IDirect3DSurface9* source)const{
        return hdr.active&&hdrUiPhase&&source==hdrLegacyBack&&hdrFrame.nativeUiActive()&&
               !hdrUiLegacyEdited&&!mirrorState.recording;
    }
    HRESULT hdrResolveUi(IDirect3DSurface9* destination,bool screenshot=false){
        ExtensionDevice::RawScope raw(*ext);
        NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"HDRInterface");
        const bool ownScene=SUCCEEDED(ext->BeginScene());
        const HRESULT hr=hdrFrame.resolveNativeUi(ext,hdrPresentBack,destination,&stateBlocks,screenshot);
        if(ownScene)ext->EndScene();
        return hr;
    }
    // Per-draw scopes run only on RenderProfile sample frames.
    bool sampledDrawTimers()const{return NorthlightRenderThreadProbe::profiling()&&sampled();}
    // stage is read when a fault is reported (0.3.187: drawHook names the step that was running).
    template<class Work> bool extensionWork(const char* const& stage,Work&& work) noexcept {
        if(extensionFault)return false;
        return NorthlightExtensionGuard::run(std::forward<Work>(work),[&](NorthlightExtensionGuard::Fault fault) noexcept {
            extensionFault=true;failed=true;enabled=false;if(spellOn){spell.reset();spellSync();} /* task 34: nothing pending survives a fault */
            MEMORYSTATUSEX memory={};memory.dwLength=sizeof memory;GlobalMemoryStatusEx(&memory);
            logf("EXTENSION fault stage=%s type=%u availableVirtualMiB=%llu; original game calls retained; restart required",stage,unsigned(fault),(unsigned long long)(memory.ullAvailVirtual>>20));
        });
    }
    void clearFrame() {
        const bool replace=nativeShadowStateKnown&&enabled&&!failed&&!extensionFault&&terrain&&projectionValid&&world&&world->hasContext()&&world->nativeShadowReplacementReady();
        NorthlightNativeShadowControl::publish(this,replace);
        if(traceShadowHandoff()&&lastShadowRequest!=int(replace)){
            lastShadowRequest=int(replace);
            logf("STRESS_SHADOW_REQUEST frame=%u tick=%lu replace=%u known=%u enabled=%u failed=%u fault=%u terrain=%u projection=%u context=%u sampled=%u",
                 frame,(unsigned long)GetTickCount(),unsigned(replace),unsigned(nativeShadowStateKnown),unsigned(enabled),unsigned(failed),unsigned(extensionFault),
                 unsigned(terrain),unsigned(projectionValid),unsigned(world&&world->hasContext()),unsigned(nativeShadowSampleFrame==frame));
            if(world&&!extensionFault)world->traceShadowReadiness(frame);
        }
        LogFlushBatch logBatch;
        diagnosticAoRaw=diagnosticAo=diagnosticWorld=false;
        waterAfterEffects=0;
        if(surfaceTimerOpen){if(gpuTimer)gpuTimer->end();surfaceTimerOpen=false;}
        if(gpuSceneProfile)gpuSceneProfile->endFrame();
        if(materialProfile)materialProfile->endFrame();
        gpuFrameStarted=gpuSceneSplit=gpuEffectsSplit=false;
        if(!applied||failed)stateBlocks.clear();
        if(!enabled||extensionFault){stateBlocks.clear();if(world)world->releaseStateCache(!failed&&!extensionFault);if(water)water->releaseStateCache();}
        std::fill(std::begin(cpuCleanupOwners),std::end(cpuCleanupOwners),0);
        const bool cleanupSample=sampled()&&NorthlightRenderThreadProbe::profiling();
        {CpuScope cost(cleanupSample?cpuCleanupOwners:nullptr);if(world)world->endFrame(!extensionFault,frame);}
#ifdef NORTHLIGHT_M2_RECEIVER
        if(particleCapture.rotatePlan||particleCapture.auditPlan){
            if(frame%16==15||particleCapture.errors)
                logf("PARTICLE_MATERIAL frame=%u active=%u planned=%u checked=%u errors=%u",
                     frame,unsigned(particleCapture.usePlan),particleCapture.planned,particleCapture.checked,particleCapture.errors);
            particleCapture.checked=particleCapture.planned=0;
            if(particleCapture.rotatePlan)particleCapture.usePlan=(((frame+1)/16+1)%4)<2;
        }
#endif
#ifdef NORTHLIGHT_WATER
        waterLayerCoverage=nullptr;tideglassWaterDrawn=tideglassOverlayDrawn=false;drop(tideglassBaselineTarget);
        if(cooperativeWaterEnabled&&!waterResetOnReplay){
            ExtensionDevice::RawScope raw(*ext);
            cooperativeWater.End();
        }
#endif
        {CpuScope cost(cleanupSample?cpuCleanupOwners+1:nullptr);if(water)water->endFrame();}
        {CpuScope cost(cleanupSample?cpuCleanupOwners+2:nullptr);if(surface)surface->endFrame();}
        {CpuScope cost(cleanupSample?cpuCleanupOwners+3:nullptr);if(autoBump)autoBump->endFrame();}
        {CpuScope cost(cleanupSample?cpuCleanupOwners+4:nullptr);if(modelNormals){
            const auto packets=modelNormals->queuedDraws();
            modelNormals->endFrame();
            modelNormals->setMirroredSnapshots(gpuScene->native.setNormalCaptureDemand(packets));
        }}
        if(celestialDiscs)celestialDiscs->endFrame();if(shadowBlobs)shadowBlobs->endFrame();
        terrainAdmission.target=nullptr;drop(terrainAdmissionTarget.p);
        terrainSubmitBase=terrainDraws;
        effectCoverage.endFrame();mirrorState.finishDeferredTargets();mirrorState.coverageTargetReuses=mirrorState.modelNormalTargetReuses=0;drop(worldDepth);worldDepthDescKnown=false; rainMrtUnbind();terrain = captured = applied = projectionValid = skySeen = menuScene = false;rainMaskCleared=rainMaskDrawn=rainMaskFrame=rainMaskOk=rainDepthOk=false; /* 0.3.202 (rain mask MRT): RT1 never outlives a frame */earlyDepth.reset();resetTranslucentCensus(); /* the TRANSLUCENT line is logged before clearFrame */
        mirrorState.normalPairReuses=mirrorState.normalPairRestores=0;
    }
    void captureWeatherDiagnostics(const NorthlightSurfaceFrame* constants,IDirect3DSurface9* target,IDirect3DSurface9* nameDepth,const char* unavailable,
                                   const std::string& directory={},bool consumeRequest=true){
        if(consumeRequest&&!NorthlightDiagnosticCapture::take(NorthlightDiagnosticCapture::Weather))return;
        gpuDiagnosticFrame=true;
        try{
            const auto folder=directory.empty()?NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath)):directory;
            if(folder.empty())return;
            ExtensionDevice::RawScope raw(*ext);
            NorthlightWeatherDiagnostics::Frame snapshot;
            snapshot.constants=constants;snapshot.rendererFrame=frame;snapshot.width=width;snapshot.height=height;snapshot.layerGate=weatherLayerGate;
            snapshot.skySeen=skyBandSeen;snapshot.linearHdr=hdrSceneReady;snapshot.nameMaskRequired=nameDepth!=nullptr;snapshot.unavailable=unavailable;
            snapshot.sourceSamples=worldDepthDescKnown?unsigned(worldDepthDesc.MultiSampleType):0;
            snapshot.multisampleVerified=NorthlightBackend::isPackagedDxvk(selectedBackend);
            if(world){snapshot.quality=&world->surfaceSettings();snapshot.weather=&world->weather();
                snapshot.nativePrecipitation=!world->isMenu();
                const bool snow=snapshot.weather->kind==NorthlightWeather::Kind::Snow,sand=snapshot.weather->kind==NorthlightWeather::Kind::Sand;const auto& q=*snapshot.quality;
                const bool cameraWanted=sand?(q.sandLens&&q.sandLensStrength):(((snow?q.snowLens:q.rainLens)&&(snow?q.snowLensStrength:q.rainLensStrength))||(snow&&q.snowFrost&&q.snowFrostStrength));
                if(constants&&cameraWanted&&(sand||(scene&&sceneSurface))){
                    snapshot.lensExposureKnown=true;snapshot.lensExposed=world->supplementalWeatherOutdoors();
                    if(snow&&snapshot.lensExposed)snapshot.heat=world->weatherLensHeat();
                }
            }
            const bool complete=NorthlightWeatherDiagnostics::capture(ext,folder,snapshot,depthTex,target,nameDepth);
            logf("WEATHER capture rendererFrame=%u complete=%u directory=%s reason=%s",frame,unsigned(complete),folder.c_str(),unavailable?unavailable:complete?"captured":"required-export-failed");
        }catch(...){logf("WEATHER capture unavailable: diagnostic failure");}
    }
    void captureEffectDiagnostics(){
        using namespace NorthlightDiagnosticCapture;
        unsigned scopes=take(EffectScopes);const bool fallback=world&&world->needsDiagnosticFallback();
        if((scopes&World)&&world&&world->captureLimitedDiagnostic(frame,width,height,diagnosticWorld)){
            gpuDiagnosticFrame=true;
            scopes&=~World;
        }
        if(!scopes&&!fallback)return;
        ExtensionDevice::RawScope raw(*ext);
        UINT w=std::max(1u,width),h=std::max(1u,height);
        NorthlightDrawSnapshot::Ref<IDirect3DSurface9> back;D3DSURFACE_DESC desc{};
        const bool haveBack=SUCCEEDED(ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,back.out()))&&
            back.p&&SUCCEEDED(back->GetDesc(&desc));
        if(haveBack){w=desc.Width;h=desc.Height;}
        if(fallback&&world->captureSkippedDiagnostic(frame,w,h))gpuDiagnosticFrame=true;
        if(!scopes)return;
        gpuDiagnosticFrame=true;
        try{
            const auto directory=NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath));
            if(directory.empty())return;
            if(scopes&Weather)captureWeatherDiagnostics(nullptr,nullptr,nullptr,"weather-pass-not-reached",directory,false);
            if(FILE* f=NorthlightFiles::open((directory+"/capture-1-frame.json").c_str(),"wb")){
                auto finite=[](float value){return std::isfinite(value)?value:0.f;};
                std::fprintf(f,"{\"renderer_frame\":%u,\"scopes\":%u,\"effects_enabled\":%s,\"projection_valid\":%s,\"ao_enabled\":%s,\"ao_method\":%u,\"ao_strength\":%.9g,\"ao_radius\":%.9g,\"near\":%.9g,\"far\":%.9g,\"projection_scale\":[%.9g,%.9g],\"depth_range\":[%.9g,%.9g],\"fps_eligible\":false}\n",frame,scopes,enabled?"true":"false",projectionValid?"true":"false",contactAO?"true":"false",aoMethod,finite(aoStrength),finite(aoRadius),finite(nearZ),finite(farZ),finite(scaleX),finite(scaleY),finite(worldMinDepth),finite(worldMaxDepth));
                std::fclose(f);
            }
            if(scopes&World){
                if(!hdr.active&&haveBack&&(desc.Format==D3DFMT_A8R8G8B8||desc.Format==D3DFMT_X8R8G8B8))
                    NorthlightWorldDiagnostics::product(ext,back.p,directory,"final-sdr",1,true,w,h,desc.Format,frame);
                auroraDiagnostic.arm(directory);
                if(world){world->captureProducts(directory,1,frame,w,h,diagnosticWorld);world->requestNormalGpuDiagnosticCapture();}
            }
            if(scopes&(World|Materials|Fog)){
                NorthlightWorldDiagnostics::textureProduct(ext,scene.get(),directory,"native-scene",1,applied,w,h,sceneFormat,frame);
                const bool linearCurrent=hdr.active&&hdrSceneReady&&hdrUiPhase;
                NorthlightWorldDiagnostics::textureProduct(ext,hdrFrame.texture(),directory,"hdr-linear-scene",1,linearCurrent,w,h,D3DFMT_A16B16G16R16F,frame);
                if(scopes&World)NorthlightWorldDiagnostics::product(ext,hdrFrame.exposureSurface(),directory,"hdr-exposure",1,linearCurrent,1,1,D3DFMT_A16B16G16R16F,frame);
            }
            if((scopes&Fog)&&nativeDepthSampling)
                NorthlightWorldDiagnostics::textureProduct(ext,depthTex,directory,"fog-receiver-depth",1,captured,w,h,D3DFMT_R32F,frame);
            if((scopes&Fog)&&diagnosticWorld&&water){
                auto* mask=water->maskTextureForDepth(worldMinDepth,worldMaxDepth);
                if(mask)NorthlightWorldDiagnostics::textureProduct(ext,mask,directory,"fog-liquid-receiver",1,true,w,h,D3DFMT_G32R32F,frame);
            }
            if((scopes&Fog)&&!(scopes&World)&&world)world->captureProducts(directory,1,frame,w,h,diagnosticWorld,true);
            if(scopes&AO){
                NorthlightWorldDiagnostics::product(ext,aoRawSurface,directory,"ao-raw",1,diagnosticAoRaw,w/2,h/2,D3DFMT_A16B16G16R16F,frame);
                NorthlightWorldDiagnostics::product(ext,aoSurface,directory,"ao-denoised",1,diagnosticAo,w/2,h/2,D3DFMT_A16B16G16R16F,frame);
            }
            if(scopes&Materials){
                auto* normal=enabled&&autoBump&&autoBump->capturedThisFrame()?autoBump->texture():nullptr;
                auto* occlusion=normal?autoBump->occlusionTexture():nullptr;
                NorthlightWorldDiagnostics::textureProduct(ext,normal,directory,"materials-normal-height",1,normal!=nullptr,w,h,D3DFMT_A16B16G16R16F,frame);
                NorthlightWorldDiagnostics::textureProduct(ext,occlusion,directory,"materials-cavity-self-shadow",1,occlusion!=nullptr,w,h,D3DFMT_A8R8G8B8,frame);
            }
            logf("EFFECT_GPU_CAPTURE rendererFrame=%u scopes=%u directory=%s aoRaw=%u aoDenoised=%u world=%u diagnostic=1 fpsEligible=0",frame,scopes,directory.c_str(),unsigned(diagnosticAoRaw),unsigned(diagnosticAo),unsigned(diagnosticWorld));
        }catch(...){logf("EFFECT_GPU_CAPTURE failed rendererFrame=%u diagnostic=1 fpsEligible=0",frame);}
    }
#include "device_effect_resources.inl"
    // Swap chain 0's back buffer description only changes through Reset.
    static constexpr bool kCacheBackBufferDesc=true;
    // 0.3.196 (task 12): backSurface is swap chain 0's back buffer identity (no reference; cleared with backDescKnown in Reset, which frees it).
    D3DSURFACE_DESC backDesc={};bool backDescKnown=false;IDirect3DSurface9* backSurface=nullptr;
    // quiet: a probe (the UI boundary fallback while learning) that neither counts viewportRejects nor spends the VIEWPORT GATE log lines.
    bool fullViewport(D3DSURFACE_DESC& desc,D3DVIEWPORT9* viewport=nullptr,bool quiet=false,bool requireWorldSize=true) {
        desc={};
        IDirect3DSurface9* rt = nullptr;
        HRESULT rtHR;
        if(ext->peekRenderTarget(0,rt)){ // borrowed: no device write before GetDesc
            if(kCacheBackBufferDesc&&backDescKnown&&backSurface&&rt==backSurface){desc=backDesc;rtHR=D3D_OK;} // the render target is the back buffer itself: same object, same desc
            else rtHR=rt->GetDesc(&desc);
        }
        else{
            rtHR=ext->GetRenderTarget(0,&rt);
            if (SUCCEEDED(rtHR)&&rt) {rtHR=rt->GetDesc(&desc);drop(rt);}
            else rtHR=D3DERR_NOTFOUND;
        }
        D3DSURFACE_DESC bd={};
        HRESULT backHR=D3D_OK;
        if(kCacheBackBufferDesc&&backDescKnown)bd=backDesc;
        else{
            IDirect3DSurface9* back = nullptr;
            backHR=ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back);
            if(SUCCEEDED(backHR)&&back){backHR=back->GetDesc(&bd);backSurface=back;drop(back);}
            else backHR=D3DERR_NOTFOUND;
            if(SUCCEEDED(backHR)){backDesc=bd;backDescKnown=true;}else backSurface=nullptr;
        }
        D3DVIEWPORT9 vp={};HRESULT vpHR=ext->GetViewport(&vp);
        bool ok=SUCCEEDED(rtHR)&&SUCCEEDED(backHR)&&SUCCEEDED(vpHR)&&(!requireWorldSize||(desc.Width>=640&&desc.Height>=360))&&
            desc.Width == bd.Width && desc.Height == bd.Height && vp.X == 0 && vp.Y == 0 &&
            vp.Width == desc.Width && vp.Height == desc.Height &&
            std::isfinite(vp.MinZ)&&std::isfinite(vp.MaxZ)&&vp.MinZ>=0&&vp.MaxZ<=1&&vp.MaxZ>vp.MinZ;
        if(viewport)*viewport=vp;
        if(!ok&&!quiet){
            ++viewportRejects;
            if(viewportReports++<8)logf("VIEWPORT GATE: rt=%ux%u fmt=%u msaa=%u back=%ux%u vp=(%lu,%lu %lux%lu z=%.9g..%.9g) HRESULTs=%08lx,%08lx,%08lx",desc.Width,desc.Height,unsigned(desc.Format),unsigned(desc.MultiSampleType),bd.Width,bd.Height,vp.X,vp.Y,vp.Width,vp.Height,vp.MinZ,vp.MaxZ,(unsigned long)rtHR,(unsigned long)backHR,(unsigned long)vpHR);
        }
        return ok;
    }
    bool readProjection(bool wmo,float (&raw)[16],Projection& decoded,float& forward) {
        if(wmo){
            float columns[16];
            if(FAILED(ext->GetVertexShaderConstantF(2,columns,4))||!decodeColumnProjection(columns,decoded,raw))return false;
        }else{
            // Terrain shaders store row vectors at c4..7, already in the required order.
            if(FAILED(ext->GetVertexShaderConstantF(4,raw,4))||!decodeProjection(raw,decoded))return false;
        }
        forward=raw[11];
        return true;
    }
    bool resolveDepth() {
        if (captured) return true;
        if (!terrain || !worldDepth || !depthTex || !projectionValid) return false;
        if (!resolveDepthInto(depthTex, true)) return false;
        if(aoActorOn){CpuScope cost(sampledDrawTimers()?&cpuAoActorCapture:nullptr);aoActorMask->freeze(worldDepth);}
        captured = true; return true;
    }
    // 0.3.202 (rain mask MRT): resolveDepth's copy (the RESZ protocol below) into a depth snapshot texture. fatal: a failed step disables the effects (depthTex);
    // otherwise it only returns false (the rain depth snapshot). RT1 is unbound first: SavedState would restore it under a different draw.
    bool resolveDepthInto(IDirect3DTexture9* target, bool fatal) {
        rainMrtUnbind();
        if(autoBump&&target==depthTex&&target)autoBump->beforeSceneDepthWrite(target);
        if (!terrain || !worldDepth || !target || !projectionValid) return false;
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(nativeDepthSampling){
#ifdef _WIN64
            // Some clients submit the first menu boundary before BeginScene.
            // Sampling INTZ is a draw. Outside a scene the native driver rejects
            // it, which would disable every later world frame. The HDR present
            // fallback opens its own scene through the extension device.
            if(!clientSceneOpen&&!hdrPresentFallback)return false;
#endif
            if(!nativeDepthCopy||worldDepthDesc.Format!=NorthlightSceneDepth::Intz)return false;
            const HRESULT hr=NorthlightSceneDepth::sample(ext,stateBlocks,worldDepth,target,nativeDepthCopy);
            return fatal?!error(hr,"native depth snapshot"):SUCCEEDED(hr);
        }
#endif
        return NorthlightSceneDepth::copy(ext,stateBlocks,worldDepth,target,
            selectedBackend==NorthlightBackend::Kind::Native,fatal,
            [this](HRESULT hr,const char* stage){return error(hr,stage);});
    }
    HRESULT quad(UINT w, UINT h, bool setViewport=true) {
        if(setViewport){D3DVIEWPORT9 vp={0,0,w,h,0,1};HRESULT hr=ext->SetViewport(&vp);if(FAILED(hr))return hr;}
        return NorthlightScreen::drawQuad(ext,w,h);
    }
    // the zone/time glow hue the world renderer publishes (sun_hue.h), in the disc renderer's terms.
    NorthlightCelestialGlow::Hue celestialGlowHue()const{
        // The moon tint holds independently of the sun data (moonStrength); an
        // invalid sun read keeps today's sun colour (strength 0).
        NorthlightCelestialGlow::Hue hue;const auto& published=world->glowHue();
        for(unsigned k=0;k<3;++k)hue.moon[k]=published.moon[k];hue.moonStrength=published.moonStrength;
        if(!published.valid)return hue;
        for(unsigned k=0;k<3;++k){hue.sun[k]=published.sun[k];hue.sunCore[k]=published.sunCore[k];}
        hue.strength=published.strength;hue.nativeSun=published.nativeColors;return hue;
    }
    // Fixed-function, render and sampler state of the effect passes (AO, legacy composite).
    // 0.3.174: also re-established before a legacy composite after a world render.
    void effectState() {
        ext->SetDepthStencilSurface(nullptr);
        for (int i=1; i<4; ++i) ext->SetRenderTarget(i,nullptr);
        ext->SetVertexShader(nullptr);
        ext->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        ext->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0);
        ext->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE);
        ext->SetRenderState(D3DRS_WRAP0,0);
        ext->SetStreamSourceFreq(0,1);
        DWORD pointSize=0;ext->GetRenderState(D3DRS_POINTSIZE,&pointSize);
        if (pointSize==MAKEFOURCC('A','2','M','1'))
            ext->SetRenderState(D3DRS_POINTSIZE,MAKEFOURCC('A','2','M','0'));
        const struct { D3DRENDERSTATETYPE state; DWORD value; } states[] = {
            {D3DRS_ZENABLE,FALSE},{D3DRS_ZWRITEENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},
            {D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_SEPARATEALPHABLENDENABLE,FALSE},
            {D3DRS_STENCILENABLE,FALSE},{D3DRS_SCISSORTESTENABLE,FALSE},{D3DRS_FOGENABLE,FALSE},
            {D3DRS_LIGHTING,FALSE},{D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_FILLMODE,D3DFILL_SOLID},
            {D3DRS_COLORWRITEENABLE,15},{D3DRS_SRGBWRITEENABLE,FALSE},{D3DRS_CLIPPLANEENABLE,0},
            {D3DRS_MULTISAMPLEMASK,0xffffffff},{D3DRS_MULTISAMPLEANTIALIAS,TRUE}
        };
        for (auto s:states) ext->SetRenderState(s.state,s.value);
        for (int i=0;i<4;++i) {
            ext->SetSamplerState(i,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
            ext->SetSamplerState(i,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
            ext->SetSamplerState(i,D3DSAMP_MINFILTER,i?D3DTEXF_POINT:D3DTEXF_LINEAR);
            ext->SetSamplerState(i,D3DSAMP_MAGFILTER,i?D3DTEXF_POINT:D3DTEXF_LINEAR);
            ext->SetSamplerState(i,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
            ext->SetSamplerState(i,D3DSAMP_SRGBTEXTURE,FALSE);
        }
    }
    bool drawHdrNameContrast(IDirect3DSurface9* target,IDirect3DTexture9* scene,IDirect3DTexture9* foreground){
        if(!hdrNameContrastPS&&FAILED(ext->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrNameContrast),&hdrNameContrastPS)))return false;
        effectState();
        if(FAILED(ext->SetRenderTarget(0,target)))return false;
        NameMaskCompositeBind mask(ext,worldDepth,NorthlightNameStencil::kBit,NorthlightNameStencil::kBit);
        if(!mask.bound)return false;
        ext->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);
        ext->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        ext->SetTexture(0,scene);
        ext->SetTexture(1,foreground);
        ext->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        ext->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
        ext->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);
        ext->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
        ext->SetRenderState(D3DRS_COLORWRITEENABLE,7);
        if(FAILED(ext->SetPixelShader(hdrNameContrastPS)))return false;
        return SUCCEEDED(quad(width,height));
    }
    // 0.3.212 (task 32) NameMaskDebug: the stencil mask as 50 percent magenta over the finished frame. One full-screen quad into the game's target with the world depth-stencil bound, ZENABLE off, stencil EQUAL 0x80 (nothing written),
    // alpha blended, fixed function (the vertex colour, no pixel shader). effectState() puts the effect passes' state back afterwards; SavedState restores the game's.
    void nameMaskDebugView(IDirect3DSurface9* target){
        if(!target||!worldDepth||FAILED(ext->SetRenderTarget(0,target))||FAILED(ext->SetDepthStencilSurface(worldDepth)))return;
        const struct{D3DRENDERSTATETYPE state;DWORD value;} states[]={{D3DRS_ZENABLE,FALSE},{D3DRS_ZWRITEENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},{D3DRS_ALPHABLENDENABLE,TRUE},{D3DRS_SEPARATEALPHABLENDENABLE,FALSE},
            {D3DRS_SRCBLEND,D3DBLEND_SRCALPHA},{D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA},{D3DRS_BLENDOP,D3DBLENDOP_ADD},{D3DRS_COLORWRITEENABLE,15},{D3DRS_STENCILENABLE,TRUE},{D3DRS_STENCILFUNC,D3DCMP_EQUAL},{D3DRS_STENCILPASS,D3DSTENCILOP_KEEP},
            {D3DRS_STENCILFAIL,D3DSTENCILOP_KEEP},{D3DRS_STENCILZFAIL,D3DSTENCILOP_KEEP},{D3DRS_STENCILREF,NorthlightNameStencil::kBit},{D3DRS_STENCILMASK,NorthlightNameStencil::kBit},{D3DRS_STENCILWRITEMASK,0},{D3DRS_TWOSIDEDSTENCILMODE,FALSE},
            {D3DRS_SCISSORTESTENABLE,FALSE},{D3DRS_FOGENABLE,FALSE},{D3DRS_CULLMODE,D3DCULL_NONE},{D3DRS_SRGBWRITEENABLE,FALSE}};
        for(const auto& s:states)ext->SetRenderState(s.state,s.value);
        ext->SetVertexShader(nullptr);ext->SetPixelShader(nullptr);ext->SetTexture(0,nullptr);ext->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
        ext->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);ext->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
        ext->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);ext->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);ext->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        struct Vertex{float x,y,z,rhw;DWORD color;};const DWORD magenta=0x80ff00ff;
        const Vertex v[]={{-.5f,-.5f,0,1,magenta},{float(width)-.5f,-.5f,0,1,magenta},{-.5f,float(height)-.5f,0,1,magenta},{float(width)-.5f,float(height)-.5f,0,1,magenta}};
        D3DVIEWPORT9 vp={0,0,width,height,0,1};
        if(SUCCEEDED(ext->SetViewport(&vp)))ext->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,v,sizeof(Vertex));
        effectState(); /* stencil off, blending off, no depth-stencil bound: the effect passes' state */
        ext->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1);
    }
    bool surfaceContext(NorthlightSurfaceFrame& context){
        if(!world||!projectionValid||!width||!height||!world->surfaceContext(context))return false;
        context.c[0][0]=1.f/width;context.c[0][1]=1.f/height;context.c[0][2]=nearZ;context.c[0][3]=farZ;
        context.c[1][3]=surfaceTime;context.c[2][0]=worldMinDepth;context.c[2][1]=1.f/(worldMaxDepth-worldMinDepth);return true;
    }
    unsigned lateWeatherAuditFrame=~0u;
    void surfaceWeather(){
        const bool diagnostic=(NorthlightDiagnosticCapture::pending().load(std::memory_order_relaxed)&NorthlightDiagnosticCapture::Weather)!=0;
        std::optional<NorthlightLightingCapture::Capture> audit;
        if(applied&&lateWeatherAuditFrame!=frame){
            if(const auto* directory=frameParity.auditDirectory(frame)){
                audit.emplace(ext,*directory,frame,frame,frame,width,height,"frame-parity-late-weather");
                lateWeatherAuditFrame=frame;
            }
        }
        auto skip=[&](const char* reason){if(audit){audit->bindingSkip("LateWeather",reason);audit->finish(true);}};
        if(!surface||!world||!applied||!enabled||failed||debugMode||worldDebug||!depthTex||!world->weatherSetting()||world->underwaterScale()<.9f||memoryGuard.surfacesSuspended()){weatherLayerGate=0;if(diagnostic)captureWeatherDiagnostics(nullptr,nullptr,nullptr,"weather-pass-unavailable");skip("weather-pass-unavailable");return;}
        surface->setBackdrop(world->isMenu());
        const auto& weather=world->weather();
        if((weather.kind!=NorthlightWeather::Kind::Rain&&weather.kind!=NorthlightWeather::Kind::Snow&&weather.kind!=NorthlightWeather::Kind::Sand)||weather.blend<=0){weatherLayerGate=0;if(diagnostic)captureWeatherDiagnostics(nullptr,nullptr,nullptr,"no-active-weather");skip("no-active-weather");return;}
        // World precipitation remains native. Menu scenes use their own
        // atmosphere profile and the captured backdrop's shelter query.
        weatherLayerGate+=(1-weatherLayerGate)*.1f;
        if(audit)logf("WEATHER_PARITY present=%u phase=%.9g kind=%s blend=%.9g intensity=%.9g layerGate=%.9g",
            frame,surfaceTime,NorthlightWeather::kindName(weather.kind),double(weather.blend),double(weather.intensity),double(weatherLayerGate));
        NorthlightSurfaceFrame context;if(!surfaceContext(context)){if(diagnostic)captureWeatherDiagnostics(nullptr,nullptr,nullptr,"surface-context-unavailable");skip("surface-context-unavailable");return;}
        context.c[3][0]=weatherLayerGate*weather.blend*(.35f+.65f*weather.intensity);context.c[3][1]=weather.kind==NorthlightWeather::Kind::Snow?1.f:0.f;
        const auto& q=world->surfaceSettings();const bool snow=weather.kind==NorthlightWeather::Kind::Snow,sand=weather.kind==NorthlightWeather::Kind::Sand;
        const unsigned lensOn=snow?q.snowLens:q.rainLens,strength=snow?q.snowLensStrength:q.rainLensStrength;
        const float frost=snow&&q.snowFrost?context.c[3][0]*float(q.snowFrostStrength)*.01f:0;
        const bool cameraWanted=sand?(q.sandLens&&q.sandLensStrength):((lensOn&&strength)||frost>0);
        const bool menuWeather=menuScene&&world->isMenu()&&!sand;
        if(!cameraWanted&&!menuWeather&&!diagnostic){skip("supplemental-weather-disabled");return;}
        surface->setMotion(context,unsigned(weather.kind),q,surfaceTime,weather.intensity);
        const bool exposed=(cameraWanted||menuWeather)&&world->supplementalWeatherOutdoors();
        const bool cameraExposed=cameraWanted&&exposed;
        if(!exposed&&!diagnostic){skip("camera-sheltered");return;}
        NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"WeatherFinish",gpuProfile.get());
        ExtensionDevice::RawScope raw(*ext);SavedState saved(ext,&stateBlocks);if(!saved.ok){if(diagnostic)captureWeatherDiagnostics(nullptr,nullptr,nullptr,"state-save-failed");skip("state-save-failed");return;}
        IDirect3DSurface9* nameDepth=nameMask.armed()&&nameMask.hasMarks()&&maskStencil?worldDepth:nullptr;
        auto* weatherTarget=hdrSceneReady?hdrPresentBack:saved.targets[0];
        if(diagnostic)captureWeatherDiagnostics(&context,weatherTarget,nameDepth,nullptr);
        static const bool stressRoute=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;
        const bool sampleLens=stressRoute&&frame%8==0&&!menuScene;
        struct AuditContext{
            NorthlightLightingCapture::Capture* capture;
            bool drew=false,particles=false,frost=false,sand=false;
        } auditContext{audit?&*audit:nullptr};
        NorthlightSurfaceRenderer::BindingAudit weatherAudit{};
        if(audit||sampleLens)weatherAudit={[](void* context,const char* entry,unsigned samplers,HRESULT draw){
            auto& record=*static_cast<AuditContext*>(context);
            if(record.capture)record.capture->bindings(entry,samplers,draw);
            record.drew=true;
            if(SUCCEEDED(draw)){
                record.particles|=std::strcmp(entry,"WeatherLensParticle")==0;
                record.frost|=std::strcmp(entry,"FrostVignette")==0;
                record.sand|=std::strcmp(entry,"SandLens")==0;
            }
        },&auditContext};
        if(menuWeather&&exposed){
            context.c[3][2]=float(snow?q.snowFlakeSize:q.rainDropSize)*.01f-1.f;
            surface->precipitation(weatherTarget,depthTex,width,height,context,q.preset,nameDepth,&saved,{},weatherAudit);
            monitor.mark("Precipitation");
        }
        if(cameraExposed){
            if(sand)surface->sandLens(weatherTarget,width,height,surfaceTime,context.c[3][0]*float(q.sandLensStrength)*.01f,nameDepth,weather.intensity,float(q.sandLensSize)*.01f,&saved,weatherAudit);
            else if(scene&&sceneSurface)surface->lens(weatherTarget,hdrSceneReady?hdrFrame.texture():scene.get(),hdrSceneReady?hdrFrame.surface():sceneSurface.get(),width,height,snow,surfaceTime,lensOn?context.c[3][0]*float(strength)*.01f:0,nameDepth,weather.intensity,snow?world->weatherLensHeat():0.f,float(snow?q.snowLensSize:q.rainLensSize)*.01f,snow||q.rainRivulets!=0,frost,&saved,weatherAudit);
            gpuProfile->mark("WeatherLens");
        }
        if(sampleLens)logf("STRESS_LENS frame=%u rainLens=%u snowLens=%u frost=%u sandLens=%u",
            unsigned(frame),unsigned(!snow&&!sand&&auditContext.particles),unsigned(snow&&auditContext.particles),
            unsigned(auditContext.frost),unsigned(sand&&(auditContext.sand||auditContext.particles)));
        if(audit){if(auditContext.drew)audit->finish(true);else skip(exposed?"no-supplemental-draw":"camera-sheltered");}
    }
#include "device_frame_effects.inl"
    /* The guards of every mask decision: the game must not use stencil (a draw seen with STENCILENABLE on disables the feature for the session), the world depth must have stencil bits (checked once per surface and format; one without skips the mask while it is bound). */
    bool nameMaskReady(){
        if(!nameMask.stencilChecked){ /* once per frame: the game's own STENCILENABLE is then known FALSE for the frame's runs */
            DWORD stencilOn=FALSE;if(FAILED(ext->GetRenderState(D3DRS_STENCILENABLE,&stencilOn)))return false;
            if(stencilOn){nameMask.disable("the game uses stencil");logf("NAMEMASK disabled: the game draws with stencil enabled");return false;}
            nameMask.stencilChecked=true;
        }
        /* The verdict is per surface and format (a surface released and another created at the same address with another format gets a new one). A world depth without stencil bits (a surface the upgrade
           did not reach) only skips the mask while it is the world depth: no marks, no clears, no composite test; a later world depth with stencil arms it again. Logged per change, capped. */
        const unsigned long format=worldDepthDescKnown?(unsigned long)worldDepthDesc.Format:0ul;
        if(worldDepth!=maskFormatFor||format!=maskFormatValue){
            maskFormatFor=worldDepth;maskFormatValue=format;maskStencil=worldDepthDescKnown&&NorthlightNameStencil::hasStencil(format,MAKEFOURCC('I','N','T','Z'));maskDsId=maskStencil?static_cast<const void*>(worldDepth):nullptr;
            if(++maskFormatLogs<=16||diagnostics())logf("NAMEMASK world depth surface=%p format=%lu stencil=%d upgradedSurfaces=%u%s",static_cast<void*>(worldDepth),format,int(maskStencil),
                NorthlightStream::depthUpgrades.load(std::memory_order_relaxed),maskStencil?"":" (no stencil bits: no name mask while this surface is the world depth)");
        }
        return maskStencil;
    }
    // 0.3.212 (task 32): the mask decision of a world-domain draw (prepareDrawImpl, before the boundary). After the frame's first mark a depth-final draw (Z-writing opaque, water or cutout grass) unmarks (kind 2). A name (kind 1) is a draw with the
    // UI-hash vertex shader and a perspective projection: the real UI draws with it too but with the screen-space c3=(0,0,0,1) the boundary itself waits for (beforeDraw), so c3 not being that is the whole difference; plus alpha blending
    // (nameBlend), the full viewport and the world depth bound. Screen UI never gets here marked: it fails the c3 test, and after the boundary prepareDrawImpl returns first.
    template<class Z,class B,class S,class D,class C> void nameMaskDecide(bool water,bool grassCutout,Z&& zw,B&& ab,S&& sb,D&& db,C&& cw,const D3DVIEWPORT9& viewport){
        if(!nameMaskReady())return;
        if(water||!drawUiHashVS){ /* the cheapest test first (beforeDraw's tag): all but the names stop at it */
            if((nameMask.hasMarks()||unlitMarks||prelitMarks||authoredMarks)&&
               (NorthlightTranslucentDepth::isUndo(water,zw,ab,sb,db,cw)||
                (grassCutout&&nameMaskFullViewport(viewport)&&worldDepthBound()))){maskKind=2;++nameMask.unmarkDraws;}
            return;
        }
        if(!NorthlightNameStencil::nameBlend(ab,sb,db,cw))return;
        float c3[4];if(FAILED(ext->GetVertexShaderConstantF(3,c3,1))||NorthlightUiBoundary::clipWOne(c3))return;
        if(viewport.X==0&&viewport.Y==0&&viewport.Width==width&&viewport.Height==height&&worldDepthBound())maskKind=1;
    }
    // 0.3.212 (task 32): a render state of the current draw. One the mirror knows is read in place: the draw hooks hold the gate, so no lock and no COM call (like weatherProbe's texture read);
    // an unknown one (mirror inactive or not yet observed) goes through GetRenderState as before.
    bool readDrawRenderState(D3DRENDERSTATETYPE t,DWORD& v){
        if(indexedPairGate)ext->observeIndexedStencil(t);
        if(unsigned(t)<DeviceMirror::RenderStates&&mirrorState.active()&&mirrorState.renderStateKnown[t]){v=mirrorState.renderStates[t];return true;}
        return SUCCEEDED(ext->GetRenderState(t,&v));
    }
    DWORD drawRenderState(D3DRENDERSTATETYPE t){DWORD v=0;readDrawRenderState(t,v);return v;}
    // The bound depth buffer is the frame's world depth (an offscreen pass with its own depth is never marked).
    bool worldDepthBound(){return boundDepthIs(worldDepth);}
    bool boundDepthIs(const void* id){
        IDirect3DSurface9* current=nullptr;if(ext->peekDepthStencilSurface(current))return current==id;
        const bool same=SUCCEEDED(ext->GetDepthStencilSurface(&current))&&current==id;drop(current);return same;
    }
    // Sets a table of render states, keeping the values it replaced (read first, in place from the mirror when it knows them); maskRestore() puts them back. False: a read failed, nothing was changed.
    template<size_t N> bool maskApply(const NorthlightNameStencil::Set (&sets)[N],DWORD (&previous)[N],bool* indexedDeferred=nullptr){
        for(size_t i=0;i<N;++i)if(!readDrawRenderState(D3DRENDERSTATETYPE(sets[i].state),previous[i]))return false;
        if(indexedDeferred&&indexedPairGate){
            ExtensionDevice::IndexedStencil stamp{};
            unsigned covered=0,changed=0;
            bool compatible=true;
            for(size_t i=0;i<N;++i){
                const unsigned slot=ExtensionDevice::indexedStencilSlot(D3DRENDERSTATETYPE(sets[i].state));
                if(slot<stamp.size()){
                    stamp[slot]=sets[i].value;covered|=1u<<slot;
                    if(previous[i]!=sets[i].value)changed|=1u<<slot;
                }else if(previous[i]!=sets[i].value){compatible=false;break;}
            }
            if(compatible&&covered==(1u<<stamp.size())-1&&ext->beginIndexedStencil(stamp,changed)){
                *indexedDeferred=true;return true;
            }
        }
        for(size_t i=0;i<N;++i)if(previous[i]!=sets[i].value)ext->SetRenderState(D3DRENDERSTATETYPE(sets[i].state),sets[i].value);
        return true;
    }
    bool finishIndexedStencil(bool deferred){
        if(!deferred)return false;
        const unsigned changed=ext->endIndexedStencil();
        if(!changed){++gameIndexedPair->materializedStencils;return false;}
        ++gameIndexedPair->deferredStencils;
        for(unsigned bits=changed;bits;bits&=bits-1)gameIndexedPair->skippedStencilSets+=2;
        return true;
    }
    template<size_t N> void maskRestore(const NorthlightNameStencil::Set (&sets)[N],const DWORD (&previous)[N]){
        for(size_t i=0;i<N;++i){
            const auto state=D3DRENDERSTATETYPE(sets[i].state);
            // A native wrapper may have changed state: skip only a currently
            // certified match, never an assumed unchanged state from maskApply.
            if(unsigned(state)>=DeviceMirror::RenderStates||!mirrorState.active()||
               !mirrorState.renderStateKnown[state]||mirrorState.renderStates[state]!=previous[i])
                ext->SetRenderState(state,previous[i]);
        }
    }
    bool nameMaskFullViewport(const D3DVIEWPORT9& v)const{return worldDepthDescKnown&&v.X==0&&v.Y==0&&v.Width==worldDepthDesc.Width&&v.Height==worldDepthDesc.Height;} /* the world depth surface's size */
    // The first name of a frame without a Clear(Z) of the world depth seen yet is preceded by one stencil-only Clear (not with a scissor test on: the Clear would be cut; not with a partial viewport: Clear is clipped to it).
    bool nameMaskClear(){
        DWORD scissor=FALSE;D3DVIEWPORT9 viewport={};if(FAILED(ext->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor))||FAILED(ext->GetViewport(&viewport)))return false;
        const bool fullViewport=nameMaskFullViewport(viewport);D3DVIEWPORT9 full=viewport;full.X=full.Y=0;full.Width=worldDepthDesc.Width;full.Height=worldDepthDesc.Height;
        if(scissor)ext->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE); /* a scissor test would cut the clear: off for the call, back after */
        if(!fullViewport)ext->SetViewport(&full); /* Clear is clipped to the viewport: full depth size for the call, back after */
        const HRESULT cleared=ext->Clear(0,nullptr,D3DCLEAR_STENCIL,0,1.f,0);
        if(!fullViewport)ext->SetViewport(&viewport);
        if(scissor)ext->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);
        if(FAILED(cleared)){nameMask.disable("stencil clear failed");logf("NAMEMASK disabled: stencil clear failed");return false;}
        nameMask.noteClear(true);return true;
    }
    // The run of name draws: kMark stays applied from the first name to the next draw that is not one. Everything that could draw or clear with stencil on ends it first (prepareDrawImpl for any draw but a UI-hash
    // vertex shader one, nameMaskDraw for any draw that is not a name, Clear, EndScene, Reset, renderEffects, the frame end). False: not started, nothing was changed.
    bool nameMaskRunBegin(){
        if(nameRun)return true;
        if(nameMask.needsClear()&&!nameMaskClear())return false;
        DWORD pass=0,ref=0; /* the probe: another state source (a state block the game applied, the composite or the debug view) may have changed the set since the last run */
        if(!readDrawRenderState(D3DRS_STENCILPASS,pass)||!readDrawRenderState(D3DRS_STENCILREF,ref))return false;
        if(pass!=NorthlightNameStencil::kMarkProbe[0].value||ref!=NorthlightNameStencil::kMarkProbe[1].value)
            for(const auto& set:NorthlightNameStencil::kMark)ext->SetRenderState(D3DRENDERSTATETYPE(set.state),DWORD(set.value));
        ext->SetRenderState(D3DRS_STENCILENABLE,TRUE);
        nameRun=true;++nameMask.runs;return true;
    }
    void nameMaskRunEnd(){
        if(!nameRun)return;
        nameRun=false;CpuScope c(sampledDrawTimers()?&cpuNameMark:nullptr);ext->SetRenderState(D3DRS_STENCILENABLE,FALSE); /* its value before the run: the guard saw FALSE this frame */
    }
    // prepareDrawImpl's first step: while a run is open, only a draw with the UI-hash vertex shader (a name, or the boundary which ends the run in renderEffects) may keep it; the extension's own draws for any other draw
    // (depth resolve, captures) must not meet the stencil states.
    void nameMaskRunBreak(){
        IDirect3DVertexShader9* vs=nullptr;
        if(!ext->peekVertexShader(vs)||!vs||!uiTextVs(vs,classifyVs(vs).entry))nameMaskRunEnd();
    }
    // The draw hook's last step: the game's draw (rain blend, blob and terrain shadow wrappers inside) with the name's stencil states set (run) and the alpha guard if its alpha test is off, or the unmark states around a depth-final draw.
    template<class Draw> HRESULT nameMaskDraw(bool rain,bool claimed,Draw draw){
        const int kind=maskKind;maskKind=0;
        if(kind!=1)nameMaskRunEnd();
        if(!kind)return rainBlendDraw(rain,claimed,draw);
        if(kind>=3){
            const auto& mark=NorthlightUnlitReceiver::receiverMark(kind);
            DWORD previous[sizeof NorthlightUnlitReceiver::Mark/sizeof NorthlightUnlitReceiver::Mark[0]];bool set=false,indexedDeferred=false;
            extensionWork("unlit receiver mask",[&]{
                if((nameMask.cleared||nameMaskClear())&&!claimed)set=maskApply(mark,previous,&indexedDeferred);
            });
            indexedPairStencilKind=indexedPairGate&&set?unsigned(kind):0;
            const HRESULT hr=rainBlendDraw(rain,claimed,draw);
            indexedPairStencilKind=0;
            if(set){if(!finishIndexedStencil(indexedDeferred))maskRestore(mark,previous);if(SUCCEEDED(hr)){if(kind>=5){++authoredMarks;roomLevels|=1u<<(kind-5);}else if(kind==4)++prelitMarks;else ++unlitMarks;}}
            return hr;
        }
        if(kind==2){
            DWORD previous[sizeof NorthlightUnlitReceiver::Unmark/sizeof NorthlightUnlitReceiver::Unmark[0]];bool set=false,indexedDeferred=false;
            const bool retain=unmarkRunReuse&&!indexedPairGate&&!rain&&!claimed;
            extensionWork("name mask",[&]{
                CpuScope c(sampledDrawTimers()?&cpuNameUnmark:nullptr);
                set=(retain&&ext->reuseUnmark(NorthlightUnlitReceiver::Unmark,previous))||
                    maskApply(NorthlightUnlitReceiver::Unmark,previous,&indexedDeferred);
            });
            indexedPairStencilKind=indexedPairGate&&set?unsigned(kind):0;
            const HRESULT hr=rainBlendDraw(rain,claimed,draw);
            indexedPairStencilKind=0;
            if(set&&!finishIndexedStencil(indexedDeferred))extensionWork("name mask",[&]{
                CpuScope c(sampledDrawTimers()?&cpuNameUnmark:nullptr);
                if(!retain||FAILED(hr)||!ext->deferUnmark(NorthlightUnlitReceiver::Unmark,previous))
                    maskRestore(NorthlightUnlitReceiver::Unmark,previous);
            });
            return hr;
        }
        DWORD alphaPrevious[sizeof NorthlightNameStencil::kAlphaGuard/sizeof NorthlightNameStencil::kAlphaGuard[0]];bool guard=false;
        if(claimed||!nameMask.armed())return rainBlendDraw(rain,claimed,draw);
        extensionWork("name mask",[&]{CpuScope c(sampledDrawTimers()?&cpuNameMark:nullptr);
            if(!nameMaskRunBegin())return;
            DWORD alphaTest=TRUE;if(readDrawRenderState(D3DRS_ALPHATESTENABLE,alphaTest)&&!alphaTest)guard=maskApply(NorthlightNameStencil::kAlphaGuard,alphaPrevious);});
        const unsigned alphaDraws=effectCoverage.alphaDraws();
        coverageNameDraw=nameRun;
        // World labels are depth tested against geometry but must not become
        // fog receivers themselves, especially on thin antialiased glyph edges.
        DWORD nameZWrite=FALSE;
        const bool changedDepth=nameRun&&hdr.active&&NorthlightBackend::isPackagedDxvk(selectedBackend)&&
            readDrawRenderState(D3DRS_ZWRITEENABLE,nameZWrite)&&nameZWrite&&SUCCEEDED(ext->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));
        const HRESULT hr=rainBlendDraw(rain,claimed,draw);
        if(changedDepth)ext->SetRenderState(D3DRS_ZWRITEENABLE,nameZWrite);
        coverageNameDraw=false;
        if(guard)extensionWork("name mask",[&]{CpuScope c(sampledDrawTimers()?&cpuNameMark:nullptr);maskRestore(NorthlightNameStencil::kAlphaGuard,alphaPrevious);});
        if(SUCCEEDED(hr)&&nameRun){
            nameMask.alphaCaptureMissed|=effectCoverage.alphaDraws()==alphaDraws;
            nameMask.noteMark();
        }
        return hr;
    }
    // task 34: a draw with no vertex shader bound (fixed function: ribbons, beams) returns from prepareDrawImpl early; the spell layer still needs its world domain, the
    // same test as the programmable path (viewport depth range and Z enable) and nothing else of what that path does.
    // DepthFuncAware: the spell layer's "depth tested" is ZENABLE on and ZFUNC not ALWAYS (the client's depth-off is ZFUNC ALWAYS); the world domain itself stays ZENABLE only (name and UI-hash draws are decided inside it).
    bool spellDepthTested(DWORD depthEnabled){
        if(depthEnabled==FALSE)return false;
        DWORD func=D3DCMP_LESSEQUAL;
        if(!zFuncAware||FAILED(ext->GetRenderState(D3DRS_ZFUNC,&func)))return true;
        return NorthlightWorldDrawDomain::depthTested(depthEnabled,func);
    }
    void spellFixedDomain(){
        if(!world||!projectionValid)return;
        D3DVIEWPORT9 viewport={};DWORD depthEnabled=FALSE;
        if(FAILED(ext->GetViewport(&viewport))||FAILED(ext->GetRenderState(D3DRS_ZENABLE,&depthEnabled)))return;
        spellDomain=NorthlightWorldDrawDomain::accepts(projectionValid,depthEnabled!=FALSE,worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ);spellZEnable=spellDepthTested(depthEnabled);
    }
    unsigned uiTraceCount=0;std::vector<std::uint64_t> uiTraceKeys;
    void traceUiDraw(){
        if(!diagnostics()||!sampled()||!terrain||uiTraceCount>=64||(!uiFallback.armed()&&!hdr.active))return;
        IDirect3DVertexShader9* vs=nullptr;if(!ext->peekVertexShader(vs))return;
        const auto& vc=classifyVs(vs);if(vc.world||vc.wmo||vc.skinned||(vc.entry&kWaterTag))return;
        IDirect3DPixelShader9* ps=nullptr;if(!ext->peekPixelShader(ps))return;
        DWORD z=0,zw=0,zf=0,fvf=0;D3DVIEWPORT9 vp{};float rows[16]{};
        if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&zw))||FAILED(ext->GetRenderState(D3DRS_ZFUNC,&zf))||FAILED(ext->GetViewport(&vp)))return;
        ext->GetFVF(&fvf);ext->GetVertexShaderConstantF(0,rows,4);
        const auto vi=vsHashes.find(vs);const auto pi=psHashes.find(ps);
        const std::uint64_t vh=vi==vsHashes.end()?0:vi->second,ph=pi==psHashes.end()?0:pi->second;
        auto key=vh^(ph<<1)^std::uint64_t(fvf<<4)^std::uint64_t(z|zw<<1|zf<<2|unsigned(applied)<<8|unsigned(hdrUiPhase)<<9);
        for(float row:rows){std::uint32_t bits;std::memcpy(&bits,&row,4);key=(key^bits)*1099511628211ull;}
        if(std::find(uiTraceKeys.begin(),uiTraceKeys.end(),key)!=uiTraceKeys.end())return;
        uiTraceKeys.push_back(key);++uiTraceCount;
        logf("UI_TRIAGE frame=%u draw=%u vs=%016llx ps=%016llx tag=%u fvf=%08lx z=%lu zw=%lu zf=%lu applied=%u hdrUi=%u uiInputs=%u viewport=%lu,%lu,%lu,%lu,%g,%g rows=[%g,%g,%g,%g;%g,%g,%g,%g;%g,%g,%g,%g;%g,%g,%g,%g]",frame,drawCalls,(unsigned long long)vh,(unsigned long long)ph,unsigned(vc.entry&kTagMask),(unsigned long)fvf,(unsigned long)z,(unsigned long)zw,(unsigned long)zf,unsigned(applied),unsigned(hdrUiPhase),unsigned(hdrUiInputs()),(unsigned long)vp.X,(unsigned long)vp.Y,(unsigned long)vp.Width,(unsigned long)vp.Height,vp.MinZ,vp.MaxZ,rows[0],rows[1],rows[2],rows[3],rows[4],rows[5],rows[6],rows[7],rows[8],rows[9],rows[10],rows[11],rows[12],rows[13],rows[14],rows[15]);
    }
#include "device_draw_preparation.inl"
    // Terrain draws run with the game's shadow term neutralised while the
    // extension's shadow maps were composited last frame, so the baked ADT
    // shadow (MCSH) and the game's own dynamic shadow map no longer double
    // the extension's shadow. Planned inside the guarded capture, applied
    // around the real draw (outside extensionWork, like the draw itself).
    // Explicit native-shadow suppression uses the same neutral PS everywhere.
    IDirect3DPixelShader9 *shadowSwapOriginal=nullptr,*shadowSwapReplacement=nullptr;
    IDirect3DVertexShader9 *shadowSwapVertexOriginal=nullptr,*shadowSwapVertexReplacement=nullptr;
    unsigned shadowSwapConstantBase=0,shadowSwapConstantCount=0;float shadowSwapConstants[24]={};
    unsigned nativeShadowSampleFrame=~0u;
    bool nativeShadowStateKnown=false;
    int lastShadowRequest=-1,lastShadowOwner=-1;
    static bool traceShadowHandoff(){
        static const bool stress=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;
        return stress;
    }
    void syncNativeShadowMode(){
        if(!world||nativeShadowSampleFrame==frame||!world->northlightShadowsRequested())return;
#ifdef NORTHLIGHT_NATIVE_GX
        const auto* source=NorthlightNativeClient::currentFrame();
        if(!source)return;
        nativeShadowSampleFrame=frame;
        nativeShadowStateKnown=true;
        world->setNativeShadowOwnership(source->nativeShadowMapsSuppressed,true);
        if(sampled()&&diagnostics())logf("NATIVE_SHADOW_PROVIDER frame=%u northlightRequested=1 owned=%u source=engine",frame,unsigned(source->nativeShadowMapsSuppressed));
#else
        nativeShadowSampleFrame=frame;
        const auto state=NorthlightNativeShadowControl::sampleRendererFrame(NorthlightStream::activeSnapshot,NorthlightStream::streamActive.load(std::memory_order_relaxed));
        nativeShadowStateKnown=NorthlightNativeShadowControl::verified()&&state.readable;
        const bool owned=nativeShadowStateKnown&&state.runtime==0;
        world->setNativeShadowOwnership(owned,nativeShadowStateKnown);
        if(traceShadowHandoff()&&lastShadowOwner!=int(owned)){
            lastShadowOwner=int(owned);
            logf("STRESS_SHADOW_OWNER frame=%u tick=%lu owned=%u known=%u readable=%u runtime=%u configured=%u pending=%u",
                 frame,(unsigned long)GetTickCount(),unsigned(owned),unsigned(nativeShadowStateKnown),unsigned(state.readable),state.runtime,state.configured,state.pending);
        }
        if(sampled()&&diagnostics())logf("NATIVE_SHADOW_PROVIDER frame=%u northlightRequested=%u verified=%u runtime=%u configured=%u pending=%u owned=%u codeVerified=%u frameReadable=%u source=frame-memory",frame,unsigned(world->northlightShadowsRequested()),unsigned(nativeShadowStateKnown),state.runtime,state.configured,state.pending,unsigned(owned),unsigned(NorthlightNativeShadowControl::verified()),unsigned(state.readable));
#endif
    }
    void planTerrainShadowSwap(IDirect3DVertexShader9* vs){
        if(!drawGates.terrainShadow)return; /* 0.3.187: implied by the line below at every draw of this frame */
        if(!world||!enabled||failed||!terrain||debugMode!=0||worldDebug!=0)return;
        const bool hideNative=!world->nativeTerrainShadowsEnabled();
        // Explicit suppression also covers late terrain after the composite.
        // Coverage-aware replacement still belongs to the pre-composite draw.
        if(!hideNative&&(applied||!world->terrainShadowActive()))return;
        if((classifyVs(vs).entry&kTagMask)!=1)return;
        IDirect3DPixelShader9* ps=nullptr;if(FAILED(ext->GetPixelShader(&ps))||!ps)return;
        IDirect3DPixelShader9* replacement=nullptr;IDirect3DVertexShader9* patchedVertex=nullptr;
        if(!hideNative&&world->terrainShadowCoverage(vs,ps,patchedVertex,replacement,shadowSwapConstantBase,shadowSwapConstantCount,shadowSwapConstants)){
            shadowSwapVertexOriginal=vs;vs->AddRef();shadowSwapVertexReplacement=patchedVertex;
        }else replacement=world->terrainShadowReplacement(ps);
        if(!replacement){ps->Release();return;}
        shadowSwapOriginal=ps;shadowSwapReplacement=replacement;
    }
    void dropTerrainShadowSwap(){if(shadowSwapOriginal)shadowSwapOriginal->Release();shadowSwapOriginal=shadowSwapReplacement=nullptr;if(shadowSwapVertexOriginal)shadowSwapVertexOriginal->Release();shadowSwapVertexOriginal=shadowSwapVertexReplacement=nullptr;}
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
    NorthlightModelPacketTrial modelPackets;
#endif
#ifndef NORTHLIGHT_REPLAY_STAND
    // The spell gate has run and this opaque packet has no sky, rain,
    // shadow replacement or particle work. Continue an existing unmark
    // only when the AO and material hooks leave this draw unchanged.
    template<class Draw> bool resumeActorStencil(Draw draw,HRESULT& result){
        if(maskKind!=2||nameRun||!unmarkRunReuse||!mirrorState.deferredUnmarkCount||
           aoActorOn||uiDrawDiagnostic.left||indexedPairStencilKind||shadowSwapOriginal||blobOriginal||
           !ordinaryActor())return false;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        if(modelPackets.mode!=NorthlightModelPacketTrial::Off)return false;
#endif
        constexpr auto& states=NorthlightUnlitReceiver::Unmark;
        DWORD previous[std::size(states)];
        const auto count=mirrorState.deferredUnmarkCount;
        if(!ext->reuseUnmark(states,previous))return false;
        const auto serial=mirrorState.mutations;
        maskKind=0;
        autoBump->beforeNativeDraw();
        auto& model=*hybridNormalDraw;
        model.ordinary=model.prechecked=true;
        result=nativeEffectDraw(false,draw);
        model.prechecked=false;
        // Only the accepted native draw may have advanced the serial.
        // Other successful submissions must recompute the delta.
        if(SUCCEEDED(result)){
            if(model.submitted&&model.written&&ext->resumeUnmark(count,serial+1))return true;
            if(ext->deferUnmark(states,previous))return true;
        }
        maskRestore(states,previous);
        return true;
    }
    bool plainLayer(){
        // Only nativeCapturePlan can mark a blended draw with no material
        // or world capture. Check the original binding again after spells.
        return hybridNormalDraw&&hybridNormalDraw->emptyLayer&&
            hybridNormalDraw->emptyLayer==mirrorState.vertexShader&&mirrorState.vertexShaderKnown&&
            mirrorState.active()&&!mirrorState.targetWrites&&mirrorState.renderStateKnown[D3DRS_ZWRITEENABLE]&&
            !mirrorState.renderStates[D3DRS_ZWRITEENABLE]&&autoBump->plainLayer(mirrorState.vertexShader,hdr.active&&sizeof(void*)==4);
    }
    bool submitPlainLayer(){
        if(indexedPairGate||particlePairGate||(hdr.active&&sizeof(void*)!=4)||hdrSkyReplaying||hdrUiPhase||auroraDrawProven||
           skyPlanet.ready()||questMarkerDraw||spellTraceFrame||!enabled||applied||failed||!nativeLocalDomain||
           !projectionValid||debugMode||worldDebug||diagnostics()||!plainLayer())return false;
        const auto& tag=classifyVs(mirrorState.vertexShader);
        if(hdr.active){
            if(!tag.skinned||!ordinaryHdrActor())return false;
        }
        return tag.wmo||tag.skinned;
    }
    bool ordinaryHdrActor(){
#if defined(_WIN32) && defined(__i386__)
        // The first world shader still has to publish hdrWorldSeen. The
        // caller has proved a bound skinned program and the world domain.
        if(!backendX86Dxvk32||!hdr.dxvk||!hdr.stream||!hdrWorldSeen||hdrAtUiBoundary||gateFrame||
           !hdrLegacyBack||hdr.logical.MultiSampleType!=D3DMULTISAMPLE_NONE||hdrRainDraw||drawUiHashVS||
           !knownWorldViewport()||(hdrEncodedDraw()&&hdrNeedsLegacyBlend()))return false;
        IDirect3DSurface9* target=nullptr;
        if(!ext->peekRenderTarget(0,target)||target!=hdrWorldBack())return false;
        const auto* vs=mirrorState.vertexShader;
        const auto& tag=classifyVs(mirrorState.vertexShader);
        return (tag.entry&kTagMask)!=2&&!(tag.entry&kWaterTag)&&
            !uiFallback.isBoundary(reinterpret_cast<std::uintptr_t>(vs),0);
#else
        return false;
#endif
    }
    bool ordinaryActor(){
        // This is a per-draw proof. Recheck it at submission after the
        // stencil and actor AO hooks. Skinned shaders cannot teach UI text.
        return hybridNormalDraw&&hybridNormalDraw->shader.p&&NorthlightBackend::supportsStreamedDraws(selectedBackend)&&
            streamStats&&mirrorState.active()&&!mirrorState.targetWrites&&
            mirrorState.vertexShaderKnown&&mirrorState.vertexShader==hybridNormalDraw->shader.p&&
            !indexedPairGate&&!particlePairGate&&!hdrSkyReplaying&&!hdrUiPhase&&
            !auroraDrawProven&&!skyPlanet.ready()&&!questMarkerDraw&&!spellTraceFrame&&
            !failed&&enabled&&!applied&&terrain&&nativeLocalDomain&&projectionValid&&!debugMode&&!worldDebug&&
            !diagnostics()&&world&&autoBump&&autoBump->ordinaryModel(mirrorState.vertexShader,hdr.active)&&
            classifyVs(mirrorState.vertexShader).skinned&&
            !effectCoverage.active()&&
            mirrorState.renderStateKnown[D3DRS_ZWRITEENABLE]&&mirrorState.renderStates[D3DRS_ZWRITEENABLE]&&
            mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE]&&!mirrorState.renderStates[D3DRS_ALPHABLENDENABLE]&&
            (!hdr.active||ordinaryHdrActor());
    }
#endif
    template<class Draw> HRESULT materialNativeDraw(Draw draw,IDirect3DVertexShader9* vs=nullptr,IDirect3DPixelShader9* ps=nullptr){
        if(autoBump&&enabled&&!applied&&!failed){
#ifndef NORTHLIGHT_REPLAY_STAND
            if(!vs&&!ps&&plainLayer()){
                hybridNormalDraw->plain=true;
                autoBump->beforeNativeDraw();
                return draw();
            }
            if(!vs&&!ps&&ordinaryActor()){
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
                if(modelPackets.mode!=NorthlightModelPacketTrial::Off){
                    hybridNormalDraw->packet.proposed=modelPackets.observing(frame);
                    if(!modelPackets.active(frame))return autoBump->nativeDraw(draw,vs,ps);
                }
#endif
                hybridNormalDraw->ordinary=true;
                autoBump->beforeNativeDraw();
                return draw();
            }
#endif
            // Replay restores state through ext; keeping the mirror avoids per-draw cache resets.
            return autoBump->nativeDraw(draw,vs,ps);
        }return draw();
    }
    struct HybridNormalDraw {
        NorthlightDrawSnapshot::Ref<IDirect3DVertexShader9> shader;
        NorthlightAutoDisplacement::CaptureSource handoff;
        bool submitted=false,written=false,terrain=false,ordinary=false;
        bool direct=false,resident=false,prechecked=false;
        bool plain=false;
        IDirect3DVertexShader9* emptyLayer=nullptr;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        NorthlightModelPacketTrial::Draw packet;
#endif
    };
    HybridNormalDraw* hybridNormalDraw=nullptr;
#ifdef NORTHLIGHT_M2_RECEIVER
    NorthlightM2Receiver::Counters receiverStats;
    enum class ReceiverMode {Off,Rotate,On,Audit,Verify};
    ReceiverMode receiverMode=ReceiverMode::Off;
    enum class ReplayWork {Off,On,Rotate};
    ReplayWork replayWork=ReplayWork::Off,warmInputs=ReplayWork::Off,fusedUploads=ReplayWork::Off;
    bool warmInputsEnabled()const{
        // Alternate in ABBA order only for explicitly requested comparisons.
        return warmInputs==ReplayWork::On||(warmInputs==ReplayWork::Rotate&&((frame/16+1)&2u));
    }
    bool indexMaterialShaders=false,batchModels=false,replayWorkActive=false;
    bool physicalModels=false,directModels=false;
    unsigned instanceCandidates=0,normalInstanceCandidates=0;
    bool instanceSourceMiss=false;
    std::optional<MirrorGuard> modelWindow;
    bool directModelInputs(bool active)const{return directModels&&(physicalModels||active);}
    bool receiverEnabled()const{
        return receiverMode!=ReceiverMode::Off&&(receiverMode!=ReceiverMode::Rotate||(frame&16u));
    }
    bool profiledReceiverFrame=false;
    bool canProfileReceiver()const{
        if(!diagnostics()||!backendX86Dxvk32||!world||!hdr.active||!hdr.dxvk||!hdr.stream||!retainM2MaterialTargets||
           !NorthlightBackend::isPackagedDxvk(selectedBackend)||!NorthlightEngine::accelerated()||
           !NorthlightM2Draw::verifiedClient||receiverMode!=ReceiverMode::On||replayWork!=ReplayWork::On||
           !replayWorkActive||!directModels||physicalModels||warmInputs!=ReplayWork::Off||fusedUploads==ReplayWork::Rotate)
            return false;
        // The profiler's rotating sample, the constant self-check and the
        // mirror readback have separate owners. Leave all three paths intact.
        const auto& settings=world->surfaceSettings();
        return NorthlightQuality::renderProfile(settings)&&NorthlightRenderThreadProbe::profiling()&&
            !sampled()&&!gateFrame&&!hookTimer&&!mirrorState.rawCounting&&
            !NorthlightDrawCapture::constantCheckFrame(frame)&&!NorthlightMirrorAuditSchedule::scheduled(frame)&&
            !NorthlightRenderThreadProbe::probing()&&!NorthlightQuality::replayProbe(settings)&&
            !NorthlightQuality::shadowFate(settings)&&!settings.nameMaskDebug&&
            !world->worldDiagnosticFrame()&&!world->auditIndices&&!world->auditForeground&&!particleCapture.auditPlan&&
            !world->rotateIndices&&!world->rotateDrawBins&&!particleCapture.rotatePlan&&
            !spellTraceWindow&&!spellTraceFrame&&
            !NorthlightFrameParityClock::enabled()&&!NorthlightFrameParityClock::auditLightHistoryInterval()&&
            !frameParity.pending()&&!qaScene&&!nativeCaptureDiagnostic&&materialProfile&&!materialProfile->deepSceneRequested();
    }
    bool receiverShader(IDirect3DVertexShader9* vs){
        if(!diagnostics())return classifyVs(vs).skinned;
        if(!profiledReceiverFrame)return false;
        // A request can arrive after the frame latch. Do not consume it.
        // Provisional slow-frame timestamps remain active on both paths.
        if(!world||!materialProfile||gpuDiagnosticFrame||uiDrawDiagnostic.left||NorthlightM2Draw::current||
           NorthlightDiagnosticCapture::pending().load(std::memory_order_relaxed)||
           world->needsDiagnosticFallback()||materialProfile->recording()||
           (gpuSceneProfile&&gpuSceneProfile->recording())||(gpuProfile&&gpuProfile->recording())){
            profiledReceiverFrame=false;
            return false;
        }
        if(!gpuFrameStarted||!terrain||!projectionValid||!worldDepth||!enabled||failed||debugMode||
           menuScene||!world->hasContext()||mirrorState.vsFloatWriteObservation||spellQueryN||spellQueryUnknown)return false;
        const auto& shader=classifyVs(vs);
        return shader.skinned&&!shader.nativeShadow;
    }

    static bool resolveReceiver(void* owner,const NorthlightM2Receiver::Input& in,NorthlightM2Receiver::Output& out){
        auto& self=*static_cast<Device*>(owner);
        auto& m=self.mirrorState;
        // The native light and shadow owners have already selected the exact
        // material pair. The stencil stamp is still owned by the outer draw.
        if(!self.hybridNormalDraw||self.hybridNormalDraw->shader.p!=in.original||
           self.hybridNormalDraw->terrain||!self.nativeModelNormalDomain()||
           !m.active()||!m.heldByThisThread()||m.targetWrites||m.viewportWrites||
           !m.renderStateKnown[D3DRS_COLORWRITEENABLE]||(m.renderStates[D3DRS_COLORWRITEENABLE]&7)!=7||
           !m.renderStateKnown[D3DRS_COLORWRITEENABLE1]||m.renderStates[D3DRS_COLORWRITEENABLE1]!=15||
           !m.textureKnown[0]||NorthlightTreeCanopy::contains(m.textures[0])||
           (!m.targetAbsent[1]&&!m.targetDeferred(1)))return false;
        return self.modelNormals->preparedMaterial(in,out);
    }
#endif
    bool hybridNormalAlpha(){
        if(!drawRenderState(D3DRS_ALPHATESTENABLE))return true;
        if(sizeof(void*)!=4)return false;
        if(selectedBackend!=NorthlightBackend::Kind::Native){
#ifdef NORTHLIGHT_M2_RECEIVER
            // Only the scoped skinned receiver can share the DXVK write.
            // Keep the existing depth, target and shader checks. A declined
            // MRT draw still records its normal through the replay path.
            if(selectedBackend!=NorthlightBackend::Kind::Dxvk||!mirrorState.m2Receiver||
               !mirrorState.heldByThisThread()||!mirrorState.active())return false;
            // In HDR the receiver scope verifies the single-sample SDR legacy
            // target before UI composition. Preserve cutout alpha on RT0 and
            // write normals only for pixels that also update scene depth.
            if(hdr.active&&(!backendX86Dxvk32||!hdr.dxvk||!hdr.stream||!hybridNormalDraw))return false;
#else
            return false;
#endif
        }
        // The native pixel program retains its original oC0 alpha. D3D9
        // gates all MRT writes with that alpha, including the normal output.
        // Keep the same set of supported comparisons as normal replay.
        const auto func=drawRenderState(D3DRS_ALPHAFUNC);
        return func==D3DCMP_GREATER||func==D3DCMP_GREATEREQUAL;
    }
    bool hybridNormalReceiver(IDirect3DVertexShader9* vs){
        const auto& shader=classifyVs(vs);
        const bool supported=NorthlightBackend::supportsStreamedDraws(selectedBackend);
        // The extra receivers use the same domain as captureModelNormals.
        // Terrain supplies a world-space normal and has its own distance limit.
        if(!shader.skinned&&!(supported&&(shader.terrain||shader.family==3)))return false;
        return drawRenderState(D3DRS_ZWRITEENABLE)&&!drawRenderState(D3DRS_ALPHABLENDENABLE)&&
               hybridNormalAlpha()&&(drawRenderState(D3DRS_COLORWRITEENABLE)&7)==7;
    }
    bool nativeModelNormalDomain()const{
        return nativeLocalDomain&&enabled&&!applied&&!failed&&projectionValid&&!debugMode&&(!worldDebug||worldDebug==NormalsView);
    }
    template<class Draw,class Prove> HRESULT submitHybridModelNormals(Draw draw,Prove prove){
        auto* original=hybridNormalDraw->shader.p;
        auto& written=hybridNormalDraw->written;
        const bool terrain=hybridNormalDraw->terrain;
#ifndef NORTHLIGHT_REPLAY_STAND
        // The ordinary indexed path has already applied stencil, AO and
        // native receiver ownership. Keep the parked normal pair in place
        // only if the remaining material and light steps are identities.
        const auto& pair=mirrorState.normalPair;
        if(std::exchange(hybridNormalDraw->direct,false)&&!terrain&&!indexedCoverageDraw&&pair.backend&&
           !world->ownsNativeExtra()&&ext->retainedNormalState(true)&&
           modelNormals->retainedModel(mirrorState,worldDepth,original)&&
           prove(original,original,pair.pixel)==NorthlightNativeModelNormals::PairValid&&
           (!nativeMoreLights||nativeMoreLights->alreadyExpandedModel(original,pair.installedVertex))&&
           (!mirrorState.textureKnown[0]||!NorthlightTreeCanopy::contains(mirrorState.textures[0]))){
            hybridNormalDraw->resident=true;
            const HRESULT result=draw();
            hybridNormalDraw->resident=false;
            written=SUCCEEDED(result);
            modelNormals->finishRetainedModel(result);
            return result;
        }
#endif
        if(!sampledDrawTimers())return modelNormals->hybridDraw(draw,original,prove,written,terrain);
        LONGLONG submitTime=0,hybridTime=0;
        HRESULT result;
        {
            CpuScope elapsed(&hybridTime);
            auto timedDraw=[&](){CpuScope submit(&submitTime);return draw();};
            result=modelNormals->hybridDraw(timedDraw,original,prove,written,terrain);
        }
        const auto extra=std::max<LONGLONG>(0,hybridTime-submitTime);
        cpuPrep+=extra;cpuCapture+=extra;cpuNormalCapture+=extra;
        return result;
    }
    template<class Draw> HRESULT nativeLocalSubmit(Draw draw,bool prepared=false,IDirect3DVertexShader9* source=nullptr){
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        if(hybridNormalDraw&&hybridNormalDraw->packet.proposed&&!prepared&&!source)++hybridNormalDraw->packet.ordinary;
#endif
        // Factory provenance names the original material and bound private pair
        // for POM and supported skinned displacement.
        auto native=[&](){
            if(!modelNormals)return draw();
            const bool domain=nativeModelNormalDomain();
            auto prove=[&](IDirect3DVertexShader9* original,IDirect3DVertexShader9* bound,IDirect3DPixelShader9* pixel)->unsigned{
                    using M=NorthlightNativeModelNormals;
                    if(world&&world->nativeReceiverPair(original,bound,pixel))return M::PairValid|M::OuterRestoresVertex|M::OuterRestoresPixel;
                    if(original==bound)return M::PairValid;
                    const auto* pom=autoBump?autoBump->nativePOM():nullptr;
                    if(pom&&pom->originalVS==original&&pom->vs==bound)return M::PairValid;
                    const auto* displacement=autoBump?autoBump->nativeDisplacement():nullptr;
                    if(displacement&&displacement->originalVS==original&&displacement->matches(bound))return M::PairValid;
                    return 0;
                };
            // Material MRT supplies its active shader pair after binding it.
            if(domain&&hybridNormalDraw&&hybridNormalDraw->shader.p&&
               (!autoBump||!autoBump->nativeMaterialPending()))return submitHybridModelNormals(draw,prove);
            return modelNormals->nativeDraw(draw,domain,prove);
        };
        return world&&nativeLocalDomain&&enabled&&!applied&&!failed&&projectionValid&&!debugMode&&!worldDebug?world->nativeLocalDraw(frame,worldDepth,native,this,indexedCoverageDraw?&Device::paintNativeLightCoverage:nullptr,prepared,autoBump?autoBump->nativePOM():nullptr,source,autoBump?autoBump->nativeDisplacement():nullptr,effectCoverage.nativePixel(),
            hdrEncodedDraw()&&drawRenderState(D3DRS_ZWRITEENABLE)&&!drawRenderState(D3DRS_ALPHABLENDENABLE)&&hdrBackTarget()):native();
    }
    template<class Draw> void captureModelNormals(IDirect3DVertexShader9* vs,Draw draw,bool userMemory,const NorthlightAutoDisplacement::Args& geometry,NorthlightAutoDisplacement::CaptureSource* source=nullptr){
        if(!modelNormals||!modelNormalsNeeded||!enabled||applied||failed)return;
        const auto& shader=classifyVs(vs);
        const bool terrain=shader.terrain;
        if(terrain||shader.family==3){
            const bool profile=sampledDrawTimers();
            CpuScope cost(profile?&cpuNormalCapture:nullptr);
            modelNormals->setCaptureProfiling(profile);
#ifdef NORTHLIGHT_REPLAY_STAND
            modelNormals->setTraceOrdinal(NorthlightFrameParityClock::fixedProfileWork()&&sampled()?drawCalls:0);
#endif
            modelNormals->capture(vs,draw,userMemory,&geometry.draw,geometry.indices,geometry.format,geometry.vertices,geometry.stride,source?&source->mesh:nullptr,source?source->declaration:nullptr,source?&source->pose:nullptr,
                source&&!userMemory?&source->mesh:nullptr,source&&!userMemory?&source->declaration:nullptr,terrain,
                source&&!userMemory?&source->bank:nullptr);
        }
    }
#ifdef NORTHLIGHT_REPLAY_STAND
    struct CaptureWorkState {NorthlightCaptureWork::Work material,normals,world;};
    const char* captureShaderClass(IDirect3DVertexShader9* vs){
        const auto& shader=lastVs.vs==vs&&lastVs.gen==vsGeneration?lastVs:classifyVs(vs);
        if((shader.entry&kTagMask)==1)return "terrain";
        if(shader.wmo)return "wmo";
        const auto hash=vsHashes.find(vs);
        if(hash!=vsHashes.end()&&NorthlightDetailShadow::shader(hash->second))return "terrain_detail";
        if(shader.family==NorthlightM2Family::kModel)return shader.skinned?"m2_skinning":"m2_other";
        if(shader.family==NorthlightM2Family::kProjected)return "m2_projected";
        if(shader.family==NorthlightM2Family::kParticle||shader.family==NorthlightM2Family::kParticleUnlit)return "m2_particle";
        if((shader.entry&kWaterTag)||shader.family==NorthlightM2Family::kRipples)return "water";
        return "unknown";
    }
    CaptureWorkState captureWorkState()const{
        return {autoBump?autoBump->captureWork():NorthlightCaptureWork::Work{},
                modelNormals?modelNormals->captureWork():NorthlightCaptureWork::Work{},
                world?world->captureWork():NorthlightCaptureWork::Work{}};
    }
    static void formatCaptureWork(char (&value)[256],const NorthlightCaptureWork::Work& before,const NorthlightCaptureWork::Work& after){
        const auto delta=[](size_t newer,size_t older){return static_cast<long long>(newer)-static_cast<long long>(older);};
        std::snprintf(value,sizeof value,"%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld",
            delta(after.chargedBytes,before.chargedBytes),delta(after.hits,before.hits),delta(after.misses,before.misses),
            delta(after.packets,before.packets),delta(after.geometryReuse,before.geometryReuse),delta(after.bankReuse,before.bankReuse),
            delta(after.boundsTests,before.boundsTests),delta(after.floatGets,before.floatGets),delta(after.floatHandoff,before.floatHandoff),
            delta(after.rangeReads,before.rangeReads),delta(after.rangeHandoff,before.rangeHandoff));
    }
    static void logCaptureBufferRead(void* context,NorthlightCaptureWork::Route::Lane lane,const void* buffer,bool index,
            NorthlightCaptureWork::Route::ReadPath path,unsigned offset,unsigned size,bool ok){
        auto& self=*static_cast<Device*>(context);
        logf("CAPTURE_WORK_BUFFER device=%ld epoch=%llu frame=%u draw=%u lane=%u buffer=%016llx index=%u path=%c offset=%u size=%u ok=%u",
            self.diagnosticId,(unsigned long long)self.captureWorkEpoch,self.frame,self.drawCalls,unsigned(lane),
            (unsigned long long)reinterpret_cast<std::uintptr_t>(buffer),unsigned(index),char(path),offset,size,unsigned(ok));
        ++self.captureWorkBufferRows;
    }
    void logCaptureWork(const NorthlightDrawSnapshot::Draw& range,bool userMemory,const NorthlightCaptureWork::Route& route,
                        const CaptureWorkState& before,const char* shaderClass,int alphaTest){
        const auto after=captureWorkState();
        char material[256],normals[256],worldWork[256];
        formatCaptureWork(material,before.material,after.material);
        formatCaptureWork(normals,before.normals,after.normals);
        formatCaptureWork(worldWork,before.world,after.world);
        logf("CAPTURE_WORK_DRAW device=%ld epoch=%llu frame=%u draw=%u route=%u up=%u indexed=%u topology=%u base=%d minimum=%u vertices=%u start=%u primitives=%u source=%016llx sourceBytes=%zu pose=%u bank=%u shaderClass=%s alphaTest=%d material=%s normals=%s world=%s",
            diagnosticId,(unsigned long long)captureWorkEpoch,frame,drawCalls,route.lanes,unsigned(userMemory),unsigned(range.indexed),
            unsigned(range.topology),range.base,range.minimum,range.vertices,range.start,range.primitives,
            (unsigned long long)route.source,route.sourceBytes,unsigned(route.pose),unsigned(route.bank),shaderClass,alphaTest,material,normals,worldWork);
        ++captureWorkRows;
    }
#endif
#if defined(_WIN32) && !defined(NORTHLIGHT_REPLAY_STAND)
    enum class NativeCapture {Full,Empty,World,OpaqueModel};
    NativeCapture nativeCapturePlan(IDirect3DVertexShader9* vs,const NorthlightAutoDisplacement::Args& geometry){
        const auto& a=geometry.draw;
        if(!a.indexed||a.topology!=D3DPT_TRIANGLELIST||!vs||!world||!autoBump||!modelNormals||
           !NorthlightBackend::orderedDraws(selectedBackend,bool(streamStats))||drawWaterVS||applied||!enabled||failed||
           (hdr.active&&sizeof(void*)!=4)||diagnostics()||worldDebug||debugMode||indexedPairGate||particlePairGate||
           !mirrorState.active()||!mirrorState.heldByThisThread()||mirrorState.targetWrites||
           !mirrorState.renderStateKnown[D3DRS_ZWRITEENABLE]||!mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE]||
           !mirrorState.renderStateKnown[D3DRS_COLORWRITEENABLE])
            return NativeCapture::Full;
        const bool write=mirrorState.renderStates[D3DRS_ZWRITEENABLE]!=0;
        const bool blend=mirrorState.renderStates[D3DRS_ALPHABLENDENABLE]!=0;
        const auto surface=NorthlightActorDraw::surface(write,blend,mirrorState.renderStates[D3DRS_COLORWRITEENABLE]);
        // Keep HDR UI, weather and all non-model shaders on their original path.
        if(hdr.active){
            // Opaque skinned draws may skip speculative material capture only
            // when the FP16 world and the original indexed geometry are live.
            if(surface!=NorthlightActorDraw::Surface::Overlay&&
               !(surface==NorthlightActorDraw::Surface::Opaque&&hdrEncodedDraw()))return NativeCapture::Full;
            if(mirrorState.vertexShader!=vs||!hybridNormalDraw||!classifyVs(vs).skinned||
               !nativeLocalDomain||!terrain||!ordinaryHdrActor())return NativeCapture::Full;
        }
        if(surface==NorthlightActorDraw::Surface::Overlay&&(!hybridNormalDraw||!modelNormalsNeeded||modelNormals->hybridStarted())&&
           autoBump->readOnlyMaterialEmpty(vs,hdr.active?&a:nullptr)&&world->blendedCaptureEmpty(vs,a.primitives)){
            if(hybridNormalDraw)hybridNormalDraw->emptyLayer=vs;
            return NativeCapture::Empty;
        }
        if(surface==NorthlightActorDraw::Surface::Opaque&&hybridNormalDraw&&modelNormalsNeeded&&modelNormals->hybridStartedFor(worldDepth)&&
           classifyVs(vs).skinned&&!world->terrainShader(vs)&&hybridNormalReceiver(vs)){
            if(autoBump->normalOnlyCaptureEmpty(vs,geometry,mirrorState)){
                vs->AddRef();hybridNormalDraw->shader.p=vs;
                return NativeCapture::World;
            }
#ifdef NORTHLIGHT_M2_RECEIVER
            if(!hdr.active&&mirrorState.m2Receiver&&mirrorState.m2Receiver->warmInputs&&autoBump->active())return NativeCapture::OpaqueModel;
#endif
        }
        return NativeCapture::Full;
    }
#endif
    template<NorthlightWaterRenderer::UserPointer UserPointer,class Raw,class Draw> void captureGameDraw(IDirect3DVertexShader9* vs,const NorthlightAutoDisplacement::Args& geometry,Raw raw,Draw draw,bool* scalarIndexed=nullptr){
        constexpr bool userMemory=UserPointer!=NorthlightWaterRenderer::NoUserPointer;
        // DF24 is the normal post-effect snapshot. It is writable scratch until
        // the first scene-depth resolve, which drains material work before copying.
        const bool shareM2Depth=selectedBackend==NorthlightBackend::Kind::Dxvk&&depthTex&&
            depthSnapshotFormat==D3DFORMAT(MAKEFOURCC('D','F','2','4'));
        if(autoBump)autoBump->setSceneDepthScratch(shareM2Depth,shareM2Depth&&!captured?depthTex:nullptr);
#if defined(_WIN32) && !defined(NORTHLIGHT_REPLAY_STAND)
        const auto plan=userMemory?NativeCapture::Full:nativeCapturePlan(vs,geometry);
        if(plan==NativeCapture::Empty)return;
        bool worldOnly=plan==NativeCapture::World;
#else
        constexpr bool worldOnly=false;
#endif
        static const bool fusedM2Enabled=[]{
            const auto* value=std::getenv("NORTHLIGHT_GAME_M2_FUSED_CAPTURE");
            return !value||value[0]!='0'||value[1];
        }();
        if constexpr(!userMemory)if(!worldOnly&&fusedM2Enabled&&autoBump&&autoBump->active()){
            bool canFuse=!hdr.active;
#ifndef NORTHLIGHT_REPLAY_STAND
            if(hdr.active&&((hdr.dxvk&&hdr.stream)||hdr.nativeOutput)&&!hdrUiPhase&&hdrLegacyBack&&
               (sizeof(void*)==8||retainM2MaterialTargets)&&
               hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE){
                static const bool fuseLegacyHdr=[]{
                    const char* option=std::getenv("NORTHLIGHT_X64_HDR_M2_FUSION");
                    return !option||std::strcmp(option,"1")==0;
                }();
                IDirect3DSurface9* target=nullptr;
                canFuse=fuseLegacyHdr&&ext->peekRenderTarget(0,target)&&target==hdrWorldBack();
            }
#endif
            const bool materialEligible=(NorthlightBackend::isPackagedDxvk(selectedBackend)||selectedBackend==NorthlightBackend::Kind::Native)&&
                canFuse&&(!shareM2Depth||retainM2MaterialTargets)&&!particlePairGate;
            if(materialEligible&&indexedPairGate&&scalarIndexed&&vs&&gameIndexedPair->rejectsShader(vs)){
                // Settle older packets while the game bindings still describe
                // them. This draw uses the ordinary material and stencil chain.
                flushIndexedPair();
                *scalarIndexed=true;
                ++indexedPairMaterialScalar;
            }
            autoBump->allowNativeM2Fusion(materialEligible&&(!indexedPairGate||(scalarIndexed&&*scalarIndexed)),
                                         worldDepth,nearZ,canFuse&&(hdr.active||(sizeof(void*)==4&&shareM2Depth)));
        }
#ifdef NORTHLIGHT_M2_RECEIVER
        if(plan==NativeCapture::OpaqueModel&&fusedM2Enabled&&autoBump->captureWarmModel(vs,geometry,mirrorState)){
            ++receiverStats.warmMaterials;
            // The material owns the normal pass. Publish the original draw to
            // world capture once, keeping the regular late fallback on a miss.
            vs->AddRef();hybridNormalDraw->shader.p=vs;
            worldOnly=true;
        }
#endif
        const auto sourceHint=pendingIndexedSource(geometry.draw,vs);
#ifdef NORTHLIGHT_REPLAY_STAND
        const bool audit=NorthlightCaptureWork::selected(frame);
        const auto before=audit?captureWorkState():CaptureWorkState{};
        NorthlightCaptureWork::Route route;
        const char* shaderClass=nullptr;
        int alphaTest=-1;
        if(audit){
            route.reportRead=&logCaptureBufferRead;route.context=this;
            shaderClass=captureShaderClass(vs);
            if(mirrorState.active()&&mirrorState.renderStateKnown[D3DRS_ALPHATESTENABLE])
                alphaTest=mirrorState.renderStates[D3DRS_ALPHATESTENABLE]!=FALSE;
        }
#endif
        NorthlightDrawCapture::capture<userMemory>(vs,geometry,frame,world,autoBump,raw,
            [&]{return enabled&&!applied&&!failed;},
            [&](auto& source){
                if constexpr(!userMemory)noteIndexedPairSource(vs,source);
                if constexpr(!userMemory)if(hybridNormalDraw&&modelNormalsNeeded&&modelNormals->beginHybridMrt(worldDepth)&&
                    ((autoBump&&autoBump->nativeMaterialPending())||
                     hybridNormalReceiver(vs))){
                    hybridNormalDraw->terrain=classifyVs(vs).terrain;
                    vs->AddRef();hybridNormalDraw->shader.p=vs;return;
                }
                captureModelNormals(vs,raw,userMemory,geometry,&source);
            },
            [&]{captureWater(vs,UserPointer,draw);}
#ifdef NORTHLIGHT_REPLAY_STAND
            ,audit?&route:nullptr
#endif
            ,sourceHint?&sourceHint:nullptr
            ,hybridNormalDraw?&hybridNormalDraw->handoff:nullptr,worldOnly
        );
#ifdef NORTHLIGHT_REPLAY_STAND
        if(audit)logCaptureWork(geometry.draw,userMemory,route,before,shaderClass,alphaTest);
#endif
    }
    template<class Draw> HRESULT terrainShadowDraw(bool claimed,Draw draw){
        if(!shadowSwapOriginal)return claimed?D3D_OK:materialNativeDraw(draw); /* no shadow swap planned */
        const bool counted=gateFrame;
        auto status=[&](HRESULT hr){if(counted&&!SUCCEEDED(hr))++terrainSwapCalls.failures;return hr;};
        auto getConstants=[&](float* values){
            const auto before=counted?mirrorState.forwarded:0;
            if(counted)++terrainSwapCalls.getRequests;
            const HRESULT hr=ext->GetPixelShaderConstantF(shadowSwapConstantBase,values,shadowSwapConstantCount);
            if(counted)terrainSwapCalls.getNative+=unsigned(mirrorState.forwarded-before);
            return status(hr);
        };
        auto setVertex=[&](IDirect3DVertexShader9* shader){if(counted)++terrainSwapCalls.setVS;return status(ext->SetVertexShader(shader));};
        auto setPixel=[&](IDirect3DPixelShader9* shader){if(counted)++terrainSwapCalls.setPS;return status(ext->SetPixelShader(shader));};
        auto setConstants=[&](const float* values){
            if(counted){++terrainSwapCalls.setPSConstants;terrainSwapCalls.constantRegisters+=shadowSwapConstantCount;}
            return status(ext->SetPixelShaderConstantF(shadowSwapConstantBase,values,shadowSwapConstantCount));
        };
        IDirect3DPixelShader9* original=shadowSwapOriginal;IDirect3DPixelShader9* replacement=shadowSwapReplacement;
        IDirect3DVertexShader9* vertexOriginal=shadowSwapVertexOriginal;IDirect3DVertexShader9* vertexReplacement=shadowSwapVertexReplacement;
        shadowSwapOriginal=shadowSwapReplacement=nullptr;
        shadowSwapVertexOriginal=shadowSwapVertexReplacement=nullptr;
        HRESULT hr=D3D_OK;
        if(!claimed&&replacement&&vertexOriginal){
            float saved[24];bool bound=false;
            {CpuScope swap(sampledHookTimer());
             if(SUCCEEDED(getConstants(saved))){
                 bound=SUCCEEDED(setVertex(vertexReplacement))&&SUCCEEDED(setPixel(replacement))&&SUCCEEDED(setConstants(shadowSwapConstants));
                 if(!bound){setConstants(saved);setPixel(original);setVertex(vertexOriginal);}
             }}
            hr=materialNativeDraw(draw,vertexOriginal,original);
            if(bound){CpuScope swap(sampledHookTimer());setConstants(saved);setPixel(original);setVertex(vertexOriginal);++terrainShadowDraws;}
        }
        else if(!claimed&&replacement){{CpuScope swap(sampledHookTimer());setPixel(replacement);}hr=materialNativeDraw(draw,nullptr,original);{CpuScope swap(sampledHookTimer());setPixel(original);}++terrainShadowDraws;}
        else if(!claimed)hr=materialNativeDraw(draw,vertexOriginal,original);
        if(vertexOriginal)vertexOriginal->Release();
        if(original)original->Release();
        return hr;
    }
    // Liquid mask only (AO/GI/fog consume it). The depth identity, target
    // description and viewport read here are reused by the mask capture.
    // 0.3.214 (water MRT): a draw the MRT conditions hold for is only planned here (waterPending); waterMrtDraw binds render target 1 and the mask variants of its shaders
    // right before the game's own draw. Everything else keeps the second-draw pass, made here as before.
#include "device_tideglass.inl"
    template<class Draw> void captureWater(IDirect3DVertexShader9* vs,unsigned userPointer,Draw draw){
        if(!water||!drawWaterVS)return;
        /* a water draw that is not planned as MRT (any gate below) must not meet render target 1 left bound by the previous water draw */
        struct UnbindUnlessPlanned {Device* self;~UnbindUnlessPlanned(){if(!self->waterPending.valid&&self->water->isMrtBound())self->rainMrtUnbind();}} unbindUnlessPlanned{this};
        if(!water->usable()||!world||!world->hasContext())return; // == recognizesVertex(vs)
        if(!projectionValid||!worldDepth)return;
        CpuScope cost(sampledDrawTimers()?&cpuWaterCapture:nullptr);if(gateFrame)++gateCounts.water;
        IDirect3DSurface9* currentDepth=nullptr;bool mainDepth;if(ext->peekDepthStencilSurface(currentDepth))mainDepth=currentDepth==worldDepth; /* 0.3.196 (task 12): identity compare only, borrowed */
        else{mainDepth=SUCCEEDED(ext->GetDepthStencilSurface(&currentDepth))&&currentDepth==worldDepth;drop(currentDepth);}if(!mainDepth)return;
        D3DSURFACE_DESC desc={};D3DVIEWPORT9 viewport={};if(!fullViewport(desc,&viewport))return;
        IDirect3DPixelShader9* ps=nullptr;struct PixelRelease {IDirect3DPixelShader9*& p;~PixelRelease(){drop(p);}} releasePS{ps};
        if(FAILED(ext->GetPixelShader(&ps))||!ps)return;
        if(!waterCapsChecked)waterMrtCaps();
        const auto plan=water->plan(vs,ps,desc.Width,desc.Height,viewport);
        if(plan==NorthlightWaterRenderer::Plan::Skip)return;
#if defined(NORTHLIGHT_WATER) && defined(_WIN64)
        if(cooperativeWaterEnabled&&!cooperativeWater.Liquid())prepareCooperativeWater(desc,viewport);
#elif defined(NORTHLIGHT_WATER)
        if(cooperativeWaterEnabled&&(!hdr.active||legacyTideglassTarget())){
            const auto kind=cooperativeLiquidKind(desc,viewport);
            if(kind==WaterHostLiquidSlime||kind==WaterHostLiquidMagma||kind==WaterHostLiquidFade)
                cooperativeSurfaceDraw=kind;
            if(kind==WaterHostLiquidSlime||kind==WaterHostLiquidMagma)return;
            prepareCooperativeWater(desc,viewport);
        }
#endif
        /* the twin must match the game's depth buffer too (D3D9: every bound target and the depth share multisample type and quality) */
        const bool sameMs=worldDepthDescKnown&&worldDepthDesc.MultiSampleType==desc.MultiSampleType&&worldDepthDesc.MultiSampleQuality==desc.MultiSampleQuality;
        if(plan==NorthlightWaterRenderer::Plan::Mrt&&sameMs){waterPending={vs,ps,userPointer,desc.Width,desc.Height,desc.MultiSampleType,desc.MultiSampleQuality,viewport,true};return;}
        if(plan==NorthlightWaterRenderer::Plan::Mrt&&!waterMsLogged){waterMsLogged=true;logf("WATER mask MRT skipped: render target ms=%u/%lu, depth ms=%u/%lu",unsigned(desc.MultiSampleType),(unsigned long)desc.MultiSampleQuality,worldDepthDescKnown?unsigned(worldDepthDesc.MultiSampleType):0u,worldDepthDescKnown?(unsigned long)worldDepthDesc.MultiSampleQuality:0ul);}
        if(water->isMrtBound())rainMrtUnbind(); /* the second draw and the game's own draw after it meet no render target 1 */
        water->capture(vs,ps,desc.Width,desc.Height,worldDepth,viewport,userPointer,mirrorState.invalidations,draw);
    }
    // 0.3.214 (water MRT): once per device, the caps the MRT mask needs: two render targets with independent write masks and bit depths (G32R32F next to the game's target),
    // blending on the extra target (the game's own blend applies to it: the format must be a post-pixel-shader blending render target) and pixel shader 2.0.
    // Without them every water draw keeps the second-draw pass.
    void waterMrtCaps(){
        waterCapsChecked=true;D3DCAPS9 caps={};const bool got=SUCCEEDED(ext->GetDeviceCaps(&caps));
        static constexpr DWORD kUsageQueryPostPixelShaderBlending=0x00080000; /* D3DUSAGE_QUERY_POSTPIXELSHADERBLENDING (the MinGW header lacks it) */
        IDirect3D9* d3d=nullptr;D3DDEVICE_CREATION_PARAMETERS creation={};D3DDISPLAYMODE mode={};
        const HRESULT formatHr=SUCCEEDED(ext->GetDirect3D(&d3d))&&d3d&&SUCCEEDED(ext->GetCreationParameters(&creation))&&SUCCEEDED(ext->GetDisplayMode(0,&mode))?
            d3d->CheckDeviceFormat(creation.AdapterOrdinal,creation.DeviceType,mode.Format,D3DUSAGE_RENDERTARGET|kUsageQueryPostPixelShaderBlending,D3DRTYPE_SURFACE,D3DFMT_G32R32F):D3DERR_INVALIDCALL;
        const auto blendTarget=[&](D3DFORMAT fmt){return SUCCEEDED(formatHr)&&SUCCEEDED(d3d->CheckDeviceFormat(creation.AdapterOrdinal,creation.DeviceType,mode.Format,D3DUSAGE_RENDERTARGET|kUsageQueryPostPixelShaderBlending,D3DRTYPE_TEXTURE,fmt));};
        const bool scalar=blendTarget(D3DFMT_R32F);
        bool directCoverage=false;
#if defined(NORTHLIGHT_WATER) && defined(_WIN64)
        directCoverage=cooperativeWaterEnabled&&selectedBackend==NorthlightBackend::Kind::Native&&blendTarget(D3DFMT_G32R32F);
#endif
        water->setDistanceCaps(scalar,scalar&&got&&caps.NumSimultaneousRTs>=3&&blendTarget(D3DFMT_L8),directCoverage);
        drop(d3d);
        const bool ok=got&&SUCCEEDED(formatHr)&&caps.NumSimultaneousRTs>=2&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS)&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING)&&caps.PixelShaderVersion>=D3DPS_VERSION(2,0);
        water->setMrtCaps(ok,got?caps.NumSimultaneousRTs:0);
        if(!ok)logf("WATER mask MRT disabled: caps got=%d G32R32F-blending-target=0x%08lx simultaneousRTs=%lu independentWriteMasks=%d independentBitDepths=%d mrtBlending=%d pixelShader=0x%08lx (second draw per water draw)",int(got),(unsigned long)formatHr,(unsigned long)caps.NumSimultaneousRTs,int((caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS)!=0),int((caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS)!=0),int((caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING)!=0),(unsigned long)caps.PixelShaderVersion);
    }
    // The next draw uses a water vertex shader (an identity lookup of the bound shader; false when the binding is not known).
    bool nextDrawIsWater(){IDirect3DVertexShader9* v=nullptr;return ext->peekVertexShader(v)&&v&&water->hasVertex(v);}
    struct PendingWater {IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;unsigned userPointer=0;UINT width=0,height=0;D3DMULTISAMPLE_TYPE ms=D3DMULTISAMPLE_NONE;DWORD quality=0;D3DVIEWPORT9 viewport={};bool valid=false;};
    PendingWater waterPending;bool waterCapsChecked=false,waterMsLogged=false;
    // The game's draw (raw: its bare Draw call, chain: everything wrapped around it). A planned water draw runs as the one MRT draw; where beginMrt refuses (blend, fog,
    // resources) it is made the old way: the second draw first, then the game's.
    template<class Raw,class Chain> HRESULT waterMrtDraw(Raw raw,Chain chain){
        if(!waterPending.valid){if(water&&water->isMrtBound())rainMrtUnbind();return chain();} /* 0.3.215 (water MRT): render target 1 kept bound for a water draw captureWater never planned (capture skipped, a gate, another path): the game's own water shader meets no render target 1 */
        const PendingWater p=waterPending;waterPending.valid=false;
        bool masked=false;
        {CpuScope cost(sampledDrawTimers()?&cpuWaterCapture:nullptr);
            extensionWork("water mask",[&]{masked=water&&water->beginMrt(p.vs,p.ps,p.width,p.height,p.ms,p.quality,p.viewport);});
            if(!masked)extensionWork("water mask",[&]{
                if(water->isMrtBound())rainMrtUnbind();
                water->capture(p.vs,p.ps,p.width,p.height,worldDepth,p.viewport,p.userPointer,mirrorState.invalidations,raw);});}
        if(!masked)return chain();
        const HRESULT hr=chain();
        extensionWork("water mask",[&]{water->endMrt(SUCCEEDED(hr));});
        return hr;
    }
    // 0.3.193 BlobShadowStrength (held by the filter, read once at device creation): 100 = the filter is off and the
    // game's blobs are drawn as they are; 0 = they are skipped (0.3.154..0.3.192); 1..99 = drawn with a lighter
    // texture (skipped when the game's blend cannot be lightened). Strength adjustment requires a
    // composited actor shadow. BlobShadows=0 independently hides the native decal while effects are on.
    bool blobFilterActive()const{return shadowBlobs&&shadowBlobs->active()&&enabled&&terrain&&!failed&&world&&world->hasContext()&&(!world->blobShadowsEnabled()||(!applied&&effectKeys.settings.shadows&&world->terrainShadowActive()&&world->actorShadowsEnabled()));}
    // 0.3.198 (rain): weather detection. weatherDetect.hot is the one candidate texture the draw hook compares
    // stage 0 with (weather_detect.h); the sample is what that comparison counted this frame. Both are touched
    // under the gate only, on whichever thread makes the draw (stream: replay thread; fallback: game thread).
    static_assert(NorthlightWeatherDetect::kFmtA8R8G8B8==D3DFMT_A8R8G8B8,"weather signature format");
    NorthlightWeatherDetect::Detector weatherDetect;NorthlightWeather::Tracker weatherTracker;NorthlightWeather::Sample weatherSample;
    unsigned weatherMistSkips=0,weatherMistUnknown=0,weatherMistOtherStage=0,weatherMistReports=0; /* 0.3.199 (rain mist): this frame's skipped mist draws and diagnostics */
    LONGLONG weatherTick=0;double weatherLogClock=0;NorthlightWeather::Kind weatherLoggedKind=NorthlightWeather::Kind::None;bool weatherLoggedBlendHigh=false,weatherLoggedBlendLow=false,weatherOffReported=false;int weatherMemoryState=-1;bool skyBandSeen=false;
    NorthlightWeatherMemory::Source weatherMemory;NorthlightWeatherMemory::CrossCheck weatherCross; /* the game's own weather state (memory); the detector above is its fallback and cross-check */
    // RenderProfile sample frames only: the largest draw before the effects (WEATHER probe), to calibrate detection.
    struct WeatherProbe {UINT count=0;const void* texture=nullptr;bool known=false,candidate=false,vs=false,ps=false;} weatherProbe;
    void weatherProbeDraw(UINT count){
        if(!applied&&weatherStateReports<4&&weatherDetect.hot&&mirrorState.textureKnown[0]&&mirrorState.textures[0]==weatherDetect.hot)weatherDrawStates(count); /* 0.3.199: sample frames only */
        if(applied||count<=weatherProbe.count)return;
        weatherProbe.count=count;weatherProbe.known=mirrorState.textureKnown[0];weatherProbe.texture=weatherProbe.known?mirrorState.textures[0]:nullptr; /* borrowed: never dereferenced */
        weatherProbe.candidate=weatherProbe.texture&&weatherDetect.isCandidate(weatherProbe.texture);weatherProbe.vs=mirrorState.vertexShaderKnown&&mirrorState.vertexShader;weatherProbe.ps=mirrorState.pixelShaderKnown&&mirrorState.pixelShader;
    }
    static void weatherLog(const char* line){logf("%s",line);}
    // 0.3.199: how the game draws its weather (the rain streaks took the colour of what is behind them in the game tests): the blend and
    // texture-stage states of a detected weather draw, logged for the first 4 such draws of a session, from the RenderProfile sample-frame probe
    // (weatherProbeDraw: no per-draw cost on other frames; reads, no writes).
    unsigned weatherStateReports=0;
    void weatherDrawStates(UINT count){
        ++weatherStateReports;
        DWORD rs[10]={};const D3DRENDERSTATETYPE ids[10]={D3DRS_ALPHABLENDENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,D3DRS_ALPHATESTENABLE,D3DRS_ALPHAREF,D3DRS_ZWRITEENABLE,D3DRS_SEPARATEALPHABLENDENABLE,D3DRS_TEXTUREFACTOR,D3DRS_LIGHTING};
        for(int i=0;i<10;++i)ext->GetRenderState(ids[i],&rs[i]);
        DWORD ts[2][6]={};const D3DTEXTURESTAGESTATETYPE tids[6]={D3DTSS_COLOROP,D3DTSS_COLORARG1,D3DTSS_COLORARG2,D3DTSS_ALPHAOP,D3DTSS_ALPHAARG1,D3DTSS_ALPHAARG2};
        for(int st=0;st<2;++st)for(int i=0;i<6;++i)ext->GetTextureStageState(st,tids[i],&ts[st][i]);
        IDirect3DPixelShader9* ps=nullptr;const bool hasPS=SUCCEEDED(ext->GetPixelShader(&ps))&&ps;drop(ps);
        logf("WEATHER draw states prims=%u blend=%lu src=%lu dst=%lu op=%lu alphaTest=%lu ref=%lu zwrite=%lu sepAlpha=%lu tfactor=%08lx lighting=%lu ps=%d "
             "stage0 color=%lu(%lu,%lu) alpha=%lu(%lu,%lu) stage1 color=%lu(%lu,%lu) alpha=%lu(%lu,%lu)",count,
             (unsigned long)rs[0],(unsigned long)rs[1],(unsigned long)rs[2],(unsigned long)rs[3],(unsigned long)rs[4],(unsigned long)rs[5],(unsigned long)rs[6],(unsigned long)rs[7],(unsigned long)rs[8],(unsigned long)rs[9],int(hasPS),
             (unsigned long)ts[0][0],(unsigned long)ts[0][1],(unsigned long)ts[0][2],(unsigned long)ts[0][3],(unsigned long)ts[0][4],(unsigned long)ts[0][5],
             (unsigned long)ts[1][0],(unsigned long)ts[1][1],(unsigned long)ts[1][2],(unsigned long)ts[1][3],(unsigned long)ts[1][4],(unsigned long)ts[1][5]);
    }
    // 0.3.187 per-frame draw gates (draw_gates.h, FrameDrawGates=1): latched where every input can
    // rise, never inside a frame: at the end of finishFrameImpl (after F9/F10/F12, setEffects and the
    // retry's failed=false; clearFrame runs before that retry, so it is not the place), in Reset
    // (failed=false) and at device creation. Off: every gate open, the 0.3.184 per-draw work.
    NorthlightDrawGates::Frame drawGates;bool frameDrawGates=true;bool contactAO=true,modelNormalsNeeded=true;
    bool indexedPairAutoAllowed=false,indexedPairAutomatic=false;
    unsigned aoMethod=0,aoQuality=0;float aoStrength=.6f,aoRadius=2.f;
    LONGLONG cpuDrawHooks=0; /* RenderProfile sample frames: per-draw work outside prepareDraw (CPU profile drawHooks=) */
    LONGLONG* hookTimer=nullptr; /* &cpuDrawHooks on a timed RenderProfile sample frame (frame: set before the latch) */
    void latchDrawGates(){
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
        if(autoBump)autoBump->setGeometryJobs(world&&enabled&&!failed?world->geometryJobs():nullptr);
#endif
        const bool waterEffects=world&&world->wantsWaterMask(
            autoBump&&autoBump->active(),worldDebug!=0||world->needsDiagnosticFallback());
        if(water)water->setMaskDemand(enabled&&!failed&&(waterEffects
#ifdef NORTHLIGHT_WATER
            ||cooperativeWaterEnabled
#endif
        ));
        modelNormalsNeeded=world&&worldDebug!=SsaoView&&(worldDebug!=0||world->surfaceLightingEnabled()||world->needsDiagnosticFallback());
        NorthlightM2Draw::requested.store(enabled&&!failed&&modelNormalsNeeded,std::memory_order_relaxed);
        indexedPairAutoAllowed=enabled&&!failed&&(!autoBump||!autoBump->active());
#ifdef NORTHLIGHT_M2_RECEIVER
        if(physicalModels)indexedPairAutoAllowed=replayWorkActive;
#endif
        NorthlightDrawGates::Inputs in;
        in.sky=celestialDiscs!=nullptr&&celestialEnabled();in.blobs=shadowBlobs!=nullptr&&shadowBlobs->active();in.world=world!=nullptr;in.enabled=enabled;in.failed=failed;
        in.shadowsKey=effectKeys.settings.shadows;in.actorShadows=world&&world->actorShadowsEnabled();
        in.hideBlobs=world&&!world->blobShadowsEnabled();
        in.hideTerrainShadows=world&&!world->nativeTerrainShadowsEnabled();
        in.worldShadows=world&&world->shadowsRequested();in.debugOff=debugMode==0&&worldDebug==0;
        drawGates=NorthlightDrawGates::latch(frameDrawGates,in);
        hookTimer=sampledDrawTimers()&&NorthlightRenderThreadProbe::profiling()?&cpuDrawHooks:nullptr;
#ifdef NORTHLIGHT_M2_RECEIVER
        profiledReceiverFrame=canProfileReceiver();
#endif
    }
    LONGLONG* sampledHookTimer()const{return hookTimer;}
    bool celestialEnabled()const{return enabled&&!failed&&world&&world->surfaceSettings().celestialEffects;}
    void refreshPipeline(){
        const bool wasEnabled=enabled;
        enabled=(!nativeDepthSampling||nativeSceneDepth)&&!extensionFault&&masterEnabled&&(!world||world->effectsEnabled());
#ifdef NORTHLIGHT_NATIVE_GX
        const bool planetScale=celestialEnabled()&&debugMode==0&&worldDebug==0&&
            NorthlightQuality::foreverCelestial(world->surfaceSettings());
        const void* planetOwner=d3d9OutlandPlanetOwner.load(std::memory_order_relaxed);
        if(planetScale&&!planetOwner)
            d3d9OutlandPlanetOwner.compare_exchange_strong(planetOwner,this,std::memory_order_relaxed);
        else if(!planetScale&&planetOwner==this)
            d3d9OutlandPlanetOwner.compare_exchange_strong(planetOwner,nullptr,std::memory_order_relaxed);
#endif
#if defined(NORTHLIGHT_NATIVE_GX) && defined(NORTHLIGHT_WATER)
        const bool daylight=cooperativeWaterEnabled&&tideglassDaylightSetting&&enabled&&!failed&&debugMode==0&&worldDebug==0;
        const void* owner=d3d9TideglassDaylightOwner.load(std::memory_order_relaxed);
        if(daylight&&!owner)
            d3d9TideglassDaylightOwner.compare_exchange_strong(owner,this,std::memory_order_relaxed);
        else if(!daylight&&owner==this)
            d3d9TideglassDaylightOwner.compare_exchange_strong(owner,nullptr,std::memory_order_relaxed);
#endif
        if(wasEnabled&&!enabled)boundQpc=gpuBudgetQpc=cpuBudgetQpc=cpuEffectsQpc=0;
        if(!wasEnabled&&enabled&&memoryDiagnostics){NorthlightMemoryDiagnostics::Sample stale;memoryDiagnostics->take(stale);memoryDiagnostics->request();}
        if(world)world->setPipelineEnabled(enabled&&!failed);
        particleOn=enabled&&world&&world->equipmentLightsOn();
        NorthlightParticleUploads::enabled.store(particleOn,std::memory_order_relaxed);
        NorthlightParticleTextures::enabled.store(true,std::memory_order_relaxed); // Aurora also needs the bounded CPU mip cache.
        NorthlightNativeLights::requested.store(enabled&&world&&world->sceneLightsOn(),std::memory_order_relaxed);
    }
    // Native sky claim: glare, then the native disc draw, for full-viewport sky draws of 1..4 primitives.
    void skyClaim(D3DPRIMITIVETYPE t,UINT count,bool& claimed){
        if(count<=4&&celestialDiscs&&celestialEnabled()&&debugMode==0&&worldDebug==0&&!applied&&celestialDiscs->nativeClaimPossible(t,count)){D3DSURFACE_DESC desc;D3DVIEWPORT9 vp={};if(fullViewport(desc,&vp)&&NorthlightWorldDrawDomain::skyClaimPossible(worldMinDepth,worldMaxDepth,vp.MinZ,vp.MaxZ)){ /* viewport band pre-filter: no texture-identity read for a draw outside the sky band */
            skySeen=true;
            claimed=celestialDiscs->claimNativeGlare(t,count);
            if(!claimed)claimed=celestialDiscs->claimNativeDraw(t,count,true,[&](const char* map,const float* camera){return world->celestialPalette(map,camera);},false,NorthlightQuality::foreverCelestial(world->surfaceSettings()),replacesWorldSkyBackground());}}
    }
    void recoverWorldContext(){
        if(!world||world->hasContext()||menuScene)return;
        // A WMO can establish projection and depth even when its view stack
        // cannot prove the world camera. Reuse that frame's depth.
        if(projectionValid?(!terrain||!worldDepth||NorthlightWorldCamera::hasWorldPassSource()):!skySeen)return;
        D3DSURFACE_DESC desc{};
        if(!fullViewport(desc,nullptr,true)||!hdrBackTarget()||
           desc.Width!=skyProjectionWidth||desc.Height!=skyProjectionHeight)return;
        const float p[]={scaleX,scaleY,fogForward};
        if(!world->skyContext(p)||projectionValid)return;
        if(bindWorldDepth(desc)){projectionValid=terrain=true;captured=false;}
    }
    void skyObserve(HRESULT hr,D3DPRIMITIVETYPE t,UINT count){
        if(count<=4&&celestialDiscs&&celestialEnabled()&&!applied&&celestialDiscs->nativeObservePossible(hr,t,count)){D3DSURFACE_DESC desc;if(fullViewport(desc))celestialDiscs->observeNativeDraw(hr,t,count,true);}
    }
    // 0.3.193 faint blob: planned inside the guarded claim, applied around the real draw (outside
    // extensionWork, like the terrain shadow swap): texture 0 is shadowBlobs->faintTexture() for the draw and
    // the game's texture again after it. blobOriginal is the AddRef'd texture claim() handed back; a plan
    // holds it only when the faint texture exists.
    IDirect3DBaseTexture9* blobOriginal=nullptr;unsigned blobFaintDraws=0;
    void dropBlobFaint(){if(blobOriginal)blobOriginal->Release();blobOriginal=nullptr;}
    void planBlobFaint(IDirect3DBaseTexture9* original){
        if(!original)return;
        if(!shadowBlobs->faintTexture()){original->Release();return;}
        blobOriginal=original;
    }
    template<class Draw> HRESULT blobFaintDraw(bool claimed,Draw draw){
        if(!blobOriginal)return terrainShadowDraw(claimed,draw);
        IDirect3DBaseTexture9* original=blobOriginal;blobOriginal=nullptr;IDirect3DTexture9* faint=shadowBlobs->faintTexture();
        if(!faint){const HRESULT plain=terrainShadowDraw(claimed,draw);original->Release();return plain;}
        const HRESULT hr=terrainShadowDraw(claimed,[&]{
            {CpuScope swap(sampledHookTimer());ext->SetTexture(0,faint);}
            const HRESULT result=draw();
            {CpuScope swap(sampledHookTimer());ext->SetTexture(0,original);}
            ++blobFaintDraws;return result;});
        original->Release();
        return hr;
    }
    void blobFilter(UINT count,bool& claimed){
        const NorthlightShadowBlobFilter::Result verdict=blobClaim(count);
        claimed=verdict.claim==NorthlightShadowBlobFilter::Claim::Skip;
        if(verdict.claim==NorthlightShadowBlobFilter::Claim::Faint)planBlobFaint(verdict.original);
        if(claimed&&blobSignatureReports<4){++blobSignatureReports;IDirect3DVertexShader9* bvs=nullptr;IDirect3DPixelShader9* bps=nullptr;ext->GetVertexShader(&bvs);ext->GetPixelShader(&bps);auto vi=vsHashes.find(bvs);auto pi=psHashes.find(bps);logf("SHADOWBLOB draw signature vs=%016llx ps=%016llx primitives=%u",(unsigned long long)(vi==vsHashes.end()?0:vi->second),(unsigned long long)(pi==psHashes.end()?0:pi->second),count);drop(bvs);drop(bps);}
    }
    // 0.3.199 (rain): RainBlend. The game draws rain as a 2x modulate (DestColor/SrcColor, alpha only feeds the alpha test), so the streaks take the
    // background's colour. Around exactly the game's draw (a claimed draw never runs it) the blend becomes SrcAlpha/InvSrcAlpha/Add; the previous
    // values (the mirror answers the reads) come back right after. Texture stages, alpha test and Z stay the game's.
    // 0.3.199 (rain mist): armed draws only (it rains). Stage 0 bound to a mist texture -> skip (the 1:4 128x512 ARGB signature is the art
    // layer's own; the first game test skipped nothing with a 2x-modulate blend check, so any blend). Diagnostics for the WEATHER line:
    // draws with stage 0 unknown, mist bound on stages 1..3 (sample frames only), and the first 4 matches' draw states.
    bool mistDraw(UINT count){
        if(!mirrorState.textureKnown[0]){++weatherMistUnknown;return false;}
        if(!weatherDetect.isMist(mirrorState.textures[0])){
            if(gateFrame)for(unsigned st=1;st<4;++st)if(mirrorState.textureKnown[st]&&weatherDetect.isMist(mirrorState.textures[st])){++weatherMistOtherStage;break;} /* diagnostic: RenderProfile sample frames only */
            return false;
        }
        ++weatherMistSkips;weatherDetect.proveMist(mirrorState.textures[0]);
        if(weatherMistReports<4){++weatherMistReports;logf("WEATHER mist draw (skipped) applied=%d terrain=%d",int(applied),int(terrain));weatherDrawStates(count);--weatherStateReports;}
        return true;
    }
    // Tideglass uses the screen-size rain coverage mask to retain native streaks over liquid.
    // Eligible only in a terrain frame before the effects, at the effect size.
    // 0.3.202 (rain mask MRT): the mask is written by the SAME game draw through render target 1 (rainMrtPS writes oC1 = (1,1,1,streak alpha), RT1 colour-masked to
    // red, so RainBlend's SRCALPHA/INVSRCALPHA lays the streaks over each other in red; the blend state is the game's own, so RT0 keeps RainBlend's colour AND alpha:
    // a separate alpha blend would change RT0's alpha, which the game's glow reads), RT1 stays bound across consecutive rain draws (rainMrtUnbind runs before anything else that draws, clears, copies or
    // changes targets), so a frame costs a few pass breaks instead of two per rain draw and one per world draw. Objects drawn over the rain later are cut out by one
    // full-screen pass (rainMaskPrepare): rainDepth, the depth at the frame's first mask draw (rain writes no depth), against the final depth. MSAA scenes draw into a
    // multisampled mask target matching the game's RT/depth (D3D9 wants them to share type and quality), resolved once into the texture before the composite.
    // 0.3.214 (water MRT): render target 1 has two owners, never at once: the rain mask (above) and the water mask (water_renderer.h beginMrt). One unbind serves both.
    void rainMrtUnbind(){
        bool done=false;if(water&&water->isMrtBound()){water->unbindMrt();done=true;}
        if(rainColorBound){ext->SetRenderTarget(2,nullptr);rainColorBound=false;}
        if(rainMrtBound){if(!done)ext->SetRenderTarget(1,nullptr);rainMrtBound=false;}
    }
    bool rainMaskEligible(){
        IDirect3DSurface9* rt=nullptr;IDirect3DSurface9* ds=nullptr;bool ok=false;D3DSURFACE_DESC rd={},dd={};
        if(SUCCEEDED(ext->GetRenderTarget(0,&rt))&&rt){rt->GetDesc(&rd);ok=rd.Width==width&&rd.Height==height;dd.MultiSampleType=rd.MultiSampleType;dd.MultiSampleQuality=rd.MultiSampleQuality; /* no depth bound: the RT's own values */
            if(ok&&SUCCEEDED(ext->GetDepthStencilSurface(&ds))&&ds){ds->GetDesc(&dd);ok=dd.MultiSampleType==rd.MultiSampleType&&dd.MultiSampleQuality==rd.MultiSampleQuality;}
            if(ok){rainMaskWantType=rd.MultiSampleType;rainMaskWantQuality=rd.MultiSampleQuality;}}
        if(!ok&&!rainMaskMismatchLogged){rainMaskMismatchLogged=true;logf("WEATHER rain mask skipped: render target %ux%u ms=%u depthMs=%u, effects %ux%u",rd.Width,rd.Height,unsigned(rd.MultiSampleType),unsigned(dd.MultiSampleType),width,height);}
        drop(ds);drop(rt);return ok;
    }
    // Once per device: two render targets, independent write masks, separate alpha blend and ps_2_0; else the mask stays off.
    void rainMaskCaps(){
        rainCapsChecked=true;D3DCAPS9 caps={};const bool got=SUCCEEDED(ext->GetDeviceCaps(&caps));
        rainCapsOk=got&&caps.NumSimultaneousRTs>=2&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS)&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING)&&caps.PixelShaderVersion>=D3DPS_VERSION(2,0); /* RT1 is blended (MAX alpha) */
        rainColorCapable=rainCapsOk&&caps.NumSimultaneousRTs>=3&&caps.PixelShaderVersion>=D3DPS_VERSION(3,0);
        if(!rainCapsOk)logf("WEATHER rain mask disabled: caps got=%d simultaneousRTs=%lu independentWriteMasks=%d mrtBlending=%d pixelShader=0x%08lx",int(got),(unsigned long)caps.NumSimultaneousRTs,int((caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS)!=0),int((caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTPOSTPIXELSHADERBLENDING)!=0),(unsigned long)caps.PixelShaderVersion);
    }
    bool rainMaskCreate(){
        HRESULT hr=ext->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&rainMask,nullptr);
        if(SUCCEEDED(hr))hr=rainMask->GetSurfaceLevel(0,&rainMaskSurface);
        if(SUCCEEDED(hr)&&rainMaskWantType!=D3DMULTISAMPLE_NONE)hr=ext->CreateRenderTarget(width,height,D3DFMT_A8R8G8B8,rainMaskWantType,rainMaskWantQuality,FALSE,&rainMaskMS,nullptr); /* the multisampled twin the draws go to */
        if(FAILED(hr)){drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);rainMaskFailed=true;logf("WEATHER rain mask disabled (%ux%u A8R8G8B8 target ms=%u) HRESULT=0x%08lx",width,height,unsigned(rainMaskWantType),(unsigned long)hr);return false;}
        rainMaskMsType=rainMaskWantType;rainMaskMsQuality=rainMaskWantQuality;
        if(!rainDepth)hr=ext->CreateTexture(width,height,1,depthSnapshotUsage(),depthSnapshotFormat,D3DPOOL_DEFAULT,&rainDepth,nullptr); /* 0.3.202 (rain mask MRT): the depth snapshot */
        if(SUCCEEDED(hr)&&!rainMrtPS)hr=ext->CreatePixelShader(kRainMaskMrtShader,&rainMrtPS);
        if(SUCCEEDED(hr)&&!rainScrubPS)hr=ext->CreatePixelShader(kRainScrubShader,&rainScrubPS);
        if(FAILED(hr)){drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);drop(rainDepth);drop(rainMrtPS);drop(rainScrubPS);rainMaskFailed=true;logf("WEATHER rain mask disabled (rain depth snapshot / mask shaders %ux%u) HRESULT=0x%08lx",width,height,(unsigned long)hr);return false;}
        return true;
    }
    void releaseRainColor(){
        drop(rainColorMS);drop(rainColorSurface);drop(rainColor);
        drop(rainForegroundSurface);drop(rainForeground);
        rainColorCurrent=false;
    }
    bool ensureRainColor(){
        if(rainColorSurface)return true;
        HRESULT hr=ext->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&rainColor,nullptr);
        if(SUCCEEDED(hr))hr=rainColor->GetSurfaceLevel(0,&rainColorSurface);
        if(SUCCEEDED(hr)&&rainMaskWantType!=D3DMULTISAMPLE_NONE)
            hr=ext->CreateRenderTarget(width,height,D3DFMT_A8R8G8B8,rainMaskWantType,rainMaskWantQuality,FALSE,&rainColorMS,nullptr);
        if(SUCCEEDED(hr)&&!rainColorPS)hr=ext->CreatePixelShader(kRainColorMrtShader,&rainColorPS);
        if(FAILED(hr)){releaseRainColor();rainColorCapable=false;return false;}
        return true;
    }
    // The mask target is cleared with RT0 swapped away (the fallback when ColorFill is refused); the game's target, viewport and scissor come back.
    bool rainMaskClearSwap(IDirect3DSurface9* maskTarget){
        IDirect3DSurface9* gameRT=nullptr;D3DVIEWPORT9 vp={};RECT scissor={};DWORD scissorOn=0;
        if(FAILED(ext->GetRenderTarget(0,&gameRT))||!gameRT||FAILED(ext->GetViewport(&vp))){drop(gameRT);return false;}
        bool cleared=false;
        const bool scissorKnown=SUCCEEDED(ext->GetScissorRect(&scissor)); /* SetRenderTarget(0) resets the scissor rect too, and the mirror does not hold it */
        const bool scissorStateKnown=SUCCEEDED(ext->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissorOn));
        if(SUCCEEDED(ext->SetRenderTarget(0,maskTarget))){
            ext->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);cleared=SUCCEEDED(ext->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));if(scissorStateKnown)ext->SetRenderState(D3DRS_SCISSORTESTENABLE,scissorOn); /* the whole target: SetRenderTarget reset the viewport to it */
            ext->SetRenderTarget(0,gameRT);}
        ext->SetViewport(&vp);if(scissorKnown)ext->SetScissorRect(&scissor);drop(gameRT);
        return cleared;
    }
    // The frame's first mask draw: depth snapshot (the RESZ copy, one pass break), then the mask target cleared (ColorFill first: no target swap), before RT1 is bound.
    // False: no mask this frame (rainDepthOk stays false; the later rain draws skip with reason 32).
    bool rainMaskStart(IDirect3DSurface9* maskTarget){
        rainMaskCleared=true;rainDepthOk=rainColorCurrent=false;
        IDirect3DSurface9* bound=nullptr;const bool peeked=ext->peekDepthStencilSurface(bound);
        if(!peeked){bound=nullptr;if(FAILED(ext->GetDepthStencilSurface(&bound)))bound=nullptr;}
        const bool sameDepth=bound&&bound==worldDepth;if(!peeked)drop(bound);
        if(!sameDepth)return false; /* the snapshot is of the terrain depth; a rain draw into another depth buffer is not ours */
        bool snapped=false;{ExtensionDevice::RawScope raw(*ext);snapped=resolveDepthInto(rainDepth,false);}
        /* The snapshot (failed or not) ends with a state-block Apply, which forgets the mirror's stage-0 texture; the game does not set the rain texture again for its next
           rain draws, so without this read only the first rain draw of the frame matched (as at the 0.3.199 rain boundary): the rest lost RainBlend and the
           mask, and the weather intensity, which drives the rain fog, fell to one draw's worth. The read goes to the device and the mirror learns it back. */
        {IDirect3DBaseTexture9* stage0=nullptr;if(SUCCEEDED(ext->GetTexture(0,&stage0)))drop(stage0);}
        if(!snapped)return false;
        if(FAILED(ext->ColorFill(maskTarget,nullptr,0))&&!rainMaskClearSwap(maskTarget))return false;
        rainDepthOk=true;
        if(rainColorCapable&&ensureRainColor()){
            auto* colorTarget=rainColorMS?rainColorMS:rainColorSurface;
            rainColorCurrent=SUCCEEDED(ext->ColorFill(colorTarget,nullptr,0))||rainMaskClearSwap(colorTarget);
        }
        return true;
    }
    // Everything that makes a rain draw eligible for the mask, else a reason mask (bit 1: target/size/MSAA, 2: caps, 4: game vertex shader, 8: game pixel shader, 16: stage setup,
    // 32: depth snapshot, 64: resources or RT1): the draw is then made as it is. True: RT1 holds the mask target, rainMrtPS and the MRT states are set (rainMrtEnd undoes them).
    bool rainMrtBegin(){
        if(applied||!terrain||!enabled||failed||!world||rainMaskFailed||!width||!height){rainMrtUnbind();return false;}
        if(!rainMaskFrame){rainMaskFrame=true;rainMaskOk=rainMaskEligible();}
        if(!rainCapsChecked)rainMaskCaps();
        unsigned why=0;bool vsBound=false,psBound=false;unsigned vsModel=0;DWORD spec=0;
        DWORD st[9]={~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u}; /* color op/arg1/arg2, alpha op/arg1/arg2, stage 1 color op, texcoord index, texture transform */
        if(!rainMaskOk)why|=1;
        if(!rainCapsOk)why|=2;
        if(!why){
            IDirect3DVertexShader9* v=nullptr;IDirect3DPixelShader9* p=nullptr;
            const bool borrowed=ext->peekVertexShader(v);if(!borrowed&&FAILED(ext->GetVertexShader(&v)))v=nullptr;
            if(v){vsBound=true;auto it=vsMajor.find(v);vsModel=it==vsMajor.end()?0:it->second;}if(!borrowed)drop(v);
            if(ext->peekPixelShader(p))psBound=true;else{if(SUCCEEDED(ext->GetPixelShader(&p))&&p)psBound=true;drop(p);}
            if(vsBound&&(vsModel<1||vsModel>2))why|=4; /* vs_1_x/vs_2_x write the fixed oD0/oT0/oFog the ps_2_0 reads (the game's rain has one); vs_3_0 needs a ps_3_0 */
            if(psBound)why|=8;
            if(!why){ /* stage 0 MODULATE texture x diffuse (colour and alpha), nothing on stage 1, no texture transform, no specular: what rainMrtPS reproduces */
                static const struct{DWORD stage;D3DTEXTURESTAGESTATETYPE type;} reads[9]={{0,D3DTSS_COLOROP},{0,D3DTSS_COLORARG1},{0,D3DTSS_COLORARG2},{0,D3DTSS_ALPHAOP},{0,D3DTSS_ALPHAARG1},{0,D3DTSS_ALPHAARG2},{1,D3DTSS_COLOROP},{0,D3DTSS_TEXCOORDINDEX},{0,D3DTSS_TEXTURETRANSFORMFLAGS}};
                bool known=SUCCEEDED(ext->GetRenderState(D3DRS_SPECULARENABLE,&spec));
                for(int i=0;i<9;++i)known=SUCCEEDED(ext->GetTextureStageState(reads[i].stage,reads[i].type,&st[i]))&&known;
                const bool arg2=(st[2]==D3DTA_DIFFUSE||st[2]==D3DTA_CURRENT),alphaArg2=(st[5]==D3DTA_DIFFUSE||st[5]==D3DTA_CURRENT);
                if(!(known&&st[0]==D3DTOP_MODULATE&&st[1]==D3DTA_TEXTURE&&arg2&&st[3]==D3DTOP_MODULATE&&st[4]==D3DTA_TEXTURE&&alphaArg2&&st[6]==D3DTOP_DISABLE&&st[7]==0&&st[8]==D3DTTFF_DISABLE&&spec==FALSE))why|=16;
            }
        }
        IDirect3DSurface9* maskTarget=nullptr;
        if(!why){
            if(rainMaskSurface&&(rainMaskMsType!=rainMaskWantType||rainMaskMsQuality!=rainMaskWantQuality)){rainMrtUnbind();drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);releaseRainColor();} /* the game's MSAA changed without a release */
            if(!rainMaskSurface&&!rainMaskCreate())why|=64;
            else{
                maskTarget=rainMaskMS?rainMaskMS:rainMaskSurface;
                if(!rainMaskCleared&&!rainMaskStart(maskTarget))why|=32;
                else if(!rainDepthOk)why|=32;
                else if(!rainMrtBound){
                    if(FAILED(ext->SetRenderTarget(1,maskTarget)))why|=64;
                    else{
                        rainMrtBound=true;++rainMrtRuns;
                        if(rainColorCurrent){
                            IDirect3DSurface9* existing=nullptr;
                            ext->GetRenderTarget(2,&existing);
                            rainColorBound=!existing&&SUCCEEDED(ext->SetRenderTarget(2,rainColorMS?rainColorMS:rainColorSurface));
                            drop(existing);
                            rainColorCurrent=rainColorBound;
                        }
                    }
                }
            }
        }
        if(why){
            rainMrtUnbind();rainColorCurrent=false;++rainMaskSkips;
            if(!rainSkipLogged){rainSkipLogged=true;logf("WEATHER rain mask skip: reason=%u vs=%d vsModel=%u ps=%d stage0 color=%ld(%ld,%ld) alpha=%ld(%ld,%ld) stage1 color=%ld texcoord=%ld texTransform=%ld specular=%lu",why,int(vsBound),vsModel,int(psBound),long(st[0]),long(st[1]),long(st[2]),long(st[3]),long(st[4]),long(st[5]),long(st[6]),long(st[7]),long(st[8]),(unsigned long)spec);}
            return false;
        }
        /* Keep the game's color and alpha blend on RT0. The extra targets capture coverage and premultiplied rain color. */
        static const D3DRENDERSTATETYPE types[]={D3DRS_COLORWRITEENABLE1,D3DRS_COLORWRITEENABLE2};
        static const DWORD want[]={D3DCOLORWRITEENABLE_RED,D3DCOLORWRITEENABLE_RED|D3DCOLORWRITEENABLE_GREEN|D3DCOLORWRITEENABLE_BLUE};
        for(unsigned i=0;i<1u+unsigned(rainColorBound);++i){
            rainMrtPrevKnown[i]=SUCCEEDED(ext->GetRenderState(types[i],&rainMrtPrev[i]));
            ext->SetRenderState(types[i],want[i]);
        }
        ext->SetPixelShader(rainColorBound?rainColorPS:rainMrtPS);
        return true;
    }
    void rainMrtEnd(){
        static const D3DRENDERSTATETYPE types[]={D3DRS_COLORWRITEENABLE1,D3DRS_COLORWRITEENABLE2};
        for(unsigned i=0;i<1u+unsigned(rainColorBound);++i)
            if(rainMrtPrevKnown[i])ext->SetRenderState(types[i],rainMrtPrev[i]);
        ext->SetPixelShader(nullptr); /* eligibility: the game had no pixel shader bound (its vertex shader, if any, stays) */
    }
    // The rain draw: when eligible the same single game draw writes the mask through RT1; otherwise as it was (RT1 unbound first: a pixel shader that does not write oC1 must not meet it).
    template<class Draw> HRESULT rainMrtDraw(Draw draw){
        bool masked=false;
        extensionWork("rain mask",[&]{masked=rainMrtBegin();});
        if(!masked){rainMrtUnbind();return draw();}
        const HRESULT hr=draw();
        extensionWork("rain mask",[&]{rainMrtEnd();});
        if(SUCCEEDED(hr)){rainMaskDrawn=true;++rainMaskDraws;}
        return hr;
    }
    // renderEffects: the mask for this frame's composite, or nullptr. Resolves the MSAA twin, then one full-screen pass over the texture: pixels whose depth differs from rainDepth
    // (something was drawn over the rain) get alpha 0, the rest are discarded. Its own SavedState; effectState() sets the common pass state.
    IDirect3DTexture9* rainMaskPrepare(NorthlightLightingCapture::Capture* audit=nullptr){
        rainMrtUnbind();
        if(!rainMaskDrawn||!rainDepthOk||!rainMask||!rainMaskSurface||!rainDepth||!rainScrubPS||!depthTex){
            if(audit)audit->bindingSkip("RainScrub",rainMaskDrawn?"inputs-unavailable":"no-rain-mask-draw");
            return nullptr;
        }
        if(rainMaskMS){const HRESULT rh=ext->StretchRect(rainMaskMS,nullptr,rainMaskSurface,nullptr,D3DTEXF_NONE);if(FAILED(rh)){rainMaskResolveHr=rh;if(audit)audit->bindingSkip("RainScrub","resolve-failed");return nullptr;}} /* averages the AA coverage samples */
        SavedState scrub(ext,&stateBlocks);
        if(!scrub.ok){if(audit)audit->bindingSkip("RainScrub","state-unavailable");return nullptr;}
        effectState();
        HRESULT hr=ext->SetRenderTarget(0,rainMaskSurface);
        if(SUCCEEDED(hr)){
            ext->SetTexture(0,depthTex);ext->SetTexture(1,rainDepth);
            for(DWORD s=0;s<2;++s){ext->SetSamplerState(s,D3DSAMP_MINFILTER,D3DTEXF_POINT);ext->SetSamplerState(s,D3DSAMP_MAGFILTER,D3DTEXF_POINT);ext->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);} /* both depths exact, texel for texel */
            ext->SetPixelShader(rainScrubPS);ext->SetRenderState(D3DRS_COLORWRITEENABLE,D3DCOLORWRITEENABLE_RED);
            hr=quad(width,height);
            if(audit)audit->bindings("RainScrub",3u,hr);
        }else if(audit){
            audit->bindingSkip("RainScrub","target-unavailable");
        }
        if(FAILED(hr)){rainMaskResolveHr=hr;return nullptr;}
        return rainMask;
    }
    IDirect3DTexture9* resolveRainColor(IDirect3DTexture9* mask){
        if(!mask||!rainColorCurrent)return nullptr;
        if(rainColorMS&&FAILED(ext->StretchRect(rainColorMS,nullptr,rainColorSurface,nullptr,D3DTEXF_NONE)))return nullptr;
        return rainColor;
    }
    IDirect3DTexture9* packRainForeground(IDirect3DTexture9* mask,IDirect3DTexture9* color,IDirect3DTexture9* underlay,
                                          IDirect3DTexture9* coverage,bool hasEmission,bool hdrMode){
        if(!mask||!color)return nullptr;
        if(!rainForegroundPS&&FAILED(ext->CreatePixelShader(kRainForegroundShader,&rainForegroundPS)))return nullptr;
        if(!rainForegroundSurface){
            if(FAILED(ext->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&rainForeground,nullptr))||
               FAILED(rainForeground->GetSurfaceLevel(0,&rainForegroundSurface))){
                drop(rainForeground);return nullptr;
            }
        }
        SavedState state(ext,&stateBlocks);
        if(!state.ok)return nullptr;
        effectState();
        if(FAILED(ext->SetRenderTarget(0,rainForegroundSurface)))return nullptr;
        ext->SetTexture(0,underlay);ext->SetTexture(1,mask);ext->SetTexture(2,color);ext->SetTexture(3,coverage);
        for(DWORD slot=0;slot<4;++slot){
            ext->SetSamplerState(slot,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
            ext->SetSamplerState(slot,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
            ext->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_POINT);
            ext->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            ext->SetSamplerState(slot,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
            ext->SetSamplerState(slot,D3DSAMP_SRGBTEXTURE,FALSE);
        }
        const float info[]={coverage&&!hasEmission?1.f:0.f,coverage&&hasEmission?1.f:0.f,hdrMode?1.f:0.f,0};
        ext->SetPixelShaderConstantF(0,info,1);
        if(FAILED(ext->SetPixelShader(rainForegroundPS))||FAILED(quad(width,height)))return nullptr;
        if(sampled())logf("RAIN FOREGROUND frame=%u hdr=%u nativeForegroundRgb=%u",frame,unsigned(hdrMode),unsigned(hasEmission));
        return rainForeground;
    }
    template<class Draw> HRESULT rainBlendDraw(bool rain,bool claimed,Draw draw){
        if(!rain)return blobFaintDraw(claimed,draw);
        return blobFaintDraw(claimed,[&]{
            static const D3DRENDERSTATETYPE types[4]={D3DRS_ALPHABLENDENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP};
            static const DWORD want[4]={TRUE,D3DBLEND_SRCALPHA,D3DBLEND_INVSRCALPHA,D3DBLENDOP_ADD};
            DWORD prev[4]={};bool changed[4]={};
            for(int i=0;i<4;++i)if(SUCCEEDED(ext->GetRenderState(types[i],&prev[i]))&&prev[i]!=want[i]){changed[i]=true;ext->SetRenderState(types[i],want[i]);}
            /* 0.3.202 (rain mask MRT): the one game draw also writes the mask (rainMrtDraw); the draw lambdas are pure ext->Draw* calls (also in the command-stream replay) */
            const HRESULT hr=rainMrtDraw(draw);
            for(int i=0;i<4;++i)if(changed[i])ext->SetRenderState(types[i],prev[i]);
            return hr;});
    }
    // One game draw: capture, the native sky and blob claims, the real draw (outside every extension
    // region, so a fault keeps the game's call) and the sky observation. The capture and its order are
    // prepareDraw's in both paths. Gates on: capture and claims share one region (a fault in either
    // skipped the rest before too, via extensionFault), the sky work runs only for count<=4 while the
    // frame's sky gate is open, the blob test only while its gate is; the observation follows the draw,
    // so it keeps a region of its own. Gates off: the 0.3.184 regions one by one.
    NorthlightParticleCapture::Capture particleCapture;bool particleOn=false;
    NorthlightNativeSkyFlash skyFlash;
    template<class Draw> bool captureSkyFlash(bool skyboxMaterial,Draw draw){
        if(!particleOn||applied||failed)return false;
        if(!skyboxMaterial){
            if(!mirrorState.viewportKnown||
               NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,mirrorState.viewport.MinZ,
                   mirrorState.viewport.MaxZ)!=NorthlightWorldDrawDomain::Band::Sky)return false;
            IDirect3DBaseTexture9* texture=nullptr;
            NorthlightDrawSnapshot::Ref<IDirect3DBaseTexture9> owned;
            if(!ext->peekTexture(0,texture)){
                if(FAILED(ext->GetTexture(0,owned.out())))return false;
                texture=owned.p;
            }
            NorthlightParticleTextures::View mip;
            if(!texture||!NorthlightParticleTextures::cache().lookup(texture,mip)||
               !(particleCapture.emission(mip)&NorthlightEmission::SkyLightning))return false;
        }
        bool replayed=false;
        extensionWork("native sky flash",[&]{
            ExtensionDevice::RawScope raw(*ext);
            DWORD blend=0,operation=0,destination=0;
            D3DSURFACE_DESC scene{};
            if(!fullViewport(scene,nullptr,true)||
               FAILED(ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||!blend||
               FAILED(ext->GetRenderState(D3DRS_BLENDOP,&operation))||operation!=D3DBLENDOP_ADD||
               FAILED(ext->GetRenderState(D3DRS_DESTBLEND,&destination))||
               !NorthlightParticleDraw::destinationBlend(destination))return;
            replayed=skyFlash.replay(ext,stateBlocks,frame,draw);
            if(replayed&&diagnostics())logf("SKY_FLASH_DRAW frame=%u skyboxIdentity=%u",frame,unsigned(skyboxMaterial));
        });
        return replayed;
    }
    void publishSkyFlash(){
        if(!particleOn)return;
        float inverse[16],camera[3],projection[3];
        const bool context=world->particleContext(inverse,camera,projection);
        NorthlightParticleLights::Sample sample;
        unsigned sampledFrame=0;
        if(skyFlash.collect(ext,frame,context?projection:nullptr,sample,sampledFrame)){
            world->particleFrame().observeSky(sample);
            if(diagnostics())logf("SKY_POINT frame=%u nativeFrame=%u ray=%.4f,%.4f,%.4f emission=%.4f,%.4f,%.4f",
                frame,sampledFrame,sample.position[0],sample.position[1],sample.position[2],
                sample.rgb[0],sample.rgb[1],sample.rgb[2]);
        }
    }
    struct ParticleRouteStats {unsigned draws=0,entered=0,shaderClassifications=0,budgetRejected=0;} particleRouteStats;
    bool mayPrepareParticleDraw(D3DPRIMITIVETYPE topology,UINT primitives,bool skipped){
        if(!particleOn||skipped||applied||!enabled||failed||!world||!NorthlightParticleDraw::supported(topology,primitives))return false;
        const bool routed=particleCapture.route(mirrorState,gateFrame?&particleRouteStats.shaderClassifications:nullptr);
        const bool budgetRejected=routed&&world->particleProbeBudgetSpent()&&
            !particleCapture.mayEmit(mirrorState,NorthlightEmission::Lightning|NorthlightEmission::SkyLightning);
        if(gateFrame){++particleRouteStats.draws;particleRouteStats.entered+=routed&&!budgetRejected;particleRouteStats.budgetRejected+=budgetRejected;}
        return routed&&!budgetRejected;
    }
    NorthlightParticleCapture::Prepared prepareParticleDraw(bool skipped){
        NorthlightParticleCapture::Prepared out;
        if(!particleOn||skipped||applied||!enabled||failed||!world)return out;
        NorthlightDrawSnapshot::Ref<IDirect3DVertexShader9> ownedVS;NorthlightDrawSnapshot::Ref<IDirect3DPixelShader9> ownedPS;
        IDirect3DVertexShader9* vs=nullptr;
        if(!ext->peekVertexShader(vs)){if(FAILED(ext->GetVertexShader(ownedVS.out())))return out;vs=ownedVS.p;}
        if(vs&&!particleCapture.known(vs))return out;
        DWORD blend=0,destination=0;if(FAILED(ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||!blend||
            FAILED(ext->GetRenderState(D3DRS_DESTBLEND,&destination))||!NorthlightParticleDraw::destinationBlend(destination))return out;
        // Ordinary alpha blends need a catalogued emitter. A decoded, known
        // shader pair can fail that proof before the viewport and camera work.
        if(destination!=D3DBLEND_ONE&&!particleCapture.mayEmit(mirrorState,~0u))return out;
        D3DVIEWPORT9 viewport{};DWORD depth=0;
        if(FAILED(ext->GetViewport(&viewport))||FAILED(ext->GetRenderState(D3DRS_ZENABLE,&depth)))return out;
        const bool sky=NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ)==NorthlightWorldDrawDomain::Band::Sky;
        if(sky){D3DSURFACE_DESC desc{};if(!fullViewport(desc,nullptr,true))return out;}
        else if(!nameMaskFullViewport(viewport))return out;
        float inverse[16],camera[3],projection[3];
        if(sky){
            // Sky is drawn before the current world camera is recovered. Keep
            // its measured view-space direction; project it only after recovery.
            if(!vs)return out;float q[16];if(FAILED(ext->GetVertexShaderConstantF(2,q,4)))return out;
            std::fill(inverse,inverse+16,0.f);for(unsigned i=0;i<4;++i)inverse[i*5]=1;
            std::fill(camera,camera+3,0.f);projection[0]=q[0];projection[1]=q[5];projection[2]=q[14];
        }else if(!worldDepth||!NorthlightWorldDrawDomain::accepts(projectionValid,depth!=0,worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ)||
            !worldDepthBound()||!world->particleContext(inverse,camera,projection))return out;
        IDirect3DPixelShader9* ps=nullptr;
        if(!ext->peekPixelShader(ps)){if(FAILED(ext->GetPixelShader(ownedPS.out())))return out;ps=ownedPS.p;}
        return particleCapture.prepare(ext,vs,ps,spellArgs,inverse,camera,projection,world->particleFrame(),sky);
    }
    void submitParticleDraw(const NorthlightParticleCapture::Prepared& prepared,bool accepted,bool deferred){
        if(prepared.count&&particleOn&&world)NorthlightParticleCapture::Capture::submit(prepared,accepted,deferred,world->particleFrame());
    }
    NorthlightSkyComposition::Capture skyLayers;
    unsigned skyBackgroundFrame=~0u;
    bool replacesWorldSkyBackground()const{return skyLayers.ready(frame)&&!world->isMenu()&&world->celestialSkyPalette();}
    void composeSkyBackground(bool beforeEmitter=false){
        if(skyBackgroundFrame==frame||!celestialDiscs||!celestialEnabled()||applied||debugMode||worldDebug)return;
        const bool menu=menuScene&&world->isMenu()&&world->hasContext();
        auto* layers=skyLayers.texture(frame);if(!layers&&!menu)return;
        D3DSURFACE_DESC desc{};D3DVIEWPORT9 vp{};
        if(!fullViewport(desc,&vp,true)||!hdrBackTarget()||
           (!beforeEmitter&&NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,vp.MinZ,vp.MaxZ)==NorthlightWorldDrawDomain::Band::Sky))return;
        // Close the sky before the first native foreground draw. Never replace
        // its background underneath names, particles or native scene grading.
        // Menu backdrops can draw last without depth writes (Death Knight ice).
        // Seed their sky here, using hardware MSAA depth, before that artwork.
        skyBackgroundFrame=frame;
        std::optional<NorthlightLightingCapture::Capture> audit;
        if(const auto* directory=frameParity.auditDirectory(frame))
            audit.emplace(ext,*directory,frame,frame,frame,desc.Width,desc.Height,"frame-parity-sky");
        bool observed=false;
        auto report=[&](const char* result){
            if(sampled())logf("SKY_BACKGROUND frame=%u draw=%u worldContext=%u result=%s",frame,drawCalls,unsigned(world->hasContext()),result);
            if(audit){if(!observed)audit->bindingSkip("CelestialSkyPS",result);audit->finish(true);}
        };
        const auto* palette=world->celestialSkyPalette();
        if(!palette){report("palette");return;}
        float view[16],p[3];
        if(!world->skyBackgroundContext(view,p)){report("camera");return;}
        if(!resources(desc.Width,desc.Height,desc.Format,true)){report("resources");return;}
        ExtensionDevice::RawScope raw(*ext);SavedState saved(ext,&stateBlocks);if(!saved.ok){report("state");return;}
        if(FAILED(ext->StretchRect(saved.targets[0],nullptr,sceneSurface.get(),nullptr,D3DTEXF_NONE))){report("copy");return;}
        struct AuditContext{NorthlightLightingCapture::Capture* capture;bool& observed;} auditContext{audit?&*audit:nullptr,observed};
        const auto record=+[](void* context,HRESULT draw){
            auto& state=*static_cast<AuditContext*>(context);
            state.capture->bindings("CelestialSkyPS",0x43u,draw,nullptr,true);state.observed=true;
        };
        const bool drawn=celestialDiscs->renderSkyBackground(saved.targets[0],scene.get(),nullptr,layers,width,height,p,view,palette->color,menu,
               audit?record:nullptr,&auditContext,true);
        if(drawn&&!menu)world->recordSkyBackground(*palette);
        report(drawn?"drawn":"draw-failed");
    }
    NorthlightAuroraNative::DiagnosticCapture auroraDiagnostic;
    NorthlightAuroraNative::Registry auroraSources;
    NorthlightAuroraNative::Renderer auroraRenderer;
    NorthlightAurora::Style auroraStyle;
    NorthlightAuroraSource::RGB auroraDrawScale{};
    float auroraDrawIntensity=1;
    bool auroraDrawProven=false,auroraCameraValid=false,hdrStarDraw=false;
    unsigned auroraFrame=~0u,auroraNativeDraws=0,auroraHdrDraws=0;DWORD auroraCaptureAt=0;
    float auroraInverse[16]{};std::string auroraMap;
    static bool auroraSky(const char* map,const NorthlightWorldCamera::Camera& camera,float& day,std::uint64_t& selection){
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX) && !defined(NORTHLIGHT_REPLAY_STAND)
        NorthlightX64World::SkySelection sky{};
        if(std::strcmp(map,"Northrend")||!NorthlightX64World::readSkySelection(camera.camera,sky))return false;
        day=sky.dayFraction;
        selection=sky.identity;
#else
        (void)camera;
        NorthlightCelestial::Snapshot sky{};
        if(!NorthlightCelestial::skyboxVerified()||!NorthlightCelestial::readSnapshot(NorthlightWorldContext::readSelf,sky))return false;
        day=sky.dayFraction;
        // The native alpha in each observation carries the changing blend.
        selection=14695981039346656037ull;
        const auto mix=[&](std::uint32_t value){selection=(selection^value)*1099511628211ull;};
        for(auto c=map;*c;++c)mix(static_cast<unsigned char>(*c));
        mix(NorthlightCelestial::skyboxActive(sky.skybox,sky.skyboxWeight)&&sky.skyboxWeight>0?sky.skybox:0);
        for(unsigned i=0;i<3;++i){
            mix(NorthlightCelestial::skyboxActive(sky.blendSkybox[i],sky.blendWeight[i])&&sky.blendWeight[i]>0?sky.blendSkybox[i]:0);
            mix(sky.blendFlags[i]);
        }
#endif
        return true;
    }
    void auroraBegin(){
        if(auroraFrame==frame)return;auroraFrame=frame;auroraStyle={};auroraCameraValid=false;
        char map[64]{};NorthlightWorldCamera::Camera camera;float day=0;std::uint64_t selection=0;
        if(world&&NorthlightWorldCamera::readSkyPhase(map,1.f,camera)&&auroraSky(map,camera,day,selection)){
            auroraMap=map;std::copy(camera.inverseView,camera.inverseView+16,auroraInverse);auroraCameraValid=true;
            auroraStyle=NorthlightAurora::style(map,world->auroraStrength(),true,day,NorthlightQuality::foreverCelestial(world->surfaceSettings()));
            const DWORD now=GetTickCount();const bool collect=auroraStyle.enabled&&DWORD(now-auroraCaptureAt)>=125;
            if(collect)auroraCaptureAt=now;
            auroraSources.begin(frame,selection,collect);
            auto source=auroraSources.source(auroraStyle);
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX) && !defined(NORTHLIGHT_REPLAY_STAND)
            if(diagnostics()&&frame%120==0)
                logf("AURORA x64 sky frame=%u clock=%.5f gain=%.3f intensity=%.3f source=%u",frame,day,
                     auroraStyle.gain,auroraStyle.intensity,unsigned(bool(source)));
#endif
            world->setAuroraSource(std::move(source),auroraMap);
        }else{
            auroraSources.begin(frame,0,false);if(world)world->setAuroraSource({},{});
        }
    }
    void auroraObserve(){
        // The visible pass requires a proven asset batch. Only the light field
        // needs a complete family from the asynchronous geometry collector.
        float identity[16]{};for(unsigned i=0;i<4;++i)identity[i*5]=1;
        NorthlightAuroraNative::Packet packet;
        const bool geometry=auroraCameraValid&&auroraSources.collecting();
        if(!NorthlightAuroraNative::Reader::read(ext,spellArgs,geometry?auroraInverse:identity,packet,geometry)||
           packet.assetBatch==~0u||!auroraRenderer.prepare(ext))return;
        auroraDrawProven=true;
        const auto display=NorthlightAuroraSource::display(auroraStyle);
        auroraDrawIntensity=display.intensity;
        auroraDrawScale=display.emission;
        if(geometry){const auto group=packet.drawGroup;auroraSources.observe(group,std::move(packet));}
    }
    template<class Draw> HRESULT auroraNativeDraw(Draw submit){
        if(auroraDrawProven&&!hdrSkyReplaying){HRESULT hr=E_FAIL;
            const bool residual=hdr.active&&hdrSkyValid&&!hdrSkyRejected;
            const auto extra=residual?NorthlightAuroraSource::RGB{}:auroraDrawScale;
            if(auroraRenderer.draw(ext,false,extra,submit,hr,0,auroraDrawIntensity,residual)){++auroraNativeDraws;return hr;}}
        return submit();
    }
    NorthlightSkyPlanet::Draw skyPlanet;
#ifndef NORTHLIGHT_NATIVE_GX
    void prepareSkyPlanet(){
        if(!world||!world->surfaceSettings().celestialStyle)return;
        char map[64]{};float camera[3]{};
        if(!NorthlightWorldContext::readMapAndCamera(map,camera)||std::strcmp(map,"Expansion01"))return;
        ExtensionDevice::RawScope raw(*ext);
        skyPlanet.prepare(ext,spellArgs,NorthlightForeverSky::planetScale());
    }
#endif
    template<class Draw> HRESULT skyPlanetNativeDraw(Draw draw){
        if(!skyPlanet.ready())return draw();
        ExtensionDevice::RawScope raw(*ext);return skyPlanet.submit(ext,draw);
    }
    struct SkyTexture {std::uint64_t hash=0;unsigned format=0,width=0,height=0;};
    std::unordered_map<IDirect3DBaseTexture9*,SkyTexture> skyTextures;
    std::unordered_map<IDirect3DBaseTexture9*,std::uint64_t> questTextures;
    enum class QuestTone { Native, GrayBody, GrayGlow };
    std::unordered_map<std::uint64_t,NorthlightDrawSnapshot::Ref<IDirect3DPixelShader9>> questToneShaders[2];
    QuestTone questTone=QuestTone::Native;
    unsigned questTextureGeneration=~0u;
    unsigned artCacheHits=0,artDriverReads=0,artVerified=0,artMismatches=0;
    SkyMipHash::Result artMip(IDirect3DTexture9* texture,unsigned mip,const D3DSURFACE_DESC& desc){
        using namespace SkyMipHash;
        const bool managed=desc.Pool==D3DPOOL_MANAGED;
        const bool tracked=managed&&mirrorState.enabled&&mirrorState.gate.exclusive.load(std::memory_order_relaxed);
        Result cached;
        const bool hit=tracked&&managedMips().find(texture,mip,unsigned(desc.Format),desc.Width,desc.Height,cached.hash);
        if(hit){
            cached.status=Status::ok;
            ++artCacheHits;
            static const bool verify=std::getenv("NORTHLIGHT_VERIFY_ART_MIPS")!=nullptr;
            if(!verify)return cached;
        }
        Budget budget;
        D3DLOCKED_RECT lock{};
        const auto read=capture(managed,unsigned(desc.Format),desc.Width,desc.Height,budget,
            [&](const void*& bits,int& pitch,long& hr){const HRESULT r=texture->LockRect(mip,&lock,nullptr,D3DLOCK_READONLY);hr=long(r);bits=lock.pBits;pitch=lock.Pitch;return SUCCEEDED(r);},
            [&](long& hr){const HRESULT r=texture->UnlockRect(mip);hr=long(r);return SUCCEEDED(r);},NorthlightAtlasProof::hashRows);
        if(budget.count)++artDriverReads;
        if(hit){++artVerified;if(read.status!=Status::ok||read.hash!=cached.hash)++artMismatches;}
        if(tracked&&read.status==Status::ok)managedMips().remember(texture,mip,unsigned(desc.Format),desc.Width,desc.Height,read.hash);
        return read;
    }
    bool worldQuestMarker(UINT count){
        questTone=QuestTone::Native;
        // The remastered marker meshes range from a quad to 1,236 triangles.
        if(!nameMask.armed()||!enabled||applied||failed||!terrain||!projectionValid||debugMode||worldDebug||count>1536)return false;
        IDirect3DBaseTexture9* base=nullptr;
        NorthlightDrawSnapshot::Ref<IDirect3DBaseTexture9> owned;
        if(!ext->peekTexture(0,base)){
            if(FAILED(ext->GetTexture(0,owned.out())))return false;
            base=owned.p;
        }
        if(!base)return false;
        const unsigned generation=NorthlightMirrorResources::generation.load(std::memory_order_relaxed);
        if(questTextureGeneration!=generation){questTextureGeneration=generation;questTextures.clear();}
        const auto inWorld=[&]{
            const auto view=NorthlightDrawPreparation::readHeldWorldState(ext,mirrorState,projectionValid,worldMinDepth,worldMaxDepth);
            return view.inWorld&&nameMaskFullViewport(view.viewport)&&worldDepthBound();
        };
        const auto tone=[](std::uint64_t hash){
            if(hash==0x99ff6563c30bbdbfull)return QuestTone::GrayGlow;
            if(hash==0xa4b4095ed8ccfe03ull||hash==0x5683747f8360cba3ull)return QuestTone::GrayBody;
            return QuestTone::Native;
        };
        if(const auto found=questTextures.find(base);found!=questTextures.end()){
            if(!found->second)return false;
            questTone=tone(found->second);
            return inWorld();
        }
        if(base->GetType()!=D3DRTYPE_TEXTURE)return false;
        if(questTextures.size()>=1024)questTextures.clear();
        auto* texture=static_cast<IDirect3DTexture9*>(base);
        D3DSURFACE_DESC desc{};
        std::uint64_t match=0;
        for(unsigned mip=0;mip<texture->GetLevelCount();++mip){
            if(FAILED(texture->GetLevelDesc(mip,&desc))||desc.Width!=desc.Height||desc.Width<32||desc.Width>256)break;
            if(desc.Width>128)continue;
            if(desc.Format!=D3DFMT_DXT1&&desc.Format!=D3DFMT_DXT5)break;
            const auto result=artMip(texture,mip,desc);
            // Stock and remastered TalkToMe materials from the client archives.
            constexpr SkyTexture markerMips[]={
                {0xe991a691b18c393eull,D3DFMT_DXT1,64,64}, {0xeb92726f982f3019ull,D3DFMT_DXT1,64,64},
                {0x110b6759a43d6e83ull,D3DFMT_DXT1,64,64}, {0x4a8663739c435d7eull,D3DFMT_DXT1,64,64},
                {0xa4b4095ed8ccfe03ull,D3DFMT_DXT1,32,32}, {0x5683747f8360cba3ull,D3DFMT_DXT1,32,32},
                {0x25c71e555967bad8ull,D3DFMT_DXT1,128,128}, {0x99ff6563c30bbdbfull,D3DFMT_DXT5,128,128},
                {0xa470b25670797490ull,D3DFMT_DXT1,128,128}, {0x27432e8d8b455fa3ull,D3DFMT_DXT1,128,128},
                {0x22bc4b8ea2af9f68ull,D3DFMT_DXT1,128,128}, {0x26b1b442ed2146c4ull,D3DFMT_DXT1,64,64},
                {0x5a7b4a02ef459f90ull,D3DFMT_DXT5,64,64}
            };
            for(const auto& art:markerMips)if(art.hash==result.hash&&art.format==unsigned(desc.Format)&&art.width==desc.Width){match=art.hash;break;}
            break;
        }
        questTextures.emplace(base,match);
        if(match&&diagnostics())logf("WORLD_QUEST_MARKER texture=%p size=%ux%u format=%u",static_cast<void*>(base),desc.Width,desc.Height,unsigned(desc.Format));
        questTone=tone(match);
        return match&&inWorld();
    }
    unsigned skyTextureFrame=~0u,skyTextureGeneration=~0u,skyLayerWarnings=0;
    // At this point capture has already scheduled shadow and normal work.
    // A world triangle list cannot be a sky flash or a Tideglass strip.
    // Both blob actions require blending. Keep particle admission independent
    // since an unknown or changing blend state must reach the full route.
    bool opaqueWorldPacket(D3DPRIMITIVETYPE type,bool sky,bool weather)const{
        // During the streamed DXVK world pass, native sky and the UI still
        // take the complete draw route. The fast path keeps shadow, spell,
        // stencil, material, coverage and native submission ownership.
        if(hdr.active){
#if defined(_WIN32) && defined(__i386__)
            if(!backendX86Dxvk32||!hdr.dxvk||!hdr.stream||hdrUiPhase||hdrAtUiBoundary||
               hdrSkyReplaying||hdr.logical.MultiSampleType!=D3DMULTISAMPLE_NONE)return false;
#else
            return false;
#endif
        }
        if(type!=D3DPT_TRIANGLELIST||sky||weather||
           !NorthlightBackend::orderedDraws(selectedBackend,bool(streamStats))||!nativeLocalDomain||!terrain||
           applied||failed||!enabled||diagnostics()||worldDebug||debugMode||
           waterPending.valid||(water&&water->isMrtBound())||rainMrtBound||
           shadowSwapOriginal||blobOriginal||!knownWorldViewport())return false;
        if(!mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE]||mirrorState.renderStates[D3DRS_ALPHABLENDENABLE])return false;
        return !particleOn||(!mirrorState.particleDraw.writes&&mirrorState.particleDraw.rejectedBlend);
    }
    bool knownWorldViewport()const{
        return mirrorState.heldByThisThread()&&mirrorState.active()&&mirrorState.viewportKnown&&
            !mirrorState.targetWrites&&!mirrorState.viewportWrites&&
            NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,mirrorState.viewport.MinZ,mirrorState.viewport.MaxZ)==NorthlightWorldDrawDomain::Band::World;
    }
    void skyLayersBefore(D3DPRIMITIVETYPE type,UINT count,NorthlightSkyComposition::Role& role,bool& skyboxFlash,bool& claimed){
        using NorthlightSkyComposition::Role;
        const bool captureLayers=celestialDiscs&&celestialEnabled()&&!debugMode&&!worldDebug;
        const bool observeStars=hdrEncodedDraw()&&!debugMode&&!worldDebug;
        const bool observeAurora=!captureLayers&&enabled&&!failed&&world&&!debugMode&&!worldDebug&&
            world->auroraMap()=="Northrend";
        const bool needSkyBoundary=enabled&&!failed&&!projectionValid&&!skySeen&&skyProjectionWidth;
        // A proven world band cannot own a sky layer, a clock overlay or the sky boundary.
        if(!count||(!captureLayers&&!observeAurora&&!observeStars&&!needSkyBoundary)||knownWorldViewport())return;
        bool clockCandidate=false;
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX)
        clockCandidate=captureLayers&&count<=4&&celestialDiscs->canClaimClockArtwork(applied);
#endif
        if(applied&&!clockCandidate)return;
        D3DSURFACE_DESC full{};D3DVIEWPORT9 vp{};
        if(!fullViewport(full,&vp))return;
        using Band=NorthlightWorldDrawDomain::Band;
        const auto band=NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,vp.MinZ,vp.MaxZ);
        const bool skyBand=!applied&&NorthlightWorldDrawDomain::skyClaimPossible(worldMinDepth,worldMaxDepth,vp.MinZ,vp.MaxZ);
        bool clockOverlay=false;
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX)
        // The x64 client's glare can be submitted in the full-depth overlay band.
        clockOverlay=clockCandidate&&(band==Band::Horizon||(applied&&band==Band::Sky)||
            (band==Band::Other&&vp.MinZ==0&&vp.MaxZ==1))&&hdrBackTarget();
#endif
        if(!skyBand&&!clockOverlay)return;
        if(needSkyBoundary&&band==Band::Sky&&hdrBackTarget())skySeen=true;
        if(!captureLayers&&!observeAurora&&!observeStars)return;
        static const bool narrowScope=[] {
            const char* value=std::getenv("NORTHLIGHT_TEST_SKY_NARROW_RAW");
            return value&&std::strcmp(value,"1")==0;
        }();
        const bool classifyMirrored=narrowScope&&mirrorState.active()&&!indexedPairGate&&!particlePairGate&&
            !mirrorState.deferredTargetMask&&!mirrorState.deferredUnmarkCount;
        std::optional<ExtensionDevice::RawScope> raw;
        const auto requireRaw=[&]{if(!raw)raw.emplace(*ext,__FILE__,__LINE__);};
        if(!classifyMirrored)requireRaw();
        if(skyBand){if(captureLayers)skyLayers.begin(frame);auroraBegin();}
        const unsigned generation=NorthlightMirrorResources::generation.load(std::memory_order_relaxed);
        if(skyTextureFrame!=frame||skyTextureGeneration!=generation){skyTextureFrame=frame;skyTextureGeneration=generation;skyTextures.clear();}
        DWORD blend=0;if(FAILED(ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend)))return;
        // The native procedural sky has no M2 material. Its opaque fill is a
        // background; uncatalogued alpha sprites retain their actual opacity.
        if(clockOverlay&&!blend)return;
        role=captureLayers&&skyBand?(blend?Role::Foreground:Role::Background):Role::Unknown;
        IDirect3DBaseTexture9* texture=nullptr;
        if(SUCCEEDED(ext->GetTexture(0,&texture))&&texture&&texture->GetType()==D3DRTYPE_TEXTURE){
            auto entry=skyTextures.find(texture);
            if(entry==skyTextures.end()){
                SkyTexture identity;auto* t=static_cast<IDirect3DTexture9*>(texture);D3DSURFACE_DESC desc{};
                for(unsigned mip=0;mip<t->GetLevelCount();++mip){
                    if(FAILED(t->GetLevelDesc(mip,&desc)))break;
                    if(std::max(desc.Width,desc.Height)>128&&mip+1<t->GetLevelCount())continue;
                    const auto result=artMip(t,mip,desc);
                    if(result.status==SkyMipHash::Status::ok)identity={result.hash,unsigned(desc.Format),desc.Width,desc.Height};
                    break;
                }
                entry=skyTextures.emplace(texture,identity).first;
            }
            const auto& m=entry->second;
            hdrStarDraw=observeStars&&blend&&band==Band::Sky&&
                NorthlightSkyComposition::starMaterial(m.hash,m.format,m.width,m.height,count);
            // Zul'Drak's animated flash is an unlit M2 using the stock
            // Storm Peaks lightning texture and a separate cloud mask.
            skyboxFlash=captureLayers&&count==32&&m.format==D3DFMT_DXT1&&m.width==m.height&&
                ((m.width==128&&m.hash==0xf4227e1c77fc5837ull)||(m.width==64&&m.hash==0x85274eb1582f9328ull)||
                 (m.width==32&&m.hash==0xa32ce8387f6b0f1eull));
            if(skyBand&&NorthlightAuroraNative::candidate(m.hash,m.format,m.width,m.height)){
                requireRaw();
                if(auroraDiagnostic.armed())auroraDiagnostic.draw(ext,frame,spellArgs,m.hash);
                auroraObserve();
            }
            if(!captureLayers){drop(texture);return;}
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX)
            if(count<=4&&NorthlightCelestialDiscRenderer::skyTriangles(type)&&hdrBackTarget()&&
               (band==Band::Sky||clockOverlay)){
                const int body=NorthlightSkyComposition::billboardIndex(m.hash,m.format,m.width,m.height);
                if(body>=0){
                    requireRaw();
                    if(!skyLayers.native(frame)&&(clockOverlay||skyLayers.prepare(ext,&stateBlocks)))
                        claimed=celestialDiscs->claimClockArtwork(body,applied);
                    if(claimed){drop(texture);role=Role::Unknown;return;}
                }
            }
#endif
            if(!skyBand){drop(texture);return;}
            const auto found=NorthlightSkyComposition::materialRole(m.hash,m.format,m.width,m.height,count);
            if(found!=Role::Unknown)role=found;
            else if(count>4&&diagnostics()&&skyLayerWarnings++<16)logf("SKYLAYERS uncatalogued hash=%016llx format=%u size=%ux%u primitives=%u topology=%u",(unsigned long long)m.hash,m.format,m.width,m.height,count,unsigned(type));
        }
        drop(texture);
        if(!captureLayers||!skyBand)return;
        if(role==Role::Native){skyLayers.preserveNative();role=Role::Background;}
        if(classifyMirrored&&!raw&&!hdrStarDraw&&!auroraDrawProven&&skyLayers.ready(frame)){
            IDirect3DSurface9* target=nullptr;
            NorthlightDrawSnapshot::Ref<IDirect3DSurface9> owned;
            if(!ext->peekRenderTarget(0,target)&&SUCCEEDED(ext->GetRenderTarget(0,owned.out())))target=owned.p;
            if(skyLayers.preparedFor(target))return;
        }
        requireRaw();
        if(!skyLayers.prepare(ext,&stateBlocks))role=Role::Unknown;
        else if((auroraDrawProven||hdrStarDraw)&&!menuScene){
            // Resolve a transmission-only gradient before stars and ribbons.
            // A late resolve would apply the stellar fade twice.
            composeSkyBackground(true);
            role=Role::Foreground;
        }
    }
    template<class Draw> void skyLayersReplay(NorthlightSkyComposition::Role role,bool accepted,Draw draw){
        if(role==NorthlightSkyComposition::Role::Unknown||role==NorthlightSkyComposition::Role::Native||!accepted)return;
        extensionWork("sky layer transmission",[&]{ExtensionDevice::RawScope raw(*ext);
            if(!skyLayers.draw(ext,role,draw,&stateBlocks)){skyLayers.invalidate();if(skyLayerWarnings++<16)logf("SKYLAYERS capture failed frame=%u",frame);}});
    }
    bool hdrSkyEnabled()const{
        return celestialEnabled()||auroraDrawProven||hdrSkyHasEmission();
    }
    bool hdrSkyDraw(){
        if(!hdr.active||hdrUiPhase||hdrAtUiBoundary||hdrSkyRejected||!hdrSkyEnabled()||debugMode||worldDebug)return false;
        D3DVIEWPORT9 viewport{};if(FAILED(ext->GetViewport(&viewport)))return false;
        const auto band=NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ);
        // Horizon is native opaque terrain, already retained by the legacy decode.
        // Replaying it cannot add an owned HDR source and may replay hundreds of draws.
        if(band!=NorthlightWorldDrawDomain::Band::Sky||!hdrBackTarget())return false;
        if(!hdrSkyValid){
            ExtensionDevice::RawScope raw(*ext);SavedState saved(ext,&stateBlocks);if(!saved.ok)return false;
            D3DSURFACE_DESC desc{};
            if(FAILED(hdrWorldBack()->GetDesc(&desc))||!resources(desc.Width,desc.Height,desc.Format,true))return false;
            if(hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE&&FAILED(hdrFrame.ensure(ext,desc.Width,desc.Height)))return false;
            // Keep the authored sky in the native framebuffer. This target is
            // only additional linear emission, attenuated by native foreground.
            for(unsigned i=1;i<4;++i)ext->SetRenderTarget(i,nullptr);
            if(FAILED(ext->SetRenderTarget(0,hdrSkyTarget())))return false;
            const D3DVIEWPORT9 full={0,0,desc.Width,desc.Height,0,1};ext->SetViewport(&full);
            ext->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
            if(FAILED(ext->Clear(0,nullptr,D3DCLEAR_TARGET,0xff000000,1,0)))return false;
            hdrFrame.beginSkyResidual();
            hdrSkyEmission=false;hdrSkyValid=true;if(celestialDiscs)celestialDiscs->setHdrSkyTarget(hdrSkyTarget());
        }
        return true;
    }
    bool hdrSkyAdmission(){
        hdrStarDraw=false;
        if(!hdr.active||hdrUiPhase||hdrSkyRejected||!hdrSkyEnabled())return false;
#ifndef _WIN64
        // The gate excludes pending viewport and target writes. A world
        // viewport cannot admit a sky layer, even before the first capture.
        if(backendX86Dxvk32&&!gateFrame&&knownWorldViewport())return false;
#endif
        D3DVIEWPORT9 viewport{};
        if(FAILED(ext->GetViewport(&viewport))||
           NorthlightWorldDrawDomain::classify(worldMinDepth,worldMaxDepth,viewport.MinZ,viewport.MaxZ)!=NorthlightWorldDrawDomain::Band::Sky||
           !hdrBackTarget())return false;
        // Start at the first native sky layer, before source visibility/culling
        // can choose a different transfer path for the whole sky background.
        return hdrSkyValid||hdrSkyDraw();
    }
    template<class Draw> void hdrReplaySky(bool sky,bool claimed,Draw draw){
        if(!sky||claimed)return;
        // Ordinary layers only multiply existing headroom. Until an owned
        // source writes it, replaying sky/rain/smoke would multiply zero.
        if(!auroraDrawProven&&!hdrSkyHasEmission()){++hdrSkyZeroSkips;return;}
        ExtensionDevice::RawScope raw(*ext);
        // Color::draw restores its shaders/constants/raster state. Only the
        // sky target and write masks belong to this outer scope.
        struct Restore {
            ExtensionDevice* d;bool& replaying;IDirect3DSurface9* targets[4]={};IDirect3DSurface9* depth=nullptr;
            D3DVIEWPORT9 viewport{};RECT scissor{};DWORD z=0,stencil=0;bool changed=false;
            ~Restore(){
                replaying=false;
                if(changed){
                    d->SetDepthStencilSurface(nullptr);
                    for(unsigned i=1;i<4;++i)d->SetRenderTarget(i,nullptr);
                    d->SetRenderTarget(0,targets[0]);
                    for(unsigned i=1;i<4;++i)if(targets[i])d->SetRenderTarget(i,targets[i]);
                    d->SetDepthStencilSurface(depth);d->SetViewport(&viewport);d->SetScissorRect(&scissor);
                    d->SetRenderState(D3DRS_ZWRITEENABLE,z);d->SetRenderState(D3DRS_STENCILWRITEMASK,stencil);
                }
                drop(depth);for(auto*& target:targets)drop(target);
            }
        }saved{ext,hdrSkyReplaying};
        for(unsigned i=0;i<4;++i){const HRESULT hr=ext->GetRenderTarget(i,&saved.targets[i]);if(FAILED(hr)&&hr!=D3DERR_NOTFOUND)return;}
        ext->GetDepthStencilSurface(&saved.depth);
        if(!saved.targets[0]||FAILED(ext->GetViewport(&saved.viewport))||FAILED(ext->GetScissorRect(&saved.scissor))||
           FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&saved.z))||FAILED(ext->GetRenderState(D3DRS_STENCILWRITEMASK,&saved.stencil)))return;
        saved.changed=true;
        for(unsigned i=1;i<4;++i)ext->SetRenderTarget(i,nullptr);
        if(FAILED(ext->SetRenderTarget(0,hdrSkyTarget()))||FAILED(ext->SetViewport(&saved.viewport))||FAILED(ext->SetScissorRect(&saved.scissor))||
           FAILED(ext->SetRenderState(D3DRS_ZWRITEENABLE,FALSE))||FAILED(ext->SetRenderState(D3DRS_STENCILWRITEMASK,0)))return;
        hdrSkyReplaying=true;
        HRESULT auroraResult=E_FAIL;
        if(auroraDrawProven&&auroraRenderer.draw(ext,true,auroraDrawScale,draw,auroraResult,hdr.settings.legacyExpansion,auroraDrawIntensity)){hdrSkyEmission=true;++auroraHdrDraws;}
        else auroraResult=NorthlightHdr::attenuateSky(ext,draw);
        hdrSkyReplaying=false;
        if(FAILED(auroraResult)){hdrSkyValid=false;hdrSkyRejected=true;if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);}
    }
#include "device_draw_submission.inl"
    // 0.3.154: blob shadow claim with the profile frame's counts (claim() reads texture 0 for 1..256 primitives).
    NorthlightShadowBlobFilter::Result blobClaim(UINT count){
        if(gateFrame){++gateCounts.blobCalls;if(count&&count<=256)++gateCounts.blobTextures;}
        const auto verdict=shadowBlobs->claim(count);if(gateFrame&&verdict.claim==NorthlightShadowBlobFilter::Claim::Skip)++gateCounts.blobClaimed;return verdict;
    }
    // ---- task 34: the spell layer (spell_layer.h; the wiring doc is at its top) ----
    // SpellLayer=1 (creation-time key): translucent M2 draws without a depth write are held back and replayed right after the effects at the boundary
    // (beforeDraw / uiFallbackDraw), exactly with the state they had. spellOn is the one bool every hook tests; with SpellLayer=0 nothing here runs.
    // Every layer call runs inside extensionWork (a fault drops the layer: reset()) on the thread that executes the device.
    NorthlightSpellLayer::Layer spell;NorthlightSpellLayer::FadeRun spellFade;NorthlightSpellLayer::DrawArgs spellArgs; /* spellArgs: set by the four draw overrides (SpellLayer=1 only) */
    bool spellOn=false;unsigned spellClasses=15,spellIdle=0;unsigned spellSampleFrame=~0u;bool spellSampleOn=false;
    bool zFuncAware=true; /* DepthFuncAware (a creation-time key): ZFUNC counts as part of depth-tested, and the UI fallback requires ZFUNC ALWAYS */
    bool spellDomain=false,spellZEnable=false;IDirect3DVertexShader9* spellVs=nullptr; /* prepareDrawImpl's reads of this draw (identities only; SpellLayer=1 only) */
    void* spellTexKey=nullptr;IDirect3DSurface9* spellTexFor=nullptr; /* the layer target's container texture (null: T is not a texture level), computed once per target */
    void* spellQuery[8]={};unsigned spellQueryFrame[8]={},spellQueryN=0,spellQueryUnknownFrame=0;bool spellQueryUnknown=false; /* open D3DQUERYTYPE_OCCLUSION brackets (raw queries), by Issue(BEGIN) frame; spellQueryUnknown: a bracket was lost to a full table (its frame in spellQueryUnknownFrame) */
    // SpellTrace: spellTraceLeft frames of SPELLTRACE lines, from the first world frame at or after frame 300 (Diagnostics only); spellTraceWindow: the next frame is traced.
    bool spellOptionsPending=false;
    unsigned spellTraceLeft=0,spellTraceSetting=0,spellDrawIndex=0;bool spellTraceWindow=false,spellTraceFrame=false,spellTraceSeen=false;
    LONGLONG spellReplayTicks=0,spellRecordTicks=0,spellGateTicks=0,spellFlushTicks=0;void* spellGlowTex=nullptr;unsigned spellGlowPassN=0,spellGlowLogs=0; /* spellGlowTex: the destination container of this frame's allowed glow copy (identity only; valid when spellGlowFrame==frame+1); spellGlowPassN: passes let through since that copy */ unsigned spellCopiesAllowed=0,spellGlowPasses=0,spellGlowFrame=0,spellGateDraws=0,spellGateTimed=0,spellGateSeq=0,spellRecords=0,spellFlushes=0; /* spellFlushTicks/spellFlushes: the hazard flushes of gate draws, every one timed and kept out of the gate time */ /* sampled frames: spellGateDraws world-draw gate calls, every 8th timed (spellGateTimed, spellGateTicks = their time minus the record time inside them); spellRecordTicks/spellRecords: every Layer::defer() */NorthlightSpellLayer::Mode spellFrameMode=NorthlightSpellLayer::Mode::Off;
    // Hazard diagnostics (Diagnostics=1): the layer's latest event is consumed after each layer call that can raise one; the first 64 of the session are
    // logged as SPELLHAZARD. spellWin* accumulate every frame since the previous SPELLLAYER line (that line itself describes one sampled frame).
    static constexpr unsigned kSpellHazardLogs=64;
    unsigned spellEventSeen=0,spellHazardLogs=0,spellWinFrames=0,spellWinDeferring=0,spellWinCooldown=0;bool spellInDraw=false;NorthlightSpellLayer::Counters spellWin;
    static const char* spellKindName(NorthlightSpellLayer::Kind k){static const char* const n[]={"ignore","opaque","translucentZ","defer","inplace","hazard"};return n[unsigned(k)];}
    static const char* spellInPlaceName(NorthlightSpellLayer::InPlaceKind k){static const char* const n[]={"none","water","rain","name","fade"};return n[unsigned(k)];}
    /* the layer's bulk reads of the device state cache (mirrorState): one guard per record, the arrays read in place, every unknown slot by the Get that teaches it */
    SyncedSlots spellSynced; /* the layer's 'Model equals the device' bits: the mirror's setters clear them (device_mirror.h), the layer sets them */
    NorthlightSpellLayer::MirrorView spellView;alignas(MirrorGuard) unsigned char spellGuard[sizeof(MirrorGuard)];
    static bool spellViewEnter(void* c){
        Device* d=static_cast<Device*>(c);MirrorGuard* g=new(d->spellGuard) MirrorGuard(d->mirrorState.gate,MirrorSite::Device);
        if(d->mirrorState.active())return true;
        g->~MirrorGuard();return false; /* disabled, recording a state block or in a raw scope: Get calls */
    }
    static void spellViewLeave(void* c){reinterpret_cast<MirrorGuard*>(static_cast<Device*>(c)->spellGuard)->~MirrorGuard();}
    void spellViewInit(){
        DeviceMirror& m=mirrorState;NorthlightSpellLayer::MirrorView& v=spellView;
        v.rs=m.renderStates;v.rsKnown=m.renderStateKnown;v.smp=m.samplers;v.smpKnown=m.samplerKnown;v.tex=m.textures;v.texKnown=m.textureKnown;
        v.vsF=m.vsFloat;v.vsFKnown=m.vsFloatKnown;v.psF=m.psFloat;v.psFKnown=m.psFloatKnown;v.vsI=m.vsInt;v.vsIKnown=m.vsIntKnown;v.vsB=m.vsBool;v.vsBKnown=m.vsBoolKnown;
        v.vs=&m.vertexShader;v.vsKnown=&m.vertexShaderKnown;v.ps=&m.pixelShader;v.psKnown=&m.pixelShaderKnown;v.decl=&m.declaration;v.declKnown=&m.declarationKnown;
        v.fvf=&m.fvf;v.fvfKnown=&m.fvfKnown;v.vp=&m.viewport;v.vpKnown=&m.viewportKnown;v.enter=&Device::spellViewEnter;v.leave=&Device::spellViewLeave;v.ctx=this;
    }
    static uint64_t spellClock(void*){LARGE_INTEGER t;QueryPerformanceCounter(&t);return uint64_t(t.QuadPart);}
    static bool spellTiming(void* c){return static_cast<Device*>(c)->sampledOnce();} /* the layer's drains time their save, upload and restore on sampled frames only */
    static unsigned spellTextureGeneration(void*){return NorthlightMirrorResources::generation.load(std::memory_order_relaxed);}
    static void spellMarkGuard(void*,void* raw,bool on){NorthlightTrackedBuffers::markSpellGuard(raw,on);}
    static void spellBufferHook(void* context,void* raw,UINT offset,UINT size,DWORD flags,DWORD usage,unsigned locks){static_cast<Device*>(context)->spellBufferWrite(raw,offset,size,flags,usage,locks);}
    static void materialBufferHook(void* context){
        auto& device=*static_cast<Device*>(context);
        if(device.autoBump)device.extensionWork("material buffer write",[&]{
            ExtensionDevice::RawScope raw(*device.ext);
            device.autoBump->beforeSourceWrite();
        });
    }
    static NorthlightCaptureMetadata::ReadLease materialGuardBuffer(void* context,void* buffer,bool index,uint64_t end){
        return NorthlightTrackedBuffers::guardMaterialRead(buffer,index,end,{&Device::materialBufferHook,context});
    }
    static void spellTextureHook(void* context,void* texture){static_cast<Device*>(context)->spellTextureWrite(texture);}
    static void spellQueryHook(void* context,void* query,DWORD flags){static_cast<Device*>(context)->spellQueryIssue(static_cast<IDirect3DQuery9*>(query),flags);}
    void spellSync(){effectCoverage.endBatch();NorthlightMirrorWrite::pending.store(spell.pending()||(autoBump&&autoBump->pendingTextures())||(modelNormals&&modelNormals->pendingTextures())?1u:0u,std::memory_order_relaxed);} /* what the resource proxies test per texture write */
    static void materialPendingChanged(void* context){static_cast<Device*>(context)->spellSync();}
    static void materialMirrorEscape(void* context){auto* device=static_cast<Device*>(context);if(device->autoBump)device->extensionWork("material resource escape",[&]{ExtensionDevice::RawScope raw(*device->ext);device->autoBump->setTextureWriteGuard(false);});if(device->modelNormals)device->extensionWork("model normal resource escape",[&]{ExtensionDevice::RawScope raw(*device->ext);device->modelNormals->setDeferredCapture(false);});}
    void spellConfigure(){
        spellOn=world&&world->spellLayerSetting()!=0;
        if(!spellOn){
            if(earlyCrowd.automatic()){
                NorthlightMirrorWrite::sink={nullptr,&Device::spellQueryHook,this};
                NorthlightMirrorWrite::queries.store(1,std::memory_order_relaxed);
            }
            logf("SPELLLAYER config on=0");return;
        }
        spellClasses=world->spellLayerClassesSetting();spellTraceLeft=spellTraceSetting=world->spellTraceSetting();
        NorthlightSpellLayer::Config cfg;cfg.on=true;cfg.classMask=spellClasses;cfg.auditDraw=&Device::spellProjectedDraw;cfg.auditContext=this;
        cfg.conflictCopy=selectedBackend!=NorthlightBackend::Kind::Native; /* the copy-out read-back needs DXVK's direct-mapped dynamic buffers */
        // A dynamic DISCARD must not periodically change the compositing
        // order of glow sprites. Reuse only proven, pre-write CPU bytes.
        if(!cfg.conflictCopy)cfg.copyUpload=[](const void* key,uint32_t off,uint32_t size,void* out){
            return NorthlightReplayCopies::enabled.load(std::memory_order_relaxed)&&NorthlightReplayCopies::copy(key,off,size,out);
        };
        cfg.readBackLockFlags=NorthlightUpload::readBackLock(); /* fixed before CreateDevice (backend()) */
        cfg.markGuard=&Device::spellMarkGuard;cfg.markCtx=this;cfg.savedPool=&stateBlocks;cfg.fogOn=world->spellFogSetting()!=0;cfg.fog=&world->spellFogFrame();cfg.fogLog=true; /* SpellFog: Northlight's fog folded into the recorded fog constants; the first samples per sub-class are kept for SPELLFOG (a bounded buffer) */
        spellViewInit();cfg.source=&spellView;cfg.synced=&spellSynced;mirrorState.synced=&spellSynced;cfg.dirtyDisableOnMismatch=true; /* fail safe: the first synced-bit mismatch the sampled-frame cross-check finds ends the dirty record for the session */
        cfg.clock=&Device::spellClock;cfg.timing=&Device::spellTiming;cfg.clockCtx=this;
        cfg.generation=&Device::spellTextureGeneration;cfg.genCtx=this; /* the render-target verdict of a texture is cached until a resource proxy is created or destroyed */
        spell.attach(ext);spell.configure(cfg);
        NorthlightTrackedBuffers::spellHook={&Device::spellBufferHook,this};
        NorthlightMirrorWrite::sink={&Device::spellTextureHook,&Device::spellQueryHook,this};NorthlightMirrorWrite::queries.store(1,std::memory_order_relaxed);
        spellFrameMode=spell.mode();
        logf("SPELLLAYER config on=1 classes=%u conflictCopy=%d backend=%s trace=%u arenaMiB=%u maxEntries=%u",spellClasses,int(cfg.conflictCopy),NorthlightBackend::name(selectedBackend),spellTraceLeft,unsigned(cfg.arenaBytes>>20),cfg.maxEntries);
    }
    void spellTeardown(){ /* before the extension device goes: drop every reference and every hook that points at this Device */
        if(!spellOn){detachSpellHooks();return;}
        spell.reset();spell.attach(nullptr);spellSync();spellQueryN=0;spellQueryUnknown=false;
        mirrorState.synced=nullptr; /* the mirror's setters stop clearing bits that are about to go away */
        detachSpellHooks();
        spellOn=false;
    }
    void detachSpellHooks(){
        if(NorthlightTrackedBuffers::spellHook.context==this)NorthlightTrackedBuffers::spellHook={};
        if(NorthlightMirrorWrite::sink.context==this){NorthlightMirrorWrite::queries.store(0,std::memory_order_relaxed);NorthlightMirrorWrite::pending.store(0,std::memory_order_relaxed);NorthlightMirrorWrite::sink={};}
    }
    // SpellTrace lines only; every call site tests spellTraceFrame first (one bool when the trace is off).
    void spellEvent(const char* what,unsigned a=0,unsigned b=0,unsigned c=0){logf("SPELLTRACE frame=%u event=%s pending=%u a=%u b=%u c=%u",frame,what,spell.pending(),a,b,c);}
    // The bound pixel shader's model (psMajor) and hash, by identity lookup.
    bool needsShaderReads()const{
        // Native HDR also needs shader metadata to identify the UI boundary.
        return spellOn||nameMask.setting||hdr.nativeOutput||(hdr.supportsSubmission()&&hdr.dxvk)||gameParticlePair;
    }
    const NorthlightShaderReads::ReadSet* spellReads(void* shader)const{const auto it=shaderReads.find(shader);return it==shaderReads.end()?nullptr:&it->second;}
    void spellPixelShader(unsigned* major,unsigned long long* hash,const NorthlightShaderReads::ReadSet** reads=nullptr,const void** identity=nullptr,int* fogReg=nullptr){
        IDirect3DPixelShader9* ps=nullptr;const bool b=ext->peekPixelShader(ps);if(!b&&FAILED(ext->GetPixelShader(&ps)))ps=nullptr;
        if(ps){
            if(reads)*reads=spellReads(static_cast<void*>(ps));
            if(identity)*identity=static_cast<const void*>(ps);
            if(major){auto it=psMajor.find(ps);*major=it==psMajor.end()?0u:it->second;}
            if(fogReg){auto it=psFogReg.find(ps);*fogReg=it==psFogReg.end()?-1:it->second;}
            if(hash){auto it=psHashes.find(ps);*hash=it==psHashes.end()?0ull:(unsigned long long)it->second;}
        }
        if(!b)drop(ps);
    }
    // After a layer call that can raise an event (a hazard that flushed, a refused defer): consume it. Diagnostics only, the first kSpellHazardLogs of the
    // session; detail(buf,size) formats the event's own fields (called only when it is logged). One unsigned compare otherwise.
    template<class F> void spellEventDone(const char* what,F&& detail){
        if(spell.eventSeq()==spellEventSeen)return;
        spellEventSeen=spell.eventSeq();
        if(!diagnostics()||spellHazardLogs>=kSpellHazardLogs)return;
        ++spellHazardLogs;char d[256];d[0]=0;detail(d,sizeof d);
        const NorthlightSpellLayer::Layer::Event& ev=spell.lastEvent();
        logf("SPELLHAZARD frame=%u draw=%u reason=%s by=%s pending=%u event=%s %s",frame,drawCalls,NorthlightSpellLayer::reasonName(ev.reason),spellInPlaceName(ev.by),ev.pending,what,d);
    }
    // The same for the draw that triggered the event: its facts (the DrawFacts the classifier saw) and shader hashes.
    void spellDrawEventDone(const NorthlightSpellLayer::DrawFacts& f){
        if(spell.eventSeq()==spellEventSeen)return;
        spellEventSeen=spell.eventSeq();
        if(!diagnostics()||spellHazardLogs>=kSpellHazardLogs)return;
        ++spellHazardLogs;
        unsigned long long vsHash=0,psHash=0;
        {auto it=vsHashes.find(spellVs);if(spellVs&&it!=vsHashes.end())vsHash=it->second;}
        spellPixelShader(nullptr,&psHash);
        const NorthlightSpellLayer::Layer::Event& ev=spell.lastEvent();
        logf("SPELLHAZARD frame=%u draw=%u reason=%s by=%s pending=%u family=%u skinned=%d fixed=%d zw=%d blend=%d src=%u dst=%u cw=%u domain=%d isTarget=%d vs=%016llx ps=%016llx",
             frame,drawCalls,NorthlightSpellLayer::reasonName(ev.reason),spellInPlaceName(ev.by),ev.pending,unsigned(f.family),int(f.skinned),int(f.fixedFunction),int(f.zWrite),int(f.blend),f.srcBlend,f.destBlend,f.colorWrite,int(f.worldDomain),int(f.rt0IsTarget),vsHash,psHash);
    }
    // An unknown order or resource dependency: the pending draws are replayed now, before the caller's operation.
    void spellFlush(NorthlightSpellLayer::Reason r,bool cooldown=true,NorthlightSpellLayer::InPlaceKind by=NorthlightSpellLayer::InPlaceKind::None,const char* what="flush",unsigned a=0,unsigned b=0){
        if(!spellOn||!spell.pending())return;
        nameMaskRunEnd(); /* 0.3.212 (task 32): a flush between two names (a copy, a texture write) must not replay with the name stencil on */
        extensionWork("spell hazard",[&]{ExtensionDevice::RawScope raw(*ext);spell.hazard(r,cooldown,by);});
        spellSync();
        if(spellTraceFrame)logf("SPELLTRACE frame=%u event=flush reason=%s by=%s",frame,NorthlightSpellLayer::reasonName(r),spellInPlaceName(by));
        if(!spellInDraw)spellEventDone(what,[&](char* buf,size_t n){std::snprintf(buf,n,"a=%u b=%u",a,b);}); /* a draw reports itself, with its facts */
    }
    void spellTextureWrite(void* texture){ /* a raw base texture was (or is about to be) written */
        if(modelNormals&&modelNormals->samplesTexture(texture))extensionWork("model normal texture write",[&]{ExtensionDevice::RawScope raw(*ext);modelNormals->beforeTextureWrite(texture);});
        if(autoBump&&autoBump->samplesTexture(texture))extensionWork("material texture write",[&]{ExtensionDevice::RawScope raw(*ext);autoBump->beforeTextureWrite(texture);});
        if(!spellOn||!spell.pendingSamples(texture))return;
        if(spellTraceFrame)logf("SPELLTRACE frame=%u event=texwrite texture=%p",frame,texture);
        extensionWork("spell texture write",[&]{ExtensionDevice::RawScope raw(*ext);spell.onTextureWrite(texture);});
        spellSync();
        spellEventDone("texwrite",[&](char* buf,size_t n){std::snprintf(buf,n,"texture=%p",texture);});
    }
    void spellBufferWrite(void* raw,UINT offset,UINT size,DWORD flags,DWORD usage,unsigned locks){ /* Buffer::Lock, before the lock is forwarded, marked buffers only */
        if(!spellOn||!spell.pending())return;
        /* A write that conflicts with nothing (the ring append) needs no raw scope: no device call follows. A conflicting one copies the guarded bytes
           (raw Lock/Unlock of the buffers) or flushes (replay draws and Sets), so it runs in a RawScope like spellFlush and spellTextureWrite. */
        const bool conflict=spell.bufferWriteConflicts(raw,offset,size,flags);
        const unsigned conflicts=spell.frameCounters().conflicts,flushes=spell.frameCounters().flushes;
        if(conflict){
            extensionWork("spell buffer write",[&]{ExtensionDevice::RawScope scope(*ext);spell.onBufferWrite(raw,offset,size,flags,usage,locks);});
            spellSync();
            spellEventDone("bufwrite",[&](char* buf,size_t n){std::snprintf(buf,n,"buffer=%p offset=%u size=%u flags=0x%lx usage=0x%lx locks=%u",raw,offset,size,(unsigned long)flags,(unsigned long)usage,locks);});
        }
        if(spellTraceFrame)logf("SPELLTRACE frame=%u event=bufwrite buffer=%p offset=%u size=%u flags=0x%lx usage=0x%lx locks=%u result=%s",frame,raw,offset,size,(unsigned long)flags,(unsigned long)usage,locks,
            spell.frameCounters().flushes>flushes?"flushed":spell.frameCounters().conflicts>conflicts?"copied":"clear");
    }
    void spellQueryIssue(IDirect3DQuery9* query,DWORD flags){ /* Issue on a raw query (resource proxy), occlusion only */
        if((!spellOn&&!earlyCrowd.automatic())||!query||query->GetType()!=D3DQUERYTYPE_OCCLUSION)return;
        unsigned at=0;while(at<spellQueryN&&spellQuery[at]!=query)++at;
        if(flags&D3DISSUE_BEGIN){
            if(at==spellQueryN){
                if(spellQueryN==8){ /* full: the oldest open bracket is forgotten, so an open query of unknown identity remains until the frame-end sweep */
                    for(unsigned i=1;i<8;++i){spellQuery[i-1]=spellQuery[i];spellQueryFrame[i-1]=spellQueryFrame[i];}--spellQueryN;at=spellQueryN;
                    spellQueryUnknown=true;spellQueryUnknownFrame=frame;
                    if(spellTraceFrame)logf("SPELLTRACE frame=%u event=occlusion_overflow oldest open bracket dropped, unknown open query until the sweep",frame);
                }
                ++spellQueryN;spellQuery[at]=query;
            }
            spellQueryFrame[at]=frame;
        }
        if((flags&D3DISSUE_END)&&at<spellQueryN){for(unsigned i=at+1;i<spellQueryN;++i){spellQuery[i-1]=spellQuery[i];spellQueryFrame[i-1]=spellQueryFrame[i];}--spellQueryN;}
        if(spellTraceFrame)logf("SPELLTRACE frame=%u event=occlusion issue=%lu open=%u unknown=%d pending=%u",frame,(unsigned long)flags,spellQueryN,int(spellQueryUnknown),spell.pending());
    }
    // Clear: only the part that touches the layer's target (colour) or depth is a hazard.
    void spellClear(DWORD flags){
        if(!spellOn||!spell.pending())return;
        bool hit=false;IDirect3DSurface9* s=nullptr;
        if((flags&D3DCLEAR_TARGET)&&spell.target()){const bool b=ext->peekRenderTarget(0,s);if(!b&&FAILED(ext->GetRenderTarget(0,&s)))s=nullptr;hit=s==spell.target();if(!b)drop(s);}
        if(!hit&&(flags&(D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL))&&spell.depth()){s=nullptr;const bool b=ext->peekDepthStencilSurface(s);if(!b&&FAILED(ext->GetDepthStencilSurface(&s)))s=nullptr;hit=s==spell.depth();if(!b)drop(s);}
        if(spellTraceFrame)spellEvent("clear",unsigned(flags),hit);
        if(hit)spellFlush(NorthlightSpellLayer::Reason::Clear,true,NorthlightSpellLayer::InPlaceKind::None,"clear",unsigned(flags),0);
    }
    // StretchRect / ColorFill / UpdateSurface / GetRenderTargetData with RAW surfaces. The layer's target or depth on either side: Copy; a surface of a texture a pending draw samples as the destination: TexWrite.
    void spellCopy(IDirect3DSurface9* source,IDirect3DSurface9* destination){
        if(((autoBump&&autoBump->pendingTextures())||(modelNormals&&modelNormals->pendingTextures()))&&destination){
            IDirect3DBaseTexture9* texture=nullptr;
            if(SUCCEEDED(destination->GetContainer(__uuidof(IDirect3DBaseTexture9),reinterpret_cast<void**>(&texture)))&&texture){spellTextureWrite(texture);texture->Release();}
        }
        if(!spellOn||!spell.pending())return;
        auto mine=[&](IDirect3DSurface9* x){return x&&(x==spell.target()||x==spell.depth());};
        if(spellTraceFrame)spellEvent("copy",mine(source),mine(destination));
        IDirect3DBaseTexture9* container=nullptr;
        if(destination&&FAILED(destination->GetContainer(__uuidof(IDirect3DBaseTexture9),reinterpret_cast<void**>(&container))))container=nullptr;
        struct Drop{IDirect3DBaseTexture9* p;~Drop(){if(p)p->Release();}} dropContainer{container};
        // Include all preceding translucent draws in the native glow copy. Leaving them queued
        // made bloom depend on which earlier resource boundary happened to drain the layer.
        D3DSURFACE_DESC destDesc={};
        if(container&&source&&source==spell.target()&&!mine(destination)&&SUCCEEDED(destination->GetDesc(&destDesc))&&destDesc.Pool==D3DPOOL_DEFAULT){ /* a default-pool texture level only: not a managed or system-memory one (GetRenderTargetData) */
            ++spellCopiesAllowed;spellGlowFrame=frame+1;spellGlowTex=static_cast<void*>(container);spellGlowPassN=0;
            nameMaskRunEnd();
            extensionWork("spell glow copy",[&]{ExtensionDevice::RawScope raw(*ext);spell.beforeColorCopy();});
            spellSync();return;
        }
        if(mine(source)||mine(destination)){spellFlush(NorthlightSpellLayer::Reason::Copy,true,NorthlightSpellLayer::InPlaceKind::None,"copy",mine(source),mine(destination));return;}
        if(container)spellTextureWrite(static_cast<void*>(container));
    }
    void* spellTargetTexture(){
        IDirect3DSurface9* t=spell.target();if(!t)return nullptr;
        if(t==spellTexFor)return spellTexKey;
        spellTexFor=t;spellTexKey=nullptr;IDirect3DBaseTexture9* container=nullptr;
        if(SUCCEEDED(t->GetContainer(__uuidof(IDirect3DBaseTexture9),reinterpret_cast<void**>(&container)))&&container){spellTexKey=static_cast<void*>(container);container->Release();}
        return spellTexKey;
    }
    // Does a pixel sampler hold the texture `key`? Exact: the state cache's known stages are compared in place (owner-thread read, like spellRenderState; no guard, no call per
    // stage), and a stage it does not know is asked of the device as before.
    bool spellSamples(void* key){
        unsigned unknown=0xFFFFu;
        if(mirrorState.active()){
            unknown=0;
            for(unsigned stage=0;stage<DeviceMirror::Textures&&stage<16;++stage){
                if(mirrorState.textureKnown[stage]){if(static_cast<void*>(mirrorState.textures[stage])==key)return true;}
                else unknown|=1u<<stage;
            }
        }
        for(DWORD stage=0;unknown>>stage;++stage){
            if(!(unknown>>stage&1))continue;
            IDirect3DBaseTexture9* t=nullptr;
            if(ext->peekTexture(stage,t)){if(static_cast<void*>(t)==key)return true;continue;}
            if(SUCCEEDED(ext->GetTexture(stage,&t))&&t){const bool hit=static_cast<void*>(t)==key;t->Release();if(hit)return true;}
        }
        return false;
    }
    DWORD spellRenderState(D3DRENDERSTATETYPE type){ /* the mirror's answer without the guard and the call (the same owner-thread read drawHook makes of texture 0); unknown: the Get that learns it */
        if(mirrorState.active()&&mirrorState.renderStateKnown[type])return mirrorState.renderStates[type];
        DWORD v=0;ext->GetRenderState(type,&v);return v;
    }
    // The draw's facts for NorthlightSpellLayer::classifyWith: the cheap ones are filled in by the caller, the rest is read on first use, in the order the decision asks.
    // complete() reads everything left (before a log line or a trace prints the facts).
    struct SpellFacts{
        Device& d;NorthlightSpellLayer::DrawFacts f;void* texKey;DWORD cw=15;bool cwKnown=false;
        bool haveSamples=false,haveBlend=false,haveBlendRest=false,haveRt=false,haveDs=false,haveStencil=false;
        IDirect3DSurface9 *rt=nullptr,*ds=nullptr;bool rtB=true,dsB=true;
        SpellFacts(Device& dev,void* key):d(dev),texKey(key){}
        SpellFacts(const SpellFacts&)=delete;SpellFacts& operator=(const SpellFacts&)=delete;
        ~SpellFacts(){if(haveRt&&!rtB)drop(rt);if(haveDs&&!dsB)drop(ds);}
        bool samples(){if(!haveSamples){haveSamples=true;f.samplesRenderTargetTexture=f.pending&&texKey&&d.spellSamples(texKey);}return f.samplesRenderTargetTexture;}
        bool claimed()const{return f.claimed;}bool worldDomain()const{return f.worldDomain;}bool zWrite()const{return f.zWrite;}bool water()const{return f.water;}bool rain()const{return f.rain;}
        bool uiTag()const{return f.uiTag;}bool fadeRun()const{return f.fadeRun;}bool skinned()const{return f.skinned;}NorthlightSpellLayer::Family family()const{return f.family;}
        bool pending()const{return f.pending;}bool fixedFunction()const{return f.fixedFunction;}bool zEnable()const{return f.zEnable;}bool mrtBound()const{return f.mrtBound;}
        bool instanced()const{return f.instanced;}bool occlusionActive()const{return f.occlusionActive;}
        unsigned colorWrite(){if(!cwKnown){cw=d.spellRenderState(D3DRS_COLORWRITEENABLE);cwKnown=true;}f.colorWrite=cw;return cw;}
        bool blend(){if(!haveBlend){haveBlend=true;f.blend=d.spellRenderState(D3DRS_ALPHABLENDENABLE)!=0;}return f.blend;}
        void blendRest(){if(haveBlendRest)return;haveBlendRest=true;if(blend()){f.srcBlend=d.spellRenderState(D3DRS_SRCBLEND);f.destBlend=d.spellRenderState(D3DRS_DESTBLEND);f.blendOp=d.spellRenderState(D3DRS_BLENDOP);f.separateAlpha=d.spellRenderState(D3DRS_SEPARATEALPHABLENDENABLE)!=0;}}
        bool opaqueBlend(){if(!blend())return true;blendRest();return NorthlightSpellLayer::opaqueBlend(f);}
        unsigned subClass(){blendRest();return NorthlightSpellLayer::subClass(f);}
        bool stencil(){if(!haveStencil){haveStencil=true;f.stencil=d.spellRenderState(D3DRS_STENCILENABLE)!=0;}return f.stencil;}
        void loadRt(){
            if(haveRt)return;haveRt=true;
            rtB=d.ext->peekRenderTarget(0,rt);
            if(!rtB&&FAILED(d.ext->GetRenderTarget(0,&rt)))rt=nullptr;
            if(IDirect3DSurface9* target=d.spell.target())f.rt0IsTarget=rt==target;
            else if(rt){D3DSURFACE_DESC desc;f.rt0IsTarget=d.fullViewport(desc,nullptr,true);} /* would become the target: the full-viewport back-buffer-sized world target */
        }
        void loadDs(){
            if(haveDs)return;haveDs=true;
            dsB=d.ext->peekDepthStencilSurface(ds);
            if(!dsB&&FAILED(d.ext->GetDepthStencilSurface(&ds)))ds=nullptr;
            f.dsIsWorldDepth=ds&&ds==d.worldDepth;
        }
        bool rt0IsTarget(){loadRt();return f.rt0IsTarget;}
        bool dsIsWorldDepth(){loadDs();return f.dsIsWorldDepth;}
        void complete(){samples();loadRt();loadDs();colorWrite();blendRest();stencil();}
    };
    // The per-draw step, after prepareDraw/claims and before the real draw. true: the draw was deferred (the caller skips the real call and returns D3D_OK).
    // Cheap by construction: nothing pending needs only ZWRITEENABLE (a Z-writing draw ends there) and ALPHABLENDENABLE; a pending frame classifies every draw
    // (a hazard, the fade reorder or a Z-writing draw that may sample the target). SpellTrace frames classify and log every world draw.
    bool sampledOnce(){if(spellSampleFrame!=frame){spellSampleFrame=frame;spellSampleOn=sampled();}return spellSampleOn;} /* sampled() once per frame, not per world draw */
    bool spellDrawImpl(bool claimed,bool rain){
        using namespace NorthlightSpellLayer;
        const bool timed=sampledOnce();
        if(timed)++spellGateDraws;
        struct GateTimer{ /* sampled frames, every 8th call: the call's time minus the record time inside it (the scope's own cost is taken off at the log line) */
            Device& d;bool on;LARGE_INTEGER t0;LONGLONG rec0,flush0;
            GateTimer(Device& dev,bool o):d(dev),on(o),rec0(dev.spellRecordTicks),flush0(dev.spellFlushTicks){t0.QuadPart=0;if(on){QueryPerformanceCounter(&t0);++d.spellGateTimed;}}
            ~GateTimer(){if(on){LARGE_INTEGER t1;QueryPerformanceCounter(&t1);d.spellGateTicks+=(t1.QuadPart-t0.QuadPart)-(d.spellRecordTicks-rec0)-(d.spellFlushTicks-flush0);}}
        } gateTimer{*this,timed&&((spellGateSeq++&7)==0)};
        if(spellTraceWindow&&!spellTraceFrame){spellTraceFrame=true;spellTraceSeen=false;spellDrawIndex=0;logf("SPELLTRACE begin frame=%u left=%u mode=%s",frame,spellTraceLeft,modeName(spell.mode()));}
        const bool trace=spellTraceFrame;
        IDirect3DVertexShader9* const vs=spellVs;
        const VsClass* vc=vs?&classifyVs(vs):nullptr;
        const bool skinned=vc&&vc->skinned,water=vs&&drawWaterVS,uiTag=questMarkerDraw||(vc&&(vc->entry&kTagMask)==2);
        const Family family=vc?Family(vc->family):Family::None;
        auto rd=[&](D3DRENDERSTATETYPE type){return spellRenderState(type);};
        const bool zWrite=rd(D3DRS_ZWRITEENABLE)!=0;
        DWORD cw=15;bool cwKnown=false;
        auto colorWrite=[&]{if(!cwKnown){cw=rd(D3DRS_COLORWRITEENABLE);cwKnown=true;}return cw;};
        const bool fade=spellFade.update(skinned,zWrite,skinned&&zWrite?colorWrite():15u);
        if(!trace&&!spell.armed()){ /* a Capacity fallback: the frame is drawn the old way, but the deferrable draws are counted (the pre-filter of the early outs below; the real demand of the frame) */
            if(!zWrite&&spellDomain&&!claimed&&!water&&!rain&&!uiTag&&!(fade&&skinned)&&((family!=Family::None&&family!=Family::Ripples)||!vs)&&rd(D3DRS_ALPHABLENDENABLE))spell.noteCandidate();
            return false;
        }
        const bool pend=spell.pending();
        void* texKey=pend?spellTargetTexture():nullptr;
        const bool glowActive=pend&&spellGlowFrame==frame+1&&spellGlowTex; /* an allowed glow copy happened this frame while draws were pending */
        if(!trace){
            if(!pend&&(zWrite||!spellDomain))return false;
            if(!pend&&((family==Family::None&&vs)||family==Family::Ripples||claimed||water||rain||uiTag||(fade&&skinned)||!rd(D3DRS_ALPHABLENDENABLE)))return false; /* no vertex shader: fixed function, a candidate */
            if(pend&&zWrite&&spellDomain&&!texKey&&!glowActive)return false; /* Opaque / TranslucentZ: in place, nothing to do */
        }
        SpellFacts facts(*this,texKey);DrawFacts& f=facts.f;
        f.zEnable=spellZEnable;f.zWrite=zWrite;f.worldDomain=spellDomain;f.family=family;f.skinned=skinned;f.water=water;f.uiTag=uiTag;f.rain=rain;f.claimed=claimed;f.fixedFunction=!vs;f.fadeRun=fade;f.pending=pend;
        f.mrtBound=rainMrtBound;f.occlusionActive=spellQueryN!=0||spellQueryUnknown;
        facts.cw=cw;facts.cwKnown=cwKnown;
        const bool localReceiver=!zWrite&&spellDomain&&nativeLocalDomain&&world->localShadowReceiver(vs);
        const Result r=classifyWith(facts,spellClasses,localReceiver);
        /* The glow exemption (glowVerdict in spell_layer.h): a screen-space pass that samples the glow copy is let through; a world draw that samples it is a Sample hazard. */
        NorthlightSpellLayer::GlowVerdict glow=NorthlightSpellLayer::GlowVerdict::None;
        const bool orderHazard=r.kind==Kind::Hazard&&r.reason==Reason::Order;
        if(glowActive&&(facts.worldDomain()||orderHazard)&&spellSamples(spellGlowTex)){
            D3DSURFACE_DESC glowDesc;
            glow=NorthlightSpellLayer::glowVerdict(true,orderHazard,facts.worldDomain(),facts.zWrite(),true,!facts.worldDomain()&&fullViewport(glowDesc,nullptr,true),spellGlowPassN);
        }
        const bool logFacts=trace||(diagnostics()&&spellHazardLogs<kSpellHazardLogs);
        const bool flushing=glow==NorthlightSpellLayer::GlowVerdict::SampleHazard||(glow==NorthlightSpellLayer::GlowVerdict::None&&r.kind==Kind::Hazard);
        if(logFacts&&(r.kind==Kind::Defer||flushing))facts.complete(); /* before a flush or a refused defer drains the layer and clears its target: the facts the lines print are the draw's */
        bool deferred=false;
        if(glow==NorthlightSpellLayer::GlowVerdict::Pass){
            ++spellGlowPasses;++spellGlowPassN;
            if(trace)logf("SPELLTRACE frame=%u event=glowpass draw=%u pass=%u glowTex=%p",frame,spellDrawIndex+1,spellGlowPassN,spellGlowTex);
            if(diagnostics()&&spellGlowLogs<8){
                ++spellGlowLogs;facts.complete();D3DVIEWPORT9 gvp={};ext->GetViewport(&gvp);
                logf("SPELLGLOW frame=%u draw=%u fixed=%d blend=%d src=%u dst=%u cw=%u vp=%lux%lu glowTex=%p",frame,drawCalls,int(f.fixedFunction),int(f.blend),f.srcBlend,f.destBlend,f.colorWrite,(unsigned long)gvp.Width,(unsigned long)gvp.Height,spellGlowTex);
            }
        }
        else if(glow==NorthlightSpellLayer::GlowVerdict::SampleHazard){CpuScope flush(timed?&spellFlushTicks:nullptr); /* sampled frames only */if(timed)++spellFlushes;spellInDraw=true;spellFlush(Reason::Sample,true,InPlaceKind::None);spellInDraw=false;}
        else switch(r.kind){
        case Kind::Defer:{
            facts.loadRt();facts.loadDs();IDirect3DSurface9* const rt=facts.rt;IDirect3DSurface9* const ds=facts.ds;
            if(rt){spellArgs.psMajor=0;spellArgs.psReads=nullptr;spellArgs.psFor=nullptr;spellArgs.psFogReg=-1;spellPixelShader(&spellArgs.psMajor,nullptr,&spellArgs.psReads,&spellArgs.psFor,&spellArgs.psFogReg);spellArgs.vsReads=vs?spellReads(static_cast<void*>(vs)):nullptr;spellArgs.vsFor=static_cast<const void*>(vs);spellArgs.vsFog=0;spellArgs.vsHash=0;if(vs){auto pit=vsFogProven.find(vs);if(pit!=vsFogProven.end())spellArgs.vsFog=pit->second;if(diagnostics()&&spell.fogSampleRoom()){auto hit=vsHashes.find(vs);if(hit!=vsHashes.end())spellArgs.vsHash=hit->second;}} /* the hash only for a SPELLFOG sample that will be logged */CpuScope record(timed?&spellRecordTicks:nullptr); /* sampled frames only */if(timed)++spellRecords;bool attempted=false;
                if(autoBump)deferred=autoBump->deferModelOverlay([&](unsigned vertices,unsigned primitives,IDirect3DTexture9* height,unsigned sampler){
                    attempted=true;auto displaced=spellArgs;displaced.deviceStateOnly=true;
                    displaced.type=NorthlightSpellLayer::DrawType::Indexed;displaced.prim=D3DPT_TRIANGLELIST;
                    displaced.baseVertex=0;displaced.minIndex=0;displaced.numVertices=vertices;
                    displaced.first=0;displaced.primCount=primitives;
                    return spell.defer(displaced,rt,ds,r.sub,{height,sampler});
                });
                if(!attempted)deferred=spell.defer(spellArgs,rt,ds,r.sub);}
            break;}
        case Kind::Hazard:{CpuScope flush(timed?&spellFlushTicks:nullptr); /* sampled frames only */if(timed)++spellFlushes;spellInDraw=true;spellFlush(r.reason,true,r.inPlace);spellInDraw=false;break;} /* r.inPlace: water, rain or a name drawn after a deferred draw */
        case Kind::InPlace:if(pend)spell.noteInPlace(r.inPlace);break;
        default:break;
        }
        spellSync();
        if(logFacts)facts.complete(); /* InPlace and Ignore draws print their facts too (no drain in between) */
        spellDrawEventDone(f); /* a refused defer or a flushing hazard of this draw: SPELLHAZARD with the draw's facts */
        if(trace)spellTraceDraw(f,r,deferred,pend,facts.rt,facts.ds);
        return deferred;
    }
    // One SPELLTRACE line for a world draw: from the first colour-writing draw without a depth write of the frame, and every draw while draws are pending.
    void spellTraceDraw(const NorthlightSpellLayer::DrawFacts& f,const NorthlightSpellLayer::Result& r,bool deferred,bool pendedBefore,IDirect3DSurface9* rt,IDirect3DSurface9* ds){
        ++spellDrawIndex;
        if(f.worldDomain&&!f.zWrite&&(f.colorWrite&7))spellTraceSeen=true;
        if(!((f.worldDomain&&spellTraceSeen)||pendedBefore))return;
        auto rd=[&](D3DRENDERSTATETYPE type){DWORD v=0;ext->GetRenderState(type,&v);return (unsigned long)v;};
        unsigned long long vsHash=0,psHash=0;
        {auto it=vsHashes.find(spellVs);if(spellVs&&it!=vsHashes.end())vsHash=it->second;}
        {IDirect3DPixelShader9* ps=nullptr;const bool b=ext->peekPixelShader(ps);if(!b&&FAILED(ext->GetPixelShader(&ps)))ps=nullptr;
         auto it=psHashes.find(ps);if(ps&&it!=psHashes.end())psHash=it->second;if(!b)drop(ps);}
        D3DVIEWPORT9 vp={};ext->GetViewport(&vp);
        IDirect3DVertexBuffer9* vb=nullptr;UINT voff=0,vstride=0;int dynamic=-1;
        if(spellArgs.type==NorthlightSpellLayer::DrawType::Primitive||spellArgs.type==NorthlightSpellLayer::DrawType::Indexed){
            if(SUCCEEDED(ext->GetStreamSource(0,&vb,&voff,&vstride))&&vb){D3DVERTEXBUFFER_DESC vd={};if(SUCCEEDED(vb->GetDesc(&vd)))dynamic=(vd.Usage&D3DUSAGE_DYNAMIC)!=0;}
        }
        IDirect3DIndexBuffer9* ib=nullptr;if(spellArgs.type==NorthlightSpellLayer::DrawType::Indexed)ext->GetIndices(&ib);
        logf("SPELLTRACE frame=%u draw=%u kind=%s sub=%u inplace=%s reason=%s deferred=%d pending=%u family=%u skinned=%d fixed=%d water=%d ui=%d rain=%d claimed=%d fade=%d vs=%016llx ps=%016llx "
             "zen=%d zw=%d zfunc=%lu atest=%lu aref=%lu blend=%d src=%u dst=%u op=%u sep=%d cw=%u stencil=%d domain=%d rt0=%p ds=%p isTarget=%d isDepth=%d vp=%lux%lu type=%d prim=%u count=%u base=%d min=%u num=%u first=%u vb0=%p off=%u stride=%u dyn=%d ib=%p",
             frame,spellDrawIndex,spellKindName(r.kind),r.sub,spellInPlaceName(r.inPlace),NorthlightSpellLayer::reasonName(r.reason),int(deferred),spell.pending(),unsigned(f.family),int(f.skinned),int(f.fixedFunction),int(f.water),int(f.uiTag),int(f.rain),int(f.claimed),int(f.fadeRun),
             vsHash,psHash,int(f.zEnable),int(f.zWrite),rd(D3DRS_ZFUNC),rd(D3DRS_ALPHATESTENABLE),rd(D3DRS_ALPHAREF),int(f.blend),f.srcBlend,f.destBlend,f.blendOp,int(f.separateAlpha),f.colorWrite,int(f.stencil),int(f.worldDomain),
             static_cast<void*>(rt),static_cast<void*>(ds),int(f.rt0IsTarget),int(f.dsIsWorldDepth),(unsigned long)vp.Width,(unsigned long)vp.Height,int(spellArgs.type),unsigned(spellArgs.prim),spellArgs.primCount,spellArgs.baseVertex,spellArgs.minIndex,spellArgs.numVertices,spellArgs.first,
             static_cast<void*>(vb),voff,vstride,dynamic,static_cast<void*>(ib));
        drop(vb);drop(ib);
    }
    bool spellGate()const{return terrain&&projectionValid&&!applied&&enabled&&!failed&&world&&debugMode==0&&worldDebug==0&&(spell.armed()||spell.wantsCandidates()||spellTraceWindow||spellTraceFrame);}
    bool spellDraw(bool claimed,bool rain){
        bool deferred=false;
        extensionWork("spell layer",[&]{deferred=spellDrawImpl(claimed,rain);});
        return deferred;
    }
    // At the effects boundary, right after renderEffects() returned (also when it bailed out): the deferred draws, after the composite and the veil
    // passes, before the UI draw. Closes the frame for the layer.
    void spellReplay(){
        if(hdr.active&&!hdrAtUiBoundary)return;
        if(!spellOn){surfaceWeather();if(surfaceTimerOpen){gpuTimer->end();surfaceTimerOpen=false;}if(diagnostics()){gpuProfile->endFrame();gpuEffectsEnd();}return;}
        unsigned replayed=0;
        extensionWork("spell replay",[&]{
            CpuScope timer(sampledOnce()?&spellReplayTicks:nullptr);
            const unsigned n=spell.pending();replayed=n;
            if(spellTraceFrame)logf("SPELLTRACE frame=%u event=boundary draw=%u pending=%u",frame,drawCalls,n);
            if(n){ExtensionDevice::RawScope raw(*ext);
                NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"Spells");
                spell.replay();
            }else spell.replay();
            if(spellTraceFrame&&n)logf("SPELLTRACE frame=%u event=replay count=%u replayed=%u skipped=%u",frame,n,spell.frameCounters().replayedDraws,spell.frameCounters().replaySkipped);
        });
        spellSync();
        if(diagnostics()&&replayed)gpuProfile->mark("Spells");
        surfaceWeather();
        if(surfaceTimerOpen){gpuTimer->end();surfaceTimerOpen=false;}
        if(diagnostics()){gpuProfile->endFrame();gpuEffectsEnd();}
    }
    // Frame end (finishFrameImpl, after the frame's diagnostics lines): the layer's frame boundary, the SPELLLAYER line, the idle trim, the trace window.
    void spellFrameEnd(){
        if(!spellOn)return;
        extensionWork("spell frame end",[&]{
            spellFlush(NorthlightSpellLayer::Reason::Frame,false,NorthlightSpellLayer::InPlaceKind::None,"frameend"); /* Present before the boundary: draw them now, no cooldown */
            const bool wasSampled=sampled();const NorthlightSpellLayer::Mode mode=spellFrameMode;
            const NorthlightSpellLayer::Layer::Memory spellMemAtFrame=wasSampled&&diagnostics()?spell.memory():NorthlightSpellLayer::Layer::Memory{};
            if(spell.frameCounters().totalDeferred())spellIdle=0;else if(++spellIdle==600)spell.trim(0);
            spell.fogFresh(world&&spellFogFreshness.next(world->spellFogFrame().stamp)); /* the next frame's records fold the estimate only if this frame's world render published it */
            if(world){const float (*ramps)[4]=nullptr;const unsigned n=spell.fogRampsSeen(ramps);for(unsigned i=0;i<n;++i)world->spellFogHint(ramps[i],ramps[i][3]!=0.f);} /* SpellFog: falling-ramp constants for the world render to fit ahead of the records */
            spell.beginFrame(NorthlightStream::memoryPressure.load(std::memory_order_relaxed));spellFrameMode=spell.mode();
            spellSync();spellTexFor=nullptr;spellTexKey=nullptr;
            for(unsigned i=0;i<spellQueryN;){if(frame-spellQueryFrame[i]>2){for(unsigned k=i+1;k<spellQueryN;++k){spellQuery[k-1]=spellQuery[k];spellQueryFrame[k-1]=spellQueryFrame[k];}--spellQueryN;}else ++i;}
            if(spellQueryUnknown&&frame-spellQueryUnknownFrame>2)spellQueryUnknown=false; /* same 2-frame sweep as the table: a lost bracket cannot hold the layer off forever */
            spellFade.reset();
            const NorthlightSpellLayer::Counters& c=spell.lastFrameCounters();
            if(diagnostics()){ /* window totals: every frame, not only the sampled one */
                ++spellWinFrames;if(c.totalDeferred())++spellWinDeferring;if(mode==NorthlightSpellLayer::Mode::Cooldown)++spellWinCooldown;spellWin.add(c);
            }
            NorthlightSpellLayer::Reason first;
            if(spell.takeFirstHazard(first))logf("SPELLLAYER first hazard reason=%s frame=%u",NorthlightSpellLayer::reasonName(first),frame);
            if(wasSampled&&diagnostics()){
                auto reasons=[](const NorthlightSpellLayer::Counters& k,char* out,size_t size){
                    size_t at=0;out[0]=0;
                    for(unsigned i=0;i<NorthlightSpellLayer::kReasons;++i)if(k.hazards[i]){const int w=std::snprintf(out+at,size-at,"%s%s:%u",at?",":"",NorthlightSpellLayer::reasonName(NorthlightSpellLayer::Reason(i)),k.hazards[i]);if(w>0)at=std::min(size-1,at+size_t(w));}
                    if(!at)std::snprintf(out,size,"none");
                };
                char hazards[200],winHazards[200];reasons(c,hazards,sizeof hazards);reasons(spellWin,winHazards,sizeof winHazards);
                const double us=cpuFrequency.QuadPart>0?1e6/double(cpuFrequency.QuadPart):0.0;
                const NorthlightSpellLayer::Layer::PhaseTicks phase=spell.phaseTicks(); /* the drains' (B, flushes, splits) state save, upload and restore of this sampled frame */
                double timerUs=1e9; /* what one timing scope costs here (two clock reads): the least of a few probes, taken off the gate and record sums once per scope */
                for(int k=0;k<5;++k){LONGLONG sink=0;LARGE_INTEGER a,b;QueryPerformanceCounter(&a);for(int i=0;i<64;++i){CpuScope probe(&sink); /* sampled frame: calibration */}QueryPerformanceCounter(&b);timerUs=std::min(timerUs,double(b.QuadPart-a.QuadPart)*us/64.0);}
                /* net sums: the gate was timed on every 8th call (scaled to all calls), both minus the scopes' own cost, never below 0; cpuDeferUs is their sum */
                const double gateUs=spellGateTimed?std::max(0.0,double(spellGateTicks)*us-double(spellGateTimed)*timerUs)*double(spellGateDraws)/double(spellGateTimed):0.0;
                const double flushUs=std::max(0.0,double(spellFlushTicks)*us-double(spellFlushes)*timerUs); /* hazard flushes of gate draws, all timed */
                const double recordUs=std::max(0.0,double(spellRecordTicks>=LONGLONG(phase.check)?spellRecordTicks-LONGLONG(phase.check):0)*us-double(spellRecords)*timerUs); /* the dirty cross-check's full build (sampled frames) is not part of the record time */
                const NorthlightSpellLayer::Layer::Memory spellMem=spellMemAtFrame; /* taken before the frame's trim/beginFrame released the chunks */
                /* cpuGateUs and cpuDeferUs (= gate + record) are ESTIMATES: the gate was timed on every 8th call (gateTimed of gateDraws) and scaled up, with the calibrated scope cost (timerScopeUs, the least of 5 probes) taken
                   off per scope and the record and flush time inside the timed calls taken out; cpuRecordUs is every record. cpuFlushUs is the (unscaled) time of the hazard flushes of gate draws; their save, upload and
                   restore are also in cpuSaveUs/cpuUploadUs/cpuRestoreUs and are not in cpuGateUs. */
                const NorthlightSpellFog::Frame spellFogNow=world?world->spellFogFrame():NorthlightSpellFog::Frame{}; /* fogTau: the optical depth at kDistance, fogS: the fold's in-scatter colour */
                logf("SPELLLAYER frame=%u mode=%s deferred=%u/%u/%u/%u fixed=%u replayed=%u fadeInPlace=%u orderBy=%u/%u/%u hazards=%s flushes=%u conflicts=%u conflictBytes=%llu materialized=%u records=%u recordHigh=%u replaySets=%u arenaHigh=%u replaySkipped=%u discarded=%u cooldown=%u cpuDeferUs=%.1f cpuReplayUs=%.1f capBy=%u/%u/%u/%u overflowAt=%u overflowCandidates=%u memKiB=%u uploadKiB=%u deltaWords=%llu cpuRecordUs=%.1f cpuGateUs=%.1f gateDraws=%u gateTimed=%u recordCalls=%u cpuFlushUs=%.1f timerScopeUs=%.3f drains=%u cpuSaveUs=%.1f cpuUploadUs=%.1f cpuRestoreUs=%.1f restoreSets=%u restoreFallbacks=%u texSplits=%u copiesAllowed=%u glowPasses=%u recordSlots=%llu dirtyMismatches=%u cpuCheckUs=%.1f stride0Refused=%u checkAllocFails=%u fogCapped=%u fogEntries=%u fogFlat=%u fogRefused=%u fogUnproven=%u fogNoRead=%u fogNoPsReg=%u fogOtherBlend=%u fogBareSkip=%u fogFit=%.5f,%.4f,%.3f fogT=%.3f fogTau=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f fogS=%.3f,%.3f,%.3f "
                     "window frames=%u deferring=%u cooldown=%u deferred=%u hazards=%s flushes=%u conflicts=%u overflowFrames=%u overflowCandidates=%u texSplits=%u drains=%u dirtyMismatches=%u",
                    frame,NorthlightSpellLayer::modeName(mode),c.deferred[0],c.deferred[1],c.deferred[2],c.deferred[3],c.fixed,c.replayedDraws,c.inPlace[3],c.orderBy[0],c.orderBy[1],c.orderBy[2],hazards,c.flushes,c.conflicts,(unsigned long long)c.conflictBytes,c.materialized,c.recorded,c.recordHigh,c.replaySets,c.arenaHigh,c.replaySkipped,c.discarded,spell.cooldownLeft(),
                    gateUs+recordUs,double(spellReplayTicks)*us,c.capBy[0],c.capBy[1],c.capBy[2],c.capBy[3],c.overflowAt,c.overflowCandidates,unsigned(spellMem.total()>>10),unsigned(spellMem.uploads>>10),(unsigned long long)c.deltaWords,recordUs,gateUs,spellGateDraws,spellGateTimed,spellRecords,flushUs,timerUs,
                    c.drains,double(phase.save)*us,double(phase.upload)*us,double(phase.restore)*us,c.restoreSets,c.restoreFallbacks,c.texSplits,spellCopiesAllowed,spellGlowPasses,(unsigned long long)c.recordSlots,c.dirtyMismatches,double(phase.check)*us,c.stride0Refused,c.checkAllocFails,c.fogCapped,c.fogEntries,c.fogFlat,c.fogRefused,c.fogUnproven,c.fogNoRead,c.fogNoPsReg,c.fogOtherBlend,c.fogBareSkip,spell.fogLastFit()[0],spell.fogLastFit()[1],spell.fogLastFit()[2],spellFogNow.transmittance(NorthlightSpellFog::kRange),spellFogNow.tau[0],spellFogNow.tau[1],spellFogNow.tau[2],spellFogNow.tau[3],spellFogNow.tau[4],spellFogNow.tau[5],spellFogNow.scatter[0],spellFogNow.scatter[1],spellFogNow.scatter[2],
                    spellWinFrames,spellWinDeferring,spellWinCooldown,spellWin.totalDeferred(),winHazards,spellWin.flushes,spellWin.conflicts,spellWin.overflowFrames,spellWin.overflowCandidates,spellWin.texSplits,spellWin.drains,spellWin.dirtyMismatches);
                spellWin=NorthlightSpellLayer::Counters{};spellWinFrames=spellWinDeferring=spellWinCooldown=0;
            }
            {const NorthlightSpellLayer::Layer::FogSample* fs=nullptr;const unsigned fn=spell.takeFogSamples(fs); /* SPELLFOG: the first 16 entries per sub-class and kind (ramp, flat, refused) and session; the game's fog constant and colour, what the record carries instead */
             if(diagnostics())for(unsigned i=0;i<fn;++i){const auto& x=fs[i];
                 logf("SPELLFOG frame=%u sub=%u kind=%s vs=%016llx game=%.5f,%.4f,%.3f gameColor=%.3f,%.3f,%.3f emit=%.5f,%.4f,%.3f emitColor=%.3f,%.3f,%.3f",frame,x.sub,x.kind==1?"flat":x.kind==2?"refused":"ramp",(unsigned long long)x.vsHash,x.game[0],x.game[1],x.game[2],x.hasColor?x.gameColor[0]:0.f,x.hasColor?x.gameColor[1]:0.f,x.hasColor?x.gameColor[2]:0.f,x.emit[0],x.emit[1],x.emit[2],x.hasColor?x.emitColor[0]:0.f,x.hasColor?x.emitColor[1]:0.f,x.hasColor?x.emitColor[2]:0.f);}}
            {NorthlightSpellLayer::DeltaDiff dd;if(spell.takeDirtyMismatch(dd)&&diagnostics()) /* once per session: the synced-bit record disagreed with the full compare (a setter that does not clear its bit?) */
                logf("SPELLDIRTY frame=%u kind=%s index=%u dirty=0x%llx full=0x%llx dirtyRecord=off",frame,dd.kind,dd.index,(unsigned long long)dd.dirty,(unsigned long long)dd.full);}
            {const bool next=diagnostics()&&NorthlightRenderThreadProbe::sampleFrame(frame+1);spell.dirtyCheck(next);} /* the next frame is sampled: cross-check the dirty record on it */
            spellReplayTicks=spellRecordTicks=spellGateTicks=spellFlushTicks=0;spellGateDraws=spellGateTimed=spellRecords=spellFlushes=spellCopiesAllowed=spellGlowPasses=0;spell.clearPhaseTicks();
            if(spellTraceFrame){logf("SPELLTRACE end frame=%u left=%u",frame,spellTraceLeft-1);spellTraceFrame=false;if(spellTraceLeft)--spellTraceLeft;}
            spellTraceWindow=spellTraceLeft&&diagnostics()&&frame+1>=300;
        });
    }
    // 0.3.196 (task 12): beforeDraw's world depth step (extracted unchanged for testing). False: the draw is rejected (beforeDraw returns).
    bool bindWorldDepth(const D3DSURFACE_DESC& desc){
        IDirect3DSurface9* ds=nullptr;D3DSURFACE_DESC dd;
        // 0.3.196 (task 12): the bound depth is the one worldDepth already holds (a reference, so same object and desc): reuse its cached desc, keep the reference.
        const bool sameDepth=worldDepth&&worldDepthDescKnown&&ext->peekDepthStencilSurface(ds)&&ds==worldDepth;
        if(sameDepth){ds=nullptr;dd=worldDepthDesc;}
        else{
            ds=nullptr;
            if (FAILED(ext->GetDepthStencilSurface(&ds)) || !ds) {++depthRejects;return false;}
            ds->GetDesc(&dd);
        }
        if (dd.Width!=desc.Width || dd.Height!=desc.Height) {++depthRejects;drop(ds);return false;}
        if (dd.Format!=D3DFMT_D24S8 && dd.Format!=D3DFMT_D24X8 && dd.Format!=(D3DFORMAT)MAKEFOURCC('I','N','T','Z')) {
            logf("DISABLED: unsupported world depth format %u",unsigned(dd.Format));failed=true;drop(ds);return false;
        }
        if(!sameDepth){earlyCrowd.invalidate();drop(worldDepth);worldDepthDescKnown=false;worldDepth=ds;worldDepthDesc=dd;worldDepthDescKnown=true;}
        return true;
    }
    // Floating names use a stock UI shader, a shader proven by an earlier HDR UI draw,
    // or the active fallback's learned shader. Font mods can use distinct shaders for
    // scalable UI and text; all still undergo nameMaskDecide's perspective/blend tests.
    bool uiTextVs(IDirect3DVertexShader9* vs,int entry)const{return (entry&kTagMask)==2||(entry&kUiTextTag)||(vs&&uiFallback.armed()&&reinterpret_cast<std::uintptr_t>(vs)==uiFallback.learnedVs());}
    void observeNativeShadow(IDirect3DVertexShader9* vs,const VsClass& vc){
        if(!vc.nativeShadow||!nativeShadowLimiter.take(diagnostics(),NorthlightRenderThreadProbe::profiling(),frame,*vc.nativeShadow))return;
#ifdef NORTHLIGHT_M2_RECEIVER
        profiledReceiverFrame=false;
#endif
        const auto hash=vsHashes.find(vs);const bool active=mirrorState.active();
        const auto sample=NorthlightNativeShadow::sample(*vc.nativeShadow,mirrorState.vsFloat,mirrorState.vsFloatKnown,active,
            frame,drawCalls-frameStartDrawCalls,hash==vsHashes.end()?0:hash->second);
        unsigned char bytes[NorthlightNativeShadow::SerializedBytes];size_t written=0;
        if(!NorthlightNativeShadow::serialize(sample,bytes,sizeof bytes,written))return;
        char hex[2*sizeof bytes+1];static constexpr char digits[]="0123456789abcdef";
        for(size_t i=0;i<written;++i){hex[2*i]=digits[bytes[i]>>4];hex[2*i+1]=digits[bytes[i]&15];}hex[2*written]=0;
        // Pre-capture observation is not proof of submission or a world-space pose.
        const bool rt=active&&mirrorState.targetKnown[0],ds=active&&mirrorState.depthKnown,vp=active&&mirrorState.viewportKnown;
        logf("NATIVE_SHADOW observe device=%ld frame=%u frameDomain=renderer draw=%u event=pre-capture tickNs=%llu sm=%u skin=%u mirror=%u knownRows=%03x finiteRows=%03x rtKnown=%u rt=%p depthKnown=%u depth=%p viewportKnown=%u viewport=%lu,%lu,%lu,%lu,%.9g,%.9g projectionValid=%u terrainSeen=%u applied=%u worldSpace=unknown poseComplete=0 sampleNSH1=%s",
            diagnosticId,frame,sample.draw,(unsigned long long)NorthlightStream::nowNs(),sample.proof.major,unsigned(sample.proof.skin),unsigned(active),sample.knownRows,sample.finiteRows,
            unsigned(rt),rt?static_cast<void*>(mirrorState.targets[0]):nullptr,unsigned(ds),ds?static_cast<void*>(mirrorState.depth):nullptr,unsigned(vp),
            vp?mirrorState.viewport.X:0ul,vp?mirrorState.viewport.Y:0ul,vp?mirrorState.viewport.Width:0ul,vp?mirrorState.viewport.Height:0ul,
            vp?mirrorState.viewport.MinZ:0.f,vp?mirrorState.viewport.MaxZ:0.f,unsigned(projectionValid),unsigned(terrain),unsigned(applied),hex);
    }
    void observeNativeLocalLights(IDirect3DVertexShader9* vs,const VsClass& vc){
        if(mirrorState.vsFloatWriteObservation&&world&&world->hasContext())mirrorState.setVsFloatWriteObservation(false);
        if(!sampled()||(!vc.skinned&&vc.family!=3)||!world||world->hasContext())return;
        const auto hash=vsHashes.find(vs);const auto reads=shaderReads.find(static_cast<void*>(vs));
        const bool exact=reads!=shaderReads.end()&&reads->second.exact&&reads->second.vertex;
        const uint16_t used=exact?uint16_t((reads->second.f[0]>>17)&0x7ff):0;
        NorthlightNativeLocalLight::Sample sample;
        if(!nativeLocalLightProbe.sample(true,false,true,mirrorState.active(),frame,hash==vsHashes.end()?0:hash->second,
                mirrorState.vsFloat,mirrorState.vsFloatKnown,mirrorState.vsFloatWritten,used,exact,sample))return;
        if(nativeLocalLightProbe.full())mirrorState.setVsFloatWriteObservation(false);
        char bank[353];static constexpr char digits[]="0123456789abcdef";
        for(unsigned i=0;i<44;++i){uint32_t bits;std::memcpy(&bits,&sample.rows[i/4][i%4],4);
            for(unsigned n=0;n<8;++n)bank[8*i+n]=digits[(bits>>(28-4*n))&15];}bank[352]=0;
        if(sampled())logf("NATIVE_LOCAL_LIGHT frame=%u draw=%u event=pre-capture contextKnown=0 terrainSeen=%u vs=%016llx shaderReadsExact=%u readRows=%03x knownRows=%03x getRows=%03x writtenRows=%03x finiteRows=%03x bank=c17..27 encoding=44-f32-u32hex slotLimit=4 submission=unproven modelIdentity=unknown values=%s",
            frame,drawCalls-frameStartDrawCalls,unsigned(terrain),(unsigned long long)(hash==vsHashes.end()?0:hash->second),unsigned(exact),unsigned(used),unsigned(sample.known),unsigned(sample.fromGet),unsigned(sample.fromWrite),unsigned(sample.finite),bank);
    }
    void beginTerrainDepth(){
        // A terrain write after the early resolve must still reopen the depth capture.
        if(captured&&earlyDepth.earlyCaptured){earlyDepth.undo();++earlyResolveUndone;++earlyResolveUndoneTotal;}
        if(captured&&aoActorOn)aoActorMask->resume();
        terrain=true;captured=false;
    }
    void beforeDraw(IDirect3DVertexShader9* vs) {
        syncNativeShadowMode();
        const VsClass& vc=classifyVs(vs); const int entry=vc.entry; int tag=entry&kTagMask;
        observeNativeShadow(vs,vc);
        observeNativeLocalLights(vs,vc);
        drawWaterVS=(entry&kWaterTag)!=0;drawUiHashVS=uiTextVs(vs,entry);
        bool wmo=tag!=1&&vc.wmo;if(gateFrame&&wmo)++gateCounts.wmo;
        if(wmo&&projectionValid&&world->hasContext()&&world->hasOriginalFog())return;
        const bool model=tag!=1&&!wmo&&vc.skinned&&(!projectionValid||!world->hasContext());
        if (tag==1||wmo||model) {
            if(tag==1){
                ++terrainDraws;
                if(terrainSubmitDraw&&terrainDraws-terrainSubmitBase==terrainSubmitDraw&&projectionValid&&!menuScene)
                    submitSceneBeforeEffects(SceneBoundary::Terrain);
                if(terrain&&projectionValid&&!menuScene&&worldDepthDescKnown&&terrainAdmission.depth==worldDepth&&
                   world&&world->hasContext()&&world->hasOriginalFog()&&
                   terrainAdmission.matches(mirrorState)){
                    beginTerrainDepth();
                    uiFallbackDraw(vc,vs);
                    return;
                }
            }
            terrainAdmission.target=nullptr;
            drop(terrainAdmissionTarget.p);
            NorthlightDrawSnapshot::Ref<IDirect3DSurface9> target;
            if(tag==1&&ext->peekRenderTarget(0,target.p))target.p->AddRef();
            D3DSURFACE_DESC desc={};D3DVIEWPORT9 viewport={};
            if (!fullViewport(desc,&viewport)) return;
            bool screenModel=false;
            if(model||wmo){
                DWORD z=FALSE,zf=D3DCMP_ALWAYS;
                if(FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(ext->GetRenderState(D3DRS_ZFUNC,&zf)))return;
                const bool mainWorld=NorthlightWorldDrawDomain::mainWorldDraw(z,zf,viewport.MinZ,viewport.MaxZ);
                screenModel=!mainWorld&&model&&!world->hasContext()&&NorthlightWorldDrawDomain::menuModelDraw(z,zf,viewport.MinZ,viewport.MaxZ,hdrBackTarget());
                if(!mainWorld&&!screenModel)return;
                if(screenModel&&menuScene&&projectionValid){world->menuContext(vs);return;}
            }
            float rows[16],forward;
            Projection nextProjection;
            if (!readProjection(wmo||model,rows,nextProjection,forward)) {
                if (++projectionRejects==1) {
                    float p[16]={};ext->GetVertexShaderConstantF(4,p,4);
                    logf("Projection rejected: [%g %g %g %g] [%g %g %g %g] [%g %g %g %g] [%g %g %g %g]",p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8],p[9],p[10],p[11],p[12],p[13],p[14],p[15]);
                }
                return;
            }
            bool depthChecked=false,depthAccepted=false;
            const auto admitDepth=[&]{
                if(!depthChecked){depthChecked=true;depthAccepted=bindWorldDepth(desc);}
                return depthAccepted;
            };
            // Commit the WMO view only after admitting the depth of the same
            // main-target draw. Legacy clients may still need a later recovery.
            if(wmo&&(!hdrBackTarget()||(!world->wmoContext(vs,rows,admitDepth)&&
               !(contactAO||worldDebug==SsaoView||world->frameRequirements().fog||world->frameRequirements().sky||world->frameRequirements().weather))))return;
            if(model&&!screenModel&&!world->modelContext(vs))return;
            if(screenModel)world->menuContext(vs);
            if(tag==1&&world)world->terrainContext();
            if(!admitDepth())return;
            nearZ=nextProjection.nearZ;farZ=nextProjection.farZ;
            scaleX=nextProjection.scaleX;scaleY=nextProjection.scaleY;fogForward=forward;
            worldMinDepth=viewport.MinZ;worldMaxDepth=viewport.MaxZ;
            if(autoBump)autoBump->setProjection(scaleX,scaleY,fogForward);
            projectionValid=true;
            menuScene=screenModel;
            if(!screenModel){skyProjectionWidth=desc.Width;skyProjectionHeight=desc.Height;}
            if(menuScene&&sampled())logf("MENU scene admitted frame=%u effects=%s depthRange=%.9g..%.9g",frame,world->hasContext()?"scene-pipeline":"screen-only",worldMinDepth,worldMaxDepth);
            beginTerrainDepth();
            if(resources(desc.Width,desc.Height,desc.Format)&&target.p&&world&&world->hasContext()&&world->hasOriginalFog()){
                NorthlightDrawPreparation::TerrainAdmission proof;
                proof.target=target.p;proof.depth=worldDepth;proof.viewport=viewport;
                std::memcpy(proof.projection,rows,sizeof rows);
                if(proof.matches(mirrorState)){
                    std::swap(terrainAdmissionTarget.p,target.p);
                    terrainAdmission=proof;
                }
            }
            if(gateFrame)++gateCounts.fullPasses;
        } else if (tag==2) {
            ++uiDraws;
            if(!terrain&&!skySeen)return; // Login/loading UI can use stock shaders even when the in-world UI is replaced by a font mod.
            ++uiAfterTerrain;
            // Fonts can use a rare PS on the stock UI VS. Confirm screen-space
            // state and the main target instead of filtering the text shader.
            DWORD zw=1,zf=D3DCMP_ALWAYS,z=1;float rows[16];D3DSURFACE_DESC desc{};
            if (SUCCEEDED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&zw)) &&
                (!zFuncAware||(SUCCEEDED(ext->GetRenderState(D3DRS_ZFUNC,&zf))&&SUCCEEDED(ext->GetRenderState(D3DRS_ZENABLE,&z)))) &&
                SUCCEEDED(ext->GetVertexShaderConstantF(0,rows,4)) &&
                NorthlightUiBoundary::accepts(zw!=0,rows,zf==D3DCMP_ALWAYS,z!=0) &&
                fullViewport(desc,nullptr,true)&&hdrBackTarget()&&(!hdr.active||hdrUiInputs())){
                hashBoundaryThisFrame=true;
                if(sampled()){DWORD z=0,zw=0,blend=0;ext->GetRenderState(D3DRS_ZENABLE,&z);ext->GetRenderState(D3DRS_ZWRITEENABLE,&zw);ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend);
                    logf("EFFECT boundary frame=%u draw=%u kind=ui z=%lu zwrite=%lu blend=%lu",frame,drawCalls,(unsigned long)z,(unsigned long)zw,(unsigned long)blend);}
                renderEffects();spellReplay();
            }
        }
        if(tag!=1&&tag!=2&&!vc.world&&!vc.wmo&&!vc.skinned&&!(entry&kWaterTag)&&(terrain||skySeen)&&!applied&&orthographicUiGeometry()&&hdrUiInputs()){
            // A full-size offscreen pass can share the UI shaders. It must not
            // replace the HDR scene or close capture before the actual UI.
            D3DSURFACE_DESC desc{};if(fullViewport(desc,nullptr,true)&&hdrBackTarget()){
                hdrAtUiBoundary=true;
                if(sampled())logf("EFFECT boundary frame=%u draw=%u kind=orthographic-ui",frame,drawCalls);
                renderEffects();spellReplay();
            }
        }
        uiFallbackDraw(vc,vs);
    }
    // 0.3.203 (task 17): fallback boundary for font mods that replace the UI VS and PS (or only the PS): the first screen-space draw after the world with
    // ZWRITE off, full-target viewport and ortho rows, by a VS learned over 120 frames without a hash boundary. Every PS on that UI VS is eligible,
    // including infrequent FPS text. UI can disable Z or use ZFUNC ALWAYS.
    // On stock the whole step is one bool test per draw: collecting() needs two world frames in a row without the hash boundary, and the first one disarms it for good.
    void uiFallbackDraw(const VsClass& vc,IDirect3DVertexShader9* vs){
        const auto remembered=NorthlightUiBoundary::rememberedVsHash.load(std::memory_order_relaxed);
        if((!uiFallback.collecting()&&(!remembered||uiFallback.disarmed()))||(!terrain&&!skySeen)||applied||hashBoundaryThisFrame||fallbackBoundaryThisFrame||vc.wmo)return;
        if(vc.world||drawWaterVS)return;
        const bool armed=uiFallback.armed();
        bool restore=false;if(!armed&&remembered){const auto known=vsHashes.find(vs);restore=known!=vsHashes.end()&&known->second==remembered;}
        if(!armed&&!restore&&!uiFallback.collecting())return;
        if(!armed&&(!enabled||failed))return; /* learning counts only frames that would draw effects (endFrame: Neutral) */
        IDirect3DPixelShader9* ps=nullptr;
        const bool borrowed=ext->peekPixelShader(ps); // identity lookup only
        if(!borrowed&&FAILED(ext->GetPixelShader(&ps)))return;
        const std::uintptr_t vsId=reinterpret_cast<std::uintptr_t>(vs),psId=reinterpret_cast<std::uintptr_t>(ps);
        if(!borrowed)drop(ps);
        if(armed&&!uiFallback.isBoundary(vsId,psId))return;
        DWORD zw=0;if(FAILED(ext->GetRenderState(D3DRS_ZWRITEENABLE,&zw)))return;
        DWORD zf=D3DCMP_ALWAYS,z=1;if(zFuncAware&&(FAILED(ext->GetRenderState(D3DRS_ZFUNC,&zf))||FAILED(ext->GetRenderState(D3DRS_ZENABLE,&z))))return;
        float c[16]={};if(FAILED(ext->GetVertexShaderConstantF(0,c,4)))return;
        if(!NorthlightUiBoundary::accepts(zw!=0,c,zf==D3DCMP_ALWAYS,z!=0)){if(!armed){triageVs=vs;triagePs=ps;triageZw=zw;for(int i=0;i<4;++i)triageC3[i]=c[12+i];++triageDraws;}return;}
        D3DSURFACE_DESC desc={};
        if(!fullViewport(desc,nullptr,true)||!hdrBackTarget()||(hdr.active&&!hdrUiInputs()))return; // Offscreen UI and HDR scene postprocessing are not UI boundaries.
        if(!armed&&!restore){uiFallback.noteCandidate(vsId,psId);return;}
        if(!armed){if(!uiFallback.restore(vsId,psId))return;uiFallbackPublish();logf("EFFECT boundary fallback restored from previously learned shader");}
        fallbackBoundaryThisFrame=true;++uiFallbackBoundaries;
        if(sampled()){DWORD z=0,blend=0;ext->GetRenderState(D3DRS_ZENABLE,&z);ext->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend);
            logf("EFFECT boundary frame=%u draw=%u kind=ui-fallback z=%lu zwrite=%lu blend=%lu",frame,drawCalls,(unsigned long)z,(unsigned long)zw,(unsigned long)blend);}
        renderEffects();spellReplay();
    }
    unsigned long long uiFallbackVsHash(std::uintptr_t id)const{auto it=vsHashes.find(reinterpret_cast<IDirect3DVertexShader9*>(id));return it==vsHashes.end()?0ull:(unsigned long long)it->second;}
    // The one writer of NorthlightStream::learnedUiVsHash (read by StreamDevice::onDraw on the game thread): the learned VS hash while armed, else 0.
    // Called after every change of uiFallback's state.
    void uiFallbackPublish(){
        const std::uint64_t want=uiFallback.armed()?uiFallbackVsHash(uiFallback.learnedVs()):0;
        if(want)NorthlightUiBoundary::rememberedVsHash.store(want,std::memory_order_relaxed);
        if(want!=uiFallbackPublished){uiFallbackPublished=want;NorthlightStream::learnedUiVsHash.store(want,std::memory_order_relaxed);}
    }
    template<class T> void uiFallbackForget(T* obj){uiFallback.forget(reinterpret_cast<std::uintptr_t>(obj));uiFallbackPublish();}
    // 0.3.203 (task 17): per-frame fallback bookkeeping, before clearFrame() resets terrain/applied.
    void uiFallbackEndFrame(){
        using K=NorthlightUiBoundary::Arming::FrameKind;
        if(uiFallback.disarmed()){hashBoundaryThisFrame=fallbackBoundaryThisFrame=false;return;} /* stock after its first world boundary */
        const bool active=uiFallback.collecting(); /* stock never collects: its disarm below stays silent */
        const K kind=(!enabled||failed)?K::Neutral:hashBoundaryThisFrame?K::WorldHash:fallbackBoundaryThisFrame?K::WorldFallback:!terrain?K::NoWorld:applied&&!hdrPresentFallback?K::Neutral:K::WorldMissed;
        auto ph=[&](std::uintptr_t id){auto it=psHashes.find(reinterpret_cast<IDirect3DPixelShader9*>(id));return it==psHashes.end()?0ull:(unsigned long long)it->second;};
        auto result=uiFallback.endFrame(kind);
        uiFallbackPublish();
        if(uiFallback.disarmed()){
            if(active)logf("EFFECT boundary fallback disarmed: stock UI shaders seen frame=%u where=world",frame);
            hashBoundaryThisFrame=fallbackBoundaryThisFrame=false;return;
        }
        if(result==NorthlightUiBoundary::Arming::Result::Armed)
            logf("EFFECT boundary fallback active: UI shaders replaced by another module vs=%016llx ps=%016llx draws/frame=%.1f",uiFallbackVsHash(uiFallback.learnedVs()),ph(uiFallback.learnedPs(0)),double(uiFallback.drawsPerFrame()));
        else if(result==NorthlightUiBoundary::Arming::Result::Lost)logf("EFFECT boundary fallback lost; relearning");
        if(uiFallback.learning()&&uiFallback.missedWorldFrames()>=600&&!uiFallbackNoCandidateLogged){
            uiFallbackNoCandidateLogged=true;
            logf("EFFECT boundary fallback: no candidate missedWorldFrames=%u dropped=%u triageDraws=%u triage vs=%016llx ps=%016llx zwrite=%lu c3=[%g %g %g %g]",uiFallback.missedWorldFrames(),uiFallback.droppedPairs(),triageDraws,
                uiFallbackVsHash(reinterpret_cast<std::uintptr_t>(triageVs)),ph(reinterpret_cast<std::uintptr_t>(triagePs)),(unsigned long)triageZw,triageC3[0],triageC3[1],triageC3[2],triageC3[3]);
            NorthlightUiBoundary::Arming::Pair top[3];const unsigned n=uiFallback.topCandidates(top,3);
            for(unsigned i=0;i<n;++i)logf("EFFECT boundary fallback candidate vs=%016llx ps=%016llx count=%u",uiFallbackVsHash(top[i].vs),ph(top[i].ps),top[i].count);
        }
        hashBoundaryThisFrame=fallbackBoundaryThisFrame=false;
    }
public:
    // 0.3.192 (CS): the replay thread takes over as owner thread (called on it, before its first command and before CreateDevice returns).
#if defined(NORTHLIGHT_WATER) && defined(_WIN64)
    void captureTideglass64(NorthlightTideglassX64::Inputs& inputs){
        if(!cooperativeWaterEnabled)return;
#ifdef NORTHLIGHT_NATIVE_GX
        const auto* frame=NorthlightNativeClient::currentFrame();
        if(!frame)return;
        inputs.mapId=frame->mapId;
        inputs.zoneId=frame->zoneId;
        inputs.modelMilliseconds=frame->modelMilliseconds;
        inputs.skyPaletteKnown=frame->skyPaletteKnown;
        if(inputs.skyPaletteKnown)std::copy_n(frame->skyPalette,6,inputs.skyPalette);
        if(std::isfinite(frame->liquidDepth)&&frame->liquidDepth>0&&frame->liquidDepth<=1024.f)
            inputs.camera=NorthlightTideglassX64::liquidKind(frame->liquidBank);
        inputs.cameraId=frame->liquidId;
        inputs.depth=frame->liquidDepth;
        inputs.transportCount=frame->transportCount;
        std::copy_n(frame->transports,frame->transportCount,inputs.transports);
        NorthlightNativeClient::Ship ships[16];
        const unsigned count=NorthlightNativeClient::copyShips(ships,unsigned(std::size(ships)));
        for(unsigned i=0;i<count;++i){
            const auto& ship=ships[i];
            inputs.ships[inputs.shipCount++]={ship.identity,{ship.position[0],ship.position[1],ship.position[2]},ship.speed};
        }
#else
        NorthlightTideglassX64::capture(inputs,[&](std::uintptr_t value){
            if(!value)return std::uintptr_t(0);
            if(auto raw=NorthlightStream::activeTextureIdentity(reinterpret_cast<const void*>(value)))return raw;
            const auto inner=reinterpret_cast<std::uintptr_t>(
                NorthlightStream::innerOfActive(reinterpret_cast<const void*>(value)));
            return mirrorResources.rawOf(inner,!mirrorState.enabled);
        });
#endif
    }
    std::shared_ptr<const NorthlightTideglassX64::Inputs> captureTideglass64(){
        if(!cooperativeWaterEnabled)return {};
        try{
            auto inputs=std::make_shared<NorthlightTideglassX64::Inputs>();
            captureTideglass64(*inputs);return inputs;
        }catch(const std::bad_alloc&){return {};}
    }
#endif
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
    WaterHostFrameRef captureNativeWater(const D3DVIEWPORT9& viewport,bool queued=false){
        if(!cooperativeWaterEnabled)return {};
        // Queued replay rejects every frame while caps are halved. Continue
        // tracking wakes and rain without publishing a partial packet.
        const bool historyOnly=queued&&deferWaterInputs.load(std::memory_order_acquire);
        WaterHostInputReader read=nullptr;
#ifdef NORTHLIGHT_X86_SNAPSHOT_COPY
        std::optional<NorthlightClientSnapshot::Scope> scope;
        if((selectedBackend==NorthlightBackend::Kind::Native||
            (queued&&NorthlightBackend::isPackagedDxvk(selectedBackend)))&&!useWineVirtualMemoryBias()){
            static thread_local NorthlightClientSnapshot::PageHints waterPages;
            scope.emplace(&waterPages);read=&NorthlightClientSnapshot::Scope::read;
        }
#endif
        return CaptureNorthlightWater(viewport,[](void* context,std::uintptr_t exposed)->std::uintptr_t{
            auto* owner=static_cast<Device*>(context);
            if(auto raw=NorthlightStream::activeTextureIdentity(reinterpret_cast<const void*>(exposed)))return raw;
            const auto inner=reinterpret_cast<std::uintptr_t>(
                NorthlightStream::innerOfActive(reinterpret_cast<const void*>(exposed)));
            return owner->mirrorResources.rawOf(inner,!owner->mirrorState.enabled);
        },this,read,historyOnly);
    }
#endif
    void adoptOwnerThread(){mirrorState.gate.ownerTid=MirrorGuard::threadId();}
#ifdef NORTHLIGHT_WATER
    // The host context is created by Begin on replay. Its Lost and Restored
    // callbacks reject calls from the device creator while replay is parked.
    void beforeCreatorReset(){
        cooperativeWater.Lost();
        waterResetOnReplay=true;
    }
    void afterCreatorReset(HRESULT hr){
        waterResetOnReplay=false;
        if(SUCCEEDED(hr))cooperativeWater.Restored();
    }
    void beforeCreatorRelease(){cooperativeWater.Shutdown();}
#endif
    void setNativeCaptureDiagnostic(bool enabled){nativeCaptureDiagnostic=enabled;}
    void startQaScene(HMODULE backendTracer=nullptr)noexcept try{
        wchar_t arm[MAX_PATH];
        const DWORD size=GetEnvironmentVariableW(L"NORTHLIGHT_QA_SCENE_ARM",arm,MAX_PATH);
#ifdef NORTHLIGHT_LIVE_QA
        if(NorthlightQaScene::inGame.load())qaSceneArm=(NorthlightLiveQa::run/L"qa-save").wstring();
        else
#endif
        {
            if(!size||size>=MAX_PATH)return;
            qaSceneArm.assign(arm,size);
        }
        if(backendTracer){
            const auto marker=GetProcAddress(backendTracer,"D3DPERF_SetMarker");
            if(!marker)return;
            static_assert(sizeof qaSceneMarker==sizeof marker);
            std::memcpy(&qaSceneMarker,&marker,sizeof marker);
            nativeCaptureDiagnostic=true;
        }
        qaScene.emplace();
        NorthlightQaScene::state.store(NorthlightQaScene::State::Recording);
    }catch(...){
        logf("QA_SCENE unavailable reason=initialization");
    }
    void recordQaScene(unsigned frame)noexcept try{
        using QaState=NorthlightQaScene::State;
        const auto current=NorthlightQaScene::state.load();
        if(current!=QaState::Recording&&current!=QaState::Requested){qaScene.reset();return;}
        const auto tick=GetTickCount64();
        if(qaSceneMarker){
            wchar_t text[48];
            swprintf(text,std::size(text),L"NLQA1;present=%u",frame);
            qaSceneMarker(0x4e4c0002,text);
        }
        if(tick>=qaSceneNextPoll){
            qaSceneNextPoll=tick+250;
            if(GetFileAttributesW(qaSceneArm.c_str())!=INVALID_FILE_ATTRIBUTES)NorthlightQaScene::requestSave();
        }
#ifdef NORTHLIGHT_LIVE_QA
        // The outer Present owns the live time window and final frame IDs.
        if(NorthlightQaScene::inGame.load()){
            if(NorthlightQaScene::state.load()==QaState::Requested){
                IDirect3DSurface9* back=nullptr;
                D3DSURFACE_DESC desc{};
                if(SUCCEEDED(ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back))&&back){
                    back->GetDesc(&desc);
                    back->Release();
                }
                NorthlightLiveQa::mark(desc);
                qaScene.reset();
            }
            return;
        }
#endif
        unsigned first=0;std::uint64_t duration=0;
        if(qaScene->present(frame,tick,NorthlightQaScene::state.load()==QaState::Requested,first,duration)){
            logf("QA_SCENE saved first=%u last=%u durationMs=%llu",first,frame,static_cast<unsigned long long>(duration));
            NorthlightQaScene::state.store(QaState::Saved);
            qaScene.reset();
        }
    }catch(...){
        qaScene.reset();
        NorthlightQaScene::state.store(NorthlightQaScene::State::Disabled);
        logf("QA_SCENE unavailable reason=recording");
    }
    // 0.3.192 (CS): direct replay (stream mode). The extension device runs the same MirrorDevice methods on the same real device and mirror as the
    // Device's own non-overridden ones; the replay thread calls it with RAW pointers for the methods the generator's DIRECT list names.
    IDirect3DDevice9* extensionDevice(){return ext;}
    void disableHdrStream(){hdr.stream=false;hdr.active=false;releaseHdrTargets();hdr.reason=hdr.ineligible();hdr.lastStatus=S_FALSE;reportHdrStatus();}
    // The backend object this Device would pass on for an exposed resource (what mirrorResources.unwrap / NorthlightTrackedBuffers::resolveInput
    // return), or nullptr when that is not a pure tracked unwrap: the stream then replays that proxy's calls through the Device.
    IUnknown* rawOfExposed(IUnknown* exposed,NorthlightStream::Kind kind){
        using K=NorthlightStream::Kind;if(!exposed)return nullptr;
        bool wrapped=false;
        if(kind==K::VertexBuffer){auto* raw=NorthlightTrackedBuffers::resolveInput(static_cast<IDirect3DVertexBuffer9*>(exposed),wrapped);return wrapped?static_cast<IUnknown*>(raw):nullptr;}
        if(kind==K::IndexBuffer){auto* raw=NorthlightTrackedBuffers::resolveInput(static_cast<IDirect3DIndexBuffer9*>(exposed),wrapped);return wrapped?static_cast<IUnknown*>(raw):nullptr;}
        return reinterpret_cast<IUnknown*>(mirrorResources.rawOf(reinterpret_cast<std::uintptr_t>(exposed),false));
    }
    bool setExclusiveOwner(bool on){if(!on){Guard mirrorLock(mirrorState.gate);mirrorState.finishDeferredTargets();if(modelNormals)modelNormals->setDeferredCapture(false);if(autoBump)autoBump->setTextureWriteGuard(false);}return mirrorState.gate.setExclusive(on);} /* 0.3.192 (CS): one thread makes every Device call (mirror_guard.h) */
    HRESULT STDMETHODCALLTYPE SetCursorProperties(UINT XHotSpot, UINT YHotSpot, IDirect3DSurface9* pCursorBitmap) override{Guard mirrorLock(mirrorState.gate);return ext->SetCursorProperties(XHotSpot, YHotSpot, mirrorResources.unwrap(pCursorBitmap));}
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT iSwapChain, UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface9** ppBackBuffer) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=iSwapChain==0&&Type==D3DBACKBUFFER_TYPE_MONO&&ppBackBuffer&&gameBackBuffer(iBackBuffer,ppBackBuffer)?S_OK:ext->GetBackBuffer(iSwapChain, iBackBuffer, Type, ppBackBuffer);if(SUCCEEDED(hr)){mirrorResources.wrap(ppBackBuffer);}return hr;}
#if defined(_WIN32) && !defined(_WIN64)
    NorthlightLegacyTarget legacyTarget;
    unsigned directLegacyTargets=0;
#endif
    HRESULT STDMETHODCALLTYPE CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DTexture9** ppTexture, HANDLE* pSharedHandle) override{
        Guard mirrorLock(mirrorState.gate);
#if defined(_WIN32) && !defined(_WIN64)
        const bool promoted=legacyTarget.matches(Width,Height,Levels,Usage,Format,Pool,pSharedHandle);
        if(promoted)Format=D3DFMT_A8R8G8B8;
#endif
        HRESULT hr=ext->CreateTexture(Width, Height, Levels, Usage, Format, Pool, ppTexture, pSharedHandle);
#if defined(_WIN32) && !defined(_WIN64)
        if(promoted&&diagnostics()&&++directLegacyTargets==1)logf("DXVK target 2048x2048 A4R4G4B4 -> A8R8G8B8 direct hr=0x%08lx",(unsigned long)hr);
#endif
        if(SUCCEEDED(hr)){NorthlightReplayDrawState::noteTextureFormat(Format);weatherDetect.noteCreate(static_cast<IDirect3DBaseTexture9*>(*ppTexture),Width,Height,Levels,Format); /* 0.3.198 (rain): the raw pointer, before wrap */mirrorResources.wrap(ppTexture);}return hr;}
    HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DVolumeTexture9** ppVolumeTexture, HANDLE* pSharedHandle) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateVolumeTexture(Width, Height, Depth, Levels, Usage, Format, Pool, ppVolumeTexture, pSharedHandle);if(SUCCEEDED(hr)){NorthlightReplayDrawState::noteTextureFormat(Format);weatherDetect.forget(static_cast<IDirect3DBaseTexture9*>(*ppVolumeTexture)); /* 0.3.198 (rain): address reuse */mirrorResources.wrap(ppVolumeTexture);}return hr;}
    HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DCubeTexture9** ppCubeTexture, HANDLE* pSharedHandle) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateCubeTexture(EdgeLength, Levels, Usage, Format, Pool, ppCubeTexture, pSharedHandle);if(SUCCEEDED(hr)){NorthlightReplayDrawState::noteTextureFormat(Format);weatherDetect.forget(static_cast<IDirect3DBaseTexture9*>(*ppCubeTexture)); /* 0.3.198 (rain): address reuse */mirrorResources.wrap(ppCubeTexture);}return hr;}
    HRESULT STDMETHODCALLTYPE CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, WINBOOL Lockable, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateRenderTarget(Width, Height, Format, MultiSample, MultisampleQuality, Lockable, ppSurface, pSharedHandle);
        if(SUCCEEDED(hr)){
            mirrorResources.wrap(ppSurface);
            if(Lockable&&ppSurface)mirrorResources.markReadableTarget(*ppSurface);
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, WINBOOL Discard, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override{Guard mirrorLock(mirrorState.gate);{const D3DFORMAT upgraded=D3DFORMAT(NorthlightStream::upgradedDepthFormat(unsigned(Format)));if(upgraded!=Format){Format=upgraded;static bool logged=false;if(!logged){logged=true;logf("NAMEMASK depth upgraded D24X8->D24S8 where=CreateDepthStencilSurface");}}} /* 0.3.212 (task 32): depthUpgrade is set only with NameMask on, as on the StreamDevice path */HRESULT hr=ext->CreateDepthStencilSurface(Width, Height, Format, MultiSample, MultisampleQuality, Discard, ppSurface, pSharedHandle);if(SUCCEEDED(hr)){mirrorResources.wrap(ppSurface);}return hr;}
    HRESULT STDMETHODCALLTYPE UpdateSurface(IDirect3DSurface9 *src_surface, const RECT *src_rect, IDirect3DSurface9 *dst_surface, const POINT *dst_point) override{Guard mirrorLock(mirrorState.gate);if(autoBump)autoBump->beforeDepthChange();rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */IDirect3DSurface9* rawSource=mirrorResources.unwrap(src_surface);IDirect3DSurface9* rawDestination=mirrorResources.unwrap(dst_surface);const bool clearHybridNormals=modelNormals&&modelNormals->nativeSurfaceWrite(rawDestination);const HRESULT sync=hdrLogicalCopy("UpdateSurface",rawSource,rawDestination);if(FAILED(sync)){return sync;}if(rawDestination&&rawDestination==worldDepth)earlyCrowd.invalidate();if(spellOn)spellCopy(rawSource,rawDestination);const HRESULT result=ext->UpdateSurface(rawSource,src_rect,rawDestination,dst_point);NorthlightMaterialHeight::copiedSurface(rawSource,src_rect,rawDestination,dst_point,SUCCEEDED(result));if(SUCCEEDED(result)){if(clearHybridNormals)modelNormals->clearHybridDepthCopy();effectCoverage.colorWrite(rawDestination);skyLayers.colorWrite(reinterpret_cast<std::uintptr_t>(rawDestination));}return hdrCopyResult(result,rawDestination);}
    HRESULT STDMETHODCALLTYPE UpdateTexture(IDirect3DBaseTexture9* pSourceTexture, IDirect3DBaseTexture9* pDestinationTexture) override{Guard mirrorLock(mirrorState.gate);if(autoBump)autoBump->beforeDepthChange();rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */IDirect3DBaseTexture9* rawDestination=mirrorResources.unwrap(pDestinationTexture);if(spellOn)spellTextureWrite(static_cast<void*>(rawDestination));auto* rawSource=mirrorResources.unwrap(pSourceTexture);const HRESULT result=ext->UpdateTexture(rawSource,rawDestination);NorthlightMaterialHeight::copiedTexture(rawSource,rawDestination,SUCCEEDED(result));return result;}
    HRESULT STDMETHODCALLTYPE GetRenderTargetData(IDirect3DSurface9* pRenderTarget, IDirect3DSurface9* pDestSurface) override{Guard mirrorLock(mirrorState.gate);rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */IDirect3DSurface9* rawSource=mirrorResources.unwrap(pRenderTarget);IDirect3DSurface9* rawDestination=mirrorResources.unwrap(pDestSurface);
        // Explicit FP16 captures return linear scRGB. A full-size CPU
        // screenshot receives the composited UI as encoded SDR. Texture
        // copies for in-game effects retain the ungraded scene.
        IDirect3DSurface9* resolved=nullptr;
        if(hdr.active&&hdrUiPhase&&rawSource==hdrLegacyBack&&rawDestination){D3DSURFACE_DESC desc{};if(SUCCEEDED(rawDestination->GetDesc(&desc))&&desc.Format==D3DFMT_A16B16G16R16F){
            rawSource=hdrPresentBack;HRESULT hr=rawSource->GetDesc(&desc);if(FAILED(hr))return hr;
            // Return linear scRGB without changing the domain of later UI draws.
            if(hdrFrame.nativeUiActive()||desc.MultiSampleType!=D3DMULTISAMPLE_NONE){
                hr=ext->CreateRenderTarget(desc.Width,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr);
                if(SUCCEEDED(hr))hr=hdrFrame.nativeUiActive()?hdrResolveUi(resolved):ext->StretchRect(rawSource,nullptr,resolved,nullptr,D3DTEXF_NONE);
                if(FAILED(hr)){drop(resolved);return hr;}rawSource=resolved;
            }
        }else if(hdrScreenshot(rawSource)&&desc.Format==hdr.logical.BackBufferFormat&&
                 desc.Width==hdr.logical.BackBufferWidth&&desc.Height==hdr.logical.BackBufferHeight&&
                 desc.Pool==D3DPOOL_SYSTEMMEM&&hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE){
            HRESULT hr=ext->CreateRenderTarget(desc.Width,desc.Height,desc.Format,D3DMULTISAMPLE_NONE,0,FALSE,&resolved,nullptr);
            if(SUCCEEDED(hr))hr=hdrResolveUi(resolved,true);
            if(FAILED(hr)){drop(resolved);return hr;}
            rawSource=resolved;
        }}
        const HRESULT sync=hdrLogicalCopy("GetRenderTargetData",rawSource,rawDestination);if(FAILED(sync)){drop(resolved);return sync;}if(rawDestination&&rawDestination==worldDepth)earlyCrowd.invalidate();if(spellOn)spellCopy(rawSource,rawDestination);const HRESULT hr=ext->GetRenderTargetData(rawSource,rawDestination);drop(resolved);return hdrCopyResult(hr,rawDestination);}
    HRESULT STDMETHODCALLTYPE GetFrontBufferData(UINT iSwapChain, IDirect3DSurface9* pDestSurface) override{Guard mirrorLock(mirrorState.gate);return ext->GetFrontBufferData(iSwapChain, mirrorResources.unwrap(pDestSurface));}
    HRESULT STDMETHODCALLTYPE StretchRect(IDirect3DSurface9 *src_surface, const RECT *src_rect, IDirect3DSurface9 *dst_surface, const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter) override{Guard mirrorLock(mirrorState.gate);if(autoBump)autoBump->beforeDepthChange();rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */IDirect3DSurface9* rawSource=mirrorResources.unwrap(src_surface);IDirect3DSurface9* rawDestination=mirrorResources.unwrap(dst_surface);const bool clearHybridNormals=modelNormals&&modelNormals->nativeSurfaceWrite(rawDestination);
        // MSAA clients resolve screenshots to a lockable standalone RT.
        const auto whole=[&](const RECT* r){
            return !r||(!r->left&&!r->top&&r->right==LONG(hdr.logical.BackBufferWidth)&&r->bottom==LONG(hdr.logical.BackBufferHeight));
        };
        if(hdrScreenshot(rawSource)&&rawDestination&&whole(src_rect)&&whole(dst_rect)&&mirrorResources.readableTarget(dst_surface)){
            D3DSURFACE_DESC desc{};
            if(SUCCEEDED(rawDestination->GetDesc(&desc))&&desc.Format==hdr.logical.BackBufferFormat&&
               desc.Width==hdr.logical.BackBufferWidth&&desc.Height==hdr.logical.BackBufferHeight&&
               desc.MultiSampleType==D3DMULTISAMPLE_NONE)return hdrResolveUi(rawDestination,true);
        }
        const HRESULT sync=hdrLogicalCopy("StretchRect",rawSource,rawDestination);if(FAILED(sync)){return sync;}if(rawDestination&&rawDestination==worldDepth)earlyCrowd.invalidate();if(spellOn)spellCopy(rawSource,rawDestination);const HRESULT hr=ext->StretchRect(rawSource, src_rect, rawDestination, dst_rect, filter);if(SUCCEEDED(hr)){if(clearHybridNormals)modelNormals->clearHybridDepthCopy();effectCoverage.colorWrite(rawDestination);skyLayers.colorWrite(reinterpret_cast<std::uintptr_t>(rawDestination));}return hdrCopyResult(hr,rawDestination);}
    HRESULT STDMETHODCALLTYPE ColorFill(IDirect3DSurface9 *surface, const RECT *rect, D3DCOLOR color) override{Guard mirrorLock(mirrorState.gate);rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */IDirect3DSurface9* rawSurface=mirrorResources.unwrap(surface);if(modelNormals)modelNormals->nativeSurfaceWrite(rawSurface);const HRESULT sync=hdrLogicalCopy("ColorFill",nullptr,rawSurface);if(FAILED(sync))return sync;if(spellOn)spellCopy(nullptr,rawSurface);const HRESULT hr=ext->ColorFill(rawSurface, rect, color);if(SUCCEEDED(hr)){effectCoverage.colorWrite(rawSurface);skyLayers.colorWrite(reinterpret_cast<std::uintptr_t>(rawSurface));}return hdrCopyResult(hr,rawSurface);}
    HRESULT STDMETHODCALLTYPE CreateOffscreenPlainSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DPOOL Pool, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateOffscreenPlainSurface(Width, Height, Format, Pool, ppSurface, pSharedHandle);if(SUCCEEDED(hr)){mirrorResources.wrap(ppSurface);}return hr;}
    HRESULT STDMETHODCALLTYPE SetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9* pRenderTarget) override{Guard mirrorLock(mirrorState.gate);rainMrtUnbind(); /* render target 1 (rain or water mask) never meets a target the game sets */if(autoBump)autoBump->beforeDepthChange();auto* target=mirrorResources.unwrap(pRenderTarget);if(hdr.active&&RenderTargetIndex==0&&target==hdrLegacyBack)target=hdrUiPhase?hdrPresentBack:hdrWorldBack();const HRESULT hr=ext->SetRenderTarget(RenderTargetIndex,target);if(SUCCEEDED(hr)&&RenderTargetIndex==0)skyLayers.targetSet(reinterpret_cast<std::uintptr_t>(target));return hr;}
    HRESULT STDMETHODCALLTYPE GetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9** ppRenderTarget) override{Guard mirrorLock(mirrorState.gate);if(RenderTargetIndex&&!mirrorState.finishDeferredTargets())return E_FAIL;HRESULT hr=ext->GetRenderTarget(RenderTargetIndex, ppRenderTarget);if(SUCCEEDED(hr)&&ppRenderTarget&&*ppRenderTarget){if(hdr.active&&RenderTargetIndex==0&&(*ppRenderTarget==hdrPresentBack||*ppRenderTarget==hdrEncoded.surface())){(*ppRenderTarget)->Release();*ppRenderTarget=hdrLegacyBack;hdrLegacyBack->AddRef();}mirrorResources.wrap(ppRenderTarget);}return hr;}
    HRESULT STDMETHODCALLTYPE SetDepthStencilSurface(IDirect3DSurface9* pNewZStencil) override{Guard mirrorLock(mirrorState.gate);rainMrtUnbind(); /* the masks match the world depth they were bound with */
        auto* surface=mirrorResources.unwrap(pNewZStencil);
        if(surface!=worldDepth)earlyCrowd.invalidate();
        if(autoBump)autoBump->beforeDepthChange();
        return ext->SetDepthStencilSurface(surface);
    }
    HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface9** ppZStencilSurface) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->GetDepthStencilSurface(ppZStencilSurface);if(SUCCEEDED(hr)){mirrorResources.wrap(ppZStencilSurface);}return hr;}
    HRESULT STDMETHODCALLTYPE GetTexture(DWORD Stage, IDirect3DBaseTexture9** ppTexture) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->GetTexture(Stage, ppTexture);if(SUCCEEDED(hr)){mirrorResources.wrap(ppTexture);}return hr;}
    HRESULT STDMETHODCALLTYPE SetTexture(DWORD Stage, IDirect3DBaseTexture9* pTexture) override{Guard mirrorLock(mirrorState.gate);return ext->SetTexture(Stage, mirrorResources.unwrap(pTexture));}
    HRESULT STDMETHODCALLTYPE CreateVertexDeclaration(const D3DVERTEXELEMENT9 *elements, IDirect3DVertexDeclaration9 **declaration) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateVertexDeclaration(elements, declaration);if(SUCCEEDED(hr)){mirrorResources.wrap(declaration);}return hr;}
    HRESULT STDMETHODCALLTYPE SetVertexDeclaration(IDirect3DVertexDeclaration9* pDecl) override{Guard mirrorLock(mirrorState.gate);return ext->SetVertexDeclaration(mirrorResources.unwrap(pDecl));}
    HRESULT STDMETHODCALLTYPE GetVertexDeclaration(IDirect3DVertexDeclaration9** ppDecl) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->GetVertexDeclaration(ppDecl);if(SUCCEEDED(hr)){mirrorResources.wrap(ppDecl);}return hr;}
    HRESULT STDMETHODCALLTYPE SetVertexShader(IDirect3DVertexShader9* pShader) override{Guard mirrorLock(mirrorState.gate);return ext->SetVertexShader(mirrorResources.unwrap(pShader));}
    HRESULT STDMETHODCALLTYPE GetVertexShader(IDirect3DVertexShader9** ppShader) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->GetVertexShader(ppShader);if(SUCCEEDED(hr)){mirrorResources.wrap(ppShader);}return hr;}
    HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* pShader) override{Guard mirrorLock(mirrorState.gate);return ext->SetPixelShader(mirrorResources.unwrap(pShader));}
    HRESULT STDMETHODCALLTYPE GetPixelShader(IDirect3DPixelShader9** ppShader) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->GetPixelShader(ppShader);if(SUCCEEDED(hr)){mirrorResources.wrap(ppShader);}return hr;}
    HRESULT STDMETHODCALLTYPE CreateQuery(D3DQUERYTYPE Type, IDirect3DQuery9** ppQuery) override{Guard mirrorLock(mirrorState.gate);HRESULT hr=ext->CreateQuery(Type, ppQuery);if(SUCCEEDED(hr)){
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(Type==D3DQUERYTYPE_OCCLUSION&&ppQuery&&*ppQuery&&materialProfile)materialProfile->observeGameOcclusion();
#endif
        mirrorResources.wrap(ppQuery);}return hr;}
    // 0.3.192 (MEMMAP): address-space snapshot at a device lifecycle point (see address_space_snapshot.h). Always on, never throws.
    // task 42: the in-world points (world-entry, memory-deferred, periodic) are queued to the async memory sampler's thread (memmapAsync):
    // the render thread only formats the label and the tally and copies them into the sampler's job slot.
    // Tally: lock-meter gauges, stream flags, mirror registry; in-world also the stream's atomic byte counters and the world renderer's own
    // plain reads (memmapTally). Not reachable without new synchronization (so skipped, and said so in the line): static shadow cpu/gpu,
    // local scene retained/flat/bvh, replay caches, retirement queue bytes, live proxies/tracked buffer counts.
    void memmapTally(char* tally,std::size_t size,bool inWorld){
        const auto& m=NorthlightLockMeter::state();
        int w=std::snprintf(tally,size,"mirrorResources=%zu copyResidentMiB=%.1f copyResidentBuffers=%llu copyLargeMiB=%.1f copyCapMiB=%.1f streamActive=%d memoryPressure=%d liveDevices=%ld",
            mirrorResources.size(),double(m.copyResidentBytes.load(std::memory_order_relaxed))/1048576.0,(unsigned long long)m.copyResidentBuffers.load(std::memory_order_relaxed),
            double(m.copyLargeBytes.load(std::memory_order_relaxed))/1048576.0,double(m.copyCapBytes.load(std::memory_order_relaxed))/1048576.0,
            int(NorthlightStream::streamActive.load(std::memory_order_relaxed)),int(NorthlightStream::memoryPressure.load(std::memory_order_relaxed)),(long)liveDevices);
        if(!inWorld||w<=0||std::size_t(w)>=size)return;
        if(NorthlightStream::StreamCore* core=NorthlightStream::activeCore.load(std::memory_order_acquire)){
            const auto& st=core->q.stats;auto mb=[](std::int64_t v){return double(v>0?v:0)/1048576.0;};
            w+=std::snprintf(tally+w,size-std::size_t(w)," streamQueueMiB=%.1f streamBufShadowMiB=%.1f streamLargeShadowMiB=%.1f streamTexShadowMiB=%.1f streamRingMiB=%.1f streamRetiredMiB=%.1f streamZcPatchMiB=%.1f",
                double(core->q.reservedBytes())/1048576.0,mb(st.shadowBytes.load(std::memory_order_relaxed)),mb(st.largeShadowBytes.load(std::memory_order_relaxed)),mb(st.texShadowBytes.load(std::memory_order_relaxed)),
                mb(st.ringBytes.load(std::memory_order_relaxed)),mb(st.retiredBytes.load(std::memory_order_relaxed)),mb(st.zcPatchBytes.load(std::memory_order_relaxed)));
        }
        if(w>0&&std::size_t(w)<size&&world){tally[w++]=' ';tally[w]=0;const int n=world->memmapTally(tally+w,size-std::size_t(w));if(n>0)w+=n;}
        if(w>0&&std::size_t(w)<size)std::snprintf(tally+w,size-std::size_t(w)," tallySkipped=staticShadowCpuGpu,localScene,replayCaches(need locks)");
    }
    void memmap(const char* point){
        if(!NorthlightMemorySwitches::memMap())return; /* task 42: MemMap=0, no walk, no line */
        try{
            char label[128],tally[768];
            std::snprintf(label,sizeof label,"device=%ld point=%s frame=%u tick=%lu",diagnosticId,point,frame,(unsigned long)GetTickCount());
            memmapTally(tally,sizeof tally,false);
            NorthlightMemMap::snapshot(&memmapSink,label,tally);
        }catch(...){}
    }
    // Queues an in-world point on the sampler thread (no walk here); dropped when the sampler is gone or still has a job waiting.
    void memmapAsync(const char* point){
        if(!NorthlightMemorySwitches::memMap())return;
        try{
            if(!memoryDiagnostics)return;
            NorthlightMemMap::Job job;
            std::snprintf(job.label,sizeof job.label,"device=%ld point=%s frame=%u tick=%lu",diagnosticId,point,frame,(unsigned long)GetTickCount());
            memmapTally(job.tally,sizeof job.tally,true);job.requestTick=GetTickCount(); /* every value the job needs is copied here, on the render thread */
            if(!memoryDiagnostics->requestJob(&job,sizeof job))logf("MEMMAP skipped %s reason=sampler-busy",job.label);
        }catch(...){}
    }
    // Frame end (finishFrame): one relaxed load per frame and a clock read every 32nd frame. Points only once the world renderer has drawn:
    // world-entry 600 frames after its first draw, memory-deferred on the first memory refusal/stall of this device and then at most every
    // 10 minutes, periodic every 10 minutes after world-entry.
    void memmapSchedule(){
        if(!NorthlightMemorySwitches::memMap()||!worldDrawSeen)return; /* task 42: MemMap=0 = one relaxed load; deferredRequest stays set and is ignored */
        const bool deferred=NorthlightMemMap::deferredRequest.load(std::memory_order_relaxed)&&NorthlightMemMap::deferredRequest.exchange(false,std::memory_order_relaxed);
        if(!deferred&&(frame&31))return;
        const DWORD now=GetTickCount();const char* point=nullptr;
        if(deferred&&(!memmapDeferredSeen||now-memmapDeferredAt>=600000)){point="memory-deferred";memmapDeferredSeen=true;memmapDeferredAt=now;}
        else if(!memmapEntryDone){if(frame-worldDrawFrame>=600){point="world-entry";memmapEntryDone=true;memmapPeriodicAt=now+600000;}}
        else if(int(now-memmapPeriodicAt)>=0){point="periodic";memmapPeriodicAt=now+600000;}
#ifdef NORTHLIGHT_MEMMAP_SITES
        if(memmapEntryDone&&world){
            const bool enabled=world->surfaceSettings().autoBump!=0;
            if(siteStarted&&enabled!=siteMaterials){sitePending=true;siteSwitchAt=now;}
            siteMaterials=enabled;siteStarted=true;
            if(!point&&sitePending&&now-siteSwitchAt>=1000)point=enabled?"materials-on":"materials-off";
            if(!point&&now-siteSnapshotAt>=45000)point="site-sample";
            if(point){siteSnapshotAt=now;sitePending=false;}
        }
#endif
        if(point)memmapAsync(point);
    }
#ifdef NORTHLIGHT_MEMMAP_SITES
    bool siteStarted=false,siteMaterials=false,sitePending=false;
    DWORD siteSnapshotAt=0,siteSwitchAt=0;
#endif
    bool worldDrawSeen=false,memmapEntryDone=false,memmapDeferredSeen=false;unsigned worldDrawFrame=0;DWORD memmapPeriodicAt=0,memmapDeferredAt=0;
    void refreshWindowSize(){
        sizeGuardWindow=hdr.logical.hDeviceWindow;sizeGuardWindowed=hdr.logical.Windowed!=FALSE;sizeGuardWidth=sizeGuardHeight=0;
        if(!sizeGuardWindow){D3DDEVICE_CREATION_PARAMETERS cp{};if(SUCCEEDED(ext->GetCreationParameters(&cp)))sizeGuardWindow=cp.hFocusWindow;}
        IDirect3DSurface9* back=nullptr;D3DSURFACE_DESC desc{};
        if(SUCCEEDED(ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back))&&back){
            if(SUCCEEDED(back->GetDesc(&desc))){sizeGuardWidth=desc.Width;sizeGuardHeight=desc.Height;}back->Release();
        }
    }
    void windowPresented(HWND window,HRESULT status,bool primary){
        if(!primary){if(status!=D3D_OK)NorthlightWindowHook::invalidate(ext);return;}
        if(status==D3D_OK){
            if(autoBump)autoBump->prepareAfterPresent();
            if(gpuScene)gpuScene->native.commitAfterPresent();
        }
        NorthlightWindowHook::presented(ext,window?window:sizeGuardWindow,sizeGuardWidth,sizeGuardHeight,sizeGuardWindowed,status);
    }
    Device(IDirect3DDevice9* d,IDirect3D9* p,const NorthlightHdr::Presentation& presentation)
        :Device(d,p,presentation,presentation.nativeOutput) {}

    Device(IDirect3DDevice9* d,IDirect3D9* p,const NorthlightHdr::Presentation& presentation,bool directDepth):GuardedMirrorDevice(d,&mirrorState),parent(p),mirrorResources(this,mirrorState.gate,&mirrorEscape,&mirrorState,d),ownedExtension{new ExtensionDevice(d,&mirrorState)},ext(ownedExtension.p),hdr(presentation),hdrColor(selectedBackend==NorthlightBackend::Kind::Native),nativeDepthSampling(directDepth),stateBlocks(ext) {
#ifndef NORTHLIGHT_REPLAY_STAND
        nativeCaptureDiagnostic=NorthlightNativeCapture::Session::requested();
#endif
        mirrorState.gate.ownerTid=MirrorGuard::threadId(); /* 0.3.180 (D0): the CreateDevice caller */
#if defined(_WIN32) && !defined(_WIN64)
        if(NorthlightBackend::isPackagedDxvk(selectedBackend))legacyTarget.configure(p,d);
#endif
        mirrorState.gate.reportContext=this;mirrorState.gate.report=&gateForeignReport;
        QueryPerformanceFrequency(&cpuFrequency);
        {const bool loaded=particleCapture.catalog.read(std::filesystem::path(rootPath)/L"northlight-emission.bin");
         logf("EMISSION catalog loaded=%u identities=%u",unsigned(loaded),particleCapture.catalog.size());}
        std::optional<bool> waterAtStartup;
#if defined(NORTHLIGHT_WATER) && !defined(NORTHLIGHT_REPLAY_STAND)
        waterAtStartup=northlightWaterSettings.Enabled();
        cooperativeWaterEnabled=northlightWaterSettings.Open();
        if(*waterAtStartup&&!cooperativeWaterEnabled)
            logf("TIDEGLASS water-core.dll is missing, unreadable or incompatible. Using native water until restart.");
        if(cooperativeWaterEnabled){
#if defined(_WIN64) && !defined(NORTHLIGHT_NATIVE_GX)
            // Resolve immutable client code before the command stream starts.
            // World snapshots still capture all live water inputs at the draw.
            (void)NorthlightX64World::worldImage();
            const auto begin=NorthlightStream::nowNs();
            (void)NorthlightTideglassX64::waterLayout();
            logf("TIDEGLASS x64 layout preflight cpuMs=%.3f",double(NorthlightStream::nowNs()-begin)*1e-6);
#endif
            logf("TIDEGLASS cooperative integration active.");
        }
#endif
        try{
            settingsService=NorthlightSettings::acquire(std::filesystem::path(rootPath),waterAtStartup,
#ifdef NORTHLIGHT_NATIVE_GX
                true,
#else
                false,
#endif
                NorthlightNativeViewDistance::available());
            NorthlightNativeViewDistance::request(settingsService->drawDistanceYards());
#ifdef NORTHLIGHT_WATER
            puddleSettings=settingsService->puddles();
#endif
#if defined(NORTHLIGHT_NATIVE_GX) && defined(NORTHLIGHT_WATER)
            tideglassDaylightSetting=settingsService->tideglassDaylight();
#endif
            settingsRevision=settingsService->revision();if(!settingsRecovery.empty())logf("SETTINGS startup recovery incomplete: %s",settingsRecovery.c_str());
        }
        catch(const std::exception& e){logf("SETTINGS unavailable: %s",e.what());}
        gpuProfile=std::make_unique<NorthlightGpuProfile>(ext);gpuSceneProfile=std::make_unique<NorthlightGpuProfile>(ext,"GPU frame",12);materialProfile=std::make_unique<NorthlightMaterialProfile>(ext);gpuTimer=std::make_unique<NorthlightGpuFrameTimer>(ext);
#ifndef _WIN64
        gpuProfile->setDetailClock(NorthlightStream::nowNs);
        gpuSceneProfile->setDetailClock(NorthlightStream::nowNs);
#endif
        if(materialProfile->deepSceneRequested())gpuProfile->setSubmissionClock(NorthlightStream::nowNs);
        const bool native=selectedBackend==NorthlightBackend::Kind::Native;
        bool shareMaterialCapacity=false;
#ifndef NORTHLIGHT_REPLAY_STAND
        shareMaterialCapacity=(presentation.dxvk&&presentation.stream)||selectedBackend==NorthlightBackend::Kind::Native;
#endif
        bool retainCoverageTargets=shareMaterialCapacity;
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(const char* ablation=std::getenv("NORTHLIGHT_PROFILE_SCENE_ABLATION"))
            retainCoverageTargets&=std::strcmp(ablation,"immediate-coverage")!=0;
#endif
        if(retainCoverageTargets)effectCoverage.setTargetRelease([](IDirect3DDevice9* device,unsigned slot,IDirect3DSurface9* surface){
            static_cast<ExtensionDevice*>(device)->releaseCoverageTarget(slot,surface);
        });
        gpuScene=std::make_shared<NorthlightGpuScene::Scene>(ext,shareMaterialCapacity);
#ifndef NORTHLIGHT_REPLAY_STAND
        const bool dxvk311Stream=presentation.dxvk&&presentation.stream&&
            NorthlightStream::dxvk311EventPayload.load(std::memory_order_relaxed);
        const bool dxvkWindowsStream=dxvk311Stream&&
            !GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version");
        // Fewer submissions do not consistently improve Present intervals.
        const char* instancing=std::getenv("NORTHLIGHT_DXVK_INSTANCING");
        dxvkInstanceReplay=dxvkWindowsStream&&instancing&&!std::strcmp(instancing,"1");
        const bool dxvkX86=sizeof(void*)==4&&dxvkWindowsStream;
#else
        constexpr bool dxvkX86=false;
#endif
        // Both Win32 devices overlap world streaming with the stock asset load.
        // Use bounded staging from the first allocation on a hard map change.
        world=std::make_unique<WorldRenderer>(ext,gpuScene,(sizeof(void*)==4&&native)||dxvkX86);world->setEffectsBuckets(&effectsBuckets);world->setMaterialProfiler(materialProfile.get());
        if(dxvkX86)world->configureBoundedWorldUploads();
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
        coordinatedWater=cooperativeWaterEnabled&&(dxvkX86||native)&&!useWineVirtualMemoryBias();
        if(coordinatedWater)cooperativeWater.RegionBudget(&admitWaterRegion,reflectionPressure.mode);
#endif
#ifndef NORTHLIGHT_REPLAY_STAND
        const bool dxvkX64=sizeof(void*)==8&&dxvkWindowsStream;
        gpuScene->native.deferMaterialTail(native&&presentation.stream&&!presentation.dxvk);
        world->setStaggerColdCaptures(presentation.stream||native);
        if(dxvkX64)terrainSubmitDraw=256;
        earlySceneSubmit=presentation.stream&&presentation.dxvk;
        nativeLightingSubmit=native&&presentation.stream&&!presentation.dxvk;
        if(earlySceneSubmit||nativeLightingSubmit){
            const char* mode=std::getenv("NORTHLIGHT_SCENE_OVERLAP");
            if(!mode&&presentation.dxvk)mode=std::getenv("NORTHLIGHT_DXVK_SCENE_OVERLAP");
            overlapScene=!mode||std::strcmp(mode,"0")!=0;
        }
        retainM2MaterialTargets=dxvkWindowsStream||native;
        mirrorState.dxvkResolvePointSize=dxvkX86;
        // DXVK's command thread can wait in convertIr() when the first draw
        // uses a shader that its background compiler is still converting.
        const unsigned x86ShaderWarmupMs=150;
        if(dxvk311Stream){
            const char* override=std::getenv("NORTHLIGHT_DXVK_NATIVE_SHADER_GRACE");
            const unsigned warmupMs=override&&std::strcmp(override,"0")==0?0:dxvkX86?x86ShaderWarmupMs:50;
            world->setNativeLightShaderWarmup(warmupMs);
            logf("NATIVE_DIRECT shader warmup ms=%u",warmupMs);
        }else if(sizeof(void*)==4&&native&&!presentation.dxvk){
            // A newly composed receiver pair can make the native driver
            // serialize its command queue if it is submitted in the same frame.
            world->setNativeLightShaderWarmup(x86ShaderWarmupMs);
            logf("NATIVE_DIRECT native shader warmup ms=%u",x86ShaderWarmupMs);
        }
#endif
        bool expandedLights=NorthlightNativeMoreLights::available;
#ifdef NORTHLIGHT_REPLAY_STAND
        // The trace already carries the game's expanded constant banks.
        // Only the renderer's private shader variants are needed in the host.
        wchar_t replayLights[2]={};
        expandedLights=GetEnvironmentVariableW(L"NORTHLIGHT_RETRACE_NATIVE_MORE_LIGHTS",replayLights,2)==1&&replayLights[0]==L'1';
        logf("NATIVE more lights replay active=%u",unsigned(expandedLights));
#endif
        if(expandedLights){nativeMoreLights=std::make_unique<NorthlightNativeMoreLightRenderer>(ext);
            NorthlightSettings::Documents docs;docs[1]=NorthlightSettings::Document(NorthlightSettings::readImage(std::filesystem::path(rootPath)/L"northlight-renderer.ini").raw);
            const auto config=NorthlightSettings::configOf(docs,"");nativeMoreLights->limits(config.nativeLightLimits[0],config.nativeLightLimits[1]);}
        // Shader parity and buffer lock flags are independent backend contracts.
        world->setHdrBaseCompositeEnabled(backendHdrBaseComposite);
#ifndef _WIN64
        world->setDryMaterialCompositeEnabled(backendX86Dxvk32);
#endif
        if(sizeof(void*)==4&&native&&!presentation.dxvk)world->configureNativeX86Uploads();
#ifndef NORTHLIGHT_REPLAY_STAND
        if(NorthlightBackend::orderedDraws(selectedBackend,presentation.stream))world->configureCrowdDraws();
#endif
        world->setTemporalZeroWeightEnabled(backendTemporalZeroWeight);
#if defined(_WIN32) && defined(__i386__)
        world->enableSparseActorFog(backendX86Dxvk32);
#endif
        world->setPointCopyClearEnabled(backendPointCopyClear);
#ifndef NORTHLIGHT_REPLAY_STAND
        world->setPointReplayReuse(true);
        world->setEarlyRoomMask(true);
#endif
        surface=std::make_unique<NorthlightSurfaceRenderer>(ext);
        bool reuseNormalReplayBindings=sizeof(void*)==8&&presentation.dxvk&&presentation.stream;
#if !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
        reuseNormalReplayBindings|=selectedBackend==NorthlightBackend::Kind::Native;
#endif
        const char* normalReplayComparison=std::getenv("NORTHLIGHT_TEST_NORMAL_REPLAY_STATE");
        reuseNormalReplayBindings=reuseNormalReplayBindings&&
            (!normalReplayComparison||std::strcmp(normalReplayComparison,"0")!=0);
        modelNormals=std::make_unique<NorthlightModelNormals>(ext,reuseNormalReplayBindings,dxvkInstanceReplay);
        modelNormals->enableNativeMrt(true);
#ifdef _WIN64
        const char* hybridMrt=std::getenv("NORTHLIGHT_X64_M2_NORMAL_MRT");
        const bool hybrid=presentation.dxvk&&presentation.stream&&(!hybridMrt||!std::strcmp(hybridMrt,"1"));
        const char* grace=std::getenv("NORTHLIGHT_X64_M2_MRT_SHADER_GRACE");
        modelNormals->enableHybridMrt(hybrid,std::chrono::milliseconds(hybrid&&(!grace||std::strcmp(grace,"0"))?50:0));
#elif !defined(NORTHLIGHT_REPLAY_STAND)
        const bool hybrid=presentation.dxvk&&presentation.stream&&NorthlightBackend::isPackagedDxvk(selectedBackend)&&
            !useWineVirtualMemoryBias();
        modelNormals->enableHybridMrt(hybrid,std::chrono::milliseconds(hybrid?x86ShaderWarmupMs:0));
#ifdef NORTHLIGHT_M2_RECEIVER
        if(dxvkX86&&hybrid){
            // The producer and replay own separate D3D9 state. Reuse an
            // opaque receiver only inside the existing validated batch.
            const auto* work=std::getenv("NORTHLIGHT_REPLAY_WORK");
            const auto* option=std::getenv("NORTHLIGHT_M2_RECEIVER");
            if(NorthlightEngine::accelerated()&&NorthlightM2Draw::verifiedClient&&!work&&!option){
                work="direct";
                option="1";
            }
            if(work){
                indexMaterialShaders=!std::strcmp(work,"shaders")||!std::strcmp(work,"shader-rotate");
                physicalModels=!std::strcmp(work,"instances")||!std::strcmp(work,"instances-rotate");
                directModels=physicalModels||!std::strcmp(work,"direct")||!std::strcmp(work,"direct-rotate");
                batchModels=directModels||!std::strcmp(work,"batch")||!std::strcmp(work,"batch-rotate");
                if(!std::strcmp(work,"1")||!std::strcmp(work,"shaders")||!std::strcmp(work,"batch")||!std::strcmp(work,"direct")||!std::strcmp(work,"instances"))replayWork=ReplayWork::On;
                if(!std::strcmp(work,"rotate")||!std::strcmp(work,"shader-rotate")||!std::strcmp(work,"batch-rotate")||!std::strcmp(work,"direct-rotate")||!std::strcmp(work,"instances-rotate"))replayWork=ReplayWork::Rotate;
            }
            if(directModels&&NorthlightEngine::accelerated()&&NorthlightM2Draw::verifiedClient){
                if(const auto* mode=NorthlightCrowd::setting(std::getenv("NORTHLIGHT_M2_UPLOADS"))){
                    if(!std::strcmp(mode,"1"))fusedUploads=ReplayWork::On;
                    if(!std::strcmp(mode,"rotate"))fusedUploads=ReplayWork::Rotate;
                }
                particleCapture.configureMaterial(std::getenv("NORTHLIGHT_PARTICLE_MATERIAL"));
                const auto* emissionIndex=std::getenv("NORTHLIGHT_EMISSION_INDEX");
                if(!emissionIndex||!std::strcmp(emissionIndex,"1"))
                    particleCapture.indexed=particleCapture.catalog.prepareIndex();
                world->configureIndexBudget(std::getenv("NORTHLIGHT_M2_INDEX_BUDGET"));
                world->configureDrawBins(NorthlightCrowd::setting(std::getenv("NORTHLIGHT_EQUIPMENT_BINS")));
                world->configureLightBanks(NorthlightCrowd::setting(std::getenv("NORTHLIGHT_EQUIPMENT_BANKS")));
                world->configureForeground(std::getenv("NORTHLIGHT_FOREGROUND_SHADOWS"));
                world->configureDistance(std::getenv("NORTHLIGHT_CAPTURE_DISTANCE"));
                if(const auto* warm=std::getenv("NORTHLIGHT_M2_WARM_INPUTS")){
                    if(!std::strcmp(warm,"1"))warmInputs=ReplayWork::On;
                    if(!std::strcmp(warm,"rotate"))warmInputs=ReplayWork::Rotate;
                }
            }
            if(option){
                if(!std::strcmp(option,"1"))receiverMode=ReceiverMode::On;
                if(!std::strcmp(option,"rotate"))receiverMode=ReceiverMode::Rotate;
                if(!std::strcmp(option,"audit"))receiverMode=ReceiverMode::Audit;
                if(!std::strcmp(option,"verify"))receiverMode=ReceiverMode::Verify;
            }
        }
#endif
#endif
#ifndef NORTHLIGHT_REPLAY_STAND
        modelNormals->enablePairReuse(presentation.stream&&NorthlightBackend::supportsStreamedDraws(selectedBackend)&&
                                      !useWineVirtualMemoryBias());
#ifndef _WIN64
        if((native&&presentation.stream)||dxvkX86)
            modelNormals->keepLiveTargetOnTrim(!useWineVirtualMemoryBias());
#endif
        if(native&&presentation.stream){
            // Both native process architectures can write eligible opaque
            // normals with the original indexed draw. The shader/target and
            // depth proofs in beginHybridMrt/hybridDraw own admission.
            const char* setting=std::getenv("NORTHLIGHT_NATIVE_MODEL_NORMAL_MRT");
            modelNormals->enableHybridMrt(!setting||std::strcmp(setting,"1")==0);
        }
#endif
        autoBump=std::make_unique<NorthlightAutoBump>(ext,gpuScene);if(rootPath[0])autoBump->setPersistentCache(std::filesystem::path(rootPath)/L"Cache"/L"Northlight"/L"Materials-v1",NorthlightBackend::name(selectedBackend),materialCacheBackendIdentity.c_str(),materialCacheAsyncReadback);autoBump->setGeometryTracking(&NorthlightTrackedBuffers::identity,&NorthlightTrackedBuffers::version,&NorthlightTrackedBuffers::captureMetadata,presentation.stream&&NorthlightBackend::supportsStreamedDraws(selectedBackend));autoBump->configure(world->surfaceSettings());
        autoBump->enableTargetPreparation(selectedBackend==NorthlightBackend::Kind::Native&&!presentation.dxvk);
        unmarkRunReuse=presentation.stream&&(presentation.dxvk||selectedBackend==NorthlightBackend::Kind::Native);
        modelNormals->setDrawStateSource(*ext);
        modelNormals->setTrustedPoseSource(ext->trustedConstantSource());
        modelNormals->shareCaptureSources(autoBump->captureSources(),&NorthlightTrackedBuffers::identity,&NorthlightTrackedBuffers::version,&NorthlightTrackedBuffers::captureMetadata);
        modelNormals->setGeometryCache(&gpuScene->materials);
        world->captureSources().setIdentityProvider(&NorthlightTrackedBuffers::identity);
        autoBump->setVertexIdentity(this,[](void* context,IDirect3DVertexShader9* source,uint64_t& hash,unsigned& family,bool& wmo){auto* self=static_cast<Device*>(context);const auto found=self->vsHashes.find(source);if(found==self->vsHashes.end())return false;hash=found->second;family=m2ShaderFamily(hash);wmo=self->world&&self->world->recognizesWmo(source);return true;});
        autoBump->setProfiler(materialProfile.get());
        // Replay owns immutable geometry and constants. Its admission and depth
        // barriers do not depend on the backend's read-back Lock flags.
        autoBump->setDeferredCapture(true,NorthlightBackend::isPackagedDxvk(selectedBackend));
        autoBump->setTrustedConstantEpochSource(ext->trustedConstantSource());
        const auto rasterSource=[](void* context,const D3DRENDERSTATETYPE* keys,unsigned count,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownRenderStates(keys,count,out);};
        autoBump->setRasterStateSource(static_cast<IDirect3DDevice9*>(ext),rasterSource);
        autoBump->setDrawStateSource(*ext);
        autoBump->retainNativeM2Target(retainM2MaterialTargets,
            sizeof(void*)==4&&NorthlightBackend::isPackagedDxvk(selectedBackend));
        world->setCaptureRasterStateSource(static_cast<IDirect3DDevice9*>(ext),rasterSource,[](void* context,IDirect3DPixelShader9*& shader){
            auto* device=static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context));
            return device->constantMirror()->heldByThisThread()&&device->peekPixelShader(shader);
        });
        autoBump->setEmptyTargetSource(static_cast<IDirect3DDevice9*>(ext),[](void* context){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->emptyAuxiliaryTargets();});
        modelNormals->setSceneProgram(this,[](void* context,IDirect3DVertexShader9* original,IDirect3DVertexShader9* source,IDirect3DVertexShader9* program){
            auto& self=*static_cast<Device*>(context);
            if(!self.hdrEncodedDraw()||self.questMarkerDraw||!self.hdrBackTarget()||
               (source==original&&self.nativeMoreLights&&self.nativeMoreLights->needsExpansion(source)))return program;
            return self.hdrNativeLighting.normal(self.ext,original,program);
        });
        modelNormals->setRasterStateSource(static_cast<IDirect3DDevice9*>(ext),rasterSource);
        modelNormals->setEmptyTargetSource(static_cast<IDirect3DDevice9*>(ext),[](void* context){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->emptyAuxiliaryTargets();});
        autoBump->setSamplerStateSource(static_cast<IDirect3DDevice9*>(ext),[](void* context,DWORD stage,unsigned mask,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownSamplerStates(stage,mask,out);});
        particleCapture.setStateSource(static_cast<IDirect3DDevice9*>(ext),
            [](void* context,const D3DRENDERSTATETYPE* states,unsigned count,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownRenderStates(states,count,out);},
            [](void* context,DWORD stage,unsigned mask,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownSamplerStates(stage,mask,out);});
        modelNormals->setSamplerStateSource(static_cast<IDirect3DDevice9*>(ext),[](void* context,DWORD stage,unsigned mask,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownSamplerStates(stage,mask,out);});
        world->setNativeSamplerStateSource(static_cast<IDirect3DDevice9*>(ext),[](void* context,DWORD stage,unsigned mask,DWORD* out){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownSamplerStates(stage,mask,out);});
        world->setConstantEpochSource({&mirrorState.constantEpoch,&mirrorState}); /* 0.3.180 (C1): read in place under the draw's gate */
        char skyRoot[MAX_PATH*3];WideCharToMultiByte(CP_UTF8,0,rootPath,-1,skyRoot,sizeof skyRoot,nullptr,nullptr);celestialDiscs=std::make_unique<NorthlightCelestialDiscRenderer>(ext,std::string(skyRoot)+"world-cache/celestial");celestialDiscs->setTerrainSource([this]{return world->celestialTerrainGeneration();},[this](unsigned body,const float* matrix,const auto& begin){return world->drawCelestialTerrain(body,matrix,begin);},[this](unsigned body){world->noteCelestialTerrainReuse(body);});celestialDiscs->setIdentityMap([this](std::uintptr_t exposed){return mirrorResources.rawOf(exposed,!mirrorState.enabled);});celestialDiscs->setHdrSkyCapture([this]()->IDirect3DSurface9*{return hdrSkyDraw()?hdrSkyTarget():nullptr;});shadowBlobs=std::make_unique<NorthlightShadowBlobFilter>(ext,world->blobShadowStrength());shadowBlobs->setTexturePeek([](void* e,DWORD stage,IDirect3DBaseTexture9*& out){return static_cast<ExtensionDevice*>(e)->peekTexture(stage,out);},ext); /* 0.3.196 (task 12): borrowed stage-0 identity */water=std::make_unique<NorthlightWaterRenderer>(ext);water->setDistanceBackend(native||presentation.dxvk,!presentation.dxvk); logf("D3D9 device wrapped. Ctrl+Shift+F4 UI capture; F7 fog; F8 GI; F9 shadows; F10 all effects; F12 world debug (shadows/GI/volume/normals/SSAO, all with Ctrl+Shift); Ctrl+Alt+Shift+F12 GPU capture; Ctrl+Shift+F11 settings. Components start ON; GI cache stays warm.");
        if(native)world->setNativeShadowBufferReuse();
        if(sizeof(void*)==4&&native&&!useWineVirtualMemoryBias()){
            world->setNativeCompositeDistance();
            world->setNativeTemporalRemoval();
        }
        shaderWarmupEnabled=ShaderObjectCount!=0;
        struct StartupHooks {
            Device& device;
            bool pending=true;
            ~StartupHooks(){
                if(pending){
                    NorthlightWindowHook::detach(device.ext);
                    device.detachSpellHooks();
                }
            }
        } startupHooks{*this};
        refreshWindowSize();NorthlightWindowHook::attach(ext,sizeGuardWindow,diagnostics()?+[](const char* line){logf("%s",line);}:nullptr);
        {wchar_t config[MAX_PATH],key[64]={};char hotkey[64]={};const bool named=swprintf(config,MAX_PATH,L"%lsnorthlight-renderer.ini",rootPath)>=0; /* read once, here */
         const bool on=!named||GetPrivateProfileIntW(L"Renderer",L"SettingsOverlay",1,config)!=0; /* 0 = no settings input; window stability remains independent */
         if(named&&GetPrivateProfileStringW(L"Renderer",L"SettingsOverlayKey",L"",key,64,config))WideCharToMultiByte(CP_UTF8,0,key,-1,hotkey,sizeof hotkey,nullptr,nullptr); /* empty = Ctrl+Shift+F11 */
         overlay=NorthlightOverlay::create(ext,on,hotkey,settingsService,[](const char* line){logf("%s",line);},presentation.dxvk,shaderWarmupEnabled);}
        particleOn=world->equipmentLightsOn();
        NorthlightParticleUploads::enabled.store(particleOn,std::memory_order_relaxed);
        NorthlightParticleTextures::enabled.store(true,std::memory_order_relaxed); // Aurora also needs the bounded CPU mip cache.
        contactAO=world->contactAO(); /* 0.3.201 (task 18) */
        aoActorMask=std::make_unique<NorthlightAOActorStencil>(ext,NorthlightBackend::isPackagedDxvk(selectedBackend));
        aoMethod=world->aoMethod();aoQuality=world->aoQuality();aoStrength=world->aoStrength();aoRadius=world->aoRadius();
        logf("AO method=%s quality=%s enabled=%u strength=%.3f radiusYards=%.2f",NorthlightQuality::aoName(aoMethod),NorthlightQuality::aoQualityName(aoQuality),unsigned(contactAO),aoStrength,aoRadius);
        spellConfigure(); /* task 34: SpellLayer, SpellLayerClasses, SpellTrace (creation-time keys) */
        // Resource proxies and the command-stream writer serialize Lock/Unlock
        // and device-copy hazards. Without that contract retain immediate alpha capture.
        const bool guardedCapture=spellOn&&mirrorState.active()&&NorthlightStream::streamActive.load(std::memory_order_relaxed);
        autoBump->setTextureWriteGuard(guardedCapture,&Device::materialPendingChanged,this,&Device::materialGuardBuffer);
        modelNormals->setDeferredCapture(guardedCapture,&Device::materialPendingChanged,this);
        logf("CAPTURE_BATCH_POLICY material=1 modelNormals=%u textureGuard=%u sourceLockFlags=0x%x scope=immutable-snapshots",unsigned(guardedCapture),unsigned(guardedCapture),unsigned(NorthlightUpload::readBackLock()));
        mirrorState.beforeDisable=&Device::materialMirrorEscape;mirrorState.disableContext=this;
        zFuncAware=world->depthFuncAware();
        nameMask.setting=world->nameMask();nameMask.debug=world->nameMaskDebug(); /* 0.3.212 (task 32) */
        initNativeDepth();
        frameDrawGates=world->frameDrawGates();refreshPipeline();latchDrawGates(); /* after the renderers exist */
        mirrorState.setVsFloatWriteObservation(diagnostics());
        {wchar_t markers[MAX_PATH];if(swprintf(markers,MAX_PATH,L"%lsnorthlight-frame-markers.txt",rootPath)>0&&GetFileAttributesW(markers)!=INVALID_FILE_ATTRIBUTES){frameMarkers=true;logf("FRAMEMARKERS on: E after the world effects, P before Present");}}
        weatherDetect.sink=&weatherLog; /* 0.3.198 (rain) */
        // The async sweep feeds the memory guard (always) and the periodic MEMORY line
        // (Diagnostics only). Allocation admission stays synchronous in WorldRenderer.
        try{memoryDiagnostics=std::make_unique<NorthlightMemoryDiagnostics::Sampler>(&queryAddressSpace);}
        catch(...){logf("MEMORY async sampler unavailable; memory guard and periodic diagnostics skipped");}
        if(memoryDiagnostics)memoryDiagnostics->setJob(&memmapJob);
        NorthlightMemMap::deferredRequest.store(false,std::memory_order_relaxed); /* a refusal of an earlier device's world is not this device's */
        parent->AddRef();
        startupHooks.pending=false;
        diagnosticId=InterlockedIncrement(&deviceSerial);
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN64)
        const char* calibration = std::getenv("NORTHLIGHT_PROFILE_SHADER_CLOCK");
        if (calibration && std::strcmp(calibration, "1") == 0) {
            shaderClockReady = presentation.dxvk && shaderClock.initialize(d);
            logf("SCENE_SHADER_CLOCK device=%ld available=%u",diagnosticId,unsigned(shaderClockReady));
        }
#endif
        if(world)world->beginUpdateProfileFrame(frame,diagnosticId);
        logf("DEVICE lifetime event=create id=%ld live=%ld tick=%lu",diagnosticId,InterlockedIncrement(&liveDevices),(unsigned long)GetTickCount());
        memmap("create");
    }
    ~Device() {
        {Guard lock(mirrorState.gate);mirrorState.finishNormalPair();}
        if(nativeViewMemory.limited())NorthlightNativeViewDistance::pressureLimit.store(false,std::memory_order_release);
#ifdef NORTHLIGHT_NATIVE_GX
        const void* planetOwner=this;
        d3d9OutlandPlanetOwner.compare_exchange_strong(planetOwner,nullptr,std::memory_order_relaxed);
#endif
#ifdef NORTHLIGHT_WATER
#ifdef NORTHLIGHT_NATIVE_GX
        const void* owner=this;
        d3d9TideglassDaylightOwner.compare_exchange_strong(owner,nullptr,std::memory_order_relaxed);
#endif
        cooperativeWater.Shutdown();
        releaseTideglassTargets();
#endif
        NorthlightNativeShadowControl::release(this);if(!NorthlightStream::streamActive.load(std::memory_order_relaxed))NorthlightNativeShadowControl::producerPresent();
        NorthlightWindowHook::detach(ext);
        logf("DEVICE lifetime event=destroy-begin id=%ld tick=%lu",diagnosticId,(unsigned long)GetTickCount());
        memmap("destroy-begin");
        logGateThreads("destroy");
        overlay.reset(); /* unhooks the window procedure (if still ours) and releases its device objects, before ext goes */
        memoryDiagnostics.reset();
        spellTeardown();
        mirrorState.beforeDisable=nullptr;mirrorState.disableContext=nullptr;
        surface.reset();autoBump.reset();modelNormals.reset();gameIndexedPair.reset();gameParticlePair.reset();
        earlyCrowd.reset();
#ifdef NORTHLIGHT_PROFILE_BUILD
        crowdVisibility.reset();crowdMovie.reset();
#endif
        monitorFamilies.reset();
        dropBlobFaint();shadowBlobs.reset();celestialDiscs.reset();gpuProfile.reset();gpuSceneProfile.reset();materialProfile.reset();gpuTimer.reset();drop(sceneEvent);drop(latencyQuery);water.reset();world.reset();gpuScene.reset();releaseResources();
        // Release cached aurora shader references before the device's last
        // backend Release, just as on Reset. The member destructor runs later.
        auroraRenderer.reset();
        skyLayers.reset();skyFlash.reset();hdrFrame.reset();hdrColor.reset();hdrSkyForeground.reset();releaseHdrTargets();releaseNativeDepth();stateBlocks.clear();nativeMoreLights.reset();drop(ownedExtension.p);ext=nullptr;
        hdrOutput.shutdown();
        const ULONG backendReferences=real->Release();parent->Release();
        logf("DEVICE lifetime event=destroy-end id=%ld live=%ld backendReleaseCount=%lu tick=%lu",diagnosticId,InterlockedDecrement(&liveDevices),(unsigned long)backendReferences,(unsigned long)GetTickCount());
        memmap("destroy-end");
    }
    bool gamePresentation(D3DPRESENT_PARAMETERS* out){Guard mirrorLock(mirrorState.gate);if(!hdr.active)return false;*out=hdr.logical;return true;}
    bool gameBackBuffer(unsigned index,IDirect3DSurface9** out){Guard mirrorLock(mirrorState.gate);if(!hdr.active||!hdrLegacyBack||index>hdrLegacyExtra.size())return false;*out=index?hdrLegacyExtra[index-1]:hdrLegacyBack;(*out)->AddRef();return true;}
    void reportHdrStatus(bool writeLog=true){
        if(settingsService){const auto effective=effectiveHdrSettings();const auto& display=hdrMonitor.info;
            settingsService->selectHdrProfile(display.profile);
            NorthlightSettings::HdrStatus status;status.active=hdr.active;status.code=unsigned(hdr.lastStatus);status.reason=hdr.reason?hdr.reason:"";
            status.colorSpace=!hdr.active?"SDR (sRGB / Rec.709)":hdrOutput.hdr10()?"HDR10 (Rec.2020 / PQ)":"scRGB (linear Rec.709)";
            status.display=display.name;status.profile=display.profile;status.detectedPeak=display.maximum;status.effectivePeak=effective.maxNits;status.paperWhite=effective.paperWhite;status.uiWhite=effective.uiWhite;
            status.payloadBytes=hdrFrame.payloadBytes()+hdrColor.payloadBytes()+hdrEncoded.payloadBytes();
            D3DSURFACE_DESC desc{};if(hdrPresentBack&&SUCCEEDED(hdrPresentBack->GetDesc(&desc)))status.payloadBytes+=std::uint64_t(desc.Width)*desc.Height*8*std::max(1u,unsigned(desc.MultiSampleType))*std::max(1u,hdr.logical.BackBufferCount);
            status.peakSource=!hdr.settings.autoPeak?"Manual":NorthlightHdrSettingsContract::validDisplayPeak(display.maximum)?"Windows calibration / display metadata":"Fallback";
            settingsService->setHdrStatus(std::move(status));}
        if(!writeLog)return;
        logf("HDR experimental requested=%u active=%u stream=%u windowed=%u status=0x%08lx reason=%s mode=%s source=linear-northlight+legacy lifecycle=%s",unsigned(hdr.settings.requested),unsigned(hdr.active),unsigned(hdr.stream),unsigned(hdr.logical.Windowed),(unsigned long)hdr.lastStatus,hdr.reason,hdrOutput.hdr10()?"HDR10":"scRGB",hdr.nativeOutput?"native-dxgi":"additional");
        if(!hdr.active){
            IDirect3DSurface9* back=nullptr;
            D3DSURFACE_DESC desc{};
            if(SUCCEEDED(ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back))&&back&&SUCCEEDED(back->GetDesc(&desc)))
                logf("SDR primary target %ux%u format=%u msaa=%u",desc.Width,desc.Height,unsigned(desc.Format),unsigned(desc.MultiSampleType));
            if(back)back->Release();
        }
    }
    HRESULT warmPointPipelinesAtDeviceInit(){
        return backendPointPipelinePrewarm?world->warmPointPipelinesAtDeviceInit():S_OK;
    }
    void initNativeDepth(){
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        if(!nativeDepthSampling||hdr.logical.MultiSampleType!=D3DMULTISAMPLE_NONE||!hdr.logical.EnableAutoDepthStencil)return;
        HRESULT hr=ext->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrCopy),&nativeDepthCopy);
        if(SUCCEEDED(hr))hr=NorthlightSceneDepth::bindSampleableDepth(ext,&nativeSceneDepth);
        if(FAILED(hr))drop(nativeDepthCopy);
        logf("%s native depth INTZ=%u status=0x%08lx",sizeof(void*)==8?"X64":"X86",unsigned(nativeSceneDepth!=nullptr),(unsigned long)hr);
#endif
    }
    void releaseNativeDepth(){
#ifdef _WIN64
        clientSceneOpen=false;
#endif
        if(nativeSceneDepth)ext->SetDepthStencilSurface(nullptr);
        drop(nativeSceneDepth);drop(nativeDepthCopy);
    }
    HRESULT initHdrTargets(){
        hdr.active=false;hdrRequestChanged=hdrFormatChanged=false;
        hdr.reason=hdr.ineligible();hdr.lastStatus=S_FALSE;
        if(!hdr.reason)hdrMonitor.sample(hdr.logical.hDeviceWindow,true);
        if(!hdr.reason&&!hdrMonitor.info.available)hdr.reason="display-state-unavailable";
        if(!hdr.reason&&!hdrMonitor.info.hdr)hdr.reason="display-sdr";
        if(hdr.reason){
            // The game can keep submitting valid SDR frames to D3D9 while its
            // original window surface stays blank after a DXGI HDR session.
            if(nativeHdrWasActive&&hdr.logical.Windowed&&hdr.logical.hDeviceWindow&&
               hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE){
                const HRESULT hr=hdrOutput.createNativeSdr(real,hdr.logical);
                if(FAILED(hr))logf("SDR native DXGI create failed status=0x%08lx",(unsigned long)hr);
            }
            reportHdrStatus();return S_OK;
        }
        HRESULT hr=hdrOutput.create(ext,hdr,&hdrPresentBack,real);D3DSURFACE_DESC desc{};
        if(hr==S_FALSE){reportHdrStatus();return S_OK;}
        if(SUCCEEDED(hr)&&hdrPresentBack)hr=hdrPresentBack->GetDesc(&desc);else if(SUCCEEDED(hr))hr=E_FAIL;
        if(SUCCEEDED(hr))hr=ext->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&hdrLegacyBack);
        // DISCARD contents are undefined after Present; every exposed buffer keeps the game's 8-bit format.
        for(unsigned i=1;SUCCEEDED(hr)&&i<hdr.logical.BackBufferCount;++i){IDirect3DSurface9* target=nullptr;hr=ext->GetBackBuffer(0,i,D3DBACKBUFFER_TYPE_MONO,&target);if(SUCCEEDED(hr))hdrLegacyExtra.push_back(target);}
        if(SUCCEEDED(hr)){
            hdrLegacyWrite=false;
            if(hdrEncoded.create(ext,hdrLegacyBack,hdr.logical)&&FAILED(ext->SetRenderTarget(0,hdrEncoded.surface())))
                hdrEncoded.reset();
            if(!hdrEncoded.surface())hr=ext->SetRenderTarget(0,hdrLegacyBack);
            // The client requests LOCKABLE for single-sample modes. Keep
            // this contract on its real X8/A8 surface and resolve on demand.
            mirrorResources.primarySurface=hdrLegacyBack;
            mirrorResources.cpuSurface=(hdr.logical.Flags&D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)?hdrLegacyBack:nullptr;
            mirrorResources.cpuAccess=[](IDirect3DDevice9* owner,IDirect3DSurface9* surface,bool written,bool readOnly){
                auto* device=static_cast<Device*>(owner);
                if(readOnly&&device->hdrScreenshot(surface)&&device->hdr.logical.SwapEffect==D3DSWAPEFFECT_DISCARD){
                    device->hdrLegacySynced=false;
                    return device->hdrResolveUi(surface,true);
                }
                return written?device->hdrLegacyWritten():device->hdrLogicalCopy("CPU",surface,nullptr);
            };
            logf("HDR native scene storage=%s msaa=%u lockable=%u swap=%u",hdrEncoded.surface()?"encoded-fp16":"legacy",
                 unsigned(hdr.logical.MultiSampleType),unsigned(bool(hdr.logical.Flags&D3DPRESENTFLAG_LOCKABLE_BACKBUFFER)),
                 unsigned(hdr.logical.SwapEffect));
        }
        if(FAILED(hr)){releaseHdrTargets();hdr.active=false;hdr.reason="hdr-backbuffer-failed";hdr.lastStatus=hr;}
        if(hdr.active&&hdr.nativeOutput)nativeHdrWasActive=true;
        reportHdrStatus();
        logf("HDR additional target %ux%u format=%u msaa=%u quality=%lu status=0x%08lx active=%u reason=%s",desc.Width,desc.Height,unsigned(hdr.logical.BackBufferFormat),unsigned(hdr.logical.MultiSampleType),(unsigned long)hdr.logical.MultiSampleQuality,(unsigned long)hr,unsigned(hdr.active),hdr.reason);return S_OK;
    }
    void refreshHdrOutput(){
        const bool changed=hdrMonitor.sample(hdr.logical.hDeviceWindow);
        const bool wanted=hdr.eligible()&&hdrMonitor.info.available&&hdrMonitor.info.hdr;
        if(hdr.active&&wanted&&!hdrFormatChanged){if(changed||hdrRequestChanged)reportHdrStatus();hdrRequestChanged=false;return;}
        if(!changed&&!hdrRequestChanged&&wanted==hdr.active)return;
        // A failed allocation is retried on a display/request change, not every frame.
        if(!changed&&!hdrRequestChanged&&wanted&&!hdr.active&&hdr.lastStatus!=S_FALSE)return;
        stateBlocks.clear();hdrUiPhase=false;releaseHdrTargets();hdr.active=false;
        initHdrTargets();
    }
    bool presentHdr(const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty,DWORD flags,HRESULT* result){
        if(!hdr.active&&hdrOutput.nativeSdr()){
            *result=hdrOutput.present(src,dst,window,dirty,flags);
            if(*result==DXGI_ERROR_WAS_STILL_DRAWING){*result=D3DERR_WASSTILLDRAWING;return true;}
            if(FAILED(*result)){
                logf("SDR native DXGI Present failed status=0x%08lx",(unsigned long)*result);
                hdrOutput.reset();return false;
            }
            if(*result==S_OK&&!nativeHdrPresented){
                nativeHdrPresented=true;
                logf("SDR native DXGI Present frame=%u format=B8G8R8A8_UNORM transfer=%s",frame,hdrOutput.nativeTransfer());
            }
            return true;
        }
        if(!hdr.active||!hdrOutput.exists())return false;
        const bool hdr10=hdrOutput.hdr10();
        *result=hdrOutput.present(src,dst,window,dirty,flags,&stateBlocks);
        if((hdr.nativeOutput||hdr10)&&FAILED(*result)){
            if(*result==DXGI_ERROR_WAS_STILL_DRAWING){*result=D3DERR_WASSTILLDRAWING;return true;}
            // DISCARD leaves the logical back buffer untouched on normal
            // frames. Recover this frame before destroying the FP16 targets.
            if(hdrLegacyBack&&!hdrUiLegacyEdited&&!mirrorState.recording){
                ExtensionDevice::RawScope raw(*ext);
                const bool ownScene=SUCCEEDED(ext->BeginScene());
                const HRESULT mirrored=hdrUiPhase?hdrFrame.mirrorLegacy(ext,hdrLegacyBack,&stateBlocks,true):E_FAIL;
                if(ownScene)ext->EndScene();
                if(FAILED(mirrored))hdrMirrorWorld(false);
            }
            stateBlocks.clear();releaseHdrTargets();hdr.active=false;
            hdr.reason=hdr10?"HDR10 Present failed. Using SDR.":"native-scRGB-present-failed";hdr.lastStatus=*result;reportHdrStatus();
            return false;
        }
        if(hdr.nativeOutput&&*result==S_OK&&!nativeHdrPresented){
            nativeHdrPresented=true;
            logf("HDR native DXGI Present frame=%u format=%s color=%s transfer=%s",frame,hdr10?"R10G10B10A2_UNORM":"R16G16B16A16_FLOAT",hdr10?"HDR10":"scRGB",hdrOutput.nativeTransfer());
        }
        if(hdr.nativeOutput&&*result==DXGI_STATUS_OCCLUDED&&!nativeHdrOccluded){
            nativeHdrOccluded=true;
            logf("HDR native DXGI Occluded frame=%u format=%s color=%s transfer=%s",frame,hdr10?"R10G10B10A2_UNORM":"R16G16B16A16_FLOAT",hdr10?"HDR10":"scRGB",hdrOutput.nativeTransfer());
        }
        return true;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override { Guard mirrorLock(mirrorState.gate);
        if (!out) return E_POINTER;
        if (id==__uuidof(IUnknown)||id==__uuidof(IDirect3DDevice9)) { *out=this;AddRef();return S_OK; }
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override {auto n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetDirect3D(IDirect3D9** out) override { Guard mirrorLock(mirrorState.gate);if(!out)return D3DERR_INVALIDCALL;*out=parent;parent->AddRef();return D3D_OK;}
    HRESULT STDMETHODCALLTYPE TestCooperativeLevel() override { Guard mirrorLock(mirrorState.gate);
        const HRESULT status=ext->TestCooperativeLevel();if(status!=D3D_OK)NorthlightWindowHook::invalidate(ext);return status;
    }
    HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* pp) override {
        if(NorthlightStream::inPumpedWait)return D3DERR_INVALIDCALL;
        // Reset can dispatch window messages. Refuse nested stream waits after
        // admitting this outer call on the native device's creation thread.
        std::optional<NorthlightStream::PumpScope> inNativeReset;
        if(hdr.stream&&selectedBackend==NorthlightBackend::Kind::Native)inNativeReset.emplace();
        NorthlightWindowHook::invalidate(ext);Guard mirrorLock(mirrorState.gate);
        if(gameIndexedPair)gameIndexedPair->reset();
        if(gameParticlePair)gameParticlePair->resetAtlas();
#ifdef NORTHLIGHT_REPLAY_STAND
        ++captureWorkEpoch;
#endif
        nativeShadowSampleFrame=~0u;NorthlightNativeShadowControl::release(this);if(!NorthlightStream::streamActive.load(std::memory_order_relaxed))NorthlightNativeShadowControl::producerPresent();
        skyLayers.reset();skyFlash.reset();skyTextures.clear();skyTextureFrame=~0u;auroraDiagnostic.reset();auroraSources.reset();auroraRenderer.reset();auroraFrame=~0u;auroraDrawProven=false;auroraStyle={};
        const bool resetProfile=diagnostics()&&cpuFrequency.QuadPart>0;LARGE_INTEGER resetTicks[10]={};
        auto resetMark=[&](unsigned index){if(resetProfile)QueryPerformanceCounter(&resetTicks[index]);};resetMark(0);
        nameMaskRunEnd();nameMask.stencilChecked=false; /* 0.3.212 (task 32) */
        rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */
        NorthlightMirrorResources::generation.fetch_add(1,std::memory_order_relaxed); /* task 34: Reset drops the render-target verdicts of every texture */
        if(spellOn){spell.reset();spellSync();spellQueryN=0;spellQueryUnknown=false;spellTexFor=nullptr;spellTexKey=nullptr;spellFade.reset();} /* task 34: no state block, upload buffer or surface may outlive the device state */
        resetMark(1);
        flushFrameIntervals("device-reset",enabled,effectKeys.settings);
        frameIntervals.reset();frameCost.reset();stallFrames.reset();mirrorResources.queryProfile={};backDescKnown=false;backSurface=nullptr;
        earlyCrowd.reset();
#ifdef NORTHLIGHT_PROFILE_BUILD
        crowdVisibility.reset();crowdMovie.reset();
#endif
        monitorFamilies.reset();
        NorthlightParticleTextures::cache().reset();NorthlightMaterialTextures::cache().reset();NorthlightTrackedBuffers::invalidateAll(true);gpuProfile->reset();gpuSceneProfile->reset();if(materialProfile)materialProfile->reset();gpuFrameStarted=gpuSceneSplit=gpuEffectsSplit=false;gpuTimer->reset();gpuBudgetQpc=0;boundQpc=0;cpuBudgetQpc=0;cpuEffectsQpc=0;gpuBound.reset();replayWait.reset();replaySkipPrev=0;replayWaitPrevNs=0;eventGpuWaitPrevNs=0;drop(latencyQuery);latencyPending=false;latencyFailed=false;
        drop(sceneEvent);scenePending=sceneFailed=false;terrainSubmitFrame=~0u;
        terrainSubmitFrame=~0u;resetMark(2);
        releaseResources(true);resetMark(3);
        if(world)world->reset(true);skyProjectionWidth=skyProjectionHeight=0;resetMark(4);
        if(water)water->reset();if(celestialDiscs)celestialDiscs->reset();if(shadowBlobs)shadowBlobs->reset(); weatherDetect.reset();weatherSample={}; /* 0.3.198 (rain) */failed=false;latchDrawGates();resetMark(5);
        if(pp&&world){D3DDEVICE_CREATION_PARAMETERS cp={};if(SUCCEEDED(ext->GetCreationParameters(&cp)))upgradeAutoDepth(parent,cp.AdapterOrdinal,cp.DeviceType,pp,world->nameMask()||world->contactAO(),"Reset");} /* 0.3.212 (task 32) */
        if(overlay)overlay->invalidate(); /* its D3DPOOL_DEFAULT buffers and font texture; recreated by its next draw */
        resetMark(6);hdrFrame.saveAndReset(ext);hdrColor.reset();hdrSkyForeground.reset();hdrUiPhase=false;releaseHdrTargets();releaseNativeDepth();resetMark(7);
        hdrAtUiBoundary=hdrLegacyPrepared=hdrSceneReady=hdrWorldSeen=hdrPresentFallback=hdrLegacySynced=false;hdrSkyValid=hdrSkyRejected=false;hdrTick=0;
#ifdef NORTHLIGHT_WATER
        if(!waterResetOnReplay)cooperativeWater.Lost();
        releaseTideglassTargets();
        waterCapsChecked=false;
#endif
        if(qaScene)qaScene->clear();
        hdr.active=false;HRESULT hr=ext->Reset(pp);resetMark(8);
#ifdef NORTHLIGHT_WATER
        if(!waterResetOnReplay&&SUCCEEDED(hr))cooperativeWater.Restored();
#endif
        if(SUCCEEDED(hr)){if(world)world->beginUpdateProfileFrame(frame,diagnosticId);frameParity.discardUnfinishedPair();if(nativeMoreLights)nativeMoreLights->deviceReset();hdr.logical=*pp;initNativeDepth();refreshWindowSize();hr=initHdrTargets();refreshPipeline();latchDrawGates();}resetMark(9);
        if(resetProfile){auto ms=[&](unsigned a,unsigned b){return 1000.*double(resetTicks[b].QuadPart-resetTicks[a].QuadPart)/double(cpuFrequency.QuadPart);};
            logf("RESET stages frame=%llu prepareMs=%.3f cachesMs=%.3f resourcesMs=%.3f worldMs=%.3f auxiliaryMs=%.3f overlayMs=%.3f hdrReleaseMs=%.3f backendMs=%.3f hdrTargetsMs=%.3f totalMs=%.3f",(unsigned long long)frame,ms(0,1),ms(1,2),ms(2,3),ms(3,4),ms(4,5),ms(5,6),ms(6,7),ms(7,8),ms(8,9),ms(0,9));}
        if(diagnostics()&&world)logf("RESET capture sources entries=%zu bytes=%zu limit=%zu retainedCPU=1 currentRevisionChecks=1",world->captureSources().snapshotCacheEntries(),world->captureSources().sharedSourceBytes(),world->captureSources().sharedSourceLimit());
        logf("Reset HRESULT=0x%08lx HDR=%d",(unsigned long)hr,int(hdr.active)); return hr;
    }
    // Frame boundary only (after clearFrame()): no draw of the finished frame
    // still references a trimmed cache. Warnings are logged with Diagnostics=0.
    void trimMemory(const NorthlightMemoryDiagnostics::Sample& trigger,const WorldRenderer::MemoryTrim& worldTrim,double worldTrimMs,NorthlightStreaming::CpuRetirementBatch* retirementBatch=nullptr){
        LARGE_INTEGER start={},surfaceEnd={},materialEnd={},stateEnd={},waterEnd={},end={};QueryPerformanceCounter(&start);
        if(surface)surface->reset();QueryPerformanceCounter(&surfaceEnd);
        if(autoBump)autoBump->trimMemory(memoryGuard.capsHalved(),retirementBatch);const bool keptNormals=modelNormals&&modelNormals->trimMemory(trigger.availableVirtual);QueryPerformanceCounter(&materialEnd);
        stateBlocks.clear();QueryPerformanceCounter(&stateEnd);
        if(water)water->releaseStateCache();QueryPerformanceCounter(&waterEnd);
        const auto& t=worldTrim;
        QueryPerformanceCounter(&end);const DWORD now=GetTickCount();
        const auto elapsed=[&](LARGE_INTEGER a,LARGE_INTEGER b){return cpuFrequency.QuadPart>0?1000.0*double(b.QuadPart-a.QuadPart)/double(cpuFrequency.QuadPart):0.0;};
        logf("MEMORY guard trim frame=%u exactWalk=1 beforeAvailableVirtualMiB=%llu beforeLargestFreeMiB=%llu regions=%llu freedEstimateMiB=%.1f terrainMiB=%.1f snapshotMiB=%.1f indexMiB=%.1f poolMiB=%.1f gpuCacheMiB=%.1f workerLocalGeometry=1 ms=%.3f surfaceMs=%.3f materialMs=%.3f stateBlocksMs=%.3f waterStateMs=%.3f worldMs=%.3f trims=%u tick=%lu worldQuiesceMs=%.3f terrainClearMs=%.3f snapshotClearMs=%.3f poolClearMs=%.3f replayGpuClearMs=%.3f meshPoolsMs=%.3f rigidClearMs=%.3f snapshotDeferredMiB=%.1f terrainDeferredMiB=%.1f critical=%u retainedNormalTarget=%u",frame,
            (unsigned long long)(trigger.availableVirtual>>20),(unsigned long long)(trigger.largestFree>>20),(unsigned long long)trigger.regions,
            double(t.total())/1048576,double(t.terrain)/1048576,double(t.snapshots)/1048576,double(t.indices)/1048576,double(t.pool)/1048576,double(t.gpu)/1048576,
            worldTrimMs+elapsed(start,end),elapsed(start,surfaceEnd),elapsed(surfaceEnd,materialEnd),elapsed(materialEnd,stateEnd),elapsed(stateEnd,waterEnd),worldTrimMs,memoryGuard.trims(),(unsigned long)now,
            t.quiesceMs,t.terrainMs,t.snapshotsMs,t.poolMs,t.replayGpuMs,t.meshPoolsMs,t.rigidMs,double(t.snapshotDeferred)/1048576,double(t.terrainDeferred)/1048576,unsigned(memoryGuard.capsHalved()),unsigned(keptNormals));
        try{if(memoryDiagnostics)memoryDiagnostics->request();}catch(...){} /* after-trim sample */
    }
    // RenderProfile: one line per frame kind present in the window, then all frames:
    // mean,p50,p95,p99,max. With DiagReplayProbe the windows are the probe's (mode=).
    // Cost per frame: 5 clock reads (3 at Present, 2 around renderEffects).
    void logFrameCost(){
        namespace P=NorthlightRenderThreadProbe;P::Report r=frameCost.take();
        LARGE_INTEGER a={},b={},t={};QueryPerformanceCounter(&a);for(unsigned i=0;i<32;++i)QueryPerformanceCounter(&t);QueryPerformanceCounter(&b);
        const double qpcNs=cpuFrequency.QuadPart>0?double(b.QuadPart-a.QuadPart)*1e9/double(cpuFrequency.QuadPart)/33.0:0.0;
        for(unsigned k=0;k<=P::Kinds;++k){const P::Summary* s=k<P::Kinds?r.kinds[k]:r.all;if(!s[0].count)continue;
            if(P::profiling())logf("FRAME cost device=%ld frame=%u window=%llu probeMode=%s kind=%s frames=%u windowFrames=%u excluded=%u frameMs=%.3f,%.3f,%.3f,%.3f,%.3f effectsMs=%.3f,%.3f,%.3f,%.3f,%.3f finishMs=%.3f,%.3f,%.3f,%.3f,%.3f presentMs=%.3f,%.3f,%.3f,%.3f,%.3f clockReadsPerFrame=5 timerUsPerFrame=%.2f",
                diagnosticId,frame,(unsigned long long)frameCostWindow,P::probeModeName(frameCostMode),P::kindName(k),s[0].count,r.frames,r.excluded,
                s[P::Frame].mean,s[P::Frame].p50,s[P::Frame].p95,s[P::Frame].p99,s[P::Frame].max,s[P::Effects].mean,s[P::Effects].p50,s[P::Effects].p95,s[P::Effects].p99,s[P::Effects].max,
                s[P::Finish].mean,s[P::Finish].p50,s[P::Finish].p95,s[P::Finish].p99,s[P::Finish].max,s[P::Present].mean,s[P::Present].p50,s[P::Present].p95,s[P::Present].p99,s[P::Present].max,5*qpcNs/1000.0);
        }
    }
    // Actual draw counters and timings; synthetic microbenchmarks belong in tests.
    void logDrawGate(unsigned sampleFrame,bool frameApplied,double qpcNs,unsigned long long frameReads){
        const double ms=1000.0/double(cpuFrequency.QuadPart);
        const bool scene=gateSceneEnd.QuadPart&&gatePresentDone&&gateSceneEnd.QuadPart>=gatePresentDone;
        // 0.3.180 (D0): the owner's outer gate entries by site class; gameCalls is their sum (every lock site is a MirrorGuard now).
        // 0.3.182 (D1): they are elided (the mutex only while a foreign call is in flight: GATE threads ownerLocked).
        MirrorGate& gate=mirrorState.gate;
        const unsigned acqDevice=gate.takeAcquired(MirrorSite::Device),acqRegistry=gate.takeAcquired(MirrorSite::Registry),acqResource=gate.takeAcquired(MirrorSite::Resource),
            acqOther=gate.takeAcquired(MirrorSite::StateBlock)+gate.takeAcquired(MirrorSite::SwapChain)+gate.takeAcquired(MirrorSite::Raw);
        const unsigned gameCalls=acqDevice+acqRegistry+acqResource+acqOther,perf=perfCalls.load(std::memory_order_relaxed);
        const unsigned long long generations=NorthlightTrackedBuffers::clock.load(std::memory_order_relaxed)-gateStart.generations;
        const GateCounts& n=gateCounts;
        if(NorthlightRenderThreadProbe::profiling())logf("DRAWGATE frame=%u perDrawTimers=1 applied=%u far=%u captureSkipped=%u draws=%u sceneDraws=%u sceneMs=%.4f sceneReads=%llu frameReads=%llu qpcNs=%.1f "
            "drawGateMs=%.4f prepMs=%.4f captureMs=%.4f waterMs=%.4f effectsMs=%.4f p=%u c=%u w=%u missingVS=%u terrain=%u wmo=%u ui=%u fullPasses=%u shadowSwaps=%u audits=%u "
            "blobCalls=%u blobTextures=%u blobClaimed=%u gameCalls=%u perfCalls=%u bufferGenerations=%llu bufferCreates=%u processVertices=%u acqDevice=%u acqRegistry=%u acqResource=%u acqOther=%u vsCacheHits=%llu vsCacheMisses=%llu weatherDraws=%u weatherPrims=%u",
            sampleFrame,unsigned(frameApplied),unsigned(world&&world->lastFarDrawn()),unsigned(world&&world->captureSkippedLastFrame()),drawCalls-frameStartDrawCalls,scene?gateSceneDraws-frameStartDrawCalls:0u,
            scene?double(gateSceneEnd.QuadPart-gatePresentDone)*ms:-1.0,scene?gateSceneReads-frameStartScopeReads:0ull,frameReads,qpcNs,
            std::max(0.0,double(cpuPrep-cpuCapture-cpuEffects)*ms),cpuPrep*ms,cpuCapture*ms,cpuWaterCapture*ms,cpuEffects*ms,
            n.prep,n.capture,n.water,missingVS-gateStart.missingVS,terrainDraws-gateStart.terrain,n.wmo,uiDraws-gateStart.ui,n.fullPasses,terrainShadowDraws-gateStart.shadowSwaps,n.audits,
            n.blobCalls,n.blobTextures,n.blobClaimed,gameCalls,perf,generations,n.bufferCreates,n.processVertices,
            acqDevice,acqRegistry,acqResource,acqOther,vsCacheHits-gateStart.vsHits,vsCacheMisses-gateStart.vsMisses,weatherSample.draws,weatherSample.primitives); /* 0.3.198 (rain): derived from the sample, no per-draw counter */
        if(particleRouteStats.draws)logf("PARTICLE_ROUTE frame=%u draws=%u entered=%u shaderClassifications=%u budgetRejected=%u",
            sampleFrame,particleRouteStats.draws,particleRouteStats.entered,particleRouteStats.shaderClassifications,particleRouteStats.budgetRejected);
        if(n.materialViews)logf("MATERIAL_VIEW_SYNC frame=%u requests=%u updates=%u",sampleFrame,n.materialViews,n.materialViewUpdates);
    }
    void advanceShaderWarmup(){
#ifdef NORTHLIGHT_EXTERNAL_ASSETS
        const auto now=GetTickCount64();
        if(!shaderWarmupStarted){
            shaderWarmupStarted=now; // Give the loading card one Present before submitting work.
            return;
        }
        const auto deadline=now+3;
        do{
            const auto& shader=NorthlightAssets::Shaders[shaderWarmupCompleted];
            const HRESULT hr=ext->warmShader(reinterpret_cast<const DWORD*>(NorthlightAssets::data+shader.offset),shader.vertex);
            if(hr==D3DERR_DEVICELOST)return;
            ++shaderWarmupCompleted;
            if(FAILED(hr)){
                ++shaderWarmupFailed;
                logf("SHADER_WARMUP create failed shader=%s status=0x%08lx",shader.name,(unsigned long)hr);
            }
        }while(shaderWarmupCompleted<ShaderObjectCount&&GetTickCount64()<deadline);
        if(shaderWarmupCompleted==ShaderObjectCount){
            shaderWarmupEnabled=false;
            shaderWarmupFinished=GetTickCount64();
            logf("SHADER_WARMUP completed=%u/%u failed=%u elapsedMs=%llu",shaderWarmupCompleted,ShaderObjectCount,
                 shaderWarmupFailed,(unsigned long long)(shaderWarmupFinished-shaderWarmupStarted));
        }
#endif
    }
    // Draw only at the primary swap chain's Present, after the game's scene.
    void drawOverlay(bool implicitChain){
        if(!implicitChain)return;
        const bool warming=shaderWarmupEnabled;
        const auto warmupReady=[&]{return shaderWarmupFinished&&GetTickCount64()-shaderWarmupFinished<650;};
        if(!warming&&!warmupReady()&&(!overlay||!overlay->visible()))return;
        ExtensionDevice::RawScope raw(*ext);
        if(warming&&ext->TestCooperativeLevel()==D3D_OK)advanceShaderWarmup();
        const NorthlightOverlay::ShaderWarmupProgress progress{
            shaderWarmupCompleted,ShaderObjectCount,shaderWarmupFailed};
        const auto* status=((warming&&shaderWarmupEnabled)||warmupReady())?&progress:nullptr;
        if(!overlay||(!status&&!overlay->visible()))return;
        NorthlightD3D9Timing::Recorder::Scope monitor(monitorFamilies.get(),"Overlay");
        SavedState saved(ext,&stateBlocks);
        if(saved.ok){reportHdrStatus(false);overlay->draw(hdr.active?effectiveHdrSettings().uiWhite:0,hdr.active?hdrPresentBack:nullptr,status);}
    }
    void finishFrame(bool implicitChain=true) {
        Guard mirrorLock(mirrorState.gate);
        rainMrtUnbind(); /* 0.3.202 (rain mask MRT): Present, both paths (Device and SwapChain) */
        if(hdr.active&&!hdrUiPhase)extensionWork("HDR final boundary",[&]{
            ExtensionDevice::RawScope raw(*ext);const bool ownScene=SUCCEEDED(ext->BeginScene());hdrAtUiBoundary=hdrPresentFallback=true;
            if(!applied){renderEffects();spellReplay();}hdrBegin(false);if(ownScene)ext->EndScene();
        });
        if(spellOn)spellFlush(NorthlightSpellLayer::Reason::Frame,false,NorthlightSpellLayer::InPlaceKind::None,"present"); /* task 34: Present before the boundary */
        if(hdr.active&&hdrUiPhase&&hdrFrame.nativeUiActive())extensionWork("HDR native UI resolve",[&]{
            const HRESULT hr=hdrResolveUi(hdrPresentBack);
            if(FAILED(hr)&&hdrFailuresLogged++<8)logf("HDR native UI resolve failed frame=%u HRESULT=0x%08lx",frame,(unsigned long)hr);
        });
        struct InvalidateOnReturn {DeviceMirror& state;~InvalidateOnReturn(){state.invalidate();}} invalidate{mirrorState};
        if(extensionFault){monitorFamilies.reset();clearFrame();drawOverlay(implicitChain);return;}
        const unsigned finishedFrame=frame;const bool effectsApplied=applied,worldSeen=terrain;
        using namespace NorthlightDiagnosticCapture;
        const bool hdrCapture=implicitChain&&(pending().load(std::memory_order_relaxed)&Hdr)&&take(Hdr);
        const bool parityPending=implicitChain&&frameParity.pending();
        const bool paritySingleSample=worldDepthDescKnown&&worldDepthDesc.MultiSampleType==D3DMULTISAMPLE_NONE;
        const bool parityDepthReadable=depthSnapshotFormat==D3DFORMAT(MAKEFOURCC('I','N','T','Z'))||
            (paritySingleSample&&(depthSnapshotFormat==D3DFORMAT(MAKEFOURCC('D','F','2','4'))||
             (nativeDepthSampling&&depthSnapshotFormat==D3DFMT_R32F&&worldDepthDesc.Format==D3DFORMAT(MAKEFOURCC('I','N','T','Z')))));
        const bool parityReady=parityPending&&hdr.active&&terrain&&applied&&!menuScene&&captured&&worldDepthDescKnown&&
            parityDepthReadable&&world&&world->ready()&&
            (!frameParity.requiresWorldGeometry()||world->parityGeometryReady());
        D3DSURFACE_DESC parityDepth{};
        const bool parity=parityPending&&frameParity.select(finishedFrame,parityReady);
        if(parity){parityDepth=worldDepthDesc;gpuDiagnosticFrame=true;}
        if(hdrCapture)gpuDiagnosticFrame=true;
        if(parity&&parityReady){
            ExtensionDevice::RawScope raw(*ext);
            world->captureProducts(frameParity.outputDirectory(),finishedFrame,finishedFrame,parityDepth.Width,parityDepth.Height,true,false,paritySingleSample);
            world->captureParityLocalSources(frameParity.outputDirectory(),finishedFrame,parityDepth.Width,parityDepth.Height);
#ifdef NORTHLIGHT_REPLAY_STAND
            world->capturePointCubes(frameParity.outputDirectory(),finishedFrame,parityDepth.Width,parityDepth.Height);
#endif
        }
        monitorPrimary=implicitChain;extensionWork("frame finish",[&]{finishFrameImpl();});
        if(hdr.active&&!hdrUiPhase)extensionWork("HDR frame finish",[&]{if(SUCCEEDED(hdrBegin(true)))hdrBoundaryLog("present",finishedFrame,effectsApplied,worldSeen);});
        drawOverlay(implicitChain);
        if(monitorFamilies){
            // Keep the original frame timestamp while including the current
            // settings draw. Query reads never flush or wait for the GPU.
            auto& costs=*monitorFamilies;
            costs.finish();
            NorthlightPerformance::store().publish(reinterpret_cast<uintptr_t>(ext),costs.tick,cpuFrequency.QuadPart,costs.eligible,costs.sample);
            costs.sample={};
        }
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(implicitChain&&(diagnostics()||(!earlyCrowd.automatic()&&earlyCrowd.full())))
            crowdMovie.record(real,finishedFrame,earlyCrowd.dense(),[](const char* format,auto... args){logf(format,args...);});
#endif
        if(hdrCapture)extensionWork("HDR diagnostic capture",[&]{
            ExtensionDevice::RawScope raw(*ext);
            D3DSURFACE_DESC target{};
            if(!hdr.active||!hdrUiPhase||!hdrPresentBack||FAILED(hdrPresentBack->GetDesc(&target))){
                logf("HDR_PRESENT_CAPTURE frame=%u saved=0 reason=hdr-unavailable",finishedFrame);
                return;
            }
            const auto directory=hdrCaptureFrame==finishedFrame&&!hdrCaptureDirectory.empty()?hdrCaptureDirectory:
                NorthlightWorldDiagnostics::directory(NorthlightFiles::pathUtf8(rootPath));
            if(directory.empty())return;
            const auto save=[&](IDirect3DSurface9* surface,const char* name){
                return NorthlightWorldDiagnostics::product(ext,surface,directory,name,1,true,target.Width,target.Height,target.Format,finishedFrame);
            };
            const bool linear=save(hdrFrame.surface(),"hdr-linear-input");
            const bool present=save(hdrPresentBack,"hdr-present");
            logf("HDR_PRESENT_CAPTURE frame=%u saved=%u directory=%s",finishedFrame,unsigned(linear&&present),directory.c_str());
        });
        if(implicitChain&&qaScene)recordQaScene(finishedFrame);
        if(parity){
            ExtensionDevice::RawScope raw(*ext);
            auto* native=hdr.logical.SwapEffect==D3DSWAPEFFECT_DISCARD&&!hdrLegacySynced?hdrLegacyBack:nullptr;
            frameParity.save(ext,finishedFrame,hdrPresentBack,depthTex,parityDepth,parityReady&&hdrUiPhase&&!extensionFault,
                             hdrFrame,hdrFrameSettings,native);
        }
    }
    // 0.3.198 (rain): frame end, on the finishing thread, under the gate: the frame's sample into the tracker, the state to the
    // world, the hot candidate rotated on every frame it counted no draws, and the WEATHER lines.
    void weatherFrame(unsigned sampleFrame){
        if(!enabled){weatherSample={};weatherTick=0;return;}
        namespace W=NorthlightWeather;
        if(gateFrame){logWeatherProbe(sampleFrame);weatherProbe={};}
        LARGE_INTEGER now={};double dt=0;
        const bool fixedClock=NorthlightFrameParityClock::enabled();
        if(cpuFrequency.QuadPart>0&&(fixedClock||QueryPerformanceCounter(&now))){
            if(fixedClock)now.QuadPart=NorthlightFrameParityClock::counter(sampleFrame,cpuFrequency.QuadPart);
            if(weatherTick)dt=double(now.QuadPart-weatherTick)/double(cpuFrequency.QuadPart);
            weatherTick=now.QuadPart;
        }
        surfaceTime+=std::clamp(dt,0.,.1);
        if(!mirrorState.enabled){weatherDetect.setOff(true);if(!weatherOffReported){weatherOffReported=true;logf("WEATHER detect=off (mirror inactive)");}}
        weatherSample.kind=weatherSample.draws?weatherDetect.hotKind:W::Kind::None;
        { // the game's own weather state is the primary source when its proofs and reads succeed; the detector is the fallback and the cross-check
            const bool memoryWanted=NorthlightWeatherMemory::enabled()&&(!world||world->weatherMemorySetting()); /* WeatherMemory=0: no proofs and no reads at all */
#ifdef NORTHLIGHT_NATIVE_GX
            const auto* frame=memoryWanted?NorthlightNativeClient::currentFrame():nullptr;
            const NorthlightWeatherMemory::Reading memory=frame?NorthlightWeatherMemory::Reading{
                true,W::nativeKind(frame->weatherType),frame->weatherIntensity,W::nativeIntensity(frame->weatherIntensity)}:
                NorthlightWeatherMemory::Reading{};
#elif defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
            const auto memory=memoryWanted?NorthlightX64World::readWeather():NorthlightWeatherMemory::Reading{};
#else
            const NorthlightWeatherMemory::Reading memory=memoryWanted?weatherMemory.frame(NorthlightWorldContext::readSelf):NorthlightWeatherMemory::Reading{};
#endif
            const bool memoryCounts=NorthlightWeatherMemory::counts(memoryWanted,memory.valid);skyBandSeen=false;
            weatherSample.memory=memoryCounts;weatherSample.memoryKind=memory.kind;weatherSample.memoryIntensity=memory.intensity;
            if(memoryWanted&&int(memory.valid)!=weatherMemoryState){weatherMemoryState=int(memory.valid);
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
                logf("WEATHER memory %s (x64 layout=%d kind=%s storm=%.3f intensity=%.3f)",memory.valid?"valid":"invalid, texture detector in use",int(NorthlightX64World::worldImage().layout.weather!=0),W::kindName(memory.kind),memory.stormIntensity,memory.intensity);
#else
                logf("WEATHER memory %s (proofs=%d reads=%u failures=%u kind=%s storm=%.3f intensity=%.3f)",memory.valid?"valid":"invalid, texture detector in use",int(weatherMemory.proofsOk()),weatherMemory.reads,weatherMemory.failures,W::kindName(memory.kind),memory.stormIntensity,memory.intensity);
#endif
            }
            const auto sort=weatherCross.frame(memoryCounts,memory.intensity>0?memory.kind:W::Kind::None,weatherSample.kind);
            if(sort!=NorthlightWeatherMemory::CrossCheck::Result::Agree)logf("WEATHER memory and texture detector disagree: %s (memory kind=%s storm=%.3f intensity=%.3f, texture kind=%s draws=%u)",NorthlightWeatherMemory::CrossCheck::name(sort),W::kindName(memory.kind),memory.stormIntensity,memory.intensity,W::kindName(weatherSample.kind),weatherSample.draws);
        }
        weatherTracker.frame(weatherSample,float(dt));const W::State& st=weatherTracker.state();
        const bool counted=weatherSample.draws!=0;const W::Sample frameSample=weatherSample;weatherSample={};
        weatherDetect.endFrame(counted); /* hot drew: it stays; otherwise the next candidate (the tracker's hold bridges the rotation) */
        if(world)world->setWeather(st);
        // 0.3.199 (rain mist): armed for the next frame while the weather is rain (the tracker's hold bridges detection gaps) and RainBlend is on.
        weatherDetect.mistArmed=mirrorState.enabled&&st.kind==W::Kind::Rain&&world&&world->rainBlendSetting()&&weatherDetect.mistCount();
        const unsigned mistSkips=weatherMistSkips,mistUnknown=weatherMistUnknown,mistOther=weatherMistOtherStage;weatherMistSkips=weatherMistUnknown=weatherMistOtherStage=0;
        const unsigned rainMaskCount=rainMaskDraws,rainMrtRunCount=rainMrtRuns,rainMaskSkipCount=rainMaskSkips;rainMaskDraws=rainMrtRuns=rainMaskSkips=0; /* 0.3.202 (rain mask MRT) */
        if(FAILED(rainMaskResolveHr)&&!rainMaskResolveLogged){rainMaskResolveLogged=true;logf("WEATHER rain mask resolve failed HRESULT=0x%08lx",(unsigned long)rainMaskResolveHr);}
        const bool high=st.blend>=W::kBlendLogHigh,low=st.blend>=W::kBlendLogLow;
        weatherLogClock+=dt;
        const bool change=st.kind!=weatherLoggedKind||high!=weatherLoggedBlendHigh||low!=weatherLoggedBlendLow;
        if(change||(diagnostics()&&st.kind!=W::Kind::None&&weatherLogClock>=10.0)){
            weatherLogClock=0;weatherLoggedKind=st.kind;weatherLoggedBlendHigh=high;weatherLoggedBlendLow=low;
            logf("WEATHER kind=%s prims=%u draws=%u intensity=%.3f blend=%.3f candidates=%u generation=%u hot=%p mists=%u mistArmed=%d mistSkips=%u mistUnknownStage0=%u mistOtherStage=%u mistOverflows=%u rainMask=%u rainMrtRuns=%u rainMaskSkips=%u",W::kindName(st.kind),frameSample.primitives,frameSample.draws,st.intensity,st.blend,weatherDetect.count(),weatherDetect.generation,weatherDetect.hot,weatherDetect.mistCount(),int(weatherDetect.mistArmed),mistSkips,mistUnknown,mistOther,weatherDetect.mistOverflows,rainMaskCount,rainMrtRunCount,rainMaskSkipCount);
        }
    }
    void logWeatherProbe(unsigned sampleFrame){
        logf("WEATHER probe frame=%u maxDrawPrims=%u tex=%p known=%d candidate=%d vs=%d ps=%d hot=%p hotDraws=%u tall=%u overflows=%u",sampleFrame,weatherProbe.count,weatherProbe.texture,int(weatherProbe.known),int(weatherProbe.candidate),int(weatherProbe.vs),int(weatherProbe.ps),weatherDetect.hot,weatherSample.draws,weatherDetect.tallSeen,weatherDetect.overflows);
    }
    // 0.3.200 (gpu budget): once per frame: a finished timer reading (if any) updates the controller and the world's level; a level change is
    // logged (the first 32 always, later with Diagnostics), the state on RenderProfile sample frames. GpuBudgetMs=0: level 0, nothing measured.
    void gpuBudgetFrame(){
        if(!enabled)return;
        // Present latency plus pending EVENT/FLUSH time, smoothed per frame. Known only with the latency limit (command stream, framesAhead>=2);
        // unknown: the budgets lighten as before 45. Not GPU-bound = the CPU is the limit, so the GPU budget buys nothing and the CPU budget acts.
        const std::int64_t boundNow=qpcNow();
        const float boundDt=boundQpc&&cpuFrequency.QuadPart>0?float(double(boundNow-boundQpc)/double(cpuFrequency.QuadPart)):0.f;
        // gxFixLag can finish the GPU fence in EVENT/FLUSH before Present ever
        // waits. Count that pending interval, not the whole queue round trip.
        const auto eventGpuNs=streamStats?NorthlightStream::get(streamStats->eventGpuWaitNs):0;
        const float eventGpuMs=boundQpc&&eventGpuNs>=eventGpuWaitPrevNs?float(double(eventGpuNs-eventGpuWaitPrevNs)*1e-6):0.f;
        eventGpuWaitPrevNs=eventGpuNs;
        const bool boundPrimed=boundQpc!=0;
        if(limitGpuLatency&&!latencyFailed)gpuBound.update(float(latencyLastMs)+eventGpuMs,boundDt);else gpuBound.reset();
        boundQpc=boundNow;
        boundKnown=limitGpuLatency&&!latencyFailed;gpuLimited=!boundKnown||gpuBound.bound();
        // The game thread's wait for this thread (Present + backpressure + EVENT queue wait), from the stream's relaxed atomic counters: when the game never waits, this thread is not what limits the frame.
        replayKnown=streamStats!=nullptr;
        if(replayKnown){const std::uint64_t waitNs=NorthlightStream::get(streamStats->presentNs)+NorthlightStream::get(streamStats->backpressureNs)+NorthlightStream::get(streamStats->eventReplayWaitNs);
            // A frame the replay skipped (StreamFrameSkip: it fell two frames behind, so the game did not have to wait) is a replay-bound frame too: it counts as a full capped wait.
            const std::uint64_t skips=NorthlightStream::get(streamStats->skippedFrames);const bool skippedNow=boundPrimed&&skips>replaySkipPrev;replaySkipPrev=skips;
            replayWait.update(skippedNow?NorthlightGpuBudget::MaxWaitMs:boundPrimed&&waitNs>=replayWaitPrevNs?float(double(waitNs-replayWaitPrevNs)*1e-6):0.f,boundDt);replayWaitPrevNs=waitNs;}
        else replayWait.reset();
        cpuLimited=(!replayKnown||replayWait.bound())&&(!boundKnown||!gpuBound.bound());
        const unsigned budget=world?world->gpuBudgetMs():0;
        if(!budget){gpuBudget.reset();gpuBudgetQpc=0;if(world)world->setGpuBudgetLevel(0);return;}
        double ms=0;
        if(gpuTimer&&gpuTimer->poll(ms)){const std::int64_t now=qpcNow();
            const float dt=gpuBudgetQpc&&cpuFrequency.QuadPart>0?float(double(now-gpuBudgetQpc)/double(cpuFrequency.QuadPart)):0.f;gpuBudgetQpc=now;gpuBudgetLastMs=ms;
            const unsigned before=gpuBudget.level;world->setGpuBudgetLevel(gpuBudget.update(float(budget),float(ms),dt,gpuLimited));
            if(gpuBudget.level!=before&&(gpuBudget.changes<=32||diagnostics()))
                logf("GPUBUDGET level %u -> %u smoothed=%.3f budget=%u changes=%u",before,gpuBudget.level,double(gpuBudget.smoothed),budget,gpuBudget.changes);}
        if(limitGpuLatency&&sampled()&&NorthlightRenderThreadProbe::profiling()){logf("CSTREAM GPU latency waits=%llu waitMs=%.1f earlySceneSubmits=%u terrainSceneSubmits=%u overlap=%u overlapSubmits=%u overlapBusy=%u overlapErrors=%u",
            (unsigned long long)latencyWaits,latencyWaitMs,earlySceneSubmits,terrainSceneSubmits,unsigned(overlapScene),overlapSubmits,overlapBusy,overlapErrors);
            latencyWaits=0;latencyWaitMs=0;earlySceneSubmits=terrainSceneSubmits=overlapSubmits=overlapBusy=overlapErrors=0;}
        if(sampled()&&NorthlightRenderThreadProbe::profiling())logf("GPUBUDGET ms=%.3f smoothed=%.3f budget=%.1f level=%u gpuWait=%.2f gpuBound=%d eventWait=%.2f scope=deferred-captures-and-effects inSceneCaptureIncluded=0 cpuGpuAdditive=0",gpuBudgetLastMs,double(gpuBudget.smoothed),double(budget),gpuBudget.level,double(gpuBound.smoothed),boundKnown?int(gpuBound.bound()):-1,double(eventGpuMs));
    }
    // task 45: ActorShadowCpuMs. The effects span of this frame (renderEffects from the applied check to its return: the world render incl. the actor shadow replay,
    // job joins and the effect passes' D3D calls; NOT the capture of the frame's draws, which is spread over per-draw hooks and only timed on sample frames) feeds a
    // second controller (same hysteresis); its level sets the effective actor shadow radius. It lightens only while the frame is not GPU-bound (or the signal is unknown).
    void cpuBudgetFrame(){
        if(!enabled)return;
        const unsigned budget=world?world->actorShadowCpuMs():0;
        if(!budget){cpuBudget.reset();cpuBudgetQpc=0;cpuEffectsQpc=0;if(world)world->setCpuBudgetLevel(0);return;}
        if(cpuEffectsQpc>0&&cpuFrequency.QuadPart>0){const std::int64_t now=qpcNow();
            const float dt=cpuBudgetQpc?float(double(now-cpuBudgetQpc)/double(cpuFrequency.QuadPart)):0.f;cpuBudgetQpc=now;
            const double ms=double(cpuEffectsQpc)*1000.0/double(cpuFrequency.QuadPart);cpuBudgetLastMs=ms;cpuEffectsQpc=0;
            const unsigned before=cpuBudget.level;world->setCpuBudgetLevel(cpuBudget.update(float(budget),float(ms),dt,cpuLimited));
            if(cpuBudget.level!=before&&(cpuBudget.changes<=32||diagnostics()))
                logf("CPUBUDGET level %u -> %u smoothed=%.3f budget=%u radius=%u changes=%u",before,cpuBudget.level,double(cpuBudget.smoothed),budget,world->effectiveActorShadowRadius(),cpuBudget.changes);}
        if(sampled()&&NorthlightRenderThreadProbe::profiling())logf("CPUBUDGET ms=%.3f smoothed=%.3f budget=%.1f level=%u radius=%u gpuBound=%d replayWait=%.2f replayBound=%d scope=deferred-submit inSceneCaptureIncluded=0",cpuBudgetLastMs,double(cpuBudget.smoothed),double(budget),cpuBudget.level,world->effectiveActorShadowRadius(),boundKnown?int(gpuBound.bound()):-1,double(replayWait.smoothed),replayKnown?int(replayWait.bound()):-1);
    }
    bool frameIntervalsEnabled()const{
        static const bool intervalOnly=[] {const char* v=std::getenv("NORTHLIGHT_FRAME_INTERVALS");return v&&v[0]=='1'&&!v[1];}();
        return diagnostics()||intervalOnly;
    }
    void flushFrameIntervals(const char* reason,bool mode,const NorthlightEffectSwitches::Settings& effects){
        NorthlightFrameIntervals::Report r;const bool focused=intervalFocus;
        const bool have=frameIntervals.takePartial(r);intervalFocus=true;
        if(!frameIntervalsEnabled()||!have)return;
        const auto deltas=r.csv();
        logf("FRAME interval device=%ld frame=%u tick=%lu enabled=%d samples=%u meanMs=%.3f p50Ms=%.3f p95Ms=%.3f maxMs=%.3f fps=%.2f gi=%u shadows=%u fog=%u focus=%d complete=0 reason=%s monotonicNs=%llu qpcHz=%lld lastPresent=%u deltas=%s",
             diagnosticId,frame,(unsigned long)GetTickCount(),int(mode),r.count,r.meanMs,r.p50Ms,r.p95Ms,r.maxMs,1000.0/r.meanMs,unsigned(effects.gi),unsigned(effects.shadows),unsigned(effects.fog),int(focused),reason,(unsigned long long)NorthlightStream::nowNs(),(long long)r.frequency,r.lastFrame,deltas.data());
    }
    void finishFrameImpl() {
#ifdef NORTHLIGHT_WATER
        if(cooperativeWaterEnabled)cooperativeWater.ExpireSceneryPoses();
#endif
        nameMaskRunEnd(); /* 0.3.212 (task 32) */
        captureEffectDiagnostics();
        const auto frameEffects=effectKeys.settings;const bool frameEnabled=enabled;
        bool diagnosticFrame=gpuDiagnosticFrame||nativeCaptureDiagnostic||worldDebug>=NormalsView;gpuDiagnosticFrame=false;
#ifdef NORTHLIGHT_REPLAY_STAND
        if(NorthlightCaptureWork::selected(frame)){
            diagnosticFrame=true;
            logf("CAPTURE_WORK_FRAME device=%ld epoch=%llu frame=%u rows=%u bufferRows=%u fpsEligible=0 cpuSourceBytes=%zu gpuSceneBytes=%zu",
                diagnosticId,(unsigned long long)captureWorkEpoch,frame,captureWorkRows,
                captureWorkBufferRows,
                NorthlightSourceIdentity::cpuLiveBytes.load(std::memory_order_relaxed),gpuScene?gpuScene->native.chargedBytes():0);
            if(world)world->reportReplayCopyMemory(frame);
            captureWorkRows=captureWorkBufferRows=0;
        }
#endif
        if(diagnosticFrame){flushFrameIntervals(nativeCaptureDiagnostic?"native-trace-capture":"gpu-diagnostic-capture",frameEnabled,frameEffects);frameIntervals.reset();intervalFocus=true;}
        // Focus also goes on the FRAME interval line (0 if any frame since the last line lacked it): a background
        // window runs at the client's own frame cap (maxFPSBk), which is not renderer cost.
        D3DDEVICE_CREATION_PARAMETERS cp={};
        if(focusWindowKnown)cp.hFocusWindow=focusWindow;
        else if(SUCCEEDED(ext->GetCreationParameters(&cp))){focusWindow=cp.hFocusWindow;focusWindowKnown=true;}
        const bool focus=cp.hFocusWindow&&GetForegroundWindow()==cp.hFocusWindow;intervalFocus&=focus;
        LARGE_INTEGER intervalTick={};NorthlightFrameIntervals::Report intervalReport;
        if(!diagnosticFrame&&frameIntervalsEnabled()&&QueryPerformanceCounter(&intervalTick)&&frameIntervals.sample(intervalTick.QuadPart,cpuFrequency.QuadPart,frame,intervalReport)){
            const auto deltas=intervalReport.csv();
            logf("FRAME interval device=%ld frame=%u tick=%lu enabled=%d samples=%u meanMs=%.3f p50Ms=%.3f p95Ms=%.3f maxMs=%.3f fps=%.2f gi=%u shadows=%u fog=%u focus=%d qpcHz=%lld lastPresent=%u lastQpc=%lld deltas=%s",diagnosticId,frame,(unsigned long)GetTickCount(),enabled,intervalReport.count,intervalReport.meanMs,intervalReport.p50Ms,intervalReport.p95Ms,intervalReport.maxMs,1000.0/intervalReport.meanMs,unsigned(frameEffects.gi),unsigned(frameEffects.shadows),unsigned(frameEffects.fog),int(intervalFocus),(long long)intervalReport.frequency,intervalReport.lastFrame,(long long)intervalTick.QuadPart,deltas.data());intervalFocus=true;}
        if(diagnostics()){gpuProfile->poll();if(gpuSceneProfile)gpuSceneProfile->poll();}
        earlyCrowd.finish(frame,diagnostics()||traceShadowHandoff(),[](const char* format,auto... args){logf(format,args...);});
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(diagnostics())crowdVisibility.poll(frame,[](const char* format,auto... args){logf(format,args...);});
        if(!earlyCrowd.automatic()&&(diagnostics()||earlyCrowd.full()))
            earlyCrowd.poll(frame,[](const char* format,auto... args){logf(format,args...);},world?world->takeCrowdSeeded():0);
#if !defined(_WIN64)
            modelPackets.report(frame,[](const char* format,auto... args){logf(format,args...);});
#endif
#ifndef _WIN64
        if(world)world->reportPoseTrial(frame);
#endif
#endif
        if(materialProfile)materialProfile->poll();if(world)world->pollMaterialProfile();pollProjectedAudit();
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN64)
        if (shaderClockReady && frame % 16 == 0) {
            NorthlightDxvk::TimestampCalibration::Sample sample;
            if (shaderClock.read(sample))
                logf("SCENE_SHADER_CLOCK device=%ld frame=%u gpuTicks=%llu qpcTicks=%llu qpcHz=%lld maxDeviationNs=%llu",
                    diagnosticId,frame,(unsigned long long)sample.gpuTicks,(unsigned long long)sample.qpcTicks,
                    (long long)cpuFrequency.QuadPart,(unsigned long long)sample.maxDeviationNs);
        }
#endif
        if(diagnostics()&&frame%600==0)logClientLatency(frame,"periodic");
        const auto monitorCpuTicks=cpuEffectsQpc;
        gpuBudgetFrame();cpuBudgetFrame(); /* task 45 */
        if(monitorPrimary&&NorthlightPerformance::store().wanted(reinterpret_cast<uintptr_t>(ext))){
            if(!monitorFamilies)monitorFamilies=std::make_unique<NorthlightD3D9Timing::Recorder>(ext,NorthlightStream::nowNs);
            LARGE_INTEGER monitorTick{};QueryPerformanceCounter(&monitorTick);
            auto& sample=monitorFamilies->sample;sample.at=NorthlightPerformance::nowMs();sample.sceneWidth=width;sample.sceneHeight=height;
            if(gpuBudgetQpc&&cpuFrequency.QuadPart>0&&monitorTick.QuadPart-gpuBudgetQpc<cpuFrequency.QuadPart)sample.effectsGpuMs=gpuBudgetLastMs;
            if(monitorCpuTicks>0&&cpuFrequency.QuadPart>0)sample.effectsCpuMs=double(monitorCpuTicks)*1000/double(cpuFrequency.QuadPart);
            if(streamStats){sample.streamed=true;sample.eventWaitNs=NorthlightStream::get(streamStats->eventGpuWaitNs);sample.queueIdleNs=NorthlightStream::get(streamStats->replayIdleNs);}
            monitorFamilies->tick=monitorTick.QuadPart;monitorFamilies->eligible=focus&&!diagnosticFrame;
        }else monitorFamilies.reset();
        // Poll only while this game owns foreground focus.
        const bool ctrl=(GetAsyncKeyState(VK_CONTROL)&0x8000)!=0;
        const bool shift=(GetAsyncKeyState(VK_SHIFT)&0x8000)!=0;
        const bool modifiers=ctrl&&shift;
        bool k10=focus&&modifiers&&(GetAsyncKeyState(VK_F10)&0x8000);
        const unsigned componentKeys=componentKeysDown();
        if(effectKeys.poll(focus,modifiers,componentKeys)){
            flushFrameIntervals("component-change",frameEnabled,frameEffects);
            const auto& settings=effectKeys.settings;
            if(world)world->setEffects(settings);
            frameIntervals.reset();frameCost.reset();stallFrames.reset();mirrorResources.queryProfile={};
            logf("Effects components tick=%lu master=%u GI=%s shadows=%s fog=%s giCache=warm device=%llu rendererFrame=%u monotonicNs=%llu",
                (unsigned long)GetTickCount(),unsigned(enabled),settings.gi?"ON":"OFF",settings.shadows?"ON":"OFF",settings.fog?"ON":"OFF",
                (unsigned long long)diagnosticId,frame,(unsigned long long)NorthlightStream::nowNs());
        }
        bool masterPressed=false;
        if(!overlay||!overlay->masterHotkey(focus,masterPressed))masterPressed=k10&&!key10;
        bool retry=masterPressed&&!masterEnabled;
        if(masterPressed){flushFrameIntervals("master-change",frameEnabled,frameEffects);masterEnabled=!masterEnabled;frameIntervals.reset();frameCost.reset();stallFrames.reset();mirrorResources.queryProfile={};logf("Effects %s tick=%lu device=%llu rendererFrame=%u monotonicNs=%llu",masterEnabled?"ON":"OFF",(unsigned long)GetTickCount(),(unsigned long long)diagnosticId,frame,(unsigned long long)NorthlightStream::nowNs());}
        const bool alt=(GetAsyncKeyState(VK_MENU)&0x8000)!=0;
        if(qaScene&&focus&&ctrl&&alt&&!shift&&(GetAsyncKeyState(VK_F12)&0x8000))NorthlightQaScene::requestSave();
        const bool k4=focus&&modifiers&&!alt&&(GetAsyncKeyState(VK_F4)&0x8000);
        if(k4&&!key4)armUiDrawDiagnostic();
        key4=k4;
        const bool messageCapture=overlay&&overlay->takeCaptureHotkey(focus);
        const bool held12=focus&&(GetAsyncKeyState(VK_F12)&0x8000);
        bool k12=messageCapture||(held12&&(modifiers||key12));
        if(k12&&!key12){
            if(messageCapture||alt){
                const char* reason=worldDebug?"debug-view":!world?"renderer-unavailable":nullptr;
                const bool limited=!reason&&world->captureLimitedDiagnostic(frame,width,height,diagnosticWorld);
                if(limited)gpuDiagnosticFrame=true;
                const bool accepted=!reason&&!limited&&world->requestNormalGpuDiagnosticCapture();
                if(accepted)NorthlightDiagnosticCapture::request(NorthlightDiagnosticCapture::Weather);
                logf("WORLD normal GPU capture request rendererFrame=%u accepted=%u reason=%s input=%s size=%ux%u",frame,unsigned(accepted),reason?reason:limited?"address-space":accepted?"queued":"budget-or-pending",messageCapture?"window":"poll",width,height);
            }else{
                worldDebug=NorthlightEffectSwitches::nextWorldView(worldDebug);
                logf("World debug %d (%s) tick=%lu",worldDebug,NorthlightEffectSwitches::worldViewName(worldDebug),(unsigned long)GetTickCount());
            }
        }
        key12=k12;key10=k10;
        uiFallbackEndFrame();
        if(frame==1||(frame%600==0&&diagnostics()))logf("frame=%u applied=%u terrainShaders=%u uiShaders=%u projectionRejects=%u terrainThisFrame=%d depth=%d draws=%u missingVS=%u terrainDraws=%u terrainShadowDraws=%u viewportRejects=%u depthRejects=%u uiDraws=%u uiAfterTerrain=%u uiFallback=%u uiFallbackState=%c",frame,appliedFrames,matchedTerrain,matchedUI,projectionRejects,terrain,captured,drawCalls,missingVS,terrainDraws,terrainShadowDraws,viewportRejects,depthRejects,uiDraws,uiAfterTerrain,uiFallbackBoundaries,uiFallback.disarmed()?'d':uiFallback.armed()?'a':'l');
        if(hdr.active&&diagnostics()&&frame%600==0)logf("HDR state frame=%u uiPhase=%u effectsEnabled=%u patched=%u rejected=%u logicalCopiesAfterUI=%u",frame,unsigned(hdrUiPhase),unsigned(enabled),hdrColor.patched,hdrColor.rejected,hdrLogicalCopies);
        if(hdr.active&&diagnostics()&&frame%600==0)logf("HDR_WORK frame=%u compatibilityLayers=%llu layerPixels=%llu screenDirect=%llu attenuationDirect=%llu multiTextureDirect=%llu fixedAdditiveDirect=%llu skyMrtAttempts=%llu skyMrtDraws=%llu foregroundDraws=%llu foregroundCachedRejects=%llu emptySkySkips=%u skyEmission=%u",frame,(unsigned long long)hdrColor.layers,(unsigned long long)hdrColor.layerPixels,(unsigned long long)hdrColor.screenDirect,(unsigned long long)hdrColor.attenuationDirect,(unsigned long long)hdrColor.multiTextureDirect,(unsigned long long)hdrColor.fixedAdditiveDirect,(unsigned long long)hdrColor.skyMrtAttempts,(unsigned long long)hdrColor.skyMrtDraws,(unsigned long long)hdrSkyForeground.draws,(unsigned long long)hdrSkyForeground.cachedRejections,hdrSkyZeroSkips,unsigned(hdrSkyHasEmission()));
        // The address-space sweep is asynchronous; the render thread only compares
        // its result. Trims run below, after clearFrame(), at the frame boundary.
        bool memoryTrim=false;int memoryCaps=-1,memoryWorld=-1; /* -1 unchanged, 0 full, 1 half; memoryWorld follows any pressure episode, terrain follows only memoryCaps */
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
        bool trimSuspendedWater=false;
#endif
        NorthlightMemoryDiagnostics::Sample memorySample; /* exact full walk (never an admission witness bound) */
        if(memoryDiagnostics&&enabled){
            try{
                const DWORD now=GetTickCount();
                if(memoryGuard.retiring()&&NorthlightStreaming::cpuRetirement().waitIdle(0)){
                    memoryGuard.trimCompleted(now);memoryDiagnostics->request();
                }
                if(memoryGuard.requestDue(now))memoryDiagnostics->request();
                auto& sample=memorySample;
                if(memoryDiagnostics->take(sample)){
                    if(sample.valid){
                        // The geometry builder's unmet floor also enters pressure (memory_guard.h demand).
                        const std::uint64_t demand=world?world->geometryMemoryDemand.load(std::memory_order_relaxed):0;
                        const bool suspended=memoryGuard.surfacesSuspended();
                        const auto decision=memoryGuard.update(sample.availableVirtual,sample.largestFree,DWORD(sample.tick),demand,DWORD(sample.startedTick));
                        if(suspended!=memoryGuard.surfacesSuspended())
                            logf("MEMORY surfaces suspended=%u availableMiB=%llu largestMiB=%llu",unsigned(memoryGuard.surfacesSuspended()),
                                 (unsigned long long)(sample.availableVirtual>>20),(unsigned long long)(sample.largestFree>>20));
                        if(decision.fresh){
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
                            lastWaterGap=sample.largestFree;
                            waterBudgetAt=0;
                            trimSuspendedWater=cooperativeWaterEnabled&&memoryGuard.surfacesSuspended()&&memoryGuard.canDeferInputs()&&
                                selectedBackend==NorthlightBackend::Kind::Native&&!useWineVirtualMemoryBias();
                            if(!coordinatedWater)deferWaterInputs.store(trimSuspendedWater,std::memory_order_release);
#endif
                            if(world)world->coldLargestFree=sample.largestFree;
                        }
                        // Native textures need a larger margin than the surface passes.
                        // Tighten even mid-retirement, but start recovery only on a fresh walk.
                        if(sizeof(void*)==4&&selectedBackend==NorthlightBackend::Kind::Native&&
                           (decision.fresh||memoryGuard.retiring())&&!useWineVirtualMemoryBias()&&
                           nativeViewMemory.update(sample.availableVirtual,sample.largestFree,DWORD(sample.tick),!memoryGuard.retiring())){
                            NorthlightNativeViewDistance::pressureLimit.store(nativeViewMemory.limited(),std::memory_order_release);
                            logf("MEMORY native view-distance pressure=%u capYards=%u availableMiB=%llu largestMiB=%llu",
                                 unsigned(nativeViewMemory.limited()),NorthlightNativeViewDistance::PressureYards,
                                 (unsigned long long)(sample.availableVirtual>>20),(unsigned long long)(sample.largestFree>>20));
                        }
                        memoryTrim=decision.trim;
                        if(decision.afterTrim)logf("MEMORY guard after-trim exactWalk=1 availableVirtualMiB=%llu largestFreeMiB=%llu regions=%llu pressure=%u trims=%u sampleTick=%llu",
                            (unsigned long long)(sample.availableVirtual>>20),(unsigned long long)(sample.largestFree>>20),(unsigned long long)sample.regions,unsigned(memoryGuard.pressure()),memoryGuard.trims(),(unsigned long long)sample.tick);
                        if(decision.entered||decision.recovered||decision.capsChanged){
                            if(decision.entered||decision.recovered)memoryWorld=decision.entered?1:0;
                            if(decision.capsChanged)memoryCaps=decision.halfCaps?1:0; /* 0.3.216 (issue #66 follow-up): a demand-only episode keeps full caps (halving them dropped the buffer shadows and made every lock a sync round trip) */
                            logf("MEMORY guard %s exactWalk=1 availableVirtualMiB=%llu largestFreeMiB=%llu enterBelowMiB=%llu/%llu recoverAboveMiB=%llu/%llu caps=%s worldCaps=%s terrainCaptureMiB=%u entries=%u trims=%u reason=%s demandMiB=%llu",decision.recovered?"recovered":"pressure",
                                (unsigned long long)(sample.availableVirtual>>20),(unsigned long long)(sample.largestFree>>20),
                                (unsigned long long)(memoryGuard.policy().enterLargest>>20),(unsigned long long)(memoryGuard.policy().enterAvailable>>20),
                                (unsigned long long)(memoryGuard.policy().recoverLargest>>20),(unsigned long long)(memoryGuard.recoverAvailable()>>20),
                                memoryGuard.capsHalved()?"half":"full",memoryGuard.pressure()?"half":"full",memoryGuard.capsHalved()?16u:32u,memoryGuard.entries(),memoryGuard.trims(),decision.demand?"geometry-demand":"address-space",(unsigned long long)(demand>>20));
                        }
                        if(decision.report&&diagnostics())logf("MEMORY frame=%u availableVirtualMiB=%llu largestFreeMiB=%llu availablePhysicalMiB=%llu device=%ld totalVirtualMiB=%llu virtualQueryFreeMiB=%llu liveDevices=%ld tick=%lu async=1 sampleTick=%llu sampleAgeMs=%lu sampleWallMs=%.3f regions=%llu pressure=%u minAvailableMiB=%llu minLargestMiB=%llu trims=%u exactWalk=1",frame,
                            (unsigned long long)(sample.availableVirtual>>20),(unsigned long long)(sample.largestFree>>20),(unsigned long long)(sample.availablePhysical>>20),diagnosticId,
                            (unsigned long long)(sample.totalVirtual>>20),(unsigned long long)(sample.totalFree>>20),InterlockedCompareExchange(&liveDevices,0,0),(unsigned long)now,
                            (unsigned long long)sample.tick,(unsigned long)(now-DWORD(sample.tick)),double(sample.wallNanoseconds)/1e6,(unsigned long long)sample.regions,
                            unsigned(memoryGuard.pressure()),(unsigned long long)(memoryGuard.minAvailable()>>20),(unsigned long long)(memoryGuard.minLargest()>>20),memoryGuard.trims());
                    }
                    else if(diagnostics())logf("MEMORY sample failed frame=%u device=%ld async=1",frame,diagnosticId);
                }
            }catch(...){memoryDiagnostics.reset();logf("MEMORY async sampler stopped; memory guard and periodic diagnostics skipped");}
        }
        const unsigned sampleFrame=frame;LONGLONG cleanup=0;
        // Read before clearFrame() resets the water renderer's frame counters.
        const unsigned waterMaskDemand=water&&water->maskRequested(),waterTargets=water?water->residentTargets():0;
        const int waterBoundsPct=sampled()&&water?water->frameMaskBoundsPercent():-1;
        const unsigned waterRedraws=water?water->frameCaptures():0,waterMrt=water?water->frameMrtDraws():0,waterDegraded=water?water->frameMrtDegraded():0,waterDraws=waterRedraws+waterMrt,waterScans=water?water->frameMaskScans():0,waterClears=water?water->frameClears():0,waterReadFailures=water?water->frameReadFailures():0,waterBinds=water?water->frameMrtBinds():0,waterLongestRun=water?water->frameMrtLongestRun():0,waterLate=waterAfterEffects;
        if(sampled())logf("EFFECT trailing world frame=%u worldDraws=%u skinnedDraws=%u depthWrites=%u depthStateFailures=%u waterDraws=%u",frame,postEffectWorldDraws,postEffectSkinnedDraws,postEffectDepthWrites,postEffectDepthStateFailures,waterAfterEffects);
        if(sampled()&&(grassReceiverCensus.before||grassReceiverCensus.after)){
            const auto& g=grassReceiverCensus;
            logf("GRASS receive frame=%u beforeComposite=%u afterComposite=%u depthWrites=%u blended=%u alphaCut=%u alreadyResolved=%u worldDepth=%u stateFailures=%u",frame,g.before,g.after,g.depthWrites,g.blended,g.alphaCut,g.alreadyResolved,g.worldDepth,g.stateFailures);
        }
        grassReceiverCensus={};
        if(sampled()&&aoActorOn&&aoActorFrame==frame)logf("AO_ACTOR frame=%u draws=%u valid=%u used=%u captureCpuUs=%.1f",frame,aoActorMask->capturedDraws(),unsigned(aoActorMask->valid()),unsigned(aoActorUsed),
            sampledDrawTimers()&&cpuFrequency.QuadPart>0?double(cpuAoActorCapture)*1e6/double(cpuFrequency.QuadPart):-1.0);
        if(sampled()&&diagnostics()&&selectedBackend==NorthlightBackend::Kind::Native&&streamStats){
            const auto copies=NorthlightReplayCopies::uploadStats();
            logf("NATIVE geometry uploads frame=%u hits=%llu servedBytes=%llu residentBytes=%zu leased=%llu leasedBytes=%llu directBytes=%llu",frame,
                 (unsigned long long)copies.hits,(unsigned long long)copies.served,copies.resident,
                 (unsigned long long)copies.leased,(unsigned long long)copies.leasedBytes,(unsigned long long)copies.directBytes);
        }
        if(sampled()&&effectCoverage.draws)logf("EFFECT_COVERAGE frame=%u draws=%u binds=%u active=%u pairedDraws=%u resolves=%u reusedResolves=%u maskOverrides=%u shaderLookupsAvoided=%u attachmentsReused=%u litWater=%u fixedClears=%u rejectedErases=%u",frame,effectCoverage.draws,effectCoverage.bindings,unsigned(effectCoverage.active()),effectCoverage.pairedDraws,effectCoverage.resolveCopies(),effectCoverage.resolveReuses(),effectCoverage.writeMaskOverrides(),gateFrame?effectCoverageShaderSkips:0u,mirrorState.coverageTargetReuses,effectCoverage.waterDraws,effectCoverage.fixedClears(),effectCoverage.rejectedErases());
#ifdef NORTHLIGHT_M2_RECEIVER
        if(replayWork!=ReplayWork::Off&&gpuScene&&autoBump){
            const bool next=replayWork==ReplayWork::On||((frame+1)&16u);
            // Rotate the physical submit only. Keep the same direct M2 work on both sides.
            const bool direct=directModelInputs(next);
            autoBump->useDirectModelInputs(direct&&NorthlightEngine::accelerated());
            unsigned probes=0,hits=0,copies=0,bytes=0;
            const auto& r=receiverStats;
            if(batchModels){
                if(directModels&&NorthlightEngine::accelerated())autoBump->indexReplayShaders(direct,probes,hits);
                probes=r.eligible;hits=r.continued;
                if(fusedUploads!=ReplayWork::Off){
                    auto& w=NorthlightReplayCopies::uploadWork;
                    // REPLAY_WORK.uploads is reserved for standalone upload
                    // replay. Preserve its invariant while batching models.
                    if(frame%16==8)logf("M2_UPLOADS frame=%u active=%u copies=%u bytes=%u",frame,unsigned(w.active),w.copies,w.bytes);
                    w={fusedUploads==ReplayWork::On||((((frame+1)/16)+1)&2u)!=0};
                }
            }
            else if(indexMaterialShaders)autoBump->indexReplayShaders(next,probes,hits);
            else{
                auto& w=NorthlightReplayCopies::uploadWork;
                auto& meshes=gpuScene->native;
                probes=meshes.recentProbes();hits=meshes.recentHits();copies=w.copies;bytes=w.bytes;
                meshes.recentMeshes(next);w={next};
            }
            if(frame%16==8)logf("REPLAY_WORK frame=%u active=%u probes=%u hits=%u uploads=%u bytes=%u shaders=%u batch=%u starts=%u checked=%u savedSets=%u longest=%u direct=%u",
                frame,unsigned(replayWorkActive),probes,hits,copies,bytes,unsigned(indexMaterialShaders),unsigned(batchModels),
                r.started,r.checked,r.avoided,r.longest,r.direct);
            if(physicalModels&&gameIndexedPair){
                const auto& p=*gameIndexedPair;
                if(frame%16==8||p.failures)logf("M2_INSTANCES frame=%u active=%u candidates=%u queued=%u batches=%u drained=%u saved=%u peak=%u verified=%u poses=%u lights=%u failures=%u source=%u shader=%u range=%u state=%u setup=%u constants=%u normalOnly=%u scalarIssues=%u paletteIssues=%u",
                    frame,unsigned(replayWorkActive),instanceCandidates,p.queuedDraws,p.batches,p.drained,p.saved,p.peak,
                    p.verifiedInstances,p.changedPoses,p.changedLights,p.failures,p.sourceMisses,p.shaderMisses,
                    p.rangeMisses,p.stateMisses,p.setupMisses,p.constantBarriers,normalInstanceCandidates,mirrorState.indexedIssues,p.indexedIssues);
                if(instanceCandidates&&frame%120==8)gameIndexedPair->reportSingletonDrains([&](const char* site,unsigned line,unsigned count){
                    logf("M2_INSTANCE_BREAK frame=%u site=%s line=%u count=%u",frame,site,line,count);
                });
                instanceCandidates=normalInstanceCandidates=0;
                indexedPairAutoAllowed=next;
            }
            replayWorkActive=next;
        }
        if(receiverMode!=ReceiverMode::Off&&(frame%16==8||receiverStats.failures)){
            const auto& r=receiverStats;
            logf("M2_RECEIVER frame=%u active=%u audit=%u materials=%u shadows=%u camera=%u reused=%u candidates=%u ready=%u combined=%u parked=%u claimed=%u verified=%u failures=%u warm=%u warmMaterials=%u",
                frame,unsigned(receiverEnabled()),unsigned(receiverMode==ReceiverMode::Audit),r.materials,r.shadows,r.lightChecks,r.lightLoans,
                r.candidates,r.ready,r.draws,r.parked,r.claimed,r.verified,r.failures,unsigned(warmInputsEnabled()),r.warmMaterials);
        }
        mirrorState.indexedIssues=0;
        receiverStats={};
#endif
        if(gameIndexedPair){
            const auto& pair=*gameIndexedPair;
            static const auto batchPeriod=[]{
                const auto* mode=std::getenv("NORTHLIGHT_M2_DRAW_BATCH");
                return !mode?0u:!std::strcmp(mode,"rotate")?16u:120u;
            }();
            if(batchPeriod&&(pair.failures||frame%batchPeriod==(batchPeriod==16?8u:0u)))logf("DRAW_BATCH_REPLAY frame=%u queued=%u batches=%u drained=%u sourceMisses=%u proofMisses=%u failures=%u saved=%u alpha=%u",
                frame,pair.queuedDraws,pair.batches,pair.drained,pair.sourceMisses,pair.proofMisses,pair.failures,pair.saved,pair.alphaSaved);
            if(indexedPairAutomatic&&sampled())logf("GAME_SCENE_MODE frame=%u mode=%s autoBump=%u modelNormals=%u",
                frame,!enabled||failed?"inactive":indexedPairAutoAllowed?"gamescene-instancing":
                    dxvkInstanceReplay?"material-mrt-alpha-instancing":"material-mrt",
                unsigned(autoBump&&autoBump->active()),unsigned(modelNormalsNeeded));
            if(sampled())logf("GAME_INDEXED_PAIR frame=%u queued=%u batches=%u drained=%u sourceMisses=%u proofMisses=%u failures=%u saved=%u receiverSaved=%u peak=%u mixedSaved=%u constantBarriers=%u materialScalar=%u",
                frame,pair.queuedDraws,pair.batches,pair.drained,pair.sourceMisses,pair.proofMisses,pair.failures,pair.saved,pair.receiverSaved,pair.peak,pair.mixedSaved,pair.constantBarriers,indexedPairMaterialScalar);
            if(sampled())logf("GAME_INDEXED_PAIR_READS frame=%u mirroredFloatReads=%u backendFloatReads=%u stateMisses=%u shaderMisses=%u rangeMisses=%u setupMisses=%u alphaSaved=%u",
                frame,pair.mirroredFloatReads,pair.backendFloatReads,pair.stateMisses,pair.shaderMisses,pair.rangeMisses,pair.setupMisses,pair.alphaSaved);
            if(sampled())logf("GAME_INDEXED_STENCIL frame=%u deferred=%u materialized=%u skippedSets=%u",
                frame,pair.deferredStencils,pair.materializedStencils,pair.skippedStencilSets);
            if(sampled())logf("GAME_INDEXED_COVERAGE frame=%u batches=%u saved=%u drained=%u",
                frame,pair.coverageBatches,pair.coverageSaved,pair.coverageDrained);
            if(sampled())pair.reportSingletonDrains([&](const char* site,unsigned line,unsigned count){
                logf("GAME_INDEXED_SINGLETON frame=%u site=%s line=%u draws=%u",frame,site,line,count);
            });
            if(sampled()){
                const auto& ranges=pair.indexRangeCache();
                logf("GAME_INDEXED_RANGES frame=%u queued=%u batches=%u saved=%u drained=%u hits=%u built=%u unavailable=%u bytes=%u buffers=%u",
                    frame,pair.rangeQueued,pair.rangeBatches,pair.rangeSaved,pair.rangeDrained,ranges.hits,ranges.built,ranges.unavailable,ranges.bytes(),ranges.buffers());
            }
            gameIndexedPair->clearCounters();indexedPairMaterialScalar=0;
        }
        if(gameParticlePair){
            auto& pair=*gameParticlePair;
            if(sampled())logf("GAME_PARTICLE_PAIR frame=%u saved=%u drained=%u proofMisses=%u textureBarriers=%u indexMisses=%u windows=%u atlasSaved=%u atlasBuilt=%u atlasVertexMisses=%u atlasShaderMisses=%u atlasMaterialMisses=%u atlasPrepared=%u atlasTransformMisses=%u routedSaved=%u constantSaved=%u constantMisses=%u",
                frame,pair.saved,pair.drained,pair.proofMisses,pair.textureBarriers,pair.indexMisses,pair.windows,pair.atlasSaved,pair.atlasBuilt(),
                pair.atlasVertexMisses,pair.atlasShaderMisses,pair.atlasMaterialMisses,pair.atlasPrepared,pair.atlasTransformMisses,
                pair.routedSaved,pair.constantSaved,pair.constantMisses);
            pair.saved=pair.drained=pair.proofMisses=pair.textureBarriers=pair.indexMisses=pair.windows=0;
            pair.nextFrame();
        }
        if(diagnostics()&&modelNormals){
            const char* domain=menuScene?"menu":world&&world->parityGeometryReady()?"world-ready":"world-loading";
            modelNormals->reportNativeSections(frame,domain,[](const char* format,auto... args){logf(format,args...);});
        }
#ifdef NORTHLIGHT_REPLAY_STAND
        if(modelNormals&&sampled()&&NorthlightFrameParityClock::fixedProfileWork())
            modelNormals->reportCoverage(frame,[](const char* format,auto... args){logf(format,args...);});
#endif
        if(sampled()&&nameMask.armed()){
            const double us=cpuFrequency.QuadPart>0?1e6/double(cpuFrequency.QuadPart):0.0;
            const double decide=nameDecideTimed?double(cpuNameDecide)*double(nameDecideCalls)/double(nameDecideTimed)*us:0.0,mark=double(cpuNameMark)*us,unmark=double(cpuNameUnmark)*us;
            if(modelNormals)modelNormals->report(frame,[](const char* format,auto... args){logf(format,args...);});
            if(modelNormals&&modelNormals->hybridRequested())
                logf("MODEL_NORMALS hybrid attachments frame=%u reused=%u pairReuses=%u pairRestores=%u",frame,mirrorState.modelNormalTargetReuses,mirrorState.normalPairReuses,mirrorState.normalPairRestores);
            logf("NAMEMASK frame=%u marked=%u runs=%u unmarked=%u composite=%d depthFormat=%lu stencil=%d prelit=%u unlit=%u decisions=%u decisionsTimed=%u decideUs=%.1f markUs=%.1f unmarkUs=%.1f cpuUs=%.1f",frame,nameMask.marks,nameMask.runs,nameMask.unmarkDraws,int(nameMask.composited),(unsigned long)(worldDepthDescKnown?worldDepthDesc.Format:D3DFMT_UNKNOWN),int(maskStencil),prelitMarks,unlitMarks,nameDecideCalls,nameDecideTimed,decide,mark,unmark,decide+mark+unmark);
            logf("NAMEMASK_UNMARK_REUSE frame=%u draws=%u statesReused=%u restored=%u failures=%u",frame,
                mirrorState.unmarkRunsReused,mirrorState.unmarkStatesReused,mirrorState.unmarkStatesRestored,mirrorState.unmarkRestoreFailures);
        }
        if(sampledDrawTimers()&&modelNormals)modelNormals->reportCaptureProfile(frame,[](const char* format,auto... args){logf(format,args...);});
        cpuNameDecide=cpuNameMark=cpuNameUnmark=0;nameDecideCalls=nameDecideTimed=0;
        mirrorState.unmarkRunsReused=mirrorState.unmarkStatesReused=mirrorState.unmarkStatesRestored=mirrorState.unmarkRestoreFailures=0;
        nameMask.endFrame();unlitMarks=prelitMarks=authoredMarks=roomLevels=0;
        if(sampled())logf("TRANSLUCENT frame=%u draws=%u lastOpaqueZ=%u clearResolve=%u earlyResolve=%u earlyResolveAt=%u earlyResolveTotal=%u earlyResolveUndone=%u earlyResolveUndoneTotal=%u",frame,censusDraws,lastOpaqueZAt,clearResolveAt,earlyResolves,earlyResolveAt,earlyResolveTotal,earlyResolveUndone,earlyResolveUndoneTotal);
        postEffectWorldDraws=postEffectSkinnedDraws=postEffectDepthWrites=postEffectDepthStateFailures=0;
        spellFrameEnd(); /* task 34: after the frame's diagnostics lines */
        const bool sampledFrame=sampled(),frameApplied=applied;
        if(applied!=traceApplied){
            const DWORD now=GetTickCount();
            if(DWORD(now-traceAppliedTick)>=1000){traceAppliedTick=now;traceAppliedCount=0;}
            if(diagnostics()&&traceAppliedCount++<16)logf("EFFECT transition frame=%u tick=%lu applied=%d enabled=%d projection=%d terrain=%d world=%d skip=%s",frame,(unsigned long)now,int(applied),int(enabled),int(projectionValid),int(terrain),traceWorld,traceWorld==0&&world?world->lastSkipReason():"-");
            traceApplied=applied;
        }
        // 0.3.200 (frame trace): with Diagnostics, 240 consecutive frames out of every 1800 get one line each: whether the effects ran, the world drew,
        // and through which context (1 terrain + global light, 2 terrain native light, 3 WMO, 4 model), to see frame-to-frame alternation in the log.
        if(diagnostics()&&frame%1800<240)logf("FRAMETRACE frame=%u tick=%lu applied=%d enabled=%d projection=%d terrain=%d world=%d context=%u fog=%u skip=%s",frame,(unsigned long)GetTickCount(),
            int(applied),int(enabled),int(projectionValid),int(terrain),traceWorld,world?world->frameTraceContext():0u,world?world->frameTraceFog():0u,traceWorld==0&&world?world->lastSkipReason():"-");
        traceWorld=-1;
        if(effectsBucketed&&cpuFrequency.QuadPart>0){
            const double tick=1000.0/double(cpuFrequency.QuadPart),effectsMs=double(cpuEffects)*tick;
            if(NorthlightEffectsBuckets::report(sampledFrame,effectsMs)){
                char buckets[1400];size_t at=0;buckets[0]=0;double sum=0;int draws=0;const bool counted=effectsBuckets.drawsMeasured();
                for(unsigned b=0;b<NorthlightEffectsBuckets::Count;++b){const double bucketMs=double(effectsBuckets.ticks(b))*tick;sum+=bucketMs;draws+=int(effectsBuckets.drawCalls(b));
                    const int wrote=std::snprintf(buckets+at,sizeof buckets-at," %s=%.3f/%d",NorthlightEffectsBuckets::name(b),bucketMs,counted?int(effectsBuckets.drawCalls(b)):-1);if(wrote>0)at=std::min(sizeof buckets-1,at+size_t(wrote));}
                logf("EFFECTS buckets frame=%u device=%ld sampled=%u slow=%u applied=%d effectsMs=%.3f sumMs=%.3f spanMs=%.3f reads=%u draws=%d drawCountsKnown=%u (ms/draw calls)%s",sampleFrame,diagnosticId,unsigned(sampledFrame),unsigned(effectsMs>=NorthlightEffectsBuckets::SlowMs),int(frameApplied),effectsMs,sum,
                    double(effectsBuckets.total())*tick,effectsBuckets.reads(),counted?draws:-1,unsigned(counted),buckets);
            }
        }
        effectsBucketed=false;
        {CpuScope cpu(sampledFrame?&cleanup:nullptr);clearFrame();}
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
        // Change policy only between water frames. Reuse the last complete gap walk.
        if(coordinatedWater){
            using Pressure=NorthlightGeometryMemory::ReflectionPressure;
            const DWORD tick=GetTickCount();
            if(!waterBudgetAt||DWORD(tick-waterBudgetAt)>=200){
                MEMORYSTATUSEX m{};m.dwLength=sizeof m;
                if(GlobalMemoryStatusEx(&m)){
                    waterBudgetAt=tick;
                    const auto available=NorthlightGeometryMemory::corrected(m.ullAvailVirtual);
                    const auto before=reflectionPressure.mode;
                    const auto mode=reflectionPressure.update(available,lastWaterGap,memoryGuard.surfacesSuspended());
                    const bool allowCompact=Pressure::compactReady(mode,available,lastWaterGap);
                    const bool changedCompact=compactWaterAllowed.exchange(allowCompact,std::memory_order_acq_rel)!=allowCompact;
                    if(changedCompact&&diagnostics())
                        logf("MEMORY compact reflection frame=%u allowed=%u availableMiB=%llu largestMiB=%llu surfacesSuspended=%u",
                            sampleFrame,unsigned(allowCompact),(unsigned long long)(available>>20),
                            (unsigned long long)(lastWaterGap>>20),unsigned(memoryGuard.surfacesSuspended()));
                    if(before!=mode||!cooperativeWater.RegionBudgetReady())
                        cooperativeWater.RegionBudget(&admitWaterRegion,mode);
                    if(before!=mode&&diagnostics())
                        logf("MEMORY reflection frame=%u mode=%s availableMiB=%llu largestMiB=%llu coordinated=%u",
                             sampleFrame,mode==Pressure::Full?"full":mode==Pressure::Resident?"resident":"paused",
                             (unsigned long long)(available>>20),(unsigned long long)(lastWaterGap>>20),
                             unsigned(cooperativeWater.RegionBudgetReady()));
                    if(cooperativeWater.RegionBudgetReady())trimSuspendedWater=mode==Pressure::Paused;
                    deferWaterInputs.store(trimSuspendedWater,std::memory_order_release);
                }
            }
        }
        if(trimSuspendedWater)cooperativeWater.TrimSuspended();
#endif
        if(settingsService)if(auto update=settingsService->after(settingsRevision)){
            flushFrameIntervals("settings-change",frameEnabled,frameEffects);
            const auto previousQuality=world->surfaceSettings();const bool reportSettings=diagnostics();
            world->applyLiveSettings(update->config);dropBlobFaint();shadowBlobs->setStrength(world->blobShadowStrength());
            if(!world->northlightShadowsRequested())NorthlightNativeShadowControl::publish(this,false);
            if(autoBump)autoBump->configure(world->surfaceSettings());
            selectAO(world->aoMethod(),world->aoQuality());
            contactAO=world->contactAO();aoStrength=world->aoStrength();aoRadius=world->aoRadius();
            frameDrawGates=world->frameDrawGates();zFuncAware=world->depthFuncAware();nameMask.debug=world->nameMaskDebug();
            if(spellOn)spellOptionsPending=true;
            if(spellTraceSetting!=world->spellTraceSetting()){spellTraceSetting=world->spellTraceSetting();spellTraceLeft=spellTraceSetting;}
            particleOn=world->equipmentLightsOn();NorthlightParticleUploads::enabled.store(particleOn,std::memory_order_relaxed);NorthlightParticleTextures::enabled.store(true,std::memory_order_relaxed); // Aurora also needs the bounded CPU mip cache.
            if(hdr.settings.requested!=(update->runtime->hdr[0]!=0)){hdr.settings.requested=update->runtime->hdr[0]!=0;hdrRequestChanged=true;}
            if(hdr.settings.hdr10!=(update->runtime->hdr[NorthlightHdrSettingsContract::ColorSpace]>.5f))
                hdrRequestChanged=hdrFormatChanged=true;
            hdr.settings.apply(update->runtime->hdr);
            if(nativeMoreLights)nativeMoreLights->limits(update->runtime->nativeLightLimits[0],update->runtime->nativeLightLimits[1]);
            NorthlightNativeViewDistance::request(update->runtime->drawDistanceYards);
#ifdef NORTHLIGHT_WATER
            puddleSettings=update->runtime->puddles;
#endif
#if defined(NORTHLIGHT_NATIVE_GX) && defined(NORTHLIGHT_WATER)
            tideglassDaylightSetting=update->runtime->tideglassDaylight;
#endif
            reportHdrStatus();
            settingsRevision=update->revision;settingsService->acknowledge(*update);
            logf("SETTINGS frame %s revision=%s (creation-time changes require restart)",update->preview?"preview":"saved",settingsRevision.c_str());
            if(reportSettings||diagnostics()){
                const auto boundaryNs=NorthlightStream::nowNs();const auto tick=GetTickCount();
                const auto& currentQuality=world->surfaceSettings();
                // Report the effective delta; restart-only requests remain unapplied.
                for(const auto& key:NorthlightQuality::Keys)if(key.get(previousQuality)!=key.get(currentQuality))
                    logf("SETTINGS applied device=%llu rendererFrame=%u monotonicNs=%llu tick=%lu revision=%s key=%s previous=%d value=%d boundary=after-frame-cleanup",
                         (unsigned long long)diagnosticId,frame,(unsigned long long)boundaryNs,(unsigned long)tick,settingsRevision.c_str(),key.name,key.get(previousQuality),key.get(currentQuality));
            }}
        if(spellOptionsPending&&world&&spell.liveOptions(world->spellLayerClassesSetting(),world->spellFogSetting()!=0)){spellClasses=world->spellLayerClassesSetting();spellOptionsPending=false;}
        if(memoryWorld>=0||memoryCaps>=0||memoryTrim){
            LARGE_INTEGER workStart={},worldTrimEnd={},worldEnd={},materialEnd={},replayEnd={},streamEnd={},workEnd={};
            const double ms=cpuFrequency.QuadPart>0?1000.0/double(cpuFrequency.QuadPart):0.0;
            QueryPerformanceCounter(&workStart);worldTrimEnd=workStart;
            const bool batchCPU=memoryGuard.pressure();
            NorthlightStreaming::CpuRetirementBatch cpuRetirementBatch(batchCPU?&NorthlightStreaming::cpuRetirement():nullptr);
            auto* retirementBatch=batchCPU?&cpuRetirementBatch:nullptr;
            // A mandatory full clear makes cap-driven LRU eviction redundant.
            // Quiesce and release world caches once, before lowering their caps.
            WorldRenderer::MemoryTrim worldTrim;
            if(memoryTrim&&world){worldTrim=world->trimMemory(memoryGuard.capsHalved(),retirementBatch);QueryPerformanceCounter(&worldTrimEnd);}
            if((memoryWorld>=0||memoryCaps>=0)&&world)world->setMemoryPressure(memoryGuard.pressure(),memoryGuard.capsHalved());
            QueryPerformanceCounter(&worldEnd);
            if((memoryWorld>=0||memoryCaps>=0)&&autoBump)autoBump->setMemoryPressurePolicy(memoryGuard.pressure(),memoryGuard.capsHalved(),retirementBatch);
            QueryPerformanceCounter(&materialEnd);
            if(memoryCaps>=0&&NorthlightReplayCopies::enabled.load(std::memory_order_relaxed))NorthlightReplayCopies::setPressure(memoryCaps==1); /* 0.3.192 (CS): replay thread: halves the CPU copies' cap and evicts down to it */
            QueryPerformanceCounter(&replayEnd);
            if(memoryCaps>=0)NorthlightStream::memoryPressure.store(memoryCaps==1,std::memory_order_relaxed); /* 0.3.192 (CS): the stream's game side halves its queue budget at its next Present */
            QueryPerformanceCounter(&streamEnd);
            if(memoryTrim)trimMemory(memorySample,worldTrim,double(worldTrimEnd.QuadPart-workStart.QuadPart)*ms,retirementBatch);
            const bool retirementQueued=cpuRetirementBatch.finish();
            if(cpuRetirementBatch.queuedBytes())memoryGuard.trimDeferred();
            else if(memoryTrim)memoryGuard.trimCompleted(GetTickCount());
            QueryPerformanceCounter(&workEnd);
            if(cpuRetirementBatch.count())logf("MEMORY guard retirement frame=%u owners=%zu stagedMiB=%.3f queuedMiB=%.3f synchronousMiB=%.3f queued=%u fallbackSynchronous=%u critical=%u",frame,cpuRetirementBatch.count(),double(cpuRetirementBatch.bytes())/(1u<<20),double(cpuRetirementBatch.queuedBytes())/(1u<<20),double(cpuRetirementBatch.bytes()-cpuRetirementBatch.queuedBytes())/(1u<<20),unsigned(retirementQueued),unsigned(!retirementQueued),unsigned(memoryGuard.capsHalved()));
            // Exclusive phases partition this boundary; the trim line also
            // includes worldPreclearMs in its complete trim/world totals.
            logf("MEMORY guard work frame=%u totalMs=%.3f episodeChange=%u capsChange=%u trimRequested=%u tick=%lu worldPreclearMs=%.3f worldCapsMs=%.3f materialCapsMs=%.3f replayCapsMs=%.3f streamPolicyMs=%.3f trimMs=%.3f",frame,double(workEnd.QuadPart-workStart.QuadPart)*ms,unsigned(memoryWorld>=0),unsigned(memoryCaps>=0),unsigned(memoryTrim),(unsigned long)GetTickCount(),
                double(worldTrimEnd.QuadPart-workStart.QuadPart)*ms,double(worldEnd.QuadPart-worldTrimEnd.QuadPart)*ms,double(materialEnd.QuadPart-worldEnd.QuadPart)*ms,double(replayEnd.QuadPart-materialEnd.QuadPart)*ms,double(streamEnd.QuadPart-replayEnd.QuadPart)*ms,double(workEnd.QuadPart-streamEnd.QuadPart)*ms);
        }
        if(NorthlightRenderThreadProbe::profiling()&&cpuFrequency.QuadPart>0){namespace P=NorthlightRenderThreadProbe;
            // Windows: the probe's (flushed when it changes), else 600 kept frames. Sample frames are excluded.
            const bool probe=world&&P::probing();const uint64_t window=probe?world->probeWindow():0;
            if(frameCost.count()>=(probe?P::FrameCostWindow::Capacity:600u)||(probe&&window!=frameCostWindow))logFrameCost();
            frameCostWindow=window;frameCostMode=probe?world->probeMode():P::ProbeOff;
            frameCost.close(double(cpuEffects)*1000.0/double(cpuFrequency.QuadPart),P::kindOf(frameApplied,world&&world->lastNearDrawn(),world&&world->lastFarDrawn()),sampledFrame);
            stallFrame={};stallFrame.id=sampleFrame;stallFrame.kind=P::kindOf(frameApplied,world&&world->lastNearDrawn(),world&&world->lastFarDrawn());
            stallFrame.effectsMs=double(cpuEffects)*1000.0/double(cpuFrequency.QuadPart);stallFrame.applied=frameApplied;stallFrame.sampled=sampledFrame;stallFrame.focus=focus;stallScene=gateSceneEnd.QuadPart;
        }
        if(retry){if(world)world->recover();if(water)water->recover();if(failed){releaseResources();failed=false;logf("Effects retry requested after frame cleanup");}}
        if(sampledFrame&&cpuFrequency.QuadPart>0){
            double ms=1000.0/double(cpuFrequency.QuadPart);
            // Report after rendering: logging must not create a gap inside the GPU stages.
            if(cpuAOBlur.pending){
                logf("AO_SUBMIT frame=%llu method=%u width=%u height=%u blurSetupCpuMs=%.6f blurDrawSubmitCpuMs=%.6f clockReads=4",
                    (unsigned long long)cpuAOBlur.frame,cpuAOBlur.method,cpuAOBlur.width,cpuAOBlur.height,double(cpuAOBlur.setup)*ms,double(cpuAOBlur.submit)*ms);
                cpuAOBlur.pending=false;}
            const bool drawTimed=NorthlightRenderThreadProbe::profiling(); // the per-draw scopes (prep, capture, water) need RenderProfile: -1 = not measured
            if(gateFrame&&hdr.active)logf("CPU HDR frame=%u admission=%.6fms boundary=%.6fms finish=%.6fms transferWithNativeDraw=%.6fms admissionCalls=%u transferCalls=%u finishIncludedInBoundary=1 transferIncludesNativeSubmission=1",
                sampleFrame,std::max(0.0,double(cpuHdrAdmission-cpuHdrBoundary)*ms),cpuHdrBoundary*ms,cpuHdrFinish*ms,cpuHdrTransfer*ms,hdrAdmissionCalls,hdrTransferCalls);
            // 0.3.154: U frames have no per-draw timers; their numbers are on the DRAWGATE ab line.
            logf("CPU profile frame=%u drawGate=%.3fms capture=%.3fms effects=%.3fms cleanup=%.3fms total=%.3fms enabled=%d gi=%u shadows=%u fog=%u captureSkipped=%u drawHooks=%.3fms frameDrawGates=%u totalIncludesHooks=1 cpuGpuAdditive=0",sampleFrame,drawTimed?std::max(0.0,double(cpuPrep-cpuCapture-cpuEffects)*ms):-1.0,drawTimed?cpuCapture*ms:-1.0,cpuEffects*ms,cleanup*ms,drawTimed?(cpuPrep+cpuDrawHooks+cleanup)*ms:-1.0,frameEnabled,unsigned(frameEffects.gi),unsigned(frameEffects.shadows),unsigned(frameEffects.fog),unsigned(world&&world->captureSkippedLastFrame()),
                NorthlightRenderThreadProbe::profiling()?cpuDrawHooks*ms:-1.0,unsigned(frameDrawGates)); /* 0.3.187: drawHooks -1 = not measured (RenderProfile=0) */
            if(drawTimed){const auto measured=cpuCleanupOwners[0]+cpuCleanupOwners[1]+cpuCleanupOwners[2]+cpuCleanupOwners[3]+cpuCleanupOwners[4];
                logf("CPU cleanup split frame=%u worldMs=%.6f waterMs=%.6f surfaceMs=%.6f materialsMs=%.6f normalsMs=%.6f remainderMs=%.6f scope=inside-clearFrame includesOwnerDiagnostics=1",
                    sampleFrame,cpuCleanupOwners[0]*ms,cpuCleanupOwners[1]*ms,cpuCleanupOwners[2]*ms,cpuCleanupOwners[3]*ms,cpuCleanupOwners[4]*ms,std::max(0.0,double(cleanup-measured)*ms));}
            // captureWorld+captureWater=capture. qpcNs: one QueryPerformanceCounter call,
            // so a profile can subtract timer overhead (2 calls per CpuScope).
            LARGE_INTEGER a={},b={},t={};QueryPerformanceCounter(&a);for(unsigned i=0;i<32;++i)QueryPerformanceCounter(&t);QueryPerformanceCounter(&b);
            const double qpcNs=double(b.QuadPart-a.QuadPart)*1e9/double(cpuFrequency.QuadPart)/33.0;
            logf("CPU capture split frame=%u captureWorld=%.3fms captureWater=%.3fms qpcNs=%.1f normalCaptureMs=%.3f",sampleFrame,drawTimed?std::max(0.0,double(cpuCapture-cpuWaterCapture)*ms):-1.0,drawTimed?cpuWaterCapture*ms:-1.0,qpcNs,drawTimed?cpuNormalCapture*ms:-1.0);
#ifdef NORTHLIGHT_REPLAY_STAND
            const auto copy=NorthlightLockMeter::replayCopyWork();
            logf("REPLAY COPY work frame=%u legacy=%u readLocks=%llu readBytes=%llu fills=%llu fillBytes=%llu fallbackLocks=%llu servedBytes=%llu evictions=%llu residentBytes=%llu largeBytes=%llu",
                sampleFrame,unsigned(NorthlightReplayCopies::legacyPartialFills()),(unsigned long long)copy.readLocks,(unsigned long long)copy.readBytes,
                (unsigned long long)copy.copyFills,(unsigned long long)copy.copyFillBytes,(unsigned long long)copy.copyFallback,
                (unsigned long long)copy.copyServedBytes,(unsigned long long)copy.copyEvictions,(unsigned long long)copy.copyResidentBytes,(unsigned long long)copy.copyLargeBytes);
#endif
            logf("WATER mask draws=%u deferred=%u clears=%u scans=%u readFailures=%u mrt=%u redraw=%u degraded=%u binds=%u longestRun=%u afterEffects=%u requested=%u targets=%u boundsPct=%d",waterDraws,0u,waterClears,waterScans,waterReadFailures,waterMrt,waterRedraws,waterDegraded,waterBinds,waterLongestRun,waterLate,waterMaskDemand,waterTargets,waterBoundsPct);
            if(NorthlightRenderThreadProbe::profiling()){
                // Extension D3D9 calls of this frame by method, inside renderEffects' raw scope (all
                // cascades, the point cube, full-screen passes, DiagReplayProbe); capture reads are mirror answers.
                char calls[2048];size_t used=0;unsigned rawTotal=0;calls[0]=0;
                for(unsigned i=0;i<ExtensionDevice::RawMethods;++i){const unsigned n=mirrorState.rawMethodCalls[i];if(!n)continue;rawTotal+=n;
                    const int wrote=std::snprintf(calls+used,sizeof calls-used," %s=%u",ExtensionDevice::rawMethodName(i),n);
                    if(wrote>0)used=std::min(sizeof calls-1,used+size_t(wrote));}
                // 0.3.200 (jobs): the effects' CPU split of this frame (ReplayJobs): jobMs ran on the job workers, joinWaitMs the renderer thread spent
                // at the joins (jobs it ran itself while waiting included), replayMs the effects' wall time on the renderer thread (effects= above).
                if(world){const auto j=world->takeJobStats();unsigned earlyCulls=0,earlySkipped=0;world->takeCullEarly(earlyCulls,earlySkipped); /* 0.3.217: first-slot cull kicks before the static draws / skipped (bounds not finished), since the last sample */
                    logf("JOBS frame=%u jobs=%u jobMs=%.3f joinWaitMs=%.3f replayMs=%.3f earlyCullKicks=%u earlyCullSkipped=%u",sampleFrame,j.jobs,double(j.workerNs)*1e-6,double(j.waitNs)*1e-6,double(cpuEffects)*ms,earlyCulls,earlySkipped);}
                logf("D3D calls frame=%u mirrorAudit=%u counted=%d total=%u gameDraws=%u mirrorAnswered=%llu mirrorForwarded=%llu captureSkipped=%u probeRan=%u probeMode=%s%s",sampleFrame,unsigned(sampleFrame%120==60),int(mirrorState.rawCounting),rawTotal,drawCalls-frameStartDrawCalls,
                    (unsigned long long)(mirrorState.answered-frameStartAnswered),(unsigned long long)(mirrorState.forwarded-frameStartForwarded),unsigned(world&&world->captureSkippedLastFrame()),
                    unsigned(world&&world->replayProbeRanThisFrame),NorthlightRenderThreadProbe::probeModeName(world?world->probeMode():NorthlightRenderThreadProbe::ProbeOff),calls);
                const auto& epochs=mirrorState.epochProfile;
                static constexpr const char* epochReasons[]={"fixedDraw","reentrantDraw","processVertices","rawEnter","rawExit",
                    "stateBlock","failedCall","vendorState","deviceReset","other"};
                static_assert(sizeof epochReasons/sizeof *epochReasons==DeviceMirror::EpochResetCount);
                for(unsigned i=0;i<DeviceMirror::EpochResetCount;++i)if(epochs.all[i])
                    logf("MIRROR_EPOCH frame=%u reason=%s all=%u beforeEffects=%u",sampleFrame,epochReasons[i],epochs.all[i],epochs.scene[i]);
                for(unsigned i=0;i<epochs.siteCount;++i){
                    const auto& site=epochs.sites[i];const char* basename=site.file;
                    for(const auto* at=site.file;*at;++at)if(*at=='/'||*at=='\\')basename=at+1;
                    logf("MIRROR_RAW_SITE frame=%u file=%s line=%u all=%u beforeEffects=%u nested=%u",sampleFrame,basename,site.line,site.scopes,site.scene,site.nested);
                }
                if(epochs.siteOverflow)logf("MIRROR_RAW_SITE overflow frame=%u scopes=%u",sampleFrame,epochs.siteOverflow);
                logf("TERRAIN_SWAP frame=%u getPSConstantsRequested=%u getPSConstantsNative=%u setVS=%u setPS=%u setPSConstants=%u setPSConstantRegistersRequested=%u apiFailures=%u totalNative=%u",sampleFrame,
                    terrainSwapCalls.getRequests,terrainSwapCalls.getNative,terrainSwapCalls.setVS,terrainSwapCalls.setPS,terrainSwapCalls.setPSConstants,terrainSwapCalls.constantRegisters,terrainSwapCalls.failures,
                    terrainSwapCalls.getNative+terrainSwapCalls.setVS+terrainSwapCalls.setPS+terrainSwapCalls.setPSConstants);
                // Timer overhead of this sample frame's scoped timings (capture phases report their own clockReads).
                // mirrorAudit=1: this 127-frame sample is also the functional mirror audit frame (frame%120==60).
                const unsigned long long reads=CpuScope::reads-frameStartScopeReads;
                // 0.3.150: capture net of its timers: reads inside cpuCapture (CpuScopes and the capture-phase subset) x qpcNs.
                const unsigned long long captureReads=cpuCaptureReads+(world?world->capturePhaseReadsLastFrame():0);
                logf("CPU timers frame=%u mirrorAudit=%u cpuScopeClockReads=%llu qpcNs=%.1f timerOverheadMs=%.3f captureClockReads=%llu captureNetMs=%.3f",sampleFrame,unsigned(sampleFrame%120==60),reads,qpcNs,double(reads)*qpcNs/1e6,
                    captureReads,drawTimed?std::max(0.0,double(cpuCapture)*ms-double(captureReads)*qpcNs/1e6):-1.0);
                if(gateFrame)logDrawGate(sampleFrame,frameApplied,qpcNs,reads);
            }
        }
        if(!mirrorState.enabled&&!mirrorFallbackReported){mirrorFallbackReported=true;
            logf("MIRROR fallback frame=%u reason=%s; original device queries retained",frame,mirrorState.disableReason?mirrorState.disableReason:"unknown");}
        if(sampleFrame%600==0&&diagnostics()){
            logf("MIRROR frame=%u enabled=%d answered=%llu forwarded=%llu invalidations=%llu checks=%llu mismatches=%llu checkedFields=%llu checkedRegisters=%llu emptyChecks=%llu rawScopes=%llu rawCalls=%llu resources=%zu auditMs=%.3f writeThrough=%llu learnedSlots=%llu distrustedSlots=%llu peeks=%llu proxyShapes=%u",frame,mirrorState.enabled,
                (unsigned long long)mirrorState.answered,(unsigned long long)mirrorState.forwarded,(unsigned long long)mirrorState.invalidations,
                (unsigned long long)mirrorState.checks,(unsigned long long)mirrorState.mismatches,
                (unsigned long long)mirrorState.checkedFields,(unsigned long long)mirrorState.checkedRegisters,(unsigned long long)mirrorState.emptyChecks,
                (unsigned long long)mirrorState.rawScopes,(unsigned long long)mirrorState.rawCalls,mirrorResources.size(),cpuFrequency.QuadPart>0?1000.0*double(cpuMirrorAudit)/double(cpuFrequency.QuadPart):0.0,
                (unsigned long long)mirrorState.writeThrough,(unsigned long long)mirrorState.learnedSlots,(unsigned long long)mirrorState.distrustedSlots,(unsigned long long)mirrorState.peeks,mirrorResources.shapes());
            cpuMirrorAudit=0;
            logGateThreads("periodic");
            reportLogCost();
        }
        refreshPipeline();weatherFrame(sampleFrame);
        cpuPrep=cpuCapture=cpuNormalCapture=cpuWaterCapture=cpuEffects=0;cpuCaptureReads=0;cpuDrawHooks=0;
        cpuHdrAdmission=cpuHdrBoundary=cpuHdrTransfer=cpuHdrFinish=0;hdrAdmissionCalls=hdrTransferCalls=0;
        ++frame;mirrorState.gate.frame.store(frame,std::memory_order_relaxed); /* 0.3.180: the census' frame */
        if(world&&(NorthlightFrameParityClock::enabled()||NorthlightFrameParityClock::fixedProfileWork()))world->setParityFrame(frame);
        auroraSources.end();auroraDiagnostic.beginFrame(frame);
        if(diagnostics()&&frame%120==0&&(auroraHdrDraws||auroraNativeDraws))
            logf("AURORA frame=%u hdrDraws=%u addedNativeDraws=%u gain=%.5f phase=%.5f cameraValid=%u nativeHdr=1 legacyEV=%.3f intensity=%.3f",frame,auroraHdrDraws,auroraNativeDraws,auroraStyle.gain,auroraStyle.phase,unsigned(auroraCameraValid),hdrFrameSettings.legacyExpansion,auroraStyle.intensity);
        if(frame%120==0)auroraHdrDraws=auroraNativeDraws=0;
        mirrorState.setVsFloatWriteObservation(diagnostics()&&world&&!world->hasContext()&&!nativeLocalLightProbe.full());
        if(diagnostics()&&frame%120==0&&(artCacheHits||artDriverReads)){
            logf("ART_MIP frame=%u cacheHits=%u driverReads=%u verified=%u mismatches=%u tracked=%zu",frame,artCacheHits,artDriverReads,artVerified,artMismatches,SkyMipHash::managedMips().size());
            artCacheHits=artDriverReads=artVerified=artMismatches=0;
        }
        if(frame==300)memmap(diagnosticId==1?"baseline-frame300":"frame300"); /* 0.3.192 (MEMMAP): allocations settled; device 1 is the baseline */
        memmapSchedule(); /* task 42: world-entry / memory-deferred / periodic, queued to the sampler thread */
        // Per-type call counts run only through a RenderProfile sample frame.
        mirrorState.rawCounting=sampled()&&NorthlightRenderThreadProbe::profiling();
        terrainSwapCalls={};
        particleRouteStats={};
        frameStartDrawCalls=drawCalls;
        if(mirrorState.rawCounting){std::memset(mirrorState.rawMethodCalls,0,sizeof mirrorState.rawMethodCalls);
            mirrorState.epochProfile={};
            frameStartAnswered=mirrorState.answered;frameStartForwarded=mirrorState.forwarded;frameStartScopeReads=CpuScope::reads;}
        gateFrame=mirrorState.rawCounting;
        mirrorState.gate.counting.store(gateFrame,std::memory_order_relaxed);perfCounting.store(gateFrame,std::memory_order_relaxed);
        if(gateFrame){gateCounts={};effectCoverageShaderSkips=0;gateStart={missingVS,terrainDraws,uiDraws,terrainShadowDraws,NorthlightTrackedBuffers::clock.load(std::memory_order_relaxed),vsCacheHits,vsCacheMisses};
            gateSceneEnd={};gateSceneDraws=0;gateSceneReads=0;for(unsigned s=0;s<MirrorGate::Sites;++s)mirrorState.gate.takeAcquired(MirrorSite(s));perfCalls.store(0,std::memory_order_relaxed);}
        if(world)world->beginUpdateProfileFrame(frame,diagnosticId);
        latchDrawGates(); /* 0.3.187: the next frame's draw gates, after every input above */
    }
#ifdef _WIN64
    HRESULT STDMETHODCALLTYPE BeginScene() override {
        Guard mirrorLock(mirrorState.gate);
        const auto hr=GuardedMirrorDevice::BeginScene();
        if(SUCCEEDED(hr))clientSceneOpen=true;
        return hr;
    }
#endif
    HRESULT STDMETHODCALLTYPE EndScene() override {
        Guard mirrorLock(mirrorState.gate);
        nameMaskRunEnd();rainMrtUnbind();
        if(spellOn)spellFlush(NorthlightSpellLayer::Reason::Frame,false,NorthlightSpellLayer::InPlaceKind::None,"endscene");
        const auto hr=GuardedMirrorDevice::EndScene();
#ifdef _WIN64
        if(SUCCEEDED(hr))clientSceneOpen=false;
#endif
        return hr;
    }
    HRESULT STDMETHODCALLTYPE Present(const RECT* src,const RECT* dst,HWND wnd,const RGNDATA* dirty) override { Guard mirrorLock(mirrorState.gate);mirrorState.gate.noteFirst(mirrorState.gate.presentTid);rainMrtUnbind(); /* 0.3.202 (rain mask MRT) */
        PresentTicks ticks;const unsigned markerFrame=frame;finishFrame();ticks.finish();
        if(!NorthlightStream::streamActive.load(std::memory_order_relaxed)){
            NorthlightNativeShadowControl::producerPresent();
            NorthlightNativeViewDistance::producerPresent();
        }
        if(frameMarkers)frameMarker(1,markerFrame);
        ticks.stamp(ticks.beforeWait);
        if(limitGpuLatency)waitPreviousFrameGpu();
        ticks.stamp(ticks.afterWait);
        HRESULT hr;ticks.hdrRoute=presentHdr(src,dst,wnd,dirty,0,&hr);ticks.stamp(ticks.afterHdr);
        if(!ticks.hdrRoute)hr=ext->Present(src,dst,wnd,dirty);
        ticks.stamp(ticks.afterDriver);
        windowPresented(wnd,hr,true);
        if(limitGpuLatency)markFrameGpu();ticks.present();presented(ticks);
#ifdef NORTHLIGHT_NATIVE_GX
        NorthlightNativeClient::publishFrame(nullptr);
#endif
        return hr;
    }
    // Counters span the full interval between two presents. Producer work may
    // overlap GPU execution. Do not add these deltas to the phase durations.
    struct SubmissionCounters {
        uint64_t batches=0,bytes=0,idle=0,gpu=0,pressure=0,producer=0;
        bool valid=false;
    } lastSubmission;
    void reportPresent(const PresentTicks& t){
        if(!t.on||!diagnostics()||cpuFrequency.QuadPart<=0){lastSubmission={};return;}
        SubmissionCounters now;
        if(streamStats){
            using NorthlightStream::get;
            now={get(streamStats->publishes),get(streamStats->bytes),get(streamStats->replayIdleNs),
                get(streamStats->eventGpuWaitNs),get(streamStats->backpressureNs),get(streamStats->presentNs),true};
        }
        const auto prev=lastSubmission;lastSubmission=now;
        const double ms=1000./double(cpuFrequency.QuadPart);
        if((t.done.QuadPart-t.finished.QuadPart)*ms<8.&&
           (!gatePresentDone||(t.done.QuadPart-gatePresentDone)*ms<25.))return;
        const bool valid=prev.valid&&now.valid&&now.batches>=prev.batches&&now.bytes>=prev.bytes&&now.idle>=prev.idle&&
            now.gpu>=prev.gpu&&now.pressure>=prev.pressure&&now.producer>=prev.producer;
        logf("FRAME present detail frame=%u swap=%u output=%s beforeWaitMs=%.3f gpuWaitMs=%.3f outputMs=%.3f driverMs=%.3f postMs=%.3f queueValid=%u batches=%llu bytes=%llu idleMs=%.3f producerGpuMs=%.3f backpressureMs=%.3f producerPresentMs=%.3f",
            stallFrame.id,unsigned(t.swap),t.hdrRoute?"DXGI":"D3D9",
            (t.beforeWait.QuadPart-t.finished.QuadPart)*ms,(t.afterWait.QuadPart-t.beforeWait.QuadPart)*ms,
            (t.afterHdr.QuadPart-t.afterWait.QuadPart)*ms,(t.afterDriver.QuadPart-t.afterHdr.QuadPart)*ms,
            (t.done.QuadPart-t.afterDriver.QuadPart)*ms,unsigned(valid),
            (unsigned long long)(valid?now.batches-prev.batches:0),(unsigned long long)(valid?now.bytes-prev.bytes:0),
            valid?(now.idle-prev.idle)*1e-6:0.,valid?(now.gpu-prev.gpu)*1e-6:0.,
            valid?(now.pressure-prev.pressure)*1e-6:0.,valid?(now.producer-prev.producer)*1e-6:0.);
    }
    // After the real Present, under the gate.
    void presented(const PresentTicks& t){
        if(hdr.active&&(hdrUiPhase||hdrLegacyWrite)){
            IDirect3DSurface9* target=nullptr;
            if(SUCCEEDED(ext->GetRenderTarget(0,&target))&&target){
                if((target==hdrPresentBack||target==hdrLegacyBack)&&FAILED(hdrBindBack(hdrWorldBack()))){
                    hdrLegacyWrite=true;hdrBindBack(hdrLegacyBack);
                }
                target->Release();
            }
        }
        hdrUiPhase=false;
        hdrAtUiBoundary=hdrLegacyPrepared=hdrSceneReady=hdrWorldSeen=hdrPresentFallback=hdrLegacySynced=false;
        hdrSkyValid=hdrSkyRejected=false;if(celestialDiscs)celestialDiscs->setHdrSkyTarget(nullptr);
        refreshHdrOutput();
        reportPresent(t);
        if(t.on)frameCost.presented(t.entry.QuadPart,t.finished.QuadPart,t.done.QuadPart,cpuFrequency.QuadPart,threadLogLines);
        if(t.on){
            stallFrame.queries=mirrorResources.queryProfile;
            stallFrame.observationEndNs=NorthlightStream::nowNs();
            if(stallFrames.presented(stallFrame,t.entry.QuadPart,t.finished.QuadPart,t.done.QuadPart,cpuFrequency.QuadPart,stallScene,threadLogLines,streamStats!=nullptr,stallSceneIdle,streamStats?NorthlightStream::get(streamStats->replayIdleNs):0)){
                const auto report=stallFrames.take();
                if(report.slow)logf("FRAME slow window end=%u frames=%u slow=%u retained=%u",stallFrame.id,report.frames,report.slow,report.count);
                for(unsigned i=0;i<report.count;++i){const auto& f=report.worst[i];const auto& q=f.queries;
                    if(world){
                        const unsigned first=f.id>1?f.id-2:0;
                        for(unsigned offset=0;offset<=f.id-first;++offset)world->reportUpdateProfile(first+offset);
                    }
                    const auto gpu=gpuTimer?gpuTimer->sample(f.id):NorthlightGpuFrameTimer::Sample{};
                    logf("FRAME slow frame=%u kind=%s applied=%u focus=%u sampled=%u logged=%u phases=%u totalMs=%.3f sceneMs=%.3f effectsMs=%.3f tailMs=%.3f finishMs=%.3f presentMs=%.3f queryCalls=%u queryEvent=%u queryOcclusion=%u queryFlush=%u queryPending=%u queryErrors=%u queryWallMs=%.3f queryMaxMs=%.3f querySpans=%u querySpanMs=%.3f sceneQueueIdleMs=%.3f frameQueueIdleMs=%.3f gpuEffectsMs=%.3f gpuEffectsStatus=%s observationStartNs=%llu observationEndNs=%llu observationScope=present-boundary-read",
                        f.id,NorthlightRenderThreadProbe::kindName(f.kind),unsigned(f.applied),unsigned(f.focus),unsigned(f.sampled),unsigned(f.logged),unsigned(f.phases),f.totalMs,f.sceneMs,f.effectsMs,f.tailMs,f.finishMs,f.presentMs,
                        q.calls,q.events,q.occlusion,q.flush,q.pending,q.errors,double(q.wallNs)*1e-6,double(q.maxCallNs)*1e-6,q.completed,double(q.pendingNs)*1e-6,f.sceneIdleMs,f.frameIdleMs,gpu.ms,NorthlightGpuFrameTimer::stateName(gpu.state),(unsigned long long)f.observationStartNs,(unsigned long long)f.observationEndNs);
                }
            }
        }else stallFrames.reset();
#ifndef _WIN64
        // Use the closed frame's id, not the next frame already assigned by finishFrame.
        for(auto* profile:{gpuProfile.get(),gpuSceneProfile.get()})if(profile){
            profile->resolveSlowFrame(stallFrame.id,t.on&&stallFrames.latestSlow());
            profile->watchSlowFrames(t.on&&diagnostics());
        }
#endif
        mirrorResources.queryProfile={};gateSceneEnd={};
        if(t.on)gatePresentDone=t.done.QuadPart; /* 0.3.154: sceneMs start of the next frame */
    }
    HRESULT STDMETHODCALLTYPE GetSwapChain(UINT index,IDirect3DSwapChain9** out) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->GetSwapChain(index,out);
        if(SUCCEEDED(hr)&&out&&*out)*out=new SwapChain(*out,this,&mirrorResources,index==0);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* pp,IDirect3DSwapChain9** out) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->CreateAdditionalSwapChain(pp,out);
        if(SUCCEEDED(hr)&&out&&*out)*out=new SwapChain(*out,this,&mirrorResources,false);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE Clear(DWORD n,const D3DRECT* rects,DWORD flags,D3DCOLOR color,float z,DWORD stencil) override { Guard mirrorLock(mirrorState.gate);
        if(flags&D3DCLEAR_ZBUFFER)earlyCrowd.invalidate();
        if(autoBump&&(flags&D3DCLEAR_ZBUFFER))autoBump->beforeDepthChange();
        const bool clearHybridNormals=modelNormals&&(flags&(D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER))&&modelNormals->nativeDepthChanged(flags);
        nameMaskRunEnd(); /* 0.3.212 (task 32): a run of names never spans a Clear */
        rainMrtUnbind(); /* 0.3.202 (rain mask MRT): a Clear would clear the mask target too */
        /* 0.3.212 (task 32): the game's Clear(Z) of the world depth clears the name marks with it (the stencil flag is added to the same call) while the frame has none; with marks, a stencil clear in a later Clear(Z) is dropped (the game
           does not use stencil) so the marks reach the composite. A game clear that sets the mask bit disables the feature. */
        if((flags&D3DCLEAR_ZBUFFER)&&!nameMask.disabled&&(nameMask.armed()||unlitMarks||prelitMarks||authoredMarks)&&maskDsId&&boundDepthIs(maskDsId)){
            if((flags&D3DCLEAR_STENCIL)&&(stencil&(NorthlightNameStencil::kBit|NorthlightUnlitReceiver::Bit|NorthlightUnlitReceiver::PrelitBit|NorthlightUnlitReceiver::AuthoredBit))){nameMask.disable("the game clears stencil with the mask bit");logf("NAMEMASK disabled: the game clears stencil with the mask bit set");}
            else if(nameMask.hasMarks()||unlitMarks||prelitMarks||authoredMarks)flags&=~DWORD(D3DCLEAR_STENCIL);
            else{ /* only a full clear (no rects) with the scissor test off clears all of the stencil; any other clear is left alone and the first mark brings its own */
                DWORD scissor=TRUE;D3DVIEWPORT9 viewport={}; /* Clear is clipped to the viewport: only a full-size viewport makes it the full clear */
                if(n==0&&SUCCEEDED(ext->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor))&&!scissor&&SUCCEEDED(ext->GetViewport(&viewport))&&nameMaskFullViewport(viewport)){if(!(flags&D3DCLEAR_STENCIL)){flags|=D3DCLEAR_STENCIL;stencil=0;}nameMask.noteClear(false);}
            }
        }
        if ((flags&D3DCLEAR_ZBUFFER)&&terrain&&(!captured||earlyDepth.earlyCaptured)&&!applied&&enabled&&!failed) {
            IDirect3DSurface9* ds=nullptr;ext->GetDepthStencilSurface(&ds);
            /* 0.3.188 (task 3): a Clear(Z) after the early resolve freezes it (no later undo would find the cleared depth useful); census position of either */
            if(ds==worldDepth){if((captured?(earlyDepth.freeze(),true):resolveDepth())&&sampled()&&!clearResolveAt)clearResolveAt=censusDraws+1;}drop(ds);
        }
        if((flags&D3DCLEAR_STENCIL)&&aoActorOn&&!captured&&aoActorMask->valid()&&boundDepthIs(worldDepth))
            aoActorMask->invalidate(); // Unknown stencil clears cannot supply a depth-matched ownership mask.
        // Preserve client writes across Present, including the pixels outside a
        // partial viewport. Only a full clear makes those contents disposable.
        bool resumeFloat=false;
        if(hdrLegacyWrite&&!hdrUiPhase&&hdrEncoded.surface()&&(flags&D3DCLEAR_TARGET)&&!mirrorState.recording){
            DWORD scissor=TRUE;D3DVIEWPORT9 vp{};D3DSURFACE_DESC desc{};RECT area{};
            if(SUCCEEDED(ext->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissor))&&
               SUCCEEDED(ext->GetViewport(&vp))&&!vp.X&&!vp.Y&&SUCCEEDED(hdrLegacyBack->GetDesc(&desc))&&
               desc.Width==vp.Width&&desc.Height==vp.Height&&
               (!n||(n==1&&rects&&rects->x1==0&&rects->y1==0&&rects->x2==LONG(vp.Width)&&rects->y2==LONG(vp.Height)))&&
               (!scissor||(SUCCEEDED(ext->GetScissorRect(&area))&&!area.left&&!area.top&&area.right==LONG(vp.Width)&&area.bottom==LONG(vp.Height)))&&
               hdrBackTarget()&&
               SUCCEEDED(hdrBindBack(hdrEncoded.surface())))resumeFloat=true;
        }
        if(spellOn)spellClear(flags); /* task 34 */
        const HRESULT hr=ext->Clear(n,rects,flags,color,z,stencil);
        if(resumeFloat){
            if(SUCCEEDED(hr))hdrLegacyWrite=false;
            else hdrBindBack(hdrLegacyBack);
        }
        if(SUCCEEDED(hr)&&clearHybridNormals)modelNormals->clearHybridRegion(n,rects);
        if(SUCCEEDED(hr)&&(flags&D3DCLEAR_TARGET)&&effectCoverage.active()){IDirect3DSurface9* target=nullptr;if(SUCCEEDED(ext->GetRenderTarget(0,&target))){effectCoverage.colorWrite(target);drop(target);}}
        if(SUCCEEDED(hr)&&(flags&D3DCLEAR_TARGET)){IDirect3DSurface9* target=nullptr;if(SUCCEEDED(ext->GetRenderTarget(0,&target))){skyLayers.colorWrite(reinterpret_cast<std::uintptr_t>(target));drop(target);}}
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateVertexBuffer(UINT size,DWORD usage,DWORD fvf,D3DPOOL pool,IDirect3DVertexBuffer9** out,HANDLE* shared) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->CreateVertexBuffer(size,usage,fvf,pool,out,shared);
        if(SUCCEEDED(hr)&&!shared)NorthlightTrackedBuffers::wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(out,this,false,&bufferEscape,&mirrorState.gate);
        if(gateFrame&&SUCCEEDED(hr)&&!shared)++gateCounts.bufferCreates; /* 0.3.154: one generation each */
        if(SUCCEEDED(hr)&&out&&*out&&!NorthlightTrackedBuffers::isWrapped(*out))mirrorState.disable("unwrapped vertex buffer");
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateIndexBuffer(UINT size,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DIndexBuffer9** out,HANDLE* shared) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->CreateIndexBuffer(size,usage,format,pool,out,shared);
        if(SUCCEEDED(hr)&&!shared)NorthlightTrackedBuffers::wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(out,this,true,&bufferEscape,&mirrorState.gate);
        if(gateFrame&&SUCCEEDED(hr)&&!shared)++gateCounts.bufferCreates;
        if(SUCCEEDED(hr)&&out&&*out&&!NorthlightTrackedBuffers::isWrapped(*out))mirrorState.disable("unwrapped index buffer");
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SetStreamSource(UINT stream,IDirect3DVertexBuffer9* buffer,UINT offset,UINT stride) override { Guard mirrorLock(mirrorState.gate);
        bool wrapped=false;auto* raw=NorthlightTrackedBuffers::resolveInput(buffer,wrapped);
        if(buffer&&!wrapped)mirrorState.disable("raw vertex buffer input");
        return ext->SetStreamSource(stream,raw,offset,stride);
    }
    HRESULT STDMETHODCALLTYPE GetStreamSource(UINT stream,IDirect3DVertexBuffer9** buffer,UINT* offset,UINT* stride) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->GetStreamSource(stream,buffer,offset,stride);if(SUCCEEDED(hr)){NorthlightTrackedBuffers::expose(buffer);if(buffer&&*buffer&&!NorthlightTrackedBuffers::isWrapped(*buffer))NorthlightTrackedBuffers::wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(buffer,this,false,&bufferEscape,&mirrorState.gate);if(buffer&&*buffer&&!NorthlightTrackedBuffers::isWrapped(*buffer))mirrorState.disable("vertex buffer exposure");}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetIndices(IDirect3DIndexBuffer9* buffer) override { Guard mirrorLock(mirrorState.gate);bool wrapped=false;auto* raw=NorthlightTrackedBuffers::resolveInput(buffer,wrapped);if(buffer&&!wrapped)mirrorState.disable("raw index buffer input");return ext->SetIndices(raw);}
    HRESULT STDMETHODCALLTYPE GetIndices(IDirect3DIndexBuffer9** buffer) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->GetIndices(buffer);if(SUCCEEDED(hr)){NorthlightTrackedBuffers::expose(buffer);if(buffer&&*buffer&&!NorthlightTrackedBuffers::isWrapped(*buffer))NorthlightTrackedBuffers::wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(buffer,this,true,&bufferEscape,&mirrorState.gate);if(buffer&&*buffer&&!NorthlightTrackedBuffers::isWrapped(*buffer))mirrorState.disable("index buffer exposure");}return hr;
    }
    HRESULT STDMETHODCALLTYPE ProcessVertices(UINT src,UINT dest,UINT count,IDirect3DVertexBuffer9* buffer,IDirect3DVertexDeclaration9* decl,DWORD flags) override { Guard mirrorLock(mirrorState.gate);
        if(buffer&&!NorthlightTrackedBuffers::isWrapped(buffer))mirrorState.disable("raw ProcessVertices buffer");
        // 0.3.192 (DXVK3): NOOVERWRITE read-backs skip the needsReadback wait of a buffer ProcessVertices wrote; the game is not expected to use it.
        if(NorthlightLockMeter::processVertices()&&NorthlightUpload::ReadBackNoOverwrite.load(std::memory_order_relaxed))logf("LOCK METER warning: ProcessVertices called while the NOOVERWRITE read-back flag is on (first call src=%u dest=%u count=%u)",src,dest,count);
        if(gateFrame)++gateCounts.processVertices; /* 0.3.154: up to two generations */
        auto* rawBuffer=NorthlightTrackedBuffers::unwrap(buffer);
        if(autoBump){
            const auto hook=NorthlightTrackedBuffers::materialWriter(rawBuffer);
            if(hook.beforeWrite)hook.beforeWrite(hook.context);
        }
        NorthlightTrackedBuffers::written(buffer);
        if(spellOn&&spell.pending()){extensionWork("spell buffer write",[&]{spell.onBufferGpuWrite(static_cast<void*>(rawBuffer));});spellSync();spellEventDone("gpuwrite",[&](char* buf,size_t n){std::snprintf(buf,n,"buffer=%p",static_cast<void*>(rawBuffer));});} /* task 34: a GPU-side write to a guarded buffer */
        HRESULT hr=ext->ProcessVertices(src,dest,count,rawBuffer,mirrorResources.unwrap(decl),flags);
        mirrorState.invalidate();
        NorthlightTrackedBuffers::written(buffer);return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD* code,IDirect3DVertexShader9** out) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->CreateVertexShader(code,out);
        if(SUCCEEDED(hr)&&out&&*out)mirrorState.particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;
        if(SUCCEEDED(hr)&&out&&*out)extensionWork("vertex shader registration",[&]{++vsGeneration;std::vector<DWORD> words;auto h=shaderHash(*out,words);int tag=NorthlightShaderTags::deviceTag(h);if(NorthlightDetailShadow::shader(h))tag|=kDetailDoodadTag;tag|=registerNativeShadow(*out,words);if(NorthlightUnlitReceiver::shader(reinterpret_cast<const uint32_t*>(words.data()),words.size(),m2ShaderFamily(h)==3))tag|=kUnlitTag;if(!(tag&kUnlitTag)&&NorthlightUnlitReceiver::prelitWorldShader(reinterpret_cast<const uint32_t*>(words.data()),words.size(),h))tag|=kPrelitTag;vsHashes[*out]=h;if(needsShaderReads())shaderReads[static_cast<void*>(*out)]=NorthlightShaderReads::scan(reinterpret_cast<const uint32_t*>(words.data()),words.size());if(spellOn||nameMask.setting){bool bare=false;const bool ok=NorthlightSpellFog::vsFogProven(reinterpret_cast<const uint32_t*>(words.data()),words.size(),&bare);vsFogProven[*out]=uint8_t(ok?(bare?2:1):0);}uiFallbackForget(*out);vsMajor[*out]=!words.empty()&&(words[0]>>16)==0xFFFEu?unsigned((words[0]>>8)&0xFFu):0u;
            if(m2ShaderFamily(h)==3&&!(tag&kUnlitTag)&&
               NorthlightUnlitReceiver::nativeLightingShader(reinterpret_cast<const uint32_t*>(words.data()),words.size(),true))
                tag|=kDiffuseModelTag;
            const bool extraTerrain=NorthlightNativeMoreLightShader::expandedTerrain(
                reinterpret_cast<const uint32_t*>(words.data()),words.size(),[](const uint32_t* original,size_t count){
                    return contains(kTerrainVS,NorthlightShaderTags::fnv1a(original,count*sizeof(uint32_t)));
                });
            const bool terrainLights=extraTerrain||contains(kTerrainVS,h);
            if(world)world->registerShader(*out,h);
            const bool nativeWmo=world&&world->recognizesWmo(*out)&&
                NorthlightUnlitReceiver::nativeLightingShader(reinterpret_cast<const uint32_t*>(words.data()),words.size());
            hdrNativeLighting.registerShader(*out,terrainLights,(tag&kDiffuseModelTag)||nativeWmo,
                m2ShaderFamily(h)==3&&(tag&kUnlitTag));
            if(world){
                const bool receiver=m2ShaderFamily(h)==3||world->recognizesWmo(*out)||terrainLights;
                world->registerNativePointShader(*out,receiver?words.data():nullptr,receiver?words.size():0,m2ShaderFamily(h)==3,extraTerrain);
                particleCapture.registerVertex(*out,m2ShaderFamily(h));
            }
            if(autoBump)autoBump->registerVertex(*out,h,words.data(),words.size(),m2ShaderFamily(h),world&&world->recognizesWmo(*out));if(water)water->registerVertex(*out,h,words.data(),words.size());if(nativeMoreLights)nativeMoreLights->registerShader(*out,words.data(),words.size(),terrainLights);vsTags[*out]=tag|(water&&water->hasVertex(*out)?kWaterTag:0)|int(m2ShaderFamily(h)<<kFamilyShift);if(tag==1)++matchedTerrain;else if(tag==2)++matchedUI;});
        if(SUCCEEDED(hr))mirrorResources.wrap(out);return hr;
    }
    HRESULT STDMETHODCALLTYPE CreatePixelShader(const DWORD* code,IDirect3DPixelShader9** out) override { Guard mirrorLock(mirrorState.gate);
        HRESULT hr=ext->CreatePixelShader(code,out);
        if(SUCCEEDED(hr)&&out&&*out)mirrorState.particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;
        if(SUCCEEDED(hr)&&out&&*out)extensionWork("pixel shader registration",[&]{std::vector<DWORD> words;auto h=shaderHash(*out,words);uiFallbackForget(*out);hdrColor.forget(*out);effectCoverage.forget(*out);cameraDepthSafe[*out]=NorthlightEarlyCrowdProbe::rasterDepth(words);psTags[*out]=contains(kUiPS,h)?2:0;psHashes[*out]=h;if(needsShaderReads())shaderReads[static_cast<void*>(*out)]=NorthlightShaderReads::scan(reinterpret_cast<const uint32_t*>(words.data()),words.size());psMajor[*out]=!words.empty()&&(words[0]>>16)==0xFFFFu?unsigned((words[0]>>8)&0xFFu):0u;if(spellOn)psFogReg[*out]=psMajor[*out]==3?NorthlightLegacyFog::ps3FogColorRegister(reinterpret_cast<const uint32_t*>(words.data()),words.size()):-1;if(autoBump)autoBump->registerPixel(*out,h);if(water)water->registerPixel(*out,h,words.data(),words.size());if(world)world->registerPixelShader(*out);particleCapture.registerPixel(*out,words.data(),words.size());});
        if(SUCCEEDED(hr))mirrorResources.wrap(out);return hr;
    }
    NorthlightTreeCanopy::NativeLighting canopyLighting;
    NorthlightTreeCanopy::CrownLighting crownLighting;
    unsigned canopyReportFrame=~0u;
    template<class Draw> HRESULT submitCanopy(const Draw& draw){
        if(!world||!enabled||applied||failed||!terrain||worldDebug||debugMode||hdrUiPhase)return draw();
        const auto& settings=world->surfaceSettings();
        if((!settings.treeCanopy&&!settings.treeCrown)||!mirrorState.textureKnown[0]||
           !NorthlightTreeCanopy::contains(mirrorState.textures[0])||
           !drawRenderState(D3DRS_ZWRITEENABLE)||!drawRenderState(D3DRS_ZENABLE))return draw();
        IDirect3DPixelShader9* pixel=nullptr;
        if(!ext->peekPixelShader(pixel)||!pixel)return draw();
        float light[3][4]={};unsigned body=0;
        if(!world->treeCanopyLight(light,body))return draw();
        bool directional=false,crown=false;
        const auto fallback=[&](){
            if(light[0][2]<=.0001f)return draw();
            const float tint[]={light[2][0]*light[0][2],light[2][1]*light[0][2],light[2][2]*light[0][2],0.f};
            return crownLighting.draw(ext,pixel,tint,draw,crown);
        };
        IDirect3DVertexShader9* vertex=nullptr;
        const HRESULT result=ext->peekVertexShader(vertex)&&vertex?
            canopyLighting.draw(ext,vertex,pixel,light[0],draw,fallback,directional):fallback();
        if(canopyLighting.restoreFailed||crownLighting.restoreFailed)failed=true;
        if((directional||crown)&&diagnostics()&&sampled()&&canopyReportFrame!=frame){
            canopyReportFrame=frame;
            logf("TREE_CANOPY frame=%u mode=%s body=%u viewLight=%.4f,%.4f,%.4f crown=%.4f transmission=%.4f reflection=%.4f",
                frame,directional?"directional":"crown",body,light[1][0],light[1][1],light[1][2],light[0][2],light[1][3],light[2][3]);
        }
        return result;
    }
    template<class Draw,class Expand> HRESULT submitGameMaterial(Draw draw,Expand expandedMaterial){
        const auto tinted=[&]{return submitCanopy(draw);};
        if(!autoBump)return tinted();
        if(indexedPairGate&&autoBump->nativeMaterialPending())ext->observeIndexedStencil(D3DRS_STENCILREF);
        const auto fused=[&](IDirect3DVertexShader9* original,IDirect3DVertexShader9* vertex,IDirect3DPixelShader9* pixel){
            if(!hybridNormalDraw||hybridNormalDraw->shader.p!=original||!nativeModelNormalDomain())return tinted();
            const auto prove=[&](auto* source,auto* boundVertex,auto* boundPixel)->unsigned{
                // The enclosing material draw restores both game shaders after submission.
                using M=NorthlightNativeModelNormals;
                return source==original&&boundVertex==vertex&&boundPixel==pixel?
                    M::PairValid|M::OuterRestoresVertex|M::OuterRestoresPixel:0u;
            };
            // Select canopy shaders first so its admission sees the material pair.
            return submitCanopy([&]{return submitHybridModelNormals(draw,prove);});
        };
#ifdef NORTHLIGHT_M2_RECEIVER
        auto* plan=mirrorState.m2Receiver;
        if(plan&&plan->shader&&hybridNormalDraw&&hybridNormalDraw->shader.p==plan->shader&&autoBump->nativeMaterialPending()){
            plan->owner=this;
            plan->select=&Device::resolveReceiver;
            plan->audit=receiverMode==ReceiverMode::Audit;
            plan->verify=receiverMode==ReceiverMode::Verify;
            plan->batch=batchModels&&(directModels||replayWorkActive);
            plan->direct=directModelInputs(replayWorkActive);
            const auto hr=autoBump->submitNativeMaterial(tinted,effectCoverage.nativePixel(),expandedMaterial,fused);
            plan->select=nullptr;
            if(plan->submitted){
                hybridNormalDraw->written=SUCCEEDED(hr);
                modelNormals->finishRetainedModel(hr);
            }
            return hr;
        }
#endif
        return autoBump->submitNativeMaterial(tinted,effectCoverage.nativePixel(),expandedMaterial,fused);
    }
    IDirect3DPixelShader9* questToneShader(IDirect3DPixelShader9* source,bool glow){
        const auto identity=psHashes.find(source);
        if(identity==psHashes.end())return nullptr;
        auto [entry,fresh]=questToneShaders[glow].try_emplace(identity->second);
        if(!fresh)return entry->second.p;
        std::vector<DWORD> native;
        shaderHash(source,native);
        if(native.empty())return nullptr;
        using NorthlightHdrUi::Word;
        // The addon-authored halo is additive. The gray body's transfer
        // has a shoulder so daylight keeps its surface shading.
        const Word gain[]={Word(native[0]),0x03000005u,0x80070800u,0x90e40000u,0xa0e40000u,
            0x02000001u,0x80080800u,0x90ff0000u,0x0000ffffu};
        const bool sm2=native[0]==0xffff0200u;
        const auto* transfer=glow?gain:sm2?kHdrQuestGrayPs2:kHdrQuestGrayPs3;
        const auto transferWords=(glow?sizeof gain:sm2?sizeof kHdrQuestGrayPs2:sizeof kHdrQuestGrayPs3)/sizeof(Word);
        std::vector<Word> patched;
        if(NorthlightHdrUi::patch(reinterpret_cast<const Word*>(native.data()),native.size(),transfer,
            transferWords,glow?320.f:80.f,false,patched))
            ext->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),entry->second.out());
        return entry->second.p;
    }
    template<class Draw> HRESULT submitQuestMarker(Draw draw){
        // The game can fog unlit quest models. Only replace c30 when the
        // shader proof establishes that it feeds fog and nothing else.
        IDirect3DVertexShader9* vs=nullptr;
        float previous[4]{};
        bool ramp=false;
        if(ext->peekVertexShader(vs)){
            const auto proof=vsFogProven.find(vs);
            if(proof!=vsFogProven.end()&&proof->second&&SUCCEEDED(ext->GetVertexShaderConstantF(30,previous,1))){
                const float clearFog[]={0.f,1.f,1.f,previous[3]};
                ramp=SUCCEEDED(ext->SetVertexShaderConstantF(30,clearFog,1));
            }
        }
        DWORD fog=FALSE;
        const bool fixedFog=readDrawRenderState(D3DRS_FOGENABLE,fog)&&fog&&SUCCEEDED(ext->SetRenderState(D3DRS_FOGENABLE,FALSE));
        NorthlightDrawSnapshot::Ref<IDirect3DPixelShader9> original;
        const bool grayGlow=questTone==QuestTone::GrayGlow;
        const bool additiveGlow=grayGlow&&drawRenderState(D3DRS_ALPHABLENDENABLE)&&
           drawRenderState(D3DRS_BLENDOP)==D3DBLENDOP_ADD&&drawRenderState(D3DRS_SRCBLEND)==D3DBLEND_SRCALPHA&&
           drawRenderState(D3DRS_DESTBLEND)==D3DBLEND_INVSRCALPHA;
        bool patched=false;
        if((questTone==QuestTone::GrayBody||grayGlow)&&SUCCEEDED(ext->GetPixelShader(original.out()))&&original.p){
            if(auto* shader=questToneShader(original.p,grayGlow))patched=SUCCEEDED(ext->SetPixelShader(shader));
        }
        const bool changedBlend=patched&&additiveGlow&&SUCCEEDED(ext->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE));
        const HRESULT hr=draw();
        if(changedBlend)ext->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
        if(patched)ext->SetPixelShader(original.p);
        if(fixedFog)ext->SetRenderState(D3DRS_FOGENABLE,fog);
        if(ramp)ext->SetVertexShaderConstantF(30,previous,1);
        return hr;
    }

    // Keep native and prepared material submissions in one ordering for all Draw* forms.
    template<class Draw> HRESULT submitGameDraw(UINT count,bool& nativeSky,bool* skyCaptured,Draw rawDraw,
                                               const NorthlightDrawSnapshot::Draw* ordered=nullptr){
        const auto submit=hdrSceneSubmit(nativeSky,rawDraw);
        const auto* lightPOM=autoBump?autoBump->nativePOM():nullptr;
        const auto kind=nativeMoreLights?nativeMoreLights->kind(mirrorState.vertexShader,mirrorState.pixelShader,lightPOM):NorthlightNativeMoreLightShader::Kind::None;
        if(world)world->requestNativeExtra(kind!=NorthlightNativeMoreLightShader::Kind::None,
            kind==NorthlightNativeMoreLightShader::Kind::Model&&nativeMoreLights->modelLimit==8&&
            NorthlightBackend::orderedDraws(selectedBackend,bool(streamStats)));
        const auto handoff=[&](bool terrain,float* bank){if(world)world->nativeExtraRgb(terrain,bank);};
        const auto expanded=[&](auto draw)->HRESULT{if(!nativeMoreLights)return draw();
            const HRESULT result=nativeMoreLights->draw(kind,&mirrorState,handoff,draw,world&&world->ownsNativeExtra(),lightPOM);
            if(nativeMoreLights->restoreFailed)failed=true;return result;};
        const auto final=[&]()->HRESULT{return expanded([&]{
            const auto expandedMaterial=[&](auto* original,auto* bound){
                return nativeMoreLights?nativeMoreLights->expandedMaterialVertex(original,bound):nullptr;
            };
            return submitGameMaterial(submit,expandedMaterial);
        });};
        if(!enabled&&!failed&&!hdr.active&&worldDebug==0&&!diagnostics())return final();
#ifndef NORTHLIGHT_REPLAY_STAND
        if(ordered&&hybridNormalDraw&&std::exchange(hybridNormalDraw->plain,false)&&!nativeSky&&submitPlainLayer()){
            // Transparent overlays still contribute to both coverage planes.
            return world->captureNativeSceneDraw(frame,count,[&]{
                return effectCoverageDraw([&]{return nativeLocalSubmit(final);},false,false,skyCaptured);
            });
        }
        if(ordered&&hybridNormalDraw&&hybridNormalDraw->ordinary&&!nativeSky&&
           (std::exchange(hybridNormalDraw->prechecked,false)||ordinaryActor())){
            // Same fallback as effectCoverageDraw for an opaque writer before
            // the first overlay. Keep the native light, normal and canopy chain.
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            hybridNormalDraw->packet.direct=true;
#endif
            effectCoverage.endBatch();
            auto& model=*hybridNormalDraw;
            // A pending material owns the normal pair. Keep the final
            // material submission even if a previous pair is still resident.
            model.direct=!autoBump->nativeMaterialPending();
            return world->captureNativeSceneDraw(frame,count,[&]{
                return nativeLocalSubmit([&]{return model.resident?submit():final();});
            });
        }
#endif
        return hdrDraw([&]{
            auto sceneDraw=[&](){
            if(questMarkerDraw)return submitQuestMarker([&]{return effectCoverageDraw(submit,false,nativeSky,skyCaptured);});
            auto raw=[&]{
                const bool canPair=ordered&&particlePairGate&&gameParticlePair->atlasEnabled()&&!nativeSky&&
                    (!hdr.active||!hdrSkyHasEmission())&&!auroraDrawProven&&!skyPlanet.ready()&&
                    !(world&&world->needsDiagnosticFallback())&&
                    (!autoBump||(!autoBump->nativePOM()&&!autoBump->nativeDisplacement()));
                IDirect3DVertexShader9* vertex=nullptr;
                const bool canOrder=canPair&&(kind==NorthlightNativeMoreLightShader::Kind::None||
                    (kind==NorthlightNativeMoreLightShader::Kind::Model&&ext->peekVertexShader(vertex)&&
                     nativeMoreLights->keepsModelState(vertex,&mirrorState,handoff,world&&world->ownsNativeExtra())));
                return effectCoverageDraw([&]{return auroraNativeDraw([&]{return nativeLocalSubmit([&]{return skyPlanetNativeDraw(final);});});},
                    false,nativeSky,skyCaptured,(canOrder||indexedPairGate)?ordered:nullptr);
            };
            return projectedDraw(count,applied?1u:0u,[&]{
                return autoBump&&enabled?autoBump->geometryDraw(raw,true,[&](auto prepared,IDirect3DVertexShader9* source){
                    const auto lit=hdrSceneSubmit(nativeSky,prepared,source);
                    const auto finalPrepared=[&](){return expanded(lit);};return nativeLocalSubmit(finalPrepared,true,source);
                }):raw();
            });
            };
            return world&&enabled&&!applied&&!failed&&!debugMode&&!worldDebug?
                world->captureNativeSceneDraw(frame,count,sceneDraw):sceneDraw();
        });
    }
    // 0.3.187: the four draw entry points share drawHook(); each passes its capture and its real draw.
#ifdef NORTHLIGHT_M2_RECEIVER
    template<class Draw> HRESULT submitModelInstances(const NorthlightDrawSnapshot::Draw& draw,
                                                       const NorthlightAutoDisplacement::CaptureSource& source,
                                                       bool normalOnly,Draw scalar){
        ++instanceCandidates;
        normalInstanceCandidates+=normalOnly;
        auto& pair=*gameIndexedPair;
        auto* vs=mirrorState.normalPair.installedVertex;
        if(!vs||(!normalOnly&&!mirrorState.materialRun.batchNormal)||failed||spellQueryN||spellQueryUnknown){
            mirrorState.finishInstances();
            return failed?E_FAIL:scalar();
        }
        pair.noteSource(vs,source.declaration,source.mesh);
        // This window contains one indexed range and only VS float writes.
        // On a miss, keep scalar submission until a new window or an explicit
        // handoff. A positive hint still needs both live buffer revisions.
        if(!pair.knownSource()&&autoBump&&!instanceSourceMiss){
            IDirect3DVertexDeclaration9* decl=nullptr;
            if(ext->peekVertexDeclaration(decl)&&decl){
                NorthlightDrawSnapshot::Mesh unused;
                std::shared_ptr<const NorthlightDrawSnapshot::Mesh> resident;
                auto& capture=autoBump->captureSources();
                if(mirrorState.knownIndexedStreamZero(mirrorState.vertexShader,decl)){
                    const auto& stream=mirrorState.streams[0];
                    capture.matchesIndexedSource(pair.pendingSource(draw,vs),decl,stream.buffer,stream.offset,
                                                 stream.stride,mirrorState.indices,draw,&resident);
                }
                if(!resident)capture.read(ext,decl,draw,unused,nullptr,false,&resident,false,true);
                pair.noteSource(vs,decl,resident);
            }
            instanceSourceMiss=!pair.knownSource();
        }
        const auto hr=pair.submit(draw,2,scalar,false,vs);
        if(pair.hasPending()){
            ext->armModelInstances(this,[](void* context,const char* site,unsigned line){
                static_cast<Device*>(context)->flushIndexedPair(site,line);
            },[](void* context,UINT first,const float* values,UINT count){
                return static_cast<Device*>(context)->gameIndexedPair->allowsConstants(first,values,count);
            });
        }else mirrorState.finishInstances();
        if(FAILED(hr)){mirrorState.invalidate();failed=true;}
        return hr;
    }
#endif
    bool indexedPairScope(bool open,bool mixedConstants,bool joinRanges){
#ifdef NORTHLIGHT_M2_RECEIVER
        if(physicalModels){
            if(open){
                if(!NorthlightStream::kDirectReplay||!replayWorkActive||!indexedPairAutomatic||joinRanges||
                   !enabled||applied||failed||worldDebug||!receiverEnabled()||!mirrorState.active()||
                   !mirrorState.gate.exclusive.load(std::memory_order_relaxed))return false;
                instanceSourceMiss=false;
                modelWindow.emplace(mirrorState.gate,MirrorSite::Device);
                gameIndexedPair->setMixedConstants(true);
                gameIndexedPair->verifyInstances=receiverMode==ReceiverMode::Verify;
            }else{
                mirrorState.finishInstances();
                gameIndexedPair->clearSource();
                modelWindow.reset();
            }
            return true;
        }
#endif
        if(open){
            indexedPairGate.emplace(mirrorState.gate,MirrorSite::Device);
            // Material MRT and hybrid normals need each opaque draw. Alpha-tested
            // depth writers use neither path. Only consider them while the replay
            // gate certifies the raster state for the whole constant-only run.
            if(indexedPairAutomatic&&!indexedPairAutoAllowed&&
               (!enabled||applied||failed||worldDebug||!mirrorState.knownAlphaDepthWriter())){
                indexedPairGate.reset();
                return false;
            }
            gameIndexedPair->setMixedConstants(mixedConstants);
            gameIndexedPair->setJoinRanges(joinRanges);
            ext->setIndexedPair(this,[](void* context,const char* site,unsigned line){static_cast<Device*>(context)->flushIndexedPair(site,line);},
                [](void* context,UINT first,const float* values,UINT count){return static_cast<Device*>(context)->gameIndexedPair->allowsConstants(first,values,count);});
        }else{
            flushIndexedPair("windowEnd");gameIndexedPair->clearSource();indexedPairStencilKind=0;
            ext->setIndexedPair(nullptr,nullptr,nullptr);
            indexedPairGate.reset();
        }
        return true;
    }
#ifdef NORTHLIGHT_M2_RECEIVER
    const bool* groupedModelReplay()const{return &physicalModels;}
#endif
    MirrorGate* nativeGate(){return &mirrorState.gate;}
    bool enableIndexedPair(bool& indexedRanges,const bool*& allowed){
        const char* option=std::getenv("NORTHLIGHT_GAME_PALETTE");
        if(!NorthlightBackend::isPackagedDxvk(selectedBackend))return false;
        indexedPairAutomatic=!option||std::strcmp(option,"auto")==0;
        if(!indexedPairAutomatic&&std::strcmp(option,"1")&&std::strcmp(option,"2"))return false;
        indexedRanges=!indexedPairAutomatic&&option[0]=='2';
        if(indexedPairAutomatic&&!dxvkInstanceReplay)allowed=&indexedPairAutoAllowed;
        gameIndexedPair=std::make_unique<NorthlightGameIndexedPair>(real,ext,&NorthlightTrackedBuffers::captureMetadata);
        const char* coverage=std::getenv("NORTHLIGHT_GAME_PALETTE_COVERAGE");
        indexedCoverageEnabled=!indexedRanges&&(!coverage||std::strcmp(coverage,"0"));
        if(indexedCoverageEnabled)gameIndexedPair->setCoveragePainter(this,&Device::paintIndexedCoverage);
        return true;
    }
    bool enableParticlePair(){
        const char* option=std::getenv("NORTHLIGHT_GAME_PARTICLE_PAIRS");
        const char* atlas=std::getenv("NORTHLIGHT_GAME_PARTICLE_ATLAS");
        const char* texturePairs=std::getenv("NORTHLIGHT_GAME_PARTICLE_TEXTURE_PAIRS");
        const bool useTexturePairs=texturePairs&&!std::strcmp(texturePairs,"1");
        const bool useAtlas=useTexturePairs||(atlas&&!std::strcmp(atlas,"1"));
        if((!useAtlas&&(!option||std::strcmp(option,"1")))||!NorthlightBackend::isPackagedDxvk(selectedBackend))return false;
        gameParticlePair=std::make_unique<NorthlightGameParticlePair>(*ext,mirrorState,shaderReads,useAtlas,useTexturePairs);
        return true;
    }
    bool particlePairScope(const NorthlightOrderedParticles::Window* window){
        if(window){
            particlePairGate.emplace(mirrorState.gate,MirrorSite::Device);
            if(!gameParticlePair->arm(*window)){particlePairGate.reset();return false;}
            ext->setIndexedPair(this,[](void* context,const char*,unsigned){static_cast<Device*>(context)->flushParticlePair();},
                [](void* context,UINT first,const float* values,UINT count){return static_cast<Device*>(context)->gameParticlePair->allowsConstants(first,values,count);},
                [](void* context,DWORD stage,IDirect3DBaseTexture9* texture){return static_cast<Device*>(context)->gameParticlePair->allowsTexture(stage,texture);});
            return true;
        }
        flushParticlePair(true);
        ext->setIndexedPair(nullptr,nullptr,nullptr);
        particlePairGate.reset();
        return false;
    }
    void beginIndexedPairDraw(){
        if(indexedPairGate)gameIndexedPair->clearSource();
    }
    std::shared_ptr<const NorthlightDrawSnapshot::Mesh> pendingIndexedSource(const NorthlightDrawSnapshot::Draw& draw,IDirect3DVertexShader9* shader)const{
        return indexedPairGate?gameIndexedPair->pendingSource(draw,shader):nullptr;
    }
    template<class Submit> HRESULT submitIndexedPair(const NorthlightDrawSnapshot::Draw& draw,Submit serial){
        if(particlePairGate){
            const HRESULT hr=gameParticlePair->submit({draw.base,draw.vertices,draw.primitives},
                draw.topology==D3DPT_TRIANGLELIST&&!draw.minimum&&!draw.start&&
                !failed&&!spellQueryN&&!spellQueryUnknown&&mirrorState.active(),serial);
            if(FAILED(hr)){mirrorState.invalidate();failed=true;}
            return hr;
        }
        if(!indexedPairGate)return serial();
        if(spellQueryN||spellQueryUnknown||!mirrorState.active()||!mirrorState.programmableVS||failed){
            flushIndexedPair("drawBypass");return serial();
        }
        const unsigned indexedKind=indexedPairStencilKind;
        indexedPairStencilKind=0;
        if(indexedKind&&!gameIndexedPair->joiningRanges()&&!gameIndexedPair->knownSource()&&autoBump){
            IDirect3DVertexShader9* shader=nullptr;
            IDirect3DVertexDeclaration9* declaration=nullptr;
            if(ext->peekVertexShader(shader)&&shader&&ext->peekVertexDeclaration(declaration)&&declaration){
                NorthlightDrawSnapshot::Mesh unused;
                std::shared_ptr<const NorthlightDrawSnapshot::Mesh> resident;
                autoBump->captureSources().read(ext,declaration,draw,unused,nullptr,false,&resident,false,true);
                gameIndexedPair->noteSource(shader,declaration,resident);
            }
        }
        const HRESULT hr=gameIndexedPair->submit(draw,indexedKind,serial,indexedCoverageDraw);
        if(FAILED(hr)){mirrorState.invalidate();failed=true;}
        return hr;
    }
    HRESULT STDMETHODCALLTYPE DrawPrimitive(D3DPRIMITIVETYPE t,UINT start,UINT count) override { Guard mirrorLock(mirrorState.gate);
        NorthlightAutoDisplacement::Args geometry{{t,0,0,0,start,count,false}};
        bool nativeSky=false,skyCaptured=false;
#if defined(_WIN64) && defined(NORTHLIGHT_WATER)
        if(cooperativeWaterEnabled&&enabled&&t==D3DPT_TRIANGLELIST&&count&&count<=NorthlightTideglass::MaxRainParticles&&
           world&&world->hasContext()&&world->weather().kind==NorthlightWeather::Kind::Rain){
            auto stream=mirrorState.streams[0];
            const bool query=!stream.known||!mirrorState.active();
            if(query){
                stream.buffer=nullptr;
                stream.known=SUCCEEDED(ext->GetStreamSource(0,&stream.buffer,&stream.offset,&stream.stride));
            }
            if(stream.known&&stream.buffer&&stream.stride==sizeof(NorthlightTideglass::RainVertex)){
                const uint64_t offset=stream.offset+uint64_t(start)*stream.stride;
                float age[4]{};
                if(offset<=UINT_MAX&&SUCCEEDED(ext->GetVertexShaderConstantF(6,age,1))){
                    if(waterInputs.observe(stream.buffer,UINT(offset),count,age[0],world->tideglassMap()))
                        reportTideglassFeature(256,"native rain packet captured");
                }
            }
            if(query)drop(stream.buffer);
        }
#endif
        auto raw=[&]{return ext->DrawPrimitive(t,start,count);};
        auto draw=[&]{return submitGameDraw(count,nativeSky,&skyCaptured,raw);};
        if(enabled||uiDrawDiagnostic.left)spellArgs=NorthlightSpellLayer::DrawArgs::primitive(t,start,count);
        return drawHook(t,count,[&](IDirect3DVertexShader9* vs){captureGameDraw<NorthlightWaterRenderer::NoUserPointer>(vs,geometry,raw,draw);},draw,&nativeSky,&skyCaptured,&geometry);}
    void checkCameraDepthOrder(){
        if(earlyCrowd.hasQueries()){
            DWORD write,func;
            if(!mirrorState.active()||!readDrawRenderState(D3DRS_ZWRITEENABLE,write)||
               (write&&(!readDrawRenderState(D3DRS_ZFUNC,func)||
                 (func!=D3DCMP_LESS&&func!=D3DCMP_LESSEQUAL&&func!=D3DCMP_EQUAL&&func!=D3DCMP_NEVER))))
                earlyCrowd.invalidate();
        }
    }
    struct CameraEntry:NorthlightEarlyCrowdProbe::Sample {
        bool hidden=false;
        std::optional<HRESULT> result;
    };
    CameraEntry checkCameraDraw(D3DPRIMITIVETYPE t,INT base,UINT min,UINT vertices,UINT start,UINT count){
        CameraEntry early;
        if(earlyCrowd.take(frame)&&(earlyCrowd.full()||diagnostics())&&
           (earlyCrowd.automatic()||(sizeof(void*)==4&&selectedBackend==NorthlightBackend::Kind::Native))&&
           !applied&&!failed&&enabled&&world&&autoBump&&!hdr.active&&!spellQueryN&&!spellQueryUnknown&&
           mirrorState.active()&&worldDepth&&mirrorState.vertexShaderKnown&&mirrorState.vertexShader&&classifyVs(mirrorState.vertexShader).skinned&&
           (drawRenderState(D3DRS_COLORWRITEENABLE)&7)&&drawRenderState(D3DRS_ZENABLE)==D3DZB_TRUE&&
           earlyCrowd.eligible()&&!indexedPairGate&&!particlePairGate&&!worldDebug&&!debugMode&&
           !NorthlightStream::memoryPressure.load(std::memory_order_relaxed)&&
           worldDepthBound()&&!earlyCrowd.begin(real,frame,early,[&]{return knownWorldViewport();})){failed=true;early.result=E_FAIL;return early;}
        if(early.beforeCapture&&t==D3DPT_TRIANGLELIST&&cameraPixelDepthKnown()&&
           !(earlyCrowd.full()&&spellOn&&spell.armed()&&!drawRenderState(D3DRS_ZWRITEENABLE))&&
#ifdef NORTHLIGHT_WATER
           !(cooperativeWater.sceneryPoses&&cooperativeWater.sceneryPoses->waiting)&&
#endif
           autoBump->crowdCameraOnly()&&
           !menuScene&&projectionValid&&world->hasContext()&&!rainMrtBound&&!nameRun&&
           !shadowSwapOriginal&&!blobOriginal&&(!water||!water->isMrtBound())&&
           NorthlightDrawPreparation::readHeldWorldState(ext,mirrorState,projectionValid,worldMinDepth,worldMaxDepth).inWorld){
            auto* vs=mirrorState.vertexShader;
            NorthlightAutoDisplacement::CaptureSource reuse;
            NorthlightDrawSnapshot::Draw draw{t,base,min,vertices,start,count,true};
            earlyCrowd.observe(real,*world,early,0,vs,autoBump->captureSources(),draw,&reuse,mirrorState);
            early.hidden=earlyCrowd.full()&&earlyCrowd.reject(early,[&](auto key,DWORD& v){return readDrawRenderState(key,v);});
            if(early.hidden&&earlyCrowd.culling()){
                // Visibility from the camera says nothing about light-space
                // casters or equipment emitters. Keep their source draw.
                ++drawCalls;
                const auto before=world->crowdCaptureCount();
                const auto& tag=classifyVs(vs);
                observeNativeShadow(vs,tag);
                observeNativeLocalLights(vs,tag);
                if(world->equipmentLightsOn())world->captureEquipmentLights(vs,worldDepth);
                world->capture(t,base,min,vertices,start,count,true,vs,frame%120==0,NorthlightRenderThreadProbe::sampleFrame(frame),
                               nullptr,&reuse.mesh,reuse.declaration,&reuse.pose);
                const bool retained=world->crowdCaptureCount()>before;
                earlyCrowd.noteSkip(retained,retained&&world->crowdPoseAccepted());
                early.result=D3D_OK;
            }
        }
        return early;
    }
    template<class Capture> void learnCameraBounds(const CameraEntry& early,IDirect3DVertexShader9* vs,
            const NorthlightDrawSnapshot::Draw& draw,Capture capture){
        if(!early.active()||early.beforeCapture){capture();return;}
        const auto prior=world->crowdCaptureCount();
        capture();
        earlyCrowd.observe(real,*world,early,prior,vs,autoBump->captureSources(),draw,
            static_cast<NorthlightAutoDisplacement::CaptureSource*>(nullptr),mirrorState);
    }
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE t,INT base,UINT min,UINT vertices,UINT start,UINT count) override { Guard mirrorLock(mirrorState.gate);
#ifdef NORTHLIGHT_PROFILE_BUILD
        const bool probeCrowd=crowdVisibility.take(frame)&&diagnostics()&&!applied&&!spellQueryN&&!spellQueryUnknown&&
            mirrorState.vertexShaderKnown&&mirrorState.vertexShader&&classifyVs(mirrorState.vertexShader).skinned&&
            (drawRenderState(D3DRS_COLORWRITEENABLE)&7)&&drawRenderState(D3DRS_ZENABLE);
        const unsigned crowdKind=!probeCrowd?0:!drawRenderState(D3DRS_ZWRITEENABLE)||drawRenderState(D3DRS_ALPHABLENDENABLE)?2:
            drawRenderState(D3DRS_ALPHATESTENABLE)?1:0;
#endif
        const auto early=checkCameraDraw(t,base,min,vertices,start,count);
        if(early.result)return *early.result;
        std::optional<HybridNormalDraw> hybrid;
        if(modelNormals&&modelNormals->hybridRequested()&&t==D3DPT_TRIANGLELIST&&!indexedPairGate&&!particlePairGate&&!worldDebug)
            hybrid.emplace();
        struct RestoreHybridDraw {HybridNormalDraw*& slot;HybridNormalDraw* previous;~RestoreHybridDraw(){slot=previous;}} restoreHybrid{hybridNormalDraw,hybridNormalDraw};
        hybridNormalDraw=hybrid?&*hybrid:nullptr;
#ifdef NORTHLIGHT_M2_RECEIVER
        NorthlightM2Receiver::Plan receiver;
        receiver.stats=&receiverStats;
        receiver.warmInputs=warmInputsEnabled();
        // The DXVK HDR host renders the ordinary world to its SDR legacy back
        // buffer before the effects boundary. Keep overlays and HDR UI out.
        IDirect3DSurface9* modelTarget=nullptr;
        const bool prepare=hybrid&&receiverEnabled()&&modelNormalsNeeded&&
            mirrorState.active()&&mirrorState.vertexShaderKnown&&mirrorState.vertexShader&&
            receiverShader(mirrorState.vertexShader)&&
            (!hdr.active||(hdr.dxvk&&hdr.stream&&!hdrUiPhase&&!applied&&hdrLegacyBack&&
                hdr.logical.MultiSampleType==D3DMULTISAMPLE_NONE&&
                ext->peekRenderTarget(0,modelTarget)&&modelTarget==hdrWorldBack()));
        NorthlightM2Receiver::Scope receiverScope(mirrorState.m2Receiver,prepare?&receiver:nullptr);
#endif
#ifdef NORTHLIGHT_PROFILE_BUILD
        NorthlightStream::ReplayFrameProfile::IndexedDraw* timing=nullptr;
        if(auto* row=NorthlightMrtRuns::active){
            const auto vi=vsHashes.find(mirrorState.vertexShader);
            const auto pi=psHashes.find(mirrorState.pixelShader);
            if(vi!=vsHashes.end())row->vs=vi->second;
            if(pi!=psHashes.end())row->ps=pi->second;
        }
        if(auto* profile=NorthlightStream::sampledIndexedReplay){
            const auto& shader=classifyVs(mirrorState.vertexShader);
            timing=&profile->indexed[shader.terrain?8:shader.wmo?9:shader.family];
            ++timing->calls;timing->primitives+=count;
        }
        const auto drawStart=timing?NorthlightStream::nowNs():0;
#endif
#ifdef NORTHLIGHT_WATER
        if(t==D3DPT_TRIANGLELIST&&world&&cooperativeWater.sceneryPoses&&cooperativeWater.sceneryPoses->waiting)
            extensionWork("Tideglass scenery pose",[&]{world->observeWaterPose(*cooperativeWater.sceneryPoses,base,min,vertices,count);});
#endif
        NorthlightAutoDisplacement::Args geometry{{t,base,min,vertices,start,count,true}};
        bool nativeSky=false,skyCaptured=false;
        beginIndexedPairDraw();
        bool scalarIndexed=false;
        auto serial=[&]{
#ifdef NORTHLIGHT_M2_RECEIVER
            if(receiver.materialTarget)receiver.check(real);
#endif
            if(hybrid)hybrid->submitted=true;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            if(hybrid&&hybrid->packet.proposed)++hybrid->packet.submissions;
#endif
            auto submit=[&]{
#ifdef NORTHLIGHT_M2_RECEIVER
                // Both paths have already proved the installed shader pair,
                // outputs and lights. Only skinned draws may enter the palette.
                if(receiver.resident||(hybrid&&hybrid->resident)){
                    auto scalar=[&]{return ext->retainedNormalDraw(t,base,min,vertices,start,count);};
                    if(modelWindow&&hybrid){
                        if(receiver.resident||prepare)
                            return submitModelInstances(geometry.draw,hybrid->handoff,!receiver.resident,scalar);
                        mirrorState.finishInstances();
                        if(failed)return E_FAIL;
                    }
                    return scalar();
                }
#else
                if(hybrid&&hybrid->resident)return ext->retainedNormalDraw(t,base,min,vertices,start,count);
#endif
                return ext->DrawIndexedPrimitive(t,base,min,vertices,start,count);
            };
#ifdef NORTHLIGHT_PROFILE_BUILD
            auto physical=[&]{
                if(early.active()&&!earlyCrowd.full())return earlyCrowd.verify(real,early,worldDepthBound(),submit);
                auto repeat=[&]{return real->DrawIndexedPrimitive(t,base,min,vertices,start,count);};
                return probeCrowd&&crowdVisibility.take(frame)?crowdVisibility.submit(real,frame,count,crowdKind,
                    hybrid&&hybrid->handoff.pose.bounds.valid,submit,repeat):submit();
            };
            auto measured=[&]{return materialProfile?materialProfile->measureIndexedSubmit(vertices,start,physical):physical();};
            if(timing){
                const auto submitStart=NorthlightStream::nowNs();
                const auto result=measured();
                timing->submitNs+=NorthlightStream::nowNs()-submitStart;++timing->submits;
                return result;
            }
            return measured();
#else
            return submit();
#endif
        };
        auto coveredSerial=[&]{
            if(!indexedCoverageDraw)return serial();
            flushIndexedPair("coverageScalar");
            ext->observeIndexedStencil(D3DRS_STENCILREF);
            return paintIndexedCoverage(this,&serial,[](void* data){return (*static_cast<decltype(serial)*>(data))();});
        };
        auto raw=[&]{return scalarIndexed?coveredSerial():submitIndexedPair(geometry.draw,coveredSerial);};
        auto draw=[&]{return submitGameDraw(count,nativeSky,&skyCaptured,raw,&geometry.draw);};
        if(enabled||uiDrawDiagnostic.left)spellArgs=NorthlightSpellLayer::DrawArgs::indexed(t,base,min,vertices,start,count);
#ifdef NORTHLIGHT_PROFILE_BUILD
        // A logical call may take a fused path or run several physical draws.
        // Audit the entire region that the camera shortcut would bypass.
        auto original=[&]{
        bool spellDeferred=false;
#endif
        const auto result=drawHook(t,count,[&](IDirect3DVertexShader9* vs){
            learnCameraBounds(early,vs,geometry.draw,[&]{
                captureGameDraw<NorthlightWaterRenderer::NoUserPointer>(vs,geometry,raw,draw,&scalarIndexed);
            });
        },draw,&nativeSky,&skyCaptured,&geometry
#ifdef NORTHLIGHT_PROFILE_BUILD
        ,&spellDeferred
#endif
        );
#ifdef NORTHLIGHT_PROFILE_BUILD
        if(spellDeferred&&early.active())earlyCrowd.deferredSpell(early);
#endif
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        if(hybrid&&hybrid->packet.proposed)modelPackets.finish(hybrid->packet,SUCCEEDED(result)&&!failed&&!nativeSky&&!skyCaptured);
#endif
        if(hybrid&&hybrid->submitted&&hybrid->shader.p&&!hybrid->written&&SUCCEEDED(result)&&!failed){
            extensionWork("normal fallback",[&]{
                CpuScope captureCost(sampledDrawTimers()?&cpuCapture:nullptr),prepCost(sampledDrawTimers()?&cpuPrep:nullptr);
                captureModelNormals(hybrid->shader.p,raw,false,geometry,&hybrid->handoff);
            });
        }
#ifdef NORTHLIGHT_PROFILE_BUILD
        return result;
        };
        const auto result=early.hidden?earlyCrowd.audit(real,early,worldDepthBound(),original):original();
        if(timing)timing->ns+=NorthlightStream::nowNs()-drawStart;
#endif
        return result;}
    HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE t,UINT count,const void* data,UINT stride) override { Guard mirrorLock(mirrorState.gate);
        NorthlightAutoDisplacement::Args geometry{{t,0,0,0,0,count,false},nullptr,D3DFMT_UNKNOWN,data,stride};
        bool nativeSky=false,skyCaptured=false;
        auto raw=[&]{return ext->DrawPrimitiveUP(t,count,data,stride);};
        auto draw=[&]{return submitGameDraw(count,nativeSky,&skyCaptured,raw);};
        if(enabled||uiDrawDiagnostic.left)spellArgs=NorthlightSpellLayer::DrawArgs::primitiveUP(t,count,data,stride);
        return drawHook(t,count,[&](IDirect3DVertexShader9* vs){captureGameDraw<NorthlightWaterRenderer::UserVertices>(vs,geometry,raw,draw);},draw,&nativeSky,&skyCaptured,&geometry);}
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE t,UINT min,UINT vertices,UINT count,const void* indices,D3DFORMAT fmt,const void* data,UINT stride) override { Guard mirrorLock(mirrorState.gate);
        NorthlightAutoDisplacement::Args geometry{{t,0,min,vertices,0,count,true},indices,fmt,data,stride};
        bool nativeSky=false,skyCaptured=false;
        auto raw=[&]{return ext->DrawIndexedPrimitiveUP(t,min,vertices,count,indices,fmt,data,stride);};
        auto draw=[&]{return submitGameDraw(count,nativeSky,&skyCaptured,raw);};
        if(enabled||uiDrawDiagnostic.left)spellArgs=NorthlightSpellLayer::DrawArgs::indexedUP(t,min,vertices,count,indices,fmt,data,stride);
        return drawHook(t,count,[&](IDirect3DVertexShader9* vs){captureGameDraw<NorthlightWaterRenderer::UserVerticesAndIndices>(vs,geometry,raw,draw);},draw,&nativeSky,&skyCaptured,&geometry);}
};

static bool hdrGamePresentation(IDirect3DDevice9* owner,D3DPRESENT_PARAMETERS* out){return static_cast<Device*>(owner)->gamePresentation(out);}
static bool hdrGameBackBuffer(IDirect3DDevice9* owner,unsigned index,IDirect3DSurface9** out){return static_cast<Device*>(owner)->gameBackBuffer(index,out);}
static void finishDeviceFrame(IDirect3DDevice9* owner,bool implicitChain) {
    static_cast<Device*>(owner)->finishFrame(implicitChain);
    if(!NorthlightStream::streamActive.load(std::memory_order_relaxed)){
        NorthlightNativeShadowControl::producerPresent();
        if(implicitChain)NorthlightNativeViewDistance::producerPresent();
    }
}
static void presentedDeviceFrame(IDirect3DDevice9* owner,const PresentTicks& ticks) {static_cast<Device*>(owner)->presented(ticks);}
static void windowPresentedDeviceFrame(IDirect3DDevice9* owner,HWND window,HRESULT status,bool primary){static_cast<Device*>(owner)->windowPresented(window,status,primary);}
static bool hdrPresentDeviceFrame(IDirect3DDevice9* owner,const RECT* src,const RECT* dst,HWND window,const RGNDATA* dirty,DWORD flags,HRESULT* result){return static_cast<Device*>(owner)->presentHdr(src,dst,window,dirty,flags,result);}

static const char* tclCallerModule(void* address){
    static thread_local char text[300];
    HMODULE module=nullptr;
    if(!address||!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    static_cast<LPCWSTR>(address),&module)){
        std::snprintf(text,sizeof text,"(no module)+0x%llx",(unsigned long long)reinterpret_cast<std::uintptr_t>(address));
        return text;
    }
    wchar_t path[MAX_PATH]={};
    const DWORD length=GetModuleFileNameW(module,path,MAX_PATH);
    const wchar_t* base=path;
    for(const wchar_t* c=path;*c;++c)if(*c==L'\\'||*c==L'/')base=c+1;
    std::snprintf(text,sizeof text,"%ls+0x%llx",length?base:L"(unknown)",
                  (unsigned long long)(reinterpret_cast<std::uintptr_t>(address)-reinterpret_cast<std::uintptr_t>(module)));
    return text;
}
class Factory final : public ForwardIDirect3D9 {
    LONG refs=1;
public:
#ifdef NORTHLIGHT_PRIVATE_HOST
    std::unique_ptr<NorthlightPrivateD3D9Host> privateHost;
#endif
#ifdef NORTHLIGHT_NATIVE_GX
    bool exFactory=false;
#endif
    explicit Factory(IDirect3D9* p):ForwardIDirect3D9(p){}
    ~Factory(){real->Release();}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDirect3D9)){*out=this;AddRef();return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{auto n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    // 0.3.192 (CS): wraps the Device in the command stream; on any failure the game keeps the Device directly (the worker core
    // budgets were read with the stream flag set, a harmless one core less).
    IDirect3DDevice9* startStream(IDirect3DDevice9* device,D3DPRESENT_PARAMETERS* pp,unsigned framesAhead,unsigned frameSkip,bool occlusionLocal
#ifndef NORTHLIGHT_REPLAY_STAND
        ,const std::shared_ptr<NorthlightNativeCapture::Session>& nativeCapture,const char* captureReason
#endif
    ){
        Device* target=static_cast<Device*>(device);const char* reason="unknown";
        NorthlightStream::StreamDevice::Options options;
#if defined(_WIN32) && !defined(_WIN64)
        options.legacyTarget=target->legacyTarget;
#endif
#ifdef NORTHLIGHT_NATIVE_GX
        options.exFactory=exFactory;
#endif
        options.creatorLifecycle=selectedBackend==NorthlightBackend::Kind::Native;
#ifdef NORTHLIGHT_WATER
        options.beforeCreatorReset=[target]{target->beforeCreatorReset();};
        options.afterCreatorReset=[target](HRESULT hr){target->afterCreatorReset(hr);};
        options.beforeCreatorRelease=[target]{target->beforeCreatorRelease();};
#endif
#ifndef NORTHLIGHT_REPLAY_STAND
        if(options.creatorLifecycle)options.prepareVertexReuse=&NorthlightTrackedBuffers::prepareVertexBacking;
        if(NorthlightBackend::supportsStreamedDraws(selectedBackend)&&!useWineVirtualMemoryBias())
            options.packetGate=target->nativeGate();
#ifndef _WIN64
        options.quadUploads=options.creatorLifecycle&&!useWineVirtualMemoryBias();
        options.allowDrawPackets=NorthlightEngine::accelerated()&&NorthlightBackend::isPackagedDxvk(selectedBackend);
        if(NorthlightBackend::isPackagedDxvk(selectedBackend))options.allowSurfaceLock=[](std::uint64_t bytes){
            // Mapping and committing the write on UnlockRect can both need
            // staging memory. A single aligned probe can fit into the last
            // free hole while leaving too little room for the second step.
            static thread_local NorthlightMemoryAdmission::Probe probe;
            const auto result=NorthlightReadbackBudget::check(bytes,[](auto budget,bool* exact){
                return NorthlightMemoryAdmission::processSample(probe,budget,exact);
            });
            if(result.allowed&&NorthlightMemoryAdmission::canReserve(NorthlightReadbackBudget::surfaceLockBytes(bytes)))return true;
            static std::atomic<unsigned> warnings{0};
            if(warnings.fetch_add(1,std::memory_order_relaxed)<4)
                logf("CSTREAM surface lock refused bytes=%llu reason=address-space availableMiB=%llu largestMiB=%llu exact=%u",
                     (unsigned long long)bytes,(unsigned long long)(result.memory.available>>20),
                     (unsigned long long)(result.memory.largest>>20),unsigned(result.exact));
            return false;
        };
        // This is a one-time spare allocation, never a probe in the draw loop.
        // Leave the x86 process reserve plus space for driver-side staging.
        options.canReserveVertex=[](UINT bytes){
            MEMORYSTATUSEX status{};status.dwLength=sizeof status;
            return GlobalMemoryStatusEx(&status)&&NorthlightGeometryMemory::corrected(status.ullAvailVirtual)>=
                NorthlightGeometryMemory::ProcessReserve+2ull*bytes;
        };
#endif
#endif
        options.framesAhead=framesAhead;options.budget=NorthlightStream::budgetForFramesAhead(framesAhead); /* 0.3.200 (pipeline): StreamFramesAhead, read with CommandStream; the queue budget grows with it (bounded) */
        options.frameSkip=frameSkip; /* 0.3.200 (frame skip): StreamFrameSkip, read with CommandStream */
        options.occlusionLocal=occlusionLocal; /* StreamOcclusionLocal, read with CommandStream */
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
#ifdef NORTHLIGHT_NATIVE_GX
        options.capture=&NorthlightStream::capture;
#else
        options.capture=[](NorthlightStream::GameSnapshot& s,NorthlightStream::Trigger trigger,std::uint64_t ordinal){
            return NorthlightStream::capture(s,trigger,ordinal,[](NorthlightStream::GameSnapshot& snapshot){
                NorthlightNativeShadowControl::sampleRendererFrame(&snapshot,true);
            });
        };
#endif
#ifdef NORTHLIGHT_WATER
        options.captureWater64=[target]{return target->captureTideglass64();};
#endif
#else
        options.capture=&NorthlightStream::capture;
#ifdef NORTHLIGHT_X86_SNAPSHOT_COPY
        // Both Win32 routes observe the same game addresses on the producer.
        // Validate page hints again for every snapshot, never reuse camera data.
        if((options.creatorLifecycle||NorthlightBackend::isPackagedDxvk(selectedBackend))&&
           !useWineVirtualMemoryBias())options.capture=[](NorthlightStream::GameSnapshot& s,NorthlightStream::Trigger trigger,std::uint64_t ordinal){
            static thread_local NorthlightClientSnapshot::PageHints worldPages,scenePages;
            NorthlightClientSnapshot::Scope scope(trigger==NorthlightStream::Trigger::World?&worldPages:&scenePages);
            return NorthlightStream::capture(s,trigger,ordinal);
        };
#endif
#endif
#if defined(NORTHLIGHT_WATER) && !defined(_WIN64)
        options.captureWater=[target](const D3DVIEWPORT9& viewport){return target->captureNativeWater(viewport,true);};
#endif
#if !defined(NORTHLIGHT_REPLAY_STAND) && !defined(_WIN64)
        if(NorthlightDiagnostics::enabled()){
            const auto& range=NorthlightStream::codeRange();
            logf("CSTREAM snapshot code-bypass lo=%p hi=%p cameraGlobal=%u mapGlobal=%u skyGlobal=%u weatherGlobal=%u sections=%u shadowGlobal=%u",
                reinterpret_cast<void*>(range.lo),reinterpret_cast<void*>(range.hi),unsigned(range.contains(0xb7436c)),
                unsigned(range.contains(0xce06d0)),unsigned(range.contains(0xd38b00)),unsigned(range.contains(0xcd7544)),range.count,unsigned(range.contains(NorthlightNativeShadowControl::Quality,4)));
        }
#endif
        options.threadStart=[target]{target->adoptOwnerThread();};
#ifndef NORTHLIGHT_REPLAY_STAND
        if(captureReason){
            target->setNativeCaptureDiagnostic(true);
            logf("NATIVE capture active=%u diagnostic=1 fpsEligible=0 traceJoinValidated=0 reason=%s",unsigned(bool(nativeCapture)),captureReason);
        }
        if(nativeCapture){
            target->startQaScene();
            options.snapshotSink=nativeCapture->sink();
            options.snapshotCompleted=&NorthlightStream::NativeSnapshotCapture::completed;
            options.snapshotObserved=&NorthlightStream::NativeSnapshotCapture::observed;
#ifdef NORTHLIGHT_LIVE_QA
            if(nativeCapture->rolling()){
                options.snapshotSink=nativeCapture.get();
                options.snapshotCompleted=nullptr;
                options.snapshotObserved=&NorthlightNativeCapture::Session::collect;
            }
#endif
            // Retained through worker teardown and the failure-owner restore.
            options.threadStart=[target,nativeCapture]{target->adoptOwnerThread();};
        }
#endif
        options.log=[](const char* line){logf("%s",line);};
        options.queryCaller=[](std::uint64_t frame,void* query,void* caller){
            if(!NorthlightDiagnostics::enabled())return;
            logf("CSTREAM EVENT caller=%s frame=%llu query=%p",tclCallerModule(caller),static_cast<unsigned long long>(frame),query);
            logClientLatency(frame,"event-wait");
        };
        options.diagnostics=&NorthlightDiagnostics::enabled;
        options.idleProfiling=&NorthlightRenderThreadProbe::profiling;
        options.readBackLock=&NorthlightUpload::readBackLock;
        options.callerModule=&tclCallerModule; /* 0.3.204 (task 21): who calls TestCooperativeLevel (CSTREAM line, Diagnostics only) */
        options.extension=target->extensionDevice();options.rawOf=[target](IUnknown* exposed,unsigned kind){return target->rawOfExposed(exposed,NorthlightStream::Kind(kind));};
#ifdef NORTHLIGHT_M2_RECEIVER
        options.groupModels=target->groupedModelReplay();
#endif
        if(target->enableIndexedPair(options.indexedRanges,options.indexedPairAllowed))
            options.indexedPair=[target](bool open,bool mixedConstants,bool joinRanges){return target->indexedPairScope(open,mixedConstants,joinRanges);};
        if(target->enableParticlePair())options.particlePair=[target](const NorthlightOrderedParticles::Window* window){return target->particlePairScope(window);};
        NorthlightStream::StreamDevice* stream=nullptr;
        const bool exclusiveOwner=target->setExclusiveOwner(true); /* before the replay thread exists: its calls take the cheap owner entry; a foreign call stays safe */
        try{stream=NorthlightStream::StreamDevice::make(device,this,pp,std::move(options),&reason);}catch(...){reason="exception";}
        if(!stream){target->setExclusiveOwner(false);target->adoptOwnerThread(); /* the gate owner is this thread again (a replay thread that ran has been joined) */
#ifdef NORTHLIGHT_REPLAY_STAND
            if(auto* context=NorthlightStream::StandInputs::currentContext())context->reject();
#endif
            logf("CSTREAM disabled reason=%s",reason);return device;}
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
        if(selectedBackend==NorthlightBackend::Kind::Native)target->startBufferedLog();
#endif
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        // The large shared L3 also helps the packaged DXVK stream when the
        // engine workers and the replay thread exchange dense model data.
#ifdef _WIN64
        // EngineMode controls only the original 32-bit client.
        const bool cacheEnabled=true,preferReplay=NorthlightBackend::isPackagedDxvk(selectedBackend);
        const bool reportPlacement=NorthlightDiagnostics::enabled();
#else
        const bool cacheEnabled=NorthlightEngine::enabled();
        const bool preferReplay=NorthlightEngine::accelerated()&&NorthlightBackend::isPackagedDxvk(selectedBackend);
        const bool reportPlacement=NorthlightDiagnostics::enabled()||NorthlightEngine::accelerated();
#endif
        if(cacheEnabled&&(selectedBackend==NorthlightBackend::Kind::Native||preferReplay)&&!useWineVirtualMemoryBias()){
            const auto mask=target->cachePlacement.start(NorthlightStream::gameTid.load(),NorthlightStream::replayTid.load(),preferReplay);
            if(mask&&reportPlacement)
                logf("CSTREAM preferred L3 mask=0x%llx scope=process-default laneMask=0x%llx",
                     static_cast<unsigned long long>(mask),static_cast<unsigned long long>(target->cachePlacement.laneMask()));
        }
#endif
        target->streamStats=&stream->streamCore().q.stats; /* task 45: read-only (relaxed loads) by the CPU budget */
        target->limitGpuLatency=stream->framesAhead()>=2; /* 0.3.200 (pipeline): see Device::limitGpuLatency */
        logf("CSTREAM active gameTid=%lu replayTid=%lu exclusiveGate=%d framesAhead=%u frameSkip=%u occlusionLocal=%d budgetMiB=%u gpuLatencyLimit=%d",NorthlightStream::gameTid.load(),NorthlightStream::replayTid.load(),int(exclusiveOwner),stream->framesAhead(),frameSkip,int(occlusionLocal),unsigned(NorthlightStream::budgetForFramesAhead(framesAhead)>>20),int(target->limitGpuLatency));
        return stream;
    }
    HRESULT STDMETHODCALLTYPE CreateDevice(UINT adapter,D3DDEVTYPE type,HWND window,DWORD flags,D3DPRESENT_PARAMETERS* pp,IDirect3DDevice9** out) override {
#ifdef NORTHLIGHT_REPLAY_STAND
        if(!NorthlightStandApi::beforeApi()){
            if(out)*out=nullptr;
            if(NorthlightStandApi::state().inputs)NorthlightStandApi::state().inputs->reject();
            logf("NORTHLIGHT STAND REPLAY BUILD: device creation requires the admitted import owner; refused");
            return D3DERR_INVALIDCALL;
        }
#endif
        NorthlightHdr::Presentation presentation;presentation.settings=NorthlightHdr::Settings::load(rootPath);
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
        presentation.nativeOutput=selectedBackend==NorthlightBackend::Kind::Native&&
            pp&&pp->Windowed&&pp->MultiSampleType==D3DMULTISAMPLE_NONE;
#endif
        bool directDepth=presentation.nativeOutput&&presentation.settings.requested;
        if(selectedBackend!=NorthlightBackend::Kind::Legacy){
            D3DADAPTER_IDENTIFIER9 id={};
            real->GetAdapterIdentifier(adapter,0,&id);
            const auto caps=NorthlightBackend::queryNativeDeviceCaps(real,adapter,type);
            logf("Backend capabilities: adapter=%u GPU=%s vendor=%04lx device=%04lx INTZ=%d RESZ=%d floatRT=%d SM3=%d MSAA=%u",adapter,id.Description,id.VendorId,id.DeviceId,caps.intz,caps.resz,caps.floatRT,caps.sm3,pp?unsigned(pp->MultiSampleType):0);
            // Single-sample native D3D9 can bind INTZ directly in SDR.
            const bool nativeIntz=selectedBackend==NorthlightBackend::Kind::Native&&
                caps.intz&&!caps.resz&&pp&&pp->EnableAutoDepthStencil&&
                pp->MultiSampleType==D3DMULTISAMPLE_NONE;
            directDepth=directDepth||nativeIntz;
            if(!caps.supported()&&!(directDepth&&caps.floatRT&&caps.sm3)){
#ifdef _WIN64
                const HRESULT hr=real->CreateDevice(adapter,type,window,flags,pp,out);
                logf("X64 D3D9 passthrough: required effect capabilities unavailable, CreateDevice HRESULT=0x%08lx",(unsigned long)hr);
                return hr;
#else
                if(out)*out=nullptr;
                logf("UNSUPPORTED BACKEND: required depth/shader/target features missing; no quality-reducing fallback");
#ifndef NORTHLIGHT_REPLAY_STAND
                MessageBoxW(window,L"This graphics driver does not expose the features required by the mod (INTZ, RESZ, SM3, floating-point targets). See northlight-renderer.log. Try the other backend or a supported physical GPU. Virtual GPUs may lack these features.",L"Northlight renderer: unsupported driver",MB_OK|MB_ICONERROR);
#endif
                return D3DERR_NOTAVAILABLE;
#endif
            }
        }
        unsigned framesAhead=1,frameSkip=0;bool nameMaskWanted=false,occlusionLocal=false,contactAOWanted=false;
        const bool streamRequested=NorthlightStream::commandStreamRequested(rootPath,&framesAhead,&frameSkip,&nameMaskWanted,&occlusionLocal,&contactAOWanted);
        presentation.dxvk=NorthlightBackend::isPackagedDxvk(selectedBackend);
        const bool stream=streamRequested&&(presentation.dxvk||selectedBackend==NorthlightBackend::Kind::Native||sizeof(void*)==4);
        if(streamRequested&&!stream)logf("CSTREAM disabled reason=unsupported-backend");
        upgradeAutoDepth(real,adapter,type,pp,nameMaskWanted||contactAOWanted,"CreateDevice"); // Shared 24-bit depth + reserved stencil; no added bytes over D24X8.
#ifdef NORTHLIGHT_REPLAY_STAND
        if(stream)logf("REPLAY COPY policy legacy=%u",unsigned(NorthlightReplayCopies::legacyPartialFills()));
#endif
        if(stream)flags|=D3DCREATE_MULTITHREADED; /* The window thread can enter D3D9 while replay submits commands. */
        presentation.stream=stream;
#if !defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
        if(stream&&presentation.dxvk&&NorthlightStream::dxvk311EventPayload.load(std::memory_order_relaxed)&&
           !GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"wine_get_version")){
            // DXVK EVENT can wait behind a competing graphics context after encoding.
            // Request the WDDM priority class for this client process before creating the device.
            enum GpuPriority : int {GpuNormal=2,GpuHigh=4};
            using GetGpuPriority=LONG (WINAPI*)(HANDLE,GpuPriority*);
            using SetGpuPriority=LONG (WINAPI*)(HANDLE,GpuPriority);
            const auto gdi=GetModuleHandleW(L"gdi32.dll");
            const auto get=gdi?reinterpret_cast<GetGpuPriority>(GetProcAddress(gdi,"D3DKMTGetProcessSchedulingPriorityClass")):nullptr;
            const auto set=gdi?reinterpret_cast<SetGpuPriority>(GetProcAddress(gdi,"D3DKMTSetProcessSchedulingPriorityClass")):nullptr;
            const HANDLE process=GetCurrentProcess();
            GpuPriority previous{};
            if(get&&set&&get(process,&previous)==0&&previous==GpuNormal){
                const LONG status=set(process,GpuHigh);
                GpuPriority current=previous;
                const LONG observed=get(process,&current);
                logf("DXVK x86 GPU priority previous=%d current=%d set=0x%08lx read=0x%08lx",int(previous),int(current),(unsigned long)status,(unsigned long)observed);
            }
        }
#endif
        if(presentation.supportsSubmission()&&presentation.dxvk)presentation.formatsPrepared=NorthlightHdr::unlockFormats(real);
        memmapProcess("pre-create",InterlockedCompareExchange(&deviceSerial,0,0)+1); /* task 42 (MEMMAP): what the backend's CreateDevice (and our Device) add shows in the create diff */
        HRESULT hr=
#ifdef NORTHLIGHT_PRIVATE_HOST
            privateHost?privateHost->create(adapter,type,flags,pp,out):
#endif
            real->CreateDevice(adapter,type,window,flags,pp,out);
        logf("CreateDevice HRESULT=0x%08lx flags=0x%lx",(unsigned long)hr,(unsigned long)flags);
        if(SUCCEEDED(hr)&&pp)presentation.logical=*pp;
#ifndef NORTHLIGHT_REPLAY_STAND
        // Install before Device/WorldRenderer constructors can latch a client signature.
        const char* captureReason=nullptr;
#ifdef _WIN64
        const std::shared_ptr<NorthlightNativeCapture::Session> nativeCapture;
#else
        std::shared_ptr<NorthlightNativeCapture::Session> nativeCapture;
        if(SUCCEEDED(hr)&&out&&*out&&stream){
#ifdef NORTHLIGHT_LIVE_QA
            nativeCapture=NorthlightNativeCapture::Session::fromEnvironment(selfModule,captureReason,NorthlightLiveQa::helper,NorthlightLiveQa::run);
            if(NorthlightLiveQa::helper)NorthlightLiveQa::session=nativeCapture;
#else
            nativeCapture=NorthlightNativeCapture::Session::fromEnvironment(selfModule,captureReason);
#endif
        }
#endif
#endif
        // Device construction reads the worker budget and may wrap buffers.
        struct StreamSetup {
            bool pending;
            bool previousActive=false,previousCopies=false;
            explicit StreamSetup(bool requested):pending(requested){
                if(pending){
                    previousActive=NorthlightStream::streamActive.exchange(true,std::memory_order_relaxed);
                    previousCopies=NorthlightReplayCopies::enabled.exchange(true,std::memory_order_relaxed);
                }
            }
            void rollback(){
                if(!pending)return;
                NorthlightReplayCopies::enabled.store(previousCopies,std::memory_order_relaxed);
                NorthlightStream::streamActive.store(previousActive,std::memory_order_relaxed);
                pending=false;
            }
            ~StreamSetup(){rollback();}
        } streamSetup(stream&&SUCCEEDED(hr)&&out&&*out);
        if(SUCCEEDED(hr)&&out&&*out){
            try{
                auto* device=new Device(*out,this,presentation,directDepth);
                *out=device;
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_NATIVE_GX)
                const auto& image=NorthlightX64World::verifiedImage();
                const auto& cameraLayout=image.world.layout;
                logf("X64 camera layout %s sceneMatrices=%u sky=%u weather=%u shadows=%u farClip=%u",
                     cameraLayout.d3dVtable||cameraLayout.d3dExVtable?"resolved":"unavailable",
                     unsigned(cameraLayout.renderOrigin!=0),unsigned(cameraLayout.sky!=0),unsigned(cameraLayout.weather!=0),
                     unsigned(image.shadow.quality!=0),unsigned(image.farClip.setter!=0));
#endif
                hr=device->warmPointPipelinesAtDeviceInit();
                if(SUCCEEDED(hr))hr=device->initHdrTargets();
#if defined(_WIN64) && !defined(NORTHLIGHT_REPLAY_STAND)
                wchar_t tracer[MAX_PATH];
                const DWORD tracerLength=GetEnvironmentVariableW(L"NORTHLIGHT_QA_SCENE_D3D9_TRACER",tracer,MAX_PATH);
                if(SUCCEEDED(hr)&&tracerLength&&tracerLength<MAX_PATH){
                    if(const auto module=GetModuleHandleW(tracer))device->startQaScene(module);
                }
#endif
            }catch(const std::bad_alloc&){
                logf("CreateDevice: Northlight allocation failed");
                hr=E_OUTOFMEMORY;
            }catch(const std::exception& e){
                logf("CreateDevice: Northlight initialization failed: %s",e.what());
                hr=E_FAIL;
            }
            if(FAILED(hr)){drop(*out);return hr;}
        }
        if(SUCCEEDED(hr)&&out&&*out&&stream){
            IDirect3DDevice9* device=*out;*out=startStream(device,pp,framesAhead,frameSkip,occlusionLocal
#ifndef NORTHLIGHT_REPLAY_STAND
                ,nativeCapture,captureReason
#endif
            );
            if(*out==device){
                streamSetup.rollback();
                static_cast<Device*>(device)->disableHdrStream();
                logf("HDR fallback: CommandStream startup failed");
            }else streamSetup.pending=false;
        }
        /* task 45: the game's own thread (the CreateDevice caller) at ABOVE_NORMAL, the replay thread's level, so the replay and its effects no longer
           preempt it for the cores (Wine on macOS maps thread priorities to Mach thread policies). Only the scheduling of this thread changes. */
        if(SUCCEEDED(hr)){const BOOL raised=SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);logf("GAME thread priority ABOVE_NORMAL %s (tid=%lu priority=%d)",raised?"set":"failed",(unsigned long)GetCurrentThreadId(),GetThreadPriority(GetCurrentThread()));}
        return hr;
    }
};

#ifdef NORTHLIGHT_EXTERNAL_ASSETS
static bool rendererAssetsReady(){
    static const bool resources=[](){
        std::string error;
        const bool loaded=NorthlightAssets::initialize(std::filesystem::path(rootPath)/L"northlight-assets.bin",error);
        logf("RESOURCES %s loaded=%u %s",NorthlightAssets::identity(),unsigned(loaded),error.c_str());
        if(!loaded)logf("Northlight effects disabled: reinstall the matching northlight-assets.bin; native rendering retained");
        return loaded;
    }();
    return resources;
}
#endif

#ifdef NORTHLIGHT_NATIVE_GX
namespace NorthlightNativeClient {
bool d3d9OutlandPlanetScale() noexcept{
    return d3d9OutlandPlanetOwner.load(std::memory_order_relaxed)!=nullptr;
}

bool isAuthoredSkyboxMaterial(const char* texture,unsigned triangles) noexcept {
    using namespace NorthlightSkyComposition;
    return texture&&nativeMaterialRole(texture,triangles)==Role::Native;
}

bool scaleOutlandPlanetBone(const float positions[8][3],unsigned count,float rows[12],const char* d3d9Model) noexcept {
    const auto* planet=NorthlightSkyPlanet::mesh(positions,count);
    if(!planet)return false;
    NorthlightSkyPlanet::scaleBone(rows,planet->anchor,NorthlightForeverSky::planetScale());
    if(d3d9Model&&(NorthlightDiagnosticCapture::pending().load(std::memory_order_relaxed)&NorthlightDiagnosticCapture::World))
        logf("Northlight Outland planet model=%s vertices=%u indices=%u",d3d9Model,count,count*3/2);
    return true;
}

bool vulkanModelReceiverShader(const std::uint8_t* bytecode, unsigned bytes, bool unlit) noexcept {
    if (!bytecode || !bytes || bytes % sizeof(std::uint32_t)) return false;
    try {
        std::vector<std::uint32_t> words(bytes / sizeof(std::uint32_t));
        std::memcpy(words.data(), bytecode, bytes);
        return unlit ? NorthlightUnlitReceiver::shader(words.data(), words.size(), true) :
            NorthlightUnlitReceiver::nativeLightingShader(words.data(), words.size(), true);
    } catch (...) {
        return false;
    }
}

bool vulkanEmissionShader(const std::uint8_t* vertex, unsigned vertexBytes, const std::uint8_t* pixel,
                          unsigned pixelBytes, VulkanEmissionShader& out) noexcept {
    out = {};
    if (!vertex || !pixel || !vertexBytes || !pixelBytes || vertexBytes % 4 || pixelBytes % 4 ||
        vertexBytes > 262144 || pixelBytes > 16384) return false;
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned i = 0; i < vertexBytes; ++i) hash = (hash ^ vertex[i]) * 1099511628211ull;
    if (m2ShaderFamily(hash) != NorthlightM2Family::kModel ||
        !vulkanModelReceiverShader(vertex, vertexBytes, true)) return false;
    try {
        std::vector<std::uint32_t> words(pixelBytes / 4);
        std::memcpy(words.data(), pixel, pixelBytes);
        NorthlightParticleLightProof::Pixel material;
        if (!NorthlightParticleLightProof::compilePixel(words.data(), words.size(), material)) return false;
        out = {material.rgbScale, material.alphaScale, {material.sampler, material.secondSampler},
               {material.uv, material.secondUv}, material.samples, material.textureAlpha, material.secondRGB,
               material.secondRGBAlpha, material.secondAlpha};
        return true;
    } catch (...) {
        return false;
    }
}

struct VulkanReceiverFrame {
    NorthlightUnlitReceiver::OutdoorLightHistory history;
    float inverseView[12]{}, sun[3]{};
    bool directionKnown=false;
};
static thread_local VulkanReceiverFrame vulkanReceiverLight;
void beginVulkanReceiverLight(const char* map, const float* ambient, const float* direct,
                              const float* inverseView, const float* sun) noexcept {
    auto& frame=vulkanReceiverLight;
    frame.history.update(map, ambient, direct, GetTickCount());
    frame.directionKnown=map && *map && inverseView && sun;
    if (frame.directionKnown) {
        std::copy_n(inverseView, 12, frame.inverseView);
        std::copy_n(sun, 3, frame.sun);
    }
}

int vulkanModelRoomLevel(const float* bank, const float* ambient, const float* direct,
                         bool skinned, bool preserveRigidRoomLight) noexcept {
    const auto& frame=vulkanReceiverLight;
    return NorthlightUnlitReceiver::modelRoomReceiver(bank, ambient, direct, false, skinned,
        preserveRigidRoomLight, &frame.history, frame.directionKnown ? bank+8 : nullptr, frame.inverseView, frame.sun);
}

VulkanRoomGI vulkanRoomGI(unsigned retention) noexcept {
    VulkanRoomGI result{};
    namespace R=NorthlightUnlitReceiver;
    static_assert(sizeof result.ambientShare == sizeof R::RoomAmbientShare + sizeof(float));
    std::memcpy(result.ambientShare, R::RoomAmbientShare, sizeof R::RoomAmbientShare);
    result.ambientShare[R::RoomSharedTint]=result.ambientShare[R::RoomLevelCount]=R::removableFill(retention);
    return result;
}

namespace {
struct RecentShip {Ship ship;ULONGLONG tick;};
thread_local std::array<RecentShip,16> recentShips{};
struct VulkanSettingsSession {
    std::shared_ptr<NorthlightSettings::Service> service;
    std::unique_ptr<NorthlightOverlay::Overlay> overlay;
    std::unique_ptr<NorthlightHdr::OutputMonitor> monitor;
    std::string revision;
    float white=-1.0f;
    float peak=-1.0f;
    bool pq=false;
    ULONGLONG nextDisplayCheck=0;
    bool statusDirty=true;
    bool initialized=false;
    bool masterEnabled=true;
    KeyEdge masterKey;
    KeyEdge debugKey;
    bool inspectionDrawn=false;
    NorthlightEffectSwitches::WorldView worldView=NorthlightEffectSwitches::SceneView;
    NorthlightEffectSwitches::Hotkeys effectKeys;
    bool diagnostics=false;
    bool profile=false;
    bool memMap=false;
    std::uint64_t presentSerial=0;
    std::uint64_t profileSerial=0,shadowSerial=0;
    std::uint64_t nextMemMap=0;
    std::unique_ptr<NorthlightMemoryDiagnostics::Sampler> memMapWorker;
};
VulkanSettingsSession vulkanSettings;
bool vulkanTideglassFineHighlights = false;
bool vulkanTideglassExtendedConfig = false;
std::future<void> vulkanDiagnosticWriter;

void configureVulkanDebug(const NorthlightQuality::Settings& quality){
    auto& session=vulkanSettings;
    const bool diagnostic=quality.diagnostics!=0;
    const bool profile=NorthlightQuality::renderProfile(quality);
    const bool memMap=quality.memMap!=0;
    if(session.diagnostics!=diagnostic||session.profile!=profile||session.memMap!=memMap)
        logf("VULKAN_DIAGNOSTICS logging=%d renderProfile=%d memMap=%d",diagnostic,profile,memMap);
    if(session.profile!=profile)session.profileSerial=0;
    if(session.memMap!=memMap)session.nextMemMap=0;
    session.diagnostics=diagnostic;
    session.profile=profile;
    session.memMap=memMap;
}

void sampleVulkanAddressSpace(VulkanSettingsSession& session,unsigned width,unsigned height) noexcept{
    if(!session.memMap)return;
    const auto now=GetTickCount64();
    if(now<session.nextMemMap)return;
    session.nextMemMap=now+600000;
    try{
        if(!session.memMapWorker){
            auto worker=std::make_unique<NorthlightMemoryDiagnostics::Sampler>(nullptr);
            worker->setJob(&memmapJob);
            session.memMapWorker=std::move(worker);
        }
        NorthlightMemMap::Job job{};
        std::snprintf(job.label,sizeof job.label,"backend=Vulkan point=%s present=%llu",
            session.presentSerial==1?"first-present":"periodic",(unsigned long long)session.presentSerial);
        std::snprintf(job.tally,sizeof job.tally,"sceneWidth=%u sceneHeight=%u",width,height);
        job.requestTick=static_cast<std::uint32_t>(now);
        session.memMapWorker->requestJob(&job,sizeof job);
    }catch(...){logf("VULKAN_MEMMAP could not queue address-space snapshot");}
}

}

IDirect3D9* attachD3D9(IDirect3D9* raw, unsigned sdk, void* d3d9){
    if(!raw)return nullptr;
    selfModule=GetModuleHandleW(nullptr);
    ensureRootPath();
    selectedBackend=NorthlightBackend::Kind::Native;
    if(!rendererAssetsReady())return raw;
    const bool hdr=NorthlightHdr::Settings::load(rootPath).requested;
    wchar_t privateDesktop[2]={};
    IDirect3D9Ex* ex=nullptr;
    if(GetEnvironmentVariableW(L"NORTHLIGHT_TEST_PRIVATE_DESKTOP",privateDesktop,2)==1&&privateDesktop[0]==L'1'){
        const auto module=static_cast<HMODULE>(d3d9);
        if(hdr){
            using CreateEx=HRESULT(WINAPI*)(UINT,NorthlightHdr::On12Override*,UINT,IDirect3D9Ex**);
            const auto create=reinterpret_cast<CreateEx>(GetProcAddress(module,"Direct3DCreate9On12Ex"));
            NorthlightHdr::On12Override options{};
            options.enable=TRUE;
            if(create)create(sdk,&options,1,&ex);
        }else{
            using CreateEx=HRESULT(WINAPI*)(UINT,IDirect3D9Ex**);
            const auto create=reinterpret_cast<CreateEx>(GetProcAddress(module,"Direct3DCreate9Ex"));
            if(create)create(sdk,&ex);
        }
    }
    if(ex){
        raw->Release();
        raw=ex;
        logf("NORTHLIGHT private desktop: %s factory",hdr?"D3D9On12Ex":"D3D9Ex");
    }else if(hdr){
        const auto create=reinterpret_cast<NorthlightHdr::Create9On12>(GetProcAddress(static_cast<HMODULE>(d3d9),"Direct3DCreate9On12"));
        if(create){
            NorthlightHdr::On12Override options{};
            options.enable=TRUE;
            if(auto* translated=create(sdk,&options,1)){
                raw->Release();
                raw=translated;
            }
        }
    }
    auto* factory=new(std::nothrow) Factory(raw);
    if(factory){
        factory->exFactory=ex!=nullptr;
        logf("NORTHLIGHT native client: D3D9 factory attached");
    }
    return factory?factory:raw;
}

// A controlled scene can arm a capture without activating the game window.
template<NorthlightDiagnosticCapture::Scope Scope> static void pollCaptureArm(const wchar_t* variable) noexcept{
    static const auto path=[variable] {
        std::array<wchar_t,1024> value{};
        const auto length=GetEnvironmentVariableW(variable,value.data(),DWORD(value.size()));
        if(!length||length>=value.size())value[0]=0;
        return value;
    }();
    static std::atomic<bool> armed{false};
    if(!path[0])return;
    const auto attributes=GetFileAttributesW(path.data());
    const bool present=attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
    // A marker held across frames causes one capture. Remove it before arming the next frame.
    if(!present){armed.store(false,std::memory_order_relaxed);return;}
    if(!armed.exchange(true,std::memory_order_relaxed))NorthlightDiagnosticCapture::request(Scope);
}

bool d3d9ShadowReplacementRequested() noexcept{
    return NorthlightNativeShadowControl::replacementRequested();
}

void publishFrame(const Frame* frame,const NorthlightCelestial::Snapshot* celestial) noexcept{
    NorthlightStream::publishedScene.publish(frame,celestial);
    if(NorthlightStream::publishedScene.frame){
        pollCaptureArm<NorthlightDiagnosticCapture::World>(L"NORTHLIGHT_WORLD_CAPTURE_ARM");
        pollCaptureArm<NorthlightDiagnosticCapture::Fog>(L"NORTHLIGHT_FOG_CAPTURE_ARM");
        pollCaptureArm<NorthlightDiagnosticCapture::Hdr>(L"NORTHLIGHT_HDR_CAPTURE_ARM");
    }
}
const Frame* currentFrame() noexcept{
    const auto& frame=NorthlightStream::linkedScene().frame;
    return frame?&*frame:nullptr;
}
const NorthlightCelestial::Snapshot* currentCelestial() noexcept{
    const auto& sky=NorthlightStream::linkedScene().sky;
    return sky?&*sky:nullptr;
}

void publishShip(const Ship& ship) noexcept{
    const auto now=GetTickCount64();
    auto entry=std::find_if(recentShips.begin(),recentShips.end(),[&](const auto& old){return old.ship.identity==ship.identity;});
    if(entry==recentShips.end())
        entry=std::find_if(recentShips.begin(),recentShips.end(),[&](const auto& old){return !old.ship.identity||now-old.tick>1000;});
    if(entry!=recentShips.end())*entry={ship,now};
}
unsigned copyShips(Ship* output, unsigned capacity) noexcept{
    const auto now=GetTickCount64();
    unsigned count=0;
    for(const auto& entry:recentShips){
        if(count==capacity)break;
        if(entry.ship.identity&&now-entry.tick<=1000)output[count++]=entry.ship;
    }
    return count;
}
void setLiquidDraw(int bank,unsigned id) noexcept{NorthlightStream::drawLiquid={bank,id};}
int liquidDraw(unsigned& id) noexcept{id=NorthlightStream::drawLiquid.id;return NorthlightStream::drawLiquid.bank;}
void openSettings() noexcept{NorthlightOverlay::requestOpen();}

std::filesystem::path settingsFile(const wchar_t* name){
    ensureRootPath();
    return std::filesystem::path(rootPath)/name;
}

unsigned drawDistanceYards() noexcept{
    return NorthlightNativeViewDistance::yards();
}

bool d3d9TideglassDaylight() noexcept{
#ifdef NORTHLIGHT_WATER
    return d3d9TideglassDaylightOwner.load(std::memory_order_relaxed)!=nullptr;
#else
    return false;
#endif
}

GraphicsApi preferredGraphicsApi() noexcept{
    namespace S=NorthlightSettings;
    try{
        const auto file=settingsFile(L"northlight-renderer.ini");
        const auto settings=S::Document(S::readImage(file).raw).values();
        NorthlightNativeViewDistance::request(S::nativeFarClipOverride(settings));
        const auto api=S::nativeGraphicsApi(settings);
        if(api=="vulkan")return GraphicsApi::Vulkan;
        if(api=="d3d9ex")return GraphicsApi::D3D9Ex;
        if(api=="d3d9")return GraphicsApi::D3D9;
    }catch(...){logf("Native graphics settings: could not read the requested backend");}
    return GraphicsApi::GameSetting;
}

const VulkanExecutionOptions& vulkanExecutionOptions() noexcept{
    namespace S=NorthlightSettings;
    static const VulkanExecutionOptions options=[]() noexcept{
        try{
            ensureRootPath();
            const auto root=std::filesystem::path(rootPath);
            const auto quality=S::qualityOf(S::Document(S::readImage(root/"northlight-quality.ini").raw),
                NorthlightQuality::narrow(S::readImage(root/"shadow-experiment.ini").raw));
            return VulkanExecutionOptions{quality.streamFramesAhead,quality.streamOcclusionLocal!=0,
                quality.commandStream!=0,quality.streamFrameSkip!=0};
        }catch(...){return VulkanExecutionOptions{};}
    }();
    return options;
}

void loadVulkanQuality(NorthlightQuality::Settings& quality,
                       std::shared_ptr<const NorthlightCelestialProfiles::Table>& celestial,
                       NorthlightRegionalShadow::Table& shadowRanges) noexcept{
    namespace S=NorthlightSettings;
    try{
        selfModule=GetModuleHandleW(nullptr);
        ensureRootPath();
        const auto directory=std::filesystem::path(rootPath);
        quality=S::qualityOf(S::Document(S::readImage(directory/"northlight-quality.ini").raw),
            NorthlightQuality::narrow(S::readImage(directory/"shadow-experiment.ini").raw));
        configureVulkanDebug(quality);
        std::istringstream input(S::Document(S::readImage(directory/"celestial-profiles.ini").raw).text());
        auto table=std::make_shared<NorthlightCelestialProfiles::Table>();
        std::string error;
        if(NorthlightCelestialProfiles::parse(input,*table,error)){
            if(!S::applyAppearancePreset(*table,directory))logf("Vulkan appearance preset unavailable: %s",table->palette.c_str());
            celestial=std::move(table);
        }else logf("Vulkan celestial profiles: %s",error.c_str());
        std::istringstream ranges(S::Document(S::readImage(directory/"shadow-range-profiles.ini").raw).text());
        if(!NorthlightRegionalShadow::parse(ranges,shadowRanges,error))logf("Vulkan terrain shadow profiles: %s",error.c_str());
    }catch(...){logf("Vulkan settings: could not load startup quality profile");}
}

bool renderVulkanSettings(void* window,const VulkanSettingsHost& host,unsigned width,unsigned height,float hdrSdrWhite,float displayPeak) noexcept{
    auto& session=vulkanSettings;
    try{
        if(!session.initialized){
            if(!window||!width||!height)return false;
            session.initialized=true;
            selfModule=GetModuleHandleW(nullptr);
            ensureRootPath();
            logf("BUILD identity source=%s built=%s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC);
            const auto directory=std::filesystem::path(rootPath);
            const auto rendererIni=directory/L"northlight-renderer.ini";
            const auto waterIni=directory/L"water-host.ini";
            const bool water=GetPrivateProfileIntW(L"WaterIntegration",L"Enable",1,waterIni.c_str())!=0;
            auto capabilities=host;
            capabilities.tideglassFineHighlights=vulkanTideglassFineHighlights;
            capabilities.tideglassExtendedConfig=vulkanTideglassExtendedConfig;
            session.service=std::make_shared<NorthlightSettings::Service>(directory,water,
                [capabilities](NorthlightSettings::Field& field){
                    return NorthlightSettings::availableVulkanSetting(field,capabilities);
                },NorthlightSettings::WaterSettings::Embedded,true);
            session.revision=session.service->revision();
            session.monitor=std::make_unique<NorthlightHdr::OutputMonitor>();
            const auto panel=NorthlightOverlay::readPanelConfig(rendererIni);
            if(panel.enabled){
                session.overlay=NorthlightOverlay::createVulkan(static_cast<HWND>(window),host,panel.hotkey,session.service,
                    [](const char* line){logf("%s",line);});
            }
        }
        const auto hwnd=static_cast<HWND>(window);
        const bool foreground=hwnd&&GetForegroundWindow()==hwnd;
        const bool modifiers=NorthlightOverlay::chordModifiersDown();
        if(session.effectKeys.poll(foreground,modifiers,componentKeysDown())){
            const auto& switches=session.effectKeys.settings;
            logf("NORTHLIGHT Vulkan components GI=%s shadows=%s fog=%s",
                switches.gi?"ON":"OFF",switches.shadows?"ON":"OFF",switches.fog?"ON":"OFF");
        }
        const bool pressed=NorthlightOverlay::masterHotkeyPressed(session.overlay.get(),session.masterKey,foreground,modifiers);
        if(session.debugKey.press(foreground&&modifiers&&NorthlightOverlay::keyDown(VK_F12))){
            session.worldView=NorthlightEffectSwitches::nextWorldView(session.worldView);
            logf("World debug %u (%s) backend=Vulkan",unsigned(session.worldView),
                NorthlightEffectSwitches::worldViewName(session.worldView));
        }
        if(pressed){
            session.masterEnabled=!session.masterEnabled;
            logf("NORTHLIGHT Vulkan effects %s (Ctrl+Shift+F10)",session.masterEnabled?"ON":"OFF");
        }
        const bool outputChanged=hdrSdrWhite!=session.white||displayPeak!=session.peak||host.hdr10Active!=session.pq;
        const auto now=GetTickCount64();
        bool displayChanged=false;
        bool rebindOutput=false;
        if(session.monitor){
            const auto beforeMonitor=session.monitor->info.monitor;
            const bool refresh=outputChanged||now>=session.nextDisplayCheck||
                MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST)!=beforeMonitor;
            if(refresh){
                const bool beforeHdr=session.monitor->info.hdr;
                const float beforePeak=session.monitor->info.maximum;
                session.nextDisplayCheck=now+1000;
                displayChanged=session.monitor->sample(hwnd,outputChanged);
                if(displayChanged){
                    const auto& display=session.monitor->info;
                    session.service->selectHdrProfile(display.profile);
                    rebindOutput=beforeMonitor&&display.monitor&&
                        (display.monitor!=beforeMonitor||display.hdr!=beforeHdr||
                         (display.hdr&&display.maximum!=beforePeak))&&!outputChanged;
                }
            }
        }
        if(session.service&&(session.statusDirty||displayChanged||outputChanged)){
            session.white=hdrSdrWhite;
            session.peak=displayPeak;
            session.statusDirty=false;
            session.pq=host.hdr10Active;
            auto status=NorthlightSettings::vulkanHdrStatus(session.service->hdrValues(),displayPeak,hdrSdrWhite>0.f,session.pq);
            status.display=session.monitor->info.name;
            status.profile=session.monitor->info.profile;
            session.service->setHdrStatus(std::move(status));
        }
        if(session.overlay)session.overlay->drawVulkan(static_cast<HWND>(window),width,height);
        return rebindOutput;
    }catch(const std::exception& error){logf("Vulkan settings: %s",error.what());}
    catch(...){logf("Vulkan settings: unknown error");}
    return false;
}

void setVulkanTideglassFineHighlights(bool available) noexcept{vulkanTideglassFineHighlights=available;}
void setVulkanTideglassExtendedConfig(bool available) noexcept{vulkanTideglassExtendedConfig=available;}

void stopVulkanSettings() noexcept{
    vulkanSettings=VulkanSettingsSession{};
}

bool vulkanWantsRenderProfile() noexcept{return vulkanSettings.profile;}

bool vulkanWantsEffectsTiming() noexcept{
    return vulkanWantsRenderProfile()||NorthlightPerformance::store().active()||NorthlightShadowCounters::enabled();
}

void vulkanPresented(void* window,unsigned width,unsigned height,bool eligible,
                     const VulkanEffectsTiming& effects,double presentCpuMs,std::int64_t presentQpc) noexcept{
    auto& session=vulkanSettings;
    static const auto frequency=[] { LARGE_INTEGER value{}; QueryPerformanceFrequency(&value); return value.QuadPart; }();
    if(eligible&&NorthlightShadowCounters::enabled()&&effects.serial&&session.shadowSerial!=effects.serial){
        session.shadowSerial=effects.serial;
        const auto& stage=effects.stages[unsigned(VulkanEffectStage::LocalShadows)];
        if(stage.intervals&&effects.gpuMs>=0.0)
            logf("SHADOW_GPU backend=EmbeddedVulkan pass=point serial=%llu intervals=%u ms=%.5f",
                 (unsigned long long)effects.serial,unsigned(stage.intervals),stage.gpuMs);
    }
    if(eligible&&(session.diagnostics||session.memMap)){
        const auto present=++session.presentSerial;
        if(session.diagnostics&&(present==1||present%NorthlightRenderThreadProbe::SamplePeriod==0))
            logf("VULKAN_FRAME present=%llu scene=%ux%u effectsEnabled=%d presentCpuMs=%.3f",
                (unsigned long long)present,width,height,session.masterEnabled,presentCpuMs);
        if(session.profile&&effects.serial&&effects.serial!=session.profileSerial){
            session.profileSerial=effects.serial;
            static const auto period=[] {
                const char* fixture=std::getenv("NORTHLIGHT_TEST_VULKAN_DENSE_PROFILE");
                return fixture&&std::strcmp(fixture,"1")==0?31u:NorthlightRenderThreadProbe::ProfilePeriod;
            }();
            if(effects.serial%period==0){
                LARGE_INTEGER observed{};
                QueryPerformanceCounter(&observed);
                logf("VULKAN_PROFILE effectsFrame=%llu totalCpuMs=%.3f totalGpuMs=%.3f cpuGpuAdditive=0 observedQpc=%lld qpcHz=%lld",
                    (unsigned long long)effects.serial,effects.cpuMs,effects.gpuMs,observed.QuadPart,frequency);
                for(const auto& label:vulkanTimingLabels){
                    const auto& stage=effects.stages[unsigned(label.stage)];
                    if(stage.intervals)logf("VULKAN_EFFECT effectsFrame=%llu pass=%s cpuMs=%.3f gpuMs=%.3f intervals=%u",
                        (unsigned long long)effects.serial,label.key,stage.cpuMs,effects.gpuMs>=0.0?stage.gpuMs:-1.0,stage.intervals);
                }
            }
        }
        sampleVulkanAddressSpace(session,width,height);
    }
    const auto owner=reinterpret_cast<std::uintptr_t>(window);
    auto& monitor=NorthlightPerformance::store();
    if(!monitor.wanted(owner))return;
    NorthlightPerformance::Frame sample;
    sample.at=NorthlightPerformance::nowMs();
    sample.sceneWidth=width;
    sample.sceneHeight=height;
    publishVulkanCosts(sample,effects);
    monitor.publish(owner,presentQpc,frequency,
        eligible&&presentQpc&&width&&height&&GetForegroundWindow()==static_cast<HWND>(window),sample);
}

void logVulkanSpellDraw(std::uint64_t frame,unsigned draw,unsigned blend,unsigned depthFunc,
                        unsigned indices,const char* shader,const char* result) noexcept{
    logf("VULKAN_SPELLTRACE frame=%llu draw=%u blend=%u depthFunc=%u indices=%u shader=%s result=%s",
        (unsigned long long)frame,draw,blend,depthFunc,indices,shader?shader:"unknown",result);
}

void logVulkanSpellFrame(std::uint64_t frame,unsigned draws,unsigned remaining) noexcept{
    logf("VULKAN_SPELLTRACE frame=%llu draws=%u remaining=%u",(unsigned long long)frame,draws,remaining);
}

unsigned takeVulkanDiagnosticRequest() noexcept{
    using namespace NorthlightDiagnosticCapture;
    pollCaptureArm<World>(L"NORTHLIGHT_WORLD_CAPTURE_ARM");
    pollCaptureArm<Fog>(L"NORTHLIGHT_FOG_CAPTURE_ARM");
    pollCaptureArm<Weather>(L"NORTHLIGHT_WEATHER_CAPTURE_ARM");
    pollCaptureArm<Hdr>(L"NORTHLIGHT_HDR_CAPTURE_ARM");
    if(!pending().load(std::memory_order_relaxed))return 0;
    if(vulkanDiagnosticWriter.valid()&&vulkanDiagnosticWriter.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return 0;
    const auto scopes=take();
    if(scopes)vulkanStatus.store(VulkanStatus::Recording,std::memory_order_relaxed);
    return scopes;
}

void saveVulkanDiagnostics(unsigned scopes,std::uint64_t serial,bool failed,
                           std::vector<VulkanCaptureImage> images) noexcept{
    using namespace NorthlightDiagnosticCapture;
    vulkanStatus.store(VulkanStatus::Writing,std::memory_order_relaxed);
    try{
        const auto root=NorthlightFiles::pathUtf8(rootPath);
        vulkanDiagnosticWriter=std::async(std::launch::async,
            [root,scopes,serial,failed,images=std::move(images)]{
                auto status=VulkanStatus::Failed;
                try{
                    const auto folder=NorthlightWorldDiagnostics::directory(root);
                    if(!folder.empty()){
                        const auto base=folder+"/capture-1-";
                        const auto writeText=[](const std::string& path,const std::string& text){
                            FILE* file=NorthlightFiles::open(path.c_str(),"wb");
                            if(!file)return false;
                            const bool wrote=std::fwrite(text.data(),1,text.size(),file)==text.size();
                            return std::fclose(file)==0&&wrote;
                        };
                        unsigned savedCount=0;
                        std::ostringstream products;
                        for(const auto& image:images){
                            unsigned format=0,stride=0;
                            switch(image.format){
                            case VulkanCaptureFormat::Bgra8: format=D3DFMT_A8R8G8B8;stride=4;break;
                            case VulkanCaptureFormat::Rgba16Float: format=D3DFMT_A16B16G16R16F;stride=8;break;
                            case VulkanCaptureFormat::R32Float: format=D3DFMT_R32F;stride=4;break;
                            case VulkanCaptureFormat::Rg32Float: format=D3DFMT_G32R32F;stride=8;break;
                            case VulkanCaptureFormat::Rg16Float: format=D3DFMT_G16R16F;stride=4;break;
                            }
                            const bool saved=image.pixels.size()==uint64_t(image.width)*image.height*stride&&
                                !image.pixels.empty()&&NorthlightDiagnosticFiles::image(base+image.name+".fgr",
                                    image.width,image.height,format,stride,image.pixels.data(),size_t(image.width)*stride)&&
                                (!image.shadowProjection||NorthlightWorldDiagnostics::writeShadowProjection(
                                    base+image.name+"-projection.json",serial,*image.shadowProjection));
                            if(saved)++savedCount;
                            products<<"{\"product\":\""<<image.name<<"\",\"renderer_frame\":"<<serial
                                <<",\"state\":\""<<(saved?"current":"unavailable")<<"\",\"saved\":"
                                <<(saved?"true":"false")<<",\"zero_filled\":false,\"fps_eligible\":false}\n";
                        }
                        const bool manifest=writeText(base+"products.jsonl",products.str());
                        std::ostringstream info;
                        info<<"{\"backend\":\"vulkan\",\"renderer_frame\":"<<serial<<",\"scopes\":"<<scopes
                            <<",\"products_saved\":"<<savedCount<<",\"fps_eligible\":false}\n";
                        const bool metadata=writeText(base+"frame.json",info.str());
                        if(savedCount&&manifest&&metadata)
                            status=failed||savedCount!=images.size()?VulkanStatus::Partial:VulkanStatus::Saved;
                        logf("VULKAN_GPU_CAPTURE frame=%llu scopes=%u images=%u directory=%s diagnostic=1 fpsEligible=0",
                            static_cast<unsigned long long>(serial),scopes,savedCount,folder.c_str());
                    }
                }catch(...){ }
                if(status==VulkanStatus::Failed)logf("VULKAN_GPU_CAPTURE failed frame=%llu",static_cast<unsigned long long>(serial));
                vulkanStatus.store(status,std::memory_order_relaxed);
            });
    }catch(...){
        logf("VULKAN_GPU_CAPTURE could not start writer");
        vulkanStatus.store(VulkanStatus::Failed,std::memory_order_relaxed);
    }
}

bool vulkanEffectsEnabled() noexcept{return vulkanSettings.masterEnabled;}
const NorthlightEffectSwitches::Settings& vulkanEffectSwitches() noexcept{return vulkanSettings.effectKeys.settings;}
unsigned vulkanWorldView() noexcept{return vulkanSettings.worldView;}
void noteVulkanWorldInspection() noexcept{vulkanSettings.inspectionDrawn=true;}
bool takeVulkanWorldInspection() noexcept{return std::exchange(vulkanSettings.inspectionDrawn,false);}

bool takeVulkanSettings(NorthlightQuality::Settings& quality,
                        std::shared_ptr<const NorthlightCelestialProfiles::Table>& celestial,
                        float* hdr,unsigned hdrCount,unsigned (&nativeLightLimits)[2],bool& committed) noexcept{
    try{
        auto& session=vulkanSettings;
        if(!session.service||!hdr||hdrCount!=NorthlightHdrSettingsContract::Count)return false;
        const auto update=session.service->after(session.revision);
        if(!update)return false;
        static_assert(std::is_trivially_copyable_v<NorthlightQuality::Settings>);
        quality=update->runtime->quality;
        configureVulkanDebug(quality);
        celestial={update->runtime,&update->runtime->celestial};
        std::copy(update->runtime->hdr.begin(),update->runtime->hdr.end(),hdr);
        std::copy(update->runtime->nativeLightLimits.begin(),update->runtime->nativeLightLimits.end(),nativeLightLimits);
        NorthlightNativeViewDistance::request(update->runtime->drawDistanceYards);
        committed=!update->preview;
        session.revision=update->revision;
        session.service->acknowledge(*update);
        session.statusDirty=true;
        return true;
    }catch(...){return false;}
}
}
#else
#include "renderer_backend_windows.h"
#define NORTHLIGHT_EXPORT NorthlightBackendLoader::ExportScope exportScope
extern "C" IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
#ifdef NORTHLIGHT_LIVE_QA
    // Re-enter through the normal export once, beneath the outer capture layer.
    if(!NorthlightLiveQa::inside){
        static const auto captureFactory=NorthlightLiveQa::initialize();
        if(captureFactory){
            NorthlightLiveQa::Reentry guard;
            return captureFactory(sdk);
        }
    }
#endif
    NORTHLIGHT_EXPORT;
#ifdef NORTHLIGHT_REPLAY_STAND
    if(!NorthlightStandApi::beforeApi()){
        logf("NORTHLIGHT STAND REPLAY BUILD: imported PE and first snapshot must be installed before Direct3DCreate9; refused");
        return nullptr;
    }
#endif
    auto fn=procedure<IDirect3D9*(WINAPI*)(UINT)>("Direct3DCreate9");
    if(!fn)return nullptr;
#ifdef NORTHLIGHT_PRIVATE_HOST
    if(!NorthlightBackendLoader::ExportScope::reentered()&&selectedBackend==NorthlightBackend::Kind::Native&&
       NorthlightPrivateD3D9Host::requested()){
#ifdef NORTHLIGHT_EXTERNAL_ASSETS
        if(!rendererAssetsReady())return nullptr;
#endif
        auto host=std::make_unique<NorthlightPrivateD3D9Host>();
        auto raw=host->start(fn,sdk);
        logf("OFFSCREEN private client hidden HAL host ready=%u",unsigned(raw!=nullptr));
        if(!raw)return nullptr;
        auto wrapped=new Factory(raw);wrapped->privateHost=std::move(host);
        return wrapped;
    }
#endif
    // The outer (game) call wraps once; a re-entered call returns the raw runtime.
    IDirect3D9* p=fn(sdk);
    if(!p||NorthlightBackendLoader::ExportScope::reentered())return p;
#ifdef NORTHLIGHT_EXTERNAL_ASSETS
    if(!rendererAssetsReady())return p;
#endif
#if defined(_WIN64) || defined(NORTHLIGHT_X86_D3D9ON12)
    if(selectedBackend==NorthlightBackend::Kind::Native&&NorthlightHdr::Settings::load(rootPath).requested&&
       GetPrivateProfileIntW(L"Renderer",L"NativeHDROn12",1,(std::wstring(rootPath)+L"northlight-renderer.ini").c_str())){
        IDirect3D9* translated=nullptr;
        const auto createOn12=procedure<NorthlightHdr::Create9On12>("Direct3DCreate9On12");
        if(createOn12){
            NorthlightHdr::On12Override options{};options.enable=TRUE;
            translated=createOn12(sdk,&options,1);
        }
        if(translated){p->Release();p=translated;}
        logf("HDR native D3D9On12 factory=%s",translated?"created":"unavailable");
    }
#endif
#ifdef _WIN64
    logf("X64 Direct3DCreate9 factory=created");
#endif
    return new Factory(p);
}
extern "C" HRESULT WINAPI Direct3DCreate9Ex(UINT sdk,IDirect3D9Ex** out) {
    NORTHLIGHT_EXPORT;
#ifdef NORTHLIGHT_REPLAY_STAND
    if(out)*out=nullptr;
    logf("NORTHLIGHT STAND REPLAY BUILD: D3D9Ex passthrough is outside the validated imported-device protocol; refused");
    return D3DERR_INVALIDCALL;
#endif
    auto fn=procedure<HRESULT(WINAPI*)(UINT,IDirect3D9Ex**)>("Direct3DCreate9Ex");
    logf("Direct3D9Ex requested: forwarding without effects (use this client's normal D3D9 path).");
    if(!fn)return D3DERR_NOTAVAILABLE;
    return fn(sdk,out);
}
extern "C" int WINAPI D3DPERF_BeginEvent(D3DCOLOR c,LPCWSTR text){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<int(WINAPI*)(D3DCOLOR,LPCWSTR)>("D3DPERF_BeginEvent");return fn?fn(c,text):-1;}
extern "C" int WINAPI D3DPERF_EndEvent(){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<int(WINAPI*)()>("D3DPERF_EndEvent");return fn?fn():-1;}
extern "C" DWORD WINAPI D3DPERF_GetStatus(){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<DWORD(WINAPI*)()>("D3DPERF_GetStatus");return fn?fn():0;}
extern "C" BOOL WINAPI D3DPERF_QueryRepeatFrame(){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<BOOL(WINAPI*)()>("D3DPERF_QueryRepeatFrame");return fn?fn():FALSE;}
extern "C" void WINAPI D3DPERF_SetMarker(D3DCOLOR c,LPCWSTR text){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<void(WINAPI*)(D3DCOLOR,LPCWSTR)>("D3DPERF_SetMarker");if(fn)fn(c,text);}
extern "C" void WINAPI D3DPERF_SetOptions(DWORD options){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<void(WINAPI*)(DWORD)>("D3DPERF_SetOptions");if(fn)fn(options);}
extern "C" void WINAPI D3DPERF_SetRegion(D3DCOLOR c,LPCWSTR text){NORTHLIGHT_EXPORT;countPerf();auto fn=procedure<void(WINAPI*)(D3DCOLOR,LPCWSTR)>("D3DPERF_SetRegion");if(fn)fn(c,text);}
// Remaining named d3d9.dll exports (same ordinals as the system DLL and DXVK), so
// other modules that bind to the game-folder d3d9.dll by name still resolve.
// Explicit callers of the 9On12 exports receive the system interfaces.
extern "C" IDirect3D9* WINAPI Direct3DCreate9On12(UINT sdk,void* args,UINT count){NORTHLIGHT_EXPORT;auto fn=procedure<IDirect3D9*(WINAPI*)(UINT,void*,UINT)>("Direct3DCreate9On12");return fn?fn(sdk,args,count):nullptr;}
extern "C" HRESULT WINAPI Direct3DCreate9On12Ex(UINT sdk,void* args,UINT count,IDirect3D9Ex** out){NORTHLIGHT_EXPORT;auto fn=procedure<HRESULT(WINAPI*)(UINT,void*,UINT,IDirect3D9Ex**)>("Direct3DCreate9On12Ex");return fn?fn(sdk,args,count,out):D3DERR_NOTAVAILABLE;}
extern "C" void* WINAPI Direct3DShaderValidatorCreate9(){NORTHLIGHT_EXPORT;auto fn=procedure<void*(WINAPI*)()>("Direct3DShaderValidatorCreate9");return fn?fn():nullptr;}
extern "C" int WINAPI Direct3D9EnableMaximizedWindowedModeShim(UINT value){NORTHLIGHT_EXPORT;auto fn=procedure<int(WINAPI*)(UINT)>("Direct3D9EnableMaximizedWindowedModeShim");return fn?fn(value):0;}
extern "C" int WINAPI DebugSetLevel(){NORTHLIGHT_EXPORT;auto fn=procedure<int(WINAPI*)()>("DebugSetLevel");return fn?fn():0;}
extern "C" void WINAPI DebugSetMute(){NORTHLIGHT_EXPORT;auto fn=procedure<void(WINAPI*)()>("DebugSetMute");if(fn)fn();}
extern "C" void WINAPI PSGPError(void* data,UINT id,UINT value){NORTHLIGHT_EXPORT;auto fn=procedure<void(WINAPI*)(void*,UINT,UINT)>("PSGPError");if(fn)fn(data,id,value);}
extern "C" void WINAPI PSGPSampleTexture(void* data,UINT stage,void* coords,UINT count,void* result){NORTHLIGHT_EXPORT;auto fn=procedure<void(WINAPI*)(void*,UINT,void*,UINT,void*)>("PSGPSampleTexture");if(fn)fn(data,stage,coords,count,result);}
BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH){
        // Loader lock (and, on macOS, DivxDecoder's dlls.txt preload): record the handle only.
        selfModule=instance;DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
#endif
