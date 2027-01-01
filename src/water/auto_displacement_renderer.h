#pragma once
#include "../core/material_relief_parameters.h"
#include "capture_work_audit.h"
#include "native_local_displacement.h"
#include "material_profile.h"
#include "gpu_scene.h"
#include "render_thread_probe.h"
#include "draw_snapshot.h"
#include "device_mirror.h"
#include "shader_lookup_table.h"
#include "displacement_geometry.h"
#include "displacement_shader_patch.h"
#include "actor_texture.h"
#include "material_height.h"
#include "material_section_bounds.h"
#include "material_view_bounds.h"
#include "replay_bounds.h"
#include "replay_bounds_metadata.h"
#include "upload_lock.h"
#include "captured_constant_epoch.h"
#include "pose_bounds_handoff.h"
#include "model_normal_range.h"
#include "vertex_declaration_cache.h"
#include "intrusive_lru.h"
#include "position_bounds.h"
#include "northlight_mem.h"
#include <memory>
#include <map>
#include <cfloat>
#include <cstdlib>

struct NorthlightDisplacementStorage {
    using Mesh=NorthlightDrawSnapshot::Mesh;using Height=NorthlightDisplacementGeometry::Height;
    struct Texture {IDirect3DTexture9* source=nullptr,*gpu=nullptr;Height height;uint64_t used=0,version=0,failedReadFrame=0;bool model=false,cpuNeeded=false;};
    struct Entry {
        std::shared_ptr<const Mesh> source;IDirect3DTexture9* texture=nullptr,*texture1=nullptr,*height=nullptr;
        IDirect3DVertexBuffer9* vb=nullptr;IDirect3DIndexBuffer9* ib=nullptr;IDirect3DVertexDeclaration9* decl=nullptr,*sourceDecl=nullptr;
        std::vector<float> uvConstants;unsigned vertices=0,primitives=0,stride=0,detail=0,address=0,domain=0,material=0;size_t bytes=0;uint64_t used=0,program=0,baseFrame=0,heightVersion=0,heightVersion1=0,order=0,fingerprint=0,materialFingerprint=0;
        NorthlightDisplacementGeometry::WmoFocus focus{};
        unsigned subdivisionFactor=0;float heightPeak=0;size_t geometryBytes=0;
        unsigned colorCount=0;std::array<unsigned,3> colorUsages{};std::array<unsigned,10> colorSemantics{};
        ~Entry(){drop(texture);drop(texture1);drop(height);drop(vb);drop(ib);drop(decl);drop(sourceDecl);}
    };
    std::vector<Texture> textures;
    std::vector<std::unique_ptr<Entry>> entries;
    std::unordered_multimap<const Mesh*,Entry*> sourceLookup;
    std::multimap<uint64_t,Entry*> contentLookup;
    std::unordered_multimap<uint64_t,Entry*> materialLookup;
    bool indexedEntries=true;uint64_t entrySerial=0;size_t resident=0;
    ~NorthlightDisplacementStorage(){for(auto& t:textures){drop(t.gpu);drop(t.source);}}
};

