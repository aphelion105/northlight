#pragma once
#include "cpu_simd.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__SSE2__) || defined(NORTHLIGHT_X86_VARIANTS)
#include <emmintrin.h>
#endif
namespace NorthlightMaterialBytes {
// RGBA/BGRA share the alpha lane; partial trailing pixels are ignored.
inline std::uint8_t minimumAlphaBase(const std::uint8_t* bytes,std::size_t count){
    std::uint8_t low=255;std::size_t i=0;
#if defined(__SSE2__) || defined(NORTHLIGHT_X86_VARIANTS)
    auto lanes=_mm_set1_epi8(char(255));
    if(count>=64){
        auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes)),b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+16));
        auto c=_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+32)),d=_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+48));
        const auto first=_mm_min_epu8(_mm_min_epu8(a,b),_mm_min_epu8(c,d));
        if(_mm_movemask_epi8(_mm_cmpeq_epi8(first,_mm_setzero_si128()))&0x8888)return 0;
        for(i=64;count-i>=64;i+=64){
            a=_mm_min_epu8(a,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i)));
            b=_mm_min_epu8(b,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i+16)));
            c=_mm_min_epu8(c,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i+32)));
            d=_mm_min_epu8(d,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i+48)));
        }
        lanes=_mm_min_epu8(_mm_min_epu8(a,b),_mm_min_epu8(c,d));
    }
    for(;count-i>=16;i+=16)lanes=_mm_min_epu8(lanes,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i)));
    lanes=_mm_min_epu8(lanes,_mm_srli_si128(lanes,8));lanes=_mm_min_epu8(lanes,_mm_srli_si128(lanes,4));
    low=std::uint8_t(unsigned(_mm_cvtsi128_si32(lanes))>>24);
#endif
    for(i+=3;i<count;i+=4){low=std::min(low,bytes[i]);if(!low)return 0;}
    return low;
}
#ifdef NORTHLIGHT_X86_VARIANTS
NORTHLIGHT_SIMD_KERNEL("avx2")
inline std::uint8_t minimumAlphaAvx2(const std::uint8_t* bytes,std::size_t count){
    // Check alpha only. A zero color component must not terminate the scan.
    auto a=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes));
    auto b=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes+32));
    const auto first=_mm256_min_epu8(a,b);
    if(_mm256_movemask_epi8(_mm256_cmpeq_epi8(first,_mm256_setzero_si256()))&0x88888888u)return 0;
    std::size_t i=64;
    for(;count-i>=64;i+=64){
        a=_mm256_min_epu8(a,_mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes+i)));
        b=_mm256_min_epu8(b,_mm256_loadu_si256(reinterpret_cast<const __m256i*>(bytes+i+32)));
    }
    const auto both=_mm256_min_epu8(a,b);
    auto lanes=_mm_min_epu8(_mm256_castsi256_si128(both),_mm256_extracti128_si256(both,1));
    for(;count-i>=16;i+=16)lanes=_mm_min_epu8(lanes,_mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes+i)));
    lanes=_mm_min_epu8(lanes,_mm_srli_si128(lanes,8));
    lanes=_mm_min_epu8(lanes,_mm_srli_si128(lanes,4));
    auto low=std::uint8_t(unsigned(_mm_cvtsi128_si32(lanes))>>24);
    for(;count-i>=4;i+=4)low=std::min(low,bytes[i+3]);
    return low;
}
#endif
inline std::uint8_t minimumAlpha(const std::uint8_t* bytes,std::size_t count){
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=128&&NorthlightSimd::use(NorthlightSimd::Level::Avx2))return minimumAlphaAvx2(bytes,count);
#elif defined(NORTHLIGHT_ARM_NEON)
    if(count>=64&&NorthlightSimd::use(NorthlightSimd::Level::Neon)){
        auto lanes=vld4q_u8(bytes).val[3];
        if(!vminvq_u8(lanes))return 0;
        std::size_t i=64;
        for(;count-i>=64;i+=64)lanes=vminq_u8(lanes,vld4q_u8(bytes+i).val[3]);
        return std::min(vminvq_u8(lanes),minimumAlphaBase(bytes+i,count-i));
    }
