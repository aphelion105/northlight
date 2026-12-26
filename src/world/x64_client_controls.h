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
inline bool argument(CodeCursor& cursor,bool wide,int source){
    int dst=0,src=0;
    return cursor.move(wide,dst,src)&&dst==1&&src==source;
}

inline Parsers cvarParsers(CodeView code){
    const ImageRange text{code.rva,code.bytes.size()};
    Parsers found;
    bool conflict=false;
    forOpcode(code,"\xe8",[&](uintptr_t call){
        if(conflict||call-code.rva<3)return;
        CodeCursor c{code.bytes,call-code.rva-3};
        int dst=0,string=0;
        uintptr_t integer=0,number=0;
        if(!c.move(true,dst,string)||dst!=1||!preservedRegister(string)||!c.call(code.rva,integer))return;
        ClientOperand i{},f{};
        bool passed=false,stored=false;
        for(unsigned n=0;n<2;++n){
            c.padding();
            if(!stored&&c.op(0x89,false,i)){
                if(i.registers||i.reg!=0||!preservedRegister(i.base)||i.base==string)return;
                stored=true;
            }
            else if(!passed&&argument(c,true,string))passed=true;
            else return;
        }
        c.padding();
        if(!c.call(code.rva,number)||!c.op(0x0f11,false,f,0xf3)||f.registers||f.reg||f.base!=i.base||
           f.displacement<8||(f.displacement&3)||i.displacement<12||i.displacement>0x1000||i.displacement-4!=f.displacement||
           !text.contains(integer,1)||!text.contains(number,1)||integer==number)return;
        if(found.integer&&(integer!=found.integer||number!=found.number||uintptr_t(i.displacement)!=found.integerField))
            conflict=true;
        found={integer,number,uintptr_t(i.displacement),uintptr_t(f.displacement)};
    });
    return conflict?Parsers{}:found;
}

// Decode the outgoing arguments of the registration call. RCX is the name,
// stack argument 5 is the callback and argument 6 enables it. Track LEA
// values through interleaved argument setup for adjacent registrations.
inline Registration registrationAt(CodeView code,ImageRange data,uintptr_t name,uintptr_t start){
    const ImageRange text{code.rva,code.bytes.size()};
    CodeCursor c{code.bytes,start-code.rva};
    uintptr_t values[16]{},callback=0,callee=0;
    bool enabled=false,called=false;
    for(unsigned n=0;n<24;++n){
        ClientOperand op{};
        int reg=0;
        uint32_t value=0;
        if(c.byte(0x90))continue;
        if(c.call(code.rva,callee)){
            if(called||!text.contains(callee,1)||!callback||!enabled||values[1]!=name)return {};
            called=true;
        }else if(c.op(0x8d,true,op)){
            if(op.base!=-1||(called&&op.reg==0))return {};
            values[op.reg]=c.global(code.rva,op);
        }else if(c.op(0x89,true,op)){
            if(called&&op.reg==0&&op.base==-1){
                const auto cvar=c.global(code.rva,op);
                if(!data.contains(cvar,8)||(cvar&7))return {};
                return {callback,cvar};
            }
            if(op.registers||op.base!=4||op.displacement<0x20)return {};
            if(!called&&op.displacement==0x20){
                if(callback||!text.contains(values[op.reg],1))return {};
                callback=values[op.reg];
            }else if(!called&&op.displacement<0x30)return {};
        }else if(c.op(0xc7,false,op)){
            if(op.registers||op.reg!=0||op.base!=4||op.displacement!=0x28||
               !c.dword(value)||value!=1||enabled||called)return {};
            enabled=true;
        }else if(c.op(0x88,false,op)){
            if(op.registers||op.base!=4||op.displacement<0x30)return {};
        }else if(c.literal(reg,value)){
            if(called&&!reg)return {};
            values[reg]=0;
        }else return {};
    }
    return {};
}

template<size_t N>
Registration registration(CodeView code,CodeView ro,ImageRange data,const char (&name)[N]){
    const std::string_view key{name,N}; // include the terminator
    const auto offset=ro.bytes.find(key);
    if(offset==ro.bytes.npos||ro.bytes.find(key,offset+1)!=ro.bytes.npos)return {};
    const auto literal=ro.rva+offset;
    Registration found;
    bool ambiguous=false;
    forOpcode(code,"\x48\x8d\x0d",[&](uintptr_t load){
        if(ambiguous||code.rip(load,3,7)!=literal)return;
        // The name may be prepared before or after the stack arguments.
        const auto start=load-code.rva>96?load-96:code.rva;
        Registration candidate;
        for(auto p=start;p<=load;++p){
            const auto first=uint8_t(code.bytes[p-code.rva]);
            if(first!=0xc7&&first!=0x48&&first!=0x4c)continue;
            const auto r=registrationAt(code,data,literal,p);
            if(!r.callback)continue;
            if(candidate.callback&&(candidate.callback!=r.callback||candidate.cvar!=r.cvar)){
                ambiguous=true;return;
            }
            candidate=r;
        }
        if(!candidate.callback)return;
        if(found.callback)ambiguous=true;
        found=candidate;
    });
    return ambiguous?Registration{}:found;
}

