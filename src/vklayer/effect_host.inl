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

constexpr uint32_t HostTextures=16,RegsBinding=16;
constexpr VkDeviceSize RegsBytes=VkDeviceSize(NorthlightEffectRegisters::Rows)*16;

struct HostTarget {VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
                   uint32_t w=0,h=0;VkFormat format=VK_FORMAT_UNDEFINED;};
// A sampled input: a view in the layout it is in while the pass runs (the world depth is DEPTH_STENCIL_READ_ONLY).
struct HostTexture {VkImageView view=VK_NULL_HANDLE;bool linear=false;VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    bool operator==(const HostTexture& o)const{return view==o.view&&linear==o.linear&&layout==o.layout;}};
struct HostKey {VkImageView color,depth;VkImage depthImage;uint32_t w,h;
                bool operator==(const HostKey& o)const{return color==o.color&&depth==o.depth&&depthImage==o.depthImage&&w==o.w&&h==o.h;}};
struct HostKeyHash {size_t operator()(const HostKey& k)const{return std::hash<void*>()((void*)k.color)^(std::hash<void*>()((void*)k.depth)<<1)^(size_t(k.w)<<20)^k.h;}};

// The world pass's attachments, from its render pass and framebuffer (hostWorld).
struct HostWorld {HostKey key{};VkImage colorImage=VK_NULL_HANDLE;VkFormat colorFormat=VK_FORMAT_UNDEFINED,depthFormat=VK_FORMAT_UNDEFINED;
                  VkImageLayout colorLayout=VK_IMAGE_LAYOUT_UNDEFINED,depthLayout=VK_IMAGE_LAYOUT_UNDEFINED;VkRect2D area{};};

struct HostFrame {
    bool ok=false;HostWorld world;
    VkImageView depth=VK_NULL_HANDLE;   // the world depth's depth aspect, for sampling
    std::list<std::pair<const char*,HostTarget>> targets;   // a list: hostTarget hands out pointers
    struct Fb {VkRenderPass pass;std::vector<VkImageView> views;VkFramebuffer fb;};
    std::vector<Fb> framebuffers;
    struct Set {HostTexture t[HostTextures];VkDescriptorSet set;};
    std::vector<Set> sets;
};

// One fullscreen triangle into a target, as GxEffects::Pass describes one.
struct HostPass {
    const char* name="pass";                         // the timing stage (and the log)
    const uint32_t* code=nullptr;size_t bytes=0;     // fragment SPIR-V
    const HostTarget* target=nullptr;                // null: the world colour, loaded and kept in its layout
    VkRect2D viewport{};                             // zero extent: the whole target; the world colour is clipped to the pass's area
    HostTexture textures[HostTextures]{};
    const float (*rows)[4]=nullptr;uint32_t rowCount=0;   // Regs c[0 .. rowCount-1]; the rest keep what an earlier pass wrote
    VkPipelineColorBlendAttachmentState blend{VK_FALSE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,
                                              VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ZERO,VK_BLEND_OP_ADD,0xf};
};

