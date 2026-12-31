#pragma once
// Which lamps light at least one surface the camera can see, so hidden lamps do not use up LocalLightLimit.
// Looks in every direction from a camera position, so a fast turn needs no new answer. Uses the cached world only.
#include "world_gi.h"
#include "../lights/local_light_selection.h"
#include "../lights/world_local_lights.h"
#include "../shadows/shadow_pivot.h"
#include "region_retry.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nlvk::lampsight {
using NorthlightGI::Vec3;
inline constexpr unsigned Rays=16384,LampRays=32;
inline constexpr float RayLength=256.f,Fine=2.f,Coarse=8.f;

inline std::uint64_t cell(float x,float y,float z,float size){
    const auto part=[&](float v){return std::uint64_t(std::int64_t(std::floor(v/size))+(1<<20))&0x1fffff;};
    return part(x)<<42|part(y)<<21|part(z);
}
// At 36 yards the mean spacing of the camera rays is about one yard
// (36 * sqrt(4*pi/Rays)). Farther away, keep radius overlaps for fast turns.
inline constexpr float PathRange=36.f,SurfaceOffset=.02f;

// Start inside the bulb. Only its own tagged housing can be transparent here.
inline NorthlightGI::RayHit traceLamp(const NorthlightGI::BVH& world,Vec3 at,std::uint64_t id,Vec3 dir,float end){
    const auto& scene=world.scene();
    float start=.01f;
    for(unsigned i=0;start<end;++i){
        const auto h=world.tracePlane(at,dir,start,end);
        if(!h.hit||!id||i==16)return h;
        const auto material=scene.triangles[h.triangle].material;
        if(material>=scene.materials.size()||scene.materials[material].lampSourceId!=id)return h;
        start=h.distance+.002f;
    }
    return {};
}
struct Eye {
    Vec3 position;
    bool enclosed=false;
    struct Surface {Vec3 point,normal;};
    std::vector<Surface> points;         // one seen point per Fine cell
    std::vector<std::uint64_t> coarse;   // sorted Coarse cells that hold a point
    std::vector<std::uint64_t> hidden;   // sorted ids of the tested lamps that light none of the points

