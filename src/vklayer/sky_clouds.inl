// Included after the effect host, inside the Vulkan layer's namespace.
#include "sky_clouds.h"
#include "sky_cloud_volume.h"

bool drawSkyCloudVolume(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const HostTarget& water,const HostTarget& effect,
                        const NorthlightCelestial::Context& orbit,double seconds){
    if(frame.world.colorFormat!=VK_FORMAT_B8G8R8A8_UNORM||!state.cloudBands.valid||!state.cloudWeather.frameSerial)return false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_VKLAYER_SKYCLOUD_VOLUME_UNAVAILABLE"))return false;
#endif
    auto& volume=dev->host.skyCloudVolume;
    constexpr int sizes[]={64,32};
    float gathered=0;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!volume.requested){
            volume.requested=true;
            try {
                for(unsigned i=0;i<2;++i)volume.generation[i]=std::async(std::launch::async,[i,size=sizes[i]]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    return CloudNoise::VolumeLevels(size,i==0);
                });
            } catch(const std::exception&){return false;}
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            for(auto& generation:volume.generation)generation.wait();
#endif
        }
        if(!volume.usable){
            for(auto& generation:volume.generation)
                if(!generation.valid()||generation.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
            try {
                for(unsigned i=0;i<2;++i){
                    const auto levels=volume.generation[i].get();
                    const uint8_t* pixels[7]{};
                    for(size_t mip=0;mip<levels.size();++mip)pixels[mip]=levels[mip].data();
                    const auto size=uint32_t(sizes[i]);
                    if(!hostCreateImmutable(dev,volume.textures[i],pixels,uint32_t(levels.size()),size,size,size,
                                            VK_FORMAT_R8G8B8A8_UNORM,4,true))return false;
                }
                volume.usable=true;
            } catch(const std::exception&){return false;}
        }
        gathered=volume.weather.update(state.cloudWeather,state.map);
    }
    const auto shape=hostImmutableTexture(dev,cb,volume.textures[0],"sky cloud shape upload");
    const auto detail=hostImmutableTexture(dev,cb,volume.textures[1],"sky cloud detail upload");
    if(!shape.view||!detail.view)return false;

    constexpr float yardsToKm=.0009144f;
    const float wind=float(std::fmod(seconds*.024,720.));
    float rows[169][4]{};
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({frame.world.key.w,frame.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,settings.depthMax},
                                         state.inverseView,rows);
    rows[160][0]=state.position[0]*yardsToKm;
    rows[160][1]=state.position[1]*yardsToKm;
    rows[160][2]=.25f+std::max(state.position[2],0.f)*yardsToKm;
    const float cover=NorthlightCloudAppearance::coverage(state.cloudBands.density,state.storm,gathered);
    rows[161][0]=std::clamp(cover*(float(settings.skyCloudCoverage)/32.f),0.f,1.f);
    rows[162][0]=wind*.95f;rows[162][1]=wind*.31f;
    const bool moon=orbit.moonWeight>orbit.sunWeight;
    const auto* tint=moon?orbit.moonColor:orbit.sunColor;
    for(unsigned i=0;i<3;++i)rows[163][i]=std::clamp(.17f+.83f*tint[i],0.f,1.f);
    rows[163][3]=35.f;
    rows[164][0]=1.f;
    std::copy_n(moon?orbit.moon.direction:orbit.sun.direction,3,rows[165]);
    std::copy_n(state.cloudBands.lit,3,rows[166]);
    std::copy_n(state.cloudBands.shade,3,rows[167]);
    std::copy_n(state.cloudBands.sun,3,rows[168]);
    HostPass pass;
    pass.name="volumetric sky clouds";pass.code=sky_cloud_volume_spv;pass.bytes=sizeof sky_cloud_volume_spv;
    pass.rows=rows;pass.rowCount=169;pass.blend=hostBlendAlpha();
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]=shape;pass.textures[3]={water.view};pass.textures[4]={effect.view};pass.textures[5]=detail;
    if(!hostDraw(dev,cb,frame,pass))return false;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("SKYCLOUDS volumetric active shape=64 detail=32 authored=%d weather=%s cover=%.4f",
        int(state.cloudBands.valid),NorthlightWeather::kindName(state.cloudWeather.kind),rows[161][0]);
    return true;
}

bool drawSkyClouds(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,const HostTarget& water,const HostTarget& effect){
    NorthlightCelestial::Context orbit;
    if(!NorthlightCelestial::fromWorldClock(state.dayFraction,state.map,orbit))return false;
    if(!NorthlightCelestial::resolveRendererSky(orbit,state.direct,settings.foreverCelestial,state.map).valid)return false;

    double seconds=GetTickCount64()*.001;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE"))
        seconds=std::strcmp(pose,"sky-clouds-later")==0?120.:0.;
#endif
    if(settings.skyCloudVolume&&drawSkyCloudVolume(dev,cb,frame,state,settings,water,effect,orbit,seconds))return true;

    auto& atlas=dev->host.skyCloudAtlas;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        constexpr unsigned size=NorthlightMoonClouds::Size;
        if(!atlas.tried&&!hostCreateImmutableR8(dev,atlas,NorthlightMoonClouds::atlas().data(),size,size,1,true))return false;
    }
    const auto texture=hostImmutableTexture(dev,cb,atlas,"sky cloud atlas upload");
    if(!texture.view)return false;

    float rows[166][4]{};
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({frame.world.key.w,frame.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,settings.depthMax},
                                         state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[160][0]=.01f*settings.skyCloudCoverage;
    rows[160][1]=std::strcmp(state.map,"Northrend")==0?1050.f:520.f;
    rows[160][2]=float(std::fmod(seconds*.0015,1.));
    rows[160][3]=float(std::fmod(seconds*.0007,1.));
    std::copy_n(orbit.moon.direction,3,rows[161]);
    std::copy_n(orbit.moonWeight>orbit.sunWeight?orbit.moonColor:orbit.sunColor,3,rows[162]);
    std::copy_n(orbit.sun.direction,3,rows[165]);
    rows[165][3]=orbit.sunWeight;

    HostPass pass;
    pass.name="sky clouds";pass.code=sky_clouds_spv;pass.bytes=sizeof sky_clouds_spv;
    pass.rows=rows;pass.rowCount=166;pass.blend=hostBlendScaleDestination();
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]=texture;pass.textures[3]={water.view};pass.textures[4]={effect.view};
    return hostDraw(dev,cb,frame,pass);
}
