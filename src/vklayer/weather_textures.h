#pragma once
#include <cstddef>
#include <cstdint>
#include "../core/texture_identity.h"

// Pure helpers of the layer's weather and backdrop texture tags (weather_textures.inl). No Vulkan headers: formats are
// the VkFormat numbers.
namespace nlvk::weathertex {
enum class Tag : std::uint8_t { None, Mist, Backdrop };

// The identity format code of a VkFormat the D3D11 art catalogue knows, and whether its bytes are in B,G,R,A order.
// BC1/BC2/BC3 are DXT1/3/5, the 8-bit formats are A8R8G8B8 (an RGBA image is hashed as BGRA, see texture_identity.h).
inline bool formatCode(unsigned vk, unsigned& code, bool& bgra) {
    using namespace NorthlightTextureIdentity;
    bgra = true;
    switch (vk) {
    case 131: case 132: case 133: case 134: code = DXT1; return true;   // BC1_RGB/RGBA_UNORM/SRGB
    case 135: case 136: code = DXT3; return true;                       // BC2_UNORM/SRGB
    case 137: case 138: code = DXT5; return true;                       // BC3_UNORM/SRGB
    case 44: case 50: code = A8R8G8B8; return true;                     // B8G8R8A8_UNORM/SRGB
    case 37: case 43: code = A8R8G8B8; bgra = false; return true;       // R8G8B8A8_UNORM/SRGB
    default: return false;
    }
}

// The row pitch of an upload whose bufferRowLength (in texels) is `rowLength`; 0 = tightly packed.
inline std::size_t rowPitch(unsigned code, unsigned rowLength) {
    if (!rowLength) return 0;
    return code == NorthlightTextureIdentity::A8R8G8B8 ? std::size_t(rowLength) * 4
                                                        : std::size_t((rowLength + 3) / 4) * (code == NorthlightTextureIdentity::DXT1 ? 8 : 16);
}

// The bytes `identify` reads for a w x h level uploaded with `rowLength`.
inline std::size_t levelBytes(unsigned code, unsigned w, unsigned h, unsigned rowLength) {
    const bool bgra8 = code == NorthlightTextureIdentity::A8R8G8B8;
    const std::size_t rows = bgra8 ? h : (h + 3) / 4;
    const std::size_t packed = bgra8 ? std::size_t(w) * 4 : std::size_t((w + 3) / 4) * (code == NorthlightTextureIdentity::DXT1 ? 8 : 16);
    const std::size_t pitch = rowPitch(code, rowLength);
    return (rows - 1) * (pitch > packed ? pitch : packed) + packed;
}

// The mist art's shape: A8R8G8B8, four times taller than wide, 8, 16 or 32 wide (the picked mip of the client's mist textures).
inline bool mistShape(unsigned code, unsigned w, unsigned h) {
    return code == NorthlightTextureIdentity::A8R8G8B8 && h == 4 * w && (w == 8 || w == 16 || w == 32);
}
}
