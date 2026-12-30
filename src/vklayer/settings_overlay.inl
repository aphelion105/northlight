// ---- settings overlay renderer ----------------------------------------------------------------------------------
// Included by vk_layer_northlight.cpp inside its anonymous namespace, after the effect host (deviceMemoryType).
// Draws the shared ImGui settings panel (src/overlay) into the presented swapchain image. The panel hands this
// file its draw lists through NorthlightNativeClient::VulkanSettingsHost (overlayHost):
//   - per swapchain: a render pass (LOAD/STORE, PRESENT_SRC_KHR or the HDR proxy's GENERAL), one image view + framebuffer, command
//     buffer, fence, semaphore and vertex/index arena per swapchain image, and a pipeline for the swapchain format;
//   - overlayPresent() is QueuePresentKHR's hook: when the draw callback recorded something it submits the command
//     buffer on the present queue (waiting on the present's semaphores, signalling ours) and presents waiting on ours
//     only. Without a draw callback, or after any error, the present is untouched;
//   - any Vulkan error disables the overlay for the session (OVERLAY disabled: ...), never the frame;
//   - everything is destroyed in DestroySwapchainKHR / DestroyDevice, never by a static destructor. The only
//     namespace-scope state (overlayFrame, the surface map) is trivial or heap-allocated and never freed.
using NorthlightNativeClient::SettingsDraw;
using NorthlightNativeClient::SettingsVertex;

constexpr uint32_t OverlayPushBytes=5*sizeof(float);   // scale, translate, sRGB flag
constexpr uint64_t OverlayWaitNs=2000000000ull;

struct OverlayBuffer{VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;uint8_t* mapped=nullptr;VkDeviceSize size=0,used=0;};
struct OverlaySlot{                       // one per swapchain image
    VkCommandBuffer cb=VK_NULL_HANDLE;VkFence fence=VK_NULL_HANDLE;VkSemaphore done=VK_NULL_HANDLE;
    VkImageView view=VK_NULL_HANDLE;VkFramebuffer framebuffer=VK_NULL_HANDLE;
    bool submitted=false;                 // the fence will signal
    OverlayBuffer arena;std::vector<OverlayBuffer> retired;   // retired: outgrown arenas that earlier draws of this frame use
};
struct OverlayTarget{
    VkFormat format=VK_FORMAT_UNDEFINED;VkExtent2D extent{};VkImageLayout layout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;bool srgb=false;
    uint32_t family=0;
    VkRenderPass pass=VK_NULL_HANDLE;VkPipeline pipeline=VK_NULL_HANDLE;VkCommandPool pool=VK_NULL_HANDLE;
    std::vector<OverlaySlot> slots;
};
struct OverlaySwap{HWND hwnd=nullptr;VkFormat format=VK_FORMAT_UNDEFINED;VkExtent2D extent{};bool refused=false,built=false;OverlayTarget target;};
struct OverlayFont{Device* dev=nullptr;VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;VkDescriptorSet set=VK_NULL_HANDLE;};
struct OverlayDevice{
    std::mutex lock;                      // swaps, queues, fonts
    std::mutex frameLock;                 // one present's recording at a time
    std::unordered_map<VkQueue,uint32_t> queueFamily;
    std::vector<char> graphicsFamily;
    std::unordered_map<VkSwapchainKHR,std::unique_ptr<OverlaySwap>> swaps;
    std::set<OverlayFont*> fonts;
    VkSampler sampler=VK_NULL_HANDLE;VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;VkDescriptorPool pool=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;VkShaderModule vertex=VK_NULL_HANDLE,fragment=VK_NULL_HANDLE;
    bool ready=false;
    std::atomic<bool> disabled{false};
};

// Calibration bypasses UI white and the grade. Rectangles are already clipped
// by the shared panel. Keep them on the stack of this specific present call.
struct HdrCalibrationBatch {
    VkSwapchainKHR chain=VK_NULL_HANDLE;
    unsigned count=0;
    struct Patch {float rect[4],colour[4];};
    Patch patches[48];
    void add(const float* rect,const float* colour){
        if(!rect||!colour||count==std::size(patches)||!(rect[0]<rect[2]&&rect[1]<rect[3]))return;
        auto& p=patches[count++];
        std::copy_n(rect,4,p.rect);std::copy_n(colour,4,p.colour);
    }
};

// The recording in progress, for the host callbacks (plain functions): only trivial members.
struct OverlayFrame{
    nlvk::PresentTiming* timing=nullptr;
    Device* dev=nullptr;OverlayTarget* target=nullptr;OverlaySlot* slot=nullptr;VkQueue queue=VK_NULL_HANDLE;
    bool open=false,pass=false,drew=false;
    HdrCalibrationBatch* calibration=nullptr;
};
thread_local OverlayFrame overlayFrame;

using OverlayDrawFn=std::function<void(HWND window,uint32_t width,uint32_t height)>;

void overlayDisable(Device* dev,const char* reason,VkResult result=VK_SUCCESS){
    if(dev->overlay&&!dev->overlay->disabled.exchange(true))logf("OVERLAY disabled: %s (result %d)",reason,int(result));
}

std::unordered_map<VkSurfaceKHR,HWND>& overlaySurfaces(){static auto* map=new std::unordered_map<VkSurfaceKHR,HWND>;return *map;}
std::mutex& overlaySurfaceLock(){static auto* lock=new std::mutex;return *lock;}

