// ---- effect host (migration plan groundwork G2) -------------------------------------------------------
// Included by vk_layer_northlight.cpp inside its anonymous namespace (it uses Device, logf and hid). Every
// fullscreen pass the layer injects after the world pass runs through here. The host owns:
//   - per world framebuffer (colour view, depth view, depth image, size): a sampled view of the world depth,
//     named targets made on first use (half-resolution AO, the masks, the scene copy), and the framebuffers
//     and descriptor sets over them. All of it is freed when the client destroys the view or image it was
//     made over (hostForget), when every command buffer that used it has completed;
//   - for every pass: nearest and linear samplers, one descriptor layout in the ABI of the effects that
//     scripts/integrations/wowdecomp/build_vulkan_effects.py translates (sampler sN at binding N,
//     `Regs { vec4 c[256]; }` at binding 16, effectUV at location 0, from effect.vert), render passes and
//     pipelines by shape, and the Regs uniform buffer;
//   - GPU timestamps for each pass, summed per pass name and logged (EFFECTS lines).
// The pass description follows GxEffects::Pass in the source-linked build (target, textures, constant rows,
// blend), but shares no code with it. The rows are filled with src/core/effect_registers.h, which the D3D9
// proxy and the source-linked build use too. hostLock guards everything here.

std::mutex hostLock;

uint32_t deviceMemoryType(Device* dev,uint32_t bits,VkMemoryPropertyFlags required=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT){
    for(uint32_t i=0;i<dev->memory.memoryTypeCount;++i)
        if((bits&(1u<<i))&&(dev->memory.memoryTypes[i].propertyFlags&required)==required)return i;
    return ~0u;
}

bool hostCreateRegs(Device* dev,VkBuffer& buffer,VkDeviceMemory& memory,VkResult* error=nullptr,
                    VkDeviceSize bytes=RegsBytes,void** mapped=nullptr){
    const VkDevice device=dev->handle;
    const auto fail=[&](VkResult result){if(error)*error=result;return false;};
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bc.size=bytes;
    bc.usage=mapped?VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT:(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkBuffer regs;
    VkResult result=dev->CreateBuffer(device,&bc,nullptr,&regs);
    if(result!=VK_SUCCESS)return fail(result);
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(device,regs,&req);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;
    constexpr VkMemoryPropertyFlags coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT|(mapped?coherent:0));
    if(mapped&&mi.memoryTypeIndex==~0u)mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,coherent);
    VkDeviceMemory allocation;
    result=mi.memoryTypeIndex==~0u?VK_ERROR_FEATURE_NOT_PRESENT:dev->AllocateMemory(device,&mi,nullptr,&allocation);
    if(result!=VK_SUCCESS){
        dev->DestroyBuffer(device,regs,nullptr);return fail(result);
    }
    result=dev->BindBufferMemory(device,regs,allocation,0);
    if(result==VK_SUCCESS&&mapped)result=dev->MapMemory(device,allocation,0,bytes,0,mapped);
    if(result!=VK_SUCCESS){
        dev->DestroyBuffer(device,regs,nullptr);dev->FreeMemory(device,allocation,nullptr);return fail(result);
    }
    buffer=regs;memory=allocation;return true;
}

// Under hostLock.
VkResult hostAddPool(Device* dev){
    uint32_t MaxSets=256;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* sets=std::getenv("NORTHLIGHT_TEST_HOST_POOL_SETS"))MaxSets=uint32_t(std::atoi(sets));
#endif
    // The compute sets (hostComputeSet) draw their combined image samplers, Regs buffer and storage image from these pools too.
    VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,MaxSets*HostTextures},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,MaxSets},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,MaxSets},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,MaxSets},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,MaxSets}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;pc.maxSets=MaxSets;pc.poolSizeCount=5;pc.pPoolSizes=sizes;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    const auto result=dev->CreateDescriptorPool(dev->handle,&pc,nullptr,&pool);
    if(result!=VK_SUCCESS)return result;
    try{dev->host.pools.push_back(pool);}
    catch(const std::bad_alloc&){
        dev->DestroyDescriptorPool(dev->handle,pool,nullptr);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return VK_SUCCESS;
}
// A frame that shadows many lamps needs a set per lamp, and several frames are in flight. Under hostLock.
VkDescriptorSet hostAllocateSet(Device* dev,VkDescriptorSetLayout layout,VkDescriptorPool& owner){
    constexpr size_t MaxPools=32;
    auto& pools=dev->host.pools;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};ai.descriptorSetCount=1;ai.pSetLayouts=&layout;
    const size_t existing=pools.size();
    for(size_t i=0;i<=existing&&i<MaxPools;++i){
        if(i==existing&&hostAddPool(dev)!=VK_SUCCESS)break;
        ai.descriptorPool=pools[i];
        VkDescriptorSet set=VK_NULL_HANDLE;
        const auto result=dev->AllocateDescriptorSets(dev->handle,&ai,&set);
        if(result==VK_SUCCESS){owner=ai.descriptorPool;return set;}
        // A fresh pool has no users. Repeating the same allocation in
        // another empty pool would only retain more driver memory.
        if(i==existing){
            dev->DestroyDescriptorPool(dev->handle,pools.back(),nullptr);
            pools.pop_back();
            break;
        }
        if(result!=VK_ERROR_OUT_OF_POOL_MEMORY&&result!=VK_ERROR_FRAGMENTED_POOL)break;
    }
    return VK_NULL_HANDLE;
}

// A failed allocation says nothing about whether this recipe will work on the next recording.
bool hostAllocationFailed(VkResult result){
    return result==VK_ERROR_OUT_OF_DEVICE_MEMORY||result==VK_ERROR_OUT_OF_HOST_MEMORY;
}

// Make room for one plain cache entry before asking the driver for its
// handle. A failed allocation leaves all existing entries available.
template<class Cache> bool hostReserveOne(Cache& entries){
    if(entries.size()<entries.capacity())return true;
    try{entries.reserve(2*entries.size()+1);}
    catch(const std::bad_alloc&){return false;}
    return true;
}

// A failed driver call may leave an undefined output. Publish only successful
// handles so cleanup and retries never see a partially created object.
struct HostCreate {
    VkDevice device;
    VkResult result=VK_SUCCESS;
    bool check(VkResult value){result=value;return result==VK_SUCCESS;}
    template<class Create,class Info,class Handle>
    bool operator()(Create create,const Info& info,Handle& out){
        Handle handle{};
        if(!check(create(device,&info,nullptr,&handle)))return false;
        out=handle;return true;
    }
};

void hostFreeCore(Device* dev){
    auto& s=dev->host;
    const VkDevice h=dev->handle;
    if(s.vertex)dev->DestroyShaderModule(h,s.vertex,nullptr);
    if(s.layout)dev->DestroyPipelineLayout(h,s.layout,nullptr);
    if(s.setLayout)dev->DestroyDescriptorSetLayout(h,s.setLayout,nullptr);
    if(s.nearest)dev->DestroySampler(h,s.nearest,nullptr);
    if(s.linear)dev->DestroySampler(h,s.linear,nullptr);
    if(s.regs)dev->DestroyBuffer(h,s.regs,nullptr);
    if(s.regsMemory)dev->FreeMemory(h,s.regsMemory,nullptr);
    s.vertex={};s.layout={};s.setLayout={};s.nearest={};s.linear={};s.regs={};s.regsMemory={};
    s.ok=false;
}