// blend: src.rgb + dst.rgb * src.a, alpha kept (contact AO's composite: the AO factor in alpha, kept light in rgb).
inline VkPipelineColorBlendAttachmentState hostBlendScaleDestination(){
    return {VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
            VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
}
// blend: alpha over the target, the target's alpha kept.
inline VkPipelineColorBlendAttachmentState hostBlendAlpha(){
    return {VK_TRUE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,
            VK_BLEND_OP_ADD,0xf};
}

// GPU time per pass: two timestamps per pass, Slots world passes in flight, read back (without waiting)
// when a slot comes round again or the device goes, summed per name and logged every LogFrames passes.
struct HostTimer {
    static constexpr unsigned Slots=4,Stages=16,LogFrames=3600;
    VkQueryPool pool=VK_NULL_HANDLE;double msPerTick=0;uint64_t mask=~0ull;
    unsigned slot=0,used[Slots]={};bool written[Slots]={},open=false;
    const char* names[Slots][Stages]={};
    struct Total {const char* name;double ms;unsigned long long n;};
    std::vector<Total> totals;unsigned long long frames=0;
};

struct HostState {
    bool tried=false,ok=false;
    VkSampler nearest=VK_NULL_HANDLE,linear=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    VkShaderModule vertex=VK_NULL_HANDLE;
    VkBuffer regs=VK_NULL_HANDLE;VkDeviceMemory regsMemory=VK_NULL_HANDLE;
    struct PassKey {VkFormat format;VkAttachmentLoadOp load;VkImageLayout initial,final;VkRenderPass pass;};
    std::vector<PassKey> passes;
    struct Pipe {const uint32_t* code;VkRenderPass pass;VkPipelineColorBlendAttachmentState blend;VkPipeline pipeline;};
    std::vector<Pipe> pipelines;
    std::unordered_map<const uint32_t*,VkShaderModule> modules;
    std::unordered_map<HostKey,HostFrame,HostKeyHash> frames;
    HostTimer timer;
    uint32_t timestampBits=0;float timestampPeriod=0;   // set by CreateDevice: the smallest valid bits of the queue families the client asked for
} host;
std::mutex hostLock;

uint32_t deviceLocalType(Device* dev,uint32_t bits){
    for(uint32_t i=0;i<dev->memory.memoryTypeCount;++i)
        if((bits&(1u<<i))&&(dev->memory.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))return i;
    return ~0u;
}

// The shared objects. Under hostLock.
bool hostInit(Device* dev){
    auto& s=host;
    if(s.tried)return s.ok;
    s.tried=true;
    VkDevice h=dev->handle;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter=sc.minFilter=VK_FILTER_NEAREST;sc.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sc.maxLod=0.f;
    VkSamplerCreateInfo lc=sc;lc.magFilter=lc.minFilter=VK_FILTER_LINEAR;
    VkDescriptorSetLayoutBinding bindings[HostTextures+1];
    for(uint32_t i=0;i<HostTextures;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    bindings[HostTextures]={RegsBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=HostTextures+1;dl.pBindings=bindings;
    constexpr uint32_t MaxSets=256;
    VkDescriptorPoolSize sizes[2]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,MaxSets*HostTextures},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,MaxSets}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pc.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;pc.maxSets=MaxSets;pc.poolSizeCount=2;pc.pPoolSizes=sizes;
    if(dev->CreateSampler(h,&sc,nullptr,&s.nearest)!=VK_SUCCESS||dev->CreateSampler(h,&lc,nullptr,&s.linear)!=VK_SUCCESS||
       dev->CreateDescriptorSetLayout(h,&dl,nullptr,&s.setLayout)!=VK_SUCCESS||dev->CreateDescriptorPool(h,&pc,nullptr,&s.pool)!=VK_SUCCESS){
        logf("EFFECTHOST descriptor objects failed");return false;}
    VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&s.setLayout;
    if(dev->CreatePipelineLayout(h,&plc,nullptr,&s.layout)!=VK_SUCCESS){logf("EFFECTHOST pipeline layout failed");return false;}
    VkShaderModuleCreateInfo vm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};vm.codeSize=sizeof effect_vert_spv;vm.pCode=effect_vert_spv;
    if(dev->CreateShaderModule(h,&vm,nullptr,&s.vertex)!=VK_SUCCESS){logf("EFFECTHOST vertex module failed");return false;}
    // Regs: device-local, written in the command buffer (vkCmdUpdateBuffer) before each pass, so no frame
    // in flight ever sees another frame's rows.
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=RegsBytes;
    bc.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkMemoryRequirements req{};
    if(dev->CreateBuffer(h,&bc,nullptr,&s.regs)!=VK_SUCCESS){logf("EFFECTHOST regs buffer failed");return false;}
    dev->GetBufferMemoryRequirements(h,s.regs,&req);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;mi.memoryTypeIndex=deviceLocalType(dev,req.memoryTypeBits);
    if(mi.memoryTypeIndex==~0u||dev->AllocateMemory(h,&mi,nullptr,&s.regsMemory)!=VK_SUCCESS||dev->BindBufferMemory(h,s.regs,s.regsMemory,0)!=VK_SUCCESS){
        logf("EFFECTHOST regs memory failed");return false;}
    if(s.timestampBits&&s.timestampPeriod>0.f){
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qc.queryType=VK_QUERY_TYPE_TIMESTAMP;qc.queryCount=HostTimer::Slots*HostTimer::Stages*2;
        if(dev->CreateQueryPool(h,&qc,nullptr,&s.timer.pool)!=VK_SUCCESS)s.timer.pool=VK_NULL_HANDLE;
        s.timer.msPerTick=double(s.timestampPeriod)*1e-6;
        s.timer.mask=s.timestampBits>=64?~0ull:((1ull<<s.timestampBits)-1);
    }
    logf("EFFECTHOST ready: regs %llu bytes at binding %u, %u samplers, timestamps %s",(unsigned long long)RegsBytes,RegsBinding,HostTextures,
         s.timer.pool?"on":"off (the queue has no timestamps)");
    s.ok=true;
    return true;
}

