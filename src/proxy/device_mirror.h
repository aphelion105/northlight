#pragma once
#include "particle_draw_state.h"
#include "name_stencil.h"
// Shared, serialized read-through state cache. Only the extension queries it;
// game-facing resource wrappers prevent raw GetDevice/Apply escape paths.
// Unknown interface/resource escapes permanently disable caching before return.
// State blocks always invalidate on Apply; recording never populates live state.
// 0.3.136: accepted setters write through only for slots whose backend has
// proven, by earlier exact Set->Get round trips, that it stores the value as given.
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
#include <d3d9.h>
#include <unordered_map>
#include <wrl/client.h>
#include "forwarders.h"
#endif
#include <array>
#include <cstring>
#include <mutex>
#include <cstdint>
#include <new>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#include "captured_constant_epoch.h"
#include "synced_slots.h"
#include "mirror_guard.h"

static constexpr bool kMirrorWriteThrough=true,kMirrorBorrowedPeek=true;

// known[0..count) all set. Flags hold only 0/1; scan bounded SSE2 groups
// or four-byte words, with an immediate first-unknown exit and no overread.
static_assert(sizeof(bool)==1,"known flags are scanned as bytes");
inline bool allKnown(const bool* known,unsigned count){
#if defined(__SSE2__)
    if(!count)return true;if(!known[0])return false;
    unsigned i=0;
    if(count>=16){
        const auto ones=_mm_set1_epi8(1);
        for(;count-i>=16;i+=16)if(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(known+i)),ones))!=0xffff)return false;
        if(i<count&&_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(known+count-16)),ones))!=0xffff)return false;
        return true;
    }
    for(;count-i>=4;i+=4){std::uint32_t word;std::memcpy(&word,known+i,4);if(word!=0x01010101u)return false;}
    if(i<count&&count>=4){std::uint32_t word;std::memcpy(&word,known+count-4,4);return word==0x01010101u;}
    for(;i<count;++i)if(!known[i])return false;
    return true;
#else
    unsigned i=0;
    for(;i<count&&(reinterpret_cast<std::uintptr_t>(known+i)&3);++i)if(!known[i])return false;
    for(;count-i>=4;i+=4){std::uint32_t word;std::memcpy(&word,known+i,4);if(word!=0x01010101u)return false;}
    for(;i<count;++i)if(!known[i])return false;
    return true;
#endif
}

#if defined(_WIN32) && defined(__i386__) && !defined(NORTHLIGHT_REPLAY_STAND) && !defined(NORTHLIGHT_DEVICE_MIRROR_TEST_API) && !defined(NORTHLIGHT_PROFILE_BUILD)
#include "m2_receiver_plan.h"
#define NORTHLIGHT_M2_RECEIVER 1
#endif

#if defined(NORTHLIGHT_M2_RECEIVER) || defined(NORTHLIGHT_TEST_M2_BATCH)
#define NORTHLIGHT_M2_BATCH 1
#endif
#include "material_run_state.h"

