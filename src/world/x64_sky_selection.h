#pragma once
#include "world_context_x64_layout.h"
#include "sky_lighting_decode.h"

// Select the native sky layers from a verified AMD64 lighting block. None of
// the layer pointers are dereferenced. The draw reader still proves each mesh.
namespace NorthlightX64World {
struct SkySelectionLayout {
    uintptr_t primary=0,weight=0,layers=0,weights=0,flags=0;
    bool valid() const {
        return primary>SkyWeatherIntensity&&flags<=SkyDirection-12&&
            !(primary&7)&&!(layers&7)&&!(weight&3)&&!(weights&3)&&!(flags&3)&&
            primary<weight&&weight<layers&&layers<weights&&weights<flags&&
            weight-primary>=8&&weights-layers>=24&&flags-weights>=12;
    }
};

namespace SkyProof {

struct Visibility {
    uintptr_t primary=0,weight=0,layers[3]{},weights[3]{},flags[3]{};
    uintptr_t threshold=0,ready=0;
};

// For every layer the missing mesh, missing resource and readiness checks
// skip to the same destination. The returned target marks the next layer.
inline bool resource(CodeCursor& c,uintptr_t origin,int mesh,uintptr_t& ready,uintptr_t& skip){
    ClientOperand resource{};
    uintptr_t absent=0,pending=0,call=0;
    if(!c.registers(0x85,true,mesh,mesh)||!c.branch(4,origin,skip)||
       !c.op(0x8b,true,resource)||resource.registers||resource.reg!=1||
       resource.base!=mesh||resource.displacement!=0x30||!c.registers(0x85,true,1,1)||
       !c.branch(4,origin,absent)||absent!=skip||!c.registers(0x33,false,8,8)||
       !c.registers(0x33,false,2,2)||!c.call(origin,call)||!c.registers(0x85,false,0,0)||
       !c.branch(4,origin,pending)||pending!=skip||(ready&&ready!=call))return false;
    ready=call;
    return true;
}

inline bool visibility(CodeCursor& c,uintptr_t origin,int mesh,Visibility& v){
    if(c.at>=c.code.size())return false;
    const auto visible=int(uint8_t(c.code[c.at++]))-0xb0;
    ClientOperand level{},weight{},layer{},flag{};
    uintptr_t skip=0;
    if(visible<0||visible>3||!c.byte(1)||!c.op(0x0f10,false,level,0xf3))return false;
    v.threshold=c.global(origin,level);
    if(!resource(c,origin,mesh,v.ready,skip)||!c.op(0x0f10,false,weight,0xf3))return false;
    v.weight=c.global(origin,weight);
    if(!c.registers(0x33,false,0,0)||!c.registers(0x0f2f,false,weight.reg,level.reg)||
       !c.registers(0x0fb6,false,visible,visible)||!c.registers(0x0f47,false,visible,0))return false;
    for(unsigned i=0;i<3;++i){
        c.padding();
        if(origin+c.at!=skip||!c.op(0x8b,true,layer)||layer.base!=-1)return false;
        v.layers[i]=c.global(origin,layer);
        if(!resource(c,origin,layer.reg,v.ready,skip)||!c.op(0x0f10,false,weight,0xf3))return false;
        v.weights[i]=c.global(origin,weight);
        uintptr_t transparent=0;
        if(!c.registers(0x0f2f,false,weight.reg,level.reg)||!c.branch(6,origin,transparent)||transparent!=skip)return false;
        if(i<2){
            if(!c.registers(0x33,false,0,0)||!c.registers(0x0fb6,false,visible,visible)||
               !c.op(0x39,false,flag)||flag.reg!=0)return false;
            v.flags[i]=c.global(origin,flag);
            if(!c.registers(0x0f44,false,visible,0))return false;
        }else{
            uintptr_t hidden=0;
            if(!c.op(0x83,false,flag)||flag.reg!=7||!c.byte(0))return false;
            v.flags[i]=c.global(origin,flag);
            if(!c.branch(4,origin,hidden)||hidden<=skip||origin+c.at!=skip)return false;
        }
    }
    return true;
}

// The initializer clears the primary weight, writes the invalid sky ID
// before the primary pointer, and clears both packed arrays. Match the
// destinations as a set so scheduling of the stores cannot change identity.
template<class Function>
bool initialized(CodeView code,const Visibility& v,const Function& function){
    unsigned matches=0;
    forOpcode(code,"\xc7\x05",[&](uintptr_t at){
        ClientOperand store{};
        uint32_t invalid=0;
        CodeCursor c{code.bytes,at-code.rva};
        if(!c.op(0xc7,false,store)||!c.dword(invalid)||invalid!=UINT32_MAX||
           c.global(code.rva,store)+8!=v.primary)return;
        const auto init=function(at);
        if(!init.contains(at,10))return;
        const uintptr_t fields[]={v.primary,v.layers[0],v.layers[1],v.layers[2],v.weights[0],v.flags[0],v.weights[2],v.flags[2]};
        int clear=-1;
        unsigned written=0;
        for(unsigned n=0;n<8;++n){
            c.padding();
            const bool pair=c.op(0x89,true,store);
            if(!pair&&!c.op(0x89,false,store))return;
            if(store.base!=-1||(clear>=0&&clear!=store.reg))return;
            clear=store.reg;
            const auto target=c.global(code.rva,store);
            for(unsigned i=0;i<8;++i)if(target==fields[i]&&pair==(i<6))written|=1u<<i;
        }
        if(written!=255||!init.contains(at,code.rva+c.at-at))return;
        for(auto address=at-init.rva>96?at-96:init.rva;address<at;++address){
            CodeCursor weight{code.bytes,address-code.rva};
            if(weight.op(0x89,false,store)&&store.reg==clear&&weight.global(code.rva,store)==v.weight&&
               code.rva+weight.at<=at){++matches;return;}
        }
    });
    return matches==1;
}

inline uintptr_t visibilityReader(CodeView code,Visibility& result,size_t& length){
    uintptr_t reader=0;
    unsigned matches=0;
    forPointerLoad(code,[&](CodeCursor c,int mesh,uintptr_t primary){
        const auto at=code.rva+c.at-7;
        Visibility v{};
        if(!visibility(c,code.rva,mesh,v))return;
        v.primary=primary;
        result=v;length=code.rva+c.at-at;reader=at;
        ++matches;
    });
    return matches==1?reader:0;
}
} // namespace SkyProof

template<class Function>
SkySelectionLayout resolveSkySelection(CodeView code,CodeView ro,uintptr_t sky,const Function& function){
    if(!sky)return {};
    SkyProof::Visibility v{};
    size_t length=0;
    const auto reader=SkyProof::visibilityReader(code,v,length);
    if(!reader||!function(reader).contains(reader,length)||
       !ImageRange{ro.rva,ro.bytes.size()}.contains(v.threshold,4)||
       operand<float>(ro.bytes,v.threshold-ro.rva)!=.99f||
       !ImageRange{code.rva,code.bytes.size()}.contains(v.ready,1))return {};
    const SkySelectionLayout layout{v.primary-sky,v.weight-sky,v.layers[0]-sky,v.weights[0]-sky,v.flags[0]-sky};
    if(!layout.valid())return {};
    for(unsigned i=1;i<3;++i)
        if(v.layers[i]!=v.layers[0]+8*i||v.weights[i]!=v.weights[0]+4*i||v.flags[i]!=v.flags[0]+4*i)return {};
    return SkyProof::initialized(code,v,function)?layout:SkySelectionLayout{};
}

struct SkySelection {float dayFraction=0;uint64_t identity=0;};

inline bool decodeSkySelection(const unsigned char (&bytes)[SkySize],const SkySelectionLayout& fields,
                               const float* camera,SkySelection& out){
    NorthlightWmoContext::Lighting light;
    if(!fields.valid()||!NorthlightWmoContext::decodeSkyLighting(bytes,sizeof bytes,camera,
        SkyDirection,SkyDirect,SkyAmbient,light))return false;
    const std::string_view view{reinterpret_cast<const char*>(bytes),sizeof bytes};
    // Keep both halves of each active pointer. Changing blend opacity alone
    // must not discard an otherwise current asynchronous lighting result.
    uint64_t hash=UINT64_C(14695981039346656037);
    const auto mix=[&](uint32_t value){hash=(hash^value)*UINT64_C(1099511628211);};
    bool visible=false;
    for(unsigned i=0;i<4;++i){
        auto pointer=operand<uint64_t>(view,i?fields.layers+8*(i-1):fields.primary);
        const auto weight=operand<float>(view,i?fields.weights+4*(i-1):fields.weight);
        if(!std::isfinite(weight)||weight<0||weight>1.0001f||
           (pointer&&(pointer<0x10000||pointer>UINT64_C(0x7fffffffffff)||(pointer&7))))return false;
        if(!weight)pointer=0;
        visible|=pointer!=0;
        mix(uint32_t(pointer));mix(uint32_t(pointer>>32));
        if(i)mix(operand<uint32_t>(view,fields.flags+4*(i-1)));
    }
    if(!visible||!hash)return false;
    out={light.dayFraction,hash};
    return true;
}
} // namespace NorthlightX64World
