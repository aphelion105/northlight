#pragma once
#include "shader_lookup_table.h"
#include "actor_draw_policy.h"
#include "../core/material_relief_parameters.h"
#include "auto_bump_compiled_shaders.h"
#include "auto_bump_identities.h"
#include "water_shader_patch.h"
#include "auto_bump_vertex_patch.h"
#include "quality_settings.h"
#include "auto_normal_cache.h"
#include "auto_parallax_renderer.h"
#include "auto_displacement_renderer.h"
#include "native_material_capture_patch.h"
#include "material_m2_msaa.h"
#include "gpu_scene.h"
#include "render_thread_probe.h"
#include "shader_constant_usage.h"
#include "replay_constants.h"
#include "device_mirror.h"
#include "model_normal_palette.h"
#include "effect_coverage.h"
#include "../core/mrt_run_profile.h"
#include "material_refusal_profile.h"
#include <optional>
#include <cstdlib>
#include <utility>

// Prototype: one material-height replay per recognised draw; source textures remain intact.
// Included after drop and logf. Original resources stay intact; displacement draws use private subdivided buffers.
class NorthlightAutoBump {
    friend struct MaterialCaptureStateTestAccess;
    friend struct ShaderOptMaterialVariantTestAccess;
    std::shared_ptr<NorthlightGpuScene::Scene> gpuScene;
    IDirect3DDevice9* d;
    ExtensionDevice* drawStateSource=nullptr;
    NorthlightStateBlockPool captureStates;
    void* rasterContext=nullptr;bool(*rasterReader)(void*,const D3DRENDERSTATETYPE*,unsigned,DWORD*)=nullptr;
    void* emptyTargetContext=nullptr;bool(*emptyTargetReader)(void*)=nullptr;
    void* samplerContext=nullptr;bool(*samplerReader)(void*,DWORD,unsigned,DWORD*)=nullptr;
    NorthlightMaterialProfile* profile=nullptr;unsigned profileTag=0,profilePrimitives=0;uint64_t profileConfigFrame=~uint64_t(0);
    NorthlightAutoNormalCache& normals;
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
    MaterialRefusalProfile refusalProfile;
    ModelAdmissionTrial admissionTrial;
#endif
#ifdef _WIN32
    bool earlyModelRefusal=false;
    unsigned skippedModelRefusals=0;
#endif
    NorthlightSharedPOM sharedPOM;
    NorthlightAutoNormalCache::Lease sharedMaps[2];
    NorthlightAutoParallax parallax;
    NorthlightAutoDisplacement displacement;
    // Frame-local replay owns immutable vertex data and the generated map. It
    // never relies on game buffers/textures staying unchanged until the flush.
    static constexpr unsigned DeferredRasterCount=30;
    struct DeferredTexture {
        // Only PS sampler2D resources are admitted: W addressing and the
        // vertex displacement sampler offset cannot affect their samples.
        static constexpr unsigned SamplerMask=((1u<<13)-1)^(1u<<(D3DSAMP_ADDRESSW-1))^(1u<<(D3DSAMP_DMAPOFFSET-1));
        IDirect3DBaseTexture9* texture=nullptr;unsigned stage=0;DWORD sampler[13]={};uint64_t bytes=0;
        DeferredTexture()=default;
        DeferredTexture(const DeferredTexture&)=delete;
        DeferredTexture& operator=(const DeferredTexture&)=delete;
        DeferredTexture(DeferredTexture&& other)noexcept:texture(std::exchange(other.texture,nullptr)),stage(other.stage),bytes(other.bytes){std::copy(std::begin(other.sampler),std::end(other.sampler),sampler);}
        ~DeferredTexture(){drop(texture);}
    };
    struct Deferred {
        IDirect3DVertexShader9* vertex=nullptr;IDirect3DPixelShader9* pixel=nullptr;IDirect3DVertexDeclaration9* declaration=nullptr;
        std::shared_ptr<const NorthlightDrawSnapshot::Mesh> mesh;NorthlightAutoNormalCache::Lease normal;
        float vertexConstants[256*4];unsigned vertexFirst=0,vertexCount=256;std::vector<float> pixelConstants;int vertexInt[64],pixelInt[64];BOOL vertexBool[16],pixelBool[16];
        DWORD states[14],raster[DeferredRasterCount],addressU=0,addressV=0;RECT scissor{};D3DVIEWPORT9 viewport{};unsigned first=0,tag=0,normalStage=14;bool occlusion=false,vertexFloatOnly=false,pixelFloatOnly=false;
        std::vector<DeferredTexture> textures;
        IDirect3DVertexBuffer9* gpuVertex[4]={};IDirect3DIndexBuffer9* gpuIndex=nullptr;NorthlightReplayGPU::Placement placement;
        const Deferred* meshOwner=nullptr;
        NorthlightCaptureMetadata::ReadLease guardedVertex{nullptr,nullptr},guardedIndex{nullptr,nullptr};
        NorthlightDrawSnapshot::Draw sourceDraw;
        UINT sourceOffset=0,sourceStride=0;
        bool resident=false,borrowedPlacement=false,sourceReady=false,splitDepth=false;
        // Only captured spans are consumed. The remaining constant banks need
        // no initialization, including on reuse after a completed flush.
        Deferred(){}
        ~Deferred(){
            if(!borrowedPlacement){for(auto& vb:gpuVertex)drop(vb);drop(gpuIndex);}
            drop(vertex);drop(pixel);drop(declaration);
        }
        bool borrowPlacement(){
            // The first packet owns this exact mesh and its buffers until the
            // ordered flush finishes, including across native cache eviction.
            if(!meshOwner||!meshOwner->resident)return false;
            std::copy_n(meshOwner->gpuVertex,4,gpuVertex);
            gpuIndex=meshOwner->gpuIndex;
            placement=meshOwner->placement;
            borrowedPlacement=true;
            return true;
        }
        void recycle(){
            auto pixels=std::move(pixelConstants);auto bindings=std::move(textures);bindings.clear();
            this->~Deferred();new(this) Deferred;pixelConstants=std::move(pixels);textures=std::move(bindings);
        }
    };
    static constexpr unsigned DeferredScissorState=5,DefaultDeferredPacketLimit=1024;
    static constexpr D3DRENDERSTATETYPE deferredRasterKeys[DeferredRasterCount]={D3DRS_CULLMODE,D3DRS_ZENABLE,D3DRS_ZFUNC,D3DRS_DEPTHBIAS,D3DRS_SLOPESCALEDEPTHBIAS,D3DRS_SCISSORTESTENABLE,D3DRS_MULTISAMPLEANTIALIAS,D3DRS_MULTISAMPLEMASK,D3DRS_CLIPPING,D3DRS_DITHERENABLE,D3DRS_WRAP0,D3DRS_WRAP7,D3DRS_SHADEMODE,D3DRS_FILLMODE,D3DRS_LASTPIXEL,D3DRS_ANTIALIASEDLINEENABLE,D3DRS_WRAP1,D3DRS_WRAP2,D3DRS_WRAP3,D3DRS_WRAP4,D3DRS_WRAP5,D3DRS_WRAP6,D3DRS_WRAP8,D3DRS_WRAP9,D3DRS_WRAP10,D3DRS_WRAP11,D3DRS_WRAP12,D3DRS_WRAP13,D3DRS_WRAP14,D3DRS_WRAP15};
    static_assert(deferredRasterKeys[DeferredScissorState]==D3DRS_SCISSORTESTENABLE);
    NorthlightDrawSnapshot::Frame deferredSnapshots{2u<<20,0};
    NorthlightVertexDeclarations::Cache deferredDeclarations;
    NorthlightModelNormalPalette materialPalette{d};
    unsigned paletteDraws=0,palettePackets=0,paletteShaderRefusals=0,paletteBindRefusals=0;
    unsigned paletteLiftedSaved=0;
    NorthlightGpuScene::NativeClient& deferredGPU=gpuScene->materials;
    unsigned residentDraws=0,uploadDraws=0,placementReuses=0,sourceDraws=0,sourceInvalidated=0;
    unsigned sourcePaletteSaved=0;
    unsigned guardedSourcePackets=0,guardedSourceBarriers=0;
    uint64_t uploadDrawBytes=0;
    unsigned replaySetters=0,replaySkipped=0;
    unsigned captureTargetBinds=0,captureMaskSets=0,stableCaptureFlushes=0,switchedCaptureFlushes=0,nearCapturePackets=0,farCapturePackets=0;
    std::vector<std::unique_ptr<Deferred>> deferred,sparePackets;size_t deferredBytes=0;bool deferredAllowed=false,equalDepthBatchAllowed=false;
    // Packets own the meshes. The sorted index charges each pinned allocation
    // once, including when different actors or materials interleave.
    std::vector<const Deferred*> deferredMeshes;
    unsigned sharedMeshPackets=0;uint64_t sharedMeshBytes=0;
    // The byte limit still bounds mixed scenes with many unique meshes.
    unsigned deferredPacketLimit=DefaultDeferredPacketLimit;size_t deferredByteLimit=8u<<20;
    std::unordered_map<void*,uint64_t> deferredTextures;uint64_t deferredTextureBytes=0;
    // A 1x batch starts with native depth, then reproduces its ordered writes.
    // Depth-changing captures need full opaque coverage; EQUAL is read-only.
    IDirect3DTexture9* singleDepth=nullptr;IDirect3DSurface9* singleDepthSurface=nullptr;
    IDirect3DTexture9* depthScratch=nullptr; // Borrowed from the scene until its next resolve or replacement.
    bool useSceneDepthScratch=false;
    bool singleSampleBatch=false,drawDeferred=false,nativeSubmitted=false;
    unsigned singleSampleQueued=0,equalDepthQueued=0,depthSeeds=0,depthBarriers=0,depthReadOnlySkips=0,singleDepthRetry=0;
#ifdef NORTHLIGHT_MATERIAL_DEPTH_TEST
    bool forceNativeDepthBarriers=false;
#endif
    bool textureWriteGuarded=false;void(*pendingChanged)(void*)=nullptr;void* pendingContext=nullptr;
    NorthlightCaptureMetadata::GuardRead guardSourceRead=nullptr;
    void clearDeferred(){
        for(auto& packet:deferred)if(!memoryPressure&&sparePackets.size()<deferredPacketLimit&&sparePackets.size()<sparePackets.capacity()){
            packet->recycle();sparePackets.push_back(std::move(packet));}
        deferredMeshes.clear();deferred.clear();singleSampleBatch=false;deferredBytes=deferredTextureBytes=0;deferredTextures.clear();if(pendingChanged)pendingChanged(pendingContext);
    }
    unsigned queued=0,flushed=0,deferredFallback=0,deferredDiscarded=0,deferredUnsafe=0,deferredGeometry=0,packetPixelReadsSkipped=0;
    unsigned queuedDomain[4]={},earlyRangeRejected=0,opaqueCoverage=0,packetVertexBankReuses=0;
    unsigned deferredTextureDraws=0,textureBarriers=0,snapshotBudget=0,snapshotStreams=0,textureRefused=0,batchLimit=0;
    bool deferredReport=false;uint64_t deferredReportFrame=0;
    struct DeferredAdmission {
        unsigned eligible=0,sharing=0,prepared=0,noGeometry=0,pixelShader=0,vertexShader=0;
        unsigned singleDomain=0,singleCoverage=0,singleState=0,singleRange=0,singleDepth=0;
    } deferredAdmission;
    float projection[4]={1,1,-1,8};
    float captureToWorld[12]={1,0,0,0,0,1,0,0,0,0,1,0};
    std::uint64_t worldLightStamp=~std::uint64_t(0);
    // Only these states are changed by the replay. A full state block per material
    // copied every shader constant/texture and rebound all MRT/depth surfaces.
    struct ReplayState {
#ifdef NORTHLIGHT_M2_RECEIVER
        NorthlightAutoBump* recycleOwner=nullptr;
#endif
        IDirect3DDevice9* d;
        NorthlightMaterialProfile* profile;
        IDirect3DPixelShader9* pixel=nullptr;
        IDirect3DVertexShader9* vertex;
        IDirect3DSurface9* target=nullptr;
        IDirect3DSurface9* depth=nullptr;
        IDirect3DVertexBuffer9* stream=nullptr;
        IDirect3DIndexBuffer9* indices=nullptr;
        UINT offset=0,stride=0;
        D3DVIEWPORT9 viewport;
        RECT scissor{};DWORD scissorEnabled=FALSE;bool scissorSuspended=false;
        // save() fills every consumed lane before apply() can set changed.
        // Range rejection does not need these restore banks initialized.
        float constant[36];unsigned constantBase=20,constantCount=5,normalStage=2,stateCount=14,stateMask=~0u;
        IDirect3DBaseTexture9* texture2=nullptr,*texture3=nullptr;bool composite=false;
        inline static constexpr D3DSAMPLERSTATETYPE samplerKeys[8]={D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,D3DSAMP_SRGBTEXTURE,D3DSAMP_MAXMIPLEVEL,D3DSAMP_MIPMAPLODBIAS};
        DWORD samplerValues[8],samplerValues3[8];unsigned samplerChanged=0,samplerChanged3=0;
        struct State{D3DRENDERSTATETYPE key;DWORD value,replay;};
        State states[16]={
            {D3DRS_ZWRITEENABLE,0,FALSE},{D3DRS_ALPHATESTENABLE,0,FALSE},
            {D3DRS_FOGENABLE,0,FALSE},{D3DRS_SRGBWRITEENABLE,0,FALSE},
            {D3DRS_COLORWRITEENABLE,0,15},{D3DRS_ALPHABLENDENABLE,0,TRUE},
            {D3DRS_BLENDOP,0,D3DBLENDOP_ADD},{D3DRS_SRCBLEND,0,D3DBLEND_SRCALPHA},
            {D3DRS_DESTBLEND,0,D3DBLEND_INVSRCALPHA},{D3DRS_SEPARATEALPHABLENDENABLE,0,TRUE},
            {D3DRS_BLENDOPALPHA,0,D3DBLENDOP_ADD},{D3DRS_SRCBLENDALPHA,0,D3DBLEND_ONE},
            {D3DRS_DESTBLENDALPHA,0,D3DBLEND_INVSRCALPHA},{D3DRS_COLORWRITEENABLE1,0,15},
            {D3DRS_COLORWRITEENABLE2,0,15},{D3DRS_COLORWRITEENABLE3,0,15}};
        bool changed=false,userMemory=false,auxiliary=false,sharedTargets=false,privateEqual=false;DWORD stencilEnabled=FALSE;
        ReplayState(IDirect3DDevice9* device,IDirect3DVertexShader9* vs,const D3DVIEWPORT9& vp,NorthlightMaterialProfile* p=nullptr):d(device),profile(p),vertex(vs),viewport(vp){}
        static bool readSamplers(IDirect3DDevice9* device,ExtensionDevice* source,DWORD stage,DWORD (&values)[8]){
            constexpr unsigned mask=[] {
                unsigned requested=0;
                for(auto key:samplerKeys)requested|=1u<<(unsigned(key)-1);
                return requested;
            }();
            DWORD snapshot[D3DSAMP_DMAPOFFSET];
            if(source&&source->knownSamplerStates(stage,mask,snapshot)){
                for(unsigned i=0;i<std::size(samplerKeys);++i)values[i]=snapshot[unsigned(samplerKeys[i])-1];
                return true;
            }
            for(unsigned i=0;i<std::size(samplerKeys);++i)
                if(FAILED(device->GetSamplerState(stage,samplerKeys[i],&values[i])))return false;
            return true;
        }
        bool save(bool up,bool twoLayers,ExtensionDevice* source){
            composite=twoLayers;
            if(composite&&(FAILED(d->GetTexture(3,&texture3))||!readSamplers(d,source,3,samplerValues3)))return false;
            if(!pixel||!target||
               FAILED(d->GetPixelShaderConstantF(constantBase,constant,constantCount))||FAILED(d->GetTexture(normalStage,&texture2)))return false;
            if(FAILED(d->GetScissorRect(&scissor))||FAILED(d->GetRenderState(D3DRS_SCISSORTESTENABLE,&scissorEnabled)))return false;
            if(!readSamplers(d,source,normalStage,samplerValues))return false;
            if(up){if(FAILED(d->GetStreamSource(0,&stream,&offset,&stride))||FAILED(d->GetIndices(&indices)))return false;userMemory=true;}
            return true;
        }
        // A target change resets the rectangle, not the enable bit. Only a
        // full clear needs to suspend an existing clip before the draw.
        HRESULT beforeClear(){
            if(!scissorEnabled)return D3D_OK;
            scissorSuspended=true;
            return d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
        }
        HRESULT replayScissor(){
            if(!scissorEnabled)return D3D_OK;
            HRESULT hr=d->SetScissorRect(&scissor);
            if(SUCCEEDED(hr)&&scissorSuspended){
                hr=d->SetRenderState(D3DRS_SCISSORTESTENABLE,scissorEnabled);
                if(SUCCEEDED(hr))scissorSuspended=false;
            }
            return hr;
        }
        ~ReplayState(){
            NorthlightMaterialProfile::Scope timing(changed?profile:nullptr,NorthlightMaterialProfile::CaptureRestore,0,true);
            if(changed){
                if(stencilEnabled)d->SetRenderState(D3DRS_STENCILENABLE,stencilEnabled);
                if(sharedTargets){d->SetRenderTarget(2,nullptr);d->SetRenderTarget(3,nullptr);}
                if(auxiliary)d->SetRenderTarget(1,nullptr);
                if(depth)d->SetDepthStencilSurface(nullptr);
                d->SetRenderTarget(0,target);if(depth)d->SetDepthStencilSurface(depth);d->SetViewport(&viewport);d->SetScissorRect(&scissor);
                if(scissorSuspended)d->SetRenderState(D3DRS_SCISSORTESTENABLE,scissorEnabled);
                d->SetVertexShader(vertex);d->SetPixelShader(pixel);d->SetPixelShaderConstantF(constantBase,constant,constantCount);
                d->SetTexture(normalStage,texture2);for(unsigned i=0;i<8;++i)if(samplerChanged&(1u<<i))d->SetSamplerState(normalStage,samplerKeys[i],samplerValues[i]);
                if(composite){d->SetTexture(3,texture3);for(unsigned i=0;i<8;++i)if(samplerChanged3&(1u<<i))d->SetSamplerState(3,samplerKeys[i],samplerValues3[i]);}
                for(unsigned i=0;i<stateCount;++i){auto& s=states[i];if((stateMask&(1u<<i))&&s.value!=s.replay)d->SetRenderState(s.key,s.value);}
                if(privateEqual)d->SetRenderState(D3DRS_ZFUNC,D3DCMP_EQUAL);
                // UP draws reset stream 0 and (for indexed UP) the index binding.
                if(userMemory){d->SetStreamSource(0,stream,offset,stride);d->SetIndices(indices);}
            }
#ifdef NORTHLIGHT_M2_RECEIVER
            // A fused draw takes both references before this point. Restore
            // first on all other paths, including early exits from capture.
            if(recycleOwner)recycleOwner->recycleInputPair(target,depth);
#endif
            drop(pixel);drop(target);drop(depth);drop(stream);drop(indices);drop(texture2);drop(texture3);
        }
        HRESULT apply(){changed=true;if(stencilEnabled&&FAILED(d->SetRenderState(D3DRS_STENCILENABLE,FALSE)))return E_FAIL;for(unsigned i=0;i<stateCount;++i){auto& s=states[i];if((stateMask&(1u<<i))&&s.value!=s.replay)d->SetRenderState(s.key,s.replay);}return privateEqual?d->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL):D3D_OK;}
    };
    struct Vertex {IDirect3DVertexShader9* patched=nullptr;unsigned kind=0;IDirect3DVertexShader9* shared=nullptr;bool sharedChecked=false,deferredSafe=false,failed=false,smoothTerrain=false,floatOnly=false;IDirect3DVertexShader9* pending=nullptr;uint64_t pendingHash=0;unsigned constantFirst=0,constantCount=256;};
    bool sharedVertex(Vertex& vertex){if(!vertex.sharedChecked){vertex.sharedChecked=true;vertex.shared=NorthlightSharedPOM::vertexShader(d,vertex.patched);}return vertex.shared!=nullptr;}
    NorthlightShaderLookup::MaterialTable<IDirect3DVertexShader9*,Vertex> vertices;
