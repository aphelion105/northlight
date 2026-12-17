#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace nlvk::actor_spirv {
// The stock model shaders already exchange the flat draw index and share the
// set-3 record. Keep the original fragment body, including material discard.
enum : uint32_t {
    EntryPoint=15,ExecutionMode=16,TypeBool=20,TypeInt=21,TypeRuntimeArray=29,TypeStruct=30,
    TypePointer=32,TypeFunction=33,Constant=43,Function=54,FunctionEnd=56,FunctionCall=57,
    Variable=59,Load=61,Store=62,AccessChain=65,Decorate=71,MemberDecorate=72,Bitcast=124,
    INotEqual=171,Phi=245,SelectionMerge=247,Label=248,Branch=249,BranchConditional=250,
    Kill=252,Return=253,ExecutionModeId=331,
    Block=2,BufferBlock=3,ArrayStride=6,BuiltIn=11,Flat=14,Location=30,Binding=33,DescriptorSet=34,Offset=35,
    Input=1,Uniform=2,Output=3,StorageBuffer=12,InstanceIndex=43
};

inline uint32_t length(const uint32_t* op){return op[0]>>16;}
inline uint32_t opcode(const uint32_t* op){return op[0]&0xffff;}

struct Module {
    const uint32_t* code;
    size_t words;
    std::vector<const uint32_t*> instructions;
    bool valid=false;

    Module(const uint32_t* data,size_t count):code(data),words(count){
        if(words<5||code[0]!=0x07230203||code[3]==0||code[3]>=0x3ffff0)return;
        for(size_t pos=5;pos<words;){
            const uint32_t* op=code+pos;
            if(!length(op)||length(op)>words-pos)return;
            instructions.push_back(op);
            pos+=length(op);
        }
        valid=true;
    }

    template<class Predicate>
    const uint32_t* find(uint32_t instruction,unsigned minWords,Predicate pred)const{
        for(const auto* op:instructions)
            if(opcode(op)==instruction&&length(op)>=minWords&&pred(op))return op;
        return nullptr;
    }

    const uint32_t* decoration(uint32_t id,uint32_t kind,unsigned wordCount)const{
        return find(Decorate,wordCount,[=](const auto* op){return op[1]==id&&op[2]==kind;});
    }

    bool decorated(uint32_t id,uint32_t kind,uint32_t value)const{
        const auto* op=decoration(id,kind,4);
        return op&&op[3]==value;
    }

    bool offset(uint32_t id,uint32_t member,uint32_t value)const{
        return find(MemberDecorate,5,[=](const auto* op){
            return op[1]==id&&op[2]==member&&op[3]==Offset&&op[4]==value;
        })!=nullptr;
    }

    const uint32_t* definition(uint32_t type,uint32_t id,unsigned minWords)const{
        return find(type,minWords,[=](const auto* op){return op[1]==id;});
    }

    uint32_t entry(uint32_t stage)const{
        if(!valid)return 0;
        uint32_t id=0;
        for(const auto* op:instructions)if(opcode(op)==EntryPoint){
            if(id||length(op)<4||op[1]!=stage)return 0;
            id=op[2];
        }
        return id;
    }

    uint32_t flatDrawIndex(uint32_t storage,uint32_t expectedType=0)const{
        const auto* var=find(Variable,4,[&](const auto* op){
            return op[3]==storage&&decorated(op[2],Location,11)&&decoration(op[2],Flat,3);
        });
        if(!var)return 0;
        const auto* pointer=definition(TypePointer,var[1],4);
        const auto* type=pointer?definition(TypeInt,pointer[3],4):nullptr;
        return type&&type[2]==32&&type[3]==0&&(!expectedType||type[1]==expectedType)?var[2]:0;
    }

    struct Records {uint32_t variable=0,type=0,storage=0;};
    Records drawRecords()const{
        const auto* var=find(Variable,4,[&](const auto* op){
            return (op[3]==Uniform||op[3]==StorageBuffer)&&decorated(op[2],DescriptorSet,3)&&decorated(op[2],Binding,0);
        });
        if(!var)return {};
        const auto* pointer=definition(TypePointer,var[1],4);
        const auto* block=pointer?definition(TypeStruct,pointer[3],3):nullptr;
        if(!block||length(block)!=3||!offset(block[1],0,0)||
           !decoration(block[1],var[3]==Uniform?BufferBlock:Block,3))return {};
        const auto* array=definition(TypeRuntimeArray,block[2],3);
        const auto* record=array?definition(TypeStruct,array[2],10):nullptr;
        if(!record||length(record)!=10||!decorated(array[1],ArrayStride,160))return {};
        static constexpr uint32_t offsets[]={0,64,80,128,144,148,152,156};
        for(unsigned i=0;i<8;++i)if(!offset(record[1],i,offsets[i]))return {};
        const auto* type=definition(TypeInt,record[7],4);
        return type&&type[2]==32&&type[3]==0?Records{var[2],type[1],var[3]}:Records{};
    }
};

inline bool vertex(const Module& m){
    if(!m.entry(0)||!m.drawRecords().variable)return false;
    const auto index=m.flatDrawIndex(Output);
    if(!index)return false;
    const auto* instance=m.find(Variable,4,[&](const auto* op){
        return op[3]==Input&&m.decorated(op[2],BuiltIn,InstanceIndex);
    });
    if(!instance)return false;
    const uint32_t* store=nullptr;
    for(const auto* op:m.instructions)if(opcode(op)==Store&&length(op)>=3&&op[1]==index){
        if(store)return false;
        store=op;
    }
    if(!store)return false;
    const auto* cast=m.find(Bitcast,4,[&](const auto* op){return op[2]==store[2];});
    const auto value=cast?cast[3]:store[2];
    return m.find(Load,4,[&](const auto* op){return op[2]==value&&op[3]==instance[2];})!=nullptr;
}