class NorthlightAutoDisplacement {
    NorthlightMaterialProfile* profile=nullptr;
    friend struct DisplacementStateTestAccess;
    using Program=NorthlightActorDeformation::Program;
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    NorthlightJobs::System* geometryJobs=nullptr;
#else
    static constexpr NorthlightJobs::System* geometryJobs=nullptr;
#endif
    using Mesh=NorthlightDrawSnapshot::Mesh;
    using Height=NorthlightDisplacementGeometry::Height;
    struct Shader {IDirect3DVertexShader9* patched=nullptr,*source=nullptr,*gpu=nullptr;NorthlightDisplacementPatch::Binding binding,gpuBinding;NorthlightWmoVertexColor::Layout color;bool pending=false,skinned=false;std::vector<uint32_t> modelPosition;std::vector<unsigned> modelRows;unsigned modelInfluences=0;};
    struct Material {Program uv,view,uv1,blend;std::vector<unsigned> uvRegisters[2];bool layered=false,skinned=false,clearPoseInputs=true,envelopeSkin=false,localSkinBuilt=false;std::uint8_t terrainDepthEligible=0;unsigned rangeRegister=17;uint64_t id=0,coarseProgramBit=UINT64_MAX;unsigned first=0,count=0,influences=0;NorthlightModelNormalRange::Kind rangeKind=NorthlightModelNormalRange::None;};
    using LocalSkin=NorthlightMaterialSkinBounds;
    struct Bounds : NorthlightMaterialSectionBounds {std::weak_ptr<const Mesh> source;uint64_t used=0;size_t bytes=0;
        const Mesh* key=nullptr;NorthlightIntrusiveLRU::Links<Bounds> lru;};
    using Texture=NorthlightDisplacementStorage::Texture;using Entry=NorthlightDisplacementStorage::Entry;
    std::shared_ptr<NorthlightGpuScene::Scene> gpuScene;
    NorthlightDisplacementStorage& geometry;
    IDirect3DDevice9* d;
    NorthlightDrawSnapshot::Frame snapshots{2u<<20,0};
    NorthlightDrawSnapshot::Frame rangeSnapshots{512u<<10,0},skinRangeSnapshots{256u<<10,0};
    NorthlightPositionBounds::Cache positionBounds;
    unsigned capturedBoundsHits=0,admissionSnapshotReuses=0,constantBankTransfers=0,indexedSourceReuses=0;
    unsigned singleRangeReuses=0,mirroredSnapshotReuses=0,paletteSkips=0;
    unsigned screenProbes=0,screenShapes=0,screenPalettes=0,screenBounds=0,screenOmitted=0;
    NorthlightVertexDeclarations::Cache declarations;
    // Only the owner and the four exact epoch words cross the draw handoff.
    // Per-block write history belongs to the bank that uses it for partial reads.
    using ConstantHandoff=NorthlightConstantEpoch::BankHandoff;
    NorthlightConstantEpoch::HeldMatch heldConstantMatch=nullptr;
    void* constantContext=nullptr;NorthlightConstantEpoch::Reader constantReader=nullptr;NorthlightConstantEpoch::KnownSpan constantSpan=nullptr;bool trustedConstants=false;
    NorthlightConstantEpoch::Stamp constantStamp,rangeConstantStamp;float constantStorage[2][256*4]={};float* constants=constantStorage[0];
    unsigned constantFirst=0,constantCount=0,rangeConstantFirst=0,rangeConstantCount=0;
    float* rangeConstants=constantStorage[1]; // Range admission must not invalidate the cached model pose bank.
    bool readConstantBank(unsigned first,unsigned count,bool skinned,float* bank,NorthlightConstantEpoch::Stamp& stamp,unsigned& capturedFirst,unsigned& capturedCount){
        namespace E=NorthlightConstantEpoch;
        // A certified bank may be used on successive sections while the draw
        // gate is held. Read the block epochs only after the bank has changed.
        if(trustedConstants&&heldConstantMatch&&first==capturedFirst&&count==capturedCount&&
           stamp.valid&&heldConstantMatch(constantContext,stamp))return true;
        E::Stamp before;before.requestHeld=trustedConstants;const bool valid=constantReader&&constantReader(constantContext,before)&&before.valid;
        unsigned lo=first,hi=first+count;
        const bool reusable=valid&&first==capturedFirst&&count==capturedCount&&E::banks(stamp,before,false,false);
        if(reusable)E::dirtySpan(stamp,before,lo,hi,lo,hi);
        // The pure mirror reader is protected by the enclosing draw gate, and
        // no device call occurs when the captured span is already current.
        if(trustedConstants&&before.held&&reusable&&lo==hi){stamp=before;return true;}
        // A known-only copy cannot reenter the backend; unknown spans keep the
        // original getter and second epoch validation below.
        if(trustedConstants&&before.held&&reusable&&lo!=hi&&constantSpan){E::Stamp copied;
            if(constantSpan(constantContext,lo,hi-lo,bank+lo*4,copied)&&E::exact(before,copied)){stamp=copied;capturedFirst=first;capturedCount=count;return true;}}
        stamp={};
        if(!skinned&&!reusable)std::fill(bank,bank+256*4,0.f);
        if(lo!=hi&&FAILED(d->GetVertexShaderConstantF(lo,bank+lo*4,hi-lo)))return false;
        E::Stamp after;if(valid&&constantReader(constantContext,after)&&E::exact(before,after)){stamp=after;capturedFirst=first;capturedCount=count;}
        return true;
    }
    bool readConstants(unsigned first,unsigned count,bool skinned,const ConstantHandoff* admitted=nullptr){
        if(admitted&&heldConstantMatch&&admitted->bank==rangeConstants&&first==rangeConstantFirst&&count==rangeConstantCount&&
           NorthlightConstantEpoch::sameWords(*admitted,rangeConstantStamp)&&heldConstantMatch(constantContext,rangeConstantStamp)){
            std::swap(constants,rangeConstants);std::swap(constantStamp,rangeConstantStamp);
            std::swap(constantFirst,rangeConstantFirst);std::swap(constantCount,rangeConstantCount);++constantBankTransfers;return true;
        }
        return readConstantBank(first,count,skinned,constants,constantStamp,constantFirst,constantCount);
    }
    NorthlightShaderLookup::MaterialTable<IDirect3DVertexShader9*,Shader> shaders;
    NorthlightShaderLookup::MaterialTable<IDirect3DVertexShader9*,Material> materials;
    std::vector<Texture>& textures=geometry.textures;
    std::unordered_map<const Mesh*,Bounds> bounds;
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
    // Upper nibble counts residents, lower nibble XORs four-bit address tags.
    // Only empty buckets or singletons with a different tag prove absence.
    // Saturation is sticky until clear. No owner or address is retained.
    // A possible hit still needs the map and weak-owner check. The LRU links
    // and unlinks exactly once per map entry. Touch only changes the order.
    struct BoundsOrder {
        NorthlightIntrusiveLRU::List<Bounds> order;
        static constexpr unsigned Bits=14;
        std::array<uint8_t,1u<<Bits> counts{};
        static unsigned bucket(const Mesh* key)noexcept{
            return (uint32_t(uintptr_t(key)>>3)*0x9e3779b9u)>>(32-Bits);
        }
        static unsigned tag(const Mesh* key)noexcept{return (uintptr_t(key)>>5)&15;}
        bool absent(const Mesh* key)const noexcept{
            const unsigned v=counts[bucket(key)];
            return v<32&&v!=(16|tag(key));
        }
        void append(Bounds& b)noexcept{
            auto& count=counts[bucket(b.key)];if(count<240)count=uint8_t((count+16)^tag(b.key));
            order.append(b);
        }
        void remove(Bounds& b)noexcept{
            auto& count=counts[bucket(b.key)];if(count<240)count=uint8_t((count-16)^tag(b.key));
            order.remove(b);
        }
        void clear()noexcept{order.clear();counts.fill(0);}
        Bounds* oldest()const noexcept{return order.oldest();}
        void touch(Bounds& b)noexcept{order.touch(b);}
    } boundsLRU;
#else
    NorthlightIntrusiveLRU::List<Bounds> boundsLRU;
#endif
    NorthlightReplayBounds::EnvelopeCache poseEnvelopes{true,[] {
        const char* value=std::getenv("NORTHLIGHT_TEST_POSE_CERTIFICATES");
        return value&&std::strcmp(value,"512")==0;
    }(),[] {
        const char* value=std::getenv("NORTHLIGHT_TEST_COMPARE_POSE_VALUES");
        return value&&std::strcmp(value,"1")==0;
    }()};
    void beginPoseEnvelopeFrame(){
        poseEnvelopes.beginFrame(false,0,false,true,NorthlightFrameParityClock::fixedProfileWork());
    }
    NorthlightModelNormalRange::Cache modelRangeProof;
    NorthlightReplayMetadata::Cache<NorthlightReplayBounds::Prepared,IDirect3DVertexShader9,IDirect3DVertexDeclaration9> poseMetadata;
    NorthlightReplayBounds::Budget envelopeBudget;
    bool envelopeBuildContinued=false;
    unsigned sharedPoseBudgetSkips=0;
    LocalSkin::Stats localPoseStats;
    unsigned coarseProgramSkipped=0,coarseBudgetSkipped=0,coarseLocalValid=0,coarseShapeMisses=0,coarseLookupReuses=0;
    NorthlightMaterialViewBounds materialView;
    NorthlightActorDeformation::PreparedBindingCache poseBindings;
    std::vector<std::unique_ptr<Entry>>& entries=geometry.entries;
    std::unordered_multimap<const Mesh*,Entry*>& sourceLookup=geometry.sourceLookup;
    std::multimap<uint64_t,Entry*>& contentLookup=geometry.contentLookup;
    std::unordered_multimap<uint64_t,Entry*>& materialLookup=geometry.materialLookup;
    bool& indexedEntries=geometry.indexedEntries;uint64_t& entrySerial=geometry.entrySerial;
    std::vector<float> uvScratch;
    Entry* current=nullptr;float controls[5][4]={},lastDepthLower=0,lastDepthUpper=INFINITY;
    bool rejectedDetail=false;
    NorthlightSourceIdentity::Handle preparedSourceIdentity;
    struct ModelOverlay {std::unique_ptr<Entry> mesh;NorthlightSourceIdentity::Handle sourceIdentity;NorthlightDrawSnapshot::Draw draw;float bank[256*4]={},controls[5][4]={};std::vector<uint32_t> position;bool rows[256]={};};
    std::vector<std::unique_ptr<ModelOverlay>> modelOverlays;size_t modelOverlayBytes=0;bool currentOverlay=false;uint64_t modelOverlayRecorded=0,modelOverlayMatched=0,modelOverlayDeferred=0,modelOverlayDrawn=0,modelOverlayPreflightRejected=0,modelOverlayPoseReads=0;
    NorthlightDrawSnapshot::Draw preparedDraw{};
    // Compare the sliced native position program independently of UVs and
    // lighting. A short shader whitelist missed weighted character skins.
    static void modelPosition(Shader& shader,const Program& view,unsigned influences){
        if(view.skinned&&view.paletteBase!=31)return;
        auto& key=shader.modelPosition;key={view.major,view.positionRegister,unsigned(view.inputs.size())};
        for(const auto& input:view.inputs)key.insert(key.end(),{input.reg,input.usage,input.index});
        shader.modelRows={2,3,4,5};shader.modelInfluences=influences;
        const auto literal=std::find_if(view.definitions.begin(),view.definitions.end(),[](const auto& value){return value.reg==0&&value.value[0]==3&&value.value[1]==1;});
        // Reuse the audited deformation kernels: native variants may use
        // different scratch registers or commute the skinning multiply.
        if(literal!=view.definitions.end()&&view.kernel.singleSkin()){key={view.major,0xffff0001u};return;}
        if(view.kernel.evaluator==NorthlightActorDeformation::Kernel::Weighted||view.kernel.commutedSkin()){key={view.major,0xffff0004u};return;}
        if(view.skinned&&view.positionRegister==0&&view.operations.size()==18){
            // Unlit variants reuse the finished first row as their output.
            // Separate those lifetimes, then require the same audited kernel.
            Program canonical=view;canonical.positionRegister=1;
            auto rename=[](uint32_t& token,unsigned from,unsigned to){if(NorthlightShadowShader::regType(token)==0&&NorthlightShadowShader::regIndex(token)==from)token=NorthlightWaterShaderPatch::replaceReg(token,0,to);};
            for(unsigned row=0;row<3;++row){
                if(row)for(unsigned i=2+row*5;i<6+row*5;++i){auto& op=canonical.operations[i];rename(op.destination,1,2);for(auto& source:op.source)if(source.token)rename(source.token,1,2);}
                auto& dot=canonical.operations[6+row*5];rename(dot.destination,0,1);if(row)for(auto& source:dot.source)if(source.token)rename(source.token,1,2);
            }
            rename(canonical.operations.back().destination,0,1);NorthlightActorDeformation::buildKernel(canonical);
            if(canonical.kernel.evaluator==NorthlightActorDeformation::Kernel::Weighted||canonical.kernel.commutedSkin()){key={view.major,0xffff0004u};return;}
        }
        auto operations=view.operations;
        unsigned written=0;bool independent=true;
        for(const auto& op:operations){const unsigned mask=(op.destination>>16)&15;
            if(NorthlightShadowShader::regType(op.destination)!=0||NorthlightShadowShader::regIndex(op.destination)!=view.positionRegister||(written&mask))independent=false;written|=mask;
            for(const auto& source:op.source)if(source.token&&(NorthlightShadowShader::regType(source.token)==0||NorthlightShadowShader::regType(source.token)==3||(source.token&0x2000u)))independent=false;
        }
        // Independent component writes may be reordered by the native compiler.
        if(independent)std::sort(operations.begin(),operations.end(),[](const auto& a,const auto& b){return a.destination<b.destination;});
        for(const auto& op:operations){key.insert(key.end(),{op.code,op.destination});
            for(const auto& source:op.source){key.insert(key.end(),{source.token,source.address});
                if(NorthlightShadowShader::regType(source.token)!=2||(source.token&0x2000u))continue;
                const auto reg=NorthlightShadowShader::regIndex(source.token);
                auto def=std::find_if(view.definitions.begin(),view.definitions.end(),[&](const auto& value){return value.reg==reg;});
                // A defined constant is a literal; its register and swizzle
                // may differ between otherwise identical native programs.
                if(def!=view.definitions.end())key[key.size()-2]=0xa0e40000u|(source.token&0x0f000000u);
                key.push_back(def!=view.definitions.end());
                if(def!=view.definitions.end()){
                    unsigned channels=(op.destination>>16)&15;if(op.code==8||op.code==36||op.code==33)channels=7;else if(op.code==9||op.code==16||op.code==17)channels=15;else if(op.code==6||op.code==7||op.code==14||op.code==15||op.code==32)channels=1;
                    for(unsigned lane=0;lane<4;++lane){uint32_t value=0;if(channels&(1u<<lane))std::memcpy(&value,&def->value[(source.token>>(16+2*lane))&3],sizeof value);key.push_back(value);}
                }
                else shader.modelRows.push_back(reg);
            }}
    }
    void clearModelOverlays(){modelOverlays.clear();preparedSourceIdentity.reset();modelOverlayBytes=0;currentOverlay=false;}
    void rememberModelOverlay(const Shader& shader){
        if(shader.modelPosition.empty()||!current||!current->source||!preparedSourceIdentity||userDraw||!preparedDraw.indexed||modelOverlays.size()>=32||current->bytes>(16u<<20)-modelOverlayBytes)return;
        try{auto item=std::make_unique<ModelOverlay>();const D3DVERTEXELEMENT9* elements=nullptr;UINT count=0;if(!current->sourceDecl||!declarations.get(current->sourceDecl,elements,count))return;
        item->position=shader.modelPosition;for(unsigned row:shader.modelRows){if(row>=256)return;item->rows[row]=true;}
        if(shader.skinned){const auto* bone=std::find_if(elements,elements+count,[](const D3DVERTEXELEMENT9& e){return e.Stream==0&&e.Usage==D3DDECLUSAGE_BLENDINDICES&&e.UsageIndex==0;});if(bone==elements+count)return;
        const auto& stream=current->source->streams[0];const auto size=NorthlightDrawSnapshot::declarationBytes(bone->Type);
        for(unsigned i=0;i<current->source->vertexCount;++i){const size_t pos=size_t(i)*stream.stride+bone->Offset;NorthlightActorDeformation::Four value;
            if(!size||pos+size>stream.bytes.size()||!NorthlightActorDeformation::decodeElement(stream.bytes.data()+pos,bone->Type,value))return;
            for(unsigned influence=0;influence<shader.modelInfluences;++influence){const float id=value[influence];if(!std::isfinite(id)||id<0||id>74||id!=std::floor(id))return;for(unsigned row=0;row<3;++row)item->rows[31+3*unsigned(id)+row]=true;}}}
        auto e=std::make_unique<Entry>();e->source=current->source;e->vb=current->vb;e->ib=current->ib;e->decl=current->decl;e->height=current->height;e->sourceDecl=current->sourceDecl;
        if(e->vb)e->vb->AddRef();if(e->ib)e->ib->AddRef();if(e->decl)e->decl->AddRef();if(e->height)e->height->AddRef();if(e->sourceDecl)e->sourceDecl->AddRef();
        e->vertices=current->vertices;e->primitives=current->primitives;e->stride=current->stride;e->address=current->address;e->domain=4;e->bytes=current->bytes;
        item->mesh=std::move(e);item->sourceIdentity=preparedSourceIdentity;item->draw=preparedDraw;std::memcpy(item->bank,constants,sizeof item->bank);
        // Rigid height/view evaluation does not read the clip matrix.
        if(!shader.skinned&&FAILED(d->GetVertexShaderConstantF(2,item->bank+2*4,4)))return;
        std::memcpy(item->controls,controls,sizeof controls);modelOverlays.push_back(std::move(item));modelOverlayBytes+=current->bytes;++modelOverlayRecorded;}catch(...){return;}
    }
    bool gpuHeightChecked=false,gpuHeightSupported=false;uint64_t gpuDraws=0;
    unsigned variantSources=0,variantCPU=0,variantGPU=0,variantReadFailed=0;size_t variantBytes=0;double variantMs=0;
    bool gpuHeights(){
        if(gpuHeightChecked)return gpuHeightSupported;gpuHeightChecked=true;
        D3DCAPS9 caps{};D3DDEVICE_CREATION_PARAMETERS cp{};NorthlightDrawSnapshot::Ref<IDirect3D9> api;D3DDISPLAYMODE mode{};
        const DWORD linear=D3DPTFILTERCAPS_MINFLINEAR|D3DPTFILTERCAPS_MAGFLINEAR;
        return gpuHeightSupported=d&&SUCCEEDED(d->GetDeviceCaps(&caps))&&caps.VertexShaderVersion>=D3DVS_VERSION(3,0)&&(caps.VertexTextureFilterCaps&linear)==linear&&
            SUCCEEDED(d->GetCreationParameters(&cp))&&SUCCEEDED(d->GetDirect3D(api.out()))&&api.p&&SUCCEEDED(api->GetAdapterDisplayMode(cp.AdapterOrdinal,&mode))&&
            SUCCEEDED(api->CheckDeviceFormat(cp.AdapterOrdinal,cp.DeviceType,mode.Format,D3DUSAGE_QUERY_VERTEXTEXTURE|D3DUSAGE_QUERY_FILTER,D3DRTYPE_TEXTURE,D3DFMT_R32F));
    }
    bool ensureVariant(Shader& shader){
        if(!shader.pending)return shader.patched!=nullptr;
        shader.pending=false;++variantSources;
        const auto start=std::chrono::steady_clock::now();
        struct Timer {double& total;std::chrono::steady_clock::time_point start;~Timer(){total+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}} timer{variantMs,start};
        UINT bytes=0;if(FAILED(shader.source->GetFunction(nullptr,&bytes))||bytes<8||bytes>65536*sizeof(DWORD)||bytes%sizeof(DWORD)){++variantReadFailed;return false;}
        std::vector<DWORD> words(bytes/sizeof(DWORD));if(FAILED(shader.source->GetFunction(words.data(),&bytes))||bytes!=words.size()*sizeof(DWORD)){++variantReadFailed;return false;}
        variantBytes+=bytes;std::vector<uint32_t> patched;
        const auto preserveColor=[&]{if(!shader.color.count)return true;std::vector<uint32_t> preserved;
            if(!NorthlightWmoVertexColor::patch(patched,shader.color,preserved))return false;patched.swap(preserved);return true;};
        if(NorthlightDisplacementPatch::patch(reinterpret_cast<const uint32_t*>(words.data()),words.size(),patched,shader.binding,shader.skinned)&&preserveColor()){
            const HRESULT result=d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&shader.patched);variantCPU+=SUCCEEDED(result)&&shader.patched;
            if(FAILED(result))logf("DISPLACEMENT vertex shader rejected: 0x%08lx model=%08lx",static_cast<unsigned long>(result),static_cast<unsigned long>(words[0]));}
        if(gpuHeights()&&NorthlightDisplacementPatch::patch(reinterpret_cast<const uint32_t*>(words.data()),words.size(),patched,shader.gpuBinding,shader.skinned,true)&&preserveColor()){
            const HRESULT result=d->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&shader.gpu);variantGPU+=SUCCEEDED(result)&&shader.gpu;
            if(FAILED(result))logf("DISPLACEMENT GPU height shader rejected: 0x%08lx",static_cast<unsigned long>(result));}
        return shader.patched!=nullptr;
    }
    float strength=.12f,range=12,worldStrength=.12f,worldRange=12,modelStrength=.03f,modelRange=8;unsigned worldDetail=4,modelDetail=2,polarity=0,heightDetails=75,heightBalance=50;unsigned detail=4,buildsThisFrame=0,readsThisFrame=0,poseVerticesThisFrame=0;
    size_t& resident=geometry.resident;size_t boundsBytes=0,cacheBudget=64u<<20;uint64_t clock=0,materialClock=0,builds=0,hits=0,draws=0,triangles=0,refused=0;unsigned frames=0,domainDraws[4]={},stateRejected=0,heightRejected=0,shaderRejected=0,meshRejected=0,snapshotRejected=0;bool userDraw=false,indexedUserDraw=false;
    uint64_t snapshotAttempts=0,snapshotUP=0;std::array<uint64_t,size_t(NorthlightDrawSnapshot::Error::Unlock)+1> snapshotReasons{};
    uint64_t subdivisionReuses=0;
    uint64_t distanceRejected=0,poseBudgetRejected=0,poseEnvelopeHits=0,poseFallbackVertices=0,objectBoundsVertices=0,boundsHits=0,boundsMisses=0,primitiveRejected=0,sourceAliases=0;
    unsigned earlyPoseBudgetRejects=0;
    unsigned poseKernelVertices[4]={},poseByteIndexVertices=0; // Completed fallback vertices, by evaluator (not budget refusals).
    auto cachedBounds(const std::shared_ptr<const Mesh>& source){
#if defined(NORTHLIGHT_WINDOWS_WORKERS)
        if(boundsLRU.absent(source.get())){++boundsMisses;return bounds.end();}
#endif
        auto found=bounds.find(source.get());
        // Weak ownership avoids charging/retaining full geometry for a tiny bound.
        // Control-block identity still rejects expired snapshots and address reuse.
        if(found!=bounds.end()&&(found->second.source.owner_before(source)||source.owner_before(found->second.source))){boundsBytes-=found->second.bytes;boundsLRU.remove(found->second);bounds.erase(found);found=bounds.end();}
        if(found==bounds.end())++boundsMisses;else ++boundsHits;return found;
    }
    bool resolveObjectBounds(Bounds& b,const Mesh& mesh,UINT offset){
        if(b.hasPositions(offset))return true;
        objectBoundsVertices+=mesh.vertexCount;
        if(profile)profile->count(NorthlightMaterialProfile::BoundsVertices,mesh.vertexCount);
        return b.scanPositions(mesh,offset);
    }
    auto retainBounds(const std::shared_ptr<const Mesh>& source,Bounds&& value){
        value.source=source;value.key=source.get();value.used=++clock;
        value.bytes=sizeof(Bounds)+4*sizeof(void*)+(value.skin?value.skin->bytes()+32:0);
        // Keep exact oldest-use eviction without scanning the rotating working
        // set. Hash-table rehash preserves these non-owning list nodes.
        while(!bounds.empty()&&(boundsBytes+value.bytes>(8u<<20)||bounds.size()>=4096)){
            auto* old=boundsLRU.oldest();const auto* key=old->key;boundsBytes-=old->bytes;boundsLRU.remove(*old);bounds.erase(key);}
        auto added=bounds.emplace(source.get(),std::move(value));if(added.second){boundsBytes+=added.first->second.bytes;boundsLRU.append(added.first->second);}return added.first;
    }
    void touchBounds(Bounds& value){value.used=++clock;boundsLRU.touch(value);}
    NorthlightReplayBounds::Status poseEnvelope(const Program& program,const std::shared_ptr<const Mesh>& source,const D3DVERTEXELEMENT9* elements,UINT count,
        const float* bank,NorthlightReplayBounds::Bounds& result,IDirect3DVertexShader9* shader,IDirect3DVertexDeclaration9* declaration,NorthlightReplayBounds::EnvelopeCache::WorkInfo* info=nullptr,const float* basis=nullptr,NorthlightReplayBounds::SkinEnvelope::ReplayView* replay=nullptr){
        const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        // Finish an admitted immutable source even when its original draw is
        // absent. Otherwise it can block every other cold source indefinitely.
        if(!envelopeBuildContinued){envelopeBuildContinued=true;poseEnvelopes.continuePendingBuild(envelopeBudget);}
        // Immutable shader/declaration keys may be prepared once. Current pose,
        // source ownership, camera and every envelope budget are still checked.
        const auto prepared=poseEnvelopes.canReady()?poseMetadata.get(shader,declaration,[&]{
            const auto start=NorthlightReplayBounds::BoundsClock::now();
            auto value=NorthlightReplayBounds::EnvelopeCache::prepareProgram(program,elements,count);
            poseEnvelopes.chargeCheapPreparation(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(NorthlightReplayBounds::BoundsClock::now()-start).count()));
            return value;}):std::shared_ptr<const NorthlightReplayBounds::Prepared>{};
        if(!basis)basis=identity;
        NorthlightConstantEpoch::Stamp current;const NorthlightConstantEpoch::Stamp* certificate=nullptr;
        // The current complete CPU bank must be certified under this draw's
        // mirror gate. A stamp alone cannot certify an arbitrary float array.
        const auto* captured=bank==constants&&constantFirst==0&&constantCount==256?&constantStamp:
            bank==rangeConstants&&rangeConstantFirst==0&&rangeConstantCount==256?&rangeConstantStamp:nullptr;
        current.requestHeld=true;
        if(prepared&&trustedConstants&&captured&&constantReader&&constantReader(constantContext,current)&&current.held&&NorthlightConstantEpoch::exact(*captured,current))certificate=&current;
        return prepared?poseEnvelopes.calculatePrepared(*prepared,*source,source,bank,basis,envelopeBudget,result,NorthlightReplayBounds::EnvelopeCache::Stage::All,info,certificate,replay):
                        poseEnvelopes.calculate(program,*source,source,elements,count,bank,basis,envelopeBudget,result,NorthlightReplayBounds::EnvelopeCache::Stage::All,info);
    }
    bool canChargePoseVertices(unsigned vertices)const{return vertices<=8192-poseVerticesThisFrame;}
    bool modelPoseOverBudget(unsigned vertices,bool localEnvelope)const{
        return !localEnvelope&&envelopeBuildContinued&&!canChargePoseVertices(vertices)&&!poseEnvelopes.canReady();
    }
    bool chargePoseVertices(unsigned vertices){
        if(!canChargePoseVertices(vertices)){++poseBudgetRejected;if(profile)profile->count(NorthlightMaterialProfile::PoseBudget);return false;}
        poseVerticesThisFrame+=vertices;return true;
    }
    bool distantPoseBounds(const Program& program,const std::shared_ptr<const Mesh>& source,const D3DVERTEXELEMENT9* elements,UINT count,float* low,float* high,
        IDirect3DVertexShader9* shader=nullptr,IDirect3DVertexDeclaration9* declaration=nullptr,NorthlightReplayBounds::Bounds* skinBounds=nullptr,bool worldAxes=false,NorthlightReplayBounds::Bounds* viewBounds=nullptr){
        if(skinBounds)*skinBounds={};
        if(viewBounds)*viewBounds={};
        // The first request also advances a pending immutable build. Once it
        // has run, an exhausted ready budget cannot produce a pose this frame.
        if(envelopeBuildContinued&&!poseEnvelopes.canReady()){++sharedPoseBudgetSkips;return false;}
        NorthlightMaterialProfile::Scope timing(profile,NorthlightMaterialProfile::PoseEnvelope);
        NorthlightReplayBounds::Bounds result;NorthlightReplayBounds::EnvelopeCache::WorkInfo info;
        if(poseEnvelope(program,source,elements,count,constants,result,shader,declaration,&info,worldAxes?materialView.inverse():nullptr)!=NorthlightReplayBounds::Status::Valid)return false;
        if(skinBounds&&info.skin)*skinBounds=result;
        ++poseEnvelopeHits;
        const auto view=worldAxes?materialView.inView(result):result;
        if(viewBounds)*viewBounds=view;
        lastDepthUpper=NorthlightMaterialViewBounds::farthest(view);
        const float origin[3]={};if(!NorthlightReplayBounds::outsideSphere(result,origin,range))return false;
        std::copy(result.low,result.low+3,low);std::copy(result.high,result.high+3,high);
        lastDepthLower=NorthlightMaterialViewBounds::nearest(view);return true;
    }
    static unsigned rangeInput(const Program& program){
        unsigned input=16;for(const auto& i:program.inputs){if(i.usage!=D3DDECLUSAGE_POSITION||i.index||i.reg>=16)return 16;input=i.reg;}
        if(!NorthlightReplayBounds::detail::linear(program))return 16;
        for(const auto& op:program.operations)for(const auto& source:op.source)if(source.token&0x2000)return 16;
        return input;
    }
    // The stock terrain transform has four fixed operations; match every token
    // before using the same interval arithmetic without interpreter dispatch.
    static bool terrainDepthProgram(const Program& p){
        return p.major==3&&NorthlightReplayBounds::detail::columnPositionProgram(p);
    }
    static constexpr float ViewRangeMagnitude=1000000.f;
    static bool boundedViewInputs(const float* low,const float* high){
        for(unsigned axis=0;axis<3;++axis)
            if(!(low[axis]<=high[axis]&&std::fabs(low[axis])<=ViewRangeMagnitude&&std::fabs(high[axis])<=ViewRangeMagnitude))return false;
        return true;
    }
    using DisplacementLod=NorthlightMaterialViewBounds::DisplacementLod;
    static bool depthFromView(const NorthlightReplayBounds::detail::Vector& view,float& nearest,float* farthest,DisplacementLod* lod){
        const double lo=double(view[2].value)-view[2].error,hi=double(view[2].value)+view[2].error;
        if(!std::isfinite(lo)||!std::isfinite(hi))return false;
        if(farthest)*farthest=std::nextafter(float(std::max(std::fabs(lo),std::fabs(hi))),INFINITY)+.001f;
        nearest=std::max(0.f,std::nextafter(float(lo>0?lo:hi<0?-hi:0),-INFINITY)-.001f);
        if(lod){
            double low[3],high[3];
            for(unsigned axis=0;axis<3;++axis){
                low[axis]=double(view[axis].value)-view[axis].error;
                high[axis]=double(view[axis].value)+view[axis].error;
            }
            lod->classify(low,high);
        }
        return true;
    }
    static bool terrainDepth(const Program& p,const float* low,const float* high,const float* bank,float& nearest,DisplacementLod* lod){
        using namespace NorthlightReplayBounds::detail;
        Vector rows[4],view{};
        columnPositionConstants(p,bank,rows);
        // Bounded inputs keep every skipped product and sum finite. Depth-only
        // admission needs Z and the original W check, while viewport LOD also needs XY.
        bool depthOnly=!lod&&boundedViewInputs(low,high);
        if(depthOnly)for(const auto& row:rows)
            if(!(std::fabs(row[0].value)<=ViewRangeMagnitude&&std::fabs(row[1].value)<=ViewRangeMagnitude)){depthOnly=false;break;}
        return evaluateColumnPosition(boxPosition(low,high),rows,view,depthOnly?2:0)&&depthFromView(view,nearest,nullptr,lod);
    }

    static bool wallDepthProgram(const Program& p){
        if((p.major!=2&&p.major!=3)||p.textureCoordinates||p.positionRegister!=0||p.inputs.size()!=1||p.inputs[0].reg!=0||p.inputs[0].usage!=D3DDECLUSAGE_POSITION||p.inputs[0].index||p.operations.size()!=4)return false;
        constexpr unsigned code[4]={9,9,1,9};constexpr std::uint32_t dest[4]={0x80010000,0x80020000,0x80080000,0x80040000},a[4]={0xa0e4001f,0xa0e40020,0xa0000000,0xa0e40021},b[4]={0x90e40000,0x90e40000,0,0x90e40000};
        for(unsigned i=0;i<4;++i){const auto& o=p.operations[i];if(o.code!=code[i]||o.destination!=dest[i]||o.source[0].token!=a[i]||o.source[1].token!=b[i]||o.source[2].token||o.source[0].address||o.source[1].address||o.source[2].address)return false;}return true;
    }
    static bool wallDepth(const Program& p,const float* low,const float* high,const float* bank,float& nearest,DisplacementLod* lod){
        using namespace NorthlightReplayBounds::detail;Vector pos={};for(unsigned k=0;k<3;++k){const float mid=float((double(low[k])+high[k])*.5);pos[k]={mid,std::max(double(mid)-low[k],double(high[k])-mid)};}pos[3]={1,0};
        const bool depthOnly=!lod&&boundedViewInputs(low,high);
        Vector view={};for(unsigned op=0;op<4;++op){const unsigned reg=op==2?0:op==3?33:31+op;Vector constant={};for(unsigned k=0;k<4;++k)constant[k].value=bank[reg*4+k];for(const auto& d:p.definitions)if(d.reg==reg)for(unsigned k=0;k<4;++k)constant[k].value=d.value[k];
            if(depthOnly&&op<2&&std::all_of(constant.begin(),constant.end(),[](Value v){return std::fabs(v.value)<=ViewRangeMagnitude;}))continue;
            if(op==2){Value w=constant[0];if(!readInterval(w)||!validInterval(w))return false;view[3]=w;continue;}
            Vector a={},b={};for(unsigned k=0;k<4;++k){a[k]=constant[k];b[k]=pos[k];if(!readInterval(a[k])||!readInterval(b[k]))return false;}
            Value sum;double magnitude=0;for(unsigned k=0;k<4;++k){Value term=mul(a[k],b[k]);magnitude+=std::fabs(term.value)+term.error;sum=add(sum,term);}sum.error+=roundError(magnitude)*8;if(!validInterval(sum))return false;view[op==3?2:op]=sum;
        }
        return view[3].value==1.f&&view[3].error==0&&depthFromView(view,nearest,nullptr,lod);
    }
    static bool nearestViewDepth(const Program& program,unsigned input,const float* low,const float* high,const float* bank,float& nearest,unsigned terrainEligible=0,float* farthest=nullptr,DisplacementLod* lod=nullptr){
        if(input>=16||!bank)return false;if(terrainEligible&&input==0&&!farthest)return terrainEligible==2?wallDepth(program,low,high,bank,nearest,lod):terrainDepth(program,low,high,bank,nearest,lod);
        using namespace NorthlightReplayBounds::detail;Vector view;
        auto fill=[&](Vector& position){for(unsigned k=0;k<3;++k){const float middle=float((double(low[k])+high[k])*.5);position[k]={middle,std::max(double(middle)-low[k],double(high[k])-middle)};}position[3]={1,0};};
        if(program.inputs.size()==1&&program.inputs[0].reg==input){Vector position={};fill(position);if(!evaluateIntervals<true>(program,&position,bank,view,false,input))return false;}
        else{Vector inputs[16]={};fill(inputs[input]);if(!evaluateIntervals(program,inputs,bank,view))return false;}
        return depthFromView(view,nearest,farthest,lod);
    }
    static bool sameSource(const Entry& e,const std::shared_ptr<const Mesh>& source,bool equivalent){return e.source==source||(equivalent&&e.source->vertexCount==source->vertexCount&&e.source->primitiveCount==source->primitiveCount&&e.source->topology==source->topology&&e.source->indexed==source->indexed&&e.source->streams[0].bytes==source->streams[0].bytes&&e.source->indices==source->indices);}
    static uint64_t sourceFingerprint(const Mesh& source){
        uint64_t h=1469598103934665603ull;auto add=[&](uint64_t v){h^=v;h*=1099511628211ull;};
        add(source.vertexCount);add(source.primitiveCount);add(source.topology);add(source.indexed);
        // A bounded shortlist, never proof: full source bytes still authorize every alias.
        auto sample=[&](const void* data,size_t size){add(size);const auto* p=static_cast<const unsigned char*>(data);const size_t n=std::min(size,size_t(32));
            auto span=[&](size_t begin){size_t i=0;for(;i+sizeof(uint64_t)<=n;i+=sizeof(uint64_t)){uint64_t word;std::memcpy(&word,p+begin+i,sizeof word);add(word);}for(;i<n;++i)add(p[begin+i]);};span(0);span(size-n);};
        sample(source.streams[0].bytes.data(),source.streams[0].bytes.size());sample(source.indices.data(),source.indices.size()*sizeof(uint32_t));return h;
    }
    static uint64_t materialFingerprint(uint64_t source,uint64_t program,unsigned detail,unsigned address,unsigned domain,unsigned material,const void* texture,const void* texture1,uint64_t version,uint64_t version1,const std::vector<float>& uv){
        uint64_t h=source;auto add=[&](uint64_t v){h^=v;h*=1099511628211ull;};add(program);add(detail);add(address);add(domain);add(material);add(reinterpret_cast<uintptr_t>(texture));add(reinterpret_cast<uintptr_t>(texture1));add(version);add(version1);add(uv.size());for(float value:uv)add(std::hash<float>{}(value));return h;
    }
    template<class Visit> void candidates(const std::shared_ptr<const Mesh>& source,uint64_t fingerprint,bool equivalent,Visit visit){
        if(!indexedEntries){for(auto& e:entries)visit(*e);}
        else if(equivalent){const auto range=contentLookup.equal_range(fingerprint);for(auto it=range.first;it!=range.second;++it)visit(*it->second);}
        else{const auto range=sourceLookup.equal_range(source.get());for(auto it=range.first;it!=range.second;++it)visit(*it->second);}
    }
    template<class Match> Entry* firstCandidate(const std::shared_ptr<const Mesh>& source,uint64_t fingerprint,bool equivalent,Match match){
        // Equivalent keys keep insertion order, so UP canonicalization can stop at its original first match.
        if(indexedEntries&&equivalent){const auto range=contentLookup.equal_range(fingerprint);for(auto it=range.first;it!=range.second;++it)if(match(*it->second))return it->second;return nullptr;}
        if(!indexedEntries){for(auto& e:entries)if(match(*e))return e.get();return nullptr;}
        Entry* first=nullptr;candidates(source,fingerprint,equivalent,[&](Entry& e){if((!first||e.order<first->order)&&match(e))first=&e;});return first;
    }
    template<class Match> Entry* firstMaterial(uint64_t fingerprint,Match match){
        Entry* first=nullptr;auto visit=[&](Entry& e){if((!first||e.order<first->order)&&match(e))first=&e;};
        if(!indexedEntries){for(auto& e:entries)visit(*e);}else{const auto range=materialLookup.equal_range(fingerprint);for(auto it=range.first;it!=range.second;++it)visit(*it->second);}return first;
    }
    struct GeometryAlias {
        const Mesh* address=nullptr;std::weak_ptr<const Mesh> source,canonical;
        IDirect3DVertexDeclaration9* declaration=nullptr;uint64_t program=0;unsigned domain=0;
    };
    std::array<GeometryAlias,64> geometryAliases{};unsigned nextGeometryAlias=0,geometryAliasHits=0;
    std::shared_ptr<const Mesh> geometrySource(const std::shared_ptr<const Mesh>& source,IDirect3DVertexDeclaration9* declaration,uint64_t program,unsigned domain){
        // A tracked buffer rewrite can preserve every vertex/index. Keep the
        // current snapshot's write identity intact; only reuse private geometry
        // after checking the full contents and layout again.
        if(!source->replayIdentity)return source;
        for(unsigned i=0;i<std::min(nextGeometryAlias,unsigned(geometryAliases.size()));++i){const auto& alias=geometryAliases[i];if(alias.address==source.get()&&alias.declaration==declaration&&alias.program==program&&alias.domain==domain&&
            NorthlightSourceIdentity::sameOwner(alias.source,source))if(auto canonical=alias.canonical.lock()){++geometryAliasHits;++sourceAliases;return canonical;}
        }

        auto* hit=firstCandidate(source,sourceFingerprint(*source),true,[&](const Entry& e){
            if(e.sourceDecl!=declaration||e.program!=program||e.domain!=domain||!sameSource(e,source,true))return false;
            // sameSource already compared stream zero bytes; only its stride
            // and the remaining streams still need the full layout proof.
            if(e.source->streams[0].stride!=source->streams[0].stride)return false;
            for(unsigned s=1;s<4;++s)if(e.source->streams[s].stride!=source->streams[s].stride||e.source->streams[s].bytes!=source->streams[s].bytes)return false;
            return true;
        });
        if(!hit||hit->source==source)return source;
        // Memoize only the full byte/layout proof for these immutable owners.
        // A copied identity, pointer ABA or independently changed mesh must
        // repeat the original comparison before it can enter this table.
        geometryAliases[nextGeometryAlias++%geometryAliases.size()]={source.get(),source,hit->source,declaration,program,domain};
        ++sourceAliases;return hit->source;
    }
    Entry* findOverlay(const std::shared_ptr<const Mesh>& source,uint64_t fingerprint,IDirect3DVertexDeclaration9* declaration){
        Entry* overlay=nullptr;candidates(source,fingerprint,true,[&](Entry& e){if(e.sourceDecl==declaration&&e.domain==1&&e.baseFrame==uint64_t(frames)+1&&(!overlay||e.used>overlay->used||(e.used==overlay->used&&e.order<overlay->order))&&sameSource(e,source,true))overlay=&e;});return overlay;
    }
    bool retains(const Mesh* source,const Entry* except=nullptr)const{for(const auto& e:entries)if(e.get()!=except&&e->source.get()==source)return true;return false;}
    uint64_t retainedFingerprint(const std::shared_ptr<const Mesh>& source)const{const auto it=sourceLookup.find(source.get());return it!=sourceLookup.end()?it->second->fingerprint:sourceFingerprint(*source);}
    Entry* subdivisionCandidate(const std::shared_ptr<const Mesh>& source,uint64_t fingerprint,bool equivalent,IDirect3DVertexDeclaration9* declaration,uint64_t program,unsigned domain,unsigned detail,unsigned address,const std::vector<float>& uv,unsigned factor,float peak){
        return firstCandidate(source,fingerprint,equivalent,[&](const Entry& e){
            return e.height&&e.geometryBytes&&e.sourceDecl==declaration&&e.program==program&&e.domain==domain&&e.detail==detail&&e.address==address&&
                e.focus.matches(controls)&&e.subdivisionFactor==factor&&!std::memcmp(&e.heightPeak,&peak,sizeof peak)&&e.uvConstants.size()==uv.size()&&
                (uv.empty()||!std::memcmp(e.uvConstants.data(),uv.data(),uv.size()*sizeof(float)))&&sameSource(e,source,equivalent);
        });
    }
    static void shareSubdivision(Entry& entry,const Entry& shared){
        entry.vb=shared.vb;entry.ib=shared.ib;entry.decl=shared.decl;entry.vb->AddRef();entry.ib->AddRef();entry.decl->AddRef();
        entry.vertices=shared.vertices;entry.primitives=shared.primitives;entry.stride=shared.stride;
        entry.colorCount=shared.colorCount;entry.colorUsages=shared.colorUsages;entry.colorSemantics=shared.colorSemantics;
    }
    bool retainsGeometry(const void* vb,const Entry* except=nullptr)const{if(!vb)return false;for(const auto& e:entries)if(e.get()!=except&&e->vb==vb)return true;return false;}
    void evictOldest(){
        geometryAliases={};nextGeometryAlias=0; // Eviction ends the retained declaration-lifetime proof.
        auto old=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a->used<b->used;});Entry* e=old->get();
        resident-=e->bytes-(retainsGeometry(e->vb,e)?e->geometryBytes:0);if(!retains(e->source.get(),e))resident-=e->source->byteSize();
        auto erase=[&](auto& lookup,const auto& key){auto range=lookup.equal_range(key);for(auto it=range.first;it!=range.second;)if(it->second==e)it=lookup.erase(it);else ++it;};
        erase(sourceLookup,e->source.get());erase(contentLookup,e->fingerprint);erase(materialLookup,e->materialFingerprint);entries.erase(old);
    }
    void makeRoom(const std::shared_ptr<const Mesh>& source,size_t bytes,const void* vb=nullptr,size_t geometryBytes=0){while(!entries.empty()&&(resident+bytes-(retainsGeometry(vb)?geometryBytes:0)+(retains(source.get())?0:source->byteSize())>cacheBudget||entries.size()>=256))evictOldest();}
    void retain(std::unique_ptr<Entry> entry){
        const size_t bytes=entry->bytes-(retainsGeometry(entry->vb)?entry->geometryBytes:0)+(retains(entry->source.get())?0:entry->source->byteSize());entry->order=++entrySerial;entry->fingerprint=sourceFingerprint(*entry->source);
        entry->materialFingerprint=materialFingerprint(entry->fingerprint,entry->program,entry->detail,entry->address,entry->domain,entry->material,entry->texture,entry->texture1,entry->heightVersion,entry->heightVersion1,entry->uvConstants);
        entries.push_back(std::move(entry));resident+=bytes;Entry* e=entries.back().get();
        if(indexedEntries)try{sourceLookup.emplace(e->source.get(),e);contentLookup.emplace(e->fingerprint,e);materialLookup.emplace(e->materialFingerprint,e);}catch(...){sourceLookup.clear();contentLookup.clear();materialLookup.clear();indexedEntries=false;}
    }
    bool snapshotFailure(const NorthlightDrawSnapshot::Diagnostics& why){++snapshotRejected;const auto reason=size_t(why.error);++snapshotReasons[reason<snapshotReasons.size()?reason:0];return false;}
    static std::vector<unsigned> usedUVRegisters(const Material& m,bool layered){
        bool used[256]={};for(const auto* p:{&m.uv,&m.uv1,&m.blend})if(p==&m.uv||layered)for(const auto& op:p->operations)for(const auto& source:op.source){if(NorthlightShadowShader::regType(source.token)!=2)continue;const auto index=NorthlightShadowShader::regIndex(source.token);bool defined=false;for(const auto& def:p->definitions)defined|=def.reg==index;if(!defined&&index<256)used[index]=true;}
        std::vector<unsigned> result;for(unsigned i=0;i<256;++i)if(used[i])result.push_back(i);return result;
    }
    static void uvKey(const Material& m,const float* constants,bool layered,std::vector<float>& key){
        const auto& registers=m.uvRegisters[layered?1:0];key.clear();key.reserve(registers.size()*5);for(auto i:registers){key.push_back(float(i));key.insert(key.end(),constants+i*4,constants+i*4+4);}
    }
    bool memoryPressure=false,keepTrackedPositions=false;
    void refreshBudget(const MEMORYSTATUSEX& memory){
        if(memoryPressure)cacheBudget=32u<<20;
        else if(memory.ullAvailVirtual<(896ull<<20))cacheBudget=32u<<20;
        else if(memory.ullAvailVirtual>=(1024ull<<20))cacheBudget=128u<<20;
        while(resident>cacheBudget&&!entries.empty())evictOldest();
    }
    unsigned heightReadbacks=0,heightReadbackFailures=0;
    bool restoreHeightCPU(Texture& texture){
        // A failed restore of this revision must not consume both reads on repeated draws.
        const auto frame=uint64_t(frames)+1;
        if(!texture.gpu||readsThisFrame>=2||texture.failedReadFrame==frame)return false;
        ++readsThisFrame;
        const auto failed=[&]{texture.failedReadFrame=frame;++heightReadbackFailures;return false;};
        const auto& h=texture.height;NorthlightDrawSnapshot::Ref<IDirect3DSurface9> source,staging;
        if(FAILED(texture.gpu->GetSurfaceLevel(0,source.out()))||!source.p||
           FAILED(d->CreateOffscreenPlainSurface(h.width,h.height,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,staging.out(),nullptr))||!staging.p||
           FAILED(d->GetRenderTargetData(source.p,staging.p)))return failed();
        Height restored;restored.width=h.width;restored.height=h.height;restored.values.resize(size_t(h.width)*h.height);
        D3DLOCKED_RECT lock{};if(FAILED(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY)))return failed();
        const bool valid=lock.pBits&&lock.Pitch>=INT(h.width*sizeof(float));
        if(valid)for(unsigned y=0;y<h.height;++y)std::memcpy(restored.values.data()+size_t(y)*h.width,static_cast<const char*>(lock.pBits)+size_t(y)*lock.Pitch,h.width*sizeof(float));
        const auto hr=staging->UnlockRect();if(!valid||FAILED(hr)||restored.peak()!=h.gpuPeak)return failed();
        texture.height=std::move(restored);texture.cpuNeeded=true;++heightReadbacks;return true;
    }
    const Height* height(IDirect3DTexture9* source,bool model=false,bool cpuNeeded=true){
        NorthlightMaterialProfile::Scope timing(profile,NorthlightMaterialProfile::HeightRead);
        const auto revision=NorthlightMaterialHeight::version(source);
        for(auto it=textures.begin();it!=textures.end();++it)if(it->source==source&&it->model==model){if(it->version!=revision){drop(it->gpu);drop(it->source);textures.erase(it);break;}
            it->used=++clock;
            if(it->height.gpuOnly()&&cpuNeeded)return restoreHeightCPU(*it)?&it->height:nullptr;
            if(it->height.gpuOnly()&&!it->gpu)return nullptr;
            it->cpuNeeded|=cpuNeeded;return it->height.width?&it->height:nullptr;}
        if(readsThisFrame>=2)return nullptr;++readsThisFrame;
        auto reject=[&]()->const Height*{if(textures.size()>=32){auto old=std::min_element(textures.begin(),textures.end(),[](const Texture& a,const Texture& b){return a.used<b.used;});drop(old->gpu);drop(old->source);textures.erase(old);}Texture failed;failed.source=source;source->AddRef();failed.used=++clock;failed.version=revision;failed.model=model;textures.push_back(std::move(failed));return nullptr;};
        NorthlightMaterialHeight::Image image;NorthlightParticleTextures::View uploaded;const unsigned char* rgba=nullptr;
        if(NorthlightMaterialTextures::cache().lookup(source,uploaded)){
            image.width=uploaded.width;image.height=uploaded.height;rgba=uploaded.rgba;
            if(!model)NorthlightMaterialHeight::uploadedMeans(image,uploaded,polarity==0&&heightDetails!=0);
        }else{
            if(!NorthlightMaterialHeight::read(source,image,!model,polarity==0&&heightDetails!=0,false))return reject();
            rgba=image.rgba.data();
        }
        if(textures.size()>=32){auto oldest=std::min_element(textures.begin(),textures.end(),[](const Texture& a,const Texture& b){return a.used<b.used;});drop(oldest->gpu);drop(oldest->source);textures.erase(oldest);}
        Texture item;item.used=++clock;item.version=revision;item.model=model;item.cpuNeeded=cpuNeeded;item.height.width=image.width;item.height.height=image.height;item.height.values.resize(size_t(image.width)*image.height);
        const auto profile=NorthlightMaterialHeight::profile(image,polarity,heightDetails,heightBalance);
        if(model)NorthlightMaterialHeight::modelValues(image,polarity,item.height.values,rgba);
        else NorthlightMaterialHeight::worldValues(image,rgba,profile,item.height.values);
        item.source=source;source->AddRef();textures.push_back(std::move(item));return &textures.back().height;
    }
    IDirect3DTexture9* heightTexture(IDirect3DTexture9* source,bool model){
        NorthlightMaterialProfile::Scope timing(profile,NorthlightMaterialProfile::GeometryUpload);
        for(auto& t:textures)if(t.source==source&&t.model==model&&t.height.width){
            if(t.gpu)return t.gpu;
            const auto& h=t.height;if(h.values.size()!=size_t(h.width)*h.height)return nullptr;
            const float peak=h.peak();if(!std::isfinite(peak))return nullptr;
            NorthlightDrawSnapshot::Ref<IDirect3DTexture9> map,staging;
            if(FAILED(d->CreateTexture(h.width,h.height,1,D3DUSAGE_RENDERTARGET,D3DFMT_R32F,D3DPOOL_DEFAULT,map.out(),nullptr))||!map.p||
               FAILED(d->CreateTexture(h.width,h.height,1,0,D3DFMT_R32F,D3DPOOL_SYSTEMMEM,staging.out(),nullptr))||!staging.p)return nullptr;
            D3DLOCKED_RECT lock{};if(FAILED(staging->LockRect(0,&lock,nullptr,0)))return nullptr;
            const bool valid=lock.pBits&&lock.Pitch>=INT(h.width*sizeof(float));
            if(valid)for(unsigned y=0;y<h.height;++y)std::memcpy(static_cast<char*>(lock.pBits)+size_t(y)*lock.Pitch,h.values.data()+size_t(y)*h.width,h.width*sizeof(float));
            const auto hr=staging->UnlockRect(0);if(!valid||FAILED(hr)||FAILED(d->UpdateTexture(staging.p,map.p)))return nullptr;
            t.gpu=map.p;map.p=nullptr;
            if(!t.cpuNeeded)t.height.discardCPU(peak);
            return t.gpu;
        }return nullptr;
    }
    bool viewRows(const Program& program,const float* constants){
        // Unit-point differences in float quantize matrix coefficients when
        // translation is large. Multiplying those errors by world coordinates
        // makes the distance fade crawl as the camera rotates. Extract in double;
        // native deformation and the final GPU constants remain float.
        using Four=std::array<double,4>;Four input[16]={};unsigned position=16;
        for(auto i:program.inputs){if(i.usage==D3DDECLUSAGE_POSITION&&!i.index)position=i.reg;else return false;}
        if(position==16)return false;input[position]={0,0,0,1};Four origin;if(!NorthlightActorDeformation::evaluate<true>(program,input,constants,origin))return false;
        for(unsigned r=0;r<3;++r)controls[r][3]=origin[r];
        for(unsigned k=0;k<3;++k){input[position]={0,0,0,1};input[position][k]=1;Four v;if(!NorthlightActorDeformation::evaluate<true>(program,input,constants,v))return false;for(unsigned r=0;r<3;++r)controls[r][k]=float(v[r]-origin[r]);}
        const float a=range*range,b=a*.5625f;controls[3][0]=strength;controls[3][1]=-1/(a-b);controls[3][2]=a/(a-b);controls[3][3]=0;return true;
    }