inline bool separate(uintptr_t field,uintptr_t cvar){
    return !(field&3)&&(field<cvar||field>=cvar+8);
}

// Stack alignment, matching restores and complete return paths matter because
// a verified callback can lead to a native setter. The register allocation and
// the size of the function are not identifiers.
struct CallFrame {
    unsigned saved=0,count=0;
    int order[8]{};
    uint32_t size=0;

    static bool stackRegister(CodeCursor& c,bool push,int& reg){
        auto next=c;
        const int ext=next.byte(0x41)?8:0;
        if(!ext)next.byte(0x40);
        if(next.at>=next.code.size())return false;
        const auto opcode=uint8_t(next.code[next.at++]);
        if((opcode&0xf8)!=(push?0x50:0x58))return false;
        c=next;reg=(opcode&7)+ext;return true;
    }
    static bool adjust(CodeCursor& c,bool subtract,uint32_t& amount){
        ClientOperand op{};
        const bool small=c.op(0x83,true,op);
        if((!small&&!c.op(0x81,true,op))||!op.registers||op.base!=4||op.reg!=(subtract?5:0))return false;
        if(!small)return c.dword(amount);
        if(c.at>=c.code.size())return false;
        amount=uint8_t(c.code[c.at++]);return amount<128;
    }
    bool enter(CodeCursor& c){
        int reg=0;
        while(stackRegister(c,true,reg)){
            if(!preservedRegister(reg)||(saved&(1u<<reg))||count>=8)return false;
            order[count++]=reg;
            saved|=1u<<reg;
        }
        return adjust(c,true,size)&&size>=32&&size<=4096&&(size+8*count)%16==8;
    }
    bool leave(CodeCursor& c) const {
        uint32_t restored=0;
        if(!adjust(c,false,restored)||restored!=size)return false;
        for(auto n=count;n>0;--n){
            int reg=0;
            if(!stackRegister(c,false,reg)||reg!=order[n-1])return false;
        }
        return c.byte(0xc3);
    }
    bool finished(CodeCursor& c) const {
        if(!leave(c))return false;
        c.padding();
        return c.at==c.code.size();
    }
};

inline bool zeroRegister(CodeCursor& c,int& reg){
    ClientOperand op{};
    if(!(c.op(0x33,false,op)||c.op(0x31,false,op))||!op.registers||op.reg!=op.base)return false;
    reg=op.reg;
    return true;
}
inline bool testRegister(CodeCursor& c,int reg){
    ClientOperand op{};
    return c.op(0x85,false,op)&&op.registers&&op.reg==reg&&op.base==reg;
}
inline bool guard(CodeCursor& c,uintptr_t origin,const CallFrame& frame){
    uintptr_t success=0;
    return testRegister(c,0)&&c.branch(5,origin,success)&&frame.leave(c)&&success==origin+c.at;
}
inline bool writeImmediate(CodeCursor& c,uintptr_t origin,uint32_t value,uintptr_t& field){
    ClientOperand op{};
    uint32_t actual=0;
    if(!c.op(0xc7,false,op)||op.reg||!c.dword(actual)||actual!=value)return false;
    field=c.global(origin,op);
    return field!=0;
}

