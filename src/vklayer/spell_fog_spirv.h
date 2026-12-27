#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// Folds Native's nlFogSpell into a stock translucent fragment shader.
//
// The stock module keeps its textures, combiners and alpha test. Its Location 0
// colour output becomes a Private shadow, and before every return of the entry
// function the shadow's rgb goes through nlFogSpell with the draw's blend mode and
// the result is stored to the real output. nlFogSpell and everything it calls come
// from SpellFogDonor (built from the shared SpellFog.glsl by build_vulkan_layer.py),
// so the fog math is never written a second time here. Any construct the rewriter
// does not know makes it return false, and the caller keeps the stock module.
namespace nlvk {
namespace spell_fog_spirv {
enum : uint32_t {OpName=5,OpExtInst=12,OpExtInstImport=11,OpMemoryModel=14,OpEntryPoint=15,OpFunction=54,
                 OpFunctionEnd=56,OpFunctionCall=57,OpVariable=59,OpLoad=61,OpStore=62,OpAccessChain=65,
                 OpInBoundsAccessChain=66,OpDecorate=71,OpMemberDecorate=72,OpVectorShuffle=79,
                 OpCompositeConstruct=80,OpCompositeExtract=81,OpLabel=248,OpReturn=253,
                 Fragment=4,Input=1,Uniform=2,Output=3,Private=6,FunctionClass=7,StorageBuffer=12,
                 DecorationBufferBlock=3,DecorationBuiltIn=11,DecorationLocation=30,FragCoord=15,
                 TypeFloat=22,TypeVector=23,TypeArray=28,TypeRuntimeArray=29,TypeStruct=30,TypePointer=32,
                 Constant=43};
constexpr uint32_t Spirv14=0x00010400;

struct Inst {size_t at;uint32_t op,len;};

inline bool parse(const uint32_t* code,size_t words,std::vector<Inst>& out){
    if(words<5||code[0]!=0x07230203u)return false;
    for(size_t at=5;at<words;){
        const uint32_t len=code[at]>>16;
        if(!len||at+len>words)return false;
        out.push_back({at,code[at]&0xffffu,len});
        at+=len;
    }
    return true;
}

// Which words of an instruction are ids, and which word defines its result.
// False for an opcode the rewriter has no rule for.
inline bool describe(const uint32_t* w,uint32_t op,uint32_t len,std::vector<uint8_t>& ids,int& result){
    ids.assign(len,0);result=-1;
    const auto from=[&](uint32_t first){for(uint32_t i=first;i<len;++i)ids[i]=1;};
    switch(op){
    case 19:case 20:case 21:case 22:result=1;return len>=2;                  // void, bool, int, float
    case 23:case 24:case 29:if(len<3)return false;result=1;ids[2]=1;return true;
    case 28:if(len<4)return false;result=1;ids[2]=ids[3]=1;return true;
    case 30:case 33:if(len<2)return false;result=1;from(2);return true;
    case 32:if(len<4)return false;result=1;ids[3]=1;return true;
    case 41:case 42:case 43:case 46:if(len<3)return false;ids[1]=1;result=2;return true;
    case 44:if(len<3)return false;ids[1]=1;result=2;from(3);return true;
    case OpVariable:if(len<4)return false;ids[1]=1;result=2;if(len>4)ids[4]=1;return true;
    case OpFunction:if(len<5)return false;ids[1]=1;result=2;ids[4]=1;return true;
    case 55:if(len<3)return false;ids[1]=1;result=2;return true;             // OpFunctionParameter
    case OpLabel:if(len<2)return false;result=1;return true;
    case OpLoad:if(len<4)return false;ids[1]=ids[3]=1;result=2;return true;
    case OpStore:if(len<3)return false;ids[1]=ids[2]=1;return true;
    case OpCompositeExtract:if(len<5)return false;ids[1]=ids[3]=1;result=2;return true;
    case OpVectorShuffle:if(len<6)return false;ids[1]=ids[3]=ids[4]=1;result=2;return true;
    case OpExtInst:if(len<5)return false;ids[1]=ids[3]=1;result=2;from(5);return true;
    case 245:if(len<5)return false;ids[1]=1;result=2;from(3);return true;   // OpPhi
    case 247:if(len<3)return false;ids[1]=1;return true;                     // OpSelectionMerge
    case 249:case 254:if(len<2)return false;ids[1]=1;return true;           // OpBranch, OpReturnValue
    case 250:if(len<4)return false;ids[1]=ids[2]=ids[3]=1;return true;       // OpBranchConditional
    case 253:case 56:return true;                                            // OpReturn, OpFunctionEnd
    case OpFunctionCall:case OpAccessChain:case OpInBoundsAccessChain:case OpCompositeConstruct:
    case 109:case 110:case 111:case 112:case 124:case 127:case 128:case 129:case 130:case 131:case 132:case 133:
    case 136:case 141:case 142:case 154:case 155:case 166:case 167:case 168:case 169:case 180:case 182:
    case 184:case 186:case 188:case 190:
        if(len<4)return false;ids[1]=1;result=2;from(3);return true;
    default:(void)w;return false;
    }
}

inline bool isGlobalDefinition(uint32_t op){return (op>=19&&op<=38)||(op>=41&&op<=52)||op==OpVariable;}
inline bool sameName(const uint32_t* w,uint32_t len,uint32_t first,const char* name){
    const size_t bytes=size_t(len-first)*4,n=std::strlen(name);
    return n<bytes&&std::memcmp(w+first,name,n+1)==0;
}
// True when the module's first entry point is a fragment shader. The layer keeps the words of such modules only.
inline bool fragmentModule(const uint32_t* code,size_t words){
    if(words<5||code[0]!=0x07230203u)return false;
    for(size_t at=5;at<words;){
        const uint32_t len=code[at]>>16;
        if(!len||at+len>words)return false;
        if((code[at]&0xffffu)==OpEntryPoint)return len>=5&&code[at+1]==Fragment;
        at+=len;
    }
    return false;
}
}

// code/words: the stock fragment module. donor/donorWords: SpellFogDonor. blend: 2..5.
inline bool foldSpellFog(const uint32_t* code,size_t words,const uint32_t* donor,size_t donorWords,unsigned blend,
                         std::vector<uint32_t>& out){
    using namespace spell_fog_spirv;
    using Words=std::vector<uint32_t>;
    out.clear();
    std::vector<Inst> s,d;
    if(blend<2||blend>5||!parse(code,words,s)||!parse(donor,donorWords,d)||code[1]<donor[1])return false;
    const auto inst=[](uint32_t op,std::initializer_list<uint32_t> a){
        Words v{(uint32_t(a.size()+1)<<16)|op};v.insert(v.end(),a);return v;};

    // ---- The stock module: one fragment entry point and exactly one Location 0 vec4 output.
    const Inst* entry=nullptr;
    size_t entries=0;
    for(const auto& i:s)if(i.op==OpEntryPoint){++entries;entry=&i;}
    if(entries!=1||entry->len<5||code[entry->at+1]!=Fragment)return false;
    const uint32_t entryFunction=code[entry->at+2];
    std::map<uint32_t,const Inst*> def;
    size_t firstMemoryModel=SIZE_MAX,firstGlobal=SIZE_MAX,firstFunction=SIZE_MAX;
    for(size_t n=0;n<s.size()&&firstFunction==SIZE_MAX;++n){
        const auto& i=s[n];
        if(i.op==OpMemoryModel&&firstMemoryModel==SIZE_MAX)firstMemoryModel=n;
        if(i.op==OpFunction){firstFunction=n;break;}
        if(isGlobalDefinition(i.op)){
            if(firstGlobal==SIZE_MAX)firstGlobal=n;
            const uint32_t r=(i.op>=19&&i.op<=38)?1:2;
            if(i.len>r)def[code[i.at+r]]=&i;
        }
    }
    if(firstMemoryModel==SIZE_MAX||firstFunction==SIZE_MAX)return false;
    if(firstGlobal==SIZE_MAX)firstGlobal=firstFunction;
    std::set<uint32_t> fragCoords;
    uint32_t outVar=0;
    for(const auto& i:s){
        if(i.op!=OpDecorate||i.len<4)continue;
        const uint32_t target=code[i.at+1],decoration=code[i.at+2];
        if(decoration==DecorationBuiltIn&&i.len>=4&&code[i.at+3]==FragCoord)fragCoords.insert(target);
        if(decoration!=DecorationLocation||i.len<4||code[i.at+3]!=0)continue;
        const auto v=def.find(target);
        if(v==def.end()||v->second->op!=OpVariable||code[v->second->at+3]!=Output)continue;
        if(outVar)return false;
        outVar=target;
    }
    if(!outVar)return false;
    const auto* outDef=def[outVar];
    const auto outPtr=def.find(code[outDef->at+1]);
    if(outPtr==def.end()||outPtr->second->op!=TypePointer)return false;
    const uint32_t vec4=code[outPtr->second->at+3];
    const auto vecDef=def.find(vec4);
    if(vecDef==def.end()||vecDef->second->op!=TypeVector||code[vecDef->second->at+3]!=4)return false;
    const uint32_t floatType=code[vecDef->second->at+2];
    const auto floatDef=def.find(floatType);
    if(floatDef==def.end()||floatDef->second->op!=TypeFloat||code[floatDef->second->at+2]!=32)return false;

    // ---- Type interning: SPIR-V forbids duplicate non-aggregate types, so every type or constant
    // we add, or import from the donor, reuses a structurally equal stock one.
    uint32_t next=code[3];
    Words globals;
    std::map<Words,uint32_t> known;
    const auto unifiable=[](uint32_t op){return (op>=19&&op<=38&&op!=TypeArray&&op!=TypeRuntimeArray&&op!=TypeStruct)||
                                              (op>=41&&op<=44)||op==46;};
    const auto keyOf=[](Words w,uint32_t result){w[result]=0;return w;};
    for(const auto& kv:def){
        const auto& i=*kv.second;
        if(!unifiable(i.op))continue;
        known.emplace(keyOf(Words(code+i.at,code+i.at+i.len),(i.op>=19&&i.op<=38)?1:2),kv.first);
    }
    const auto intern=[&](Words w,uint32_t result,bool aggregate=false){
        if(!aggregate){const auto f=known.find(keyOf(w,result));if(f!=known.end())return f->second;}
        const uint32_t id=next++;
        w[result]=id;
        if(!aggregate)known.emplace(keyOf(w,result),id);
        globals.insert(globals.end(),w.begin(),w.end());
        return id;
    };
    const uint32_t vec3=intern(inst(TypeVector,{0,floatType,3}),1);
    const uint32_t privateVec4=intern(inst(TypePointer,{0,Private,vec4}),1);
    const uint32_t functionVec3=intern(inst(TypePointer,{0,FunctionClass,vec3}),1);
    const uint32_t functionFloat=intern(inst(TypePointer,{0,FunctionClass,floatType}),1);
    const float blendValue=float(blend);
    uint32_t blendBits;
    std::memcpy(&blendBits,&blendValue,4);
    const uint32_t blendConstant=intern(inst(Constant,{floatType,0,blendBits}),2);
    const uint32_t shadow=next++;
    {const auto v=inst(OpVariable,{privateVec4,shadow,Private});globals.insert(globals.end(),v.begin(),v.end());}
    // Before SPIR-V 1.4 the interface lists only Input and Output variables.
    Words entryInterface;
    if(code[1]>=Spirv14)entryInterface.push_back(shadow);

    // ---- Import nlFogSpell and everything it reaches from the donor.
    std::map<uint32_t,const Inst*> dDef;
    std::map<uint32_t,std::pair<size_t,size_t>> dFunctions;
    size_t dFirstFunction=SIZE_MAX;
    uint32_t fogSpell=0;
    for(size_t n=0;n<d.size();++n){
        const auto& i=d[n];
        if(code[1]>=Spirv14&&i.op==OpDecorate&&i.len>=3&&donor[i.at+2]==DecorationBufferBlock)return false;
        if(i.op==OpName&&i.len>2&&sameName(donor+i.at,i.len,2,"nlFogSpell(vf3;f1;"))fogSpell=donor[i.at+1];
        if(i.op==OpFunction){
            if(dFirstFunction==SIZE_MAX)dFirstFunction=n;
            size_t end=n;
            while(end<d.size()&&d[end].op!=OpFunctionEnd)++end;
            if(end==d.size())return false;
            dFunctions[donor[i.at+2]]={n,end};
            n=end;
        }else if(dFirstFunction==SIZE_MAX&&isGlobalDefinition(i.op)){
            const uint32_t r=(i.op>=19&&i.op<=38)?1:2;
            if(i.len>r)dDef[donor[i.at+r]]=&i;
        }
    }
    if(!fogSpell||!dFunctions.count(fogSpell))return false;
    std::set<uint32_t> usedFunctions,usedGlobals;
    uint32_t donorGlsl=0;
    // Operand rules of one donor instruction; false for an opcode the rewriter does not know.
    struct Operands {std::vector<uint8_t> ids;int result;};
    const auto operands=[&](const Inst& i,Operands& o){return describe(donor+i.at,i.op,i.len,o.ids,o.result);};
    for(const auto& i:d)if(i.op==OpExtInstImport&&i.len>2&&sameName(donor+i.at,i.len,2,"GLSL.std.450"))donorGlsl=donor[i.at+1];
    const std::function<bool(uint32_t)> reach=[&](uint32_t id)->bool{
        if(!usedGlobals.insert(id).second)return true;
        const auto g=dDef.find(id);
        Operands o;
        if(g==dDef.end()||!operands(*g->second,o))return false;
        for(uint32_t w=1;w<g->second->len;++w){
            const uint32_t operand=donor[g->second->at+w];
            if(o.ids[w]&&int(w)!=o.result&&dDef.count(operand)&&!reach(operand))return false;
        }
        return true;
    };
    std::vector<uint32_t> pending{fogSpell};
    usedFunctions.insert(fogSpell);
    while(!pending.empty()){
        const auto range=dFunctions[pending.back()];pending.pop_back();
        for(size_t n=range.first;n<=range.second;++n){
            const auto& i=d[n];
            Operands o;
            if(!operands(i,o))return false;
            for(uint32_t w=1;w<i.len;++w){
                if(!o.ids[w]||int(w)==o.result)continue;
                const uint32_t id=donor[i.at+w];
                if(i.op==OpFunctionCall&&w==3){
                    if(!dFunctions.count(id))return false;
                    if(usedFunctions.insert(id).second)pending.push_back(id);
                }else if(dDef.count(id)){if(!reach(id))return false;}
                else if(i.op==OpExtInst&&w==3&&id!=donorGlsl)return false;
            }
        }
    }
    std::map<uint32_t,uint32_t> remap;
    Words imports;
    if(donorGlsl){
        uint32_t glsl=0;
        for(const auto& i:s)if(i.op==OpExtInstImport&&i.len>2&&sameName(code+i.at,i.len,2,"GLSL.std.450"))glsl=code[i.at+1];
        if(!glsl){
            glsl=next++;
            for(const auto& i:d)if(i.op==OpExtInstImport&&donor[i.at+1]==donorGlsl){
                imports.assign(donor+i.at,donor+i.at+i.len);imports[1]=glsl;
            }
        }
        remap[donorGlsl]=glsl;
    }
    std::set<uint32_t> fresh;
    Words decorations;
    for(size_t n=0;n<dFirstFunction;++n){
        const auto& i=d[n];
        if(!isGlobalDefinition(i.op))continue;
        const uint32_t resultWord=(i.op>=19&&i.op<=38)?1:2;
        const uint32_t donorId=donor[i.at+resultWord];
        if(!usedGlobals.count(donorId))continue;
        Words w(donor+i.at,donor+i.at+i.len);
        Operands o;
        if(!operands(i,o))return false;
        for(uint32_t k=1;k<i.len;++k)if(o.ids[k]&&int(k)!=o.result){
            const auto m=remap.find(w[k]);
            if(m==remap.end())return false;
            w[k]=m->second;
        }
        if(i.op==OpVariable){
            bool builtinFragCoord=false;
            for(const auto& dec:d)if(dec.op==OpDecorate&&dec.len>=4&&donor[dec.at+1]==donorId&&donor[dec.at+2]==DecorationBuiltIn&&donor[dec.at+3]==FragCoord)builtinFragCoord=true;
            if(w[3]==Input&&builtinFragCoord){
                for(const auto& kv:def)
                    if(kv.second->op==OpVariable&&code[kv.second->at+3]==Input&&code[kv.second->at+1]==w[1]&&fragCoords.count(kv.first)){
                        remap[donorId]=kv.first;break;
                    }
                if(remap.count(donorId))continue;
            }
            const uint32_t id=next++;
            w[2]=id;
            remap[donorId]=id;fresh.insert(donorId);
            globals.insert(globals.end(),w.begin(),w.end());
            if(w[3]==Input||w[3]==Output||code[1]>=Spirv14)entryInterface.push_back(id);
        }else{
            const uint32_t before=next;
            const bool aggregate=!unifiable(i.op);
            const uint32_t id=intern(w,resultWord,aggregate);
            remap[donorId]=id;
            if(next!=before)fresh.insert(donorId);
        }
    }
    for(const auto& i:d){
        if((i.op!=OpDecorate&&i.op!=OpMemberDecorate)||i.len<3||!fresh.count(donor[i.at+1]))continue;
        decorations.insert(decorations.end(),donor+i.at,donor+i.at+i.len);
        decorations[decorations.size()-i.len+1]=remap[donor[i.at+1]];
    }
    Words functions;
    for(const auto& kv:dFunctions){
        if(!usedFunctions.count(kv.first))continue;
        for(size_t n=kv.second.first;n<=kv.second.second;++n){
            Operands o;
            operands(d[n],o);
            if(o.result>=0)remap[donor[d[n].at+o.result]]=next++;
        }
    }
    for(const auto& kv:dFunctions){
        if(!usedFunctions.count(kv.first))continue;
        for(size_t n=kv.second.first;n<=kv.second.second;++n){
            Words w(donor+d[n].at,donor+d[n].at+d[n].len);
            Operands o;
            operands(d[n],o);
            for(uint32_t k=1;k<w.size();++k)if(o.ids[k]||int(k)==o.result){
                const auto m=remap.find(w[k]);
                if(m==remap.end())return false;
                w[k]=m->second;
            }
            functions.insert(functions.end(),w.begin(),w.end());
        }
    }

    // ---- The stock entry function: redirect its output to the shadow and fold before each return.
    std::map<size_t,Words> patched,before,after;
    std::set<uint32_t> redirected{outVar};
    bool inEntry=false,labelSeen=false;
    size_t returns=0;
    const uint32_t pointerRgb=next++,pointerBlend=next++;
    for(size_t n=firstFunction;n<s.size();++n){
        const auto& i=s[n];
        const uint32_t* w=code+i.at;
        if(i.op==OpFunction)inEntry=w[2]==entryFunction,labelSeen=false;
        if(i.op==OpFunction||i.op==OpFunctionEnd)continue;
        if(inEntry&&i.op==OpLabel&&!labelSeen){
            labelSeen=true;
            const auto a=inst(OpVariable,{functionVec3,pointerRgb,FunctionClass}),b=inst(OpVariable,{functionFloat,pointerBlend,FunctionClass});
            after[n].insert(after[n].end(),a.begin(),a.end());
            after[n].insert(after[n].end(),b.begin(),b.end());
        }
        if(i.op==OpLabel||i.op==OpReturn){
            if(i.op==OpReturn&&inEntry){
                ++returns;
                Words& f=before[n];
                const uint32_t v=next++,rgb=next++,res=next++,r0=next++,r1=next++,r2=next++,a=next++,colour=next++;
                for(const auto& part:{inst(OpLoad,{vec4,v,shadow}),inst(OpVectorShuffle,{vec3,rgb,v,v,0,1,2}),
                                      inst(OpStore,{pointerRgb,rgb}),inst(OpStore,{pointerBlend,blendConstant}),
                                      inst(OpFunctionCall,{vec3,res,remap[fogSpell],pointerRgb,pointerBlend}),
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
            copy[1]=intern(inst(TypePointer,{0,Private,code[type->second->at+3]}),1);
            if(w[3]==outVar)copy[3]=shadow;
            redirected.insert(w[2]);changed=true;
        }else for(uint32_t k=1;k<i.len;++k)if(redirected.count(w[k]))return false;
        if(changed)patched[n]=copy;
    }
    if(!returns)return false;

    // ---- Stitch the new module.
    out.assign(code,code+5);
    out[3]=next;
    const auto append=[&](const Words& v){out.insert(out.end(),v.begin(),v.end());};
    for(size_t n=0;n<s.size();++n){
        const auto& i=s[n];
        if(n==firstMemoryModel)append(imports);
        if(n==firstGlobal)append(decorations);
        if(n==firstFunction)append(globals);
        if(before.count(n))append(before[n]);
        if(i.op==OpEntryPoint){
            const size_t start=out.size();
            out.insert(out.end(),code+i.at,code+i.at+i.len);
            out.insert(out.end(),entryInterface.begin(),entryInterface.end());
            out[start]=(uint32_t(i.len+entryInterface.size())<<16)|OpEntryPoint;
        }else if(patched.count(n))append(patched[n]);
        else out.insert(out.end(),code+i.at,code+i.at+i.len);
        if(after.count(n))append(after[n]);
    }
    append(functions);
    return true;
}

// Keep the stock version. SPIR-V 1.4 removed BufferBlock, while older
// clients can require SPIR-V 1.0 and cannot import the StorageBuffer donor.
template<size_t LegacyWords,size_t ModernWords>
inline bool foldSpellFogForVersion(const uint32_t* code,size_t words,const uint32_t (&legacy)[LegacyWords],
                                   const uint32_t (&modern)[ModernWords],unsigned blend,std::vector<uint32_t>& out){
    if(!code||words<5){out.clear();return false;}
    if(code[1]>=spell_fog_spirv::Spirv14)return foldSpellFog(code,words,modern,ModernWords,blend,out);
    return foldSpellFog(code,words,legacy,LegacyWords,blend,out);
}
}
