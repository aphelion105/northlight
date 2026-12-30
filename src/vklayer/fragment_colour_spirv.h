#pragma once
#include "fragment_donor_spirv.h"

// Route the original output through vec3 transform(vec3 colour, float mode).
// The stock shader owns the alpha test and output alpha on every return path.
namespace nlvk::fragment_colour {
using namespace fragment_donor_spirv;
inline bool apply(Patch& patch,unsigned mode){
    const auto* code=patch.code;
    const auto& s=patch.stock;
    const auto& def=patch.def;
    auto& next=patch.next;
    auto& globals=patch.globals;
    const auto floatType=patch.floatType,vec4=patch.vec4,outVar=patch.outVar,entryFunction=patch.entryFunction;
    const auto firstFunction=patch.firstFunction;
    const uint32_t vec3=patch.intern(inst(TypeVector,{0,floatType,3}),1);
    const uint32_t privateVec4=patch.intern(inst(TypePointer,{0,Private,vec4}),1);
    const uint32_t functionVec3=patch.intern(inst(TypePointer,{0,FunctionClass,vec3}),1);
    const uint32_t functionFloat=patch.intern(inst(TypePointer,{0,FunctionClass,floatType}),1);
    const float modeValue=float(mode);
    uint32_t modeBits;
    std::memcpy(&modeBits,&modeValue,4);
    const uint32_t modeConstant=patch.intern(inst(Constant,{floatType,0,modeBits}),2);
    const uint32_t shadow=next++;
    {const auto v=inst(OpVariable,{privateVec4,shadow,Private});globals.insert(globals.end(),v.begin(),v.end());}
    // Before SPIR-V 1.4 the interface lists only Input and Output variables.
    if(code[1]>=Spirv14)patch.entryInterface.push_back(shadow);

    auto& before=patch.before;
    auto& after=patch.after;
    auto& patched=patch.patched;
    // ---- The stock entry function: redirect its output to the shadow and fold before each return.
    std::set<uint32_t> redirected{outVar};
    bool inEntry=false,labelSeen=false;
    size_t returns=0;
    const uint32_t pointerRgb=next++,pointerMode=next++;
    for(size_t n=firstFunction;n<s.size();++n){
        const auto& i=s[n];
        const uint32_t* w=code+i.at;
        if(i.op==OpFunction)inEntry=w[2]==entryFunction,labelSeen=false;
        if(i.op==OpFunction||i.op==OpFunctionEnd)continue;
        if(inEntry&&i.op==OpLabel&&!labelSeen){
            labelSeen=true;
            const auto a=inst(OpVariable,{functionVec3,pointerRgb,FunctionClass}),b=inst(OpVariable,{functionFloat,pointerMode,FunctionClass});
            after[n].insert(after[n].end(),a.begin(),a.end());
            after[n].insert(after[n].end(),b.begin(),b.end());
        }
        if(i.op==OpLabel||i.op==OpReturn){
            if(i.op==OpReturn&&inEntry){
                ++returns;
                Words& f=before[n];
                const uint32_t v=next++,rgb=next++,res=next++,r0=next++,r1=next++,r2=next++,a=next++,colour=next++;
                for(const auto& part:{inst(OpLoad,{vec4,v,shadow}),inst(OpVectorShuffle,{vec3,rgb,v,v,0,1,2}),
                                      inst(OpStore,{pointerRgb,rgb}),inst(OpStore,{pointerMode,modeConstant}),
                                      inst(OpFunctionCall,{vec3,res,patch.callee,pointerRgb,pointerMode}),
                                      inst(OpCompositeExtract,{floatType,r0,res,0}),inst(OpCompositeExtract,{floatType,r1,res,1}),
                                      inst(OpCompositeExtract,{floatType,r2,res,2}),inst(OpCompositeExtract,{floatType,a,v,3}),
                                      inst(OpCompositeConstruct,{vec4,colour,r0,r1,r2,a}),inst(OpStore,{outVar,colour})})
                    f.insert(f.end(),part.begin(),part.end());
            }
            continue;
        }
        Words copy(w,w+i.len);
        bool changed=false;
        if(i.op==OpStore&&i.len>=3&&redirected.count(w[1])){
            if(redirected.count(w[2]))return false;
            if(w[1]==outVar){copy[1]=shadow;changed=true;}
        }else if(i.op==OpLoad&&i.len>=4&&redirected.count(w[3])){
            if(w[3]==outVar){copy[3]=shadow;changed=true;}
        }else if((i.op==OpAccessChain||i.op==OpInBoundsAccessChain)&&i.len>=5&&redirected.count(w[3])){
            const auto type=def.find(w[1]);
            if(type==def.end()||type->second->op!=TypePointer)return false;
            copy[1]=patch.intern(inst(TypePointer,{0,Private,code[type->second->at+3]}),1);
            if(w[3]==outVar)copy[3]=shadow;
            redirected.insert(w[2]);changed=true;
        }else for(uint32_t k=1;k<i.len;++k)if(redirected.count(w[k]))return false;
        if(changed)patched[n]=copy;
    }
    return returns!=0;
}
} // namespace nlvk::fragment_colour
