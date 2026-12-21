#pragma once

struct SpellFogConsumerState {
    static constexpr uint32_t Capacity=128,NoSlot=UINT32_MAX,Texels=64,Rows=16,SlotBytes=Texels*(Rows+1)*8;
    struct Variant {VkPipeline pipeline;VkPipelineLayout layout;unsigned blend,bit;nlvk::DrawClass cls;};
    struct Recording {
        VkCommandPool pool=VK_NULL_HANDLE;
        VkCommandBufferLevel level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        bool once=false,extendedSets=false;
        VkRenderPass pass=VK_NULL_HANDLE;
        VkFramebuffer framebuffer=VK_NULL_HANDLE;
        VkPipeline bound=VK_NULL_HANDLE;
        uint64_t frame=0;
        uint32_t slot=NoSlot;
    };
    std::mutex lock;
    VkDeviceSize alignment=0;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkDescriptorSet set=VK_NULL_HANDLE;
    VkBuffer buffer=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    unsigned char* neutral=nullptr;
    bool tried=false,usable=false,logged=false,loggedBind=false;
    unsigned tracedFallbacks=0,loggedVariants=0,loggedDraws=0;
    uint64_t loggedRefusals=0,traceFirst=0;
    uint32_t slots=0,freeCount=0;
    std::array<uint32_t,Capacity> freeSlots{};
    std::unordered_map<VkPipelineLayout,VkPipelineLayout> layouts;
    std::vector<VkPipelineLayout> retiredLayouts;
    std::unordered_map<VkPipeline,Variant> variants;
    std::unordered_map<VkCommandBuffer,Recording> recordings;
};
