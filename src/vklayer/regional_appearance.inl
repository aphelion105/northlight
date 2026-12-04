#include "RegionalAppearance_frag.h"

bool stockAppearanceEnabled(){
    static const bool enabled=[] {
        const char* value=getenv("NORTHLIGHT_VKLAYER_REGIONAL_APPEARANCE");
        return value&&std::strcmp(value,"1")==0;
    }();
    // Transitional env override (removed in step 5), else the gated shared setting.
    return enabled||gatedRegionalAppearance.load(std::memory_order_relaxed);
}

void stockAppearanceAllocate(Device* dev,const VkCommandBufferAllocateInfo& info,const VkCommandBuffer* buffers){
    if(!dev->appearance.supported||info.level!=VK_COMMAND_BUFFER_LEVEL_PRIMARY)return;
    auto& appearance=dev->appearance;
    std::lock_guard<std::mutex> guard(appearance.lock);
    for(unsigned i=0;i<info.commandBufferCount;++i)appearance.recording.emplace(buffers[i],false);
}

void stockAppearanceBegin(Device* dev,VkCommandBuffer cb,VkCommandBufferUsageFlags flags){
    if(!dev->appearance.supported)return;
    auto& appearance=dev->appearance;
    std::lock_guard<std::mutex> guard(appearance.lock);
    constexpr auto incompatible=VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT|VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    const auto recording=appearance.recording.find(cb);
    if(recording!=appearance.recording.end())recording->second=(flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)&&!(flags&incompatible);
}

void stockAppearanceForget(Device* dev,VkCommandBuffer cb){
    if(!dev->appearance.supported)return;
    std::lock_guard<std::mutex> guard(dev->appearance.lock);
    dev->appearance.recording.erase(cb);
}

StockAppearance::Profiles loadStockAppearance(const std::filesystem::path& root){
    StockAppearance::Profiles result;
    const auto path=NorthlightFiles::pathUtf8(root/"celestial-profiles.ini");
    result.valid=NorthlightCelestialProfiles::load(path,result.table,result.error);
    if(result.valid&&!NorthlightSettings::applyAppearancePreset(result.table,root)){
        result.valid=false;
        result.error="selected appearance preset unavailable";
    }
    return result;
}

struct StockAppearanceLook {
    std::shared_ptr<const NorthlightGradeLut::Result> grade;
    NorthlightTone::TimeWeights clock;
    uint32_t zone=0;
};

StockAppearanceLook stockAppearanceLook(Device* dev,VkCommandBuffer cb,const nlvk::FrameState& state){
    using namespace NorthlightRegionalFog;
    auto& appearance=dev->appearance;
    std::lock_guard<std::mutex> guard(appearance.lock);
    const auto recording=appearance.recording.find(cb);
    if(recording==appearance.recording.end()||!recording->second)return {};
    recording->second=false;
    const auto root=settingsRoot();
    if(!appearance.profilesRequested){
        appearance.profilesRequested=true;
        try {appearance.profileLoad=std::async(std::launch::async,loadStockAppearance,root);}
        catch(const std::exception&){logf("REGIONALAPPEARANCE profile worker unavailable");}
    }
    bool fixture=false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    fixture=getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE_HOUR")!=nullptr;
#endif
    if(appearance.profileLoad.valid()&&(fixture||appearance.profileLoad.wait_for(std::chrono::seconds(0))==std::future_status::ready)){
        try {appearance.profiles=appearance.profileLoad.get();}
        catch(const std::exception&){appearance.profiles.error="profile load failed";}
        logf("REGIONALAPPEARANCE profiles %s %s",appearance.profiles.valid?"loaded":"unavailable",appearance.profiles.error.c_str());
    }
    if(!appearance.profiles.valid)return {};
    const std::string map=state.map;
    const float x=state.position[0],y=state.position[1];
    const auto& table=appearance.profiles.table;
    auto profile=table.fallbackFor(map);
    StockAppearanceLook look;
    if(NorthlightCelestialProfiles::hasRegionalAreaData(map)){
        const StockAppearance::Area here{map,int(std::floor((WorldZero-y)/TileSize)),int(std::floor((WorldZero-x)/TileSize))};
        if(appearance.areaLoad.valid()&&(fixture||appearance.areaLoad.wait_for(std::chrono::seconds(0))==std::future_status::ready)){
            try {appearance.tiles=appearance.areaLoad.get();}catch(const std::exception&){}
        }
        if(!appearance.areaLoad.valid()&&!appearance.requestedArea.same(here)){
            appearance.requestedArea=here;
            try {
                appearance.areaLoad=std::async(std::launch::async,[root,here,x,y]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    return StockAppearance::Tiles{here,loadRegion(NorthlightFiles::pathUtf8(root/"world-cache"/"fog"),here.map,x,y)};
                });
                if(fixture)appearance.tiles=appearance.areaLoad.get();
            } catch(const std::exception&){}
        }
        if(appearance.tiles.center.map==map&&(look.zone=zoneAt(appearance.tiles.areas,x,y)))
            profile=NorthlightCelestialProfiles::sample(table,appearance.tiles.areas,map,x,y);
    }
    const auto keys=NorthlightTone::makeBakeKeys(profile.grade,profile.toneStrength);
    if(std::none_of(keys.begin(),keys.end(),[](const auto& key){return key.strength!=0;}))return {};
    if(appearance.waiting){
        std::array<char,80> failure{};
        appearance.waiting=!appearance.worker.ready(appearance.requested)&&!appearance.worker.failed(appearance.requested,failure);
    }
    if(!appearance.waiting&&appearance.requested!=keys){
        appearance.requested=keys;
        appearance.waiting=appearance.worker.request(keys)!=0;
    }
    look.grade=appearance.worker.ready(keys);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(fixture){
        for(unsigned tries=0;!look.grade&&tries<500;++tries){
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            look.grade=appearance.worker.ready(keys);
        }
    }
