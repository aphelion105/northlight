#pragma once
#include "model_normal_spirv.h"
#include <array>

namespace nlvk::hdr_vertex_spirv {
enum class Family {None,Model,SelfLit,Wmo};

// The first replay records ownership in its private alpha channel. Set it
// only after the native entry point's colour computation and discard tests.
// A later unmodified material clears the tag through its blend state, so
// the second replay can skip that material even when both depths compare equal.
inline std::vector<uint32_t> taggedFragment(const actor_spirv::Module& m){
    using namespace actor_spirv;
    using namespace model_normal_spirv::detail;
    constexpr uint32_t CompositeInsert=82;
    const auto entry=m.entry(4);
    if(!entry)return {};
    const auto* colour=m.find(Variable,4,[&](const auto* op){
        return op[3]==Output&&m.decorated(op[2],Location,0);
    });
    const auto* entryOp=m.find(EntryPoint,4,[](const auto*){return true;});
    if(!colour||!entryOp||!entryPointHasInterface(entryOp,colour[2]))return {};
    const auto* ptr=m.definition(TypePointer,colour[1],4);
    const auto* rgba=ptr?m.definition(TypeVector,ptr[3],4):nullptr;
    const auto* scalar=rgba?m.definition(TypeFloat,rgba[2],3):nullptr;
    if(!scalar||scalar[2]!=32||rgba[3]!=4)return {};
    const auto* constant=m.find(Constant,4,[&](const auto* op){return op[1]==scalar[1]&&op[3]==floatBits(1.f);});
    auto next=m.code[3];
    const uint32_t one=constant?constant[2]:next++;
    std::vector<uint32_t> out(m.code,m.code+5);
    bool main=false,functions=false,written=false;
    for(const auto* op:m.instructions){
        if(opcode(op)==Function){
            if(length(op)!=5)return {};
            if(!functions&&!constant)out.insert(out.end(),{(4u<<16)|Constant,scalar[1],one,floatBits(1.f)});
            functions=true;
            main=op[2]==entry;
        }else if(opcode(op)==FunctionEnd)main=false;
        if(main&&opcode(op)==Return){
            if(next>=0x3ffff0)return {};
            const auto rgb=next++,tagged=next++;
            out.insert(out.end(),{(4u<<16)|Load,rgba[1],rgb,colour[2],
                                  (6u<<16)|CompositeInsert,rgba[1],tagged,one,rgb,3u,
                                  (3u<<16)|Store,colour[2],tagged});
            written=true;
        }
        out.insert(out.end(),op,op+length(op));
    }
    if(!written)return {};
    out[3]=next;
    return out;
}

// The stock translator saturates both the light sum and its tinted export.
// Recover the lost positive term at COLOR0 only. Original temporaries (also
// used for fog, coordinates, alpha tests and position) stay byte-identical.
// Only private depth-equal pipelines use the resulting shader.
inline std::vector<uint32_t> vertex(const actor_spirv::Module& m,Family family){
    using namespace actor_spirv;
    using namespace model_normal_spirv::detail;
    enum : uint32_t {FAdd=129,FSub=131,FMul=133,FClamp=43};
    const uint32_t entry=m.entry(0);
    if(!entry||family==Family::None||m.code[3]>0x3fffc0)return {};
    const auto& ops=m.instructions;
    const auto* function=m.find(Function,5,[](const auto*){return true;});
    const auto* glsl=m.find(ExtInstImport,6,isGlslStd450);
    const auto* f=m.find(TypeFloat,3,[](const auto* op){return op[2]==32;});
    if(!function||!glsl||!f)return {};
    const auto vectorType=[&](uint32_t width){
        const auto* v=m.find(TypeVector,4,[&](const auto* op){return op[2]==f[1]&&op[3]==width;});
        return v?v[1]:0u;
    };
    const uint32_t rgb=vectorType(3),rgba=vectorType(4);
    const auto* color=m.find(Variable,4,[&](const auto* op){return op[3]==Output&&m.decorated(op[2],Location,0);});
    if(!color||!rgb||!rgba||!m.find(TypePointer,4,[&](const auto* op){
        return op[1]==color[1]&&op[2]==Output&&op[3]==rgba;
    }))return {};
    const auto constant=[&](uint32_t id,uint32_t bits,bool integer){
        return m.find(Constant,4,[&](const auto* op){
            if(length(op)!=4||op[2]!=id||op[3]!=bits)return false;
            if(!integer)return op[1]==f[1];
            const auto* type=m.definition(TypeInt,op[1],4);
            return type&&type[2]==32;
        })!=nullptr;
    };
    const auto at=[&](size_t i,uint32_t type,unsigned words){
        return i<ops.size()&&opcode(ops[i])==type&&length(ops[i])==words;
    };
    size_t start=0,output=0;
    std::array<size_t,2> clamps{};
    unsigned count=0,blocks=0;
    for(size_t i=0;i<ops.size();++i){
        const auto* op=ops[i];
        if(at(i,Function,5)&&op[2]==entry){start=i;continue;}
        if(!start)continue;
        if(opcode(op)==FunctionEnd)break;
        if(opcode(op)==Label)++blocks;
        if(at(i,Store,3)&&op[1]==color[2]){
            if(output||!at(i-1,Load,4)||ops[i-1][1]!=rgba||ops[i-1][2]!=op[2])return {};
            output=i;
        }
        if(!at(i,ExtInst,8)||op[3]!=glsl[1]||op[4]!=FClamp||(op[1]!=rgb&&op[1]!=rgba))continue;
        if(count==2||i<start+4||!at(i-3,FAdd,5)||ops[i-3][1]!=op[1]||ops[i-3][2]!=op[5])return {};
        const unsigned width=op[1]==rgb?3:4;
        for(unsigned j=0;j<2;++j){
            const auto* bound=ops[i-2+j];
            if(!at(i-2+j,CompositeConstruct,3+width)||bound[1]!=op[1]||bound[2]!=op[6+j]||
               !constant(bound[3],j?floatBits(1.f):0,false))return {};
            for(unsigned k=1;k<width;++k)if(bound[3+k]!=bound[3])return {};
        }
        clamps[count++]=i;
    }
    const bool self=family==Family::SelfLit,wmo=family==Family::Wmo;
    if(blocks!=1||count!=(self?1u:2u))return {};
    const size_t a=clamps[0],b=clamps[count-1];
    if(a<start+12||output<=b+1||ops[b][1]!=(wmo?rgb:rgba))return {};
    const auto* exportId=ops[output-1];
    // Stock Store/Call pairs pass a single signed 32-bit row number by pointer.
    const size_t emission=b-(wmo?5:4);
    const auto row=[&](size_t call,unsigned index){
        return at(call,FunctionCall,5)&&ops[call][1]==rgba&&ops[call][3]==ops[emission][3]&&
            at(call-1,Store,3)&&ops[call-1][1]==ops[call][4]&&constant(ops[call-1][2],index,true);
    };
    if(!at(emission,FunctionCall,5)||!row(emission,29))return {};
    const auto xyz=[&](size_t i,uint32_t value){
        return at(i,VectorShuffle,8)&&ops[i][1]==rgb&&ops[i][3]==value&&ops[i][4]==value&&
               ops[i][5]==0&&ops[i][6]==1&&ops[i][7]==2;
    };
    if(wmo&&!xyz(emission+1,ops[emission][2]))return {};
    if(ops[b-3][4]!=ops[b-4][2])return {};
    const auto storeRgb=[&](size_t i,uint32_t value)->uint32_t{
        if(i+9>ops.size())return 0;
        for(uint32_t k=0;k<3;++k){
            const size_t j=i+3*k;
            if(!at(j,AccessChain,5)||ops[j][3]!=ops[i][3]||!constant(ops[j][4],k,true)||
               !at(j+1,CompositeExtract,5)||ops[j+1][1]!=f[1]||ops[j+1][3]!=value||ops[j+1][4]!=k||
               !at(j+2,Store,3)||ops[j+2][1]!=ops[j][2]||ops[j+2][2]!=ops[j+1][2])return 0;
        }
        return ops[i][3];
    };
    if(wmo){
        if(storeRgb(b+1,ops[b][2])!=exportId[3])return {};
    }else if(!at(b+1,Store,3)||ops[b+1][1]!=exportId[3]||ops[b+1][2]!=ops[b][2])return {};
    uint32_t tint=0;
    if(self){
        if(!row(b-8,28)||!at(b-7,Store,3)||ops[b-7][2]!=ops[b-8][2]||
           !at(b-6,Load,4)||ops[b-6][3]!=ops[b-7][1]||ops[b-6][2]!=ops[b-3][3])return {};
    }else{
        const bool extra=wmo&&b-a==36;
        if(ops[a][1]!=rgb||(b-a!=21&&!extra&&(wmo||b-a!=23)))return {};
        bool sum=false;
        for(size_t call=a-10;call<a-3;++call)
            sum|=row(call,wmo?10:11)||row(call,17)||row(call,18)||row(call,19)||row(call,20);
        const uint32_t reg=storeRgb(a+1,ops[a][2]);
        const size_t product=extra?a+15:b-(wmo?7:6);
        const size_t load=product-(wmo?2:1);
        if(!sum||!reg||!at(load,Load,4)||ops[load][1]!=rgba||ops[load][3]!=reg||
           (wmo&&!xyz(load+1,ops[load][2]))||!at(product,FMul,5)||ops[product][1]!=ops[b][1]||
           ops[product][4]!=ops[product-1][2])return {};
        if(extra){
            if(!at(a+18,FAdd,5)||ops[a+18][3]!=ops[product][2]||storeRgb(a+19,ops[a+18][2])!=reg||
               !at(a+28,Load,4)||ops[a+28][3]!=reg||!xyz(a+29,ops[a+28][2])||ops[b-3][3]!=ops[a+29][2])return {};
        }else if(ops[b-3][3]!=ops[product][2])return {};
        tint=ops[product][3];
    }

    uint32_t next=m.code[3];
    const uint32_t high=next++;
    std::vector<uint32_t> code(m.code,m.code+5);
    const auto emit=[&](uint32_t op,std::initializer_list<uint32_t> args){
        code.push_back((uint32_t(args.size()+1)<<16)|op);
        code.insert(code.end(),args);
    };
    const auto components=[&](uint32_t id){
        if(wmo)return id;
        const uint32_t result=next++;
        emit(VectorShuffle,{rgb,result,id,id,0,1,2});
        return result;
    };
    for(const auto* op:ops){
        if(op==function)emit(Constant,{f[1],high,floatBits(16.f)});
        if(op!=ops[output]){code.insert(code.end(),op,op+length(op));continue;}
        const uint32_t zero=next++,ceiling=next++,black=ops[b-2][3];
        emit(CompositeConstruct,{rgb,zero,black,black,black});
        emit(CompositeConstruct,{rgb,ceiling,high,high,high});
        uint32_t value=components(ops[b][5]);
        if(!self){
            const uint32_t delta=next++,positive=next++,lit=next++,sum=next++;
            emit(FSub,{rgb,delta,ops[a][5],ops[a][2]});
            emit(ExtInst,{rgb,positive,glsl[1],GlslFMax,delta,zero});
            emit(FMul,{rgb,lit,components(tint),positive});
            emit(FAdd,{rgb,sum,value,lit});
            value=sum;
        }
        const uint32_t result=next++,colour=next++;
        emit(ExtInst,{rgb,result,glsl[1],FClamp,value,zero,ceiling});
        emit(VectorShuffle,{rgba,colour,result,op[2],0,1,2,6});
        emit(Store,{op[1],colour});
    }
    code[3]=next;
    return code;
}
}