// The shared objects. Under hostLock.
bool hostInit(Device* dev){
    auto& s=dev->host;
    if(s.ok)return true;
    if(s.tried&&(!s.initRetry.delay||s.initRetry.waiting(GetTickCount64())))return false;
    s.tried=true;
    VkDevice h=dev->handle;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter=sc.minFilter=VK_FILTER_NEAREST;sc.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sc.maxLod=0.f;
    VkSamplerCreateInfo lc=sc;lc.magFilter=lc.minFilter=VK_FILTER_LINEAR;
    VkDescriptorSetLayoutBinding bindings[HostTextures+2];
    for(uint32_t i=0;i<HostTextures;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    bindings[HostTextures]={RegsBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    bindings[HostTextures+1]={WeatherArtBinding,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=HostTextures+2;dl.pBindings=bindings;
    VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&s.setLayout;
    VkShaderModuleCreateInfo vm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};vm.codeSize=sizeof effect_vert_spv;vm.pCode=effect_vert_spv;
    HostCreate make{h};
    // Register the pool last. An earlier failure cannot invalidate sets from
    // other passes or leave an extra pool in the shared list on each retry.
    if(!make(dev->CreateSampler,sc,s.nearest)||!make(dev->CreateSampler,lc,s.linear)||
       !make(dev->CreateDescriptorSetLayout,dl,s.setLayout)||!make(dev->CreatePipelineLayout,plc,s.layout)||
       !make(dev->CreateShaderModule,vm,s.vertex)||!hostCreateRegs(dev,s.regs,s.regsMemory,&make.result)||
       !make.check(hostAddPool(dev))){
        hostFreeCore(dev);
        if(!s.initRetry.delay)logf("EFFECTHOST initialisation failed r=%d",int(make.result));
        if(hostAllocationFailed(make.result))s.initRetry.fail(GetTickCount64());else s.initRetry={};
        return false;
    }
    s.initRetry={};
    if(s.timestampBits&&s.timestampPeriod>0.f){
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qc.queryType=VK_QUERY_TYPE_TIMESTAMP;qc.queryCount=HostTimer::Slots*HostTimer::Stages*2;
        if(dev->CreateQueryPool(h,&qc,nullptr,&s.timer.pool)!=VK_SUCCESS)s.timer.pool=VK_NULL_HANDLE;
        if(s.timer.pool&&s.timer.shadowStats){
            qc.queryType=VK_QUERY_TYPE_PIPELINE_STATISTICS;qc.queryCount=HostTimer::Slots*2;
            qc.pipelineStatistics=VK_QUERY_PIPELINE_STATISTIC_INPUT_ASSEMBLY_PRIMITIVES_BIT|
                VK_QUERY_PIPELINE_STATISTIC_VERTEX_SHADER_INVOCATIONS_BIT|VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_INVOCATIONS_BIT|
                VK_QUERY_PIPELINE_STATISTIC_GEOMETRY_SHADER_PRIMITIVES_BIT|VK_QUERY_PIPELINE_STATISTIC_CLIPPING_INVOCATIONS_BIT|
                VK_QUERY_PIPELINE_STATISTIC_CLIPPING_PRIMITIVES_BIT|VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT;
            if(dev->CreateQueryPool(h,&qc,nullptr,&s.timer.statistics)!=VK_SUCCESS)s.timer.statistics=VK_NULL_HANDLE;
        }
        if(NorthlightShadowCounters::enabled())logf("SHADOW_GPU backend=Vulkan statistics=%s",s.timer.statistics?"enabled":"unavailable");
        s.timer.msPerTick=double(s.timestampPeriod)*1e-6;
        s.timer.mask=s.timestampBits>=64?~0ull:((1ull<<s.timestampBits)-1);
    }
    logf("EFFECTHOST ready: regs %llu bytes at binding %u, %u samplers, timestamps %s",(unsigned long long)RegsBytes,RegsBinding,HostTextures,
         s.timer.pool?"on":"off (the queue has no timestamps)");
    s.ok=true;
    return true;
}

// A single-attachment colour pass. Under hostLock.
VkRenderPass hostRenderPass(Device* dev,VkFormat format,VkAttachmentLoadOp load,VkImageLayout initial,VkImageLayout final,
                            VkResult* error=nullptr){
    for(const auto& p:dev->host.passes)if(p.format==format&&p.load==load&&p.initial==initial&&p.final==final)return p.pass;
    if(!hostReserveOne(dev->host.passes)){
        if(error)*error=VK_ERROR_OUT_OF_HOST_MEMORY;
        return VK_NULL_HANDLE;
    }
    VkAttachmentDescription a{0,format,VK_SAMPLE_COUNT_1_BIT,load,VK_ATTACHMENT_STORE_OP_STORE,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,initial,final};
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sp.colorAttachmentCount=1;sp.pColorAttachments=&ref;
    const VkPipelineStageFlags before=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,before,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=1;rc.pAttachments=&a;rc.subpassCount=1;rc.pSubpasses=&sp;rc.dependencyCount=2;rc.pDependencies=deps;
    VkRenderPass out=VK_NULL_HANDLE;
    const auto result=dev->CreateRenderPass(dev->handle,&rc,nullptr,&out);
    if(error&&result!=VK_SUCCESS){*error=result;return VK_NULL_HANDLE;}
    if(hostAllocationFailed(result))return VK_NULL_HANDLE;
    if(result!=VK_SUCCESS)out=VK_NULL_HANDLE;
    dev->host.passes.push_back({format,load,initial,final,out});
    return out;
}

// The world colour pass (LOAD, kept in its layout) with the world depth-stencil bound read-only for the stencil test (receiver marks).
// Its depth-stencil stays in DEPTH_STENCIL_READ_ONLY_OPTIMAL, where hostDepthBarrier leaves it. Under hostLock.
VkRenderPass hostRenderPassStencil(Device* dev,VkFormat color,VkFormat depth,VkImageLayout colorLayout){
    for(const auto& p:dev->host.stencilPasses)if(p.color==color&&p.depth==depth&&p.colorLayout==colorLayout)return p.pass;
    if(!hostReserveOne(dev->host.stencilPasses))return VK_NULL_HANDLE;
    constexpr auto readOnly=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkAttachmentDescription a[2]={
        {0,color,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         VK_ATTACHMENT_STORE_OP_DONT_CARE,colorLayout,colorLayout},
        {0,depth,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_LOAD,
         VK_ATTACHMENT_STORE_OP_STORE,readOnly,readOnly}};
    VkAttachmentReference colorRef{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depthRef{1,readOnly};
    VkSubpassDescription sp{};sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sp.colorAttachmentCount=1;sp.pColorAttachments=&colorRef;
    sp.pDepthStencilAttachment=&depthRef;
    const VkPipelineStageFlags tests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags before=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,before,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|tests,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=2;rc.pAttachments=a;rc.subpassCount=1;rc.pSubpasses=&sp;rc.dependencyCount=2;rc.pDependencies=deps;
    VkRenderPass out=VK_NULL_HANDLE;
    const auto result=dev->CreateRenderPass(dev->handle,&rc,nullptr,&out);
    if(hostAllocationFailed(result))return VK_NULL_HANDLE;
    if(result!=VK_SUCCESS)out=VK_NULL_HANDLE;
    dev->host.stencilPasses.push_back({color,depth,colorLayout,out});
    return out;
}

// The subpass describes every fragment output. Only bound images appear in
// the attachment descriptions, framebuffer and clear values. Under hostLock.
VkRenderPass hostRenderPassMulti(Device* dev,const VkFormat (&formats)[3],uint32_t count,VkAttachmentLoadOp load,VkImageLayout initial,
                                 VkImageLayout worldLayout=VK_IMAGE_LAYOUT_UNDEFINED){
    if(!count||count>3||formats[0]==VK_FORMAT_UNDEFINED)return VK_NULL_HANDLE;
    for(const auto& p:dev->host.multiPasses)
        if(p.count==count&&p.worldLayout==worldLayout&&p.load==load&&p.initial==initial&&std::equal(formats,formats+3,p.format))return p.pass;
    if(!hostReserveOne(dev->host.multiPasses))return VK_NULL_HANDLE;
    VkAttachmentDescription a[3];VkAttachmentReference ref[3];
    uint32_t descCount=0;
    for(uint32_t i=0;i<count;++i){
        if(formats[i]==VK_FORMAT_UNDEFINED){
            ref[i]={VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_UNDEFINED};
            continue;
        }
        a[descCount]={0,formats[i],VK_SAMPLE_COUNT_1_BIT,load,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,
                      initial,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        ref[i]={descCount++,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    // The world attachment must survive discarded water pixels. Only the transmission target clears.
    if(worldLayout!=VK_IMAGE_LAYOUT_UNDEFINED){
        a[0].loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        a[0].initialLayout=a[0].finalLayout=worldLayout;
    }
    VkSubpassDescription sp{};sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sp.colorAttachmentCount=count;sp.pColorAttachments=ref;
    const VkPipelineStageFlags before=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,before,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=descCount;rc.pAttachments=a;rc.subpassCount=1;rc.pSubpasses=&sp;rc.dependencyCount=2;rc.pDependencies=deps;
    VkRenderPass out=VK_NULL_HANDLE;
    const auto result=dev->CreateRenderPass(dev->handle,&rc,nullptr,&out);
    if(hostAllocationFailed(result))return VK_NULL_HANDLE;
    if(result!=VK_SUCCESS)out=VK_NULL_HANDLE;
    HostState::MultiPassKey key{{formats[0],formats[1],formats[2]},count,load,initial,out,worldLayout};
    dev->host.multiPasses.push_back(key);
    return out;
}

// One module per SPIR-V array. A caller with its own retry policy receives
// the failure reason and handles logging. Under hostLock.
VkShaderModule hostShaderModule(Device* dev,const uint32_t* code,size_t bytes,const char* name,VkResult* error=nullptr){
    VkResult result;
    try{
        auto& shader=dev->host.modules[code];
        if(shader)return shader;
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};ci.codeSize=bytes;ci.pCode=code;
        VkShaderModule handle{};
        result=dev->CreateShaderModule(dev->handle,&ci,nullptr,&handle);
        if(result==VK_SUCCESS)return shader=handle;
    }catch(const std::bad_alloc&){result=VK_ERROR_OUT_OF_HOST_MEMORY;}
    if(error)*error=result;
    else logf("EFFECTHOST %s: shader module failed r=%d",name,int(result));
    return VK_NULL_HANDLE;
}

// Under hostLock.
VkPipeline hostPipeline(Device* dev,const HostPass& p,VkRenderPass pass,VkFormat format,VkResult* error=nullptr){
    // Host color passes use one single-sample subpass and differ only in
    // attachment format, load op and layouts. The last two do not affect
    // render-pass compatibility, so the startup pipeline can be reused.

    const VkPipelineLayout layout=p.extraLayout?p.extraLayout:dev->host.layout;
    const uint32_t count=p.colorSlots();
    if(count>3)return VK_NULL_HANDLE;
    const VkFormat moreFormat[2]={
        p.target&&p.more[0]?p.more[0]->format:VK_FORMAT_UNDEFINED,
        p.target&&p.more[1]?p.more[1]->format:VK_FORMAT_UNDEFINED};
    for(const auto& e:dev->host.pipelines)
        if(e.code==p.code&&e.vertexCode==p.vertexCode&&e.format==format&&e.layout==layout&&!std::memcmp(&e.blend,&p.blend,sizeof p.blend)&&
           e.stencil==p.stencil.on&&(!e.stencil||e.pass==pass)&&e.count==count&&
           std::equal(moreFormat,moreFormat+2,e.moreFormat)&&!std::memcmp(e.moreBlend,p.moreBlend,sizeof p.moreBlend))return e.pipeline;
    auto module=[&](const uint32_t* code,size_t bytes){return hostShaderModule(dev,code,bytes,p.name,error);};
    VkShaderModule vs=p.vertexCode?module(p.vertexCode,p.vertexBytes):dev->host.vertex, fs=module(p.code,p.bytes);
    if(!vs||!fs)return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo stages[2]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main",nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main",nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1.f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cbs.attachmentCount=count;
    // Without independentBlend even unused locations must match slot zero.
    const VkPipelineColorBlendAttachmentState blends[3]={p.blend,
        moreFormat[0]==VK_FORMAT_UNDEFINED?p.blend:p.moreBlend[0],
        moreFormat[1]==VK_FORMAT_UNDEFINED?p.blend:p.moreBlend[1]};
    cbs.pAttachments=blends;
    if(count>1&&!dev->independentBlend){
        for(uint32_t i=1;i<count;++i)
            if(std::memcmp(&blends[i],&blends[0],sizeof blends[0])!=0){
                logf("EFFECTHOST %s: MRT blend requires independentBlend",p.name);
                return VK_NULL_HANDLE;
            }
    }
    VkDynamicState dyn[4]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};ds.dynamicStateCount=p.stencil.on?4u:2u;ds.pDynamicStates=dyn;
    // The stencil test of a receiver-marks pass: EQUAL against the dynamic reference and compare mask, nothing written, no depth test.
    VkPipelineDepthStencilStateCreateInfo stencil{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    stencil.stencilTestEnable=VK_TRUE;
    stencil.front=stencil.back={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_KEEP,VK_STENCIL_OP_KEEP,VK_COMPARE_OP_EQUAL,0,0,0};
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
    gp.pMultisampleState=&ms;gp.pColorBlendState=&cbs;gp.pDynamicState=&ds;gp.layout=layout;gp.renderPass=pass;gp.subpass=0;
    if(p.stencil.on)gp.pDepthStencilState=&stencil;
    if(!hostReserveOne(dev->host.pipelines)){
        if(error)*error=VK_ERROR_OUT_OF_HOST_MEMORY;
        return VK_NULL_HANDLE;
    }
    VkPipeline out=VK_NULL_HANDLE;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    static std::atomic<bool> refused{false};
    const auto* name=std::getenv("NORTHLIGHT_TEST_REFUSE_PIPELINE_ONCE");
    const VkResult r=name&&!std::strcmp(name,p.name)&&!refused.exchange(true)?
        VK_ERROR_OUT_OF_DEVICE_MEMORY:dev->createNorthlightPipeline(gp,&out);
#else
    const VkResult r=dev->createNorthlightPipeline(gp,&out);
#endif
    if(r!=VK_SUCCESS){
        // A caller which owns its layout may destroy it after a failure.
        // Do not cache a negative result under a recyclable layout handle.
        if(error){*error=r;return VK_NULL_HANDLE;}
        logf("EFFECTHOST %s: pipeline failed r=%d",p.name,int(r));
        if(hostAllocationFailed(r))return VK_NULL_HANDLE;
        out=VK_NULL_HANDLE;
    }
    HostState::Pipe entry{p.code,p.vertexCode,format,layout,p.blend,out,count};
    std::copy(moreFormat,moreFormat+2,entry.moreFormat);std::copy(p.moreBlend,p.moreBlend+2,entry.moreBlend);
    entry.stencil=p.stencil.on;entry.pass=pass;
    dev->host.pipelines.push_back(entry);
    return out;
}

bool hostImage(Device* dev,uint32_t w,uint32_t h,VkFormat format,HostTarget& t,
               VkImageUsageFlags usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,uint32_t depth=1,
               VkImageAspectFlags aspect=VK_IMAGE_ASPECT_COLOR_BIT,uint32_t mipLevels=1,uint32_t viewLevels=1){
    // Failed Vulkan calls may leave their output handles undefined. Publish only a complete image.
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType=depth>1?VK_IMAGE_TYPE_3D:VK_IMAGE_TYPE_2D;ic.format=format;ic.extent={w,h,depth};ic.mipLevels=mipLevels;ic.arrayLayers=1;
    ic.samples=VK_SAMPLE_COUNT_1_BIT;ic.tiling=VK_IMAGE_TILING_OPTIMAL;
    ic.usage=usage;ic.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    if(dev->CreateImage(dev->handle,&ic,nullptr,&image)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};dev->GetImageMemoryRequirements(dev->handle,image,&req);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits);
    if(mi.memoryTypeIndex==~0u||dev->AllocateMemory(dev->handle,&mi,nullptr,&memory)!=VK_SUCCESS){
        dev->DestroyImage(dev->handle,image,nullptr);return false;
    }
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image=image;vc.viewType=depth>1?VK_IMAGE_VIEW_TYPE_3D:VK_IMAGE_VIEW_TYPE_2D;vc.format=format;vc.subresourceRange={aspect,0,viewLevels,0,1};
    if(dev->BindImageMemory(dev->handle,image,memory,0)!=VK_SUCCESS||
       dev->CreateImageView(dev->handle,&vc,nullptr,&view)!=VK_SUCCESS){
        dev->DestroyImage(dev->handle,image,nullptr);dev->FreeMemory(dev->handle,memory,nullptr);return false;
    }
    t={image,memory,view,w,h,format};
    return true;
}
void hostFreeImage(Device* dev,HostTarget& t){
    if(t.view)dev->DestroyImageView(dev->handle,t.view,nullptr);
    if(t.image)dev->DestroyImage(dev->handle,t.image,nullptr);
    if(t.memory)dev->FreeMemory(dev->handle,t.memory,nullptr);
    t=HostTarget{};
}

// The world pass's attachments; false when they are not a single-sample colour + depth pair the host knows.
bool hostWorld(Device* dev,const OpenPass& pass,HostWorld& out,restart::Check* diagnostic=nullptr){
    const auto reject=[&](const char* reason){return diagnostic?diagnostic->reject(reason):false;};
    std::lock_guard<std::mutex> g(objectLock);
    auto si=dev->passShapes.find(pass.rp);auto fi=dev->framebuffers.find(pass.fb);
    if(si==dev->passShapes.end()||fi==dev->framebuffers.end()||si->second.colors.empty()||si->second.depth<0)return reject("host-attachments");
    const PassShape& shape=si->second;const FramebufferInfo& fb=fi->second;
    const uint32_t c=shape.colors[0].attachment,z=uint32_t(shape.depth);
    if(c>=fb.views.size()||z>=fb.views.size()||c>=shape.attachments.size()||z>=shape.attachments.size())return reject("host-view-index");
    auto cv=dev->views.find(fb.views[c]);auto zv=dev->views.find(fb.views[z]);
    if(cv==dev->views.end()||zv==dev->views.end())return reject("host-view");
    const auto& colorDesc=shape.attachments[c];const auto& depthDesc=shape.attachments[z];
    if(colorDesc.samples!=VK_SAMPLE_COUNT_1_BIT||depthDesc.samples!=VK_SAMPLE_COUNT_1_BIT)return reject("host-samples");
    if(!zv->second.sampled)return reject("depth-not-sampled");
    if(depthDesc.storeOp!=VK_ATTACHMENT_STORE_OP_STORE)return reject("depth-store");
    if(colorDesc.storeOp!=VK_ATTACHMENT_STORE_OP_STORE)return reject("color-store");
    out.key={fb.views[c],fb.views[z],zv->second.image,fb.width,fb.height,
             colorDesc.finalLayout,depthDesc.finalLayout,pass.area};
    out.colorImage=cv->second.image;out.colorFormat=colorDesc.format;out.depthFormat=zv->second.format;
    out.colorLayout=colorDesc.finalLayout;out.depthLayout=depthDesc.finalLayout;out.area=pass.area;out.sampledColor=cv->second.sampled;
    out.transferColor=cv->second.transferSource;
    return true;
}

// The frame over one world framebuffer, made on first use. Under hostLock; null when it cannot be made.
HostFrame* hostFrame(Device* dev,const HostWorld& world){
    if(!hostInit(dev))return nullptr;
    auto f=dev->host.frames.find(world.key);
    if(f!=dev->host.frames.end()&&f->second.ok)return &f->second;
    const auto now=uint32_t(worldFrame());
    if(f==dev->host.frames.end()){
        try{f=dev->host.frames.try_emplace(world.key).first;}
        catch(const std::bad_alloc&){return nullptr;}
    }else if(f->second.failedFrame==now)return nullptr;
    HostFrame& r=f->second;
    r.world=world;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image=world.key.depthImage;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=world.depthFormat;vc.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
    // A snapshot owner can execute on a different graphics queue from another world recording.
    VkImageView depth;
    if(dev->CreateImageView(dev->handle,&vc,nullptr,&depth)==VK_SUCCESS){
        if(!world.key.owner||hostCreateRegs(dev,r.regs,r.regsMemory)){r.depth=depth;r.ok=true;}
        else dev->DestroyImageView(dev->handle,depth,nullptr);
    }
    if(!r.ok)r.failedFrame=now;
    else if(world.depthFormat==VK_FORMAT_D32_SFLOAT_S8_UINT||world.depthFormat==VK_FORMAT_D24_UNORM_S8_UINT||world.depthFormat==VK_FORMAT_D16_UNORM_S8_UINT){
        vc.subresourceRange.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;
        VkImageView stencil;
        if(dev->CreateImageView(dev->handle,&vc,nullptr,&stencil)==VK_SUCCESS)r.depthStencil=stencil;
    }
    logf("EFFECTHOST frame over colour view %llx depth image %llx %ux%u colour format=%d layout=%d depth format=%d layout=%d: ok=%d",
         hid(world.key.color),hid(world.key.depthImage),world.key.w,world.key.h,int(world.colorFormat),int(world.colorLayout),
         int(world.depthFormat),int(world.depthLayout),int(r.ok));
    return r.ok?&r:nullptr;
}

// A named target of the frame, only if it already exists (never creates an uninitialized image). Under hostLock.
const HostTarget* hostExistingTarget(const HostFrame& f,const char* name,uint32_t w,uint32_t h,VkFormat format){
    for(const auto& t:f.targets)if(t.second.format==format&&t.second.w==w&&t.second.h==h&&!strcmp(t.first,name))
        return t.second.view?&t.second:nullptr;
    return nullptr;
}

// A target is identified by its name, format and extent. Resizing a live
// target (e.g. shadow map resolution) appends a new entry while keeping prior
// views alive for cached framebuffers/descriptor sets until hostFreeFrame. Under hostLock.
const HostTarget* hostTarget(Device* dev,HostFrame& f,const char* name,uint32_t w,uint32_t h,VkFormat format,
                             VkImageUsageFlags extraUsage=0){
    HostTarget* target=nullptr;
    for(auto& item:f.targets)if(item.second.format==format&&item.second.w==w&&item.second.h==h&&!strcmp(item.first,name)){target=&item.second;break;}
    if(target&&target->view)return target;
    // Several passes may request a failed target. Retry the same empty node once the frame changes.
    const auto now=uint32_t(worldFrame());
    if(!target){
        try{target=&f.targets.emplace_back(name,HostTarget{}).second;}
        catch(const std::bad_alloc&){return nullptr;}
    }else if(target->failedFrame==now)return nullptr;
    target->w=w;target->h=h;target->format=format;target->failedFrame=now;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* refused=std::getenv("NORTHLIGHT_TEST_REFUSE_TARGET");refused&&!strcmp(refused,name)){
        logf("EFFECTHOST target %s refused by the test",name);return nullptr;
    }
#endif
    const bool depth=format==VK_FORMAT_D32_SFLOAT;
    const auto attachment=depth?VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT:VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if(!hostImage(dev,w,h,format,*target,attachment|VK_IMAGE_USAGE_SAMPLED_BIT|extraUsage,1,
                  depth?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT)){
        logf("EFFECTHOST target %s %ux%u format=%d failed",name,w,h,int(format));
        return nullptr;
    }
    return target;
}

// A target of the device rather than one frame, made on first use; null when it cannot be made. Under hostLock.
// `created`: the image is new and holds nothing yet.
const HostTarget* hostDeviceTarget(Device* dev,HostTarget& t,uint32_t w,uint32_t h,VkFormat format,bool* created=nullptr){
    if(t.view)return t.w==w&&t.h==h&&t.format==format?&t:nullptr;
    if(hostImage(dev,w,h,format,t)){if(created)*created=true;return &t;}
    hostFreeImage(dev,t);return nullptr;
}

// A framebuffer of the frame over views, made on first use. Under hostLock.
VkFramebuffer hostFramebuffer(Device* dev,HostFrame& f,VkRenderPass pass,std::initializer_list<VkImageView> views,uint32_t w,uint32_t h){
    for(const auto& e:f.framebuffers)if(e.pass==pass&&e.views.size()==views.size()&&std::equal(views.begin(),views.end(),e.views.begin()))return e.fb;
    VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fc.renderPass=pass;fc.attachmentCount=uint32_t(views.size());fc.pAttachments=views.begin();fc.width=w;fc.height=h;fc.layers=1;
    // Reserve ownership before creating the handle. Only successful creations can satisfy a later lookup.
    try{f.framebuffers.push_back({pass,std::vector<VkImageView>(views),VK_NULL_HANDLE});}
    catch(const std::bad_alloc&){return VK_NULL_HANDLE;}
    auto& out=f.framebuffers.back().fb;
    if(dev->CreateFramebuffer(dev->handle,&fc,nullptr,&out)==VK_SUCCESS)return out;
    f.framebuffers.pop_back();
    return VK_NULL_HANDLE;
}

// A descriptor set of the frame with these textures and the Regs buffer, made on first use. Under hostLock.
// Upload the two immutable R8 base levels once, before queue submission. The
// packed buffer can be populated while recording on any command pool without
// a transfer queue, an image transition, or an extra per-frame upload.
bool hostWeatherArt(Device* dev){
    using namespace NorthlightWeatherArt;
    auto& host=dev->host;
    if(host.weatherArt)return true;
    static_assert(kFrostWidth==1024 && kFrostHeight==576 && kNoiseWidth==128 && kNoiseHeight==128);
    static_assert(kSnowWidth==512 && kSnowHeight==512);
    constexpr size_t ice=kFrostWidth*kFrostHeight,noise=kNoiseWidth*kNoiseHeight,snow=kSnowWidth*kSnowHeight;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=ice+noise+snow;info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;
    if(dev->CreateBuffer(dev->handle,&info,nullptr,&buffer)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};dev->GetBufferMemoryRequirements(dev->handle,buffer,&req);
    constexpr auto visible=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type=~0u;
    for(uint32_t i=0;i<dev->memory.memoryTypeCount;++i){
        const auto flags=dev->memory.memoryTypes[i].propertyFlags;
        if(!(req.memoryTypeBits&(1u<<i))||(flags&visible)!=visible)continue;
        type=i;if(flags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)break;
    }
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.memoryTypeIndex=type;alloc.allocationSize=req.size;
    void* data=nullptr;
    if(type==~0u||dev->AllocateMemory(dev->handle,&alloc,nullptr,&memory)!=VK_SUCCESS){
        dev->DestroyBuffer(dev->handle,buffer,nullptr);return false;
    }
    if(dev->BindBufferMemory(dev->handle,buffer,memory,0)!=VK_SUCCESS||
       dev->MapMemory(dev->handle,memory,0,VK_WHOLE_SIZE,0,&data)!=VK_SUCCESS){
        dev->DestroyBuffer(dev->handle,buffer,nullptr);dev->FreeMemory(dev->handle,memory,nullptr);return false;
    }
    std::memcpy(data,kFrostTexels,ice);std::memcpy(static_cast<char*>(data)+ice,kNoiseTexels,noise);
    std::memcpy(static_cast<char*>(data)+ice+noise,kSnowTexels,snow);
    dev->UnmapMemory(dev->handle,memory);
    host.weatherArt=buffer;host.weatherArtMemory=memory;return true;
}

VkDescriptorSet hostSet(Device* dev,HostFrame& f,const HostTexture (&t)[HostTextures],bool weatherArt){
    for(const auto& e:f.sets)if(e.weatherArt==weatherArt&&std::equal(t,t+HostTextures,e.t))return e.set;
    if(!hostReserveOne(f.sets))return VK_NULL_HANDLE;
    if(weatherArt&&!hostWeatherArt(dev))return VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    const VkDescriptorSet set=hostAllocateSet(dev,dev->host.setLayout,pool);
    if(!set){logf("EFFECTHOST descriptor set failed (pool full?)");return VK_NULL_HANDLE;}
    VkDescriptorImageInfo ii[HostTextures];VkWriteDescriptorSet w[HostTextures+2];uint32_t n=0;
    for(uint32_t i=0;i<HostTextures;++i){
        if(!t[i].view)continue;   // a binding the shader does not use may stay unwritten
        const VkSampler sampler=t[i].sampler?t[i].sampler:t[i].linear?dev->host.linear:dev->host.nearest;
        ii[n]={sampler,t[i].view,t[i].layout};
        w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[n].dstSet=set;w[n].dstBinding=i;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w[n].pImageInfo=&ii[n];
        ++n;
    }
    const VkDescriptorBufferInfo regs{f.regs?f.regs:dev->host.regs,0,RegsBytes};
    w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstSet=set;w[n].dstBinding=RegsBinding;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;w[n].pBufferInfo=&regs;
    ++n;
    const VkDescriptorBufferInfo art{dev->host.weatherArt,0,VK_WHOLE_SIZE};
    if(weatherArt){
        w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[n].dstSet=set;w[n].dstBinding=WeatherArtBinding;w[n].descriptorCount=1;
        w[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;w[n].pBufferInfo=&art;++n;
    }
    dev->UpdateDescriptorSets(dev->handle,n,w,0,nullptr);
    f.sets.push_back({});
    std::copy(t,t+HostTextures,f.sets.back().t);f.sets.back().set=set;f.sets.back().pool=pool;f.sets.back().weatherArt=weatherArt;
    return set;
}

// ---- timing ----
// Even WITH_AVAILABILITY may return the previous generation until the GPU
// executes CmdResetQueryPool. Never read an abandoned or still queued reset.
bool hostHarvest(Device* dev,unsigned slot,bool last=false){
    auto& t=dev->host.timer;
    if(!t.reset[slot])return true;
    const auto status=dev->GetEventStatus(dev->handle,t.reset[slot]);
    if(status!=VK_EVENT_SET){
        if(status!=VK_EVENT_RESET||nlvk::timerSlot(false,false,!t.owner[slot],last)==nlvk::TimerSlot::Busy)return false;
        t.stageWindow.abandon(std::exchange(t.tags[slot],{}));
        return true;
    }
    std::vector<nlvk::GpuStageWindow::Stage> stages;
    if(!t.used[slot]){
        t.stageWindow.resolve(std::exchange(t.tags[slot],{}),stages,!t.overflow[slot],t.mask,t.msPerTick);
        return true;
    }
    uint64_t q[HostTimer::Stages*2][2]={};
    const VkResult r=dev->GetQueryPoolResults(dev->handle,t.pool,slot*HostTimer::Stages*2,t.used[slot]*2,sizeof q,q,sizeof q[0],
                                              VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if(r!=VK_SUCCESS&&r!=VK_NOT_READY)return false;
    if(nlvk::timerSlot(true,r==VK_SUCCESS,!t.owner[slot],last)==nlvk::TimerSlot::Busy)return false;
    t.pendingGpu.partial|=t.overflow[slot]||r==VK_NOT_READY;
    if(t.statistics)for(unsigned pass=0;pass<2;++pass){
        const auto& rec=t.shadow[slot][pass];
        if(rec.stage<0||unsigned(rec.stage)>=t.used[slot])continue;
        const auto* stamp=q+rec.stage*2;
        unsigned long long data[7]={};
        if(!stamp[0][1]||!stamp[1][1]||
           dev->GetQueryPoolResults(dev->handle,t.statistics,2*slot+pass,1,sizeof data,data,sizeof data,VK_QUERY_RESULT_64_BIT)!=VK_SUCCESS)continue;
        const double ms=double((stamp[1][0]-stamp[0][0])&t.mask)*t.msPerTick;
        logf("SHADOW_GPU backend=Vulkan pass=%s tick=%llu draws=%u faces=%u groups=%u saved=%u recordMs=%.5f ia=%llu vs=%llu gs=%llu emitted=%llu clipIn=%llu clipOut=%llu ps=%llu ms=%.5f",
             pass?"actors":"static",(unsigned long long)rec.tick,rec.draws,rec.faces,rec.groups,rec.saved,rec.recordMs,
             data[0],data[1],data[2],data[3],data[4],data[5],data[6],ms);
    }
    const bool tracked=t.tags[slot].recording!=0;
    if(tracked)stages.reserve(t.used[slot]);
    for(unsigned i=0;i<t.used[slot];++i){
        if(!q[2*i][1]||!q[2*i+1][1]){t.pendingGpu.partial=true;continue;}
        const double ms=double((q[2*i+1][0]-q[2*i][0])&t.mask)*t.msPerTick;
        t.pendingGpu.add(t.families[slot][i],ms);
        const char* name=t.names[slot][i];
        if(NorthlightPerformance::store().active())t.pendingPasses.add(t.families[slot][i],name,-1,ms);
        if(tracked)stages.push_back({name,q[2*i][0],q[2*i+1][0]});
        auto e=std::find_if(t.totals.begin(),t.totals.end(),[&](const HostTimer::Total& x){return !strcmp(x.name,name);});
        if(e==t.totals.end())t.totals.push_back({name,ms,1});else{e->ms+=ms;++e->n;}
    }
    if(tracked)t.stageWindow.resolve(std::exchange(t.tags[slot],{}),stages,!t.overflow[slot]&&stages.size()==t.used[slot],t.mask,t.msPerTick);
    t.used[slot]=0;
    return true;
}
void hostStageWindowPresent(Device* dev,unsigned long long present,bool windowEnds){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& t=dev->host.timer;
    if(!t.pool)return;
    for(const auto& line:t.stageWindow.present(present,windowEnds))logf("%s",line.c_str());
}
void hostStageWindowPause(Device* dev){
    std::lock_guard<std::mutex> guard(hostLock);
    dev->host.timer.stageWindow.pause();
}
// Naming a period asks for the lines even with Diagnostics=0.
bool hostTimingRequested(){
    static const bool requested=getenv("NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD")!=nullptr;
    return requested;
}
// World passes between timing lines: LogFrames unless NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD names a positive count.
unsigned hostTimingPeriod(){
    static const unsigned period=[]{
        const char* v=getenv("NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD");
        const long n=v?atol(v):0;
        return n>0&&n<=long(HostTimer::LogFrames)?unsigned(n):HostTimer::LogFrames;
    }();
    return period;
}
void hostLogTiming(Device* dev,const char* when){
    auto& t=dev->host.timer;
    if(!NorthlightDiagnostics::enabled()&&!hostTimingRequested()){t.totals.clear();t.frames=0;}
    if(t.totals.empty())return;
    std::string line;char item[96];
    for(const auto& e:t.totals){snprintf(item,sizeof item,"%s%s %.3f",line.empty()?"":", ",e.name,e.ms/double(e.n));line+=item;}
    logf("EFFECTS gpu ms per pass (%s, %llu world passes): %s",when,t.frames,line.c_str());
    t.totals.clear();t.frames=0;
}
// GpuBudgetMs level the layer's passes currently run at (0 = full image). Written once per present, read when rows are filled.
std::atomic<unsigned> gpuBudgetLevel{0};
// Pacing and diagnostics have no coverage flag. Only publish complete readings there.
// The performance page can also display partial samples and the passes we measured.
std::atomic<float> gpuBudgetLastMs{-1.f};
std::atomic<unsigned long long> gpuBudgetLastTick{0};
float gpuBudgetReadingMs(){
    return nlvk::freshGpuMs(gpuBudgetLastMs.load(std::memory_order_relaxed),gpuBudgetLastTick.load(std::memory_order_relaxed),GetTickCount64());
}
// Once per present: feeds the D3D9 budget controller (core/gpu_budget.h) with the layer's own GPU time since the last present.
// Same shape as the D3D9 proxy's gpuBudgetFrame, except there is no GPU-bound measurement, so lighten stays true.
NorthlightPerformance::Frame gpuBudgetFrame(Device* dev,unsigned budgetMs,bool profile,bool diagnostics){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& t=dev->host.timer;
    LARGE_INTEGER now,freq;QueryPerformanceCounter(&now);QueryPerformanceFrequency(&freq);
    const float dt=t.lastQpc&&freq.QuadPart?float(double(static_cast<unsigned long long>(now.QuadPart)-t.lastQpc)/double(freq.QuadPart)):0.f;
    t.lastQpc=static_cast<unsigned long long>(now.QuadPart);
    const float ms=float(t.pendingGpu.totalMs);
    // Missing stages can make a costly frame look cheap. Hold the controller's
    // timers and smoothing until the next complete interval, including on overflow.
    const bool complete=ms>=0&&!t.pendingGpu.partial;
    const unsigned before=t.budget.level;
    if(budgetMs==0){t.budget.reset();}
    else if(complete)t.budget.update(float(budgetMs),ms,dt);
    const unsigned level=t.budget.level;
    gpuBudgetLevel.store(level,std::memory_order_relaxed);
    if(ms>=0||t.pendingGpu.partial){
        t.lastGpu=t.pendingGpu;
        t.lastPasses=t.pendingPasses;
        t.lastGpuTick=GetTickCount64();
        gpuBudgetLastMs.store(complete?ms:-1.f,std::memory_order_relaxed);
        gpuBudgetLastTick.store(t.lastGpuTick,std::memory_order_relaxed);
    }
    t.pendingGpu={};
    t.pendingPasses.clear();
    if(level!=before){
        ++t.budgetChanges;
        if(t.budgetChanges<=32||diagnostics)
            logf("GPUBUDGET level %u -> %u (layer gpu %.2f ms, budget %u ms)",before,level,ms<0?0.f:ms,budgetMs);
    }
    if(profile&&budgetMs>0&&complete){
        t.budgetMsSum+=ms;++t.budgetSamples;
        if(++t.budgetPresents%600==0){
            logf("GPUBUDGET sample level %u layer gpu avg %.2f ms over %u frames (smoothed %.2f ms, budget %u ms)",level,t.budgetMsSum/t.budgetSamples,t.budgetSamples,t.budget.smoothed,budgetMs);
            t.budgetMsSum=0;t.budgetSamples=0;
        }
    }
    NorthlightPerformance::Frame sample;
    const auto cpu=NorthlightPerformance::takeCpuCosts(t.pendingCpu);
    const bool active=NorthlightPerformance::store().active();
    const bool gpu=nlvk::freshGpuMs(float(t.lastGpu.totalMs),t.lastGpuTick,GetTickCount64())>=0;
    NorthlightPerformance::setFamilyCosts(sample,active?&cpu:nullptr,gpu?&t.lastGpu:nullptr);
    t.cpuPasses.take(sample.details);
    if(active&&gpu)sample.details.merge(t.lastPasses);
    // The WSI command is outside the budget. Add it only to the visible sample.
    auto& output=dev->hdrWsi.timings;
    if(active){
        sample.effectsGpuPartial|=output.partial;
        if(output.count){
            sample.details.merge(output);
            if(!sample.familyGpuAvailable)sample.effectsGpuByFamilyMs.fill(-1);
            sample.familyGpuAvailable=true;
            auto& hdr=sample.effectsGpuByFamilyMs[unsigned(nlvk::Family::Hdr)];
            for(unsigned i=0;i<output.count;++i){
                const double elapsed=output.rows[i].gpuMs;
                hdr=std::max(0.,hdr)+elapsed;
                sample.effectsGpuMs=std::max(0.,sample.effectsGpuMs)+elapsed;
            }
        }
    }
    output.clear();
    return sample;
}

// Point-shadow GPU passes run under Family::Lights; sum their last measured GPU time for the Active shadows HUD.
float hostPointShadowGpuMs(Device* dev){
    std::lock_guard<std::mutex> guard(hostLock);
    const auto& t=dev->host.timer;
    if(nlvk::freshGpuMs(float(t.lastGpu.totalMs),t.lastGpuTick,GetTickCount64())<0.f)return -1.f;
    double total=0.0;
    bool any=false;
    for(const char* name:{"point shadow faces","point shadow actors","point shadow lighting"}){
        if(const auto* row=t.lastPasses.find(nlvk::Family::Lights,name)){
            if(NorthlightPerformance::EffectDetails::valid(row->gpuMs)){
                total+=row->gpuMs;
                any=true;
            }
        }
    }
    return any?float(total):0.f;
}

// Count elapsed CPU time on the recording/submitting threads. The app's driver
// submit and capture diagnostics are outside these intervals.
class EffectCpuScope : public NorthlightPerformance::FamilyCpuClock {
public:
    EffectCpuScope(Device* dev,bool effectWork=true)
        :FamilyCpuClock(dev->host.timer.pendingCpu,effectWork&&NorthlightPerformance::store().active(),&dev->host.timer.cpuPasses){}
};
// Starts a world pass's passes: reads the slot's last results and resets its queries. Under hostLock.
void hostBeginFrame(Device* dev,VkCommandBuffer cb,bool snapshot=false){
    auto& t=dev->host.timer;
    // The pre-water snapshot precedes hostOpen. Keep its queries in the
    // world slot, or append to a spell pass already owned by this recording.
    if(t.prefix.reuse(t.open&&t.owner[t.slot]==cb,snapshot))return;
    t.open=false;
    if(!t.pool)return;
    t.slot=(t.slot+1)%HostTimer::Slots;
    const auto untimed=[&]{t.pendingGpu.partial=true;t.stageWindow.untimed();};
    if(!hostHarvest(dev,t.slot)){untimed();return;}
    auto& reset=t.reset[t.slot];
    if(!reset){
        const VkEventCreateInfo info{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(dev->CreateEvent(dev->handle,&info,nullptr,&reset)!=VK_SUCCESS){reset=VK_NULL_HANDLE;untimed();return;}
    }else if(dev->ResetEvent(dev->handle,reset)!=VK_SUCCESS){untimed();return;}
    t.owner[t.slot]=cb;
    t.tags[t.slot]=t.stageWindow.begin();
    dev->CmdResetQueryPool(cb,t.pool,t.slot*HostTimer::Stages*2,HostTimer::Stages*2);
    if(t.statistics){
        t.shadow[t.slot][0]={};t.shadow[t.slot][1]={};
        dev->CmdResetQueryPool(cb,t.statistics,t.slot*2,2);
    }
    dev->CmdSetEvent(cb,reset,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    t.used[t.slot]=0;t.overflow[t.slot]=false;t.open=true;
    if(++t.frames>=hostTimingPeriod())hostLogTiming(dev,"periodic");
}
// Returns the stage's query index, or -1 when timing is off or the slot is full. Under hostLock.
int hostStageBegin(Device* dev,VkCommandBuffer cb,const char* name,nlvk::Family family){
    auto& t=dev->host.timer;
    if(!t.open||t.owner[t.slot]!=cb){
        if(t.pool){
            t.pendingGpu.partial=true;
            t.stageWindow.untimed();
            // An interleaved command buffer may already have timed stages.
            // Its incomplete sum can arrive several presents after this loss.
            for(unsigned slot=0;slot<HostTimer::Slots;++slot)
                if(t.owner[slot]==cb&&t.used[slot])t.overflow[slot]=true;
        }
        return -1;
    }
    if(t.used[t.slot]>=HostTimer::Stages){
        t.overflow[t.slot]=true;
        static std::atomic<bool> logged{false};
        if(!logged.exchange(true))logf("EFFECTS gpu timing is full at %u passes, GpuBudgetMs misses the rest from %s",HostTimer::Stages,name);
        return -1;
    }
    const unsigned i=t.used[t.slot]++;
    t.names[t.slot][i]=name;
    t.families[t.slot][i]=family;
    const uint32_t q=(t.slot*HostTimer::Stages+i)*2;
    dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,t.pool,q);
    return int(q);
}
void hostStageEnd(Device* dev,VkCommandBuffer cb,int q){
    if(q>=0)dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,dev->host.timer.pool,uint32_t(q)+1);
}
// Times work the host does not draw itself (the mask replay).
struct HostStage {   // no name: the caller's stage times it
    const nlvk::CpuFamilyScope cpuFamily;
    Device* dev;VkCommandBuffer cb;int q;
    HostStage(Device* d,VkCommandBuffer c,const char* name,nlvk::Family family,bool snapshot=false)
        :cpuFamily(family,name),dev(d),cb(c){
        if(!name){q=-1;return;}
        std::lock_guard<std::mutex> g(hostLock);
        if(snapshot)hostBeginFrame(d,c,true);
        q=hostStageBegin(d,c,name,family);
    }
    ~HostStage(){hostStageEnd(dev,cb,q);}
};

struct ShadowStatistics {
    Device* dev;VkCommandBuffer cb;VkQueryPool pool{};uint32_t index=0;
    HostTimer::ShadowInterval* record=nullptr;
    std::chrono::steady_clock::time_point started{};
    ShadowStatistics(const HostStage& stage,unsigned pass):dev(stage.dev),cb(stage.cb){
        if(!NorthlightShadowCounters::enabled()||stage.q<0)return;
        // Don't nest a statistics query inside a client query. Only time
        // primary one-time recordings, never reusable command buffers.
        const auto* list=replayListOf(cb);
        if(!list||list->activeQueries||!list->oneTime||list->simultaneousUse)return;
        std::lock_guard<std::mutex> g(hostLock);
        auto& t=dev->host.timer;
        const unsigned slot=unsigned(stage.q)/2/HostTimer::Stages;
        auto& interval=t.shadow[slot][pass];
        if(!t.statistics||t.owner[slot]!=cb||interval.stage>=0)return;
        record=&interval;
        record->stage=int(unsigned(stage.q)/2%HostTimer::Stages);
        record->tick=GetTickCount64();
        started=std::chrono::steady_clock::now();
        pool=t.statistics;index=slot*2+pass;
        dev->CmdBeginQuery(cb,pool,index,0);
    }
    ~ShadowStatistics(){
        if(!pool)return;
        dev->CmdEndQuery(cb,pool,index);
        record->recordMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    }
};

void hostFreeImmutable(Device* dev,HostImmutableTexture& state){
    const auto vk=dev->handle;
    hostFreeImage(dev,state.image);
    if(state.uploaded)dev->DestroyEvent(vk,state.uploaded,nullptr);
    if(state.wrap)dev->DestroySampler(vk,state.wrap,nullptr);
    if(state.staging)dev->DestroyBuffer(vk,state.staging,nullptr);
    if(state.memory)dev->FreeMemory(vk,state.memory,nullptr);
    state={};
}

bool hostAllocateImmutable(Device* dev,HostImmutableTexture& state,const uint8_t* const* levels,uint32_t count,
                           uint32_t w,uint32_t h,uint32_t depth,VkFormat format,uint32_t texelBytes,bool repeat){
    const auto vk=dev->handle;
    HostCreate make{vk};
    state.copies.reserve(count);
    if(!hostImage(dev,w,h,format,state.image,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                  depth,VK_IMAGE_ASPECT_COLOR_BIT,count,count))return false;
    VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    if(!make(dev->CreateEvent,event,state.uploaded))return false;
    if(repeat||count>1){
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler.minFilter=sampler.magFilter=VK_FILTER_LINEAR;
        const auto mode=repeat?VK_SAMPLER_ADDRESS_MODE_REPEAT:VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=mode;
        sampler.mipmapMode=count>1?VK_SAMPLER_MIPMAP_MODE_LINEAR:VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler.maxLod=float(count-1);
        if(!make(dev->CreateSampler,sampler,state.wrap))return false;
    }
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    for(uint32_t level=0;level<count;++level){
        VkBufferImageCopy copy{};
        copy.bufferOffset=buffer.size;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,1};
        copy.imageExtent={std::max(1u,w>>level),std::max(1u,h>>level),std::max(1u,depth>>level)};
        buffer.size+=VkDeviceSize(copy.imageExtent.width)*copy.imageExtent.height*copy.imageExtent.depth*texelBytes;
        state.copies.push_back(copy);
    }
    if(!make(dev->CreateBuffer,buffer,state.staging))return false;
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(vk,state.staging,&req);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    constexpr auto visible=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    memory.allocationSize=req.size;memory.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,visible);
    if(memory.memoryTypeIndex==~0u||!make(dev->AllocateMemory,memory,state.memory)||
       dev->BindBufferMemory(vk,state.staging,state.memory,0)!=VK_SUCCESS)return false;
    void* data=nullptr;
    if(dev->MapMemory(vk,state.memory,0,buffer.size,0,&data)!=VK_SUCCESS)return false;
    for(uint32_t level=0;level<count;++level){
        const auto& copy=state.copies[level];
        const auto end=level+1<count?state.copies[level+1].bufferOffset:buffer.size;
        std::memcpy(static_cast<uint8_t*>(data)+copy.bufferOffset,levels[level],size_t(end-copy.bufferOffset));
    }
    dev->UnmapMemory(vk,state.memory);
    return true;
}

bool hostCreateImmutable(Device* dev,HostImmutableTexture& state,const uint8_t* const* levels,uint32_t count,
                         uint32_t w,uint32_t h,uint32_t depth,VkFormat format,uint32_t texelBytes,bool repeat){
    // Keep the retry clock across cleanup without retaining any failed handles.
    bool allocated=false;
    try {allocated=hostAllocateImmutable(dev,state,levels,count,w,h,depth,format,texelBytes,repeat);}
    catch(const std::exception&){}
    if(!allocated){
        auto retry=state.retry;
        hostFreeImmutable(dev,state);
        retry.fail(GetTickCount64());state.retry=retry;
    }else{state.usable=true;state.retry={};}
    state.tried=true;
    return state.usable;
}

bool hostCreateImmutableR8(Device* dev,HostImmutableTexture& state,const uint8_t* pixels,uint32_t w,uint32_t h,
                          uint32_t depth=1,bool repeat=false){
    return hostCreateImmutable(dev,state,&pixels,1,w,h,depth,VK_FORMAT_R8_UNORM,1,repeat);
}

// New contents for a texture of one level and a fixed size. Only for a frame its command buffer owns, whose earlier copy
// has finished. Under hostLock.
bool hostUploadImmutable(Device* dev,HostImmutableTexture& state,const void* bytes,uint32_t w,uint32_t h,VkFormat format,uint32_t texelBytes){
    const auto* level=static_cast<const uint8_t*>(bytes);
    if(!state.usable)return !state.retry.waiting(GetTickCount64())&&hostCreateImmutable(dev,state,&level,1,w,h,1,format,texelBytes,false);
    void* staging=nullptr;
    const auto size=VkDeviceSize(w)*h*texelBytes;
    if(dev->MapMemory(dev->handle,state.memory,0,size,0,&staging)!=VK_SUCCESS)return false;
    std::memcpy(staging,bytes,size_t(size));
    dev->UnmapMemory(dev->handle,state.memory);
    if(dev->ResetEvent(dev->handle,state.uploaded)!=VK_SUCCESS)return false;
    state.resident=false;
    return true;
}

// The fog field and noise may be sampled by either froxel compute or the
// fragment fallback. Protect both readers even when a later recording reuploads.
VkPipelineStageFlags hostFogReaders(const Device* dev){
    VkPipelineStageFlags readers=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    if(dev->host.compute.storageImages)readers|=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    return readers;
}

HostTexture hostImmutableTexture(Device* dev,VkCommandBuffer cb,HostImmutableTexture& state,nlvk::Family family,const char* stage,
                                  const char* residentLine=nullptr,VkPipelineStageFlags readers=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT){
    const nlvk::CpuFamilyScope cpuFamily(family,stage);
    const HostTexture texture{state.image.view,true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,state.wrap};
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!state.usable)return {};
        if(state.resident)return texture;
        if(dev->GetEventStatus(dev->handle,state.uploaded)==VK_EVENT_SET){
            state.resident=true;
            if(residentLine)logf("%s",residentLine);
            return texture;
        }
    }
    // A discarded recording cannot make the volume resident. Any copies
    // already recorded use the same immutable bytes and stay valid.
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    HostStage timing(dev,cb,stage,family);
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    image.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    image.image=state.image.image;image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,uint32_t(state.copies.size()),0,1};
    dev->CmdPipelineBarrier(cb,readers|transfer,transfer,0,0,nullptr,0,nullptr,1,&image);
    dev->CmdCopyBufferToImage(cb,state.staging,state.image.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              uint32_t(state.copies.size()),state.copies.data());
    image.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dev->CmdPipelineBarrier(cb,transfer,readers,0,0,nullptr,0,nullptr,1,&image);
    dev->CmdSetEvent(cb,state.uploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    return texture;
}

HostTexture hostMoonCloudAtlas(Device* dev,VkCommandBuffer cb){
    auto& atlas=dev->host.skyCloudAtlas;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        constexpr unsigned size=NorthlightMoonClouds::Size;
        if(!atlas.usable){
            if(atlas.retry.waiting(GetTickCount64())||
               !hostCreateImmutableR8(dev,atlas,NorthlightMoonClouds::atlas().data(),size,size,1,true))return {};
        }
    }
    return hostImmutableTexture(dev,cb,atlas,nlvk::Family::Sky,"sky cloud atlas upload");
}

