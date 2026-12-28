#pragma once
#include "../core/aurora_hdr_transfer.h"
#include "../core/color_transfer.h"
#include "aurora_illumination.h"
#include "aurora_source.h"
#include <algorithm>
namespace NorthlightAuroraSource {
inline RGB emissionScale(const NorthlightAurora::Style& style){
    if(!style.enabled||!std::isfinite(style.gain)||style.gain<=0||!std::isfinite(style.phase))return {};
    const float phase=std::clamp(style.phase,0.f,1.f);
    constexpr RGB green{.07f,1.f,.32f},purple{.9f,.09f,1.f};
    RGB scale{};for(unsigned c=0;c<3;++c)scale[c]=style.gain*(green[c]+phase*(purple[c]-green[c]));return scale;
}
// A proven ribbon uses the same native intensity and extra light on every
// backend. An unavailable orbit defaults to native colour. Strength zero
// suppresses the ribbon even though it also disables light collection.
struct Display {
    RGB emission{};
    float intensity=1.f;
    bool changed() const {return intensity!=1.f||emission!=RGB{};}
};
inline Display display(const NorthlightAurora::Style& style){
    if(!std::isfinite(style.intensity))return {};
    const float intensity=std::clamp(style.intensity,0.f,2.f);
    return {intensity>0.f?emissionScale(style):RGB{},intensity};
}
inline float decode(float encoded){encoded=std::clamp(encoded,0.f,1.f);return NorthlightColor::decode(encoded);}
// Twilight emission is added to the separately projected native RGB source.
// Visible emission and GI share this intensity basis and native alpha/blend.
inline RGB additional(const std::array<float,4>& native,const RGB& scale,bool sourceAlpha){
    for(float value:native)if(!std::isfinite(value))return {};
    const float luminance=std::clamp(native[0],0.f,1.f)*.2126f+std::clamp(native[1],0.f,1.f)*.7152f+std::clamp(native[2],0.f,1.f)*.0722f;
    const float factor=luminance*(sourceAlpha?std::clamp(native[3],0.f,1.f):1.f);
    return {scale[0]*factor,scale[1]*factor,scale[2]*factor};
}
}
