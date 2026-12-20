#pragma once
#include "cpu_simd.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__SSE2__) || defined(NORTHLIGHT_X86_VARIANTS)
#include <emmintrin.h>
#if defined(_WIN32) && defined(__i386__) && (defined(__clang__) || defined(__GNUC__))
#include <smmintrin.h>
#include "replay_mapped_read.h"
#endif
#endif

namespace NorthlightPositionBounds {
namespace detail {
inline bool scanPositionsScalar(const void* data,std::size_t count,std::size_t stride,float* low,float* high){
    for(unsigned k=0;k<3;++k){low[k]=FLT_MAX;high[k]=-FLT_MAX;}
    for(std::size_t i=0;i<count;++i){
        float p[3];std::memcpy(p,static_cast<const unsigned char*>(data)+i*stride,sizeof p);
        for(unsigned k=0;k<3;++k){
            if(!std::isfinite(p[k]))return false;
            low[k]=std::min(low[k],p[k]);high[k]=std::max(high[k],p[k]);
        }
    }
    return true;
}
#ifdef NORTHLIGHT_X86_VARIANTS
// Process two XYZ records per iteration. A 16-byte load is legal only
// when a subsequent record supplies at least four more accessible bytes.
// Negative zero can win a tie in either half, so defer that case to the
// ordered reference along with subnormals, infinities and NaNs.
NORTHLIGHT_SIMD_KERNEL("avx2")
inline bool scanPositionsAvx2(const void* data,std::size_t count,std::size_t stride,float* low,float* high){
    const auto* p=static_cast<const unsigned char*>(data);
    auto lo=_mm256_set1_ps(FLT_MAX),hi=_mm256_set1_ps(-FLT_MAX);
    const auto xyz=_mm256_setr_epi32(-1,-1,-1,0,-1,-1,-1,0);
    const auto magnitude=_mm256_set1_epi32(0x7fffffff);
    const auto bias=_mm256_set1_epi32(0x7f800000),lastNormal=_mm256_set1_epi32(-0x01000001);
    std::size_t n=count;
    for(;n>2;n-=2,p+=2*stride){
        const auto first=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
        const auto second=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p+stride));
        const auto bits=_mm256_and_si256(xyz,_mm256_inserti128_si256(_mm256_castsi128_si256(first),second,1));
        const auto abs=_mm256_and_si256(bits,magnitude);
        const auto exceptional=_mm256_andnot_si256(_mm256_cmpeq_epi32(bits,_mm256_setzero_si256()),
            _mm256_cmpgt_epi32(_mm256_add_epi32(abs,bias),lastNormal));
        if(_mm256_movemask_ps(_mm256_castsi256_ps(exceptional)))
            return scanPositionsScalar(data,count,stride,low,high);
        lo=_mm256_min_ps(_mm256_castsi256_ps(bits),lo);
        hi=_mm256_max_ps(_mm256_castsi256_ps(bits),hi);
    }
    const auto lower=_mm_min_ps(_mm256_castps256_ps128(lo),_mm256_extractf128_ps(lo,1));
    const auto upper=_mm_max_ps(_mm256_castps256_ps128(hi),_mm256_extractf128_ps(hi,1));
    float l[4],h[4];_mm_storeu_ps(l,lower);_mm_storeu_ps(h,upper);
    for(;n;--n){
        float v[3];std::memcpy(v,p,12);
        for(unsigned j=0;j<3;++j){
            if(!std::isfinite(v[j]))return scanPositionsScalar(data,count,stride,low,high);
            l[j]=std::min(l[j],v[j]);h[j]=std::max(h[j],v[j]);
        }
        if(n>1)p+=stride;
    }
    std::memcpy(low,l,12);std::memcpy(high,h,12);
    return true;
}
#endif
}
// Caller validates the complete strided byte range; only XYZ is read.
inline bool scanPositions(const void* data,std::size_t count,std::size_t stride,float* low,float* high){
#if defined(__SSE2__) || defined(NORTHLIGHT_X86_VARIANTS)
#ifdef NORTHLIGHT_X86_VARIANTS
    if(count>=32&&stride>=12&&NorthlightSimd::use(NorthlightSimd::Level::Avx2))
        return detail::scanPositionsAvx2(data,count,stride,low,high);
#endif
    __m128 lo=_mm_set1_ps(FLT_MAX),hi=_mm_set1_ps(-FLT_MAX);
    const auto magnitude=_mm_set1_epi32(0x7fffffff),zero=_mm_setzero_si128();
    const auto bias=_mm_set1_epi32(0x7f800000),lastNormal=_mm_set1_epi32(-0x01000001);
    const auto* bytes=static_cast<const unsigned char*>(data);
    for(std::size_t i=0;i<count;++i){
        const auto* source=bytes+i*stride;
        const auto xy=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(source));
        std::int32_t z;std::memcpy(&z,source+8,sizeof(z));
        const auto bits=_mm_unpacklo_epi64(xy,_mm_cvtsi32_si128(z));
        const auto abs=_mm_and_si128(bits,magnitude);
        // Translate the positive normal encoding range to a single signed
        // comparison, then allow either sign of zero. Subnormals keep the
        // scalar path so DAZ/FTZ and the original zero sign stay authoritative.
        const auto exceptional=_mm_andnot_si128(_mm_cmpeq_epi32(abs,zero),
            _mm_cmpgt_epi32(_mm_add_epi32(abs,bias),lastNormal));
        if(_mm_movemask_ps(_mm_castsi128_ps(exceptional)))return detail::scanPositionsScalar(data,count,stride,low,high);
        const auto p=_mm_castsi128_ps(bits);
        // MINPS/MAXPS select the second operand on equality. Keep the prior
        // bound second to preserve std::min/max's signed-zero tie behavior.
        lo=_mm_min_ps(p,lo);hi=_mm_max_ps(p,hi);
    }
    float a[4],b[4];_mm_storeu_ps(a,lo);_mm_storeu_ps(b,hi);
    std::memcpy(low,a,3*sizeof(float));std::memcpy(high,b,3*sizeof(float));
    return true;
