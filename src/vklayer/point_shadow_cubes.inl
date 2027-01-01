// D3D9's point-shadow cubes (src/world/world_point_rendering.inl, src/shadows/point_shadow_face_pass.h), step 13 of the lights-gi plan.
// Each selected light owns one slot of a 6*slots layer R32F image (256x256 faces, CUBE_COMPATIBLE) plus a cube view of its six layers. A face is
// drawn with D3D9's caster shaders (LocalShadowArenaVS = LocalShadowVS over the static caster mirror, LocalShadowPS), the face matrix of
// point_shadow_clip.h and a shared 256x256 depth image; faces are cleared to 1 first, as D3D9 does. The LocalLighting* passes then subtract
// the occluded part of every shadowed light from the local-lighting buffer. Refresh timing comes from point_shadow_schedule.h (step 12).
// A refresh draws only the faces that do not hold their scenery already (lamp_kept_faces.h).
// Actors are merged into the refreshed faces afterwards (lamp_actor_shadow.inl).
// Static alpha-tested casters share the directional pass's packed coverage planes.

constexpr VkDeviceSize PointCubeRecord=512,PointCubePixel=256;   // per face: the face matrix at +0, LocalMaterial/LocalSphere at +PointCubePixel

// Only the cube's own objects. The host owns shader modules and the static
// mirror layout. No commands can refer to an incomplete allocation.
void pointCubesFree(Device* dev){
    nlvk::PointCubeResources& c=dev->pointCubes;
    const VkDevice vk=dev->handle;
    if(c.pipeline)dev->DestroyPipeline(vk,c.pipeline,nullptr);
    if(c.layout)dev->DestroyPipelineLayout(vk,c.layout,nullptr);
    if(c.pool)dev->DestroyDescriptorPool(vk,c.pool,nullptr);
    if(c.setLayout)dev->DestroyDescriptorSetLayout(vk,c.setLayout,nullptr);
    if(c.sampler)dev->DestroySampler(vk,c.sampler,nullptr);
    for(auto framebuffer:c.framebuffers)if(framebuffer)dev->DestroyFramebuffer(vk,framebuffer,nullptr);
    if(c.pass)dev->DestroyRenderPass(vk,c.pass,nullptr);
    for(auto view:c.faceViews)if(view)dev->DestroyImageView(vk,view,nullptr);
    for(auto view:c.cubeViews)if(view)dev->DestroyImageView(vk,view,nullptr);
    if(c.depthView)dev->DestroyImageView(vk,c.depthView,nullptr);
    if(c.alphaView)dev->DestroyImageView(vk,c.alphaView,nullptr);
    if(c.alphaUploaded)dev->DestroyEvent(vk,c.alphaUploaded,nullptr);
    if(c.constants)dev->DestroyBuffer(vk,c.constants,nullptr);
    for(auto image:{c.colour,c.depth,c.alpha})if(image)dev->DestroyImage(vk,image,nullptr);
    for(auto memory:{c.colourMemory,c.depthMemory,c.alphaMemory,c.constantsMemory})if(memory)dev->FreeMemory(vk,memory,nullptr);
    c={};
    dev->pointCubes.geometry.reset();
}