// A dirty shadow cache is cleared before the four shadow map checks. The
// register holding zero is shared by the clear and all four comparisons.
inline bool shadowChecks(CodeView code,ImageRange data,uintptr_t quality,uintptr_t dirty,
                         ImageRange producer,uintptr_t clean,int zero){
    bool cleared=false;
    for(auto at=clean-16;at<clean;++at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand op{};
        int dst=0,src=0;
        if(c.move(false,dst,src)&&dst==0&&src==zero&&c.op(0x89,false,op)&&
           op.reg==zero&&c.global(code.rva,op)==dirty&&code.rva+c.at==clean)cleared=true;
    }
    if(!cleared)return false;
    CodeCursor c{code.bytes,clean-code.rva};
    uintptr_t maps[4]{},exit=0;
    ClientOperand op{};
    for(unsigned i=0;i<4;++i){
        if(!c.op(0x39,true,op)||op.reg!=zero)return false;
        const auto map=c.global(code.rva,op);
        uintptr_t failed=0;
        if(!data.contains(map,8)||(map&7)||!separate(quality,map)||!separate(dirty,map)||
           !c.branch(4,code.rva,failed)||failed<=clean||!producer.contains(failed,1)||(exit&&exit!=failed))return false;
        for(unsigned j=0;j<i;++j)if(maps[j]==map)return false;
        maps[i]=map;exit=failed;
    }
    uintptr_t invalid=0,disabled=0;
    if(!c.op(0x89,true,op)||op.registers||op.base!=4||!preservedRegister(op.reg)||!testRegister(c,0)||
       !c.branch(5,code.rva,invalid)||!c.op(0x8b,false,op)||c.global(code.rva,op)!=quality)return false;
    const auto level=op.reg;
    if(!c.op(0x83,false,op)||!op.registers||op.reg!=7||op.base!=level||!c.byte(1)||
       !c.branch(12,code.rva,disabled))return false;
    const auto end=code.rva+c.at;
    return producer.contains(clean,end-clean)&&exit>=end&&invalid>=end&&disabled>=end&&
           producer.contains(invalid,1)&&producer.contains(disabled,1);
}

template<class Function>
bool shadowConsumer(CodeView code,ImageRange data,uintptr_t quality,uintptr_t dirty,const Function& function){
    unsigned matches=0;
    bool invalid=false;
    forOpcode(code,"\x8b\x05",[&](uintptr_t load){
        if(code.rip(load,2,6)!=dirty)return;
        CodeCursor c{code.bytes,load-code.rva+6};
        int zero=0;
        if(!zeroRegister(c,zero)||!preservedRegister(zero))return;
        unsigned saved=1u<<zero;
        bool world=false,flags=false;
        for(unsigned n=0;n<2;++n){
            int dst=0,src=0;
            if(!world&&c.move(true,dst,src)){
                if(src!=1)return;
                world=true;
            }
            else if(!flags&&c.move(false,dst,src)&&src==2)flags=true;
            else return;
            if(!preservedRegister(dst)||(saved&(1u<<dst)))return;
            saved|=1u<<dst;
        }
        uintptr_t clean=0;
        if(!testRegister(c,0)||!c.branch(4,code.rva,clean))return;
        const auto producer=function.body(function(load).rva);
        if(clean<load+32||clean>load+0x1000||!producer.contains(load,clean-load+1)||
           !shadowChecks(code,data,quality,dirty,producer,clean,zero))invalid=true;
        ++matches;
    });
    return !invalid&&matches==1;
}

struct ShadowCalls { uintptr_t validate=0,set=0; };
inline ShadowCalls shadowCalls(CodeView body,ImageRange text,uintptr_t parser){
    CodeCursor c{body.bytes,0};
    CallFrame frame;
    uintptr_t parse=0,query=0,notify=0,validate=0,set=0;
    if(!frame.enter(c)||frame.count!=1||!argument(c,true,8)||!c.call(body.rva,parse)||parse!=parser)return {};
    int first=0,second=0,src=0,zero=0;
    const auto saved=frame.order[0];
    if(!c.move(false,first,src)||src||!c.move(false,second,src)||src||
       !((first==1&&second==saved)||(second==1&&first==saved))||
       !c.call(body.rva,query)||!argument(c,true,0)||!zeroRegister(c,zero)||zero!=2||
       !c.call(body.rva,notify)||!argument(c,false,saved)||!c.call(body.rva,validate)||
       !guard(c,body.rva,frame)||!argument(c,false,saved)||!c.call(body.rva,set)||
       !c.byte(0xb0)||!c.byte(1)||!frame.finished(c))return {};
    for(auto target:{parse,query,notify,validate,set}){
        if(!text.contains(target,1)||target==body.rva)return {};
    }
    if(set==validate||set==parse)return {};
    return {validate,set};
}

inline bool shadowWrites(CodeCursor& c,uintptr_t origin,const CallFrame& frame,int level,
                         uintptr_t& quality,uintptr_t& dirty){
    bool success=false;
    uintptr_t value=0,changed=0;
    for(unsigned n=0;n<3;++n){
        c.padding();
        ClientOperand op{};
        int reg=0;
        uint32_t one=0;
        if(c.literal(reg,one)){
            if(success||reg||one!=1)return false;
            success=true;
        }else if(c.op(0x89,false,op)){
            if(value||op.reg!=level||op.base!=-1)return false;
            value=c.global(origin,op);
        }else if(changed||!writeImmediate(c,origin,1,changed))return false;
    }
    if(!success||!value||!changed||!frame.leave(c))return false;
    quality=value;dirty=changed;
    return true;
}

