#pragma once
#include "stock_renderer_frame_x64.h"
#include "world_context_x64_layout.h"

namespace NorthlightX64World {

namespace FrameProof {

inline uintptr_t openTest(CodeCursor& cursor,uintptr_t origin){
    ClientOperand flag{};
    if(!cursor.op(0x80,false,flag)||flag.reg!=7||!cursor.byte(0))return 0;
    return cursor.global(origin,flag);
}

// Both forms compute open ? serial : serial + 1 in the return register.
inline bool getter(CodeCursor cursor,uintptr_t origin,const StockRendererFrame& frame){
    ClientOperand op{};
    bool loaded=false,tested=false;
    for(unsigned i=0;i<2;++i){
        if(!loaded&&cursor.op(0x8b,true,op)){
            if(op.reg!=0||cursor.global(origin,op)!=frame.serial)return false;
            loaded=true;
        }else if(!tested&&openTest(cursor,origin)==frame.open)tested=true;
        else return false;
        cursor.padding();
    }
    uintptr_t done=0;
    if(cursor.branch(5,origin,done)){
        if(!cursor.op(0xff,true,op)||!op.registers||op.reg!=0||op.base!=0||
           origin+cursor.at!=done)return false;
    }else{
        ClientOperand inc{};
        if(!cursor.op(0x8d,true,inc)||inc.registers||inc.base!=0||inc.reg==0||
           inc.displacement!=1||!cursor.op(0x0f44,true,op)||!op.registers||
           op.reg!=0||op.base!=inc.reg)return false;
    }
    return cursor.byte(0xc3);
}

// Two calls through one command table entry must take the same failure
// path past the store. A flag assignment on its own is insufficient.
inline bool checksPublication(CodeView code,uintptr_t at,uintptr_t after){
    const auto start=at-code.rva>2048?at-2048:code.rva;
    uintptr_t prior=0,exit=0;
    ClientOperand method{};
    for(auto address=start;address<at;++address){
        CodeCursor c{code.bytes,address-code.rva};
        ClientOperand call{},test{};
        uintptr_t failed=0;
        if(!c.op(0xff,false,call)||call.reg!=2||call.registers||call.base<0||
           !c.op(0x85,false,test)||!test.registers||test.reg||test.base||
           !c.branch(5,code.rva,failed)||code.rva+c.at>at||failed<after||
           !ImageRange{code.rva,code.bytes.size()}.contains(failed,1))continue;
        if(prior&&address-prior<=64&&failed==exit&&method.base==call.base&&
           method.displacement==call.displacement)return true;
        prior=address;exit=failed;method=call;
        address=code.rva+c.at-1;
    }
    return false;
}

inline bool published(CodeView code,const StockRendererFrame& frame){
    unsigned getters=0,increments=0,publishes=0;
    forOpcode(code,"\x48\x8b\x05",[&](uintptr_t load){
        if(code.rip(load,3,7)==frame.serial&&getter({code.bytes,load-code.rva},code.rva,frame))++getters;
    });
    forOpcode(code,"\x80\x3d",[&](uintptr_t test){
        if(code.rip(test,2,7)==frame.open&&getter({code.bytes,test-code.rva},code.rva,frame))++getters;
    });
    forOpcode(code,"\x48\xff\x05",[&](uintptr_t at){
        if(code.rip(at,3,7)==frame.serial)++increments;
    });
    forOpcode(code,"\x66\xc7",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand store{};
        if(c.op(0xc7,false,store,0x66)&&store.reg==0&&c.byte(1)&&c.byte(0)&&
           c.global(code.rva,store)==frame.open&&checksPublication(code,at,code.rva+c.at))++publishes;
    });
    return getters==1&&increments==1&&publishes==1;
}

} // namespace FrameProof

