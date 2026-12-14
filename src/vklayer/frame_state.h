// The layer's per-frame world state (migration plan groundwork G1): camera, view, sun, sky colours and map,
// read from client memory with the backend-neutral readers in src/world, plus the projection and fog the
// layer reads from the draw rows. vk_layer_northlight.cpp fills one FrameState per world pass.
#pragma once
#include <cstring>
#include "../world/world_context_x64_image.h"
#include "../world/world_camera_decode.h"
#include "../world/sky_lighting_decode.h"
#include "../world/stock_precipitation_x64.h"
#include "../world/stock_sky_cloud_x64.h"
#include "vklayer_logic.h"

namespace nlvk {

struct FrameState {
    unsigned long long serial=0;            // world passes read so far
    // The main world camera. Row vectors: p_view = (p_world, 1) * view, p_world = (p_view, 1) * inverseView.
    // View space is D3D's: x right, y up, z forward, the space the contact AO shaders reconstruct.
    bool camera=false;
    enum class Source {None,Stack,Basis} source=Source::None;   // the view stack, or the camera's basis vectors
    float view[16]={},inverseView[16]={},position[3]={};
    char map[64]={};
    // The outdoor light: direction towards the light (world space), direct and ambient colours, day fraction.
    bool sky=false;
    float lightDirection[3]={},direct[3]={},ambient[3]={},dayFraction=0;
    bool outdoorFog=false;
    float fogGround=0,storm=0;
    NorthlightX64World::StockSkyCloudBands cloudBands;
    NorthlightX64World::StockPrecipitationSample cloudWeather;
    // From the draw rows (vk_layer_northlight.cpp).
    bool projectionLive=false;Projection projection;
    float projectionRows[16]={};
    Fog fog;
    bool hazeInputs=false;  // projection and fog from one opaque draw executed in this world pass
    // The sign D3D9 reads as projection[2] for GIProbeAhead. In the layer's row layout (projectionAt) that term is row element [14].
    float handedness()const{return hazeInputs&&projectionRows[14]<0.f?-1.f:1.f;}
};

// The sky block read can fail for a few passes (the engine rewrites the block under the double read, or the block's own camera copy
// lags the camera) while the camera and map read fine, and every effect gated on the outdoor sky (haze, sun shadows, fog) would
// switch off with it. This keeps the last good sky for a bounded number of passes (3600: about 15 s at 240 passes/s) while the map
// is the same and the camera is within the sky block's own camera tolerance of where the sky was last read.
class SkyHold {
public:
    static constexpr unsigned long long HoldPasses=3600;
    // Call once per world pass right after the world read. A pass with a good sky is remembered; a pass whose sky read failed gets
    // the held sky when it is still good. Returns whether the held sky was used.
    bool use(FrameState& s,unsigned long long serial){
        if(!s.camera){valid_=false;return false;}
        if(s.sky){held_=s;seen_=serial;valid_=true;return false;}
        if(valid_&&std::strncmp(held_.map,s.map,sizeof s.map)!=0)valid_=false;
        if(!valid_||serial-seen_>HoldPasses){valid_=false;return false;}
        float away=0;
        for(unsigned i=0;i<3;++i){const float d=s.position[i]-held_.position[i];away+=d*d;}
        const float range=NorthlightWmoContext::SkyCameraTolerance;
        if(!(away<=range*range))return false;
        s.sky=true;s.outdoorFog=held_.outdoorFog;
        std::memcpy(s.lightDirection,held_.lightDirection,sizeof s.lightDirection);
        std::memcpy(s.direct,held_.direct,sizeof s.direct);
        std::memcpy(s.ambient,held_.ambient,sizeof s.ambient);
        s.dayFraction=held_.dayFraction;s.fogGround=held_.fogGround;s.storm=held_.storm;
        s.cloudBands=held_.cloudBands;s.cloudWeather=held_.cloudWeather;
        return true;
    }
private:
    FrameState held_;
    unsigned long long seen_=0;
    bool valid_=false;
};

enum class WorldRead {Ok,NoClient,NoVulkanDevice,Scene,AttachedCamera,View};
inline const char* worldReadName(WorldRead r){
    switch(r){
    case WorldRead::Ok:return "ok";
    case WorldRead::NoClient:return "client not verified";
    case WorldRead::NoVulkanDevice:return "no Vulkan Gx device in this client";
    case WorldRead::Scene:return "no world camera (loading or glue screen)";
    case WorldRead::AttachedCamera:return "camera attached to a transport";
    case WorldRead::View:return "view stack and camera basis both rejected";
    }
    return "unknown";
}

// Reads the camera, map and sky into out (other fields untouched). get is bool(uintptr_t, void*, size_t).
// The view comes from the Gx view stack when its top is the world view; at other moments of the frame (UI,
// sky, a portrait) it is rebuilt from the camera's basis, with the side axis's sign learned from a stack read.
// reject receives decode()'s reason when both fail.
template<class Reader> WorldRead readWorldWith(Reader&& get,const NorthlightX64World::WorldImage& image,uintptr_t vulkanDeviceVtable,
                                               FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr,bool stockCloudBands=false){
    using namespace NorthlightX64World;
    out.camera=out.sky=out.outdoorFog=false;out.source=FrameState::Source::None;
    out.cloudBands={};out.cloudWeather={};
    if(!image.base)return WorldRead::NoClient;
    if(!vulkanDeviceVtable)return WorldRead::NoVulkanDevice;
    Scene scene;
    if(!readSceneWith(get,image,scene)||!std::memchr(scene.map,0,sizeof scene.map))return WorldRead::Scene;
    if(scene.transformed)return WorldRead::AttachedCamera;
    NorthlightWorldCamera::Camera camera;NorthlightWorldCamera::Diagnostics why;
    float stack[16];
    if(readViewWith(get,image,vulkanDeviceVtable,stack)&&NorthlightWorldCamera::decode(scene.pose,stack,1.f,camera,&why)){
        NorthlightWorldCamera::learnSideColumn(scene.pose,stack);
        out.source=FrameState::Source::Stack;
    }else if(NorthlightWorldCamera::decodeBasis(scene.pose,1.f,camera,&why))out.source=FrameState::Source::Basis;
    else{if(reject)*reject=why.reason;return WorldRead::View;}
    out.camera=true;
    std::memcpy(out.view,camera.view,sizeof out.view);
    std::memcpy(out.inverseView,camera.inverseView,sizeof out.inverseView);
    std::memcpy(out.position,camera.camera,sizeof out.position);
    std::memcpy(out.map,scene.map,sizeof out.map);
    unsigned char bytes[SkyVisible+sizeof(uint32_t)];
    NorthlightWmoContext::Lighting light;
    if(readSkyWith(get,image,bytes)&&
       NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,out.position,SkyDirection,SkyDirect,SkyAmbient,light)){
        out.sky=true;
        std::memcpy(out.lightDirection,light.lightDirection,sizeof out.lightDirection);
        std::memcpy(out.direct,light.direct,sizeof out.direct);
        std::memcpy(out.ambient,light.ambient,sizeof out.ambient);
        out.dayFraction=light.dayFraction;
        using NorthlightWmoContext::scalar;
        const float dx=scalar(bytes,SkyLightReference)-out.position[0];
        const float dy=scalar(bytes,SkyLightReference+4)-out.position[1];
        const float ground=scalar(bytes,SkyLightReference+8);
        const float weather=scalar(bytes,SkyWeatherIntensity);
        out.outdoorFog=NorthlightWmoContext::packed(bytes,SkyVisible)==1&&dx*dx+dy*dy<=160000.f&&
            std::abs(ground)<=100000.f&&weather>=0.f&&weather<=1.f;
        if(out.outdoorFog){
            out.fogGround=ground;out.storm=weather;
            if(stockCloudBands)out.cloudBands=decodeStockSkyCloudBands(bytes,sizeof bytes);
        }
    }
    return WorldRead::Ok;
}

