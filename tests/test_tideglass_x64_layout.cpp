#include "tideglass_x64_layout.h"
#include <cassert>
#include <string>

using namespace NorthlightTideglassX64;
namespace S {
// Its caller looks the type up in the LiquidType table through the client database record reader.
inline constexpr char lookup[]="\xe8????\x45\x33\xf6\x8b\xf8\x85\xc0\x74\x20\x8b\xd0\x48\x8d\x0d????\xe8????\x48\x8b\xd8\x48\x85\xc0\x74\x0d\x44\x39\x70\x30";
// The record reader: maximum at -0x18, minimum at -0x14 and the row pointers at +0x10.
inline constexpr char record[]="\x44\x8b\x41\xec\x41\x2b\xd0\x8b\x41\xe8\x41\x2b\xc0\x3b\xd0\x76\x03\x33\xc0\xc3\x48\x8b\x41\x10\x48\x8b\x04\xd0\xc3";
// A LiquidType row stores its sound bank at +0x14.
inline constexpr char row[]="\x8b\x48\x10\x89\x4f\x0c\x8b\x48\x14\x89\x4f\x10\x8b\x40\x40\x89\x47\x14";
// The WXL WaterHost type lookup reads the liquid settings bank: count at +4, entries at +8.
inline constexpr char bank[]="\x48\x8b\x05????\x48\x8b\xda\x48\x89\x01\x48\x8d\x0d????\xe8????\x89\x03";
inline constexpr char count[]="\x8b\x41\x04\xc3";
// Each liquid settings entry keeps texture lists of 24 bytes from +0x380.
inline constexpr char lists[]="\x48\x8d\x81\x80\x03\x00\x00\x48\x8b\xd9\x4a\x8d\x34\x6d\x00\x00\x00\x00\x49\x03\xf5\x48\x8d\x04\xf0\x48\x8b\xc8\x48\x89\x44\x24\x60\xe8";
// A texture's flags (+0x48), atlas (+0xa0, its GX texture at +0x18) and own GX texture (+0x80).
inline constexpr char texture[]="\xf6\x41\x48\x04\x48\x89\x7c\x24\x30\x74\x60\x48\x8b\x41\x78\x48\x85\xc0\x74\x33\x83\xfd\x01\x74\x17\x83\xfd\x02\x75\x06\x80\x78\x40\x00\x74\x0c\xe8????\x33\xc0\xe9????\xe8????\x48\x85\xf6\x74\x0d\x48\x8b\x06\x48\x8d\x53\x50\x48\x8b\xce\xff\x50\x10\x48\x8b\x8b\xa0\x00\x00\x00\x48\x85\xc9\x74\x18\xf6\x41\x02\x01\x74\x05\xe8????\x48\x8b\x83\xa0\x00\x00\x00\x48\x8b\x40\x18\xeb\x4e\x48\x83\x7b\x78\x00\x74\x08\x48\x8b\xcb\xe8????\x48\x83\xbb\x80\x00\x00\x00\x00\x75\x2e\x83\xfd\x01\x74\x0f\x83\xfd\x02\x75\x9b\x48\x8b\x43\x78\x80\x78\x40\x00\x75\x91\x48\x8b\xcb\xe8????\x48\x85\xf6\x74\x0d\x48\x8b\x06\x48\x8d\x53\x50\x48\x8b\xce\xff\x50\x10\x48\x8b\x83\x80\x00\x00\x00";
// ISetTexture binds the device texture a GX texture exposes at +0x40.
inline constexpr char bind[]="\xe8????\x4c\x8b\x47\x40\x8b\xd5\x48\x8b\xce\xe8????\x8b\x47\x2c";
// MovementMoveTransports walks the transport list and moves each type part (+0x2e0).
inline constexpr char move[]="\x48\x8d\x0d????\xe8????\x48\x8b\xd8\x48\x85\xc0\x74\x35\x66\x0f\x1f\x84\x00\x00\x00\x00\x00\x48\x8b\x8b\xe0\x02\x00\x00\x44\x8b\xc7\x8b\xd6\x48\x8b\x01\xff\x90\x18\x01\x00\x00\x48\x8b\xd3\x48\x8d\x0d????\xe8????";
// TSExplicitList: the member offset at +0, links at +8; a set low bit on next ends the list.
inline constexpr char first[]="\x48\x83\xc1\x08\xe9";
inline constexpr char next[]="\x48\x8b\x41\x08\xb9\x00\x00\x00\x00\xa8\x01\x48\x0f\x45\xc1\xc3";
inline constexpr char step[]="\x48\x83\xec\x28\xe8????\x48\x8b\xc8\x48\x83\xc4\x28\xe9";
inline constexpr char link[]="\x48\x8b\xc2\x48\x85\xd2\x74\x0b\x48\x8b\x11\x48\x8b\xc8\xe9";
inline constexpr char member[]="\x48\x8d\x04\x11\xc3";
// The ship type part's Move (vtable +0x118). On the current map it stores the route time (+0x48)
// and position (+0x38), then rebuilds its owner's (+8) world matrix at +0x2f0 from the position.
// On another map it only compares the owner's GUID (descriptors at +0x10).
inline constexpr char transport[]="\x39\x45\x6f\x74\x54\x48\x8b\x0d????\x4c\x8d\x05????\x41\xb9??\x00\x00\xba\x08\x00\x00\x00\xe8????\x48\x85\xc0\x0f\x84????\x48\x8b\x4f\x08\x48\x8b\x51\x10\x48\x8b\xc8\x48\x8b\x1a\x48\x8b\x10\xff\x92\x80\x00\x00\x00\x48\x3b\xc3\x0f\x85????\x8b\x4f\x54\xe8????\xe9????\x48\x8b\x07\x8b\xd3\x48\x8b\xcf\x89\x5f\x48\xff\x90\x48\x01\x00\x00\x45\x33\xc9\x4c\x8d\x45\x07\x8b\xd6\x89\x47\x54\x48\x8b\xcf\xe8????\x48\x8b\x4f\x08\x8b\x45\x0f\xf2\x0f\x10\x45\x07\xf2\x0f\x11\x47\x38\x89\x47\x40\x48\x8d\xb1\xf0\x02\x00\x00";
// After resetting that matrix to identity, Move writes the position into its translation row (+0x320).
inline constexpr char translation[]="\x8b\x47\x38\x89\x81\x20\x03\x00\x00\x8b\x47\x3c\x89\x81\x24\x03\x00\x00\x8b\x47\x40\x89\x81\x28\x03\x00\x00";
// The GO type 11 transport type part's constructor installs its vtable.
inline constexpr char transportType[]="\x48\x89\x5c\x24\x10\x48\x89\x74\x24\x18\x48\x89\x4c\x24\x08\x57\x48\x83\xec\x20\x48\x8b\xfa\x48\x8b\xd9\xe8????\x90\x48\x8d\x05????\x48\x89\x03\x33\xf6\x48\x89\x73\x58\x48\x89\x73\x60\x48\x89\x73\x68\x48\x89\x73\x70\xc7\x43\x78\xfa\x01\x00\x00";
// Move rebuilds its owner's world matrix (+0x2f0) from the rotation and the position.
inline constexpr char transportPose[]="\x48\x8b\x03\xff\x90\x88\x00\x00\x00\x48\x8b\xd0\x48\x8d\x8b\xf0\x02\x00\x00\xe8????\x8b\x47\x38\x89\x83\x20\x03\x00\x00\x8b\x47\x3c\x89\x83\x24\x03\x00\x00\x8b\x47\x40\x89\x83\x28\x03\x00\x00";
// The object manager list status command loads the manager from the thread's TLS block, then counts
// its visible list (+0x138) with the TSExplicitList helpers.
inline constexpr char objects[]="\x8b\x0d????\x33\xff\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x33\xf6\x41\xbe????\x33\xdb\x48\x8b\x04\xc8\x4d\x8b\x34\x06\x49\x8d\x8e????\xe8????\x48\x85\xc0\x74?\x90\x48\x8b\xd0\x49\x8d\x8e????\xff\xc3\xe8????";
// Removing an object from that list finds it by GUID in the manager's own hash table (the manager itself).
inline constexpr char objectTable[]="\x8b\x15????\x4c\x8d\x44\x24\x30\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x48\x89\x4c\x24\x30\xbb????\x48\x8b\x04\xd0\x8b\xd1\x48\x8b\x1c\x03\x48\x8b\xcb\xe8????\x48\x8b\xf8\x48\x85\xc0\x74?\x48\x8b\xd0\x48\x8d\x8b\x38\x01\x00\x00\xe8????\x85\xc0\x74";
// The table lookup uses the slot mask at +0x40, slot lists of 24 bytes from the array at +0x30
// (+0x28 + 8), each a TSExplicitList of the slot's objects.
inline constexpr char objectLookup[]="\x8b\x51\x40\x83\xfa\xff\x74?\x23\xd7\x48\x83\xc1\x28\xe8????\x48\x8b\xc8\x48\x8b\x28\xe8????\x48\x8b\xd8\x48\x85\xc0\x74?\x48\x8d\x0c\x2b\xe8????";
inline constexpr char objectSlot[]="\x8b\xc2\x48\x8d\x14\x40\x48\x8b\x41\x08\x48\x8d\x04\xd0\xc3";
// The ship type part's constructor installs its vtable.
inline constexpr char ship[]="\x48\x89\x4c\x24\x08\x53\x48\x83\xec\x20\x48\x8b\xd9\xe8????\x90\x48\x8d\x05????\x48\x89\x03\x48\x8d\x4b\x58\xe8????\xc7\x83\xb0\x00\x00\x00\x00\x00\x00\x00";
// World::SceneCamLiquidStatus writes the camera's liquid depth and returns its liquid type.
inline constexpr char status[]="\x48\x85\xc9\x74\x0c\xf3\x0f\x10\x05????\xf3\x0f\x11\x01\x8b\x05????\xc3";
// The Lua GetZonePVPInfo looks the child area up in AreaTable first, then the zone.
inline constexpr char zone[]="\x40\x53\x55\x56\x57\x48\x83\xec\x28\x44\x8b\x05????\x48\x8b\xe9\x8b\x05????\xbb\xff\xff\xff\xff\x8b\x15????"
    "\x41\x2b\xc0\x48\x8b\x3d????\x41\x2b\xd0\x3b\xc2\x76\x04\x33\xc0\xeb\x0c\x48\x8b\x04\xc7\x48\x85\xc0\x74\x03\x8b\x58\x10"
    "\x33\xf6\x48\x85\xc0\x8b\x05????\x40\x0f\x95\xc6\x41\x2b\xc0\x3b\xc2\x76\x04";
}


