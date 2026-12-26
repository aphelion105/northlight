#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <vector>

#include "../core/gpu_budget.h"
#include "../core/replay_mapped_read.h"
#include "../replay/palette_root.h"
#include "../replay/replay_shadow_policy.h"
#include "../shadows/actor_shadow_map.h"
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
// The world directions of bone 0's x, y and z axes, one after the other, from the same registers.
inline void paletteAxes(const unsigned char* rows,const float* inverseView,float* axes){
    float values[12];
    std::memcpy(values,rows,sizeof values);
    for(unsigned axis=0;axis<3;++axis)for(unsigned w=0;w<3;++w)
        axes[3*axis+w]=values[axis]*inverseView[w]+values[4+axis]*inverseView[4+w]+values[8+axis]*inverseView[8+w];
}
struct PalettePose {unsigned char rows[48]={};bool readable=false;float root[3]={},axes[9]={};};
struct PaletteReads {
    static constexpr std::uint32_t None=~0u;
    std::vector<PalettePose> poses;
    std::vector<std::uint32_t> poseOf;   // per instance
    // Null when the instance has no readable root.
    const PalettePose* pose(std::size_t instance)const{
        const auto index=poseOf[instance];
        return index!=None&&poses[index].readable?&poses[index]:nullptr;
    }
};
// The root and axes of many instances. `bones` holds the address of each one's bone index, null when unreadable, and
// `locate(instance, bone)` returns the address of its palette or null.
// Single reads of the client's video memory are slow, so they are grouped and each palette is read once.
template<class Locate> PaletteReads readPalettes(const std::vector<const unsigned char*>& bones,const float* inverseView,Locate&& locate){
    PaletteReads out;
    out.poseOf.assign(bones.size(),PaletteReads::None);
    std::vector<std::uint32_t> values(bones.size(),0);
    std::vector<NorthlightMappedRead::Piece> pieces;
    pieces.reserve(bones.size());
    for(std::size_t i=0;i<bones.size();++i)if(bones[i])pieces.push_back({bones[i],&values[i]});
    NorthlightMappedRead::gather<4>(pieces);
    std::vector<const unsigned char*> palettes;
    std::unordered_map<const unsigned char*,std::uint32_t> known;
    for(std::size_t i=0;i<bones.size();++i){
        const unsigned char* bytes=values[i]?locate(i,values[i]):nullptr;
        if(!bytes)continue;
        const auto [entry,added]=known.try_emplace(bytes,std::uint32_t(palettes.size()));
        if(added)palettes.push_back(bytes);
        out.poseOf[i]=entry->second;
    }
    out.poses.resize(palettes.size());
    pieces.clear();
    for(std::size_t i=0;i<palettes.size();++i)pieces.push_back({palettes[i],out.poses[i].rows});
    NorthlightMappedRead::gather<sizeof(PalettePose::rows)>(pieces);
    for(auto& pose:out.poses){
        pose.readable=paletteRoot(pose.rows,inverseView,pose.root);
        if(pose.readable)paletteAxes(pose.rows,inverseView,pose.axes);
    }
    return out;
}
// D3D9 tests each caster's bounds against Inset and Stay of the actor map; the stream carries only the palette root, so the
// root is tested against those limits minus DetailRootMargin yards of body (decisions log, task 4.2).
constexpr float DetailRootMargin=2.f;
// The fields of an indirect draw command the host reads: instanceCount at +4, firstInstance at +16 (indexed) or +12.
struct IndirectCommand {std::uint32_t instances=0,firstInstance=0;};
inline IndirectCommand indirectCommand(const unsigned char* bytes,bool indexed){
    IndirectCommand c;
    std::memcpy(&c.instances,bytes+4,4);
    std::memcpy(&c.firstInstance,bytes+(indexed?16:12),4);
    return c;
}
// Whether a world-space palette root lies in the detail map (column-major world-to-clip matrix); stay widens the limit
// to Stay for a caster already in the map.
inline bool detailInside(const float root[3],const float* detailMatrix,bool stay){
    float c[3];
    for(unsigned axis=0;axis<3;++axis)c[axis]=root[0]*detailMatrix[axis]+root[1]*detailMatrix[4+axis]+root[2]*detailMatrix[8+axis]+detailMatrix[12+axis];
    const float limit=(stay?NorthlightActorShadowMap::Stay:NorthlightActorShadowMap::Inset)-DetailRootMargin/NorthlightActorShadowMap::Radius;
    return std::max(std::fabs(c[0]),std::fabs(c[1]))<=limit&&c[2]>0&&c[2]<1;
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
