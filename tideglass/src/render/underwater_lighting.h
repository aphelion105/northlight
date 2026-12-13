#pragma once
#include <algorithm>
#include <cmath>

namespace TideglassUnderwater {
struct Lighting {
    float daylight, distanceAsDepth;
};

// c66.zw. Retain the distance falloff even when daylight is disabled.
// Slime and an unknown surface height have no shallow-water contribution.
inline Lighting lighting(bool water, float depth, float gradientDepth, float daylight) {
    const float shallow=water?std::clamp(1.f-depth/(2.f*std::max(.01f,gradientDepth)),0.f,1.f):0.f;
    return {.45f*shallow*daylight, .5f-.35f*shallow};
}

// Remembered sky is valid only for the same map and weather kind. Each
// host checks those identities before computing this continuous fade.
inline float skyWeight(float age, float distance, float lightChange, float intensityChange) {
    return std::clamp(std::min({(120.f-age)/60.f, (96.f-distance)/48.f,
        (.15f-lightChange)/.10f, (.3f-std::abs(intensityChange))/.2f}),0.f,1.f);
}
inline float distance(const float* a, const float* b) {
    float squared=0;
    for (unsigned i=0;i<3;++i) {
        const float delta=a[i]-b[i];
        squared+=delta*delta;
    }
    return std::sqrt(squared);
}
} // namespace TideglassUnderwater
