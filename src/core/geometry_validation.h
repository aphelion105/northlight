#pragma once
#include "cpu_simd.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

// FGS2/3 little-endian bulk decoder. Validate the complete source fields
// before publication. Integer comparisons leave the FP environment alone.
namespace NorthlightGeometryValidation {
using Byte=std::uint8_t;
inline std::uint32_t field(const Byte* p){
    std::uint32_t bits;
    std::memcpy(&bits,p,sizeof bits);
    return bits;
}
inline bool verticesBase(const Byte* p,std::size_t count){
    for(;count;--count,p+=32)
        for(unsigned j=0;j<32;j+=4)
            if((field(p+j)&0x7fffffffu)>=0x7f800000u)return false;
    return true;
}
inline bool trianglesBase(const Byte* p,std::size_t count,std::uint32_t vertices,std::uint32_t materials){
    for(;count;--count,p+=16)
        if(field(p)>=vertices||field(p+4)>=vertices||field(p+8)>=vertices||field(p+12)>=materials)return false;
    return true;
}
#ifdef NORTHLIGHT_X86_VARIANTS
NORTHLIGHT_SIMD_KERNEL("avx2")
inline bool verticesAvx2(const Byte* p,std::size_t count){
    const auto magnitude=_mm256_set1_epi32(0x7fffffff);
    auto a=_mm256_setzero_si256(),b=a;
    for(;count>=2;count-=2,p+=64){
        const auto x=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p));
        const auto y=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p+32));
        a=_mm256_max_epi32(a,_mm256_and_si256(x,magnitude));
        b=_mm256_max_epi32(b,_mm256_and_si256(y,magnitude));
    }
    const auto bad=_mm256_cmpgt_epi32(_mm256_max_epi32(a,b),_mm256_set1_epi32(0x7f7fffff));
    return _mm256_testz_si256(bad,bad)&&verticesBase(p,count);
}
NORTHLIGHT_SIMD_KERNEL("avx2")
inline bool trianglesAvx2(const Byte* p,std::size_t count,std::uint32_t vertices,std::uint32_t materials){
    const auto limit=_mm256_setr_epi32(vertices,vertices,vertices,materials,vertices,vertices,vertices,materials);
    auto a=_mm256_setzero_si256(),b=a;
    for(;count>=4;count-=4,p+=64){
        a=_mm256_max_epu32(a,_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)));
        b=_mm256_max_epu32(b,_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p+32)));
    }
    const auto greaterOrEqual=_mm256_cmpeq_epi32(_mm256_min_epu32(_mm256_max_epu32(a,b),limit),limit);
    return _mm256_testz_si256(greaterOrEqual,greaterOrEqual)&&trianglesBase(p,count,vertices,materials);
}
#endif
inline bool vertices(const void* data,std::size_t count){
    const auto* p=static_cast<const Byte*>(data);
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=8&&NorthlightSimd::use(NorthlightSimd::Level::Avx2))return verticesAvx2(p,count);
#endif
    return verticesBase(p,count);
}
inline bool triangles(const void* data,std::size_t count,std::uint32_t vertexCount,std::uint32_t materialCount){
    const auto* p=static_cast<const Byte*>(data);
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=16&&NorthlightSimd::use(NorthlightSimd::Level::Avx2))return trianglesAvx2(p,count,vertexCount,materialCount);
#endif
    return trianglesBase(p,count,vertexCount,materialCount);
}
} // namespace NorthlightGeometryValidation
