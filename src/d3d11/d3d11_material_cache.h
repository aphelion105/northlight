#pragma once
#include <guiddef.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_set>
#include <vector>

namespace nl11 {
constexpr GUID materialVersion={0x1abdb67c,0x3548,0x4069,{0x90,0xac,0x12,0x6a,0xe1,0x68,0x88,0xb3}};
struct MaterialLayout {
    uint8_t layers=1,blend=0,active=1,uv[5]{};
};
static_assert(sizeof(MaterialLayout)==8);
enum class MaterialVertexKind {Normal,Hdr,HdrNormal,Emissive};
struct NeutralTerrainCode { std::vector<char> material,stock; };
template<class Accept,class AcceptVertex>
bool readMaterialCache(const std::filesystem::path &file,Accept accept,AcceptVertex acceptVertex,bool *hasCanopy=nullptr,bool *deviceDepth=nullptr) {
    std::ifstream in(file,std::ios::binary);
    auto read=[&](auto &value){return bool(in.read(reinterpret_cast<char*>(&value),sizeof value));};
    char magic[8]; uint32_t count=0;
    if (!read(magic) || !read(count) || !count || count>16384) return false;
    bool legacy=!std::memcmp(magic,"NLMAT11",8);
    const bool hdr=!std::memcmp(magic,"NLMAT18",8);
    const bool camera=hdr || !std::memcmp(magic,"NLMAT17",8);
    const bool depth=camera || !std::memcmp(magic,"NLMAT16",8);
    const bool normals=depth || !std::memcmp(magic,"NLMAT15",8);
    const bool shadows=normals || !std::memcmp(magic,"NLMAT14",8);
    const bool canopy=shadows || !std::memcmp(magic,"NLMAT13",8);
    if (!legacy && !canopy && std::memcmp(magic,"NLMAT12",8)) return false;
    std::unordered_set<uint64_t> seen;
    size_t total=0;
    const auto readDerivative=[&](uint32_t size,std::vector<char> &code) {
        if (size<32 || size>(1u<<20) || (total+=size)>(256u<<20)) return false;
        code.resize(size);
        return bool(in.read(code.data(),size)) && !std::memcmp(code.data(),"DXBC",4);
    };
    for (uint32_t i=0;i<count;++i) {
        uint64_t key; uint32_t kind,size;
        if (!read(key) || !read(kind) || !read(size) || !seen.insert(key).second || kind<1 || kind>7 ||
            size<32 || size>(1u<<20) || (total+=size)>(256u<<20)) return false;
        MaterialLayout layout;
        if (legacy) layout.blend=5;
        if (!legacy && (!read(layout) || !layout.layers || layout.layers>4 || layout.blend>4 ||
            !layout.active || layout.active>=(1u<<layout.layers))) return false;
        for (auto uv:layout.uv) if (uv>=16) return false;
        std::vector<char> code(size);
        if (!in.read(code.data(),size) || std::memcmp(code.data(),"DXBC",4)) return false;
        NeutralTerrainCode neutral;
        if (shadows) {
            uint32_t materialSize=0,stockSize=0;
            if (!read(materialSize) || !read(stockSize) || bool(materialSize)!=bool(stockSize)) return false;
            if (materialSize) {
                if (kind>2 || materialSize<32 || stockSize<32 || materialSize>(1u<<20) || stockSize>(1u<<20) ||
                    (total+=size_t(materialSize)+stockSize)>(256u<<20)) return false;
                neutral.material.resize(materialSize);neutral.stock.resize(stockSize);
                if (!in.read(neutral.material.data(),materialSize) || !in.read(neutral.stock.data(),stockSize) ||
                    std::memcmp(neutral.material.data(),"DXBC",4) || std::memcmp(neutral.stock.data(),"DXBC",4)) return false;
            }
        }
        std::vector<char> normal;
        if (normals && (!read(size) || (size && !readDerivative(size,normal)))) return false;
        std::vector<char> early;
        if (camera && (!read(size) || (size && (kind!=7 || !readDerivative(size,early))))) return false;
        if (!accept(key,kind,layout,std::move(code),std::move(neutral),std::move(normal),std::move(early))) return false;
    }
    std::unordered_set<uint64_t> hdrKeys;
    const unsigned tables=hdr?4u:normals?1u:0u;
    for (unsigned table=0;table<tables;++table) {
        const auto kind=static_cast<MaterialVertexKind>(table);
        if (!read(count) || count>16384) return false;
        seen.clear();
        for (uint32_t i=0;i<count;++i) {
            uint64_t key;uint32_t size;
            std::vector<char> code;
            if (!read(key) || !read(size) || !seen.insert(key).second || !readDerivative(size,code)) return false;
            if (kind==MaterialVertexKind::Hdr) hdrKeys.insert(key);
            if (kind==MaterialVertexKind::HdrNormal && !hdrKeys.count(key)) return false;
            if (kind==MaterialVertexKind::Emissive && hdrKeys.count(key)) return false;
            if (!acceptVertex(kind,key,std::move(code))) return false;
        }
    }
    if (in.peek()!=std::char_traits<char>::eof() || in.bad()) return false;
    if (hasCanopy) *hasCanopy=canopy;
    if (deviceDepth) *deviceDepth=depth;
    return true;
}
}