// A recording is current only if the byte flag is set and the serial
// matches the caller's argument. Both comparisons share the false exit.
inline StockRendererFrame resolveRendererFrame(CodeView code,ImageRange data,uintptr_t base){
    if(!base)return {};
    StockRendererFrame frame{};
    bool ambiguous=false;
    unsigned candidates=0;
    forOpcode(code,"\x80\x3d",[&](uintptr_t cmp){
        if(ambiguous)return;
        CodeCursor c{code.bytes,cmp-code.rva};
        const auto open=FrameProof::openTest(c,code.rva);
        uintptr_t reject=0,mismatch=0;
        ClientOperand compare{},clear{};
        if(!data.contains(open,2)||!c.branch(4,code.rva,reject))return;
        c.padding();
        if(!(c.op(0x3b,true,compare)||c.op(0x39,true,compare))||compare.reg!=1)return;
        const auto serial=c.global(code.rva,compare);
        if(!data.contains(serial,8)||(serial&7)||(open<serial+8&&open+2>serial)||
           !c.branch(5,code.rva,mismatch)||mismatch!=reject||
           !c.byte(0xb0)||!c.byte(1)||!c.byte(0xc3))return;
        c.padding();
        if(code.rva+c.at!=reject||!(c.op(0x32,false,clear)||c.op(0x30,false,clear))||
           !clear.registers||clear.base||clear.reg||!c.byte(0xc3))return;
        if(++candidates>16){ambiguous=true;return;}
        if(!FrameProof::published(code,{base,open,serial}))return;
        if(frame.base)ambiguous=true;
        frame={base,open,serial};
    });
    return ambiguous?StockRendererFrame{}:frame;
}

// The update routine receives seconds in xmm0 and a tick in edx. Follow the
// two floating point values through the conversion and the accumulator update.
// The temporary registers and the order of independent stores are immaterial.
inline uintptr_t updateTickAt(CodeCursor c,uintptr_t origin,CodeView ro,ImageRange data){
    ClientOperand op{};
    if(!c.op(0x0f10,false,op,0xf3)||!op.reg)return 0;
    const auto accumulator=c.global(origin,op);
    if(!data.contains(accumulator,4)||(accumulator&3))return 0;
    const int elapsed=op.reg;
    int milliseconds=-1;
    uintptr_t tick=0,delta=0;
    bool added=false,scaled=false,converted=false,stored=false;
    for(unsigned instruction=0;instruction<12;++instruction){
        if(c.byte(0x90))continue;
        if(c.op(0x0f28,false,op)||c.op(0x0f10,false,op,0xf3)){
            if(milliseconds>=0||!op.registers||op.base||!op.reg||op.reg==elapsed)return 0;
            milliseconds=op.reg;
        }else if(c.op(0x0f59,false,op,0xf3)){
            const auto factor=c.global(origin,op);
            if(scaled||op.reg!=milliseconds||!ImageRange{ro.rva,ro.bytes.size()}.contains(factor,4)||
               operand<uint32_t>(ro.bytes,factor-ro.rva)!=0x447a0000u)return 0; // 1000.f
            scaled=true;
        }else if(c.op(0x0f58,false,op,0xf3)){
            if(added||!op.registers||op.reg!=elapsed||op.base)return 0;
            added=true;
        }else if(c.op(0x0f2c,false,op,0xf3)){
            if(!scaled||converted||!op.registers||op.base!=milliseconds||(op.reg==2&&!tick))return 0;
            converted=true;
        }else if(c.op(0x0f57,false,op)){
            if(!converted||!op.registers||op.reg!=milliseconds||op.base!=milliseconds)return 0;
        }else if(c.op(0x89,false,op)){
            if(tick||op.reg!=2)return 0;
            tick=c.global(origin,op);
            if(!data.contains(tick,4)||(tick&3))return 0;
        }else if(c.op(0x0f11,false,op,0xf3)){
            const auto field=c.global(origin,op);
            if(!data.contains(field,4)||(field&3))return 0;
            if(op.reg==0&&!delta)delta=field;
            else if(op.reg==elapsed&&added&&!stored&&field==accumulator)stored=true;
            else return 0;
        }else return 0;
        if(tick&&delta&&converted&&stored)
            return tick!=delta&&tick!=accumulator&&delta!=accumulator?tick:0;
    }
    return 0;
}

inline uintptr_t resolveUpdateTick(CodeView code,CodeView ro,ImageRange data){
    uintptr_t result=0;
    bool duplicate=false;
    forOpcode(code,"\xf3\x0f\x10",[&](uintptr_t at){
        const auto tick=updateTickAt({code.bytes,at-code.rva},code.rva,ro,data);
        if(!tick)return;
        if(result)duplicate=true;
        result=tick;
    });
    return duplicate?0:result;
}