void overlaySurfaceWindow(VkSurfaceKHR surface,HWND window){
    std::lock_guard<std::mutex> g(overlaySurfaceLock());
    overlaySurfaces()[surface]=window;
}
void overlaySurfaceGone(VkSurfaceKHR surface){
    std::lock_guard<std::mutex> g(overlaySurfaceLock());
    overlaySurfaces().erase(surface);
}

void overlayDeviceNew(Device* dev,const std::vector<VkQueueFamilyProperties>& families){
    auto* o=new OverlayDevice;
    for(const auto& f:families)o->graphicsFamily.push_back((f.queueFlags&VK_QUEUE_GRAPHICS_BIT)!=0);
    dev->overlay=o;
}

void overlayQueue(Device* dev,VkQueue queue,uint32_t family){
    if(!dev->overlay||!queue)return;
    std::lock_guard<std::mutex> g(dev->overlay->lock);
    dev->overlay->queueFamily[queue]=family;
}

// 0 not drawable, 1 8-bit UNORM, 2 8-bit sRGB
int overlayFormatKind(VkFormat format){
    switch(format){
    case VK_FORMAT_B8G8R8A8_UNORM:case VK_FORMAT_R8G8B8A8_UNORM:return 1;
    case VK_FORMAT_B8G8R8A8_SRGB:case VK_FORMAT_R8G8B8A8_SRGB:return 2;
    default:return 0;
    }
}

// ---- Vulkan objects -------------------------------------------------------------------------------------
void overlayFreeBuffer(Device* dev,OverlayBuffer& b){
    if(b.buffer)dev->DestroyBuffer(dev->handle,b.buffer,nullptr);
    if(b.memory)dev->FreeMemory(dev->handle,b.memory,nullptr);   // unmaps
    b=OverlayBuffer{};
}

bool overlayBuffer(Device* dev,OverlayBuffer& b,VkDeviceSize size,VkBufferUsageFlags usage){
    const VkDevice h=dev->handle;
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=size;bc.usage=usage;
    VkMemoryRequirements req{};
    void* mapped=nullptr;
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    const bool ok=dev->CreateBuffer(h,&bc,nullptr,&b.buffer)==VK_SUCCESS&&(dev->GetBufferMemoryRequirements(h,b.buffer,&req),true)&&
        (mi.allocationSize=req.size,mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))!=~0u&&
        dev->AllocateMemory(h,&mi,nullptr,&b.memory)==VK_SUCCESS&&dev->BindBufferMemory(h,b.buffer,b.memory,0)==VK_SUCCESS&&
        dev->MapMemory(h,b.memory,0,VK_WHOLE_SIZE,0,&mapped)==VK_SUCCESS;
    if(!ok){overlayFreeBuffer(dev,b);return false;}
    b.mapped=static_cast<uint8_t*>(mapped);b.size=size;b.used=0;
    return true;
}

// A command buffer the layer owns: initialise its loader dispatch table via VK_LOADER_DATA_CALLBACK when provided.
bool overlayCommandBuffer(Device* dev,VkCommandPool pool,VkCommandBuffer& cb){
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool=pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
    if(dev->AllocateCommandBuffers(dev->handle,&ai,&cb)!=VK_SUCCESS){cb=VK_NULL_HANDLE;return false;}
    if(dev->setDeviceLoaderData){
        if(dev->setDeviceLoaderData(dev->handle,cb)!=VK_SUCCESS){
            dev->FreeCommandBuffers(dev->handle,pool,1,&cb);cb=VK_NULL_HANDLE;return false;
        }
    }else *reinterpret_cast<void**>(cb)=key(dev->handle);
    return true;
}

// Sampler, descriptor layout and pool, pipeline layout and shader modules shared by every swapchain.
bool overlayDeviceReady(Device* dev){
    auto& o=*dev->overlay;
    if(o.ready)return true;
    const VkDevice h=dev->handle;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter=sc.minFilter=VK_FILTER_LINEAR;sc.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=1;dl.pBindings=&binding;
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,16};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;pc.maxSets=16;pc.poolSizeCount=1;pc.pPoolSizes=&size;
    VkShaderModuleCreateInfo vm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};vm.codeSize=sizeof settings_ui_vert_spv;vm.pCode=settings_ui_vert_spv;
    VkShaderModuleCreateInfo fm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};fm.codeSize=sizeof settings_ui_frag_spv;fm.pCode=settings_ui_frag_spv;
    const bool objects=dev->CreateSampler(h,&sc,nullptr,&o.sampler)==VK_SUCCESS&&dev->CreateDescriptorSetLayout(h,&dl,nullptr,&o.setLayout)==VK_SUCCESS&&
        dev->CreateDescriptorPool(h,&pc,nullptr,&o.pool)==VK_SUCCESS&&dev->CreateShaderModule(h,&vm,nullptr,&o.vertex)==VK_SUCCESS&&
        dev->CreateShaderModule(h,&fm,nullptr,&o.fragment)==VK_SUCCESS;
    const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,OverlayPushBytes};
    VkPipelineLayoutCreateInfo lc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lc.setLayoutCount=1;lc.pSetLayouts=&o.setLayout;lc.pushConstantRangeCount=1;lc.pPushConstantRanges=&range;
    if(!objects||dev->CreatePipelineLayout(h,&lc,nullptr,&o.layout)!=VK_SUCCESS){
        if(o.layout){dev->DestroyPipelineLayout(h,o.layout,nullptr);o.layout=VK_NULL_HANDLE;}
        if(o.vertex){dev->DestroyShaderModule(h,o.vertex,nullptr);o.vertex=VK_NULL_HANDLE;}
        if(o.fragment){dev->DestroyShaderModule(h,o.fragment,nullptr);o.fragment=VK_NULL_HANDLE;}
        if(o.pool){dev->DestroyDescriptorPool(h,o.pool,nullptr);o.pool=VK_NULL_HANDLE;}
        if(o.setLayout){dev->DestroyDescriptorSetLayout(h,o.setLayout,nullptr);o.setLayout=VK_NULL_HANDLE;}
        if(o.sampler){dev->DestroySampler(h,o.sampler,nullptr);o.sampler=VK_NULL_HANDLE;}
        overlayDisable(dev,"descriptor objects failed");return false;
    }
    return o.ready=true;
}