HostTexture hostAtmosphereNoise(Device* dev,VkCommandBuffer cb,NorthlightFogClouds::Quantiles* distribution=nullptr){
    auto& noise=dev->host.noise;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!noise.texture.usable){
            if(noise.retry.waiting(GetTickCount64()))return {};
            bool baked=false;
            try {
                if(!noise.generation.valid())noise.generation=std::async(std::launch::async,[]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    auto voxels=NorthlightFogClouds::generate();
                    constexpr auto n=NorthlightFogClouds::N;
                    if(voxels.size()!=size_t(n)*n*n)return HostState::NoiseVolume::Source{};
                    const auto quantiles=NorthlightFogClouds::quantiles(voxels.data());
                    return HostState::NoiseVolume::Source{std::move(voxels),quantiles};
                }).share();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
                // The offscreen fixture records immediately and has no warm-up frames.
                noise.generation.wait();
#endif
                if(noise.generation.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
                const auto& source=noise.generation.get();
                constexpr auto n=NorthlightFogClouds::N;
                baked=!source.voxels.empty();
                if(baked&&hostCreateImmutableR8(dev,noise.texture,source.voxels.data(),n,n,n,true))
                    noise.distribution=source.distribution;
            } catch(const std::exception&){}
            // Retry an upload from the same voxels and matching quantiles.
            if(!baked||noise.texture.usable)noise.generation={};
            if(!noise.texture.usable){
                if(!noise.retry.delay)logf("WORLDFOG noise volume unavailable");
                noise.retry.fail(GetTickCount64());return {};
            }
            noise.retry={};
        }
        if(distribution)*distribution=noise.distribution;
    }
    return hostImmutableTexture(dev,cb,noise.texture,nlvk::Family::Fog,"atmosphere noise upload","WORLDFOG noise volume resident",
                                hostFogReaders(dev));
}
// ---- recording ----
// The world depth moves to DEPTH_STENCIL_READ_ONLY for the passes that sample it, and back.
void hostDepthBarrier(Device* dev,VkCommandBuffer cb,const HostWorld& w,bool toRead){
    const VkImageAspectFlags aspects=VK_IMAGE_ASPECT_DEPTH_BIT|
        ((w.depthFormat==VK_FORMAT_D32_SFLOAT_S8_UINT||w.depthFormat==VK_FORMAT_D24_UNORM_S8_UINT||w.depthFormat==VK_FORMAT_D16_UNORM_S8_UINT)?VK_IMAGE_ASPECT_STENCIL_BIT:0);
    const VkPipelineStageFlags tests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=w.key.depthImage;b.subresourceRange={aspects,0,1,0,1};
    if(toRead){
        b.srcAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        b.oldLayout=w.depthLayout;b.newLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        dev->CmdPipelineBarrier(cb,tests,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|tests,0,0,nullptr,0,nullptr,1,&b);
    }else{
        // A stencil pass can store the attachment even in the read-only layout.
        // Order that late store before the transition back to the client's layout.
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        const bool attachmentOnly=w.depthLayout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        const bool readOnly=w.depthLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL||w.depthLayout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        b.dstAccessMask=(readOnly?VkAccessFlags(0):VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)|
                        (attachmentOnly?VkAccessFlags(0):VK_ACCESS_SHADER_READ_BIT);
        const VkPipelineStageFlags dstStages=(readOnly?VkPipelineStageFlags(0):tests)|
                                             (attachmentOnly?VkPipelineStageFlags(0):VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        b.oldLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;b.newLayout=w.depthLayout;
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|tests,dstStages?dstStages:tests,0,0,nullptr,0,nullptr,1,&b);
    }
}

