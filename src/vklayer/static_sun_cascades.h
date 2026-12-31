#pragma once
// Vulkan layer sun cascades laid out as the D3D9 renderer lays them out: quantised direction,
// pivot correction behind a jump-stable anchor, texel-snapped frames and the shared refresh decision.
// Pure (no Vulkan): the caller rasterises a map only when `render` is set and keeps it otherwise.
#include "../world/world_math.h"
#include "../world/shadow_transition.h"
#include "../world/shadow_transition_math.h"
#include "../shadows/cascade_anchor.h"
#include "../shadows/actor_shadow_map.h"
#include "../shadows/shadow_pivot.h"
#include "../shadows/directional_refresh.h"
#include "../shadows/flight_shadow.h"
#include <limits>
#include <cstring>
#include <string>
namespace nlvk {
using SunMatrixRows=float[4][4];
// Texels of the 1024 map the eye may drift from a kept map's frame before it is redrawn (D3D9: 128 of a 1280 cache).
constexpr long SunCascadeMargin=64;
inline long sunCascadeMargin(uint32_t mapSize){return std::max<long>(1,long(mapSize)/16);}
// Light-matrix rows in the layer's format: x/extent, y/extent, z/depth span + .5, then the anchor point
// whose x/y/z coordinates in the frame are the snapped origin (the resolver subtracts it from the world position).
inline void sunRowsFromFrame(const NorthlightWorldMath::ShadowFrame& f,float extent,SunMatrixRows rows){
    using namespace NorthlightGI;
    const Vec3 anchor=f.x*f.cx+f.y*f.cy+f.z*f.cz;
    const float values[4][4]={
        {f.x.x/extent,f.x.y/extent,f.x.z/extent,0.f},
        {f.y.x/extent,f.y.y/extent,f.y.z/extent,0.f},
        {f.z.x*NorthlightWorldMath::InverseShadowDepth,f.z.y*NorthlightWorldMath::InverseShadowDepth,f.z.z*NorthlightWorldMath::InverseShadowDepth,.5f},
        {anchor.x,anchor.y,anchor.z,0.f}};
    std::memcpy(rows,values,sizeof values);
}
struct SunCascade {
    bool valid=false;                 // a map was rendered with `frame` and is still the one bound
    NorthlightGI::Vec3 direction;
    NorthlightWorldMath::ShadowFrame frame;
    float radius=0.f;
    NorthlightQuality::ShadowMapReuse reuse;   // matrix = the rendered rows, row-major 4x4
};
// The one-second crossfade of a cascade's static occlusion across a direction step (D3D9: NorthlightWorldShadowTransition::Slot).
struct SunFade {
    NorthlightShadowTransition::Slot slot;
    NorthlightWorldMath::ShadowFrame previous;   // the old map's frame, valid while slot.fading()
    float previousRadius=0.f;
    float previousMatrix[16]{};
};
struct SunCascadeState {
    NorthlightCascadeAnchor::Anchor anchor;
    NorthlightShadowPivot::OrbitEstimate<NorthlightGI::Vec3> pivotOrbit;
    NorthlightShadowPivot::State pivotState;
    float pivotDistance=12.f;
    float rawPivot[3]={};bool rawPivotValid=false; // D3D9's raw shadow pivot (the actor selection's origin), before the jump-stable anchor
    SunCascade cascade[2];
    SunFade fade[2];
    unsigned passes=0;                // sun passes recorded; the cadence counter
    std::string map;
    // Flight coverage of the far cascade. Terrain ground and reach arrive with step 11 (NaN and 0 keep FarRadius).
    float farRadius=NorthlightShadowCascades::FarRadius;
    float terrainGround=std::numeric_limits<float>::quiet_NaN(),terrainReach=0.f;
    bool logged=false;unsigned lastLog=0;
    void reset(){anchor.reset();pivotOrbit.reset();pivotState=NorthlightShadowPivot::State();pivotDistance=12.f;cascade[0]=cascade[1]=SunCascade();fade[0]=fade[1]=SunFade();
        farRadius=NorthlightShadowCascades::FarRadius;}
    // True at most once per 600 presents, whichever present the sun pass happens to run on.
    bool logDue(unsigned present){if(logged&&present-lastLog<600u)return false;logged=true;lastLog=present;return true;}
};
// D3D9's shadowPivot() then the jump-stable anchor: orbit estimate, then snap/self correction when enabled.
inline NorthlightGI::Vec3 sunCascadePivot(SunCascadeState& s,const float eye[3],const float forward[3],bool pivotCorrection,
                                          unsigned nowMs,const char* map,const float* selfAt=nullptr){
    using namespace NorthlightGI;
    const bool newMap=s.map!=map;if(newMap){s.map=map;s.reset();}
    const Vec3 camera(eye[0],eye[1],eye[2]);
    Vec3 axis(forward[0],forward[1],forward[2]);
    const float length=std::sqrt(dot(axis,axis));
    Vec3 pivot=camera;
    if(length>1e-6f){
        axis=axis*(1.f/length);
        s.pivotOrbit.update(camera,axis,s.pivotDistance);
        s.pivotDistance=NorthlightShadowPivot::correct(pivotCorrection,s.pivotState,&camera.x,&axis.x,s.pivotDistance,selfAt);
        pivot=camera+axis*s.pivotDistance;
    }
    s.rawPivot[0]=pivot.x;s.rawPivot[1]=pivot.y;s.rawPivot[2]=pivot.z;s.rawPivotValid=true;
    return s.anchor.update(pivot,camera,nowMs,newMap);
}
// D3D9's flightCoverage(cascadePivot, map): the far cascade's centre and radius.
inline NorthlightFlightShadow::Coverage sunFarCoverage(SunCascadeState& s,NorthlightGI::Vec3 pivot){
    const auto coverage=NorthlightFlightShadow::coverage(pivot,s.terrainGround,s.terrainReach,s.farRadius);
    s.farRadius=coverage.radius;return coverage;
}
struct SunCascadeInput {
    unsigned cascade=0;               // 0 near, 1 far
    NorthlightGI::Vec3 center,rawSun;
    float radius=NorthlightShadowCascades::NearRadius;
    uint32_t mapSize=1024;
    unsigned directionSteps=2048,nearInterval=1,farInterval=1;
    bool actorShadows=false,mapUsable=true,nearRenderedFresh=false,fading=false;
    bool alignFarShadows=false;unsigned presentFrame=0;
    bool quantized=false;             // rawSun is already on the direction lattice (the fade slot hands one back)
};
struct SunCascadePlan {
    bool render=true;
    char action='R';
    const char* reason=nullptr;
    unsigned interval=1;
    NorthlightGI::Vec3 direction;
    SunMatrixRows rows{};
};
inline bool sunDirectionChanged(NorthlightGI::Vec3 a,NorthlightGI::Vec3 b){
    return std::fabs(a.x-b.x)>1e-6f||std::fabs(a.y-b.y)>1e-6f||std::fabs(a.z-b.z)>1e-6f;
}
// One cascade of one frame. On render the caller rasterises plan.rows and the state keeps them;
// otherwise plan.rows are the kept map's rows and the caller draws nothing.
inline SunCascadePlan planSunCascade(SunCascadeState& s,const SunCascadeInput& in){
    SunCascadePlan plan;
    auto& c=s.cascade[in.cascade&1];
    plan.direction=in.quantized?in.rawSun:NorthlightWorldMath::quantizeDirection(in.rawSun,float(in.directionSteps));
    const auto frame=NorthlightWorldMath::shadowFrame(in.center,plan.direction,in.radius,in.mapSize);
    const bool valid=c.valid&&in.mapUsable;
    const auto placement=NorthlightWorldMath::shadowCachePlacement(frame,c.frame,valid,
        valid&&!sunDirectionChanged(c.direction,plan.direction),sunCascadeMargin(in.mapSize));
    plan.reason=placement.reason;
    NorthlightDirectionalRefresh::Input refresh;
    refresh.farCascade=in.cascade==1;refresh.actorShadows=in.actorShadows;
    refresh.nearInterval=in.nearInterval;refresh.farInterval=in.farInterval;
    refresh.alignFarShadows=in.alignFarShadows;refresh.presentFrame=in.presentFrame;refresh.shadowPasses=s.passes;
    refresh.nearRenderedFresh=in.nearRenderedFresh;refresh.reasonPending=plan.reason!=nullptr;refresh.keyValid=valid;
    refresh.fading=in.fading;
    // The layer has no actor-map environment split, so the near cascade never splits.
    const auto decision=NorthlightDirectionalRefresh::decide(refresh,c.reuse,[]{return false;});
    plan.interval=decision.interval;
    plan.action=decision.action==NorthlightQuality::CascadeAction::Render?'R':decision.action==NorthlightQuality::CascadeAction::Defer?'D':'U';
    if(decision.action!=NorthlightQuality::CascadeAction::Render&&valid){
        plan.render=false;std::memcpy(plan.rows,c.reuse.matrix,sizeof plan.rows);return plan;
    }
    plan.render=true;plan.action='R';
    sunRowsFromFrame(frame,in.radius,plan.rows);
    c.reuse.begin(decision.interval);
    c.reuse.commit(decision.interval,s.passes,&plan.rows[0][0]);
    c.valid=true;c.direction=plan.direction;c.frame=frame;c.radius=in.radius;
    return plan;
}
// The queue world passes reach. A device image every world pass shares is ordered only by one queue's
// submission order, so it is used once world work is seen on a queue and never after it reaches a second.
struct WorldQueueWatch {
    const void* queue=nullptr;bool split=false;
    bool shared()const{return queue&&!split;}
    // True when the queue is new to world work (the first, or the one that ends sharing): the caller logs it.
    bool observe(const void* next){
        if(split||next==queue)return false;
        if(queue)split=true;else queue=next;
        return true;
    }
};
// A render that failed leaves no usable map behind.
inline void sunCascadeFailed(SunCascadeState& s,unsigned cascade){s.cascade[cascade&1]=SunCascade();s.fade[cascade&1].slot.cancel();}

// D3D9's `different(a,b,e)`: the distance between two directions exceeds e.
inline bool sunDirectionJumped(NorthlightGI::Vec3 a,NorthlightGI::Vec3 b,float e){return NorthlightGI::dot(a-b,a-b)>e*e;}
inline NorthlightShadowTransition::Direction sunSlotDirection(NorthlightGI::Vec3 v){return {v.x,v.y,v.z};}
// One cascade of one frame with the direction crossfade. `before` is the kept cascade as it was before planning mutated it.
struct SunStep {
    SunCascadePlan plan;
    SunCascade before;
    bool preserve=false;              // the caller keeps the old map as history before it rasterises over it
};
// Start of a cascade frame (D3D9, world_directional_pass.inl:103-111): the slot learns the quantised direction and whether the history
// is void (no usable kept map, a jump above .002, travel beyond the cache margin), then the plan renders its committed direction.
inline SunStep beginSunCascade(SunCascadeState& s,SunCascadeInput in,uint32_t nowMs){
    using namespace NorthlightGI;
    auto& c=s.cascade[in.cascade&1];
    auto& slot=s.fade[in.cascade&1].slot;
    Vec3 desired=NorthlightWorldMath::quantizeDirection(in.rawSun,float(in.directionSteps));
    bool cancel=!(c.valid&&in.mapUsable);
    if(!cancel){
        long ox=0,oy=0;float dz=0;
        const auto basis=NorthlightWorldMath::shadowFrame(in.center,c.direction,in.radius,in.mapSize);
        const long margin=sunCascadeMargin(in.mapSize);
        cancel=sunDirectionJumped(c.direction,desired,.002f)||!NorthlightWorldMath::cacheOffset(basis,c.frame,ox,oy,dz)||
               std::labs(ox)>margin||std::labs(oy)>margin;
        if(!cancel&&in.cascade==1&&!in.fading&&!slot.fading()&&
           NorthlightWorldMath::retainFarDirection(c.direction,in.rawSun,desired,basis.texel))desired=c.direction;
    }
    slot.request(sunSlotDirection(desired),nowMs,cancel);
    const auto render=slot.renderDirection();
    SunStep step;
    step.before=c;
    in.rawSun=Vec3(render.x,render.y,render.z);in.quantized=true;
    step.plan=planSunCascade(s,in);
    step.preserve=step.plan.render&&step.before.valid&&sunDirectionChanged(step.before.direction,step.plan.direction)&&slot.canPreserveHistory();
    return step;
}
// After the render succeeded (or none was needed). True while the cascade fades; historyReady = the old map was preserved.
inline bool finishSunCascade(SunCascadeState& s,unsigned cascade,const SunStep& step,uint32_t nowMs,bool historyReady){
    auto& f=s.fade[cascade&1];
    if(!step.plan.render)return f.slot.fading();
    // Only a changed-direction render with its old map preserved may start a fade; commit() keeps a same-direction redraw from restarting one.
    if(f.slot.commit(sunSlotDirection(step.plan.direction),nowMs,step.preserve&&historyReady)&&f.slot.fading()&&step.preserve){
        f.previous=step.before.frame;
        f.previousRadius=step.before.radius>0.f?step.before.radius:f.previous.texel*512.f;
        NorthlightWorldMath::shadowMatrixFrom(f.previous,f.previousRadius,f.previousMatrix);
    }
    return f.slot.fading();
}
}
