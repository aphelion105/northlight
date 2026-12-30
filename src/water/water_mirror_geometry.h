#pragma once
#include "../gi/world_gi.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <vector>
#include <cstring>
#include <unordered_map>

namespace NorthlightWaterMirror {
// Triangles [link, link+count) when count isn't zero, otherwise a node index or Absent.
struct PairChild {
    static constexpr uint32_t Absent=~0u;
    NorthlightGI::Vec3 low;
    uint32_t link=Absent;
    NorthlightGI::Vec3 high;
    uint32_t count=0;
};
struct PairNode {PairChild child[2];};
static_assert(sizeof(PairNode)==64&&offsetof(PairChild,link)==12&&offsetof(PairChild,high)==16&&offsetof(PairChild,count)==28);

// The root is node 0. A search that stacks only the farther child never has more than `depth` waiting.
struct PairTree {
    std::vector<PairNode> nodes;
    uint32_t depth=0;
};

// Leaves keep their order and triangle ranges. Longer sibling lists are halved until two are left.
inline PairTree pairTree(const std::vector<NorthlightGI::BVH::RayNode>& boxes){
    using NorthlightGI::Vec3;
    PairTree tree;
    if(boxes.empty())return tree;
    tree.nodes.reserve(boxes.size()/2+1);
    std::vector<uint32_t> siblings;
    const auto list=[&](uint32_t at,uint32_t end){for(;at<end;at=boxes[at].end)siblings.push_back(at);};
    const auto join=[&](auto&& self,size_t first,size_t last,uint32_t level)->PairChild{
        if(first==last)return {};
        if(last-first==1){
            const uint32_t at=siblings[first];
            const auto& box=boxes[at];
            if(box.count)return {box.low,box.first,box.high,box.count};
            const size_t below=siblings.size();
            list(at+1,box.end);
            const auto child=self(self,below,siblings.size(),level);
            siblings.resize(below);
            return child;
        }
        const size_t node=tree.nodes.size(),middle=first+(last-first)/2;
        tree.nodes.push_back({});
        tree.depth=std::max(tree.depth,level);
        const auto a=self(self,first,middle,level+1),b=self(self,middle,last,level+1);
        tree.nodes[node]={{a,b}};
        return {Vec3(std::min(a.low.x,b.low.x),std::min(a.low.y,b.low.y),std::min(a.low.z,b.low.z)),uint32_t(node),
                Vec3(std::max(a.high.x,b.high.x),std::max(a.high.y,b.high.y),std::max(a.high.z,b.high.z)),0};
    };
    list(0,uint32_t(boxes.size()));
    const auto root=join(join,0,siblings.size(),1);
    if(root.count){
        tree.nodes.push_back({{root,{}}});
        tree.depth=1;
    }
    return tree;
}

// Word-addressed scene used by the same pixel shader on D3D11 and Vulkan.
// All offsets are relative to the header, so several models can share one buffer.
struct MirrorArenaHeader {uint32_t nodes,faces,vertices,materials,texels,nodeCount,faceCount,version;};
struct MirrorArenaMaterial {
    NorthlightGI::Vec3 albedo;
    float cutoff;
    uint32_t offset,width,height,address;
    NorthlightGI::Vec3 room;
};
static_assert(sizeof(MirrorArenaHeader)==32&&sizeof(MirrorArenaMaterial)==44&&
              sizeof(NorthlightGI::WorldVertex)==32&&sizeof(NorthlightGI::WorldTriangle)==16);

struct Packed {
    std::vector<uint32_t> words;
    uint32_t nodes=0,depth=0;
    const char* error=nullptr;
};

// Which placed models a reflection shows, as on D3D9: indoor props only close by and on request, and far away
// nothing smaller than about a third of a degree. World bounds, `eye` is the centre of the build.
inline constexpr float DetailRange=224.f,SmallestFar=.005f;
inline bool reflects(uint32_t category,const NorthlightGI::Vec3& low,const NorthlightGI::Vec3& high,const NorthlightGI::Vec3& eye,bool details){
    const float x=std::max({low.x-eye.x,eye.x-high.x,0.f}),y=std::max({low.y-eye.y,eye.y-high.y,0.f});
    const float away=std::sqrt(x*x+y*y);
    if(category==3)return details&&away<=DetailRange;
    if(category==0||away<=DetailRange)return true;
    const auto size=high-low;
    return dot(size,size)>=away*away*SmallestFar*SmallestFar;
}

// A host with an existing GI tree can select the same placements as a host
// loading tiles specifically for water. The source BVH remains untouched.
struct Selection {
    NorthlightGI::Vec3 eye;
    bool details=false;

