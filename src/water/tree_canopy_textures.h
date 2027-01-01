#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace NorthlightTreeCanopy {
struct CanopyMip {std::uint64_t fingerprint,hash;unsigned format,width,height;};
#include "tree_canopy_catalog.h"

// Derived from the generated catalog, including any newly reviewed formats.
// A negative result avoids touching the upload. A candidate still has to
// match both samples, its exact dimensions and the full logical mip.
constexpr unsigned formatBit(unsigned format){
    return format==0x31545844u?1u:format==0x33545844u?2u:format==0x35545844u?4u:format==21?8u:0u;
}
struct CatalogIndex {
    std::uint8_t widths[1025]{},heights[1025]{};
    std::array<unsigned,257> start{};
    constexpr CatalogIndex(){
        for(const auto& mip:canopyMips){
            widths[mip.width]|=formatBit(mip.format);
            heights[mip.height]|=formatBit(mip.format);
            ++start[1+(mip.fingerprint>>56)];
        }
        for(unsigned i=1;i<start.size();++i)start[i]+=start[i-1];
    }
};
inline constexpr CatalogIndex catalogIndex{};

inline std::uint64_t hashBytes(const unsigned char* bytes,std::size_t count,std::uint64_t hash=14695981039346656037ull){
    for(std::size_t i=0;i<count;++i)hash=(hash^bytes[i])*1099511628211ull;
    return hash;
}

// The stream already owns each complete CPU upload. Match two short samples
// first and verify the full mip only on a hit. Never read a texture back.
inline bool matches(unsigned format,unsigned w,unsigned h,const unsigned char* bytes,unsigned uploadRows,std::size_t pitch,
                    std::uint64_t logicalHash=0){
    if(!bytes||w<16||h<16||w>1024||h>1024)return false;
    if(!(catalogIndex.widths[w]&catalogIndex.heights[h]&formatBit(format)))return false;
    const bool bc1=format==0x31545844u,bc=format!=21;
    const unsigned rows=bc?(h+3)/4:h,rowBytes=bc?((w+3)/4)*(bc1?8:16):w*4;
    if(uploadRows!=rows||pitch<rowBytes)return false;
    const auto fingerprint=hashBytes(bytes+(2*rows/3)*pitch+rowBytes/3,8,
        hashBytes(bytes+(rows/3)*pitch+rowBytes/3,8));
    const auto prefix=unsigned(fingerprint>>56);
    for(unsigned i=catalogIndex.start[prefix];i<catalogIndex.start[prefix+1];++i){
        const auto& mip=canopyMips[i];
        if(mip.fingerprint!=fingerprint||mip.format!=format||mip.width!=w||mip.height!=h)continue;
        if(!logicalHash){
            logicalHash=14695981039346656037ull;
            for(unsigned y=0;y<rows;++y)logicalHash=hashBytes(bytes+y*pitch,rowBytes,logicalHash);
        }
        if(logicalHash==mip.hash)return true;
    }
    return false;
}

// The upload and draw both run on the replay thread. Only confirmed resources
// are stored, and overwrites and destruction remove their proof.
inline thread_local std::unordered_map<const void*,unsigned> identified;
inline void forget(const void* texture){identified.erase(texture);}
inline bool contains(const void* texture){return identified.find(texture)!=identified.end();}
inline void upload(const void* texture,unsigned level,unsigned format,unsigned w,unsigned h,
                   const unsigned char* bytes,unsigned uploadRows,std::size_t pitch,bool whole){
    if(!texture)return;
    if(!whole){forget(texture);return;}
    const auto entry=identified.find(texture);
    // The highest-resolution verified level wins, regardless of tail order.
    if(entry!=identified.end()&&level>entry->second)return;
    if(matches(format,w,h,bytes,uploadRows,pitch)){
        if(entry!=identified.end())entry->second=level;
        else try{identified.emplace(texture,level);}catch(...){}
    }else if(entry!=identified.end())identified.erase(entry);
}
} // namespace NorthlightTreeCanopy
