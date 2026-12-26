#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <vector>

#if defined(_WIN32) && (defined(__i386__) || defined(__x86_64__)) && (defined(__clang__) || defined(__GNUC__))
#define NORTHLIGHT_STREAMED_READ 1
#include "cpu_simd.h"
#include <smmintrin.h>
#endif

namespace NorthlightMappedRead {
// Only the x86 renderer streams DYNAMIC buffers.
inline bool available(){
#if defined(NORTHLIGHT_STREAMED_READ) && defined(__i386__)
    return NorthlightSimd::use(NorthlightSimd::Level::Sse41);
#else
    return false;
#endif
}

#ifdef NORTHLIGHT_STREAMED_READ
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
inline void stream(unsigned char* dst,const unsigned char* src,std::size_t n){std::memcpy(dst,src,n);}
#endif
// Copies bytes that may be write-combined, on both architectures.
inline void copy(unsigned char* dst,const unsigned char* src,std::size_t n){
#ifdef NORTHLIGHT_STREAMED_READ
    if(NorthlightSimd::use(NorthlightSimd::Level::Sse41))return stream(dst,src,n);
#endif
    std::memcpy(dst,src,n);
}
struct Piece {const unsigned char* from;void* to;};
// Reads many small pieces of memory that may be write-combined, and sorts them. Reading on over a gap costs less than a new read,
// so near pieces share one copy.
template<std::size_t Size> inline void gather(std::vector<Piece>& pieces){
    constexpr std::uintptr_t Line=64,Gap=640;
    alignas(64) unsigned char lines[16384];
    std::sort(pieces.begin(),pieces.end(),[](const Piece& a,const Piece& b){return std::uintptr_t(a.from)<std::uintptr_t(b.from);});
    for(std::size_t i=0,next;i<pieces.size();i=next){
        const auto start=std::uintptr_t(pieces[i].from)&~(Line-1);   // whole lines stay inside the page
        auto end=std::uintptr_t(pieces[i].from)+Size;
        for(next=i+1;next<pieces.size();++next){
            const auto from=std::uintptr_t(pieces[next].from);
            if(from>end+Gap||from+Size+Line>start+sizeof lines)break;
            end=std::max(end,from+Size);
        }
        copy(lines,reinterpret_cast<const unsigned char*>(start),((end+Line-1)&~(Line-1))-start);
        for(auto k=i;k<next;++k)std::memcpy(pieces[k].to,lines+(std::uintptr_t(pieces[k].from)-start),Size);
    }
}
inline bool use(bool nativeDynamic,std::size_t bytes){
    return nativeDynamic&&bytes>=512&&available();
}
}
