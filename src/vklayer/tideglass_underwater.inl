struct TideglassCamera {
    WaterHostLiquidKind camera=WaterHostLiquidUnknown;
    float depth=0;
    const char* source="none";
    bool dry=false;
};

TideglassCamera underwaterCamera(Device* dev,const nlvk::FrameState& frame,const nlvk::AoSettings& settings){
    using namespace NorthlightTideglassX64;
    if((!settings.tideglassUnderwater&&!settings.tideglassSurface&&!settings.wantsMagmaReceiver())||
       settings.debug||!settings.masks||!frame.camera||!frame.sky||!frame.projectionLive)return {};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* medium=std::getenv("NORTHLIGHT_TEST_UNDERWATER")){
        if(std::strcmp(medium,"water")==0)return {WaterHostLiquidWater,4.f,"fixture"};
        if(std::strcmp(medium,"slime")==0)return {WaterHostLiquidSlime,4.f,"fixture"};
        return {};
    }
    if(std::getenv("NORTHLIGHT_TEST_WATER_SCENE"))return {WaterHostLiquidUnknown,0,"fixture",true};
#endif
    const auto base=NorthlightX64World::worldImage().base;
    if(!base)return {};
    const auto& layout=waterLayout();
    unsigned id=0;
    if(layout.cameraType&&read(base+layout.cameraType,id)){
        if(!id)return {WaterHostLiquidUnknown,0,"client",true};
        if(layout.liquid){
            Inputs input;
            readCameraLiquid(base,layout,liquidTypes(base,layout),input);
            if(input.camera==WaterHostLiquidWater||input.camera==WaterHostLiquidSlime)return {input.camera,input.depth,"client"};
            if(input.camera!=WaterHostLiquidUnknown)return {};
        }
    }

    std::lock_guard<std::mutex> g(hostLock);
    auto* archive=tideglassLiquidArchive(dev);
    if(!archive)return {};
    float depth=0;
    const auto kind=WaterHostLiquidKind(archive->sample(frame.map,frame.position,depth));
    if((kind==WaterHostLiquidWater||kind==WaterHostLiquidSlime)&&std::isfinite(depth)&&depth>0&&depth<=1024.f)
        return {kind,depth,"archive"};
    return {};
}

