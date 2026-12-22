#pragma once
// The D3D9 proxy's binding of the verified x64 world reads (world_context_x64_image.h): reads go through
// the proxy's frame snapshot, the view comes from the D3D Gx device, and the source-linked build
// (NORTHLIGHT_NATIVE_GX) takes all of it from its own frame instead.
#include "snapshot_store.h"
#include "stream_hooks.h"
#include "world_context_x64_image.h"
#include "weather_x64.h"
#ifdef NORTHLIGHT_NATIVE_GX
#include "native_client.h"
#endif

namespace NorthlightX64World {
inline bool readFrame(uintptr_t address,void* output,size_t size){
    using NorthlightStream::GameSnapshot;
    auto* snapshot=NorthlightStream::activeSnapshot;
    if(!snapshot)
        return GetCurrentThreadId()!=NorthlightStream::replayTid.load(std::memory_order_relaxed)&&read(address,output,size);
    if(snapshot->mode==GameSnapshot::Mode::Recording){
        const bool ok=read(address,output,size);
        snapshot->record(address,output,size,ok);
        return ok;
    }
    // A miss on the replay thread must not use a later game frame's state.
    const auto result=snapshot->serve(address,output,size);
    if(result==GameSnapshot::Serve::Miss)++snapshot->misses;
    else ++snapshot->hits;
    return result==GameSnapshot::Serve::Ok;
}
template<class T> bool readFrame(uintptr_t address,T& value){return readFrame(address,&value,sizeof value);}

inline NorthlightWeatherMemory::Reading readWeather(){
    return readWorldWeather(static_cast<bool(*)(uintptr_t,void*,size_t)>(readFrame),worldImage());
}

inline bool readScene(Scene& out){
#ifdef NORTHLIGHT_NATIVE_GX
    const auto* frame=NorthlightNativeClient::currentFrame();
    if(!frame)return false;
    std::memcpy(out.map,frame->map,sizeof out.map);
    std::memcpy(out.pose,frame->pose,sizeof out.pose);
    out.transformed=frame->attachedCamera;
    return true;
#else
    return readSceneWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(readFrame),worldImage(),out);
#endif
}

inline bool readView(float (&rotation)[16]){
#ifdef NORTHLIGHT_NATIVE_GX
    const auto* frame=NorthlightNativeClient::currentFrame();
    if(!frame)return false;
    std::memcpy(rotation,frame->view,sizeof rotation);
    return true;
#else
    const auto& image=worldImage();
    const auto& layout=image.layout;
    return readViewWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(readFrame),image,
        layout.d3dVtable?image.base+layout.d3dVtable:0,rotation,layout.d3dExVtable?image.base+layout.d3dExVtable:0);
#endif
}

inline bool readSky(unsigned char (&sky)[SkySize]){
    return readSkyWith(static_cast<bool(*)(uintptr_t,void*,size_t)>(readFrame),worldImage(),sky);
}

inline bool readSkySelection(const float* camera,SkySelection& out){
    const auto& layout=verifiedImage().skySelection;
    unsigned char bytes[SkySize];
    return layout.valid()&&readSky(bytes)&&decodeSkySelection(bytes,layout,camera,out);
}

struct RenderMatrices {float origin[3],view[16],projection[16];};
inline bool readRenderMatrices(RenderMatrices& out){
    const auto& [base,layout]=worldImage();
    return base&&layout.renderOrigin&&readFrame(base+layout.renderOrigin,out.origin)&&
        readFrame(base+layout.renderView,out.view)&&readFrame(base+layout.renderProjection,out.projection);
}
}