// A single-attachment colour pass. Under hostLock.
VkRenderPass hostRenderPass(Device* dev,VkFormat format,VkAttachmentLoadOp load,VkImageLayout initial,VkImageLayout final){
    for(const auto& p:host.passes)if(p.format==format&&p.load==load&&p.initial==initial&&p.final==final)return p.pass;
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
    if(dev->CreateRenderPass(dev->handle,&rc,nullptr,&out)!=VK_SUCCESS)out=VK_NULL_HANDLE;
    host.passes.push_back({format,load,initial,final,out});
    return out;
}

// Under hostLock.
VkPipeline hostPipeline(Device* dev,const HostPass& p,VkRenderPass pass){
    for(const auto& e:host.pipelines)
        if(e.code==p.code&&e.pass==pass&&!std::memcmp(&e.blend,&p.blend,sizeof p.blend))return e.pipeline;
    VkShaderModule& fs=host.modules[p.code];
    if(!fs){
        VkShaderModuleCreateInfo fm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};fm.codeSize=p.bytes;fm.pCode=p.code;
        if(dev->CreateShaderModule(dev->handle,&fm,nullptr,&fs)!=VK_SUCCESS){fs=VK_NULL_HANDLE;logf("EFFECTHOST %s: shader module failed",p.name);return VK_NULL_HANDLE;}
    }
    VkPipelineShaderStageCreateInfo stages[2]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,host.vertex,"main",nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main",nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1.f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cbs.attachmentCount=1;cbs.pAttachments=&p.blend;
    VkDynamicState dyn[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};ds.dynamicStateCount=2;ds.pDynamicStates=dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
    gp.pMultisampleState=&ms;gp.pColorBlendState=&cbs;gp.pDynamicState=&ds;gp.layout=host.layout;gp.renderPass=pass;gp.subpass=0;
    VkPipeline out=VK_NULL_HANDLE;
    const VkResult r=dev->CreateGraphicsPipelines(dev->handle,VK_NULL_HANDLE,1,&gp,nullptr,&out);
    if(r!=VK_SUCCESS){logf("EFFECTHOST %s: pipeline failed r=%d",p.name,int(r));out=VK_NULL_HANDLE;}
    host.pipelines.push_back({p.code,pass,p.blend,out});
    return out;
}

bool hostImage(Device* dev,uint32_t w,uint32_t h,VkFormat format,HostTarget& t){
    t.w=w;t.h=h;t.format=format;
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType=VK_IMAGE_TYPE_2D;ic.format=format;ic.extent={w,h,1};ic.mipLevels=1;ic.arrayLayers=1;
    ic.samples=VK_SAMPLE_COUNT_1_BIT;ic.tiling=VK_IMAGE_TILING_OPTIMAL;
    ic.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;ic.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    if(dev->CreateImage(dev->handle,&ic,nullptr,&t.image)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};dev->GetImageMemoryRequirements(dev->handle,t.image,&req);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;mi.memoryTypeIndex=deviceLocalType(dev,req.memoryTypeBits);
    if(mi.memoryTypeIndex==~0u||dev->AllocateMemory(dev->handle,&mi,nullptr,&t.memory)!=VK_SUCCESS||
       dev->BindImageMemory(dev->handle,t.image,t.memory,0)!=VK_SUCCESS)return false;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image=t.image;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=format;vc.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    return dev->CreateImageView(dev->handle,&vc,nullptr,&t.view)==VK_SUCCESS;
}
void hostFreeImage(Device* dev,HostTarget& t){
    if(t.view)dev->DestroyImageView(dev->handle,t.view,nullptr);
    if(t.image)dev->DestroyImage(dev->handle,t.image,nullptr);
    if(t.memory)dev->FreeMemory(dev->handle,t.memory,nullptr);
    t=HostTarget{};
}

