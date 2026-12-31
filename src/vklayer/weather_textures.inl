// Screen-weather texture tags. Keep native mist even after rain was detected:
// the current frame can still skip all world effects.
// Only with the ScreenWeather family on (evidence or accepted); nothing is tracked, hashed or hidden without it.
//
// Uploaded images get a NorthlightTextureIdentity tag at CmdCopyBufferToImage, on the picked mip: MistCandidate (the mist
// art's shape) or Backdrop (the D3D11 menu catalogue). Which tagged images a draw samples comes from the blob decal's
// descriptor tracking and its two draw routes (blob_shadow.inl: boundSetHit, recordHit). The state is per device,
// Device::weatherLens.textures, guarded by objectLock.

// CreateImage hook: notes the picked mip of an image the tags can name. The caller holds no lock.
void weatherImageCreated(Device* dev,VkImage image,const VkImageCreateInfo& info){
    if(!screenWeatherFamilyOn())return;
    std::lock_guard<std::mutex> g(objectLock);
    auto& images=dev->weatherLens.textures.images;
    images.erase(image);   // handles are reused
    unsigned code;bool bgra;
    if(info.imageType!=VK_IMAGE_TYPE_2D||info.arrayLayers!=1||info.samples!=VK_SAMPLE_COUNT_1_BIT||!(info.usage&VK_IMAGE_USAGE_SAMPLED_BIT)||
       !nlvk::weathertex::formatCode(unsigned(info.format),code,bgra))return;
    const int level=NorthlightTextureIdentity::pickMip(info.extent.width,info.extent.height,info.mipLevels,0);
    if(level<0)return;
    WeatherImage w;
    w.code=code;w.bgra=bgra;w.level=level;
    w.width=std::max(1u,info.extent.width>>level);w.height=std::max(1u,info.extent.height>>level);
    images[image]=w;
}
void weatherImageGone(Device* dev,VkImage image){
    std::lock_guard<std::mutex> g(objectLock);
    dev->weatherLens.textures.images.erase(image);
}

// CmdCopyBufferToImage hook: hashes the staged bytes of the picked mip. An unreadable upload leaves the image untagged.
void weatherUpload(Device* dev,VkBuffer source,VkImage image,uint32_t count,const VkBufferImageCopy* regions){
    if(!screenWeatherFamilyOn())return;
    std::unique_lock<std::mutex> objects(objectLock);
    auto& images=dev->weatherLens.textures.images;
    for(uint32_t i=0;i<count;++i){
        const auto& r=regions[i];
        auto found=images.find(image);
        if(found==images.end())return;
        auto& tracked=found->second;
        const WeatherImage w=tracked;
        if(int(r.imageSubresource.mipLevel)!=w.level||r.imageSubresource.baseArrayLayer||r.imageOffset.x||r.imageOffset.y||r.imageOffset.z||
           r.imageExtent.width!=w.width||r.imageExtent.height!=w.height||r.imageExtent.depth!=1)continue;
        tracked.tag=nlvk::weathertex::Tag::None;
        tracked.hash=0;tracked.scene=nullptr;tracked.mood=0;
        const bool mist=nlvk::weathertex::mistShape(w.code,w.width,w.height);
        const bool menu=dev->weatherLens.menu.glue.load(std::memory_order_relaxed);
        // The menu also logs unknown samples to help diagnose custom art.
        // Outside it, check one candidate block before doing the full
        // identity check. A menu texture can be uploaded before a scene switch.
        if(!mist&&!menu&&(std::min(w.width,w.height)<4||std::max(w.width,w.height)<8))continue;
        const size_t need=nlvk::weathertex::levelBytes(w.code,w.width,w.height,r.bufferRowLength);
        const auto pitch=nlvk::weathertex::rowPitch(w.code,r.bufferRowLength);
        NorthlightTextureIdentity::Identity id;
        const bool read=readUpload(objects,dev,source,r.bufferOffset,need,[&](const unsigned char* bytes){
            uint32_t key=0;
            if(mist||menu||(NorthlightTextureIdentity::sample(bytes,need,w.code,w.width,w.height,w.bgra,pitch,key)&&
                            NorthlightMenu::backdropCandidate(key)))
                id=NorthlightTextureIdentity::identify(bytes,need,w.code,w.width,w.height,w.bgra,pitch);
        });
        if(!read||!id.format)continue;
        found=images.find(image);
        if(found==images.end())return;
        auto& named=found->second;
        named.hash=id.hash;
        if(mist)named.tag=nlvk::weathertex::Tag::Mist;
        else if(const auto match=NorthlightMenu::backdropMatch(id.hash,id.format,id.w,id.h);match.scene){
            named.tag=nlvk::weathertex::Tag::Backdrop;named.scene=match.scene;named.mood=unsigned(match.mood);
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        else if(const char* knob=std::getenv("NORTHLIGHT_TEST_BACKDROP_HASH");knob&&named.hash==strtoull(knob,nullptr,16)){
            named.tag=nlvk::weathertex::Tag::Backdrop;named.scene="ui_dwarf";named.mood=unsigned(NorthlightMenu::Mood::Day);   // a catalogued snow scene
        }
#endif
    }
}
