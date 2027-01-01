// D3D9's screen-lighting frame (src/world/world_screen_lighting.h), step 5 of the lights-gi plan: the half-resolution
// lighting buffer ("raw"), its baseline and the prelit daylight target, drawn by the shader entries compiled from D3D9's HLSL
// (world_lighting.h). The sun is the only source until the Sky family adds the moon. Later steps read these targets.

struct WorldLightingFrame {
    const HostTarget *raw=nullptr,*baseline=nullptr,*prelit=nullptr;
    const HostTarget *zero=nullptr,*white=nullptr,*ambient=nullptr;   // 1x1 neutral inputs
    const HostTarget* normals=nullptr;
    unsigned roomLightRetention=20;
    // Borrowed from Tideglass for this recording, published as a pair after its draw.
    const HostTarget *bottom=nullptr,*transmitted=nullptr;
    HostTexture receiverDepth(const HostFrame& frame)const{
        return bottom?HostTexture{bottom->view}:HostTexture{frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    }
    bool probes=false;                                // the GI draw succeeded with resident probes
    bool shadowed=false;                              // directional visibility was resolved this frame
    float rows[166][4]{};                             // the Regs rows the lighting pass used (light history extends them)
    const HostTarget *light=nullptr,*distance=nullptr;   // the produced light history and its distance (light_history.inl)
    const HostTarget* local=nullptr;                     // CurrentLocalLighting (local_lights.inl), null when no lamp was drawn
};

// The frame owns both the 1x1 image and its completion event. Discarding
// an unsubmitted recording leaves the clear pending on the next recording.
const HostTarget* worldLightingTexel(Device* dev,VkCommandBuffer cb,HostFrame& frame,NorthlightScreenNeutral::Kind kind){
    using namespace NorthlightScreenNeutral;
    static constexpr const char* names[Count]={"world lighting zero","world lighting white","world lighting ambient"};
    const auto owner=frame.world.key.owner;
    if(owner&&owner!=cb)return nullptr;
    auto& slot=frame.neutral[kind];
    const bool track=owner&&!dev->host.temporal.multipleQueues;
    const HostTarget* texel=track?slot.image:nullptr;
    if(!texel){
        std::lock_guard<std::mutex> guard(hostLock);
        texel=hostTarget(dev,frame,names[kind],1,1,VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        if(!texel)return nullptr;
        if(track)slot.image=texel;
    }
    if(track){
        if(slot.completion.resident(dev))return texel;
        if(slot.completion.state==HostFrame::UploadCompletion::Empty)slot.completion.restart(dev);
    }
    constexpr auto fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=texel->image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    dev->CmdPipelineBarrier(cb,fragment|transfer,transfer,0,0,nullptr,0,nullptr,1,&barrier);
    const auto color=texels[kind];
    const VkClearColorValue value{{color.rgb,color.rgb,color.rgb,color.alpha}};
    dev->CmdClearColorImage(cb,texel->image,barrier.newLayout,&value,1,&barrier.subresourceRange);
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,1,&barrier);
    if(track)slot.completion.record(dev,cb);
    return texel;
}

// The frame's world normals: slice 3's pass when it ran this frame, else the same pass over a fresh scene copy.
const HostTarget* worldLightingNormals(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                       const nlvk::AoSettings& settings,const StaticSunFrame& sun,const WorldLightingFrame& lighting){
    if(!lighting.bottom&&sun.normalsDrawn&&sun.normals)return sun.normals;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget* normals;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    const auto* scene=normals?hostSceneCopy(dev,cb,frame,nlvk::Family::Other,"scene","world lighting copy"):nullptr;
    if(!scene)return nullptr;
    float rows[80][4]{};
    const auto& projection=state.projection;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    const HostTarget* model=lighting.bottom?nullptr:sun.modelNormals;
    rows[79][0]=model?1.f:0.f;
    HostPass pass;
    pass.name="world normals";pass.code=world_normals_frag_spv;pass.bytes=sizeof world_normals_frag_spv;
    pass.target=normals;pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[0]={scene->view};
    pass.textures[1]=lighting.receiverDepth(frame);
    pass.textures[13]={model?model->view:scene->view};
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Other)?normals:nullptr;
}

