#pragma once
// Portable per-light point-shadow refresh scheduling, shared by the D3D9 renderer and the
// D3D11 and Vulkan hosts. Pure decisions over RefreshSchedule/FaceCycle state.
#include "point_light_shadow.h"
#include "shadow_refresh_budget.h"
namespace NorthlightPointShadow {
struct HoldInput {
    const RefreshSchedule* previous=nullptr;
    uint32_t now=0,refreshMs=0,frame=0;
    size_t replayCount=0;
    unsigned slot=0;
    long screenArea=0;uint64_t fullArea=0;
    bool previouslyHeld=false,smallMotion=false,lightChanged=false,adaptiveRefresh=false,adaptiveMotionEnabled=false;
};
// Charge completed submissions rather than guessing GPU cost from the
// number of lights. A compatible refresh may move by one frame, never two.
inline bool spreadRefresh(unsigned cpuBudgetMs,unsigned replays,uint64_t triangles,bool heldLastFrame,
                          bool lightChanged,uint32_t age,uint32_t period){
    if(!cpuBudgetMs||heldLastFrame||lightChanged||age>=period+33u)return false;
    return replays>=2048u||triangles>=4000000ull;
}
struct Hold {bool hold=false,adaptive=false,adaptiveMotion=false;uint32_t age=0,period=0;};
enum class HeldUpdate { Default, Refresh, Reuse };
// Rotate whole maps by stable slot in large crowds. The host checks content,
// resources and six-face mode before entering this path. A deadline or a pose
// change overrides both the phase and the usual one-frame budget extension.
inline HeldUpdate heldMapUpdate(const HoldInput& in,const NorthlightLocalLights::Light& light,
                                uint64_t generation,bool terrainChanged,unsigned budgetMs,bool crowded){
    if(!heldEmitter(light)||!budgetMs||!in.frame||!crowded||in.refreshMs>33)
        return HeldUpdate::Default;
    const auto* previous=in.previous;
    if(!previous||!previous->complete||!previous->usable||terrainChanged||previous->generation!=generation||
       !light.sourceId||!heldEmitter(previous->light)||previous->light.sourceId!=light.sourceId||
       previous->light.kind!=light.kind||previous->light.attenuationEnd!=light.attenuationEnd||
       (in.lightChanged&&!in.smallMotion))return HeldUpdate::Refresh;
    // At 256 texels per face, bound the shift to half a far-plane texel
    // and at most four hundredths of a yard. Compare to the last draw
    // so successive small steps accumulate while a cube is held.
    const float limit=std::min(.04f,light.attenuationEnd/256.f);
    float shift=0;
    for(unsigned i=0;i<3;++i){
        const float delta=light.position[i]-previous->light.position[i];
        shift+=delta*delta;
    }
    if(!(shift<=limit*limit)||in.now-previous->updatedAt>=66u)return HeldUpdate::Refresh;
    return (in.frame%5u+in.slot%5u)%5u?HeldUpdate::Reuse:HeldUpdate::Refresh;
}
inline HeldUpdate heldUpdate(const HoldInput& in,const NorthlightLocalLights::Light& light,
                             uint64_t generation,bool terrainChanged,unsigned budgetMs){
    return heldMapUpdate(in,light,generation,terrainChanged,budgetMs,in.replayCount>=256);
}
// A grouped or indirect draw can cover many actors. Use the number of
// attached shadow requests instead of a D3D9 replay count on these hosts.
inline constexpr unsigned HeldCrowd=8;
inline HeldUpdate groupedHeldUpdate(const RefreshSchedule& previous,const NorthlightLocalLights::Light& light,
                                    uint32_t now,uint32_t frame,unsigned slot,unsigned attached,
                                    unsigned refreshMs,unsigned budgetMs){
    HoldInput in;
    in.previous=&previous;in.now=now;in.frame=frame;in.slot=slot;in.refreshMs=refreshMs;
    in.lightChanged=!sameCube(previous.light,light);
    in.smallMotion=in.lightChanged&&smallNativeCubeMotion(previous.light,light)&&
        !((previous.light.flags|light.flags)&NorthlightLocalLights::GlassEmitter);
    return heldMapUpdate(in,light,previous.generation,false,budgetMs,attached>=HeldCrowd);
}
// Pack only the updates into draw batches, retaining the physical slice
// of every reused cube even if the selection order changed this frame.
struct HeldCubeBatch {
    std::array<RefreshSchedule,MaxLights> history{};
    std::array<unsigned,MaxLights> physical{},draw{};
    unsigned count=0;
    uint32_t frame=0;
    void reset(){for(auto& old:history)old.invalidate();}
    void contiguous(unsigned size){
        count=size;
        for(unsigned i=0;i<size;++i)physical[i]=draw[i]=i;
        reset();
    }
    void prepare(const NorthlightLocalLights::Light* lights,unsigned size,uint32_t now,
                 unsigned refreshMs,unsigned budgetMs){
        ++frame;
        unsigned attached=0;
        if(budgetMs&&refreshMs<=33)for(unsigned i=0;i<size;++i)attached+=heldEmitter(lights[i]);
        if(attached<HeldCrowd){contiguous(size);return;}
        const auto bindings=bindCubes(size,size,[&](unsigned i,unsigned slot){
            return heldEmitter(lights[i])&&history[slot].complete&&
                   lights[i].sourceId==history[slot].light.sourceId;
        });
        count=0;
        for(unsigned i=0;i<size;++i){
            const auto slot=physical[i]=bindings.slot[i];
            auto& previous=history[slot];
            if(bindings.hit[i]&&groupedHeldUpdate(previous,lights[i],now,frame,slot,attached,
                                                   refreshMs,budgetMs)==HeldUpdate::Reuse)continue;
            draw[count++]=i;
        }
        // A full refresh can use the original contiguous views, also after
        // a view allocation failure. No indirection survives this path.
        if(count==size)for(unsigned i=0;i<size;++i)physical[i]=i;
        for(unsigned i=0;i<count;++i){
            const unsigned index=draw[i];
            history[physical[index]].commit(now,lights[index],0);
        }
        for(unsigned i=size;i<MaxLights;++i)history[i].invalidate();
    }
};
// A due, complete, compatible cube may keep its previous faces for one more frame.
// The caller decides eligibility (D3D9 resources, replays, faces per frame) first.
inline Hold holdDecision(const HoldInput& in,const NorthlightShadowRefreshBudget& budget){
    Hold h;
    h.age=in.now-in.previous->updatedAt;
    h.period=RefreshSchedule::period(in.replayCount,in.refreshMs);
    h.adaptiveMotion=in.adaptiveRefresh&&in.smallMotion&&in.adaptiveMotionEnabled&&
        holdSmallMovingCube(in.previouslyHeld,h.age,in.frame,in.slot,in.screenArea,in.fullArea,h.period,
            in.replayCount>=256&&budget.exhausted());
    h.adaptive=h.adaptiveMotion||(in.adaptiveRefresh&&!in.lightChanged&&
        holdSmallCube(in.previouslyHeld,h.age,in.frame,in.slot,in.screenArea,in.fullArea));
    h.hold=h.adaptive||(in.smallMotion&&!in.previouslyHeld&&h.age<h.period)||budget.mayHold(in.previouslyHeld,h.age,h.period);
    return h;
}
struct FaceChoice {unsigned faces=63;bool cycling=false;};
// Faces to draw this refresh. A same-light usable cube cycles groups (PointShadowFacesPerFrame<6); anything
// else draws all six and invalidates first. `cacheMatches`: the static cache is valid for this light's source.
inline FaceChoice chooseFaces(RefreshSchedule& schedule,FaceCycle& cycle,unsigned perFrame,const unsigned (&weights)[6],
                              bool lightChanged,bool cacheMatches,uint32_t now,uint64_t meshGeneration){
    FaceChoice c;
    c.cycling=perFrame<6&&schedule.usable&&!lightChanged&&cacheMatches;
    if(c.cycling){if(!cycle.active())cycle.start(perFrame,weights,now,meshGeneration);
        c.faces=cycle.mask();schedule.stale();} /* a face failure afterwards invalidates the whole cube */
    else{cycle.reset();schedule.invalidate();}
    return c;
}
// A newly visible cube can replay the crowd on all six faces: keep two first renders out of one crowded frame.
inline unsigned coldCubeLimit(bool withReplays,size_t replayCount){return withReplays&&replayCount>=256?1u:2u;}
inline bool deferCold(bool cold,unsigned coldCubes,unsigned limit){return cold&&coldCubes>=limit;}
// A held light's own holder (hand, torch shaft) sits inside this radius and is not a caster.
inline float attachedInner(const NorthlightLocalLights::Light& light,unsigned attachedShadowInner){
    const float gap=attachedShadowInner*.01f;
    return (light.flags&NorthlightLocalLights::Attached)&&gap<light.attenuationEnd?gap:0.f;
}
}