public:
#if defined(NORTHLIGHT_WINDOWS_WORKER_TARGET)
    void setGeometryJobs(NorthlightJobs::System* pool){geometryJobs=pool;}
#endif
#ifdef NORTHLIGHT_M2_RECEIVER
    void indexReplayShaders(bool active,unsigned& probes,unsigned& hits){
        shaders.enableIndex(active,probes,hits);materials.enableIndex(active,probes,hits);
    }
#endif
    void setProfiler(NorthlightMaterialProfile* p){profile=p;}
    struct Args {NorthlightDrawSnapshot::Draw draw;const void* indices=nullptr;D3DFORMAT format=D3DFMT_UNKNOWN;const void* vertices=nullptr;UINT stride=0;};
    // One capture() invocation owns this handoff; it cannot survive into the
    // next draw. Preserve the native snapshot before geometry-source dedup.
    struct CaptureSource {
        std::shared_ptr<const Mesh> mesh;IDirect3DVertexDeclaration9* declaration=nullptr;
        NorthlightPoseBounds::Handoff pose;ConstantHandoff bank;
        IDirect3DVertexShader9* missingCoarseShape=nullptr;
        IDirect3DVertexShader9* unprovenSingleRange=nullptr;
        CaptureSource()=default;CaptureSource(const CaptureSource&)=delete;CaptureSource& operator=(const CaptureSource&)=delete;
        ~CaptureSource(){drop(declaration);}
        void setGeometry(const std::shared_ptr<const Mesh>& next,IDirect3DVertexDeclaration9* layout){
            unprovenSingleRange=nullptr;
            mesh=next;
            if(declaration!=layout){layout->AddRef();drop(declaration);declaration=layout;}
        }
        void clear(){mesh.reset();drop(declaration);pose={};bank={};missingCoarseShape=nullptr;unprovenSingleRange=nullptr;}
    };
