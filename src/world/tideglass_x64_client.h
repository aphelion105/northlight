#pragma once
#include "tideglass_x64_inputs.h"
#include "tideglass_x64_layout.h"
#include "world_context_x64.h"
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

// The object manager in the calling thread's TLS block (TEB +0x58). Only the client's main thread has one.
inline uintptr_t objectManager(uintptr_t base,const WaterLayout& layout){
    unsigned index=0;
    uintptr_t block=0,manager=0;
    const auto slots=uintptr_t(__readgsqword(0x58));
    if(!slots||!read(base+layout.tlsIndex,index)||index>=1088||!read(slots+uintptr_t(index)*sizeof(uintptr_t),block)||
       !block||block>UINTPTR_MAX-layout.managerSlot-8||!read(block+layout.managerSlot,manager))return 0;
    return manager;
}

// Transports the server moves have no client route, so they never join the transport list; the
// object manager's hash table holds them. Walking its slot lists costs reads per object, so it runs
// every 500 ms and keeps the 16 transport owners nearest the camera. Each frame then reads only their poses.
struct KnownTransports {
    unsigned scanned=0,last=0,count=0;
    bool walked=false;
    uintptr_t objects[16]={};
};

inline void scanObjects(uintptr_t base,const WaterLayout& layout,KnownTransports& found){
    found.scanned=found.count=0;
    struct List {uintptr_t linkOffset,previous,next;} lists[128];
    struct {uintptr_t count,slots;std::byte gap[8];int32_t mask;} table{};
    const auto manager=objectManager(base,layout);
    found.walked=manager&&manager<=UINTPTR_MAX-0x1000&&read(manager+0x28,table)&&table.mask>=0&&table.mask<0x10000&&table.slots;
    if(!found.walked)return;
    NorthlightX64World::Scene scene;
    const bool camera=NorthlightX64World::readScene(scene);
    struct Candidate {uintptr_t object;float distance;} candidates[64];
    unsigned count=0;
    constexpr size_t typePart=0x2e0/sizeof(uintptr_t);
    const unsigned slots=unsigned(table.mask)+1;
    for(unsigned first=0;first<slots&&found.scanned<8192;first+=unsigned(std::size(lists))){
        const unsigned batch=std::min<unsigned>(slots-first,unsigned(std::size(lists)));
        if(!read(table.slots+first*sizeof(List),lists,batch*sizeof(List)))break;
        for(unsigned slot=0;slot<batch;++slot){
            const auto& list=lists[slot];
            if(list.linkOffset<8||list.linkOffset>0x1000||list.linkOffset%8)continue;
            // One read covers the type part (+0x2e0) and, when it comes first, the slot link.
            const size_t link=(list.linkOffset+8)/sizeof(uintptr_t);
            for(auto object=list.next;found.scanned<8192&&object>=0x10000&&!(object&7)&&object<=UINTPTR_MAX-0x1010;++found.scanned){
                uintptr_t head[typePart+1]={},vtable=0,next=0;
                const bool whole=link<=typePart&&read(object,head);
                if(whole)next=head[link];
                else if(!read(object+list.linkOffset+8,next)||!read(object+0x2e0,head[typePart]))break;
                const auto part=head[typePart];
                float at[3]={};
                if(count<std::size(candidates)&&part>=0x10000&&!(part&7)&&part<=UINTPTR_MAX-0x50&&read(part,vtable)&&
                   transportPart(base,layout,vtable)&&read(object+0x320,at)){
                    const float dx=at[0]-scene.pose[0],dy=at[1]-scene.pose[1];
                    candidates[count++]={object,!camera?0.f:std::isfinite(dx)&&std::isfinite(dy)?dx*dx+dy*dy:3e38f};
                }
                if(next==object)break;
                object=next;
            }
        }
    }
    std::sort(candidates,candidates+count,[](const Candidate& a,const Candidate& b){return a.distance<b.distance;});
    found.count=std::min<unsigned>(count,unsigned(std::size(found.objects)));
    for(unsigned i=0;i<found.count;++i)found.objects[i]=candidates[i].object;
}

inline void readKnown(uintptr_t base,const WaterLayout& layout,Inputs& out){
    thread_local KnownTransports found;
    const unsigned now=GetTickCount();
    if(!found.last||now-found.last>=500){scanObjects(base,layout,found);found.last=now?now:1;}
    out.knownTransports=found.count;
    for(unsigned i=0;i<found.count;++i){
        const auto object=found.objects[i];
        const auto end=out.ships.begin()+out.shipCount;
        // A ship on both lists keeps its transport list pose; known to the object manager, it is on this map.
        if(const auto listed=std::find_if(out.ships.begin(),end,[&](const Ship& ship){return ship.identity==object;});listed!=end){
            listed->known=true;continue;
        }
        uintptr_t typeData=0,vtable=0;
        if(out.shipCount==out.ships.size())break;
        if(!read(object+0x2e0,typeData)||!typeData||typeData>UINTPTR_MAX-0x50||!read(typeData,vtable)||
           !transportPart(base,layout,vtable))continue;
        Ship ship{object};
        if(!readPose(object,typeData,ship,false))continue;
        // No Move runs for it, so its type part's position and speed are stale: it gets no wake.
        std::copy_n(ship.transform+12,3,ship.position);
        ship.known=true;
        out.ships[out.shipCount++]=ship;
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
    out.layout=layout.liquid|layout.materials<<1|layout.ships<<2|layout.poses<<3|layout.transports<<5|layout.objects<<6;
    if(!base||!read(base+world.mapLoaded,loaded)||loaded!=1)return;
    if(layout.liquid){
        const auto rows=liquidTypes(base,layout);
        if(read(base+layout.cameraType,out.cameraId)&&out.cameraId&&read(base+layout.cameraDepth,out.depth)&&
           std::isfinite(out.depth)&&out.depth>0&&out.depth<=1024.f)out.camera=rows.kind(out.cameraId);
        if(layout.materials)readMaterials(base,layout,rows,out,toRaw);
    }
    if(layout.ships)readShips(base,layout,out);
    if(layout.objects)readKnown(base,layout,out);
}
}
