// D3D9's light history (src/world/world_light_history.h), step 6 of the lights-gi plan: the half-resolution lighting buffer is
// smoothed (RemovalSmooth, when a shadowed sun makes the distance pass run) and accumulated over frames (TemporalLight) into
// two ping-pong slots of {light RGBA16F, distance R32F}. Steps 7 and 8 read the produced light. The history lives on the
// device. World framebuffers of the same size share and pin one bank of images.

// The local-light accumulation target starts at zero. Temporal histories
// instead bind current inputs until their first submitted write.
bool lightHistoryClear(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& target){
    HostPass pass;
    pass.name="light history clear";pass.code=effect_copy_frag_spv;pass.bytes=sizeof effect_copy_frag_spv;
    pass.target=&target;pass.clearTarget=true;
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.blend.colorWriteMask=0;
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Other);
}

nlvk::TemporalHistory::Snapshot* temporalRecording(Device* dev,VkCommandBuffer cb,HostFrame& frame,uint64_t serial){
    if(!serial||frame.world.key.owner!=cb||frame.skippedHistoryFrame==serial)return nullptr;
    const auto* list=replayListOf(cb);
    std::lock_guard<std::mutex> guard(hostLock);
    const auto& key=frame.world.key;
    auto* recording=dev->host.temporal.begin(dev,cb,list&&list->oneTime,
        {frame.sourceFramebuffer,frame.sourcePass,key.color,key.depth,frame.world.colorImage,key.depthImage});
    // Lighting and both fog variants must make one admission decision.
    if(!recording)frame.skippedHistoryFrame=serial;
    return recording;
}

// A bank has an allocation serial since the driver may recycle view handles.
// Reset the write index before looking up an image in a different bank.
template<class History>
bool historyWriteTargets(Device* dev,HostHistoryImages& images,History& history,HostTarget* colors,bool distance){
    if(history.bank!=images.id){
        history={};
        history.bank=images.id;
    }
    auto* color=colors?&colors[history.next]:nullptr;
    auto* depth=distance?&images.distance[history.next]:nullptr;
    if((!color||color->view)&&(!depth||depth->view))return true;
    std::lock_guard<std::mutex> guard(hostLock);
    using NorthlightTemporalTargets::Plane;
    return NorthlightTemporalTargets::ensure(color,depth,
        [](const HostTarget& t){return t.view!=VK_NULL_HANDLE;},
        [&](HostTarget& t,Plane p){
            const auto format=p==Plane::Color?VK_FORMAT_R16G16B16A16_SFLOAT:VK_FORMAT_R32_SFLOAT;
            return hostImage(dev,images.w,images.h,format,t);
        },[&](HostTarget& t){hostFreeImage(dev,t);});
}

