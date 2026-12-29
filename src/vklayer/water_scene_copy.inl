// Included after effect_host.inl. A prepared copy is valid over the app's framebuffer lifetime.
constexpr char WaterSceneColor[]="pre-water color";
constexpr char WaterSceneDepth[]="pre-water depth";
constexpr char MagmaDepthBefore[]="magma depth before";
constexpr char MagmaDepthAfter[]="magma depth after";
constexpr char MagmaColourBefore[]="magma color before";
constexpr char MagmaColourAfter[]="magma color after";

struct WaterSceneCopy {
    HostFrame* frame=nullptr;
    HostPass color,depth;
    HostDrawState colorDraw,depthDraw;
};

struct MagmaAttachmentCopy {
    HostPass pass;
    HostDrawState draw;
};

bool prepareMagmaAttachment(Device* dev,HostFrame& frame,const char* name,bool colour,MagmaAttachmentCopy& copy){
    std::lock_guard<std::mutex> guard(hostLock);
    copy.pass.name=name;
    copy.pass.code=effect_copy_frag_spv;
    copy.pass.bytes=sizeof effect_copy_frag_spv;
    const auto& world=frame.world;
    copy.pass.target=hostTarget(dev,frame,name,world.key.w,world.key.h,colour?world.colorFormat:VK_FORMAT_R32_SFLOAT);
    const auto colorLayout=world.colorLayout==VK_IMAGE_LAYOUT_GENERAL?world.colorLayout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    copy.pass.textures[0]=colour?HostTexture{world.key.color,false,colorLayout}:
        HostTexture{frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    return copy.pass.target&&hostPrepareDraw(dev,frame,copy.pass,copy.draw);
}

void snapshotMagmaAttachment(Device* dev,VkCommandBuffer cb,const HostFrame& frame,bool colour,const MagmaAttachmentCopy& copy){
    const EffectCpuScope cpu(dev);
    const HostStage stage(dev,cb,copy.pass.name,nlvk::Family::Tideglass);
    if(colour)hostColorReadBarrier(dev,cb,frame.world,copy.pass.textures[0].layout,true);
    else hostDepthBarrier(dev,cb,frame.world,true);
    hostRecordDraw(dev,cb,frame,copy.pass,copy.draw);
    if(colour)hostColorReadBarrier(dev,cb,frame.world,copy.pass.textures[0].layout,false);
    else hostDepthBarrier(dev,cb,frame.world,false);
}

// Preflight while the original render pass is still open. No commands are recorded on failure.
bool prepareWaterScene(Device* dev,VkCommandBuffer cb,const OpenPass& pass,WaterSceneCopy& copy){
    HostWorld world;
    if(!hostWorld(dev,pass,world)||!world.sampledColor||world.colorLayout==VK_IMAGE_LAYOUT_UNDEFINED||
       world.depthLayout==VK_IMAGE_LAYOUT_UNDEFINED||world.area.offset.x||world.area.offset.y||
       world.area.extent.width!=world.key.w||world.area.extent.height!=world.key.h)return false;

    // The snapshots belong to this primary recording. Other graphics queues can use the same attachments.
    world.key.owner=cb;
    std::lock_guard<std::mutex> g(hostLock);
    auto* frame=hostFrame(dev,world);
    if(!frame)return false;
    WaterSceneCopy prepared;
    prepared.frame=frame;
    prepared.color.name=WaterSceneColor;
    prepared.depth.name=WaterSceneDepth;
    prepared.color.code=prepared.depth.code=effect_copy_frag_spv;
    prepared.color.bytes=prepared.depth.bytes=sizeof effect_copy_frag_spv;
    prepared.color.target=hostTarget(dev,*frame,WaterSceneColor,world.key.w,world.key.h,world.colorFormat);
    prepared.depth.target=hostTarget(dev,*frame,WaterSceneDepth,world.key.w,world.key.h,VK_FORMAT_R32_SFLOAT);
    if(!prepared.color.target||!prepared.depth.target)return false;
    const auto colorLayout=world.colorLayout==VK_IMAGE_LAYOUT_GENERAL?world.colorLayout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    prepared.color.textures[0]={world.key.color,false,colorLayout};
    prepared.depth.textures[0]={frame->depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostPrepareDraw(dev,*frame,prepared.color,prepared.colorDraw)||!hostPrepareDraw(dev,*frame,prepared.depth,prepared.depthDraw))return false;
    copy=prepared;
    return true;
}

// Both snapshots finish shader-readable before the caller resumes the native render pass.
void snapshotWaterScene(Device* dev,VkCommandBuffer cb,const WaterSceneCopy& copy){
    const EffectCpuScope cpu(dev);
    const auto& world=copy.frame->world;
    const auto colorLayout=copy.color.textures[0].layout;
    {
        const HostStage stage(dev,cb,copy.color.name,nlvk::Family::Tideglass,true);
        constexpr auto shader=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,color=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dev->CmdPipelineBarrier(cb,shader,color,0,0,nullptr,0,nullptr,0,nullptr);
        hostColorReadBarrier(dev,cb,world,colorLayout,true);
        hostDepthBarrier(dev,cb,world,true);
        hostRecordDraw(dev,cb,*copy.frame,copy.color,copy.colorDraw);
    }
    {
        const HostStage stage(dev,cb,copy.depth.name,nlvk::Family::Tideglass);
        hostRecordDraw(dev,cb,*copy.frame,copy.depth,copy.depthDraw);
        hostDepthBarrier(dev,cb,world,false);
        hostColorReadBarrier(dev,cb,world,colorLayout,false);
    }
}

// The caller holds hostLock.
HostFrame* findWaterSceneFrame(Device* dev,const HostWorld& world,VkCommandBuffer owner){
    auto key=world.key;
    key.owner=owner;
    const auto frame=dev->host.frames.find(key);
    return frame==dev->host.frames.end()?nullptr:&frame->second;
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
// After the resumed native pass, display a retained image so the fixture can read back its texels.
bool drawWaterSceneFixture(Device* dev,VkCommandBuffer cb,const OpenPass& pass){
    const char* mode=std::getenv("NORTHLIGHT_TEST_WATER_SNAPSHOT");
    if(!mode)return false;
    const char* targetName=std::strcmp(mode,"color")==0?WaterSceneColor:std::strcmp(mode,"depth")==0?WaterSceneDepth:nullptr;
    if(!targetName)return false;

    HostWorld world;
    if(!hostWorld(dev,pass,world))return false;
    HostFrame* frame;
    HostPass copy;
    {
        std::lock_guard<std::mutex> g(hostLock);
        frame=findWaterSceneFrame(dev,world,cb);
        if(!frame)return false;
        const auto target=std::find_if(frame->targets.begin(),frame->targets.end(),[&](const auto& entry){return std::strcmp(entry.first,targetName)==0;});
        if(target==frame->targets.end()||!target->second.view)return false;
        copy.textures[0]={target->second.view};
    }
    copy.name="water snapshot fixture";
    copy.code=effect_copy_frag_spv;
    copy.bytes=sizeof effect_copy_frag_spv;
    return hostDraw(dev,cb,*frame,copy,nlvk::Family::Tideglass);
}
#endif