inline unsigned entryPointInterfaceStart(const uint32_t* op){
    const unsigned n=length(op);
    unsigned i=3;
    while(i<n){
        const uint32_t w=op[i++];
        if(!(w&0xffu)||!(w&0xff00u)||!(w&0xff0000u)||!(w&0xff000000u))break;
    }
    return i;
}

inline bool entryPointHasInterface(const uint32_t* op,uint32_t id){
    const unsigned n=length(op);
    for(unsigned i=entryPointInterfaceStart(op);i<n;++i)if(op[i]==id)return true;
    return false;
}

inline std::vector<uint32_t> fragment(const Module& m){
    const auto original=m.entry(4);
    if(!original)return {};
    const auto records=m.drawRecords();
    const auto index=m.flatDrawIndex(Input,records.type);
    if(!index||!records.variable)return {};
    const auto* main=m.find(Function,5,[&](const auto* op){return op[2]==original;});
    if(!main)return {};
    const uint32_t voidType=main[1],functionType=main[4];
    const auto* signature=m.definition(TypeFunction,functionType,3);
    if(!signature||length(signature)!=3||signature[2]!=voidType)return {};
    const auto* firstFunction=m.find(Function,5,[](const auto*){return true;});

    std::vector<uint32_t> code(m.code,m.code+m.words);
    auto next=m.code[3];
    const auto wrapper=next++;
    const auto emit=[&](uint32_t op,std::initializer_list<uint32_t> args){
        code.push_back((uint32_t(args.size()+1)<<16)|op);
        code.insert(code.end(),args);
    };
    const uint32_t* entryOp=nullptr;
    for(const auto* op:m.instructions){
        const auto kind=opcode(op);
        const unsigned operand=kind==EntryPoint?2:1;
        if((kind==EntryPoint||kind==ExecutionMode||kind==ExecutionModeId)&&length(op)>operand&&op[operand]==original){
            code[size_t(op-m.code)+operand]=wrapper;
            if(kind==EntryPoint)entryOp=op;
        }
    }

    // Reuse types and constants already present. New globals belong before the
    // first function, with the original ID declarations preceding them.
    const auto* existingBool=m.find(TypeBool,2,[](const auto*){return true;});
    const auto boolType=existingBool?existingBool[1]:next++;
    if(!existingBool)emit(TypeBool,{boolType});
    const auto* existingPointer=m.find(TypePointer,4,[&](const auto* op){return op[2]==records.storage&&op[3]==records.type;});
    const auto bonePointerType=existingPointer?existingPointer[1]:next++;
    if(!existingPointer)emit(TypePointer,{bonePointerType,records.storage,records.type});
    const auto constant=[&](uint32_t value){
        const auto* existing=m.find(Constant,4,[&](const auto* op){return op[1]==records.type&&op[3]==value;});
        if(existing)return existing[2];
        const auto id=next++;
        emit(Constant,{records.type,id,value});
        return id;
    };
    const auto zero=constant(0),boneMember=constant(5);
    if(code.size()>m.words){
        const auto at=code.begin()+(firstFunction-m.code);
        const std::vector<uint32_t> globals(code.begin()+m.words,code.end());
        code.erase(code.begin()+m.words,code.end());
        code.insert(at,globals.begin(),globals.end());
    }
    if(entryOp){
        std::vector<uint32_t> extra;
        if(!entryPointHasInterface(entryOp,index))extra.push_back(index);
        if(m.code[1]>=0x00010400&&!entryPointHasInterface(entryOp,records.variable)&&records.variable!=index)
            extra.push_back(records.variable);
        if(!extra.empty()){
            const size_t entryAt=size_t(entryOp-m.code);
            const unsigned oldLen=length(entryOp);
            code[entryAt]=((oldLen+uint32_t(extra.size()))<<16)|EntryPoint;
            code.insert(code.begin()+entryAt+oldLen,extra.begin(),extra.end());
        }
    }

    const uint32_t entry=next++,originalCall=next++,draw=next++,nonzero=next++,read=next++,
        test=next++,bonePointer=next++,bone=next++,chosen=next++,skinned=next++,discard=next++,keep=next++;
    emit(Function,{voidType,wrapper,0,functionType});
    emit(Label,{entry});
    emit(FunctionCall,{voidType,originalCall,original});
    emit(Load,{records.type,draw,index});
    emit(INotEqual,{boolType,nonzero,draw,zero});
    emit(SelectionMerge,{test,0});
    emit(BranchConditional,{nonzero,read,test});
    emit(Label,{read});
    emit(AccessChain,{bonePointerType,bonePointer,records.variable,zero,draw,boneMember});
    emit(Load,{records.type,bone,bonePointer});
    emit(Branch,{test});
    emit(Label,{test});
    emit(Phi,{records.type,chosen,zero,entry,bone,read});
    emit(INotEqual,{boolType,skinned,chosen,zero});
    emit(SelectionMerge,{keep,0});
    emit(BranchConditional,{skinned,keep,discard});
    emit(Label,{discard});
    emit(Kill,{});
    emit(Label,{keep});
    emit(Return,{});
    emit(FunctionEnd,{});
    code[3]=next;
    return code;
}
}