    bool lights(const NorthlightGI::BVH& world,const NorthlightLocalLights::Light& light,Vec3 at,bool checkPath)const{
        const float reach=light.attenuationEnd+Fine*.5f,limit=reach*reach;
        for(const auto& s:points){
            const auto d=s.point-at;
            if(dot(d,d)>limit)continue;
            if(!checkPath)return true;
            // End on the camera side so a thin wall still blocks a lamp behind it.
            const auto path=d+s.normal*SurfaceOffset;
            if(!traceLamp(world,at,light.sourceId,path,std::sqrt(dot(path,path))).hit)return true;
        }
        return false;
    }
    // Quick test for the few lights that move. May say yes for a surface just out of reach.
    bool nearSurface(const NorthlightLocalLights::Light& light)const{
        const float r=light.attenuationEnd;
        if(!(r<=4*Coarse))return true;
        const auto& p=light.position;
        for(float x=std::floor((p[0]-r)/Coarse);x<=std::floor((p[0]+r)/Coarse);++x)
            for(float y=std::floor((p[1]-r)/Coarse);y<=std::floor((p[1]+r)/Coarse);++y)
                for(float z=std::floor((p[2]-r)/Coarse);z<=std::floor((p[2]+r)/Coarse);++z)
                    if(std::binary_search(coarse.begin(),coarse.end(),cell((x+.5f)*Coarse,(y+.5f)*Coarse,(z+.5f)*Coarse,Coarse)))return true;
        return false;
    }
};
inline Vec3 spread(unsigned i,unsigned count){
    const float z=1-(2*float(i)+1)/float(count),flat=std::sqrt(std::max(0.f,1-z*z)),turn=float(std::fmod(double(i)*2.399963229728653,6.283185307179586));
    return Vec3(flat*std::cos(turn),flat*std::sin(turn),z);
}
// Looks from the lamp for surfaces it lights, then checks that the camera sees one of them.
// Finds far ground at a flat angle, which falls between the rays sent out from the camera.
inline bool lightsSeenSurface(const NorthlightGI::BVH& world,const Eye& eye,const NorthlightLocalLights::Light& lamp){
    const Vec3 at(lamp.position[0],lamp.position[1],lamp.position[2]),from=eye.position;
    const auto away=at-from;
    const bool checkPath=dot(away,away)<=PathRange*PathRange;
    if(eye.lights(world,lamp,at,checkPath))return true;
    const float farthest=RayLength+lamp.attenuationEnd;
    if(NorthlightGI::dot(away,away)>farthest*farthest)return false;
    for(unsigned i=0;i<LampRays;++i){
        const auto dir=spread(i,LampRays);
        const auto surface=checkPath?traceLamp(world,at,lamp.sourceId,dir,lamp.attenuationEnd):
                                     world.tracePlane(at,dir,.05f,lamp.attenuationEnd);
        if(!surface.hit)continue;
        if(checkPath){
            // The camera must see the same face that the lamp reached.
            if(dot(surface.geometricNormal,from-surface.position)<=0)continue;
            const auto path=surface.position+surface.geometricNormal*SurfaceOffset-from;
            if(!world.tracePlane(from,path,.2f,std::sqrt(dot(path,path))).hit)return true;
            continue;
        }
        const auto path=surface.position-from;
        const float distance=std::sqrt(NorthlightGI::dot(path,path));
        if(distance<=.5f)return true;
        const auto blocker=world.tracePlane(from,path,.2f,distance);
        if(!blocker.hit||blocker.distance>=distance-.25f)return true;
    }
    return false;
}
// False when stopped. An eye that sees nothing stays unusable: it is outside the cached world or inside a wall.
inline bool look(const NorthlightGI::BVH& world,Vec3 from,const std::vector<NorthlightLocalLights::Light>& lamps,
                 const std::atomic<bool>& stop,Eye& out){
    out={};out.position=from;
    struct Seen {std::uint64_t key;Vec3 point,normal;};
    std::vector<Seen> seen;
    seen.reserve(Rays/2);
    unsigned roomHits=0;
    for(unsigned i=0;i<Rays;++i){
        if(i%1024==0&&stop.load(std::memory_order_relaxed))return false;
        const auto hit=world.tracePlane(from,spread(i,Rays),.2f,RayLength);
        if(!hit.hit)continue;
        if(hit.distance<36.f)++roomHits;
        seen.push_back({cell(hit.position.x,hit.position.y,hit.position.z,Fine),hit.position,hit.geometricNormal});
    }
    // Count directions before merging surface cells. Allow small gaps such as windows.
    out.enclosed=roomHits*100>=Rays*99;
    std::sort(seen.begin(),seen.end(),[](const Seen& a,const Seen& b){return a.key<b.key;});
    seen.erase(std::unique(seen.begin(),seen.end(),[](const Seen& a,const Seen& b){return a.key==b.key;}),seen.end());
    if(seen.empty())return true;
    for(const auto& s:seen){out.points.push_back({s.point,s.normal});out.coarse.push_back(cell(s.point.x,s.point.y,s.point.z,Coarse));}
    std::sort(out.coarse.begin(),out.coarse.end());
    out.coarse.erase(std::unique(out.coarse.begin(),out.coarse.end()),out.coarse.end());
    for(const auto& lamp:lamps)if(!lightsSeenSurface(world,out,lamp))out.hidden.push_back(lamp.sourceId);
    std::sort(out.hidden.begin(),out.hidden.end());
    return true;
}

// Loads the world around a position. Runs on the worker, returns false when the cache has no geometry there.
using Load=std::function<bool(const std::string& map,Vec3 centre,NorthlightGI::BVH& world,const std::atomic<bool>& stop)>;

// Owned by the render thread, with one background job at a time. Lamps it cannot judge yet count as visible.
class Watcher {
public:
    // Reserve enough geometry for a trip across a square plus a camera turn.
    // The loader adds this margin to RayLength, up to the vertical extent of 320.
    static constexpr float WorldReuse=64.f;
    static constexpr float RoomReach=12.f;
    static constexpr float EyeSpacing=1.5f,OrbitSpacing=2.5f,Reach=4.f,StillYards=1.f;
    static constexpr unsigned OrbitEyes=16,BatchEyes=4,MaxEyes=64;
    static constexpr std::uint64_t StillMs=500;

    explicit Watcher(Load load):world_(std::make_shared<World>()){world_->load=std::move(load);}
    ~Watcher(){world_->stop.store(true);}   // the future's destructor then waits for the job to notice
    Watcher(const Watcher&)=delete;Watcher& operator=(const Watcher&)=delete;

