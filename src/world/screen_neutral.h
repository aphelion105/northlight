#pragma once
#include <cstdint>

namespace NorthlightScreenNeutral {
// A missing light contributes no RGB. The ambient texture also carries
// visibility in alpha, where a missing occluder must leave the scene lit.
enum Kind : unsigned { Zero, White, Ambient, Count };
struct Texel {
    float rgb,alpha;
    constexpr uint32_t argb()const{return (alpha?0xff000000u:0)|(rgb?0x00ffffffu:0);}
};
inline constexpr Texel texels[Count]={{0,0},{1,1},{0,1}};
static_assert(texels[Zero].argb()==0&&texels[White].argb()==0xffffffffu&&texels[Ambient].argb()==0xff000000u);
}
