#pragma once
// The outdoor light from the client's sky block bytes: sun direction, direct and ambient colours and the
// day fraction. Pure byte maths, shared by the D3D9 proxy (wmo_context.h) and the Vulkan layer
// (src/vklayer). No memory reads, no backend code.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NorthlightWmoContext {
struct Lighting {
    float lightDirection[3]={},ambient[3]={},direct[3]={};
    float dayFraction=0;
    // the game's 18 current light colours (sky +0xd4, see sun_hue.h for the slot order).
    // slotsConsistent: this read's slot 1 equals its raw copy at +0x17c (0x7ee892), a free
    // per-frame check of the slot layout. Not +0x1a8/+0x1ac: the sun-glare darkening, the underwater darkening and the spell flash
    // rewrite those after the copy, which made overcast Tirisfal fail (0.3.163). slotsProven: that, and the sampler/copy code
    // matched lightSlotProofs() (Windows reads only).
    std::uint32_t slots[18]={};bool slotsConsistent=false,slotsProven=false;
    // The light1 colours as read (+0x1a8 direct, +0x1ac ambient) and what predicts their rewrite: the spell flash blend (+0x50 of the
    // block), the sun glare screen glow (0xd38f4c) and the camera's liquid type (0xcd8794). predictors: glow and liquid were read twice
    // alike and predictionProofs() matched (Windows reads only); without it the prediction is never used.
    std::uint32_t packedDirect=0,packedAmbient=0,liquidType=0;float glow=0;std::uint8_t flash=0;bool predictors=false;
};
// 0.3.200: how far the sky block's own camera copy may be from the camera before the block counts as stale. The engine
// updates that copy at its own point of the frame and not every frame, so in motion (mounted, measured 4..6.5 units) it
// trails the camera by several frames of travel (0.25 used to reject it: the light then switched to the native fallback
// frame to frame, a visible flicker). A teleport or map change moves it by far more than this.
inline constexpr float SkyCameraTolerance=40.f;
inline float scalar(const unsigned char* bytes,size_t at){float f;std::memcpy(&f,bytes+at,4);return f;}
inline std::uint32_t packed(const unsigned char* bytes,size_t at){std::uint32_t n;std::memcpy(&n,bytes+at,4);return n;}
inline void rgb(std::uint32_t color,float* output){output[0]=float((color>>16)&255)/255.f;output[1]=float((color>>8)&255)/255.f;output[2]=float(color&255)/255.f;}

// Fresh engine sky/environment source, independent of WMO VS constant usage.
// Prelit WMO variants do NOT read c10..12 and cannot supply those values.
// The light source is the outdoor world environment; WMO vertex baking and
// indoor group overrides remain distinct material/local lighting contributions.
inline bool decodeSkyLighting(const unsigned char* bytes,size_t size,const float* expectedCamera,
                              size_t directionAt,size_t directAt,size_t ambientAt,Lighting& out) {
    if(!bytes||size<ambientAt+4||!expectedCamera)return false;
    Lighting value;value.dayFraction=scalar(bytes,4);
    if(!std::isfinite(value.dayFraction)||value.dayFraction<0||value.dayFraction>=1)return false;
    float cameraError=0,lengthSquared=0;
    for(unsigned i=0;i<3;++i){
        float camera=scalar(bytes,0x18+i*4),direction=scalar(bytes,directionAt+i*4);
        if(!std::isfinite(camera)||!std::isfinite(expectedCamera[i])||!std::isfinite(direction)||
           std::fabs(camera)>100000||std::fabs(expectedCamera[i])>100000)return false;
        float delta=camera-expectedCamera[i];cameraError+=delta*delta;
        value.lightDirection[i]=-direction;lengthSquared+=direction*direction;
    }
    if(cameraError>SkyCameraTolerance*SkyCameraTolerance||lengthSquared<.25f||lengthSquared>2.25f)return false;
    const float inverseLength=1/std::sqrt(lengthSquared);
    for(auto& component:value.lightDirection)component*=inverseLength;
    value.packedDirect=packed(bytes,directAt);value.packedAmbient=packed(bytes,ambientAt);
    rgb(value.packedDirect,value.direct);rgb(value.packedAmbient,value.ambient);
    out=value;return true;
}
} // namespace NorthlightWmoContext
