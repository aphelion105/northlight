#pragma once
#include "model_group_plan.h"
#include "native_m2_palette.h"
#include "gx_win32_stack_12340.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>

namespace NorthlightModelGroup {
using Mem=NorthlightGx12340::LiveMemory;
using Ptr=unsigned char*;
inline unsigned word(Address a){return Mem::word(a);}
inline unsigned half(Address a){return Mem::half(a);}
inline Ptr ptr(Address a){return reinterpret_cast<Ptr>(a);}
constexpr Address Device=0xc5df88,Shaders=0xd43020,VertexBank=0xc5dfe0;

// Only for the verified x86 shader path. The default does not install a
// callback. Test modes alternate whole frames or check every group.
enum class Mode {Off,Run,Verify,Rotate};
inline Mode mode=Mode::Off;
inline bool available=false;
inline Mode requested(){
    const auto* v=std::getenv("NORTHLIGHT_M2_PRODUCER");
    if(!v||std::getenv("NORTHLIGHT_M2_DRAW_BATCH"))return Mode::Off;
    if(!std::strcmp(v,"1"))return Mode::Run;
    const auto* test=std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP");
    if(test&&!std::strcmp(test,"1")){
        if(!std::strcmp(v,"verify"))return Mode::Verify;
        if(!std::strcmp(v,"rotate"))return Mode::Rotate;
    }
    return Mode::Off;
}
struct Counts {
    unsigned eligible=0,grouped=0,lighting=0,material=0,shaders=0;
    unsigned submitted=0,joined=0,uploads=0,draws=0,checked=0;
};
struct State {
    Packet previous{};
    const Packet* submitting=nullptr;
    IDirect3DDevice9* device=nullptr;
    bool (*submit)(IDirect3DDevice9*,const NorthlightGx12340::Range&)=nullptr;
    Counts stats;
    unsigned frame=1;
    unsigned long long busy=0;
    bool failed=false,packing=false,observed=false;
    bool active()const{return mode!=Mode::Rotate||candidate(frame);}
    bool check()const{return mode==Mode::Verify||(mode==Mode::Rotate?frame%16==2:frame%120==0);}
    void clear(){previous.element=0;device=nullptr;submit=nullptr;packing=false;}
};
inline thread_local State state;

inline bool prepare(Address ctx,Packet& p){
    if(word(ctx+0x4c)||word(ctx+0x58)||!word(Shaders))return false;
    const Address e=word(ctx+0x50),data=word(ctx+0x48),model=word(ctx+0x60);
    if(!e||!data||!model||word(e)||word(e+4)!=model)return false;
    const Address batch=word(e+40),section=word(e+44),effect=word(e+48),materials=word(data+0x74);
    const unsigned flags=word(e+8);
    if(!batch||!section||!effect||!materials||half(batch+10)>=word(data+0x70))return false;
    const Address material=materials+4*half(batch+10);
    if((flags&3)||half(material+2)||(half(material)&0x18))return false;
    const unsigned bones=half(section+12),combo=half(section+14);
    if(!bones||bones>75||combo+bones>word(data+0x78)||!word(data+0x7c)||!word(model+0x98)||
       !word(ctx+0x70)||!word(ctx+0x68)||!p.geometry.make(half(section+8),half(section+10),half(section+4),half(section+6))){
        return false;
    }
    p.renderer=ctx;p.element=e;p.model=model;p.shared=word(ctx+0x68);p.data=data;
    p.batch=batch;p.section=section;p.material=material;p.effect=effect;p.light=word(ctx+0x70);
    p.flags=flags;p.alpha=word(e+12);p.shadow=word(e+60);p.vs=word(e+52);p.ps=word(e+56);
    p.bones=bones;p.combo=combo;p.color=half(batch+8);
    return true;
}
inline bool shadersBound(const Packet& p,Address gx){
    const Address rs=word(gx+0x28f4);
    return rs&&word(0xd43024)==p.effect&&p.vs<90&&p.ps<256&&word(rs+24*0x4d)==word(p.effect+0x2c+4*p.vs)&&
        word(rs+24*0x4e)==word(p.effect+0x194+4*p.ps)&&word(0xd43008)==(1u^((p.ps>>3)&1));
}
inline bool upload(const Packet& p){
    const Address ctx=p.renderer;
    // The preceding draw only supplied its own palette prefix. The live
    // section may have changed in place since those rows were packed.
    const auto& previous=state.previous;
    if(previous.combo!=p.combo||previous.bones<p.bones||word(ctx+0x5c)||word(ctx+0x64)!=p.model)return true;
    const auto section=word(ctx+0x94);
    return !section||half(section+14)!=p.combo;
}
inline bool live(Address gx){
    return gx&&word(gx+0xf58)&&!word(gx+0xf5c)&&word(word(gx)+0xa8)==0x6a3620;
}
inline void original(Ptr renderer){
    reinterpret_cast<void(__thiscall*)(Ptr)>(NorthlightM2Palette::Entry)(renderer);
}
// Check each emitted range against the live pool and rebuild the c31 bank
// independently from the current actor, including on native leader draws.
template<class Bank> inline void observe(const NorthlightGx12340::Range& actual,const Bank& bank){
    auto& t=state;
    const auto& p=*t.submitting;
    if(t.observed)t.failed=true;
    t.observed=true;
    ++t.stats.draws;
    if(!t.check())return;
    NorthlightGx12340::Range expected;
    if(!p.geometry.range(Mem::word,expected)||!(expected==actual)||!bank.allKnown(31,p.bones*3)){
        t.failed=true;
        return;
    }
    alignas(32) unsigned char packed[75*48];
    NorthlightM2Palette::gatherSse2(ptr(word(p.model+0x98)),ptr(word(p.data+0x7c)+2*p.combo),p.bones,packed);
    if(std::memcmp(packed,bank.at(31),p.bones*48))t.failed=true;
    else ++t.stats.checked;
}

inline void set(Address at,unsigned v){std::memcpy(ptr(at),&v,4);}
template<Address Site> inline void member(Address object){
    reinterpret_cast<void(__thiscall*)(Ptr)>(Site)(ptr(object));
}

// The leader used the original DrawBatch. Followers already have its
// effect, shared buffers and shader pair. Preserve the client's previous
// element fields for its next iteration. Gx still owns dirty state,
// texture residency, shadow bindings and all dynamic vertex updates.
inline void group(const Packet& p,Path path){
    auto& t=state;
    const bool check=t.check();
    const auto ctx=p.renderer,gx=p.device;
    set(ctx+0x88,p.batch);set(ctx+0x90,p.section);set(ctx+0x98,p.material);
    if(path<Path::Lighting)member<0x81fb10>(ctx);
    else{
        ++t.stats.lighting;
        if(check){
            unsigned rows[72],parameters[8];
            std::memcpy(rows,ptr(VertexBank+160),sizeof rows);
            std::memcpy(parameters,ptr(0xd43058),sizeof parameters);
            member<0x81fb10>(ctx);
            if(word(ctx+0x78)!=word(ctx+0x7c)||word(ctx+0x80)!=word(ctx+0x84)||
               std::memcmp(rows,ptr(VertexBank+160),sizeof rows)||std::memcmp(parameters,ptr(0xd43058),sizeof parameters)){
                t.failed=true;
            }
        }else{
            set(ctx+0x78,word(ctx+0x7c));set(ctx+0x80,word(ctx+0x84));
        }
    }
    if(path<Path::Material)member<0x81fe90>(ctx);
    else{
        ++t.stats.material;
        if(check){
            unsigned rows[8];std::memcpy(rows,ptr(VertexBank+28*16),sizeof rows);
            member<0x81fe90>(ctx);
            if(std::memcmp(rows,ptr(VertexBank+28*16),sizeof rows)){t.failed=true;}
        }
    }
    member<0x81f450>(ctx);
    if(upload(p)){
        auto* bank=reinterpret_cast<Ptr(__thiscall*)(Ptr,unsigned)>(0x683560)(ptr(gx),0);
        NorthlightM2Palette::gather(ptr(word(p.model+0x98)),ptr(word(p.data+0x7c)+2*p.combo),p.bones,bank+31*16);
        reinterpret_cast<void(__thiscall*)(Ptr,unsigned,unsigned,unsigned)>(0x683580)(ptr(gx),0,31,p.bones*3);
    }
    if((p.flags&4)&&word(ctx+0x64)!=p.model)member<0x828f90>(p.model);
    const bool bound=shadersBound(p,gx);
    if(bound)++t.stats.shaders;
    if(!bound||check){
        reinterpret_cast<void(__cdecl*)(unsigned,unsigned)>(0x873060)(p.vs,p.ps);
        if(bound&&!shadersBound(p,gx)){t.failed=true;}
    }

    // Keep Gx synchronization, then use the same validated pool offsets
    // as its indexed draw. Only the live stream device from the leader
    // may accept this draw. Failure before commit leaves Gx in charge.
    // On reference frames observe the real Gx conversion through the
    // device vtable instead of checking only our own range calculation.
    const bool reference=check&&(mode!=Mode::Verify||t.frame%8==0);
    if(!reference&&!t.failed&&t.submit&&live(gx)&&word(gx+0x397c)==Address(t.device)){
        t.packing=true;
        member<0x6a5940>(gx);
        t.packing=false;
        NorthlightGx12340::Range range;
        if(!t.failed&&word(gx+0x397c)==Address(t.device)&&p.geometry.range(Mem::word,range)&&t.submit(t.device,range)){
            ++t.stats.submitted;
            return;
        }
    }
    reinterpret_cast<void(__thiscall*)(Ptr,const Geometry*,unsigned)>(word(word(gx)+0xa8))(ptr(gx),&p.geometry,1);
}

__attribute__((force_align_arg_pointer)) inline void __fastcall dispatch(Ptr renderer,unsigned){
    auto& t=state;
    if(t.submitting){
        t.failed=true;
        const auto* outer=t.submitting;
        t.submitting=nullptr;
        original(renderer);
        t.submitting=outer;
        return;
    }
    if(!available||t.failed||!t.active()){
        original(renderer);
        return;
    }
    Packet p;
    const auto ctx=reinterpret_cast<Address>(renderer);
    p.device=word(Device);
    if(!prepare(ctx,p)||!live(p.device)){
        t.clear();
        original(renderer);
        return;
    }
    const auto path=plan(t.previous,p,word(ctx+0x54),word(ctx+0x64),word(ctx+0x6c),
                         word(ctx+0x5c),word(0xd43024),word(0xd43010));
    t.submitting=&p;
    t.observed=false;
    ++t.stats.eligible;
    if(path==Path::Native||!t.device||Address(t.device)!=word(p.device+0x397c)){
        t.clear();
        original(renderer);
    }else{
        ++t.stats.grouped;
        group(p,path);
    }
    t.submitting=nullptr;
    if(t.observed&&!t.failed)t.previous=p;
    else t.clear();
}
template<class Log> inline void present(unsigned frame,const Log& log,unsigned long long elapsed,
                                       unsigned long long waits,unsigned long long busy){
    auto& t=state;
    const auto& n=t.stats;
    if(log&&(mode!=Mode::Run||t.failed||t.check())){
        char b[512];
        std::snprintf(b,sizeof b,"M2_PRODUCER frame=%u active=%u audit=%u elapsed=%llu waits=%llu replay=%llu "
            "eligible=%u grouped=%u lighting=%u material=%u shaders=%u submitted=%u joined=%u uploads=%u "
            "draws=%u checked=%u failed=%u",frame,unsigned(t.active()),unsigned(t.check()),elapsed,waits,
            busy>=t.busy?busy-t.busy:0,n.eligible,n.grouped,n.lighting,n.material,n.shaders,
            n.submitted,n.joined,n.uploads,n.draws,n.checked,unsigned(t.failed));
        log(b);
    }
    t.busy=busy;
    t.clear();
    t.stats={};
    t.frame=frame+1;
}

// Verify the unmodified client before the independent palette and extended
// light adapters are installed. They own their respective native call sites.
inline bool compatible(){
    using namespace NorthlightBlpMipGuard;
    unsigned char bytes[0x520];
    const auto check=[&](Address address,unsigned size,const char* hash){
        return size<=sizeof bytes&&read(address,bytes,size)&&digest(bytes,size,hash);
    };
    return check(0x6a5940,0xb5,"8988e01ac41be0438dc973a639e68ab98baa676d5a65bdb761fe01f4b7606548")&&
        check(0x653a10,3,"1d10894625976bca9d8906f3ecf1e766b94e9219ec3bf1c30e02feea5e18e45a")&&
        check(0x682f40,0x60,"03bf72e05d474568b09f2c3151db0c49ef8d1b94bef31b4ecd34d4e504f3b82e")&&
        word(0xa2f8e0)==4&&word(0xad8b58)==3&&word(0xad8b70)==0&&check(0x81fb10,0x36a,"caf03ae5235c205bc7facc3b47dd17825ca94ca2da1571d50cf48de736501464")&&
        check(0x81fe90,0x51a,"1cffe8f76c2ec542c81277c9af60f113c9aa54b0e26576154f63e60ee195bd4a")&&
        check(0x81f450,0x1d0,"788e0a9be580b84a71cfb8da455985172d9d9e6b0130bec39f278a28ab997722")&&
        check(0x81f700,0x2e,"8670a9c216ebc7d99cb0ba772445d471687f1942726c7f77d7353db76f02877c")&&
        check(0x872f90,0xd0,"68439d97ba9f4ba0d3f70e06f53e7af4f800e02f22129085252682880b22c514")&&
        check(0x873060,0xf0,"8597d8421de750a31102e4d2d79d786cc4dd458dd455214a5bc261dc1bc75a92")&&
        check(0x873ca0,0x232,"bcf49de290497a61236232d56d9c560e3c44cd3a571c56cafdf1d7db8fc593c5")&&
        check(0x873210,0x270,"842a64f98b26ad938e15a14afcecb858ebaa81b9de2bd6c4cf224ac2eb8510b6")&&
        check(0x685f50,0x60,"4fe449ab0194c1a5b110ca2036c9cf11b67aef75f8dce4231497e6841507307b")&&
        check(0x532af0,0x1a,"ddc8710b83659b9cd861063e0cf205dd4cb374c98fbe388bfcc591930a216582")&&
        check(0x683560,0x75,"03410ae249d43ecdd9456e6f6acbf3faf09951c856da647fe454cfb3876cf90d");
}
// Redirect the one verified scene call while the other threads are
// stopped. Never chain another replacement or change files on disk.
inline const char* install(Mode selected){
    using namespace NorthlightBlpMipGuard;
    constexpr Address caller=0x823a12,site=0x823a83;
    unsigned char code[0x115];
    if(selected==Mode::Off)return "disabled";
    if(reinterpret_cast<Address>(GetModuleHandleW(nullptr))!=0x400000||
       !read(caller,code,sizeof code)||!digest(code,sizeof code,
         "533dc0afd011507dc4fc6787cea1f98460b9234f7d007328452d65ab6403283f"))
        return "unsupported-caller";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&dispatch),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(caller,sizeof code))return error;
    if(std::memcmp(ptr(caller),code,sizeof code))return "caller-changed";
    auto* target=ptr(site+1);
    DWORD old=0,ignored=0;
    MemoryOps ops;
    if(!ops.protect(target,4,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    set(site+1,Address(&dispatch)-site-5);
    if(ops.flush(GetCurrentProcess(),target,4)&&ops.protect(target,4,old,&ignored)){
        mode=selected;
        return "active";
    }
    std::memcpy(target,code+(site+1-caller),4);
    const bool flushed=ops.flush(GetCurrentProcess(),target,4)!=FALSE;
    if(!ops.protect(target,4,old,&ignored))return "rollback-protection-failed";
    return flushed?"publication-failed":"rollback-cache-failed";
}
}
