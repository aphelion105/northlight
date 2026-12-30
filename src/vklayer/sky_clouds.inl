// Included after the effect host, inside the Vulkan layer's namespace.
#include "sky_clouds.h"
#include "sky_cloud_volume.h"
#include "sky_cloud_light.h"

// The noise and rows 160 to 164 of sky_cloud_volume.hlsl. False while the volumetric clouds cannot be drawn.
bool skyCloudVolumeInputs(Device* dev,VkCommandBuffer cb,const HostFrame& frame,const nlvk::FrameState& state,
                          const nlvk::AoSettings& settings,double seconds,HostPass& pass,float (&rows)[169][4]){
    if(frame.world.colorFormat!=VK_FORMAT_B8G8R8A8_UNORM||!state.cloudBands.valid||!state.cloudWeather.frameSerial)return false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_VKLAYER_SKYCLOUD_VOLUME_UNAVAILABLE"))return false;
#endif
    auto& volume=dev->host.skyCloudVolume;
    constexpr int sizes[]={64,32};
    float gathered=0;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!volume.usable){
            if(volume.retry.waiting(GetTickCount64()))return false;
            // Start both jobs before polling. A partial failure must not
            // replace a running future or recreate an uploaded texture.
            for(unsigned i=0;i<2;++i){
                auto& job=volume.generation[i];
                if(volume.textures[i].usable||job.valid())continue;
                try {
                    job=std::async(std::launch::async,[i,size=sizes[i]]{
                        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                        return CloudNoise::VolumeLevels(size,i==0);
                    }).share();
                } catch(const std::exception&){volume.retry.fail(GetTickCount64());return false;}
            }
            for(unsigned i=0;i<2;++i){
                auto& texture=volume.textures[i];
                if(texture.usable)continue;
                auto& job=volume.generation[i];
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
                job.wait();
#endif
                if(job.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
                bool baked=false;
                try {
                    const auto& levels=job.get();
                    baked=true;
                    const uint8_t* pixels[7]{};
                    for(size_t mip=0;mip<levels.size();++mip)pixels[mip]=levels[mip].data();
                    const auto size=uint32_t(sizes[i]);
                    if(!hostCreateImmutable(dev,texture,pixels,uint32_t(levels.size()),size,size,size,
                                            VK_FORMAT_R8G8B8A8_UNORM,4,true)){
                        volume.retry.fail(GetTickCount64());return false; // Keep the CPU levels for the retry.
                    }
                } catch(const std::exception&){
                    if(baked)hostFreeImmutable(dev,texture);
                    else job={}; // Only a failed bake requires another worker.
                    volume.retry.fail(GetTickCount64());return false;
                }
                job={};
            }
            volume.usable=true;
        }
        gathered=volume.weather.update(state.cloudWeather,state.map);
    }
    const auto shape=hostImmutableTexture(dev,cb,volume.textures[0],nlvk::Family::Sky,"sky cloud shape upload");
    const auto detail=hostImmutableTexture(dev,cb,volume.textures[1],nlvk::Family::Sky,"sky cloud detail upload");
    if(!shape.view||!detail.view)return false;

    constexpr float yardsToKm=.0009144f;
    const float wind=float(std::fmod(seconds*.024,720.));
    rows[160][0]=state.position[0]*yardsToKm;
    rows[160][1]=state.position[1]*yardsToKm;
    rows[160][2]=.25f+std::max(state.position[2],0.f)*yardsToKm;
    const float cover=NorthlightCloudAppearance::coverage(state.cloudBands.density,state.storm,gathered);
    rows[161][0]=std::clamp(cover*(float(settings.skyCloudCoverage)/32.f),0.f,1.f);
    rows[162][0]=wind*.95f;rows[162][1]=wind*.31f;
    rows[163][3]=35.f;
    rows[164][0]=1.f;
    pass.rows=rows;pass.rowCount=169;
    pass.textures[2]=shape;pass.textures[5]=detail;
    return true;
}

bool drawSkyCloudVolume(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const HostTarget& water,const HostTarget& effect,
                        const NorthlightCelestial::Context& orbit,const float* keyColor,bool useMoon,double seconds){
    HostPass pass;
    float rows[169][4]{};
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({frame.world.key.w,frame.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,settings.depthMax},
                                         state.inverseView,rows);
    if(!skyCloudVolumeInputs(dev,cb,frame,state,settings,seconds,pass,rows))return false;
    for(unsigned i=0;i<3;++i)rows[163][i]=std::clamp(.17f+.83f*keyColor[i],0.f,1.f);
    std::copy_n(useMoon?orbit.moon.direction:orbit.sun.direction,3,rows[165]);
    std::copy_n(state.cloudBands.lit,3,rows[166]);
    std::copy_n(state.cloudBands.shade,3,rows[167]);
    std::copy_n(state.cloudBands.sun,3,rows[168]);
    pass.name="volumetric sky clouds";pass.code=sky_cloud_volume_spv;pass.bytes=sizeof sky_cloud_volume_spv;
    pass.blend=hostBlendAlpha();
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[3]={water.view};pass.textures[4]={effect.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Sky))return false;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("SKYCLOUDS volumetric active shape=64 detail=32 authored=%d weather=%s cover=%.4f",
        int(state.cloudBands.valid),NorthlightWeather::kindName(state.cloudWeather.kind),rows[161][0]);
    return true;
}

