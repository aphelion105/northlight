// The layer's per-frame world state (migration plan groundwork G1): camera, view, sun, sky colours and map,
// read from client memory with the backend-neutral readers in src/world, plus the projection and fog the
// layer reads from the draw rows. vk_layer_northlight.cpp fills one FrameState per world pass.
#pragma once
#include <cstring>
#include "../world/world_context_x64_image.h"
#include "../world/world_camera_decode.h"
#include "../world/sky_lighting_decode.h"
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
    // From the draw rows (vk_layer_northlight.cpp).
    bool projectionLive=false;Projection projection;
    Fog fog;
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
                                               FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr){
    using namespace NorthlightX64World;
    out.camera=out.sky=false;out.source=FrameState::Source::None;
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
    unsigned char bytes[SkySize];
    NorthlightWmoContext::Lighting light;
    if(readSkyWith(get,image,bytes)&&
       NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,out.position,SkyDirection,SkyDirect,SkyAmbient,light)){
        out.sky=true;
        std::memcpy(out.lightDirection,light.lightDirection,sizeof out.lightDirection);
        std::memcpy(out.direct,light.direct,sizeof out.direct);
        std::memcpy(out.ambient,light.ambient,sizeof out.ambient);
        out.dayFraction=light.dayFraction;
    }
    return WorldRead::Ok;
}

// This process's client.
inline WorldRead readWorld(FrameState& out,NorthlightWorldCamera::Reject* reject=nullptr){
    const auto& image=NorthlightX64World::verifiedImage();
    return readWorldWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(NorthlightX64World::read),image.world,image.vulkanDeviceVtable,out,reject);
}

// The world grid debug view's push constants (world_grid.frag): the inverse view's axes and origin, the
// projection, the viewport's depth range and the grid spacing. on is 0 without a camera (nothing is drawn).
constexpr int GridPushFloats=28;
inline void gridPushConstants(const FrameState& s,const Projection& p,float depthMax,float x,float y,float width,float height,
                              float spacing,float out[GridPushFloats]){
    const float* m=s.inverseView;
    const float push[GridPushFloats]={x,y,width,height,
                                      m[0],m[1],m[2],0.f,
                                      m[4],m[5],m[6],0.f,
                                      m[8],m[9],m[10],0.f,
                                      m[12],m[13],m[14],0.f,
                                      p.px,p.py,p.nearZ,p.farZ,
                                      0.f,1.f/depthMax,spacing,s.camera?1.f:0.f};
    std::copy(push,push+GridPushFloats,out);
}

} // namespace nlvk
