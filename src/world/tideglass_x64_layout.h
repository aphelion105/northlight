#pragma once
#include "world_context_x64_layout.h"

namespace NorthlightTideglassX64 {
using NorthlightX64World::ImageRange;
using NorthlightX64World::uniqueCode;

// Client globals for Tideglass inputs, located from code signatures in the loaded
// WowClient64.exe. Each group is admitted only if every signature it relies on matches.
struct WaterLayout {
    uintptr_t cameraType=0,cameraDepth=0,liquidTypes=0,liquidSettings=0,transportList=0,shipVtable=0;
    bool liquid=false,materials=false,ships=false;
};

// Each '?' masks a relocation byte. All opcodes and field offsets match exactly.
namespace Signature {
// World::SceneCamLiquidStatus writes the camera's liquid depth and returns its liquid type.
inline constexpr char status[]="\x48\x85\xc9\x74\x0c\xf3\x0f\x10\x05????\xf3\x0f\x11\x01\x8b\x05????\xc3";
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
// The ship type part's constructor installs its vtable.
inline constexpr char ship[]="\x48\x89\x4c\x24\x08\x53\x48\x83\xec\x20\x48\x8b\xd9\xe8????\x90\x48\x8d\x05????\x48\x89\x03\x48\x8d\x4b\x58\xe8????\xc7\x83\xb0\x00\x00\x00\x00\x00\x00\x00";
}

struct CodeView {
    std::string_view bytes;
    uintptr_t rva=0;
    // Image-relative target of the rel32 operand at bytes[at+displacement] of an instruction this long.
    uintptr_t target(size_t at,unsigned displacement,unsigned length) const {
        if(at>=bytes.size()||length>bytes.size()-at||displacement+4>length)return 0;
        int32_t delta;
        std::memcpy(&delta,bytes.data()+at+displacement,sizeof delta);
        const int64_t result=int64_t(rva)+int64_t(at)+length+delta;
        return result>0?uintptr_t(result):0;
    }
    // Target of the call or jump (rel32) at an image-relative address.
    uintptr_t follow(uintptr_t address) const {return address>=rva?target(address-rva,1,5):0;}
    // Whether code at an image-relative address matches the pattern.
    template<size_t N> bool matches(uintptr_t address,const char (&pattern)[N]) const {
        if(address<rva||address-rva>bytes.size()||N-1>bytes.size()-(address-rva))return false;
        const auto* at=bytes.data()+(address-rva);
        return std::equal(pattern,pattern+N-1,at,[](char expected,char actual){return expected=='?'||expected==actual;});
    }
};

inline WaterLayout resolveWaterLayout(std::string_view code,uintptr_t textRva,ImageRange data,ImageRange readOnly){
    namespace S=Signature;
    WaterLayout out{};
    const CodeView view{code,textRva};
    const auto found=[&](size_t at){return at<code.size();};

    const auto status=uniqueCode(code,S::status),lookup=uniqueCode(code,S::lookup),row=uniqueCode(code,S::row);
    if(found(status)&&found(lookup)&&found(row)&&view.target(lookup,1,5)==textRva+status&&
       view.matches(view.target(lookup+0x17,1,5),S::record)){
        out.cameraDepth=view.target(status+5,4,8);
        out.cameraType=view.target(status+0x11,2,6);
        const auto table=view.target(lookup+0x10,3,7);
        out.liquidTypes=table>=0x18?table-0x18:0;
        out.liquid=data.contains(out.cameraDepth,4)&&data.contains(out.cameraType,4)&&data.contains(out.liquidTypes,0x30);
    }

    const auto bank=uniqueCode(code,S::bank);
    if(out.liquid&&found(bank)&&found(uniqueCode(code,S::lists))&&found(uniqueCode(code,S::texture))&&
       found(uniqueCode(code,S::bind))&&view.matches(view.target(bank+0x14,1,5),S::count)){
        out.liquidSettings=view.target(bank+0xd,3,7);
        out.materials=view.target(bank,3,7)==out.liquidSettings+8&&data.contains(out.liquidSettings,0x10);
    }

    const auto move=uniqueCode(code,S::move),ship=uniqueCode(code,S::ship);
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
    }
    return out;
}
}
