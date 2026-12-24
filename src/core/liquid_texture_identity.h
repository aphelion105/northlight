#pragma once
#include <cstdint>

namespace NorthlightLiquidTexture {
enum class LiquidSurface {Unknown,Water,Slime,Lava,Fel};
// FNV-1a of the 16x16 mip: raw BC blocks, or 8-bit pixels in RGBA order.
inline LiquidSurface identifyLiquidMip(uint64_t hash) {
    switch(hash) {
#include "liquid_texture_ids.inl"
    default:return LiquidSurface::Unknown;
    }
}
}
