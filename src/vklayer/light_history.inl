// D3D9's light history (src/world/world_light_history.h), step 6 of the lights-gi plan: the half-resolution lighting buffer is
// smoothed (RemovalSmooth, when a shadowed sun makes the distance pass run) and accumulated over frames (TemporalLight) into
// two ping-pong slots of {light RGBA16F, distance R32F}. Steps 7 and 8 read the produced light. The history lives on the
// device (dev->host.lightHistory), not in a HostFrame, because the world framebuffer alternates between swapchain images.

// Clears one history image so the first read of a fresh slot is defined (and in SHADER_READ_ONLY layout).
bool lightHistoryClear(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& target){
    HostPass pass;
    pass.name="light history clear";pass.code=effect_copy_frag_spv;pass.bytes=sizeof effect_copy_frag_spv;
    pass.target=&target;pass.clearTarget=true;
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.blend.colorWriteMask=0;
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Other);
}

// Makes the slots at the lighting buffer's size (a size change drops the history). False when they cannot be made.
bool lightHistorySlots(Device* dev,VkCommandBuffer cb,HostFrame& frame,uint32_t width,uint32_t height){
    auto& history=dev->host.lightHistory;
    if(history.w==width&&history.h==height&&history.light[0].view)return true;
    auto retire=[&](HostState::LightHistory& h){
        for(auto& image:h.light){if(image.image||image.view||image.memory)h.retired.push_back(image);image=HostTarget{};}
        for(auto& image:h.distance){if(image.image||image.view||image.memory)h.retired.push_back(image);image=HostTarget{};}
    };
    {
        std::lock_guard<std::mutex> guard(hostLock);
        retire(history);
        auto retired=std::move(history.retired);
        history=HostState::LightHistory{};
        history.retired=std::move(retired);
        constexpr auto usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        bool made=true;
        for(auto& image:history.light)made=made&&hostImage(dev,width,height,VK_FORMAT_R16G16B16A16_SFLOAT,image,usage);
        for(auto& image:history.distance)made=made&&hostImage(dev,width,height,VK_FORMAT_R32_SFLOAT,image,usage);
        if(!made){
            for(auto& image:history.light)hostFreeImage(dev,image);
            for(auto& image:history.distance)hostFreeImage(dev,image);
            logf("LIGHTHISTORY targets unavailable %ux%u",width,height);return false;
        }
        history.w=width;history.h=height;
    }
    bool cleared=true;
    for(auto& image:history.light)cleared=cleared&&lightHistoryClear(dev,cb,frame,image);
    for(auto& image:history.distance)cleared=cleared&&lightHistoryClear(dev,cb,frame,image);
    if(!cleared){
        std::lock_guard<std::mutex> guard(hostLock);
        retire(history);
        auto retired=std::move(history.retired);
        history=HostState::LightHistory{};
        history.retired=std::move(retired);
        return false;
    }
    return true;
}