// Distance, RemovalSmooth and TemporalLight over the lighting buffer drawn this frame; publishes the slot on success and exposes
// it through `lighting.light` / `lighting.distance`. False (history invalidated) when a target or pass is unavailable.
bool drawLightHistory(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                      const nlvk::SkyFrame& sky,WorldLightingFrame& lighting){
    using namespace nlvk::worldlighting;
    auto* recording=temporalRecording(dev,cb,frame,state.serial);
    const uint32_t half_w=lighting.raw->w,half_h=lighting.raw->h;
    auto* images=recording?hostHistoryBank(dev,frame,half_w,half_h):nullptr;
    if(recording&&(!images||!historyWriteTargets(dev,*images,recording->light,images->light,true))){
        if(images)logf("LIGHTHISTORY targets unavailable %ux%u",images->w,images->h);
        frame.skippedHistoryFrame=state.serial;
        recording=nullptr;
    }
    nlvk::TemporalHistory::Light currentOnly;
    auto& history=recording?recording->light:currentOnly;

    float camera[3]={state.position[0],state.position[1],state.position[2]};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Test knob: the camera jumps by this many yards (along x) on the fourth published frame, for the reset case.
    if(const char* jump=getenv("NORTHLIGHT_TEST_LIGHT_HISTORY_JUMP");jump&&history.produced==3)camera[0]+=float(std::atof(jump));
#endif
    const unsigned pending=history.next,previous=1-pending;
    const bool accepted=history.distance[previous].precedes(state.serial,lighting.bottom!=nullptr)&&
        history.contactShadows==settings.contactShadows&&
        nlvk::lightHistoryAccepts(history.valid,true,true,!std::strcmp(history.map,state.map),
                                  history.camera,camera,settings.debug);
    const bool skyDual=settings.skyParity&&sky.valid;
    const float w0=skyDual?std::max(sky.sourceWeights[0],0.f):1.f;
    const float w1=skyDual?std::max(sky.sourceWeights[1],0.f):0.f;
    const float drawnSum=w0+w1;
    // normalsProduceDistance = lightingNeeded && applyDirectionalShadows && c30.y>0 (world_renderer.h:4632).
    const bool distanceFromNormals=lighting.shadowed&&(!skyDual||drawnSum>.001f);

    const auto* ao=lighting.ambient=worldLightingTexel(dev,cb,frame,NorthlightScreenNeutral::Ambient);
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

    const HostTarget *writeLight=nullptr,*writeDistance=nullptr;
    if(recording){
        writeLight=&images->light[pending];
        writeDistance=&images->distance[pending];
    }else{
        // The composite needs both outputs even without temporal reuse.
        // Lighting frames are private to the primary command buffer.
        std::lock_guard<std::mutex> guard(hostLock);
        writeLight=hostTarget(dev,frame,"current light",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
        writeDistance=hostTarget(dev,frame,"current distance",half_w,half_h,VK_FORMAT_R32_SFLOAT);
        if(!writeLight||!writeDistance)return false;
    }
    const auto bind=[&](HostPass& pass){
        pass.rows=rows;pass.rowCount=166;
        for(auto& texture:pass.textures)texture={lighting.zero->view};   // every declared sampler needs a valid view
        pass.textures[0]=lighting.receiverDepth(frame);   // Depth is binding 0 in every table
    };
    if(distanceFromNormals){
        HostPass pass;
        pass.name="world distance";pass.code=nlvk::worldDistance().code;pass.bytes=nlvk::worldDistance().bytes;
        pass.target=writeDistance;bind(pass);
        if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return history.valid=false;
        HostPass removal;
        removal.name="removal smooth";removal.code=nlvk::removalSmooth().code;removal.bytes=nlvk::removalSmooth().bytes;
        removal.target=smooth;bind(removal);
        removal.textures[removalSmooth::BaselineLighting]={lighting.baseline->view};
        removal.textures[removalSmooth::Scene]={(scene?scene:lighting.zero)->view};
        removal.textures[removalSmooth::AmbientOcclusion]={ao->view};
        removal.textures[removalSmooth::NormalBuffer]={lighting.normals->view};
        removal.textures[removalSmooth::LightingBuffer]={lighting.raw->view};
        removal.textures[removalSmooth::CurrentDistance]={writeDistance->view};   // point, clamp
        if(!hostDraw(dev,cb,frame,removal,nlvk::Family::Other))return history.valid=false;
    }
    HostPass pass;
    const auto temporal=distanceFromNormals?nlvk::temporalLightOnly():nlvk::temporalLight();
    pass.name="temporal light";pass.code=temporal.code;pass.bytes=temporal.bytes;
    pass.target=writeLight;
    // The distance MRT stays unbound when the distance pass ran (WorldNormals produced it); else TemporalLight writes it.
    if(!distanceFromNormals)pass.more[0]=writeDistance;
    bind(pass);
    pass.textures[temporalLight::LightingBuffer]={lighting.raw->view};
    pass.textures[temporalLight::BaselineLighting]={lighting.baseline->view};
    pass.textures[temporalLight::Scene]={(scene?scene:lighting.zero)->view};
    pass.textures[temporalLight::AmbientOcclusion]={ao->view};
    pass.textures[temporalLight::NormalBuffer]={lighting.normals->view};
    if(distanceFromNormals)pass.textures[temporalLight::CurrentDistance]={writeDistance->view};
    pass.textures[temporalLight::SmoothedLighting]={(smooth?smooth:lighting.raw)->view};
    pass.textures[temporalLight::DepthHistory]={accepted?images->distance[previous].view:lighting.zero->view};
    pass.textures[temporalLight::LightHistory]={accepted?images->light[previous].view:lighting.raw->view,true};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return history.valid=false;

    lighting.light=writeLight;lighting.distance=writeDistance;
    if(!recording)return true;
    // Visible to later passes in this primary. Submission publishes all metadata together.
    recording->lastBank=images->id;
    history.distance[pending]={state.serial,lighting.bottom!=nullptr};
    history.contactShadows=settings.contactShadows;
    history.next=previous;history.valid=true;++history.produced;
    std::memcpy(history.view,state.view,sizeof history.view);
    std::copy(camera,camera+3,history.camera);
    std::snprintf(history.map,sizeof history.map,"%s",state.map);

    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    const int key=int(accepted)|int(distanceFromNormals)<<1;
    if(!history.logged||(NorthlightDiagnostics::enabled()&&(key!=history.logKey||(present&&present%600==0)))){
        history.logged=true;history.logKey=key;
        logf("LIGHTHISTORY %s removal=%d distance=%s",accepted?"accepted":"reset",int(distanceFromNormals),
             distanceFromNormals?"normals":"temporal");
    }
    return true;
}
