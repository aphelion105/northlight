#pragma once
#include "utf8_path.h"
#include "../replay/actor_texture.h"
#include <fstream>
namespace NorthlightCelestialDisc {
struct MatchMip {unsigned width=0,height=0,format=0;std::vector<std::uint8_t> bytes,rgba;};
inline bool matchFormat(unsigned format,NorthlightActorTexture::Format& fmt){
    using F=NorthlightActorTexture::Format;
    switch(format){
    case 21:fmt=F::BGRA8;break;
    case 22:fmt=F::BGRX8;break;
    case 0x31545844:fmt=F::BC1;break;
    case 0x33545844:fmt=F::BC2;break;
    case 0x35545844:fmt=F::BC3;break;
    default:return false;
    }
    return true;
}
inline bool decodeMip(MatchMip& mip){
    NorthlightActorTexture::Format fmt;
    return matchFormat(mip.format,fmt)&&NorthlightActorTexture::decode(mip.bytes.data(),mip.bytes.size(),mip.width,mip.height,
        NorthlightActorTexture::rowBytes(mip.width,fmt),fmt,mip.rgba);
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
// Borrowed for the duration of a mapped read or upload callback. Neither
// the view nor the candidate's decoded pixels survive the comparison.
struct MatchView {
    unsigned width,height,format;
    const std::uint8_t* bytes;
    std::size_t size,pitch=0;
    bool rgbaOrder=false;
};
template<NorthlightActorTexture::Format F>
inline bool sameBlocks(const MatchView& view,const std::uint8_t* rgba){
    constexpr unsigned stride=F==NorthlightActorTexture::Format::BC1?8:16;
    for(unsigned y=0;y<view.height;y+=4)for(unsigned x=0;x<view.width;x+=4){
        const auto* block=view.bytes+(y/4)*view.pitch+(x/4)*stride;
        bool same=true;
        NorthlightActorTexture::decodeCompressed<F>(block,std::min(4u,view.width-x),std::min(4u,view.height-y),
            view.pitch,[&](unsigned dx,unsigned dy,const auto& value){
                if(std::memcmp(rgba+4*((y+dy)*view.width+x+dx),value.data(),4))same=false;
            });
        if(!same)return false;
    }
    return true;
}
inline bool samePixels(const MatchView& view,const std::uint8_t* other,bool swap,bool opaque){
    for(unsigned y=0;y<view.height;++y){
        const auto* row=view.bytes+y*view.pitch;
        for(unsigned x=0;x<view.width;++x,row+=4,other+=4){
            if(row[swap?2:0]!=other[0]||row[1]!=other[1]||row[swap?0:2]!=other[2]||
               (opaque?255:row[3])!=other[3])return false;
        }
    }
    return true;
}
inline bool matches(MatchView view,const std::vector<MatchMip>& reference){
    using F=NorthlightActorTexture::Format;
    F fmt;
    if(!view.bytes||!view.width||!view.height||view.width>128||view.height>128||!matchFormat(view.format,fmt))return false;
    const auto packed=NorthlightActorTexture::rowBytes(view.width,fmt);
    const auto rows=NorthlightActorTexture::rowCount(view.height,fmt);
    if(!view.pitch)view.pitch=packed;
    if(view.pitch<packed||view.size<packed||rows-1>(view.size-packed)/view.pitch)return false;
    if(view.rgbaOrder&&fmt!=F::BGRA8)return false;
    for(const auto& r:reference)if(view.width==r.width&&view.height==r.height){
        if(view.format==r.format&&r.bytes.size()==rows*packed){
            if(view.rgbaOrder){
                if(samePixels(view,r.bytes.data(),true,false))return true;
            }else{
                unsigned y=0;
                while(y<rows&&!std::memcmp(view.bytes+y*view.pitch,r.bytes.data()+y*packed,packed))++y;
                if(y==rows)return true;
            }
        }
        // Different block encodings can produce identical pixels. Decode
        // only as far as the first differing block and verify every hit.
        if(r.rgba.size()!=view.width*view.height*4)continue;
        const auto* pixels=r.rgba.data();
        if(fmt==F::BC1?sameBlocks<F::BC1>(view,pixels):
           fmt==F::BC2?sameBlocks<F::BC2>(view,pixels):
           fmt==F::BC3?sameBlocks<F::BC3>(view,pixels):
           samePixels(view,pixels,!view.rgbaOrder,fmt==F::BGRX8))return true;
    }
    return false;
}
inline bool matches(const MatchMip& mip,const std::vector<MatchMip>& reference){
    return matches(MatchView{mip.width,mip.height,mip.format,mip.bytes.data(),mip.bytes.size()},reference);
}
} // namespace NorthlightCelestialDisc
