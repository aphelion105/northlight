#pragma once
#include "world_gi.h"
#include <array>
#include <cstring>

namespace NorthlightProbeTexels {
using Texel=std::array<float,4>;
static_assert(sizeof(Texel)==16);

// The stock clients interleave metadata differently. All SH planes use
// the same channel order and preserve the original float representations.
template<unsigned Channel> inline float component(const NorthlightGI::Vec3& v){
    static_assert(Channel<3);
    if constexpr(Channel==0)return v.x;
    if constexpr(Channel==1)return v.y;
    return v.z;
}

template<unsigned Channel> inline Texel coefficients(const NorthlightGI::Probe& p){
    return {component<Channel>(p.sh[0]),component<Channel>(p.sh[1]),
            component<Channel>(p.sh[2]),component<Channel>(p.sh[3])};
}

inline void planes(Texel* first,size_t stride,const NorthlightGI::Probe& p){
    first[0]=coefficients<0>(p);
    first[stride]=coefficients<1>(p);
    first[2*stride]=coefficients<2>(p);
}

inline bool same(const void* a,const void* b,size_t count=1){
    return count==0||!std::memcmp(a,b,count*sizeof(Texel));
}
}
