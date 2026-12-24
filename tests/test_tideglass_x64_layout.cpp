#include "tideglass_x64_layout.h"
#include <cassert>
#include <string>

using namespace NorthlightTideglassX64;
namespace S=NorthlightTideglassX64::Signature;

// Synthetic .text with every signature placed once and its relocations pointing at the given targets.
struct Code {
    static constexpr uintptr_t Rva=0x1000;
    std::string bytes=std::string(0x1100,'\xcc');
    template<size_t N> void put(size_t at,const char (&pattern)[N]){
        for(size_t i=0;i+1<N;++i)bytes[at+i]=pattern[i]=='?'?'\0':pattern[i];
    }
    void rel(size_t at,unsigned displacement,unsigned length,uintptr_t target){
        const auto delta=int32_t(int64_t(target)-int64_t(Rva+at+length));
        std::memcpy(&bytes[at+displacement],&delta,sizeof delta);
    }
    void u32(size_t at,uint32_t value){std::memcpy(&bytes[at],&value,sizeof value);}
    WaterLayout resolve() const {
        return resolveWaterLayout(bytes,Rva,{0x100000,0x10000},{0x80000,0x1000},[](uintptr_t at){
            return at==Rva+0x1000?ImageRange{at,0x80}:ImageRange{};
        });
    }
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
    c.put(0xb00,S::transport);c.put(0xb00+0xe9,S::translation);
    c.put(0xc40,S::transportType);c.rel(0xc60,3,7,0x80400);
    c.put(0xd00,S::objects);c.rel(0xd00,2,6,0x105000);c.u32(0xd15,0x71350);c.u32(0xd26,0x138);c.u32(0xd3b,0x138);
    c.rel(0xd2a,1,5,Code::Rva+0x900);c.rel(0xd41,1,5,Code::Rva+0x980);
    c.put(0xd80,S::objectTable);c.rel(0xd80,2,6,0x105000);c.u32(0xd9a,0x71350);c.rel(0xdab,1,5,Code::Rva+0x1000);
    c.put(0x100e,S::objectLookup);c.rel(0x101c,1,5,Code::Rva+0x1080);c.rel(0x1027,1,5,Code::Rva+0x900);c.rel(0x1038,1,5,Code::Rva+0x920);
    c.put(0x1080,S::objectSlot);
    c.put(0xe80,S::zone);c.rel(0xe93,2,6,0x106028);c.rel(0xeca,2,6,0x106000);
    return c;
}