template<class Function>
ShadowLayout shadows(CodeView code,CodeView ro,ImageRange data,uintptr_t gx,Parsers parsers,const Function& function){
    const auto reg=registration(code,ro,data,"extShadowQuality");
    const auto cb=reg.callback;
    const auto body=code.slice(function(cb));
    const ImageRange text{code.rva,code.bytes.size()};
    if(!cb||body.rva!=cb||!parsers.integer)return {};
    const auto calls=shadowCalls(body,text,parsers.integer);
    const auto mode=code.slice(function(calls.set));
    if(!calls.set||mode.rva!=calls.set||mode.bytes.size()>0x1000)return {};
    uintptr_t quality=0,dirty=0,check=0;
    CodeCursor c{mode.bytes,0};
    CallFrame frame;
    if(!frame.enter(c))return {};
    int level=0,src=0;
    ClientOperand op{};
    if(c.op(0x63,true,op)){
        // Inlined validation must consume the Gx device from the view getter.
        level=op.reg;
        if(!op.registers||op.base!=1||!(frame.saved&(1u<<level))||!gx||
           !c.op(0x8b,true,op)||op.reg!=1||c.global(mode.rva,op)!=gx||
           !c.call(mode.rva,check)||!text.contains(check,1))return {};
        // A switch table can follow the return inside the unwind range.
        // Require one complete write/return path, not a particular body size.
        for(auto at=c.at;at<mode.bytes.size();++at){
            const auto first=uint8_t(mode.bytes[at]);
            if(first!=0xb8&&first!=0x89&&first!=0xc7&&(first&0xf0)!=0x40)continue;
            CodeCursor tail{mode.bytes,at};
            uintptr_t value=0,changed=0;
            if(!shadowWrites(tail,mode.rva,frame,level,value,changed))continue;
            if(quality)return {};
            quality=value;dirty=changed;
            at=tail.at-1;
        }
    }else{
        if(!c.move(false,level,src)||src!=1||!(frame.saved&(1u<<level))||
           !c.call(mode.rva,check)||check!=calls.validate||!guard(c,mode.rva,frame)||
           !shadowWrites(c,mode.rva,frame,level,quality,dirty))return {};
        c.padding();
        if(c.at!=mode.bytes.size())return {};
    }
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

// Scalar instructions used by the far clip setter and world initializer.
inline uintptr_t scalarGlobal(CodeCursor& c,uintptr_t origin,unsigned opcode,int reg){
    ClientOperand op{};
    if(!c.op(opcode,false,op,0xf3)||op.reg!=reg)return 0;
    return c.global(origin,op);
}
inline bool inlineClamp(CodeCursor& c,uintptr_t origin,int bound,uintptr_t& high){
    uintptr_t done=0;
    if(!c.registers(0x0f2f,false,bound,0)||!c.branch(7,origin,done)||
       !c.registers(0x0f28,false,bound,0))return false;
    high=scalarGlobal(c,origin,0x0f5d,bound);
    return high&&origin+c.at==done;
}

inline bool calledClamp(CodeView code,uintptr_t clamp,uintptr_t& low,uintptr_t& high){
    if(!ImageRange{code.rva,code.bytes.size()}.contains(clamp,1))return false;
    CodeCursor c{code.bytes,clamp-code.rva};
    ClientOperand lower{};
    if(!c.op(0x0f10,false,lower,0xf3)||!lower.reg)return false;
    low=c.global(code.rva,lower);
    uintptr_t assign=0,done=0;
    if(!low||!c.registers(0x0f2f,false,lower.reg,0)||!c.branch(7,code.rva,assign))return false;
    high=scalarGlobal(c,code.rva,0x0f10,lower.reg);
    return high&&c.registers(0x0f2f,false,lower.reg,0)&&c.branch(3,code.rva,done)&&
           assign==code.rva+c.at&&c.registers(0x0f28,false,0,lower.reg)&&done==code.rva+c.at&&c.byte(0xc3);
}

inline void skipSaves(CodeCursor& c,int live){
    for(unsigned i=0;i<4;++i){
        auto next=c;
        int dst=0,src=0;
        if(!(next.move(true,dst,src)||next.move(false,dst,src))||dst==live||!preservedRegister(dst))break;
        c=next;
    }
}

// Independently reload the float cached by the registered CVar. Its clamp
// and both destinations must agree with the setter.
inline bool farClipInitializer(CodeView code,uintptr_t cvar,uintptr_t floatField,uintptr_t current,uintptr_t previous,
                               uintptr_t clamp,uintptr_t low,uintptr_t high){
    unsigned matches=0;
    bool conflict=false;
    forPointerLoad(code,[&](CodeCursor c,int base,uintptr_t slot){
        if(slot!=cvar)return;
        ClientOperand op{};
        int result=0;
        if(clamp){
            int arg=0,mode=0;
            if(!c.move(false,arg,mode)||arg!=2||base==arg)return;
        }else{
            skipSaves(c,base);
            if(!c.op(0x0f10,false,op,0xf3)||!op.reg||c.global(code.rva,op)!=low)return;
            result=op.reg;
            skipSaves(c,base);
        }
        if(!c.op(0x0f10,false,op,0xf3)||op.registers||op.reg!=0||op.base!=base||
           op.displacement!=int32_t(floatField))return;
        uintptr_t target=0;
        if(clamp){
            if(!c.call(code.rva,target)||target!=clamp)return;
        }else if(!inlineClamp(c,code.rva,result,target)||target!=high)return;
        if(scalarGlobal(c,code.rva,0x0f11,result)!=current||
           scalarGlobal(c,code.rva,0x0f11,result)!=previous)conflict=true;
        ++matches;
    });
    return !conflict&&matches==1;
}

template<class Function>
FarClipLayout farClip(CodeView code,CodeView ro,ImageRange data,Parsers parsers,const Function& function){
    const auto reg=registration(code,ro,data,"farclip");
    const auto cb=reg.callback;
    const auto body=code.slice(function(cb));
    if(!cb||body.rva!=cb||!parsers.number)return {};
    CodeCursor callback{body.bytes,0};
    CallFrame caller;
    uintptr_t parse=0,setter=0;
    if(!caller.enter(callback)||caller.count||!argument(callback,true,8)||!callback.call(cb,parse)||
       parse!=parsers.number||!callback.call(cb,setter)||setter==cb||setter==parse||
       !callback.byte(0xb0)||!callback.byte(1)||!caller.finished(callback))return {};
    const auto set=code.slice(function(setter));
    if(!setter||set.rva!=setter)return {};
    CodeCursor c{set.bytes,0};
    CallFrame frame;
    if(!frame.enter(c)||frame.count)return {};
    uintptr_t low=0,high=0,clamp=0;
    ClientOperand op{};
    int value=0;
    if(c.op(0x0f10,false,op,0xf3)){
        low=c.global(setter,op);value=op.reg;
        if(!value||!inlineClamp(c,setter,value,high))return {};
    }else{
        if(!c.op(0x8b,false,op)||op.reg!=2||!data.contains(c.global(setter,op),4)||
           !c.call(setter,clamp)||!calledClamp(code,clamp,low,high))return {};
    }
    if(!limits(ro,low,high)||!c.op(0x0f10,false,op,0xf3)||op.reg==value)return {};
    const int old=op.reg;
    const auto current=c.global(setter,op);
    uintptr_t changed=0,done=0,update=0;
    if(!data.contains(current,4)||!separate(current,reg.cvar)||!c.registers(0x0f2e,false,old,value)||
       !c.branch(10,setter,changed)||!c.branch(4,setter,done)||setter+c.at!=changed)return {};
    const auto previous=scalarGlobal(c,setter,0x0f11,old);
    if(!data.contains(previous,4)||!separate(previous,reg.cvar)||current==previous||
       scalarGlobal(c,setter,0x0f11,value)!=current||!c.call(setter,update)||update==setter||update==cb||
       !ImageRange{code.rva,code.bytes.size()}.contains(update,1))return {};
    uintptr_t sideEffects[3]{};
    for(unsigned i=0;i<3;++i){
        auto& field=sideEffects[i];
        if(!writeImmediate(c,setter,i?1:0x3e4ccccdu,field)||!data.contains(field,4)||
           !separate(field,reg.cvar)||field==current||field==previous)return {};
        for(unsigned j=0;j<i;++j)if(field==sideEffects[j])return {};
    }
    if(setter+c.at!=done||!frame.finished(c)||
       !farClipInitializer(code,reg.cvar,parsers.floatField,current,previous,clamp,low,high))return {};
    return {setter,current,reg.cvar,parsers.floatField};
}
} // namespace Controls
} // namespace NorthlightX64World