struct DeviceMirror {
#ifdef NORTHLIGHT_M2_RECEIVER
    // Raw D3D9 calls through the mirrored device, including retained normals.
    // The palette submits on the raw device and reports its own issues.
    unsigned indexedIssues=0;
#endif
#ifdef NORTHLIGHT_M2_BATCH
    // A queued opaque draw owns the hidden shader pair and its auxiliary targets.
    // The extension also installs the normal indexed barriers for state writes.
    void* instanceOwner=nullptr;
    void (*drainInstances)(void*)=nullptr;
    void finishInstances(){
        if(drainInstances)drainInstances(instanceOwner);
    }
#endif
#ifdef NORTHLIGHT_M2_RECEIVER
    NorthlightM2Receiver::Plan* m2Receiver=nullptr;
#endif
    MaterialRunState materialRun;
    static constexpr unsigned Streams=16,Textures=16,RenderStates=256,SamplerTypes=16,VsFloat=256,PsFloat=224,Ints=16,Bools=16,Targets=4;
    MirrorGate gate; /* 0.3.180 (D0): the recursive mutex plus the owner thread and the census */
    NorthlightConstantEpoch::Clock constantEpoch;
    bool enabled=true,recording=false;
    bool dxvkResolvePointSize=false;
    SyncedSlots* synced=nullptr; // the spell layer's 'Model equals the device' bits (synced_slots.h): every setter below clears the slot it writes, invalidate() clears all
    std::size_t rawDepth=0; // Gate-protected; suspends caching across private extension work.
    const char* disableReason=nullptr;
    void(*beforeDisable)(void*)=nullptr;void* disableContext=nullptr;
    IDirect3DVertexShader9* vertexShader=nullptr;bool vertexShaderKnown=false;
    bool programmableVS=false; // Accepted non-null binding, even before Get support is learned.
    IDirect3DPixelShader9* pixelShader=nullptr;bool pixelShaderKnown=false;
    IDirect3DVertexDeclaration9* declaration=nullptr;bool declarationKnown=false;
    DWORD fvf=0;bool fvfKnown=false;
    struct Stream {IDirect3DVertexBuffer9* buffer=nullptr;UINT offset=0,stride=0;bool known=false;} streams[Streams];
    UINT frequency[Streams]={};bool frequencyKnown[Streams]={};
    IDirect3DIndexBuffer9* indices=nullptr;bool indicesKnown=false;
    IDirect3DBaseTexture9* textures[Textures]={};bool textureKnown[Textures]={};
    DWORD samplers[Textures][SamplerTypes]={};bool samplerKnown[Textures][SamplerTypes]={};
    DWORD renderStates[RenderStates]={};bool renderStateKnown[RenderStates]={};
    struct UnmarkWrite {D3DRENDERSTATETYPE state;DWORD logical,physical;};
    std::array<UnmarkWrite,8> deferredUnmark{};
    IDirect3DDevice9* deferredUnmarkDevice=nullptr;
    unsigned deferredUnmarkCount=0,unmarkRunsReused=0,unmarkStatesReused=0,unmarkStatesRestored=0,unmarkRestoreFailures=0;
    bool restoringUnmark=false;
    NorthlightParticleDraw::State particleDraw;
    float nPatchMode=0;
    bool nPatchKnown=false;
    unsigned nPatchWrites=0;
    D3DVIEWPORT9 viewport={};bool viewportKnown=false;
    IDirect3DSurface9* targets[Targets]={};bool targetKnown[Targets]={},targetAbsent[Targets]={};
    // DXVK may retain an internal auxiliary attachment between compatible
    // draws. Its logical state is empty until the same attachment is rebound.
    IDirect3DDevice9* deferredTargetDevice=nullptr;
    IDirect3DSurface9* deferredTargets[Targets]={};
    bool deferredModelNormal[Targets]={};
    unsigned deferredTargetMask=0,coverageTargetReuses=0,modelNormalTargetReuses=0;
    // The device holds the installed pair. The mirror owns the two logical
    // game bindings until a matching private draw or a physical-state barrier.
    struct NormalPair {
        IDirect3DDevice9* backend=nullptr;
        IDirect3DVertexShader9 *vertex=nullptr,*installedVertex=nullptr;
        IDirect3DPixelShader9 *pixel=nullptr,*installedPixel=nullptr;
        void release()const{vertex->Release();pixel->Release();}
    } normalPair;
    unsigned normalPairReuses=0,normalPairRestores=0;
    unsigned targetWrites=0,pixelShaderWrites=0,viewportWrites=0;
    IDirect3DSurface9* depth=nullptr;bool depthKnown=false;
    using FloatRow=float[4];
    FloatRow vsFloat[VsFloat]={};bool vsFloatKnown[VsFloat]={};
    // Diagnostic setter evidence is independent of successful Get* support.
    bool vsFloatWriteObservation=false,vsFloatWritten[VsFloat]={};
    void setVsFloatWriteObservation(bool on){
        if(vsFloatWriteObservation==on)return;
        vsFloatWriteObservation=on;std::memset(vsFloatWritten,0,sizeof vsFloatWritten);
    }
    int vsInt[Ints][4]={};bool vsIntKnown[Ints]={};
    BOOL vsBool[Bools]={};bool vsBoolKnown[Bools]={};
    float psFloat[PsFloat][4]={};bool psFloatKnown[PsFloat]={};
    std::uint64_t invalidations=0,answered=0,forwarded=0,checks=0,mismatches=0;
    std::uint64_t checkedFields=0,checkedRegisters=0,emptyChecks=0;
    std::uint64_t rawScopes=0,rawCalls=0;
    // 0.3.149 diagnostics: extension calls per D3D9 method inside raw scopes, counted
    // only while rawCounting (the renderer sets it for sampled frames; never with
    // Diagnostics=0). Indices: ExtensionDevice::rawMethodName(). Gate-protected.
    static constexpr unsigned RawMethodCapacity=48;
    bool rawCounting=false;std::uint32_t rawMethodCalls[RawMethodCapacity]={};
    void countRaw(unsigned i){if(rawCounting)++rawMethodCalls[i];}
    enum class EpochReset : unsigned { FixedDraw, ReentrantDraw, ProcessVertices, RawEnter, RawExit,
        StateBlock, FailedCall, VendorState, DeviceReset, Other, Count };
    static constexpr unsigned EpochResetCount=unsigned(EpochReset::Count);
    struct RawSite {const char* file=nullptr;unsigned line=0,scopes=0,scene=0,nested=0;};
    struct EpochProfile {
        unsigned all[EpochResetCount]={},scene[EpochResetCount]={};
        RawSite sites[32]={};
        unsigned siteCount=0,siteOverflow=0;
        bool effectsStarted=false;
    } epochProfile;
    void countRawSite(const char* file,unsigned line){
        if(!rawCounting)return;
        auto& profile=epochProfile;
        unsigned index=0;
        for(;index<profile.siteCount;++index)if(profile.sites[index].file==file&&profile.sites[index].line==line)break;
        if(index==profile.siteCount){
            if(index==sizeof profile.sites/sizeof profile.sites[0]){++profile.siteOverflow;return;}
            profile.sites[index].file=file;profile.sites[index].line=line;++profile.siteCount;
        }
        auto& site=profile.sites[index];
        ++site.scopes;site.scene+=!profile.effectsStarted;site.nested+=rawDepth!=0;
    }
    void resetConstantEpoch(EpochReset reason){
        constantEpoch.invalidate();
        if(rawCounting){++epochProfile.all[unsigned(reason)];if(!epochProfile.effectsStarted)++epochProfile.scene[unsigned(reason)];}
    }
    // Write-through learning. A slot is pending after an untrusted accepted
    // write whose value is stored in its field; the next authoritative read
    // compares. TrustAfter equal round trips trust the slot; one differing or
    // failed read distrusts it for the device lifetime (Reset included).
    enum Slot:unsigned {VertexShaderSlot,PixelShaderSlot,DeclarationSlot,IndicesSlot,StreamSlot,
        TextureSlot=StreamSlot+Streams,SamplerSlot=TextureSlot+Textures,RenderStateSlot=SamplerSlot+Textures*SamplerTypes,
        ViewportSlot=RenderStateSlot+RenderStates,TargetSlot,DepthSlot=TargetSlot+Targets,Slots};
    static constexpr std::uint8_t TrustAfter=8,Distrusted=0xff;
    std::uint8_t trust[Slots]={};bool pending[Slots]={};
    std::uint64_t writeThrough=0,learnedSlots=0,distrustedSlots=0,peeks=0;
    // Bumped by every accepted()/invalidate(). A setter writes through only if
    // nothing else mutated the mirror during its own backend call (re-entry).
    std::uint64_t mutations=0;
    bool active()const{return enabled&&!recording&&!rawDepth;}
    // Same evidence as GetTexture's fast path, borrowed under the caller's
    // draw guard. Unknown stages still need a checked read on the device.
    unsigned heldTextureStages(const void* texture,unsigned& unknown)const{
        static_assert(Textures==16);
        unknown=0xffffu;
        if(!kMirrorBorrowedPeek||!heldByThisThread()||!active())return 0;
        unsigned bound=0;
        for(unsigned i=0;i<Textures;++i)if(textureKnown[i]){
            unknown&=~(1u<<i);
            if(textures[i]==texture)bound|=1u<<i;
        }
        return bound;
    }
    // A material miss is final only if the current scene target cannot
    // trigger a cache resize. Borrow the identity for this held read only.
    IDirect3DBaseTexture9* heldSceneDiffuse(IDirect3DSurface9* scene,UINT width,UINT height)const{
        if(!kMirrorBorrowedPeek||!scene||!width||!height||!heldByThisThread()||!active()||
           targetWrites||viewportWrites||!targetKnown[0]||targets[0]!=scene||!viewportKnown||
           viewport.Width!=width||viewport.Height!=height||!textureKnown[0])return nullptr;
        return textures[0];
    }
    // Match GetSamplerState's known-value path for both axes under the
    // existing draw guard. If either is unknown the caller reads both.
    bool heldDiffuseAddress(DWORD& u,DWORD& v)const{
        if(!heldByThisThread()||!active()||!samplerKnown[0][D3DSAMP_ADDRESSU]||
           !samplerKnown[0][D3DSAMP_ADDRESSV])return false;
        u=samplers[0][D3DSAMP_ADDRESSU];
        v=samplers[0][D3DSAMP_ADDRESSV];
        return true;
    }
    // Called after heldSceneDiffuse under the same draw guard. A partial
    // snapshot must go through the ordinary capture path and its getters.
    bool heldOpaqueMaterial(IDirect3DSurface9* depthSurface,DWORD& u,DWORD& v)const{
        if(!depthSurface||!depthKnown||depth!=depthSurface||!viewportKnown||viewport.X||viewport.Y||
           viewport.Width<8||viewport.Height<8||!heldDiffuseAddress(u,v))return false;
        for(unsigned i=1;i<Targets;++i)if(!targetAbsent[i]&&!targetDeferred(i))return false;
        constexpr D3DRENDERSTATETYPE disabled[]={D3DRS_ALPHATESTENABLE,D3DRS_ALPHABLENDENABLE,
            D3DRS_FOGENABLE,D3DRS_SRGBWRITEENABLE,D3DRS_DITHERENABLE,D3DRS_SCISSORTESTENABLE};
        for(auto key:disabled)if(!renderStateKnown[key]||renderStates[key])return false;
        return true;
    }
    bool knownAlphaDepthWriter()const{
        return heldByThisThread()&&active()&&
            renderStateKnown[D3DRS_ALPHATESTENABLE]&&renderStates[D3DRS_ALPHATESTENABLE]&&
            renderStateKnown[D3DRS_ALPHABLENDENABLE]&&!renderStates[D3DRS_ALPHABLENDENABLE]&&
            renderStateKnown[D3DRS_ZWRITEENABLE]&&renderStates[D3DRS_ZWRITEENABLE];
    }
    bool knownIndexedStreamZero(IDirect3DVertexShader9* shader,IDirect3DVertexDeclaration9* layout)const{
        return heldByThisThread()&&active()&&vertexShaderKnown&&vertexShader==shader&&
            declarationKnown&&declaration==layout&&indicesKnown&&streams[0].known&&frequencyKnown[0]&&frequency[0]==1;
    }
    struct TargetWrite {
        DeviceMirror* mirror;unsigned slot;
        // A single RT setter cannot populate another empty slot. Keep those
        // proofs; unknown writes (Reset/state blocks) still invalidate all.
        void clear(){if(slot<Targets)mirror->targetAbsent[slot]=false;else std::memset(mirror->targetAbsent,0,sizeof mirror->targetAbsent);}
        explicit TargetWrite(DeviceMirror* p,unsigned changedSlot=Targets):mirror(p),slot(changedSlot){++mirror->targetWrites;clear();}
        ~TargetWrite(){clear();--mirror->targetWrites;}
    };
    bool targetDeferred(unsigned slot)const{return slot<Targets&&(deferredTargetMask&(1u<<slot));}
    static bool unmarkState(D3DRENDERSTATETYPE type){
        const auto key=unsigned(type);
        return (key>=NorthlightNameStencil::StencilEnable&&key<=NorthlightNameStencil::StencilWriteMask)||
            key==NorthlightNameStencil::TwoSidedStencilMode;
    }
    void logicalUnmarkState(D3DRENDERSTATETYPE state,DWORD value){
        renderStates[state]=value;
        renderStateKnown[state]=true;
        forget(RenderStateSlot+unsigned(state));
        if(synced)synced->renderState(unsigned(state));
    }
    bool finishDeferredUnmark(){
        const unsigned count=deferredUnmarkCount;
        if(!count)return true;
        const auto writes=deferredUnmark;
        auto* device=deferredUnmarkDevice;
        deferredUnmarkCount=0;
        restoringUnmark=true;
        bool ok=true;
        for(unsigned i=0;i<count;++i){
            const auto& write=writes[i];
            ok=SUCCEEDED(device->SetRenderState(write.state,write.logical))&&ok;
        }
        restoringUnmark=false;
        unmarkStatesRestored+=count;
        if(!ok)++unmarkRestoreFailures;
        return ok;
    }
    bool finishNormalPair(){
#ifdef NORTHLIGHT_M2_BATCH
        finishInstances();
#endif
        if(!normalPair.backend)return true;
        const auto run=normalPair;normalPair={};
        const auto serial=mutations;
        bool ok=SUCCEEDED(run.backend->SetPixelShader(run.pixel))||SUCCEEDED(run.backend->SetPixelShader(run.pixel));
        ok=(SUCCEEDED(run.backend->SetVertexShader(run.vertex))||SUCCEEDED(run.backend->SetVertexShader(run.vertex)))&&ok;
        run.release();++normalPairRestores;
        if(ok&&serial==mutations)return true;
        invalidate(EpochReset::FailedCall);return false;
    }
    bool finishDeferredTargets(MaterialRunState::Reason reason=MaterialRunState::Boundary,bool preserveMaterial=false){
        if(normalPair.backend&&!finishNormalPair())return false;
        if(materialRun.busy&&!preserveMaterial)return false;
        if(!preserveMaterial&&materialRun.backend&&!materialRun.drain(*this,reason))return false;
        if(!finishDeferredUnmark()){invalidate();return false;}
        if(!deferredTargetMask)return true;
        TargetWrite write(this);
        while(deferredTargetMask){
            const auto slot=unsigned(__builtin_ctz(deferredTargetMask));
            deferredTargetMask&=~(1u<<slot);
            deferredTargets[slot]=nullptr;
            if(FAILED(deferredTargetDevice->SetRenderTarget(slot,nullptr))){
                invalidate();
                return false;
            }
        }
        return true;
    }
    bool heldByThisThread()const{return MirrorGuard::heldByThisThread(gate);} /* 0.3.180 (C1): the in-place epoch source's precondition */
    // Borrow for the current draw. Consume before a write or gate release.
    const FloatRow* borrowKnownVertexFloats(unsigned first,unsigned count) const {
        if(!heldByThisThread()||!active()||!count||first>=VsFloat||count>VsFloat-first||!allKnown(vsFloatKnown+first,count))return nullptr;
        return vsFloat+first;
    }
    // Accepted, active setter whose value is already in the slot's field.
    // Scalar slots (render/sampler states, viewport) additionally need this
    // exact value proven by an earlier round trip: a backend may normalize or
    // clamp only some values. Pointer bindings are identity-stored as a whole.
    bool written(unsigned slot,std::uint64_t serial,bool valueProven=true){
        if(mutations!=serial){pending[slot]=false;return false;}
        if(kMirrorWriteThrough&&trust[slot]==TrustAfter&&valueProven){pending[slot]=false;++writeThrough;return true;}
        pending[slot]=kMirrorWriteThrough&&trust[slot]!=Distrusted;return false;
    }
    // Proven (slot,value) pairs: exact 64-bit keys (never 0), open addressing,
    // insert-only and bounded; a full table just stops proving new pairs.
    static constexpr unsigned ProvenCapacity=4096,ProvenViewports=64;
    std::uint64_t proven[ProvenCapacity]={};unsigned provenCount=0;
    D3DVIEWPORT9 provenViewport[ProvenViewports]={};unsigned provenViewportCount=0;
    static std::uint64_t pair(unsigned slot,DWORD value){return (std::uint64_t(slot)+1)<<32|value;}
    static unsigned bucket(std::uint64_t key){return unsigned((key*0x9e3779b97f4a7c15ull)>>52)&(ProvenCapacity-1);}
    bool isProven(std::uint64_t key)const{
        for(unsigned i=bucket(key);;i=(i+1)&(ProvenCapacity-1)){if(proven[i]==key)return true;if(!proven[i])return false;}
    }
    void prove(std::uint64_t key){
        if(provenCount>=ProvenCapacity*3/4)return;
        for(unsigned i=bucket(key);;i=(i+1)&(ProvenCapacity-1)){if(proven[i]==key)return;if(!proven[i]){proven[i]=key;++provenCount;return;}}
    }
    bool isProven(const D3DVIEWPORT9& value)const{
        for(unsigned i=0;i<provenViewportCount;++i)if(!std::memcmp(&provenViewport[i],&value,sizeof value))return true;
        return false;
    }
    void prove(const D3DVIEWPORT9& value){if(provenViewportCount<ProvenViewports&&!isProven(value))provenViewport[provenViewportCount++]=value;}
    void forget(unsigned slot){pending[slot]=false;}
    // Authoritative backend read while active: same is false for a failed read.
    void observed(unsigned slot,bool same){
        if(!pending[slot])return;pending[slot]=false;
        if(!same){if(trust[slot]!=Distrusted){trust[slot]=Distrusted;++distrustedSlots;}return;}
        if(trust[slot]<TrustAfter&&++trust[slot]==TrustAfter)++learnedSlots;
    }
    // Callers hold gate, including ALL block Apply, Reset, and disable paths.
    void invalidate(EpochReset reason=EpochReset::Other){
        if(normalPair.backend)finishNormalPair();
        if(materialRun.backend)materialRun.drain(*this,MaterialRunState::Invalidated);
        finishDeferredUnmark();
        resetConstantEpoch(reason);if(synced)synced->clearAll();
        particleDraw.invalidate();
        nPatchKnown=false;programmableVS=false;
        vertexShaderKnown=pixelShaderKnown=declarationKnown=fvfKnown=indicesKnown=viewportKnown=depthKnown=false;
        for(auto& s:streams)s.known=false;
        std::memset(frequencyKnown,0,sizeof frequencyKnown);std::memset(textureKnown,0,sizeof textureKnown);
        std::memset(samplerKnown,0,sizeof samplerKnown);std::memset(renderStateKnown,0,sizeof renderStateKnown);
        std::memset(targetKnown,0,sizeof targetKnown);std::memset(targetAbsent,0,sizeof targetAbsent);std::memset(vsFloatKnown,0,sizeof vsFloatKnown);std::memset(vsFloatWritten,0,sizeof vsFloatWritten);
        std::memset(vsIntKnown,0,sizeof vsIntKnown);std::memset(vsBoolKnown,0,sizeof vsBoolKnown);std::memset(psFloatKnown,0,sizeof psFloatKnown);
        std::memset(pending,0,sizeof pending);++mutations;++invalidations;
    }
    void disable(const char* reason){MirrorGuard lock(gate);finishDeferredTargets();if(enabled){auto callback=beforeDisable;beforeDisable=nullptr;if(callback)callback(disableContext);enabled=false;disableReason=reason;}invalidate();}
    // Fixed-function processing may overwrite the programmable constant banks.
    void afterDraw(bool fixed=false,bool reentered=false,EpochReset reason=EpochReset::FixedDraw){
        if(fixed||!programmableVS||reentered){
            resetConstantEpoch(fixed||!programmableVS?reason:EpochReset::ReentrantDraw);
            if(synced)synced->clearAll();
            std::memset(vsFloatKnown,0,sizeof vsFloatKnown);std::memset(vsFloatWritten,0,sizeof vsFloatWritten);
            std::memset(vsIntKnown,0,sizeof vsIntKnown);std::memset(vsBoolKnown,0,sizeof vsBoolKnown);
        }
    }
};

class MirrorStateBlock final : public IDirect3DStateBlock9 {
    LONG refs=1;IDirect3DStateBlock9* real;IDirect3DDevice9* owner;DeviceMirror* mirror;
public:
    MirrorStateBlock(IDirect3DStateBlock9* block,IDirect3DDevice9* device,DeviceMirror* m)
        :real(block),owner(device),mirror(m){owner->AddRef();}
    ~MirrorStateBlock(){
        {MirrorGuard lock(mirror->gate,MirrorSite::StateBlock);real->Release();}
        owner->Release(); // May destroy the owner and gate: never under its lock.
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDirect3DStateBlock9)){*out=this;AddRef();return S_OK;}
        MirrorGuard lock(mirror->gate,MirrorSite::StateBlock);
        HRESULT hr=real->QueryInterface(id,out);if(SUCCEEDED(hr)&&*out)mirror->disable("state-block-interface");return hr;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{auto n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** out) override{if(!out)return D3DERR_INVALIDCALL;*out=owner;owner->AddRef();return D3D_OK;}
    HRESULT STDMETHODCALLTYPE Capture() override{MirrorGuard lock(mirror->gate,MirrorSite::StateBlock);return mirror->finishDeferredTargets(MaterialRunState::Block)?real->Capture():E_FAIL;}
    HRESULT STDMETHODCALLTYPE Apply() override{
        MirrorGuard lock(mirror->gate,MirrorSite::StateBlock);
        if(!mirror->finishDeferredTargets(MaterialRunState::Block))return E_FAIL;
        DeviceMirror::TargetWrite write(mirror);
        // Also invalidate failures: a backend may have changed part of the state.
        HRESULT hr=real->Apply();mirror->invalidate(DeviceMirror::EpochReset::StateBlock);return hr;
    }
};