void overlayTargetFree(Device* dev,OverlayTarget& t){
    const VkDevice h=dev->handle;
    for(auto& s:t.slots)if(s.submitted){
        if(dev->WaitForFences(h,1,&s.fence,VK_TRUE,OverlayWaitNs)==VK_TIMEOUT)
            dev->WaitForFences(h,1,&s.fence,VK_TRUE,UINT64_MAX);
        s.submitted=false;
    }
    for(auto& s:t.slots){
        if(s.framebuffer)dev->DestroyFramebuffer(h,s.framebuffer,nullptr);
        if(s.view)dev->DestroyImageView(h,s.view,nullptr);
        if(s.fence)dev->DestroyFence(h,s.fence,nullptr);
        if(s.done)dev->DestroySemaphore(h,s.done,nullptr);
        overlayFreeBuffer(dev,s.arena);
        for(auto& b:s.retired)overlayFreeBuffer(dev,b);
    }
    t.slots.clear();
    if(t.pool)dev->DestroyCommandPool(h,t.pool,nullptr);   // frees the command buffers
    if(t.pipeline)dev->DestroyPipeline(h,t.pipeline,nullptr);
    if(t.pass)dev->DestroyRenderPass(h,t.pass,nullptr);
    t.pool=VK_NULL_HANDLE;t.pipeline=VK_NULL_HANDLE;t.pass=VK_NULL_HANDLE;
}

