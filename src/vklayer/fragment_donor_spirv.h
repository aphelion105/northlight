#pragma once

#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// Link a single GLSL function and its transitive dependencies into a stock
// fragment module. Keep its SPIR-V version, entry point and declared ABI.
// Unknown instructions or signatures leave the caller's shader unchanged.
namespace nlvk::fragment_donor_spirv {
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
    case 23:case 24:case 25:case 27:case 29:if(len<3)return false;result=1;ids[2]=1;return true;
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
    case 87:case 88: // OpImageSampleImplicitLod / ExplicitLod. The image operand mask is literal.
        if(len<5||len==6)return false;
        if(len>5&&!((w[5]==2&&len==7)||(w[5]==4&&len==8)))return false;
        ids[1]=ids[3]=ids[4]=1;result=2;from(6);return true;
    case 246: // OpLoopMerge. These shaders emit no loop-control operands.
        if(len!=4)return false;
        ids[1]=ids[2]=1;return true;
    case 245:if(len<5)return false;ids[1]=1;result=2;from(3);return true;   // OpPhi
    case 247:if(len<3)return false;ids[1]=1;return true;                     // OpSelectionMerge
    case 249:case 254:if(len<2)return false;ids[1]=1;return true;           // OpBranch, OpReturnValue
    case 250:if(len<4)return false;ids[1]=ids[2]=ids[3]=1;return true;       // OpBranchConditional
    case 253:case 56:return true;                                            // OpReturn, OpFunctionEnd
    case OpFunctionCall:case OpAccessChain:case OpInBoundsAccessChain:case OpCompositeConstruct:
    case 83:case 100:case 103:case 106:case 144:case 145:case 148:case 170:case 171:case 173:
    case 176:case 177:case 178:case 183:case 194:case 196:case 199:case 207:case 208:case 210:case 211:
    case 109:case 110:case 111:case 112:case 124:case 127:case 128:case 129:case 130:case 131:case 132:case 133:
    case 136:case 141:case 142:case 154:case 155:case 166:case 167:case 168:case 169:case 180:case 182:
    case 184:case 186:case 188:case 190:
        if(len<4)return false;ids[1]=1;result=2;from(3);return true;
    default:return false;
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

using Words=std::vector<uint32_t>;
inline Words inst(uint32_t op,std::initializer_list<uint32_t> a){
    Words v{(uint32_t(a.size()+1)<<16)|op};
    v.insert(v.end(),a);
    return v;
}

struct Patch {
    const uint32_t* code;
    const std::vector<Inst>& stock;
    std::map<uint32_t,const Inst*> def;
    uint32_t next,entryFunction=0,outVar=0,vec4=0,floatType=0,callee=0;
    size_t firstFunction=SIZE_MAX;
    Words globals,entryInterface;
    std::map<Words,uint32_t> known;
    std::map<size_t,Words> patched,before,after;

    Patch(const uint32_t* c,const std::vector<Inst>& s):code(c),stock(s),next(c[3]){}
    static bool unifiable(uint32_t op){
        return (op>=19&&op<=38&&op!=TypeArray&&op!=TypeRuntimeArray&&op!=TypeStruct)||
               (op>=41&&op<=44)||op==46;
    }
    static Words keyOf(Words w,uint32_t result){w[result]=0;return w;}
    uint32_t intern(Words w,uint32_t result,bool aggregate=false){
        if(!aggregate){const auto f=known.find(keyOf(w,result));if(f!=known.end())return f->second;}
        const uint32_t id=next++;
        w[result]=id;
        if(!aggregate)known.emplace(keyOf(w,result),id);
        globals.insert(globals.end(),w.begin(),w.end());
        return id;
    }
};

template<class Edit>
bool link(const uint32_t* code,size_t words,const uint32_t* donor,size_t donorWords,
          const char* signature,std::vector<uint32_t>& out,Edit&& edit){
    out.clear();
    std::vector<Inst> s,d;
    if(!code||!donor||!parse(code,words,s)||!parse(donor,donorWords,d)||code[1]<donor[1]||
       code[3]==0||code[3]>=0x3ffff0)return false;
    Patch patch(code,s);
    auto& def=patch.def;
    auto& firstFunction=patch.firstFunction;
    auto& next=patch.next;
    auto& entryInterface=patch.entryInterface;
    auto& globals=patch.globals;
    // ---- The stock module: one fragment entry point and exactly one Location 0 vec4 output.
    const Inst* entry=nullptr;
    size_t entries=0;
    for(const auto& i:s)if(i.op==OpEntryPoint){++entries;entry=&i;}
    if(entries!=1||entry->len<5||code[entry->at+1]!=Fragment)return false;
    patch.entryFunction=code[entry->at+2];
    size_t firstMemoryModel=SIZE_MAX,firstGlobal=SIZE_MAX;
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

    patch.outVar=outVar;
    patch.vec4=vec4;
    patch.floatType=floatType;
    // ---- Type interning: SPIR-V forbids duplicate non-aggregate types, so every type or constant
    // we add, or import from the donor, reuses a structurally equal stock one.
    for(const auto& kv:def){
        const auto& i=*kv.second;
        if(!Patch::unifiable(i.op))continue;
        patch.known.emplace(Patch::keyOf(Words(code+i.at,code+i.at+i.len),(i.op>=19&&i.op<=38)?1:2),kv.first);
    }

    // A material function may introduce fine derivatives and texture queries.
    // These capabilities have no additional Vulkan device feature requirement.
    Words capabilities;
    for(const auto& i:d)if(i.op==17&&i.len==2){
        const auto cap=donor[i.at+1];
        if(cap==1)continue;
        if(cap!=50&&cap!=51)return false;
        bool present=false;
        for(const auto& j:s)if(j.op==17&&j.len==2&&code[j.at+1]==cap)present=true;
        if(!present){capabilities.push_back((2u<<16)|17u);capabilities.push_back(cap);}
    }
    // Import only the reachable functions, constants, types and descriptors.
    std::map<uint32_t,const Inst*> dDef;
    std::map<uint32_t,std::pair<size_t,size_t>> dFunctions;
    size_t dFirstFunction=SIZE_MAX;
    uint32_t root=0;
    for(size_t n=0;n<d.size();++n){
        const auto& i=d[n];
        if(code[1]>=Spirv14&&i.op==OpDecorate&&i.len>=3&&donor[i.at+2]==DecorationBufferBlock)return false;
        if(i.op==OpName&&i.len>2&&sameName(donor+i.at,i.len,2,signature))root=donor[i.at+1];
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
    if(!root||!dFunctions.count(root))return false;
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
    std::vector<uint32_t> pending{root};
    usedFunctions.insert(root);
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
            const bool aggregate=!Patch::unifiable(i.op);
            const uint32_t id=patch.intern(w,resultWord,aggregate);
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


    patch.callee=remap.at(root);
    if(!edit(patch)||next>=0x3ffff0)return false;
    auto& before=patch.before;
    auto& after=patch.after;
    auto& patched=patch.patched;
    // ---- Stitch the new module.
    out.assign(code,code+5);
    out[3]=next;
    const auto append=[&](const Words& v){out.insert(out.end(),v.begin(),v.end());};
    append(capabilities);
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

} // namespace nlvk::fragment_donor_spirv
