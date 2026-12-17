#pragma once
#include <cmath>
#include "surface_fog.h"

namespace NorthlightWater {
struct FogRange { float start, end; };

// Native visibility is saturate(slope * viewDepth + intercept). The proxy
// can defer to Tideglass defaults. Standalone hosts put the ramp past far Z.
inline FogRange fogRange(float slope, float intercept, FogRange fallback) {
    if (!(slope < 0.f)) return fallback;
    const FogRange range{(1.f - intercept) / slope, -intercept / slope};
    return std::isfinite(range.start) && std::isfinite(range.end) && range.end > range.start
        ? range : fallback;
}

inline FogRange fogRange(float slope, float intercept, float farZ) {
    return fogRange(slope, intercept, {farZ, 2.f * farZ});
}

inline water::SurfaceFog surfaceFog(float slope, float intercept, float power, float forward = 1.f) {
    const auto range = fogRange(slope * forward, intercept, FogRange{});
    return {range.start, range.end, power};
}
inline water::SurfaceFog observedSurfaceFog(const float* ramp, const float* rgb, float forward) {
    auto fog = surfaceFog(ramp[0], ramp[1], ramp[3] > .5f ? ramp[2] : 0.f, forward);
    if (!fog.valid()) return {};
    fog.color = 0xff000000u;
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(rgb[i])) return {};
        const float value = std::fmin(1.f, std::fmax(0.f, rgb[i]));
        fog.color |= unsigned(value * 255.f + .5f) << (16 - 8 * i);
    }
    return fog;
}
}