// Distance, RemovalSmooth and TemporalLight over the lighting buffer drawn this frame; publishes the slot on success and exposes
// it through `lighting.light` / `lighting.distance`. False (history invalidated) when a target or pass is unavailable.
bool drawLightHistory(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                      const nlvk::SkyFrame& sky,WorldLightingFrame& lighting){
    using namespace nlvk::worldlighting;
    auto& history=dev->host.lightHistory;
    const uint32_t half_w=lighting.raw->w,half_h=lighting.raw->h;
    if(!lightHistorySlots(dev,cb,frame,half_w,half_h)){history.valid=false;return false;}

    float camera[3]={state.position[0],state.position[1],state.position[2]};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Test knob: the camera jumps by this many yards (along x) on the fourth published frame, for the reset case.
    if(const char* jump=getenv("NORTHLIGHT_TEST_LIGHT_HISTORY_JUMP");jump&&history.produced==3)camera[0]+=float(std::atof(jump));
#endif
    const bool accepted=history.contactShadows==settings.contactShadows&&
        nlvk::lightHistoryAccepts(history.valid,history.lighting,true,!std::strcmp(history.map,state.map),
                                  history.camera,camera,settings.debug);
    const bool skyDual=settings.skyParity&&sky.valid;
    const float w0=skyDual?std::max(sky.sourceWeights[0],0.f):1.f;
    const float w1=skyDual?std::max(sky.sourceWeights[1],0.f):0.f;
    const float drawnSum=w0+w1;
    // normalsProduceDistance = lightingNeeded && applyDirectionalShadows && c30.y>0 (world_renderer.h:4632).
    const bool distanceFromNormals=lighting.shadowed&&(!skyDual||drawnSum>.001f);

    const auto* ao=worldLightingTexel(dev,cb,frame,"light history ao",{0.f,0.f,0.f,1.f});   // neutral AmbientOcclusion
    if(!ao)return history.valid=false;
    const HostTarget* smooth=nullptr;
    const HostTarget* scene=nullptr;
    if(distanceFromNormals){
        {
            std::lock_guard<std::mutex> guard(hostLock);
            smooth=hostTarget(dev,frame,"light history smooth",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
        }
        scene=smooth?hostSceneCopy(dev,cb,frame,nlvk::Family::Other,"scene","light history scene copy"):nullptr;
        if(!smooth)return history.valid=false;
    }

    // D3D9's rows on top of the lighting pass's: PreviousView c53-c56, TemporalInfo c57.x, RemovalInfo c30 (a lit source was
    // drawn: y 1, z 1/summed weight, w the 0.75-unit disc radius in half-res pixels at view distance 1), TemporalReach c15.w.
    float rows[166][4];
    std::memcpy(rows,lighting.rows,sizeof rows);
    std::memcpy(rows[53],history.view,sizeof history.view);
    rows[57][0]=nlvk::lightHistoryWeight(accepted);
    if(skyDual){
        const float drawnWeight=std::max(drawnSum,1e-4f);
        if(drawnSum>.001f){
            rows[30][1]=1.f;rows[30][2]=1.f/drawnWeight;rows[30][3]=.75f*std::fabs(state.projection.px)*float(half_w)*.5f;
        }else{
            rows[30][1]=rows[30][2]=rows[30][3]=0.f;
        }
        float reach=0.f;
        for(unsigned src=0;src<2;++src){
            const float w=src==0u?w0:w1;
            if(w>0.f&&sky.sourceActive[src])
                reach=std::max(reach,std::max({sky.sourceColors[src][0],sky.sourceColors[src][1],sky.sourceColors[src][2]})*drawnWeight/w);
        }
        rows[15][3]=reach;
    }else{
        rows[30][1]=1.f;rows[30][2]=1.f;rows[30][3]=.75f*std::fabs(state.projection.px)*float(half_w)*.5f;
        rows[15][3]=std::max({state.direct[0],state.direct[1],state.direct[2]});
    }

    const auto& pending=history.next;
    const HostTarget& writeLight=history.light[pending];
    const HostTarget& writeDistance=history.distance[pending];
    const HostTarget& oldLight=history.light[1-pending];
    const HostTarget& oldDistance=history.distance[1-pending];
    const auto bind=[&](HostPass& pass){
        pass.rows=rows;pass.rowCount=166;
        for(auto& texture:pass.textures)texture={lighting.zero->view};   // every declared sampler needs a valid view
        pass.textures[0]=lighting.receiverDepth(frame);   // Depth is binding 0 in every table
    };
    if(distanceFromNormals){
        HostPass pass;
        pass.name="world distance";pass.code=nlvk::worldDistance().code;pass.bytes=nlvk::worldDistance().bytes;
        pass.target=&writeDistance;bind(pass);
        if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return history.valid=false;
        HostPass removal;
        removal.name="removal smooth";removal.code=nlvk::removalSmooth().code;removal.bytes=nlvk::removalSmooth().bytes;
        removal.target=smooth;bind(removal);
        removal.textures[removalSmooth::BaselineLighting]={lighting.baseline->view};
        removal.textures[removalSmooth::Scene]={(scene?scene:lighting.zero)->view};
        removal.textures[removalSmooth::AmbientOcclusion]={ao->view};
        removal.textures[removalSmooth::NormalBuffer]={lighting.normals->view};
        removal.textures[removalSmooth::LightingBuffer]={lighting.raw->view};
        removal.textures[removalSmooth::CurrentDistance]={writeDistance.view};   // point, clamp
        if(!hostDraw(dev,cb,frame,removal,nlvk::Family::Other))return history.valid=false;
    }
    HostPass pass;
    const auto temporal=distanceFromNormals?nlvk::temporalLightOnly():nlvk::temporalLight();
    pass.name="temporal light";pass.code=temporal.code;pass.bytes=temporal.bytes;
    pass.target=&writeLight;
    // The distance MRT stays unbound when the distance pass ran (WorldNormals produced it); else TemporalLight writes it.
    if(!distanceFromNormals)pass.more[0]=&writeDistance;
    bind(pass);
    pass.textures[temporalLight::LightingBuffer]={lighting.raw->view};
    pass.textures[temporalLight::BaselineLighting]={lighting.baseline->view};
    pass.textures[temporalLight::Scene]={(scene?scene:lighting.zero)->view};
    pass.textures[temporalLight::AmbientOcclusion]={ao->view};
    pass.textures[temporalLight::NormalBuffer]={lighting.normals->view};
    if(distanceFromNormals)pass.textures[temporalLight::CurrentDistance]={writeDistance.view};
    pass.textures[temporalLight::SmoothedLighting]={(smooth?smooth:lighting.raw)->view};
    pass.textures[temporalLight::DepthHistory]={oldDistance.view};                 // point
    pass.textures[temporalLight::LightHistory]={oldLight.view,true};               // bilinear reprojection, clamp
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return history.valid=false;

    // publish: the slot just written is the produced one.
    history.distanceFrame[pending]=dev->skyTextures.worldPasses.load(std::memory_order_relaxed);
    history.contactShadows=settings.contactShadows;
    history.next=1-pending;history.valid=true;history.lighting=true;++history.produced;
    std::memcpy(history.view,state.view,sizeof history.view);
    std::copy(camera,camera+3,history.camera);
    std::snprintf(history.map,sizeof history.map,"%s",state.map);
    lighting.light=&writeLight;lighting.distance=&writeDistance;

    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    const int key=int(accepted)|int(distanceFromNormals)<<1;
    if(!history.logged||(NorthlightDiagnostics::enabled()&&(key!=history.logKey||(present&&present%600==0)))){
        history.logged=true;history.logKey=key;
        logf("LIGHTHISTORY %s removal=%d distance=%s",accepted?"accepted":"reset",int(distanceFromNormals),
             distanceFromNormals?"normals":"temporal");
    }
    return true;
}