class MirrorDevice : public ForwardIDirect3DDevice9 {
protected:
    DeviceMirror* m;
    using Guard=MirrorGuard;
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
    bool privateDesktopEx=false;
    void adaptManagedTexturePool(D3DPOOL& pool,DWORD& usage) const {
        if(privateDesktopEx&&pool==D3DPOOL_MANAGED){
            pool=D3DPOOL_DEFAULT;
            usage|=D3DUSAGE_DYNAMIC;
        }
    }
#endif
    template<class T> static void giveRef(T* p,T** out){if(p)p->AddRef();*out=p;}
    bool accepted(HRESULT hr){++m->mutations;if(FAILED(hr)){m->invalidate(DeviceMirror::EpochReset::FailedCall);return false;}return m->active();}
    HRESULT wrapBlock(HRESULT hr,IDirect3DStateBlock9* block,IDirect3DStateBlock9** out){
        *out=block;
        if(SUCCEEDED(hr)&&block){
            try{*out=new MirrorStateBlock(block,this,m);}
            catch(...){m->disable("state-block-allocation");} // Preserve the successful original API result.
        }
        return hr;
    }
public:
    MirrorDevice(IDirect3DDevice9* device,DeviceMirror* mirror):ForwardIDirect3DDevice9(device),m(mirror){
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
        wchar_t fixture[2]={};
        if(GetEnvironmentVariableW(L"NORTHLIGHT_TEST_PRIVATE_DESKTOP",fixture,2)==1&&fixture[0]==L'1'){
            IDirect3DDevice9Ex* ex=nullptr;
            if(SUCCEEDED(real->QueryInterface(__uuidof(IDirect3DDevice9Ex),reinterpret_cast<void**>(&ex)))){
                privateDesktopEx=true;
                ex->Release();
            }
        }
#endif
    }
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
    HRESULT STDMETHODCALLTYPE CreateTexture(UINT width,UINT height,UINT levels,DWORD usage,D3DFORMAT format,
        D3DPOOL pool,IDirect3DTexture9** out,HANDLE* shared) override{
        adaptManagedTexturePool(pool,usage);
        return real->CreateTexture(width,height,levels,usage,format,pool,out,shared);
    }
    HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT width,UINT height,UINT depth,UINT levels,DWORD usage,
        D3DFORMAT format,D3DPOOL pool,IDirect3DVolumeTexture9** out,HANDLE* shared) override{
        adaptManagedTexturePool(pool,usage);
        return real->CreateVolumeTexture(width,height,depth,levels,usage,format,pool,out,shared);
    }
    HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT size,UINT levels,DWORD usage,D3DFORMAT format,
        D3DPOOL pool,IDirect3DCubeTexture9** out,HANDLE* shared) override{
        adaptManagedTexturePool(pool,usage);
        return real->CreateCubeTexture(size,levels,usage,format,pool,out,shared);
    }
