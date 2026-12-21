#pragma once
#include "gx_indexed_12340.h"
#include <cstdint>

// Short-lived producer packets. No client address is ever enqueued. The
// previous element is an identity check, never a source of live pointers.
namespace NorthlightModelGroup {
using Address=std::uintptr_t;
struct Geometry {
    std::uint32_t primitive=3,first=0,indices=0;
    std::uint16_t minimum=0,maximum=0;
    bool make(unsigned start,unsigned count,unsigned vertex,unsigned vertices){
        if(!count||count%3||!vertices||vertex>65535||vertices>65536-vertex)return false;
        first=start;indices=count;minimum=std::uint16_t(vertex);maximum=std::uint16_t(vertex+vertices-1);
        return true;
    }
    template<class Word> bool range(Word word,NorthlightGx12340::Range& out)const{
        unsigned base=0;
        std::uint64_t offset=0;
        if(!NorthlightGx12340::indexPoolRange(word,first,base,offset)||base>0x7fffffffu||offset>0xffffffffu)
            return false;
        out={std::int32_t(base),minimum,unsigned(maximum-minimum+1),unsigned(offset),indices/3};
        return true;
    }
};
static_assert(sizeof(Geometry)==16);
struct Packet {
    Address renderer,element,model,shared,data,batch,section,material,effect,light,device;
    unsigned flags,alpha,shadow,vs,ps,bones,combo,color;
    Geometry geometry;
};
enum class Path {Native,Model,Lighting,Material};

// Accept only adjacent opaque entries from the same renderer, pass, shared
// mesh and program. Never infer the contents of another actor's light list,
// texture transforms or pose from a matching section or shared M2 file.
inline Path plan(const Packet& a,const Packet& b,Address preceding,Address model,Address shared,
                 unsigned pass,Address effect,unsigned shadow){
    if(!a.element||a.element!=preceding||a.renderer!=b.renderer||a.device!=b.device||pass||
       a.model!=model||a.shared!=shared||a.shared!=b.shared||a.data!=b.data||
       a.effect!=b.effect||b.effect!=effect||a.vs!=b.vs||a.ps!=b.ps||((a.flags^b.flags)&4))
        return Path::Native;
    if(a.model!=b.model||a.light!=b.light||a.shadow!=b.shadow||b.shadow!=shadow||
       a.material!=b.material||a.flags!=b.flags)
        return Path::Model;
    if(a.color!=b.color||a.alpha!=b.alpha||(b.alpha&0x7f800000u)==0x7f800000u)
        return Path::Lighting;
    return Path::Material;
}
inline bool candidate(unsigned frame){return ((frame/16+1)&2)!=0;}
}
