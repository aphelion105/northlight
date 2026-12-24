#pragma once
#include "world_context_x64.h"
#include "tideglass_x64_objects.h"

namespace NorthlightTideglassX64 {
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
    out.layout=layout.liquid|layout.materials<<1|layout.ships<<2|layout.poses<<3|layout.transports<<5|layout.objects<<6;
    if(!base||!read(base+world.mapLoaded,loaded)||loaded!=1)return;
    if(layout.liquid){
        const auto rows=liquidTypes(base,layout);
        readCameraLiquid(base,layout,rows,out);
        if(layout.materials)readMaterials(base,layout,rows,out,toRaw);
    }
    if(layout.ships)readShips(base,layout,out);
    if(layout.objects){
        thread_local KnownTransports known;
        readKnown(base,layout,currentThreadBlock(),known,[](float (&eye)[2]){
            NorthlightX64World::Scene scene;
            if(!NorthlightX64World::readScene(scene))return false;
            std::copy_n(scene.pose,2,eye);
            return true;
        },out);
    }
}
}
