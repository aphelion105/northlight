#pragma once

// Device-local observations shared by the decal, weather, sky and liquid
// hooks. A descriptor can outlive an image in a slot the next draw never
// samples. Clear the shared identity on destruction without walking every
// descriptor or a command buffer being recorded by another thread.
namespace blobshadow {
using ImageRef=std::shared_ptr<VkImage>;
using Slots=std::unordered_map<uint64_t,ImageRef>;
using Placements=std::unordered_map<VkDescriptorSet,Slots>;
struct Image {VkFormat format=VK_FORMAT_UNDEFINED;bool decal=false;uint64_t lastWrite=0;};
// A null source represents an overwrite that cannot establish a decal.
struct Upload {ImageRef image;VkBuffer source;VkDeviceSize offset;};
struct Variant {VkPipeline faint=VK_NULL_HANDLE;unsigned strength=0;};
struct Bind {
    VkCommandBuffer cb=VK_NULL_HANDLE;
    VkPipeline pipeline=VK_NULL_HANDLE;
    VkDescriptorSet sets[8]{}; // 2 is the bindless array, 3 the per-draw records
    Slots pushed[8];
    std::vector<Upload> uploads; // ExecuteCommands clears bindings, but keeps earlier writes.
    void clear(){
        pipeline=VK_NULL_HANDLE;
        for(unsigned i=0;i<8;++i){sets[i]=VK_NULL_HANDLE;pushed[i].clear();}
    }
};
struct Command {VkCommandPool pool;Bind binding;};
struct State {
    // objectLock guards the registries. Vulkan serializes host access to each
    // individual command buffer, including its pool reset and destruction.
    std::unordered_map<VkCommandBuffer,Command> commands;
    std::unordered_map<VkImage,Image> images;
    std::unordered_map<VkImage,ImageRef> identities;
    Placements placed;
    std::unordered_map<VkShaderModule,std::vector<uint32_t>> fragments;
    std::unordered_set<VkPipeline> modulate;
    std::unordered_map<VkPipeline,Variant> variants;
    std::unordered_map<VkDescriptorUpdateTemplate,std::vector<VkDescriptorUpdateTemplateEntry>> templates;
    std::unordered_map<VkDescriptorUpdateTemplate,VkPipelineBindPoint> pushPoints;
    unsigned blobImages=0,logged=0,inlineLogged=0;
    uint64_t nextWrite=0;
    std::atomic<unsigned> recorded{0}; // Command buffers with candidate base-level writes.
    std::atomic<bool> tracking{false},lastTerrainLog{false};
    std::atomic<unsigned> frames{0},skipped{0},faded{0},seen{0},pushOther{0};
};
}
