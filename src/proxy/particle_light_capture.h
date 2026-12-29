#pragma once
#include <type_traits>
#include "shader_lookup_table.h"
#include "particle_light_proof.h"
#include "particle_draw_state.h"
#include "particle_texture_stats.h"
#include "particle_uploads.h"
#include "particle_lights.h"
#include "emission_catalog.h"
#include "replay_copies.h"
#include "spell_layer.h"
#include <unordered_map>

// No texture/buffer Lock is allowed here. Upload-cache misses stay dark.
namespace NorthlightParticleCapture {
// Highest ALPHAREF accepted with a GREATER/GREATEREQUAL alpha test (the game uses 1).
inline constexpr DWORD MaxAlphaRef=8;
using Four=NorthlightActorDeformation::Four;
struct Prepared {
    std::array<NorthlightParticleLights::Cluster,4> clusters{};unsigned count=0;
    float camera[3]{};
    bool sky=false;
    void add(const NorthlightParticleLights::Sample& sample){
        for(unsigned i=0;i<count;++i)if(NorthlightParticleLights::same(clusters[i].sample,sample)){NorthlightParticleLights::add(clusters[i],sample);return;}
        if(count<clusters.size())clusters[count++]={sample,1};
        else{unsigned worst=0;for(unsigned i=1;i<count;++i)if(
            NorthlightEquipmentLights::distance2(clusters[i].sample.position,camera)>NorthlightEquipmentLights::distance2(clusters[worst].sample.position,camera))worst=i;
            if(NorthlightEquipmentLights::distance2(sample.position,camera)<NorthlightEquipmentLights::distance2(clusters[worst].sample.position,camera))clusters[worst]={sample,1};}
    }
};
class Capture {
    struct Vertex {NorthlightActorDeformation::Program position;NorthlightParticleLightProof::Vertex material;bool valid=false;std::uint64_t used=0;};
    NorthlightShaderLookup::Table<IDirect3DVertexShader9*,unsigned> families_;
    std::unordered_map<IDirect3DVertexShader9*,Vertex> vertices_;
    std::unordered_map<IDirect3DPixelShader9*,NorthlightParticleLightProof::Pixel> pixels_;
    std::uint64_t clock_=0;
    using RenderStates=bool(*)(void*,const D3DRENDERSTATETYPE*,unsigned,DWORD*);
    using SamplerStates=bool(*)(void*,DWORD,unsigned,DWORD*);
    void* stateContext_=nullptr;
    RenderStates renderStates_=nullptr;
    SamplerStates samplerStates_=nullptr;
    static bool readBuffer(const void* key,std::uint64_t offset,unsigned size,void* out,bool& missingBuffer){
        if(offset>UINT32_MAX-size)return false;
        bool uploadPresent=false,replayCopyPresent=false;
        if(NorthlightParticleUploads::cache().read(key,offset,size,out,&uploadPresent))return true;
        if(NorthlightReplayCopies::copy(key,UINT(offset),size,out,&replayCopyPresent))return true;
        missingBuffer=!uploadPresent&&!replayCopyPresent;
        return false;
    }
    Vertex* vertex(IDirect3DVertexShader9* shader){
        auto family=families_.find(shader);if(family==families_.end()||!family->second)return nullptr;
        auto found=vertices_.find(shader);if(found!=vertices_.end()){found->second.used=++clock_;return found->second.valid?&found->second:nullptr;}
        if(vertices_.size()>=64){auto old=std::min_element(vertices_.begin(),vertices_.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});vertices_.erase(old);}
        Vertex v;v.used=++clock_;UINT size=0;
        if(SUCCEEDED(shader->GetFunction(nullptr,&size))&&size>=8&&size<=262144&&size%4==0){
            std::vector<std::uint32_t> code(size/4);
            if(SUCCEEDED(shader->GetFunction(code.data(),&size)))
                v.valid=NorthlightActorDeformation::compile(code.data(),code.size(),v.position,false,2)&&
                    NorthlightParticleLightProof::compileVertex(code.data(),code.size(),family->second,v.material);
        }
        auto result=vertices_.emplace(shader,std::move(v));return result.first->second.valid?&result.first->second:nullptr;
    }
public:
    NorthlightEmission::Catalog catalog;
    bool usePlan=false,auditPlan=false,rotatePlan=false;
    bool indexed=false;
    unsigned planned=0,checked=0,errors=0;
    void configureMaterial(const char* setting){
        rotatePlan=setting&&!std::strcmp(setting,"rotate");
        auditPlan=setting&&!std::strcmp(setting,"audit");
        usePlan=auditPlan||(setting&&!std::strcmp(setting,"1"));
    }
    void setStateSource(void* context,RenderStates render,SamplerStates sampler){
        stateContext_=context;renderStates_=render;samplerStates_=sampler;
    }
    unsigned emission(const NorthlightParticleTextures::View& image)const{
        // The NLE1 loader rejects every larger image. Skip both binary
        // searches when neither form of the hash can identify this mip.
        if((usePlan||indexed)&&!NorthlightEmission::Catalog::validSize(image.width,image.height))return 0;
        if(indexed)return catalog.lookup(image.uploadHash,image.width,image.height,image.format)|
                          catalog.lookup(image.rgbaHash,image.width,image.height,0);
        return catalog.identify(image.uploadHash,image.width,image.height,image.format)|
            catalog.identify(image.rgbaHash,image.width,image.height,0);
    }
    bool known(IDirect3DVertexShader9* shader)const{return families_.count(shader)!=0;}
    template<class Mirror> bool route(Mirror& mirror,unsigned* classifications=nullptr)const{
        using Shaders=NorthlightParticleDraw::State::Shaders;
        auto& state=mirror.particleDraw;
        if(!mirror.active()||state.writes||mirror.targetWrites)return true;
        if(state.rejectedBlend)return false;
        if(state.shaders==Shaders::Dirty){
            const bool vs=mirror.vertexShaderKnown,ps=mirror.pixelShaderKnown;
            auto* vertex=mirror.vertexShader;auto* pixel=mirror.pixelShader;
            const auto found=ps&&pixel?pixels_.find(pixel):pixels_.end();
            const bool reject=(vs&&vertex&&!known(vertex))||
                (ps&&pixel&&found==pixels_.end())||(vs&&ps&&bool(vertex)!=bool(pixel));
            state.shaders=reject?Shaders::Reject:Shaders::Inspect;
            state.samplers=0;
            if(!reject&&vs&&ps){
                if(!pixel)state.samplers=1; // Fixed function samples stage zero.
                else{
                    const auto& material=found->second;
                    state.samplers=1u<<material.sampler;
                    if(material.samples==2)state.samplers|=1u<<material.secondSampler;
                }
            }
            if(classifications)++*classifications;
        }
        return state.shaders!=Shaders::Reject;
    }
    // Reject only when every sampled mip and its binding are already proven.
    template<class Mirror> bool mayEmit(const Mirror& mirror,unsigned emissionMask)const{
        using Shaders=NorthlightParticleDraw::State::Shaders;
        const auto& state=mirror.particleDraw;
        if(!mirror.active()||state.writes||mirror.targetWrites||state.shaders!=Shaders::Inspect||!state.samplers)return true;
        for(unsigned stage=0,samplers=state.samplers;samplers;++stage,samplers>>=1){
            if(!(samplers&1))continue;
            NorthlightParticleTextures::View image;
            if(!mirror.textureKnown[stage]||!NorthlightParticleTextures::cache().decodedView(mirror.textures[stage],image)||
               (emission(image)&emissionMask))return true;
        }
        return false;
    }
    void registerVertex(IDirect3DVertexShader9* shader,unsigned family){
        vertices_.erase(shader);
        if(family==1||family==2||family==3)families_[shader]=family;else families_.erase(shader);
    }
    void registerPixel(IDirect3DPixelShader9* shader,const DWORD* words,std::size_t count){
        NorthlightParticleLightProof::Pixel pixel;
        if(NorthlightParticleLightProof::compilePixel(reinterpret_cast<const std::uint32_t*>(words),count,pixel))pixels_[shader]=pixel;
        else pixels_.erase(shader);
    }
    static bool fixedModulate(IDirect3DDevice9* device){
        DWORD lit=1,specular=1,vertexBlend=1,indexBlend=1,coord=1,transform=1,next=0;
        if(FAILED(device->GetRenderState(D3DRS_LIGHTING,&lit))||lit||
           FAILED(device->GetRenderState(D3DRS_SPECULARENABLE,&specular))||specular||
           FAILED(device->GetRenderState(D3DRS_VERTEXBLEND,&vertexBlend))||vertexBlend!=D3DVBF_DISABLE||
           FAILED(device->GetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,&indexBlend))||indexBlend||
           FAILED(device->GetTextureStageState(0,D3DTSS_TEXCOORDINDEX,&coord))||coord||
           FAILED(device->GetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,&transform))||transform!=D3DTTFF_DISABLE||
           FAILED(device->GetTextureStageState(1,D3DTSS_COLOROP,&next))||next!=D3DTOP_DISABLE)return false;
        for(bool alphaStage:{false,true}){
            DWORD op=0,a=0,b=0;
            if(FAILED(device->GetTextureStageState(0,alphaStage?D3DTSS_ALPHAOP:D3DTSS_COLOROP,&op))||op!=D3DTOP_MODULATE||
               FAILED(device->GetTextureStageState(0,alphaStage?D3DTSS_ALPHAARG1:D3DTSS_COLORARG1,&a))||
               FAILED(device->GetTextureStageState(0,alphaStage?D3DTSS_ALPHAARG2:D3DTSS_COLORARG2,&b))||
               !((a==D3DTA_TEXTURE&&b==D3DTA_DIFFUSE)||(b==D3DTA_TEXTURE&&a==D3DTA_DIFFUSE)))return false;
        }
        return true;
    }
    // A positive RGB sampler identity is independent of CPU particle tracking
    // budgets. A spare alpha mask or an uncached texture cannot prove emission.
    template<class Device> bool glow(Device* device,IDirect3DPixelShader9* shader)const{
        if(!catalog.size())return false;
        const auto found=pixels_.find(shader);
        if(shader&&found==pixels_.end())return false;
        const unsigned sampler=shader?found->second.sampler:0;
        IDirect3DBaseTexture9* texture=nullptr;
        bool borrowed=false;
        if constexpr(!std::is_same_v<Device,IDirect3DDevice9>)borrowed=device->peekTexture(sampler,texture);
        if(!borrowed&&(FAILED(device->GetTexture(sampler,&texture))||!texture))return false;
        NorthlightParticleTextures::View image;
        const auto kind=NorthlightParticleTextures::cache().lookup(texture,image)?emission(image):0;
        if(!borrowed)texture->Release();
        return (kind&NorthlightEmission::Glow)&&!(kind&NorthlightEmission::SkyLightning);
    }
    bool fixedGlow(IDirect3DDevice9* device)const{
        D3DMATRIX projection{};
        DWORD fog=1,srgb=1;
        return glow(device,nullptr)&&fixedModulate(device)&&
            SUCCEEDED(device->GetRenderState(D3DRS_FOGENABLE,&fog))&&!fog&&
            SUCCEEDED(device->GetSamplerState(0,D3DSAMP_SRGBTEXTURE,&srgb))&&!srgb&&
            SUCCEEDED(device->GetTransform(D3DTS_PROJECTION,&projection))&&
            std::abs(projection._34)>.001f&&std::abs(projection._44)<.001f;
    }
    Prepared prepare(IDirect3DDevice9* device,IDirect3DVertexShader9* vs,IDirect3DPixelShader9* ps,
                     const NorthlightSpellLayer::DrawArgs& args,const float* inverseView,const float* camera,
                     const float* projection,NorthlightParticleLights::Frame& frame,bool sky=false){
        using namespace NorthlightSpellLayer;Prepared result;std::memcpy(result.camera,camera,12);result.sky=sky;
        const bool fixed=!vs&&!ps;
        if((!fixed&&(!vs||!ps||!families_.count(vs)))||!NorthlightParticleDraw::supported(args.prim,args.primCount))return result;
        enum RenderSlot {Blend,Source,Destination,Operation,Alpha,AlphaFunction,AlphaReference,ColorMask,DepthEnabled,RenderCount};
        constexpr D3DRENDERSTATETYPE renderKeys[RenderCount]={D3DRS_ALPHABLENDENABLE,D3DRS_SRCBLEND,D3DRS_DESTBLEND,D3DRS_BLENDOP,
            D3DRS_ALPHATESTENABLE,D3DRS_ALPHAFUNC,D3DRS_ALPHAREF,D3DRS_COLORWRITEENABLE,D3DRS_ZENABLE};
        const bool mirroredDevice=device==stateContext_;
        DWORD renderValues[RenderCount];
        const bool knownRender=mirroredDevice&&renderStates_&&renderStates_(stateContext_,renderKeys,RenderCount,renderValues);
        const auto renderState=[&](RenderSlot slot,DWORD& value){
            if(knownRender){value=renderValues[slot];return true;}
            return SUCCEEDED(device->GetRenderState(renderKeys[slot],&value));
        };
        DWORD blend=0,src=0,dst=0,op=0,alpha=0,mask=0,z=0;
        if(!renderState(Blend,blend)||!blend||!renderState(Source,src)||!NorthlightParticleDraw::sourceBlend(src)||
           !renderState(Destination,dst)||!NorthlightParticleDraw::destinationBlend(dst))return result;
        const bool particle=fixed||families_.at(vs)!=3;
        using F=NorthlightParticleLights::Frame;
        if(!renderState(Operation,op)||op!=D3DBLENDOP_ADD){frame.refuse(F::BlendOp);return result;}
        // The game keeps its alpha test on for additive particles (ALPHAREF 1,
        // GREATEREQUAL: only alpha 0 is dropped). A low reference is applied to
        // every sample below, the same test the draw itself makes.
        DWORD alphaFunc=D3DCMP_ALWAYS,alphaRef=0;
        if(!renderState(Alpha,alpha)||(alpha&&(!renderState(AlphaFunction,alphaFunc)||!renderState(AlphaReference,alphaRef)||
           (alphaFunc!=D3DCMP_GREATER&&alphaFunc!=D3DCMP_GREATEREQUAL&&alphaFunc!=D3DCMP_ALWAYS)||alphaRef>MaxAlphaRef))){frame.refuse(F::AlphaTest);return result;}
        if(!alpha)alphaFunc=D3DCMP_ALWAYS;
        if(!renderState(ColorMask,mask)||(mask&7)!=7){frame.refuse(F::ColorWrite);return result;}
        if(!renderState(DepthEnabled,z)||(!z&&!sky)){frame.refuse(F::Depth);return result;}
        auto pixel=pixels_.find(ps);Vertex* program=!fixed&&pixel!=pixels_.end()?vertex(vs):nullptr;
        if(!fixed&&(pixel==pixels_.end()||!program)){++frame.shaderMiss;return result;}
        NorthlightParticleLightProof::Pixel material=fixed?NorthlightParticleLightProof::Pixel{1,1,0,true,false,true}:pixel->second;
        float fixedMatrix[16]{},fixedProjection[16]{};
        if(fixed){
            if(!fixedModulate(device)){++frame.shaderMiss;return result;}
            D3DMATRIX world{},view{},proj{};
            if(FAILED(device->GetTransform(D3DTS_WORLD,&world))||FAILED(device->GetTransform(D3DTS_VIEW,&view))||FAILED(device->GetTransform(D3DTS_PROJECTION,&proj))){frame.refuse(F::Projection);return result;}
            for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j){
                float identity=0;for(unsigned k=0;k<4;++k){fixedMatrix[i*4+j]+=world.m[i][k]*view.m[k][j];identity+=view.m[i][k]*inverseView[k*4+j];}
                if(!std::isfinite(identity)||std::fabs(identity-float(i==j))>.01f){frame.refuse(F::Projection);return result;}
                fixedProjection[j*4+i]=proj.m[i][j];
            }
        }
        std::array<NorthlightDrawSnapshot::Ref<IDirect3DBaseTexture9>,2> textures;
        NorthlightParticleTextures::View images[2];unsigned sourceKind=0;
        for(unsigned i=0;i<material.samples;++i){auto& texture=textures[i];auto& image=images[i];
            if(FAILED(device->GetTexture(i?material.secondSampler:material.sampler,texture.out()))||!texture.p){++frame.textureMiss;return result;}
            if(!NorthlightParticleTextures::cache().lookup(texture.p,image)){++frame.textureMiss;if(!frame.wantsTextureMiss(texture.p))return result;
                NorthlightParticleLights::Frame::TextureMiss miss;miss.key=texture.p;miss.seen=NorthlightParticleTextures::cache().lastMiss();miss.type=texture.p->GetType();
                if(miss.type==D3DRTYPE_TEXTURE){D3DSURFACE_DESC d{};auto* t=static_cast<IDirect3DTexture9*>(texture.p);miss.levels=t->GetLevelCount();
                    if(SUCCEEDED(t->GetLevelDesc(0,&d))){miss.width=d.Width;miss.height=d.Height;miss.format=unsigned(d.Format);miss.pool=unsigned(d.Pool);miss.usage=unsigned(d.Usage);}}
                frame.missTexture(miss);return result;}
            sourceKind|=emission(image);
        }
        if(sky&&!(sourceKind&NorthlightEmission::SkyLightning))return result;
        if(dst!=D3DBLEND_ONE&&(!sourceKind||src!=D3DBLEND_SRCALPHA))return result;
        const bool potentialFlash=sky||(sourceKind&NorthlightEmission::Lightning);
        bool flash=sky;
        if(potentialFlash&&!frame.takeFlashProbe())return result;
        if(!potentialFlash){
            if(!frame.takeProbe())return result;
            if(frame.drawBudgetSpent(particle)){++frame.dropped;return result;}
        }
        DWORD srgb[2]{},au[2]{},av[2]{},mag[2]{},min[2]{};
        float constants[1024];
        const float* q=constants+8;
        const auto samplingState=[&]{
            constexpr unsigned samplerMask=(1u<<(D3DSAMP_SRGBTEXTURE-1))|(1u<<(D3DSAMP_ADDRESSU-1))|
                (1u<<(D3DSAMP_ADDRESSV-1))|(1u<<(D3DSAMP_MAGFILTER-1))|(1u<<(D3DSAMP_MINFILTER-1));
            for(unsigned i=0;i<material.samples;++i){const unsigned sampler=i?material.secondSampler:material.sampler;
                DWORD values[D3DSAMP_DMAPOFFSET];
                if(mirroredDevice&&samplerStates_&&samplerStates_(stateContext_,sampler,samplerMask,values)){
                    srgb[i]=values[D3DSAMP_SRGBTEXTURE-1];au[i]=values[D3DSAMP_ADDRESSU-1];av[i]=values[D3DSAMP_ADDRESSV-1];
                    mag[i]=values[D3DSAMP_MAGFILTER-1];min[i]=values[D3DSAMP_MINFILTER-1];
                    continue;
                }
                if(FAILED(device->GetSamplerState(sampler,D3DSAMP_SRGBTEXTURE,srgb+i))||
                   FAILED(device->GetSamplerState(sampler,D3DSAMP_ADDRESSU,au+i))||
                   FAILED(device->GetSamplerState(sampler,D3DSAMP_ADDRESSV,av+i))||
                   FAILED(device->GetSamplerState(sampler,D3DSAMP_MAGFILTER,mag+i))||
                   FAILED(device->GetSamplerState(sampler,D3DSAMP_MINFILTER,min+i))){frame.refuse(F::Sampler);return false;}
            }
            if(fixed)std::memcpy(constants+8,fixedProjection,64);
            else if(FAILED(device->GetVertexShaderConstantF(0,constants,256))){frame.refuse(F::Projection);return false;}
            for(unsigned i=0;i<16;++i)if(!std::isfinite(q[i])){frame.refuse(F::Projection);return false;}
            if(std::fabs(q[0]-projection[0])>.005f||std::fabs(q[5]-projection[1])>.005f||
               std::fabs(q[14]-projection[2])>.005f||std::fabs(q[15])>.001f){frame.refuse(F::Projection);return false;}
            return true;
        };
        NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> declaration;
        D3DVERTEXELEMENT9 elements[65];UINT elementCount=65;
        if(FAILED(device->GetVertexDeclaration(declaration.out()))||!declaration.p||
           FAILED(declaration.p->GetDeclaration(elements,&elementCount))||elementCount>65){++frame.geometryMiss;return result;}
        struct Binding{unsigned reg;D3DVERTEXELEMENT9 element;};
        std::array<Binding,16> bindings{};unsigned bindingCount=0;bool bound[16]{};
        const auto bind=[&](const NorthlightActorDeformation::Program& p){
            for(auto input:p.inputs){
                if(input.reg>=16)return false;
                if(bound[input.reg]){
                    for(unsigned i=0;i<bindingCount;++i)if(bindings[i].reg==input.reg&&
                        (bindings[i].element.Usage!=input.usage||bindings[i].element.UsageIndex!=input.index))return false;
                    continue;
                }
                const D3DVERTEXELEMENT9* selected=nullptr;
                for(unsigned i=0;i<elementCount&&elements[i].Stream!=0xff;++i)if(elements[i].Usage==input.usage&&elements[i].UsageIndex==input.index){
                    if(selected)return false;selected=&elements[i];
                }
                if(!selected||selected->Stream>=4||selected->Method!=D3DDECLMETHOD_DEFAULT)return false;
                bindings[bindingCount++]={input.reg,*selected};bound[input.reg]=true;
            }return true;
        };
        if(fixed){
            const unsigned usages[3]={D3DDECLUSAGE_POSITION,D3DDECLUSAGE_COLOR,D3DDECLUSAGE_TEXCOORD};
            for(unsigned reg=0;reg<3;++reg){const D3DVERTEXELEMENT9* found=nullptr;
                for(unsigned i=0;i<elementCount&&elements[i].Stream!=0xff;++i)if(elements[i].Usage==usages[reg]&&!elements[i].UsageIndex){if(found){++frame.geometryMiss;return result;}found=elements+i;}
                if(!found||found->Stream>=4||found->Method!=D3DDECLMETHOD_DEFAULT||
                   found->Type!=(reg==0?D3DDECLTYPE_FLOAT3:reg==1?D3DDECLTYPE_D3DCOLOR:D3DDECLTYPE_FLOAT2)){++frame.geometryMiss;return result;}
                bindings[bindingCount++]={reg,*found};
            }
        }else if(!bind(program->position)||!bind(program->material.color)||!bind(program->material.uv)||
            ((material.uv==1||(material.samples==2&&material.secondUv==1))&&(!program->material.hasUv1||!bind(program->material.uv1)))){++frame.geometryMiss;return result;}
        const bool up=args.type==DrawType::PrimitiveUP||args.type==DrawType::IndexedUP;
        const bool indexed=args.type==DrawType::Indexed||args.type==DrawType::IndexedUP;
        std::array<NorthlightDrawSnapshot::Ref<IDirect3DVertexBuffer9>,4> streams;
        unsigned offsets[4]{},strides[4]{};
        for(unsigned i=0;i<bindingCount;++i){
            const auto& e=bindings[i].element;const unsigned s=e.Stream;
            if(up){if(s||!args.vertexData||!args.stride||args.stride>256){++frame.geometryMiss;return result;}strides[0]=args.stride;}
            else if(!streams[s].p){
                UINT frequency=0;if(FAILED(device->GetStreamSource(s,streams[s].out(),offsets+s,strides+s))||!streams[s].p||
                    !strides[s]||strides[s]>256||FAILED(device->GetStreamSourceFreq(s,&frequency))||frequency!=1){++frame.geometryMiss;return result;}
            }
            const unsigned bytes=NorthlightDrawSnapshot::declarationBytes(e.Type);
            if(!bytes||unsigned(e.Offset)+bytes>strides[s]){++frame.geometryMiss;return result;}
        }
        NorthlightDrawSnapshot::Ref<IDirect3DIndexBuffer9> indices;
        D3DFORMAT indexFormat=args.indexFormat;
        if(indexed&&!up){D3DINDEXBUFFER_DESC description{};
            if(FAILED(device->GetIndices(indices.out()))||!indices.p||FAILED(indices.p->GetDesc(&description))){++frame.geometryMiss;return result;}
            indexFormat=description.Format;
        }
        const unsigned indexSize=indexFormat==D3DFMT_INDEX16?2:indexFormat==D3DFMT_INDEX32?4:0;
        if(indexed&&(!indexSize||(up&&!args.indexData))){++frame.geometryMiss;return result;}
        NorthlightParticleLights::Draw draw{indexed,up?0:args.baseVertex,args.minIndex,args.numVertices,up?0:args.first};
        struct Point {Four position,color;float uv[2],uv1[2];};
        // Strips, fans and indexed triangles share vertices. The captured
        // streams, palette and declaration stay fixed throughout this draw.
        struct VertexSample {std::uint64_t index;Point point;};
        VertexSample vertexSamples[8];unsigned sampledVertices=0;
        // Required streams stay fixed while sampling this draw on the replay
        // thread. Only a missing buffer can end the search for a usable range.
        bool missingBuffer=false,samplingReady=false,samplingFailed=false;
        const auto load=[&](std::uint64_t relative,Point& point){
            std::uint32_t index=0;
            if(indexed){
                const std::uint64_t at=(std::uint64_t(up?0:args.first)+relative)*indexSize;
                unsigned char bytes[4];
                if(at+indexSize>UINT32_MAX)return false;
                if(up)std::memcpy(bytes,static_cast<const unsigned char*>(args.indexData)+std::size_t(at),indexSize);
                else if(!readBuffer(indices.p,at,indexSize,bytes,missingBuffer)){++frame.bufferMiss;return false;}
                if(indexSize==2){std::uint16_t small;std::memcpy(&small,bytes,2);index=small;}else std::memcpy(&index,bytes,4);
            }
            std::uint64_t vertexIndex=0;if(!draw.vertex(relative,index,vertexIndex))return false;
            const unsigned slot=unsigned(vertexIndex)&7;
            auto& sample=vertexSamples[slot];
            if((sampledVertices&(1u<<slot))&&sample.index==vertexIndex){std::memcpy(&point,&sample.point,sizeof point);return true;}
            Four inputs[16]{};std::array<std::array<unsigned char,256>,4> data;bool read[4]{};
            for(unsigned i=0;i<bindingCount;++i){const auto& b=bindings[i];const unsigned s=b.element.Stream;
                if(!read[s]){
                    const std::uint64_t at=std::uint64_t(offsets[s])+vertexIndex*strides[s];
                    if(at+strides[s]>UINT32_MAX)return false;
                    if(up)std::memcpy(data[s].data(),static_cast<const unsigned char*>(args.vertexData)+std::size_t(at),strides[s]);
                    else if(!readBuffer(streams[s].p,at,strides[s],data[s].data(),missingBuffer)){++frame.bufferMiss;return false;}
                    read[s]=true;
                }
                if(!NorthlightActorDeformation::decodeElement(data[s].data()+b.element.Offset,b.element.Type,inputs[b.reg]))return false;
            }
            // The draw needs sampler and shader state only once it has a vertex to evaluate.
            if(!samplingReady){
                if(!samplingState()){samplingFailed=true;return false;}
                samplingReady=true;
            }
            if(fixed){
                point.position={};for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)point.position[j]+=inputs[0][k]*fixedMatrix[k*4+j];
                point.color=inputs[1];point.uv[0]=inputs[2][0];point.uv[1]=inputs[2][1];
            }else{
                if(!NorthlightActorDeformation::evaluateFast<true>(program->position,inputs,constants,point.position))return false;
                const auto& shader=program->material;
                const bool second=material.uv==1||(material.samples==2&&material.secondUv==1);
                if(usePlan&&!errors&&!second&&shader.plan.uvInput>=0){
                    ++planned;
                    const bool ok=NorthlightParticleLightProof::evaluatePlanned(shader,inputs,constants,point.color,point.uv);
                    if(auditPlan){
                        Four color;float uv[2];++checked;
                        const bool reference=NorthlightParticleLightProof::evaluateVertex(shader,inputs,constants,color,uv);
                        if(reference!=ok||std::memcmp(&color,&point.color,sizeof color)||std::memcmp(uv,point.uv,sizeof uv)){
                            ++errors;point.color=color;std::memcpy(point.uv,uv,sizeof uv);
                        }
                        if(!reference)return false;
                    }else if(!ok)return false;
                }else if(!NorthlightParticleLightProof::evaluateVertex(shader,inputs,constants,point.color,point.uv,second?point.uv1:nullptr))return false;
            }
            sample.index=vertexIndex;std::memcpy(&sample.point,&point,sizeof point);sampledVertices|=1u<<slot;
            return true;
        };
        const unsigned samples=std::min(args.primCount,NorthlightParticleLights::TrianglesPerDraw);
        const auto& bary=NorthlightParticleLights::EmissionTriangleWeights;
        std::array<Point,3*NorthlightParticleLights::TrianglesPerDraw> boltPoints;
        std::array<bool,NorthlightParticleLights::TrianglesPerDraw> boltLoaded{};
        float flashLo[3]={INFINITY,INFINITY,INFINITY},flashHi[3]={-INFINITY,-INFINITY,-INFINITY};
        if(potentialFlash){
            for(unsigned sample=0;sample<samples&&!missingBuffer&&!samplingFailed;++sample){
                std::uint64_t refs[3];if(!NorthlightParticleLights::triangleIndices(unsigned(args.prim),std::uint64_t(sample)*args.primCount/samples,refs))continue;
                auto* points=boltPoints.data()+sample*3;
                if(!load(refs[0],points[0])||!load(refs[1],points[1])||!load(refs[2],points[2]))continue;
                boltLoaded[sample]=true;
                for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){float world=inverseView[12+j];
                    for(unsigned k=0;k<3;++k)world+=points[i].position[k]*inverseView[k*4+j];
                    if(!std::isfinite(world))return Prepared{};
                    flashLo[j]=std::min(flashLo[j],world);flashHi[j]=std::max(flashHi[j],world);
                }
            }
            if(samplingFailed)return result;
            float extent2=0;for(unsigned j=0;j<3;++j)extent2+=(flashHi[j]-flashLo[j])*(flashHi[j]-flashLo[j]);
            flash=sky||(std::isfinite(extent2)&&extent2>=32.f*32.f);
            if(!flash&&!frame.takeProbe())return result;
        }
        // Place the draw by its first loadable triangle before it takes a sampling slot:
        // beyond the lights' reach, or with no loadable bytes, it can add no light.
        bool placed=false;unsigned placedSample=samples;Point probe[3];
        for(unsigned sample=0;sample<samples&&!placed&&!samplingFailed&&(potentialFlash||!missingBuffer);++sample){
            std::uint64_t references[3];if(!NorthlightParticleLights::triangleIndices(unsigned(args.prim),std::uint64_t(sample)*args.primCount/samples,references))continue;
            Point points[3];
            if(potentialFlash){if(!boltLoaded[sample])continue;std::copy_n(boltPoints.data()+sample*3,3,points);}
            else if(!load(references[0],points[0])||!load(references[1],points[1])||!load(references[2],points[2]))continue;
            float world[3];for(unsigned j=0;j<3;++j){world[j]=inverseView[12+j];for(unsigned k=0;k<3;++k)world[j]+=(points[0].position[k]+points[1].position[k]+points[2].position[k])/3*inverseView[k*4+j];}
            const float distanceLimit=flash?1248.f:NorthlightParticleLights::MaxDistance;
            if(!sky&&!(NorthlightEquipmentLights::distance2(world,camera)<=distanceLimit*distanceLimit)){++frame.distant;return result;}
            // No draw or upload occurs inside prepare(). Keep this exact probe's
            // already evaluated vertices for its subsequent sampling iteration.
            std::copy(points,points+3,probe);placedSample=sample;placed=true;
        }
        if(!placed||!frame.takeDraw(particle,flash))return result;
        for(unsigned sample=0;sample<samples;++sample){
            std::uint64_t references[3];if(!NorthlightParticleLights::triangleIndices(unsigned(args.prim),std::uint64_t(sample)*args.primCount/samples,references))continue;
            Point points[3];
            if(sample==placedSample)std::copy(probe,probe+3,points);
            else if(!load(references[0],points[0])||!load(references[1],points[1])||!load(references[2],points[2]))continue;
            if(flash)for(const auto& point:points)for(unsigned j=0;j<3;++j){
                float world=inverseView[12+j];for(unsigned k=0;k<3;++k)world+=point.position[k]*inverseView[k*4+j];
                if(!std::isfinite(world))return Prepared{};
                flashLo[j]=std::min(flashLo[j],world);flashHi[j]=std::max(flashHi[j],world);
            }
            ++frame.triangles;Four center{};for(unsigned j=0;j<4;++j)center[j]=(points[0].position[j]+points[1].position[j]+points[2].position[j])/3;
            float clip[4]{};for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)clip[j]+=q[j*4+k]*center[k];
            // Preserve samples for the final cluster/track: an offscreen or
            // behind-eye centroid can still illuminate visible receivers.
            bool finiteClip=true;for(float v:clip)finiteClip&=std::isfinite(v);if(!finiteClip)continue;
            NorthlightParticleLights::Sample value;
            if(flash)value.flashRadius=1200.f;
            for(unsigned j=0;j<3;++j){value.position[j]=inverseView[12+j];for(unsigned k=0;k<3;++k)value.position[j]+=center[k]*inverseView[k*4+j];}
            bool finite=true;for(float p:value.position)finite&=std::isfinite(p);if(!finite)continue;
            bool known=true;
            for(const auto& weights:bary){
                Four colour{},texel[2]{},emitted{};float uv[2][2]{};
                for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j)colour[j]+=weights[i]*points[i].color[j];
                for(unsigned t=0;t<material.samples;++t){
                    const unsigned coord=t?material.secondUv:material.uv;
                    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<2;++j)uv[t][j]+=weights[i]*(coord?points[i].uv1[j]:points[i].uv[j]);
                    if(!images[t].sample(uv[t][0],uv[t][1],srgb[t]!=0,au[t],av[t],texel[t].data(),mag[t]!=D3DTEXF_POINT||min[t]!=D3DTEXF_POINT)){known=false;break;}
                }
                if(!known||!NorthlightParticleLightProof::shade(material,colour,texel[0],nullptr,emitted,material.samples==2?texel+1:nullptr)){known=false;break;}
                const float alphaOut=std::clamp(emitted[3],0.f,1.f)*255;
                if(alphaFunc==D3DCMP_GREATER?!(alphaOut>float(alphaRef)):alphaFunc==D3DCMP_GREATEREQUAL&&!(alphaOut>=float(alphaRef)))continue; // the draw's own alpha test drops it
                const float alphaGain=src==D3DBLEND_SRCALPHA?std::clamp(emitted[3],0.f,1.f):1.f;
                for(unsigned j=0;j<3;++j)value.rgb[j]+=std::max(0.f,emitted[j])*alphaGain*.25f;
            }
            if(known&&NorthlightParticleLights::peak(value.rgb)>=(sky?.000012f:.003f))result.add(value);
        }
        if(flash){
            float extent2=0;for(unsigned k=0;k<3;++k)extent2+=(flashHi[k]-flashLo[k])*(flashHi[k]-flashLo[k]);
            const float radius=std::clamp(4.f*std::sqrt(extent2),128.f,1200.f);
            for(unsigned i=0;i<result.count;++i)result.clusters[i].sample.flashRadius=radius;
        }
        if(flash&&!result.count)--frame.flashDraws; // invisible scheduled bolts cannot displace the visible flash
        return result;
    }
    static void submit(const Prepared& prepared,bool accepted,bool deferred,NorthlightParticleLights::Frame& frame){
        if(!accepted||!prepared.count)return;
        ++frame.accepted;if(deferred)++frame.deferred;
        for(unsigned i=0;i<prepared.count;++i){
            if(prepared.sky)frame.observeSky(prepared.clusters[i].sample);
            else frame.observe(prepared.clusters[i].sample,prepared.camera);
        }
    }
};
}
