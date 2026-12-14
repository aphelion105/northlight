#pragma once

#include "../lights/point_light_shadow.h"
#include "../lights/point_shadow_schedule.h"
#include "catalogue_lamps_state.h"
#include <array>
#include <memory>
#include <mutex>
#include <utility>

namespace nlvk {
// Each slot has a worker. LocalSceneCache::build evicts pieces outside its crop, so only one
// worker may build from this device's cache at a time. The resulting BVH owns its snapshot.
class PointCasterGeometry {
    std::mutex mutex;
    NorthlightGI::LocalSceneCache cache{NorthlightGI::LocalSceneCache::Limits{8ull*1024*1024}};
public:
    template<class... Args> bool build(Args&&... args){
        std::lock_guard<std::mutex> guard(mutex);
        return cache.build(std::forward<Args>(args)...);
    }
};

// D3D9's point-shadow cubes (lights-gi plan step 13): one 256x256 R32F cube per selected light slot, six faces each, drawn with the
// caster shaders compiled from D3D9's HLSL and read by the LocalLighting* passes. Device-wide: the cubes persist across frames.
struct PointShadowCubes {
    static constexpr unsigned Size=256,Faces=6,MaxSlots=NorthlightPointShadow::MaxLights;
    bool tried=false,ok=false;
    unsigned slots=0;                                   // fixed at the first world frame (LocalShadowLimit then)
    VkImage colour=VK_NULL_HANDLE,depth=VK_NULL_HANDLE,alpha=VK_NULL_HANDLE;
    VkDeviceMemory colourMemory=VK_NULL_HANDLE,depthMemory=VK_NULL_HANDLE,alphaMemory=VK_NULL_HANDLE;
    VkImageView depthView=VK_NULL_HANDLE,alphaView=VK_NULL_HANDLE;
    std::array<VkImageView,MaxSlots> cubeViews{};
    std::array<VkImageView,MaxSlots*Faces> faceViews{};
    std::array<VkFramebuffer,MaxSlots*Faces> framebuffers{};
    VkRenderPass pass=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkDescriptorSet set=VK_NULL_HANDLE;
    VkSampler sampler=VK_NULL_HANDLE;
    VkBuffer constants=VK_NULL_HANDLE;                  // per face: the face matrix (vertex binding 18) and LocalMaterial/LocalSphere (binding 16)
    VkDeviceMemory constantsMemory=VK_NULL_HANDLE;
    VkPipeline pipeline=VK_NULL_HANDLE;
    bool alphaReady=false;

    // The static casters of each slot (the layer's caster mirror, cropped to the light's range) and its refresh state.
    struct Slot {
        uint64_t source=0;bool bound=false;
        CataloguePointCasters casters;
        NorthlightPointShadow::RefreshSchedule schedule;
        NorthlightPointShadow::FaceCycle cycle;
        bool heldLastTime=false;
    };
    std::array<Slot,MaxSlots> perSlot;
    NorthlightPointShadow::SelectionTracker tracker;
    std::string trackerMap;
    std::shared_ptr<PointCasterGeometry> geometry;
    std::atomic<int> logged{-1};   // the last logged refresh kind (0 full, 1 partial): a change of kind is logged
    uint32_t frame=0;
};
}