// Relative members are discovered independently of the sky object's
// address. A consumer must have both the colour triplet and the density.
struct CloudLayout {
    unsigned sun=0,density=0;
    bool valid() const {
        return sun>=4&&sun<=SkyDirection-12&&!(sun&3)&&density>=sun+12&&
               density<=SkyDirection-4&&!(density&3);
    }
};

// The client converts (1 - density) * 255 to an integer. Track the
// scalar operands, ignoring unrelated integer work scheduled between them.
inline bool densityConversion(CodeCursor c,uintptr_t origin,CodeView ro,int density){
    int one=-1,scale=-1,value=-1;
    bool subtracted=false,multiplied=false;
    for(unsigned n=0;n<16;++n){
        ClientOperand op{};
        if(c.op(0x0f10,false,op,0xf3)){
            const auto field=c.global(origin,op);
            if(!ImageRange{ro.rva,ro.bytes.size()}.contains(field,4)||op.reg==density||
               op.reg==value||op.reg==one||op.reg==scale)return false;
            const auto bits=operand<uint32_t>(ro.bytes,field-ro.rva);
            if(bits==0x3f800000&&one<0)one=op.reg;
            else if(bits==0x437f0000&&scale<0)scale=op.reg;
            else return false;
        }else if(c.op(0x0f28,false,op)){
            if(!op.registers||op.base!=one||op.reg==density||op.reg==scale||value>=0)return false;
            value=op.reg;
        }else if(c.registers(0x0f5c,false,value,density,0xf3)){
            if(value<0||subtracted)return false;
            subtracted=true;
        }else if(c.registers(0x0f59,false,value,scale,0xf3)){
            if(scale<0||!subtracted||multiplied)return false;
            multiplied=true;
        }else if(c.op(0x0f2c,false,op,0xf3)){
            return multiplied&&op.registers&&op.base==value;
        }else if(c.op(0xc1,false,op,0x66)){
            if(!op.registers||!c.byte(8))return false;
        }else if(!(c.byte(0x90)||c.op(0x0fb6,false,op)||c.op(0x0fb7,false,op)||
                    c.op(0x38,false,op)||c.op(0x8d,true,op)||c.op(0x8b,false,op)||
                    c.op(0x89,true,op)))return false;
    }
    return false;
}

template<class Functions>
CloudLayout resolveCloudBands(CodeView code,CodeView ro,ImageRange data,uintptr_t sky,const Functions& function){
    if(!sky||!data.contains(sky,SkySize))return {};
    // All nine RGB byte reads of three neighbouring packed colours must
    // belong to one function. Do not mix channels from different readers.
    uintptr_t owner[SkyDirection]{};
    unsigned candidates=0;
    forOpcode(code,"\x0f\xb6",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand channel{};
        if(!c.op(0x0fb6,false,channel))return;
        const auto offset=c.global(code.rva,channel)-sky;
        if(offset>=SkyDirection||++candidates>128)return;
        const auto body=function(at);
        auto& current=owner[offset];
        current=!current&&body.contains(at,code.rva+c.at-at)?body.rva:UINTPTR_MAX;
    });
    if(candidates>128)return {};
    CloudLayout fields;
    for(unsigned start=4;start<=SkyDirection-12;start+=4){
        const auto reader=owner[start];
        if(!reader||reader==UINTPTR_MAX)continue;
        bool complete=true;
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)
            if(owner[start+i*4+j]!=reader)complete=false;
        if(!complete)continue;
        if(fields.sun)return {};
        fields.sun=start;
    }
    if(!fields.sun)return {};
    unsigned weather=0,conversions=0;
    forOpcode(code,"\xf3",[&](uintptr_t at){
        CodeCursor c{code.bytes,at-code.rva};
        ClientOperand load{};
        if(!c.op(0x0f10,false,load,0xf3))return;
        const auto offset=c.global(code.rva,load)-sky;
        if(offset==SkyWeatherIntensity)++weather;
        if(offset<fields.sun+12||offset>SkyDirection-4||(offset&3)||
           !densityConversion(c,code.rva,ro,load.reg))return;
        ++conversions;
        fields.density=unsigned(offset);
    });
    return weather==1&&conversions==1&&fields.valid()?fields:CloudLayout{};
}
} // namespace NorthlightX64World
