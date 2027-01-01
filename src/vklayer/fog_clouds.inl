// The camera's smoothed dense/lush zone and the cloud wind. D3D9 smooths these every frame
// (world_atmosphere_frame.inl:91-100). Call it once a frame.
struct FogCloudZone{
    bool valid=false;
    float dense=0.f,lush=0.f;
    NorthlightFogClouds::Wind wind;
};
FogCloudZone fogCloudZone(Device* dev,const nlvk::FrameState& state,const NorthlightRegionalFog::Field& terrain,
                          const NorthlightWeatherEffects::Frame& climate){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Fog);
    using namespace NorthlightRegionalFog;
    using namespace NorthlightFogClouds;
    FogCloudZone out;
    std::lock_guard<std::mutex> guard(frameLock);
    const auto now=GetTickCount64();
    const bool reset=!dev->fogCloudTick||now-dev->fogCloudTick>2000||dev->fogCloudMap!=state.map;
    // An orbit can put the eye over an untagged building cell while the
    // road ahead is outdoors. Keep the last lushness as D3D9 does and let
    // the shader reject unsupported ground at each sample along the ray.
    const auto zone=cloudZone(&terrain,state.position,reset?1.f:dev->fogCloudLush);
    const float denseTarget=zone.dense,lushTarget=zone.lush;
    if(reset){
        dev->fogCloudTick=now;dev->fogCloudMap=state.map;
        dev->fogCloudDense=denseTarget;dev->fogCloudLush=lushTarget;
    }
    const float dt=float(now-dev->fogCloudTick)*.001f;
    dev->fogCloudTick=now;
    smoothDensePair(dev->fogCloudDense,denseTarget,dev->fogCloudLush,lushTarget,dt);
    dev->fogCloudWind.advance(dt,climate.fog);
    out.valid=true;out.dense=dev->fogCloudDense;out.lush=dev->fogCloudLush;out.wind=dev->fogCloudWind;
    return out;
}

// What the clouds are made of this frame, for the direct view and for their reflection in water.
struct FogCloudInputs{
    const std::shared_ptr<const NorthlightRegionalFog::Field>& terrain;
    const NorthlightWeatherEffects::Frame& climate;
    const FogCloudZone& zone;
    const nlvk::FogFrame* fog=nullptr;
    const FogShaftInputs* shafts=nullptr;
};

// The rows and textures of the cloud march. `rows` must outlive the pass. False when there is no cloud to draw.
bool prepareFogClouds(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                      const FogCloudInputs& in,float (&rows)[112][4],HostPass& pass,float& coverage){
    using namespace NorthlightRegionalFog;
    using namespace NorthlightFogClouds;
    const auto& [snapshot,climate,zone,fogFrame,shafts]=in;
    if(!zone.valid||!snapshot)return false;
    const auto& terrain=*snapshot;
    const float dense=zone.dense,lush=zone.lush;
    Wind wind=zone.wind;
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
    const auto field=uploadFogTerrain(dev,cb,f,snapshot);
    if(!field)return false;
    const auto& p=state.projection;
    const auto& key=f.world.key;
    NorthlightEffectRegisters::cameraRows({key.w,key.h,p.px,p.py,p.nearZ,p.farZ,0.f,s.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[7][1]=1.f;
    std::copy_n(state.lightDirection,3,rows[16]);
    rows[16][3]=1.f;
    const auto linear=NorthlightColor::decode;
    const float fog[]={linear(state.fog.r),linear(state.fog.g),linear(state.fog.b)};
    colour(fog,state.fog.on,night,rows[18]);
    for(unsigned i=0;i<3;++i){
        rows[17][i]=linear(state.direct[i])*climate.shaftGain();
        rows[18][i]=std::max(rows[18][i],linear(state.ambient[i])*.35f);
    }
    rows[31][0]=terrain.originX;rows[31][1]=terrain.originY;rows[31][2]=Spacing;rows[31][3]=night;
    shaderConstants(cloud,&rows[59]);
    float forest;
    const auto& medium=fogFrame?fogFrame->medium:NorthlightImportedFog::Medium{1.f,1.f,1.f};
    rows[59][3]=NorthlightAtmosphere::air(night,medium.airDensity,medium.heightScale,rows[32],forest,climate.airExtinction()*damping);
    rows[111][2]=medium.fogStrength; // RegionalField.glsl scales the cloud ground fog by it
    const auto heights=globalHeightBounds(terrain);
    rows[19][0]=heights[0]-.25f;rows[19][1]=heights[1]+rows[62][0]+.25f;rows[19][2]=NorthlightAtmosphere::scatterCeiling(hostFloatScene(f));
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.textures[13]={field};pass.textures[14]=noise;
    if(fogFrame&&shafts){
        // D3D9 lights the clouds with the first source only (bindSource(firstSource)): its direction, colour and shadow
        // maps. With Godrays off c16.w is 0 and the clouds keep their ambient term alone.
        const auto binding=bindFogShadowSources(f,pass,rows,*shafts,*fogFrame,s,false);
        fogShaftLight(rows,*shafts,*fogFrame,s,binding,climate,NorthlightAtmosphere::ShaftGain);
    }
    coverage=cloud.coverage;
    return true;
}

bool drawFogClouds(Device* dev,VkCommandBuffer cb,HostFrame& f,const nlvk::FrameState& state,const nlvk::AoSettings& s,
                   const FogCloudInputs& clouds,const FogReceivers& receivers,const HostTarget& effect){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Fog);
    float rows[112][4]{},coverage=0.f;
    HostPass pass;
    pass.name="fog clouds";pass.code=AtmosphereVolumeClouds_frag_spv;pass.bytes=sizeof AtmosphereVolumeClouds_frag_spv;
    if(!prepareFogClouds(dev,cb,f,state,s,clouds,rows,pass,coverage)||!drawAtmospherePass(dev,cb,f,pass,receivers,effect))return false;
    if(!dev->fogCloudsActive.exchange(true))logf("FOGCLOUDS active map=%s coverage=%.3f density=%u",state.map,coverage,s.fogCloudDensity);
    return true;
}