bool drawTideglassUnderwater(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                            const nlvk::AoSettings& settings,const TideglassCamera& camera,const HostTarget& effect){
    if(!settings.water)return false;
    const auto& config=settings.water->config;
    const bool slime=camera.camera==WaterHostLiquidSlime;
    const auto& slimeStyle=config.slimeStyle;
    const auto& world=frame.world;
    const auto* scene=hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass);
    if(!scene)return false;
    auto& empty=dev->host.underwaterEmpty;
    {
        std::lock_guard<std::mutex> g(hostLock);
        constexpr uint8_t black=0;
        if(!empty.tried)hostCreateImmutableR8(dev,empty,&black,1,1,1,false);
    }
    const auto neutral=hostImmutableTexture(dev,cb,empty,nlvk::Family::Tideglass,"underwater optional inputs");
    if(!neutral.view)return false;

    float c[68][4]{};
    auto set=[&](unsigned slot,float x,float y,float z,float w){c[slot][0]=x;c[slot][1]=y;c[slot][2]=z;c[slot][3]=w;};
    auto rgb=[&](unsigned slot,const float* color,float w){set(slot,color[0],color[1],color[2],w);};
    const auto& p=state.projection;
    const float a=settings.depthMax*p.farZ/(p.farZ-p.nearZ);
    set(0,0,0,float(world.key.w),float(world.key.h));set(1,1.f/world.key.w,1.f/world.key.h,0,0);
    set(2,p.px,p.py,0,0);set(3,a,-p.nearZ*a,settings.depthMax,1);
    std::memcpy(c[4],state.inverseView,64);c[8][3]=1;
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
        c[16+i][j]=state.inverseView[j*4+i];c[19][j]-=state.position[i]*c[16+i][j];
    }
    c[19][3]=1;
    set(9,nlvk::liquidSeconds(config.testSeconds,GetTickCount64()),slime?slimeStyle.waveStrength:config.waveStrength,
        slime?slimeStyle.foamStrength:config.foamStrength,slime?slimeStyle.clarity:config.clarity);
    set(10,slime?slimeStyle.reflection:config.reflection,config.specular,slime?slimeStyle.stockTint:config.stockTint,0);
    rgb(11,state.lightDirection,std::clamp((state.lightDirection[2]+.1f)/.25f,0.f,1.f));
    rgb(12,state.direct,1);rgb(13,state.ambient,1);set(14,state.fog.r,state.fog.g,state.fog.b,1);
    const auto [fogStart,fogEnd]=NorthlightWater::fogRange(state.fog.x,state.fog.y,p.farZ);
    set(15,fogStart,fogEnd,1,slime?slimeStyle.waveSpeed:config.waveSpeed);rgb(20,state.direct,1);
    const float gradientDepth=slime?slimeStyle.gradientDepth:config.gradientDepth;
    const float daylight=1-NorthlightRegionalFog::nightFactor(state.dayFraction);
    rgb(21,slime?slimeStyle.shallowColor:config.shallowColor,p.farZ);
    rgb(22,slime?slimeStyle.deepColor:config.deepColor,gradientDepth);
    set(23,slime?config.slimeVisibility:config.underwaterVisibility,slime?slimeStyle.foamDepth:1.4f,
        slime?slimeStyle.stockRelief:0,daylight);
    constexpr float foam[3]={.95f,.95f,.95f};
    rgb(24,slime?slimeStyle.foamColor:foam,slime?slimeStyle.foamGlow:0);
    set(25,slime?slimeStyle.surfaceTransmission:1,slime?slimeStyle.insideBrightness:1,
        slime?slimeStyle.nearReflection:config.nearReflection,config.reflectionRamp);
    set(27,1,1,config.scatter,slime?slimeStyle.waveCrestShape:config.waveCrestShape);
    rgb(28,slime?config.slimeInsideDeepColor:config.abyssColor,slime?slimeStyle.abyssDepth:config.abyssDepth);
    set(29,slime?config.slimeWindow:config.underwaterWindow,0,slime?config.slimeGlancingMirror:config.underwaterGlancingMirror,slime?1.f:0.f);
    if(slime)rgb(30,config.slimeInsideColor,1);
    set(32,slime?slimeStyle.surfaceDeepness:config.surfaceDeepness,0,0,config.rainRingStrength);
    set(33,config.surfaceBlur,config.surfaceVeil,slime?slimeStyle.waveCrestSharpness:config.waveCrestSharpness,config.openWaterFoam);
    c[45][3]=-1;set(47,0,1,0,1+config.openWaterCrestFoam);
    const auto underwaterLight=TideglassUnderwater::lighting(!slime,camera.depth,gradientDepth,config.underwaterDaylight?daylight:0.f);
    set(66,0,0,underwaterLight.daylight,underwaterLight.distanceAsDepth);
    set(67,1,state.position[2]+camera.depth,0,0);

    HostPass pass;
    pass.name="Tideglass underwater";pass.code=tideglass_underwater_spv;pass.bytes=sizeof tideglass_underwater_spv;
    pass.rows=c;pass.rowCount=std::size(c);
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    std::fill(std::begin(pass.textures),std::end(pass.textures),neutral);
    pass.textures[0]=pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view,true};pass.textures[3]={scene->view};
    pass.textures[15]={effect.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    static std::atomic<unsigned> logged{0};
    const unsigned bit=slime?2u:1u;
    if(!(logged.fetch_or(bit,std::memory_order_relaxed)&bit))
        logf("TIDEGLASS underwater active medium=%s depth=%.2f source=%s",slime?"slime":"water",camera.depth,camera.source);
    record(cb,"NORTHLIGHT_TIDEGLASS_UNDERWATER_PASS");
    return true;
}
