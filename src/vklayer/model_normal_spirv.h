#pragma once

#include "actor_mask_spirv.h"
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace nlvk::model_normal_spirv {
inline constexpr uint32_t NormalLocation = 12;

namespace detail {
enum : uint32_t {
    ExtInstImport=11,ExtInst=12,MemoryModel=14,TypeFloat=22,TypeVector=23,
    VectorShuffle=79,CompositeConstruct=80,CompositeExtract=81,FNegate=127,
    FDiv=136,VectorTimesScalar=142,Dot=148,
    FragCoord=15,GlslInverseSqrt=32,GlslFMax=40
};

inline uint32_t floatBits(float v){
    uint32_t bits=0;
    std::memcpy(&bits,&v,sizeof bits);
    return bits;
}

inline bool isGlslStd450(const uint32_t* op){
    if(actor_spirv::opcode(op)!=ExtInstImport||actor_spirv::length(op)<6)return false;
    return op[2]==0x4c534c47u&&op[3]==0x6474732eu&&op[4]==0x3035342eu&&(op[5]&0xffu)==0u;
}

inline const uint32_t* firstTypeOrGlobal(const actor_spirv::Module& m){
    for(const auto* op:m.instructions){
        const uint32_t oc=actor_spirv::opcode(op);
        if((oc>=19&&oc<=44)||oc==actor_spirv::Variable)return op;
    }
    return nullptr;
}
}

// Rewrites a lit stock M2 vertex shader to export its normalized view-space vertex normal
// at Location 12. The stock shader already skins and normalizes the normal before computing
// dot(-ReadVertexReg(12).xyz, normal.xyz).
inline std::vector<uint32_t> vertex(const actor_spirv::Module& m){
    using namespace actor_spirv;
    using namespace detail;
    const uint32_t entry=m.entry(0);
    if(!entry)return {};
    const uint32_t* firstType=firstTypeOrGlobal(m);
    const uint32_t* firstFunction=m.find(Function,5,[](const auto*){return true;});
    const uint32_t* entryOp=m.find(EntryPoint,4,[](const auto* op){return op[1]==0;});
    if(!firstType||!firstFunction||!entryOp)return {};
    // Refuse if Location 12 output is already taken.
    if(m.find(Variable,4,[&](const auto* op){return op[3]==Output&&m.decorated(op[2],Location,NormalLocation);}))return {};

    // Collect 32-bit integer constants equal to 12.
    std::unordered_set<uint32_t> int32Types,const12;
    for(const auto* op:m.instructions){
        if(opcode(op)==TypeInt&&length(op)>=4&&op[2]==32)int32Types.insert(op[1]);
    }
    for(const auto* op:m.instructions){
        if(opcode(op)==Constant&&length(op)==4&&int32Types.count(op[1])&&op[3]==12u)const12.insert(op[2]);
    }
    if(const12.empty())return {};

    uint32_t floatType=0,vec3Type=0;
    for(const auto* op:m.instructions){
        if(opcode(op)==TypeFloat&&length(op)>=3&&op[2]==32)floatType=op[1];
    }
    if(!floatType)return {};
    for(const auto* op:m.instructions){
        if(opcode(op)==TypeVector&&length(op)==4&&op[2]==floatType&&op[3]==3)vec3Type=op[1];
    }
    if(!vec3Type)return {};

    // Scan entry function for dot(-c[12].xyz, normal.xyz).
    bool inMain=false;
    std::unordered_map<uint32_t,uint32_t> lastStore;
    std::unordered_set<uint32_t> c12Ptrs,c12Vals,c12Vec3,negC12;
    const uint32_t* dotOp=nullptr;
    uint32_t normalId=0;
    for(const auto* op:m.instructions){
        const uint32_t oc=opcode(op),len=length(op);
        if(oc==Function&&len>=5){inMain=(op[2]==entry);continue;}
        if(!inMain)continue;
        if(oc==FunctionEnd)break;
        if(oc==Store&&len>=3){lastStore[op[1]]=op[2];continue;}
        if(oc==AccessChain&&len>=5&&const12.count(op[len-1])){c12Ptrs.insert(op[2]);continue;}
        if(oc==Load&&len>=4&&c12Ptrs.count(op[3])){
            c12Vals.insert(op[2]);
            if(op[1]==vec3Type)c12Vec3.insert(op[2]);
            continue;
        }
        if(oc==FunctionCall&&len==5){
            const auto it=lastStore.find(op[4]);
            if(it!=lastStore.end()&&const12.count(it->second)){
                c12Vals.insert(op[2]);
                if(op[1]==vec3Type)c12Vec3.insert(op[2]);
            }
            continue;
        }
        if(oc==VectorShuffle&&len==8&&op[1]==vec3Type&&c12Vals.count(op[3])&&op[5]==0&&op[6]==1&&op[7]==2){
            c12Vec3.insert(op[2]);
            continue;
        }
        if(oc==FNegate&&len==4&&op[1]==vec3Type&&c12Vec3.count(op[3])){
            negC12.insert(op[2]);
            continue;
        }
        if(oc==Dot&&len==5&&op[1]==floatType){
            uint32_t cand=0;
            if(negC12.count(op[3]))cand=op[4];
            else if(negC12.count(op[4]))cand=op[3];
            if(cand){
                if(normalId&&normalId!=cand)return {};
                if(!dotOp){dotOp=op;normalId=cand;}
            }
        }
    }
    if(!dotOp||!normalId)return {};

    uint32_t next=m.code[3];
    const auto* existingPtr=m.find(TypePointer,4,[&](const auto* op){return op[2]==Output&&op[3]==vec3Type;});
    const uint32_t ptrOutVec3=existingPtr?existingPtr[1]:next++;
    const uint32_t outNormal=next++;

    std::vector<uint32_t> code;
    code.reserve(m.words+24);
    code.insert(code.end(),m.code,m.code+5);
    const auto emit=[&](uint32_t op,std::initializer_list<uint32_t> args){
        code.push_back((uint32_t(args.size()+1)<<16)|op);
        code.insert(code.end(),args);
    };
    for(const auto* op:m.instructions){
        if(op==firstType)emit(Decorate,{outNormal,Location,NormalLocation});
        if(op==firstFunction){
            if(!existingPtr)emit(TypePointer,{ptrOutVec3,Output,vec3Type});
            emit(Variable,{ptrOutVec3,outNormal,Output});
        }
        if(op==entryOp){
            const unsigned oldLen=length(op);
            code.push_back(((oldLen+1u)<<16)|EntryPoint);
            code.insert(code.end(),op+1,op+oldLen);
            code.push_back(outNormal);
            continue;
        }
        code.insert(code.end(),op,op+length(op));
        if(op==dotOp)emit(Store,{outNormal,normalId});
    }
    code[3]=next;
    return code;
}

// Preserve the stock material, including texture selection and alpha-test discard.
// The normal capture writes a unit normal and view Z. The light capture writes
// emitted RGB after the source blend factor and view Z divided by its reach.
enum class Capture {Normal,Emission,EmissionAlpha};
inline std::vector<uint32_t> fragment(const actor_spirv::Module& m,Capture capture=Capture::Normal,
                                      float reach=1.f,float threshold=0.f){
    const bool light=capture!=Capture::Normal;
    if(light&&!(reach>0.f&&threshold>0.f))return {};
    using namespace actor_spirv;
    using namespace detail;
    const uint32_t original=m.entry(4);
    if(!original)return {};
    const auto* mainFn=m.find(Function,5,[&](const auto* op){return op[2]==original;});
    if(!mainFn)return {};
    const uint32_t voidType=mainFn[1],functionType=mainFn[4];
    const auto* sig=m.definition(TypeFunction,functionType,3);
    if(!sig||length(sig)!=3||sig[2]!=voidType)return {};
    const uint32_t* firstType=firstTypeOrGlobal(m);
    const uint32_t* firstFunction=m.find(Function,5,[](const auto*){return true;});
    const uint32_t* entryOp=m.find(EntryPoint,4,[](const auto* op){return op[1]==4;});
    const uint32_t* memModel=m.find(MemoryModel,3,[](const auto*){return true;});
    if(!firstType||!firstFunction||!entryOp||!memModel)return {};
    if(!light&&m.find(Variable,4,[&](const auto* op){return op[3]==Input&&m.decorated(op[2],Location,NormalLocation);}))return {};

    // Locate Location 0 Output vec4 variable.
    uint32_t outColor=0,vec4Type=0,floatType=0;
    for(const auto* op:m.instructions){
        if(opcode(op)!=Variable||length(op)<4||op[3]!=Output||!m.decorated(op[2],Location,0))continue;
        const auto* ptr=m.definition(TypePointer,op[1],4);
        const auto* vec=ptr&&ptr[2]==Output?m.definition(TypeVector,ptr[3],4):nullptr;
        const auto* flt=vec&&vec[3]==4?m.definition(TypeFloat,vec[2],3):nullptr;
        if(flt&&flt[2]==32){
            if(outColor)return {};
            outColor=op[2];vec4Type=vec[1];floatType=flt[1];
        }
    }
    if(!outColor||(light&&!m.find(Store,3,[&](const auto* op){return op[1]==outColor;})))return {};

    uint32_t next=m.code[3];
    const auto* existingGlsl=m.find(ExtInstImport,6,isGlslStd450);
    const uint32_t glsl=existingGlsl?existingGlsl[1]:next++;

    const auto* existingVec3=m.find(TypeVector,4,[&](const auto* op){return op[2]==floatType&&op[3]==3;});
    const uint32_t vec3Type=existingVec3?existingVec3[1]:next++;
    const auto* existingPtrInVec3=m.find(TypePointer,4,[&](const auto* op){return op[2]==Input&&op[3]==vec3Type;});
    const uint32_t ptrInVec3=existingPtrInVec3?existingPtrInVec3[1]:next++;
    const uint32_t inNormal=next++;

    uint32_t fragCoord=0;
    for(const auto* op:m.instructions){
        if(opcode(op)==Variable&&length(op)>=4&&op[3]==Input&&m.decorated(op[2],BuiltIn,FragCoord)){
            const auto* ptr=m.definition(TypePointer,op[1],4);
            if(ptr&&ptr[2]==Input&&ptr[3]==vec4Type){fragCoord=op[2];break;}
        }
    }
    const bool newFragCoord=(fragCoord==0);
    const auto* existingPtrInVec4=m.find(TypePointer,4,[&](const auto* op){return op[2]==Input&&op[3]==vec4Type;});
    const uint32_t ptrInVec4=(!newFragCoord||existingPtrInVec4)?(existingPtrInVec4?existingPtrInVec4[1]:0):next++;
    if(newFragCoord)fragCoord=next++;

    const auto* boolean=m.find(TypeBool,2,[](const auto*){return true;});
    const uint32_t boolType=boolean?boolean[1]:next++;
    const uint32_t bitsOne=floatBits(1.f),bitsEpsW=floatBits(1e-6f),bitsEpsN=floatBits(light?threshold:1e-12f);
    const auto findFloatConst=[&](uint32_t bits){
        return m.find(Constant,4,[&](const auto* op){return op[1]==floatType&&op[3]==bits;});
    };
    const auto* existingScale=findFloatConst(floatBits(1.f/reach));
    const auto* existingZero=findFloatConst(0);
    const uint32_t scale=existingScale?existingScale[2]:next++,zero=existingZero?existingZero[2]:next++;
    const auto* existingOne=findFloatConst(bitsOne);
    const auto* existingEpsW=findFloatConst(bitsEpsW);
    const auto* existingEpsN=findFloatConst(bitsEpsN);
    const uint32_t constOne=existingOne?existingOne[2]:next++;
    const uint32_t constEpsW=existingEpsW?existingEpsW[2]:next++;
    const uint32_t constEpsN=existingEpsN?existingEpsN[2]:next++;

    const uint32_t wrapper=next++;
    std::vector<uint32_t> code;
    code.reserve(m.words+96);
    code.insert(code.end(),m.code,m.code+5);
    const auto emit=[&](uint32_t op,std::initializer_list<uint32_t> args){
        code.push_back((uint32_t(args.size()+1)<<16)|op);
        code.insert(code.end(),args);
    };

    for(const auto* op:m.instructions){
        if(op==memModel&&!existingGlsl)
            emit(ExtInstImport,{glsl,0x4c534c47u,0x6474732eu,0x3035342eu,0u});
        if(op==firstType){
            if(!light)emit(Decorate,{inNormal,Location,NormalLocation});
            if(newFragCoord)emit(Decorate,{fragCoord,BuiltIn,FragCoord});
        }
        if(op==firstFunction){
            if(!existingVec3)emit(TypeVector,{vec3Type,floatType,3});
            if(!light&&!existingPtrInVec3)emit(TypePointer,{ptrInVec3,Input,vec3Type});
            if(newFragCoord&&!existingPtrInVec4)emit(TypePointer,{ptrInVec4,Input,vec4Type});
            if(!existingOne)emit(Constant,{floatType,constOne,bitsOne});
            if(!existingEpsW)emit(Constant,{floatType,constEpsW,bitsEpsW});
            if(!existingEpsN)emit(Constant,{floatType,constEpsN,bitsEpsN});
            if(light){
                if(!boolean)emit(TypeBool,{boolType});
                if(!existingScale)emit(Constant,{floatType,scale,floatBits(1.f/reach)});
                if(!existingZero)emit(Constant,{floatType,zero,0});
            }else emit(Variable,{ptrInVec3,inNormal,Input});
            if(newFragCoord)emit(Variable,{ptrInVec4,fragCoord,Input});
        }
        const uint32_t oc=opcode(op),len=length(op);
        if(op==entryOp){
            std::vector<uint32_t> extra;
            if(!light&&!entryPointHasInterface(op,inNormal))extra.push_back(inNormal);
            if(!entryPointHasInterface(op,fragCoord))extra.push_back(fragCoord);
            code.push_back(((len+uint32_t(extra.size()))<<16)|EntryPoint);
            code.push_back(op[1]);
            code.push_back(wrapper);
            code.insert(code.end(),op+3,op+len);
            code.insert(code.end(),extra.begin(),extra.end());
            continue;
        }
        if((oc==ExecutionMode||oc==ExecutionModeId)&&len>=2&&op[1]==original){
            code.push_back(op[0]);
            code.push_back(wrapper);
            code.insert(code.end(),op+2,op+len);
            continue;
        }
        code.insert(code.end(),op,op+len);
    }

    const uint32_t lbl=next++,origCall=next++,nRaw=next++,len2=next++,safeLen2=next++,invLen=next++,
        nUnit=next++,fc=next++,invW=next++,safeW=next++,linZ=next++,nx=next++,ny=next++,nz=next++,outVec=next++;
    emit(Function,{voidType,wrapper,0,functionType});
    emit(Label,{lbl});
    emit(FunctionCall,{voidType,origCall,original});
    if(light){
        const uint32_t rgba=next++;
        emit(Load,{vec4Type,rgba,outColor});
        emit(VectorShuffle,{vec3Type,nRaw,rgba,rgba,0,1,2});
        uint32_t gain=constOne;
        if(capture==Capture::EmissionAlpha){
            constexpr uint32_t FClamp=43;
            const uint32_t alpha=next++;
            gain=next++;
            emit(CompositeExtract,{floatType,alpha,rgba,3});
            emit(ExtInst,{floatType,gain,glsl,FClamp,alpha,zero,constOne});
        }
        emit(VectorTimesScalar,{vec3Type,nUnit,nRaw,gain});
    }else{
        emit(Load,{vec3Type,nRaw,inNormal});
        emit(Dot,{floatType,len2,nRaw,nRaw});
        emit(ExtInst,{floatType,safeLen2,glsl,GlslFMax,len2,constEpsN});
        emit(ExtInst,{floatType,invLen,glsl,GlslInverseSqrt,safeLen2});
        emit(VectorTimesScalar,{vec3Type,nUnit,nRaw,invLen});
    }
    emit(Load,{vec4Type,fc,fragCoord});
    emit(CompositeExtract,{floatType,invW,fc,3});
    emit(ExtInst,{floatType,safeW,glsl,GlslFMax,invW,constEpsW});
    emit(FDiv,{floatType,linZ,light?scale:constOne,safeW});
    emit(CompositeExtract,{floatType,nx,nUnit,0});
    emit(CompositeExtract,{floatType,ny,nUnit,1});
    emit(CompositeExtract,{floatType,nz,nUnit,2});
    if(light){
        // A transparent texel or a distant effect cannot erase a previous emitter.
        constexpr uint32_t FOrdLessThan=184,FOrdGreaterThanEqual=190,LogicalAnd=167;
        const uint32_t xy=next++,peak=next++,close=next++,bright=next++,keep=next++,skip=next++,write=next++;
        emit(ExtInst,{floatType,xy,glsl,GlslFMax,nx,ny});
        emit(ExtInst,{floatType,peak,glsl,GlslFMax,xy,nz});
        emit(FOrdLessThan,{boolType,close,linZ,constOne});
        emit(FOrdGreaterThanEqual,{boolType,bright,peak,constEpsN});
        emit(LogicalAnd,{boolType,keep,close,bright});
        emit(SelectionMerge,{write,0});
        emit(BranchConditional,{keep,write,skip});
        emit(Label,{skip});
        emit(Kill,{});
        emit(Label,{write});
    }
    emit(CompositeConstruct,{vec4Type,outVec,nx,ny,nz,linZ});
    emit(Store,{outColor,outVec});
    emit(Return,{});
    emit(FunctionEnd,{});
    code[3]=next;
    return code;
}
}
