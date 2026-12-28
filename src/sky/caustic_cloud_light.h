#pragma once
#include "moon_cloud_field.h"

namespace NorthlightCaustics {
// Match the minimum light left by a thick cloud in the volume shader.
// Only the caustic gain changes. The sky tint, glare and storm term stay independent.
inline float cloudTransmission(const float* layer, const float* eye, const float* direction) {
    if (!layer || !(layer[0] > 0) || !eye || !direction) return 1.f;
    NorthlightMoonClouds::Field field;
    std::copy_n(layer, 4, field.layer);
    std::copy_n(direction, 3, field.sun);
    return field.transmission(eye, 0);
}

inline float cloudGain(const float* layer, const float* eye, const float* direction) {
    return .15f + .85f * cloudTransmission(layer, eye, direction);
}

inline float cloudGain(unsigned coveragePercent, const char* map, double seconds,
                       const float* eye, const float* direction) {
    float layer[4];
    NorthlightMoonClouds::layer(layer, .01f * coveragePercent, map, seconds);
    return cloudGain(layer, eye, direction);
}
}
