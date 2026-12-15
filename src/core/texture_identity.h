#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

// Backend-neutral texture identity shared by the D3D11 path and the Vulkan layer:
// which mip is hashed, and an FNV-1a64 over its logical bytes. Pure; no graphics headers.
namespace NorthlightTextureIdentity {
enum : unsigned { DXT1=0x31545844u, DXT3=0x33545844u, DXT5=0x35545844u, A8R8G8B8=21u };
struct Identity { std::uint64_t hash=0,rgba=0; unsigned format=0,w=0,h=0; };

// Starting at mip `first`, the first mip with max(w,h)<=32, else the last. -1 = reject (empty chain or >128).
inline int pickMip(unsigned w,unsigned h,unsigned levels,unsigned first) {
    if (first>=levels) return -1;
    unsigned level=first;
    while (level+1<levels && std::max(w>>level,h>>level)>32) ++level;
    return std::max(1u,w>>level)>128 || std::max(1u,h>>level)>128 ? -1 : int(level);
}

// `bytes` holds the picked mip (w x h given for that mip). 8-bit formats are 4 bytes/pixel,
// BC formats are raw blocks. `rowPitch` 0 = tightly packed. `bgraOrder` says the memory order
// is B,G,R,A; `hash` is always the BGRA-order hash and `rgba` the other (8-bit formats only).
// Returns a zero Identity when the format is unknown or `size` is too small.
inline Identity identify(const std::uint8_t *bytes,std::size_t size,unsigned format,unsigned w,unsigned h,
                         bool bgraOrder,std::size_t rowPitch=0) {
    Identity r;
    if (format!=DXT1 && format!=DXT3 && format!=DXT5 && format!=A8R8G8B8) return r;
    if (!bytes || !w || !h || w>128 || h>128) return r;
    const std::size_t rows=format==A8R8G8B8?h:(h+3)/4;
    const std::size_t pitch=format==A8R8G8B8?std::size_t(w)*4:std::size_t((w+3)/4)*(format==DXT1?8:16);
    if (!rowPitch) rowPitch=pitch;
    if (rowPitch<pitch || size<(rows-1)*rowPitch+pitch) return r;
    r.format=format; r.w=w; r.h=h;
    r.hash=14695981039346656037ull;
    if (format==A8R8G8B8) r.rgba=r.hash;
    const bool swapFirst=format==A8R8G8B8 && !bgraOrder;
    for (std::size_t y=0;y<rows;++y) for (std::size_t x=0;x<pitch;++x) {
        const std::uint8_t *row=bytes+y*rowPitch;
        const std::size_t swapped=(x&1)?x:x^2;
        r.hash=(r.hash^row[swapFirst?swapped:x])*1099511628211ull;
        if (format==A8R8G8B8) r.rgba=(r.rgba^row[swapFirst?x:swapped])*1099511628211ull;
    }
    return r;
}
}
