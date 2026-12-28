#pragma once

#include "actor_shadow_spirv.h"

namespace nlvk::actor_shadow {
struct Variant {
    VkPipeline pipeline{};
    VkPipelineLayout layout{};
    VkPipeline indirect{};
    bool rigid=false;
    // Depth-only shadow maps (directional and lamp cubes) disable face culling: the same handles when the original culls nothing.
    VkPipeline unculled{},unculledIndirect{};
};
template<class Destroy> void destroyPipelines(const Variant& variant,Destroy&& destroy){
    destroy(variant.pipeline);
    if(variant.indirect)destroy(variant.indirect);
    if(variant.unculled&&variant.unculled!=variant.pipeline)destroy(variant.unculled);
    if(variant.unculledIndirect&&variant.unculledIndirect!=variant.indirect)destroy(variant.unculledIndirect);
}
struct State {
    bool enabled=false,shadows=false,mirror=false;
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
