#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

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

struct MipLayout {
    std::size_t rows=0,packed=0,pitch=0;
};
inline MipLayout layout(std::size_t size,unsigned format,unsigned w,unsigned h,std::size_t rowPitch) {
    if (format!=DXT1 && format!=DXT3 && format!=DXT5 && format!=A8R8G8B8) return {};
    if (!w || !h || w>128 || h>128) return {};
    const std::size_t rows=format==A8R8G8B8?h:(h+3)/4;
    const std::size_t packed=format==A8R8G8B8?std::size_t(w)*4:std::size_t((w+3)/4)*(format==DXT1?8:16);
    if (!rowPitch) rowPitch=packed;
    if (rowPitch<packed || size<packed || (rows>1 && rowPitch>(size-packed)/(rows-1))) return {};
    return {rows,packed,rowPitch};
}

// A negative lookup can reject a texture without hashing an entire upload.
// The catalogue generator samples the same eight bytes in canonical order.
// A positive lookup always needs the full identity and dimensions.
inline bool sample(const std::uint8_t *bytes,std::size_t size,unsigned format,unsigned w,unsigned h,
                   bool bgraOrder,std::size_t rowPitch,std::uint32_t& result) {
    const auto mip=layout(size,format,w,h,rowPitch);
    if (!bytes || mip.packed<8) return false;
    std::uint8_t block[8];
    std::memcpy(block,bytes+(mip.rows/2)*mip.pitch+(mip.packed/16)*8,sizeof block);
    std::uint32_t hash=2166136261u^format^(w<<16)^h;
    for (unsigned i=0;i<8;++i) {
        const auto channel=format==A8R8G8B8 && !bgraOrder && !(i&1)?i^2:i;
        hash=(hash^block[channel])*16777619u;
    }
    result=hash;
    return true;
}

// `bytes` holds the picked mip (w x h given for that mip). 8-bit formats are 4 bytes/pixel,
// BC formats are raw blocks. `rowPitch` 0 = tightly packed. `bgraOrder` says the memory order
// is B,G,R,A; `hash` is always the BGRA-order hash and `rgba` the other (8-bit formats only).
// Returns a zero Identity when the format is unknown or `size` is too small.
inline Identity identify(const std::uint8_t *bytes,std::size_t size,unsigned format,unsigned w,unsigned h,
                         bool bgraOrder,std::size_t rowPitch=0) {
    Identity r;
    const auto mip=layout(size,format,w,h,rowPitch);
    if (!bytes || !mip.rows) return r;
    r.format=format; r.w=w; r.h=h;
    r.hash=14695981039346656037ull;
    if (format==A8R8G8B8) r.rgba=r.hash;
    const bool swapFirst=format==A8R8G8B8 && !bgraOrder;
    // The staging allocation can be write-combined. Copy logical rows in
    // bulk so dependent FNV operations read cacheable bytes. Never read
    // padding, adjacent mips or unsubmitted parts of a mapped allocation.
    alignas(64) std::uint8_t row[128*4];
    for (std::size_t y=0;y<mip.rows;++y) {
        std::memcpy(row,bytes+y*mip.pitch,mip.packed);
        for (std::size_t x=0;x<mip.packed;++x) {
            const std::size_t swapped=(x&1)?x:x^2;
            r.hash=(r.hash^row[swapFirst?swapped:x])*1099511628211ull;
            if (format==A8R8G8B8) r.rgba=(r.rgba^row[swapFirst?x:swapped])*1099511628211ull;
        }
    }
    return r;
}
}
