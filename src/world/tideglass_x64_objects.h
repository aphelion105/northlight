#pragma once
#include "tideglass_x64_liquid.h"
#include <iterator>

namespace NorthlightTideglassX64 {
inline uintptr_t currentThreadBlock(){return uintptr_t(__readgsqword(0x30));}

// The object manager in a thread's TLS block (TEB +0x58). Only the client's main thread has one.
inline uintptr_t objectManager(uintptr_t base,const WaterLayout& layout,uintptr_t thread){
    unsigned index=0;
    uintptr_t slots=0,block=0,manager=0;
    if(!read(thread+0x58,slots)||!slots||!read(base+layout.tlsIndex,index)||index>=1088||!read(slots+uintptr_t(index)*sizeof(uintptr_t),block)||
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

// camera(xy) gives the camera position, or false while there is none.
template<class Camera> void scanObjects(uintptr_t base,const WaterLayout& layout,uintptr_t thread,KnownTransports& found,Camera camera){
    found.scanned=found.count=0;
    struct List {uintptr_t linkOffset,previous,next;} lists[128];
    struct {uintptr_t count,slots;std::byte gap[8];int32_t mask;} table{};
    const auto manager=objectManager(base,layout,thread);
    found.walked=manager&&manager<=UINTPTR_MAX-0x1000&&read(manager+0x28,table)&&table.mask>=0&&table.mask<0x10000&&table.slots;
    if(!found.walked)return;
    float eye[2]={};
    const bool placed=camera(eye);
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
                    const float dx=at[0]-eye[0],dy=at[1]-eye[1];
                    candidates[count++]={object,!placed?0.f:std::isfinite(dx)&&std::isfinite(dy)?dx*dx+dy*dy:3e38f};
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

template<class Camera> void readKnown(uintptr_t base,const WaterLayout& layout,uintptr_t thread,KnownTransports& found,Camera camera,Inputs& out){
    const unsigned now=GetTickCount();
    if(!found.last||now-found.last>=500){scanObjects(base,layout,thread,found,camera);found.last=now?now:1;}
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
}
