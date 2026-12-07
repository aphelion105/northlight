#pragma once

struct TerrainWeatherAutoState {
    static constexpr uint32_t Capacity=128, NoSlot=UINT32_MAX;
    struct Variant {VkPipeline original=VK_NULL_HANDLE,pipeline=VK_NULL_HANDLE;VkPipelineLayout layout=VK_NULL_HANDLE;VkPipeline noShadow=VK_NULL_HANDLE;};
    struct Reference {VkCommandBuffer secondary;uint64_t generation;VkCommandBuffer primary=VK_NULL_HANDLE;};
    struct Recording {
        VkCommandPool pool=VK_NULL_HANDLE;
        VkCommandBufferLevel level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        uint64_t generation=0;
        uint32_t slot=NoSlot;
        bool once=false,drawn=false,conflicted=false,submitted=false;
        VkRenderPass pass=VK_NULL_HANDLE;
        VkFramebuffer framebuffer=VK_NULL_HANDLE;
        VkPipeline bound=VK_NULL_HANDLE;
        VkPipeline drawnPipeline=VK_NULL_HANDLE;
        NorthlightX64World::StockPrecipitationSample bind,draw;
        std::vector<Reference> children;
    };
    std::mutex lock;
    VkDeviceSize alignment=0;
    bool tried=false,viable=false;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkDescriptorSet set=VK_NULL_HANDLE;
    VkBuffer regs=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    unsigned char* mapped=nullptr;
    uint32_t createdSlots=0;
    uint64_t generation=0;
    bool loggedActive=false;
    unsigned traceActivations[3]{};
    std::vector<uint32_t> freeSlots;
    std::unordered_map<VkPipelineLayout,VkPipelineLayout> layouts;
    std::vector<VkPipelineLayout> retiredLayouts;
    std::unordered_map<VkPipeline,Variant> variants;
    std::unordered_map<VkCommandBuffer,Recording> recordings;

    void write(uint32_t slot,float kind=0,float amount=0)const{
        const float row[]={kind,amount,0,0};
        std::memcpy(mapped+slot*alignment,row,sizeof row);
    }
};
