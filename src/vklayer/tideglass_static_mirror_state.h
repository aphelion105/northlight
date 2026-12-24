#pragma once
#include "../gi/world_gi.h"
#include "../shadows/shadow_cascades.h"
#include "static_sun_rejection.h"
#include "vklayer_logic.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>

namespace nlvk::static_mirror {

// Dense Northrend crops pack to ~115 MiB (far models) and ~77 MiB (terrain at flight reach). uploadStaticMirror
// still refuses an arena above the device's maxStorageBufferRange.
inline constexpr VkDeviceSize ArenaBudget=192ull*1024*1024;
// The active and retiring immutable allocations are the only resident generations.
inline constexpr VkDeviceSize ResidentBudget=2*ArenaBudget;
inline constexpr float CoverageRadius=160.f;   // the near sun casters

struct Location {
    std::string map;
    NorthlightGI::Vec3 eye;
    bool sameCell(const Location& next)const{
        return !map.empty()&&map==next.map&&eye.x==next.eye.x&&eye.y==next.eye.y&&eye.z==next.eye.z;
    }
    bool covers(const Location& next)const{
        const auto delta=next.eye-eye;
        return !map.empty()&&map==next.map&&nlvk::StaticMirrorRange::covers(dot(delta,delta));
    }
    // Still good enough to draw from while a mirror for `next` builds (covers() is the distance past which one is built).
    bool serves(const Location& next)const{
        const auto delta=next.eye-eye;
        return !map.empty()&&map==next.map&&nlvk::StaticMirrorRange::serves(dot(delta,delta));
    }
};

// The world scenery a reflection asks for. The cell is the range around the eye that Location::covers allows.
struct Request {
    Location at;
    float reach=0.f;
    unsigned producer=0;
    bool details=false;
    bool sameSettings(const Request& next)const{return reach==next.reach&&producer==next.producer&&details==next.details;}
    bool covers(const Request& next)const{return sameSettings(next)&&at.covers(next.at);}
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

// Six consecutive triangle lists share one vertex table. An empty span
// still clears its cube face when the slot is assigned to a new light.
using CubeOffsets=std::array<uint32_t,7>;

struct Arena {
    Location location;
    std::vector<uint32_t> words;
    uint32_t nodes=0;
    // The crop half-width and the reach it serves. Far-caster builds only: for terrain the ground under the eye
    // (NaN: unknown), the flight reach that ground implies, and whether the arena budget refused an extended reach.
    float radius=0.f,reach=0.f,ground=std::numeric_limits<float>::quiet_NaN(),flight=0.f;
    bool overBudget=false,reuseBase=false;
    CubeOffsets cubeOffsets{};
    std::vector<NorthlightGI::WorldPlacementCoverage> placedModels;   // lamp crops only: the M2 models in it
};

struct DeviceArena {
    Location location;
    VkDevice device=VK_NULL_HANDLE;
    PFN_vkDestroyBuffer destroyBuffer=nullptr;
    PFN_vkFreeMemory freeMemory=nullptr;
    PFN_vkDestroyDescriptorPool destroyPool=nullptr;
    VkBuffer buffer=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkDescriptorSet set=VK_NULL_HANDLE;
    VkDeviceSize bytes=0;
    uint32_t faceCount=0;
    CubeOffsets cubeOffsets{};
    std::vector<NorthlightGI::WorldPlacementCoverage> placedModels;

    ~DeviceArena(){
        if(pool)destroyPool(device,pool,nullptr);
        if(buffer)destroyBuffer(device,buffer,nullptr);
        if(memory)freeMemory(device,memory,nullptr);
    }
};

struct State {
    std::shared_ptr<NorthlightGI::LocalSceneCache> cache;
    std::future<Arena> pending;
    std::shared_ptr<std::atomic<bool>> cancelled;   // tells the pending build to stop early
    Request requested,built;                        // what the last build was started for, and the active one
    std::shared_ptr<const DeviceArena> active;
    std::weak_ptr<const DeviceArena> retiring;
    std::shared_ptr<const DeviceArena> fixture;   // the fixed scene of ReflectionProducer=1
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout=VK_NULL_HANDLE,shipPipelineLayout=VK_NULL_HANDLE;   // the second one also takes ship models
    uint32_t maxRange=0;
    uint64_t retryAt=0;
    std::atomic<bool> used{false};

    void cancel(){if(cancelled)cancelled->store(true,std::memory_order_relaxed);}
    // Frames that still draw from the scene hold their own reference.
    void release(){
        if(!active||!retiring.expired())return;
        retiring=active;active.reset();
    }
    void disable(){
        cancel();release();cache.reset();
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready)pending={};
    }

    // The scene to draw for `wanted`, if any. `start(request,cancelled)` returns the future of a build and `upload(arena)` its device copy.
    template<class Start,class Upload>
    std::shared_ptr<const DeviceArena> scene(const Request& wanted,uint64_t now,Start&& start,Upload&& upload){
        constexpr uint64_t RetryMs=3000;
        if(active&&built.at.map!=wanted.at.map)release();
        if(pending.valid()){
            if(!requested.sameSettings(wanted)||!requested.at.serves(wanted.at))cancel();
            const bool dropped=cancelled->load(std::memory_order_relaxed);
            // A finished build waits for the previous generation, only two may be resident.
            if((dropped||retiring.expired())&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                std::shared_ptr<const DeviceArena> next;
                try {
                    const auto source=pending.get();
                    if(!dropped&&!source.words.empty())next=upload(source);
                }catch(const std::exception&){}
                if(next){retiring=active;active=std::move(next);built=requested;}
                else if(!dropped)retryAt=now+RetryMs;
            }
        }
        if(active&&built.covers(wanted))return active;
        const bool failedBefore=requested.sameSettings(wanted)&&requested.at.map==wanted.at.map;
        if(!pending.valid()&&retiring.expired()&&(now>=retryAt||!failedBefore)){
            requested=wanted;
            try {
                cancelled=std::make_shared<std::atomic<bool>>(false);
                pending=start(wanted,cancelled);
            }catch(const std::exception&){retryAt=now+RetryMs;}
        }
        // Never bring disabled props back while a filtered replacement is building or retrying.
        if(active&&(!built.details||wanted.details)&&built.at.serves(wanted.at))return active;
        return {};
    }
};

struct FarState {
    std::future<Arena> pending;
    std::shared_ptr<const DeviceArena> active;
    std::weak_ptr<const DeviceArena> retiring;
    uint64_t retryAt=0;
    std::atomic<bool> drawn{false};
    // What the active arena was built with (set when it goes live) and what the last build asked for.
    float radius=0.f,reach=0.f,ground=std::numeric_limits<float>::quiet_NaN(),flight=0.f,requested=0.f,profile=0.f;
    // The pending far build's snapped cell, and the last over-budget one (not rebuilt until the cell or crop changes).
    Location pendingKey;
    NorthlightStaticSun::Rejection rejected;
};

} // namespace nlvk::static_mirror
