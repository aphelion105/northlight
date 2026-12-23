#pragma once
#define NORTHLIGHT_STATIC_ALPHA_VIEW 1
#include <algorithm>
#include "world_gi.h"
#include <atomic>
#include <cstdint>
#include <vector>

namespace StaticShadow {
// A model may outlive its upload for collision checks and device resets.
// Keep the bytes immutable, with no persistent x86 view of large masks.
#if defined(_WIN32) && !defined(_WIN64)
struct AlphaMemory {
    std::atomic<unsigned> backing{0},mapped{0},maps{0},failures{0},fallbacks{0};
};
inline AlphaMemory alphaMemory;
struct AlphaMask {
    size_t count;
    HANDLE section=nullptr;
    std::vector<uint8_t> small;
    AlphaMask(size_t n,NorthlightGI::TexelView rgba):count(n){
        auto fill=[&](uint8_t* out){
            const size_t copied=std::min(n,rgba.size()/4);
            for(size_t i=0;i<copied;++i)out[i]=rgba[4*i+3];
            std::fill(out+copied,out+n,255);
        };
        if(n>=16384){
            section=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,DWORD(n),nullptr);
            if(section){
                if(auto* dst=static_cast<uint8_t*>(MapViewOfFile(section,FILE_MAP_WRITE,0,0,n))){
                    fill(dst);UnmapViewOfFile(dst);alphaMemory.backing+=n;return;
                }
                CloseHandle(section);section=nullptr;
            }
            ++alphaMemory.fallbacks;
        }
        small.resize(n);fill(small.data());
    }
    ~AlphaMask(){if(section){CloseHandle(section);alphaMemory.backing-=count;}}
    AlphaMask(const AlphaMask&)=delete;
    AlphaMask& operator=(const AlphaMask&)=delete;
    size_t size()const{return count;}
    size_t capacity()const{return count;} // Logical byte budget includes backing.
};
#else
using AlphaMask=std::vector<uint8_t>;
#endif

// A failed map is a retryable upload failure. Never treat a missing view as
// opaque or reuse a texture based on a hash alone.
struct AlphaRead {
    const uint8_t* data=nullptr;
#if defined(_WIN32) && !defined(_WIN64)
    unsigned mapped=0;
    explicit AlphaRead(const AlphaMask* mask){
        if(!mask)return;
        if(!mask->section){data=mask->small.data();return;}
        data=static_cast<const uint8_t*>(MapViewOfFile(mask->section,FILE_MAP_READ,0,0,mask->size()));
        if(!data){++alphaMemory.failures;return;}
        mapped=mask->size();alphaMemory.mapped+=mapped;++alphaMemory.maps;
    }
    ~AlphaRead(){if(mapped){UnmapViewOfFile(data);alphaMemory.mapped-=mapped;}}
#else
    explicit AlphaRead(const AlphaMask* mask):data(mask?mask->data():nullptr){}
#endif
    AlphaRead(const AlphaRead&)=delete;
    AlphaRead& operator=(const AlphaRead&)=delete;
};
}