#endif
    look.clock=NorthlightTone::clockWeights(state.dayFraction*24.f);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(fixture)look.clock=NorthlightTone::clockWeights(float(std::atof(getenv("NORTHLIGHT_TEST_REGIONAL_APPEARANCE_HOUR"))));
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
    const HostStage timing(dev,cb,"regional appearance LUT upload");
    VkImageView fallback=VK_NULL_HANDLE;
    for(unsigned i=0;i<upload.images.size();++i){
        if(weights[i]<=0.f)continue;
        const auto& volume=*look.grade->volumes[i];
        const auto offset=i*AppearanceLutBytes;
        if(upload.staged[i]!=volume.key){
            std::memcpy(upload.mapped+offset,volume.rgba.data(),size_t(AppearanceLutBytes));
            upload.staged[i]=volume.key;
        }
        const auto& image=upload.images[i];
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,0,VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,image.image,area};
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,transfer,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.bufferOffset=offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={cube,cube,cube};
        dev->CmdCopyBufferToImage(cb,upload.buffer,image.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,1,&barrier);
        draw.textures[i+1]={image.view,true};
        if(!fallback)fallback=image.view;
    }
    for(unsigned i=0;i<upload.images.size();++i)if(!draw.textures[i+1].view)draw.textures[i+1]={fallback,true};
}

void drawStockRegionalAppearance(Device* dev,VkCommandBuffer cb,const OpenPass& pass,HostWorld world,
                                 const nlvk::FrameState& state,bool ownTiming){
    if(!dev->appearance.supported||!pass.legacySecondary||!pass.earlySpellStamp||
       spellFogOpenFrame(false)!=pass.earlySpellStamp||!state.camera||!state.sky||!state.outdoorFog||
       !NorthlightCelestialProfiles::safeMapName(state.map)||!std::isfinite(state.dayFraction)||state.dayFraction<0.f||state.dayFraction>=1.f||
       !std::isfinite(state.position[0])||!std::isfinite(state.position[1])||std::abs(state.position[0])>100000.f||std::abs(state.position[1])>100000.f)return;
    const auto look=stockAppearanceLook(dev,cb,state);
    if(!look.grade||spellFogOpenFrame(false)!=pass.earlySpellStamp)return;
    float rows[1][4]={{look.grade->volumes[0]?look.clock.day:0.f,look.grade->volumes[1]?look.clock.dusk:0.f,
                       look.grade->volumes[2]?look.clock.night:0.f,0.f}};
    if(rows[0][0]+rows[0][1]+rows[0][2]<=0.f)return;
    // The textures and coherent staging belong to this primary. Vulkan allows
    // rerecording only after its previous execution has completed.
    world.key.owner=cb;
    HostFrame* frame;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        frame=hostFrame(dev,world);
        if(!frame||!frame->regs)return;
        auto& upload=frame->appearance;
        if(!upload.counted){
            constexpr unsigned maxActivePrimaries=8;
            if(dev->appearance.uploads>=maxActivePrimaries)return;
            if(!createStockAppearanceUpload(dev,upload)){freeStockAppearanceUpload(dev,upload);return;}
            upload.counted=true;++dev->appearance.uploads;
        }
        if(ownTiming&&!pass.earlySpellSplit)hostBeginFrame(dev,cb);
    }
    const auto* scene=hostSceneCopy(dev,cb,*frame,"regional appearance source");
    if(!scene)return;
    HostPass draw;
    draw.name="regional appearance";draw.code=RegionalAppearance_frag_spv;draw.bytes=sizeof RegionalAppearance_frag_spv;
    draw.rows=rows;draw.rowCount=1;draw.textures[0]={scene->view};
    uploadStockAppearance(dev,cb,frame->appearance,look,draw,rows[0]);
    if(!hostDraw(dev,cb,*frame,draw))return;
    bool log=false;
    {
        std::lock_guard<std::mutex> guard(dev->appearance.lock);
        log=!dev->appearance.logged;
        dev->appearance.logged=true;
    }
    if(log)logf("REGIONALAPPEARANCE active map=%s zone=%u frame=%llu weights=%.3f/%.3f/%.3f",
                state.map,look.zone,(unsigned long long)pass.earlySpellStamp,rows[0][0],rows[0][1],rows[0][2]);
    record(cb,"NORTHLIGHT_REGIONAL_APPEARANCE_PASS");
}
