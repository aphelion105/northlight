#pragma once
#include "draw_snapshot.h"
#include "upload_lock.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

// Ordered opaque casters. Position and the rebased bone number are immutable.
// The transform palette belongs to a capture, never to the immutable mesh.
// LocalPaletteShadowVS reads c4..c251, with three rows per bone.
namespace NorthlightM2Pages {
using Mesh=NorthlightDrawSnapshot::Mesh;
enum class Mode {Off,Verify,Batch,Rotate};
inline Mode requested(){
    static const Mode mode=[]{
        const char* value=std::getenv("NORTHLIGHT_M2_PAGES");
        if(!value||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return Mode::Off;
        if(!std::strcmp(value,"verify"))return Mode::Verify;
        if(!std::strcmp(value,"batch"))return Mode::Batch;
        if(!std::strcmp(value,"rotate"))return Mode::Rotate;
        return Mode::Off;
    }();
    return mode;
}
inline bool active(Mode mode,unsigned frame){
    return mode==Mode::Batch||(mode==Mode::Rotate&&(frame/16)%2);
}
struct Counts {
    unsigned packets=0,draws=0,planned=0,verified=0,batched=0,pages=0,hits=0,uploads=0,errors=0;
    unsigned weighted=0,skinReads=0,skinScans=0,prepared=0,partial=0;
};
struct Vertex {
    float position[3];
    unsigned char bone[4];
    float offset;
};
static_assert(sizeof(Vertex)==20);
// Keep every input of the native weighted shadow program, including any
// secondary outputs. Only the four UBYTE4 indices change address.
struct SkinVertex { unsigned char prefix[16],bone[4],tail[28]; };
static_assert(sizeof(SkinVertex)==48);
struct Palette {
    unsigned char source[75];
    unsigned count=0,end=0;
    bool scan(const Mesh& mesh){
        const auto& stream=mesh.streams[0];
        count=end=0;
        if(!mesh.vertexCount||mesh.vertexCount>65535||stream.stride!=sizeof(SkinVertex)||
           stream.bytes.size()<mesh.vertexCount*sizeof(SkinVertex))return false;
        bool seen[75]={};
        for(unsigned j=0;j<mesh.vertexCount;++j){
            const auto* indices=stream.bytes.data()+size_t(j)*sizeof(SkinVertex)+16;
            for(unsigned lane=0;lane<4;++lane){
                const auto bone=indices[lane];
                if(bone>=75)return false;
                if(!seen[bone]){source[count++]=bone;seen[bone]=true;if(bone>=end)end=bone+1;}
            }
        }
        return true;
    }
};
struct Plan {
    static constexpr unsigned MaxParts=16,MaxBones=82;
    struct Part {const std::shared_ptr<const Mesh>* source;unsigned first,span;unsigned char bones[75];};
    std::array<Part,MaxParts> parts;
    unsigned count=0,bones=0,vertices=0,triangles=0;
    bool weighted=false;
    unsigned stride()const{return weighted?sizeof(SkinVertex):sizeof(Vertex);}
    std::uint64_t hash=1469598103934665603ull;
    bool append(const std::shared_ptr<const Mesh>& mesh,unsigned first,unsigned span,unsigned limit,const Palette* skin=nullptr){
        if((count&&weighted!=bool(skin))||(skin&&(first||skin->count!=span||bones+span>75))||
           !mesh||!span||span>75||first>75-span||span>MaxBones-bones||count==MaxParts||
           !mesh->indexed||mesh->topology!=D3DPT_TRIANGLELIST||!mesh->primitiveCount||!mesh->vertexCount||
           mesh->vertexCount>65535-vertices||mesh->primitiveCount>65535-triangles||
           (limit&&triangles+mesh->primitiveCount>limit)||mesh->indices.size()!=3u*mesh->primitiveCount||
           mesh->streams[0].stride<20||mesh->streams[0].bytes.size()<std::uint64_t(mesh->vertexCount)*mesh->streams[0].stride)return false;
        weighted=skin!=nullptr;
        auto& part=parts[count++];
        part.source=&mesh;part.first=first;part.span=span;
        if(skin)std::memcpy(part.bones,skin->source,span);
        const auto key=mesh->sourceIdentity?mesh->sourceIdentity->hash:std::uint64_t(reinterpret_cast<uintptr_t>(mesh.get()));
        hash=(hash^key)*1099511628211ull;
        hash=(hash^(first*256+span))*1099511628211ull;
        vertices+=mesh->vertexCount;triangles+=mesh->primitiveCount;bones+=span;
        return true;
    }
    bool append(std::shared_ptr<const Mesh>&&,unsigned,unsigned,unsigned,const Palette* =nullptr)=delete;
    // Only read immutable CPU snapshots. Validate every referenced lane and
    // index before starting an upload. Each draw keeps its original order.
    bool encode(Vertex* out,std::uint16_t* indices)const{
        unsigned offset=0,base=0;
        for(unsigned i=0;i<count;++i){
            const auto& part=parts[i];const auto& mesh=**part.source;
            const auto& stream=mesh.streams[0];
            for(unsigned j=0;j<mesh.vertexCount;++j){
                const auto* src=stream.bytes.data()+size_t(j)*stream.stride;
                const unsigned bone=src[16];
                if(bone<part.first||bone-part.first>=part.span)return false;
                std::memcpy(out->position,src,12);
                out->bone[0]=static_cast<unsigned char>(offset+bone-part.first);
                out->bone[1]=out->bone[2]=out->bone[3]=0;out->offset=0;++out;
            }
            for(auto index:mesh.indices){
                if(index>=mesh.vertexCount)return false;
                *indices++=std::uint16_t(base+index);
            }
            offset+=part.span;base+=mesh.vertexCount;
        }
        return count>=2;
    }
    template<class Get> void palette(float* rows,Get get)const{
        for(unsigned i=0;i<count;++i){
            const auto& part=parts[i];
            const auto* base=get(i)+4*31;
            if(weighted){
                for(unsigned j=0;j<part.span;++j)std::memcpy(rows+12*j,base+12*part.bones[j],48);
            }else std::memcpy(rows,base+12*part.first,48*part.span);
            rows+=12*part.span;
        }
    }
    bool encodeSkin(SkinVertex* out,std::uint16_t* indices)const{
        unsigned offset=0,base=0;
        for(unsigned i=0;i<count;++i){
            const auto& part=parts[i];const auto& mesh=**part.source;
            unsigned char remap[75];std::memset(remap,255,sizeof remap);
            for(unsigned k=0;k<part.span;++k){
                if(part.bones[k]>=75)return false;
                remap[part.bones[k]]=static_cast<unsigned char>(offset+k);
            }
            if(mesh.streams[0].stride!=sizeof(SkinVertex))return false;
            std::memcpy(out,mesh.streams[0].bytes.data(),mesh.vertexCount*sizeof(SkinVertex));
            for(unsigned j=0;j<mesh.vertexCount;++j,++out)for(auto& b:out->bone){
                if(b>=75||remap[b]==255)return false;
                b=remap[b];
            }
            for(auto index:mesh.indices){
                if(index>=mesh.vertexCount)return false;
                *indices++=std::uint16_t(base+index);
            }
            offset+=part.span;base+=mesh.vertexCount;
        }
        return count>=2;
    }
    template<class Get> bool verifySkin(const SkinVertex* data,const std::uint16_t* indices,const float* rows,Get get)const{
        unsigned base=0;
        for(unsigned i=0;i<count;++i){
            const auto& mesh=**parts[i].source;
            const auto* bank=get(i)+4*31;
            for(auto index:mesh.indices){
                if(index>=mesh.vertexCount||*indices++!=base+index)return false;
                const auto* src=mesh.streams[0].bytes.data()+index*sizeof(SkinVertex);
                const auto& v=data[base+index];
                if(std::memcmp(v.prefix,src,16)||std::memcmp(v.tail,src+20,28))return false;
                for(unsigned lane=0;lane<4;++lane)if(v.bone[lane]>=bones||src[16+lane]>=75||
                    std::memcmp(rows+12*v.bone[lane],bank+12*src[16+lane],48))return false;
            }
            base+=mesh.vertexCount;
        }
        return true;
    }
    // Independent address check against the original vertex and index streams.
    template<class Get> bool verify(const Vertex* data,const std::uint16_t* indices,const float* rows,Get get)const{
        unsigned base=0;
        for(unsigned i=0;i<count;++i){
            const auto& mesh=**parts[i].source;
            const auto& stream=mesh.streams[0];
            for(auto index:mesh.indices){
                if(index>=mesh.vertexCount||*indices++!=base+index)return false;
                const auto& v=data[base+index];const auto* original=stream.bytes.data()+size_t(index)*stream.stride;
                if(v.bone[0]>=bones||v.offset!=0||std::memcmp(v.position,original,12)||
                   std::memcmp(rows+12*v.bone[0],get(i)+4*(31+3*original[16]),48))return false;
            }
            base+=mesh.vertexCount;
        }
        return base==vertices;
    }
};

class Cache {
    struct Key {
        std::weak_ptr<const Mesh> mesh;
        NorthlightSourceIdentity::Handle identity;
        unsigned first=0,span=0;
    };
    struct Entry {
        Key keys[Plan::MaxParts];
        unsigned count=0,vertices=0,triangles=0,stride=0;
        std::uint64_t hash=0,last=0;
        NorthlightDrawSnapshot::Ref<IDirect3DVertexBuffer9> vb;
        NorthlightDrawSnapshot::Ref<IDirect3DIndexBuffer9> ib;
        size_t bytes()const{return vertices*stride+triangles*6;}
        bool matches(const Plan& plan)const{
            if(hash!=plan.hash||count!=plan.count||stride!=plan.stride()||vertices!=plan.vertices||triangles!=plan.triangles)return false;
            for(unsigned i=0;i<count;++i){
                const auto& key=keys[i];const auto& part=plan.parts[i];const auto& mesh=*part.source;
                if(key.first!=part.first||key.span!=part.span||
                   (!NorthlightSourceIdentity::same(key.identity,mesh->sourceIdentity)&&key.mesh.lock()!=mesh))return false;
            }
            return true;
        }
    };
    static constexpr unsigned Sets=128,Ways=4;
    static constexpr size_t Capacity=12u<<20,UploadLimit=1u<<20;
    std::array<std::unique_ptr<Entry>,Sets*Ways> records;
    NorthlightDrawSnapshot::Ref<IDirect3DVertexDeclaration9> declaration;
    std::vector<Vertex> vertices;
    std::vector<SkinVertex> skins;
    struct SkinInfo {
        std::weak_ptr<const Mesh> mesh;
        NorthlightSourceIdentity::Handle identity;
        Palette palette;
        std::uint64_t used=0;
    };
    std::array<SkinInfo,1024> layouts;
    std::uint64_t sequence=0;
    std::vector<std::uint16_t> indices;
    std::uint64_t tick=1;
    size_t bytes=0,uploaded=0;
    bool full=false;

    template<class Buffer> static bool upload(Buffer* buffer,const void* source,unsigned size){
        void* data=nullptr;
        if(FAILED(buffer->Lock(0,size,&data,NorthlightUpload::FreshBufferLock)))return false;
        if(data)std::memcpy(data,source,size);
        return SUCCEEDED(buffer->Unlock())&&data;
    }
    bool prepare(const Plan& plan){
        indices.resize(plan.triangles*3);
        if(plan.weighted){skins.resize(plan.vertices);return plan.encodeSkin(skins.data(),indices.data());}
        vertices.resize(plan.vertices);
        return plan.encode(vertices.data(),indices.data());
    }
    template<class Admit> Entry* find(IDirect3DDevice9* d,const Plan& plan,Admit admit){
        const auto set=((plan.hash^(plan.hash>>32))%Sets)*Ways;
        auto* slot=&records[set];
        for(unsigned i=0;i<Ways;++i){
            auto& e=records[set+i];
            if(e&&e->matches(plan)){e->last=tick;++stats.hits;return e.get();}
            if(!e||(*slot&&e->last<(*slot)->last))slot=&e;
        }
        const unsigned vb=plan.vertices*plan.stride(),ib=plan.triangles*6;
        // Never evict another active page to satisfy this draw. A rotating
        // working set bigger than the pool would otherwise upload every
        // frame. Keep the scalar path for the overflow and age by active
        // frames, so the control half of a comparison cannot expire pages.
        if((*slot&&tick-(*slot)->last<=2)||stats.uploads>=12||uploaded+vb+ib>UploadLimit||
           (full&&bytes+vb+ib>Capacity)||!admit(vb+ib))return nullptr;
        while(bytes+vb+ib>Capacity){
            auto* oldest=slot;
            for(auto& r:records)if(r&&(!*oldest||r->last<(*oldest)->last))oldest=&r;
            if(!*oldest||tick-(*oldest)->last<=2){full=true;return nullptr;}
            bytes-=(*oldest)->bytes();oldest->reset();
        }
        if(!prepare(plan)){++stats.errors;return nullptr;}
        auto e=std::make_unique<Entry>();
        if(!plan.weighted&&!declaration.p){
            const D3DVERTEXELEMENT9 layout[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
                {0,12,D3DDECLTYPE_UBYTE4,0,D3DDECLUSAGE_BLENDINDICES,0},
                {0,16,D3DDECLTYPE_FLOAT1,0,D3DDECLUSAGE_TEXCOORD,1},D3DDECL_END()};
            if(FAILED(d->CreateVertexDeclaration(layout,declaration.out()))||!declaration.p)return nullptr;
        }
        ++stats.uploads;uploaded+=vb+ib;
        const void* data=plan.weighted?static_cast<const void*>(skins.data()):vertices.data();
        if(FAILED(d->CreateVertexBuffer(vb,D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,e->vb.out(),nullptr))||!e->vb.p||
           FAILED(d->CreateIndexBuffer(ib,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_DEFAULT,e->ib.out(),nullptr))||!e->ib.p||
           !upload(e->vb.p,data,vb)||!upload(e->ib.p,indices.data(),ib))return nullptr;
        e->stride=plan.stride();
        e->hash=plan.hash;e->count=plan.count;e->vertices=plan.vertices;e->triangles=plan.triangles;e->last=tick;
        for(unsigned i=0;i<plan.count;++i){
            const auto& a=plan.parts[i];e->keys[i]={*a.source,(*a.source)->sourceIdentity,a.first,a.span};
        }
        if(*slot)bytes-=(*slot)->bytes();
        bytes+=e->bytes();*slot=std::move(e);return slot->get();
    }
public:
    Counts stats;
    bool appendSkin(Plan& plan,const std::shared_ptr<const Mesh>& mesh,unsigned limit,unsigned bones=75){
        if(!mesh||plan.count==Plan::MaxParts)return false;
        ++stats.skinReads;
        const auto& id=mesh->sourceIdentity;
        const auto hash=id?id->hash:std::uint64_t(reinterpret_cast<uintptr_t>(mesh.get())>>4);
        const auto set=((hash^(hash>>32)^(hash>>11))%(layouts.size()/Ways))*Ways;
        auto* info=&layouts[set];
        bool hit=false;
        for(unsigned i=0;i<Ways;++i){
            auto& candidate=layouts[set+i];
            if(id?NorthlightSourceIdentity::same(id,candidate.identity):candidate.mesh.lock()==mesh){
                info=&candidate;hit=true;break;
            }
            if(candidate.used<info->used)info=&candidate;
        }
        if(!hit){
            ++stats.skinScans;
            Palette next;
            if(!next.scan(*mesh))return false;
            info->palette.count=next.count;info->palette.end=next.end;
            std::memcpy(info->palette.source,next.source,next.count);
            info->identity=id;
            if(id)info->mesh.reset();else info->mesh=mesh;
        }
        info->used=++sequence;
        return info->palette.end<=bones&&plan.bones+info->palette.count<=bones&&
               plan.append(mesh,0,info->palette.count,limit,&info->palette);
    }
    bool appendSkin(Plan&,std::shared_ptr<const Mesh>&&,unsigned,unsigned=75)=delete;
    void next(){if(stats.planned)++tick;stats={};uploaded=0;full=false;}
    size_t clear(){
        ++tick;
        const size_t released=bytes;bytes=0;full=false;
        for(auto& r:records)r.reset();
        for(auto& l:layouts){l.mesh.reset();l.identity.reset();l.used=0;}
        std::vector<SkinVertex>().swap(skins);
        if(declaration.p){declaration.p->Release();declaration.p=nullptr;}
        return released;
    }
    template<class Visit> void buffers(Visit visit)const{
        for(const auto& r:records)if(r)visit(r->vb.p,r->ib.p);
    }
    // One instance per ordered run, discarded when the capture is rebuilt.
    // find() pins both buffers against eviction for the current tick. clear()
    // advances the tick even if the device is trimmed between two cube draws.
    struct PreparedSkin {
        std::uint64_t tick=0;
        IDirect3DVertexBuffer9* vb=nullptr;
        IDirect3DIndexBuffer9* ib=nullptr;
        float registers[256*4];
    };
    template<class Get,class Admit>
    bool prepareSkin(IDirect3DDevice9* d,const Plan& plan,PreparedSkin& skin,Get get,Admit admit){
        if(skin.tick==tick)return skin.vb!=nullptr;
        skin.tick=tick;skin.vb=nullptr;skin.ib=nullptr;
        Entry* page=nullptr;
        try{page=find(d,plan,admit);}catch(const std::bad_alloc&){return false;}
        if(!page)return false;
        skin.vb=page->vb.p;skin.ib=page->ib.p;
        std::memcpy(skin.registers,get(0),31*4*sizeof(float));
        plan.palette(skin.registers+31*4,get);
        ++stats.prepared;
        return true;
    }
    template<class Get,class Admit>
    HRESULT submit(IDirect3DDevice9* d,IDirect3DVertexShader9* shader,const Plan& plan,const float* rows,
                   Get get,Admit admit,bool verify,IDirect3DVertexDeclaration9* layout=nullptr){
        if(plan.weighted&&(!layout||!shader))return S_FALSE;
        stats.planned+=plan.count;
        if(plan.weighted)stats.weighted+=plan.count;
        float registers[256*4];
        float* bank=registers+(plan.weighted?31*4:0);
        Entry* page=nullptr;
        try{
            if(verify){
                plan.palette(bank,get);
                if(prepare(plan)&&(plan.weighted?plan.verifySkin(skins.data(),indices.data(),bank,get):
                                      plan.verify(vertices.data(),indices.data(),bank,get)))stats.verified+=plan.count;
                else ++stats.errors;
                return S_FALSE;
            }
            page=find(d,plan,admit);
        }catch(const std::bad_alloc&){return S_FALSE;}
        if(!page)return S_FALSE;
        plan.palette(bank,get);
        const float opaque[]={0,0,0,-1},zero[]={0,0,0,0};
        HRESULT hr=d->SetVertexDeclaration(plan.weighted?layout:declaration.p);
        if(SUCCEEDED(hr))hr=d->SetVertexShader(shader);
        if(plan.weighted){
            // The rebased palette follows the fixed registers without a gap.
            std::memcpy(registers,get(0),31*4*sizeof(float));
            std::memcpy(registers+8,rows,16*sizeof(float));
            if(SUCCEEDED(hr))hr=d->SetVertexShaderConstantF(0,registers,31+plan.bones*3);
        }else{
            if(SUCCEEDED(hr))hr=d->SetVertexShaderConstantF(0,rows,4);
            if(SUCCEEDED(hr))hr=d->SetVertexShaderConstantF(4,bank,plan.bones*3);
            if(SUCCEEDED(hr))hr=d->SetVertexShaderConstantF(252,zero,1);
        }
        if(SUCCEEDED(hr))hr=d->SetTexture(0,nullptr);
        if(SUCCEEDED(hr))hr=d->SetPixelShaderConstantF(0,opaque,1);
        if(SUCCEEDED(hr))hr=d->SetStreamSource(0,page->vb.p,0,plan.stride());
        if(SUCCEEDED(hr))hr=d->SetIndices(page->ib.p);
        if(SUCCEEDED(hr))hr=d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,plan.vertices,0,plan.triangles);
        if(FAILED(hr)){++stats.errors;return hr;}
        ++stats.pages;stats.batched+=plan.count;return S_OK;
    }
};
}
