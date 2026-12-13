#pragma once
#include <cmath>

// CPU counterpart of world_effects_transfer.hlsl. Preserve HDR headroom.
// The caller owns clamping for normalized artwork, colours and packed data.
namespace NorthlightColor {
inline float decode(float value) {
    return value<=.04045f ? value/12.92f : std::pow((value+.055f)/1.055f,2.4f);
}
inline float encode(float value) {
    return value<=.0031308f ? value*12.92f : 1.055f*std::pow(value,1.f/2.4f)-.055f;
}
} // namespace NorthlightColor
