#pragma once
#include "x64_code_view.h"

// Writable controls require both the named CVar's registration and independent
// code using the same fields. All results are RVAs until the caller binds them.
namespace NorthlightX64World {
struct ShadowLayout { uintptr_t quality=0,dirty=0,cvar=0,integerField=0; };
struct FarClipLayout { uintptr_t setter=0,current=0,cvar=0,floatField=0; };

namespace Controls {
struct Registration { uintptr_t callback=0,cvar=0; };

// CVar assignments parse the same string twice and cache both numbers.
// Match the two parsers to the registered callbacks before accepting either
// numeric field. Repeated assignments must agree on both callees and both
// displacements. The cached float immediately precedes the cached integer.
struct Parsers { uintptr_t integer=0,number=0,integerField=0,floatField=0; };
inline Parsers cvarParsers(CodeView code){
    const ImageRange text{code.rva,code.bytes.size()};
    Parsers found;
    for(size_t p=code.bytes.find("\x89\x43");p!=code.bytes.npos;p=code.bytes.find("\x89\x43",p+1)){
        if(p<11)continue;
        const auto start=code.rva+p-11;
        if(!code.matches(start,"\x48\x8b?\xe8????\x48\x8b?\x89\x43?\xe8????\xf3\x0f\x11\x43?")||
           code.bytes[p-9]!=code.bytes[p-1]||(uint8_t(code.bytes[p-1])&0xfe)!=0xce)continue;
        const auto integer=code.follow(start+3),number=code.follow(start+14);
        const auto intField=uint8_t(code.bytes[p+2]),floatField=uint8_t(code.bytes[p+12]);
        if(floatField<8||(floatField&3)||intField>0x7c||intField!=floatField+4||
           !text.contains(integer,1)||!text.contains(number,1)||integer==number||
           (found.integer&&(integer!=found.integer||number!=found.number||intField!=found.integerField)))return {};
        found={integer,number,intField,floatField};
    }
    return found;
}

template<size_t N,size_t M>
Registration registration(CodeView code,CodeView ro,ImageRange data,const char (&name)[N],const char (&pattern)[M],
                          unsigned nameAt,unsigned callbackAt,unsigned callAt,unsigned storeAt){
    const std::string_view key{name,N}; // include the terminator
    const auto offset=ro.bytes.find(key);
    if(offset==ro.bytes.npos||ro.bytes.find(key,offset+1)!=ro.bytes.npos)return {};
    const ImageRange text{code.rva,code.bytes.size()};
    Registration found;
    for(size_t p=code.bytes.find("\x48\x8d\x0d");p!=code.bytes.npos;p=code.bytes.find("\x48\x8d\x0d",p+1)){
        if(p<nameAt||code.target(p,3,7)!=ro.rva+offset)continue;
        const uintptr_t start=code.rva+p-nameAt;
        if(!code.matches(start,pattern))continue;
        const auto callback=code.rip(start+callbackAt,3,7),cvar=code.rip(start+storeAt,3,7);
        if(found.callback||!text.contains(code.follow(start+callAt),1)||!text.contains(callback,1)||
           !data.contains(cvar,8)||(cvar&7))return {};
        found={callback,cvar};
    }
    return found;
}

inline bool separate(uintptr_t field,uintptr_t cvar){
    return !(field&3)&&(field<cvar||field>=cvar+8);
}

// The producer skips cleanup when the dirty flag is clear. Otherwise it
// clears that very flag using the zeroed r12d, then tests quality < 1.
template<class Function>
bool shadowConsumer(CodeView code,ImageRange data,uintptr_t quality,uintptr_t dirty,const Function& function){
    bool found=false;
    for(size_t p=code.bytes.find("\x8b\x05");p!=code.bytes.npos;p=code.bytes.find("\x8b\x05",p+1)){
        if(code.target(p,2,6)!=dirty)continue;
        const auto load=code.rva+p;
        uintptr_t clean=0;
        if(code.matches(load,"\x8b\x05????\x45\x33\xe4\x8b\xf2\x4c\x8b\xe9\x85\xc0\x0f\x84????"))
            clean=code.rip(load+16,2,6);
        else if(code.matches(load,"\x8b\x05????\x45\x33\xe4\x44\x8b\xf2\x4c\x8b\xf9\x85\xc0\x0f\x84????")||
                code.matches(load,"\x8b\x05????\x45\x33\xe4\x44\x8b\xfa\x4c\x8b\xe9\x85\xc0\x0f\x84????"))
            clean=code.rip(load+17,2,6);
        else if(code.matches(load,"\x8b\x05????\x45\x33\xe4\x44\x8b\xf2\x4c\x8b\xf9\x85\xc0\x74\x14\xe8????\xe8????"))
            clean=load+39;
        else continue;
        const auto producer=function.body(function(load).rva);
        if(found||clean<load+32||clean>load+0x1000||!producer.contains(clean-10,93)||
           !code.matches(clean-10,"\x41\x8b\xc4\x44\x89\x25????")||code.rip(clean-7,3,7)!=dirty)return false;
        // Four null checks, followed by the early exits for a failed map and low quality.
        for(unsigned i=0;i<4;++i){
            const auto map=code.rip(clean+13*i,3,7);
            if(!code.matches(clean+13*i,"\x4c\x39\x25????\x0f\x84????")||!data.contains(map,8)||
               (map&7)||!separate(quality,map)||!separate(dirty,map))return false;
        }
        const auto level=clean+68;
        if(!code.matches(clean+52,"\x48\x89?\x24????\x85\xc0\x0f\x85????")||
           (!code.matches(level,"\x8b\x3d????\x83\xff\x01\x0f\x8c????")&&
            !code.matches(level,"\x8b\x1d????\x83\xfb\x01\x0f\x8c????"))||
           code.rip(level,2,6)!=quality)return false;
        found=true;
    }
    return found;
}

template<class Function>
ShadowLayout shadows(CodeView code,CodeView ro,ImageRange data,uintptr_t gx,Parsers parsers,const Function& function){
    const auto reg=registration(code,ro,data,"extShadowQuality",
        "\x48\x8d\x0d????\x88\x5c\x24\x30\x48\x8d\x05????\xc7\x44\x24\x28\x01\x00\x00\x00"
        "\x41\xb8\x01\x00\x00\x00\x48\x89\x44\x24\x20\xe8????\x88\x5c\x24\x40\x4c\x8d\x0d????"
        "\x48\x89\x5c\x24\x38\x48\x8d\x15????\x48\x89\x05????",0,11,37,65);
    const auto cb=reg.callback;
    const auto body=code.slice(function(cb));
    if(!cb||body.rva!=cb||body.bytes.size()!=65||!parsers.integer||body.follow(cb+9)!=parsers.integer||!body.matches(cb,
        "\x40\x53\x48\x83\xec\x20\x49\x8b\xc8\xe8????\x8b\xc8\x8b\xd8\xe8????\x48\x8b\xc8\x33\xd2\xe8????"
        "\x8b\xcb\xe8????\x85\xc0\x75\x06\x48\x83\xc4\x20\x5b\xc3\x8b\xcb\xe8????\xb0\x01\x48\x83\xc4\x20\x5b\xc3"))return {};
    const auto setter=body.follow(cb+52);
    const auto mode=code.slice(function(setter));
    if(!setter||mode.rva!=setter||mode.bytes.size()>0x1000)return {};
    uintptr_t quality=0,dirty=0;
    if(mode.matches(setter,"\x40\x53\x55\x56\x57\x48\x83\xec\x28\x48\x63\xf1\x48\x8b\x0d????\xe8????")){
        // Inlined validation. The setter consumes the same Gx device as the view getter.
        if(!gx||mode.rip(setter+12,3,7)!=gx)return {};
        const auto tail=mode.unique("\xb8\x01\x00\x00\x00\x89\x35????\xc7\x05????\x01\x00\x00\x00"
                                    "\x48\x83\xc4\x28\x5f\x5e\x5d\x5b\xc3");
        if(!tail)return {};
        quality=mode.rip(tail+5,2,6);
        dirty=mode.rip(tail+11,2,10);
    }else if(mode.bytes.size()==50&&mode.matches(setter,
        "\x40\x53\x48\x83\xec\x20\x8b\xd9\xe8????\x85\xc0\x75\x06\x48\x83\xc4\x20\x5b\xc3"
        "\x89\x1d????\xb8\x01\x00\x00\x00\xc7\x05????\x01\x00\x00\x00\x48\x83\xc4\x20\x5b\xc3")){
        if(mode.follow(setter+8)!=body.follow(cb+35))return {};
        quality=mode.rip(setter+23,2,6);
        dirty=mode.rip(setter+34,2,10);
    }else return {};
    if(!data.contains(quality,4)||!data.contains(dirty,4)||quality==dirty||
       !separate(quality,reg.cvar)||!separate(dirty,reg.cvar)||
       !separate(quality,gx)||!separate(dirty,gx)||reg.cvar==gx||!shadowConsumer(code,data,quality,dirty,function))return {};
    return {quality,dirty,reg.cvar,parsers.integerField};
}

inline bool limits(CodeView ro,uintptr_t low,uintptr_t high){
    const ImageRange range{ro.rva,ro.bytes.size()};
    return range.contains(low,4)&&range.contains(high,4)&&
        operand<uint32_t>(ro.bytes,low-ro.rva)==0x43375555&& // 183 1/3 yards
        operand<uint32_t>(ro.bytes,high-ro.rva)==0x461c4000; // 10,000 yards
}

// The world initializer reloads the float cached by CVar, applies the same
// clamp as the setter, and assigns both the current and previous distances.
inline bool farClipInitializer(CodeView code,uintptr_t cvar,uintptr_t floatField,uintptr_t current,uintptr_t previous,
                               uintptr_t clamp,uintptr_t low,uintptr_t high){
    bool found=false;
    for(size_t p=code.bytes.find("\x48\x8b\x05");p!=code.bytes.npos;p=code.bytes.find("\x48\x8b\x05",p+1)){
        if(code.target(p,3,7)!=cvar)continue;
        const auto at=code.rva+p;
        uintptr_t stores=0;
        if(clamp){
            if(!code.matches(at+7,"\x8b\xd3\xf3\x0f\x10\x40?\xe8????\xf3\x0f\x11\x05????\xf3\x0f\x11\x05????")||
               uint8_t(code.bytes[p+13])!=floatField||code.follow(at+14)!=clamp)continue;
            stores=at+19;
        }else{
            const bool saved=code.matches(at+7,"\x41\x8b\xd8");
            const auto minLoad=at+(saved?10:7);
            const auto value=minLoad+(saved?14:8);
            if(!code.matches(minLoad,"\xf3\x0f\x10\x0d????")||code.rip(minLoad,4,8)!=low||
               (saved&&!code.matches(minLoad+8,"\x48\x8b\xf2\x48\x8b\xf9"))||
               !code.matches(value,"\xf3\x0f\x10\x40?\x0f\x2f\xc8\x77\x0b\x0f\x28\xc8\xf3\x0f\x5d\x0d????"
                                   "\xf3\x0f\x11\x0d????\xf3\x0f\x11\x0d????")||
               uint8_t(code.bytes[value-code.rva+4])!=floatField||code.rip(value+13,4,8)!=high)continue;
            stores=value+21;
        }
        if(found||code.rip(stores,4,8)!=current||code.rip(stores+8,4,8)!=previous)return false;
        found=true;
    }
    return found;
}

template<class Function>
FarClipLayout farClip(CodeView code,CodeView ro,ImageRange data,Parsers parsers,const Function& function){
    const auto reg=registration(code,ro,data,"farclip",
        "\x48\x8d\x05????\xc7\x44\x24\x28\x01\x00\x00\x00\x48\x89\x44\x24\x20\x48\x8d\x15????"
        "\x48\x8d\x0d????\xe8????\x88\x5c\x24\x40\x4c\x8d\x0d????\x48\x89\x5c\x24\x38\x48\x8d\x15????"
        "\x48\x89\x05????",27,0,34,62);
    const auto cb=reg.callback;
    const auto body=code.slice(function(cb));
    if(!cb||body.rva!=cb||body.bytes.size()!=24||!parsers.number||body.follow(cb+7)!=parsers.number||
       !body.matches(cb,"\x48\x83\xec\x28\x49\x8b\xc8\xe8????\xe8????\xb0\x01\x48\x83\xc4\x28\xc3"))return {};
    const auto setter=body.follow(cb+12);
    const auto set=code.slice(function(setter));
    if(!setter||set.rva!=setter)return {};
    uintptr_t low=0,high=0,clamp=0,current=0,previous=0,update=0;
    if(set.bytes.size()==99&&set.matches(setter,
        "\x48\x83\xec\x28\xf3\x0f\x10\x0d????\x0f\x2f\xc8\x77\x0b\x0f\x28\xc8\xf3\x0f\x5d\x0d????"
        "\xf3\x0f\x10\x05????\x0f\x2e\xc1\x7a\x02\x74\x33\xf3\x0f\x11\x05????\xf3\x0f\x11\x0d????")){
        low=set.target(4,4,8);high=set.target(20,4,8);
        current=set.target(28,4,8);previous=set.target(43,4,8);
        update=setter+59;
    }else if(set.bytes.size()==86&&set.matches(setter,
        "\x48\x83\xec\x28\x8b\x15????\xe8????\xf3\x0f\x10\x0d????\x0f\x2e\xc8\x7a\x02\x74\x33"
        "\xf3\x0f\x11\x0d????\xf3\x0f\x11\x05????")){
        clamp=set.follow(setter+10);
        if(!data.contains(set.target(4,2,6),4)||!code.matches(clamp,
            "\xf3\x0f\x10\x0d????\x0f\x2f\xc8\x77\x0d\xf3\x0f\x10\x0d????\x0f\x2f\xc8\x73\x03\x0f\x28\xc1\xc3"))return {};
        low=code.rip(clamp,4,8);high=code.rip(clamp+13,4,8);
        current=set.target(15,4,8);previous=set.target(30,4,8);
        update=setter+46;
    }else return {};
    if(!set.matches(update,"\xe8????\xc7\x05????\xcd\xcc\x4c\x3e\xc7\x05????\x01\x00\x00\x00"
                           "\xc7\x05????\x01\x00\x00\x00\x48\x83\xc4\x28\xc3")||
       !ImageRange{code.rva,code.bytes.size()}.contains(set.follow(update),1)||
       !limits(ro,low,high)||!data.contains(current,4)||!data.contains(previous,4)||current==previous||
       !separate(current,reg.cvar)||!separate(previous,reg.cvar)||set.rip(update-8,4,8)!=current)return {};
    const auto timer=set.rip(update+5,2,10),world=set.rip(update+15,2,10),camera=set.rip(update+25,2,10);
    if(timer==world||timer==camera||world==camera||set.follow(update)==setter||set.follow(update)==cb)return {};
    for(auto field:{timer,world,camera}){
        if(!data.contains(field,4)||!separate(field,reg.cvar)||field==current||field==previous)return {};
    }
    if(!farClipInitializer(code,reg.cvar,parsers.floatField,current,previous,clamp,low,high))return {};
    return {setter,current,reg.cvar,parsers.floatField};
}
} // namespace Controls
} // namespace NorthlightX64World