#ifdef NORTHLIGHT_REPLAY_STAND
    void captureWork(NorthlightCaptureWork::Work& work)const{
        work.addSnapshots(snapshots);
        work.addSnapshots(rangeSnapshots);
        work.addSnapshots(skinRangeSnapshots);
        work.geometryReuse=admissionSnapshotReuses;
        work.bankReuse=constantBankTransfers;
    }
#endif
    void publishConstants(CaptureSource& source,const float* bank,const NorthlightConstantEpoch::Stamp& stamp){
        if(trustedConstants&&stamp.valid)source.bank={bank,stamp.reset,stamp.floats,stamp.booleans,stamp.integers,
            bank==rangeConstants?rangeConstantFirst:constantFirst,bank==rangeConstants?rangeConstantCount:constantCount};
    }
    // A deferred packet owns its copy. A getter or a batch flush can invalidate
    // the loan between admission and recording, even within the same game draw.
    bool copyCaptureConstants(const ConstantHandoff& loan,unsigned first,unsigned count,float* out)const{
        if(!heldConstantMatch||first>256||count>256-first)return false;
        const bool rangeBank=loan.bank==rangeConstants;
        if(!rangeBank&&loan.bank!=constants)return false;
        const auto& stamp=rangeBank?rangeConstantStamp:constantStamp;
        const unsigned start=rangeBank?rangeConstantFirst:constantFirst;
        const unsigned length=rangeBank?rangeConstantCount:constantCount;
        if(!stamp.valid||loan.first!=start||loan.count!=length||first<start||first+count>start+length||!NorthlightConstantEpoch::sameWords(loan,stamp)||
           !heldConstantMatch(constantContext,stamp))return false;
        std::memcpy(out,loan.bank+first*4,count*16);
        return true;
    }
    bool omitSmallModelDetail(IDirect3DVertexShader9* original,const Args& args,CaptureSource& source,double aspect,float pixels,float protectDepth){
        // Use tracked resident meshes and exact same-draw mirror rows. The
        // single-bone range cache already bounds cold CPU scans; weighted
        // sections require an existing immutable skin envelope.
        if(args.vertices||!constantSpan||!heldConstantMatch||screenProbes>=1536)return false;
        auto shader=materials.find(original);
        if(shader==materials.end())return false;
        const auto kind=shader->second.rangeKind;
        if(kind!=NorthlightModelNormalRange::Single&&
           (kind!=NorthlightModelNormalRange::Envelope||
            !(shader->second.localSkinBuilt||poseEnvelopes.mayHaveCoarseSource(shader->second.coarseProgramBit))))return false;
        if(d->GetNPatchMode()!=0)return false;
        ++screenProbes;
        if(!source.mesh){
            NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> declaration;
            if(FAILED(d->GetVertexDeclaration(declaration.out()))||!declaration.p)return false;
            Mesh unused;std::shared_ptr<const Mesh> resident;
            if(!snapshots.read(d,declaration.p,args.draw,unused,nullptr,false,&resident,false,true)||!resident)return false;
            source.setGeometry(resident,declaration.p);
        }
        float clip[16];
        NorthlightConstantEpoch::Stamp projectionStamp;projectionStamp.requestHeld=true;
        if(!constantSpan(constantContext,2,4,clip,projectionStamp))return false;
        const auto read=[&](unsigned first,unsigned count,float* out){
            NorthlightConstantEpoch::Stamp current;current.requestHeld=true;
            return constantSpan(constantContext,first,count,out,current)&&NorthlightConstantEpoch::exact(projectionStamp,current);
        };
        const auto reject=[&](const NorthlightReplayBounds::Bounds& view){
            ++screenBounds;
            if(!NorthlightMaterialViewBounds::fitsScreen(view,clip,aspect,pixels,protectDepth))return false;
            ++screenOmitted;
            return true;
        };
        if(kind==NorthlightModelNormalRange::Single){
            const D3DVERTEXELEMENT9* layout=nullptr;UINT count=0;
            if(!declarations.get(source.declaration,layout,count))return false;
            NorthlightReplayBounds::Bounds view;
            if(!modelRangeProof.viewBoundsRead(source.mesh,layout,count,read,kind,view)||
               !heldConstantMatch(constantContext,projectionStamp))return false;
            return reject(view);
        }
        const auto found=cachedBounds(source.mesh);
        std::shared_ptr<const NorthlightReplayBounds::SkinEnvelope> shape;
        if(found!=bounds.end()&&found->second.skin&&found->second.skin->matches(shader->second.id,source.declaration))
            shape={found->second.skin,&found->second.skin->geometry()};
        else if(const auto prepared=poseMetadata.find(original,source.declaration))
            shape=poseEnvelopes.coarseSource(*prepared,source.mesh);
        if(!shape||!shape->paletteEnd||shape->paletteEnd>75)return false;
        ++screenShapes;
        float bank[256*4];
        const auto readBones=[&](unsigned first,unsigned end){
            const unsigned reg=31+3*first;
            return read(reg,3*(end-first),bank+4*reg);
        };
        if(!readBones(0,shape->paletteEnd)){
            // Unwritten holes between used bones do not enter the skin bound.
            for(unsigned bone=0;bone<shape->paletteEnd;){
                if(!shape->bones[bone].used){++bone;continue;}
                const unsigned first=bone++;
                while(bone<shape->paletteEnd&&shape->bones[bone].used)++bone;
                if(!readBones(first,bone))return false;
            }
        }
        if(!heldConstantMatch(constantContext,projectionStamp))return false;
        ++screenPalettes;
        constexpr float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        NorthlightReplayBounds::Bounds view;
        if(!shape->evaluate(bank,identity,view))return false;
        return reject(view);
    }
    void reportModelScreenLod(unsigned frame)const{
        logf("MATERIAL_MODEL_LOD frame=%u probes=%u shapes=%u palettes=%u bounded=%u omitted=%u",frame,screenProbes,screenShapes,screenPalettes,screenBounds,screenOmitted);
    }
    struct Admission {
        DWORD z=0,write=0,blend=0,alpha=0,src=0,dst=0,func=0;
        bool allows(unsigned domain,unsigned material)const{
            const bool cutout=write&&alpha&&src==D3DBLEND_SRCALPHA&&dst==D3DBLEND_INVSRCALPHA&&(func==D3DCMP_GREATER||func==D3DCMP_GREATEREQUAL);
            return z&&(write||domain==1)&&(!blend||cutout||(domain==1&&material==2));
        }
    };
    explicit NorthlightAutoDisplacement(IDirect3DDevice9* device,std::shared_ptr<NorthlightGpuScene::Scene> scene={}):gpuScene(NorthlightGpuScene::forDevice(device,std::move(scene))),geometry(*(gpuScene->displacement?gpuScene->displacement:(gpuScene->displacement=std::make_shared<NorthlightDisplacementStorage>()))),d(device){if(!gpuScene->attach(snapshots))throw std::runtime_error("Cannot join displacement capture sources");textures.reserve(32);snapshots.setSnapshotCacheLimit(24u<<20);rangeSnapshots.setSnapshotCacheLimit(4u<<20);skinRangeSnapshots.setSnapshotCacheLimit(4u<<20);
        if(NorthlightFrameParityClock::fixedProfileWork())beginPoseEnvelopeFrame();
        // Optional range admission must never consume displacement's read budget.
        for(auto* frame:{&snapshots,&rangeSnapshots,&skinRangeSnapshots}){frame->setChargeResidentHits(false);
            frame->setDeclarationProvider(&declarations,[](void* c,IDirect3DVertexDeclaration9* decl,const D3DVERTEXELEMENT9*& e,UINT& n){return static_cast<NorthlightVertexDeclarations::Cache*>(c)->get(decl,e,n);});
            frame->setLayoutProvider(&declarations,[](void* c,IDirect3DVertexDeclaration9* decl,UINT* extent){return static_cast<NorthlightVertexDeclarations::Cache*>(c)->captureLayout(decl,extent);});}
        // Rigid range admission reads POSITION0 only. UV/color stream writes
        // must not invalidate immutable position bounds or spend its read budget.
        rangeSnapshots.setLayoutProvider(&declarations,[](void* c,IDirect3DVertexDeclaration9* decl,UINT* extent){
            const D3DVERTEXELEMENT9* e=nullptr;UINT n=0;if(!static_cast<NorthlightVertexDeclarations::Cache*>(c)->get(decl,e,n))return false;
            bool found=false;for(UINT i=0;i<n&&e[i].Stream!=0xff;++i)if(e[i].Usage==D3DDECLUSAGE_POSITION&&!e[i].UsageIndex){
                if(found||e[i].Stream!=0||e[i].Type!=D3DDECLTYPE_FLOAT3||e[i].Method!=D3DDECLMETHOD_DEFAULT)return false;
                found=true;extent[0]=UINT(e[i].Offset)+12;}
            return found;});}
    ~NorthlightAutoDisplacement(){reset();for(auto& s:shaders){drop(s.second.patched);drop(s.second.gpu);drop(s.second.source);}}
    void tracking(uint64_t(*identity)(void*,bool),uint64_t(*version)(void*,bool),NorthlightCaptureMetadata::Read metadata,bool keepPositions=false){keepTrackedPositions=keepPositions;positionBounds.tracking(identity,version,metadata);for(auto* frame:{&snapshots,&rangeSnapshots,&skinRangeSnapshots}){frame->setIdentityProvider(identity);frame->setVersionProvider(version);frame->setMetadataProvider(metadata);}}
    void setConstantEpochSource(void* context,NorthlightConstantEpoch::Reader reader){poseEnvelopes.clearPoseCertificates();constantStamp={};rangeConstantStamp={};constantContext=context;constantReader=reader;constantSpan=nullptr;heldConstantMatch=nullptr;trustedConstants=false;}
    void setDistanceView(const float* rows){materialView.set(rows);}
    void setTrustedConstantEpochSource(NorthlightConstantEpoch::TrustedSource source){poseEnvelopes.clearPoseCertificates();constantStamp={};rangeConstantStamp={};trustedConstants=bool(source)&&source.context()==d;constantContext=trustedConstants?source.context():nullptr;constantReader=trustedConstants?source.reader():nullptr;constantSpan=trustedConstants?source.span():nullptr;heldConstantMatch=trustedConstants?source.heldMatch():nullptr;}
    void shareCaptureSources(NorthlightDrawSnapshot::Frame& capture){snapshots.shareSnapshotPool(capture);snapshots.setReplayContentReuse(true);snapshots.setResidentPeer(&capture);capture.setResidentPeer(&snapshots);skinRangeSnapshots.setResidentPeer(&capture);}
    void reportSources(uint64_t frame)const{
        size_t cpuHeightBytes=0,gpuHeightBytes=0;unsigned gpuOnlyHeights=0,cpuHeights=0;
        for(const auto& t:textures){cpuHeightBytes+=t.height.values.capacity()*sizeof(float);if(t.gpu)gpuHeightBytes+=size_t(t.height.width)*t.height.height*sizeof(float);gpuOnlyHeights+=t.height.gpuOnly();cpuHeights+=t.cpuNeeded;}
        logf("DISPLACEMENT_HEIGHT_MEMORY frame=%llu cpuCapacityBytes=%zu cachedGpuLogicalBytes=%zu gpuOnly=%u cpuRequired=%u readbacks=%u readbackFailures=%u stagingRetainedBytes=0 driverBackingAndResidencyUnmeasured=1",(unsigned long long)frame,cpuHeightBytes,gpuHeightBytes,gpuOnlyHeights,cpuHeights,heightReadbacks,heightReadbackFailures);
        logf("MATERIAL_RANGE_PROOF frame=%llu tested=%u culled=%u mixed=%u deferred=%u cacheBytes=%zu mixedCulled=%u reused=%u paletteSkips=%u",(unsigned long long)frame,modelRangeProof.tested,modelRangeProof.culled,modelRangeProof.singleMixed,modelRangeProof.deferred,sizeof(modelRangeProof),modelRangeProof.mixedCulled,singleRangeReuses,paletteSkips);
        const auto& boundsWork=positionBounds.maintenance();
        logf("MATERIAL_POSITION_BOUNDS frame=%llu hits=%u scans=%u positionBytes=%zu entries=%zu unknown=%u coldScans=%u revisionScans=%u evictions=%u budgetRejected=%u capturedBoundsHits=%u",(unsigned long long)frame,positionBounds.cacheHits(),positionBounds.scans(),positionBounds.bytesRead(),positionBounds.count(),positionBounds.failures(),boundsWork.coldScans,boundsWork.revisionScans,boundsWork.evictions,boundsWork.budgetRejected,capturedBoundsHits);
        const auto& e=poseEnvelopes.stats();
        logf("MATERIAL_POSE_CERTIFICATES frame=%llu capacity=%u hits=%zu evicted=%zu cold=%zu basis=%zu stamp=%zu",
             (unsigned long long)frame,poseEnvelopes.poseCapacity(),e.certifiedPoseHits,e.poseEvictionMisses,
             e.poseColdMisses,e.poseBasisMisses,e.poseStampMisses);
        if(poseEnvelopes.comparesPoseValues())
            logf("MATERIAL_POSE_STAMP_CAUSES frame=%llu resetMismatch=%zu integerBooleanMismatch=%zu equalSpan=%zu unusedPaletteChanged=%zu usedPaletteChanged=%zu otherSpanChanged=%zu equalSpanAfterReset=%zu unusedPaletteChangedAfterReset=%zu equalRecomputedBounds=%zu changedRecomputedBounds=%zu",
                 (unsigned long long)frame,e.poseResetMismatch,e.poseIntegerBooleanMismatch,e.poseEqualSpan,e.poseUnusedPaletteChanged,e.poseUsedPaletteChanged,
                 e.poseOtherSpanChanged,e.poseEqualSpanAfterReset,e.poseUnusedPaletteChangedAfterReset,e.poseEqualRecomputedBounds,e.poseChangedRecomputedBounds);
        logf("MATERIAL_LOCAL_POSE frame=%llu reused=%u evaluated=%u sharedBudgetSkips=%u earlyVertexBudgetRejects=%u",(unsigned long long)frame,localPoseStats.reused,localPoseStats.evaluated,sharedPoseBudgetSkips,earlyPoseBudgetRejects);
        logf("MATERIAL_POSE_COARSE frame=%llu attempts=%zu valid=%zu culled=%zu cpuMs=%.6f unsupportedSkipped=%u budgetPreflightSkipped=%u localValid=%u shapeMisses=%u lookupReuses=%u",(unsigned long long)frame,e.coarseAttempts,e.coarseValid,e.coarseCulled,double(e.coarseNanoseconds)/1000000.,coarseProgramSkipped,coarseBudgetSkipped,coarseLocalValid,coarseShapeMisses,coarseLookupReuses);
        const auto& p=poseMetadata.stats();
        logf("MATERIAL_POSE_METADATA frame=%llu hits=%zu misses=%zu prepared=%zu fallbacks=%zu evictions=%zu entries=%zu bytes=%zu",(unsigned long long)frame,p.hits,p.misses,p.prepared,p.fallbacks,p.evictions,poseMetadata.entries(),poseMetadata.bytes());
        logf("MATERIAL_REPLAY_CONTENT frame=%llu geometryTests=%u geometryHits=%u geometryComparedBytes=%zu",(unsigned long long)frame,snapshots.replayContentTests(),snapshots.replayContentHits(),snapshots.replayContentComparedBytes());
        logf("MATERIAL_ADMISSION_SOURCE frame=%llu reused=%u constantBankTransfers=%u indexedSourceReuses=%u mirroredSnapshotReuses=%u residentIndexedPlanHits=%u",
            (unsigned long long)frame,admissionSnapshotReuses,constantBankTransfers,indexedSourceReuses,mirroredSnapshotReuses,
            snapshots.residentIndexedPlanHits()+skinRangeSnapshots.residentIndexedPlanHits());
        logf("MATERIAL_GEOMETRY_LIFETIME frame=%llu participants=%zu sharedHits=%u uniqueBytes=%zu liveBytes=%zu liveObjects=%zu",(unsigned long long)frame,snapshots.sharedSourceParticipants(),snapshots.sharedSourceHits(),snapshots.uniqueSourceBytes(),snapshots.sourceLiveBytes(),snapshots.sourceLiveObjects());
        logf("MATERIAL_GEOMETRY_SOURCE frame=%llu residentHits=%u peerHits=%u misses=%u readBytes=%zu entries=%zu bytes=%zu limitMiB=%zu skinPeerHits=%u skinReadBytes=%zu rangeReadBytes=%zu poseVertices=%u envelopeEntries=%zu envelopeReady=%zu envelopeCold=%zu envelopeBuilt=%zu envelopeBuildVertices=%zu envelopeTimeDeferred=%zu envelopeOperationDeferred=%zu envelopeUnsupported=%zu poseGenericVertices=%u poseSingleBoneVertices=%u poseCommutedVertices=%u poseTemplateVertices=%u poseByteIndexVertices=%u poseSharedKeyHits=%zu poseKeyComparedBytes=%zu poseCertifiedHits=%zu poseBasisMisses=%zu poseStampMisses=%zu geometryAliasMemoHits=%u",(unsigned long long)frame,snapshots.snapshotCacheHits(),snapshots.residentPeerHits(),snapshots.snapshotCacheMisses(),snapshots.bytesRead(),snapshots.snapshotCacheEntries(),snapshots.snapshotCacheBytes(),snapshots.snapshotCacheLimit()>>20,skinRangeSnapshots.residentPeerHits(),skinRangeSnapshots.bytesRead(),rangeSnapshots.bytesRead(),poseVerticesThisFrame,poseEnvelopes.entries(),e.ready,e.cold,e.completed,e.buildVertices,e.timeDeferred,e.operationDeferred,e.unsupported,poseKernelVertices[0],poseKernelVertices[1],poseKernelVertices[2],poseKernelVertices[3],poseByteIndexVertices,e.sharedKeyHits,e.keyComparedBytes,e.certifiedPoseHits,e.poseBasisMisses,e.poseStampMisses,geometryAliasHits);
    }
    void configure(const NorthlightQuality::Settings& s,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){
        current=nullptr;if(worldDetail!=s.autoDisplacementDetail||modelDetail!=s.autoModelDisplacementDetail||polarity!=s.autoHeightPolarity||heightDetails!=s.autoHeightDetails||heightBalance!=s.autoHeightBalance)reset(batch);
        const auto world=NorthlightMaterialRelief::displacement(s,false);
        const auto model=NorthlightMaterialRelief::displacement(s,true);
        worldDetail=world.detail;worldStrength=world.strength;worldRange=world.distance;
        modelDetail=model.detail;modelStrength=model.strength;modelRange=model.distance;
        polarity=s.autoHeightPolarity;heightDetails=s.autoHeightDetails;heightBalance=s.autoHeightBalance;strength=worldStrength;range=worldRange;detail=worldDetail;
        if(!s.autoBump||(s.autoBumpTerrain!=3&&s.autoBumpWalls!=3&&s.autoBumpGrass!=3&&s.autoBumpModels!=3))reset(batch);
    }
    bool hasDisplacement()const{return worldStrength>0||modelStrength>0;}
    bool prepared()const{return current!=nullptr;}
    bool preparedHeightGPU()const{return current&&current->height;}
    float nearestPreparedDepth()const{return lastDepthLower;}
    bool rejectedDisplacementDetail()const{return rejectedDetail;}
    float farthestPreparedDepth()const{return lastDepthUpper;}
    float geometryRange(unsigned domain)const{return (domain==4?modelStrength:worldStrength)>0?(domain==4?modelRange:worldRange):0;}
    void reportHeightGPU()const{logf("DISPLACEMENT heightGPU supported=%u draws=%llu subdivisionReuses=%llu outsideRange=%llu poseBudgetRejected=%llu poseEnvelopeHits=%llu poseFallbackVertices=%llu objectBoundsVertices=%llu boundsHits=%llu boundsMisses=%llu boundsEntries=%zu boundsBytes=%zu primitiveRejected=%llu sourceAliases=%llu",unsigned(gpuHeightSupported),(unsigned long long)gpuDraws,(unsigned long long)subdivisionReuses,(unsigned long long)distanceRejected,(unsigned long long)poseBudgetRejected,(unsigned long long)poseEnvelopeHits,(unsigned long long)poseFallbackVertices,(unsigned long long)objectBoundsVertices,(unsigned long long)boundsHits,(unsigned long long)boundsMisses,bounds.size(),boundsBytes,(unsigned long long)primitiveRejected,(unsigned long long)sourceAliases);}
    void reportModelOverlay()const{logf("M2_OVERLAY_SYNC recorded=%llu matched=%llu deferred=%llu immediate=%llu preflightRejected=%llu poseReads=%llu",(unsigned long long)modelOverlayRecorded,(unsigned long long)modelOverlayMatched,(unsigned long long)modelOverlayDeferred,(unsigned long long)modelOverlayDrawn,(unsigned long long)modelOverlayPreflightRejected,(unsigned long long)modelOverlayPoseReads);}

    bool skinned(IDirect3DVertexShader9* original)const{auto it=shaders.find(original);return it!=shaders.end()&&it->second.skinned;}
    void reuseIndexedSource(NorthlightDrawSnapshot::Frame& capture,IDirect3DVertexShader9* shader,IDirect3DVertexDeclaration9* declaration,
                            const NorthlightDrawSnapshot::Draw& draw,const std::shared_ptr<const Mesh>* hint,const DeviceMirror* mirror,
                            std::shared_ptr<const Mesh>& source){
        if(!hint||!mirror||!mirror->heldByThisThread()||!mirror->active()||
           !mirror->vertexShaderKnown||mirror->vertexShader!=shader||!mirror->declarationKnown||mirror->declaration!=declaration||
           !mirror->indicesKnown||!mirror->streams[0].known||!mirror->frequencyKnown[0]||mirror->frequency[0]!=1)return;
        const auto& stream=mirror->streams[0];
        if(capture.matchesIndexedSource(*hint,declaration,stream.buffer,stream.offset,stream.stride,mirror->indices,draw,&source))
            ++indexedSourceReuses;
    }
    bool readResidentM2(NorthlightDrawSnapshot::Frame& capture,IDirect3DVertexShader9* shader,IDirect3DVertexDeclaration9* declaration,
                        const NorthlightDrawSnapshot::Draw& draw,const DeviceMirror* mirror,
                        std::shared_ptr<const Mesh>& source){
        if(!mirror||!draw.indexed)return false;
        UINT extent[4];
        if(!declarations.captureLayout(declaration,extent)||!mirror->knownIndexedStreamZero(shader,declaration))return false;
        const auto& stream=mirror->streams[0];
        if(!capture.readResidentIndexed(declaration,draw,extent,stream.buffer,stream.offset,stream.stride,mirror->indices,source))return false;
        ++mirroredSnapshotReuses;return true;
    }
    // Rigid affine bounds and cached skin envelopes. Unknown/budget-limited
    // draws retain per-pixel checks. UP skin draws have no reusable source owner.
    // Classification for model normal-only draws before the range query.
    // Rigid bounds never publish a mesh. These skinned exits precede publication.
    bool rangeCannotPublish(IDirect3DVertexShader9* original,const Args& args,const DeviceMirror* mirror,bool skinOnly=false)const{
        const auto it=materials.find(original);
        if(it==materials.end())return !skinOnly;
        const auto& shader=it->second;
        if(skinOnly&&!shader.skinned)return false;
        return !shader.skinned||args.vertices||!shader.view.skinned||
            (!poseEnvelopes.canReady()&&(shader.rangeKind!=NorthlightModelNormalRange::Single||!mirror||!args.draw.indexed));
    }
    bool nearestMaterialDepth(IDirect3DVertexShader9* original,const Args& args,float& nearest,bool geometrySource=false,const NorthlightCaptureMetadata::PositionBounds* captured=nullptr,float* farthest=nullptr,CaptureSource* captureSource=nullptr,bool coarseOnly=false,
                              const std::shared_ptr<const Mesh>* sourceHint=nullptr,const DeviceMirror* mirror=nullptr,DisplacementLod* lod=nullptr,
                              double singleBoneLimit=NorthlightModelNormalRange::FarDepth){
        using P=NorthlightMaterialProfile;P::Scope timing(profile,P::BoundsPose);
        auto shader=materials.find(original);if(shader==materials.end())return false;
        const auto& program=shader->second.view;
        const bool skin=shader->second.skinned;
        const bool envelopeClosed=skin&&!coarseOnly&&!poseEnvelopes.canReady();
        // The stock single-bone proof has its own budget. Keep it available
        // after the envelope closes, using only a proven resident draw source.
        if(skin&&(args.vertices||!program.skinned))return false;
        if(envelopeClosed&&(shader->second.rangeKind!=NorthlightModelNormalRange::Single||!mirror||!args.draw.indexed))return false;
        if(coarseOnly){
            // Programs with neither a coarse envelope nor the stock single-
            // bone far proof have no consumer for these palette/source reads.
            if(skin&&!shader->second.envelopeSkin&&shader->second.rangeKind!=NorthlightModelNormalRange::Single){++coarseProgramSkipped;return false;}
            // Only the single-bone range proof has an independent allowance.
            // No snapshot, declaration or palette is needed to decline the
            // exhausted envelope preflight. prepare() still serves real draws.
            if(shader->second.envelopeSkin&&shader->second.rangeKind!=NorthlightModelNormalRange::Single&&!poseEnvelopes.canCoarse()){
                ++coarseBudgetSkipped;return false;
            }
            if(skin&&shader->second.rangeKind!=NorthlightModelNormalRange::Single&&
               !(shader->second.rangeKind==NorthlightModelNormalRange::Envelope&&shader->second.localSkinBuilt)&&
               !poseEnvelopes.mayHaveCoarseSource(shader->second.coarseProgramBit)){
                ++coarseShapeMisses;return false;
            }
            if(d->GetNPatchMode()!=0)return false;
            // A known palette hint avoids copying 4 KiB for a near draw that
            // will need the original exact preparation anyway. Unknown stays open.
            if(shader->second.envelopeSkin&&trustedConstants&&constantSpan){
                float row[4];NorthlightConstantEpoch::Stamp stamp;
                if(constantSpan(constantContext,33,1,row,stamp)&&std::fabs(row[3])<=2*modelRange)return false;
            }
        }
        const unsigned input=skin?16:shader->second.rangeRegister==17?rangeInput(program):shader->second.rangeRegister;if(!skin&&input==16)return false;
        const bool shapeFirst=coarseOnly&&skin&&shader->second.rangeKind!=NorthlightModelNormalRange::Single;
        // Terrain capture already validated the default POSITION element of
        // this indexed draw. Only its stream-0 FLOAT3 box matches this path.
        const bool sharedBounds=!skin&&!args.vertices&&captured&&captured->known&&captured->stream0Float3&&captured->owner==&args&&captured->shader==original&&
            captured->low[0]<=captured->high[0]&&captured->low[1]<=captured->high[1]&&captured->low[2]<=captured->high[2];
        const auto capturedDepth=[&](const float* bank){
            if(!nearestViewDepth(program,input,captured->low,captured->high,bank,nearest,shader->second.terrainDepthEligible,farthest,lod))return false;
            ++capturedBoundsHits;
            return true;
        };
        // The audited terrain transform reads only c0-c3. Consume the current
        // mirror rows before any device call, without staging a palette bank.
        if(sharedBounds&&shader->second.terrainDepthEligible==1&&input==0&&!farthest&&mirror){
            if(const auto* rows=mirror->borrowKnownVertexFloats(0,4)){
                float view[16];
                std::memcpy(view,rows,sizeof view);
                if(capturedDepth(view))return true;
            }
        }
        const auto readPalette=[&]{P::Scope read(profile,P::Constants);return readConstantBank(shader->second.first,shader->second.count,skin,rangeConstants,rangeConstantStamp,rangeConstantFirst,rangeConstantCount);};
        // A far single-bone section only needs a read-only range proof.
        // Borrow after acquiring the mesh, never across a device call. Unknown
        // registers and sections retained for replay still use the owned bank.
        const bool deferPalette=skin&&!envelopeClosed&&mirror&&trustedConstants&&constantReader&&
            shader->second.rangeKind==NorthlightModelNormalRange::Single;
        if(!shapeFirst&&!envelopeClosed&&!deferPalette&&!readPalette())return false;
        if(sharedBounds&&capturedDepth(rangeConstants))return true;
        NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> decl;if(FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p)return false;
        const D3DVERTEXELEMENT9* elements=nullptr;UINT count=0;if(!declarations.get(decl.p,elements,count))return false;
        const auto position=std::find_if(elements,elements+count,[](const D3DVERTEXELEMENT9& e){return e.Stream==0&&e.Usage==D3DDECLUSAGE_POSITION&&e.UsageIndex==0&&e.Type==D3DDECLTYPE_FLOAT3;});
        if(position==elements+count)return false;
        // All rigid material modes need only a conservative position box for
        // distance admission. Full snapshots still belong to replay consumers.
        if(!skin&&!args.vertices&&position->Method==D3DDECLMETHOD_DEFAULT){
            float low[3],high[3];P::Scope scan(profile,P::Snapshot);const auto before=positionBounds.bytesRead();
            const bool known=positionBounds.read(d,args.draw,position->Offset,low,high);
            const auto bytes=positionBounds.bytesRead()-before;scan.work(bytes/12,bytes);scan.next(P::BoundsPose);
            if(known)return nearestViewDepth(program,input,low,high,rangeConstants,nearest,shader->second.terrainDepthEligible,farthest,lod);
        }
        Mesh local;std::shared_ptr<const Mesh> source;
        P::Scope read(profile,P::Snapshot);
        if(args.vertices){if(!rangeSnapshots.readUP(decl.p,args.draw,args.indices,args.format,args.vertices,args.stride,local))return false;}
        else{
            auto& capture=geometrySource?snapshots:skin?skinRangeSnapshots:rangeSnapshots;
            if(skin&&sourceHint)reuseIndexedSource(capture,original,decl.p,args.draw,sourceHint,mirror,source);
            if(skin&&!source)readResidentM2(capture,original,decl.p,args.draw,mirror,source);
            if(envelopeClosed&&!source)return false;
            if(!source&&!capture.read(d,decl.p,args.draw,local,nullptr,false,&source,false,geometrySource))return false;
        }
        if(!source)source=snapshots.retain(std::move(local));
        if(envelopeClosed&&d->GetNPatchMode()!=0)return false;
        // Skin admission reads the complete declaration layout. Reuse that
        // immutable snapshot in the same draw's deferred material packet.
        // Rigid range snapshots contain positions only and cannot be replayed.
        const auto publishSource=[&]{
            captureSource->setGeometry(source,decl.p);captureSource->pose={};captureSource->bank={};captureSource->missingCoarseShape=nullptr;
            if(!shapeFirst&&!envelopeClosed&&!deferPalette)publishConstants(*captureSource,rangeConstants,rangeConstantStamp);
        };
        if(skin&&captureSource&&!envelopeClosed)publishSource();
        read.work(source->vertexCount,source->byteSize());read.next(P::BoundsPose);
        if(skin){
            NorthlightConstantEpoch::Stamp residentStamp;residentStamp.requestHeld=true;
            bool borrowed=false;
            NorthlightReplayBounds::SkinEnvelope::ReplayView* replay=nullptr;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
            NorthlightReplayBounds::SkinEnvelope::ReplayView scratch;
            if(mirror&&captureSource&&trustedConstants&&!coarseOnly&&
               (NorthlightPoseBounds::trial()==NorthlightPoseBounds::PoseTrial::Verify||
                NorthlightPoseBounds::reuse(mirror->gate.frame.load(std::memory_order_relaxed)))){
                ++NorthlightPoseBounds::probe.checked;
                NorthlightPoseBounds::probe.skin+=shader->second.envelopeSkin;
                replay=&scratch;
            }
#endif
            const auto publish=[&](const NorthlightReplayBounds::Bounds* bounds){
                if(!captureSource||!trustedConstants)return;
                const bool nearPose=bounds&&bounds->low[2]<=48.01f&&bounds->high[2]>=-48.01f;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
                if(replay&&replay->ready())++NorthlightPoseBounds::probe.computed;
#endif
                if(nearPose&&(!replay||!replay->ready()))return;
                NorthlightConstantEpoch::Stamp current;current.requestHeld=true;
                const auto& previous=(envelopeClosed||borrowed)?residentStamp:rangeConstantStamp;
                if(!constantReader||!constantReader(constantContext,current)||!NorthlightConstantEpoch::exact(previous,current))return;
#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)
                // Only the replay consumer may see a near result. Normal range,
                // hybrid MRT and camera visibility keep their original inputs.
                if(nearPose){
                    if(captureSource->pose.bind(current,source.get(),original,decl.p)){
                        captureSource->pose.replay=*replay;++NorthlightPoseBounds::probe.published;
                    }
                    return;
                }
#endif
                if(!bounds)captureSource->pose.publishFar(current,source.get(),original,decl.p);
                else if(shader->second.rangeKind==NorthlightModelNormalRange::Envelope&&rangeConstantFirst<=2&&rangeConstantFirst+rangeConstantCount>=6)
                    captureSource->pose.publish(*bounds,rangeConstants,current,source.get(),original,decl.p);
            };
            // The same audited stock-M2 proof already used by displacement
            // rejects distant uniform single-bone sources without evaluating
            // every skin-envelope group. This is only a lower bound; larger
            // configured ranges still keep the draw and its per-pixel checks.
            if(shader->second.rangeKind==NorthlightModelNormalRange::Single){
                double closest;
                if(envelopeClosed&&captureSource&&trustedConstants&&constantReader)constantReader(constantContext,residentStamp);
                const float* proofBank=rangeConstants;
                if(deferPalette){
                    if(constantReader(constantContext,residentStamp)&&residentStamp.held){
                        if(const auto* rows=mirror->borrowKnownVertexFloats(0,256)){
                            proofBank=rows[0];borrowed=true;
                        }
                    }
                    if(!borrowed&&!readPalette())return false;
                }
                const bool outside=envelopeClosed
                    ?modelRangeProof.outsideView(source,elements,count,[&](unsigned first,unsigned rows,float*)->const float*{
                        const auto* known=mirror->borrowKnownVertexFloats(first,rows);
                        return known?known[0]:nullptr;
                    },NorthlightModelNormalRange::Single,singleBoneLimit,&closest)
                    :modelRangeProof.outside(source,elements,count,proofBank,NorthlightModelNormalRange::Single,singleBoneLimit,&closest);
                if(deferPalette){
                    if(borrowed&&outside)++paletteSkips;
                    else{
                        if(borrowed&&!readPalette())return false;
                        borrowed=false;
                        if(captureSource)publishConstants(*captureSource,rangeConstants,rangeConstantStamp);
                    }
                }
                if(outside){
                    if(envelopeClosed&&captureSource)publishSource();
                    constexpr double farLimit=NorthlightModelNormalRange::FarDepth;
                    nearest=singleBoneLimit<farLimit?std::nextafter(float(singleBoneLimit),INFINITY):float(farLimit);
                    if(farthest)*farthest=INFINITY;
                    // The other consumers still interpret a far handoff as 48.01 yards.
                    if(closest>farLimit)publish(nullptr);
                    return true;
                }
                if(!envelopeClosed&&captureSource&&captureSource->bank.bank)captureSource->unprovenSingleRange=original;
            }
            if(envelopeClosed)return false;
            if(coarseOnly&&(!shader->second.envelopeSkin||(!shapeFirst&&std::fabs(rangeConstants[4*31+11])<=2*modelRange)))return false;
            P::Scope envelope(profile,P::PoseEnvelope);
            NorthlightReplayBounds::Bounds result;
            if(coarseOnly){
                if(!poseEnvelopes.canCoarse()||!(modelRange>0)||!std::isfinite(modelRange))return false;
                auto charge=poseEnvelopes.beginCoarse();
                // Envelope classification also proves there are no palette
                // DEF overrides. Keep the raw immutable owner and exact layout.
                std::shared_ptr<const NorthlightReplayBounds::SkinEnvelope> shape;
                if(shader->second.rangeKind==NorthlightModelNormalRange::Envelope){
                    const auto found=cachedBounds(source);
                    if(found!=bounds.end()&&found->second.skin&&found->second.skin->matches(shader->second.id,decl.p))
                        shape={found->second.skin,&found->second.skin->geometry()};
                }
                const bool local=bool(shape);
                if(!shape){
                    const auto prepared=poseMetadata.find(original,decl.p);
                    if(prepared)shape=poseEnvelopes.coarseSource(*prepared,source);
                    if(!shape){++coarseShapeMisses;if(captureSource)captureSource->missingCoarseShape=original;return false;}
                }
                if(shapeFirst){
                    if(!readPalette())return false;
                    if(captureSource)publishConstants(*captureSource,rangeConstants,rangeConstantStamp);
                }
                const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
                if(std::fabs(rangeConstants[4*31+11])<=2*modelRange||!poseEnvelopes.evaluateCoarse(*shape,rangeConstants,identity,result))return false;
                coarseLocalValid+=local;
            }else if(poseEnvelope(program,source,elements,count,rangeConstants,result,original,decl.p,nullptr,nullptr,replay)!=NorthlightReplayBounds::Status::Valid)return false;
            publish(&result);
            if(farthest)*farthest=NorthlightMaterialViewBounds::farthest(result);
            nearest=NorthlightMaterialViewBounds::nearest(result);
            if(lod)lod->classify(result.low,result.high);
            if(coarseOnly&&nearest>modelRange)poseEnvelopes.coarseCulled();return true;
        }
        auto found=cachedBounds(source);
        if(found==bounds.end()){
            Bounds b;
            if(!resolveObjectBounds(b,*source,position->Offset))return false;
            found=retainBounds(source,std::move(b));
        }else if(!resolveObjectBounds(found->second,*source,position->Offset))return false;
        auto& b=found->second;touchBounds(b);
        return nearestViewDepth(program,input,b.object.low,b.object.high,rangeConstants,nearest,shader->second.terrainDepthEligible,farthest,lod);
    }
    unsigned preparedPrimitives()const{return current?current->primitives:0;}
    void beginDraw(){current=nullptr;preparedSourceIdentity.reset();currentOverlay=false;lastDepthLower=0;lastDepthUpper=INFINITY;rejectedDetail=false;}
    void setMemoryPressure(bool on,NorthlightStreaming::CpuRetirement* retirement=nullptr,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){
        current=nullptr;clearModelOverlays();memoryPressure=on;
        using Clock=std::chrono::steady_clock;const bool timed=NorthlightRenderThreadProbe::profiling();
        auto started=timed?Clock::now():Clock::time_point{};
        auto phase=[&]{if(!timed)return 0.;const auto ended=Clock::now();const double ms=std::chrono::duration<double,std::milli>(ended-started).count();started=ended;return ms;};
        // All three pools are discarded in pressure mode; do not first evict
        // part of each pool just to reach a cap that its clear already satisfies.
        size_t deferred=0;if(on){deferred+=snapshots.clearIndexCache(retirement,batch);deferred+=rangeSnapshots.clearIndexCache(retirement,batch);deferred+=skinRangeSnapshots.clearIndexCache(retirement,batch);}
        const double sourcesMs=phase();
        snapshots.setSnapshotCacheLimit(on?6u<<20:24u<<20);rangeSnapshots.setSnapshotCacheLimit(on?1u<<20:4u<<20);skinRangeSnapshots.setSnapshotCacheLimit(on?1u<<20:4u<<20);
        const double capsMs=phase();
        // Pressure selects the fixed 32 MiB budget without reading OS values.
        MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;if(!on)GlobalMemoryStatusEx(&memory);refreshBudget(memory);
        const double geometryMs=phase();
        if(on){positionBounds.trim(keepTrackedPositions);boundsLRU.clear();bounds.clear();boundsBytes=0;poseEnvelopes.clear();if(NorthlightFrameParityClock::fixedProfileWork())beginPoseEnvelopeFrame();poseMetadata.clear();}
        const double boundsMs=phase();
        logf("DISPLACEMENT_MEMORY pressure=%u profiled=%u sourcesMs=%.3f capsMs=%.3f geometryMs=%.3f boundsMs=%.3f deferredMiB=%.3f batched=%u",unsigned(on),unsigned(timed),sourcesMs,capsMs,geometryMs,boundsMs,double(deferred)/(1u<<20),unsigned(batch!=nullptr));
    }
    void trimMemory(NorthlightStreaming::CpuRetirement* retirement=nullptr,NorthlightStreaming::CpuRetirementBatch* batch=nullptr){setMemoryPressure(memoryPressure,retirement,batch);}
    void reset(NorthlightStreaming::CpuRetirementBatch* batch=nullptr,bool preserveCaptureSources=false){singleRangeReuses=mirroredSnapshotReuses=paletteSkips=0;localPoseStats={};sharedPoseBudgetSkips=earlyPoseBudgetRejects=0;coarseShapeMisses=coarseLookupReuses=coarseLocalValid=coarseBudgetSkipped=coarseProgramSkipped=0;geometryAliases={};nextGeometryAlias=geometryAliasHits=0;setDistanceView(nullptr);modelRangeProof.clear();snapshots.clearIndexCache(nullptr,batch,preserveCaptureSources);rangeSnapshots.clearIndexCache(nullptr,batch,preserveCaptureSources);skinRangeSnapshots.clearIndexCache(nullptr,batch,preserveCaptureSources);positionBounds.clear();current=nullptr;clearModelOverlays();constantStamp={};rangeConstantStamp={};sourceLookup.clear();contentLookup.clear();materialLookup.clear();indexedEntries=true;entries.clear();boundsLRU.clear();bounds.clear();poseEnvelopes.clear();if(NorthlightFrameParityClock::fixedProfileWork())beginPoseEnvelopeFrame();poseMetadata.clear();poseBindings={};envelopeBudget.reset();envelopeBuildContinued=false;boundsBytes=resident=0;for(auto& t:textures){drop(t.gpu);drop(t.source);}textures.clear();declarations.clear();}
    void endFrame(){indexedSourceReuses=singleRangeReuses=mirroredSnapshotReuses=paletteSkips=0;localPoseStats={};screenProbes=screenShapes=screenPalettes=screenBounds=screenOmitted=0;sharedPoseBudgetSkips=earlyPoseBudgetRejects=0;setDistanceView(nullptr);modelRangeProof.beginFrame();current=nullptr;clearModelOverlays();if(variantSources)logf("MATERIAL_VARIANT_COLD frame=%u sources=%u cpuBuilt=%u gpuBuilt=%u readFailed=%u sourceBytes=%zu cpuMs=%.6f",frames,variantSources,variantCPU,variantGPU,variantReadFailed,variantBytes,variantMs);variantSources=variantCPU=variantGPU=variantReadFailed=0;variantBytes=0;variantMs=0;if(frames%60==0){MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;if(GlobalMemoryStatusEx(&memory))refreshBudget(memory);}buildsThisFrame=readsThisFrame=poseVerticesThisFrame=0;for(auto& vertices:poseKernelVertices)vertices=0;poseByteIndexVertices=0;beginPoseEnvelopeFrame();poseMetadata.beginFrame();envelopeBudget.reset();envelopeBuildContinued=false;snapshots.clearFrame();rangeSnapshots.clearFrame();skinRangeSnapshots.clearFrame();positionBounds.beginFrame();capturedBoundsHits=admissionSnapshotReuses=geometryAliasHits=constantBankTransfers=coarseShapeMisses=coarseLookupReuses=coarseLocalValid=coarseBudgetSkipped=coarseProgramSkipped=0;if((draws||snapshotRejected)&&frames%600==0){logf("DISPLACEMENT cached=%zu bytes=%zu builds=%llu hits=%llu draws=%llu triangles=%llu refused=%llu terrain=%u walls=%u grass=%u models=%u stateRejected=%u heightRejected=%u shaderRejected=%u snapshotRejected=%u meshRejected=%u budgetMiB=%zu",entries.size(),resident,(unsigned long long)builds,(unsigned long long)hits,(unsigned long long)draws,(unsigned long long)triangles,(unsigned long long)refused,domainDraws[0],domainDraws[1],domainDraws[2],domainDraws[3],stateRejected,heightRejected,shaderRejected,snapshotRejected,meshRejected,cacheBudget>>20);
        logf("DISPLACEMENT snapshots attempts=%llu up=%llu buffered=%llu unknown=%llu arguments=%llu declaration=%llu stream=%llu instancing=%llu indexBuffer=%llu indexRange=%llu vertexRange=%llu budget=%llu lock=%llu unlock=%llu",(unsigned long long)snapshotAttempts,(unsigned long long)snapshotUP,(unsigned long long)(snapshotAttempts-snapshotUP),(unsigned long long)snapshotReasons[0],(unsigned long long)snapshotReasons[1],(unsigned long long)snapshotReasons[2],(unsigned long long)snapshotReasons[3],(unsigned long long)snapshotReasons[4],(unsigned long long)snapshotReasons[5],(unsigned long long)snapshotReasons[6],(unsigned long long)snapshotReasons[7],(unsigned long long)snapshotReasons[8],(unsigned long long)snapshotReasons[9],(unsigned long long)snapshotReasons[10]);}++frames;}
    void registerVariant(IDirect3DVertexShader9* original,const DWORD* code,size_t count,bool skinned=false,bool wmo=false){
        auto old=shaders.find(original);if(old!=shaders.end()){drop(old->second.patched);drop(old->second.gpu);drop(old->second.source);shaders.erase(old);}Shader shader;
        // Preserve unsupported-program admission before spending pose budgets.
        // The retained source already owns its bytecode; device variants are
        // needed only after a draw passes its existing geometry distance proof.
        std::vector<uint32_t> validated;shader.pending=NorthlightDisplacementPatch::patch(reinterpret_cast<const uint32_t*>(code),count,validated,shader.binding,skinned);
        if(wmo){shader.pending=shader.pending&&NorthlightWmoVertexColor::analyse(reinterpret_cast<const uint32_t*>(code),count,shader.color);
            if(shader.pending){std::vector<uint32_t> preserved;shader.pending=NorthlightWmoVertexColor::patch(validated,shader.color,preserved);}}
        shader.source=original;shader.skinned=skinned;original->AddRef();shaders.emplace(original,shader);
    }
    void registerMaterial(IDirect3DVertexShader9* original,const DWORD* code,size_t count,unsigned domain){
        poseMetadata.invalidateShader(original);materials.erase(original);if(domain>4)return;Material m;const auto* words=reinterpret_cast<const uint32_t*>(code);
        if(!NorthlightActorDeformation::compile(words,count,m.view,false,(domain==1||domain==3)?1:2))return;
        m.envelopeSkin=NorthlightReplayBounds::SkinEnvelope::supports(m.view);
        if(m.envelopeSkin)m.coarseProgramBit=NorthlightReplayBounds::EnvelopeCache::coarseProgramBit(m.view);
        m.terrainDepthEligible=terrainDepthProgram(m.view)?1:wallDepthProgram(m.view)?2:0;m.skinned=m.view.skinned;m.rangeRegister=m.skinned?16:rangeInput(m.view);m.influences=m.skinned?1:0;
        if(domain==4)m.rangeKind=NorthlightModelNormalRange::classify(words,count,true,&m.view);
        unsigned provided=0;bool inputsValid=true;for(const auto& input:m.view.inputs)if(input.reg<16)provided|=1u<<input.reg;else{inputsValid=false;break;}
        m.clearPoseInputs=!inputsValid||NorthlightActorDeformation::clearVertexInputsMask(m.view,provided);
        for(const auto& input:m.view.inputs)if(input.usage==D3DDECLUSAGE_BLENDWEIGHT){unsigned channels=0;for(const auto& op:m.view.operations)for(const auto& source:op.source)if(NorthlightShadowShader::regType(source.token)==1&&NorthlightShadowShader::regIndex(source.token)==input.reg){unsigned mask=op.code==9?15:op.code==8?7:(op.destination>>16)&15;for(unsigned c=0;c<4;++c)if(mask&(1u<<c))channels=std::max(channels,1u+((source.token>>(16+2*c))&3));}m.influences=std::clamp(channels,1u,4u);}
        // Reflected UVs need not support height inference: an overlay reuses
        // the base mesh while retaining its own native shader and UVs.
        if(domain==4){registerVariant(original,code,count,m.skinned);modelPosition(shaders.at(original),m.view,m.influences);}
        if(!NorthlightActorDeformation::compile(words,count,m.uv,true))return;
        m.layered=NorthlightActorDeformation::compile(words,count,m.uv1,true,2,5,1)&&NorthlightActorDeformation::compile(words,count,m.blend,true,2,10,1,8);
        unsigned first=256,last=0;for(const auto* p:{&m.uv,&m.view,&m.uv1,&m.blend})for(const auto& op:p->operations)for(const auto& source:op.source){if(NorthlightShadowShader::regType(source.token)!=2)continue;unsigned i=NorthlightShadowShader::regIndex(source.token);bool defined=false;for(const auto& def:p->definitions)defined|=def.reg==i;if(!defined){first=std::min(first,i);last=std::max(last,i);}}
        if(first>last||last>=256)return;m.first=m.skinned?0:first;m.count=m.skinned?256:last-first+1;m.id=++materialClock;
        m.uvRegisters[0]=usedUVRegisters(m,false);m.uvRegisters[1]=usedUVRegisters(m,true);const bool skinned=m.skinned;materials.emplace(original,std::move(m));if(domain!=4)registerVariant(original,code,count,skinned,domain==2);
    }
    bool prepare(IDirect3DVertexShader9* original,unsigned domain,unsigned material,const Args& args,const Admission* captured=nullptr,CaptureSource* captureSource=nullptr,float requiredRange=INFINITY,const CaptureSource* admittedSource=nullptr,IDirect3DVertexShader9* replayVariant=nullptr,
                 const std::shared_ptr<const Mesh>* sourceHint=nullptr,const DeviceMirror* mirror=nullptr){
        // Optional full snapshot from this capture invocation's read-only range
        // preflight. The caller must not change streams or geometry in between.
        // Retain before clearing: admission and output may be the same handoff.
        std::shared_ptr<const Mesh> source;
        NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> decl;
        if(!args.vertices&&admittedSource&&admittedSource->mesh&&admittedSource->declaration){
            source=admittedSource->mesh;decl.p=admittedSource->declaration;decl->AddRef();
        }
        const auto admittedBank=admittedSource?admittedSource->bank:ConstantHandoff{};
        const bool missingCoarseShape=source&&admittedSource->missingCoarseShape==original;
        const bool admittedSingleRange=source&&admittedSource->unprovenSingleRange==original;
        if(captureSource)captureSource->clear();
        preparedSourceIdentity.reset();
        using P=NorthlightMaterialProfile;P::Scope timing(profile,P::Admission);
        current=nullptr;currentOverlay=false;preparedDraw=args.draw;lastDepthLower=0;lastDepthUpper=INFINITY;rejectedDetail=false;strength=domain==4?modelStrength:worldStrength;range=domain==4?modelRange:worldRange;detail=domain==4?modelDetail:domain==3?std::min(worldDetail,3u):worldDetail;auto shader=materials.find(original);auto patched=shaders.find(original);if(shader==materials.end()||strength<=0||domain>4||patched==shaders.end()||(!patched->second.pending&&!patched->second.patched)){++shaderRejected;return false;}
        Admission admission;if(!captured){d->GetRenderState(D3DRS_ZENABLE,&admission.z);d->GetRenderState(D3DRS_ZWRITEENABLE,&admission.write);d->GetRenderState(D3DRS_ALPHABLENDENABLE,&admission.blend);
            if(admission.blend&&admission.write){d->GetRenderState(D3DRS_ALPHATESTENABLE,&admission.alpha);d->GetRenderState(D3DRS_SRCBLEND,&admission.src);d->GetRenderState(D3DRS_DESTBLEND,&admission.dst);d->GetRenderState(D3DRS_ALPHAFUNC,&admission.func);}captured=&admission;}
        if(!captured->allows(domain,material)){++stateRejected;return false;}
        timing.next(P::Constants);
        if(!readConstants(shader->second.first,shader->second.count,shader->second.skinned,&admittedBank)||(!shader->second.skinned&&!viewRows(shader->second.view,constants)))return false;
        timing.next(P::Snapshot);
        if(!decl.p&&(FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p))return false;
        const D3DVERTEXELEMENT9* elements=nullptr;UINT count=0;if(!declarations.get(decl.p,elements,count)||count>MAXD3DDECLLENGTH)return false;
        if(source)++admissionSnapshotReuses;
        else if(!args.vertices&&sourceHint)reuseIndexedSource(snapshots,original,decl.p,args.draw,sourceHint,mirror,source);
        if(!source&&!args.vertices&&domain==4)readResidentM2(snapshots,original,decl.p,args.draw,mirror,source);
        if(!source){
            Mesh local;NorthlightDrawSnapshot::Diagnostics why;++snapshotAttempts;if(args.vertices)++snapshotUP;
            if(args.vertices){if(!snapshots.readUP(decl.p,args.draw,args.indices,args.format,args.vertices,args.stride,local,&why))return snapshotFailure(why);}
            else if(!snapshots.read(d,decl.p,args.draw,local,&why,false,&source))return snapshotFailure(why);
            if(!source)source=snapshots.retain(std::move(local));
        }
        if(captureSource){captureSource->mesh=source;captureSource->declaration=decl.p;decl->AddRef();publishConstants(*captureSource,constants,constantStamp);}
        timing.work(source->vertexCount,source->byteSize());timing.next(P::BoundsPose);
        const auto publishPose=[&](const NorthlightReplayBounds::Bounds& view){
            if(captureSource&&source.get()==captureSource->mesh.get()&&view.valid&&trustedConstants&&constantFirst<=2&&constantFirst+constantCount>=6&&
               shader->second.rangeKind==NorthlightModelNormalRange::Envelope){
                NorthlightConstantEpoch::Stamp currentStamp;currentStamp.requestHeld=true;
                if(constantReader&&constantReader(constantContext,currentStamp)&&NorthlightConstantEpoch::exact(constantStamp,currentStamp)){
                    captureSource->pose.publish(view,constants,currentStamp,source.get(),original,decl.p);
                }
            }
        };

        // The same audited clip.w proof as normal capture. Beyond every
        // consumer's range, no pose envelope or material preparation is needed.
        // Unknown/mixed programs and exhausted proof budgets keep the old path.
        const auto rangeKind=shader->second.rangeKind;
        const bool tryRange=domain==4&&requiredRange>0&&requiredRange<=48.f&&modelRange<=48.f&&
            (rangeKind==NorthlightModelNormalRange::Rigid||rangeKind==NorthlightModelNormalRange::Single)&&d->GetNPatchMode()==0;
        // The optional proof already declined this immutable source and
        // declaration. A changed or uncertified palette must run it again.
        const bool reuseRange=tryRange&&rangeKind==NorthlightModelNormalRange::Single&&admittedSingleRange&&
            constants==admittedBank.bank&&NorthlightConstantEpoch::sameWords(admittedBank,constantStamp)&&
            heldConstantMatch&&heldConstantMatch(constantContext,constantStamp);
        singleRangeReuses+=reuseRange;
        if(tryRange&&!reuseRange&&modelRangeProof.outside(source,elements,count,constants,rangeKind)){
            if(captureSource&&trustedConstants){NorthlightConstantEpoch::Stamp current;current.requestHeld=true;
                if(constantReader&&constantReader(constantContext,current)&&NorthlightConstantEpoch::exact(constantStamp,current))
                    captureSource->pose.publishFar(current,source.get(),original,decl.p);}
            lastDepthLower=48.01f;rejectedDetail=true;++distanceRejected;return false;
        }
        // Palette translation is only a scheduling hint, never a range proof.
        coarseLookupReuses+=missingCoarseShape;
        // This late probe reads only the shared cache. No section of this
        // program can supply it before the first shared envelope is published.
        if(domain==4&&shader->second.envelopeSkin&&!missingCoarseShape&&
           poseEnvelopes.mayHaveCoarseSource(shader->second.coarseProgramBit)&&
           poseEnvelopes.canCoarse()&&std::fabs(constants[4*31+11])>2*range&&d->GetNPatchMode()==0){
            const auto prepared=poseMetadata.find(original,decl.p);
            NorthlightReplayBounds::Bounds coarse;const float origin[3]={};
            if(prepared&&poseEnvelopes.coarsePrepared(*prepared,source,constants,materialView.inverse(),range,coarse)&&
               NorthlightReplayBounds::outsideSphere(coarse,origin,range)){
                const auto view=materialView.inView(coarse);publishPose(view);
                lastDepthUpper=NorthlightMaterialViewBounds::farthest(view);
                lastDepthLower=NorthlightMaterialViewBounds::nearest(view);
                poseEnvelopes.coarseCulled();rejectedDetail=true;++distanceRejected;return false;
            }
        }
        // Cached geometry may retain an older, byte-identical buffer revision.
        // Overlays must match the source of this frame's successful base draw.
        if(domain==4)preparedSourceIdentity=source->sourceIdentity;
        const bool exactSkin=shader->second.skinned&&shader->second.envelopeSkin;
        // The range proofs and the current-draw snapshot handoff are complete.
        // With the shared pose budget exhausted, this model can only reach the
        // vertex fallback. Avoid aliasing and geometry-cache probes if even
        // that fallback must refuse the section. R0 also charges the first
        // local build. A cached skin from another program cannot match its
        // id. Keep existing local skins, uncharged builds and the first
        // request that advances pending shared builds eligible.
        const bool canUseLocal=exactSkin&&(shader->second.view.kernel.skin||shader->second.localSkinBuilt);
        if(domain==4&&shader->second.skinned&&modelPoseOverBudget(source->vertexCount,canUseLocal)){
            ++sharedPoseBudgetSkips;++earlyPoseBudgetRejects;
            ++poseBudgetRejected;if(profile)profile->count(P::PoseBudget);
            return false;
        }
        // Without a replay identity, geometrySource would only retain and
        // release the very same owner for each x86 draw.
        if(!args.vertices&&(sizeof(void*)!=4||source->replayIdentity))
            source=geometrySource(source,decl.p,shader->second.id,domain);
        const bool equivalent=args.vertices||(domain==1&&material==2);const uint64_t fingerprint=equivalent?sourceFingerprint(*source):0;
        // UP snapshots have fresh identities even when every byte is unchanged.
        // Reuse the proven source before rebuilding its bounds or skin envelope.
        if(args.vertices){auto* e=firstCandidate(source,fingerprint,true,[&](const Entry& e){return e.sourceDecl==decl.p&&e.program==shader->second.id&&e.domain==domain&&sameSource(e,source,true);});if(e)source=e->source;}
        // A cold model cannot use a pose once both build slots are spent. Keep
        // every possible cache hit on the normal current-pose/material checks.
        if(domain==4&&shader->second.skinned&&buildsThisFrame>=2&&!firstCandidate(source,fingerprint,equivalent,[&](const Entry& e){
            return e.sourceDecl==decl.p&&e.program==shader->second.id&&e.domain==domain&&sameSource(e,source,equivalent);})){
            ++refused;return false;}
        if(domain==1&&material!=2)candidates(source,fingerprint,equivalent,[&](Entry& e){if(e.sourceDecl==decl.p&&e.domain==domain&&sameSource(e,source,equivalent))e.baseFrame=0;});
        // Reject whole draws outside the sphere before decoding textures or subdividing.
        const auto position=std::find_if(elements,elements+count,[](const D3DVERTEXELEMENT9& e){return e.Stream==0&&e.Usage==0&&e.UsageIndex==0;});
        if(position==elements+count||position->Type!=D3DDECLTYPE_FLOAT3)return false;
        float low[3],high[3];NorthlightReplayBounds::Bounds poseBounds,poseViewBounds;
        const bool distant=shader->second.skinned&&distantPoseBounds(shader->second.view,source,elements,count,low,high,original,decl.p,&poseBounds,true,&poseViewBounds);
        // Reuse only the already computed outward envelope and the original raw
        // source. No additional evaluation, scan, admission or cache entry.
        if(poseBounds.valid)publishPose(poseViewBounds);
        if(distant){rejectedDetail=true;++distanceRejected;return false;}
        // Skinning without an audited envelope uses posed vertices below, never object-space
        // bounds. Building/scanning/retaining those before a budget refusal was
        // unbounded work with no consumer, especially when the source churned.
        // Both body scratch-register layouts use the same evaluator in both caches.
        // Reuse this draw's current-palette result instead of building/evaluating it twice.
        // A current envelope performs no vertex scan. Only the fallback below
        // charges the bounded scan allowance; draw order must not evict a warm pose.
        const bool reusePose=exactSkin&&poseBounds.valid;
        const bool needsBounds=!shader->second.skinned||(exactSkin&&!reusePose);
        auto foundBounds=needsBounds?cachedBounds(source):bounds.end();
        if(needsBounds&&foundBounds==bounds.end()){
            // R0 body shaders need the same envelope in both budget paths;
            // switching to vertex bounds changes relief with draw order.
            // Their first source scan retains the existing vertex allowance.
            if(exactSkin&&!shader->second.view.kernel.skin&&!chargePoseVertices(source->vertexCount))return false;
            Bounds b;
            if(exactSkin){
                b.skin=LocalSkin::build(shader->second.view,*source,elements,count,shader->second.id,decl.p);
                shader->second.localSkinBuilt|=bool(b.skin);
            }
            // A complete skin already validated POSITION0. The fallback still
            // rejects malformed positions before retaining a cold section.
            if(!b.skin&&!resolveObjectBounds(b,*source,position->Offset))return false;
            foundBounds=retainBounds(source,std::move(b));
        }else if(!shader->second.skinned&&!resolveObjectBounds(foundBounds->second,*source,position->Offset))return false;
        NorthlightReplayBounds::Bounds skinBounds;
        const auto exactEnvelope=[&]{
            if(reusePose){skinBounds=poseBounds;return true;}
            if(!exactSkin)return false;
            auto& local=foundBounds->second.skin;
            if(!local||!local->matches(shader->second.id,decl.p))return false;
            P::Scope envelope(profile,P::PoseLocal);
            return local->evaluate(shader->second.view,constants,materialView,skinBounds,poseViewBounds,localPoseStats);
        };
        if(exactEnvelope()){
            if(!reusePose)touchBounds(foundBounds->second);
            std::copy_n(skinBounds.low,3,low);
            std::copy_n(skinBounds.high,3,high);
            // Reuse the audited, outward-rounded skin envelope for normal capture.
            const auto& view=poseViewBounds;
            // A near legacy result cannot reject normal range; leave its existing capture path alone.
            if(!reusePose&&(view.low[2]>48.f||view.high[2]<-48.f))publishPose(view);
            if(!reusePose)lastDepthUpper=NorthlightMaterialViewBounds::farthest(view);
            lastDepthLower=NorthlightMaterialViewBounds::nearest(view);}
        else if(shader->second.skinned){P::Scope pose(profile,P::PoseFallback);if(!chargePoseVertices(source->vertexCount))return false;poseFallbackVertices+=source->vertexCount;if(profile)profile->count(P::PoseVertices,source->vertexCount);pose.work(source->vertexCount);for(unsigned k=0;k<3;++k){low[k]=FLT_MAX;high[k]=-FLT_MAX;}
            const auto prepared=poseBindings.acquire(shader->second.view,*source,elements,count);if(!prepared)return false;
            if(shader->second.view.kernel.singleSkin()){if(!NorthlightActorDeformation::singleSkinBoundsPrepared<true>(shader->second.view,*source,*prepared,constants,low,high,materialView.known()?materialView.inverse():nullptr))return false;}
            else {const bool clearInputs=shader->second.clearPoseInputs;
            const bool byteIndices=NorthlightActorDeformation::weightedByteIndices(shader->second.view,*prepared,constants);
            for(unsigned i=0;i<source->vertexCount;++i){NorthlightActorDeformation::Four input[16],view;if(clearInputs)std::fill(std::begin(input),std::end(input),NorthlightActorDeformation::Four{});
                for(const auto& b:prepared->bindings){const auto& s=source->streams[b.element.Stream];if(!NorthlightActorDeformation::decodeElement(s.bytes.data()+size_t(i)*s.stride+b.element.Offset,b.element.Type,input[b.input.reg]))return false;}
                if(byteIndices?!(shader->second.view.kernel.evaluator==NorthlightActorDeformation::Kernel::Weighted?
                    NorthlightActorDeformation::evaluateSkin<false,false,true>(shader->second.view,input,constants,view):
                    NorthlightActorDeformation::evaluateSkin<false,true,true>(shader->second.view,input,constants,view)):
                    !NorthlightActorDeformation::evaluateFast(shader->second.view,input,constants,view))return false;
                for(unsigned k=0;k<3;++k){const float coordinate=view[0]*materialView.inverse()[k]+view[1]*materialView.inverse()[4+k]+view[2]*materialView.inverse()[8+k];if(!std::isfinite(coordinate))return false;low[k]=std::min(low[k],coordinate);high[k]=std::max(high[k],coordinate);}}
            if(byteIndices)poseByteIndexVertices+=source->vertexCount;}
            using K=NorthlightActorDeformation::Kernel;const auto& kernel=shader->second.view.kernel;
            poseKernelVertices[kernel.singleSkin()||kernel.evaluator==K::SingleWorldFirst||kernel.evaluator==K::SingleWorldIndexFirst?1:
                kernel.commutedSkin()||kernel.evaluator==K::WeightedR0Commuted||kernel.evaluator==K::WeightedWorldCommuted?2:
                kernel.skin||kernel.evaluator==K::WeightedR0||kernel.evaluator==K::WeightedWorld?3:0]+=source->vertexCount;
        }else{touchBounds(foundBounds->second);const auto& b=foundBounds->second.object;
            nearestViewDepth(shader->second.view,shader->second.rangeRegister==17?rangeInput(shader->second.view):shader->second.rangeRegister,b.low,b.high,constants,lastDepthLower,shader->second.terrainDepthEligible);
            for(unsigned r=0;r<3;++r){low[r]=high[r]=controls[r][3];for(unsigned k=0;k<3;++k){const float a=controls[r][k]*b.low[k],z=controls[r][k]*b.high[k];low[r]+=std::min(a,z);high[r]+=std::max(a,z);}}}
        float closestSquared=0;for(unsigned r=0;r<3;++r){float v=low[r]>0?low[r]:high[r]<0?high[r]:0;closestSquared+=v*v;}
        if(closestSquared>=range*range){rejectedDetail=true;++distanceRejected;return false;}
        if(NorthlightMaterialViewBounds::belowDisplacementSize(double(high[0])-low[0],double(high[1])-low[1],double(high[2])-low[2])){
            rejectedDetail=true;return false;
        }
        if(shader->second.skinned){const float a=range*range,b=a*.5625f;controls[0][0]=strength*std::clamp((a-closestSquared)/(a-b),0.f,1.f);controls[0][1]=controls[0][2]=controls[0][3]=0;}
        if(!ensureVariant(patched->second)){++shaderRejected;return false;}
        // Native colour and private material depth must use the same relief.
        // Complex WMO programs can fit the CPU-offset variant while their
        // capture variant exceeds SM3's GPU-height budget. Build cached CPU
        // offsets in that case instead of silently replaying a flat surface.
        bool gpuVariant=patched->second.gpu!=nullptr;
        if(replayVariant){auto replay=shaders.find(replayVariant);
            if(replay==shaders.end()||!ensureVariant(replay->second)){++shaderRejected;return false;}
            gpuVariant=gpuVariant&&replay->second.gpu;
        }
        timing.next(P::HeightRead);
        NorthlightDrawSnapshot::Ref<IDirect3DBaseTexture9> tex,tex1;if(FAILED(d->GetTexture(0,tex.out()))||!tex.p||tex->GetType()!=D3DRTYPE_TEXTURE)return false;
        if(domain==2&&material==6&&(FAILED(d->GetTexture(1,tex1.out()))||!tex1.p||tex1->GetType()!=D3DRTYPE_TEXTURE||!shader->second.layered))return false;
        DWORD u=0,v=0;d->GetSamplerState(0,D3DSAMP_ADDRESSU,&u);d->GetSamplerState(0,D3DSAMP_ADDRESSV,&v);if((u!=D3DTADDRESS_WRAP&&u!=D3DTADDRESS_CLAMP)||(v!=D3DTADDRESS_WRAP&&v!=D3DTADDRESS_CLAMP))return false;
        const auto revision=NorthlightMaterialHeight::version(static_cast<IDirect3DTexture9*>(tex.p)),revision1=tex1.p?NorthlightMaterialHeight::version(static_cast<IDirect3DTexture9*>(tex1.p)):0;
        const unsigned address=u|(v<<8);uvKey(shader->second,constants,domain==2&&material==6,uvScratch);
        Entry* overlay=domain==1&&material==2?findOverlay(source,fingerprint,decl.p):nullptr;
        // The fingerprint selects material candidates. A camera-dependent
        // subdivision must also cover the current eye, including on VB reuse.
        Entry* previous=nullptr;
        Entry* hit=domain==1&&material==2?nullptr:firstMaterial(materialFingerprint(equivalent?fingerprint:retainedFingerprint(source),shader->second.id,detail,address,domain,material,tex.p,tex1.p,revision,revision1,uvScratch),[&](Entry& e){if(e.sourceDecl!=decl.p||e.domain!=domain)return false;
            const bool compatible=(!e.height||gpuVariant)&&e.program==shader->second.id&&e.detail==detail&&e.address==address&&e.material==material&&e.texture==tex.p&&e.texture1==tex1.p&&e.uvConstants==uvScratch&&e.heightVersion==revision&&e.heightVersion1==revision1&&sameSource(e,source,equivalent);
            if(!compatible)return false;
            if(e.focus.matches(controls))return true;
            if(!previous||e.used>previous->used)previous=&e;
            return false;
        });
        if(!hit&&previous){
            // Do not flash back to a flat wall when this frame's two builds are spent.
            if(buildsThisFrame>=2)hit=previous;
            else previous->used=0;
        }
        if(hit){current=hit;userDraw=args.vertices!=nullptr;indexedUserDraw=userDraw&&args.draw.indexed;hit->used=++clock;hit->baseFrame=uint64_t(frames)+1;++hits;if(profile)profile->count(P::GeometryHit);return true;}
        if(overlay){current=overlay;userDraw=args.vertices!=nullptr;indexedUserDraw=userDraw&&args.draw.indexed;overlay->used=++clock;++hits;if(profile)profile->count(P::GeometryHit);return true;}
        if((domain==1&&material==2)||buildsThisFrame>=2){++refused;return false;}
        // Preserve existing entries and the distance proof, but do not decode
        // height/UV data for a mesh the existing build limit always rejects.
        if(source->primitiveCount>8192){++primitiveRejected;return false;}
        const bool layoutFree=std::none_of(elements,elements+count,[](const D3DVERTEXELEMENT9& e){return e.Usage==D3DDECLUSAGE_TEXCOORD&&e.UsageIndex==6;});
        const auto& stream=source->streams[0];
        const bool wantGPUHeight=!tex1.p&&gpuVariant&&stream.stride<=232&&count+2<=MAXD3DDECLLENGTH&&layoutFree;
        const auto* firstHeight=height(static_cast<IDirect3DTexture9*>(tex.p),domain==4,!wantGPUHeight);if(!firstHeight){++heightRejected;return false;}Height retainedFirst;const Height* second=nullptr;
        if(tex1.p){retainedFirst=*firstHeight;firstHeight=&retainedFirst;second=height(static_cast<IDirect3DTexture9*>(tex1.p));if(!second)return false;}
        timing.next(P::UV);
        std::vector<std::array<float,2>> uv,uv1;std::vector<float> weights;
        if(!NorthlightActorDeformation::textureUVs(shader->second.uv,*source,elements,count,constants,uv))return false;
        if(second){if(!NorthlightActorDeformation::textureUVs(shader->second.uv1,*source,elements,count,constants,uv1))return false;
            weights.resize(source->vertexCount);for(unsigned i=0;i<source->vertexCount;++i){NorthlightActorDeformation::Four inputs[16],value;if(!NorthlightActorDeformation::sampledVertexInputsAt(shader->second.blend,*source,elements,count,i,inputs,true)||!NorthlightActorDeformation::evaluateFast(shader->second.blend,inputs,constants,value))return false;if(!std::isfinite(value[3]))return false;weights[i]=value[3];}}
        const unsigned factorLimit=domain==4?1u<<detail:domain==3?16u:128u;
        unsigned factor=NorthlightDisplacementGeometry::textureFactor(*source,uv,*firstHeight,detail,factorLimit);
        if(second)factor=std::max(factor,NorthlightDisplacementGeometry::textureFactor(*source,uv1,*second,detail,factorLimit));
        IDirect3DTexture9* gpuHeight=nullptr;
        if(wantGPUHeight)gpuHeight=heightTexture(static_cast<IDirect3DTexture9*>(tex.p),domain==4);
        if(wantGPUHeight&&!gpuHeight){firstHeight=height(static_cast<IDirect3DTexture9*>(tex.p),domain==4,true);if(!firstHeight){++heightRejected;return false;}}
        const Height& first=*firstHeight;
        timing.next(P::GeometryPrepare);
        const auto* color=domain==2?&patched->second.color:nullptr;
        // GPU-height geometry is independent of the height pixels. Skinned
        // relief additionally depends on their exact peak; UV/factor/layout
        // remain complete keys. Reuse the existing immutable VB/IB, not a CPU copy.
        auto entry=std::make_unique<Entry>();
        const float heightPeak=gpuHeight&&shader->second.skinned?first.peak():0;
        Entry* shared=gpuHeight?subdivisionCandidate(source,fingerprint,equivalent,decl.p,shader->second.id,domain,detail,address,uvScratch,factor,heightPeak):nullptr;
        if(shared){
            entry->focus=shared->focus;
            shareSubdivision(*entry,*shared);
            entry->geometryBytes=shared->geometryBytes;entry->bytes=entry->geometryBytes+size_t(first.width)*first.height*sizeof(float);
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;
            if(!GlobalMemoryStatusEx(&memory)||memory.ullAvailVirtual<entry->bytes+source->byteSize()+(160u<<20)){++refused;return false;}
            refreshBudget(memory);if(entry->bytes+source->byteSize()>cacheBudget){++refused;return false;}
            makeRoom(source,entry->bytes,entry->vb,entry->geometryBytes);++subdivisionReuses;
        }else{
            const bool preferMidpoints=domain!=4&&detail>1&&factor==2;
            ++buildsThisFrame;
            Mesh output;
            {
                P::Scope subdivide(profile,P::Subdivide);
                if(domain==2&&!second&&factor>2&&size_t(source->primitiveCount)*factor*factor>32768)
                    entry->focus.locate(controls);
                if(!NorthlightDisplacementGeometry::build(*source,elements,count,uv,first,factor,domain==1,u==D3DTADDRESS_CLAMP,v==D3DTADDRESS_CLAMP,output,second,second?&uv1:nullptr,second?&weights:nullptr,shader->second.influences,gpuHeight!=nullptr,color,preferMidpoints,geometryJobs,&entry->focus,detail)){++meshRejected;return false;}
                subdivide.work(output.primitiveCount,output.byteSize());
            }
            if(profile)profile->count(P::GeometryBuilt);
            if(builds<8){float peak=0;for(unsigned i=0;i<output.vertexCount;++i){float delta[3];std::memcpy(delta,output.streams[0].bytes.data()+size_t(i)*output.streams[0].stride+stream.stride,12);peak=std::max(peak,std::sqrt(delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2])*strength);}logf("DISPLACEMENT build domain=%u vertices=%u triangles=%u maxOffset=%.5f VScontrol=%u",domain,output.vertexCount,output.primitiveCount,peak,shaders.find(original)->second.binding.constant);}
            const auto indexBytes=NorthlightDisplacementGeometry::indexElementBytes(output);
            entry->geometryBytes=output.byteSize()-output.indices.size()*(sizeof(uint32_t)-indexBytes);entry->bytes=entry->geometryBytes+(gpuHeight?size_t(first.width)*first.height*sizeof(float):0);
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof memory;if(!GlobalMemoryStatusEx(&memory)||memory.ullAvailVirtual<entry->bytes+source->byteSize()+(160u<<20)){++refused;return false;}
            refreshBudget(memory);if(entry->bytes+source->byteSize()>cacheBudget){++refused;return false;}
            makeRoom(source,entry->bytes);
            timing.next(P::GeometryUpload);
            const auto vbBytes=UINT(output.streams[0].bytes.size()),ibBytes=UINT(output.indices.size()*indexBytes);void* data=nullptr;
            if(FAILED(d->CreateVertexBuffer(vbBytes,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&entry->vb,nullptr))||FAILED(entry->vb->Lock(0,vbBytes,&data,NorthlightUpload::FreshBufferLock)))return false;std::memcpy(data,output.streams[0].bytes.data(),vbBytes);if(FAILED(entry->vb->Unlock()))return false;
            timing.work(0,vbBytes);
            if(FAILED(d->CreateIndexBuffer(ibBytes,D3DUSAGE_WRITEONLY,indexBytes==sizeof(uint16_t)?D3DFMT_INDEX16:D3DFMT_INDEX32,D3DPOOL_DEFAULT,&entry->ib,nullptr))||FAILED(entry->ib->Lock(0,ibBytes,&data,NorthlightUpload::FreshBufferLock)))return false;NorthlightDisplacementGeometry::copyIndices(output,data);if(FAILED(entry->ib->Unlock()))return false;
            timing.work(output.primitiveCount,ibBytes);
            D3DVERTEXELEMENT9 outputElements[MAXD3DDECLLENGTH+1];std::copy(elements,elements+count,outputElements);
            outputElements[count-1]={0,WORD(stream.stride),D3DDECLTYPE_FLOAT3,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,7};unsigned end=count;
            if(gpuHeight)outputElements[end++]={0,WORD(stream.stride+12),D3DDECLTYPE_FLOAT2,D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,6};
            if(color){const unsigned offset=stream.stride+(gpuHeight?20:12);
                for(unsigned i=0;i<color->attributes();++i)outputElements[end++]={0,WORD(offset+color->offset(i)),BYTE(i+1==color->attributes()?D3DDECLTYPE_FLOAT3:color->type(i%color->count)),D3DDECLMETHOD_DEFAULT,D3DDECLUSAGE_TEXCOORD,BYTE(color->semantic[i])};}
            outputElements[end]=D3DDECL_END();if(FAILED(d->CreateVertexDeclaration(outputElements,&entry->decl)))return false;
            if(color){entry->colorCount=color->count;entry->colorSemantics=color->semantic;for(unsigned i=0;i<color->count;++i)entry->colorUsages[i]=color->color.inputs[i].usage;}
            entry->vertices=output.vertexCount;entry->primitives=output.primitiveCount;entry->stride=output.streams[0].stride;
        }
        entry->subdivisionFactor=factor;entry->heightPeak=heightPeak;
        entry->height=gpuHeight;if(gpuHeight)gpuHeight->AddRef();
        entry->source=source;entry->sourceDecl=decl.p;entry->sourceDecl->AddRef();entry->texture=static_cast<IDirect3DTexture9*>(tex.p);entry->texture->AddRef();entry->texture1=static_cast<IDirect3DTexture9*>(tex1.p);if(entry->texture1)entry->texture1->AddRef();entry->detail=detail;entry->program=shader->second.id;entry->domain=domain;entry->material=material;entry->uvConstants=uvScratch;entry->address=address;entry->heightVersion=revision;entry->heightVersion1=revision1;entry->used=++clock;entry->baseFrame=uint64_t(frames)+1;current=entry.get();userDraw=args.vertices!=nullptr;indexedUserDraw=userDraw&&args.draw.indexed;retain(std::move(entry));if(!shared)++builds;return true;
    }
    static bool sameOverlayRange(const NorthlightDrawSnapshot::Draw& a,const NorthlightDrawSnapshot::Draw& b){
        return a.primitives==b.primitives&&a.start==b.start&&a.vertices==b.vertices&&
               a.minimum==b.minimum&&a.base==b.base&&a.topology==b.topology;
    }
    // A synchronized overlay requires the same indexed range. A possible
    // match still needs the original program, source and pose checks.
    bool possibleOverlay(const NorthlightDrawSnapshot::Draw& draw)const{
        return std::any_of(modelOverlays.rbegin(),modelOverlays.rend(),
            [&](const auto& item){return sameOverlayRange(item->draw,draw);});
    }
    bool prepareModelOverlay(IDirect3DVertexShader9* original,const Args& args){
        if(modelOverlays.empty()||args.vertices||!args.draw.indexed||args.draw.topology!=D3DPT_TRIANGLELIST)return false;
        auto shader=shaders.find(original);if(shader==shaders.end()||shader->second.modelPosition.empty())return false;
        DWORD z=0,write=0,blend=0;
        // Blend factors change colour, not the surface an attached effect follows.
        if(FAILED(d->GetRenderState(D3DRS_ZENABLE,&z))||FAILED(d->GetRenderState(D3DRS_ZWRITEENABLE,&write))||FAILED(d->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))||!z||write||!blend)return false;
        const auto matches=[&](const std::unique_ptr<ModelOverlay>& item){
            return sameOverlayRange(item->draw,args.draw)&&item->position==shader->second.modelPosition;
        };
        const auto first=std::find_if(modelOverlays.rbegin(),modelOverlays.rend(),matches);
        if(first==modelOverlays.rend()){++modelOverlayPreflightRejected;return false;}
        NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> decl;if(FAILED(d->GetVertexDeclaration(decl.out()))||!decl.p)return false;
        Mesh local;std::shared_ptr<const Mesh> source;if(!snapshots.read(d,decl.p,args.draw,local,nullptr,false,&source)||!source||!source->sourceIdentity)return false;
        float bank[256*4];bool bankRead=false;
        for(auto it=first;it!=modelOverlays.rend();++it){auto& candidate=**it;
            if(!matches(*it)||candidate.mesh->sourceDecl!=decl.p||!NorthlightSourceIdentity::same(candidate.sourceIdentity,source->sourceIdentity))continue;
            if(!bankRead){++modelOverlayPoseReads;if(FAILED(d->GetVertexShaderConstantF(0,bank,256)))return false;bankRead=true;}
            bool samePose=true;for(unsigned row=0;row<256;++row)if(candidate.rows[row]&&std::memcmp(candidate.bank+row*4,bank+row*4,4*sizeof(float))){samePose=false;break;}if(!samePose)continue;
            current=candidate.mesh.get();currentOverlay=true;userDraw=indexedUserDraw=false;std::memcpy(controls,candidate.controls,sizeof controls);++modelOverlayMatched;return true;
        }return false;
    }
    bool preparedModelOverlay()const{return current&&currentOverlay;}
    const NorthlightNativeDisplacement* activeNativeDisplacement=nullptr;
    const NorthlightNativeDisplacement* nativeDisplacement()const{return activeNativeDisplacement;}
    template<class Draw,class Submit> HRESULT drawBound(Draw original,bool native,Submit submit){
        if(!current)return original();
        NorthlightDrawSnapshot::Ref<IDirect3DVertexShader9> vs;if(FAILED(d->GetVertexShader(vs.out()))||!vs.p)return original();auto shader=shaders.find(vs.p);
        // World terrain-coverage variants keep the native input layout but are
        // created by a separate subsystem. Patch each live variant once.
        if(shader==shaders.end()&&shaders.size()<4096){UINT bytes=0;if(SUCCEEDED(vs->GetFunction(nullptr,&bytes))&&bytes&&bytes<=65536*4){std::vector<DWORD> words(bytes/4);if(SUCCEEDED(vs->GetFunction(words.data(),&bytes))){bool relative=false;for(auto word:words)if((word&0x80002000u)==0x80002000u&&NorthlightShadowShader::regType(word)==2)relative=true;registerVariant(vs.p,words.data(),words.size(),relative,current->domain==2);}}shader=shaders.find(vs.p);}
        if(shader==shaders.end()||!ensureVariant(shader->second))return original();
        if(current->domain==2){const auto& color=shader->second.color;
            if(!color.count||color.count!=current->colorCount||color.semantic!=current->colorSemantics)return original();
            for(unsigned i=0;i<color.count;++i)if(color.color.inputs[i].usage!=current->colorUsages[i])return original();}
        const bool gpu=current->height&&shader->second.gpu;if(current->height&&!gpu)return original();
        const auto& binding=gpu?shader->second.gpuBinding:shader->second.binding;
        if(gpu){const unsigned midpoint=binding.count==2?1:4;std::fill(controls[midpoint],controls[midpoint]+4,0.f);controls[midpoint][0]=.5f;}
        HRESULT hr=D3D_OK;bool bound=false;
        {
        struct State {IDirect3DDevice9* d;NorthlightDrawSnapshot::Ref<IDirect3DVertexBuffer9> vb;NorthlightDrawSnapshot::Ref<IDirect3DIndexBuffer9> ib;NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> decl;UINT offset=0,stride=0,constant=0,constantCount=4;float values[20];bool changed=false;IDirect3DVertexShader9* vs;
            NorthlightDrawSnapshot::Ref<IDirect3DBaseTexture9> texture;DWORD stage=0;DWORD samplers[6]={};bool textureChanged=false;unsigned samplerChanges=0;
            static constexpr D3DSAMPLERSTATETYPE key(unsigned i){return i==0?D3DSAMP_MINFILTER:i==1?D3DSAMP_MAGFILTER:i==2?D3DSAMP_MIPFILTER:i==3?D3DSAMP_ADDRESSU:i==4?D3DSAMP_ADDRESSV:D3DSAMP_SRGBTEXTURE;}
            ~State(){if(textureChanged){d->SetTexture(stage,texture.p);for(unsigned i=0;i<6;++i)if(samplerChanges&(1u<<i))d->SetSamplerState(stage,key(i),samplers[i]);}if(changed){d->SetStreamSource(0,vb.p,offset,stride);d->SetIndices(ib.p);d->SetVertexDeclaration(decl.p);d->SetVertexShader(vs);d->SetVertexShaderConstantF(constant,values,constantCount);}}} saved{d,{}, {}, {},0,0,binding.constant,binding.count,{},false,vs.p,{},0,{},false};
        if(FAILED(d->GetStreamSource(0,saved.vb.out(),&saved.offset,&saved.stride))||FAILED(d->GetIndices(saved.ib.out()))||FAILED(d->GetVertexDeclaration(saved.decl.out()))||FAILED(d->GetVertexShaderConstantF(saved.constant,saved.values,saved.constantCount)))return original();
        bool gpuReady=true;
        if(gpu){saved.stage=D3DVERTEXTEXTURESAMPLER0+binding.sampler;if(FAILED(d->GetTexture(saved.stage,saved.texture.out())))return original();
            for(unsigned i=0;i<6;++i)if(FAILED(d->GetSamplerState(saved.stage,State::key(i),&saved.samplers[i])))return original();
            saved.textureChanged=true;const DWORD values[]={D3DTEXF_LINEAR,D3DTEXF_LINEAR,D3DTEXF_NONE,current->address&255,(current->address>>8)&255,FALSE};
            gpuReady=SUCCEEDED(d->SetTexture(saved.stage,current->height));for(unsigned i=0;i<6&&gpuReady;++i)if(values[i]!=saved.samplers[i]){
                saved.samplerChanges|=1u<<i;gpuReady=SUCCEEDED(d->SetSamplerState(saved.stage,State::key(i),values[i]));}}
        saved.changed=true;
        bound=gpuReady&&SUCCEEDED(d->SetStreamSource(0,current->vb,0,current->stride))&&SUCCEEDED(d->SetIndices(current->ib))&&SUCCEEDED(d->SetVertexDeclaration(current->decl))&&SUCCEEDED(d->SetVertexShader(gpu?shader->second.gpu:shader->second.patched))&&SUCCEEDED(d->SetVertexShaderConstantF(saved.constant,controls[0],saved.constantCount));
        if(bound){NorthlightNativeDisplacement descriptor{shader->second.skinned?vs.p:nullptr,gpu?shader->second.gpu:shader->second.patched,binding.constant,binding.count,binding.sampler,gpu};
            struct NativeScope {const NorthlightNativeDisplacement*& slot;const NorthlightNativeDisplacement* previous;~NativeScope(){slot=previous;}} scope{activeNativeDisplacement,activeNativeDisplacement};activeNativeDisplacement=&descriptor;
            hr=submit(current->vertices,current->primitives,vs.p);if(SUCCEEDED(hr)){++draws;if(gpu)++gpuDraws;++domainDraws[current->domain-1];triangles+=current->primitives;if(native&&currentOverlay)++modelOverlayDrawn;if(native&&!currentOverlay&&current->domain==4)rememberModelOverlay(shader->second);}}
        }
        if(!bound)return original();
        if(native&&userDraw){d->SetStreamSource(0,nullptr,0,0);if(indexedUserDraw)d->SetIndices(nullptr);}
        return hr;
    }
    template<class Draw> HRESULT draw(Draw original,bool native=false){return drawBound(original,native,[&](unsigned vertices,unsigned primitives,IDirect3DVertexShader9*){return d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,vertices,0,primitives);});}
    template<class Submit> bool deferModelOverlay(Submit submit){
        if(!preparedModelOverlay())return false;
        bool accepted=false;
        drawBound([]{return D3D_OK;},false,[&](unsigned vertices,unsigned primitives,IDirect3DVertexShader9*){
            // drawBound holds the exact binding until submit returns.
            accepted=submit(vertices,primitives,current->height,activeNativeDisplacement->sampler);
            return D3D_OK;
        });
        if(accepted)++modelOverlayDeferred;
        return accepted;
    }
};
