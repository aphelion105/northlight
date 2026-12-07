#pragma once

#include "actor_shadow_spirv.h"

namespace nlvk::actor_shadow {
struct Variant {VkPipeline pipeline{};VkPipelineLayout layout{};VkPipeline indirect{};bool rigid=false;};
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
    std::atomic<bool> drawn{false};
    std::atomic<bool> indirectDrawn{false};
};
}
