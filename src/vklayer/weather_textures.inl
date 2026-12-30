// Screen-weather texture tags (plan slice 4, step 5) and the rain mist skip (step 7). Included before passBegun.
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

// CreateGraphicsPipelines hook: D3D9's mist blend is SrcAlpha/InvSrcAlpha (weather_detect.h).
void weatherPipeline(Device* dev,VkPipeline pipeline,const VkGraphicsPipelineCreateInfo& info){
    if(!screenWeatherFamilyOn()||!info.pColorBlendState||!info.pColorBlendState->attachmentCount||!info.pColorBlendState->pAttachments)return;
    const auto& a=info.pColorBlendState->pAttachments[0];
    if(!a.blendEnable||a.colorBlendOp!=VK_BLEND_OP_ADD||a.srcColorBlendFactor!=VK_BLEND_FACTOR_SRC_ALPHA||a.dstColorBlendFactor!=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)return;
    std::lock_guard<std::mutex> g(objectLock);
    dev->weatherLens.textures.alphaBlend.insert(pipeline);
}
void weatherPipelineGone(Device* dev,VkPipeline pipeline){
    std::lock_guard<std::mutex> g(objectLock);
    dev->weatherLens.textures.alphaBlend.erase(pipeline);
}

// Once per world pass (drawWorldEffects): is it raining? The verified weather sample, falling back to the native draw counts,
// as the lens does (lensWeather). Not outdoorWeather(): that runs only for the fog keys. The draws of the next frame read it.
void weatherUpdate(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Materials);
    auto& t=dev->weatherLens.textures;
    const bool raining=screenWeatherFamilyOn()&&s.weather&&lensWeather(worldWeather(dev,pass),state,s,true).rain>0.f;
    if(raining)t.rainFrame.store(worldFrame(),std::memory_order_relaxed);
    if(raining!=t.wasRaining){t.wasRaining=raining;t.mistLogPending.store(true,std::memory_order_relaxed);}
}

// Does the draw target the world's colour and depth? A journaled primary is one by journalWorldPass. A secondary needs the
// learned world pair, or a pass of one colour and one depth attachment (a pair is forgotten with its framebuffer, so a
// client that recreates its framebuffers is judged by the pass's shape until the pair is learned again).
bool weatherWorldDraw(Device* dev,VkCommandBuffer cb){
    const ReplayList* list=replayOf(cb);
    if(!list)return false;
    if(!list->inheritedPass&&!list->inheritedFramebuffer)return true;
    std::lock_guard<std::mutex> g(objectLock);
    if(dev->worldPasses.count({list->inheritedPass,list->inheritedFramebuffer})||
       nlvk::worldFramebuffer(worldFramebuffers(dev),std::uintptr_t(list->inheritedFramebuffer)))return true;
    const auto shape=dev->passShapes.find(list->inheritedPass);
    return shape!=dev->passShapes.end()&&shape->second.simple&&shape->second.colors.size()==1&&shape->second.depth>=0;
}

// Direct draws: hide the game's mist while it rains (D3D11's beforeDraw). Not on a proven menu backdrop frame (the last glue
// frame's verdict, menu_backdrop.inl).
bool weatherMistDraw(Device* dev,VkCommandBuffer cb,uint32_t firstInstance){
    auto& t=dev->weatherLens.textures;
    if(dev->weatherLens.menu.proven.load(std::memory_order_relaxed))return false;
    const auto rained=t.rainFrame.load(std::memory_order_relaxed);
    if(!rained||worldFrame()>rained+3)return false;
    const auto& b=blobshadow::bind(dev,cb);
    if(b.cb!=cb||!b.pipeline||!weatherWorldDraw(dev,cb))return false;
    std::lock_guard<std::mutex> g(objectLock);
    const WeatherImage* mist=nullptr;
    const auto isMist=[&](VkImage image){
        const auto found=t.images.find(image);
        if(found==t.images.end()||found->second.tag!=nlvk::weathertex::Tag::Mist)return false;
        const auto& w=found->second;
        bool ok=NorthlightStockWeather::rainMist(w.hash,w.code,w.width,w.height,true,false);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const char* knob=std::getenv("NORTHLIGHT_TEST_MIST_HASH"))ok=ok||(w.hash&&w.hash==strtoull(knob,nullptr,16));
#endif
        if(ok)mist=&w;
        return ok;
    };
    auto& placed=dev->blobShadow.placed;
    unsigned index=0;
    const char* route="record";
    if(boundSetHit(placed,b.sets,b.pushed,isMist,index)){
        // Other draws share small sets, so a bound-set hit counts only on D3D9's mist blend; the rest is only logged.
        route="set";
        if(!t.alphaBlend.count(b.pipeline)){
            if(t.mistLogged.fetch_add(1)<8)logf("MISTSKIP not hidden: set %u holds mist art but pipeline=%llx is not a SrcAlpha/InvSrcAlpha blend",index,hid(b.pipeline));
            return false;
        }
    }else if(!recordHit(dev,placed,b.sets,firstInstance,isMist))return false;
    t.mistSkipped.fetch_add(1,std::memory_order_relaxed);
    if(t.mistLogPending.load(std::memory_order_relaxed)&&worldFrame()>=t.mistNextLog.load(std::memory_order_relaxed)&&
       t.mistLogPending.exchange(false)){
        t.mistNextLog.store(worldFrame()+600,std::memory_order_relaxed);
        logf("MISTSKIP hiding rain mist route=%s %ux%u hash=%016llx pipeline=%llx skipped=%u",route,mist?mist->width:0u,mist?mist->height:0u,
             mist?(unsigned long long)mist->hash:0ull,hid(b.pipeline),t.mistSkipped.load(std::memory_order_relaxed));
    }
    return true;
}