struct HostDrawState {
    VkRenderPass pass=VK_NULL_HANDLE;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    VkPipeline pipeline=VK_NULL_HANDLE;
    VkDescriptorSet set=VK_NULL_HANDLE;
};

// Resolves every resource before recording. Under hostLock.
// Per-recording colour route. The cached frame and its real attachment key
// are shared across recordings and must never be rebound in place.
struct HostSceneScope {
    const HostFrame* frame=nullptr;
    HostWorld world{};
    const HostSceneScope* previous=nullptr;
    inline static thread_local const HostSceneScope* current=nullptr;
    void enter(const HostFrame& f,const HostTarget& encoded){
        frame=&f;world=f.world;
        world.key.color=encoded.view;world.colorImage=encoded.image;
        world.colorFormat=encoded.format;world.colorLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        world.transferColor=false;world.sampledColor=true;
        previous=current;current=this;
    }
    void leave(){if(frame){current=previous;frame=nullptr;}}
    ~HostSceneScope(){leave();}
};
inline bool hostFloatScene(const HostFrame& f){
    const auto* route=HostSceneScope::current;
    return route&&route->frame==&f;
}
inline const HostWorld& hostColour(const HostFrame& f){
    return hostFloatScene(f)?HostSceneScope::current->world:f.world;
}