// The world pass's attachments; false when they are not a single-sample colour + depth pair the host knows.
bool hostWorld(const OpenPass& pass,HostWorld& out){
    std::lock_guard<std::mutex> g(objectLock);
    auto si=passShapes.find(pass.rp);auto fi=framebuffers.find(pass.fb);
    if(si==passShapes.end()||fi==framebuffers.end()||si->second.colors.empty()||si->second.depth<0)return false;
    const PassShape& shape=si->second;const FramebufferInfo& fb=fi->second;
    const uint32_t c=shape.colors[0].attachment,z=uint32_t(shape.depth);
    if(c>=fb.views.size()||z>=fb.views.size()||c>=shape.attachments.size()||z>=shape.attachments.size())return false;
    auto cv=views.find(fb.views[c]);auto zv=views.find(fb.views[z]);
    if(cv==views.end()||zv==views.end())return false;
    const auto& colorDesc=shape.attachments[c];const auto& depthDesc=shape.attachments[z];
    if(colorDesc.samples!=VK_SAMPLE_COUNT_1_BIT||depthDesc.samples!=VK_SAMPLE_COUNT_1_BIT)return false;
    out.key={fb.views[c],fb.views[z],zv->second.image,fb.width,fb.height};
    out.colorImage=cv->second.image;out.colorFormat=colorDesc.format;out.depthFormat=zv->second.format;
    out.colorLayout=colorDesc.finalLayout;out.depthLayout=depthDesc.finalLayout;out.area=pass.area;
    return true;
}

// The frame over one world framebuffer, made on first use. Under hostLock; null when it cannot be made.
HostFrame* hostFrame(Device* dev,const HostWorld& world){
    if(!hostInit(dev))return nullptr;
    auto f=host.frames.find(world.key);
    if(f!=host.frames.end())return f->second.ok?&f->second:nullptr;
    HostFrame& r=host.frames[world.key];
    r.world=world;
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image=world.key.depthImage;vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.format=world.depthFormat;vc.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
    r.ok=dev->CreateImageView(dev->handle,&vc,nullptr,&r.depth)==VK_SUCCESS;
    logf("EFFECTHOST frame over colour view %llx depth image %llx %ux%u colour format=%d layout=%d depth format=%d layout=%d: ok=%d",
         hid(world.key.color),hid(world.key.depthImage),world.key.w,world.key.h,int(world.colorFormat),int(world.colorLayout),
         int(world.depthFormat),int(world.depthLayout),int(r.ok));
    return r.ok?&r:nullptr;
}

// A named target of the frame, made on first use (name: a string literal, compared by content). Under hostLock.
const HostTarget* hostTarget(Device* dev,HostFrame& f,const char* name,uint32_t w,uint32_t h,VkFormat format){
    for(auto& t:f.targets)if(!strcmp(t.first,name))return t.second.view&&t.second.w==w&&t.second.h==h&&t.second.format==format?&t.second:nullptr;
    f.targets.emplace_back(name,HostTarget{});
    HostTarget& t=f.targets.back().second;
    if(!hostImage(dev,w,h,format,t)){logf("EFFECTHOST target %s %ux%u format=%d failed",name,w,h,int(format));hostFreeImage(dev,t);return nullptr;}
    return &t;
}

