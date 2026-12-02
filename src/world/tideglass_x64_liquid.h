#pragma once
#include "tideglass_x64_inputs.h"
#include "tideglass_x64_layout.h"
#include "world_context_x64_image.h"
#include <algorithm>
#include <intrin.h>

namespace NorthlightTideglassX64 {
using NorthlightX64World::read;

// The ship type part's position (slot 22) and speed (slot 25) getters read the fields readShips uses.
inline bool shipGetters(uintptr_t base,uintptr_t vtable){
    uintptr_t position=0,speed=0;
    unsigned char positionCode[19]={},speedCode[6]={};
    static constexpr unsigned char positionGetter[19]={0x8b,0x41,0x40,0xf2,0x0f,0x10,0x41,0x38,0xf2,0x0f,0x11,0x02,0x89,0x42,0x08,0x48,0x8b,0xc2,0xc3};
    static constexpr unsigned char speedGetter[6]={0xf3,0x0f,0x10,0x41,0x44,0xc3};
    return read(base+vtable+22*sizeof(uintptr_t),position)&&read(base+vtable+25*sizeof(uintptr_t),speed)&&
        read(position,positionCode)&&read(speed,speedCode)&&
        !std::memcmp(positionCode,positionGetter,sizeof positionCode)&&!std::memcmp(speedCode,speedGetter,sizeof speedCode);
}

inline const WaterLayout& waterLayout(){
    static const WaterLayout resolved=[]{
        const auto& image=NorthlightX64World::verifiedImage();
        const auto base=image.world.base;
        if(!base)return WaterLayout{};
        std::unique_ptr<char[]> code(new(std::nothrow) char[image.text.size]);
        if(!code||!read(base+image.text.rva,code.get(),image.text.size))return WaterLayout{};
        auto layout=resolveWaterLayout({code.get(),image.text.size},image.text.rva,image.data,image.readOnly);
        layout.ships=layout.ships&&shipGetters(base,layout.shipVtable);
        layout.poses=layout.poses&&layout.ships;
        // GO type 11 transports share the ship getters and their Move writes the same pose.
        uintptr_t move=0;
        const CodeView view{{code.get(),image.text.size},image.text.rva};
        layout.transports=layout.poses&&layout.transportVtable&&shipGetters(base,layout.transportVtable)&&
            read(base+layout.transportVtable+35*sizeof(uintptr_t),move)&&move>base&&
            view.matches(move-base+Signature::transportPoseOffset,Signature::transportPose);
        // The object manager's TLS index must be the one the image's TLS directory names.
        IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS64 nt{};IMAGE_TLS_DIRECTORY64 tls{};
        layout.objects=layout.objects&&read(base,dos)&&read(base+dos.e_lfanew,nt)&&
            nt.OptionalHeader.NumberOfRvaAndSizes>IMAGE_DIRECTORY_ENTRY_TLS&&
            nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS].VirtualAddress&&
            read(base+nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS].VirtualAddress,tls)&&
            tls.AddressOfIndex==base+layout.tlsIndex;
        return layout;
    }();
    return resolved;
}

struct Rows {
    uintptr_t records[512]={};
    unsigned minimum=0,count=0;
    WaterHostLiquidKind kind(unsigned id) const {
        if(id<minimum||id-minimum>=count)return WaterHostLiquidUnknown;
        const auto row=records[id-minimum];
        struct {unsigned id;std::byte gap[16];unsigned soundBank;} data{};
        if(!row||!read(row,data)||data.id!=id)return WaterHostLiquidUnknown;
        return liquidKind(data.soundBank);
    }
};

inline Rows liquidTypes(uintptr_t base,const WaterLayout& layout){
    Rows result;
    struct {unsigned max,min;std::byte gap[32];uintptr_t rows;} table{};
    if(!read(base+layout.liquidTypes,table)||table.max<table.min||table.max-table.min>=std::size(result.records))return result;
    const unsigned count=table.max-table.min+1;
    if(table.rows&&read(table.rows,result.records,count*sizeof(uintptr_t))){result.minimum=table.min;result.count=count;}
    return result;
}

