#include "RegionalAppearance_frag.h"

bool stockAppearanceEnabled(){
    return gatedRegionalAppearance.load(std::memory_order_relaxed);
}

bool stockAppearanceWanted(const Device* dev,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                           const nlvk::SkyFrame& sky,bool fullSdr){
    return dev->appearance.supported&&s.skyParity&&stockAppearanceEnabled()&&fullSdr&&s.live&&!s.debug&&
           state.camera&&state.sky&&sky.valid&&NorthlightCelestialProfiles::safeMapName(state.map)&&
           std::isfinite(state.dayFraction)&&state.dayFraction>=0.f&&state.dayFraction<1.f&&
           std::isfinite(state.position[0])&&std::isfinite(state.position[1])&&
           std::abs(state.position[0])<=100000.f&&std::abs(state.position[1])<=100000.f&&
           std::any_of(sky.gradeKeys.begin(),sky.gradeKeys.end(),[](const auto& key){return key.strength!=0;});
}

struct StockAppearanceLook {
    std::shared_ptr<const NorthlightGradeLut::Result> grade;
    NorthlightTone::TimeWeights clock;
    uint32_t zone=0;
};

StockAppearanceLook stockAppearanceLook(Device* dev,const nlvk::SkyFrame& sky){
    auto& appearance=dev->appearance;
    std::lock_guard<std::mutex> guard(appearance.lock);
    const auto& keys=sky.gradeKeys;
    if(std::none_of(keys.begin(),keys.end(),[](const auto& key){return key.strength!=0;}))return {};
    StockAppearanceLook look;
    look.zone=sky.zone;
    look.grade=appearance.requests.resolve(appearance.worker,keys);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* hourEnv=getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE_HOUR");
    const char* appEnv=getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE");
    if(hourEnv||(appEnv&&atoi(appEnv)!=0)){
        for(unsigned tries=0;!look.grade&&tries<500;++tries){
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            look.grade=appearance.worker.ready(keys);
        }
    }
#endif
    look.clock=sky.clock;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(hourEnv)look.clock=NorthlightTone::clockWeights(float(std::atof(hourEnv)));
#endif
    return look;
}

constexpr auto AppearanceLutFormat=VK_FORMAT_R16G16B16A16_UNORM;
constexpr VkDeviceSize AppearanceLutBytes=NorthlightGradeLut::VolumeWords*sizeof(uint16_t);

bool createStockAppearanceUpload(Device* dev,HostFrame::AppearanceUpload& upload){
    constexpr auto cube=NorthlightTone::CubeSize;
    const auto vk=dev->handle;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer.size=upload.images.size()*AppearanceLutBytes;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&upload.buffer)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(vk,upload.buffer,&req);
    constexpr auto visible=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,deviceMemoryType(dev,req.memoryTypeBits,visible)};
    void* data=nullptr;
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&upload.memory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,upload.buffer,upload.memory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,upload.memory,0,buffer.size,0,&data)!=VK_SUCCESS)return false;
    upload.mapped=static_cast<unsigned char*>(data);
    for(auto& image:upload.images)
        if(!hostImage(dev,cube,cube,AppearanceLutFormat,image,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,cube))return false;
    return true;
}