// A framebuffer of the frame over views, made on first use. Under hostLock.
VkFramebuffer hostFramebuffer(Device* dev,HostFrame& f,VkRenderPass pass,std::initializer_list<VkImageView> views,uint32_t w,uint32_t h){
    for(const auto& e:f.framebuffers)if(e.pass==pass&&e.views.size()==views.size()&&std::equal(views.begin(),views.end(),e.views.begin()))return e.fb;
    VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fc.renderPass=pass;fc.attachmentCount=uint32_t(views.size());fc.pAttachments=views.begin();fc.width=w;fc.height=h;fc.layers=1;
    VkFramebuffer out=VK_NULL_HANDLE;
    if(dev->CreateFramebuffer(dev->handle,&fc,nullptr,&out)!=VK_SUCCESS)out=VK_NULL_HANDLE;
    f.framebuffers.push_back({pass,std::vector<VkImageView>(views),out});
    return out;
}

// A descriptor set of the frame with these textures and the Regs buffer, made on first use. Under hostLock.
VkDescriptorSet hostSet(Device* dev,HostFrame& f,const HostTexture (&t)[HostTextures]){
    for(const auto& e:f.sets)if(std::equal(t,t+HostTextures,e.t))return e.set;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};ai.descriptorPool=host.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&host.setLayout;
    VkDescriptorSet set=VK_NULL_HANDLE;
    if(dev->AllocateDescriptorSets(dev->handle,&ai,&set)!=VK_SUCCESS){logf("EFFECTHOST descriptor set failed (pool full?)");return VK_NULL_HANDLE;}
    VkDescriptorImageInfo ii[HostTextures];VkWriteDescriptorSet w[HostTextures+1];uint32_t n=0;
    for(uint32_t i=0;i<HostTextures;++i){
        if(!t[i].view)continue;   // a binding the shader does not use may stay unwritten
        ii[n]={t[i].linear?host.linear:host.nearest,t[i].view,t[i].layout};
        w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[n].dstSet=set;w[n].dstBinding=i;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w[n].pImageInfo=&ii[n];
        ++n;
    }
    const VkDescriptorBufferInfo regs{host.regs,0,RegsBytes};
    w[n]=VkWriteDescriptorSet{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstSet=set;w[n].dstBinding=RegsBinding;w[n].descriptorCount=1;w[n].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;w[n].pBufferInfo=&regs;
    dev->UpdateDescriptorSets(dev->handle,n+1,w,0,nullptr);
    f.sets.push_back({});
    std::copy(t,t+HostTextures,f.sets.back().t);f.sets.back().set=set;
    return set;
}

