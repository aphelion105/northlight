// BLP2 terrain cube strips can be either block-compressed or raw BGRA.
#include "world/world_texture.h"
#include <cassert>
#include <cstdio>

using namespace water::world;

namespace {
void Write(std::vector<uint8_t>& data, unsigned at, unsigned value)
{
    for (unsigned i=0;i<4;++i) data[at+i]=uint8_t(value>>(8*i));
}

std::vector<uint8_t> Strip()
{
    std::vector<uint8_t> data(1172);
    std::memcpy(data.data(),"BLP2",4);
    data[4]=1; data[8]=3; data[10]=2; data[11]=1;
    Write(data,12,768); Write(data,16,128);
    for (unsigned level=0,h=128;h;h>>=1,++level) {
        Write(data,20+4*level,unsigned(data.size()));
        Write(data,84+4*level,6*h*h*4);
        for (unsigned y=0;y<h;++y)
            for (unsigned x=0;x<6*h;++x)
                data.insert(data.end(),{uint8_t(x),uint8_t(y),uint8_t(level),uint8_t(42)});
    }
    return data;
}
}

int main()
{
    auto data=Strip();
    Texture texture;
    constexpr unsigned fullBytes=4*(128*128*4-1)/3;
    const auto decode=[&](unsigned budget=fullBytes, unsigned maxDimension=0, unsigned bias=0){
        return DecodeBlp({data.data(),data.size()},budget,texture,TextureMips::Complete,maxDimension,bias);
    };
    assert(decode()==TextureError::None);
    assert(texture.format==TextureFormat::Bgra8 && texture.mips.size()==8);
    for (unsigned level=0;level<8;++level) {
        const auto& m=texture.mips[level];
        const unsigned n=128>>level;
        assert(m.width==n && m.height==n && m.bytes.size()==4*n*n);
        for (unsigned y=0;y<n;++y) for (unsigned x=0;x<n;++x) {
            const auto* p=m.bytes.data()+4*(y*n+x);
            assert(p[0]==x && p[1]==y && p[2]==level && p[3]==255);
        }
    }
    assert(decode(fullBytes-1)==TextureError::Budget);
    data[9]=8;
    assert(decode(fullBytes,64,1)==TextureError::None);
    assert(texture.mips.size()==6 && texture.mips.front().width==32 && texture.mips.back().bytes[3]==42);
    data[9]=4;
    assert(decode()==TextureError::Format);
    data[9]=8;
    data.pop_back();
    assert(decode()==TextureError::Mips);
    data.push_back(42);
    Write(data,24,1172);
    assert(decode(fullBytes,32)==TextureError::Mips);
    Write(data,12,767);
    assert(decode()==TextureError::Dimensions);
    assert(texture.mips.size()==6 && texture.mips.front().width==32 && texture.mips.back().bytes[3]==42);

    // A regular image keeps its full row stride and authored alpha.
    data[11]=0; Write(data,12,4); Write(data,16,2); Write(data,84,32);
    assert(decode(32)==TextureError::None && texture.mips.size()==1);
    assert(texture.mips[0].bytes.size()==32 && texture.mips[0].bytes[28]==7 && texture.mips[0].bytes[31]==42);
    // A BC1 strip stops at the last whole block per face.
    data[8]=2; data[10]=0; data[11]=1;
    Write(data,12,24); Write(data,16,4); Write(data,84,48);
    assert(decode(8)==TextureError::None && texture.format==TextureFormat::Bc1);
    assert(texture.mips.size()==1 && texture.mips[0].bytes.size()==8 && texture.mips[0].width==4);
    std::puts("TIDEGLASS_BLP_PASS raw and BC strips, alpha, mip spans, budgets and rollback");
}