int main(){
    const auto layout=client().resolve();
    assert(layout.liquid&&layout.cameraDepth==0x101000&&layout.cameraType==0x101100&&layout.liquidTypes==0x102000);
    assert(layout.materials&&layout.liquidSettings==0x103000);
    assert(layout.ships&&layout.transportList==0x104000&&layout.shipVtable==0x80100&&layout.poses);

    // Camera state remains available when the material lookup fails proof.
    {auto c=client();c.rel(0x200,1,5,Code::Rva+0x180);const auto l=c.resolve();
     assert(l.cameraDepth==0x101000&&l.cameraType==0x101100&&!l.liquid&&!l.materials&&l.ships);}
    // A changed record reader rejects the liquid table layout.
    {auto c=client();c.bytes[0x300+3]='\xf0';assert(!c.resolve().liquid);}
    // Globals must be in .data and the liquid settings entries must follow the bank.
    {auto c=client();c.rel(0x105,4,8,0x90000);const auto l=c.resolve();assert(!l.cameraDepth&&!l.cameraType&&!l.liquid);}
    {auto c=client();c.rel(0x400,3,7,0x103010);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    {auto c=client();c.put(0x480,"\x8b\x41\x08\xc3");assert(!c.resolve().materials);}
    // A second copy of a signature is ambiguous.
    {auto c=client();c.put(0xe00,S::bind);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    // Both list references must agree, the list helpers must keep their layout, and the vtable is read-only data.
    {auto c=client();c.rel(0x835,3,7,0x104008);assert(!c.resolve().ships);}
    {auto c=client();c.bytes[0x920+3]='\x10';assert(!c.resolve().ships);}
    {auto c=client();c.rel(0x990,1,5,Code::Rva+0x940);assert(!c.resolve().ships);}
    {auto c=client();c.rel(0xa13,3,7,0x100100);const auto l=c.resolve();assert(!l.ships&&l.liquid&&l.materials);}
    {auto c=client();c.bytes[0x800+31]='\xe8';assert(!c.resolve().ships);}
    // Poses need the ship list, a unique Move and its translation writes right after the identity reset.
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;const auto l=c.resolve();assert(l.ships&&!l.poses);}
    {auto c=client();c.put(0xe00,S::transport);const auto l=c.resolve();assert(l.ships&&!l.poses);}
    {auto c=client();c.rel(0x835,3,7,0x104008);assert(!c.resolve().poses);}
    // The GO type 11 transport vtable comes from its constructor, needs proven ship poses and read-only data.
    assert(layout.transportVtable==0x80400&&!layout.transports);
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;assert(!c.resolve().transportVtable);}
    {auto c=client();c.rel(0xc60,3,7,0x100400);const auto l=c.resolve();assert(l.poses&&!l.transportVtable);}
    {auto c=client();c.put(0xe00,S::transportType);const auto l=c.resolve();assert(l.poses&&!l.transportVtable);}
    {auto c=client();c.rel(0xc60,3,7,0x80100);assert(!c.resolve().transportVtable);}
    // The area ids need one unique reader and two separate globals in .data.
    assert(layout.zone==0x106000&&layout.subzone==0x106028);
    {auto c=client();c.put(0xf80,S::zone);const auto l=c.resolve();assert(!l.zone&&!l.subzone&&l.liquid);}
    {auto c=client();c.rel(0xe93,2,6,0x90000);const auto l=c.resolve();assert(!l.zone&&!l.subzone);}
    {auto c=client();c.rel(0xeca,2,6,0x106028);assert(!c.resolve().zone);}
    {auto c=client();c.rel(0xeca,2,6,0x106001);assert(!c.resolve().zone);}
    // The object manager's TLS index is in .data, its visible list is counted with the list helpers, and
    // the function that unlinks from it looks objects up in the manager's hash table with the same helpers.
    assert(layout.objects&&layout.tlsIndex==0x105000&&layout.managerSlot==0x71350);
    {auto c=client();c.u32(0xd9a,0x71358);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd80,2,6,0x105008);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xdab,1,5,Code::Rva+0x1008);assert(!c.resolve().objects);}
    {auto c=client();c.put(0x1040,S::objectLookup);assert(!c.resolve().objects);
     c.bytes[0x100e]=0;
     c.rel(0x104e,1,5,Code::Rva+0x1080);c.rel(0x1059,1,5,Code::Rva+0x900);c.rel(0x106a,1,5,Code::Rva+0x920);
     assert(c.resolve().objects);}
    {auto c=client();c.bytes[0x100e + 2]=0x48;assert(!c.resolve().objects);}
    {auto c=client();c.rel(0x101c,1,5,Code::Rva+0x900);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0x1027,1,5,Code::Rva+0x980);assert(!c.resolve().objects);}
    {auto c=client();c.put(0xe00,S::objectTable);assert(!c.resolve().objects);}
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;assert(!c.resolve().objects);}
    {auto c=client();c.u32(0xd3b,0x140);const auto l=c.resolve();assert(l.poses&&!l.objects);}
    {auto c=client();c.u32(0xd15,0x71354);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd00,2,6,0x90000);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd41,1,5,Code::Rva+0x920);assert(!c.resolve().objects);}
    {auto c=client();c.put(0xe00,S::objects);assert(!c.resolve().objects);}
    // A rebuild can move inside Move, but needs the owner and both field stores.
    {Code c;c.put(0x10,"\x41\x03\xdf\x44\x8b\xc3\x89\x5f\x48\xe8????\x66\x0f\x6f\x05");
     c.put(0x80,"\xf2\x0f\x11\x47\x38\x48\x8d\x8b\x98\x01\x00\x00\x89\x47\x40\xe8????");
     c.put(0x310,"\x48\x8b\x5f\x08\x48\x8b\xcb");c.put(0x317,S::transportPose);
     const CodeView view{c.bytes,Code::Rva};
     assert(transportPose(view));
     assert(!transportPose(view.slice({Code::Rva,0x310})));
     c.bytes[0x313]=0;assert(!transportPose(view));}
}
