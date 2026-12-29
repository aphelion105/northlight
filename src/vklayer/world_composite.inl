// D3D9's WorldComposite (src/world/world_composite.h draw, shaders/world_effects_composite.hlsl), step 8 of the lights-gi plan:
// the full-resolution pass that applies the shadow, GI and local light the earlier steps produced to the pre-AO scene copy.
// Everything the composite also owns on D3D9 (AO, bloom, fog, haze, NightBrightness, dither) is neutral here: the accepted AO and
// bloom passes run afterwards on a post-composite copy, and fog, haze and NightBrightness wait for their families.

// Draws the composite over the world colour from `scene` (the pre-AO copy). False when an input or the pass is unavailable;
// the world colour is then untouched.
// `marks`: the receiver levels this frame's draws marked in the stencil (receiver_marks.inl). The main composite then skips them and
// the unlit and room passes redraw them with WorldUnlitComposite/WorldPrelitComposite, as D3D9's room loop does (world_composite.h).
bool drawWorldComposite(Device* dev,VkCommandBuffer cb,HostFrame& frame,const WorldLightingFrame& lighting,const HostTarget& scene,const ReceiverFrame& marks,const nlvk::Fog& fog,
                        const HostTarget* effect=nullptr,const HostTarget* linearBase=nullptr,const HostTarget* hdrTarget=nullptr){
    namespace slot=nlvk::worldlighting::composite;
    if(!lighting.light||!lighting.distance||!lighting.baseline||!lighting.prelit||!lighting.zero)return false;
    // AmbientOcclusion: AO in .a, pre-weighted bloom in .rgb; (0,0,0,1) is D3D9's neutral (world_effects_geometry.hlsl:36).
    const HostTarget* ao=worldLightingTexel(dev,cb,frame,"world composite ao",{0.f,0.f,0.f,1.f});
    if(!ao)return false;

    // The lighting pass's rows (camera, ambient, shadow tuning, GridInfo) with the composite's neutral constants on top.
    float rows[166][4];
    std::memcpy(rows,lighting.rows,sizeof rows);
    std::fill_n(rows[19],3,0.f);                       // NightBrightness off (c19.rgb)
    rows[24][2]=0.f;                                   // PassInfo.z: the ordinary composite
    // The game's own fog is already in the scene colour. The composite must light only what is behind it.
    nlvk::legacyFogRows(fog,rows[25],rows[26]);
    const bool wet=lighting.bottom&&lighting.transmitted;
    std::fill_n(rows[30],4,0.f);
    rows[30][0]=wet?2.f:0.f;
    rows[155][0]=NorthlightUnlitReceiver::removableFill(lighting.roomLightRetention);
    std::fill_n(rows[34],4,0.f);                       // HorizonHaze off
    std::fill_n(rows[78],4,0.f);std::fill_n(rows[79],4,0.f);   // MaterialOcclusionInfo, EffectCoverageInfo
    // Alpha effects (webs, smoke) are already in the scene copy, fog included. Without the effect mask the composite relights them
    // as terrain and removes the fog they carry, and the fog pass then skips them because they are covered: they came out black.
    if(effect){
        rows[79][0]=1.f;
        rows[79][1]=hostFloatScene(frame)?1.f:0.f;     // The FP16 scene already carries emissive excess.
    }
    rows[80][0]=1.f;rows[80][1]=lighting.local?0.f:1.f;rows[80][2]=0.f;rows[80][3]=0.f;   // CompositeWork: no fog buffer; local light when drawn
    std::fill_n(rows[81],4,0.f);

    HostPass pass;
    // light_history publishes the current R32F MRT only after its draw.
    // The full-resolution center depth still comes from the current DSV.
    const bool grid=lighting.distance->view&&lighting.distance->w==lighting.light->w&&
        lighting.distance->h==lighting.light->h;
    const auto distance=NorthlightComposite::distancePasses(grid,false,false,true,true,
        NorthlightComposite::Fog::Separate,lighting.local!=nullptr);
    const bool hdr=hdrTarget!=nullptr;
    // Without a separate base the HDR composite uses its native linear
    // value for every pixel, including clear-depth sky.
    if(hdr&&!linearBase)rows[78][2]=2.f;
    const auto main=hdr?(wet?nlvk::worldWaterCompositeHdr():nlvk::worldCompositeHdr()):
        wet?nlvk::worldWaterComposite():distance.main?nlvk::worldCompositeDistance():nlvk::worldComposite();
    pass.name="world composite";pass.code=main.code;pass.bytes=main.bytes;
    pass.rows=rows;pass.rowCount=166;
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    for(auto& texture:pass.textures)texture={lighting.zero->view};   // every declared sampler needs a valid view
    pass.textures[slot::Depth]=lighting.receiverDepth(frame);
    pass.textures[slot::Scene]={scene.view};
    if(wet){
        pass.textures[slot::WaterMask]={lighting.bottom->view};
        pass.textures[slot::WaterDiffuse]={lighting.transmitted->view};
        pass.textures[slot::WaterBounce]={lighting.prelit->view};
    }
    if(effect)pass.textures[slot::EffectCoverage]={effect->view};
    pass.textures[slot::CurrentDistance]={lighting.distance->view};
    pass.textures[slot::LightingBuffer]={lighting.light->view};
    pass.textures[slot::BaselineLighting]={lighting.baseline->view};
    pass.textures[slot::PrelitDaylight]={lighting.prelit->view};
    pass.textures[slot::AmbientOcclusion]={ao->view};
    pass.textures[slot::CurrentLocalLighting]={(lighting.local?lighting.local:lighting.zero)->view};
    // The FP16 branch uses the uncompressed lamp and bounce path. Keep the
    // encoded scene separately for the shared fog and albedo reconstruction.
    namespace receiver=NorthlightUnlitReceiver;
    const bool marked=marks.levels&&frame.depthStencil;
    if(hdr){
        pass.textures[slot::HdrLinearBase]={linearBase?linearBase->view:scene.view};
        pass.target=hdrTarget;
        pass.blend.colorWriteMask=0xf;
        if(marked&&linearBase){
            HostPass seed;
            seed.name="hdr receiver base";seed.code=effect_copy_frag_spv;seed.bytes=sizeof effect_copy_frag_spv;
            seed.target=hdrTarget;seed.textures[0]={linearBase->view};
            if(!hostDraw(dev,cb,frame,seed,nlvk::Family::Hdr))return false;
        }
        if(marked)pass.loadTarget=true;
    }
    const unsigned rooms=marks.levels&((1u<<receiver::RoomLevelCount)-1);
    const bool unlit=(marks.levels&ReceiverUnlit)!=0;
    if(marked)pass.stencil={true,0x70,0};   // (stencil & 0x70) == 0: unmarked pixels
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Other))return false;
    if(!marked)return true;
    const uint32_t maskBits=uint32_t(receiver::roomStencilMask(rooms,unlit));
    bool ok=true;
    if(unlit){
        const auto unlitShader=hdr?nlvk::worldUnlitCompositeHdr():nlvk::worldUnlitComposite();
        pass.name="world unlit composite";pass.code=unlitShader.code;pass.bytes=unlitShader.bytes;
        pass.stencil={true,maskBits,uint32_t(receiver::Bit)};
        ok=hostDraw(dev,cb,frame,pass,nlvk::Family::Other);
    }
    const auto room=hdr?(wet?nlvk::worldWaterPrelitCompositeHdr():nlvk::worldPrelitCompositeHdr()):
        wet?nlvk::worldWaterPrelitComposite():distance.room?nlvk::worldPrelitCompositeDistance():nlvk::worldPrelitComposite();
    pass.name="world prelit composite";pass.code=room.code;pass.bytes=room.bytes;
    for(unsigned level=0;level<receiver::RoomLevelCount&&ok;++level)if(rooms&(1u<<level)){
        pass.stencil={true,maskBits,uint32_t(receiver::roomComposite(level,true,rows[81],lighting.roomLightRetention))};
        ok=hostDraw(dev,cb,frame,pass,nlvk::Family::Other);
    }
    if(!dev->marks.passLogged.exchange(true))logf("RECEIVERMARK composite rooms=%x unlit=%d ok=%d",rooms,int(unlit),int(ok));
    return ok;
}