// Render pass, pipeline, pool and per-image slots for `images` of t.format/extent. The image layout stays t.layout.
bool overlayTargetBuild(Device* dev,OverlayTarget& t,const std::vector<VkImage>& images){
    auto& o=*dev->overlay;
    const VkDevice h=dev->handle;
    t.srgb=overlayFormatKind(t.format)==2;
    const VkAttachmentDescription attachment{0,t.format,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,t.layout,t.layout};
    const VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;subpass.pColorAttachments=&ref;
    // The offscreen target is copied directly after the final layout transition.
    const bool readback=t.layout==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         readback?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,readback?VK_ACCESS_TRANSFER_READ_BIT:VkAccessFlags(0),0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=1;rc.pAttachments=&attachment;rc.subpassCount=1;rc.pSubpasses=&subpass;rc.dependencyCount=2;rc.pDependencies=deps;
    if(dev->CreateRenderPass(h,&rc,nullptr,&t.pass)!=VK_SUCCESS)return false;

    const VkPipelineShaderStageCreateInfo stages[2]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,o.vertex,"main",nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,o.fragment,"main",nullptr}};
    const VkVertexInputBindingDescription binding{0,sizeof(SettingsVertex),VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[3]={
        {0,0,VK_FORMAT_R32G32_SFLOAT,uint32_t(offsetof(SettingsVertex,x))},
        {1,0,VK_FORMAT_R32G32_SFLOAT,uint32_t(offsetof(SettingsVertex,u))},
        {2,0,VK_FORMAT_R8G8B8A8_UNORM,uint32_t(offsetof(SettingsVertex,rgba))}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount=1;vi.pVertexBindingDescriptions=&binding;vi.vertexAttributeDescriptionCount=3;vi.pVertexAttributeDescriptions=attributes;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1.f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable=VK_TRUE;blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp=VK_BLEND_OP_ADD;blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp=VK_BLEND_OP_ADD;
    blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cb.attachmentCount=1;cb.pAttachments=&blend;
    const VkDynamicState dynamic[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};ds.dynamicStateCount=2;ds.pDynamicStates=dynamic;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
    gp.pMultisampleState=&ms;gp.pColorBlendState=&cb;gp.pDynamicState=&ds;gp.layout=o.layout;gp.renderPass=t.pass;gp.subpass=0;
    if(dev->createNorthlightPipeline(gp,&t.pipeline)!=VK_SUCCESS)return false;

    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pc.queueFamilyIndex=t.family;
    if(dev->CreateCommandPool(h,&pc,nullptr,&t.pool)!=VK_SUCCESS)return false;
    t.slots.resize(images.size());
    for(size_t i=0;i<images.size();++i){
        auto& s=t.slots[i];
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.image=images[i];vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=t.format;vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fc.renderPass=t.pass;fc.attachmentCount=1;fc.pAttachments=&s.view;fc.width=t.extent.width;fc.height=t.extent.height;fc.layers=1;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if(dev->CreateImageView(h,&vc,nullptr,&s.view)!=VK_SUCCESS||dev->CreateFramebuffer(h,&fc,nullptr,&s.framebuffer)!=VK_SUCCESS||
           dev->CreateFence(h,&fi,nullptr,&s.fence)!=VK_SUCCESS||dev->CreateSemaphore(h,&si,nullptr,&s.done)!=VK_SUCCESS||
           !overlayCommandBuffer(dev,t.pool,s.cb))return false;
    }
    return true;
}

// ---- one frame ------------------------------------------------------------------------------------------
bool overlayFrameBegin(Device* dev,OverlayTarget& t,VkQueue queue,uint32_t image,nlvk::PresentTiming* timing=nullptr){
    overlayFrame=OverlayFrame{};
    if(image>=t.slots.size()||dev->overlay->disabled)return false;
    auto& s=t.slots[image];
    if(s.submitted){
        if(timing)timing->next(nlvk::PresentTiming::Fences);
        const VkResult waited=dev->WaitForFences(dev->handle,1,&s.fence,VK_TRUE,OverlayWaitNs);
        if(timing)timing->next(nlvk::PresentTiming::Panel);
        if(waited!=VK_SUCCESS){overlayDisable(dev,"fence wait failed",waited);return false;}
        s.submitted=false;
    }
    for(auto& b:s.retired)overlayFreeBuffer(dev,b);
    s.retired.clear();
    s.arena.used=0;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult r=dev->ResetCommandBuffer(s.cb,0);
    if(r==VK_SUCCESS)r=dev->BeginCommandBuffer(s.cb,&bi);
    if(r!=VK_SUCCESS){overlayDisable(dev,"command buffer begin failed",r);return false;}
    overlayFrame.dev=dev;overlayFrame.target=&t;overlayFrame.slot=&s;overlayFrame.queue=queue;overlayFrame.open=true;
    overlayFrame.timing=timing;
    return true;
}

// The finished command buffer, or null when nothing was drawn (the recording is simply reset by the next frame).
VkCommandBuffer overlayFrameEnd(){
    auto& f=overlayFrame;
    const bool drew=f.open&&f.drew;
    f.open=false;
    f.timing=nullptr;f.calibration=nullptr;
    if(!drew)return VK_NULL_HANDLE;
    f.dev->CmdEndRenderPass(f.slot->cb);
    const VkResult r=f.dev->EndCommandBuffer(f.slot->cb);
    if(r!=VK_SUCCESS){overlayDisable(f.dev,"command buffer end failed",r);return VK_NULL_HANDLE;}
    return f.slot->cb;
}

// ---- host callbacks (NorthlightNativeClient::VulkanSettingsHost) ------------------------------------------
// They work on overlayFrame: createFont needs the frame's queue and pool, drawList its command buffer.
void* overlayCreateFont(unsigned width,unsigned height,const void* rgba){
    auto& f=overlayFrame;
    if(!f.open||!width||!height||!rgba)return nullptr;
    Device* dev=f.dev;auto& o=*dev->overlay;const VkDevice h=dev->handle;
    auto* font=new OverlayFont;
    font->dev=dev;
    OverlayBuffer staging;
    VkCommandBuffer cb=VK_NULL_HANDLE;VkFence fence=VK_NULL_HANDLE;
    const VkDeviceSize bytes=VkDeviceSize(width)*height*4;
    bool ok=false;
    do{
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.imageType=VK_IMAGE_TYPE_2D;ic.format=VK_FORMAT_R8G8B8A8_UNORM;ic.extent={width,height,1};ic.mipLevels=1;ic.arrayLayers=1;
        ic.samples=VK_SAMPLE_COUNT_1_BIT;ic.tiling=VK_IMAGE_TILING_OPTIMAL;ic.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ic.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        if(dev->CreateImage(h,&ic,nullptr,&font->image)!=VK_SUCCESS)break;
        VkMemoryRequirements req{};dev->GetImageMemoryRequirements(h,font->image,&req);
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;
        mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits);
        if(mi.memoryTypeIndex==~0u)mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,0);
        if(mi.memoryTypeIndex==~0u||dev->AllocateMemory(h,&mi,nullptr,&font->memory)!=VK_SUCCESS||
           dev->BindImageMemory(h,font->image,font->memory,0)!=VK_SUCCESS)break;
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.image=font->image;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=ic.format;vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        if(dev->CreateImageView(h,&vc,nullptr,&font->view)!=VK_SUCCESS)break;
        if(!overlayBuffer(dev,staging,bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT))break;
        std::memcpy(staging.mapped,rgba,size_t(bytes));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if(!overlayCommandBuffer(dev,f.target->pool,cb)||dev->CreateFence(h,&fi,nullptr,&fence)!=VK_SUCCESS)break;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if(dev->BeginCommandBuffer(cb,&bi)!=VK_SUCCESS)break;
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.image=font->image;
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
        dev->CmdCopyBufferToImage(cb,staging.buffer,font->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cb;
        if(dev->EndCommandBuffer(cb)!=VK_SUCCESS)break;
        if(f.timing)f.timing->next(nlvk::PresentTiming::Submit);
        const auto submitted=dev->QueueSubmit(f.queue,1,&si,fence);
        if(f.timing)f.timing->next(submitted==VK_SUCCESS?nlvk::PresentTiming::Fences:nlvk::PresentTiming::Panel);
        if(submitted!=VK_SUCCESS)break;
        const VkResult waited=dev->WaitForFences(h,1,&fence,VK_TRUE,OverlayWaitNs);
        if(waited==VK_TIMEOUT)dev->WaitForFences(h,1,&fence,VK_TRUE,UINT64_MAX);
        if(f.timing)f.timing->next(nlvk::PresentTiming::Panel);
        if(waited!=VK_SUCCESS)break;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=o.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&o.setLayout;
        if(dev->AllocateDescriptorSets(h,&ai,&font->set)!=VK_SUCCESS)break;
        const VkDescriptorImageInfo image{o.sampler,font->view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=font->set;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
        dev->UpdateDescriptorSets(h,1,&write,0,nullptr);
        ok=true;
    }while(false);
    if(fence)dev->DestroyFence(h,fence,nullptr);
    if(cb)dev->FreeCommandBuffers(h,f.target->pool,1,&cb);
    overlayFreeBuffer(dev,staging);
    if(!ok){
        if(font->view)dev->DestroyImageView(h,font->view,nullptr);
        if(font->image)dev->DestroyImage(h,font->image,nullptr);
        if(font->memory)dev->FreeMemory(h,font->memory,nullptr);
        delete font;
        overlayDisable(dev,"font upload failed");
        f.open=false;
        return nullptr;
    }
    std::lock_guard<std::mutex> g(o.lock);
    o.fonts.insert(font);
    return font;
}

void overlayFreeFont(OverlayFont* font){
    Device* dev=font->dev;auto& o=*dev->overlay;const VkDevice h=dev->handle;
    if(font->set)dev->FreeDescriptorSets(h,o.pool,1,&font->set);
    if(font->view)dev->DestroyImageView(h,font->view,nullptr);
    if(font->image)dev->DestroyImage(h,font->image,nullptr);
    if(font->memory)dev->FreeMemory(h,font->memory,nullptr);
    delete font;
}

void overlayDestroyFont(void* handle){
    auto* font=static_cast<OverlayFont*>(handle);
    if(!font)return;
    Device* dev=font->dev;
    {std::lock_guard<std::mutex> g(dev->overlay->lock);dev->overlay->fonts.erase(font);}
    dev->DeviceWaitIdle(dev->handle);   // a frame in flight may still sample it; this is a rare teardown path
    overlayFreeFont(font);
}

void overlayDrawList(unsigned width,unsigned height,void* fontHandle,const SettingsVertex* vertices,unsigned vertexCount,
                     const std::uint16_t* indices,unsigned indexCount,const SettingsDraw* draws,unsigned drawCount){
    auto& f=overlayFrame;
    auto* font=static_cast<OverlayFont*>(fontHandle);
    if(!f.open||!font||!vertexCount||!indexCount||!drawCount||!width||!height)return;
    Device* dev=f.dev;auto& o=*dev->overlay;auto& t=*f.target;auto& s=*f.slot;const VkCommandBuffer cb=s.cb;
    const auto align4=[](VkDeviceSize v){return (v+3)&~VkDeviceSize(3);};
    const VkDeviceSize vertexBytes=VkDeviceSize(vertexCount)*sizeof(SettingsVertex),indexBytes=VkDeviceSize(indexCount)*sizeof(std::uint16_t);
    VkDeviceSize vertexAt=align4(s.arena.used),indexAt=align4(vertexAt+vertexBytes);
    if(!s.arena.buffer||indexAt+indexBytes>s.arena.size){
        // Earlier draws of this frame use the old arena; it lives until the slot's fence has signalled.
        OverlayBuffer grown;
        const VkDeviceSize need=align4(vertexBytes)+indexBytes;
        if(!overlayBuffer(dev,grown,std::max<VkDeviceSize>({need,s.arena.size*2,VkDeviceSize(1)<<20}),
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT)){
            overlayDisable(dev,"vertex buffer failed");f.open=false;return;
        }
        if(s.arena.buffer)s.retired.push_back(s.arena);
        s.arena=grown;
        vertexAt=0;indexAt=align4(vertexBytes);
    }
    std::memcpy(s.arena.mapped+vertexAt,vertices,size_t(vertexBytes));
    std::memcpy(s.arena.mapped+indexAt,indices,size_t(indexBytes));
    s.arena.used=indexAt+indexBytes;

    if(!f.pass){
        VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rb.renderPass=t.pass;rb.framebuffer=s.framebuffer;rb.renderArea={{0,0},t.extent};
        dev->CmdBeginRenderPass(cb,&rb,VK_SUBPASS_CONTENTS_INLINE);
        dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.pipeline);
        const VkViewport viewport{0.f,0.f,float(t.extent.width),float(t.extent.height),0.f,1.f};
        dev->CmdSetViewport(cb,0,1,&viewport);
        f.pass=true;
    }
    const float push[5]={2.f/float(width),2.f/float(height),-1.f,-1.f,t.srgb?1.f:0.f};
    dev->CmdPushConstants(cb,o.layout,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,OverlayPushBytes,push);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,o.layout,0,1,&font->set,0,nullptr);
    dev->CmdBindVertexBuffers(cb,0,1,&s.arena.buffer,&vertexAt);
    dev->CmdBindIndexBuffer(cb,s.arena.buffer,indexAt,VK_INDEX_TYPE_UINT16);
    for(unsigned i=0;i<drawCount;++i){
        const SettingsDraw& d=draws[i];
        const int x0=std::max(d.clip[0],0),y0=std::max(d.clip[1],0);
        const int x1=std::min(d.clip[2],int(t.extent.width)),y1=std::min(d.clip[3],int(t.extent.height));
        if(x1<=x0||y1<=y0||!d.indexCount||uint64_t(d.firstIndex)+d.indexCount>indexCount)continue;
        const VkRect2D scissor{{x0,y0},{uint32_t(x1-x0),uint32_t(y1-y0)}};
        dev->CmdSetScissor(cb,0,1,&scissor);
        dev->CmdDrawIndexed(cb,d.indexCount,1,d.firstIndex,int32_t(d.baseVertex),0);
        f.drew=true;
    }
}

