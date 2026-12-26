#pragma once
#include "world_context_x64_layout.h"

namespace NorthlightX64World {
namespace WeatherProof {

struct SkyInput { uintptr_t slot=0; int layer=0,factor=0; };

// A stack restore can move past a scalar load, but must not overwrite
// the tracked pointer or the scalar being computed.
inline bool skipRestores(CodeCursor& cursor,int pointer,int scalar){
    for(unsigned i=0;i<8;++i){
        auto next=cursor;
        ClientOperand op{};
        if(next.op(0x0f28,false,op)){
            if(op.reg==scalar)return false;
        }else if(next.op(0x8b,true,op)){
            if(op.reg==pointer)return false;
        }else return true;
        if(op.registers||op.base!=4)return false;
        cursor=next;
    }
    return false;
}

// Trace the two values multiplied into sky weather. The layer is checked
// again against the paired writes in the weather reset method.
inline SkyInput skyInput(CodeView code,ImageRange data){
    SkyInput found;
    bool duplicate=false;
    forPointerLoad(code,[&](CodeCursor c,int base,uintptr_t slot){
        if(!data.contains(slot,8)||(slot&7)||base==4)return;
        ClientOperand layer{},factor{},store{};
        if(!skipRestores(c,base,-1)||!c.op(0x0f10,false,layer,0xf3)||layer.registers||layer.base!=base||
           !skipRestores(c,base,layer.reg)||!c.op(0x0f59,false,factor,0xf3)||factor.registers||
           factor.base!=base||factor.reg!=layer.reg||!skipRestores(c,base,layer.reg)||
           !c.op(0x0f11,false,store,0xf3)||store.registers||store.base<0||store.base==base||
           store.reg!=layer.reg||store.displacement!=SkyWeatherIntensity)return;
        if(factor.displacement<8||layer.displacement<=factor.displacement||layer.displacement>0x1000||
           ((layer.displacement|factor.displacement)&3))return;
        if(found.slot)duplicate=true;
        found={slot,layer.displacement,factor.displacement};
    });
    return duplicate?SkyInput{}:found;
}

// A wind reader uses three contiguous floats in different registers. The
// containing function must itself be called on the same weather object.
template<class Functions>
uintptr_t windReader(CodeView code,uintptr_t slot,const Functions& function){
    unsigned matches=0,candidates=0;
    uintptr_t load=0;
    forPointerLoad(code,[&](CodeCursor c,int base,uintptr_t address){
        if(address!=slot||candidates>16)return;
        const auto start=code.rva+c.at-7;
        unsigned registers=0;
        int32_t fields[3]{};
        for(auto& field:fields){
            ClientOperand op{};
            if(!c.op(0x0f10,false,op,0xf3)||op.registers||op.base!=base||
               (registers&(1u<<op.reg))||op.displacement<0x30||op.displacement>=0x10000)return;
            registers|=1u<<op.reg;
            field=op.displacement;
        }
        std::sort(fields,fields+3);
        if((fields[0]&3)||fields[1]!=fields[0]+4||fields[2]!=fields[0]+8||++candidates>16)return;
        bool called=false;
        forOpcode(code,"\x48\x8b\x0d",[&](uintptr_t at){
            if(called||code.rip(at,3,7)!=slot)return;
            CodeCursor invoke{code.bytes,at-code.rva+7};
            uintptr_t target=0;
            if(invoke.call(code.rva,target)&&function.body(target).contains(start,code.rva+c.at-start))called=true;
        });
        if(called){++matches;load=start;}
    });
    return candidates<=16&&matches==1?load:0;
}

// Decode a null check and the result returned on the non-null path. In
// an inlined switch the value 1 can be prepared in a saved register.
inline uintptr_t nextEmitter(CodeView code,uintptr_t at,int field,unsigned kind,uintptr_t& join){
    CodeCursor c{code.bytes,at-code.rva};
    ClientOperand compare{};
    if(!c.op(0x83,true,compare)||compare.reg!=7||compare.registers||compare.base!=1||
       compare.displacement!=field||!c.byte(0))return 0;
    const auto start=c.at;
    int saved=-1;
    for(auto p=start;p<start+96&&p<code.bytes.size();++p){
        CodeCursor test{code.bytes,p};
        uint32_t selected=0;
        int reg=0;
        if(test.literal(reg,selected)){
            if(selected==kind)saved=reg;
            p=test.at-1;continue;
        }
        uintptr_t next=0;
        if(!test.branch(4,code.rva,next)||next<=code.rva+test.at||next>code.rva+test.at+32||
           !ImageRange{code.rva,code.bytes.size()}.contains(next,1))continue;
        if(test.literal(reg,selected)){
            if(reg!=0||selected!=kind)continue;
        }else{
            int from=0;
            if(!test.move(false,reg,from)||reg!=0||from!=saved)continue;
        }
        join=0;
        if(!test.byte(0xc3)&&(!test.jump(code.rva,join)||join<=next))continue;
        if(code.rva+test.at==next)return next;
    }
    return 0;
}

inline bool emitterTypes(CodeView code,int rain){
    unsigned leaf=0,inlined=0;
    forOpcode(code,"\x48\x83",[&](uintptr_t at){
        uintptr_t rainJoin=0,snowJoin=0;
        const auto snow=nextEmitter(code,at,rain,1,rainJoin);
        if(!snow)return;
        const auto sand=nextEmitter(code,snow,rain+8,2,snowJoin);
        if(!sand||rainJoin!=snowJoin)return;
        CodeCursor c{code.bytes,sand-code.rva};
        ClientOperand last{};
        if(!c.op(0x8b,true,last)||last.registers||last.reg||last.base!=1||last.displacement!=rain+16||
           !c.registers(0xf7,true,3,0)||!c.registers(0x1b,false,0,0)||
           !c.registers(0x83,false,4,0)||!c.byte(3))return;
        if(rainJoin){
            if(rainJoin==code.rva+c.at)++inlined;
        }else if(c.byte(0xc3))++leaf;
    });
    return leaf<=1&&inlined<=1&&(leaf||inlined);
}

struct Transition { int intensity=0,rain=0; };

inline bool constant(CodeCursor& c,uintptr_t origin,CodeView ro,unsigned operation,int scalar,uint32_t bits){
    ClientOperand op{};
    if(!c.op(operation,false,op,0xf3)||op.reg!=scalar)return false;
    const auto address=c.global(origin,op);
    return ImageRange{ro.rva,ro.bytes.size()}.contains(address,4)&&operand<uint32_t>(ro.bytes,address-ro.rva)==bits;
}

// Track the rain pointer and zero used by the clamp. Both must reach
// the intensity store without being overwritten.
inline bool rainInput(CodeView code,uintptr_t store,int base,int rain,int scalar,int zero){
    const auto end=store-code.rva;
    for(auto p=end>48?end-48:0;p<end;++p){
        CodeCursor c{code.bytes,p};
        ClientOperand op{};
        if(!c.op(0x8b,true,op)||op.registers||op.reg!=1||op.base!=base||op.displacement!=rain)continue;
        bool cleared=false;
        while(c.at<end){
            if(c.byte(0x90))continue;
            if(c.registers(0x0f57,false,zero,zero)){cleared=true;continue;}
            if(!(c.op(0x0f59,false,op,0xf3)||c.op(0x0f58,false,op,0xf3))||
               !op.registers||op.reg!=scalar){cleared=false;break;}
        }
        if(c.at==end&&cleared)return true;
    }
    return false;
}

// Storm intensity is normalized as max(0, (value - .25) * 4/3). Verify
// the value flows to the rain update and its null path tests the next slot.
inline Transition transition(CodeView code,CodeView ro,const SkyInput& sky){
    Transition result;
    bool duplicate=false;
    forOpcode(code,"\xf3",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand value{},clamp{},snow{};
        if(!c.op(0x0f11,false,value,0xf3)||value.registers||value.base<0||value.base==1||
           value.displacement<=0||value.displacement>=sky.factor||(value.displacement&3))return;
        if(!constant(c,code.rva,ro,0x0f5c,value.reg,0x3e800000)||
           !constant(c,code.rva,ro,0x0f59,value.reg,0x3faaaaab)||
           !c.op(0x0f5f,false,clamp,0xf3)||!clamp.registers||clamp.base!=value.reg||clamp.reg==value.reg)return;
        uintptr_t skip=0,update=0;
        if(!c.registers(0x85,true,1,1)||!c.branch(4,code.rva,skip)||!c.registers(0x0f28,false,1,clamp.reg)||
           !c.call(code.rva,update)||!ImageRange{code.rva,code.bytes.size()}.contains(update,1)||
           skip<code.rva+c.at||skip>at+128)return;
        c.at=skip-code.rva;
        if(!c.op(0x8b,true,snow)||snow.registers||snow.base!=value.base||snow.displacement<sky.layer+16||
           snow.displacement>0x10000||(snow.displacement&7)||!c.registers(0x85,true,snow.reg,snow.reg))return;
        const int rain=snow.displacement-8;
        if(!rainInput(code,at,value.base,rain,value.reg,clamp.reg))return;
        if(result.rain)duplicate=true;
        result={value.displacement,rain};
    });
    return duplicate?Transition{}:result;
}

inline bool reset(CodeView code,int intensity,int layer){
    unsigned matches=0;
    forOpcode(code,"\xf3",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand value{},first{},second{},flag{};
        if(!c.op(0x0f11,false,value,0xf3)||value.registers||value.base<0||value.displacement!=intensity||
           !c.op(0x0f11,false,first,0xf3)||first.registers||first.base!=value.base||
           !c.op(0x0f11,false,second,0xf3)||second.registers||second.base!=value.base||first.reg!=second.reg||
           !c.op(0xc6,false,flag)||flag.registers||flag.reg||flag.base!=value.base||
           flag.displacement!=layer-4||!c.byte(1))return;
        if((first.displacement==layer+4&&second.displacement==layer)||
           (second.displacement==layer+4&&first.displacement==layer))++matches;
    });
    return matches==1;
}

} // namespace WeatherProof

template<class Functions>
inline void resolveWeather(CodeView code,CodeView ro,ImageRange data,Layout& out,const Functions& function){
    out.weather=out.weatherIntensity=out.weatherEmitters=0;
    const auto sky=WeatherProof::skyInput(code,data);
    if(!sky.slot||!WeatherProof::windReader(code,sky.slot,function))return;
    const auto storm=WeatherProof::transition(code,ro,sky);
    if(!storm.rain||!WeatherProof::reset(code,storm.intensity,sky.layer)||
       !WeatherProof::emitterTypes(code,storm.rain))return;
    out.weather=sky.slot;
    out.weatherIntensity=storm.intensity;
    out.weatherEmitters=storm.rain;
}

} // namespace NorthlightX64World
