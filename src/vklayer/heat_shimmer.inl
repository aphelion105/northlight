using ShimmerModels=NorthlightHeat::Models;
bool nearbyFixedHeat(const nlvk::FrameState& state,const nlvk::AoSettings& settings){
    if(!settings.shimmerModels||!settings.shimmer.burningScenery)return false;
    for(const auto& source:settings.shimmerModels->fixed){
        if(source.map!=state.map)continue;
        float d2=0;
        for(int i=0;i<3;++i){
            const float delta=source.position[i]-state.position[i];
            d2+=delta*delta;
        }
        if(d2<settings.shimmerModels->sceneryDistance*settings.shimmerModels->sceneryDistance)return true;
    }
    return false;
}

void collectHeatFires(Device* dev,const nlvk::FrameState& state,bool exposure,
                      const nlvk::AoSettings& settings,NorthlightHeat::Frame& heat){
    if(!settings.lights.on||!settings.lights.limit||settings.shimmerModels->models.empty())return;
    std::shared_ptr<const NorthlightLightOverrides::Metadata> metadata;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& lamps=dev->catalogueLamps;
        if(lamps.metadataMap!=state.map||!lamps.metadataCache)return;
        metadata=lamps.metadataCache;
    }
    std::shared_ptr<const nlvk::LensFires> fires;
    {
        auto& weather=dev->weatherLens;
        std::lock_guard<std::mutex> guard(weather.lock);
        ensureLensWorld(weather);
        if(weather.world)fires=weather.world->update(state.map,state.position,fixtureClockMs(),exposure,settings.shimmerModels->catalogueDistance).fires;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(weather.world&&getenv("NORTHLIGHT_TEST_HEAT_WAIT")){
            for(unsigned i=0;i<500&&!fires;++i){
                Sleep(1);
                fires=weather.world->update(state.map,state.position,fixtureClockMs(),exposure,settings.shimmerModels->catalogueDistance).fires;
            }
        }
#endif
    }
    if(!fires)return;
    for(const auto& light:*fires)
        if(auto fire=NorthlightHeat::classify(*settings.shimmerModels,*metadata,light))heat.addFire(settings.shimmer,*fire);
}

void drawHeatShimmer(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                     const nlvk::AoSettings& s,VkViewport viewport,const HostTarget* lava,const HostTarget* otherLiquids,
                     const HostTarget& effect,const HostTarget* names,bool exposure){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_VKLAYER_MAGMA_RECEIVER_VIEW"))return;
#endif
    const auto w=frame.world.key.w,h=frame.world.key.h;
    if(!lava)viewport={0,0,float(w),float(h),0,s.depthMax};
    const auto& p=state.projection;
    NorthlightHeat::Frame heat(catalogueLampView(state,w,h),p.nearZ,p.farZ,viewport.minDepth,viewport.maxDepth,
        nlvk::liquidSeconds(lava?s.water->config.testSeconds:-1.f,fixtureClockMs()),lava!=nullptr,s.shimmerModels.get());
    heat.add(s.shimmerModels.get(),s.shimmer,state.map,nullptr);
    if(s.shimmerModels&&s.shimmer.fires())collectHeatFires(dev,state,exposure,s,heat);
    if(!heat.active())return;
    heat.data[2][2]=float(names!=nullptr);
    const auto family=lava?nlvk::Family::Tideglass:nlvk::Family::Lights;
    const auto* scene=hostSceneCopy(dev,cb,frame,family);
    if(!scene)return;
    HostPass pass;
    pass.name="heat shimmer";pass.code=heat_shimmer_frag_spv;pass.bytes=sizeof heat_shimmer_frag_spv;
    pass.rows=heat.data;pass.rowCount=std::size(heat.data);
    pass.textures[0]={scene->view,true};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={effect.view};
    pass.textures[3]={lava?lava->view:effect.view};
    pass.textures[4]={names?names->view:effect.view};
    pass.textures[5]={otherLiquids?otherLiquids->view:effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(hostDraw(dev,cb,frame,pass,family)){
        static std::atomic<bool> logged{};
        if(!logged.exchange(true))logf("HEATSHIMMER active lava=%d fires=%u",int(lava!=nullptr),heat.count);
        record(cb,"NORTHLIGHT_HEAT_SHIMMER_PASS");
    }
}