#ifdef NORTHLIGHT_M2_RECEIVER
    bool directInputs=false;
#else
    static constexpr bool directInputs=false;
#endif
    unsigned pendingVertices=0;
    using VertexIdentity=bool(*)(void*,IDirect3DVertexShader9*,uint64_t&,unsigned&,bool&);
    VertexIdentity vertexIdentity=nullptr;void* vertexIdentityContext=nullptr;bool vertexOverflow=false;
    NorthlightShaderLookup::Table<IDirect3DPixelShader9*,unsigned> pixels;
    IDirect3DPixelShader9* shaders[8]={},*sharedShaders[8]={},*normalShaders[8]={};
    using ShaderClock=std::chrono::steady_clock;
    struct NativeCapture {IDirect3DPixelShader9* source=nullptr,*shader=nullptr;unsigned constant=128,first=256,last=0,samplers=0;bool deferredSafe=false,pixelFloatOnly=false;ShaderClock::time_point readyAfter{};};
    // Rare CPU creation work can happen outside sampled draw scopes, including
    // recognized vertex registration while materials are disabled.
    struct ColdWork {unsigned vertexSources=0,vertexQueued=0,modelMisses=0,modelBuilt=0,staticCreates=0,staticBuilt=0,pendingMaterialRejected=0;uint64_t sourceBytes=0;double vertexMs=0,modelMs=0,staticMs=0;} cold;
    struct ColdTimer {double& total;std::chrono::steady_clock::time_point start=std::chrono::steady_clock::now();
        ~ColdTimer(){total+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}};
    HRESULT createCaptureShader(const DWORD* code,IDirect3DPixelShader9** output){
        ++cold.staticCreates;ColdTimer timer{cold.staticMs};const HRESULT hr=d->CreatePixelShader(code,output);cold.staticBuilt+=SUCCEEDED(hr)&&*output;return hr;
    }
    bool compileVertex(IDirect3DVertexShader9* original,Vertex& vertex,const DWORD* code,size_t count){
        std::vector<std::uint32_t> patched;
        std::uint64_t samplers=0;
        if(NorthlightWaterShaderPatch::patch(reinterpret_cast<const std::uint32_t*>(code),count,patched,&samplers))return false;
        if(vertex.kind==1)vertex.smoothTerrain=NorthlightAutoBumpVertex::terrainNormal(reinterpret_cast<const uint32_t*>(code),count,patched);
        NorthlightAutoBumpVertex::constantRange(reinterpret_cast<const uint32_t*>(code),count,vertex.constantFirst,vertex.constantCount);
        if(vertex.smoothTerrain){vertex.constantCount=std::max(3u,vertex.constantFirst+vertex.constantCount);vertex.constantFirst=0;}
        NorthlightDrawSnapshot::Ref<IDirect3DVertexShader9> shader;
        if(FAILED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),shader.out()))||!shader.p)return false;
        const auto usage=NorthlightShaderConstants::analyze(patched.data(),patched.size(),vertex.kind==1||vertex.kind==3?1:2);
        vertex.floatOnly=usage.analyzed&&!usage.integers.count&&!usage.booleans.count;
        vertex.deferredSafe=samplers==0;
        displacement.registerMaterial(original,code,count,vertex.kind);displacement.registerVariant(shader.p,reinterpret_cast<const DWORD*>(patched.data()),patched.size(),displacement.skinned(original),vertex.kind==2);
        vertex.patched=shader.p;shader.p=nullptr;return true;
    }
    bool ensureVertex(IDirect3DVertexShader9* original,Vertex& vertex){
        if(vertex.patched)return true;if(!vertex.pending||vertex.failed)return false;
        ++cold.vertexSources;ColdTimer timer{cold.vertexMs};bool ready=false;
        try{UINT bytes=0;if(SUCCEEDED(vertex.pending->GetFunction(nullptr,&bytes))&&bytes>=8&&bytes<=65536*sizeof(DWORD)&&bytes%sizeof(DWORD)==0){
                std::vector<DWORD> code(bytes/sizeof(DWORD));if(SUCCEEDED(vertex.pending->GetFunction(code.data(),&bytes))&&bytes==code.size()*sizeof(DWORD)&&NorthlightWaterShaderPatch::fnv1a64(reinterpret_cast<const uint32_t*>(code.data()),code.size())==vertex.pendingHash){cold.sourceBytes+=bytes;ready=compileVertex(original,vertex,code.data(),code.size());}}}catch(...){}
        if(ready){drop(vertex.pending);--pendingVertices;}else vertex.failed=true;return ready;
    }
    auto recoverVertex(IDirect3DVertexShader9* original){
        // An inactive registry may fill with shaders an eager patch would reject.
        // Recover a live missing consumer, without evicting a compiled variant.
        if(!vertexOverflow||!vertexIdentity)return vertices.end();uint64_t hash=0;unsigned family=0;bool wmo=false;
        if(!vertexIdentity(vertexIdentityContext,original,hash,family,wmo))return vertices.end();
        const unsigned k=family==3?4:wmo?2:kind(kAutoBumpVertex,hash);if(!k||!modes[k-1])return vertices.end();
        if(vertices.size()>=4096){auto unused=std::find_if(vertices.begin(),vertices.end(),[](const auto& entry){return entry.second.pending!=nullptr;});
            if(unused==vertices.end())return vertices.end();drop(unused->second.pending);--pendingVertices;vertices.erase(unused);}
        auto added=vertices.emplace(original,Vertex{nullptr,k}).first;original->AddRef();added->second.pending=original;added->second.pendingHash=hash;++pendingVertices;
        return added; // Both consumers compile only after material admission.
    }
    NorthlightShaderLookup::MaterialTable<IDirect3DPixelShader9*,NativeCapture> nativeCaptures[3][2];
    NativeCapture* modelCapture(IDirect3DPixelShader9* source,bool alpha,bool shared=false,bool normalOnly=false){
        auto& variants=nativeCaptures[shared?1:normalOnly?2:0][alpha];auto it=variants.find(source);if(it!=variants.end())return it->second.shader?&it->second:nullptr;
        if(variants.size()>=512)return nullptr;NativeCapture entry;entry.source=source;source->AddRef();UINT bytes=0;
        ++cold.modelMisses;ColdTimer timer{cold.modelMs};
        if(SUCCEEDED(source->GetFunction(nullptr,&bytes))&&bytes&&bytes<65536){std::vector<DWORD> code(bytes/4);std::vector<uint32_t> patched;
            cold.sourceBytes+=bytes;
            if(SUCCEEDED(source->GetFunction(code.data(),&bytes))&&NorthlightNativeMaterialCapture::patch(reinterpret_cast<const uint32_t*>(code.data()),code.size(),patched,entry.constant,alpha,shared,false,normalOnly)){
                d->CreatePixelShader(reinterpret_cast<const DWORD*>(patched.data()),&entry.shader);
                entry.pixelFloatOnly=NorthlightNativeMaterialCapture::floatOnlyConstants(patched.data(),patched.size());
                NorthlightTerrainCoverage::Program program;
                if(!shared&&NorthlightTerrainCoverage::analyse(patched.data(),patched.size(),program)){
                    bool defined[256]={};for(const auto& op:program.ops)if(op.code==81)defined[NorthlightWaterShaderPatch::regIndex(patched[op.at+1])]=true;
                    entry.deferredSafe=true;for(const auto& op:program.ops){if(op.code==31||op.code==81||op.code==48||op.code==47||op.code==65534)continue;
                        for(unsigned i=1;i<=op.size;++i){const auto t=patched[op.at+i];const unsigned type=NorthlightWaterShaderPatch::regType(t),r=NorthlightWaterShaderPatch::regIndex(t);if(t&0x2000u)entry.deferredSafe=false;if(type==10&&r!=14){if(r<16)entry.samplers|=1u<<r;else entry.deferredSafe=false;}
                            if(type==2&&r<256&&!defined[r]){entry.first=std::min(entry.first,r);entry.last=std::max(entry.last,r);}}}
                    entry.deferredSafe&=entry.first<=entry.constant&&entry.last>=entry.constant+8&&entry.last<224;
                }
            }}
        auto added=variants.emplace(source,entry).first;cold.modelBuilt+=entry.shader!=nullptr;if(!entry.shader)logf("MATERIAL_MODEL capture unavailable; native material retained");return entry.shader?&added->second:nullptr;
    }
    IDirect3DTexture9*& height=gpuScene->materialTargets.height;
    IDirect3DSurface9*& target=gpuScene->materialTargets.target;
    // The composite validates the captured linear depth against final scene depth.
    // A private 1x depth lets the replay shade MSAA scenes without 2/4/8 copies
    // of the full-screen normal/occlusion targets or a resolve after every draw.
    IDirect3DSurface9*& captureDepth=gpuScene->materialTargets.depth;
    IDirect3DTexture9*& occlusionMap=gpuScene->materialTargets.occlusion;IDirect3DSurface9*& occlusionTarget=gpuScene->materialTargets.occlusionTarget;
    struct SurfaceDescription {
        IDirect3DSurface9* owner=nullptr;D3DSURFACE_DESC desc{};
        bool read(IDirect3DSurface9* surface){
            if(owner==surface)return true;
            D3DSURFACE_DESC next{};
            if(!surface||FAILED(surface->GetDesc(&next)))return false;
            drop(owner);surface->AddRef();owner=surface;desc=next;return true;
        }
    } sceneColor,sceneDepth;
    bool independentCaptureWrites=false;
#include "material_m2_fusion.inl"
    static bool privateDepthSupported(DWORD op){return op==D3DCMP_LESS||op==D3DCMP_LESSEQUAL||op==D3DCMP_EQUAL;}
    bool occlusionUnavailable=false;unsigned occlusionRetry=0;
    float occlusionControl[4]={.7f,8,.35f,0},occlusionLight[4]={};
    UINT width=0,heightPixels=0;
    bool cleared=false,privateDepthCleared=false,drawn=false,failed=false,occlusionCleared=false,occlusionDrawn=false;
    bool enabled=false,terrain=true,walls=true,grass=true,memoryPressure=false;
    float strength=.75f,range=48,terrainSpecularDistance=0;
    bool solidMaterialSpecular=false;
    unsigned modes[4]={2,2,1,1},modelMinPixels=0;float pomControl[4]={.018f,16,16,0};
    // An unprepared wall draw still needs relief when mesh subdivision is
    // unsupported or outside its range. Never shift an already displaced draw.
    bool parallaxMode(unsigned domain)const{return modes[domain-1]==2||(domain==2&&modes[1]==3&&!displacement.prepared());}
    // WMO keeps the generic capture; its specialization has FP16 rounding differences.
    bool normalOnlyCapture(unsigned domain)const{return (domain==1||domain==3||domain==4)&&modes[domain-1]!=2;}
    unsigned draws[4]={},frames=0,rejected=0,invisibleRejected=0,noCaptureRequired=0;
    bool pomInRange=true;unsigned rangeTests=0,rangeRejected=0,pomRangeRejected=0;
    unsigned displacementLodSmall=0,displacementLodFar=0,displacementLodSide=0;
    float captureRange(unsigned domain)const{
        if(strength>0)return domain==1?std::max(range,terrainSpecularDistance):range;
        if(occlusionControl[2]>0)return std::min(range,projection[3]);
        return parallaxMode(domain)&&pomControl[0]>0&&pomInRange&&occlusionControl[0]>0&&occlusionLight[3]>0?std::min({range,pomControl[1],projection[3]}):0;
    }
    bool captureNeeded(unsigned domain)const{return captureRange(domain)>0;}
    void fillCaptureBank(float* bank,const float* constants,bool parallaxEnabled,bool auxiliary)const{
        std::copy_n(constants,4,bank);
        std::copy_n(projection,4,bank+4);
        std::copy_n(pomControl,4,bank+8);
        if(!parallaxEnabled)bank[8]=0;
        std::copy_n(occlusionControl,4,bank+12);
        bank[15]=auxiliary?occlusionDistance():0.f;
        if(bank[8]<=0||occlusionLight[3]<=0)bank[12]=0;
        std::copy_n(occlusionLight,4,bank+16);
        std::copy_n(sharedPOM.control,4,bank+20);
        std::copy_n(captureToWorld,12,bank+24);
    }
    template<size_t N> static unsigned kind(const AutoBumpIdentity (&table)[N],std::uint64_t hash){
        auto i=std::lower_bound(table,table+N,hash,[](const AutoBumpIdentity& a,std::uint64_t h){return a.hash<h;});
        return i!=table+N&&i->hash==hash?i->kind:0;
    }
    bool check(HRESULT hr,const char* stage){
        if(SUCCEEDED(hr))return true;
        if(hr==E_OUTOFMEMORY||hr==D3DERR_OUTOFVIDEOMEMORY){
            trimMemory();logf("AUTOBUMP allocation retry stage=%s hr=%08lx; modes retained",stage,(unsigned long)hr);return false;
        }
        if(!failed)logf("AUTOBUMP failed stage=%s hr=%08lx; native rendering retained",stage,(unsigned long)hr);
        failed=true;return false;
    }
    bool readAdmissionStates(ReplayState& saved){
        if(rasterReader){D3DRENDERSTATETYPE keys[14];DWORD values[14];unsigned count=0;
            for(unsigned i=0;i<saved.stateCount;++i)if(i!=0&&i!=4)keys[count++]=saved.states[i].key;
            if(rasterReader(rasterContext,keys,count,values)){
                unsigned at=0;for(unsigned i=0;i<saved.stateCount;++i)if(i!=0&&i!=4)saved.states[i].value=values[at++];return true;}}
        for(unsigned i=0;i<saved.stateCount;++i){if(i==0||i==4)continue;auto& state=saved.states[i];if(FAILED(d->GetRenderState(state.key,&state.value)))return false;}
        return true;
    }
    template<size_t N> bool readReplayStates(ReplayState& saved,const unsigned(&indices)[N]){
        D3DRENDERSTATETYPE keys[N];DWORD values[N];for(unsigned i=0;i<N;++i)keys[i]=saved.states[indices[i]].key;
        if(!readStates(keys,values))return false;
        for(unsigned i=0;i<N;++i)saved.states[indices[i]].value=values[i];return true;
    }
    bool readStates(const D3DRENDERSTATETYPE* keys,unsigned count,DWORD* values){
        if(rasterReader&&rasterReader(rasterContext,keys,count,values))return true;
        for(unsigned i=0;i<count;++i)if(FAILED(d->GetRenderState(keys[i],values+i)))return false;
        return true;
    }
    template<size_t N> bool readStates(const D3DRENDERSTATETYPE(&keys)[N],DWORD(&values)[N]){
        return readStates(keys,N,values);
    }
    bool nativeMayWriteDepth(){
#ifdef NORTHLIGHT_MATERIAL_DEPTH_TEST
        if(forceNativeDepthBarriers)return true;
#endif
        const D3DRENDERSTATETYPE keys[]={D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ZFUNC};DWORD values[3];
        // EQUAL can only rewrite the stored depth; NEVER cannot pass the test.
        return !readStates(keys,values)||(values[0]!=FALSE&&values[1]!=FALSE&&values[2]!=D3DCMP_EQUAL&&values[2]!=D3DCMP_NEVER);
    }
    bool seedSingleDepth(){
        if(singleDepthRetry)return false;
        if(useSceneDepthScratch){
            if(!depthScratch)return false;
            if(singleDepth!=depthScratch){
                drop(singleDepthSurface);drop(singleDepth);
                D3DSURFACE_DESC desc{};
                if(FAILED(depthScratch->GetLevelDesc(0,&desc))||desc.Width!=width||desc.Height!=heightPixels||
                   FAILED(depthScratch->GetSurfaceLevel(0,&singleDepthSurface)))return false;
                singleDepth=depthScratch;singleDepth->AddRef();
            }
        }
        if(!singleDepth){
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;const uint64_t bytes=uint64_t(width)*heightPixels*4;
            if(bytes>(64ull<<20)||!GlobalMemoryStatusEx(&memory)||memory.ullAvailVirtual<bytes+(128ull<<20)){singleDepthRetry=60;return false;}
            const auto format=D3DFORMAT(MAKEFOURCC('D','F','2','4'));
            if(FAILED(d->CreateTexture(width,heightPixels,1,D3DUSAGE_DEPTHSTENCIL,format,D3DPOOL_DEFAULT,&singleDepth,nullptr))||
               FAILED(singleDepth->GetSurfaceLevel(0,&singleDepthSurface))){drop(singleDepthSurface);drop(singleDepth);singleDepthRetry=60;return false;}
        }
        IDirect3DBaseTexture9* texture=nullptr;DWORD point=0;
        if(FAILED(d->GetTexture(0,&texture)))return false;
        if(FAILED(d->GetRenderState(D3DRS_POINTSIZE,&point))){drop(texture);return false;}
        // DXVK's RESZ copies the currently bound depth; no dummy draw is needed.
        const bool ok=SUCCEEDED(d->SetTexture(0,singleDepth))&&SUCCEEDED(d->SetRenderState(D3DRS_POINTSIZE,0x3f800000))&&
            SUCCEEDED(d->SetRenderState(D3DRS_POINTSIZE,0x7fa05000));
        const bool restored=SUCCEEDED(d->SetTexture(0,texture))&SUCCEEDED(d->SetRenderState(D3DRS_POINTSIZE,point));drop(texture);
        if(ok&&restored)++depthSeeds;else singleDepthRetry=60;return ok&&restored;
    }
    bool retainIndexedSource(Deferred& packet,const NorthlightAutoDisplacement::Args& args,UINT extent,bool needGuard){
        if(needGuard&&!guardSourceRead)return false;
        const auto& draw=args.draw;
        const auto* mirror=drawStateSource?drawStateSource->constantMirror():nullptr;
        if(profileTag/4!=4||!draw.indexed||args.vertices||!mirror||!mirror->active())return false;
        const auto& stream=mirror->streams[0];
        if(!stream.known||!stream.buffer||!mirror->frequencyKnown[0]||mirror->frequency[0]!=1||
           !mirror->indicesKnown||!mirror->indices)return false;
        if(needGuard){
            if(!extent||stream.stride<extent||stream.stride>4096||!draw.vertices||
               !draw.primitives||draw.primitives>87380)return false;
            const int64_t first=int64_t(draw.base)+draw.minimum;
            const uint64_t count=draw.topology==D3DPT_TRIANGLELIST?uint64_t(draw.primitives)*3:uint64_t(draw.primitives)+2;
            if(first<0||first+draw.vertices-1>UINT_MAX)return false;
            const uint64_t end=stream.offset+(uint64_t(first)+draw.vertices-1)*stream.stride+extent;
            auto vb=guardSourceRead(pendingContext,stream.buffer,false,end);
            if(!vb)return false;
            auto ib=guardSourceRead(pendingContext,mirror->indices,true,uint64_t(draw.start)+count);
            if(!ib)return false;
            packet.guardedVertex=std::move(vb);
            packet.guardedIndex=std::move(ib);
        }
        packet.sourceDraw=draw;
        packet.sourceOffset=stream.offset;
        packet.sourceStride=stream.stride;
        packet.gpuVertex[0]=stream.buffer;stream.buffer->AddRef();
        packet.gpuIndex=mirror->indices;mirror->indices->AddRef();
        return true;
    }
    bool recordCapture(const NorthlightAutoDisplacement::Args& args,NorthlightAutoNormalCache::Lease& normal,bool auxiliary,const ReplayState& saved,const NativeCapture& model,const Vertex& vertex,const float* captureConstants,DWORD addressU,DWORD addressV,bool singleSample=false,const NorthlightAutoDisplacement::CaptureSource* source=nullptr){
        using P=NorthlightMaterialProfile;P::Scope timing(profile,P::DeferredRecord,profileTag);
        // Pressure keeps a small batch to avoid a target switch for every draw;
        // source/replay caches retain their separate, lower pressure limits.
        if(deferred.size()>=deferredPacketLimit){++batchLimit;return false;}
        if(d->GetNPatchMode()!=0||(args.draw.topology!=D3DPT_TRIANGLELIST&&args.draw.topology!=D3DPT_TRIANGLESTRIP&&args.draw.topology!=D3DPT_TRIANGLEFAN))return false;
        try{
            NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> decl;
            const bool captured=source&&source->mesh&&source->declaration;
            if(captured){decl.p=source->declaration;decl->AddRef();}
            else if(FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p)return false;
            UINT extent[4]={};if(!deferredDeclarations.captureLayout(decl.p,extent))return false;
            for(unsigned i=1;i<4;++i)if(extent[i]){++snapshotStreams;return false;}
            if(!memoryPressure&&sparePackets.capacity()<deferredPacketLimit)sparePackets.reserve(deferredPacketLimit);
            auto packet=sparePackets.empty()?std::make_unique<Deferred>():std::move(sparePackets.back());if(!sparePackets.empty())sparePackets.pop_back();
            auto& textures=packet->textures;uint64_t textureBytes=0;
            textures.reserve(__builtin_popcount(unsigned(model.samplers)&65535));
            for(unsigned stage=0;stage<16;++stage)if(model.samplers&(1u<<stage)){
                DeferredTexture binding;binding.stage=stage;
                if(!textureWriteGuarded||FAILED(d->GetTexture(stage,&binding.texture))){++textureRefused;return false;}
                if(binding.texture){
                    const auto known=deferredTextures.find(binding.texture);
                    const auto local=std::find_if(textures.begin(),textures.end(),[&](const auto& t){return t.texture==binding.texture;});
                    // Descriptor and mip count cannot change during a texture's
                    // lifetime. Every memoized entry has a queued strong lease.
                    if(known!=deferredTextures.end())binding.bytes=known->second;
                    else if(local!=textures.end())binding.bytes=local->bytes;
                    else{D3DSURFACE_DESC desc{};
                        if(binding.texture->GetType()!=D3DRTYPE_TEXTURE||FAILED(static_cast<IDirect3DTexture9*>(binding.texture)->GetLevelDesc(0,&desc))||(desc.Pool!=D3DPOOL_MANAGED&&desc.Pool!=D3DPOOL_DEFAULT)||(desc.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL))){++textureRefused;return false;}
                        binding.bytes=NorthlightAutoNormalMemory::mipBytes(desc.Format,desc.Width,desc.Height,binding.texture->GetLevelCount());textureBytes+=binding.bytes;}
                }
                if(!samplerReader||!samplerReader(samplerContext,stage,DeferredTexture::SamplerMask,binding.sampler))
                    for(unsigned i=0;i<13;++i)if((DeferredTexture::SamplerMask&(1u<<i))&&FAILED(d->GetSamplerState(stage,D3DSAMPLERSTATETYPE(i+1),binding.sampler+i)))return false;
                textures.push_back(std::move(binding));
            }
            const uint64_t textureLimit=memoryPressure?8ull<<20:128ull<<20;
            if(textureBytes>textureLimit-deferredTextureBytes){++batchLimit;return false;}
            NorthlightDrawSnapshot::Mesh local;std::shared_ptr<const NorthlightDrawSnapshot::Mesh> mesh;
            NorthlightDrawSnapshot::Diagnostics why;
            if(captured)mesh=source->mesh;
            else if(args.vertices){if(!deferredSnapshots.readUP(decl.p,args.draw,args.indices,args.format,args.vertices,args.stride,local,&why)){snapshotBudget+=why.error==NorthlightDrawSnapshot::Error::Budget;return false;}mesh=deferredSnapshots.retain(std::move(local));}
            else if(!deferredSnapshots.read(d,decl.p,args.draw,local,&why,false,&mesh)){
                if(why.error!=NorthlightDrawSnapshot::Error::Budget)return false;
                ++snapshotBudget;
                // This fallback keeps the original indexed draw on the GPU.
                // The serialized resource writer must drain it before a write.
                if(!retainIndexedSource(*packet,args,extent[0],true))return false;
            }
            if(!mesh&&!packet->guardedVertex)mesh=deferredSnapshots.retain(std::move(local));
            if(mesh){
                if(mesh->streams[0].bytes.empty())return false;
                for(unsigned i=1;i<4;++i)if(!mesh->streams[i].bytes.empty()){++snapshotStreams;return false;}
                if(mesh->sourceIdentity)retainIndexedSource(*packet,args,extent[0],false);
            }
            DWORD planes=0;if(FAILED(d->GetRenderState(D3DRS_CLIPPLANEENABLE,&planes))||planes)return false;
            packet->mesh=mesh;packet->tag=profileTag;packet->occlusion=auxiliary;
            packet->declaration=decl.p;decl.p=nullptr;packet->pixel=model.shader;packet->pixel->AddRef();packet->vertex=vertex.patched;packet->vertex->AddRef();packet->vertexFirst=vertex.constantFirst;packet->vertexCount=vertex.constantCount;packet->vertexFloatOnly=vertex.floatOnly;packet->pixelFloatOnly=model.pixelFloatOnly;
            packet->first=model.first;packet->pixelConstants.resize((model.last-model.first+1)*4);packet->viewport=saved.viewport;packet->addressU=addressU;packet->addressV=addressV;packet->normalStage=saved.normalStage;
            for(unsigned i=0;i<14;++i)packet->states[i]=saved.states[i].replay;
            if(!rasterReader||!rasterReader(rasterContext,deferredRasterKeys,DeferredRasterCount,packet->raster))
                for(unsigned i=0;i<DeferredRasterCount;++i)if(FAILED(d->GetRenderState(deferredRasterKeys[i],packet->raster+i)))return false;
            if(packet->raster[DeferredScissorState]&&FAILED(d->GetScissorRect(&packet->scissor)))return false;
            if(source&&displacement.copyCaptureConstants(source->bank,packet->vertexFirst,packet->vertexCount,packet->vertexConstants))++packetVertexBankReuses;
            else if(FAILED(d->GetVertexShaderConstantF(packet->vertexFirst,packet->vertexConstants,packet->vertexCount)))return false;
            // The capture controls replace every lane only for this exact span.
            if(packet->first==model.constant&&packet->pixelConstants.size()==size_t(saved.constantCount)*4)++packetPixelReadsSkipped;
            else if(FAILED(d->GetPixelShaderConstantF(packet->first,packet->pixelConstants.data(),UINT(packet->pixelConstants.size()/4))))return false;
            if((!packet->vertexFloatOnly&&FAILED(d->GetVertexShaderConstantI(0,packet->vertexInt,16)))||(!packet->pixelFloatOnly&&FAILED(d->GetPixelShaderConstantI(0,packet->pixelInt,16)))||(!packet->vertexFloatOnly&&FAILED(d->GetVertexShaderConstantB(0,packet->vertexBool,16)))||(!packet->pixelFloatOnly&&FAILED(d->GetPixelShaderConstantB(0,packet->pixelBool,16))))return false;
            std::copy(captureConstants,captureConstants+saved.constantCount*4,packet->pixelConstants.begin()+(model.constant-packet->first)*4);
            if(singleSample){
                // Immediate 1x capture leaves native depth read-only; the private
                // replay must reproduce the native draw's depth writes.
                packet->states[0]=saved.states[0].value;
                packet->splitDepth=useSceneDepthScratch&&saved.states[1].value&&packet->raster[2]==D3DCMP_LESSEQUAL;
                if(deferred.empty()&&!seedSingleDepth())return false;
            }
            const auto slot=mesh?std::lower_bound(deferredMeshes.begin(),deferredMeshes.end(),mesh.get(),
                [](const Deferred* owner,const NorthlightDrawSnapshot::Mesh* mesh){
                    return std::less<const NorthlightDrawSnapshot::Mesh*>{}(owner->mesh.get(),mesh);
                }):deferredMeshes.end();
            const bool pinned=mesh&&slot!=deferredMeshes.end()&&(*slot)->mesh.get()==mesh.get();
            if(pinned)packet->meshOwner=*slot;
            const auto slotIndex=slot-deferredMeshes.begin();
            const size_t meshBytes=mesh?mesh->capacityBytes():0;
            const size_t cost=sizeof(Deferred)+(mesh&&!pinned?meshBytes+sizeof(mesh.get()):0)+(model.last-model.first+1)*16+textures.size()*(sizeof(DeferredTexture)+sizeof(void*));if(deferredBytes>=deferredByteLimit||cost>deferredByteLimit-deferredBytes){++batchLimit;return false;}
            if(mesh&&!pinned&&deferredMeshes.capacity()<deferredPacketLimit)deferredMeshes.reserve(deferredPacketLimit);
            void* inserted[16]={};unsigned insertedCount=0;
            try{
                for(const auto& t:packet->textures)if(t.texture&&deferredTextures.try_emplace(t.texture,t.bytes).second){inserted[insertedCount++]=t.texture;deferredTextureBytes+=t.bytes;}
                deferred.push_back(std::move(packet));
            }catch(...){for(unsigned i=0;i<insertedCount;++i){auto entry=deferredTextures.find(inserted[i]);deferredTextureBytes-=entry->second;deferredTextures.erase(entry);}throw;}
            if(!mesh)++guardedSourcePackets;
            else if(!pinned)deferredMeshes.insert(deferredMeshes.begin()+slotIndex,deferred.back().get());
            else{++sharedMeshPackets;sharedMeshBytes+=meshBytes;}
            if(profile)if(auto* census=profile->shaderCensus())census->draw.route=NorthlightShaderDrawCensus::Deferred;
            singleSampleBatch=singleSample;drawDeferred=true;singleSampleQueued+=singleSample;equalDepthQueued+=singleSample&&deferred.back()->raster[2]==D3DCMP_EQUAL;deferred.back()->normal=std::move(normal);deferredBytes+=cost;++queued;++queuedDomain[profileTag/4-1];deferredTextureDraws+=model.samplers!=0;if(pendingChanged)pendingChanged(pendingContext);timing.work(mesh?mesh->vertexCount:args.draw.vertices,mesh?mesh->byteSize():0);return true;
        }catch(...){return false;}
    }