bool hostPrepareDraw(Device* dev,HostFrame& f,const HostPass& p,HostDrawState& draw){
    const HostWorld& w=hostColour(f);
    const bool world=!p.target;
    const uint32_t tw=world?w.key.w:p.target->w,th=world?w.key.h:p.target->h;
    const uint32_t slots=p.colorSlots();
    if(slots>3||(p.stencil.on&&slots!=1))return false;
    const auto loadOp=p.clearTarget?VK_ATTACHMENT_LOAD_OP_CLEAR:p.loadTarget?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    const auto initialLayout=p.loadTarget&&!p.clearTarget?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
    const VkFormat targetFormats[3]={
        world?w.colorFormat:p.target->format,
        (!world&&p.more[0])?p.more[0]->format:VK_FORMAT_UNDEFINED,
        (!world&&p.more[1])?p.more[1]->format:VK_FORMAT_UNDEFINED};
    const auto color=world?w.key.color:p.target->view;
    if(p.stencil.on){   // Full-size world colour or a populated linear copy, with the same receiver marks.
        if(!world&&(!p.loadTarget||p.clearTarget||tw!=w.key.w||th!=w.key.h))return false;
        draw.pass=hostRenderPassStencil(dev,targetFormats[0],w.depthFormat,
                                       world?w.colorLayout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        draw.framebuffer=draw.pass&&f.depthStencil?hostFramebuffer(dev,f,draw.pass,{color,f.depthStencil},tw,th):VK_NULL_HANDLE;
    }else{
        if(slots>1)draw.pass=hostRenderPassMulti(dev,targetFormats,slots,loadOp,initialLayout,
            color==w.key.color?w.colorLayout:VK_IMAGE_LAYOUT_UNDEFINED);
        else draw.pass=world?hostRenderPass(dev,w.colorFormat,VK_ATTACHMENT_LOAD_OP_LOAD,w.colorLayout,w.colorLayout)
                            :hostRenderPass(dev,p.target->format,loadOp,initialLayout,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if(!draw.pass)return false;
        if(world||(!p.more[0]&&!p.more[1]))draw.framebuffer=hostFramebuffer(dev,f,draw.pass,{color},tw,th);
        else if(p.more[0]&&p.more[1])draw.framebuffer=hostFramebuffer(dev,f,draw.pass,{color,p.more[0]->view,p.more[1]->view},tw,th);
        else draw.framebuffer=hostFramebuffer(dev,f,draw.pass,{color,(p.more[0]?p.more[0]:p.more[1])->view},tw,th);
    }
    draw.pipeline=draw.framebuffer?hostPipeline(dev,p,draw.pass,targetFormats[0]):VK_NULL_HANDLE;
    draw.set=draw.pipeline?hostSet(dev,f,p.textures,p.weatherArt):VK_NULL_HANDLE;
    return draw.set!=VK_NULL_HANDLE;
}

// A command buffer may be reset, re-recorded or submitted out of order.
// Limit the proof to one synchronous world sequence, including actor passes.
struct HostRowScope {
    inline static thread_local HostRowScope* active=nullptr;
    HostRowScope* previous=active;
    VkCommandBuffer command;
    VkBuffer buffer=VK_NULL_HANDLE;
    NorthlightEffectRows::LastUpload<NorthlightEffectRegisters::Rows> upload;
    explicit HostRowScope(VkCommandBuffer cb):command(cb){active=this;}
    ~HostRowScope(){
        active=previous;
        if(previous)previous->upload.reset();
    }
};

void hostRecordRows(Device* dev,VkCommandBuffer cb,const HostFrame& f,const HostPass& p){
    if(p.rows&&p.rowCount){
        const auto regs=f.regs?f.regs:dev->host.regs;
        const auto count=std::min(p.rowCount,NorthlightEffectRegisters::Rows);
        if(auto* scope=HostRowScope::active;scope&&scope->command==cb){
            if(scope->buffer!=regs){scope->upload.reset();scope->buffer=regs;}
            if(scope->upload.reuse(p.rows,count))return;
        }
        // Earlier passes' reads finish before the rows change; the new rows are visible to this pass.
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_UNIFORM_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT};
        const auto readers=VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|hostFogReaders(dev);
        dev->CmdPipelineBarrier(cb,readers,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&before,0,nullptr,0,nullptr);
        dev->CmdUpdateBuffer(cb,regs,0,VkDeviceSize(count)*16,p.rows);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_UNIFORM_READ_BIT};
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,readers,0,1,&after,0,nullptr,0,nullptr);
    }
}