// Draws raw, baseline and prelit. False (nothing the later steps can read) when a target or pass is unavailable; the caller
// then leaves the frame as the shadows apply left it.
bool drawWorldLighting(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                       const StaticSunFrame& sun,const ProbeGiFrame& probes,const nlvk::SkyFrame& sky,
                       const NorthlightWeatherEffects::Frame& climate,float underwaterScale,
                       const NorthlightMoonClouds::Field& moonClouds,const HostTarget& water,WorldLightingFrame& out){
    using namespace nlvk::worldlighting::lighting;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h,half_w=std::max(1u,width/2),half_h=std::max(1u,height/2);
    {
        std::lock_guard<std::mutex> guard(hostLock);
        out.raw=hostTarget(dev,frame,"world lighting raw",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
        out.baseline=hostTarget(dev,frame,"world lighting baseline",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
        out.prelit=hostTarget(dev,frame,"world lighting prelit",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!out.raw||!out.baseline||!out.prelit){
        logf("WORLDLIGHTING targets unavailable %ux%u",half_w,half_h);return false;
    }
    if(!out.zero)out.zero=worldLightingTexel(dev,cb,frame,NorthlightScreenNeutral::Zero);
    out.white=worldLightingTexel(dev,cb,frame,NorthlightScreenNeutral::White);
    out.normals=worldLightingNormals(dev,cb,frame,state,settings,sun,out);
    if(!out.zero||!out.white||!out.normals)return false;
    const bool skyDual=settings.skyParity&&sky.valid;
    // Entry by what this frame produced, never by the StaticShadows setting: D3D9 decides at runtime too.
    out.shadowed=sun.visibility&&sun.anyReady();

    // D3D9's rows (world_frame_constants.inl prepareFrameShaderBank, world_screen_lighting.h bindSource).
    float rows[NorthlightEffectRegisters::Rows][4]{};
    const auto& projection=state.projection;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);rows[6][3]=1.f;
    rows[2][1]=NorthlightShadowCascades::NearRadius;rows[2][3]=1.f/float(settings.shadow.sunMapSize());
    const float* ambient=skyDual?sky.renderAmbient:state.ambient;
    std::copy_n(ambient,3,rows[18]);
    rows[18][3]=nlvk::resolveTwilightFill(state,settings,sky,climate.ambientLift());
    rows[20][0]=float(NorthlightGI::probeLayout().atlas);
    rows[20][1]=settings.gi.on?.5f*float(settings.gi.strength)/60.f:0.f;
    rows[20][2]=nlvk::resolveShadowReceiverGain(settings.staticShadows,settings,sky);
    if(probes.ready){
        rows[19][3]=probes.spacing;rows[20][3]=1.f;   // GridOrigin.w: world probe spacing; GridInfo.w: the atlas is resident
        rows[82][0]=probes.columns;rows[82][1]=1.f/probes.width;rows[82][2]=1.f/probes.height;rows[82][3]=1.f/probes.columns;
    }
    rows[23][0]=state.position[0];rows[23][1]=state.position[1];rows[23][2]=state.position[2];
    rows[24][0]=NorthlightWorldMath::ShadowBiasWorld*NorthlightWorldMath::InverseShadowDepth;rows[24][1]=2.f;
    rows[24][3]=float(GetTickCount64()%1000000ull)*.001f;
    rows[27][2]=rows[24][3];
    const float* legacyDir=skyDual?state.lightDirection:(sun.sources[0].mapsReady&&sun.visibility?sun.sources[0].direction:state.lightDirection);
    std::copy_n(legacyDir,3,rows[28]);std::copy_n(state.direct,3,rows[29]);
    rows[35][0]=NorthlightWorldMath::InverseShadowDepth;
    rows[59][2]=nlvk::resolveShadowSoften(settings,climate.shadowSoften(),underwaterScale);
    out.roomLightRetention=settings.gi.roomLightRetention;
    rows[66][0]=settings.gi.prelitMix*.01f;rows[66][1]=settings.gi.brightness*.01f;
    rows[83][3]=1.f;
    NorthlightDirectionalShadow::Tuning(settings.staticShadows,settings.staticShadowSoftness,
                                        settings.staticShadowContactRadius).write(rows[115]);rows[115][3]=1.f;
    HostTexture cloudAtlas;
    if(skyDual){
        if(moonClouds.layer[0]>0.f){
            cloudAtlas=hostMoonCloudAtlas(dev,cb);
            if(cloudAtlas.view)std::copy_n(moonClouds.layer,4,rows[160]);
        }
        std::copy_n(moonClouds.moon,4,rows[161]);
        rows[164][0]=1.f-sky.nativeSkyVisibility[1];
        rows[164][1]=1.f-sky.nativeSkyVisibility[0];
        std::copy_n(moonClouds.sun,4,rows[165]);
    }else{
        std::copy_n(legacyDir,3,rows[165]);rows[165][3]=1.f;   // sky cloud sun direction and day share; the moon clouds stay zero
    }

    const unsigned firstSource=skyDual?nlvk::resolveFirstLightSource(sky):0u;
    constexpr VkPipelineColorBlendAttachmentState additiveBlend{
        VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
        VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,0xf};
    bool first=true;
    unsigned drawnSources=0;
    for(unsigned source=0;source<2;++source){
        if(!skyDual&&source>0)break;
        if(skyDual&&sky.sourceWeights[source]<=0.f&&source!=firstSource)continue;
        const auto& srcSun=sun.sources[source];
        const bool sourceShadowed=sun.visibility&&srcSun.mapsReady;
        const float* dir=sourceShadowed?srcSun.direction:(skyDual?sky.sourceDirections[source]:state.lightDirection);
        const float* color=skyDual?sky.sourceColors[source]:state.direct;
        std::memset(rows[7],0,sizeof(float)*4*8);
        if(sourceShadowed){
            rows[2][2]=srcSun.farRadius;
            std::memcpy(rows[7],srcSun.nearMatrix,sizeof srcSun.nearMatrix);
            if(srcSun.farMap)std::memcpy(rows[11],srcSun.farMatrix,sizeof srcSun.farMatrix);
            else rows[14][2]=2.f;   // no far map: every point lies beyond the depth range, which the receiver reads as lit
        }else{
            rows[2][2]=NorthlightShadowCascades::FarRadius;
            rows[10][2]=rows[14][2]=.5f;rows[10][3]=rows[14][3]=1.f;   // D3D9's neutral matrices pass the cover test
        }
        std::copy_n(dir,3,rows[16]);rows[16][3]=source==1u?1.f:0.f;
        std::copy_n(color,3,rows[17]);rows[17][3]=sourceShadowed?1.f:0.f;
        rows[164][2]=sourceShadowed&&settings.contactShadows?1.f:0.f;
        rows[27][0]=first?(skyDual?(1.f-sky.authoredFill):1.f):0.f;
        rows[27][1]=skyDual?sky.sourceWeights[source]:1.f;

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        nlvk::contactFixtureCoverage(rows,true);
#endif
        const auto entry=sourceShadowed?nlvk::worldLightingSoft():nlvk::worldLightingUnshadowed();
        HostPass pass;
        pass.name=source==1u?"world lighting moon":"world lighting";
        pass.code=entry.code;pass.bytes=entry.bytes;
        pass.rows=rows;pass.rowCount=165+1;
        pass.target=out.raw;
        pass.more[0]=first?out.baseline:nullptr;   // second source unbinds baseline via VK_ATTACHMENT_UNUSED so baseline is never doubled
        pass.more[1]=out.prelit;
        if(!first){
            pass.loadTarget=true;
            pass.blend=pass.moreBlend[0]=pass.moreBlend[1]=additiveBlend;
        }
        // Every declared sampler needs a valid view; the entry reads only what its table names and the constants enable.
        for(auto& texture:pass.textures)texture={out.zero->view};
        // Tideglass has already lit the bed under its water, so the sun must skip it. Lamps and GI don't.
        rows[30][0]=out.bottom?2.f:0.f;
        if(out.bottom||rows[164][2]>0)pass.textures[WaterMask]={out.bottom?out.bottom->view:water.view};
        pass.textures[Depth]=out.receiverDepth(frame);
        pass.textures[NormalBuffer]={out.normals->view};
        pass.textures[ActorVisibility]={out.white->view};
        pass.textures[DirectionalVisibility]={sourceShadowed?sun.visibility->view:out.white->view};
        if(cloudAtlas.view)pass.textures[SurfaceMoonCloudAtlas]=cloudAtlas;
        if(probes.ready){
            pass.textures[ProbeR]={probes.channel[0]};pass.textures[ProbeG]={probes.channel[1]};pass.textures[ProbeB]={probes.channel[2]};
            pass.textures[ProbeVisibility]={probes.channel[3]};pass.textures[ProbeMetadata]={probes.channel[4]};
            pass.textures[ProbePrevious]={probes.previous};pass.textures[LocalVisibility]={probes.local};
        }
        if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return false;
        first=false;
        ++drawnSources;
    }
    rows[30][0]=0.f;
    if(probes.ready){
        // WorldGI (world_screen_lighting.h): a second pass over the same buffers, additive, RGB only; the prelit target takes its own
        // correction. Each entry reads only what its own table names, so the pass reuses this frame's rows and probe views.
        namespace gi=nlvk::worldlighting::gi;
        const auto giEntry=probes.detail?nlvk::worldGIDetail():nlvk::worldGI();
        if(probes.detail)std::memcpy(rows[84],probes.detailWindow.data(),sizeof(probes.detailWindow));
        HostPass add;
        add.name="world GI";add.code=giEntry.code;add.bytes=giEntry.bytes;
        add.rows=rows;add.rowCount=165+1;
        add.target=out.raw;add.more[0]=out.prelit;add.loadTarget=true;
        add.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
                   VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
        add.moreBlend[0]={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,0xf};
        for(auto& texture:add.textures)texture={out.zero->view};
        add.textures[gi::Depth]=out.receiverDepth(frame);
        add.textures[gi::NormalBuffer]={out.normals->view};
        if(probes.detail)add.textures[gi::DetailProbes]={probes.detail};
        add.textures[gi::ProbeR]={probes.channel[0]};add.textures[gi::ProbeG]={probes.channel[1]};add.textures[gi::ProbeB]={probes.channel[2]};
        add.textures[gi::ProbeVisibility]={probes.channel[3]};add.textures[gi::ProbeMetadata]={probes.channel[4]};
        add.textures[gi::ProbePrevious]={probes.previous};add.textures[gi::LocalVisibility]={probes.local};
        if(!hostDraw(dev,cb,frame,add,nlvk::Family::Gi))return false;
        out.probes=true;
    }
    std::memcpy(out.rows,rows,sizeof out.rows);
    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    if(!dev->worldLightingLogged.exchange(true)||(present%600==0&&NorthlightDiagnostics::enabled()))
        logf("WORLDLIGHTING entry=%s sun=%d moon=%d sources=%u size=%ux%u contacts=%d",out.shadowed?"WorldLightingSoft":"WorldLightingUnshadowed",
             int(sun.sources[0].mapsReady&&sun.visibility),int(sun.sources[1].mapsReady&&sun.visibility),drawnSources,half_w,half_h,int(settings.contactShadows));
    return true;
}