public:
    NorthlightDrawSnapshot::Frame& captureSources(){return deferredSnapshots;}
#ifdef NORTHLIGHT_REPLAY_STAND
    NorthlightCaptureWork::Work captureWork()const{
        NorthlightCaptureWork::Work work;
        displacement.captureWork(work);
        work.addSnapshots(deferredSnapshots);
        work.packets=queued;
        work.bankReuse+=packetVertexBankReuses;
        work.boundsTests=rangeTests;
        return work;
    }
#endif
    explicit NorthlightAutoBump(IDirect3DDevice9* device,std::shared_ptr<NorthlightGpuScene::Scene> scene={}):gpuScene(NorthlightGpuScene::forDevice(device,std::move(scene))),d(device),captureStates(device),normals(*(gpuScene->normalMaps?gpuScene->normalMaps:(gpuScene->normalMaps=std::make_shared<NorthlightAutoNormalCache>(device)))),sharedPOM(device),parallax(device,normals),displacement(device,gpuScene){
        if(!gpuScene->attach(deferredSnapshots))throw std::runtime_error("Cannot join material capture sources");
        deferredSnapshots.setSnapshotCacheLimit(24u<<20);deferredSnapshots.setChargeResidentHits(false);deferredSnapshots.setReplayContentReuse(true);
        displacement.shareCaptureSources(deferredSnapshots);
        deferredSnapshots.setDeclarationProvider(&deferredDeclarations,[](void* c,IDirect3DVertexDeclaration9* v,const D3DVERTEXELEMENT9*& e,UINT& n){return static_cast<NorthlightVertexDeclarations::Cache*>(c)->get(v,e,n);});
        deferredSnapshots.setLayoutProvider(&deferredDeclarations,[](void* c,IDirect3DVertexDeclaration9* v,UINT* e){return static_cast<NorthlightVertexDeclarations::Cache*>(c)->captureLayout(v,e);});}
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    void setGeometryJobs(NorthlightJobs::System* pool){displacement.setGeometryJobs(pool);}
#endif
    void setDeferredCapture(bool on,bool readOnlyDepthSafe=false){deferredAllowed=on;equalDepthBatchAllowed=readOnlyDepthSafe;if(!on)sparePackets.clear();}
    // Enabled only by the serialized game-resource writer, never from a backend
    // guess. Source writes drain matching packets before changing bytes.
    void setTextureWriteGuard(bool on,void(*changed)(void*)=nullptr,void* context=nullptr,
                              NorthlightCaptureMetadata::GuardRead guard=nullptr){
        if(!on&&textureWriteGuarded)finishCaptures();textureWriteGuarded=on;pendingChanged=changed;pendingContext=context;
        // The game A/B has yet to show a repeatable frame-time improvement.
        bool enableGuardedSource=false;
#ifdef NORTHLIGHT_PROFILE_BUILD
        static const bool requested=[](){
            const char* value=std::getenv("NORTHLIGHT_GAME_MATERIAL_GUARDED_SOURCE");
            return value&&value[0]=='1'&&!value[1];
        }();
        enableGuardedSource=requested;
#endif
        guardSourceRead=on&&enableGuardedSource?guard:nullptr;
    }
    void beforeSourceWrite(){if(!deferred.empty()){++guardedSourceBarriers;finishCaptures();}}
    bool pendingTextures()const{return !deferredTextures.empty();}
    bool samplesTexture(void* texture)const{return texture&&deferredTextures.count(texture);}
    void beforeTextureWrite(void* texture){if(texture&&deferredTextures.count(texture)){++textureBarriers;finishCaptures();}}
    void setSceneDepthScratch(bool use,IDirect3DTexture9* texture){
        if(useSceneDepthScratch!=use){
            beforeDepthChange();
            drop(singleDepthSurface);drop(singleDepth);
            useSceneDepthScratch=use;
        }
        depthScratch=texture;
    }
    void beforeSceneDepthWrite(IDirect3DTexture9* texture){
        if(useSceneDepthScratch&&singleDepth==texture)beforeDepthChange();
    }
    void discardSceneDepthScratch(IDirect3DTexture9* texture){
        if(!useSceneDepthScratch)return;
        if(depthScratch==texture)depthScratch=nullptr;
        if(singleDepth!=texture)return;
        beforeDepthChange();
        drop(singleDepthSurface);drop(singleDepth);
    }
    void beforeDepthChange(){if(singleSampleBatch&&!deferred.empty()){++depthBarriers;finishCaptures();}}
    void beforeNativeDraw(){
        if(!drawDeferred&&singleSampleBatch&&!deferred.empty()){
            // Read-only native draws leave the batch's private depth snapshot valid.
            if(nativeMayWriteDepth())beforeDepthChange();else ++depthReadOnlySkips;
        }
        nativeSubmitted=true;
    }
