#pragma once
#include <algorithm>

namespace NorthlightAtmosphere {
constexpr float DryAir = .0017f;
constexpr float LampNear = 3.5f;
constexpr float LampInvFade = 1.f / 12;
// Boost faint halos more than bright cores. The soft cap applies to all overlapping lamps together.
constexpr float LampScatter = .5f;
constexpr float LampAbsorption = .18f;
constexpr float ShaftGain = 1.2f;
// The SDR soft limit is an artistic display constraint. In a floating-point
// scene leave headroom for overlapping shafts and lights until presentation.
constexpr float scatterCeiling(bool hdr, float sdr = .38f) {
    return hdr ? 64.f : sdr;
}
constexpr float lampCeiling(bool hdr, float gain) {
    // At zero gain the scatter is zero. Keep the denominator finite too.
    return gain > 0 ? scatterCeiling(hdr, LampAbsorption * gain) : 1.e-6f;
}

inline float lampScatter(unsigned percent) {
    return LampScatter * (.01f * percent);
}
inline void lampRow(float (&row)[4], float gain, float weather = 1.f, unsigned scatterPercent = 100, bool hdr = false) {
    row[0] = LampNear;
    row[1] = LampInvFade;
    row[2] = lampScatter(scatterPercent) * gain * weather;
    row[3] = lampCeiling(hdr, gain * weather);
}

// Two Gauss-Legendre samples on the unit interval for noisy froxels.
constexpr float FirstSample = .211324865f;
constexpr float SecondSample = .788675135f;

// c32 is common. Forest extinction goes to c22.w on Direct3D and c111.x
// on Vulkan. The weather term in c59.w is independent of palette strength.
inline float air(float night, float density, float height, float (&volume)[4],
                 float& forest, float weather = 0.f) {
    forest = (.0035f + .0031f * night) * density;
    volume[0] = (.0055f + .0089f * night) * density;
    volume[1] = (.0037f + .00705f * night) * density;
    volume[2] = 64.f * height;
    volume[3] = 48.f * height;
    return DryAir * density + weather;
}

inline float denseZone(float tag) {
    return std::clamp((tag - 2.5f) / 2.5f, 0.f, 1.f);
}
} // namespace NorthlightAtmosphere
