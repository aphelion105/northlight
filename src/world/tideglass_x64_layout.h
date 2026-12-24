#pragma once
#include "world_context_x64_layout.h"

namespace NorthlightTideglassX64 {
using NorthlightX64World::ImageRange;
using NorthlightX64World::uniqueCode;

// Client globals for Tideglass inputs, located from code signatures in the loaded
// WowClient64.exe. Each group is admitted only if every signature it relies on matches.
struct WaterLayout {
    uintptr_t cameraType=0,cameraDepth=0,liquidTypes=0,liquidSettings=0,transportList=0,shipVtable=0;
    uintptr_t liquidRows=0;
    uintptr_t zone=0,subzone=0;   // the player's zone and its child area, both AreaTable ids
    bool liquid=false,materials=false,ships=false;
    // Whether the ship type part's Move proves the owner, route time and world matrix offsets.
    bool poses=false;
    // The GO type 11 transport type part (static boats and lifts) shares the ship's fields.
    // resolveWaterLayout finds its vtable; the host admits it once its Move is proven (transportPose).
    uintptr_t transportVtable=0;
    bool transports=false;
    // The object manager sits in the main thread's TLS block (TLS index global, slot offset). Its object
    // hash table (at the manager) holds the transports the server moves: with no client route they never
    // join the transport list. The host admits it once the TLS index is the image's own.
    uintptr_t tlsIndex=0;
    uint32_t managerSlot=0;
    bool objects=false;
};

// Each '?' masks a relocation byte. All opcodes and field offsets match exactly.
namespace Signature {
// World::SceneCamLiquidStatus writes the camera's liquid depth and returns its liquid type.
inline constexpr char status[]="\x48\x85\xc9\x74\x0c\xf3\x0f\x10\x05????\xf3\x0f\x11\x01\x8b\x05????\xc3";
// Its caller looks the type up in the LiquidType table through the client database record reader.
inline constexpr char lookup[]="\xe8????\x45\x33\xf6\x8b\xf8\x85\xc0\x74\x20\x8b\xd0\x48\x8d\x0d????\xe8????\x48\x8b\xd8\x48\x85\xc0\x74\x0d\x44\x39\x70\x30";
// The Lua GetZonePVPInfo looks the child area up in AreaTable first, then the zone.
inline constexpr char zone[]="\x40\x53\x55\x56\x57\x48\x83\xec\x28\x44\x8b\x05????\x48\x8b\xe9\x8b\x05????\xbb\xff\xff\xff\xff\x8b\x15????"
    "\x41\x2b\xc0\x48\x8b\x3d????\x41\x2b\xd0\x3b\xc2\x76\x04\x33\xc0\xeb\x0c\x48\x8b\x04\xc7\x48\x85\xc0\x74\x03\x8b\x58\x10"
    "\x33\xf6\x48\x85\xc0\x8b\x05????\x40\x0f\x95\xc6\x41\x2b\xc0\x3b\xc2\x76\x04";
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
inline constexpr char objects[]="\x8b\x0d????\x33?\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x33?\x41\xbe????\x33\xdb\x48\x8b\x04\xc8\x4d\x8b\x34\x06\x49\x8d\x8e????\xe8????\x48\x85\xc0\x74?\x90\x48\x8b\xd0\x49\x8d\x8e????\xff?\xe8????";
// Removing an object from that list finds it by GUID in the manager's own hash table (the manager itself).
inline constexpr char objectTable[]="\x8b\x15????\x4c\x8d\x44\x24\x30\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x48\x89\x4c\x24\x30\xbb????\x48\x8b\x04\xd0\x8b\xd1\x48\x8b\x1c\x03\x48\x8b\xcb\xe8????\x48\x8b\xf8\x48\x85\xc0\x74?\x48\x8b\xd0\x48\x8d\x8b\x38\x01\x00\x00\xe8????\x85\xc0\x74";
// The table lookup uses the slot mask at +0x40, slot lists of 24 bytes from the array at +0x30
// (+0x28 + 8), each a TSExplicitList of the slot's objects.
inline constexpr char objectLookup[]="\x8b\x51\x40\x83\xfa\xff\x74?\x23\xd7\x48\x83\xc1\x28\xe8????\x48\x8b\xc8\x48\x8b\x28\xe8????\x48\x8b\xd8\x48\x85\xc0\x74?\x48\x8d\x0c\x2b\xe8????";
inline constexpr char objectSlot[]="\x8b\xc2\x48\x8d\x14\x40\x48\x8b\x41\x08\x48\x8d\x04\xd0\xc3";
// The ship type part's constructor installs its vtable.
inline constexpr char ship[]="\x48\x89\x4c\x24\x08\x53\x48\x83\xec\x20\x48\x8b\xd9\xe8????\x90\x48\x8d\x05????\x48\x89\x03\x48\x8d\x4b\x58\xe8????\xc7\x83\xb0\x00\x00\x00\x00\x00\x00\x00";
}

using NorthlightX64World::CodeView;

// Search only the Move method named by this type's vtable. Its basic blocks
// move around between builds, including the stores of the route time (+0x48).
inline bool transportPose(CodeView move){
    const auto pose=move.unique(Signature::transportPose);
    if(pose)return move.matches(pose-7,"\x48\x8b\x5f\x08\x48\x8b\xcb")&&
        move.unique("\x41\x03?\x44\x8b\xc3\x89\x5f\x48\xe8????\x66\x0f\x6f\x05")&&
        move.unique("\xf2\x0f\x11\x47\x38\x48\x8d\x8b\x98\x01\x00\x00\x89\x47\x40\xe8????");
    return move.unique("\x8b\x5f\x7c\x3b\xd9\x78\x05\x89\x5f\x48\xeb\x02\x8b\xd9")&&
        move.unique("\xf2\x0f\x11\x47\x38\x89\x47\x40\x48\x8b\x5f\x08")&&
        move.unique("\x48\x8b\x5f\x08\x48\x8d\x54\x24\x30\x48\x8b\xcb\x48\x8b\x03\x48\x8d\xb3\xf0\x02\x00\x00"
                    "\xff\x90\x88\x00\x00\x00\x48\x8b\xd0\x48\x8b\xce\xe8????"
                    "\x8b\x47\x38\x89\x83\x20\x03\x00\x00\x8b\x47\x3c\x89\x83\x24\x03\x00\x00\x8b\x47\x40\x89\x83\x28\x03\x00\x00");
}

template<class FunctionBody>
WaterLayout resolveWaterLayout(std::string_view code,uintptr_t textRva,ImageRange data,ImageRange readOnly,FunctionBody body){
    namespace S=Signature;
    WaterLayout out{};
    const CodeView view{code,textRva};
    const auto found=[&](size_t at){return at<code.size();};

    // A caller can use the dry/submerged state without decoding any liquid material.
    const auto status=uniqueCode(code,S::status);
    if(found(status)){
        const auto depth=view.target(status+5,4,8),type=view.target(status+0x11,2,6);
        if(data.contains(depth,4)&&data.contains(type,4)&&depth!=type&&!(depth%4)&&!(type%4)){
            out.cameraDepth=depth;out.cameraType=type;
        }
    }
    const auto zone=uniqueCode(code,S::zone);
    if(found(zone)){
        const auto child=view.target(zone+0x13,2,6),parent=view.target(zone+0x4a,2,6);
        if(data.contains(child,4)&&data.contains(parent,4)&&child!=parent&&!(child%4)&&!(parent%4)){
            out.subzone=child;out.zone=parent;
        }
    }
    const auto lookup=out.cameraType?uniqueCode(code,S::lookup):code.size();
    if(found(lookup)&&view.target(lookup,1,5)==textRva+status&&
       view.matches(view.target(lookup+0x17,1,5),S::record)&&found(uniqueCode(code,S::row))){
        const auto table=view.target(lookup+0x10,3,7);
        out.liquidTypes=table>=0x18?table-0x18:0;
        out.liquid=data.contains(out.liquidTypes,0x30);
        if(out.liquid)out.liquidRows=out.liquidTypes+40;
    }

    const auto bank=out.liquid?uniqueCode(code,S::bank):code.size();
    if(found(bank)&&found(uniqueCode(code,S::lists))&&found(uniqueCode(code,S::texture))&&
       found(uniqueCode(code,S::bind))&&view.matches(view.target(bank+0x14,1,5),S::count)){
        out.liquidSettings=view.target(bank+0xd,3,7);
        out.materials=view.target(bank,3,7)==out.liquidSettings+8&&data.contains(out.liquidSettings,0x10);
    }

    const auto move=uniqueCode(code,S::move);
    const auto ship=found(move)?uniqueCode(code,S::ship):code.size();
    if(found(move)&&found(ship)){
        const auto first=view.target(move+7,1,5),step=view.target(move+0x3c,1,5);
        const auto next=view.follow(first+4),link=view.follow(step+4);
        const bool list=view.matches(first,S::first)&&view.matches(next,S::next)&&
            view.matches(step,S::step)&&view.follow(step+0x10)==next&&
            view.matches(link,S::link)&&view.matches(view.follow(link+0xe),S::member);
        out.transportList=view.target(move,3,7);
        out.shipVtable=view.target(ship+0x13,3,7);
        out.ships=list&&view.target(move+0x35,3,7)==out.transportList&&
            data.contains(out.transportList,0x18)&&readOnly.contains(out.shipVtable,26*8);
        const auto transport=out.ships?uniqueCode(code,S::transport):code.size();
        const auto translation=found(transport)?uniqueCode(code,S::translation):code.size();
        out.poses=found(translation)&&translation>transport&&translation-transport<512;
        const auto type=out.poses?uniqueCode(code,S::transportType):code.size();
        if(found(type)){
            out.transportVtable=view.target(type+0x20,3,7);
            if(!readOnly.contains(out.transportVtable,36*8)||out.transportVtable==out.shipVtable)out.transportVtable=0;
        }
        const auto objects=out.poses?uniqueCode(code,S::objects):code.size();
        if(found(objects)){
            uint32_t visible=0,again=0;
            std::memcpy(&out.managerSlot,code.data()+objects+21,4);
            std::memcpy(&visible,code.data()+objects+38,4);
            std::memcpy(&again,code.data()+objects+59,4);
            const auto first=view.target(objects+42,1,5),step=view.target(objects+65,1,5),next=view.follow(first+4);
            out.tlsIndex=view.target(objects,2,6);
            const auto table=uniqueCode(code,S::objectTable);
            uint32_t tableSlot=0;
            if(found(table))std::memcpy(&tableSlot,code.data()+table+26,4);
            // MSVC may change the prologue. Follow the caller and search only this callee.
            const auto lookup=found(table)?view.slice(body(view.target(table+43,1,5))).unique(S::objectLookup):0;
            out.objects=visible==again&&visible==0x138&&out.managerSlot<0x100000&&!(out.managerSlot%8)&&data.contains(out.tlsIndex,4)&&
                view.matches(first,S::first)&&view.matches(next,S::next)&&view.matches(step,S::step)&&view.follow(step+0x10)==next&&
                found(table)&&view.target(table,2,6)==out.tlsIndex&&tableSlot==out.managerSlot&&
                lookup&&view.matches(view.follow(lookup+14),S::objectSlot)&&
                view.follow(lookup+25)==first&&view.follow(lookup+42)==next;
        }
    }
    return out;
}
}