// ---- timing ----
void hostHarvest(Device* dev,unsigned slot){
    auto& t=host.timer;
    if(!t.pool||!t.written[slot]||!t.used[slot])return;
    uint64_t q[HostTimer::Stages*2][2]={};
    const VkResult r=dev->GetQueryPoolResults(dev->handle,t.pool,slot*HostTimer::Stages*2,t.used[slot]*2,sizeof q,q,sizeof q[0],
                                              VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if(r!=VK_SUCCESS&&r!=VK_NOT_READY)return;
    for(unsigned i=0;i<t.used[slot];++i){
        if(!q[2*i][1]||!q[2*i+1][1])continue;
        const double ms=double((q[2*i+1][0]-q[2*i][0])&t.mask)*t.msPerTick;
        const char* name=t.names[slot][i];
        auto e=std::find_if(t.totals.begin(),t.totals.end(),[&](const HostTimer::Total& x){return !strcmp(x.name,name);});
        if(e==t.totals.end())t.totals.push_back({name,ms,1});else{e->ms+=ms;++e->n;}
    }
    t.used[slot]=0;t.written[slot]=false;
}
void hostLogTiming(const char* when){
    auto& t=host.timer;
    if(t.totals.empty())return;
    std::string line;char item[96];
    for(const auto& e:t.totals){snprintf(item,sizeof item,"%s%s %.3f",line.empty()?"":", ",e.name,e.ms/double(e.n));line+=item;}
    logf("EFFECTS gpu ms per pass (%s, %llu world passes): %s",when,t.frames,line.c_str());
    t.totals.clear();t.frames=0;
}
// Starts a world pass's passes: reads the slot's last results and resets its queries. Under hostLock.
void hostBeginFrame(Device* dev,VkCommandBuffer cb){
    auto& t=host.timer;
    t.open=false;
    if(!t.pool)return;
    t.slot=(t.slot+1)%HostTimer::Slots;
    hostHarvest(dev,t.slot);
    dev->CmdResetQueryPool(cb,t.pool,t.slot*HostTimer::Stages*2,HostTimer::Stages*2);
    t.used[t.slot]=0;t.written[t.slot]=true;t.open=true;
    if(++t.frames>=HostTimer::LogFrames)hostLogTiming("periodic");
}
// Returns the stage's query index, or -1 when timing is off or the slot is full. Under hostLock.
int hostStageBegin(Device* dev,VkCommandBuffer cb,const char* name){
    auto& t=host.timer;
    if(!t.open||t.used[t.slot]>=HostTimer::Stages)return -1;
    const unsigned i=t.used[t.slot]++;
    t.names[t.slot][i]=name;
    const uint32_t q=(t.slot*HostTimer::Stages+i)*2;
    dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,t.pool,q);
    return int(q);
}
void hostStageEnd(Device* dev,VkCommandBuffer cb,int q){
    if(q>=0)dev->CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,host.timer.pool,uint32_t(q)+1);
}
// Times work the host does not draw itself (the mask replay).
struct HostStage {
    Device* dev;VkCommandBuffer cb;int q;
    HostStage(Device* d,VkCommandBuffer c,const char* name):dev(d),cb(c){std::lock_guard<std::mutex> g(hostLock);q=hostStageBegin(d,c,name);}
    ~HostStage(){hostStageEnd(dev,cb,q);}
};
// At device destruction (the client has waited for the GPU): the last results and the totals.
void hostDeviceGone(Device* dev){
    std::lock_guard<std::mutex> g(hostLock);
    for(unsigned s=0;s<HostTimer::Slots;++s)hostHarvest(dev,s);
    hostLogTiming("device destroyed");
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
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        b.oldLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;b.newLayout=w.depthLayout;
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|tests,tests,0,0,nullptr,0,nullptr,1,&b);
    }
}

// Records one pass. Outside a render pass; false (nothing recorded) when an object cannot be made.
bool hostDraw(Device* dev,VkCommandBuffer cb,HostFrame& f,const HostPass& p){
    const HostWorld& w=f.world;
    const bool world=!p.target;
    const uint32_t tw=world?w.key.w:p.target->w,th=world?w.key.h:p.target->h;
    VkRenderPass rp;VkFramebuffer fb;VkPipeline pipe;VkDescriptorSet set;int q;
    {
        std::lock_guard<std::mutex> g(hostLock);
        rp=world?hostRenderPass(dev,w.colorFormat,VK_ATTACHMENT_LOAD_OP_LOAD,w.colorLayout,w.colorLayout)
                :hostRenderPass(dev,p.target->format,VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        fb=rp?hostFramebuffer(dev,f,rp,{world?w.key.color:p.target->view},tw,th):VK_NULL_HANDLE;
        pipe=fb?hostPipeline(dev,p,rp):VK_NULL_HANDLE;
        set=pipe?hostSet(dev,f,p.textures):VK_NULL_HANDLE;
        if(!set)return false;
        q=hostStageBegin(dev,cb,p.name);
    }
    if(p.rows&&p.rowCount){
        // Earlier passes' reads finish before the rows change; the new rows are visible to this pass.
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_UNIFORM_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT};
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&before,0,nullptr,0,nullptr);
        dev->CmdUpdateBuffer(cb,host.regs,0,VkDeviceSize(std::min(p.rowCount,NorthlightEffectRegisters::Rows))*16,p.rows);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_UNIFORM_READ_BIT};
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,1,&after,0,nullptr,0,nullptr);
    }
    VkRect2D view=p.viewport;
    if(!view.extent.width||!view.extent.height)view={{0,0},{tw,th}};
    VkRect2D scissor=view;
    if(world){   // clip to the world pass's area
        const int32_t x0=std::max(view.offset.x,w.area.offset.x),y0=std::max(view.offset.y,w.area.offset.y);
        const int32_t x1=std::min(view.offset.x+int32_t(view.extent.width),w.area.offset.x+int32_t(w.area.extent.width));
        const int32_t y1=std::min(view.offset.y+int32_t(view.extent.height),w.area.offset.y+int32_t(w.area.extent.height));
        scissor={{x0,y0},{uint32_t(std::max(0,x1-x0)),uint32_t(std::max(0,y1-y0))}};
    }
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass=rp;bi.framebuffer=fb;bi.renderArea=world?w.area:VkRect2D{{0,0},{tw,th}};
    dev->CmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,host.layout,0,1,&set,0,nullptr);
    const VkViewport viewport{float(view.offset.x),float(view.offset.y),float(view.extent.width),float(view.extent.height),0.f,1.f};
    dev->CmdSetViewport(cb,0,1,&viewport);
    dev->CmdSetScissor(cb,0,1,&scissor);
    dev->CmdDraw(cb,3,1,0,0);
    dev->CmdEndRenderPass(cb);
    hostStageEnd(dev,cb,q);
    return true;
}