// How much of the sun or moon passes the clouds that drawSkyClouds draws, on its way to the camera.
TideglassCloudLight skyCloudLight(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                  const nlvk::SkyFrame& sky,double seconds){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    TideglassCloudLight result;
    const auto light=tideglassSkyLight(state,sky);
    HostPass pass;
    float rows[169][4]{};
    if(settings.skyCloudVolume&&skyCloudVolumeInputs(dev,cb,frame,state,settings,seconds,pass,rows)){
        pass.name="sky cloud light";pass.code=sky_cloud_light_spv;pass.bytes=sizeof sky_cloud_light_spv;
        {
            std::lock_guard<std::mutex> guard(hostLock);
            pass.target=hostTarget(dev,frame,pass.name,1,1,VK_FORMAT_R8_UNORM);
        }
        std::copy_n(light.direction,3,rows[165]);
        if(pass.target&&hostDraw(dev,cb,frame,pass,nlvk::Family::Sky))result.volume={pass.target->view};
        return result;
    }
    float layer[4];
    NorthlightMoonClouds::layer(layer,.01f*settings.skyCloudCoverage,state.map,seconds);
    result.share=NorthlightCaustics::cloudTransmission(layer,state.position,light.direction);
    return result;
}

bool drawSkyClouds(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,
                   const NorthlightMoonClouds::Field& moonClouds,double seconds,
                   const HostTarget& water,const HostTarget& effect,
                   const HostTarget* skyLayers=nullptr,uint32_t suppressedMask=0){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    NorthlightCelestial::Context fallbackOrbit;
    const bool useSkyFrame=settings.skyParity&&sky.valid;
    const NorthlightCelestial::Context* orbit=nullptr;
    const float* keyColor=nullptr;
    bool useMoon=false;
    if(useSkyFrame){
        orbit=&sky.orbit;
        useMoon=sky.sourceWeights[1]>sky.sourceWeights[0];
        keyColor=sky.sourceColors[useMoon?1:0];
    }else{
        if(!NorthlightCelestial::fromWorldClock(state.dayFraction,state.map,fallbackOrbit))return false;
        if(!NorthlightCelestial::resolveRendererSky(fallbackOrbit,state.direct,settings.foreverCelestial,state.map).valid)return false;
        orbit=&fallbackOrbit;
        useMoon=fallbackOrbit.moonWeight>fallbackOrbit.sunWeight;
        keyColor=useMoon?fallbackOrbit.moonColor:fallbackOrbit.sunColor;
    }

    if(settings.skyCloudVolume&&drawSkyCloudVolume(dev,cb,frame,state,settings,water,effect,*orbit,keyColor,useMoon,seconds))return true;

    const auto texture=hostMoonCloudAtlas(dev,cb);
    if(!texture.view)return false;

    float rows[166][4]{};
    const auto& p=state.projection;
    NorthlightEffectRegisters::cameraRows({frame.world.key.w,frame.world.key.h,p.px,p.py,p.nearZ,p.farZ,0.f,settings.depthMax},
                                         state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    if(useSkyFrame&&moonClouds.layer[0]>0.f){
        std::copy_n(moonClouds.layer,4,rows[160]);
        std::copy_n(moonClouds.moon,4,rows[161]);
        std::copy_n(moonClouds.sun,4,rows[165]);
    }else{
        NorthlightMoonClouds::layer(rows[160],.01f*settings.skyCloudCoverage,state.map,seconds);
        NorthlightMoonClouds::sources(rows[161],rows[165],orbit->moon.direction,orbit->sun.direction,
                                      useSkyFrame?sky.sourceWeights[0]:orbit->sunWeight);
    }
    std::copy_n(keyColor,3,rows[162]);

    HostPass pass;
    pass.name="sky clouds";pass.code=sky_clouds_spv;pass.bytes=sizeof sky_clouds_spv;
    pass.rows=rows;pass.rowCount=166;pass.blend=hostBlendScaleDestination();
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]=texture;pass.textures[3]={water.view};pass.textures[4]={effect.view};
    pass.textures[5]={effect.view};pass.textures[6]={effect.view};
    unsigned artWidth=0;
    const HostTexture moonArt=(useSkyFrame&&sky.orbit.clockOnly&&sky.orbit.moonWeight>0.f&&!(suppressedMask&2u))
        ?loadCelestialArt(dev,cb,1,artWidth):HostTexture{};
    if(moonArt.view){
        rows[163][0]=std::tan(sky.orbit.moon.angularRadius);
        rows[163][1]=sky.orbit.moon.alpha;
        rows[163][2]=sky.orbit.moon.emission;
        rows[163][3]=skyLayers?1.f:0.f;
        pass.textures[5]=moonArt;
        if(skyLayers)pass.textures[6]={skyLayers->view,false};
    }
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Sky);
}