bool overlayCanCalibrate(){return overlayFrame.open&&overlayFrame.calibration;}
void overlayCalibration(const float* rect,const float* colour){
    if(overlayCanCalibrate())overlayFrame.calibration->add(rect,colour);
}

// The host the panel session passes to NorthlightOverlay::createVulkan, with the adapter of `dev`.
NorthlightNativeClient::VulkanSettingsHost overlayHost(Device* dev){
    NorthlightNativeClient::VulkanSettingsHost host{overlayCreateFont,overlayDestroyFont,overlayDrawList,overlayCanCalibrate,overlayCalibration};
    Instance* inst=instanceOf(dev->physical);
    if(!inst)return host;
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    if(inst->GetPhysicalDeviceProperties2){
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&id};
        inst->GetPhysicalDeviceProperties2(dev->physical,&p2);
        props=p2.properties;
    }else inst->GetPhysicalDeviceProperties(dev->physical,&props);
    if(id.deviceLUIDValid)std::memcpy(&host.adapterLuid,id.deviceLUID,sizeof host.adapterLuid);
    host.adapterVendor=props.vendorID;host.adapterDevice=props.deviceID;
    snprintf(host.adapterName,sizeof host.adapterName,"%s",props.deviceName);
    return host;
}

// ---- swapchains and the present -------------------------------------------------------------------------
void overlaySwapchainNew(Device* dev,const VkSwapchainCreateInfoKHR* info,VkSwapchainKHR swapchain){
    if(!dev->overlay)return;
    auto swap=std::make_unique<OverlaySwap>();
    swap->format=info->imageFormat;swap->extent=info->imageExtent;
    {
        std::lock_guard<std::mutex> g(overlaySurfaceLock());
        const auto w=overlaySurfaces().find(info->surface);
        if(w!=overlaySurfaces().end())swap->hwnd=w->second;
    }
    static std::atomic<bool> noWindowLogged{false},formatLogged{false};
    if(!swap->hwnd){
        swap->refused=true;
        if(!noWindowLogged.exchange(true))logf("OVERLAY unavailable: no window for swapchain");
    }else if(!overlayFormatKind(info->imageFormat)||info->imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR){
        swap->refused=true;
        if(!formatLogged.exchange(true))logf("OVERLAY unavailable: format %d",int(info->imageFormat));
    }
    std::lock_guard<std::mutex> g(dev->overlay->lock);
    dev->overlay->swaps[swapchain]=std::move(swap);
}