inline NorthlightX64World::StockPrecipitationStatus readStockWeather(NorthlightX64World::StockPrecipitationSample& sample){
    using namespace NorthlightX64World;
    const auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(read);
    static const auto source=[get]{
        const auto& image=verifiedImage();
        if(!image.vulkanDeviceVtable)return StockPrecipitationSource{};
        return verifyStockPrecipitation(get,image.world.base,image.text,image.data,image.readOnly,image.world.layout);
    }();
    return probeStockPrecipitation(get,source,sample);
}

// Cloud bands and weather come from one open renderer frame and one game update.
inline WorldRead readWorld(FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr,bool cloudInputs=false){
    using namespace NorthlightX64World;
    const auto& image=verifiedImage();
    const auto get=static_cast<bool(*)(uintptr_t,void*,size_t)>(read);
    bool cloudBands=false;
    StockPrecipitationSample early,current;
    if(cloudInputs){
        static const bool verified=verifyStockSkyClouds(get,image.world.base,image.text,image.data,image.world.layout);
        cloudBands=verified&&readStockWeather(early)==StockPrecipitationStatus::Ready;
    }
    const auto result=readWorldWith(get,image.world,image.vulkanDeviceVtable,out,reject,cloudBands);
    if(out.cloudBands.valid&&readStockWeather(current)==StockPrecipitationStatus::Ready&&
       admitStockPrecipitation(early,current,early.frameSerial))out.cloudWeather=current;
    return result;
}

// The world grid debug view's Regs rows (world_grid.frag): src/core/effect_registers.h's camera rows (the
// projection, the viewport's depth range [0, depthMax] and the inverse view) and c7 = spacing, on (0 without
// a camera: nothing is drawn).
constexpr unsigned GridRows=NorthlightEffectRegisters::TargetSize+1;
inline void gridRows(const FrameState& s,const Projection& p,float depthMax,unsigned width,unsigned height,float spacing,float (*c)[4]){
    for(unsigned i=0;i<GridRows;++i)c[i][0]=c[i][1]=c[i][2]=c[i][3]=0.f;
    NorthlightEffectRegisters::cameraRows({width,height,p.px,p.py,p.nearZ,p.farZ,0.f,depthMax},s.inverseView,c);
    c[7][0]=spacing;c[7][1]=s.camera?1.f:0.f;
}

} // namespace nlvk