#include "material_palette_replay.inl"
    bool finishCaptures(){
        if(deferred.empty())return true;using P=NorthlightMaterialProfile;P::Scope timing(profile,P::DeferredFlush,deferred.front()->tag,true);timing.work(deferred.size(),deferredBytes);
        struct Result {NorthlightAutoBump& owner;bool ok=false;~Result(){if(!ok){owner.deferredDiscarded+=unsigned(owner.deferred.size());owner.clearDeferred();owner.drawn=owner.occlusionDrawn=false;owner.check(E_FAIL,"deferred material replay");}}} result{*this};
        // Native ALL blocks need an explicit backup above c127. Lower rows
        // already belong to the state block; do not copy/upload them twice.
        UINT vertexFirst=256,vertexEnd=0,pixelFirst=224,pixelEnd=0;
        for(const auto& packet:deferred){
            if(packet->vertexCount){vertexFirst=std::min(vertexFirst,packet->vertexFirst);vertexEnd=std::max(vertexEnd,packet->vertexFirst+packet->vertexCount);}
            if(!packet->pixelConstants.empty()){pixelFirst=std::min(pixelFirst,packet->first);pixelEnd=std::max(pixelEnd,packet->first+UINT(packet->pixelConstants.size()/4));}}
        vertexFirst=std::max(vertexFirst,128u);pixelFirst=std::max(pixelFirst,128u);
        struct Constants {IDirect3DDevice9* d;UINT vf,vc,pf,pc;float vertex[128*4],pixel[96*4];bool valid=false;
            ~Constants(){if(valid){if(vc)d->SetVertexShaderConstantF(vf,vertex,vc);if(pc)d->SetPixelShaderConstantF(pf,pixel,pc);}}}
            constants{d,vertexFirst,vertexEnd>vertexFirst?vertexEnd-vertexFirst:0,pixelFirst,pixelEnd>pixelFirst?pixelEnd-pixelFirst:0};
        constants.valid=(!constants.vc||SUCCEEDED(d->GetVertexShaderConstantF(constants.vf,constants.vertex,constants.vc)))&&(!constants.pc||SUCCEEDED(d->GetPixelShaderConstantF(constants.pf,constants.pixel,constants.pc)));
        if(!constants.valid)return false;
        SavedState saved(d,&captureStates);if(!saved.ok)return false;
        for(unsigned i=1;i<4;++i)if(FAILED(d->SetRenderTarget(i,nullptr)))return false;
        if(FAILED(d->SetDepthStencilSurface(nullptr))||FAILED(d->SetRenderTarget(0,target))||FAILED(d->SetDepthStencilSurface(singleSampleBatch?singleDepthSurface:captureDepth)))return false;
        if(FAILED(d->SetRenderState(D3DRS_STENCILENABLE,FALSE))||FAILED(d->SetRenderState(D3DRS_CLIPPLANEENABLE,0))||FAILED(d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE)))return false;
        const DWORD clearFlags=(!cleared?D3DCLEAR_TARGET:0)|(!singleSampleBatch&&!privateDepthCleared?D3DCLEAR_ZBUFFER:0);
        if(clearFlags){if(FAILED(d->Clear(0,nullptr,clearFlags,0,1,0)))return false;cleared=true;if(!singleSampleBatch)privateDepthCleared=true;}
        const bool auxiliary=std::any_of(deferred.begin(),deferred.end(),[](const auto& p){return p->occlusion;});
        if(auxiliary&&!occlusionCleared&&occlusionTarget){
            if(FAILED(d->SetRenderTarget(0,occlusionTarget))||FAILED(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0))||FAILED(d->SetRenderTarget(0,target)))return false;
            occlusionCleared=true;
        }
        // One ordered admission phase creates immutable pages for this flush.
        // Packet views own their references across trims and UP fallbacks.
        const auto bind=[&](Deferred& packet,bool residentOnly){
            if(packet.borrowPlacement()){++placementReuses;return true;}
            return deferredGPU.bind(d,packet.mesh,packet.gpuVertex,packet.gpuIndex,[](size_t){return true;},packet.placement,residentOnly);
        };
        for(auto& packet:deferred){
            if(packet->guardedVertex){packet->sourceReady=true;continue;}
            if(packet->gpuVertex[0]){
                packet->sourceReady=deferredSnapshots.matchesIndexedSource(packet->mesh,packet->declaration,
                    packet->gpuVertex[0],packet->sourceOffset,packet->sourceStride,packet->gpuIndex,packet->sourceDraw);
                if(packet->sourceReady)continue;
                ++sourceInvalidated;
                drop(packet->gpuVertex[0]);drop(packet->gpuIndex);
            }
            packet->resident=bind(*packet,false);
        }
        if(deferredGPU.commitPending())
            for(auto& packet:deferred)if(!packet->resident&&!packet->sourceReady)packet->resident=bind(*packet,true);
        const bool stableAuxiliary=auxiliary&&occlusionTarget&&independentCaptureWrites;
        stableAuxiliary?++stableCaptureFlushes:++switchedCaptureFlushes;
        bool success=true,originalVertexState=true;const Deferred* previous=nullptr;
        IDirect3DBaseTexture9* boundTextures[16]={};bool knownTextures[16]={};
        DWORD samplerValues[16][13]={};unsigned knownSamplers[16]={};
        bool frequencyKnown=false,viewportKnown=false,auxiliaryKnown=false,boundAuxiliary=false;
        bool auxiliaryWritesKnown=false,boundAuxiliaryWrites=false;
        IDirect3DVertexBuffer9* boundVertex=nullptr;IDirect3DIndexBuffer9* boundIndex=nullptr;
        UINT boundOffset=0,boundStride=0;bool vertexKnown=false,indexKnown=false;
        D3DVIEWPORT9 boundViewport{};
        ReplayState keys(d,nullptr,{});
        for(size_t at=0;at<deferred.size();++at){
            auto& packet=deferred[at];
            if(!singleSampleBatch&&packet->raster[2]==D3DCMP_EQUAL)packet->raster[2]=D3DCMP_LESSEQUAL;
            const auto* mesh=packet->mesh.get();HRESULT hr=D3D_OK;
            auto step=[&](HRESULT result){if(FAILED(result))hr=result;};
            // This cache lives only inside this uninterrupted replay. Creation,
            // buffer uploads and draws do not change these captured states.
            auto needed=[&](bool same){same?++replaySkipped:++replaySetters;return !same;};
            auto texture=[&](unsigned stage,IDirect3DBaseTexture9* value){
                if(needed(knownTextures[stage]&&boundTextures[stage]==value)){const HRESULT result=d->SetTexture(stage,value);step(result);if(SUCCEEDED(result)){boundTextures[stage]=value;knownTextures[stage]=true;}}};
            auto samplerState=[&](unsigned stage,D3DSAMPLERSTATETYPE key,DWORD value){const unsigned index=unsigned(key)-1,mask=1u<<index;
                if(needed((knownSamplers[stage]&mask)&&samplerValues[stage][index]==value)){const HRESULT result=d->SetSamplerState(stage,key,value);step(result);if(SUCCEEDED(result)){samplerValues[stage][index]=value;knownSamplers[stage]|=mask;}}};
            const auto& placement=packet->placement;const bool resident=packet->resident;
            if(resident||packet->sourceReady){
                const UINT offset=packet->sourceReady?packet->sourceOffset:0;
                const UINT stride=packet->sourceReady?packet->sourceStride:mesh->streams[0].stride;
                if(needed(vertexKnown&&boundVertex==packet->gpuVertex[0]&&boundOffset==offset&&boundStride==stride)){
                    const HRESULT result=d->SetStreamSource(0,packet->gpuVertex[0],offset,stride);step(result);
                    if(SUCCEEDED(result)){boundVertex=packet->gpuVertex[0];boundOffset=offset;boundStride=stride;vertexKnown=true;}}
                if(needed(indexKnown&&boundIndex==packet->gpuIndex)){
                    const HRESULT result=d->SetIndices(packet->gpuIndex);step(result);if(SUCCEEDED(result)){boundIndex=packet->gpuIndex;indexKnown=true;}}}
            if(needed(originalVertexState&&previous&&previous->declaration==packet->declaration))step(d->SetVertexDeclaration(packet->declaration));
            if(needed(frequencyKnown)){const HRESULT result=d->SetStreamSourceFreq(0,1);step(result);frequencyKnown=SUCCEEDED(result);}
            if(needed(originalVertexState&&previous&&previous->vertex==packet->vertex))step(d->SetVertexShader(packet->vertex));
            if(needed(previous&&previous->pixel==packet->pixel))step(d->SetPixelShader(packet->pixel));
            // Keep MRT1 attached across mixed near/far draws. A disabled write
            // mask preserves earlier cavity/shadow pixels without ending the
            // render pass. Devices without independent masks retain RT switches.
            packet->occlusion?++nearCapturePackets:++farCapturePackets;
            const bool attachAuxiliary=stableAuxiliary||packet->occlusion;
            if(needed(auxiliaryKnown&&boundAuxiliary==attachAuxiliary)){
                ++captureTargetBinds;const HRESULT result=d->SetRenderTarget(1,attachAuxiliary?occlusionTarget:nullptr);step(result);
                if(SUCCEEDED(result)){auxiliaryKnown=true;boundAuxiliary=attachAuxiliary;viewportKnown=false;}}
            if(stableAuxiliary&&needed(auxiliaryWritesKnown&&boundAuxiliaryWrites==packet->occlusion)){
                ++captureMaskSets;const HRESULT result=d->SetRenderState(D3DRS_COLORWRITEENABLE1,packet->occlusion?15:0);step(result);
                if(SUCCEEDED(result)){auxiliaryWritesKnown=true;boundAuxiliaryWrites=packet->occlusion;}}
            // Every target transition precedes the captured viewport, including
            // partial viewports and a non-default depth range.
            if(needed(viewportKnown&&!std::memcmp(&boundViewport,&packet->viewport,sizeof boundViewport))){
                const HRESULT result=d->SetViewport(&packet->viewport);step(result);if(SUCCEEDED(result)){boundViewport=packet->viewport;viewportKnown=true;}}
            if(packet->raster[DeferredScissorState]&&needed(previous&&previous->raster[DeferredScissorState]&&
                !std::memcmp(&previous->scissor,&packet->scissor,sizeof(RECT))))step(d->SetScissorRect(&packet->scissor));
            // Warm packets usually share both blocks. Compare their contiguous
            // bytes once; mixed packets retain per-slot writes in original order.
            if(previous&&!std::memcmp(previous->states,packet->states,sizeof packet->states))replaySkipped+=14-unsigned(stableAuxiliary);
            else for(unsigned i=0;i<14;++i)if(!(stableAuxiliary&&keys.states[i].key==D3DRS_COLORWRITEENABLE1)&&needed(previous&&previous->states[i]==packet->states[i]))step(d->SetRenderState(keys.states[i].key,packet->states[i]));
            if(previous&&!std::memcmp(previous->raster,packet->raster,sizeof packet->raster))replaySkipped+=DeferredRasterCount;
            else for(unsigned i=0;i<DeferredRasterCount;++i)if(needed(previous&&previous->raster[i]==packet->raster[i]))step(d->SetRenderState(deferredRasterKeys[i],packet->raster[i]));
            texture(packet->normalStage,packet->normal.get());const DWORD sampler[]={D3DTEXF_LINEAR,D3DTEXF_LINEAR,D3DTEXF_LINEAR,packet->addressU,packet->addressV,FALSE,0,0};
            for(unsigned i=0;i<8;++i)samplerState(packet->normalStage,keys.samplerKeys[i],sampler[i]);
            for(const auto& t:packet->textures){texture(t.stage,t.texture);for(unsigned i=0;i<13;++i)if(DeferredTexture::SamplerMask&(1u<<i))samplerState(t.stage,D3DSAMPLERSTATETYPE(i+1),t.sampler[i]);}
            auto floatConstants=[&](bool vertex,UINT first,const float* values,const float* before,UINT count,bool comparable){
                if(comparable&&count>=192){
                    const auto dirty=NorthlightReplayConstants::Detail::knownFloatSpan(before,values,count);
                    if(needed(!dirty.count))step(vertex?d->SetVertexShaderConstantF(first+dirty.first,values+dirty.first*4,dirty.count):d->SetPixelShaderConstantF(first+dirty.first,values+dirty.first*4,dirty.count));
                    return;
                }
                if(!needed(comparable&&(!count||!std::memcmp(before,values,size_t(count)*4*sizeof(float)))))return;
                UINT begin=0,end=count;
                // Keep one call in the original bank order. Only byte-identical
                // outer float4 registers are already proven by the previous draw.
                if(comparable){
                    while(begin<end&&!std::memcmp(before+begin*4,values+begin*4,4*sizeof(float)))++begin;
                    while(end>begin&&!std::memcmp(before+(end-1)*4,values+(end-1)*4,4*sizeof(float)))--end;
                }
                const float* data=begin?values+begin*4:values;
                step(vertex?d->SetVertexShaderConstantF(first+begin,data,end-begin):d->SetPixelShaderConstantF(first+begin,data,end-begin));
            };
            const bool comparableVertex=originalVertexState&&previous&&previous->vertexFirst==packet->vertexFirst&&previous->vertexCount==packet->vertexCount;
            floatConstants(true,packet->vertexFirst,packet->vertexConstants,comparableVertex?previous->vertexConstants:nullptr,packet->vertexCount,comparableVertex);
            const bool comparablePixel=previous&&previous->first==packet->first&&previous->pixelConstants.size()==packet->pixelConstants.size();
            floatConstants(false,packet->first,packet->pixelConstants.data(),comparablePixel?previous->pixelConstants.data():nullptr,UINT(packet->pixelConstants.size()/4),comparablePixel);
            // An omitted bank has no captured bytes and cannot certify the next packet.
            if(!packet->vertexFloatOnly&&needed(previous&&!previous->vertexFloatOnly&&!std::memcmp(previous->vertexInt,packet->vertexInt,sizeof(packet->vertexInt))))step(d->SetVertexShaderConstantI(0,packet->vertexInt,16));
            if(!packet->pixelFloatOnly&&needed(previous&&!previous->pixelFloatOnly&&!std::memcmp(previous->pixelInt,packet->pixelInt,sizeof(packet->pixelInt))))step(d->SetPixelShaderConstantI(0,packet->pixelInt,16));
            if(!packet->vertexFloatOnly&&needed(previous&&!previous->vertexFloatOnly&&!std::memcmp(previous->vertexBool,packet->vertexBool,sizeof(packet->vertexBool))))step(d->SetVertexShaderConstantB(0,packet->vertexBool,16));
            if(!packet->pixelFloatOnly&&needed(previous&&!previous->pixelFloatOnly&&!std::memcmp(previous->pixelBool,packet->pixelBool,sizeof(packet->pixelBool))))step(d->SetPixelShaderConstantB(0,packet->pixelBool,16));
            bool instanced=false;unsigned consumed=1;
            originalVertexState=true;
            if(SUCCEEDED(hr)){P::Scope draw(profile,P::CaptureDraw,packet->tag);
                const auto batch=packet->splitDepth?MaterialPaletteDraw{}:planMaterialPalette(at);
                if(batch.instances){
                    hr=drawMaterialPalette(at,batch,instanced);
                    if(instanced){consumed=batch.instances;originalVertexState=false;if(!packet->sourceReady)++residentDraws;}
                }
                draw.work(uint64_t(packet->sourceReady?packet->sourceDraw.primitives:mesh->primitiveCount)*consumed);
                if(!instanced&&SUCCEEDED(hr)){
                    auto issue=[&]()->HRESULT {
                        if(packet->sourceReady){
                            const auto& source=packet->sourceDraw;
                            ++sourceDraws;
                            return d->DrawIndexedPrimitive(source.topology,source.base,source.minimum,source.vertices,source.start,source.primitives);
                        }
                        if(resident){
                            ++residentDraws;
                            return mesh->indexed?d->DrawIndexedPrimitive(mesh->topology,placement.baseVertex(),placement.minimumVertex(),mesh->vertexCount,placement.indexStart,mesh->primitiveCount):d->DrawPrimitive(mesh->topology,placement.vertexBase,mesh->primitiveCount);
                        }
                        ++uploadDraws;uploadDrawBytes+=mesh->byteSize();
                        frequencyKnown=viewportKnown=auxiliaryKnown=false;vertexKnown=indexKnown=false;auxiliaryWritesKnown=false;
                        return mesh->indexed?d->DrawIndexedPrimitiveUP(mesh->topology,0,mesh->vertexCount,mesh->primitiveCount,mesh->indices.data(),D3DFMT_INDEX32,mesh->streams[0].bytes.data(),mesh->streams[0].stride):d->DrawPrimitiveUP(mesh->topology,mesh->primitiveCount,mesh->streams[0].bytes.data(),mesh->streams[0].stride);
                    };
                    if(packet->splitDepth)step(d->SetRenderState(D3DRS_ZWRITEENABLE,FALSE));
                    if(SUCCEEDED(hr))hr=issue();
                    // Keep the cutout colour draw read-only even on the last packet.
                    // Only later packets read its private Z. A new 1x batch reseeds
                    // from native depth and the scene resolve overwrites scratch.
                    if(packet->splitDepth&&SUCCEEDED(hr)&&(sizeof(void*)!=4||at+1<deferred.size())){
                        step(d->SetRenderState(D3DRS_ZWRITEENABLE,packet->states[0]));
                        step(d->SetRenderState(D3DRS_COLORWRITEENABLE,0));
                        if(attachAuxiliary)step(d->SetRenderState(D3DRS_COLORWRITEENABLE1,0));
                        if(SUCCEEDED(hr))hr=issue();
                        step(d->SetRenderState(D3DRS_COLORWRITEENABLE,packet->states[4]));
                        if(attachAuxiliary)step(d->SetRenderState(D3DRS_COLORWRITEENABLE1,stableAuxiliary?(packet->occlusion?15:0):packet->states[13]));
                    }
                }}
            if(FAILED(hr)){success=false;break;}
            previous=packet.get();flushed+=consumed;draws[packet->tag/4-1]+=consumed;
            if(consumed>1){if(packet->occlusion)nearCapturePackets+=consumed-1;else farCapturePackets+=consumed-1;}
            if(packet->occlusion){occlusionDrawn=true;if(profile)profile->count(P::OcclusionDraw);}
            at+=consumed-1;
        }
        success=saved.restore()&&success;
        if(success){clearDeferred();result.ok=true;}return success;
    }
    void enableTargetPreparation(bool enabled){normals.enableTargetPreparation(enabled);}
    void prepareAfterPresent(){normals.prepareAfterPresent();}
    void setPersistentCache(const std::filesystem::path& path,const char* backend,const char* identity=nullptr,bool asyncReadback=false){normals.setPersistentCache(path,backend,identity,asyncReadback);}
    void setProfiler(NorthlightMaterialProfile* p){profile=p;normals.setProfiler(p);parallax.setProfiler(p);displacement.setProfiler(p);}
    void setMemoryPressure(bool on,size_t pressureReplayLimit=0,NorthlightStreaming::CpuRetirement* retirement=nullptr,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){
        if(memoryPressure==on)return;memoryPressure=on;
        deferredPacketLimit=on?64:DefaultDeferredPacketLimit;deferredByteLimit=on?1u<<20:8u<<20;
        using Clock=std::chrono::steady_clock;const bool timed=NorthlightRenderThreadProbe::profiling();
        auto started=timed?Clock::now():Clock::time_point{};
        auto phase=[&]{if(!timed)return 0.;const auto ended=Clock::now();const double ms=std::chrono::duration<double,std::milli>(ended-started).count();started=ended;return ms;};
        const size_t sourceBefore=deferredSnapshots.sharedSourceBytes();
        // This frame-boundary clear is required for pressure relief. Do it before
        // lowering the shared cap, avoiding an LRU shrink of entries just discarded.
        const size_t sourceDeferred=on?deferredSnapshots.clearIndexCache(retirement,batch):0;const double sourceClearMs=phase();
        deferredSnapshots.setSnapshotCacheLimit(on?4u<<20:24u<<20);const double sourceLimitMs=phase();
        if(on)sparePackets.clear();
        if(on&&!deferred.empty()){deferredDiscarded+=unsigned(deferred.size());clearDeferred();drawn=occlusionDrawn=false;}
        const double packetClearMs=phase();deferredGPU.setLimit(on?pressureReplayLimit:deferredGPU.defaultLimit());const double replayGpuMs=phase();
        if(on)deferredDeclarations.clear();const double declarationClearMs=phase();
        normals.setMemoryPressure(on);const double normalMs=phase();
        displacement.setMemoryPressure(on,retirement,batch);const double geometryMs=phase();
        sharedPOM.setMemoryPressure(on);const double sharedPomMs=phase();
        logf("MATERIAL_MEMORY pressure=%u normalBudgetMiB=%u geometryBudgetMiB=%u relief=active transitionProfiled=%u sourceBeforeMiB=%.3f sourceAfterMiB=%.3f sourceClearMs=%.3f sourceLimitMs=%.3f packetClearMs=%.3f replayGpuMs=%.3f declarationClearMs=%.3f normalMs=%.3f geometryMs=%.3f sharedPomMs=%.3f sourceDeferredMiB=%.3f",unsigned(on),on?32:96,on?32:128,unsigned(timed),double(sourceBefore)/(1u<<20),double(deferredSnapshots.sharedSourceBytes())/(1u<<20),sourceClearMs,sourceLimitMs,packetClearMs,replayGpuMs,declarationClearMs,normalMs,geometryMs,sharedPomMs,double(sourceDeferred)/(1u<<20));
    }
    void trimMemory(bool releaseReplay=true,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){captureStates.clear();auto* retirement=releaseReplay&&!batch?nullptr:&NorthlightStreaming::cpuRetirement();if(!deferred.empty()){deferredDiscarded+=unsigned(deferred.size());clearDeferred();drawn=occlusionDrawn=false;}sparePackets.clear();sharedMaps[0]={};sharedMaps[1]={};sharedPOM.reset();normals.trimMemory();displacement.trimMemory(retirement,batch);deferredSnapshots.clearIndexCache(retirement,batch);if(releaseReplay){if(!fusedM2SceneDepth.p)resetFusedM2Msaa();deferredGPU.clear();drop(singleDepthSurface);drop(singleDepth);}}
    void setMemoryPressurePolicy(bool episode,bool critical,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){
        gpuScene->setMemoryPressure(episode,critical);
        setMemoryPressure(episode,32u<<20,episode&&(!critical||batch)?&NorthlightStreaming::cpuRetirement():nullptr,episode?batch:nullptr);
        const unsigned packets=episode?(critical?64:512):DefaultDeferredPacketLimit;const size_t bytes=episode&&critical?1u<<20:8u<<20;
        if(deferredPacketLimit!=packets||deferredByteLimit!=bytes){deferredPacketLimit=packets;deferredByteLimit=bytes;
            logf("MATERIAL_MEMORY_POLICY episode=%u critical=%u replayLimitMiB=%zu packetLimit=%u packetMiB=%zu",unsigned(episode),unsigned(critical),deferredGPU.limit()>>20,packets,bytes>>20);}
    }
#if defined(NORTHLIGHT_M2_RECEIVER) && defined(__i386__)
    // All the inputs the opaque geometry check can consume must be known.
    // The retained pair keeps both targets alive until the usual commit.
    bool heldModelGeometry(const DeviceMirror& m)const{
        if(!directInputs||!retainFusedM2Target||!useSceneDepthScratch||!allowFusedM2||
           !m.m2Receiver||fusedM2.normal||!spareColor.p||sceneColor.owner!=spareColor.p||
           sceneColor.desc.Width!=width||sceneColor.desc.Height!=heightPixels||
           sceneColor.desc.MultiSampleType!=D3DMULTISAMPLE_NONE)return false;
        DWORD u,v;
        return m.heldSceneDiffuse(spareColor.p,width,heightPixels)&&m.heldOpaqueMaterial(spareDepth.p,u,v);
    }
    bool heldModelRefusal(const DeviceMirror& m,DWORD alphaFunc)const{
        if(sceneColor.desc.MultiSampleType!=D3DMULTISAMPLE_NONE||width!=sceneColor.desc.Width||
           heightPixels!=sceneColor.desc.Height||width<8||heightPixels<8)return false;
        auto* diffuse=m.heldSceneDiffuse(sceneColor.owner,width,heightPixels);
        if(!diffuse||!normals.cannotAdmit(diffuse,true)||!m.depthKnown||!m.depth||m.viewport.X||m.viewport.Y||
           !m.renderStateKnown[D3DRS_ALPHABLENDENABLE]||m.renderStates[D3DRS_ALPHABLENDENABLE]||
           !m.renderStateKnown[D3DRS_ALPHATESTENABLE])return false;
        if(m.renderStates[D3DRS_ALPHATESTENABLE]&&alphaFunc!=D3DCMP_GREATER&&alphaFunc!=D3DCMP_GREATEREQUAL)return false;
        for(unsigned i=1;i<DeviceMirror::Targets;++i)if(!m.targetAbsent[i]&&!m.targetDeferred(i))return false;
        return true;
    }
