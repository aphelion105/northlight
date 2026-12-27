#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include "../core/replay_mapped_read.h"

namespace nlvk {
// Blocks of the client's buffers that many instances name by index.
template<std::size_t Size> struct MappedBlocks {
    static constexpr std::uint32_t None=~0u;
    std::vector<std::array<unsigned char,Size>> blocks;
    std::vector<std::uint32_t> blockOf;   // per instance
    // Null when the instance has no readable block.
    const unsigned char* at(std::size_t instance)const{
        const auto index=blockOf[instance];
        return index==None?nullptr:blocks[index].data();
    }
};
// `indices` holds the address of each instance's block index, null when unreadable, and `locate(instance, index)` returns the
// address of that block or null. Index 0 means no block.
// Single reads of the client's video memory are slow, so they are grouped and each block is read once.
template<std::size_t Size,class Locate> MappedBlocks<Size> readMappedBlocks(const std::vector<const unsigned char*>& indices,Locate&& locate){
    MappedBlocks<Size> out;
    out.blockOf.assign(indices.size(),MappedBlocks<Size>::None);
    std::vector<std::uint32_t> values(indices.size(),0);
    std::vector<NorthlightMappedRead::Piece> pieces;
    pieces.reserve(indices.size());
    for(std::size_t i=0;i<indices.size();++i)if(indices[i])pieces.push_back({indices[i],&values[i]});
    NorthlightMappedRead::gather<4>(pieces);
    std::vector<const unsigned char*> found;
    std::unordered_map<const unsigned char*,std::uint32_t> known;
    for(std::size_t i=0;i<indices.size();++i){
        const unsigned char* bytes=values[i]?locate(i,values[i]):nullptr;
        if(!bytes)continue;
        const auto [entry,added]=known.try_emplace(bytes,std::uint32_t(found.size()));
        if(added)found.push_back(bytes);
        out.blockOf[i]=entry->second;
    }
    out.blocks.resize(found.size());
    pieces.clear();
    for(std::size_t i=0;i<found.size();++i)pieces.push_back({found[i],out.blocks[i].data()});
    NorthlightMappedRead::gather<Size>(pieces);
    return out;
}
}