#endif
    // Setters: failure invalidates everything; an accepted write outside
    // recording/raw scopes stores its value and becomes known only for a
    // trusted slot (written()). Null resources never write through: backends
    // differ on null stream/target/depth/index reads (retention, NOTFOUND).
    HRESULT STDMETHODCALLTYPE SetVertexShader(IDirect3DVertexShader9* value) override{
        Guard lock(m->gate);NorthlightParticleDraw::State::Write decision(m->particleDraw,true,true);
        if(m->normalPair.backend&&!m->finishNormalPair())return E_FAIL;
        const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetVertexShader(value);m->vertexShaderKnown=false;
        if(accepted(hr)){m->programmableVS=m->mutations==serial&&value!=nullptr;m->vertexShader=value;m->vertexShaderKnown=m->written(DeviceMirror::VertexShaderSlot,serial);}else m->forget(DeviceMirror::VertexShaderSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetVertexShader(IDirect3DVertexShader9** out) override{
        Guard lock(m->gate);if(out&&m->active()&&m->vertexShaderKnown){++m->answered;giveRef(m->vertexShader,out);return D3D_OK;}
        if(m->normalPair.backend&&!m->finishNormalPair())return E_FAIL;
        ++m->forwarded;const auto serial=m->mutations;HRESULT hr=real->GetVertexShader(out);
        if(out&&m->active()&&m->mutations==serial){m->observed(DeviceMirror::VertexShaderSlot,SUCCEEDED(hr)&&*out==m->vertexShader);m->programmableVS=SUCCEEDED(hr)&&*out!=nullptr;if(SUCCEEDED(hr)){m->vertexShader=*out;m->vertexShaderKnown=true;m->particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;}}
        else if(m->mutations!=serial){m->programmableVS=m->vertexShaderKnown=false;m->forget(DeviceMirror::VertexShaderSlot);m->particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* value) override{
        Guard lock(m->gate);NorthlightParticleDraw::State::Write decision(m->particleDraw,true,true);
        if(m->normalPair.backend&&!m->finishNormalPair())return E_FAIL;
        const std::uint64_t serial=m->mutations+1;++m->pixelShaderWrites;HRESULT hr=real->SetPixelShader(value);--m->pixelShaderWrites;m->pixelShaderKnown=false;
        if(accepted(hr)){m->pixelShader=value;m->pixelShaderKnown=m->written(DeviceMirror::PixelShaderSlot,serial);}else m->forget(DeviceMirror::PixelShaderSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetPixelShader(IDirect3DPixelShader9** out) override{
        Guard lock(m->gate);if(out&&m->active()&&!m->pixelShaderWrites&&!m->targetWrites&&m->pixelShaderKnown){++m->answered;giveRef(m->pixelShader,out);return D3D_OK;}
        if(m->normalPair.backend&&!m->finishNormalPair())return E_FAIL;
        const auto serial=m->mutations;++m->forwarded;HRESULT hr=real->GetPixelShader(out);
        if(out&&m->active()&&!m->pixelShaderWrites&&!m->targetWrites&&m->mutations==serial){m->observed(DeviceMirror::PixelShaderSlot,SUCCEEDED(hr)&&*out==m->pixelShader);if(SUCCEEDED(hr)){m->pixelShader=*out;m->pixelShaderKnown=true;m->particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetVertexDeclaration(IDirect3DVertexDeclaration9* value) override{
        Guard lock(m->gate);const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetVertexDeclaration(value);m->declarationKnown=false;m->fvfKnown=false;
        if(accepted(hr)&&value){m->declaration=value;m->declarationKnown=m->written(DeviceMirror::DeclarationSlot,serial);}else m->forget(DeviceMirror::DeclarationSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetVertexDeclaration(IDirect3DVertexDeclaration9** out) override{
        Guard lock(m->gate);if(out&&m->active()&&m->declarationKnown){++m->answered;giveRef(m->declaration,out);return D3D_OK;}
        ++m->forwarded;HRESULT hr=real->GetVertexDeclaration(out);
        if(out&&m->active()){m->observed(DeviceMirror::DeclarationSlot,SUCCEEDED(hr)&&*out==m->declaration);if(SUCCEEDED(hr)){m->declaration=*out;m->declarationKnown=true;}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetIndices(IDirect3DIndexBuffer9* value) override{
        Guard lock(m->gate);const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetIndices(value);m->indicesKnown=false;
        if(accepted(hr)&&value){m->indices=value;m->indicesKnown=m->written(DeviceMirror::IndicesSlot,serial);}else m->forget(DeviceMirror::IndicesSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetIndices(IDirect3DIndexBuffer9** out) override{
        Guard lock(m->gate);if(out&&m->active()&&m->indicesKnown){++m->answered;giveRef(m->indices,out);return D3D_OK;}
        ++m->forwarded;HRESULT hr=real->GetIndices(out);
        if(out&&m->active()){m->observed(DeviceMirror::IndicesSlot,SUCCEEDED(hr)&&*out==m->indices);if(SUCCEEDED(hr)){m->indices=*out;m->indicesKnown=true;}}return hr;
    }
    // FVF aliases the declaration in both directions and never writes through.
    HRESULT STDMETHODCALLTYPE SetFVF(DWORD value) override{Guard lock(m->gate);HRESULT hr=real->SetFVF(value);m->fvfKnown=m->declarationKnown=false;m->forget(DeviceMirror::DeclarationSlot);accepted(hr);return hr;}
    HRESULT STDMETHODCALLTYPE GetFVF(DWORD* out) override{
        Guard lock(m->gate);if(out&&m->active()&&m->fvfKnown){++m->answered;*out=m->fvf;return D3D_OK;}
        ++m->forwarded;HRESULT hr=real->GetFVF(out);if(out&&SUCCEEDED(hr)&&m->active()){m->fvf=*out;m->fvfKnown=true;}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetStreamSource(UINT n,IDirect3DVertexBuffer9* b,UINT offset,UINT stride) override{
        Guard lock(m->gate);const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetStreamSource(n,b,offset,stride);const bool slot=n<DeviceMirror::Streams;if(slot)m->streams[n].known=false;
        if(accepted(hr)&&slot&&b){auto& s=m->streams[n];s.buffer=b;s.offset=offset;s.stride=stride;s.known=m->written(DeviceMirror::StreamSlot+n,serial);}
        else if(slot)m->forget(DeviceMirror::StreamSlot+n);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetStreamSource(UINT n,IDirect3DVertexBuffer9** out,UINT* offset,UINT* stride) override{
        Guard lock(m->gate);bool valid=n<DeviceMirror::Streams&&out&&offset&&stride;
        if(valid&&m->active()&&m->streams[n].known){auto& s=m->streams[n];++m->answered;giveRef(s.buffer,out);*offset=s.offset;*stride=s.stride;return D3D_OK;}
        ++m->forwarded;HRESULT hr=real->GetStreamSource(n,out,offset,stride);
        if(valid&&m->active()){auto& s=m->streams[n];m->observed(DeviceMirror::StreamSlot+n,SUCCEEDED(hr)&&*out==s.buffer&&*offset==s.offset&&*stride==s.stride);
            if(SUCCEEDED(hr)){s.buffer=*out;s.offset=*offset;s.stride=*stride;s.known=true;}}return hr;
    }
    // Backends normalize/validate frequencies differently: read-through only.
    HRESULT STDMETHODCALLTYPE SetStreamSourceFreq(UINT n,UINT value) override{Guard lock(m->gate);HRESULT hr=real->SetStreamSourceFreq(n,value);if(n<DeviceMirror::Streams)m->frequencyKnown[n]=false;accepted(hr);return hr;}
    HRESULT STDMETHODCALLTYPE GetStreamSourceFreq(UINT n,UINT* out) override{
        Guard lock(m->gate);bool valid=n<DeviceMirror::Streams&&out;
        if(valid&&m->active()&&m->frequencyKnown[n]){++m->answered;*out=m->frequency[n];return D3D_OK;}
        ++m->forwarded;HRESULT hr=real->GetStreamSourceFreq(n,out);if(valid&&SUCCEEDED(hr)&&m->active()){m->frequency[n]=*out;m->frequencyKnown[n]=true;}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetTexture(DWORD stage,IDirect3DBaseTexture9* t) override{
        Guard lock(m->gate);const bool slot=stage<DeviceMirror::Textures;
#ifdef NORTHLIGHT_M2_BATCH
        if(stage==MaterialRunState::Stage&&m->materialRun.batchNormal&&
           !m->materialRun.drain(*m,MaterialRunState::Boundary))return E_FAIL;
#endif
        NorthlightParticleDraw::State::Write decision(m->particleDraw,slot);
        if(m->synced)m->synced->texture(stage);const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetTexture(stage,t);if(slot)m->textureKnown[stage]=false;
        if(accepted(hr)&&slot){m->textures[stage]=t;m->textureKnown[stage]=m->written(DeviceMirror::TextureSlot+stage,serial);}else if(slot)m->forget(DeviceMirror::TextureSlot+stage);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetTexture(DWORD stage,IDirect3DBaseTexture9** out) override{
        Guard lock(m->gate);bool valid=stage<DeviceMirror::Textures&&out;
        if(valid&&m->active()&&m->textureKnown[stage]){++m->answered;giveRef(m->textures[stage],out);return D3D_OK;}
#ifdef NORTHLIGHT_M2_BATCH
        if(stage==MaterialRunState::Stage&&m->materialRun.batchNormal&&
           !m->materialRun.drain(*m,MaterialRunState::Boundary))return E_FAIL;
#endif
        ++m->forwarded;HRESULT hr=real->GetTexture(stage,out);
        if(valid&&m->active()){m->observed(DeviceMirror::TextureSlot+stage,SUCCEEDED(hr)&&*out==m->textures[stage]);if(SUCCEEDED(hr)){m->textures[stage]=*out;m->textureKnown[stage]=true;}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetSamplerState(DWORD n,D3DSAMPLERSTATETYPE type,DWORD value) override{
        Guard lock(m->gate);
        if(m->materialRun.touches(n,type)&&!m->materialRun.drain(*m,MaterialRunState::SamplerWrite))return E_FAIL;
        if(m->synced)m->synced->sampler(n,unsigned(type));const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetSamplerState(n,type,value);const bool slot=n<DeviceMirror::Textures&&unsigned(type)<DeviceMirror::SamplerTypes;
        if(slot)m->samplerKnown[n][type]=false;const unsigned id=slot?DeviceMirror::SamplerSlot+n*DeviceMirror::SamplerTypes+unsigned(type):0;
        if(accepted(hr)&&slot){m->samplers[n][type]=value;m->samplerKnown[n][type]=m->written(id,serial,m->isProven(DeviceMirror::pair(id,value)));}else if(slot)m->forget(id);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetSamplerState(DWORD n,D3DSAMPLERSTATETYPE type,DWORD* out) override{
        Guard lock(m->gate);bool valid=n<DeviceMirror::Textures&&unsigned(type)<DeviceMirror::SamplerTypes&&out;
        if(valid&&m->active()&&m->samplerKnown[n][type]){++m->answered;*out=m->samplers[n][type];return D3D_OK;}
        if(m->materialRun.touches(n,type)&&!m->materialRun.drain(*m,MaterialRunState::SamplerRead))return E_FAIL;
        ++m->forwarded;HRESULT hr=real->GetSamplerState(n,type,out);
        if(valid&&m->active()){const unsigned id=DeviceMirror::SamplerSlot+n*DeviceMirror::SamplerTypes+unsigned(type);const bool same=SUCCEEDED(hr)&&*out==m->samplers[n][type];
            if(same&&m->pending[id])m->prove(DeviceMirror::pair(id,*out));m->observed(id,same);
            if(SUCCEEDED(hr)){m->samplers[n][type]=*out;m->samplerKnown[n][type]=true;}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE type,DWORD value) override{
        Guard lock(m->gate);const unsigned particleSlot=NorthlightParticleDraw::blendSlot(type);
        NorthlightParticleDraw::State::Write decision(m->particleDraw,particleSlot!=0);
        if(m->deferredUnmarkCount&&DeviceMirror::unmarkState(type)&&!m->finishDeferredUnmark()){m->invalidate();return E_FAIL;}
        if(m->synced)m->synced->renderState(unsigned(type));const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetRenderState(type,value);const bool slot=unsigned(type)<DeviceMirror::RenderStates;
        if(slot)m->renderStateKnown[type]=false;
        // Vendor command states (RESZ/ATOC etc.) may have implicit side effects.
        const bool vendor=type==D3DRS_POINTSIZE||type==D3DRS_ADAPTIVETESS_Y;
        // The audited DXVK path only changes point size or copies the bound
        // depth to texture zero. Neither operation changes other bindings.
        const bool knownResolve=type==D3DRS_POINTSIZE&&m->dxvkResolvePointSize&&!m->recording&&
            (value==0x3f800000||value==0x7fa05000);
        if(vendor&&!knownResolve)m->invalidate(DeviceMirror::EpochReset::VendorState);
        if(accepted(hr)&&slot&&!vendor){m->renderStates[type]=value;const unsigned id=DeviceMirror::RenderStateSlot+unsigned(type);m->renderStateKnown[type]=m->written(id,serial,m->isProven(DeviceMirror::pair(id,value)));}
        else if(slot)m->forget(DeviceMirror::RenderStateSlot+unsigned(type));
        if(particleSlot)m->particleDraw.blend(particleSlot,value,m->renderStateKnown[type]);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE type,DWORD* out) override{
        Guard lock(m->gate);bool valid=unsigned(type)<DeviceMirror::RenderStates&&out;
        if(valid&&m->active()&&m->renderStateKnown[type]){++m->answered;*out=m->renderStates[type];return D3D_OK;}
        if(m->deferredUnmarkCount&&DeviceMirror::unmarkState(type)&&!m->finishDeferredUnmark()){m->invalidate();return E_FAIL;}
        ++m->forwarded;HRESULT hr=real->GetRenderState(type,out);
        if(valid&&m->active()){const unsigned id=DeviceMirror::RenderStateSlot+unsigned(type);const bool same=SUCCEEDED(hr)&&*out==m->renderStates[type];
            if(same&&m->pending[id])m->prove(DeviceMirror::pair(id,*out));m->observed(id,same);
            if(SUCCEEDED(hr)){m->renderStates[type]=*out;m->renderStateKnown[type]=true;
                if(const unsigned particleSlot=NorthlightParticleDraw::blendSlot(type))m->particleDraw.blend(particleSlot,*out,true);}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetViewport(const D3DVIEWPORT9* value) override{
        Guard lock(m->gate);if(m->synced)m->synced->viewport();const std::uint64_t serial=m->mutations+1;++m->viewportWrites;HRESULT hr=real->SetViewport(value);--m->viewportWrites;m->viewportKnown=false;
        if(accepted(hr)&&value){m->viewport=*value;m->viewportKnown=m->written(DeviceMirror::ViewportSlot,serial,m->isProven(*value));}else m->forget(DeviceMirror::ViewportSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetViewport(D3DVIEWPORT9* out) override{
        Guard lock(m->gate);if(out&&m->active()&&!m->viewportWrites&&!m->targetWrites&&m->viewportKnown){++m->answered;*out=m->viewport;return D3D_OK;}
        const auto serial=m->mutations;++m->forwarded;HRESULT hr=real->GetViewport(out);
        if(out&&m->active()&&!m->viewportWrites&&!m->targetWrites&&m->mutations==serial){const bool same=SUCCEEDED(hr)&&!std::memcmp(out,&m->viewport,sizeof m->viewport);
            if(same&&m->pending[DeviceMirror::ViewportSlot])m->prove(*out);m->observed(DeviceMirror::ViewportSlot,same);if(SUCCEEDED(hr)){m->viewport=*out;m->viewportKnown=true;}}return hr;
    }
    // Target 0 implicitly resets viewport (and scissor): never computed here.
    HRESULT STDMETHODCALLTYPE SetRenderTarget(DWORD n,IDirect3DSurface9* value) override{
        Guard lock(m->gate);
        const bool reuse=m->targetDeferred(n)&&value==m->deferredTargets[n]&&m->active()&&!m->targetWrites;
        if(reuse){
            m->deferredTargetMask&=~(1u<<n);m->deferredTargets[n]=nullptr;
            ++(m->deferredModelNormal[n]?m->modelNormalTargetReuses:m->coverageTargetReuses);
        }
        else if(!m->finishDeferredTargets(MaterialRunState::Boundary,true))return E_FAIL;
        DeviceMirror::TargetWrite write(m,n);
        if(n==0&&m->synced)m->synced->viewport(); /* target 0 resets the viewport */const std::uint64_t serial=m->mutations+1;HRESULT hr=reuse?D3D_OK:real->SetRenderTarget(n,value);const bool slot=n<DeviceMirror::Targets;if(slot)m->targetKnown[n]=false;
        if(n==0){m->viewportKnown=false;m->forget(DeviceMirror::ViewportSlot);}
        if(accepted(hr)&&slot&&value){m->targets[n]=value;m->targetKnown[n]=m->written(DeviceMirror::TargetSlot+n,serial);}else if(slot)m->forget(DeviceMirror::TargetSlot+n);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetRenderTarget(DWORD n,IDirect3DSurface9** out) override{
        Guard lock(m->gate);bool valid=n<DeviceMirror::Targets&&out;
        if(valid&&m->targetDeferred(n)){++m->answered;*out=nullptr;return D3DERR_NOTFOUND;}
        if(valid&&m->active()&&!m->targetWrites&&m->targetKnown[n]){++m->answered;giveRef(m->targets[n],out);return m->targets[n]?D3D_OK:D3DERR_NOTFOUND;}
        const auto serial=m->mutations;++m->forwarded;HRESULT hr=real->GetRenderTarget(n,out);
        if(valid&&m->active()&&!m->targetWrites&&m->mutations==serial){m->observed(DeviceMirror::TargetSlot+n,SUCCEEDED(hr)&&*out==m->targets[n]);if(SUCCEEDED(hr)&&*out){m->targets[n]=*out;m->targetKnown[n]=true;}}return hr;
    }
    HRESULT STDMETHODCALLTYPE SetDepthStencilSurface(IDirect3DSurface9* value) override{
        Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Boundary,true))return E_FAIL;const std::uint64_t serial=m->mutations+1;HRESULT hr=real->SetDepthStencilSurface(value);m->depthKnown=false;
        if(accepted(hr)&&value){m->depth=value;m->depthKnown=m->written(DeviceMirror::DepthSlot,serial);}else m->forget(DeviceMirror::DepthSlot);return hr;
    }
    HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface9** out) override{
        Guard lock(m->gate);if(out&&m->active()&&m->depthKnown){++m->answered;giveRef(m->depth,out);return m->depth?D3D_OK:D3DERR_NOTFOUND;}
        ++m->forwarded;HRESULT hr=real->GetDepthStencilSurface(out);
        if(out&&m->active()){m->observed(DeviceMirror::DepthSlot,SUCCEEDED(hr)&&*out==m->depth);if(SUCCEEDED(hr)&&*out){m->depth=*out;m->depthKnown=true;}}return hr;
    }
    // Borrowed identities for immediate internal checks (no COM reference):
    // valid only while the binding is unchanged, so callers must finish using
    // the pointer before any device write. False means "use the Get* method".
    bool peekRenderTarget(DWORD n,IDirect3DSurface9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||n>=DeviceMirror::Targets||!m->active()||!m->targetKnown[n]||!m->targets[n])return false;
        ++m->answered;++m->peeks;out=m->targets[n];return true;
    }
    bool peekPixelShader(IDirect3DPixelShader9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||!m->active()||!m->pixelShaderKnown||m->pixelShaderWrites||m->targetWrites||!m->pixelShader)return false;
        ++m->answered;++m->peeks;out=m->pixelShader;return true;
    }
    // 0.3.196 (task 12): the mirror holds no reference (Set* stores raw pointers), so a borrowed shader/texture pointer is valid only while it stays bound.
    bool peekVertexShader(IDirect3DVertexShader9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||!m->active()||!m->vertexShaderKnown||!m->vertexShader)return false;
        ++m->answered;++m->peeks;out=m->vertexShader;return true;
    }
    bool peekVertexDeclaration(IDirect3DVertexDeclaration9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||!m->active()||!m->declarationKnown||!m->declaration)return false;
        ++m->answered;++m->peeks;out=m->declaration;return true;
    }
    bool peekTexture(DWORD stage,IDirect3DBaseTexture9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||stage>=DeviceMirror::Textures||!m->active()||!m->textureKnown[stage]||!m->textures[stage])return false;
        ++m->answered;++m->peeks;out=m->textures[stage];return true;
    }
    bool peekDepthStencilSurface(IDirect3DSurface9*& out){
        Guard lock(m->gate);if(!kMirrorBorrowedPeek||!m->active()||!m->depthKnown||!m->depth)return false;
        ++m->answered;++m->peeks;out=m->depth;return true;
    }
    // Writes refresh previously observed registers. They never establish Get*
    // support: pure-device/unsupported getter errors must still reach backend.
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantF(UINT start,const float* data,UINT count) override{
        Guard lock(m->gate);const auto serial=m->mutations+1;if(m->synced)m->synced->vsFloat(start,count);HRESULT hr=real->SetVertexShaderConstantF(start,data,count);
        if(SUCCEEDED(hr)&&m->active())m->constantEpoch.writeFloat(start,count);
        const bool store=accepted(hr),unchanged=m->mutations==serial;
        if(store&&!unchanged)std::memset(m->vsFloatWritten,0,sizeof m->vsFloatWritten);
        if(store&&data&&start<DeviceMirror::VsFloat){
            const UINT copied=count<DeviceMirror::VsFloat-start?count:DeviceMirror::VsFloat-start;
            if(unchanged){std::memcpy(m->vsFloat[start],data,size_t(copied)*4*sizeof(float));
                if(m->vsFloatWriteObservation)std::memset(m->vsFloatWritten+start,1,copied);
            }else{
                // An inner call may have changed the bank after the outer write.
                std::memset(m->vsFloatKnown+start,0,copied);
            }
        }return hr;
    }
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantF(UINT start,float* out,UINT count) override{
        Guard lock(m->gate);bool valid=out&&count&&start<DeviceMirror::VsFloat&&count<=DeviceMirror::VsFloat-start;
        const bool known=valid&&m->active()&&allKnown(m->vsFloatKnown+start,count);
        if(known){++m->answered;std::memcpy(out,m->vsFloat[start],size_t(count)*4*sizeof(float));return D3D_OK;}
        ++m->forwarded;const auto serial=m->mutations;HRESULT hr=real->GetVertexShaderConstantF(start,out,count);
        if(valid&&SUCCEEDED(hr)&&m->active()&&m->mutations==serial){std::memcpy(m->vsFloat[start],out,size_t(count)*4*sizeof(float));for(UINT i=0;i<count;++i)m->vsFloatKnown[start+i]=true;}
        else if(valid&&m->mutations!=serial)std::memset(m->vsFloatKnown+start,0,count);return hr;
    }
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantI(UINT start,const int* data,UINT count) override{
        Guard lock(m->gate);HRESULT hr=real->SetVertexShaderConstantI(start,data,count);
        if(SUCCEEDED(hr)&&m->active())m->constantEpoch.writeInt(count);
        if(accepted(hr)&&data&&start<DeviceMirror::Ints){const UINT copied=count<DeviceMirror::Ints-start?count:DeviceMirror::Ints-start;std::memcpy(m->vsInt[start],data,size_t(copied)*4*sizeof(int));}return hr;
    }
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantI(UINT start,int* out,UINT count) override{
        Guard lock(m->gate);bool valid=out&&count&&start<DeviceMirror::Ints&&count<=DeviceMirror::Ints-start;
        const bool known=valid&&m->active()&&allKnown(m->vsIntKnown+start,count);
        if(known){++m->answered;std::memcpy(out,m->vsInt[start],size_t(count)*4*sizeof(int));return D3D_OK;}
        ++m->forwarded;const auto serial=m->mutations;HRESULT hr=real->GetVertexShaderConstantI(start,out,count);
        if(valid&&SUCCEEDED(hr)&&m->active()&&m->mutations==serial){
            std::memcpy(m->vsInt[start],out,size_t(count)*4*sizeof(int));
            std::memset(m->vsIntKnown+start,1,count);
        }else if(valid&&m->mutations!=serial)std::memset(m->vsIntKnown+start,0,count);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantB(UINT start,const WINBOOL* data,UINT count) override{
        Guard lock(m->gate);HRESULT hr=real->SetVertexShaderConstantB(start,data,count);
        if(SUCCEEDED(hr)&&m->active())m->constantEpoch.writeBool(count);
        if(accepted(hr)&&data&&start<DeviceMirror::Bools){const UINT copied=count<DeviceMirror::Bools-start?count:DeviceMirror::Bools-start;for(UINT i=0;i<copied;++i)m->vsBoolKnown[start+i]=false;}return hr;
    }
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantB(UINT start,WINBOOL* out,UINT count) override{
        Guard lock(m->gate);bool valid=out&&count&&start<DeviceMirror::Bools&&count<=DeviceMirror::Bools-start;
        const bool known=valid&&m->active()&&allKnown(m->vsBoolKnown+start,count);
        if(known){++m->answered;std::memcpy(out,m->vsBool+start,size_t(count)*1*sizeof(WINBOOL));return D3D_OK;}
        ++m->forwarded;const auto serial=m->mutations;HRESULT hr=real->GetVertexShaderConstantB(start,out,count);
        if(valid&&SUCCEEDED(hr)&&m->active()&&m->mutations==serial){
            std::memcpy(m->vsBool+start,out,size_t(count)*1*sizeof(WINBOOL));
            std::memset(m->vsBoolKnown+start,1,count);
        }else if(valid&&m->mutations!=serial)std::memset(m->vsBoolKnown+start,0,count);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SetPixelShaderConstantF(UINT start,const float* data,UINT count) override{
        Guard lock(m->gate);
        if(m->materialRun.overlaps(start,count)&&!m->materialRun.drain(*m,MaterialRunState::BankWrite))return E_FAIL;
        const auto serial=m->mutations+1;
        if(m->synced)m->synced->psFloat(start,count);HRESULT hr=real->SetPixelShaderConstantF(start,data,count);
        if(accepted(hr)&&data&&start<DeviceMirror::PsFloat){const UINT copied=count<DeviceMirror::PsFloat-start?count:DeviceMirror::PsFloat-start;if(m->mutations==serial)std::memcpy(m->psFloat[start],data,size_t(copied)*4*sizeof(float));else std::memset(m->psFloatKnown+start,0,copied);}return hr;
    }
    HRESULT STDMETHODCALLTYPE GetPixelShaderConstantF(UINT start,float* out,UINT count) override{
        Guard lock(m->gate);bool valid=out&&count&&start<DeviceMirror::PsFloat&&count<=DeviceMirror::PsFloat-start;
        const bool known=valid&&m->active()&&allKnown(m->psFloatKnown+start,count);
        if(known){++m->answered;std::memcpy(out,m->psFloat[start],size_t(count)*4*sizeof(float));return D3D_OK;}
        if(m->materialRun.overlaps(start,count)&&!m->materialRun.drain(*m,MaterialRunState::BankRead))return E_FAIL;
        ++m->forwarded;const auto serial=m->mutations;HRESULT hr=real->GetPixelShaderConstantF(start,out,count);
        if(valid&&SUCCEEDED(hr)&&m->active()&&m->mutations==serial){
            std::memcpy(m->psFloat[start],out,size_t(count)*4*sizeof(float));
            std::memset(m->psFloatKnown+start,1,count);
        }else if(valid&&m->mutations!=serial)std::memset(m->psFloatKnown+start,0,count);
        return hr;
    }
    bool constantStamp(NorthlightConstantEpoch::Stamp& out){
        // Only the typed first read requests the existing-gate certificate.
        const bool held=out.requestHeld&&MirrorGuard::heldByThisThread(m->gate);Guard lock(m->gate);out=m->constantEpoch.stamp(m->active());out.held=held;return out.valid;
    }
    // Only a caller already holding this gate can retain the returned epoch.
    // Unknown slots fail without copying or invoking the backend.
    bool knownVertexConstantSpan(unsigned start,unsigned count,float* out,NorthlightConstantEpoch::Stamp& stamp){
        if(!MirrorGuard::heldByThisThread(m->gate))return false;
        Guard lock(m->gate);if(!m->active()||!out||!count||start>=DeviceMirror::VsFloat||count>DeviceMirror::VsFloat-start||!allKnown(m->vsFloatKnown+start,count))return false;
        std::memcpy(out,m->vsFloat[start],size_t(count)*4*sizeof(float));stamp=m->constantEpoch.stamp(true);++m->answered;return true;
    }
    // Diagnostic reads use the backend directly and do not warm the cache.
    // Called at a bounded cadence under the same gate as all intercepted writes.
    const char* audit(){
        Guard lock(m->gate);if(!m->active())return nullptr;++m->checks;
        if(m->normalPair.backend&&!m->finishNormalPair())return "normal-pair-restore";
        if(!m->materialRun.drain(*m,MaterialRunState::Audit))return "material-restore";
        if(!m->finishDeferredUnmark()){m->disable("stencil-restore");return "stencil-restore";}
        struct Coverage {DeviceMirror* mirror;std::uint64_t before;
            ~Coverage(){if(mirror->checkedFields==before)++mirror->emptyChecks;}
        } coverage{m,m->checkedFields};
        auto mismatch=[&](const char* field){++m->mismatches;m->disable(field);return field;};
        if(m->vertexShaderKnown){++m->checkedFields;IDirect3DVertexShader9* p=nullptr;HRESULT hr=real->GetVertexShader(&p);bool same=SUCCEEDED(hr)&&p==m->vertexShader;if(p)p->Release();if(!same)return mismatch("vertexShader");}
        if(m->pixelShaderKnown){++m->checkedFields;IDirect3DPixelShader9* p=nullptr;HRESULT hr=real->GetPixelShader(&p);bool same=SUCCEEDED(hr)&&p==m->pixelShader;if(p)p->Release();if(!same)return mismatch("pixelShader");}
        if(m->declarationKnown){++m->checkedFields;IDirect3DVertexDeclaration9* p=nullptr;HRESULT hr=real->GetVertexDeclaration(&p);bool same=SUCCEEDED(hr)&&p==m->declaration;if(p)p->Release();if(!same)return mismatch("declaration");}
        if(m->indicesKnown){++m->checkedFields;IDirect3DIndexBuffer9* p=nullptr;HRESULT hr=real->GetIndices(&p);bool same=SUCCEEDED(hr)&&p==m->indices;if(p)p->Release();if(!same)return mismatch("indices");}
        if(m->fvfKnown){++m->checkedFields;DWORD value=0;if(FAILED(real->GetFVF(&value))||value!=m->fvf)return mismatch("fvf");}
        if(m->nPatchKnown&&!m->nPatchWrites&&!m->targetWrites){++m->checkedFields;const float value=real->GetNPatchMode();if(std::memcmp(&value,&m->nPatchMode,sizeof value))return mismatch("n-patch-mode");}
        if(m->viewportKnown){++m->checkedFields;D3DVIEWPORT9 value={};if(FAILED(real->GetViewport(&value))||std::memcmp(&value,&m->viewport,sizeof value))return mismatch("viewport");}
        for(unsigned i=0;i<DeviceMirror::Streams;++i){
            const auto& s=m->streams[i];if(s.known){++m->checkedFields;IDirect3DVertexBuffer9* p=nullptr;UINT offset=0,stride=0;HRESULT hr=real->GetStreamSource(i,&p,&offset,&stride);bool same=SUCCEEDED(hr)&&p==s.buffer&&offset==s.offset&&stride==s.stride;if(p)p->Release();if(!same)return mismatch("stream");}
            if(m->frequencyKnown[i]){++m->checkedFields;UINT value=0;if(FAILED(real->GetStreamSourceFreq(i,&value))||value!=m->frequency[i])return mismatch("frequency");}
        }
        for(unsigned i=0;i<DeviceMirror::Textures;++i){
            if(m->textureKnown[i]){++m->checkedFields;IDirect3DBaseTexture9* p=nullptr;HRESULT hr=real->GetTexture(i,&p);bool same=SUCCEEDED(hr)&&p==m->textures[i];if(p)p->Release();if(!same)return mismatch("texture");}
            for(unsigned j=0;j<DeviceMirror::SamplerTypes;++j)if(m->samplerKnown[i][j]){++m->checkedFields;DWORD value=0;if(FAILED(real->GetSamplerState(i,D3DSAMPLERSTATETYPE(j),&value))||value!=m->samplers[i][j])return mismatch("sampler");}
        }
        for(unsigned i=0;i<DeviceMirror::RenderStates;++i)if(m->renderStateKnown[i]){++m->checkedFields;DWORD value=0;if(FAILED(real->GetRenderState(D3DRENDERSTATETYPE(i),&value))||value!=m->renderStates[i])return mismatch("renderState");}
        for(unsigned i=0;i<DeviceMirror::Targets;++i)if(m->targetKnown[i]||m->targetAbsent[i]){++m->checkedFields;IDirect3DSurface9* p=nullptr;HRESULT hr=real->GetRenderTarget(i,&p);bool same=m->targetAbsent[i]?!p&&(SUCCEEDED(hr)||hr==D3DERR_NOTFOUND):SUCCEEDED(hr)&&p==m->targets[i];if(p)p->Release();if(!same)return mismatch("target");}
        if(m->depthKnown){++m->checkedFields;IDirect3DSurface9* p=nullptr;HRESULT hr=real->GetDepthStencilSurface(&p);bool same=SUCCEEDED(hr)&&p==m->depth;if(p)p->Release();if(!same)return mismatch("depth");}
        for(unsigned begin=0;begin<DeviceMirror::VsFloat;){
            if(!m->vsFloatKnown[begin]){++begin;continue;}unsigned end=begin+1;while(end<DeviceMirror::VsFloat&&m->vsFloatKnown[end])++end;
            ++m->checkedFields;m->checkedRegisters+=end-begin;float values[DeviceMirror::VsFloat*4];
            if(FAILED(real->GetVertexShaderConstantF(begin,values,end-begin))||std::memcmp(values,m->vsFloat[begin],(end-begin)*4*sizeof(float)))return mismatch("vsFloat");begin=end;
        }
        for(unsigned begin=0;begin<DeviceMirror::Ints;){
            if(!m->vsIntKnown[begin]){++begin;continue;}unsigned end=begin+1;while(end<DeviceMirror::Ints&&m->vsIntKnown[end])++end;
            ++m->checkedFields;m->checkedRegisters+=end-begin;int values[DeviceMirror::Ints*4];
            if(FAILED(real->GetVertexShaderConstantI(begin,values,end-begin))||std::memcmp(values,m->vsInt[begin],(end-begin)*4*sizeof(int)))return mismatch("vsInt");begin=end;
        }
        for(unsigned begin=0;begin<DeviceMirror::Bools;){
            if(!m->vsBoolKnown[begin]){++begin;continue;}unsigned end=begin+1;while(end<DeviceMirror::Bools&&m->vsBoolKnown[end])++end;
            ++m->checkedFields;m->checkedRegisters+=end-begin;WINBOOL values[DeviceMirror::Bools*1];
            if(FAILED(real->GetVertexShaderConstantB(begin,values,end-begin))||std::memcmp(values,m->vsBool+begin,(end-begin)*1*sizeof(WINBOOL)))return mismatch("vsBool");begin=end;
        }
        for(unsigned begin=0;begin<DeviceMirror::PsFloat;){
            if(!m->psFloatKnown[begin]){++begin;continue;}unsigned end=begin+1;while(end<DeviceMirror::PsFloat&&m->psFloatKnown[end])++end;
            ++m->checkedFields;m->checkedRegisters+=end-begin;float values[DeviceMirror::PsFloat*4];
            if(FAILED(real->GetPixelShaderConstantF(begin,values,end-begin))||std::memcmp(values,m->psFloat[begin],(end-begin)*4*sizeof(float)))return mismatch("psFloat");begin=end;
        }
        return nullptr;
    }
    HRESULT STDMETHODCALLTYPE BeginStateBlock() override{
        Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Block))return E_FAIL;HRESULT hr=real->BeginStateBlock();m->invalidate(DeviceMirror::EpochReset::StateBlock);if(SUCCEEDED(hr))m->recording=true;else m->disable("state-block-begin-failed");return hr;
    }
    HRESULT STDMETHODCALLTYPE EndStateBlock(IDirect3DStateBlock9** out) override{
        Guard lock(m->gate);if(!out){HRESULT hr=real->EndStateBlock(out);m->disable("state-block-end-null");return hr;}
        IDirect3DStateBlock9* block=nullptr;HRESULT hr=real->EndStateBlock(&block);m->invalidate(DeviceMirror::EpochReset::StateBlock);
        if(SUCCEEDED(hr))m->recording=false;else m->disable("state-block-end-failed");
        return wrapBlock(hr,block,out);
    }
    HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type,IDirect3DStateBlock9** out) override{
        Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Block))return E_FAIL;if(!out)return real->CreateStateBlock(type,out);
        IDirect3DStateBlock9* block=nullptr;HRESULT hr=real->CreateStateBlock(type,&block);return wrapBlock(hr,block,out);
    }
    HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE type,UINT count,const void* data,UINT stride) override{
        Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Draw))return E_FAIL;const bool fixed=!m->programmableVS;const auto serial=m->mutations;HRESULT hr=real->DrawPrimitiveUP(type,count,data,stride);m->afterDraw(fixed,m->mutations!=serial);m->streams[0].known=false;m->forget(DeviceMirror::StreamSlot);accepted(hr);return hr;
    }
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type,UINT minimum,UINT vertices,UINT count,const void* indices,D3DFORMAT format,const void* data,UINT stride) override{
        Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Draw))return E_FAIL;const bool fixed=!m->programmableVS;const auto serial=m->mutations;HRESULT hr=real->DrawIndexedPrimitiveUP(type,minimum,vertices,count,indices,format,data,stride);m->afterDraw(fixed,m->mutations!=serial);m->streams[0].known=false;m->indicesKnown=false;m->forget(DeviceMirror::StreamSlot);m->forget(DeviceMirror::IndicesSlot);accepted(hr);return hr;
    }
    HRESULT STDMETHODCALLTYPE DrawPrimitive(D3DPRIMITIVETYPE type,UINT start,UINT count) override{Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Draw))return E_FAIL;const bool fixed=!m->programmableVS;const auto serial=m->mutations;HRESULT hr=real->DrawPrimitive(type,start,count);m->afterDraw(fixed,m->mutations!=serial);accepted(hr);return hr;}
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE type,INT base,UINT minimum,UINT vertices,UINT start,UINT count) override{Guard lock(m->gate);if(!m->finishDeferredTargets(MaterialRunState::Draw))return E_FAIL;const bool fixed=!m->programmableVS;const auto serial=m->mutations;
#ifdef NORTHLIGHT_M2_RECEIVER
        ++m->indexedIssues;
#endif
        HRESULT hr=real->DrawIndexedPrimitive(type,base,minimum,vertices,start,count);m->afterDraw(fixed,m->mutations!=serial);accepted(hr);return hr;}
    HRESULT STDMETHODCALLTYPE ProcessVertices(UINT source,UINT destination,UINT count,IDirect3DVertexBuffer9* buffer,IDirect3DVertexDeclaration9* decl,DWORD flags) override{Guard lock(m->gate);if(m->normalPair.backend&&!m->finishNormalPair())return E_FAIL;HRESULT hr=real->ProcessVertices(source,destination,count,buffer,decl,flags);m->afterDraw(true,false,DeviceMirror::EpochReset::ProcessVertices);accepted(hr);return hr;}
    HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* params) override{
        Guard lock(m->gate);
        m->finishDeferredTargets();
        DeviceMirror::TargetWrite write(m);
        m->invalidate(DeviceMirror::EpochReset::DeviceReset);
        HRESULT hr;
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
        IDirect3DDevice9Ex* ex=nullptr;
        if(privateDesktopEx&&params&&params->Windowed&&
           SUCCEEDED(real->QueryInterface(__uuidof(IDirect3DDevice9Ex),reinterpret_cast<void**>(&ex)))){
            // ResetEx clears size and count on return. The game uses the requested window parameters.
            auto copy=*params;
            hr=ex->ResetEx(&copy,nullptr);
            ex->Release();
        }else
#endif
            hr=real->Reset(params);
        m->invalidate(DeviceMirror::EpochReset::DeviceReset);
        if(SUCCEEDED(hr))m->recording=false;
        return hr;
    }
    // A setter may fail after changing state, or normalize its argument.
    // Learn the returned mode only between writes, including raw/state-block writes.
    HRESULT STDMETHODCALLTYPE SetNPatchMode(float segments) override{
        Guard lock(m->gate);
        ++m->nPatchWrites;
        m->nPatchKnown=false;
        const HRESULT hr=real->SetNPatchMode(segments);
        --m->nPatchWrites;
        accepted(hr);
        return hr;
    }
    float STDMETHODCALLTYPE GetNPatchMode() override{
        Guard lock(m->gate);
        if(m->active()&&!m->targetWrites&&!m->nPatchWrites&&m->nPatchKnown){
            ++m->answered;
            return m->nPatchMode;
        }
        ++m->forwarded;
        const auto serial=m->mutations;
        const float value=real->GetNPatchMode();
        if(m->active()&&!m->targetWrites&&!m->nPatchWrites&&serial==m->mutations){
            m->nPatchMode=value;
            m->nPatchKnown=true;
        }
        return value;
    }
    HRESULT STDMETHODCALLTYPE SetSoftwareVertexProcessing(WINBOOL value) override{
        Guard lock(m->gate);
        if(m->materialRun.backend&&!m->materialRun.drain(*m,MaterialRunState::Boundary))return E_FAIL;
        HRESULT hr=real->SetSoftwareVertexProcessing(value);m->invalidate();return hr;
    }
};

// Extension calls share cache + lock but do not re-enter game hooks or wrap
// resources. Lifetime is enclosed by Device and its internal state-block pools.
class ExtensionDevice final : public MirrorDevice {
    LONG refs=1;
#ifndef NORTHLIGHT_DEVICE_MIRROR_TEST_API
    std::mutex warmShaderLock;
    std::unordered_map<const DWORD*,Microsoft::WRL::ComPtr<IDirect3DVertexShader9>> warmVertexShaders;
    std::unordered_map<const DWORD*,Microsoft::WRL::ComPtr<IDirect3DPixelShader9>> warmPixelShaders;
public:
    HRESULT warmShader(const DWORD* code,bool vertex){
        std::lock_guard<std::mutex> lock(warmShaderLock);
        if(vertex)return real->CreateVertexShader(code,warmVertexShaders[code].ReleaseAndGetAddressOf());
        return real->CreatePixelShader(code,warmPixelShaders[code].ReleaseAndGetAddressOf());
    }
    HRESULT STDMETHODCALLTYPE CreateVertexShader(const DWORD* code,IDirect3DVertexShader9** out) override {
        indexedBarrier();
        {
            std::lock_guard<std::mutex> lock(warmShaderLock);
            const auto shader=warmVertexShaders.find(code);
            if(out&&shader!=warmVertexShaders.end()&&shader->second)return shader->second.CopyTo(out);
        }
        return real->CreateVertexShader(code,out);
    }
    HRESULT STDMETHODCALLTYPE CreatePixelShader(const DWORD* code,IDirect3DPixelShader9** out) override {
        indexedBarrier();
        {
            std::lock_guard<std::mutex> lock(warmShaderLock);
            const auto shader=warmPixelShaders.find(code);
            if(out&&shader!=warmPixelShaders.end()&&shader->second)return shader->second.CopyTo(out);
        }
        return real->CreatePixelShader(code,out);
    }
#endif
public:
    class RawScope;
    // Preserve the complete receiver mark across intervening game state restores.
    static constexpr D3DRENDERSTATETYPE IndexedStencilKeys[]={
        D3DRS_STENCILENABLE,D3DRS_STENCILREF,D3DRS_STENCILWRITEMASK,D3DRS_STENCILPASS,
        D3DRS_STENCILFUNC,D3DRS_STENCILFAIL,D3DRS_STENCILZFAIL,D3DRS_TWOSIDEDSTENCILMODE};
    using IndexedStencil=std::array<DWORD,std::size(IndexedStencilKeys)>;
private:
    // Only the owning thread may bypass the per-call gate. Other callers take
    // the normal MirrorDevice path; shared rawDepth is never read lock-free.
    static inline thread_local RawScope* currentRaw=nullptr;
    static inline thread_local ExtensionDevice* indexedPairOwner=nullptr;
    void* indexedPairContext=nullptr;
    void(*indexedPairFlush)(void*,const char*,unsigned)=nullptr;
    bool(*indexedPairAllowsFloats)(void*,UINT,const float*,UINT)=nullptr;
    bool(*indexedPairAllowsTexture)(void*,DWORD,IDirect3DBaseTexture9*)=nullptr;
    IndexedStencil indexedStencil{};
    unsigned indexedStencilChanges=0;
    bool rawActive()const;
    void materializeIndexedStencil(){
        const unsigned changes=indexedStencilChanges;
        indexedStencilChanges=0;
        for(unsigned i=0;i<indexedStencil.size();++i)
            if(changes&(1u<<i))MirrorDevice::SetRenderState(IndexedStencilKeys[i],indexedStencil[i]);
    }
    void indexedBarrier(const char* site=__builtin_FUNCTION(),unsigned line=__builtin_LINE()){
        if(indexedPairOwner!=this)return;
#ifdef NORTHLIGHT_M2_BATCH
        if(m->drainInstances){
            m->drainInstances=nullptr;m->instanceOwner=nullptr;
            indexedPairOwner=nullptr;
        }
#endif
        indexedPairFlush(indexedPairContext,site,line);
        if(indexedStencilChanges)materializeIndexedStencil();
    }
    void indexedRaster(D3DRENDERSTATETYPE state){
        if(indexedPairOwner!=this)return;
        if(indexedPairAllowsTexture||indexedStencilSlot(state)==indexedStencil.size())indexedBarrier("SetRenderState[id]",unsigned(state));
        else if(indexedStencilChanges)materializeIndexedStencil();
    }
    void indexedFloats(UINT first,const float* values,UINT count){
        if(indexedPairOwner==this&&(!indexedPairAllowsFloats||!indexedPairAllowsFloats(indexedPairContext,first,values,count)))indexedBarrier();
    }
    void indexedTexture(DWORD stage,IDirect3DBaseTexture9* texture){
        if(indexedPairOwner==this&&(!indexedPairAllowsTexture||!indexedPairAllowsTexture(indexedPairContext,stage,texture)))indexedBarrier();
    }
public:
    static unsigned indexedStencilSlot(D3DRENDERSTATETYPE state){
        for(unsigned i=0;i<std::size(IndexedStencilKeys);++i)if(IndexedStencilKeys[i]==state)return i;
        return std::size(IndexedStencilKeys);
    }
    // Only the indexed replay scope owns a deferred mark. The physical mirror
    // remains unchanged until a draw or another extension operation needs it.
    bool beginIndexedStencil(const IndexedStencil& values,unsigned changes){
        if(indexedPairOwner!=this||indexedPairAllowsTexture||indexedStencilChanges||!changes||!m->active())return false;
        indexedStencil=values;indexedStencilChanges=changes;
        return true;
    }
    unsigned endIndexedStencil(){
        const unsigned changes=indexedStencilChanges;
        indexedStencilChanges=0;
        return changes;
    }
    bool pendingIndexedStencil(IndexedStencil& values)const{
        if(indexedPairOwner!=this||!indexedStencilChanges||!m->active())return false;
        values=indexedStencil;return true;
    }
    void observeIndexedStencil(D3DRENDERSTATETYPE state){
        if(indexedPairOwner==this&&indexedStencilChanges&&indexedStencilSlot(state)<indexedStencil.size())
            materializeIndexedStencil();
    }
    template<class Draw> HRESULT indexedPairBindings(Draw draw){
        // The batch owns the physical stencil. Its temporary pixel/MRT binds
        // must neither reenter the flush nor materialize the next draw's mark.
        struct Restore {ExtensionDevice* owner;~Restore(){indexedPairOwner=owner;}} restore{indexedPairOwner};
        indexedPairOwner=nullptr;
        return draw();
    }
    void setIndexedPair(void* context,void(*flush)(void*,const char*,unsigned),bool(*allowsFloats)(void*,UINT,const float*,UINT),
                        bool(*allowsTexture)(void*,DWORD,IDirect3DBaseTexture9*)=nullptr){
        m->finishDeferredTargets();
        indexedPairContext=context;indexedPairFlush=flush;indexedPairAllowsFloats=allowsFloats;
        indexedPairAllowsTexture=allowsTexture;
        indexedPairOwner=flush?this:nullptr;
    }
    // 0.3.192 (CS): "raw" callers (the renderer's own work) run on the thread that executes the Device: the game
    // thread on the direct path, the replay thread in stream mode. The gate's owner is that same thread either way.
    class RawScope {
        friend class ExtensionDevice;
        ExtensionDevice* device;
        MirrorGuard lock; // 0.3.180 (D0): a member, released after the destructor body as before
        RawScope* previous;
    public:
        explicit RawScope(ExtensionDevice& owner,const char* file=__builtin_FILE(),unsigned line=__builtin_LINE())
            :device(&owner),lock(owner.m->gate,MirrorSite::Raw),previous(currentRaw){
            owner.indexedBarrier(file,line);
            owner.m->finishDeferredTargets(MaterialRunState::Raw);
            owner.m->countRawSite(file,line);
            owner.m->invalidate(DeviceMirror::EpochReset::RawEnter);++owner.m->rawDepth;++owner.m->rawScopes;
            currentRaw=this;
        }
        RawScope(const RawScope&)=delete;RawScope& operator=(const RawScope&)=delete;
        ~RawScope(){
            // Construct before SavedState so restoration runs while suspended.
            // Never restore enabled/recording: an escape or control failure may
            // have permanently disabled caching while this scope was active.
            device->m->invalidate(DeviceMirror::EpochReset::RawExit);--device->m->rawDepth;currentRaw=previous;
        }
    };
#include "extension_raw_methods.inl"

    ExtensionDevice(IDirect3DDevice9* device,DeviceMirror* mirror):MirrorDevice(device,mirror){}
    // Only the active instance owner can retain its hidden programs while a
    // group is queued. Other indexed passes and deferred stencil writes split it.
    bool canResumeModels()const{
#ifdef NORTHLIGHT_M2_BATCH
        return indexedPairOwner==this&&m->drainInstances&&m->instanceOwner==this&&!indexedStencilChanges;
#else
        return false;
#endif
    }
    // The caller checks the retained programs and sole auxiliary attachment.
    // Installing a material batch still requires an idle pair.
    bool retainedNormalState(bool resumeModels=false)const{
        return m->heldByThisThread()&&m->active()&&m->gate.exclusive.load(std::memory_order_relaxed)&&
            (indexedPairOwner!=this||(resumeModels&&canResumeModels()))&&!rawActive()&&!m->targetWrites&&!m->pixelShaderWrites&&
            !m->materialRun.backend&&!m->materialRun.busy&&!m->deferredUnmarkCount&&m->programmableVS&&
            m->normalPair.backend==real&&m->deferredTargetDevice==real;
    }
#ifdef NORTHLIGHT_M2_BATCH
    // Arm only after copying the pose from the current draw. The replay
    // window permits no intervening commands except VS float writes.
    void armModelInstances(void* context,void(*flush)(void*,const char*,unsigned),
                           bool(*allows)(void*,UINT,const float*,UINT)){
        indexedPairContext=context;indexedPairFlush=flush;indexedPairAllowsFloats=allows;
        indexedPairAllowsTexture=nullptr;
        indexedPairOwner=this;
        m->instanceOwner=this;
        m->drainInstances=[](void* self){static_cast<ExtensionDevice*>(self)->indexedBarrier("instanceEnd");};
    }
    // A material batch never borrows a pose from a previous draw.
    // The logical game binding at stage 14 must have been observed empty.
    bool parkModelBatch(const MaterialRunState::Bindings& state,IDirect3DBaseTexture9* normal){
        constexpr unsigned stage=MaterialRunState::Stage;
        if(!normal||!retainedNormalState()||!m->targetDeferred(1)||m->materialRun.disabled)return false;
        if(!m->textureKnown[stage]){
            const auto serial=m->mutations;
            IDirect3DBaseTexture9* physical=nullptr;
            const auto hr=real->GetTexture(stage,&physical);
            const bool same=SUCCEEDED(hr)&&physical==normal;
            if(physical)physical->Release();
            if(!same||serial!=m->mutations)return false;
        }else if(m->textures[stage]!=normal)return false;
        if(!parkMaterialRun(state,1))return false;
        m->materialRun.batchNormal=normal;
        m->textureKnown[stage]=true;m->textures[stage]=nullptr;
        m->forget(DeviceMirror::TextureSlot+stage);
        if(m->synced)m->synced->texture(stage);
        return true;
    }
    // The logical pixel rows are owned by park() until an overlapping write
    // drains the run. Unmodified sampler slots can still change in isolation,
    // so compare all eight logical values, including the ones outside mask.
    // The draw still has to resolve its current shader pair and pass
    // continueModelBatch() before it can touch the physical bindings.
    bool heldModelState(IDirect3DSurface9* color,IDirect3DSurface9* depth,const D3DVIEWPORT9& viewport,
                        DWORD zfunc,bool scissor,const float* material)const{
        const auto& run=m->materialRun;
        if(!kMirrorBorrowedPeek||!m->heldByThisThread()||!m->active()||!run.batchNormal||
           run.backend!=real||run.busy||run.disabled||
           (indexedPairOwner==this&&!canResumeModels())||
           m->normalPair.backend!=real||!m->vertexShaderKnown||!m->pixelShaderKnown||
           m->targetWrites||m->viewportWrites||m->pixelShaderWrites||m->deferredUnmarkCount||
           !m->targetDeferred(3)||!m->targetKnown[0]||m->targets[0]!=color||!m->depthKnown||m->depth!=depth||
           !m->viewportKnown||std::memcmp(&viewport,&m->viewport,sizeof viewport))return false;
        const auto is=[&](D3DRENDERSTATETYPE key,DWORD value){
            return m->renderStateKnown[key]&&m->renderStates[key]==value;
        };
        if(!is(D3DRS_COLORWRITEENABLE3,15)||!is(D3DRS_ALPHABLENDENABLE,FALSE)||!is(D3DRS_ALPHATESTENABLE,FALSE)||
           !is(D3DRS_FOGENABLE,FALSE)||!is(D3DRS_SRGBWRITEENABLE,FALSE)||!is(D3DRS_ZFUNC,zfunc)||
           !is(D3DRS_ZENABLE,D3DZB_TRUE)||!is(D3DRS_ZWRITEENABLE,TRUE)||!is(D3DRS_SCISSORTESTENABLE,DWORD(scissor))||
           !m->renderStateKnown[D3DRS_STENCILENABLE]||(m->renderStates[D3DRS_STENCILENABLE]&&
           (!is(D3DRS_STENCILFUNC,D3DCMP_ALWAYS)||!is(D3DRS_TWOSIDEDSTENCILMODE,FALSE))))return false;
        const auto& packet=run.values;
        if(std::memcmp(packet.material.data(),material,MaterialRunState::Rows*16))return false;
        for(unsigned i=0;i<packet.keys.size();++i){
            const auto key=unsigned(packet.keys[i]);
            constexpr auto stage=MaterialRunState::Stage;
            if(key>=DeviceMirror::SamplerTypes||!m->samplerKnown[stage][key]||
               m->samplers[stage][key]!=packet.oldSampler[i])return false;
        }
        return true;
    }
    // A hit retains both auxiliary targets, both programs, the constant bank
    // and all eight sampler states. The normal texture alone may vary. Every
    // geometry, lighting, pose and stencil command still executes in order.
    enum class ModelBatch { Miss, Ready, Failed };
    ModelBatch continueModelBatch(IDirect3DVertexShader9* vertex,IDirect3DPixelShader9* pixel,
                                  IDirect3DVertexShader9* installedVS,IDirect3DPixelShader9* installedPS,
                                  IDirect3DSurface9* normalRT,IDirect3DSurface9* materialRT,
                                  IDirect3DBaseTexture9* normal,const MaterialRunState::Bindings& next){
        auto& run=m->materialRun;
        const auto& pair=m->normalPair;
        constexpr unsigned stage=MaterialRunState::Stage;
        if(!normal||!run.batchNormal||run.backend!=real||run.busy||run.disabled||
           !m->heldByThisThread()||!m->active()||!m->gate.exclusive.load(std::memory_order_relaxed)||
           (indexedPairOwner==this&&!m->drainInstances)||rawActive()||m->targetWrites||m->pixelShaderWrites||m->viewportWrites||
           m->deferredUnmarkCount||!m->programmableVS||!m->textureKnown[stage]||m->textures[stage]||
           pair.backend!=real||!m->vertexShaderKnown||!m->pixelShaderKnown||
           pair.vertex!=vertex||pair.pixel!=pixel||m->vertexShader!=vertex||m->pixelShader!=pixel||
           pair.installedVertex!=installedVS||pair.installedPixel!=installedPS||
           m->deferredTargetDevice!=real||m->deferredTargetMask!=((1u<<1)|(1u<<3))||
           m->deferredTargets[1]!=normalRT||m->deferredTargets[3]!=materialRT||
           !m->deferredModelNormal[1]||m->deferredModelNormal[3]||
           (&next!=&run.values&&!run.sameBatch(next)))return ModelBatch::Miss;
        if(run.batchNormal!=normal){
            m->finishInstances();
            if(run.disabled||run.backend!=real||!run.batchNormal)return ModelBatch::Failed;
            const auto serial=m->mutations;
            const auto hr=real->SetTexture(stage,normal);
            if(FAILED(hr)||m->mutations!=serial){
                m->invalidate(DeviceMirror::EpochReset::FailedCall);
                return ModelBatch::Failed;
            }
            run.batchNormal=normal;
        }
        ++run.length;++run.reused;
        if(run.length>run.longest)run.longest=run.length;
        return ModelBatch::Ready;
    }
    bool endModelBatch(){
        return !m->materialRun.batchNormal||m->materialRun.drain(*m,MaterialRunState::DifferentMaterial);
    }
    bool verifyModelBatch(const MaterialRunState::Bindings& state,IDirect3DBaseTexture9* normal){
        float bank[MaterialRunState::Rows*4];
        if(FAILED(real->GetPixelShaderConstantF(state.base,bank,MaterialRunState::Rows))||
           std::memcmp(bank,state.material.data(),sizeof bank))return false;
        for(unsigned i=0;i<state.keys.size();++i){
            DWORD value=0;
            if(FAILED(real->GetSamplerState(MaterialRunState::Stage,state.keys[i],&value))||
               value!=state.newSampler[i])return false;
        }
        IDirect3DBaseTexture9* current=nullptr;
        const auto hr=real->GetTexture(MaterialRunState::Stage,&current);
        const bool same=SUCCEEDED(hr)&&current==normal;
        if(current)current->Release();
        return same;
    }
#endif
    HRESULT retainedNormalDraw(D3DPRIMITIVETYPE type,INT base,UINT minimum,UINT vertices,UINT start,UINT count){
        Guard lock(m->gate);
        const auto serial=m->mutations;
#ifdef NORTHLIGHT_M2_RECEIVER
        ++m->indexedIssues;
#endif
        const auto hr=real->DrawIndexedPrimitive(type,base,minimum,vertices,start,count);
        m->afterDraw(false,serial!=m->mutations);accepted(hr);
        return hr;
    }
    template<size_t N> bool reuseUnmark(const NorthlightNameStencil::Set (&states)[N],DWORD (&previous)[N]){
        if(!m->deferredUnmarkCount||!m->heldByThisThread()||!m->active()||indexedPairOwner==this)return false;
        for(size_t i=0;i<N;++i){
            if(!m->renderStateKnown[states[i].state])return false;
            previous[i]=m->renderStates[states[i].state];
        }
        for(unsigned i=0;i<m->deferredUnmarkCount;++i){
            const auto& write=m->deferredUnmark[i];
            m->logicalUnmarkState(write.state,write.physical);
        }
        m->unmarkStatesReused+=m->deferredUnmarkCount;
        m->deferredUnmarkCount=0;
        ++m->mutations;
        ++m->unmarkRunsReused;
        return true;
    }
    // A programmable draw does not invalidate stencil. If no setter or
    // nested scope changed the mirror, reuse the exact same delta list.
    bool resumeUnmark(unsigned count,std::uint64_t serial){
        if(!count||count>m->deferredUnmark.size()||m->mutations!=serial||m->deferredUnmarkCount||m->restoringUnmark||
           m->deferredUnmarkDevice!=real||!m->active()||!m->gate.exclusive.load(std::memory_order_relaxed)||
           indexedPairOwner==this||!m->heldByThisThread())return false;
        for(unsigned i=0;i<count;++i){
            const auto& write=m->deferredUnmark[i];
            m->logicalUnmarkState(write.state,write.logical);
        }
        m->deferredUnmarkCount=count;
        ++m->mutations;
        return true;
    }
    // Keep only the states the temporary unmark draw actually changed. The
    // mirror continues to expose the game's state between game draws.
    template<size_t N> bool deferUnmark(const NorthlightNameStencil::Set (&states)[N],const DWORD (&previous)[N]){
        static_assert(N<=8);
        if(m->deferredUnmarkCount||m->restoringUnmark||!m->heldByThisThread()||!m->gate.exclusive.load(std::memory_order_relaxed)||
            !m->active()||indexedPairOwner==this)return false;
        const auto serial=m->mutations;
        unsigned count=0;
        for(size_t i=0;i<N;++i){
            const auto type=D3DRENDERSTATETYPE(states[i].state);
            DWORD value=0;
            if(m->renderStateKnown[type])value=m->renderStates[type];
            else if(FAILED(MirrorDevice::GetRenderState(type,&value)))return false;
            if(value!=states[i].value)return false;
            if(previous[i]!=value)m->deferredUnmark[count++]={type,previous[i],value};
        }
        if(!count||!m->active()||m->mutations!=serial)return false;
        for(unsigned i=0;i<count;++i){
            const auto& write=m->deferredUnmark[i];
            m->logicalUnmarkState(write.state,write.logical);
        }
        m->deferredUnmarkDevice=real;
        m->deferredUnmarkCount=count;
        ++m->mutations;
        return true;
    }
    bool claimMaterialRun(const MaterialRunState::Bindings& bindings,unsigned& length,bool& reused,
                          unsigned* samplerWrites=nullptr,unsigned* rollbackMask=nullptr){
        reused=false;length=1;
        if(!m->materialRun.backend)return true;
        reused=m->materialRun.claim(*m,bindings,length,samplerWrites,rollbackMask);
        if(reused)return true;
        return m->materialRun.drain(*m,MaterialRunState::DifferentMaterial);
    }
    bool parkMaterialRun(const MaterialRunState::Bindings& bindings,unsigned length){
        return indexedPairOwner!=this&&m->gate.exclusive.load(std::memory_order_relaxed)&&
            m->materialRun.park(*m,real,bindings,length);
    }
    bool transitionNormalPair(bool park,IDirect3DVertexShader9* vertex,IDirect3DPixelShader9* pixel,
                              IDirect3DVertexShader9* vs,IDirect3DPixelShader9* ps){
        if(!m->heldByThisThread()||!m->active()||!m->gate.exclusive.load(std::memory_order_relaxed)||
           indexedPairOwner==this||m->targetWrites||m->pixelShaderWrites||m->materialRun.backend||
           !vertex||!pixel||!vs||!ps||!m->vertexShaderKnown||!m->pixelShaderKnown)return false;
        auto& pending=m->normalPair;
        if(park){
            if(pending.backend||m->vertexShader!=vs||m->pixelShader!=ps)return false;
            vertex->AddRef();pixel->AddRef();
            pending={real,vertex,vs,pixel,ps};
            m->vertexShader=vertex;m->pixelShader=pixel;
        }else{
            if(pending.backend!=real||pending.vertex!=vertex||pending.pixel!=pixel||
               pending.installedVertex!=vs||pending.installedPixel!=ps||
               m->vertexShader!=vertex||m->pixelShader!=pixel)return false;
            m->vertexShader=vs;m->pixelShader=ps;
            const auto prior=pending;pending={};prior.release();++m->normalPairReuses;
        }
        ++m->mutations;m->particleDraw.shaders=NorthlightParticleDraw::State::Shaders::Dirty;
        return true;
    }
    HRESULT releaseAuxiliaryTarget(unsigned slot,IDirect3DSurface9* surface,bool modelNormal){
        // Only the owner of the just-submitted private draw may hide this
        // attachment. In raw/recording mode the backend remains authoritative.
        if(!slot||slot>=DeviceMirror::Targets||!surface||!m->heldByThisThread()||!m->active()||
           m->targetWrites||m->targets[slot]!=surface||indexedPairOwner==this)return SetRenderTarget(slot,nullptr);
        m->deferredTargetDevice=real;
        m->deferredTargets[slot]=surface;
        m->deferredModelNormal[slot]=modelNormal;
        m->deferredTargetMask|=1u<<slot;
        m->targetKnown[slot]=m->targetAbsent[slot]=false;
        m->forget(DeviceMirror::TargetSlot+slot);
        ++m->mutations;
        return D3D_OK;
    }
    void releaseCoverageTarget(unsigned slot,IDirect3DSurface9* surface){releaseAuxiliaryTarget(slot,surface,false);}
    // The enclosing draw owns the gate. A pending indexed batch must see the
    // ordinary setter barrier, even when its current viewport matches.
    bool hasDrawViewport(const D3DVIEWPORT9& viewport)const{
        return m->heldByThisThread()&&m->active()&&indexedPairOwner!=this&&
            !m->targetWrites&&!m->viewportWrites&&m->viewportKnown&&
            std::memcmp(&m->viewport,&viewport,sizeof viewport)==0;
    }
    const DeviceMirror* constantMirror()const{return m;}
    NorthlightConstantEpoch::TrustedSource trustedConstantSource(){
        return NorthlightConstantEpoch::TrustedSource(static_cast<IDirect3DDevice9*>(this),[](void* context,NorthlightConstantEpoch::Stamp& stamp){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->constantStamp(stamp);},[](void* context,unsigned first,unsigned count,float* out,NorthlightConstantEpoch::Stamp& stamp){return static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->knownVertexConstantSpan(first,count,out,stamp);},
            [](void* context,const NorthlightConstantEpoch::Stamp& expected){
                const auto* mirror=static_cast<ExtensionDevice*>(static_cast<IDirect3DDevice9*>(context))->constantMirror();
                return mirror->heldByThisThread()&&mirror->active()&&!mirror->constantEpoch.overflow()&&expected.valid&&
                    NorthlightConstantEpoch::sameWords(expected,mirror->constantEpoch.live());
            });
    }
    // Compare the retained attachments and copy the viewport under one gate.
    // No borrowed COM reference escapes a target write.
    bool knownFrameViewport(IDirect3DSurface9* retained,bool& matches,D3DVIEWPORT9& viewport,
                            IDirect3DSurface9* retainedDepth=nullptr){
        MirrorGuard lock(m->gate,MirrorSite::Device);
        if(!kMirrorBorrowedPeek||!m->active()||m->targetWrites||m->viewportWrites||!m->targetKnown[0]||!m->viewportKnown)return false;
        if(retainedDepth&&!m->depthKnown)return false;
        matches=m->targets[0]==retained&&(!retainedDepth||m->depth==retainedDepth);
        viewport=m->viewport;
        m->answered+=retainedDepth?3:2;
        return true;
    }
    struct MaterialCaptureState {
        D3DVIEWPORT9 viewport;
        IDirect3DSurface9* color;
        IDirect3DSurface9* depth;
        DWORD alphaTest,blend,sourceBlend,destinationBlend;
    };
    // Only return a complete, known snapshot. The caller owns both surfaces.
    bool knownMaterialCaptureState(MaterialCaptureState& out,IDirect3DSurface9** color=nullptr,IDirect3DSurface9** depth=nullptr){
        MirrorGuard lock(m->gate,MirrorSite::Device);
        if(!m->active()||m->targetWrites||m->viewportWrites||!m->viewportKnown||
           !m->targetKnown[0]||!m->targets[0]||!m->depthKnown||!m->depth)return false;
        for(unsigned i=1;i<DeviceMirror::Targets;++i)if(!m->targetAbsent[i]&&!m->targetDeferred(i))return false;
        const auto* known=m->renderStateKnown;
        const auto* values=m->renderStates;
        if(!known[D3DRS_ALPHATESTENABLE]||!known[D3DRS_ALPHABLENDENABLE])return false;
        const DWORD blend=values[D3DRS_ALPHABLENDENABLE];
        if(blend&&(!known[D3DRS_SRCBLEND]||!known[D3DRS_DESTBLEND]))return false;
        out={m->viewport,m->targets[0],m->depth,values[D3DRS_ALPHATESTENABLE],blend,
            blend?values[D3DRS_SRCBLEND]:0,blend?values[D3DRS_DESTBLEND]:0};
        // The mirror still supplies the entire current snapshot. Only the
        // COM references can move from an identical, previously owned pair.
        if(color&&depth&&*color==out.color&&*depth==out.depth){
            *color=nullptr;*depth=nullptr;
        }else{out.color->AddRef();out.depth->AddRef();}
        m->answered+=8+(blend?2:0);
        return true;
    }
    // A complete known-only snapshot; unknown slots retain the normal Get path.
    bool knownRenderStates(const D3DRENDERSTATETYPE* keys,unsigned count,DWORD* out){
        if(!keys||!out)return false;MirrorGuard lock(m->gate,MirrorSite::Device);
        if(!m->active())return false;
        for(unsigned i=0;i<count;++i)if(unsigned(keys[i])>=DeviceMirror::RenderStates||!m->renderStateKnown[keys[i]])return false;
        for(unsigned i=0;i<count;++i)out[i]=m->renderStates[keys[i]];
        m->answered+=count;return true;
    }
    bool emptyAuxiliaryTargets(){
        MirrorGuard lock(m->gate,MirrorSite::Device);
        if(!m->active()||m->targetWrites)return false;
        // Private absence proofs leave public Get* HRESULT/output semantics intact.
        // Every unknown slot needs an authoritative read with initialized output.
        for(unsigned i=1;i<DeviceMirror::Targets;++i){
            if(m->targetAbsent[i]||m->targetDeferred(i)){++m->answered;continue;}
            const auto serial=m->mutations;IDirect3DSurface9* surface=nullptr;++m->forwarded;
            const HRESULT hr=real->GetRenderTarget(i,&surface);const bool absent=!surface&&(SUCCEEDED(hr)||hr==D3DERR_NOTFOUND);
            if(surface)surface->Release();
            if(!m->active()||m->targetWrites||m->mutations!=serial)return false;
            m->targetAbsent[i]=absent;if(!absent)return false;
        }return true;
    }
    // Mask/output slot i corresponds to D3DSAMPLERSTATETYPE(i+1). Unused
    // states need not be known; a failed snapshot leaves the output untouched.
    bool knownSamplerStates(DWORD stage,unsigned mask,DWORD* out){
        if(stage>=DeviceMirror::Textures||!out||(mask>>D3DSAMP_DMAPOFFSET))return false;
        MirrorGuard lock(m->gate,MirrorSite::Device);if(!m->active())return false;
        for(unsigned i=0;i<D3DSAMP_DMAPOFFSET;++i)if((mask&(1u<<i))&&!m->samplerKnown[stage][i+1])return false;
        for(unsigned i=0;i<D3DSAMP_DMAPOFFSET;++i)if(mask&(1u<<i)){out[i]=m->samplers[stage][i+1];++m->answered;}
        return true;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override{
        if(!out)return E_POINTER;
        if(id==__uuidof(IUnknown)||id==__uuidof(IDirect3DDevice9)){*out=this;AddRef();return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{auto n=InterlockedDecrement(&refs);if(!n)delete this;return n;}
};

inline bool ExtensionDevice::rawActive()const{return currentRaw&&currentRaw->device==this;}