// Records a prepared pass outside the caller's render pass.
void hostRecordDraw(Device* dev,VkCommandBuffer cb,const HostFrame& f,const HostPass& p,const HostDrawState& draw){
    const HostWorld& w=hostColour(f);
    const bool world=!p.target;
    const uint32_t tw=world?w.key.w:p.target->w,th=world?w.key.h:p.target->h;
    hostRecordRows(dev,cb,f,p);
    VkRect2D view=p.viewport;
    if(!view.extent.width||!view.extent.height)view={{0,0},{tw,th}};
    VkRect2D scissor=view;
    if(world){   // clip to the world pass's area
        const int32_t x0=std::max(view.offset.x,w.area.offset.x),y0=std::max(view.offset.y,w.area.offset.y);
        const int32_t x1=std::min(view.offset.x+int32_t(view.extent.width),w.area.offset.x+int32_t(w.area.extent.width));
        const int32_t y1=std::min(view.offset.y+int32_t(view.extent.height),w.area.offset.y+int32_t(w.area.extent.height));
        scissor={{x0,y0},{uint32_t(std::max(0,x1-x0)),uint32_t(std::max(0,y1-y0))}};
    }else if(p.scissor.extent.width&&p.scissor.extent.height)scissor=p.scissor;
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass=draw.pass;bi.framebuffer=draw.framebuffer;bi.renderArea=world?w.area:VkRect2D{{0,0},{tw,th}};
    VkClearValue clear[3]{};clear[0].color=clear[1].color=clear[2].color=p.clearColor;
    if(!world&&p.clearTarget){bi.clearValueCount=1+(p.more[0]?1u:0u)+(p.more[1]?1u:0u);bi.pClearValues=clear;}
    dev->CmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.pipeline);
    if(p.stencil.on){
        if(auto* list=replayListOf(cb))list->stencilFreePass=VK_NULL_HANDLE;
        dev->CmdSetStencilCompareMask(cb,VK_STENCIL_FACE_FRONT_AND_BACK,p.stencil.compareMask);
        dev->CmdSetStencilReference(cb,VK_STENCIL_FACE_FRONT_AND_BACK,p.stencil.reference);
    }
    const VkDescriptorSet sets[]={draw.set,p.extraSet,p.secondExtraSet};
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p.extraLayout?p.extraLayout:dev->host.layout,
                               0,!p.extraSet?1:p.secondExtraSet?3:2,sets,0,nullptr);
    const VkViewport viewport{float(view.offset.x),float(view.offset.y),float(view.extent.width),float(view.extent.height),0.f,1.f};
    dev->CmdSetViewport(cb,0,1,&viewport);
    dev->CmdSetScissor(cb,0,1,&scissor);
    dev->CmdDraw(cb,p.vertexCount,1,0,0);
    dev->CmdEndRenderPass(cb);
}

// Records one pass. Outside a render pass; false (nothing recorded) when an object cannot be made.
bool hostDraw(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostPass& p,nlvk::Family family){
    const nlvk::CpuFamilyScope cpuFamily(family,p.name);
    HostDrawState draw;
    auto* output=f.presentationTimer;
    int q;
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(!hostPrepareDraw(dev,f,p,draw))return false;
        q=output?output->reserve(p.name):hostStageBegin(dev,cb,p.name,family);
    }
    if(output&&q>=0)dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,output->pool,uint32_t(q));
    hostRecordDraw(dev,cb,f,p,draw);
    if(!output)hostStageEnd(dev,cb,q);
    else if(q>=0)dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,output->pool,uint32_t(q)+1);
    return true;
}

// ---- compute ----
// A dispatch writes one storage image: sampled textures 0-15 and the Regs buffer as in a HostPass, the image at binding 17.
// Storage images are RGBA16F with STORAGE|SAMPLED usage. A dispatch overwrites everything it later reads, so it moves the
// image in from UNDEFINED, and leaves it in SHADER_READ_ONLY for the passes that sample it.

bool hostComputeTransient(VkResult result){
    return result==VK_ERROR_OUT_OF_HOST_MEMORY||result==VK_ERROR_OUT_OF_DEVICE_MEMORY||
           result==VK_PIPELINE_COMPILE_REQUIRED;
}