void uploadStockAppearance(Device* dev,VkCommandBuffer cb,HostFrame::AppearanceUpload& upload,
                           const StockAppearanceLook& look,HostPass& draw,float (&weights)[4]){
    constexpr auto cube=NorthlightTone::CubeSize;
    constexpr auto area=VkImageSubresourceRange{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT,fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    // Grade data serves regional sky colour and tone mapping. Attribute the upload to Sky.
    std::optional<HostStage> timing;
    VkImageView fallback=VK_NULL_HANDLE;
    for(unsigned i=0;i<upload.images.size();++i){
        if(weights[i]<=0.f)continue;
        auto& slot=upload.completion[i];
        const auto binding=NorthlightGradeLut::binding(*look.grade,i,upload.staged,
            slot.state!=HostFrame::UploadCompletion::Empty,weights);
        if(binding.source!=i){
            draw.textures[i+1]=draw.textures[binding.source+1];
            continue;
        }
        const auto& volume=*look.grade->volumes[i];
        const auto offset=i*AppearanceLutBytes;
        const auto& image=upload.images[i];
        draw.textures[i+1]={image.view,true};
        if(!fallback)fallback=image.view;
        if(binding.upload){
            std::memcpy(upload.mapped+offset,volume.rgba.data(),size_t(AppearanceLutBytes));
            upload.staged[i]=volume.key;
            slot.restart(dev);
        }else if(slot.resident(dev))continue;
        if(!timing)timing.emplace(dev,cb,"regional appearance LUT upload",nlvk::Family::Sky);
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image.image,area};
        dev->CmdPipelineBarrier(cb,fragment|transfer,transfer,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.bufferOffset=offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={cube,cube,cube};
        dev->CmdCopyBufferToImage(cb,upload.buffer,image.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,1,&barrier);
        slot.record(dev,cb);
    }
    for(unsigned i=0;i<upload.images.size();++i)if(!draw.textures[i+1].view)draw.textures[i+1]={fallback,true};
}

void drawStockRegionalAppearance(Device* dev,VkCommandBuffer cb,const OpenPass& pass,HostWorld world,
                                 const nlvk::FrameState& state,const nlvk::AoSettings& s,
                                 const nlvk::SkyFrame& sky,bool fullSdr,HostFrame* existingFrame,bool ownTiming){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if(!stockAppearanceWanted(dev,state,s,sky,fullSdr))return;
    const auto look=stockAppearanceLook(dev,sky);
    if(!look.grade)return;
    float rows[1][4]={{look.grade->volumes[0]?look.clock.day:0.f,look.grade->volumes[1]?look.clock.dusk:0.f,
                       look.grade->volumes[2]?look.clock.night:0.f,existingFrame&&hostFloatScene(*existingFrame)?2.f:0.f}};
    if(rows[0][0]+rows[0][1]+rows[0][2]<=0.f)return;
    // The textures and coherent staging belong to this primary. Vulkan allows
    // rerecording only after its previous execution has completed.
    HostFrame* frame=existingFrame;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!frame){
            world.key.owner=cb;
            frame=hostFrame(dev,world);
        }
        if(!frame||!frame->regs||frame->world.key.owner!=cb)return;
        auto& upload=frame->appearance;
        if(!upload.counted){
            constexpr unsigned maxActivePrimaries=8;
            if(dev->appearance.uploads>=maxActivePrimaries)return;
            if(!createStockAppearanceUpload(dev,upload)){freeStockAppearanceUpload(dev,upload);return;}
            upload.counted=true;++dev->appearance.uploads;
        }
        if(ownTiming&&!pass.earlySpellSplit)hostBeginFrame(dev,cb);
    }
    const auto* scene=hostSceneCopy(dev,cb,*frame,nlvk::Family::Sky,"regional appearance source");
    if(!scene)return;
    HostPass draw;
    draw.name="regional appearance";draw.code=RegionalAppearance_frag_spv;draw.bytes=sizeof RegionalAppearance_frag_spv;
    draw.rows=rows;draw.rowCount=1;draw.textures[0]={scene->view};
    uploadStockAppearance(dev,cb,frame->appearance,look,draw,rows[0]);
    if(!hostDraw(dev,cb,*frame,draw,nlvk::Family::Sky))return;
    bool log=false;
    {
        std::lock_guard<std::mutex> guard(dev->appearance.lock);
        log=!dev->appearance.logged;
        dev->appearance.logged=true;
    }
    const unsigned long long frameIdx=pass.earlySpellStamp?pass.earlySpellStamp:worldFrame();
    if(log)logf("REGIONALAPPEARANCE active map=%s zone=%u frame=%llu weights=%.3f/%.3f/%.3f",
                state.map,look.zone,frameIdx,rows[0][0],rows[0][1],rows[0][2]);
    record(cb,"NORTHLIGHT_REGIONAL_APPEARANCE_PASS");
}
