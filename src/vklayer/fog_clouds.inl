bool drawFogClouds(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                   const NorthlightRegionalFog::Field& terrain,const NorthlightWeatherEffects::Frame& climate,
                   const HostTarget& water,const HostTarget& effect){
    using namespace NorthlightRegionalFog;
    using namespace NorthlightFogClouds;
    const float x=(state.position[0]-terrain.originX)/Spacing,y=(state.position[1]-terrain.originY)/Spacing;
    if(x<0.f||y<0.f||x>=NorthlightRegionalFog::N-1||y>=NorthlightRegionalFog::N-1)return false;
    const unsigned cell=unsigned(y)*NorthlightRegionalFog::N+unsigned(x);
    const float tag=terrain.texels[cell].height;
    if(!(tag>0.f))return false;
    const float denseTarget=std::clamp((tag-2.5f)/2.5f,0.f,1.f),lushTarget=terrain.lush[cell]?1.f:0.f;
    float dense,lush;
    Wind wind;
    {
        std::lock_guard<std::mutex> guard(frameLock);
        const auto now=GetTickCount64();
        if(!dev->fogCloudTick||now-dev->fogCloudTick>2000||dev->fogCloudMap!=state.map){
            dev->fogCloudTick=now;dev->fogCloudMap=state.map;
            dev->fogCloudDense=denseTarget;dev->fogCloudLush=lushTarget;
        }
        const float dt=float(now-dev->fogCloudTick)*.001f;
        dev->fogCloudTick=now;
        smoothDensePair(dev->fogCloudDense,denseTarget,dev->fogCloudLush,lushTarget,dt);
        dev->fogCloudWind.advance(dt,climate.fog);
        dense=dev->fogCloudDense;lush=dev->fogCloudLush;wind=dev->fogCloudWind;
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE")){
        if(!std::strcmp(pose,"rain-clouds-later"))for(int step=0;step<120;++step)wind.advance(.1f,climate.fog);
    }
#endif
    if(climate.fog<=0.f&&lush<.01f)return false;
    Quantiles distribution;
    const auto noise=hostAtmosphereNoise(dev,cb,&distribution);
    if(!noise.view)return false;
    const float night=nightFactor(state.dayFraction),damping=denseZoneDamp(dense);
    const auto cloud=derive(1,unsigned(std::lround(s.fogCloudDensity*damping)),climate.fog,night,wind,state.position,&distribution,lush);
    if(!cloud.active)return false;
    const auto field=uploadFogTerrain(dev,cb,f,terrain);
    if(!field)return false;
    const auto& p=state.projection;
    const auto& key=f.world.key;
    float rows[112][4]{};
    NorthlightEffectRegisters::cameraRows({key.w,key.h,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[7][1]=1.f;
    std::copy_n(state.lightDirection,3,rows[16]);
    rows[16][3]=1.f;
    const auto linear=[](float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);};
    const float fog[]={linear(state.fog.r),linear(state.fog.g),linear(state.fog.b)};
    colour(fog,state.fog.on,night,rows[18]);
    for(unsigned i=0;i<3;++i){
        rows[17][i]=linear(state.direct[i])*climate.shaftGain();
        rows[18][i]=std::max(rows[18][i],linear(state.ambient[i])*.35f);
    }
    rows[31][0]=terrain.originX;rows[31][1]=terrain.originY;rows[31][2]=Spacing;rows[31][3]=night;
    rows[32][0]=.0055f+.0089f*night;rows[32][1]=.0037f+.00705f*night;rows[32][2]=64.f;rows[32][3]=48.f;
    shaderConstants(cloud,&rows[59]);
    rows[59][3]=.0017f+climate.airExtinction()*damping;
    const auto heights=globalHeightBounds(terrain);
    rows[19][0]=heights[0]-.25f;rows[19][1]=heights[1]+rows[62][0]+.25f;rows[19][2]=.38f;
    HostPass pass;
    pass.name="fog clouds";pass.code=AtmosphereVolumeClouds_frag_spv;pass.bytes=sizeof AtmosphereVolumeClouds_frag_spv;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[13]={field};pass.textures[14]=noise;
    if(!drawAtmospherePass(dev,cb,f,pass,water,effect))return false;
    if(!dev->fogCloudsActive.exchange(true))logf("FOGCLOUDS active map=%s coverage=%.3f density=%u",state.map,cloud.coverage,s.fogCloudDensity);
    return true;
}
