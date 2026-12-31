#pragma once

#include "actor_shadow_spirv.h"
#include "actor_selection.h"
#include <atomic>
#include <chrono>
#include <unordered_set>

namespace nlvk::actor_shadow {
struct Variant {
    VkPipeline pipeline{};
    VkPipelineLayout layout{};
    VkPipeline indirect{};
    bool rigid=false,multiDraw=false;
    // Depth-only shadow maps (directional and lamp cubes) disable face culling: the same handles when the original culls nothing.
    VkPipeline unculled{},unculledIndirect{};
};
template<class Destroy> void destroyPipelines(const Variant& variant,Destroy&& destroy){
    destroy(variant.pipeline);
    if(variant.indirect)destroy(variant.indirect);
    if(variant.unculled&&variant.unculled!=variant.pipeline)destroy(variant.unculled);
    if(variant.unculledIndirect&&variant.unculledIndirect!=variant.indirect)destroy(variant.unculledIndirect);
}
struct ActorSelectionDevice {
    nlvk::actor_selection::Selector selector;
    std::vector<char> keep;
    std::atomic<int64_t> lastEnd{0}; // A disabled budget can skip the host lock after its first reset.
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    std::chrono::steady_clock::time_point lastSteady{};
#endif
    bool logged=false;unsigned lastLog=0;
    std::unordered_set<uint32_t> inDetail[2]; // Palette groups inside each source's detail map.
    float selfAt[3]={};unsigned selfPresent=0;bool hasSelf=false;
};
struct State {
    ActorSelectionDevice selection;
    bool enabled=false,shadows=false,mirror=false;
    uint32_t indirectLimit=1;
    VkRenderPass pass{};
    VkRenderPass mirrorPass{};
    VkDescriptorSetLayout constants{};
    VkDescriptorPool pool{};
    std::unordered_map<VkShaderModule,VkShaderModule> vertex;
    std::unordered_map<VkShaderModule,VkShaderModule> guardedVertex;
    std::unordered_map<VkPipelineLayout,VkPipelineLayout> layouts;
    std::vector<VkPipelineLayout> retiredLayouts;
    std::unordered_map<VkPipeline,Variant> variants;
    std::unordered_map<VkPipeline,Variant> mirrorVariants;
    // Colour and depth from the camera itself, for actors that stock slime hides.
    std::unordered_map<VkPipeline,Variant> viewVariants;
    std::atomic<bool> drawn{false};
    std::atomic<bool> indirectDrawn{false};
};
}