#endif
    bool geometryPrepared()const{return displacement.prepared();}
    bool crowdCameraOnly()const{return modes[3]<=1;}
#if defined(_WIN32)
    bool modelMapUnavailable(const Vertex& v,const NorthlightAutoDisplacement::Args& geometry,const DeviceMirror* mirror){
        if(v.kind!=4||modes[3]!=1||modelMinPixels||!v.patched||!geometry.draw.indexed||
           width!=sceneColor.desc.Width||heightPixels!=sceneColor.desc.Height||!captureNeeded(4))return false;
        auto* diffuse=mirror->heldSceneDiffuse(sceneColor.owner,width,heightPixels);
        return diffuse&&mirror->renderStateKnown[D3DRS_ZWRITEENABLE]&&mirror->renderStates[D3DRS_ZWRITEENABLE]&&
            normals.cannotAdmit(diffuse,true);
    }
#ifndef NORTHLIGHT_REPLAY_STAND
    // A read-only depth pass can still prepare displacement on an overlay.
    // Leave missing shaders to recoverVertex if the registry overflowed.
    bool readOnlyMaterialEmpty(IDirect3DVertexShader9* vs,const NorthlightDrawSnapshot::Draw* draw=nullptr)const{
        if(!active())return true;
        const auto v=vertices.find(vs);
        if(v==vertices.end())return !vertexOverflow;
        if(draw&&v->second.kind==4&&modes[3]==3&&v->second.patched&&!displacement.possibleOverlay(*draw)){
            return true;
        }
        return v->second.kind!=1&&(v->second.kind!=4||modes[3]!=3);
    }
    bool normalOnlyCaptureEmpty(IDirect3DVertexShader9* vs,const NorthlightAutoDisplacement::Args& geometry,const DeviceMirror& mirror){
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
        if(admissionTrial.mode!=ModelAdmissionTrial::Off)return false;
#endif
        if(!active()||!drawStateSource||drawStateSource->constantMirror()!=&mirror)return false;
        const auto v=vertices.find(vs);
        if(v==vertices.end()||!modelMapUnavailable(v->second,geometry,&mirror))return false;
        // A refused normal-only material has no geometry of its own to draw.
        // With the live indexed binding, world replay and the normal fallback
        // can read the draw directly. Leave pose and palette work to consumers
        // that survive admission instead of preparing a speculative handoff.
        if(mirror.declaration&&mirror.indices&&mirror.streams[0].buffer&&
           mirror.knownIndexedStreamZero(vs,mirror.declaration)&&displacement.skinned(vs))return true;
        return displacement.rangeCannotPublish(vs,geometry,&mirror,true);
    }
#endif
#endif
#ifndef NORTHLIGHT_REPLAY_STAND
    bool plainLayer(IDirect3DVertexShader9* original,bool allowGeometryMode=false)const{
        if(parallax.shared()||displacement.prepared()||nativeMaterialPending()||
           (singleSampleBatch&&!deferred.empty()&&!drawDeferred))return false;
        const auto v=vertices.find(original);
        if(v==vertices.end())return false;
        // Wall POM requires material 3, 5 or 6. All three require depth writes.
        return (v->second.kind==2&&v->second.patched)||
            (v->second.kind==4&&(modes[3]==1||(allowGeometryMode&&modes[3]==3)));
    }
    bool ordinaryModel(IDirect3DVertexShader9* original,bool allowGeometryMode=false)const{
        // A planned normal-only MRT still uses the original geometry. In
        // direct replay its material binds inside submitGameMaterial, after
        // the native light pass. Do not admit a plan for another shader.
        const auto v=vertices.find(original);
        // Model geometry mode has no parallax fallback. A draw using the
        // original mesh may use this plan only if no replacement was prepared.
        return v!=vertices.end()&&v->second.kind==4&&(modes[3]==1||(allowGeometryMode&&modes[3]==3))&&
               !parallax.shared()&&
               !displacement.prepared()&&(!nativeMaterialPending()||
                   (directInputs&&fusedM2.originalVertex==original))&&
               (!singleSampleBatch||deferred.empty()||drawDeferred);
    }
#endif
    unsigned geometryPrimitives()const{return displacement.preparedPrimitives();}
    bool geometryHeightGPU()const{return displacement.preparedHeightGPU();}
    void allowNativeM2Fusion(bool allow,IDirect3DSurface9* worldDepth,float nearZ,bool warmup=false){allowFusedM2=allow;fusedM2Warmup=warmup;fusedM2WorldDepth=worldDepth;fusedM2Near=nearZ;}
    void retainNativeM2Target(bool retain,bool x86Dxvk=false){
        retainFusedM2Target=retain;
        materialMode=MaterialRunState::select(retain,x86Dxvk,sizeof(void*)==8,std::getenv("NORTHLIGHT_M2_MATERIAL_RUNS"));
        allowMaterialRuns=MaterialRunState::enabled(materialMode,0,frames);
        allowSamplerDeltas=materialMode!=MaterialRunState::Mode::Bank;
#ifdef _WIN32
        const auto* early=std::getenv("NORTHLIGHT_M2_EARLY_NORMAL_REFUSAL");
        earlyModelRefusal=early&&std::strcmp(early,"1")==0;
#endif
    }
#ifdef NORTHLIGHT_M2_RECEIVER
    // A skinned range query cannot contribute a pose after the envelope
    // budget closes, except for the independent single-bone proof. Ask the
    // same predicate as the range owner and keep the regular path on doubt.
    bool captureWarmModel(IDirect3DVertexShader9* vs,const NorthlightAutoDisplacement::Args& geometry,
                          const DeviceMirror& mirror){
        if(!directInputs||!allowFusedM2||modes[3]!=1||modelMinPixels||!rasterReader||
           (profile&&profile->recording())||!drawStateSource||drawStateSource->constantMirror()!=&mirror||
           !mirror.heldByThisThread()||!mirror.active()||!mirror.vertexShaderKnown||mirror.vertexShader!=vs||
           !mirror.pixelShaderKnown||!mirror.pixelShader||!mirror.m2Receiver)return false;
        const auto v=vertices.find(vs);
        if(v==vertices.end()||v->second.kind!=4||!v->second.patched||
           !displacement.rangeCannotPublish(vs,geometry,&mirror,true))return false;
        const float distance=captureRange(4);
        if(!(distance>0)||pixels.find(mirror.pixelShader)==pixels.end())return false;
        constexpr D3DRENDERSTATETYPE keys[]={D3DRS_COLORWRITEENABLE,D3DRS_ZWRITEENABLE,D3DRS_ZENABLE,
            D3DRS_ZFUNC,D3DRS_ALPHAREF,D3DRS_ALPHAFUNC,D3DRS_STENCILENABLE};
        for(auto key:keys)if(!mirror.renderStateKnown[key])return false;
        const auto& r=mirror.renderStates;
        if((r[D3DRS_COLORWRITEENABLE]&7)!=7||!r[D3DRS_ZWRITEENABLE]||!r[D3DRS_ZENABLE]||
           r[D3DRS_STENCILENABLE]||(r[D3DRS_ZFUNC]!=D3DCMP_LESS&&r[D3DRS_ZFUNC]!=D3DCMP_LESSEQUAL))return false;
        if(!planResidentM2(geometry.draw,vs,v->second,mirror.pixelShader,mirror,r[D3DRS_ZFUNC],0,INFINITY,distance))return false;
        profileTag=4*4+modes[3];profilePrimitives=geometry.draw.primitives;
        mirror.m2Receiver->material(mirror,vs,r[D3DRS_COLORWRITEENABLE],r[D3DRS_ZWRITEENABLE]);
        return true;
    }
#endif
    bool nativeMaterialPending()const{return bool(fusedM2.normal);}
    template<class Draw,class Expand,class Fused> HRESULT submitNativeMaterial(Draw draw,const NorthlightEffectCoverage::NativePixel* coverage,Expand expandedMaterial,Fused fused){
        return submitFusedM2(draw,coverage,expandedMaterial,fused);
    }
    void beginDraw(){if(drawDeferred&&!nativeSubmitted)beforeDepthChange();drawDeferred=nativeSubmitted=false;displacement.beginDraw();sharedMaps[0]={};sharedMaps[1]={};sharedPOM.beginDraw();pomInRange=true;profileTag=profilePrimitives=0;
        if(fusedM2.normal){fusedM2.normal={};drop(fusedM2.color.p);drop(fusedM2.depth.p);}
        allowFusedM2=false;fusedM2WorldDepth=nullptr;
        if(profile&&profile->recording()){
            deferredReport=true;deferredReportFrame=profile->frameNumber();
            if(auto* census=profile->shaderCensus())census->haveDraw=false;
        }
        if(profile&&profile->recording()&&profileConfigFrame!=profile->frameNumber()){
            profileConfigFrame=profile->frameNumber();logf("MATERIAL_CONFIG frame=%llu enabled=%u modes=%u/%u/%u/%u normalGain=%.3f normalRange=%.1f pomDepth=%.6f pomRange=%.1f pomSteps=%.0f occlusionRange=%.1f cavity=%.3f selfShadow=%.3f shadowSteps=%.0f lightActive=%.3f sharedPOM=%u nativeGpuEnabled=%u",(unsigned long long)profileConfigFrame,unsigned(enabled),modes[0],modes[1],modes[2],modes[3],strength,range,pomControl[0],pomControl[1],pomControl[2],occlusionDistance(),occlusionControl[2],occlusionControl[0],occlusionControl[1],occlusionLight[3],unsigned(sharedPOM.canTry()),unsigned(active()));}}
    void setGeometryTracking(uint64_t(*identity)(void*,bool),uint64_t(*version)(void*,bool),NorthlightCaptureMetadata::Read metadata,bool keepPositions=false){displacement.tracking(identity,version,metadata,keepPositions);sharedPOM.tracking(identity,version,metadata);deferredSnapshots.setIdentityProvider(identity);deferredSnapshots.setVersionProvider(version);deferredSnapshots.setMetadataProvider(metadata);}
    void setConstantEpochSource(void* context,NorthlightConstantEpoch::Reader reader){displacement.setConstantEpochSource(context,reader);}
    void setTrustedConstantEpochSource(NorthlightConstantEpoch::TrustedSource source){displacement.setTrustedConstantEpochSource(source);}
    void setRasterStateSource(void* context,bool(*reader)(void*,const D3DRENDERSTATETYPE*,unsigned,DWORD*)){rasterContext=context;rasterReader=context==d?reader:nullptr;}
    void setEmptyTargetSource(void* context,bool(*reader)(void*)){emptyTargetContext=context;emptyTargetReader=context==d?reader:nullptr;}
    void setDrawStateSource(ExtensionDevice& source){
        drawStateSource=static_cast<IDirect3DDevice9*>(&source)==d?&source:nullptr;
        parallax.setDrawStateSource(drawStateSource);
    }
    void setSamplerStateSource(void* context,bool(*reader)(void*,DWORD,unsigned,DWORD*)){samplerContext=context;samplerReader=context==d?reader:nullptr;}
    void setVertexIdentity(void* context,VertexIdentity reader){vertexIdentityContext=context;vertexIdentity=reader;}
    template<class Draw,class Submit> HRESULT geometryDraw(Draw draw,bool native,Submit submit){
        if(parallax.shared())return submit([&]{return sharedPOM.drawBound(native);},nullptr);
        return displacement.drawBound(draw,native,[&](unsigned vertices,unsigned primitives,IDirect3DVertexShader9* source){return submit([&]{return d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,vertices,0,primitives);},source);});
    }
    template<class Draw> HRESULT geometryDraw(Draw draw,bool native=false){return geometryDraw(draw,native,[](auto submit,IDirect3DVertexShader9*){return submit();});}
    template<class Submit> bool deferModelOverlay(Submit submit){return displacement.deferModelOverlay(submit);}
    void setProjection(float x,float y,float z){projection[0]=x;projection[1]=y;projection[2]=z;}
    void setTerrainSpecularDistance(float distance){terrainSpecularDistance=distance;}
    void setSolidMaterialSpecular(bool enabled){solidMaterialSpecular=enabled;}
    void setInverseView(const float* rows,bool known=true){worldLightStamp=~std::uint64_t(0);std::copy(rows,rows+12,captureToWorld);displacement.setDistanceView(known?rows:nullptr);}
    void setLight(const float* light){worldLightStamp=~std::uint64_t(0);std::copy(light,light+4,occlusionLight);}
    template<class Source> bool syncWorldLighting(const Source& source){
        const auto stamp=source.materialLightStamp();
        if(stamp==worldLightStamp)return false;
        float light[4],inverseView[12];
        const bool currentView=source.materialLight(light,inverseView);
        setLight(light);setInverseView(inverseView,currentView);
        worldLightStamp=(stamp&~std::uint64_t(1))|std::uint64_t(currentView);
        return true;
    }
    void configure(const NorthlightQuality::Settings& settings){
        const bool retireDisabled=enabled&&!settings.autoBump&&!memoryPressure;
        NorthlightStreaming::CpuRetirementBatch retirement(retireDisabled?&NorthlightStreaming::cpuRetirement():nullptr);
        auto* batch=retireDisabled?&retirement:nullptr;
        displacement.configure(settings,batch);normals.configure(settings);modelMinPixels=settings.autoBumpModelMinPixels;
        const NorthlightMaterialRelief::Parameters relief(settings);
        const bool changed=enabled!=(settings.autoBump!=0)||strength!=relief.strength||range!=relief.distance||
            !std::equal(modes,modes+4,relief.modes)||pomControl[0]!=relief.depth||pomControl[1]!=relief.reach||pomControl[2]!=relief.steps;
        enabled=settings.autoBump!=0;strength=relief.strength;range=relief.distance;
        std::copy_n(relief.modes,4,modes);
        terrain=modes[0]!=0;walls=modes[1]!=0;grass=modes[2]!=0;
        pomControl[0]=relief.depth;pomControl[1]=relief.reach;pomControl[2]=relief.steps;
        const float shadow=relief.shadow,cavity=relief.cavity;
        if(shadow!=occlusionControl[0]||cavity!=occlusionControl[2]||relief.shadowSteps!=occlusionControl[1]||projection[3]!=relief.occlusionDistance)logf("MATERIAL_OCCLUSION shadow=%.2f steps=%u cavity=%.2f sharedRange=%u",shadow,settings.autoParallaxShadowSteps,cavity,settings.autoMaterialOcclusionDistance);
        projection[3]=relief.occlusionDistance;
        occlusionControl[0]=shadow;occlusionControl[1]=relief.shadowSteps;occlusionControl[2]=cavity;
        if(shadow<=0&&cavity<=0){drop(occlusionTarget);drop(occlusionMap);occlusionUnavailable=false;}
        if(changed)logf("AUTOBUMP enabled=%d strength=%.2f distance=%.0f terrain=%d walls=%d grass=%d modes=%u/%u/%u/%u pomDepth=%.6f pomRange=%.0f pomSteps=%.0f",int(enabled),strength,range,int(terrain),int(walls),int(grass),modes[0],modes[1],modes[2],modes[3],pomControl[0],pomControl[1],pomControl[2]);
        if(!enabled)reset(batch);
        bool captureRequired=false;for(unsigned i=0;i<4;++i)captureRequired|=modes[i]&&captureNeeded(i+1);
        if(!captureRequired){resetFusedM2Msaa();deferredDiscarded+=unsigned(deferred.size());clearDeferred();sparePackets.clear();drop(singleDepthSurface);drop(singleDepth);privateDepthCleared=false;sharedMaps[0]={};sharedMaps[1]={};sharedPOM.reset(batch);drop(captureDepth);drop(target);drop(height);drop(occlusionTarget);drop(occlusionMap);drawn=cleared=false;occlusionUnavailable=false;occlusionRetry=0;}
        // Release every COM owner here before handing detached CPU allocations
        // to the existing bounded reaper. Critical memory pressure stays synchronous.
        if(batch){retirement.finish();logf("MATERIAL_RESET queuedCpuMiB=%.3f ownerThreadGpuRelease=1",double(retirement.queuedBytes())/1048576);}
    }
    ~NorthlightAutoBump(){reset();drop(fusedM2ClearPS);drop(fusedM2MergePS);drop(fusedM2PackedMergePS);for(auto& v:vertices){drop(v.second.patched);drop(v.second.shared);drop(v.second.pending);}for(auto*& p:shaders)drop(p);for(auto*& p:sharedShaders)drop(p);for(auto*& p:normalShaders)drop(p);for(auto& groups:nativeCaptures)for(auto& variants:groups)for(auto& n:variants){drop(n.second.shader);drop(n.second.source);}for(auto& formats:fusedM2Pixels)for(auto& variants:formats)for(auto& n:variants){drop(n.second.shader);drop(n.second.source);}}
    void reset(NorthlightStreaming::CpuRetirementBatch* batch=nullptr,bool preserveCaptureSources=false){endNativeMaterialDraw();releaseInputPair();resetFusedM2Msaa();fusedM2PackedUnavailable=false;worldLightStamp=~std::uint64_t(0);depthScratch=nullptr;drop(sceneColor.owner);drop(sceneDepth.owner);drop(singleDepthSurface);drop(singleDepth);captureStates.clear();clearDeferred();sparePackets.clear();deferredSnapshots.clearIndexCache(nullptr,batch,preserveCaptureSources);deferredDeclarations.clear();materialPalette.reset();deferredGPU.clear();sharedMaps[0]={};sharedMaps[1]={};sharedPOM.reset(batch);displacement.reset(batch,preserveCaptureSources);normals.reset();drop(captureDepth);drop(target);drop(height);drop(occlusionTarget);drop(occlusionMap);occlusionUnavailable=false;occlusionRetry=0;singleDepthRetry=0;width=heightPixels=0;cleared=privateDepthCleared=drawn=failed=occlusionCleared=occlusionDrawn=false;}
#ifdef NORTHLIGHT_M2_RECEIVER
    void useDirectModelInputs(bool active){directInputs=active;if(!active)releaseInputPair();}
    void indexReplayShaders(bool active,unsigned& probes,unsigned& hits){
        vertices.enableIndex(active,probes,hits);
        displacement.indexReplayShaders(active,probes,hits);
        for(auto& group:nativeCaptures)for(auto& table:group)table.enableIndex(active,probes,hits);
        for(auto& group:fusedM2Pixels)for(auto& table:group)table.enableIndex(active,probes,hits);
    }
