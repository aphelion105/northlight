#pragma once
#include "tideglass_x64_inputs.h"
#include "tideglass_x64_layout.h"
#include "world_context_x64.h"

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

inline void readShips(uintptr_t base,const WaterLayout& layout,Inputs& out){
    // TSExplicitList stores its member offset, then previous/next for the
    // sentinel. A set low bit on next marks the end of the list.
    struct {uintptr_t linkOffset,previous,next;} list{};
    if(!read(base+layout.transportList,list)||list.linkOffset<8||list.linkOffset>0x1000||list.linkOffset%8)return;
    auto object=list.next;
    for(unsigned scanned=0;scanned<128&&object>=0x10000&&!(object&7)&&out.shipCount<out.ships.size();++scanned){
        if(object>UINTPTR_MAX-0x1008)break;
        uintptr_t typeData=0,vtable=0;
        if(read(object+0x2e0,typeData)&&typeData&&typeData<=UINTPTR_MAX-0x48&&read(typeData,vtable)&&vtable==base+layout.shipVtable){
            struct {float position[3],speed;} state{};
            if(read(typeData+0x38,state)&&std::isfinite(state.speed)&&state.speed>=0&&state.speed<=200)
                out.ships[out.shipCount++]={object,{state.position[0],state.position[1],state.position[2]},state.speed};
        }
        uintptr_t next=0;
        if(!read(object+list.linkOffset+8,next)||next==object)break;
        object=next;
    }
}

inline uintptr_t textureIdentity(uintptr_t texture){
    if(!texture||texture>UINTPTR_MAX-0xa8)return 0;
    unsigned flags=0;uintptr_t gx=0;
    if(!read(texture+0x48,flags))return 0;
    if(flags&4){
        uintptr_t atlas=0;
        if(!read(texture+0xa0,atlas)||!atlas||atlas>UINTPTR_MAX-0x20||!read(atlas+0x18,gx))return 0;
    }else if(!read(texture+0x80,gx))return 0;
    uintptr_t exposed=0;
    return gx&&gx<=UINTPTR_MAX-0x48&&read(gx+0x40,exposed)?exposed:0;
}

template<class ToRaw> void readMaterials(uintptr_t base,const WaterLayout& layout,const Rows& rows,Inputs& out,ToRaw toRaw){
    struct {unsigned capacity,count;uintptr_t entries;} bank{};
    uintptr_t types[512]={};
    if(!read(base+layout.liquidSettings,bank)||bank.count>std::size(types)||bank.count>bank.capacity||!bank.entries||
       !read(bank.entries,types,bank.count*sizeof(uintptr_t)))return;
    for(unsigned id=0;id<bank.count;++id){
        if(!types[id]||types[id]>UINTPTR_MAX-0x428)continue;
        const auto kind=rows.kind(id);
        if(kind!=WaterHostLiquidMagma&&kind!=WaterHostLiquidSlime)continue;
        for(unsigned slot:{0x380u,0x410u}){
            decltype(bank) list{};
            uintptr_t textures[64]={};
            if(!read(types[id]+slot,list)||!list.count||list.count>list.capacity||list.count>std::size(textures)||
               !list.entries||!read(list.entries,textures,list.count*sizeof(uintptr_t)))continue;
            for(unsigned i=0;i<list.count;++i){
                const auto texture=toRaw(textureIdentity(textures[i]));
                if(texture){
                    if(out.materialCount==out.materials.size()){out.materialCount=0;return;}
                    out.materials[out.materialCount++]={texture,kind,kind==WaterHostLiquidMagma&&id==15?-2:-1};
                }
            }
        }
    }
}

template<class ToRaw> void capture(Inputs& out,ToRaw toRaw){
    const auto& [base,world]=NorthlightX64World::worldImage();
    const auto& layout=waterLayout();
    unsigned loaded=0;
    if(!base||!read(base+world.mapLoaded,loaded)||loaded!=1)return;
    if(layout.liquid){
        const auto rows=liquidTypes(base,layout);
        if(read(base+layout.cameraType,out.cameraId)&&out.cameraId&&read(base+layout.cameraDepth,out.depth)&&
           std::isfinite(out.depth)&&out.depth>0&&out.depth<=1024.f)out.camera=rows.kind(out.cameraId);
        if(layout.materials)readMaterials(base,layout,rows,out,toRaw);
    }
    if(layout.ships)readShips(base,layout,out);
}
}
