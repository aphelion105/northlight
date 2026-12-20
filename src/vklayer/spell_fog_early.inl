uint64_t spellFogOpenFrame(bool beginning,bool secondary){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE")){
        if((!beginning&&!std::strcmp(pose,"spell-fog-stale-frame"))||
           (secondary&&!std::strcmp(pose,"spell-fog-stale-secondary")))return 2;
        return 1;
    }
#else
    (void)beginning;
    (void)secondary;
#endif
    using namespace NorthlightX64World;
    using Reader=bool(*)(uintptr_t,void*,size_t);
    const auto reader=static_cast<Reader>(read);
    static const auto proof=[reader]{
        const auto& image=verifiedImage();
        return image.vulkanDeviceVtable?verifyStockRendererFrame(reader,image.world.base,image.text,image.data):StockRendererFrame{};
    }();
    uint64_t serial=0;
    readStockRendererFrame(reader,proof,serial);
    return serial;
}

bool splitEarlySpellFog(Device* dev,VkCommandBuffer cb,const OpenPass& pass,uint32_t count){
    if(!spellFogEarlyWanted()||!pass.legacySecondary||pass.waterBlocked||count<4||pass.executes!=count)return false;
    auto reject=[&](unsigned bit,const char* reason){
        if(!(dev->spellFogEarlyRejected.fetch_or(1u<<bit)&(1u<<bit)))logf("SPELLFOG early curve skipped: %s",reason);
        return false;
    };
    if(!pass.earlySpellStamp||spellFogOpenFrame(false)!=pass.earlySpellStamp)return reject(0,"owning stock frame unavailable");
    if(spellFogCurveMode()<3&&!spellConsumerCopies(dev,cb,pass))return false;
    {
        std::lock_guard<std::mutex> guard(replayLock);
        for(const auto cb2:pass.secondaries){
            const auto* journal=waterSecondary(dev,pass,cb2);
            if(!journal||!journal->waterJournal||journal->waterUnsupported)return reject(1,"incompatible first world secondary batch");
            if(journal->earlySpellStamp!=pass.earlySpellStamp)return reject(12,"secondary belongs to another stock frame");
        }
    }
    const auto resume=waterResumePass(dev,pass.rp);
    if(!resume)return reject(2,"no compatible LOAD render pass");
    nlvk::AoSettings settings;
    {std::lock_guard<std::mutex> guard(aoLock);settings=aoSettings;}
    // fogParity: a regional field without an imported profile also draws the curve.
    const bool regionalWanted=settings.fogParity&&settings.regionalFog;
    if(!(settings.worldFog||regionalWanted)||!settings.live||!settings.masks||settings.debug)return reject(3,"world fog inactive");
    HostWorld world;
    if(!hostWorld(dev,pass,world)||!world.sampledColor||world.area.offset.x||world.area.offset.y||
       world.area.extent.width!=world.key.w||world.area.extent.height!=world.key.h||
       (world.colorFormat!=VK_FORMAT_B8G8R8A8_UNORM&&world.colorFormat!=VK_FORMAT_R8G8B8A8_UNORM))
        return reject(4,"incompatible world attachment scope");

    nlvk::FrameState state;
    nlvk::readWorld(state);
    requireDryFogCamera(state);
    bool fixture=false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    fixture=getenv("NORTHLIGHT_TEST_HAZE_SCENE")!=nullptr;
    nlvk::applyGpuFixture(state);
#endif
    if(state.camera&&state.sky&&state.outdoorFog)readHazeInputs(dev,pass,state);
    if(!state.hazeInputs)return reject(5,"current camera or opaque register evidence unavailable");
    state.serial=pass.earlySpellStamp;
    const auto profile=settings.worldFog?atmosphereProfile(dev,state,true):NorthlightForever::Frame{};
    float bank[38][4]{};
    const bool regional=!profile.valid&&regionalWanted;
    if(!regional&&(!profile.valid||!fogVolumeBank(profile,state,bank)))return reject(6,"current atmosphere profile unavailable");
    if(!regional&&settings.godrays&&settings.staticShadows&&dev->staticSunFormat&&nlvk::skySourceMayCast(state,settings,0u)&&
       std::any_of(bank[9],bank[9]+3,[](float weight){return weight>0.f;}))
        return reject(7,"atmosphere may use later static sun shadows");
    const auto terrain=regional||settings.fogTerrain?fogTerrain(dev,state,true):nullptr;
    if((regional||settings.fogTerrain)&&!terrain)return reject(8,"current terrain field unavailable");
    const bool wantsNoise=!regional&&settings.fogNoise&&fogVolumeNoiseWeight(bank)>0.f;
    HostTexture noise;
    if(wantsNoise&&!fixture){
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& known=dev->host.noise.texture;
        if(!known.usable||(!known.resident&&dev->GetEventStatus(dev->handle,known.uploaded)!=VK_EVENT_SET))
            return reject(9,"resident atmosphere noise unavailable");
        noise={known.image.view,true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,known.wrap};
    }
    if(spellFogOpenFrame(false)!=pass.earlySpellStamp)return reject(0,"owning stock frame changed during admission");

    world.key.owner=cb;
    HostFrame* frame;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        frame=hostFrame(dev,world);
    }
    if(!frame||!frame->regs)return reject(10,"frame-owned host resources unavailable");
    dev->CmdEndRenderPass(cb);
    {
        std::lock_guard<std::mutex> guard(hostLock);
        hostBeginFrame(dev,cb);
    }
    const auto field=terrain?uploadFogTerrain(dev,cb,*frame,*terrain):VK_NULL_HANDLE;
    if(wantsNoise&&fixture)noise=hostAtmosphereNoise(dev,cb);
    if((!terrain||field)&&(!wantsNoise||noise.view)){
        float rows[112][4]{};
        if(regional){
            // No sky frame or tracked weather exists this early: the unscaled medium in clear weather.
            regionalFogRows(frame->world.key.w,frame->world.key.h,state,settings,*terrain,NorthlightWeatherEffects::derive({},1,settings.rainFog),
                            nullptr,rows);
        }else{
            fogVolumeCamera(*frame,state,settings.depthMax,rows);
            if(field)fogVolumeTerrain(*terrain,state,bank,rows);
            if(noise.view)rows[7][2]=fogVolumeNoiseSeconds();
            std::memcpy(rows[40],bank,sizeof bank);
        }
        HostPass curve;
        curve.rows=rows;curve.rowCount=std::size(rows);
        curve.textures[13]={field};curve.textures[14]=noise;
        if(const auto* completed=recordSpellFogCurve(dev,cb,*frame,curve,bool(field),bool(noise.view),state,true,regional))
            spellConsumerPublish(dev,cb,pass,*completed);
    }else reject(11,"curve input allocation failed");

    VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    info.renderPass=resume;info.framebuffer=pass.fb;info.renderArea=pass.area;
    dev->CmdBeginRenderPass(cb,&info,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    return true;
}
