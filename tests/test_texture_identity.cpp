#include "texture_identity.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include "texture_sample_filter.inl"
using namespace NorthlightTextureIdentity;
using Bytes=std::vector<std::uint8_t>;
// Independent reference: plain FNV-1a64 over a byte sequence.
static std::uint64_t fnv(const Bytes &v) {
    std::uint64_t h=14695981039346656037ull;
    for (auto b:v) { h^=b; h*=1099511628211ull; }
    return h;
}
int main() {
    // pickMip: first mip with max(w,h)<=32 from `first`, else the last; reject >128 or empty chain.
    assert(pickMip(128,64,8,0)==2);
    assert(pickMip(64,64,1,0)==0);
    assert(pickMip(64,64,3,0)==1);
    assert(pickMip(256,256,9,0)==3);
    assert(pickMip(256,256,9,2)==3);
    assert(pickMip(16,16,5,3)==3);
    assert(pickMip(256,256,2,0)==1);   // last level is 128: accepted
    assert(pickMip(256,256,1,0)==-1);  // 256 > 128
    assert(pickMip(256,64,1,0)==-1);   // one side > 128
    assert(pickMip(8,8,1,1)==-1);

    // A8R8G8B8 2x2, BGRA memory order; pinned values computed independently with python.
    const Bytes bgra{10,20,30,255, 40,50,60,128, 70,80,90,64, 100,110,120,0};
    Bytes rgbaMem;
    for (size_t i=0;i<bgra.size();i+=4) { rgbaMem.push_back(bgra[i+2]); rgbaMem.push_back(bgra[i+1]); rgbaMem.push_back(bgra[i]); rgbaMem.push_back(bgra[i+3]); }
    auto a=identify(bgra.data(),bgra.size(),A8R8G8B8,2,2,true);
    assert(a.hash==0x1cc61bedb718f378ull && a.rgba==0xe3de02fae247dd68ull);
    assert(a.hash==fnv(bgra) && a.rgba==fnv(rgbaMem));
    assert(a.format==A8R8G8B8 && a.w==2 && a.h==2);
    auto b=identify(rgbaMem.data(),rgbaMem.size(),A8R8G8B8,2,2,false);
    assert(b.hash==a.hash && b.rgba==a.rgba);  // same picture, either memory order

    // Row pitch: padded rows hash the same as tight rows.
    Bytes padded; for (int y=0;y<2;++y) { padded.insert(padded.end(),bgra.begin()+y*8,bgra.begin()+y*8+8); padded.insert(padded.end(),{9,9,9,9}); }
    auto p=identify(padded.data(),padded.size(),A8R8G8B8,2,2,true,12);
    assert(p.hash==a.hash && p.rgba==a.rgba);

    // BC3 8x4 = two 16-byte blocks hashed raw; rgba stays 0. DXT1 uses 8-byte blocks.
    Bytes bc; for (int i=0;i<32;++i) bc.push_back(std::uint8_t((i*37+5)&255));
    auto c=identify(bc.data(),bc.size(),DXT5,8,4,true);
    assert(c.hash==0x8eff93dfb8141245ull && c.hash==fnv(bc) && c.rgba==0 && c.format==DXT5);
    Bytes bc1(bc.begin(),bc.begin()+16);
    assert(identify(bc1.data(),bc1.size(),DXT1,8,4,true).hash==fnv(bc1));

    // Independent generator values. Only the logical mip may participate,
    // even for an unaligned base or a padded row on a staging allocation.
    std::uint32_t key=0,other=0;
    assert(sample(bc.data(),bc.size(),DXT5,8,4,true,0,key) && key==0xc387224du);
    assert(sample(bc1.data(),bc1.size(),DXT1,8,4,true,0,key) && key==0xda8688fdu);
    assert(sample(bgra.data(),bgra.size(),A8R8G8B8,2,2,true,0,key));
    assert(sample(rgbaMem.data(),rgbaMem.size(),A8R8G8B8,2,2,false,0,other) && other==key);
    assert(sample(padded.data(),padded.size(),A8R8G8B8,2,2,true,12,other) && other==key);
    for (unsigned fmt:{unsigned(DXT1),unsigned(DXT3),unsigned(DXT5),unsigned(A8R8G8B8)}) {
        const unsigned rows=fmt==A8R8G8B8?128:32;
        const unsigned pitch=fmt==DXT1?256:512;
        Bytes source,upload{0};
        for (unsigned y=0;y<rows;++y) {
            for (unsigned x=0;x<pitch;++x) {
                source.push_back(std::uint8_t(source.size()*37+5));
                upload.push_back(source.back());
            }
            if (y+1<rows) upload.insert(upload.end(),17,0xcc);
        }
        assert(identify(upload.data()+1,upload.size()-1,fmt,128,128,true,pitch+17).hash==fnv(source));
        assert(sample(upload.data()+1,upload.size()-1,fmt,128,128,true,pitch+17,key));
        assert(key==(fmt==DXT1?0xc5ad1dd9u:fmt==DXT3?0x7d0806d9u:fmt==DXT5?0xbf0806d9u:0xc81fad38u));
        assert(backdropCandidate(key) && !backdropCandidate(0));
        upload[1]^=1; // Same sampled block, different full identity.
        assert(sample(upload.data()+1,upload.size()-1,fmt,128,128,true,pitch+17,other) && other==key);
        assert(identify(upload.data()+1,upload.size()-1,fmt,128,128,true,pitch+17).hash!=fnv(source));
        assert(!sample(upload.data()+1,upload.size()-2,fmt,128,128,true,pitch+17,key));
        assert(!sample(upload.data()+1,upload.size()-1,fmt,128,128,true,std::size_t(-1),key));
        assert(!identify(upload.data()+1,upload.size()-1,fmt,128,128,true,pitch-1).format);
    }

    // Rejections: unknown format, too few bytes, over 128.
    assert(identify(bgra.data(),bgra.size(),1234,2,2,true).format==0);
    assert(identify(bgra.data(),bgra.size()-1,A8R8G8B8,2,2,true).format==0);
    assert(identify(bgra.data(),bgra.size(),A8R8G8B8,129,1,true).format==0);
    std::puts("texture identity ok");
    return 0;
}
