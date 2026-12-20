#pragma once
#include "cpu_simd.h"
#include <cstddef>
#include <cstring>

// Whole 16-byte shader registers. Both destinations are disjoint from
// the source and from each other. No alignment, padding or FP assumptions.
// Native MSVC's optimized copies were faster than the explicit loop in
// the register-bank benchmark. Keep its memcpy even on AVX-capable hosts.
namespace NorthlightShaderRows {
#if defined(NORTHLIGHT_X86_VARIANTS) && (!defined(_MSC_VER) || defined(__clang__))
template<bool Mirror>
NORTHLIGHT_SIMD_KERNEL("avx")
inline void wide(unsigned char* dst,const unsigned char* src,std::size_t n,unsigned char* mirror){
    while(n>=8){
        const auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src));
        const auto b=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+32));
        const auto c=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+64));
        const auto d=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+96));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst),a);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst+32),b);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst+64),c);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst+96),d);
        if constexpr(Mirror){
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(mirror),a);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(mirror+32),b);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(mirror+64),c);
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(mirror+96),d);
            mirror+=128;
        }
        dst+=128;src+=128;n-=8;
    }
    for(;n>=2;n-=2,dst+=32,src+=32){
        const auto v=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst),v);
        if constexpr(Mirror){_mm256_storeu_si256(reinterpret_cast<__m256i*>(mirror),v);mirror+=32;}
    }
    if(n){
        const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst),v);
        if constexpr(Mirror)_mm_storeu_si128(reinterpret_cast<__m128i*>(mirror),v);
    }
}
#endif
inline void copy(void* dst,const void* src,std::size_t n,void* mirror=nullptr){
    if(!n)return;
#if defined(NORTHLIGHT_X86_VARIANTS) && (!defined(_MSC_VER) || defined(__clang__))
    if(n>=8&&NorthlightSimd::use(NorthlightSimd::Level::Avx)){
        auto* out=static_cast<unsigned char*>(dst);
        const auto* in=static_cast<const unsigned char*>(src);
        if(mirror)return wide<true>(out,in,n,static_cast<unsigned char*>(mirror));
        return wide<false>(out,in,n,nullptr);
    }
#endif
    std::memcpy(dst,src,16*n);
    if(mirror)std::memcpy(mirror,src,16*n);
}
}
