#pragma once
// Vulkan layer sun cascades laid out as the D3D9 renderer lays them out: quantised direction,
// pivot correction behind a jump-stable anchor, texel-snapped frames and the shared refresh decision.
// Pure (no Vulkan): the caller rasterises a map only when `render` is set and keeps it otherwise.
#include "../world/world_math.h"
#include "../shadows/cascade_anchor.h"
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
    NorthlightQuality::ShadowMapReuse reuse;   // matrix = the rendered rows, row-major 4x4
};
struct SunCascadeState {
    NorthlightCascadeAnchor::Anchor anchor;
    NorthlightShadowPivot::State pivotState;
    float pivotDistance=12.f;
    SunCascade cascade[2];
    unsigned passes=0;                // sun passes recorded; the cadence counter
    std::string map;
    // Flight coverage of the far cascade. Terrain ground and reach arrive with step 11 (NaN and 0 keep FarRadius).
    float farRadius=NorthlightShadowCascades::FarRadius;
    float terrainGround=std::numeric_limits<float>::quiet_NaN(),terrainReach=0.f;
    bool logged=false;unsigned lastLog=0;
    void reset(){anchor.reset();pivotState=NorthlightShadowPivot::State();pivotDistance=12.f;cascade[0]=cascade[1]=SunCascade();
        farRadius=NorthlightShadowCascades::FarRadius;}
    // True at most once per 600 presents, whichever present the sun pass happens to run on.
    bool logDue(unsigned present){if(logged&&present-lastLog<600u)return false;logged=true;lastLog=present;return true;}
};
// D3D9's shadowPivot() then the jump-stable anchor. selfAt is null: the layer captures no self position.
inline NorthlightGI::Vec3 sunCascadePivot(SunCascadeState& s,const float eye[3],const float forward[3],bool pivotCorrection,
                                          unsigned nowMs,const char* map){
    using namespace NorthlightGI;
    const bool newMap=s.map!=map;if(newMap){s.map=map;s.reset();}
    const Vec3 camera(eye[0],eye[1],eye[2]);
    Vec3 axis(forward[0],forward[1],forward[2]);
    const float length=std::sqrt(dot(axis,axis));
    Vec3 pivot=camera;
    if(length>1e-6f){
        axis=axis*(1.f/length);
        s.pivotDistance=NorthlightShadowPivot::correct(pivotCorrection,s.pivotState,&camera.x,&axis.x,s.pivotDistance,nullptr);
        pivot=camera+axis*s.pivotDistance;
    }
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
    unsigned directionSteps=2048,nearInterval=1,farInterval=1;
    bool actorShadows=false,mapUsable=true,nearRenderedFresh=false,fading=false;
    bool alignFarShadows=false;unsigned presentFrame=0;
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
    plan.direction=NorthlightWorldMath::quantizeDirection(in.rawSun,float(in.directionSteps));
    const auto frame=NorthlightWorldMath::shadowFrame(in.center,plan.direction,in.radius);
    const bool valid=c.valid&&in.mapUsable;
    const auto placement=NorthlightWorldMath::shadowCachePlacement(frame,c.frame,valid,
        valid&&!sunDirectionChanged(c.direction,plan.direction),SunCascadeMargin);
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
    c.valid=true;c.direction=plan.direction;c.frame=frame;
    return plan;
}
// A render that failed leaves no usable map behind.
inline void sunCascadeFailed(SunCascadeState& s,unsigned cascade){s.cascade[cascade&1]=SunCascade();}
}
