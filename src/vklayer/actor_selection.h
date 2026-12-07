#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "../core/gpu_budget.h"
#include "../replay/palette_root.h"
#include "../replay/replay_shadow_policy.h"
#include "../shadows/actor_shadow_selection.h"

// Skinned caster selection for the Vulkan layer: D3D9's NorthlightActorShadowSelection::choose (radius, memory
// budget, hysteresis) and the CPU-budget controller, fed with what the Vulkan stream carries per draw. Pure: the
// layer gathers the candidates and applies the keep flags (actor_shadow_selection.inl).
namespace nlvk::actor_selection {
// The stream does not carry vertex or index buffer sizes, so a draw weighs its triangle count. The budget only
// ranks and caps relative to this unit.
constexpr std::size_t BytesPerTriangle=64;

struct Candidate {
    std::uint32_t group=0;        // draws of one actor share their palette block
    std::uint64_t key=0;          // pipeline, triangle count and texture indices
    unsigned triangles=0;
    bool hasRoot=false;
    bool rigid=false;             // one-bone model pipeline (no blend weights): exempt from MinSkinnedTriangles
    float root[3]={};             // palette bone 0 origin in world space
};
struct Config {unsigned radius=0,budgetMiB=0,cpuMs=0,minTriangles=0;};
enum class Mode {KeepAll,Choose,Cap};
struct Report {std::size_t candidates=0,selected=0,small=0;unsigned radius=0,level=0;Mode mode=Mode::KeepAll;};

inline std::uint64_t drawKey(std::uint64_t pipeline,unsigned triangles,const std::uint32_t (&textures)[4]){
    std::uint64_t key=14695981039346656037ull;
    const auto mix=[&](std::uint64_t n){key=(key^n)*1099511628211ull;};
    mix(pipeline);mix(triangles);
    for(const auto t:textures)mix(t);
    return key;
}
// Bone 0's three palette registers (48 bytes, as stored) to the actor's world position.
inline bool paletteRoot(const unsigned char* rows,const float* inverseView,float* world){
    float values[12];
    if(!rows)return false;
    std::memcpy(values,rows,sizeof values);
    return NorthlightPaletteRoot::worldFromRows(values,inverseView,world);
}
inline std::size_t budgetBytes(const Config& c){return std::size_t(c.budgetMiB)*1048576;}

class Selector {
    NorthlightActorShadowSelection::History history_;
    NorthlightActorShadowSelection::Scratch scratch_;
    std::vector<NorthlightActorShadowSelection::Draw> draws_;
    std::vector<NorthlightReplayShadowPolicy::Candidate> capped_;
    NorthlightGpuBudget::Controller cpu_;
public:
    unsigned level()const{return cpu_.level;}
    // One present's CPU time (ms) in the shadow work. Budget 0 forgets the level.
    unsigned updateCpu(unsigned budgetMs,float ms,float dt){
        // cpuLimited is true when neither the replay nor the GPU wait is known, as here: D3D9 with no signal.
        return cpu_.update(float(budgetMs),ms,dt,true);
    }
    unsigned radius(const Config& c)const{return NorthlightGpuBudget::actorShadowRadius(c.radius,c.cpuMs?cpu_.level:0u);}
    // keep[i] says whether candidate i casts. A candidate without a position is kept (distance unknown).
    Report select(const std::vector<Candidate>& in,std::vector<char>& keep,const Config& c,const float eye[3],const float* origin){
        namespace S=NorthlightActorShadowSelection;
        Report r;r.candidates=in.size();r.level=c.cpuMs?cpu_.level:0u;r.radius=radius(c);
        keep.assign(in.size(),1);draws_.clear();
        std::size_t bytes=0;
        for(std::size_t i=0;i<in.size();++i){
            if(NorthlightReplayShadowPolicy::small(true,in[i].triangles,c.minTriangles,in[i].rigid)){keep[i]=0;++r.small;continue;}
            S::Draw d;d.index=i;d.bytes=std::size_t(in[i].triangles)*BytesPerTriangle;d.group=in[i].group;d.key=in[i].key;
            d.rigid=in[i].rigid;d.bone=d.rigid?0.f:std::numeric_limits<float>::quiet_NaN(); // the stream has no per-vertex bone: a rigid draw uses its palette root
            if(in[i].hasRoot){
                d.known=true;d.hasRoot=true;float squared=0;
                for(unsigned k=0;k<3;++k){d.at[k]=d.root[k]=in[i].root[k];const float x=d.at[k]-eye[k];squared+=x*x;}
                d.distanceSquared=squared;
            }
            bytes+=d.bytes;draws_.push_back(d);
        }
        const std::size_t budget=budgetBytes(c);
        const bool radiusOn=r.radius>0;
        if(!radiusOn&&history_.radiusSize())history_.clearRadius();
        const auto tuning=S::active();
        if(radiusOn||(budget&&history_.shouldRank(bytes,budget,tuning))){
            const S::Radius radius{float(r.radius),eye,true,true};
            S::choose(draws_,scratch_,budget,history_,false,origin,tuning,radiusOn?&radius:nullptr);
            for(const auto& d:draws_)keep[d.index]=d.keep;
            r.mode=Mode::Choose;
        }else if(budget&&bytes>budget){
            capped_.clear();
            for(const auto& d:draws_){
                NorthlightReplayShadowPolicy::Candidate item;item.index=d.index;item.bytes=d.bytes;item.known=d.known;item.distanceSquared=d.distanceSquared;
                capped_.push_back(item);
            }
            NorthlightReplayShadowPolicy::choose(capped_,budget);
            for(const auto& item:capped_)keep[item.index]=item.keep;
            r.mode=Mode::Cap;
        }else if(budget)history_.keptAll();
        else history_.clear();
        for(const char k:keep)r.selected+=k!=0;
        return r;
    }
};
}
