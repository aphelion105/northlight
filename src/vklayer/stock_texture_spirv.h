#pragma once

#include "actor_mask_spirv.h"
#include <array>

// The translated client passes a constant stage number, a vec2 and the set-0
// fallback sampler to one sampling function. Its fast path reads set 2, using
// the same stage in the flat draw record. A declared sampler alone says nothing
// about which atlas entry this particular draw will sample.
namespace nlvk::stock_texture_spirv {
using namespace actor_spirv;
inline constexpr uint32_t TypeImage=25,TypeSampledImage=27,Parameter=55,Sample2D=87;

struct Sample {
    const uint32_t* instruction=nullptr;
    uint32_t slot=0,uv=0,sampler=0,index=0;
};
struct Routes {
    unsigned direct=0,translated=0,uvRoutes=0;
    std::array<Sample,2> samples{};
    unsigned mask()const{return direct|translated;}
};

inline const uint32_t* sampled2D(const Module& m,uint32_t pointerType){
    const auto* ptr=m.definition(TypePointer,pointerType,4);
    if(!ptr||ptr[2]!=0)return nullptr;
    const auto* sampled=m.definition(TypeSampledImage,ptr[3],3);
    const auto* image=sampled?m.definition(TypeImage,sampled[2],9):nullptr;
    if(!image||image[3]!=1||image[4]!=0||image[5]!=0||image[6]!=0||image[7]!=1)return nullptr;
    const auto* scalar=m.definition(22,image[2],3);
    return scalar&&scalar[2]==32?sampled:nullptr;
}

inline const uint32_t* loaded(const Module& m,uint32_t id){
    return m.find(Load,4,[&](const auto* op){return op[2]==id;});
}

// Recover a direct xy or packed wz from the fragment input. Geometry must
// not guess a UV when an intervening instruction has transformed it.
inline unsigned coordinate(const Module& m,const uint32_t* call){
    const auto stored=[&](uint32_t variable){
        uint32_t value=0;
        for(const auto* op:m.instructions)if(opcode(op)==Store&&length(op)>=3&&op[1]==variable){
            if(value||op>=call)return 0u;
            value=op[2];
        }
        return value;
    };
    const auto uv=stored(call[5]);
    const auto* shuffle=m.find(79,7,[&](const auto* v){return length(v)==7&&v[2]==uv&&v[3]==v[4];});
    if(!shuffle)return 0;
    const bool packed=shuffle[5]==3&&shuffle[6]==2;
    if(!packed&&(shuffle[5]!=0||shuffle[6]!=1))return 0;
    auto* value=loaded(m,shuffle[3]);
    if(value&&!m.decoration(value[3],Location,4))value=loaded(m,stored(value[3]));
    if(!value)return 0;
    const auto* loc=m.decoration(value[3],Location,4);
    if(!loc||loc[3]<2||loc[3]>6||!m.find(Variable,4,[&](const auto* v){
        return v[2]==value[3]&&v[3]==Input;}))return 0;
    return loc[3]|(packed?8u:0u);
}

inline Routes analyze(const Module& m){
    Routes routes;
    const auto main=m.entry(4);
    if(!main)return {};
    // Direct samplers and constant-stage calls made by the fragment entry.
    uint32_t function=0,helper=0;
    for(const auto* op:m.instructions){
        if(opcode(op)==Function&&length(op)==5)function=op[2];
        if(function!=main)continue;
        const bool direct=opcode(op)==Sample2D&&length(op)==5;
        const bool call=opcode(op)==FunctionCall&&length(op)==7;
        if(!direct&&!call)continue;
        const auto* load=direct?loaded(m,op[3]):nullptr;
        if(direct&&!load)continue;
        const uint32_t sampler=direct?load[3]:op[6];
        const auto* var=m.find(Variable,4,[&](const auto* v){return v[2]==sampler&&v[3]==0;});
        const auto* binding=m.decoration(sampler,Binding,4);
        if(!var||!binding||binding[3]>=8||!m.decorated(sampler,DescriptorSet,0)||!sampled2D(m,var[1]))continue;
        if(direct){routes.direct|=1u<<binding[3];continue;}
        const auto* arg=m.find(Variable,4,[&](const auto* v){return v[2]==op[4]&&v[3]==7;});
        const auto* ptr=arg?m.definition(TypePointer,arg[1],4):nullptr;
        const auto* type=ptr&&ptr[2]==7?m.definition(TypeInt,ptr[3],4):nullptr;
        if(!type||type[2]!=32||type[3]!=0)continue;
        const uint32_t* store=nullptr;
        for(const auto* st:m.instructions)if(opcode(st)==Store&&length(st)>=3&&st[1]==op[4]){
            if(store||st>=op)return {};
            store=st;
        }
        if(!store||!m.find(Constant,4,[&](const auto* c){
            return c[1]==type[1]&&c[2]==store[2]&&c[3]==binding[3];}))continue;
        if(helper&&helper!=op[3])return {};
        helper=op[3];
        if(binding[3]<5){
            const auto shift=binding[3]*4;
            if(routes.translated&(1u<<binding[3]))routes.uvRoutes&=~(15u<<shift);
            else routes.uvRoutes|=coordinate(m,op)<<shift;
        }
        routes.translated|=1u<<binding[3];
    }
    if(!helper)return routes;
    // Keep both branches of the original lookup, including descriptor indexing
    // and NonUniform decorations. Only the two actual texture instructions move.
    uint32_t params[3]{},types[3]{};
    unsigned parameters=0,seen=0;
    for(const auto* op:m.instructions){
        if(opcode(op)==Function&&length(op)==5)function=op[2];
        if(function!=helper)continue;
        if(opcode(op)==Parameter){
            if(parameters==3||length(op)!=3)return {};
            types[parameters]=op[1];params[parameters++]=op[2];
        }else if(opcode(op)==Sample2D){
            if(parameters!=3||length(op)!=5)return {};
            const auto* sampler=loaded(m,op[3]);
            const auto* uv=loaded(m,op[4]);
            const auto* type=sampled2D(m,types[2]);
            if(!sampler||!type||sampler[1]!=type[1]||!uv||uv[3]!=params[1])return {};
            const auto* uvType=m.definition(23,uv[1],4);
            const auto* scalar=uvType?m.definition(22,uvType[2],3):nullptr;
            if(!scalar||scalar[2]!=32||uvType[3]!=2)return {};
            const bool atlas=sampler[3]!=params[2];
            uint32_t index=0;
            if(atlas){
                const auto* address=m.find(AccessChain,5,[&](const auto* a){
                    return length(a)==5&&a[1]==types[2]&&a[2]==sampler[3]&&
                           m.decorated(a[3],DescriptorSet,2)&&m.decorated(a[3],Binding,0);
                });
                if(!address)return {};
                // Only pass the known 32-bit unsigned dynamic index to a donor.
                const auto* copied=m.find(83,4,[&](const auto* a){return a[2]==address[4];});
                const auto* type=copied?m.definition(TypeInt,copied[1],4):nullptr;
                if(!type||type[2]!=32||type[3]!=0)return {};
                index=address[4];
            }
            if(seen&(1u<<unsigned(atlas)))return {};
            seen|=1u<<unsigned(atlas);
            routes.samples[atlas]={op,params[0],params[1],sampler[3],index};
        }
    }
    return seen==3?routes:Routes{};
}
}