// The compute descriptor layout and pipeline layout, made on first use. Under hostLock.
bool hostComputeInit(Device* dev){
    auto& compute=dev->host.compute;
    if(compute.layout)return true;
    auto& retry=compute.layoutRetry;
    if(compute.tried&&(!retry.delay||retry.waiting(GetTickCount64())))return false;
    compute.tried=true;
    VkDescriptorSetLayoutBinding bindings[HostTextures+2];
    for(uint32_t i=0;i<HostTextures;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    bindings[HostTextures]={RegsBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    bindings[HostTextures+1]={StorageImageBinding,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=HostTextures+2;dl.pBindings=bindings;
    VkDescriptorSetLayout setLayout{};
    VkResult result=dev->CreateDescriptorSetLayout(dev->handle,&dl,nullptr,&setLayout);
    if(result==VK_SUCCESS){
        VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&setLayout;
        VkPipelineLayout layout{};
        result=dev->CreatePipelineLayout(dev->handle,&plc,nullptr,&layout);
        if(result==VK_SUCCESS){
            compute.setLayout=setLayout;compute.layout=layout;retry={};
            return true;
        }
        dev->DestroyDescriptorSetLayout(dev->handle,setLayout,nullptr);
    }
    if(!retry.delay)logf("EFFECTHOST compute layout failed r=%d",int(result));
    if(hostComputeTransient(result))retry.fail(GetTickCount64());else retry={};
    return false;
}

// Under hostLock. Reserve the cache entry before asking the driver for a handle.
// A temporarily unavailable prefix pipeline must not block a single-pass build.
VkPipeline hostComputePipeline(Device* dev,const HostCompute& c){
    auto& compute=dev->host.compute;
    auto& pipes=compute.pipelines;
    auto entry=std::find_if(pipes.begin(),pipes.end(),[&](const auto& e){return e.code==c.code;});
    if(entry!=pipes.end()){
        if(entry->pipeline||!entry->retry.delay||entry->retry.waiting(GetTickCount64()))return entry->pipeline;
    }else{
        try{pipes.push_back({c.code,VK_NULL_HANDLE,{}});}
        catch(const std::bad_alloc&){return VK_NULL_HANDLE;}
        entry=pipes.end()-1;
    }
    const VkShaderModule module=hostShaderModule(dev,c.code,c.bytes,c.name);
    if(module){
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main",nullptr};
        ci.layout=compute.layout;ci.basePipelineIndex=-1;
        VkPipeline out{};
        const VkResult r=dev->CreateComputePipelines(dev->handle,dev->northlightPipelineCache,1,&ci,nullptr,&out);
        if(r==VK_SUCCESS){entry->retry={};return entry->pipeline=out;}
        if(!entry->retry.delay)logf("EFFECTHOST %s: compute pipeline failed r=%d",c.name,int(r));
        if(!hostComputeTransient(r)){entry->retry={};return VK_NULL_HANDLE;}
    }
    entry->retry.fail(GetTickCount64());
    return VK_NULL_HANDLE;
}

// A compute descriptor set of the frame, made on first use. Under hostLock.
VkDescriptorSet hostComputeSet(Device* dev,HostFrame& f,const HostTexture (&t)[HostTextures],VkImageView storage){
    for(const auto& e:f.computeSets)if(e.storage==storage&&std::equal(t,t+HostTextures,e.t))return e.set;
    if(!hostReserveOne(f.computeSets))return VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    const VkDescriptorSet set=hostAllocateSet(dev,dev->host.compute.setLayout,pool);
    if(!set){logf("EFFECTHOST compute descriptor set failed (pool full?)");return VK_NULL_HANDLE;}
    VkDescriptorImageInfo ii[HostTextures+1];VkWriteDescriptorSet w[HostTextures+2];uint32_t n=0;
    for(uint32_t i=0;i<HostTextures;++i){
        if(!t[i].view)continue;
        const VkSampler sampler=t[i].sampler?t[i].sampler:t[i].linear?dev->host.linear:dev->host.nearest;
        ii[n]={sampler,t[i].view,t[i].layout};
        w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[n].dstSet=set;w[n].dstBinding=i;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w[n].pImageInfo=&ii[n];
        ++n;
    }
    const VkDescriptorBufferInfo regs{f.regs?f.regs:dev->host.regs,0,RegsBytes};
    w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstSet=set;w[n].dstBinding=RegsBinding;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;w[n].pBufferInfo=&regs;
    ++n;
    ii[HostTextures]={VK_NULL_HANDLE,storage,VK_IMAGE_LAYOUT_GENERAL};
    w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstSet=set;w[n].dstBinding=StorageImageBinding;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;w[n].pImageInfo=&ii[HostTextures];
    ++n;
    dev->UpdateDescriptorSets(dev->handle,n,w,0,nullptr);
    f.computeSets.push_back({});
    std::copy(t,t+HostTextures,f.computeSets.back().t);f.computeSets.back().storage=storage;f.computeSets.back().set=set;f.computeSets.back().pool=pool;
    return set;
}

// Records one dispatch. Outside a render pass; false (nothing recorded) when storage images, the pipeline or a set are unavailable.
bool hostDispatch(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostCompute& c,nlvk::Family family){
    const nlvk::CpuFamilyScope cpuFamily(family,c.name);
    VkPipeline pipeline=VK_NULL_HANDLE;VkDescriptorSet set=VK_NULL_HANDLE;
    int q=-1;
    {
        std::lock_guard<std::mutex> g(hostLock);
        auto& compute=dev->host.compute;
        if(!compute.storageImages){
            if(!compute.unavailableLogged){compute.unavailableLogged=true;logf("FOGFROXELS storage images unavailable");}
            return false;
        }
        if(!c.image||!c.image->view||!hostInit(dev)||!hostComputeInit(dev))return false;
        pipeline=hostComputePipeline(dev,c);
        if(pipeline)set=hostComputeSet(dev,f,c.textures,c.image->view);
        if(!set)return false;
        q=hostStageBegin(dev,cb,c.name,family);
    }
    HostPass rows;rows.rows=c.rows;rows.rowCount=c.rowCount;
    hostRecordRows(dev,cb,f,rows);
    constexpr VkPipelineStageFlags computeStage=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        sampled=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    image.image=c.image->image;image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    // Earlier readers and writers of the image finish first; its old contents are not needed.
    image.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;image.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    image.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;image.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    dev->CmdPipelineBarrier(cb,sampled,computeStage,0,0,nullptr,0,nullptr,1,&image);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,dev->host.compute.layout,0,1,&set,0,nullptr);
    dev->CmdDispatch(cb,c.groups[0],c.groups[1],c.groups[2]);
    image.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    image.oldLayout=VK_IMAGE_LAYOUT_GENERAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dev->CmdPipelineBarrier(cb,computeStage,sampled,0,0,nullptr,0,nullptr,1,&image);
    hostStageEnd(dev,cb,q);
    return true;
}

void hostColorReadBarrier(Device* dev,VkCommandBuffer cb,const HostWorld& w,VkImageLayout readLayout,bool toRead){
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=w.colorImage;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    constexpr auto attachment=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,shader=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    if(toRead){
        b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        b.oldLayout=w.colorLayout;b.newLayout=readLayout;
        dev->CmdPipelineBarrier(cb,attachment,shader,0,0,nullptr,0,nullptr,1,&b);
    }else{
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.oldLayout=readLayout;b.newLayout=w.colorLayout;
        VkPipelineStageFlags next=attachment;
        if(w.colorLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL||w.colorLayout==VK_IMAGE_LAYOUT_GENERAL){
            b.dstAccessMask|=VK_ACCESS_SHADER_READ_BIT;
            next|=shader;
        }
        dev->CmdPipelineBarrier(cb,shader,next,0,0,nullptr,0,nullptr,1,&b);
    }
}

// Also used to prepare a scene read before recording passes that depend on its success.
HostPass hostSceneCopyPass(const HostWorld& w,const HostTarget& scene,const char* name,VkRect2D scissor={}){
    HostPass p;
    p.name=name;p.code=effect_copy_frag_spv;p.bytes=sizeof effect_copy_frag_spv;p.target=&scene;
    p.scissor=scissor;
    const auto layout=w.colorLayout==VK_IMAGE_LAYOUT_GENERAL?w.colorLayout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    p.textures[0]={w.key.color,false,layout};
    return p;
}

// Copies the world colour into the frame's "scene" target (the world colour's format and size) for passes
// that read the scene while they write the world colour. Null when it cannot.
// passName: the pass is timed by name, so callers that must be told apart give their copy its own.
const HostTarget* hostSceneCopy(Device* dev,VkCommandBuffer cb,HostFrame& f,nlvk::Family family,
                                const char* targetName="scene",const char* passName="scene copy",const HostTarget* destination=nullptr,
                                VkRect2D scissor={}){
    const nlvk::CpuFamilyScope cpuFamily(family,passName);
    const HostWorld& w=hostColour(f);
    if(!w.sampledColor)return nullptr;
    const HostTarget* scene=destination;
    if(!scene){std::lock_guard<std::mutex> g(hostLock);scene=hostTarget(dev,f,targetName,w.key.w,w.key.h,w.colorFormat);}
    if(!scene)return nullptr;
    const auto p=hostSceneCopyPass(w,*scene,passName,scissor);
    const auto readLayout=p.textures[0].layout;
    hostColorReadBarrier(dev,cb,w,readLayout,true);
    const bool ok=hostDraw(dev,cb,f,p,family);
    hostColorReadBarrier(dev,cb,w,readLayout,false);
    return ok?scene:nullptr;
}

// ---- freeing ----
// Re-recording an owning primary requires its previous execution to have
// finished. Only a GPU signal for the current payload proves residency.
void HostFrame::UploadCompletion::restart(Device* dev){
    state=Untracked;
    if(uploaded){
        if(dev->ResetEvent(dev->handle,uploaded)==VK_SUCCESS)state=Pending;
    }else{
        const VkEventCreateInfo info{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(dev->CreateEvent(dev->handle,&info,nullptr,&uploaded)==VK_SUCCESS)state=Pending;
        else uploaded=VK_NULL_HANDLE;
    }
}

bool HostFrame::UploadCompletion::resident(Device* dev){
    if(state==Pending&&dev->GetEventStatus(dev->handle,uploaded)==VK_EVENT_SET)state=Resident;
    return state==Resident;
}

void HostFrame::UploadCompletion::record(Device* dev,VkCommandBuffer cb) const{
    if(state==Pending)dev->CmdSetEvent(cb,uploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

void HostFrame::UploadCompletion::destroy(Device* dev){
    if(uploaded)dev->DestroyEvent(dev->handle,uploaded,nullptr);
    *this={};
}

void freeStockAppearanceUpload(Device* dev,HostFrame::AppearanceUpload& upload){
    for(auto& slot:upload.completion)slot.destroy(dev);
    if(upload.mapped)dev->UnmapMemory(dev->handle,upload.memory);
    if(upload.buffer)dev->DestroyBuffer(dev->handle,upload.buffer,nullptr);
    if(upload.memory)dev->FreeMemory(dev->handle,upload.memory,nullptr);
    for(auto& image:upload.images)hostFreeImage(dev,image);
    if(upload.counted)--dev->appearance.uploads;
    upload={};
}

// A HostFrame has one fixed world extent. Its cached framebuffers and
// descriptor sets keep the matching history bank alive across CB resets.
uint64_t historyExtent(uint32_t w,uint32_t h){return (uint64_t(w)<<32)|h;}

HostHistoryImages* hostHistoryBank(Device* dev,HostFrame& f,uint32_t w,uint32_t h){
    if(w!=std::max(1u,f.world.key.w/2)||h!=std::max(1u,f.world.key.h/2))return nullptr;
    if(f.history)return f.history;
    std::lock_guard<std::mutex> guard(hostLock);
    auto& host=dev->host;
    try{
        auto& bank=host.historyBanks[historyExtent(f.world.key.w,f.world.key.h)];
        if(!bank.id){bank.w=w;bank.h=h;bank.id=++host.historyId;}
        ++bank.frames;
        return f.history=&bank;
    }catch(const std::bad_alloc&){return nullptr;}
}

// A client can destroy every source view and command pool between frames.
// Keep at most one unreferenced set, selected by successful submission.
// Under hostLock or during teardown, after cached references are destroyed.
void hostPruneHistoryBanks(Device* dev,uint64_t keep){
    auto& banks=dev->host.historyBanks;
    for(auto it=banks.begin();it!=banks.end();){
        auto& bank=it->second;
        const auto& history=dev->host.temporal;
        if(bank.frames||bank.id==keep||(history.submitting.load()&&bank.id==history.recording.lastBank)){++it;continue;}
        for(auto& image:bank.light)hostFreeImage(dev,image);
        for(auto& image:bank.distance)hostFreeImage(dev,image);
        for(auto& kind:bank.fog)for(auto& image:kind)hostFreeImage(dev,image);
        for(auto& image:bank.froxels)hostFreeImage(dev,image);
        it=banks.erase(it);
    }
}

void hostReleaseHistoryBank(Device* dev,HostFrame& f){
    auto* bank=f.history;
    f.history=nullptr;
    if(bank&&!--bank->frames)hostPruneHistoryBanks(dev,dev->host.temporal.submitted.lastBank);
}

void hostFreeFrame(Device* dev,HostFrame& f){
    if(f.actorSunSet)dev->FreeDescriptorSets(dev->handle,dev->actorSun.pool,1,&f.actorSunSet);
    if(f.lampMergeSet)dev->FreeDescriptorSets(dev->handle,f.lampMergePool,1,&f.lampMergeSet);
    for(const auto& s:f.sets)if(s.set)dev->FreeDescriptorSets(dev->handle,s.pool,1,&s.set);
    for(const auto& s:f.computeSets)if(s.set)dev->FreeDescriptorSets(dev->handle,s.pool,1,&s.set);
    for(const auto& e:f.framebuffers)if(e.fb)dev->DestroyFramebuffer(dev->handle,e.fb,nullptr);
    if(f.lampDraws)dev->UnmapMemory(dev->handle,f.lampDrawMemory);
    if(f.lampDraws)dev->DestroyBuffer(dev->handle,f.lampDraws,nullptr);
    if(f.lampDrawMemory)dev->FreeMemory(dev->handle,f.lampDrawMemory,nullptr);
    hostReleaseHistoryBank(dev,f);
    if(f.magmaGlowMips)dev->DestroyImageView(dev->handle,f.magmaGlowMips,nullptr);
    hostFreeImage(dev,f.magmaGlowHalo);
    if(f.magmaGlowColourMips)dev->DestroyImageView(dev->handle,f.magmaGlowColourMips,nullptr);
    hostFreeImage(dev,f.magmaGlowColours);
    for(auto& t:f.targets)hostFreeImage(dev,t.second);
    for(auto& slot:f.neutral)slot.completion.destroy(dev);
    freeStockAppearanceUpload(dev,f.appearance);
    hostFreeImmutable(dev,f.liquidMedia.texture);
    hostFreeImmutable(dev,f.tideglassGround.bed);hostFreeImmutable(dev,f.tideglassGround.shore);
    hostFreeImmutable(dev,f.tideglassFarGround.bed);
    f.terrain.completion.destroy(dev);
    hostFreeImage(dev,f.terrain.image);
    dev->DestroyBuffer(dev->handle,f.terrain.buffer,nullptr);
    dev->FreeMemory(dev->handle,f.terrain.memory,nullptr);
    dev->DestroyBuffer(dev->handle,f.regs,nullptr);
    dev->FreeMemory(dev->handle,f.regsMemory,nullptr);
    if(f.depth)dev->DestroyImageView(dev->handle,f.depth,nullptr);
    if(f.depthStencil)dev->DestroyImageView(dev->handle,f.depthStencil,nullptr);
    f=HostFrame{};
}
// At submit: the queue of any world pass in it. The first queue enables the shared far sun maps, a second ends them.
template<class HasCommand> void hostObserveWorldQueue(Device* dev,VkQueue queue,const HasCommand& hasCommand){
    std::lock_guard<std::mutex> g(hostLock);
    auto& watch=dev->host.worldQueues;
    if(watch.split||watch.queue==queue)return;
    for(const auto& [key,frame]:dev->host.frames){
        if(!key.owner||!hasCommand(key.owner))continue;
        const auto first=watch.queue;
        if(watch.observe(queue)){
            if(first)logf("EFFECTHOST world passes reached a second queue=%llx (first %llx): far sun maps are per frame from now",hid(queue),hid(first));
            else logf("EFFECTHOST world passes submitted on queue=%llx: far sun maps shared",hid(queue));
        }
        return;
    }
}

// Discard only provisional state. Submitted history and pending copies
// belong to the queue and must survive a command buffer reset.
void hostDiscardRecordingsLocked(Device* dev,uint32_t count,const VkCommandBuffer* list){
    dev->host.temporal.discard(count, list);
    const auto forget = [&](VkCommandBuffer& cb) {
        if (cb && std::find(list, list + count, cb) != list + count) cb = VK_NULL_HANDLE;
    };
    for (auto& owner : dev->host.timer.owner) forget(owner);
    for (auto& slot : dev->host.hiddenWater.slots) forget(slot.owner);
    for (auto& slot : dev->skyTextures.flashSlots) forget(slot.recordedCb);
    for (auto& slot : dev->skyTextures.visReadback) forget(slot.recordedCb);
    forget(dev->host.tideglassSky.recording.cb);
    for (auto& grid : dev->host.tideglassRipples.grids) {
        forget(grid.recording.cb);
        for (auto& cb : grid.superseded) forget(cb);
        grid.superseded.erase(std::remove(grid.superseded.begin(), grid.superseded.end(), VkCommandBuffer(VK_NULL_HANDLE)), grid.superseded.end());
    }
}

// The old extent can be idle before the new extent first succeeds. Its
// replacement may then stay attached for the rest of the session.
template<class Batch,class HasCommand,class Call>
VkResult hostSubmitHistory(Device* dev,VkQueue queue,uint32_t count,const Batch* batches,
                           const HasCommand& hasCommand,const Call& call){
    if(const auto owner=dev->host.temporal.owner.load();owner&&hasCommand(owner))dev->host.temporal.settle(dev,queue);
    return dev->host.temporal.submit(hostLock,queue,count,batches,hasCommand,call,
        [dev](uint64_t keep){hostPruneHistoryBanks(dev,keep);},
        [dev](VkCommandBuffer cb){hostDiscardRecordingsLocked(dev,1,&cb);});
}

// The recorded pass refers to the client's framebuffer and render pass.
// Neither handle is part of the frame cache key.
void hostInvalidateSourceLocked(Device* dev,VkFramebuffer fb,VkRenderPass pass,VkImageView view,VkImage image){
    auto& history=dev->host.temporal;
    const auto active=history.owner.load();
    if(!active||!history.uses(fb,pass,view,image))return;
    if(history.submitting.load())history.sourceLost=true;
    else hostDiscardRecordingsLocked(dev,1,&active);
}

void hostForgetHistoryPass(Device* dev,VkFramebuffer fb,VkRenderPass pass){
    if(!dev->host.temporal.owner.load())return;
    std::lock_guard<std::mutex> guard(hostLock);
    hostInvalidateSourceLocked(dev,fb,pass,VK_NULL_HANDLE,VK_NULL_HANDLE);
}

// Frees the frames made over one application resource.
unsigned hostForget(Device* dev,VkImageView view,VkImage image,VkCommandBuffer owner=VK_NULL_HANDLE){
    std::lock_guard<std::mutex> g(hostLock);
    if(view||image)hostInvalidateSourceLocked(dev,VK_NULL_HANDLE,VK_NULL_HANDLE,view,image);
    unsigned freed=0;
    for(auto i=dev->host.frames.begin();i!=dev->host.frames.end();){
        const HostKey& k=i->first;
        auto& frame=i->second;
        if((view&&(k.color==view||k.depth==view))||(image&&(k.depthImage==image||frame.world.colorImage==image))||
           (owner&&k.owner==owner)){
            hostFreeFrame(dev,frame);i=dev->host.frames.erase(i);++freed;
        }
        else ++i;
    }
    return freed;
}

void hostResetStaticMirrorPins(Device* dev,VkCommandBuffer owner){
    if(!dev->host.staticMirror.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(hostLock);
    for(auto& [key,frame]:dev->host.frames)if(key.owner==owner){
        frame.staticMirrorPins.clear();
        frame.replayableLampWrites=false;
    }
}

void hostResetMagmaBake(Device* dev,VkCommandBuffer owner){
    if(!dev->host.magmaBakeTracked.load(std::memory_order_relaxed)&&
       !dev->host.magmaQueueSyncUsed.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(hostLock);
    for(auto& [key,frame]:dev->host.frames)if(key.owner==owner){
        frame.magmaBake.reset();
        frame.usesMagmaPatterns=false;
    }
}

// CreateDevice: the smallest timestamp width of the client's queue families (0: no timing) and the tick length.
void hostTimestamps(Device* dev,uint32_t bits,float period){
    std::lock_guard<std::mutex> g(hostLock);
    dev->host.timestampBits=bits;dev->host.timestampPeriod=period;
}

// The frame over a world pass, with its timing started; null when the host cannot run passes on it.
HostFrame* hostOpen(Device* dev,VkCommandBuffer cb,const OpenPass& pass,bool owner=false){
    HostWorld world;
    if(!hostWorld(dev,pass,world))return nullptr;
    if(owner||pass.earlySpellSplit)world.key.owner=cb;
    std::lock_guard<std::mutex> g(hostLock);
    HostFrame* f=hostFrame(dev,world);
    if(f&&world.key.owner){f->sourceFramebuffer=pass.fb;f->sourcePass=pass.rp;}
    if(f&&!pass.earlySpellSplit)hostBeginFrame(dev,cb);
    return f;
}

void freeShot(Device* dev);

void probeGiFree(Device* dev);   // probe_gi.inl
void pointCubesFree(Device* dev);   // point_shadow_cubes.inl
void lampMergeFree(Device* dev);    // lamp_actor_shadow.inl
void probeQueueFree(Device* dev);
void hostDeviceGone(Device* dev){
    auto& host=dev->host;
    const VkDevice device=dev->handle;
    for(unsigned slot=0;slot<HostTimer::Slots;++slot)hostHarvest(dev,slot,true);
    hostLogTiming(dev,"device destroyed");
    if(host.timer.pool)for(const auto& line:host.timer.stageWindow.finish(presents.load()))logf("%s",line.c_str());
    for(auto& frame:host.frames)hostFreeFrame(dev,frame.second);
    hostPruneHistoryBanks(dev,0);
    if(host.temporal.timeline)dev->DestroySemaphore(device,host.temporal.timeline,nullptr);
    for(auto& slot:host.sunFar)for(auto& image:slot)hostFreeImage(dev,image);
    for(auto& grid:host.tideglassRipples.grids)for(auto& image:grid.image)hostFreeImage(dev,image);
    for(auto& image:host.tideglassRipples.marks)hostFreeImage(dev,image);
    hostFreeImage(dev,host.tideglassSky.sky);hostFreeImage(dev,host.tideglassSky.update);
    for(auto& slot:host.sunFarHistory)for(auto& image:slot)hostFreeImage(dev,image);
    host.magmaPatterns.reset();
    dev->probeQueue.closeAdmission();
    dev->probeGi.stopSolver();
    probeQueueFree(dev);
    probeGiFree(dev);
    {
        auto& cubes=dev->pointCubes;
        cubes.jobs.drain(cubes.perSlot,cubes.ahead);
        for(auto& slot:cubes.perSlot)slot.casters.resident.reset();
        for(auto& load:cubes.ahead)load.resident.reset();
        cubes.aheadRejected.clear();
        cubes.library.clear();
        lampMergeFree(dev);
        pointCubesFree(dev);
        cubes.keptFaces={};cubes.replayable=false;
    }
    host.staticMirror.cancel();
    host.staticMirror.active.reset();
    host.staticMirror.fixture.reset();
    dev->ships.models.cancel();
    dev->ships.models.active.reset();
    host.staticSunNear.active.reset();
    host.staticSunFar.active.reset();
    host.staticSunTerrain.active.reset();
    hostFreeImmutable(dev,host.noise.texture);
    hostFreeImmutable(dev,host.skyCloudAtlas);
    for(auto& volume:host.skyCloudVolume.textures)hostFreeImmutable(dev,volume);
    for(auto& art:host.celestialArt)hostFreeImmutable(dev,art);
    hostFreeImmutable(dev,host.menuSnowArt);
    hostFreeImmutable(dev,host.menuRoofArt);
    hostFreeImmutable(dev,host.menuZeroMask);
    for(const auto& entry:host.pipelines)dev->DestroyPipeline(device,entry.pipeline,nullptr);
    for(const auto& entry:host.compute.pipelines)dev->DestroyPipeline(device,entry.pipeline,nullptr);
    dev->DestroyPipelineLayout(device,host.compute.layout,nullptr);
    dev->DestroyDescriptorSetLayout(device,host.compute.setLayout,nullptr);
    for(const auto& entry:dev->maskVariants){
        if(entry.second.pipeline)dev->DestroyPipeline(device,entry.second.pipeline,nullptr);
        if(entry.second.distant)dev->DestroyPipeline(device,entry.second.distant,nullptr);
    }
    for(const auto& entry:dev->surfaceMaskVariants){
        dev->DestroyPipeline(device,entry.second.pipeline,nullptr);
        if(entry.second.projected)dev->DestroyPipeline(device,entry.second.projected,nullptr);
        if(entry.second.stock)dev->DestroyPipeline(device,entry.second.stock,nullptr);
    }
    for(const auto& entry:dev->nameMaskVariants)dev->DestroyPipeline(device,entry.second,nullptr);
    for(const auto& entry:dev->hdrVariants){
        dev->DestroyPipeline(device,entry.second.reference,nullptr);
        if(entry.second.lifted)dev->DestroyPipeline(device,entry.second.lifted,nullptr);
    }
    for(const auto& entry:dev->terrainMaskVariants)dev->DestroyPipeline(device,entry.second,nullptr);
    for(const auto& entry:dev->modelNormalVariants)dev->DestroyPipeline(device,entry.second,nullptr);
    for(const auto& entry:dev->depthRestorePipelines)if(entry.second)dev->DestroyPipeline(device,entry.second,nullptr);
    for(const auto& entry:host.passes)dev->DestroyRenderPass(device,entry.pass,nullptr);
    for(const auto& entry:host.stencilPasses)dev->DestroyRenderPass(device,entry.pass,nullptr);
    for(const auto& entry:host.multiPasses)if(entry.pass)dev->DestroyRenderPass(device,entry.pass,nullptr);
    for(const auto& entry:dev->maskPasses)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:dev->actorMaskPasses)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:dev->stockLiquidPasses)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:dev->modelNormalPasses)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:dev->depthRestorePasses)if(entry.second)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:dev->framebuffers)if(entry.second.marker)dev->DestroyFramebuffer(device,entry.second.marker,nullptr);
    for(const auto& entry:dev->markerPasses)dev->DestroyRenderPass(device,entry.second,nullptr);
    for(const auto& entry:host.modules)dev->DestroyShaderModule(device,entry.second,nullptr);
    for(const auto& entry:dev->actorFragments)dev->DestroyShaderModule(device,entry.second,nullptr);
    for(const auto& entry:dev->hdrDerivatives)dev->DestroyShaderModule(device,entry.second,nullptr);
    for(const auto& entry:dev->modelNormalVertices)dev->DestroyShaderModule(device,entry.second,nullptr);
    for(const auto& entry:dev->modelNormalFragments)dev->DestroyShaderModule(device,entry.second,nullptr);
    for(const auto& entry:dev->cameraFragments)dev->DestroyShaderModule(device,entry.second,nullptr);
    dev->DestroyShaderModule(device,dev->maskWaterModule,nullptr);
    for(auto reset:host.timer.reset)if(reset)dev->DestroyEvent(device,reset,nullptr);
    if(host.timer.statistics)dev->DestroyQueryPool(device,host.timer.statistics,nullptr);
    dev->DestroyQueryPool(device,host.timer.pool,nullptr);
    for(auto& slot:host.hiddenWater.slots)if(slot.reset)dev->DestroyEvent(device,slot.reset,nullptr);
    if(host.hiddenWater.pool)dev->DestroyQueryPool(device,host.hiddenWater.pool,nullptr);
    for(const auto pool:host.pools)dev->DestroyDescriptorPool(device,pool,nullptr);
    dev->DestroyPipelineLayout(device,host.staticMirror.pipelineLayout,nullptr);
    dev->DestroyPipelineLayout(device,host.staticMirror.shipPipelineLayout,nullptr);
    dev->DestroyDescriptorSetLayout(device,host.staticMirror.setLayout,nullptr);
    hostFreeCore(dev);
    dev->DestroyBuffer(device,host.weatherArt,nullptr);dev->FreeMemory(device,host.weatherArtMemory,nullptr);
    if(host.magmaGlowSampler)dev->DestroySampler(device,host.magmaGlowSampler,nullptr);
    freeShot(dev);
}
