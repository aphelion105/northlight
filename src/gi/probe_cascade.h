#pragma once
#include "world_probe_progress.h"
#include "gi_solve_pool.h"
#include "probe_local_visibility.h"

namespace NorthlightGI {
// A second static cascade advances with near publications and fills idle solve time. It owns separate keys/cache;
// actor corrections and full ray counts remain exclusive to the near grid.
inline constexpr unsigned ProbeCascadeCount=2;
inline constexpr float CoarseProbeScale=4.f;
inline constexpr float CoarseProbeVisibilityReach=LocalProbeVisibility::Reach*CoarseProbeScale;
inline bool coarseProbeSupported(Vec3 p,Vec3 geometryCenter,float radius){
    const Vec3 d=p-geometryCenter;
    // Keep the entire local visibility cell inside the loaded geometry crop.
    return std::fabs(d.x)+CoarseProbeVisibilityReach<=radius&&std::fabs(d.y)+CoarseProbeVisibilityReach<=radius&&
        std::fabs(d.z)+CoarseProbeVisibilityReach<=320;
}
inline Probe solveCoarseRadiance(const BVH& bvh,ProbeGridKey key,Vec3 position,
                                const PreparedLighting& light,unsigned rays){
    return solveProbePrepared(bvh,position,light,std::max(8u,rays/4),probeSeed(key)^0x9e3779b9u);
}
inline Probe solveCoarseProbe(const BVH& bvh,ProbeGridKey key,Vec3 position,
                             const PreparedLighting& light,unsigned rays){
    auto value=solveCoarseRadiance(bvh,key,position,light,rays);
    if(value.valid)value.localVisibility=LocalProbeVisibility::build(bvh,position,CoarseProbeVisibilityReach);
    return value;
}
class CoarseProbeLayer {
    ProbeCache cache_;
    std::shared_ptr<const std::vector<ProbeAtlasEntry>> displayed_;
    std::string map_;
    uint64_t generation_=0;
    Vec3 completedOrigin_;
    bool complete_=false;
public:
    auto atlas(const std::string& map)const{return map==map_?displayed_:nullptr;}
    bool completeFor(Vec3 camera)const{
        const auto o=probeWindowOrigin(camera/CoarseProbeScale);
        return complete_&&o.x==completedOrigin_.x&&o.y==completedOrigin_.y&&o.z==completedOrigin_.z;
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        cache_.accountMemory(memory);
        if(displayed_&&memory.visit(displayed_.get()))accountProbeAtlas(memory,*displayed_);
    }
    // With a pool, Cancel must be thread-safe. Every solve checks it
    // immediately before tracing. Only the owner accesses the cache, clock
    // and publication callbacks. Call without the request mutex held.
    template<class Cancel,class Publish,class Clock>
    void run(Vec3 camera,Vec3 center,float radius,const BVH& bvh,const PreparedLighting& light,
             unsigned rays,uint64_t generation,const std::string& map,Cancel cancel,Publish publish,Clock clock,unsigned maxNew=0,SolvePool* pool=nullptr){
        if(generation_!=generation||map_!=map){
            cache_.clear();complete_=false;generation_=generation;
            if(map_!=map)displayed_.reset();map_=map;
        }
        if(completeFor(camera))return;
        complete_=false;
        unsigned added=0;
        const auto origin=probeWindowOrigin(camera/CoarseProbeScale);
        const auto order=probeSolveOrder(camera/CoarseProbeScale);
        uint32_t last=clock();bool dirty=false;
        auto flush=[&]{
            if(!dirty)return;
            auto next=std::make_shared<std::vector<ProbeAtlasEntry>>(cache_.atlas());
            if(displayed_)retainProbeDisplayFallback(*next,*displayed_);
            displayed_=std::move(next);dirty=false;last=clock();publish(displayed_);
        };
        if(pool&&pool->helpers()){
            // One wave, bounded by the active solvers and the remaining
            // budget. The quality setting permits up to four solvers.
            struct Slot {ProbeGridKey key;Vec3 point;Probe probe;bool ready=false;};
            std::array<Slot,4> slots{};
            const unsigned width=std::min(4u,pool->helpers()+1);
            size_t cursor=0;
            while(cursor<order.size()){
                unsigned count=0;
                while(cursor<order.size()&&count<width&&(!maxNew||count<maxNew-added)){
                    if(cancel()){flush();return;}
                    const auto q=probeWindowPosition(origin,order[cursor]),p=q*CoarseProbeScale;
                    ProbeGridKey key;
                    if(!probeGridKey(q,key)||!coarseProbeSupported(p,center,radius)){++cursor;continue;}
                    if(cache_.contains(key)){
                        // Earlier insertions may evict this hit. Revisit it
                        // after the wave in that case, preserving serial LRU.
                        if(count&&cache_.size()+count>cache_.capacity())break;
                        ++cursor;continue;
                    }
                    // Extreme float coordinates can alias adjacent cells.
                    bool duplicate=false;
                    for(unsigned i=0;i<count;++i)if(slots[i].key==key){duplicate=true;break;}
                    if(duplicate)break;
                    auto& slot=slots[count++];slot.key=key;slot.point=p;slot.ready=false;++cursor;
                }
                if(!count)break;
                const auto solve=[&](size_t i){
                    if(cancel())return;
                    auto& slot=slots[i];
                    slot.probe=solveCoarseProbe(bvh,slot.key,slot.point,light,rays);
                    slot.ready=true;
                };
                if(count==1)solve(0);else pool->run(count,solve);
                // The pool joins even on exceptions. Supersession while
                // tracing must not advance the old window to completion.
                for(unsigned i=0;i<count;++i){
                    const auto& slot=slots[i];
                    if(!slot.ready||cancel()){flush();return;}
                    cache_.putMissing(slot.key,slot.probe);dirty=true;
                    if(maxNew&&++added>=maxNew){flush();return;}
                    if(uint32_t(clock()-last)>=100)flush();
                }
            }
        }else for(unsigned i:order){
            // Check supersession before every solve, including budgeted slices.
            if(cancel()){flush();return;}
            const auto q=probeWindowPosition(origin,i),p=q*CoarseProbeScale;
            ProbeGridKey key;if(!probeGridKey(q,key))continue;
            if(!coarseProbeSupported(p,center,radius)||cache_.contains(key))continue;
            cache_.putMissing(key,solveCoarseProbe(bvh,key,p,light,rays));dirty=true;
            // Budget actual solves, not cached or unsupported cells. A moving
            // camera may interrupt every full pass before reaching this point.
            if(maxNew&&++added>=maxNew){flush();return;}
            if(uint32_t(clock()-last)>=100)flush();
        }
        flush();if(pool&&pool->helpers()&&cancel())return;completedOrigin_=origin;complete_=true;
    }
};
}