void overlaySwapchainGone(Device* dev,VkSwapchainKHR swapchain){
    auto* o=dev->overlay;
    if(!o)return;
    std::lock_guard<std::mutex> frame(o->frameLock);
    std::unique_ptr<OverlaySwap> swap;
    std::vector<std::uintptr_t> remaining;
    {
        std::lock_guard<std::mutex> g(o->lock);
        const auto i=o->swaps.find(swapchain);
        if(i==o->swaps.end())return;
        swap=std::move(i->second);
        o->swaps.erase(i);
        for(const auto& entry:o->swaps)remaining.push_back(reinterpret_cast<std::uintptr_t>(entry.second->hwnd));
    }
    // The panel goes with the window's last swapchain; a recreate (resize, fullscreen, vsync) keeps it open.
    if(swap->hwnd&&!nlvk::windowStillShown(remaining,reinterpret_cast<std::uintptr_t>(swap->hwnd)))layerPanelGone(swap->hwnd);   // restores the window procedure
    overlayTargetFree(dev,swap->target);
}

void overlayDeviceGone(Device* dev){
    auto* o=dev->overlay;
    if(!o)return;
    const VkDevice h=dev->handle;
    layerPanelGone(nullptr);
    dev->DeviceWaitIdle(h);
    for(auto& entry:o->swaps)overlayTargetFree(dev,entry.second->target);
    o->swaps.clear();
    for(auto* font:o->fonts)overlayFreeFont(font);
    o->fonts.clear();
    if(o->layout)dev->DestroyPipelineLayout(h,o->layout,nullptr);
    if(o->vertex)dev->DestroyShaderModule(h,o->vertex,nullptr);
    if(o->fragment)dev->DestroyShaderModule(h,o->fragment,nullptr);
    if(o->pool)dev->DestroyDescriptorPool(h,o->pool,nullptr);
    if(o->setLayout)dev->DestroyDescriptorSetLayout(h,o->setLayout,nullptr);
    if(o->sampler)dev->DestroySampler(h,o->sampler,nullptr);
    dev->overlay=nullptr;
    delete o;
}

// The window and size of the first overlay-capable swapchain of a present (false: none).
// `drawable` is false for a swapchain the panel cannot be drawn into (format); its window still serves the hotkeys.
bool overlayWindowOf(Device* dev,const VkPresentInfoKHR* info,HWND& hwnd,VkExtent2D& extent,bool& drawable,VkFormat& format){
    auto* o=dev->overlay;
    if(!o)return false;
    std::lock_guard<std::mutex> g(o->lock);
    bool found=false;
    for(uint32_t i=0;i<info->swapchainCount;++i){
        const auto s=o->swaps.find(info->pSwapchains[i]);
        if(s==o->swaps.end()||!s->second->hwnd)continue;
        if(found&&s->second->refused)continue;
        hwnd=s->second->hwnd;extent=s->second->extent;format=s->second->format;drawable=!s->second->refused&&!o->disabled;found=true;
        if(drawable)break;
    }
    return found;
}

