#pragma once
#include "utf8_path.h"
#include "../replay/actor_texture.h"
#include <fstream>
namespace NorthlightCelestialDisc {
struct MatchMip {unsigned width=0,height=0,format=0;std::vector<std::uint8_t> bytes,rgba;};
inline bool decodeMip(MatchMip& mip){
    using F=NorthlightActorTexture::Format;F fmt;unsigned pitch=0;
    switch(mip.format){case 21:fmt=F::BGRA8;pitch=mip.width*4;break;case 22:fmt=F::BGRX8;pitch=mip.width*4;break;
    case 0x31545844:fmt=F::BC1;pitch=((mip.width+3)/4)*8;break;
    case 0x33545844:fmt=F::BC2;pitch=((mip.width+3)/4)*16;break;
    case 0x35545844:fmt=F::BC3;pitch=((mip.width+3)/4)*16;break;default:return false;}
    return NorthlightActorTexture::decode(mip.bytes.data(),mip.bytes.size(),mip.width,mip.height,pitch,fmt,mip.rgba);
}
inline bool loadMatch(const std::string& path,std::vector<MatchMip>& out){
    std::ifstream f(NorthlightFiles::pathFromUtf8(path),std::ios::binary|std::ios::ate);if(!f||f.tellg()>200000)return false;f.seekg(0);
    std::uint32_t header[3]={};f.read(reinterpret_cast<char*>(header),12);
    if(!f||header[0]!=0x314d4346||header[1]!=1||!header[2]||header[2]>16)return false;
    std::vector<MatchMip> candidate;
    for(unsigned i=0;i<header[2];++i){
        std::uint32_t h[4]={};f.read(reinterpret_cast<char*>(h),16);
        if(!f||!h[0]||!h[1]||h[0]>128||h[1]>128||!h[3]||h[3]>128*128*4)return false;
        MatchMip m;m.width=h[0];m.height=h[1];m.format=h[2];m.bytes.resize(h[3]);f.read(reinterpret_cast<char*>(m.bytes.data()),h[3]);
        if(!f||!decodeMip(m))return false;candidate.push_back(std::move(m));
    }
    if(f.peek()!=std::char_traits<char>::eof())return false;out=std::move(candidate);return true;
}
inline bool matches(MatchMip& candidate,const std::vector<MatchMip>& reference){
    for(const auto& r:reference)if(candidate.width==r.width&&candidate.height==r.height){
        if(candidate.format==r.format&&candidate.bytes==r.bytes)return true;
        if(candidate.rgba.empty()&&!decodeMip(candidate))return false;
        if(candidate.rgba==r.rgba)return true;
    }
    return false;
}
} // namespace NorthlightCelestialDisc
