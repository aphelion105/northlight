#pragma once

#if defined(_M_X64)||defined(__x86_64__)
#include "world_gi.h"
#include <vulkan/vulkan_core.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace nlvk::static_world {

// Shader records. All offsets and counts refer to elements, not bytes.
struct Vertex {
    float x,y,z;
    uint32_t normal;
};
struct Triangle {
    uint32_t v0,v1,v2,material;
};
inline constexpr uint32_t Cutout=1,PointOnly=2;
struct Material {
    float color[3];
    uint32_t flags;
    float room[3];
    uint32_t reserved;
};
struct Placement {
    uint32_t vertexBase,materialBase,categoryMask,reserved;
    uint32_t solidBase,solidCount,cutoutBase,cutoutCount;
};
// Ray queries supply the transform directly from the Vulkan instance.
using Instance=VkAccelerationStructureInstanceKHR;
static_assert(sizeof(Vertex)==16&&offsetof(Vertex,normal)==12);
static_assert(sizeof(Triangle)==16&&offsetof(Triangle,material)==12);
static_assert(sizeof(Material)==32&&offsetof(Material,flags)==12&&offsetof(Material,room)==16&&offsetof(Material,reserved)==28);
static_assert(sizeof(Placement)==32&&offsetof(Placement,categoryMask)==8&&offsetof(Placement,solidBase)==16&&offsetof(Placement,cutoutBase)==24);
static_assert(sizeof(Instance)==64&&offsetof(Instance,transform)==0&&offsetof(Instance,accelerationStructureReference)==56);

// Fold the lower hemisphere onto the corners of the signed unit square.
// SNORM uses [-32767,32767], leaving -32768 available for missing normals.
inline constexpr uint32_t ZeroNormal=0x80008000u;
inline uint32_t encodeNormal(NorthlightGI::Vec3 n){
    const double scale=std::abs(double(n.x))+std::abs(double(n.y))+std::abs(double(n.z));
    if(!scale)return ZeroNormal;
    const double x=n.x/scale,y=n.y/scale;
    const auto pack=[](double v){return uint32_t(std::lround(v*32767))&0xffffu;};
    if(n.z>=0)return pack(x)|(pack(y)<<16);
    return pack(std::copysign(1-std::abs(y),x))|(pack(std::copysign(1-std::abs(x),y))<<16);
}

struct Sources {
    NorthlightGI::SceneSourceProvider provider;
    NorthlightGI::SceneSourceRevision revision;
    NorthlightGI::AllocationAdmission admit;
};
struct ModelKey {
    std::string directory,hash;
    uint64_t revision=0;
    bool operator==(const ModelKey&)const=default;
};
struct PackedModel {
    ModelKey key;
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<Material> materials;
    uint32_t solidCount=0; // Cutouts follow the solid prefix, in source order within each range.
};

inline bool placementLookup(const PackedModel& model,uint32_t category,uint32_t vertexBase,
                            uint32_t triangleBase,uint32_t materialBase,Placement& output){
    if(category>3||model.vertices.size()>UINT32_MAX-vertexBase||
       model.triangles.size()>UINT32_MAX-triangleBase||model.materials.size()>UINT32_MAX-materialBase||
       model.solidCount>model.triangles.size())return false;
    output={vertexBase,materialBase,1u<<category,0,triangleBase,model.solidCount,
            triangleBase+model.solidCount,uint32_t(model.triangles.size())-model.solidCount};
    return true;
}

// Lookup needs no decoded source. An evicted revision leaves the immutable
// content hash and any identity captured with the selection intact.
inline bool resolveKey(const NorthlightGI::StaticSelection::Model& model,const Sources& sources,ModelKey& key){
    const auto start=model.path.find_last_of("/\\")+1;
    if(model.hash.size()!=64||model.hash.find_first_not_of("0123456789abcdef")!=std::string::npos||
       model.path.find('\0')!=std::string::npos||model.path.compare(start,std::string::npos,model.hash+".fgs")!=0)return false;
    const uint64_t revision=sources.revision?sources.revision(model.path):0;
    if(revision&&model.sourceIdentity&&revision!=model.sourceIdentity)return false;
    key={model.path.substr(0,start),model.hash,revision?revision:model.sourceIdentity};
    return true;
}

inline bool packModel(const NorthlightGI::StaticSelection::Model& model,const Sources& sources,
                      PackedModel& output,std::string& error)try{
    using namespace NorthlightGI;
    error.clear();
    PackedModel next{};
    if(!resolveKey(model,sources,next.key)){error="Invalid static model key or conflicting revision";return false;}
    WorldScene loaded;
    std::shared_ptr<const WorldScene> shared;
    if(sources.provider){
        shared=sources.provider(model.path,error,sources.admit);
        if(!error.empty())return false;
    }
    if(!shared&&!loadScene(model.path.c_str(),loaded,error,sources.admit))return false;
    const auto& scene=shared?*shared:loaded;
    if(scene.sourceIdentity){
        if(next.key.revision&&next.key.revision!=scene.sourceIdentity){error="Static model changed during packing";return false;}
        next.key.revision=scene.sourceIdentity;
    }
    const auto nv=scene.vertices.size(),nt=scene.triangles.size(),nm=scene.materials.size();
    if(!nv||!nt||!nm||nv>8000000||nt>12000000||nm>65536||
       scene.vertices.spooled()||scene.triangles.spooled()){
        error="Invalid static model geometry";return false;
    }
    const auto reserve=[&](auto& values,size_t count){
        if(sources.admit&&!sources.admit(count*sizeof(values[0])))return false;
        values.reserve(count);return true;
    };
    if(!reserve(next.vertices,nv)||!reserve(next.triangles,nt)||!reserve(next.materials,nm)){
        error="Static model allocation deferred";return false;
    }
    for(const auto& m:scene.materials){
        StaticMaterialSummary s{};
        if(!summarizeStaticMaterial(m,s)){error="Invalid static material or missing texture";return false;}
        const auto c=s.reflectance,r=s.roomDiffuse;
        const uint32_t flags=(s.cutout?Cutout:0u)|(s.pointOnly?PointOnly:0u);
        next.materials.push_back({{c.x,c.y,c.z},flags,{r.x,r.y,r.z},0});
    }
    for(const auto& v:scene.vertices){
        const auto p=v.position,n=v.normal;
        if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)||
           !std::isfinite(n.x)||!std::isfinite(n.y)||!std::isfinite(n.z)||
           !std::isfinite(v.u)||!std::isfinite(v.v)){
            error="Nonfinite static vertex";return false;
        }
        next.vertices.push_back({p.x,p.y,p.z,encodeNormal(n)});
    }
    for(const auto& t:scene.triangles){
        if(t.v0>=nv||t.v1>=nv||t.v2>=nv||t.material>=nm){error="Invalid static triangle index";return false;}
        if(!(next.materials[t.material].flags&Cutout))++next.solidCount;
    }
    next.triangles.resize(nt);
    uint32_t solid=0,cutout=next.solidCount;
    for(const auto& t:scene.triangles){
        const auto index=(next.materials[t.material].flags&Cutout)?cutout++:solid++;
        next.triangles[index]={t.v0,t.v1,t.v2,t.material};
    }
    output=std::move(next);
    return true;
}catch(const std::bad_alloc&){
    error="Static model allocation failed";return false;
}

} // namespace nlvk::static_world
#endif
