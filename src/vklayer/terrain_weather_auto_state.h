#pragma once

struct TerrainWeatherAutoState {
    static constexpr uint32_t Capacity=128, NoSlot=UINT32_MAX;
    struct Variant {VkPipeline original=VK_NULL_HANDLE,pipeline=VK_NULL_HANDLE;VkPipelineLayout layout=VK_NULL_HANDLE;VkPipeline noShadow=VK_NULL_HANDLE;};
    struct Material {
        VkPipeline pipeline=VK_NULL_HANDLE,noShadow=VK_NULL_HANDLE;
        VkPipelineLayout layout=VK_NULL_HANDLE;
        nlvk::stock_material::Kind kind=nlvk::stock_material::Unknown;
        bool patch=false,dynamicTopology=false,noShadowPatch=false;
    };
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
        unsigned materialKinds=0;
        float width=0,height=0;
        VkDescriptorSet atlas=VK_NULL_HANDLE;
        VkImage leafFallback=VK_NULL_HANDLE;
        bool mixedAtlas=false,mixedFallback=false,materialPublished=false;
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
    std::unordered_map<VkPipeline,Material> materials;
    unsigned materialReported=0;
    std::unordered_map<VkCommandBuffer,Recording> recordings;

    bool reserve(Recording& recording){
        if(recording.slot!=NoSlot)return true;
        if(!freeSlots.empty()){
            recording.slot=freeSlots.back();freeSlots.pop_back();
        }else if(createdSlots<Capacity)recording.slot=createdSlots++;
        if(recording.slot==NoSlot)return false;
        std::memset(mapped+recording.slot*alignment,0,sizeof(nlvk::stock_material::Frame));
        return true;
    }
    void write(uint32_t slot,float kind=0,float amount=0)const{
        const float row[]={kind,amount,0,0};
        std::memcpy(mapped+slot*alignment,row,sizeof row);
    }
};