// Copies the world colour into the frame's "scene" target (the world colour's format and size) for passes
// that read the scene while they write the world colour. Null when it cannot.
const HostTarget* hostSceneCopy(Device* dev,VkCommandBuffer cb,HostFrame& f){
    const HostWorld& w=f.world;
    const HostTarget* scene;
    {std::lock_guard<std::mutex> g(hostLock);scene=hostTarget(dev,f,"scene",w.key.w,w.key.h,w.colorFormat);}
    if(!scene)return nullptr;
    const bool move=w.colorLayout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL&&w.colorLayout!=VK_IMAGE_LAYOUT_GENERAL;
    const VkImageLayout readLayout=move?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:w.colorLayout;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=w.colorImage;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;b.oldLayout=w.colorLayout;b.newLayout=readLayout;
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&b);
    HostPass p;
    p.name="scene copy";p.code=effect_copy_frag_spv;p.bytes=sizeof effect_copy_frag_spv;p.target=scene;
    p.textures[0]={w.key.color,false,readLayout};
    const bool ok=hostDraw(dev,cb,f,p);
    b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b.oldLayout=readLayout;b.newLayout=w.colorLayout;
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,1,&b);
    return ok?scene:nullptr;
}

// ---- freeing ----
void hostFreeFrame(Device* dev,HostFrame& f){
    std::vector<VkDescriptorSet> sets;
    for(const auto& s:f.sets)if(s.set)sets.push_back(s.set);
    if(!sets.empty())dev->FreeDescriptorSets(dev->handle,host.pool,uint32_t(sets.size()),sets.data());
    for(const auto& e:f.framebuffers)if(e.fb)dev->DestroyFramebuffer(dev->handle,e.fb,nullptr);
    for(auto& t:f.targets)hostFreeImage(dev,t.second);
    if(f.depth)dev->DestroyImageView(dev->handle,f.depth,nullptr);
    f=HostFrame{};
}
// Frees the frames made over an app view or image (pass either); returns how many.
unsigned hostForget(Device* dev,VkImageView view,VkImage image){
    std::lock_guard<std::mutex> g(hostLock);
    unsigned freed=0;
    for(auto i=host.frames.begin();i!=host.frames.end();){
        const HostKey& k=i->first;
        if((view&&(k.color==view||k.depth==view))||(image&&k.depthImage==image)){hostFreeFrame(dev,i->second);i=host.frames.erase(i);++freed;}
        else ++i;
    }
    return freed;
}

// CreateDevice: the smallest timestamp width of the client's queue families (0: no timing) and the tick length.
void hostTimestamps(uint32_t bits,float period){
    std::lock_guard<std::mutex> g(hostLock);
    host.timestampBits=bits;host.timestampPeriod=period;
}

// The frame over a world pass, with its timing started; null when the host cannot run passes on it.
HostFrame* hostOpen(Device* dev,VkCommandBuffer cb,const OpenPass& pass){
    HostWorld world;
    if(!hostWorld(pass,world))return nullptr;
    std::lock_guard<std::mutex> g(hostLock);
    HostFrame* f=hostFrame(dev,world);
    if(f)hostBeginFrame(dev,cb);
    return f;
}
