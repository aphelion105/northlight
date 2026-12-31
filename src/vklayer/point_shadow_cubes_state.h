#pragma once

#include "../lights/point_light_shadow.h"
#include "../lights/point_shadow_schedule.h"
#include "../core/point_shadow_masks.h"
#include "catalogue_lamps_state.h"
#include "point_caster_library.h"
#include "lamp_kept_faces.h"
#include "region_retry.h"
#include "../gi/scene_source_cache.h"
#include <array>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace nlvk {
// Each slot has a worker. Share decoded positions and UVs, without a
// separate spatial tree and RGBA image set for every light.
struct PointCasterGeometry {
    NorthlightGI::SceneSourceCache sources{8ull*1024*1024,NorthlightGI::loadSceneWithCutoutTexels};
    // All outstanding cube builds hold this same owner until their ranges join.
    // Start at most one helper pool per device, never one per light.
    std::once_flag startMasks;
    NorthlightJobs::System maskPool;
};

// D3D9's point-shadow cubes (lights-gi plan step 13): one 256x256 R32F cube per selected light slot, six faces each, drawn with the
// caster shaders compiled from D3D9's HLSL and read by the LocalLighting* passes. Device-wide: the cubes persist across frames.
struct PointCubeResources {
    static constexpr unsigned Size=256,Faces=6,MaxSlots=NorthlightPointShadow::MaxLights;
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
    VkEvent alphaUploaded=VK_NULL_HANDLE;
    bool alphaResident=false;
};

struct PointShadowCubes : PointCubeResources {
    bool unsupported=false;
    RegionRetry retry;
    LampKeptFaces<MaxSlots> keptFaces;
    std::mutex recordingLock;
    bool replayable=false;   // A reusable primary can still overwrite the cubes.

    // The merge of actor depth into a face (lamp_actor_shadow.inl). It reads the face's record in `constants`.
    struct ActorMerge {
        RegionRetry retry;
        bool unsupported=false;
        VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
        VkPipelineLayout layout=VK_NULL_HANDLE;
        VkRenderPass pass=VK_NULL_HANDLE;   // owned by the effect host, like the pipeline
        VkPipeline pipeline=VK_NULL_HANDLE; // null: merges take the effect host's path
        std::array<VkFramebuffer,MaxSlots*Faces> framebuffers{};
    } merge;

    // The static casters of each slot (the layer's caster mirror, cropped to the light's range) and its refresh state.
    struct Slot {
        uint64_t source=0;bool bound=false;
        CataloguePointCasters casters;
        // A raw allocation address can be recycled while the slot survives.
        std::weak_ptr<const static_mirror::DeviceArena> scheduledCasters;
        NorthlightPointShadow::RefreshSchedule schedule;
        NorthlightPointShadow::FaceCycle cycle;
        bool heldLastTime=false;
        float innerSquared=0;   // Effective caster exclusion at the last refresh.
    };
    std::array<Slot,MaxSlots> perSlot;
    NorthlightPointShadow::SelectionTracker tracker;
    std::string trackerMap;
    std::shared_ptr<PointCasterGeometry> geometry;
    PointCasterJobs<CataloguePointCasters::Build> jobs;
    // Every slot's uploads by lamp (under hostLock), so a lamp rebound to any slot skips its rebuild.
    PointCasterLibrary<CataloguePointCasters::Key,static_mirror::DeviceArena> library{64ull*1024*1024};
    // Loads for lamps in shadow distance that have no slot yet, so their casters are ready when they turn into view.
    std::array<CataloguePointCasters,2> ahead;
    std::vector<CataloguePointCasters::Key> aheadRejected;
    std::atomic<int> logged{-1};   // the last logged refresh kind (0 full, 1 partial): a change of kind is logged
    uint32_t frame=0;
    std::vector<bool> actorsDrawn;   // per slot: actors joined its last refresh
    std::atomic<bool> actorsLogged{false};
    std::vector<VkDescriptorSet> cullSets;   // sets of the game's culling shader seen so far
};
}