bool pointCubesCreate(Device* dev,unsigned slots,HostCreate& make){
    using nlvk::PointShadowCubes;
    auto& c=dev->pointCubes;
    const VkDevice device=dev->handle;
    auto image=[&](VkImage& handle,VkDeviceMemory& memory,VkFormat format,uint32_t size,uint32_t layers,VkImageCreateFlags flags,VkImageUsageFlags usage){
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.flags=flags;ic.imageType=VK_IMAGE_TYPE_2D;ic.format=format;ic.extent={size,size,1};ic.mipLevels=1;ic.arrayLayers=layers;
        ic.samples=VK_SAMPLE_COUNT_1_BIT;ic.tiling=VK_IMAGE_TILING_OPTIMAL;ic.usage=usage;ic.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        if(!make(dev->CreateImage,ic,handle))return false;
        VkMemoryRequirements req{};dev->GetImageMemoryRequirements(device,handle,&req);
        VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits);
        if(mi.memoryTypeIndex==~0u)return make.check(VK_ERROR_FEATURE_NOT_PRESENT);
        return make(dev->AllocateMemory,mi,memory)&&make.check(dev->BindImageMemory(device,handle,memory,0));
    };
    auto view=[&](VkImageView& out,VkImage handle,VkImageViewType type,VkFormat format,VkImageAspectFlags aspect,uint32_t layer,uint32_t layers){
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.image=handle;vc.viewType=type;vc.format=format;vc.subresourceRange={aspect,0,1,layer,layers};
        return make(dev->CreateImageView,vc,out);
    };
    constexpr auto Colour=VK_FORMAT_R32_SFLOAT;
    if(!image(c.colour,c.colourMemory,Colour,PointShadowCubes::Size,slots*PointShadowCubes::Faces,VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT,
              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT))return false;
    for(unsigned slot=0;slot<slots;++slot){
        if(!view(c.cubeViews[slot],c.colour,VK_IMAGE_VIEW_TYPE_CUBE,Colour,VK_IMAGE_ASPECT_COLOR_BIT,slot*PointShadowCubes::Faces,PointShadowCubes::Faces))return false;
        for(unsigned face=0;face<PointShadowCubes::Faces;++face)
            if(!view(c.faceViews[slot*PointShadowCubes::Faces+face],c.colour,VK_IMAGE_VIEW_TYPE_2D,Colour,VK_IMAGE_ASPECT_COLOR_BIT,
                     slot*PointShadowCubes::Faces+face,1))return false;
    }
    if(!image(c.depth,c.depthMemory,VK_FORMAT_D32_SFLOAT,PointShadowCubes::Size,1,0,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)||
       !view(c.depthView,c.depth,VK_IMAGE_VIEW_TYPE_2D,VK_FORMAT_D32_SFLOAT,VK_IMAGE_ASPECT_DEPTH_BIT,0,1))return false;
    // Keep LocalAlpha (s0) valid for the shared D3D9 shader. The arena wrapper
    // handles cutouts before LocalShadowPS, so its legacy sampler stays inactive.
    if(!image(c.alpha,c.alphaMemory,VK_FORMAT_R8_UNORM,1,1,0,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT)||
       !view(c.alphaView,c.alpha,VK_IMAGE_VIEW_TYPE_2D,VK_FORMAT_R8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT,0,1))return false;
    VkEventCreateInfo ev{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    if(!make(dev->CreateEvent,ev,c.alphaUploaded))return false;

    // One subpass: the face (cleared to 1, left readable) and the shared depth (cleared, discarded).
    const VkAttachmentDescription attachments[2]={
        {0,Colour,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {0,VK_FORMAT_D32_SFLOAT,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_ATTACHMENT_LOAD_OP_DONT_CARE,
         VK_ATTACHMENT_STORE_OP_DONT_CARE,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    const VkAttachmentReference colourRef{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},depthRef{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;
    subpass.pColorAttachments=&colourRef;subpass.pDepthStencilAttachment=&depthRef;
    const VkPipelineStageFlags tests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags work=tests|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkAccessFlags writes=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,work|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,work|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
         writes|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,writes|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_UNIFORM_READ_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,work,work|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,writes,
         writes|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT,0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=2;rc.pAttachments=attachments;rc.subpassCount=1;rc.pSubpasses=&subpass;rc.dependencyCount=2;rc.pDependencies=deps;
    if(!make(dev->CreateRenderPass,rc,c.pass))return false;
    for(unsigned i=0;i<slots*PointShadowCubes::Faces;++i){
        const VkImageView views[2]={c.faceViews[i],c.depthView};
        VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fc.renderPass=c.pass;fc.attachmentCount=2;fc.pAttachments=views;fc.width=fc.height=PointShadowCubes::Size;fc.layers=1;
        if(!make(dev->CreateFramebuffer,fc,c.framebuffers[i]))return false;
    }

    // Set 0: LocalAlpha (s0), the caster pixel constants (binding 16) and the face matrix (vertex binding 18), the last two dynamic.
    const VkDescriptorSetLayoutBinding bindings[3]={
        {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
        {RegsBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
        {nlvk::kCasterVertexBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1,VK_SHADER_STAGE_VERTEX_BIT,nullptr}};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=3;dl.pBindings=bindings;
    const VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,2}};
    VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pc.maxSets=1;pc.poolSizeCount=2;pc.pPoolSizes=sizes;
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sc.magFilter=sc.minFilter=VK_FILTER_NEAREST;sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if(!make(dev->CreateDescriptorSetLayout,dl,c.setLayout)||!make(dev->CreateDescriptorPool,pc,c.pool)||
       !make(dev->CreateSampler,sc,c.sampler))return false;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};ai.descriptorPool=c.pool;ai.descriptorSetCount=1;ai.pSetLayouts=&c.setLayout;
    if(!make.check(dev->AllocateDescriptorSets(device,&ai,&c.set)))return false;

    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bc.size=VkDeviceSize(slots)*PointShadowCubes::Faces*PointCubeRecord;bc.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if(!make(dev->CreateBuffer,bc,c.constants))return false;
    VkMemoryRequirements req{};dev->GetBufferMemoryRequirements(device,c.constants,&req);
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};mi.allocationSize=req.size;mi.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits);
    if(mi.memoryTypeIndex==~0u)return make.check(VK_ERROR_FEATURE_NOT_PRESENT);
    if(!make(dev->AllocateMemory,mi,c.constantsMemory)||
       !make.check(dev->BindBufferMemory(device,c.constants,c.constantsMemory,0)))return false;
    const VkDescriptorImageInfo alpha{c.sampler,c.alphaView,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo buffer{c.constants,0,64};
    VkWriteDescriptorSet writes2[3]{};
    for(auto& w:writes2){w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=c.set;w.descriptorCount=1;}
    writes2[0].dstBinding=0;writes2[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes2[0].pImageInfo=&alpha;
    writes2[1].dstBinding=RegsBinding;writes2[1].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;writes2[1].pBufferInfo=&buffer;
    writes2[2].dstBinding=nlvk::kCasterVertexBinding;writes2[2].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;writes2[2].pBufferInfo=&buffer;
    dev->UpdateDescriptorSets(device,3,writes2,0,nullptr);

    // Set 1 is the static mirror's caster arena (storage buffer), as in the Native atlas pass.
    if(!staticMirrorLayout(dev,make))return false;
    const VkDescriptorSetLayout layouts[]={c.setLayout,dev->host.staticMirror.setLayout};
    VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=2;plc.pSetLayouts=layouts;
    if(!make(dev->CreatePipelineLayout,plc,c.layout))return false;

    auto module=[&](const nlvk::WorldLightingShader& shader){
        return hostShaderModule(dev,shader.code,shader.bytes,"point shadow",&make.result);
    };
    const VkShaderModule vs=module(nlvk::localShadowArenaVS());
    if(!vs)return false;
    const VkShaderModule fs=module(nlvk::localShadowPS());
    if(!fs)return false;
    const VkPipelineShaderStageCreateInfo stages[2]={
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main",nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main",nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1.f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable=ds.depthWriteEnable=VK_TRUE;ds.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState blend{};blend.colorWriteMask=0xf;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};cb.attachmentCount=1;cb.pAttachments=&blend;
    const VkDynamicState dynamic[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dy.dynamicStateCount=2;dy.pDynamicStates=dynamic;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
    gp.pMultisampleState=&ms;gp.pDepthStencilState=&ds;gp.pColorBlendState=&cb;gp.pDynamicState=&dy;gp.layout=c.layout;gp.renderPass=c.pass;
    VkPipeline pipeline{};
    if(!make.check(dev->createNorthlightPipeline(gp,&pipeline)))return false;
    if(!pipeline)return make.check(VK_ERROR_INITIALIZATION_FAILED);
    c.pipeline=pipeline;

    c.slots=slots;
    return true;
}

// Under hostLock. Unsupported formats are permanent. Back off after failed
// allocations so a memory shortage cannot rebuild hundreds of views per frame.
bool pointCubesEnsure(Device* dev,unsigned slots){
    auto& c=dev->pointCubes;
    if(c.slots)return true;
    if(c.unsupported||!slots||slots>nlvk::PointShadowCubes::MaxSlots)return false;
    if(!dev->staticSunFormat||!dev->depth32Format){
        c.unsupported=true;
        logf("POINTSHADOW unavailable: unsupported colour or depth format");
        return false;
    }
    if(c.retry.waiting(GetTickCount64())||!hostInit(dev))return false;
    HostCreate make{dev->handle};
    try{
        if(pointCubesCreate(dev,slots,make)){
            c.geometry=std::make_shared<nlvk::PointCasterGeometry>();
        }
    }catch(const std::bad_alloc&){make.result=VK_ERROR_OUT_OF_HOST_MEMORY;}
    if(c.geometry){
        c.retry={};
        logf("POINTSHADOW cubes ready slots=%u size=%u",slots,nlvk::PointShadowCubes::Size);
        return true;
    }
    pointCubesFree(dev);
    c.unsupported=!hostAllocationFailed(make.result)&&make.result!=VK_PIPELINE_COMPILE_REQUIRED&&make.result!=VK_ERROR_TOO_MANY_OBJECTS;
    if(!c.retry.delay||c.unsupported)logf("POINTSHADOW unavailable: cube creation failed (slots=%u r=%d retry=%d)",slots,int(make.result),int(!c.unsupported));
    if(!c.unsupported)c.retry.fail(GetTickCount64());
    return false;
}

struct PointCubeWork {
    unsigned slot=0,faces=0,redraw=0;   // redraw: the faces that need their scenery drawn again
    std::shared_ptr<const DeviceArena> casters;
    NorthlightLocalLights::Light light{};
    float sphere[4]{};   // LocalSphere
};
unsigned drawLampActors(Device*,VkCommandBuffer,HostFrame&,const OpenPass&,const nlvk::FrameState&,const nlvk::AoSettings&,
                        const std::vector<PointCubeWork>&,ActorCpuTimer&);

// Loads the casters of the nearest lamps in shadow distance that have none yet, on screen or not. A lamp that turns into view
// before its casters are loaded shines through walls until they are.
void loadLampCastersAhead(Device* dev,const nlvk::FrameState& state,float distance,unsigned workers){
    using Key=nlvk::CataloguePointCasters::Key;
    auto& c=dev->pointCubes;
    bool duplicate=false;   // load what a slot is loading too, as when a lamp turns into view halfway through its load
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_CASTERS_AHEAD"))duplicate=!std::strcmp(fixture,"duplicate");
#endif
    for(auto& load:c.ahead){
        Key wanted=load.pending.key;
        if(load.pending.active()){
            std::lock_guard<std::mutex> guard(hostLock);
            if(c.library.has(wanted)){   // a slot loaded this lamp first
                // Dropping an unfinished future would wait for it.
                if(!load.pending.finished())continue;
                load.pending.result={};
            }
        }
        if(!load.pending.active()){
            if(!load.pending.available())continue;
            std::lock_guard<std::mutex> guard(hostLock);
            const auto& region=dev->catalogueLamps.resident;
            if(region.map!=state.map||!c.library.roomAhead())continue;
            const NorthlightLocalLights::Light* nearest=nullptr;
            float best=0;
            for(const auto& light:region.lights){
                if(!NorthlightPointShadow::eligible(light))continue;
                float d2=0;
                for(unsigned axis=0;axis<3;++axis){const float d=light.position[axis]-state.position[axis];d2+=d*d;}
                const float reach=distance+light.attenuationEnd;
                if(d2>reach*reach||(nearest&&d2>=best))continue;
                Key key{state.map,light.sourceId,{light.position[0],light.position[1],light.position[2],light.attenuationEnd}};
                key.skipOwnModel=nlvk::lightEmitterControl().resolveSkipOwnModel(light.sourceId,key.skipUid,key.skipModelKey);
                const auto loading=[&](const nlvk::CataloguePointCasters& item){return item.pending.active()&&item.pending.key==key;};
                if(c.library.has(key)||std::any_of(c.ahead.begin(),c.ahead.end(),loading)||
                   std::find(c.aheadRejected.begin(),c.aheadRejected.end(),key)!=c.aheadRejected.end()||
                   std::any_of(c.perSlot.begin(),c.perSlot.end(),[&](const auto& slot){return (loading(slot.casters)&&!duplicate)||slot.casters.rejectedKey==key;}))continue;
                nearest=&light;best=d2;wanted=key;
            }
            if(!nearest)continue;
            load.rejectedKey={};
        }
        cataloguePointCasters(dev,load,c.library,c.geometry,wanted,workers);
        load.resident.reset();load.residentKey={};   // the library keeps it
        if(!load.pending.active()&&load.rejectedKey==wanted){
            if(c.aheadRejected.size()==256)c.aheadRejected.erase(c.aheadRejected.begin());
            c.aheadRejected.push_back(wanted);
        }
    }
}

struct PointShadowStats {
    unsigned activeSlots=0,refreshedSlots=0;
    unsigned facesDrawn=0,actorFaces=0,resolveDraws=0;
    std::array<NorthlightLocalLights::Light,nlvk::PointShadowCubes::MaxSlots> activeLights{};
};

// D3D9's per-frame point-shadow work: select slots, refresh their cubes, then subtract each shadowed light from `local`.
// `lamps` is the frame's whole selection (the direct batches already added every lamp's unshadowed light).
// Returns the number of slots whose cube was subtracted.
unsigned drawPointShadows(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                          const nlvk::SkyFrame& sky,const NorthlightLocalLightSelection::Selection& lamps,const WorldLightingFrame& lighting,const HostTarget& local,
                          ActorCpuTimer& cpuTimer,PointShadowStats* statsOut=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    using nlvk::PointShadowCubes;
    const nlvk::PacingScope shadowTime(framePacing,nlvk::FramePacing::PointShadowCpu);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The offscreen fixture has no Present or settings service.
    auto config=settings.lights;
    if(const char* inner=getenv("NORTHLIGHT_TEST_LAMP_INNER_CM"))config.attachedInner=unsigned(std::atoi(inner));
#else
    const auto& config=settings.lights;
#endif
    if(!config.pointShadows||!config.shadowLimit||!lamps.count||!lighting.normals||!lighting.baseline||!lighting.zero)return 0;
    auto& c=dev->pointCubes;
    std::unique_lock<std::mutex> recordingGuard(c.recordingLock,std::try_to_lock);
    if(!recordingGuard)return 0;
    auto* recording=temporalRecording(dev,cb,frame,state.serial);
    {
        std::lock_guard<std::mutex> guard(hostLock);
        // A reusable primary can draw a self-contained cube on a single queue.
        // It must never overwrite a different primary's provisional images.
        const auto& history=dev->host.temporal;
        if(!recording&&(!history.supported||history.multipleQueues||history.owner.load()||history.submitting.load()))return 0;
        // A light-only frame needs no cube array. Preserve catalogue
        // prefetch and let an existing pool run its normal retirement path.
        if(!c.slots&&std::none_of(lamps.sources.begin(),lamps.sources.begin()+lamps.count,NorthlightPointShadow::eligible)){
            const auto& region=dev->catalogueLamps.resident;
            if(region.map!=state.map||std::none_of(region.lights.begin(),region.lights.end(),NorthlightPointShadow::eligible))return 0;
        }
        if(!pointCubesEnsure(dev,config.shadowLimit))return 0;
        if(c.replayable)c.replayable=std::any_of(dev->host.frames.begin(),dev->host.frames.end(),
            [](const auto& entry){return entry.second.replayableLampWrites;});
    }
    // Until every reusable writer is reset, an old draw could be resubmitted
    // between any two refreshes. Neither read nor publish cached faces then.
    uint64_t uncached=0;
    const bool reuse=recording&&!c.replayable;
    c.keptFaces.begin(reuse?recording->lampRevision:uncached,[&](size_t index){
        auto& slot=c.perSlot[index];
        slot.schedule.invalidate();slot.cycle.reset();slot.heldLastTime=false;
        if(index<c.actorsDrawn.size())c.actorsDrawn[index]=false;
    });
    const uint32_t now=uint32_t(fixtureClockMs());
    const auto view=catalogueLampView(state,frame.world.key.w,frame.world.key.h);
    if(c.trackerMap!=state.map){
        c.tracker.reset();c.trackerMap=state.map;
        c.jobs.changeMap(c.perSlot,c.ahead);
        for(auto& slot:c.perSlot){slot.bound=false;slot.schedule.invalidate();slot.cycle.reset();slot.casters.resident.reset();}
        for(auto& load:c.ahead)load.resident.reset();
        c.aheadRejected.clear();
        std::lock_guard<std::mutex> guard(hostLock);
        c.library.clear();
    }else c.jobs.collect();
    const auto picks=c.tracker.update(lamps.sources.data(),lamps.count,state.position,std::min(config.shadowLimit,c.slots),now,&view,
                                      float(config.shadowDistance),nullptr,NorthlightPointShadow::HeldLimit);
    unsigned attached=0;
    for(const auto& pick:picks)if(pick.index>=0&&NorthlightPointShadow::heldEmitter(lamps.sources[pick.index]))++attached;
    using Pacing=nlvk::FramePacing;
    framePacing.count(Pacing::ShadowPasses);
    std::vector<PointCubeWork> work;
    const NorthlightShadowRefreshBudget budget(config.refreshCpuMs,std::chrono::steady_clock::duration::zero());
    for(unsigned slotIndex=0;slotIndex<c.slots;++slotIndex){
        auto& slot=c.perSlot[slotIndex];
        // Even a hidden slot can still own an old map's job when retirement filled up.
        slot.casters.pending.discardCancelled();
        const auto& pick=picks[slotIndex];
        if(pick.index<0){slot.bound=false;slot.schedule.invalidate();slot.cycle.reset();slot.casters.resident.reset();continue;}
        const auto& light=lamps.sources[pick.index];
        if(!slot.bound||slot.source!=light.sourceId){
            slot.bound=true;slot.source=light.sourceId;slot.schedule.invalidate();slot.cycle.reset();slot.heldLastTime=false;
            slot.casters.resident.reset();slot.casters.residentKey={};slot.casters.rejectedKey={};
        }
        // The static casters, cropped to this light's range around it.
        nlvk::CataloguePointCasters::Key key{state.map,light.sourceId,{light.position[0],light.position[1],light.position[2],light.attenuationEnd}};
        key.skipOwnModel=nlvk::lightEmitterControl().resolveSkipOwnModel(light.sourceId,key.skipUid,key.skipModelKey);
        const bool held=light.flags&NorthlightLocalLights::Attached;
        auto casters=cataloguePointCasters(dev,slot.casters,c.library,c.geometry,held?slot.casters.follow(key):key,config.casterWorkers);
        if(!casters&&held&&nlvk::held_crop::holds(slot.casters.residentKey,key,nlvk::held_crop::Slack))
            casters=slot.casters.resident;
        const bool ready=casters&&casters->faceCount;
        const uint64_t generation=ready?uint64_t(reinterpret_cast<uintptr_t>(casters.get())):0;
        if(!ready){framePacing.count(Pacing::SlotsWithoutCasters);slot.schedule.invalidate();c.tracker.defer(slotIndex);continue;}
        const bool sameLight=NorthlightPointShadow::sameCube(slot.schedule.light,light);
        const bool sameCasters=slot.scheduledCasters.lock()==casters;
        const float inner=NorthlightPointShadow::attachedInner(light,config.attachedInner);
        const float innerSquared=inner>0&&inner<light.attenuationEnd?inner*inner:0.f;
        // The exclusion radius can change without moving the light or
        // replacing its crop. Test it before deadlines and partial cycles.
        const bool changed=!reuse||slot.innerSquared!=innerSquared||
            !NorthlightPointShadow::matchingFaces(sameLight,sameCasters?63u:0u,63,63);
        // Only a published, complete cube of the same crop can follow a
        // small pose change. Never preserve a replayable or partial write.
        using NorthlightPointShadow::HeldUpdate;
        auto gear=HeldUpdate::Default;
        if(held&&reuse&&sameCasters&&slot.innerSquared==innerSquared&&config.facesPerFrame==PointShadowCubes::Faces)
            gear=NorthlightPointShadow::groupedHeldUpdate(slot.schedule,light,now,c.frame,slotIndex,attached,
                                                          config.refreshMs,config.refreshCpuMs);
        if(gear==HeldUpdate::Reuse){
            framePacing.count(Pacing::SlotsHeld);slot.heldLastTime=true;continue;
        }
        if(changed){
            slot.schedule.invalidate();slot.cycle.reset();slot.heldLastTime=false;
            slot.scheduledCasters=casters;slot.innerSquared=innerSquared;
            c.keptFaces.forget(slotIndex,63);
        }
        if(!slot.schedule.due(now,light,generation,0,false,config.refreshMs)){framePacing.count(Pacing::SlotsNotDue);slot.heldLastTime=false;continue;}
        if(gear==HeldUpdate::Default&&slot.schedule.usable&&slot.schedule.complete){
            NorthlightPointShadow::HoldInput input;
            input.previous=&slot.schedule;input.now=now;input.refreshMs=config.refreshMs;input.frame=c.frame;input.slot=slotIndex;
            input.previouslyHeld=slot.heldLastTime;input.lightChanged=changed;
            input.adaptiveRefresh=config.adaptiveRefresh&&config.facesPerFrame==PointShadowCubes::Faces;
            const std::array<std::array<float,4>,1> sphere={{{light.position[0],light.position[1],light.position[2],light.attenuationEnd}}};
            if(view.valid)input.screenArea=NorthlightLocalLightScissor::batchRect(view,sphere,1).area();
            input.fullArea=uint64_t(view.halfW)*view.halfH;
            if(NorthlightPointShadow::holdDecision(input,budget).hold){framePacing.count(Pacing::SlotsHeld);slot.heldLastTime=true;continue;}
        }
        slot.heldLastTime=false;
        c.keptFaces.refresh(slotIndex);
        // No cold limit here: a skipped cube leaves its lamp unshadowed, and turning the camera brings in many at once.
        const unsigned weights[6]={};
        const auto choice=NorthlightPointShadow::chooseFaces(slot.schedule,slot.cycle,config.facesPerFrame,weights,changed,casters!=nullptr,now,generation);
        framePacing.count(Pacing::FacesNotScheduled,PointShadowCubes::Faces-nlvk::lamp_actors::faceCount(choice.faces));
        PointCubeWork item{slotIndex,choice.faces,choice.faces,casters,light};
        item.sphere[0]=light.attenuationEnd*light.attenuationEnd;item.sphere[1]=1.f/PointShadowCubes::Size;
        item.sphere[2]=innerSquared;item.sphere[3]=NorthlightPointShadow::cubeDepthScale(light.attenuationEnd);
        item.redraw&=~unsigned(c.keptFaces.kept[slotIndex]);
        work.push_back(std::move(item));
        const bool finished=choice.cycling?slot.cycle.advance():true;
        if(finished)slot.schedule.commit(choice.cycling?slot.cycle.startedAt:now,light,generation);
    }
    loadLampCastersAhead(dev,state,float(config.shadowDistance),config.casterWorkers);
    ++c.frame;

    // Face passes. Constants first (CmdUpdateBuffer is not allowed inside a render pass), then one pass per face.
    unsigned facesDrawnTotal=0;
    if(!work.empty()){
        HostStage timing(dev,cb,"point shadow faces",nlvk::Family::Lights);
        ShadowStatistics stats(timing,0);
        const bool redraws=std::any_of(work.begin(),work.end(),[](const auto& item){return item.redraw!=0;});
        if(redraws&&!c.alphaResident){
            if(c.alphaUploaded&&dev->GetEventStatus(dev->handle,c.alphaUploaded)==VK_EVENT_SET)c.alphaResident=true;
            else{
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;b.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;b.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=c.alpha;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
                dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&b);
                if(c.alphaUploaded)dev->CmdSetEvent(cb,c.alphaUploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            }
        }
        unsigned faces=0;
        if(redraws){
            VkMemoryBarrier beforeUpdate{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            beforeUpdate.srcAccessMask=VK_ACCESS_UNIFORM_READ_BIT;beforeUpdate.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                    VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&beforeUpdate,0,nullptr,0,nullptr);
            for(const auto& item:work){
                const auto& light=item.light;
                const float material[4]={1.f,1.f,1.f,-1.f};   // the arena supplies coverage
                for(unsigned face=0;face<PointShadowCubes::Faces;++face){
                    if(!(item.redraw&(1u<<face)))continue;
                    float matrix[16];
                    if(!NorthlightPointShadow::faceMatrix(light.position,NorthlightPointShadow::CubeNear,light.attenuationEnd,face,matrix,PointShadowCubes::Size))continue;
                    const VkDeviceSize at=VkDeviceSize(item.slot*PointShadowCubes::Faces+face)*PointCubeRecord;
                    dev->CmdUpdateBuffer(cb,c.constants,at,64,matrix);
                    float pixel[8];std::memcpy(pixel,material,16);std::memcpy(pixel+4,item.sphere,16);
                    dev->CmdUpdateBuffer(cb,c.constants,at+PointCubePixel,32,pixel);
                }
            }
            VkMemoryBarrier uploaded{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            uploaded.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;uploaded.dstAccessMask=VK_ACCESS_UNIFORM_READ_BIT;
            dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,1,&uploaded,0,nullptr,0,nullptr);
            VkClearValue clears[2]{};clears[0].color.float32[0]=clears[0].color.float32[1]=clears[0].color.float32[2]=clears[0].color.float32[3]=1.f;
            clears[1].depthStencil={1.f,0};
            const VkViewport viewport{0,float(PointShadowCubes::Size),float(PointShadowCubes::Size),-float(PointShadowCubes::Size),0,1};   // D3D9's y-up clip space
            const VkRect2D bounds{{0,0},{PointShadowCubes::Size,PointShadowCubes::Size}};
            for(const auto& item:work){
                for(unsigned face=0;face<PointShadowCubes::Faces;++face){
                    if(!(item.redraw&(1u<<face)))continue;
                    const unsigned index=item.slot*PointShadowCubes::Faces+face;
                    const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,nullptr,c.pass,c.framebuffers[index],bounds,2,clears};
                    dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
                    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,c.pipeline);
                    dev->CmdSetViewport(cb,0,1,&viewport);dev->CmdSetScissor(cb,0,1,&bounds);
                    const VkDescriptorSet sets[2]={c.set,item.casters->set};
                    const uint32_t offsets[2]={uint32_t(VkDeviceSize(index)*PointCubeRecord+PointCubePixel),uint32_t(VkDeviceSize(index)*PointCubeRecord)};   // bindings 16, 18
                    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,c.layout,0,2,sets,2,offsets);
                    const auto& spans=item.casters->cubeOffsets;
                    const uint32_t first=spans[face],count=spans[face+1]-first;
                    if(count){dev->CmdDraw(cb,count*3,1,first*3,0);if(stats.record)++stats.record->draws;}
                    dev->CmdEndRenderPass(cb);
                    ++faces;
                }
                if(!item.redraw)continue;
                c.keptFaces.drew(item.slot,item.redraw);
                std::lock_guard<std::mutex> guard(hostLock);
                if(!recording)c.replayable=frame.replayableLampWrites=true;
                auto& pins=frame.staticMirrorPins;
                if(std::find(pins.begin(),pins.end(),item.casters)==pins.end())pins.push_back(item.casters);
            }
        }
        if(stats.record)stats.record->faces=faces;
        facesDrawnTotal=faces;
        framePacing.count(Pacing::SlotsRecorded,unsigned(work.size()));
        framePacing.count(Pacing::FacesRecorded,faces);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        logf("POINTSHADOW fixture faces drawn=%u of %zu",faces,work.size()*PointShadowCubes::Faces);
#endif
        const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
        unsigned covered=0;
        for(const auto& item:work)covered+=nlvk::lamp_actors::faceCount(item.faces);
        const int key=covered<work.size()*PointShadowCubes::Faces;   // a partial (cycling) refresh is logged once, like the first one
        const int before=c.logged.exchange(key);
        if(before<0||(NorthlightDiagnostics::enabled()&&(before!=key||(present&&present%600==0))))
            logf("POINTSHADOW refresh map=%s slots=%u faces=%u limit=%u",state.map,unsigned(work.size()),covered,config.shadowLimit);
    }
    const unsigned actorFacesTotal=!work.empty()?drawLampActors(dev,cb,frame,world,state,settings,work,cpuTimer):0u;

    // The subtract passes: one LocalLighting* per slot whose cube holds a complete draw of its light.
    const bool soft=settings.shadow.soft;
    const float gain=NorthlightLocalLightSelection::lampGains(NorthlightRegionalFog::nightFactor(state.dayFraction)).surface;
    const float sunlitCut=NorthlightLocalLightSelection::sunlitCut(nlvk::lampSunWeight(settings,sky),lighting.shadowed);
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    float rows[14][4];
    std::memcpy(rows,lighting.rows,sizeof rows);   // c0-c6: the camera rows of the lighting pass (image, projection, depth range, inverse view)
    std::fill_n(rows[7],4*7,0.f);                  // c7-c13 are this pass's own
    unsigned drawn=0;
    HostStage timing(dev,cb,"point shadow lighting",nlvk::Family::Lights);
    for(unsigned slotIndex=0;slotIndex<c.slots;++slotIndex){
        const auto& pick=picks[slotIndex];
        auto& slot=c.perSlot[slotIndex];
        if(pick.index<0||!slot.bound||!slot.schedule.usable||pick.gain<=0)continue;
        const auto& light=lamps.sources[pick.index];
        const auto& colour=lamps.color[pick.index];
        rows[2][1]=0.f;rows[2][2]=pick.gain;rows[2][3]=.025f;
        NorthlightPointShadow::receiverRows(rows,light,colour.data(),PointShadowCubes::Size);
        rows[10][0]=gain;rows[10][1]=sunlitCut;rows[10][2]=lighting.rows[20][2];rows[10][3]=0.f;
        rows[11][0]=state.lightDirection[0];rows[11][1]=state.lightDirection[1];rows[11][2]=state.lightDirection[2];
        // c13 translates the receiver ray into the published cube's frame.
        // Direct lighting and the scissor still follow the live emitter.
        for(unsigned axis=0;axis<3;++axis)rows[13][axis]=slot.schedule.light.position[axis]-light.position[axis];
        HostPass pass;
        const auto shader=soft?nlvk::localLightingPcss():nlvk::localLighting();
        pass.name="local lighting shadow";pass.code=shader.code;pass.bytes=shader.bytes;
        pass.target=&local;pass.loadTarget=true;pass.rows=rows;pass.rowCount=14;
        for(auto& texture:pass.textures)texture={lighting.zero->view};
        pass.textures[nlvk::worldlighting::localLighting::LocalDepth]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        pass.textures[nlvk::worldlighting::localLighting::LocalCube]={c.cubeViews[slotIndex]};
        pass.textures[nlvk::worldlighting::localLighting::LocalNormals]={lighting.normals->view};
        pass.textures[nlvk::worldlighting::localLighting::LocalBaseline]={lighting.baseline->view};
        // additive: the shader returns the (negative) occluded light
        pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,
                    VK_BLEND_OP_ADD,VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
        const std::array<std::array<float,4>,1> sphere={{{light.position[0],light.position[1],light.position[2],light.attenuationEnd}}};
        const auto rect=view.valid?NorthlightLocalLightScissor::batchRect(view,sphere,1):NorthlightLocalLightScissor::Rect{0,0,long(local.w),long(local.h)};
        if(!rect.area())continue;
        pass.scissor={{int32_t(rect.left),int32_t(rect.top)},{uint32_t(rect.right-rect.left),uint32_t(rect.bottom-rect.top)}};
        HostDrawState prepared;
        {
            std::lock_guard<std::mutex> guard(hostLock);
            if(!hostPrepareDraw(dev,frame,pass,prepared))continue;
        }
        hostRecordDraw(dev,cb,frame,pass,prepared);
        if(statsOut&&drawn<statsOut->activeLights.size())statsOut->activeLights[drawn]=light;
        ++drawn;
    }
    if(statsOut){
        statsOut->activeSlots=drawn;
        statsOut->refreshedSlots=unsigned(work.size());
        statsOut->facesDrawn=facesDrawnTotal;
        statsOut->actorFaces=actorFacesTotal;
        statsOut->resolveDraws=drawn;
    }
    (void)width;(void)height;
    return drawn;
}
