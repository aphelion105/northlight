#pragma once
#include <cmath>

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
}