#endif
    void endFrame(){
        releaseInputPair();
        if(drawStateSource&&(materialMode==MaterialRunState::Mode::Dense?
                allowMaterialRuns&&frames%120==0:materialMode!=MaterialRunState::Mode::Off&&frames%31==7)){
            const auto& r=drawStateSource->constantMirror()->materialRun;
            using R=MaterialRunState;
            logf("MATERIAL_RUN frame=%llu cumulative=1 parked=%u reused=%u samplerReuses=%u unproven=%u failures=%u draw=%u raw=%u block=%u bankWrite=%u bankRead=%u samplerWrite=%u samplerRead=%u different=%u boundary=%u audit=%u invalidated=%u variant19=%u variant29=%u longest=%u movedBank=%u changedValues=%u changedOriginal=%u changedSampler=%u samplerTransitions=%u transitionWrites=%u qpc=%lld",
                (unsigned long long)frames,r.parked,r.reused,r.samplerReuses,r.unproven,r.failures,
                r.drains[R::Draw],r.drains[R::Raw],r.drains[R::Block],r.drains[R::BankWrite],r.drains[R::BankRead],
                r.drains[R::SamplerWrite],r.drains[R::SamplerRead],r.drains[R::DifferentMaterial],r.drains[R::Boundary],
                r.drains[R::Audit],r.drains[R::Invalidated],materialClaims19,materialClaims29,r.longest,
                r.movedBank,r.changedValues,r.changedOriginal,r.changedSampler,r.samplerTransitions,r.transitionWrites,materialProfileQpc());
        }
#ifdef _WIN32
        if(earlyModelRefusal&&frames%31==7)
            logf("MATERIAL_REFUSAL_EARLY frame=%u skipped=%u qpc=%lld",frames,skippedModelRefusals,materialProfileQpc());
#endif
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
        refusalProfile.finish(frames);
        if(admissionTrial.mode!=ModelAdmissionTrial::Off&&drawStateSource)
            admissionTrial.finish(drawStateSource->constantMirror()->gate.frame.load(std::memory_order_relaxed));
#endif
        drop(sceneColor.owner);drop(sceneDepth.owner);
        deferredDiscarded+=unsigned(deferred.size());clearDeferred();
        // Reuse within a frame, without retaining captured game resources
        // across frame boundaries or device resets.
        captureStates.clear();
        if(deferredReport||cold.vertexSources||cold.vertexQueued||cold.modelMisses||cold.staticCreates)logf("MATERIAL_COLD frame=%llu sampled=%u enabled=%u vertexSources=%u vertexQueued=%u pendingVertices=%u pendingMaterialRejected=%u vertexCpuMs=%.6f modelMisses=%u modelBuilt=%u modelCpuMs=%.6f staticCreates=%u staticBuilt=%u staticCpuMs=%.6f sourceBytes=%llu",(unsigned long long)(deferredReport?deferredReportFrame:frames),unsigned(deferredReport),unsigned(enabled),cold.vertexSources,cold.vertexQueued,pendingVertices,cold.pendingMaterialRejected,cold.vertexMs,cold.modelMisses,cold.modelBuilt,cold.modelMs,cold.staticCreates,cold.staticBuilt,cold.staticMs,(unsigned long long)cold.sourceBytes);
        cold={};
        if(deferredReport||((queued||flushed||deferredFallback||deferredDiscarded)&&frames%600==0))logf("MATERIAL_DEFERRED frame=%llu sampled=%u enabled=%u queued=%u flushed=%u snapshotFallback=%u liveState=%u preparedGeometry=%u discardedUnused=%u terrain=%u walls=%u grass=%u models=%u earlyRangeRejected=%u opaqueCoverage=%u packetLimit=%u packetMiB=%u sourceMiB=%zu singleSample=%u equalDepthQueued=%u depthSeeds=%u depthBarriers=%u readOnlyDepthSkips=%u",(unsigned long long)(deferredReport?deferredReportFrame:frames),unsigned(deferredReport),unsigned(deferredAllowed),queued,flushed,deferredFallback,deferredUnsafe,deferredGeometry,deferredDiscarded,queuedDomain[0],queuedDomain[1],queuedDomain[2],queuedDomain[3],earlyRangeRejected,opaqueCoverage,deferredPacketLimit,unsigned(deferredByteLimit>>20),deferredSnapshots.snapshotCacheLimit()>>20,singleSampleQueued,equalDepthQueued,depthSeeds,depthBarriers,depthReadOnlySkips);
        if(deferredReport)logf("MATERIAL_DEFERRED_ADMISSION frame=%llu eligible=%u sharing=%u prepared=%u noGeometry=%u pixelShader=%u vertexShader=%u singleDomain=%u singleCoverage=%u singleState=%u singleRange=%u singleDepth=%u",
            (unsigned long long)deferredReportFrame,deferredAdmission.eligible,deferredAdmission.sharing,deferredAdmission.prepared,
            deferredAdmission.noGeometry,deferredAdmission.pixelShader,deferredAdmission.vertexShader,deferredAdmission.singleDomain,
            deferredAdmission.singleCoverage,deferredAdmission.singleState,deferredAdmission.singleRange,deferredAdmission.singleDepth);
        if(deferredReport||((queued||flushed||deferredFallback)&&frames%600==0)){
            logf("MATERIAL_REPLAY_CONTENT frame=%llu captureTests=%u captureHits=%u captureComparedBytes=%zu",(unsigned long long)(deferredReport?deferredReportFrame:frames),deferredSnapshots.replayContentTests(),deferredSnapshots.replayContentHits(),deferredSnapshots.replayContentComparedBytes());
            logf("MATERIAL_BATCH_SOURCE frame=%llu textureGuard=%u textureDraws=%u writeBarriers=%u refusedTexture=%u snapshotBudget=%u snapshotStreams=%u batchLimit=%u sourceHits=%u sourcePeerHits=%u sourceMisses=%u sourceReadBytes=%zu sourceEntries=%zu sourceBytes=%zu sourceLimitMiB=%zu",(unsigned long long)(deferredReport?deferredReportFrame:frames),unsigned(textureWriteGuarded),deferredTextureDraws,textureBarriers,textureRefused,snapshotBudget,snapshotStreams,batchLimit,deferredSnapshots.snapshotCacheHits(),deferredSnapshots.residentPeerHits(),deferredSnapshots.snapshotCacheMisses(),deferredSnapshots.bytesRead(),deferredSnapshots.snapshotCacheEntries(),deferredSnapshots.snapshotCacheBytes(),deferredSnapshots.snapshotCacheLimit()>>20);
            logf("MATERIAL_SOURCE_LIFETIME frame=%llu participants=%zu limitMiB=%zu retainedBytes=%zu liveBytes=%zu liveObjects=%zu metadataBytes=%zu sharedHits=%u gpuIdentityHits=%u gpuReconstructedHits=%u gpuIdentityBytes=%zu gpuChargedBytes=%zu gpuQueueBytes=%zu globalIdentityBytes=%zu globalCpuBytes=%zu",(unsigned long long)(deferredReport?deferredReportFrame:frames),deferredSnapshots.sharedSourceParticipants(),deferredSnapshots.sharedSourceLimit()>>20,deferredSnapshots.sharedSourceBytes(),deferredSnapshots.sourceLiveBytes(),deferredSnapshots.sourceLiveObjects(),deferredSnapshots.sharedSourceMetadataBytes(),deferredSnapshots.sharedSourceHits(),deferredGPU.stats().identityHits,deferredGPU.stats().reconstructedHits,deferredGPU.stats().identityBytes,deferredGPU.chargedBytes(),deferredGPU.queueBytes(),NorthlightSourceIdentity::identityLiveBytes.load(std::memory_order_relaxed),NorthlightSourceIdentity::cpuLiveBytes.load(std::memory_order_relaxed));
            displacement.reportSources(deferredReport?deferredReportFrame:frames);
        }
        if(deferredReport||((queued||flushed||deferredFallback)&&frames%600==0)){
            logf("MATERIAL_BATCH_STATE frame=%llu issued=%u skippedIdentical=%u packetPixelReadsSkipped=%u packetVertexBankReuses=%u sharedMeshPackets=%u sharedMeshBytes=%llu placementReuses=%u",(unsigned long long)(deferredReport?deferredReportFrame:frames),replaySetters,replaySkipped,packetPixelReadsSkipped,packetVertexBankReuses,sharedMeshPackets,(unsigned long long)sharedMeshBytes,placementReuses);
            logf("MATERIAL_TARGETS frame=%llu independentMasks=%u stableFlushes=%u switchedFlushes=%u nearPackets=%u farPackets=%u targetBinds=%u maskSets=%u cavityRange=%.1f farOcclusionWrites=0",(unsigned long long)(deferredReport?deferredReportFrame:frames),unsigned(independentCaptureWrites),stableCaptureFlushes,switchedCaptureFlushes,nearCapturePackets,farCapturePackets,captureTargetBinds,captureMaskSets,occlusionDistance());
            logf("GPU_SCENE consumer=materials frame=%llu residentHits=%u crossConsumerHits=%u reusedDrawBytes=%zu ownedBytes=%zu ownedLimitMiB=%zu spareLoans=%u spareLoanedBytes=%zu sceneChargedBytes=%zu sceneLimitBytes=%zu",(unsigned long long)(deferredReport?deferredReportFrame:frames),deferredGPU.counters().hits,deferredGPU.counters().crossOwner,deferredGPU.reused(),deferredGPU.bytes(),deferredGPU.limit()>>20,deferredGPU.counters().loans,deferredGPU.counters().loanedBytes,gpuScene->native.chargedBytes(),std::min(gpuScene->native.totalLimit(),gpuScene->materials.limit()+gpuScene->shadows.limit()));
            const auto& g=deferredGPU.stats();const auto population=deferredGPU.population();
            logf("MATERIAL_BATCH_GPU frame=%llu residentDraws=%u upDraws=%u upBytes=%llu uploadedBytes=%zu reusedBytes=%zu cacheBytes=%zu cacheLimitMiB=%zu residentMeshes=%zu probationMeshes=%zu created=%u createCpuMs=%.4f warmup=%u attemptDeferred=%u byteDeferred=%u timeDeferred=%u evicted=%u expired=%u countPressure=%u bytePressure=%u probationEvictions=%u residentEvictions=%u countOnlyProbationEvictions=%u",(unsigned long long)(deferredReport?deferredReportFrame:frames),residentDraws,uploadDraws,(unsigned long long)uploadDrawBytes,deferredGPU.uploaded(),deferredGPU.reused(),deferredGPU.bytes(),deferredGPU.limit()>>20,population.resident,population.probation,g.created,g.createMs,g.warmup,g.attemptDeferred,g.uploadByteDeferred,g.timeDeferred,g.evictions,g.expiredEntries,g.countPressure,g.bytePressure,g.probationEvictions,g.residentEvictions,g.countOnlyProbationEvictions);
            logf("MATERIAL_GAME_GEOMETRY frame=%llu draws=%u invalidated=%u sourcePaletteSaved=%u guardedPackets=%u writeBarriers=%u",(unsigned long long)(deferredReport?deferredReportFrame:frames),sourceDraws,sourceInvalidated,sourcePaletteSaved,guardedSourcePackets,guardedSourceBarriers);
        }
        if(deferredReport&&(paletteDraws||paletteShaderRefusals||paletteBindRefusals))logf("MATERIAL_PALETTE frame=%llu draws=%u packets=%u shaderRefusals=%u bindRefusals=%u liftedSaved=%u",
            (unsigned long long)deferredReportFrame,paletteDraws,palettePackets,paletteShaderRefusals,paletteBindRefusals,paletteLiftedSaved);
        paletteDraws=palettePackets=paletteShaderRefusals=paletteBindRefusals=paletteLiftedSaved=0;
        if(modelMinPixels&&deferredReport)displacement.reportModelScreenLod(unsigned(deferredReportFrame));
        captureTargetBinds=captureMaskSets=stableCaptureFlushes=switchedCaptureFlushes=nearCapturePackets=farCapturePackets=0;
        residentDraws=uploadDraws=placementReuses=replaySetters=replaySkipped=packetPixelReadsSkipped=packetVertexBankReuses=sharedMeshPackets=0;sharedMeshBytes=uploadDrawBytes=0;deferredGPU.beginFrame();deferredReport=false;
        sourceDraws=sourceInvalidated=sourcePaletteSaved=guardedSourcePackets=guardedSourceBarriers=0;

        singleSampleQueued=equalDepthQueued=depthSeeds=depthBarriers=depthReadOnlySkips=0;queued=flushed=deferredFallback=deferredDiscarded=deferredUnsafe=deferredGeometry=0;
        deferredAdmission={};
        std::fill(std::begin(queuedDomain),std::end(queuedDomain),0);earlyRangeRejected=opaqueCoverage=0;
        deferredTextureDraws=textureBarriers=snapshotBudget=snapshotStreams=textureRefused=batchLimit=0;deferredSnapshots.clearFrame();
        if(occlusionRetry)--occlusionRetry;
        worldLightStamp=~std::uint64_t(0);
        displacement.endFrame();
        sharedMaps[0]={};sharedMaps[1]={};sharedPOM.endFrame();if(frames%600==0)sharedPOM.report();
        normals.endFrame();
        parallax.endFrame();
        if(drawn&&frames%600==0){normals.report();auto& cache=NorthlightMaterialTextures::cache();const auto& c=cache.counts;logf("MHEIGHT cached=%u bytes=%zu uploads=%llu retained=%llu failed=%llu invalidated=%llu evicted=%llu rectChanges=%llu hashBuilds=%llu",cache.size(),cache.bytes(),(unsigned long long)c.uploads,(unsigned long long)c.retained,(unsigned long long)c.failed,(unsigned long long)c.invalidations,(unsigned long long)c.evictions,(unsigned long long)cache.rectChanges,(unsigned long long)cache.hashBuilds);}
        if((drawn||rangeTests)&&frames%600==0){logf("MATERIAL_RANGE proven=%u captureRejected=%u nativePomRejected=%u",rangeTests,rangeRejected,pomRangeRejected);displacement.reportHeightGPU();displacement.reportModelOverlay();}
        if(drawn&&frames%600==0)logf("AUTOBUMP captured terrain=%u walls=%u grass=%u models=%u target=%ux%u bytes=%llu rejected=%u",draws[0],draws[1],draws[2],draws[3],width,heightPixels,(unsigned long long)width*heightPixels*8,rejected);
        if(frames%600==0&&(invisibleRejected||noCaptureRequired))logf("MATERIAL_ADMISSION invisible=%u noCaptureContribution=%u",invisibleRejected,noCaptureRequired);
        if(frames%600==0&&(displacementLodSmall||displacementLodFar||displacementLodSide))
            logf("DISPLACEMENT_LOD earlySmall=%u earlyFar=%u earlySide=%u",displacementLodSmall,displacementLodFar,displacementLodSide);
        if((fusedM2Candidates||fusedM2Draws||fusedM2Fallbacks)&&frames%120==0)
            logf("MATERIAL_M2_FUSION frame=%u candidates=%u fused=%u fallback=%u provenance=%u targets=%u shader=%u state=%u bind=%u ms=%u merged=%u packed=%u viewportWritesSkipped=%u",
                frames,fusedM2Candidates,fusedM2Draws,fusedM2Fallbacks,fusedM2Rejections[0],fusedM2Rejections[1],fusedM2Rejections[2],fusedM2Rejections[3],fusedM2Rejections[4],fusedM2MsaaDrawn?fusedM2SampleCount:1,unsigned(fusedM2MsaaComplete),unsigned(fusedM2MsaaComplete&&fusedM2DepthBase),fusedM2SkippedViewports);
        if(memoryPressure)resetFusedM2Msaa();else endFusedM2MsaaFrame();
        allowMaterialRuns=MaterialRunState::enabled(materialMode,fusedM2Draws,frames+1);
        fusedM2Candidates=fusedM2Draws=fusedM2Fallbacks=0;
        fusedM2SkippedViewports=0;
        std::fill_n(fusedM2Rejections,5,0);
        for(auto& n:draws)n=0;rejected=rangeTests=rangeRejected=pomRangeRejected=invisibleRejected=noCaptureRequired=0;cleared=privateDepthCleared=drawn=occlusionCleared=occlusionDrawn=false;pomInRange=true;if(singleDepthRetry)--singleDepthRetry;++frames;
    }
    bool active()const{return enabled&&(modes[0]||modes[1]||modes[2]||modes[3])&&(strength>0||occlusionControl[2]>0||
        ((modes[0]==2||modes[1]==2||modes[1]==3||modes[2]==2||modes[3]==2)&&pomControl[0]>0)||
        ((modes[0]==3||modes[1]==3||modes[2]==3||modes[3]==3)&&displacement.hasDisplacement()))&&!failed;}
    IDirect3DTexture9* texture()const{return active()&&drawn?(fusedM2MsaaComplete?(fusedM2DepthBase?fusedM2Merged:fusedM2Resolved):height):nullptr;}
    bool capturedFoliage()const{return draws[2]!=0;}
    bool hasCaptureResources()const{return height!=nullptr;}
    bool capturedThisFrame()const{return active()&&drawn&&deferred.empty();}
    IDirect3DTexture9* occlusionTexture()const{return active()&&drawn&&occlusionDrawn?occlusionMap:nullptr;}
    IDirect3DSurface9* completedPrivateDepth()const{return privateDepthCleared&&deferred.empty()&&!failed?captureDepth:nullptr;}
    float occlusionDistance()const{return std::min(range,projection[3]);}
    float gain()const{return texture()?strength:0;}
    float distance()const{return range;}
    const NorthlightNativePOM* nativePOM()const{return parallax.nativePOM();}
    const NorthlightNativeDisplacement* nativeDisplacement()const{return displacement.nativeDisplacement();}
    template<class Draw> HRESULT nativeDraw(Draw draw,IDirect3DVertexShader9* provenVS=nullptr,IDirect3DPixelShader9* provenPS=nullptr){
        beforeNativeDraw();
        using P=NorthlightMaterialProfile;
        const bool materialActive=active();
        auto native=[&]{
            auto* census=profile?profile->shaderCensus():nullptr;
            const bool observed=census&&census->haveDraw;
            const unsigned tag=profileTag?profileTag:observed?(census->draw.kind==NorthlightShaderDrawCensus::Wmo?8:16):0;
            HRESULT result;
            int span;
            {
                P::Scope timing(tag?profile:nullptr,P::NativeDraw,tag,materialActive);
                timing.work(displacement.prepared()?displacement.preparedPrimitives():observed?census->primitives:profilePrimitives);
                result=draw();span=timing.span;
            }
            if(observed)profile->shaderSubmitted(span,SUCCEEDED(result));
            return result;
        };
        if(!materialActive||!pomInRange||pomControl[0]<=0||(modes[0]!=2&&modes[1]!=2&&modes[1]!=3&&modes[2]!=2&&modes[3]!=2))return native();
        struct BoundShaders {IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;~BoundShaders(){drop(vs);drop(ps);}} bound;
        auto* source=provenVS;
        const bool borrowed=!source&&drawStateSource&&drawStateSource->peekVertexShader(source);
        if(!source){if(FAILED(d->GetVertexShader(&bound.vs)))return native();source=bound.vs;}
        auto v=vertices.find(source);
        const auto eligible=[&]{return v->second.kind<=4&&parallaxMode(v->second.kind);};
        if(v!=vertices.end()&&!eligible())return native();
        // The draw can replace the shaders. Hold the original binding after
        // the mode check so it stays alive until the state is restored.
        if(borrowed&&(FAILED(d->GetVertexShader(&bound.vs))||bound.vs!=source))return native();
        if(!provenPS&&FAILED(d->GetPixelShader(&bound.ps)))return native();
        if(v==vertices.end()){
            v=recoverVertex(source);
            if(v==vertices.end()||!eligible())return native();
        }
        const auto p=pixels.find(provenPS?provenPS:bound.ps);
        if(p==pixels.end())return native();
        const unsigned domain=v->second.kind,material=p->second;
        if((domain==1&&material>2)||(domain==2&&material!=3&&material!=5&&material!=6)||(domain==3&&material!=4))return native();
        if(!ensureVertex(v->first,v->second))return native();
        return parallax.draw(v->first,v->second.patched,material,projection,pomControl,native,domain==4,bound.vs,bound.ps,&sharedPOM,v->second.shared,provenVS!=nullptr);
    }
    void registerVertex(IDirect3DVertexShader9* original,std::uint64_t hash,const DWORD* code,size_t count,unsigned modelFamily=0,bool provenWmo=false){
        auto found=vertices.find(original);if(found!=vertices.end()){drop(found->second.patched);drop(found->second.shared);if(found->second.pending){drop(found->second.pending);--pendingVertices;}vertices.erase(found);}
        const unsigned k=modelFamily==3?4:provenWmo?2:kind(kAutoBumpVertex,hash);if(!k)return;if(vertices.size()>=4096){vertexOverflow=true;return;}
        if(!active()||!modes[k-1]){auto added=vertices.emplace(original,Vertex{nullptr,k}).first;original->AddRef();added->second.pending=original;added->second.pendingHash=hash;++pendingVertices;++cold.vertexQueued;return;}
        ++cold.vertexSources;cold.sourceBytes+=count*sizeof(DWORD);ColdTimer timer{cold.vertexMs};
        Vertex vertex;vertex.kind=k;vertex.pendingHash=hash;if(compileVertex(original,vertex,code,count))try{vertices.emplace(original,vertex);}catch(...){drop(vertex.patched);throw;}
    }
    void registerPixel(IDirect3DPixelShader9* original,std::uint64_t hash){
        pixels.erase(original);const unsigned k=kind(kAutoBumpPixel,hash);
        if(k&&pixels.size()<4096)pixels[original]=k;
    }
    template<class Draw> void capture(IDirect3DVertexShader9* original,Draw draw,bool userMemory=false,const NorthlightAutoDisplacement::Args* geometry=nullptr,const NorthlightCaptureMetadata::PositionBounds* positions=nullptr,NorthlightAutoDisplacement::CaptureSource* source=nullptr,
                                     const std::shared_ptr<const NorthlightDrawSnapshot::Mesh>* sourceHint=nullptr){
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
        auto refusalPath=refusalProfile.begin(frames);
#endif
        using P=NorthlightMaterialProfile;
        P::MaterialAttempt materialAttempt(profile);
        if(source)source->clear();
        pomInRange=true;
        if(!active())return;
        auto v=vertices.find(original);if(v==vertices.end())v=recoverVertex(original);if(v==vertices.end())return;
        const unsigned domain=v->second.kind;
        profileTag=domain*4+modes[domain-1];profilePrimitives=geometry?geometry->draw.primitives:0;
        P::Scope timing(profile,P::Admission,profileTag);if(profile)profile->count(P::Candidates);
        float nearestDepth=0,farthestDepth=INFINITY;bool rangeAttempted=false;
        const auto* sourceMirror=drawStateSource?drawStateSource->constantMirror():nullptr;
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
        ModelAdmissionTrial::Check admissionCheck{nullptr,materialAttempt,source};
        // A compiled normal-only model with no remaining source handoff
        // cannot contribute once a stable map miss is guaranteed. Decide
        // before gathering seven raster states, the pixel pair and range.
        if(sourceMirror&&admissionTrial.mode!=ModelAdmissionTrial::Off&&
           (admissionTrial.mode==ModelAdmissionTrial::Verify||
            admissionTrial.active(sourceMirror->gate.frame.load(std::memory_order_relaxed)))&&
           geometry&&!userMemory&&modelMapUnavailable(v->second,*geometry,sourceMirror)&&
           displacement.rangeCannotPublish(original,*geometry,sourceMirror,true)){
            ++admissionTrial.proposed;
            if(admissionTrial.mode==ModelAdmissionTrial::Verify)admissionCheck.trial=&admissionTrial;
            else{
                ++admissionTrial.skipped;materialAttempt.result=P::NormalRefused;
                if(profile)profile->count(P::EarlyNormalRefused);
                return;
            }
        }
#endif
        NorthlightAutoDisplacement::CaptureSource geometrySource;
        const auto handoff=[&]{
            if(source&&geometrySource.mesh&&geometrySource.declaration){source->setGeometry(geometrySource.mesh,geometrySource.declaration);source->pose=geometrySource.pose;source->bank=geometrySource.bank;}
        };
        if((domain==1&&!terrain)||(domain==2&&!walls)||(domain==3&&!grass)||(domain==4&&!modes[3]))return;
        constexpr unsigned visibilityCount=2,depthCount=5;
        static constexpr D3DRENDERSTATETYPE admissionKeys[visibilityCount+depthCount]={
            D3DRS_COLORWRITEENABLE,D3DRS_ZWRITEENABLE,D3DRS_ZENABLE,D3DRS_ZFUNC,
            D3DRS_ALPHAREF,D3DRS_ALPHAFUNC,D3DRS_STENCILENABLE};
        DWORD raster[visibilityCount+depthCount];
        const bool knownRaster=rasterReader&&rasterReader(rasterContext,admissionKeys,visibilityCount+depthCount,raster);
        if(knownRaster){if(profile)profile->count(P::AdmissionRasterBatch);}
        else if(!readStates(admissionKeys,visibilityCount,raster))return;
        const DWORD colorWrite=raster[0],depthWrite=raster[1];
#ifdef NORTHLIGHT_M2_RECEIVER
        if(knownRaster&&domain==4&&sourceMirror&&sourceMirror->m2Receiver)
            sourceMirror->m2Receiver->material(*sourceMirror,original,colorWrite,depthWrite);
#endif
        if(!(colorWrite&7)){++invisibleRejected;return;}
        if(!depthWrite&&domain!=1){
            if(domain==4&&modes[3]==3&&geometry&&ensureVertex(original,v->second))displacement.prepareModelOverlay(original,*geometry);
            ++invisibleRejected;return;
        }
        if(!v->second.patched&&(!v->second.pending||v->second.failed))return;
        // Reject real stencil/depth tests before pose scans and snapshots.
        DWORD* const depth=raster+visibilityCount;
        if(!knownRaster&&!readStates(admissionKeys+visibilityCount,depthCount,depth))return;
        const DWORD z=depth[0],zfunc=depth[1],ref=depth[2],alphaFunc=depth[3],stencil=depth[4];
        if(!z||zfunc==D3DCMP_ALWAYS||zfunc==D3DCMP_NEVER||!northlightMaterialStencilAllows(d,stencil))return;
        const bool geometryMode=modes[domain-1]==3;
        const float geometryRange=geometryMode?displacement.geometryRange(domain):0.f;
        bool skipGeometry=geometryMode&&geometryRange<=0;
        // Unsupported material pairs cannot capture or apply native POM.
        // Reject them before reading geometry or evaluating a skin envelope.
        NorthlightDrawSnapshot::Ref<IDirect3DPixelShader9> nativeSource;
        IDirect3DPixelShader9* pixel=nullptr;
        unsigned material=0;
        const float materialRange=captureRange(domain);
        const bool needsCapture=materialRange>0;
        if(needsCapture||geometryMode){
            const auto rejected=[&]{cold.pendingMaterialRejected+=v->second.pending!=nullptr;};
            const bool borrowed=drawStateSource&&drawStateSource->peekPixelShader(pixel);
            if(!borrowed){
                if(FAILED(d->GetPixelShader(nativeSource.out()))||!nativeSource.p){rejected();return;}
                pixel=nativeSource.p;
            }
            const auto p=pixels.find(pixel);if(p==pixels.end()){rejected();return;}
            material=p->second;
            if((domain==1&&material>2)||(domain==2&&material!=3&&material!=5&&material!=6)||(domain==3&&material!=4)){rejected();return;}
        }
        if(!ensureVertex(original,v->second))return;
        const auto stableRefusal=[&]{
            D3DVIEWPORT9 viewport{};bool sameTarget=false;
            return sceneColor.owner&&drawStateSource->knownFrameViewport(sceneColor.owner,sameTarget,viewport)&&sameTarget&&
                width==viewport.Width&&heightPixels==viewport.Height&&width==sceneColor.desc.Width&&heightPixels==sceneColor.desc.Height;
        };
        const auto readMapRefusal=[&](IDirect3DBaseTexture9*& diffuse){
            return domain==4&&!geometryMode&&drawStateSource&&drawStateSource->peekTexture(0,diffuse);
        };
#ifdef _WIN32
        const auto noRangeHandoff=[&]{
            return !source||!geometry||displacement.rangeCannotPublish(original,*geometry,sourceMirror);
        };
        if(earlyModelRefusal&&domain==4&&modes[3]==1&&!modelMinPixels&&needsCapture){
            IDirect3DBaseTexture9* diffuse=nullptr;
            // A stable target keeps the exhausted budget valid. Preserve the
            // original path whenever this draw can publish a mesh, pose or bank.
            if(readMapRefusal(diffuse)&&normals.cannotAdmit(diffuse,true)&&stableRefusal()&&noRangeHandoff()){
                materialAttempt.result=P::NormalRefused;
                ++skippedModelRefusals;
                if(profile)profile->count(P::EarlyNormalRefused);
                return;
            }
        }
#endif
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
        if(refusalPath.sampled&&domain==4&&!geometryMode){
            refusalPath.proof=MaterialRefusalProfile::stamp();
            IDirect3DBaseTexture9* diffuse=nullptr;
            refusalPath.early=readMapRefusal(diffuse)&&normals.cannotAdmit(diffuse,true)&&stableRefusal();
            refusalProfile.predicted+=refusalPath.early;
            refusalPath.independent=refusalPath.early&&modes[3]==1&&!modelMinPixels&&noRangeHandoff();
            refusalPath.range=MaterialRefusalProfile::stamp();
        }
#endif
        if(geometry&&(!geometryMode||domain==4||!displacement.skinned(original))){float nearest=0;
            NorthlightMaterialViewBounds::DisplacementLod lod{geometryRange};
            const bool coarseOnly=domain==4&&geometryMode&&displacement.skinned(original);
            constexpr double farLimit=NorthlightModelNormalRange::FarDepth;
            const double singleBoneLimit=domain==4&&!geometryMode&&needsCapture?std::min(double(materialRange),farLimit):farLimit;
            rangeAttempted=true;
            const bool rangeKnown=displacement.nearestMaterialDepth(original,*geometry,nearest,geometryMode,positions,domain==4&&deferredAllowed?&farthestDepth:nullptr,domain==4&&(coarseOnly||deferredAllowed||source)?&geometrySource:nullptr,coarseOnly,
                sourceHint,sourceMirror,geometryRange>0?&lod:nullptr,singleBoneLimit);
            if(coarseOnly&&!rangeKnown)rangeAttempted=false; // No exact pose was attempted; preserve late batch admission.
            handoff();
            if(rangeKnown){++rangeTests;
                nearestDepth=nearest;
                if(nearest>=pomControl[1]){pomInRange=false;++pomRangeRejected;}
                if(geometryRange>0&&(lod.small||lod.outOfRange||nearest>geometryRange)){
                    skipGeometry=true;pomInRange=false;
                    if(nearest>geometryRange)++displacementLodFar;
                    else if(lod.outOfRange)++displacementLodSide;
                    else ++displacementLodSmall;
                }
                const float needed=std::max(materialRange,geometryRange);
                if(needed>0&&nearest>needed){materialAttempt.result=P::OutsideRange;++rangeRejected;++earlyRangeRejected;if(profile)profile->count(P::RangeRejected);return;}}
        }
        if(modelMinPixels&&domain==4&&needsCapture&&geometry&&drawStateSource&&sceneColor.owner){
            D3DVIEWPORT9 viewport{};bool sceneTarget=false;
            if(drawStateSource->knownFrameViewport(sceneColor.owner,sceneTarget,viewport)&&sceneTarget&&
               !viewport.X&&!viewport.Y&&viewport.Width==sceneColor.desc.Width&&viewport.Height==sceneColor.desc.Height&&viewport.Height){
                const float parallaxRange=parallaxMode(domain)&&pomControl[0]>0?pomControl[1]:0.f;
                const float preserve=std::max({displacement.geometryRange(domain),occlusionDistance(),parallaxRange});
                const bool omitted=displacement.omitSmallModelDetail(original,*geometry,geometrySource,
                    double(viewport.Width)/viewport.Height,float(modelMinPixels),preserve);
                handoff();
                if(omitted){materialAttempt.result=P::SmallModel;pomInRange=false;return;}
            }
        }
        if(!needsCapture&&(!geometryMode||skipGeometry)){materialAttempt.result=P::NoContributionExit;++noCaptureRequired;if(profile)profile->count(P::NoContribution);return;}
        IDirect3DBaseTexture9* knownDiffuse=nullptr;
        const bool stableMap=readMapRefusal(knownDiffuse);
        const bool mapRefused=stableMap&&normals.cannotAdmit(knownDiffuse,true);
        // A target resize can reset the cache and free its build budget.
        if(mapRefused&&stableRefusal()){
            materialAttempt.result=P::NormalRefused;
            if(profile)profile->count(P::EarlyNormalRefused);
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
            refusalProfile.reject(frames,refusalPath,source);
#endif
            return;
        }
        materialAttempt.result=P::CaptureUnavailable;
        timing.next(P::CaptureSetup);
#ifdef NORTHLIGHT_M2_RECEIVER
        if(directInputs&&domain==4&&modes[3]==1&&knownRaster&&rangeAttempted&&!stencil&&!userMemory&&
           geometry&&sourceMirror&&pixel&&!nativeSource.p&&(!profile||!profile->recording())&&
           planResidentM2(geometry->draw,original,v->second,pixel,*sourceMirror,zfunc,nearestDepth,farthestDepth,materialRange)){
            materialAttempt.result=P::PlannedFused;return;
        }
#endif
        // Preserve the range and geometry handoff even if there is no
        // normal-map budget left to record the material draw.
        const auto prepareGeometry=[&](const NorthlightAutoDisplacement::Admission& admission,bool finalOwner){
            if(domain>4||!geometryMode||!geometry||skipGeometry)return true;
            // Keep a successful range preflight if preparation fails. With
            // neither an earlier owner nor a replay, publish directly.
            auto* output=finalOwner&&source&&!geometrySource.mesh&&!source->mesh?source:&geometrySource;
            displacement.prepare(original,domain,material,*geometry,&admission,output,std::max(materialRange,geometryRange),
                                 &geometrySource,domain==2?v->second.patched:nullptr,sourceHint,sourceMirror);
            if(output!=source)handoff();
            nearestDepth=displacement.nearestPreparedDepth();
            farthestDepth=std::min(farthestDepth,displacement.farthestPreparedDepth());
            if(displacement.rejectedDisplacementDetail())pomInRange=false;
            if(needsCapture&&nearestDepth>materialRange){
                materialAttempt.result=P::OutsideRange;++rangeTests;++rangeRejected;
                if(profile)profile->count(P::RangeRejected);
                return false;
            }
            return true;
        };
#if defined(NORTHLIGHT_M2_RECEIVER) && defined(__i386__)
        // This draw has passed colour/depth admission. Only a complete
        // snapshot of the same single-sample target can prove a final miss.
        if(!equalDepthBatchAllowed&&memoryPressure&&domain==4&&geometryMode&&needsCapture&&
           !useSceneDepthScratch&&knownRaster&&geometry&&!userMemory&&!geometry->vertices&&
           sourceMirror&&pixel&&!nativeSource.p&&heldModelRefusal(*sourceMirror,alphaFunc)){
            if(profile)profile->count(P::KnownCaptureState);
            const NorthlightAutoDisplacement::Admission admission{z,depthWrite,0,
                sourceMirror->renderStates[D3DRS_ALPHATESTENABLE],0,0,alphaFunc};
            if(!prepareGeometry(admission,true))return;
            materialAttempt.result=P::NormalRefused;
            if(profile)profile->count(P::EarlyNormalRefused);
            return;
        }
#endif
        bool geometryChecked=false;
#if defined(NORTHLIGHT_M2_RECEIVER) && defined(__i386__)
        // Only move the normal geometry check ahead of the replay-state save.
        // A failed fast plan keeps its pose, range and source for the slow path.
        if(domain==4&&geometryMode&&knownRaster&&needsCapture&&!stencil&&
           geometry&&geometry->draw.indexed&&geometry->draw.topology==D3DPT_TRIANGLELIST&&
           !userMemory&&!geometry->vertices&&pixel&&!nativeSource.p&&sourceMirror&&
           privateDepthSupported(zfunc)&&(!profile||!profile->recording())&&heldModelGeometry(*sourceMirror)){
            const NorthlightAutoDisplacement::Admission opaque{z,depthWrite,FALSE,FALSE,0,0,alphaFunc};
            if(!prepareGeometry(opaque,false))return;
            geometryChecked=true;
            // Do not bypass a pending range query that could enable deferred capture.
            if(!displacement.prepared()&&(!deferredAllowed||!depthScratch||!v->second.deferredSafe||
               rangeAttempted||std::isfinite(farthestDepth)||displacement.rangeCannotPublish(original,*geometry,sourceMirror,true))&&
               planResidentM2(geometry->draw,original,v->second,pixel,*sourceMirror,zfunc,
                              nearestDepth,farthestDepth,materialRange)){
                materialAttempt.result=P::PlannedFused;return;
            }
        }
#endif
        // Admission above reads state and may create resources. The first
        // replay binding change needs an owned copy of the original shader.
        if(pixel&&!nativeSource.p){pixel->AddRef();nativeSource.p=pixel;}
        ReplayState saved(d,original,D3DVIEWPORT9{},profile);saved.pixel=nativeSource.p;nativeSource.p=nullptr;auto* native=saved.pixel;NorthlightSharedPOM::Binding sharedBinding(d);
        NativeCapture* model=nullptr;
        saved.stencilEnabled=stencil;
        ExtensionDevice::MaterialCaptureState inputs;
#ifdef NORTHLIGHT_M2_RECEIVER
        const bool recycle=directInputs&&domain==4&&
            (modes[3]==1||(modes[3]==3&&retainFusedM2Target&&useSceneDepthScratch));
        const bool knownInputs=drawStateSource&&drawStateSource->knownMaterialCaptureState(inputs,
            recycle?&spareColor.p:nullptr,recycle?&spareDepth.p:nullptr);
        if(recycle&&knownInputs)saved.recycleOwner=this;
#else
        const bool knownInputs=drawStateSource&&drawStateSource->knownMaterialCaptureState(inputs);
#endif
        D3DVIEWPORT9 viewport{};
        if(knownInputs){
            if(profile)profile->count(P::KnownCaptureState);
            viewport=inputs.viewport;saved.target=inputs.color;saved.depth=inputs.depth;
        }else if(FAILED(d->GetViewport(&viewport)))return;
        if(viewport.X||viewport.Y||viewport.Width<8||viewport.Height<8)return;
        saved.states[0].value=depthWrite;saved.states[4].value=colorWrite;
        if(knownInputs){
            saved.states[1].value=inputs.alphaTest;saved.states[5].value=inputs.blend;
            saved.states[7].value=inputs.sourceBlend;saved.states[8].value=inputs.destinationBlend;
        }else{
            if(!emptyTargetReader||!emptyTargetReader(emptyTargetContext))
                for(unsigned i=1;i<4;++i){IDirect3DSurface9* extra=nullptr;d->GetRenderTarget(i,&extra);if(extra){drop(extra);return;}}
            if(FAILED(d->GetDepthStencilSurface(&saved.depth))||!saved.depth)return;
            const unsigned admissionIndices[]={1,5};
            if(!readReplayStates(saved,admissionIndices))return;
            if(saved.states[5].value){const unsigned blendIndices[]={7,8};if(!readReplayStates(saved,blendIndices))return;}
        }
        const auto& s=saved.states;
        // A ghost's colour pass can write Z. Its private normal, height and
        // occlusion would overwrite the opaque surface visible through it.
        if(domain==4&&NorthlightActorDraw::surface(depthWrite!=0,s[5].value!=0,colorWrite)!=NorthlightActorDraw::Surface::Opaque)return;
        const bool alpha=s[1].value!=0;
        const bool coverageAlpha=domain==4?alpha:alpha||s[5].value!=0;
        // These capture programs produce alpha exactly one. Their normal,
        // occlusion and UV outputs overwrite the destination without blending.
        if((domain==1&&material==1)||(domain==2&&!coverageAlpha)||(domain==4&&!alpha))saved.states[5].replay=FALSE;
        // Blend factors/operations have no effect when capture blending is off.
        // Leave their native values untouched instead of saving and restoring.
        if(!saved.states[5].replay)saved.stateMask&=~(((1u<<13)-1)^((1u<<6)-1));
        if(!(s[4].value&7)||(!s[0].value&&domain!=1)||
           (s[5].value&&(s[7].value!=D3DBLEND_SRCALPHA||s[8].value!=D3DBLEND_INVSRCALPHA))||
           (alpha&&alphaFunc!=D3DCMP_GREATER&&alphaFunc!=D3DCMP_GREATEREQUAL))return;
        if(!knownInputs&&(FAILED(d->GetRenderTarget(0,&saved.target))||!saved.target))return;
        if(!sceneColor.read(saved.target))return;
        const auto desc=sceneColor.desc;
        if(desc.Width!=viewport.Width||desc.Height!=viewport.Height){++rejected;return;}
        const bool multisampled=desc.MultiSampleType!=D3DMULTISAMPLE_NONE;
        // The private depth starts at 1 and represents nearest visible material.
        // Special comparisons need their native prepass; keep the native draw.
        if(multisampled&&!privateDepthSupported(zfunc))return;
        const bool resized=width!=desc.Width||heightPixels!=desc.Height;
        if(resized){geometrySource.clear();reset(nullptr,true);width=desc.Width;heightPixels=desc.Height;}
        // A distant proof needs no capture constants, samplers or private depth.
        // Resolve the target size first: reset() would discard prepared geometry.
        const NorthlightAutoDisplacement::Admission geometryAdmission{z,depthWrite,s[5].value,s[1].value,s[7].value,s[8].value,alphaFunc};
        if(!geometryChecked&&!prepareGeometry(geometryAdmission,false))return;
        if(!needsCapture){materialAttempt.result=P::NoContributionExit;++noCaptureRequired;if(profile)profile->count(P::NoContribution);return;}
        // Mode 3 can still replace the native geometry. Keep its preparation
        // and same-draw geometry/pose/bank handoff even if capture is refused.
        const bool rejectMap=stableMap&&!resized?mapRefused:
            domain==4&&drawStateSource&&drawStateSource->peekTexture(0,knownDiffuse)&&normals.cannotAdmit(knownDiffuse,true);
        if(rejectMap){
            materialAttempt.result=P::NormalRefused;
            if(profile)profile->count(P::EarlyNormalRefused);
#if defined(NORTHLIGHT_PROFILE_BUILD) && defined(_WIN32) && !defined(_WIN64)
            refusalProfile.reject(frames,refusalPath,source);
#endif
            return;
        }
        const bool occlusionInRange=nearestDepth<occlusionDistance();
        const bool needsOcclusion=occlusionInRange&&(occlusionControl[2]>0||
            (parallaxMode(domain)&&pomControl[0]>0&&pomInRange&&occlusionControl[0]>0&&occlusionLight[3]>0));
        if(!occlusionInRange&&profile)profile->count(P::OcclusionFarSkipped);
        const DWORD* codes[]={kBumpOpaqueShader,kBumpLayerShader,kBumpWallShader,kBumpGrassShader,kBumpWallOpaqueShader,kBumpCompositeShader,kBumpTerrainOpaqueShader,kBumpTerrainLayerShader};
        const DWORD* normalCodes[]={kBumpNormalOpaqueShader,kBumpNormalLayerShader,kBumpWallShader,kBumpNormalGrassShader,kBumpWallOpaqueShader,kBumpCompositeShader,kBumpNormalTerrainOpaqueShader,kBumpNormalTerrainLayerShader};
        const DWORD* sharedCodes[]={kBumpSharedOpaqueShader,kBumpSharedLayerShader,kBumpSharedWallShader,kBumpSharedGrassShader,kBumpSharedWallOpaqueShader,kBumpSharedCompositeShader,kBumpSharedTerrainOpaqueShader,kBumpSharedTerrainLayerShader};
        const bool smoothTerrain=domain==1&&material<=2&&v->second.smoothTerrain;
        const unsigned terrainIndex=smoothTerrain?5+material:material-1;
        bool normalOnly=normalOnlyCapture(domain);
        bool sharing=false;
        if(geometry&&parallaxMode(domain)&&pomInRange&&pomControl[0]>0&&sharedPOM.canTry()&&!(domain==4&&material==6)){
            P::Scope shared(profile,P::SharedPOM);sharing=parallax.supportsShared(native,material)&&sharedVertex(v->second)&&
                sharedPOM.prepare(geometry->draw,geometry->indices,geometry->format,geometry->vertices,geometry->stride,width,heightPixels,material==6);}
        if(sharing&&domain!=4&&!sharedShaders[terrainIndex]&&FAILED(createCaptureShader(sharedCodes[terrainIndex],&sharedShaders[terrainIndex])))sharing=false;
        if(sharing&&!sharedBinding.bind(sharedPOM,false))sharing=false;
        if(domain==4){
            model=modelCapture(native,alpha,sharing,normalOnly);
            if(!model&&(sharing||normalOnly)){
                sharedBinding.restore();sharing=false;normalOnly=false;
                model=modelCapture(native,alpha);
            }
            if(!model)return;
            saved.constantBase=model->constant;saved.normalStage=14;
        }
        if(sharing){saved.constantCount=6;saved.stateCount=16;for(unsigned i=14;i<16;++i)if(FAILED(d->GetRenderState(saved.states[i].key,&saved.states[i].value)))return;}
        saved.constantCount=9;
        // An opaque native wall does not consume diffuse/vertex alpha. Use
        // the existing map-only capture, avoiding a live diffuse dependency.
        const bool opaqueWall=domain==2&&material==3&&!coverageAlpha&&!sharing;
        // Map misses need no replay-state snapshot or private target allocation.
        // Geometry/source handoff above remains available to the native draw
        // and receiver capture, including when map admission is deferred.
        const unsigned captureIndex=model?0:opaqueWall?4:terrainIndex;
        if(!model&&normalOnly&&!normalShaders[captureIndex]&&FAILED(createCaptureShader(normalCodes[captureIndex],&normalShaders[captureIndex])))normalOnly=false;
        auto& captureShader=sharing?sharedShaders[captureIndex]:normalOnly?normalShaders[captureIndex]:shaders[captureIndex];
        if(!model&&!captureShader&&!check(createCaptureShader(sharing?sharedCodes[captureIndex]:normalOnly?normalCodes[captureIndex]:codes[captureIndex],&captureShader),"capture shader"))return;
        NorthlightAutoNormalCache::Lease normal;
        if(directInputs&&domain==4&&sourceMirror)
            normals.acquireHeldModel(sourceMirror->heldSceneDiffuse(sceneColor.owner,width,heightPixels),normal);
        if(!normal){
            IDirect3DBaseTexture9* diffuse=nullptr;if(FAILED(d->GetTexture(0,&diffuse)))return;
            normal=normals.acquire(diffuse,domain==4);drop(diffuse);
            if(!normal){materialAttempt.result=P::NormalUnavailable;return;}
        }
        NorthlightAutoNormalCache::Lease normal1;
        if(material==6&&domain!=4){IDirect3DBaseTexture9* second=nullptr;if(FAILED(d->GetTexture(1,&second)))return;normal1=normals.acquire(second);drop(second);if(!normal1){materialAttempt.result=P::NormalUnavailable;return;}}
        const bool independent=(domain==4&&model&&model->deferredSafe&&(!model->samplers||textureWriteGuarded))||(domain==1&&material==1)||(domain==2&&material==5)||opaqueWall||(domain==3&&textureWriteGuarded);
        bool singleSample=false;
        const bool deferredSafe=deferredAllowed&&!sharing&&!displacement.prepared()&&geometry&&independent&&v->second.deferredSafe;
        // Packaged DXVK preserves native depth across DS switches, including
        // Discard surfaces. Keep the old admission on other D3D9 backends.
        const bool equalDepth=equalDepthBatchAllowed&&zfunc==D3DCMP_EQUAL;
        const bool splitAlpha=useSceneDepthScratch&&equalDepthBatchAllowed&&zfunc==D3DCMP_LESSEQUAL&&
            (!needsOcclusion||independentCaptureWrites);
        if(deferredSafe&&!multisampled&&domain==4&&modes[3]!=2&&(!alpha||equalDepth||splitAlpha)&&
           !s[5].value&&(!useSceneDepthScratch||depthScratch)){
            // EQUAL leaves depth unchanged, even within an overlapping alpha
            // draw. Range clipping changes only colour, as in immediate replay.
            float nearest=0;
            // A failed current-pose proof stays unknown for this draw. Retrying
            // it repeats snapshot/constant work and spends the same budgets.
            if(!equalDepth&&!rangeAttempted&&!std::isfinite(farthestDepth))displacement.nearestMaterialDepth(original,*geometry,nearest,false,positions,&farthestDepth,&geometrySource,false,sourceHint,sourceMirror);
            singleSample=(equalDepth||farthestDepth<materialRange)&&sceneDepth.read(saved.depth)&&sceneDepth.desc.Format==D3DFMT_D24S8;
        }
        const bool canDefer=deferredSafe&&(multisampled||singleSample);
        if(deferredAllowed&&profile&&profile->recording()){
            // Count the first failed admission gate once per candidate.
            if(canDefer)++deferredAdmission.eligible;
            else if(sharing)++deferredAdmission.sharing;
            else if(displacement.prepared())++deferredAdmission.prepared;
            else if(!geometry)++deferredAdmission.noGeometry;
            else if(!independent)++deferredAdmission.pixelShader;
            else if(!v->second.deferredSafe)++deferredAdmission.vertexShader;
            else if(domain!=4||modes[3]==2)++deferredAdmission.singleDomain;
            else if(alpha&&!equalDepth&&!splitAlpha)++deferredAdmission.singleCoverage;
            else if(s[5].value||(useSceneDepthScratch&&!depthScratch))++deferredAdmission.singleState;
            else if(!equalDepth&&!(farthestDepth<materialRange))++deferredAdmission.singleRange;
            else ++deferredAdmission.singleDepth;
        }
        if(!deferred.empty()&&singleSampleBatch!=singleSample)if(!finishCaptures())return;
        if(deferredAllowed&&multisampled){if(displacement.prepared())++deferredGeometry;else if(sharing||!independent||!v->second.deferredSafe)++deferredUnsafe;}
        // Packets contain desired replay values; the flush saves native state
        // once. Only an immediate replay needs this draw's restore values.
        auto saveReplay=[&]{bool known;
            if(!saved.states[5].replay){const unsigned indices[]={2,3,13};known=readReplayStates(saved,indices);}
            else if(saved.states[5].value){const unsigned indices[]={2,3,6,9,10,11,12,13};known=readReplayStates(saved,indices);}
            else{const unsigned indices[]={2,3,6,7,8,9,10,11,12,13};known=readReplayStates(saved,indices);}
            if(!known){displacement.beginDraw();if(source)source->clear();return false;}
            return saved.save(userMemory&&!sharing,material==6&&domain!=4,drawStateSource);};
        saved.viewport=viewport;
        // The private depth starts empty, so native EQUAL cannot match its prepass.
        // Final composition still validates captured depth against the scene.
        saved.privateEqual=multisampled&&zfunc==D3DCMP_EQUAL;
        if(multisampled){
            if(!captureDepth&&!check(d->CreateDepthStencilSurface(width,heightPixels,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,FALSE,&captureDepth,nullptr),"material depth"))return;
            saved.states[0].replay=saved.states[0].value;
        }
        if(!height){
            const std::uint64_t bytes=std::uint64_t(width)*heightPixels*8;
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;
            if(bytes>(64ull<<20)||!GlobalMemoryStatusEx(&memory)||memory.ullAvailVirtual<bytes+(128ull<<20)){++rejected;return;}
            if(!check(d->CreateTexture(width,heightPixels,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&height,nullptr),"height texture"))return;
        }
        if(!target&&!check(height->GetSurfaceLevel(0,&target),"height surface"))return;
        if(needsOcclusion&&!occlusionMap&&!occlusionUnavailable&&!occlusionRetry){
            D3DCAPS9 caps{};MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;const auto bytes=std::uint64_t(width)*heightPixels*4;
            const bool supported=SUCCEEDED(d->GetDeviceCaps(&caps))&&caps.NumSimultaneousRTs>=2&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS);
            independentCaptureWrites=supported&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS);
            bool available=supported&&GlobalMemoryStatusEx(&memory)&&memory.ullAvailVirtual>bytes+(128ull<<20);
            if(available)available=SUCCEEDED(d->CreateTexture(width,heightPixels,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&occlusionMap,nullptr))&&SUCCEEDED(occlusionMap->GetSurfaceLevel(0,&occlusionTarget));
            if(!available){drop(occlusionTarget);drop(occlusionMap);occlusionUnavailable=!supported;occlusionRetry=supported?60:0;logf("MATERIAL_OCCLUSION allocation retry=%u unsupported=%u; settings retained",occlusionRetry,unsigned(!supported));}
        }
        DWORD addressU=D3DTADDRESS_WRAP,addressV=D3DTADDRESS_WRAP;
        if(!(directInputs&&domain==4&&sourceMirror&&sourceMirror->heldDiffuseAddress(addressU,addressV))){
            d->GetSamplerState(0,D3DSAMP_ADDRESSU,&addressU);
            d->GetSamplerState(0,D3DSAMP_ADDRESSV,&addressV);
        }
        if(domain==2&&!coverageAlpha)++opaqueCoverage;
        const bool solarStructure=domain==2&&solidMaterialSpecular&&(material==5||opaqueWall);
        const float constants[]={domain==1?.18f:domain==2?(solarStructure?-.14f:.14f):.06f,materialRange,alpha?(float(ref)+(alphaFunc==D3DCMP_GREATER?.5f:0.f))/255.f:.001f,domain==4?(alpha?1.f:0.f):(coverageAlpha?0.f:1.f)};
        float bank[36];
        fillCaptureBank(bank,constants,pomInRange&&parallaxMode(domain)&&parallax.supports(saved.pixel,material),
                        needsOcclusion&&occlusionTarget);
        if(domain==1){
            // Use this draw's terrain view rotation. World context can still
            // describe the preceding frame when the first ground draw arrives.
            float view[12];if(FAILED(d->GetVertexShaderConstantF(0,view,3)))return;
            for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)bank[24+r*4+c]=view[c*4+r];
        }
        // Geometry mode still uses the normal-only capture on an unchanged
        // M2 mesh. Only fuse after displacement and batch admission have run.
        const bool originalModel=sizeof(void*)==4&&domain==4&&modes[3]==3&&
            retainFusedM2Target&&!multisampled&&!canDefer&&
            !displacement.prepared()&&!sharing&&normalOnly;
        if(domain==4&&(modes[3]==1||originalModel)){
            const bool depthCompatible=!useSceneDepthScratch||(retainFusedM2Target&&!multisampled&&!canDefer);
            const bool drawCompatible=model&&geometry&&!userMemory&&!alpha&&!s[5].value&&!stencil&&privateDepthSupported(zfunc);
            if(allowFusedM2&&depthCompatible&&drawCompatible&&
               planFusedM2(geometry->draw,saved,v->second,*model,normal,bank,addressU,addressV,zfunc,needsOcclusion&&occlusionTarget)){
                materialAttempt.result=P::PlannedFused;return;
            }
            materialAttempt.fusionGate(!allowFusedM2?P::FusionDisabled:
                !depthCompatible?P::SharedDepth:!drawCompatible?P::IncompatibleDraw:P::PlanFailed);
        }
        if(!multisampled&&!singleSample)drop(saved.depth);
        if(!canDefer&&!saveReplay())return;
        if(canDefer){
            const bool auxiliary=needsOcclusion&&occlusionTarget;
            NativeCapture world;world.shader=captureShader;world.constant=world.first=20;world.last=20+saved.constantCount-1;
            // Grass coverage reads diffuse alpha. Retain its texture/sampler and
            // flush before a texture write, just like native model cutouts.
            if(domain==3){world.samplers=1;world.pixelFloatOnly=true;}
            const auto limits=batchLimit;
            if(recordCapture(*geometry,normal,auxiliary,saved,model?*model:world,v->second,bank,addressU,addressV,singleSample,&geometrySource)){materialAttempt.result=P::DeferredCapture;drawn=true;return;}++deferredFallback;
            if(batchLimit!=limits&&!deferred.empty()){
                if(!finishCaptures())return;
                if(recordCapture(*geometry,normal,auxiliary,saved,model?*model:world,v->second,bank,addressU,addressV,singleSample,&geometrySource)){materialAttempt.result=P::DeferredCapture;--deferredFallback;drawn=true;return;}
            }
        }
        if(!finishCaptures())return;
        if(singleSample)drop(saved.depth);
        if(canDefer&&!saveReplay())return;
        bool cacheBound=false;
        {P::Scope setup(profile,P::CaptureSetup,0,true);
        if(!check(saved.apply(),"material private depth compare"))return;
        const DWORD clearFlags=(!cleared?D3DCLEAR_TARGET:0)|(multisampled&&!privateDepthCleared?D3DCLEAR_ZBUFFER:0);
        if((clearFlags||(needsOcclusion&&occlusionTarget&&!occlusionCleared))&&
           !check(saved.beforeClear(),"material clear scissor"))return;
        d->SetTexture(saved.normalStage,normal.get());
        const DWORD normalSampler[]={D3DTEXF_LINEAR,D3DTEXF_LINEAR,D3DTEXF_LINEAR,addressU,addressV,FALSE,0,0};
        for(unsigned i=0;i<8;++i)if(saved.samplerValues[i]!=normalSampler[i]){saved.samplerChanged|=1u<<i;d->SetSamplerState(saved.normalStage,saved.samplerKeys[i],normalSampler[i]);}
        if(normal1){d->SetTexture(3,normal1.get());for(unsigned i=0;i<8;++i)if(saved.samplerValues3[i]!=normalSampler[i]){saved.samplerChanged3|=1u<<i;d->SetSamplerState(3,saved.samplerKeys[i],normalSampler[i]);}}
        if(multisampled)d->SetDepthStencilSurface(nullptr);
        if(!check(d->SetRenderTarget(0,target),"capture target"))return;
        if(multisampled&&!check(d->SetDepthStencilSurface(captureDepth),"material depth bind"))return;
        if(needsOcclusion&&occlusionTarget){
            // Clear only on the first actual near use; never erase normals already captured.
            if(!occlusionCleared){
                if(!check(d->SetRenderTarget(0,occlusionTarget),"occlusion clear target")||!check(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0),"occlusion clear")||!check(d->SetRenderTarget(0,target),"normal target restore"))return;
                occlusionCleared=true;
            }
            saved.auxiliary=true;if(FAILED(d->SetRenderTarget(1,occlusionTarget))){drop(occlusionTarget);drop(occlusionMap);occlusionUnavailable=true;d->SetRenderTarget(1,nullptr);}}
        if(clearFlags){if(!check(d->Clear(0,nullptr,clearFlags,0,1,0),"height clear"))return;cleared=true;if(multisampled)privateDepthCleared=true;}
        if(sharing){saved.sharedTargets=true;cacheBound=SUCCEEDED(d->SetRenderTarget(2,sharedPOM.target(0)))&&SUCCEEDED(d->SetRenderTarget(3,material==6?sharedPOM.target(1):nullptr));if(!cacheBound){d->SetRenderTarget(2,nullptr);d->SetRenderTarget(3,nullptr);}}
        if(!check(d->SetViewport(&saved.viewport),"capture viewport"))return;
        bank[15]=saved.auxiliary?occlusionDistance():0.f;
        if(!check(saved.replayScissor(),"capture scissor"))return;
        if(!check(d->SetVertexShader(sharing?v->second.shared:v->second.patched),"capture VS")||!check(d->SetPixelShader(model?model->shader:captureShader),"capture PS")||
           !check(d->SetPixelShaderConstantF(saved.constantBase,bank,saved.constantCount),"capture constants"))return;
        }
        P::Scope replay(profile,P::CaptureDraw,0,true);replay.work(displacement.prepared()?displacement.preparedPrimitives():profilePrimitives);
        if(check(sharing?sharedPOM.drawBound(false):displacement.draw(draw),"material replay")){
            materialAttempt.result=P::ImmediateCapture;
            if(profile)if(auto* census=profile->shaderCensus())census->draw.route=NorthlightShaderDrawCensus::Immediate;
            drawn=true;++draws[domain-1];if(saved.auxiliary){occlusionDrawn=true;if(profile)profile->count(P::OcclusionDraw);}if(cacheBound){sharedMaps[0]=std::move(normal);sharedMaps[1]=std::move(normal1);for(unsigned i=0;i<2;++i){sharedPOM.maps[i]=sharedMaps[i].get();sharedPOM.addressU[i]=addressU;sharedPOM.addressV[i]=addressV;}sharedPOM.producedDraw();}}
    }
};