    // `revision` changes whenever `lamps` changes. Returns the sorted ids of the hidden lamps.
    const std::vector<std::uint64_t>& update(const std::string& map,Vec3 eye,Vec3 forward,std::uint64_t revision,
                                             const std::vector<NorthlightLocalLights::Light>& lamps,std::uint64_t now,
                                             const NorthlightLocalLightScissor::View* view=nullptr){
        if(map!=map_){
            map_=map;eyes_.clear();chosen_.clear();hidden_.clear();geometry_.reset();
            orbit_.reset();distance_=12.f;stillSince_=now;retry_={};
        }
        collect(now);
        orbit_.update(eye,forward,distance_);
        const Vec3 pivot=eye+forward*distance_;
        if(apart(pivot,pivot_)>StillYards){pivot_=pivot;stillSince_=now;}
        if(!pending_.valid()&&!retry_.waiting(now)){
            auto wanted=missing(eye,forward,pivot,revision,now);
            if(!wanted.empty())start(std::move(wanted),revision,lamps);
        }
        choose(eye,revision);
        if(chosen_.empty())checkTransition(eye,revision,lamps,view);
        return hidden_;
    }
    // For lights that move and so are not in `lamps`.
    bool hides(const NorthlightLocalLights::Light& light)const{
        if(chosen_.empty())return false;
        for(const auto& eye:chosen_)if(eye->nearSurface(light))return false;
        return true;
    }
    std::size_t eyes()const{return chosen_.size();}
    bool busy()const{return pending_.valid();}
private:
    struct World {
        Load load;
        std::atomic<bool> stop{false};
        std::shared_ptr<const NorthlightGI::BVH> geometry;
        std::string map;
        Vec3 centre;
        bool ready=false;
    };
    struct Known {std::shared_ptr<const Eye> eye;std::uint64_t revision=0;};
    struct Answer {
        std::string map;
        std::vector<Known> eyes;
        std::shared_ptr<const NorthlightGI::BVH> geometry;
    };
    static float apart(Vec3 a,Vec3 b){const auto d=a-b;return std::sqrt(NorthlightGI::dot(d,d));}