#endif
    return minimumAlphaBase(bytes,count);
}
// Complete pixels only; source and destination may be identical, otherwise disjoint.
template<bool Opaque>
inline void swapRedBlueBase(const std::uint8_t* source,std::uint8_t* target,std::size_t bytes){
    std::size_t i=0;
#if defined(__SSE2__) || defined(NORTHLIGHT_X86_VARIANTS)
    const auto keep=_mm_set1_epi32(int(0xff00ff00u)),red=_mm_set1_epi32(0x00ff0000),blue=_mm_set1_epi32(0x000000ff);
    for(;bytes-i>=16;i+=16){const auto p=_mm_loadu_si128(reinterpret_cast<const __m128i*>(source+i));
        auto swapped=_mm_or_si128(_mm_and_si128(p,keep),_mm_or_si128(_mm_srli_epi32(_mm_and_si128(p,red),16),_mm_slli_epi32(_mm_and_si128(p,blue),16)));
        if constexpr(Opaque)swapped=_mm_or_si128(swapped,_mm_set1_epi32(int(0xff000000u)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(target+i),swapped);
    }
#endif
    for(;bytes-i>=4;i+=4){std::uint32_t p;std::memcpy(&p,source+i,4);p=(p&0xff00ff00u)|((p&0xff0000u)>>16)|((p&255u)<<16);if constexpr(Opaque)p|=0xff000000u;std::memcpy(target+i,&p,4);}
}
#if defined(NORTHLIGHT_X86_VARIANTS) || defined(NORTHLIGHT_ARM_NEON)
inline constexpr std::uint8_t SwapIndex[16]={2,1,0,3,6,5,4,7,10,9,8,11,14,13,12,15};
#endif
#ifdef NORTHLIGHT_X86_VARIANTS
template<bool Opaque>
NORTHLIGHT_SIMD_KERNEL("ssse3")
inline void swapSsse3(const std::uint8_t* src,std::uint8_t* dst,std::size_t bytes){
    const auto mask=_mm_loadu_si128(reinterpret_cast<const __m128i*>(SwapIndex));
    std::size_t i=0;
    for(;bytes-i>=16;i+=16){
        const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+i));
        auto color=_mm_shuffle_epi8(v,mask);
        if constexpr(Opaque)color=_mm_or_si128(color,_mm_set1_epi32(int(0xff000000u)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst+i),color);
    }
    if(i!=bytes)swapRedBlueBase<Opaque>(src+i,dst+i,bytes-i);
}
template<bool Opaque>
NORTHLIGHT_SIMD_KERNEL("avx2")
inline void swapAvx2(const std::uint8_t* src,std::uint8_t* dst,std::size_t bytes){
    const auto mask=_mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(SwapIndex)));
    std::size_t i=0;
    for(;bytes-i>=32;i+=32){
        const auto v=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src+i));
        auto color=_mm256_shuffle_epi8(v,mask);
        if constexpr(Opaque)color=_mm256_or_si256(color,_mm256_set1_epi32(int(0xff000000u)));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dst+i),color);
    }
    if(i!=bytes)swapRedBlueBase<Opaque>(src+i,dst+i,bytes-i);
}
#endif
// BGRX uploads do not carry alpha. Set it in the same pass as the shuffle.
template<bool Opaque=false>
inline void swapRedBlue(const std::uint8_t* src,std::uint8_t* dst,std::size_t bytes){
#ifdef NORTHLIGHT_X86_VARIANTS
    if(bytes>=64){
        const auto level=NorthlightSimd::support().selected;
        if(level>=NorthlightSimd::Level::Avx2)return swapAvx2<Opaque>(src,dst,bytes);
        if(level>=NorthlightSimd::Level::Ssse3)return swapSsse3<Opaque>(src,dst,bytes);
    }
#elif defined(NORTHLIGHT_ARM_NEON)
    if(bytes>=16&&NorthlightSimd::use(NorthlightSimd::Level::Neon)){
        const auto mask=vld1q_u8(SwapIndex);
        for(;bytes>=16;bytes-=16,src+=16,dst+=16){
            auto color=vqtbl1q_u8(vld1q_u8(src),mask);
            if constexpr(Opaque)color=vorrq_u8(color,vreinterpretq_u8_u32(vdupq_n_u32(0xff000000u)));
            vst1q_u8(dst,color);
        }
    }
#endif
    swapRedBlueBase<Opaque>(src,dst,bytes);
}
}