    void filter(const NorthlightGI::WorldScene& scene,std::vector<NorthlightGI::BVH::RayNode>& boxes,
                std::vector<uint32_t>& order)const{
        std::vector<uint8_t> omit;
        for(const auto& part:scene.sourcePieces){
            const auto& p=part.placement;
            if(reflects(p.category,p.low,p.high,eye,details))continue;
            if(uint64_t(part.triangleBase)+part.triangleCount>scene.triangles.size())continue;
            if(omit.empty())omit.resize(scene.triangles.size());
            std::fill_n(omit.begin()+part.triangleBase,part.triangleCount,1);
        }
        if(omit.empty())return;
        // exportRayTree emits each leaf's indices in traversal order.
        uint32_t kept=0;
        for(auto& box:boxes)if(box.count){
            const auto first=box.first,end=first+box.count;
            box.first=kept;
            for(auto i=first;i<end;++i)if(!omit[order[i]])order[kept++]=order[i];
            box.count=kept-box.first;
        }
        order.resize(kept);
    }
};

inline Packed pack(const NorthlightGI::BVH& tree,bool lit,uint64_t limit,const Selection* selection=nullptr){
    using namespace NorthlightGI;
    const auto& scene=tree.scene();
    std::vector<BVH::RayNode> boxes;
    std::vector<uint32_t> order;
    tree.exportRayTree(boxes,order);
    if(selection)selection->filter(scene,boxes,order);
    const auto pairs=pairTree(boxes);
    // Nodes start on a multiple of 16 words.
    constexpr size_t NodesAt=16;
    const uint64_t fixed=NodesAt*4+pairs.nodes.size()*sizeof(PairNode)+order.size()*sizeof(WorldTriangle)+
                         scene.vertices.size()*sizeof(WorldVertex)+scene.materials.size()*sizeof(MirrorArenaMaterial);
    if(boxes.empty()||order.empty())return {{},0,0,"no casters in range"};
    if(fixed+sizeof(uint32_t)>limit)return {{},0,0,"arena byte limit exceeded"};
    Packed result;
    result.nodes=uint32_t(pairs.nodes.size());
    result.depth=pairs.depth;
    auto& words=result.words;
    words.reserve(size_t(fixed/4));
    auto append=[&](const auto& value){
        const auto start=words.size();
        words.resize(start+sizeof value/4);
        std::memcpy(words.data()+start,&value,sizeof value);
    };
    MirrorArenaHeader head{};
    words.resize(NodesAt);
    head.nodes=uint32_t(words.size());for(const auto& n:pairs.nodes)append(n);
    head.faces=uint32_t(words.size());for(auto i:order)append(scene.triangles[i]);
    head.vertices=uint32_t(words.size());for(const auto& v:scene.vertices)append(v);
    head.materials=uint32_t(words.size());

    std::vector<uint32_t> texels{0xffffffffu};
    std::unordered_map<const uint8_t*,uint32_t> textureOffsets;
    for(size_t i=0;i<scene.materials.size();++i){
        const auto& material=tree.material(i);
        MirrorArenaMaterial value{material.albedo,lit?material.alphaCutoff:-1.f,0,1,1,
                                  material.addressU|(material.addressV<<4),material.roomDiffuse};
        const auto bytes=material.texels();
        if(material.width&&material.height&&bytes.size()==uint64_t(material.width)*material.height*4){
            value.width=material.width;value.height=material.height;
            const auto prior=textureOffsets.emplace(bytes.data(),uint32_t(texels.size()));
            value.offset=prior.first->second;
            if(prior.second){
                if(fixed+texels.size()*4+bytes.size()>limit)return {{},0,0,"arena byte limit exceeded"};
                texels.resize(texels.size()+bytes.size()/4);
                std::memcpy(texels.data()+value.offset,bytes.data(),bytes.size());
            }
        }
        append(value);
    }
    head.texels=uint32_t(words.size());words.insert(words.end(),texels.begin(),texels.end());
    head.nodeCount=result.nodes;head.faceCount=uint32_t(order.size());head.version=2;
    std::memcpy(words.data(),&head,sizeof head);
    return result;
}
} // namespace NorthlightWaterMirror
