#pragma once
#include <cstdlib>
#include <cstring>

// Selected once before installing either emitter hook or starting replay.
// Explicit comparison runs keep their original controls and fallbacks.
namespace NorthlightCrowd {
inline bool defaults=false;
template<class Lookup>
inline bool select(bool accelerated,bool verified,bool packaged,Lookup get){
    if(!accelerated||!verified||!packaged)return false;
    const auto* preset=get("NORTHLIGHT_CROWD_DEFAULTS");
    if(preset&&std::strcmp(preset,"1"))return false;
    return !get("NORTHLIGHT_REPLAY_WORK")&&!get("NORTHLIGHT_M2_RECEIVER")&&
           !get("NORTHLIGHT_DRAW_PACKETS")&&!get("NORTHLIGHT_M2_PRODUCER");
}
inline const char* setting(const char* overrideValue,const char* fallback="1"){
    return !overrideValue&&defaults?fallback:overrideValue;
}
}
