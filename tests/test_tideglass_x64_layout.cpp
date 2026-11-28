#include "tideglass_x64_layout.h"
#include <cassert>
#include <string>

using namespace NorthlightTideglassX64;
namespace S=NorthlightTideglassX64::Signature;

// Synthetic .text with every signature placed once and its relocations pointing at the given targets.
struct Code {
    static constexpr uintptr_t Rva=0x1000;
    std::string bytes=std::string(0x1000,'\xcc');
    template<size_t N> void put(size_t at,const char (&pattern)[N]){
        for(size_t i=0;i+1<N;++i)bytes[at+i]=pattern[i]=='?'?'\0':pattern[i];
    }
    void rel(size_t at,unsigned displacement,unsigned length,uintptr_t target){
        const auto delta=int32_t(int64_t(target)-int64_t(Rva+at+length));
        std::memcpy(&bytes[at+displacement],&delta,sizeof delta);
    }
    WaterLayout resolve() const {return resolveWaterLayout(bytes,Rva,{0x100000,0x10000},{0x80000,0x1000});}
};

Code client(){
    Code c;
    c.put(0x100,S::status);c.rel(0x105,4,8,0x101000);c.rel(0x111,2,6,0x101100);
    c.put(0x200,S::lookup);c.rel(0x200,1,5,Code::Rva+0x100);c.rel(0x210,3,7,0x102018);c.rel(0x217,1,5,Code::Rva+0x300);
    c.put(0x300,S::record);
    c.put(0x380,S::row);
    c.put(0x400,S::bank);c.rel(0x400,3,7,0x103008);c.rel(0x40d,3,7,0x103000);c.rel(0x414,1,5,Code::Rva+0x480);
    c.put(0x480,S::count);
    c.put(0x500,S::lists);
    c.put(0x600,S::texture);
    c.put(0x700,S::bind);
    c.put(0x800,S::move);c.rel(0x800,3,7,0x104000);c.rel(0x807,1,5,Code::Rva+0x900);
    c.rel(0x835,3,7,0x104000);c.rel(0x83c,1,5,Code::Rva+0x980);
    c.put(0x900,S::first);c.rel(0x904,1,5,Code::Rva+0x920);
    c.put(0x920,S::next);
    c.put(0x980,S::step);c.rel(0x984,1,5,Code::Rva+0x9c0);c.rel(0x990,1,5,Code::Rva+0x920);
    c.put(0x9c0,S::link);c.rel(0x9ce,1,5,Code::Rva+0x9e0);
    c.put(0x9e0,S::member);
    c.put(0xa00,S::ship);c.rel(0xa13,3,7,0x80100);
    return c;
}

int main(){
    const auto layout=client().resolve();
    assert(layout.liquid&&layout.cameraDepth==0x101000&&layout.cameraType==0x101100&&layout.liquidTypes==0x102000);
    assert(layout.materials&&layout.liquidSettings==0x103000);
    assert(layout.ships&&layout.transportList==0x104000&&layout.shipVtable==0x80100);

    // The lookup must call this status function; materials need admitted liquid types.
    {auto c=client();c.rel(0x200,1,5,Code::Rva+0x180);const auto l=c.resolve();assert(!l.liquid&&!l.materials&&l.ships);}
    // A changed record reader rejects the liquid table layout.
    {auto c=client();c.bytes[0x300+3]='\xf0';assert(!c.resolve().liquid);}
    // Globals must be in .data and the liquid settings entries must follow the bank.
    {auto c=client();c.rel(0x105,4,8,0x90000);assert(!c.resolve().liquid);}
    {auto c=client();c.rel(0x400,3,7,0x103010);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    {auto c=client();c.put(0x480,"\x8b\x41\x08\xc3");assert(!c.resolve().materials);}
    // A second copy of a signature is ambiguous.
    {auto c=client();c.put(0xc00,S::bind);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    // Both list references must agree, the list helpers must keep their layout, and the vtable is read-only data.
    {auto c=client();c.rel(0x835,3,7,0x104008);assert(!c.resolve().ships);}
    {auto c=client();c.bytes[0x920+3]='\x10';assert(!c.resolve().ships);}
    {auto c=client();c.rel(0x990,1,5,Code::Rva+0x940);assert(!c.resolve().ships);}
    {auto c=client();c.rel(0xa13,3,7,0x100100);const auto l=c.resolve();assert(!l.ships&&l.liquid&&l.materials);}
    {auto c=client();c.bytes[0x800+31]='\xe8';assert(!c.resolve().ships);}
}
