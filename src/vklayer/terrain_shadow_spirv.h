#pragma once

#include "actor_mask_spirv.h"

#include <cstring>
#include <vector>

namespace nlvk::terrain_shadow {
// The stock terrain fragment lights with `S*0.3+0.7`, where S is the baked
// shadow term (or min(S, dynamic shadow)). Rule of src/proxy/patch_terrain_shadow.h,
// re-expressed for SPIR-V: find the one such instruction and read 1.0 wherever
// S is read afterwards (the specular is multiplied by S too). Anything that
// does not fit exactly leaves the module alone.
using actor_spirv::Module;
using actor_spirv::length;
using actor_spirv::opcode;

enum class Status {Rewritten,NoMatch,Ambiguous,Unsafe};
struct Result {Status status=Status::NoMatch;std::vector<uint32_t> code;uint32_t shadow=0;};

namespace op {
constexpr uint32_t ExtInst=12,TypeFloat=22,Constant=43,Function=54,Store=62,CompositeConstruct=80,CompositeExtract=81,
    CompositeInsert=82,FNegate=127,FAdd=129,FSub=131,FMul=133,FDiv=136,FRem=140,FMod=141,VectorTimesScalar=142,
    Select=169,FOrdEqual=180,FUnordGreaterThanEqual=191,Fma=50;
}

inline uint32_t floatBits(float v){uint32_t b;std::memcpy(&b,&v,4);return b;}

// First and one-past-last word that hold ids, for the instructions a shadow
// term can feed. Any other instruction that mentions the id makes the rewrite unsafe.
inline bool idOperands(const uint32_t* i,unsigned& first,unsigned& last){
    const auto kind=opcode(i);
    const unsigned n=length(i);
    first=3;last=n;
    switch(kind){
        case op::FNegate:case op::FAdd:case op::FSub:case op::FMul:case op::FDiv:case op::FRem:case op::FMod:
        case op::VectorTimesScalar:case op::Select:case op::CompositeConstruct:return true;
        case op::ExtInst:first=5;return true;
        case op::Store:first=2;last=3;return true;
        case op::CompositeExtract:last=4;return true;
        case op::CompositeInsert:last=5;return true;
        default:break;
    }
    if(kind>=op::FOrdEqual&&kind<=op::FUnordGreaterThanEqual)return true;
    return false;
}

inline Result rewrite(const Module& m){
    Result result;
    if(!m.valid)return result;
    const auto isFloat32=[&](uint32_t type){return m.find(op::TypeFloat,3,[&](const auto* t){return t[1]==type&&t[2]==32;})!=nullptr;};
    const auto constantOf=[&](uint32_t id,float value){
        return m.find(op::Constant,4,[&](const auto* c){return c[2]==id&&c[3]==floatBits(value)&&isFloat32(c[1]);})!=nullptr;
    };
    const auto isConstant=[&](uint32_t id){
        return m.find(op::Constant,3,[&](const auto* c){return c[2]==id;})!=nullptr;
    };

    struct Candidate {size_t at;uint32_t shadow,type;};
    std::vector<Candidate> candidates;
    for(size_t i=0;i<m.instructions.size();++i){
        const auto* in=m.instructions[i];
        if(opcode(in)==op::ExtInst&&length(in)==8&&in[4]==op::Fma&&isFloat32(in[1])){
            if(!constantOf(in[7],.7f))continue;
            uint32_t shadow=0;
            if(constantOf(in[5],.3f))shadow=in[6];
            else if(constantOf(in[6],.3f))shadow=in[5];
            if(shadow&&!isConstant(shadow))candidates.push_back({i,shadow,in[1]});
        }else if(opcode(in)==op::FMul&&length(in)==5&&isFloat32(in[1])){
            uint32_t shadow=0;
            if(constantOf(in[3],.3f))shadow=in[4];
            else if(constantOf(in[4],.3f))shadow=in[3];
            if(!shadow||isConstant(shadow))continue;
            for(const auto* add:m.instructions)
                if(opcode(add)==op::FAdd&&length(add)==5&&add[1]==in[1]&&
                   ((add[3]==in[2]&&constantOf(add[4],.7f))||(add[4]==in[2]&&constantOf(add[3],.7f))))
                    candidates.push_back({i,shadow,in[1]});
        }
    }
    if(candidates.empty())return result;
    if(candidates.size()>1){result.status=Status::Ambiguous;return result;}
    const auto shadow=candidates[0].shadow;
    const auto type=candidates[0].type;
    result.shadow=shadow;

    // S must be defined by an instruction of its own, before the candidate.
    size_t definition=m.instructions.size();
    bool inBody=false;
    for(size_t i=0;i<candidates[0].at&&definition==m.instructions.size();++i){
        const auto* in=m.instructions[i];
        if(opcode(in)==op::Function)inBody=true;
        else if(inBody&&length(in)>=3&&opcode(in)!=op::Store&&in[1]==type&&in[2]==shadow)definition=i;
    }
    if(definition==m.instructions.size()){result.status=Status::Unsafe;return result;}

    std::vector<uint32_t> code(m.code,m.code+m.words);
    auto next=m.code[3];
    const auto* one=m.find(op::Constant,4,[&](const auto* c){return c[1]==type&&c[3]==floatBits(1.f);});
    const uint32_t oneId=one?one[2]:next++;
    for(size_t i=definition+1;i<m.instructions.size();++i){
        const auto* in=m.instructions[i];
        unsigned first=0,last=0;
        const bool known=idOperands(in,first,last);
        for(unsigned w=1;w<length(in);++w){
            if(in[w]!=shadow)continue;
            if(!known||w<first||w>=last){result.status=Status::Unsafe;return result;}
            code[size_t(in-m.code)+w]=oneId;
        }
    }
    if(!one){
        const auto* firstFunction=m.find(op::Function,5,[](const auto*){return true;});
        if(!firstFunction){result.status=Status::Unsafe;return result;}
        const uint32_t constant[]{(4u<<16)|op::Constant,type,oneId,floatBits(1.f)};
        code.insert(code.begin()+(firstFunction-m.code),constant,constant+4);
        code[3]=next;
    }
    result.status=Status::Rewritten;
    result.code=std::move(code);
    return result;
}
}
