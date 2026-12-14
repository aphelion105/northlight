#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_WIN32) && defined(__i386__) && (defined(__clang__) || defined(__GNUC__))
#include <cpuid.h>
#include <smmintrin.h>
#endif

namespace NorthlightMappedRead {
#if defined(_WIN32) && defined(__i386__) && (defined(__clang__) || defined(__GNUC__))
inline bool available(){
    static const bool supported=[]{
        unsigned a=0,b=0,c=0,d=0;
        return __get_cpuid(1,&a,&b,&c,&d)&&(c&bit_SSE4_1)!=0;
    }();
    return supported;
}

// Native DYNAMIC data can be write-combined. On a necessary read, take
// each complete 64-byte line in order before touching the destination.
// Edge reads stay inside the exact Lock range even on unaligned slices.
__attribute__((target("sse4.1"),noinline))
inline void stream(unsigned char* dst,const unsigned char* src,std::size_t n){
    _mm_mfence();
    const auto offset=(-reinterpret_cast<std::uintptr_t>(src))&63u;
    if(offset){
        const auto first=offset<n?offset:n;
        std::memcpy(dst,src,first);dst+=first;src+=first;n-=first;
    }
    for(;n>=64;src+=64,dst+=64,n-=64){
        auto* p=reinterpret_cast<__m128i*>(const_cast<unsigned char*>(src));
        const auto a=_mm_stream_load_si128(p),b=_mm_stream_load_si128(p+1);
        const auto c=_mm_stream_load_si128(p+2),d=_mm_stream_load_si128(p+3);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst),a);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst+16),b);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst+32),c);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst+48),d);
    }
    if(n)std::memcpy(dst,src,n);
    _mm_mfence();
}
#else
inline bool available(){return false;}
inline void stream(unsigned char* dst,const unsigned char* src,std::size_t n){std::memcpy(dst,src,n);}
#endif
inline bool use(bool nativeDynamic,std::size_t bytes){
    return nativeDynamic&&bytes>=512&&available();
}
}