#else
    return detail::scanPositionsScalar(data,count,stride,low,high);
#endif
}

#if defined(__SSE2__) && defined(_WIN32) && defined(__i386__) && (defined(__clang__) || defined(__GNUC__))
// The first three lanes lie in one aligned transaction. Ignore the fourth
// lane and always fetch the last XYZ separately so it can end at the lock
// boundary. Preserve input order across tiles, including signed-zero ties.
__attribute__((target("sse4.1"),noinline))
inline bool scanAlignedPositions(const unsigned char* data,std::size_t count,std::size_t stride,float* low,float* high){
    constexpr std::size_t tile=128;
    alignas(16) __m128i xyz[tile];
    for(unsigned k=0;k<3;++k){low[k]=FLT_MAX;high[k]=-FLT_MAX;}
    _mm_mfence();
    while(count){
        const auto n=std::min(count,tile);
        const auto full=n-(n==count);
        for(std::size_t i=0;i<full;++i){
            auto* p=reinterpret_cast<__m128i*>(const_cast<unsigned char*>(data+i*stride));
            xyz[i]=_mm_stream_load_si128(p);
        }
        if(full<n)std::memcpy(&xyz[full],data+full*stride,12);
        float a[3],b[3];
        if(!scanPositions(xyz,n,sizeof(xyz[0]),a,b)){_mm_mfence();return false;}
        for(unsigned k=0;k<3;++k){low[k]=std::min(low[k],a[k]);high[k]=std::max(high[k],b[k]);}
        count-=n;
        if(count)data+=n*stride;
    }
    _mm_mfence();
    return true;
}

// Packed declarations (notably 36-byte models) put XYZ across aligned
// lanes. Stage bounded contiguous tiles from the existing mapped range.
// Advancing by whole vertices keeps the same ordered reduction as above.
inline bool scanPackedPositions(const unsigned char* data,std::size_t count,std::size_t stride,float* low,float* high){
    alignas(64) unsigned char staging[4096];
    const auto tile=sizeof(staging)/stride;
    for(unsigned k=0;k<3;++k){low[k]=FLT_MAX;high[k]=-FLT_MAX;}
    while(count){
        const auto n=std::min(count,tile);
        const auto bytes=n==count?(n-1)*stride+12:n*stride;
        NorthlightMappedRead::stream(staging,data,bytes);
        float a[3],b[3];
        if(!scanPositions(staging,n,stride,a,b))return false;
        for(unsigned k=0;k<3;++k){low[k]=std::min(low[k],a[k]);high[k]=std::max(high[k],b[k]);}
        count-=n;
        if(count)data+=bytes;
    }
    return true;
}
#endif
inline bool scanMappedPositions(const void* data,std::size_t count,std::size_t stride,float* low,float* high,bool streaming){
#if defined(__SSE2__) && defined(_WIN32) && defined(__i386__) && (defined(__clang__) || defined(__GNUC__))
    if(streaming&&count>=16&&stride>=16&&stride<=64&&((reinterpret_cast<std::uintptr_t>(data)|stride)&15u)==0)
        return scanAlignedPositions(static_cast<const unsigned char*>(data),count,stride,low,high);
    if(streaming&&count>=16&&stride>=12&&stride<=64)
        return scanPackedPositions(static_cast<const unsigned char*>(data),count,stride,low,high);
#else
    (void)streaming;
#endif
    return scanPositions(data,count,stride,low,high);
}
}