// A transport's pose. Its type part's Move rebuilds the owner's world matrix (+0x2f0) without
// scale; CGGameObject_C's own rebuild (vtable slot 5), which a server-moved transport gets, scales it.
// The update-field descriptors (+0x10) hold the GUID at 0 and scale at +0x10, which
// CGGameObject_C's scale getter (vtable slot 15) confirms; GAMEOBJECT_DISPLAYID is field 8.
inline bool readPose(uintptr_t object,uintptr_t typeData,Ship& ship,bool applyScale=true){
    static constexpr unsigned char scaleGetter[10]={0x48,0x8b,0x41,0x10,0xf3,0x0f,0x10,0x40,0x10,0xc3};
    uintptr_t owner=0,vtable=0,getter=0,fields=0;
    unsigned char code[sizeof scaleGetter]={};
    float scale=0;
    if(!read(typeData+8,owner)||owner!=object)return false;
    if(!read(object,vtable)||vtable>UINTPTR_MAX-0x80||!read(vtable+15*sizeof(uintptr_t),getter)||!read(getter,code))return false;
    if(std::memcmp(code,scaleGetter,sizeof code))return false;
    if(!read(object+0x10,fields)||fields>UINTPTR_MAX-0x24||!read(fields,ship.guid)||!read(fields+0x10,scale)||
       !read(fields+0x20,ship.display))return false;
    if(!read(typeData+0x48,ship.routeTime)||!read(object+0x2f0,ship.transform))return false;
    if(!std::isfinite(scale)||scale<=0||scale>100)return false;
    if(applyScale)for(unsigned row=0;row<3;++row)for(unsigned column=0;column<3;++column)ship.transform[row*4+column]*=scale;
    return true;
}

inline bool transportPart(uintptr_t base,const WaterLayout& layout,uintptr_t vtable){
    return vtable==base+layout.shipVtable||(layout.transports&&vtable==base+layout.transportVtable);
}

inline void readShips(uintptr_t base,const WaterLayout& layout,Inputs& out){
    // TSExplicitList stores its member offset, then previous/next for the
    // sentinel. A set low bit on next marks the end of the list.
    struct {uintptr_t linkOffset,previous,next;} list{};
    if(!read(base+layout.transportList,list)||list.linkOffset<8||list.linkOffset>0x1000||list.linkOffset%8)return;
    auto object=list.next;
    for(unsigned scanned=0;scanned<128&&object>=0x10000&&!(object&7)&&out.shipCount<out.ships.size();++scanned){
        if(object>UINTPTR_MAX-0x1008)break;
        uintptr_t typeData=0,vtable=0;
        if(read(object+0x2e0,typeData)&&typeData&&typeData<=UINTPTR_MAX-0x50&&read(typeData,vtable)&&
           transportPart(base,layout,vtable)){
            struct {float position[3],speed;} state{};
            if(read(typeData+0x38,state)&&std::isfinite(state.speed)&&state.speed>=0&&state.speed<=200){
                auto& ship=out.ships[out.shipCount++];
                ship={object,{state.position[0],state.position[1],state.position[2]},state.speed};
                if(layout.poses)
                    if(!readPose(object,typeData,ship))ship.guid=ship.display=0;
            }
        }
        uintptr_t next=0;
        if(!read(object+list.linkOffset+8,next)||next==object)break;
        object=next;
    }
}

inline void readCameraLiquid(uintptr_t base,const WaterLayout& layout,const Rows& rows,Inputs& out){
    if(read(base+layout.cameraType,out.cameraId)&&out.cameraId&&read(base+layout.cameraDepth,out.depth)&&
       std::isfinite(out.depth)&&out.depth>0&&out.depth<=1024.f)out.camera=rows.kind(out.cameraId);
}

}
