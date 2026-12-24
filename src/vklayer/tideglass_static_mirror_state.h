#pragma once
#include "../gi/world_gi.h"
#include "../shadows/shadow_cascades.h"
#include "static_sun_rejection.h"
#include "vklayer_logic.h"
#include <array>
#include <atomic>
#include <future>
#include <limits>

namespace nlvk::static_mirror {

// Dense Northrend crops pack to ~115 MiB (far models) and ~77 MiB (terrain at flight reach). uploadStaticMirror
// still refuses an arena above the device's maxStorageBufferRange.
inline constexpr VkDeviceSize ArenaBudget=192ull*1024*1024;
// The active and retiring immutable allocations are the only resident generations.
inline constexpr VkDeviceSize ResidentBudget=2*ArenaBudget;
inline constexpr float CoverageRadius=160.f;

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

// Six consecutive triangle lists share one vertex table. An empty span
// still clears its cube face when the slot is assigned to a new light.
using CubeOffsets=std::array<uint32_t,7>;

struct Arena {
    Location location;
    std::vector<uint32_t> words;
    uint32_t nodes=0;
    // Far-caster builds only: the crop half-width, and for terrain the loaded reach, the ground under the eye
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
    std::shared_ptr<const DeviceArena> active;
    std::weak_ptr<const DeviceArena> retiring;
    std::shared_ptr<const DeviceArena> fixture;   // the fixed scene of ReflectionProducer=1
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout=VK_NULL_HANDLE;
    uint32_t maxRange=0;
    uint64_t retryAt=0;
    std::atomic<bool> used{false};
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
