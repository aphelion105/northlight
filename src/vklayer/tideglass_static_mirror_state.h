#pragma once
#include "../gi/world_gi.h"
#include "../shadows/shadow_cascades.h"
#include <atomic>
#include <future>

namespace nlvk::static_mirror {

inline constexpr VkDeviceSize ArenaBudget=64ull*1024*1024;
// The active and retiring immutable allocations are the only resident generations.
inline constexpr VkDeviceSize ResidentBudget=2*ArenaBudget;
inline constexpr float CoverageRadius=160.f;

struct Location {
    std::string map;
    NorthlightGI::Vec3 eye;
    bool covers(const Location& next)const{
        const auto delta=next.eye-eye;
        return !map.empty()&&map==next.map&&dot(delta,delta)<48.f*48.f;
    }
};

struct Arena {
    Location location;
    std::vector<uint32_t> words;
    uint32_t nodes=0;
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
};

} // namespace nlvk::static_mirror
