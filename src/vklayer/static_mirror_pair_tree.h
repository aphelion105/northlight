#pragma once
#include "../gi/world_gi.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nlvk::static_mirror {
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
}