// Synthetic .text with independently movable functions and globals.
struct Code {
    static constexpr uintptr_t Rva=0x1000;
    std::string bytes=std::string(0x1100,'\xcc');
    template<size_t N> void put(size_t at,const char (&pattern)[N]){
        std::memcpy(&bytes[at],pattern,N-1);
    }
    void rel(size_t at,unsigned displacement,unsigned length,uintptr_t target){
        const auto delta=int32_t(int64_t(target)-int64_t(Rva+at+length));
        std::memcpy(&bytes[at+displacement],&delta,sizeof delta);
    }
    void u32(size_t at,uint32_t value){std::memcpy(&bytes[at],&value,sizeof value);}
    WaterLayout resolve() const {
        const CodeView view{bytes,Rva};
        return resolveWaterLayout(view,{0x100000,0x10000},{0x80000,0x1000},view,{},[](uintptr_t at){
            return at==Rva+0x1000?ImageRange{at,0x80}:ImageRange{};
        },[&](uintptr_t table){return table==0x80100?view.slice({Rva+0xb00,0x120}):CodeView{};});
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
    c.put(0xb00,S::transport);
    c.put(0xbc0,"\xc7\x46\x3c\x00\x00\x80\x3f\xc7\x46\x28\x00\x00\x80\x3f\xc7\x46\x14\x00\x00\x80\x3f\xc7\x06\x00\x00\x80\x3f");
    c.put(0xb00+0xe9,S::translation);
    c.put(0xc40,S::transportType);c.rel(0xc60,3,7,0x80400);
    c.put(0xd00,S::objects);c.rel(0xd00,2,6,0x105000);c.u32(0xd15,0x71350);c.u32(0xd26,0x138);c.u32(0xd3b,0x138);
    c.rel(0xd2a,1,5,Code::Rva+0x900);c.rel(0xd41,1,5,Code::Rva+0x980);
    c.put(0xd80,S::objectTable);c.rel(0xd80,2,6,0x105000);c.u32(0xd9a,0x71350);c.rel(0xdab,1,5,Code::Rva+0x1000);
    c.put(0x100e,S::objectLookup);c.rel(0x101c,1,5,Code::Rva+0x1080);c.rel(0x1027,1,5,Code::Rva+0x900);c.rel(0x1038,1,5,Code::Rva+0x920);
    c.put(0x1080,S::objectSlot);
    c.put(0xe80,S::zone);c.rel(0xe93,2,6,0x106028);c.rel(0xeca,2,6,0x106000);
    c.rel(0xe89,3,7,0x107004);c.rel(0xe9e,2,6,0x107000);c.rel(0xea7,3,7,0x107028);
    return c;
}

int main(){
    const auto layout=client().resolve();
    assert(layout.liquid&&layout.cameraDepth==0x101000&&layout.cameraType==0x101100&&layout.liquidTypes==0x102000);
    assert(layout.materials&&layout.liquidSettings==0x103000);
    assert(layout.transportList==0x104000);
    assert(layout.shipVtable==0x80100);
    assert(layout.ships);
    assert(layout.poses);

    // Camera state remains available when the material lookup fails proof.
    {auto c=client();c.rel(0x200,1,5,Code::Rva+0x180);const auto l=c.resolve();
     assert(l.cameraDepth==0x101000&&l.cameraType==0x101100&&!l.liquid&&!l.materials&&l.ships);}
    // A changed record reader rejects the liquid table layout.
    {auto c=client();c.bytes[0x300+3]='\xf0';assert(!c.resolve().liquid);}
    // Globals must be in .data and the liquid settings entries must follow the bank.
    {auto c=client();c.rel(0x105,4,8,0x90000);const auto l=c.resolve();assert(!l.cameraDepth&&!l.cameraType&&!l.liquid);}
    {auto c=client();c.rel(0x400,3,7,0x103010);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    {auto c=client();c.put(0x480,"\x8b\x41\x08\xc3");assert(!c.resolve().materials);}
    // Duplicate device bindings are ambiguous.
    {auto c=client();c.put(0xe00,S::bind);const auto l=c.resolve();assert(l.liquid&&!l.materials);}
    // Both list references must agree, the list helpers must keep their layout, and the vtable is read-only data.
    {auto c=client();c.rel(0x835,3,7,0x104008);assert(!c.resolve().ships);}
    {auto c=client();c.bytes[0x920+3]='\x10';assert(!c.resolve().ships);}
    {auto c=client();c.rel(0x990,1,5,Code::Rva+0x940);assert(!c.resolve().ships);}
    {auto c=client();c.rel(0xa13,3,7,0x100100);const auto l=c.resolve();assert(!l.ships&&l.liquid&&l.materials);}
    {auto c=client();c.bytes[0x800+31]='\xe8';assert(!c.resolve().ships);}
    // Only the Move selected by the vtable can establish the pose. A copy elsewhere is irrelevant.
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;const auto l=c.resolve();assert(l.ships&&!l.poses);}
    {auto c=client();c.put(0xe00,S::transport);assert(c.resolve().poses);
     c.bytes[0xbc6]=0;const auto l=c.resolve();assert(l.ships&&!l.poses);}
    {auto c=client();c.rel(0x835,3,7,0x104008);assert(!c.resolve().poses);}
    // The GO type 11 transport vtable comes from its constructor, needs proven ship poses and read-only data.
    assert(layout.transportVtable==0x80400&&!layout.transports);
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;assert(!c.resolve().transportVtable);}
    {auto c=client();c.rel(0xc60,3,7,0x100400);const auto l=c.resolve();assert(l.poses&&!l.transportVtable);}
    {auto c=client();c.put(0xe00,S::transportType);const auto l=c.resolve();assert(l.poses&&!l.transportVtable);}
    {auto c=client();c.rel(0xc60,3,7,0x80100);assert(!c.resolve().transportVtable);}
    // The area ids need one unique reader and two separate globals in .data.
    assert(layout.zone==0x106000&&layout.subzone==0x106028);
    {auto c=client();c.put(0xf80,S::zone);c.rel(0xf93,2,6,0x106028);c.rel(0xfca,2,6,0x106000);
     c.rel(0xf89,3,7,0x107004);c.rel(0xf9e,2,6,0x107000);c.rel(0xfa7,3,7,0x107028);const auto l=c.resolve();assert(!l.zone&&!l.subzone&&l.liquid);}
    {auto c=client();c.rel(0xe93,2,6,0x90000);const auto l=c.resolve();assert(!l.zone&&!l.subzone);}
    {auto c=client();c.rel(0xeca,2,6,0x106028);assert(!c.resolve().zone);}
    {auto c=client();c.rel(0xeca,2,6,0x106001);assert(!c.resolve().zone);}
    // The object manager's TLS index is in .data, its visible list is counted with the list helpers, and
    // the function that unlinks from it looks objects up in the manager's hash table with the same helpers.
    assert(layout.objects&&layout.tlsIndex==0x105000&&layout.managerSlot==0x71350);
    {auto c=client();c.u32(0xd9a,0x71358);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd80,2,6,0x105008);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xdab,1,5,Code::Rva+0x1008);assert(!c.resolve().objects);}
    {auto c=client();c.put(0x1040,S::objectLookup);
     c.rel(0x104e,1,5,Code::Rva+0x1080);c.rel(0x1059,1,5,Code::Rva+0x900);c.rel(0x106a,1,5,Code::Rva+0x920);
     assert(!c.resolve().objects);
     c.bytes[0x100e]=0;
     assert(c.resolve().objects);}
    {auto c=client();c.bytes[0x100e + 2]=0x48;assert(!c.resolve().objects);}
    {auto c=client();c.rel(0x101c,1,5,Code::Rva+0x900);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0x1027,1,5,Code::Rva+0x980);assert(!c.resolve().objects);}
    {auto c=client();c.put(0xe00,S::objectTable);c.rel(0xe00,2,6,0x105000);c.u32(0xe1a,0x71350);
     c.rel(0xe2b,1,5,Code::Rva+0x1000);assert(!c.resolve().objects);}
    {auto c=client();c.bytes[0xb00+0xe9+5]=0;assert(!c.resolve().objects);}
    {auto c=client();c.u32(0xd3b,0x140);const auto l=c.resolve();assert(l.poses&&!l.objects);}
    {auto c=client();c.u32(0xd15,0x71354);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd00,2,6,0x90000);assert(!c.resolve().objects);}
    {auto c=client();c.rel(0xd41,1,5,Code::Rva+0x920);assert(!c.resolve().objects);}
    {auto c=client();c.put(0xe00,S::objects);c.rel(0xe00,2,6,0x105000);c.u32(0xe15,0x71350);c.u32(0xe26,0x138);c.u32(0xe3b,0x138);
     c.rel(0xe2a,1,5,Code::Rva+0x900);c.rel(0xe41,1,5,Code::Rva+0x980);assert(!c.resolve().objects);}
    // A rebuild can move inside Move, but needs the owner and both field stores.
    {Code c;c.put(0x10,"\x41\x03\xdf\x44\x8b\xc3\x89\x5f\x48\xe8????\x66\x0f\x6f\x05");
     c.put(0x80,"\xf2\x0f\x11\x47\x38\x48\x8d\x8b\x98\x01\x00\x00\x89\x47\x40\xe8????");
     c.put(0x310,"\x48\x8b\x5f\x08\x48\x8b\xcb");c.put(0x317,S::transportPose);
     const CodeView view{c.bytes,Code::Rva};
     assert(transportPose(view));
     assert(!transportPose(view.slice({Code::Rva,0x310})));
     c.bytes[0x313]=0;assert(!transportPose(view));}
}