    // A predicted orbit can cross a wall even when the actual camera cannot.
    bool reachable(Vec3 at,Vec3 sample,float range)const{
        const float distance=apart(at,sample);
        if(distance>=range||!geometry_)return false;
        constexpr float epsilon=.02f;
        return distance<=2*epsilon||!geometry_->tracePlane(at,sample-at,epsilon,distance-epsilon).hit;
    }
    bool known(Vec3 at,float spacing,std::uint64_t revision)const{
        for(const auto& k:eyes_)if(k.revision==revision&&reachable(at,k.eye->position,spacing))return true;
        return false;
    }
    // The current position first. Around a character that stands still, also where a turn will take the camera.
    std::vector<Vec3> missing(Vec3 eye,Vec3 forward,Vec3 pivot,std::uint64_t revision,std::uint64_t now)const{
        std::vector<Vec3> out;
        if(!known(eye,EyeSpacing,revision))out.push_back(eye);
        const float flat=std::sqrt(forward.x*forward.x+forward.y*forward.y),radius=distance_*flat;
        if(now-stillSince_<StillMs||radius<OrbitSpacing)return out;
        const float start=std::atan2(-forward.y,-forward.x);
        for(unsigned i=1;i<OrbitEyes&&out.size()<BatchEyes;++i){
            const float turn=start+float(i)*6.2831853f/float(OrbitEyes);
            const Vec3 at(pivot.x+radius*std::cos(turn),pivot.y+radius*std::sin(turn),eye.z);
            if(!known(at,OrbitSpacing,revision))out.push_back(at);
        }
        return out;
    }
    void start(std::vector<Vec3> wanted,std::uint64_t revision,const std::vector<NorthlightLocalLights::Light>& lamps){
        pending_=std::async(std::launch::async,[world=world_,map=map_,wanted=std::move(wanted),revision,lamps]{
#ifdef _WIN32
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
            Answer answer;
            answer.map=map;
            if(!world->ready||world->map!=map||apart(world->centre,wanted[0])>WorldReuse){
                world->ready=false;
                auto geometry=std::make_shared<NorthlightGI::BVH>();
                if(!world->load(map,wanted[0],*geometry,world->stop))return answer;
                world->geometry=std::move(geometry);
                world->map=map;world->centre=wanted[0];world->ready=true;
            }
            for(const auto& at:wanted){
                auto eye=std::make_shared<Eye>();
                if(!look(*world->geometry,at,lamps,world->stop,*eye))return answer;
                answer.eyes.push_back({std::move(eye),revision});
            }
            answer.geometry=world->geometry;
            return answer;
        });
    }
    void collect(std::uint64_t now){
        if(!pending_.valid()||pending_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        try {
            auto answer=pending_.get();
            if(answer.map!=map_)return;
            if(!answer.geometry){retry_.fail(now);return;}
            geometry_=std::move(answer.geometry);
            retry_={};
            for(auto& eye:answer.eyes)eyes_.push_back(std::move(eye));
            if(eyes_.size()>MaxEyes)eyes_.erase(eyes_.begin(),eyes_.begin()+std::ptrdiff_t(eyes_.size()-MaxEyes));
        }catch(const std::exception&){retry_.fail(now);}
    }
    // In a new room the worker may still be looking from the other side of a
    // wall. In an open doorway the room test alone cannot rule out distant
    // surfaces. Only defer blocked bulbs outside the picture in that case.
    void checkTransition(Vec3 eye,std::uint64_t revision,const std::vector<NorthlightLocalLights::Light>& lamps,
                         const NorthlightLocalLightScissor::View* view){
        hidden_.clear();
        if(!geometry_)return;
        bool local=false;
        unsigned nearby=0;
        for(const auto& k:eyes_){
            if(k.revision!=revision||k.eye->points.empty())continue;
            const float distance=apart(eye,k.eye->position);
            if(distance<RoomReach)local=true;
            if(distance<Reach)++nearby;
        }
        if(!local)return;
        constexpr unsigned directions=96;
        constexpr float range=36.f;
        bool closed=geometry_->occluded(eye,{0,0,1},range,.2f);
        for(unsigned i=0;closed&&i<directions;++i)
            closed=geometry_->occluded(eye,spread(i,directions),range,.2f);
        if(!closed&&(!view||!view->valid))return;

        // With few nearby views there is less evidence about narrow openings.
        // Allow an extra room diameter until we have at least two samples.
        const float keep=closed&&nearby<2?range+2*RoomReach:range;
        // Keep nearby lamps and any bulb seen through a narrow opening.
        // In open space keep the entire projected light radius plus a margin.
        for(const auto& l:lamps){
            const auto d=Vec3(l.position[0],l.position[1],l.position[2])-eye;
            const float reach=(closed?keep:RoomReach)+l.attenuationEnd;
            const float farthest=NorthlightLocalLightSelection::VisibilityEnd+l.attenuationEnd;
            const float distance2=dot(d,d);
            if(distance2<=reach*reach||distance2>=farthest*farthest)continue;
            if(!closed&&NorthlightLocalLightSelection::inView(*view,l,.03f))continue;
            if(geometry_->occluded(eye,d,closed?range:std::sqrt(distance2)-.2f,.2f))hidden_.push_back(l.sourceId);
        }
        std::sort(hidden_.begin(),hidden_.end());
        // Nearby views can only restore lights here, never exclude them.
        for(const auto& k:eyes_){
            if(k.revision!=revision||!k.eye->enclosed||apart(eye,k.eye->position)>RoomReach)continue;
            intersectHidden(*k.eye);
        }
    }
    void intersectHidden(const Eye& sample){
        auto it=sample.hidden.begin();
        std::size_t count=0;
        for(auto id:hidden_){
            while(it!=sample.hidden.end()&&*it<id)++it;
            if(it==sample.hidden.end())break;
            if(*it==id)hidden_[count++]=id;
        }
        hidden_.resize(count);
    }
    // Only combine nearby samples with a clear path to the camera.
    void choose(Vec3 eye,std::uint64_t revision){
        std::vector<std::shared_ptr<const Eye>> next;
        for(const auto& k:eyes_)
            if(k.revision==revision&&!k.eye->points.empty()&&reachable(eye,k.eye->position,Reach))next.push_back(k.eye);
        // A fast indoor turn can outrun the worker. Only borrow enclosed samples
        // under cover, and keep requesting a fresh sample at the normal spacing.
        if(next.empty()&&geometry_&&geometry_->tracePlane(eye,{0,0,1},.02f,RoomReach).hit){
            for(const auto& k:eyes_)
                if(k.revision==revision&&k.eye->enclosed&&reachable(eye,k.eye->position,RoomReach))next.push_back(k.eye);
        }
        if(next==chosen_)return;
        chosen_=std::move(next);
        hidden_.clear();
        if(chosen_.empty())return;
        hidden_=chosen_[0]->hidden;
        for(std::size_t i=1;i<chosen_.size();++i)intersectHidden(*chosen_[i]);
    }
    std::shared_ptr<World> world_;
    // Published with the samples. The worker can rebuild without changing this snapshot.
    std::shared_ptr<const NorthlightGI::BVH> geometry_;
    std::string map_;
    std::vector<Known> eyes_;   // oldest first
    std::vector<std::shared_ptr<const Eye>> chosen_;
    std::vector<std::uint64_t> hidden_;
    NorthlightShadowPivot::OrbitEstimate<Vec3> orbit_;
    float distance_=12.f;
    Vec3 pivot_;
    std::uint64_t stillSince_=0;
    RegionRetry retry_;
    std::future<Answer> pending_;
};
}