// QueuePresentKHR. `draw` (the panel session, step 9) calls the host callbacks for the first overlay-capable
// swapchain of the present. The HDR conversion follows the panel draw, including when the panel is closed.
VkResult overlayPresent(Device* dev,VkQueue queue,const VkPresentInfoKHR* info,const OverlayDrawFn& draw,nlvk::PresentTiming& timing){
    auto* o=dev->overlay;
    if(!draw||!o||o->disabled||!info->swapchainCount)return hdrWsiPresent(dev,queue,info,timing,nullptr);
    timing.next(nlvk::PresentTiming::Order);
    std::lock_guard<std::mutex> frame(o->frameLock);
    timing.next(nlvk::PresentTiming::Panel);
    OverlaySwap* swap=nullptr;VkSwapchainKHR chain=VK_NULL_HANDLE;uint32_t image=0,family=0;
    {
        std::lock_guard<std::mutex> g(o->lock);
        const auto q=o->queueFamily.find(queue);
        for(uint32_t i=0;q!=o->queueFamily.end()&&i<info->swapchainCount&&!swap;++i){
            const auto s=o->swaps.find(info->pSwapchains[i]);
            if(s==o->swaps.end()||s->second->refused)continue;
            swap=s->second.get();chain=info->pSwapchains[i];image=info->pImageIndices[i];family=q->second;
        }
    }
    if(!swap)return hdrWsiPresent(dev,queue,info,timing,nullptr);
    if(!swap->built){
        swap->built=true;   // one try: a failure disables the overlay
        auto& t=swap->target;
        t.format=swap->format;t.extent=swap->extent;t.family=family;
        t.layout=hdrWsiProxy(dev,chain)?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        uint32_t count=0;
        std::vector<VkImage> images;
        VkResult r=GetSwapchainImagesKHR(dev->handle,chain,&count,nullptr);
        if(r==VK_SUCCESS){
            images.resize(count);
            r=GetSwapchainImagesKHR(dev->handle,chain,&count,images.data());
        }
        if(r!=VK_SUCCESS||images.empty()||family>=o->graphicsFamily.size()||!o->graphicsFamily[family]||!overlayDeviceReady(dev)||
           !overlayTargetBuild(dev,t,images)){
            overlayDisable(dev,"swapchain objects failed",r);
            return hdrWsiPresent(dev,queue,info,timing,nullptr);
        }
        logf("OVERLAY ready: %ux%u format=%d images=%zu",t.extent.width,t.extent.height,int(t.format),images.size());
    }
    if(o->disabled||family!=swap->target.family||!overlayFrameBegin(dev,swap->target,queue,image,&timing))
        return hdrWsiPresent(dev,queue,info,timing,nullptr);
    HdrCalibrationBatch calibration;
    if(swap->target.layout==VK_IMAGE_LAYOUT_GENERAL){
        calibration.chain=chain;
        overlayFrame.calibration=&calibration;
    }
    draw(swap->hwnd,swap->extent.width,swap->extent.height);
    const VkCommandBuffer cb=overlayFrameEnd();
    if(!cb)return hdrWsiPresent(dev,queue,info,timing,nullptr);
    auto& slot=swap->target.slots[image];
    const std::vector<VkPipelineStageFlags> stages(info->waitSemaphoreCount,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount=info->waitSemaphoreCount;si.pWaitSemaphores=info->pWaitSemaphores;si.pWaitDstStageMask=stages.data();
    si.commandBufferCount=1;si.pCommandBuffers=&cb;si.signalSemaphoreCount=1;si.pSignalSemaphores=&slot.done;
    VkResult r=dev->ResetFences(dev->handle,1,&slot.fence);
    if(r==VK_SUCCESS){
        timing.next(nlvk::PresentTiming::Submit);
        r=dev->QueueSubmit(queue,1,&si,slot.fence);
        timing.next(nlvk::PresentTiming::Panel);
    }
    if(r!=VK_SUCCESS){overlayDisable(dev,"queue submit failed",r);return hdrWsiPresent(dev,queue,info,timing,nullptr);}
    slot.submitted=true;
    VkPresentInfoKHR ours=*info;
    ours.waitSemaphoreCount=1;ours.pWaitSemaphores=&slot.done;
    return hdrWsiPresent(dev,queue,&ours,timing,calibration.count?&calibration:nullptr);
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
// tests/vklayer_gpu.cpp: the recording path above without a swapchain. An offscreen 128x64 BGRA image stands in
// for the swapchain image (its layout stays TRANSFER_SRC_OPTIMAL: the fixture device has no WSI). One font, two
// quads in one list (the second drawn with a base vertex and clipped to a 16x16 corner), then a read-back.
int overlaySelftest(VkDevice device,VkQueue queue,uint32_t family,uint32_t* covered,uint32_t* uncovered,uint32_t* clippedOut){
    Device* dev=deviceOf(device);
    if(!dev||!dev->overlay||!queue)return 1;
    auto& o=*dev->overlay;
    std::lock_guard<std::mutex> frame(o.frameLock);
    constexpr uint32_t W=128,H=64;
    const VkDevice h=dev->handle;
    OverlayTarget t;
    OverlayBuffer readback;
    VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkFence fence=VK_NULL_HANDLE;
    void* font=nullptr;
    int bad=1;
    do{
        if(o.disabled||!overlayDeviceReady(dev))break;
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.imageType=VK_IMAGE_TYPE_2D;ic.format=VK_FORMAT_B8G8R8A8_UNORM;ic.extent={W,H,1};ic.mipLevels=1;ic.arrayLayers=1;
        ic.samples=VK_SAMPLE_COUNT_1_BIT;ic.tiling=VK_IMAGE_TILING_OPTIMAL;
        ic.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ic.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        VkMemoryRequirements req{};
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        if(dev->CreateImage(h,&ic,nullptr,&image)!=VK_SUCCESS)break;
        dev->GetImageMemoryRequirements(h,image,&req);
        mi.allocationSize=req.size;mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits);
        if(mi.memoryTypeIndex==~0u||dev->AllocateMemory(h,&mi,nullptr,&memory)!=VK_SUCCESS||dev->BindImageMemory(h,image,memory,0)!=VK_SUCCESS)break;
        if(!overlayBuffer(dev,readback,W*H*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT))break;
        t.format=ic.format;t.extent={W,H};t.family=family;t.layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        if(!overlayTargetBuild(dev,t,{image}))break;

        // Clear to opaque black, then draw (cb 1: ours below), then read back.
        VkCommandBuffer prepare=VK_NULL_HANDLE,read=VK_NULL_HANDLE;
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if(!overlayCommandBuffer(dev,t.pool,prepare)||!overlayCommandBuffer(dev,t.pool,read))break;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        auto barrier=[&](VkCommandBuffer cb,VkImageLayout from,VkImageLayout to,VkPipelineStageFlags srcStage,VkAccessFlags src,
                         VkPipelineStageFlags dstStage,VkAccessFlags dst){
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.srcAccessMask=src;b.dstAccessMask=dst;b.oldLayout=from;b.newLayout=to;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange=range;
            dev->CmdPipelineBarrier(cb,srcStage,dstStage,0,0,nullptr,0,nullptr,1,&b);
        };
        dev->BeginCommandBuffer(prepare,&bi);
        barrier(prepare,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
        const VkClearColorValue black{{0.f,0.f,0.f,1.f}};
        dev->CmdClearColorImage(prepare,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&range);
        barrier(prepare,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        if(dev->EndCommandBuffer(prepare)!=VK_SUCCESS)break;

        if(!overlayFrameBegin(dev,t,queue,0))break;
        const std::uint32_t whiteTexels[16]={~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u,~0u};
        font=overlayCreateFont(4,4,whiteTexels);
        if(!font)break;
        const auto quad=[](SettingsVertex* v,float x0,float y0,float x1,float y1,std::uint32_t rgba){
            v[0]={x0,y0,.5f,.5f,rgba};v[1]={x1,y0,.5f,.5f,rgba};v[2]={x1,y1,.5f,.5f,rgba};v[3]={x0,y1,.5f,.5f,rgba};
        };
        SettingsVertex vertices[8];
        quad(vertices,8,8,24,24,0xFFFFFFFFu);        // white 16x16, unclipped
        quad(vertices+4,40,8,72,40,0xFF0000FFu);     // red 32x32 (R is the low byte), clipped to x 48..64, y 16..32
        const std::uint16_t indices[12]={0,1,2,0,2,3,0,1,2,0,2,3};
        const SettingsDraw draws[2]={{{0,0,int(W),int(H)},0,6,0},{{48,16,64,32},6,6,4}};
        overlayDrawList(W,H,font,vertices,8,indices,12,draws,2);
        const VkCommandBuffer ours=overlayFrameEnd();
        if(!ours)break;

        dev->BeginCommandBuffer(read,&bi);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={W,H,1};
        dev->CmdCopyImageToBuffer(read,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&copy);
        if(dev->EndCommandBuffer(read)!=VK_SUCCESS)break;

        const VkCommandBuffer commands[3]={prepare,ours,read};
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=3;si.pCommandBuffers=commands;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if(dev->CreateFence(h,&fi,nullptr,&fence)!=VK_SUCCESS||dev->QueueSubmit(queue,1,&si,fence)!=VK_SUCCESS)break;
        const VkResult waited=dev->WaitForFences(h,1,&fence,VK_TRUE,OverlayWaitNs);
        if(waited==VK_TIMEOUT)dev->WaitForFences(h,1,&fence,VK_TRUE,UINT64_MAX);
        if(waited!=VK_SUCCESS)break;

        uint32_t cover=0,outside=0;bad=0;
        for(uint32_t y=0;y<H;++y)for(uint32_t x=0;x<W;++x){
            const uint8_t* p=readback.mapped+(size_t(y)*W+x)*4;   // B, G, R, A
            const bool painted=p[0]||p[1]||p[2];
            const bool a=x>=8&&x<24&&y>=8&&y<24,b=x>=48&&x<64&&y>=16&&y<32,inB=x>=40&&x<72&&y>=8&&y<40;
            cover+=painted;
            if(painted&&inB&&!b)++outside;
            if(a&&!(p[0]==255&&p[1]==255&&p[2]==255))++bad;
            if(b&&!(p[0]==0&&p[1]==0&&p[2]==255))++bad;
            if(painted&&!a&&!b)++bad;
        }
        *covered=cover;*uncovered=W*H-cover;*clippedOut=outside;
        logf("OVERLAY selftest covered=%u uncovered=%u clippedOut=%u bad=%d",cover,W*H-cover,outside,bad);
    }while(false);
    if(font)overlayDestroyFont(font);
    if(fence)dev->DestroyFence(h,fence,nullptr);
    overlayTargetFree(dev,t);
    overlayFreeBuffer(dev,readback);
    if(image)dev->DestroyImage(h,image,nullptr);
    if(memory)dev->FreeMemory(h,memory,nullptr);
    return bad;
}
#endif
