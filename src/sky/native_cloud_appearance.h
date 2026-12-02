#pragma once

#include <algorithm>
#include <cmath>
#include "weather_state.h"

namespace NorthlightCloudAppearance {

inline float saturate(float value) { return std::clamp(value,0.f,1.f); }

inline float weatherCover(NorthlightWeather::Kind kind,float intensity) {
    constexpr float weight[]={0.f,1.f,.9f,.3f};
    const auto index=unsigned(kind);
    return index<4?weight[index]*saturate(intensity*2.5f):0.f;
}

inline float advance(float cover,float target,float seconds) {
    return cover+(target-cover)*(1.f-std::exp(-seconds/40.f));
}

inline float coverage(float density,float sceneWeather,float gathered) {
    const float base=saturate(.15f+.75f*saturate(density)+.5f*saturate(sceneWeather));
    return base+(1.f-base)*gathered;
}

} // namespace NorthlightCloudAppearance
