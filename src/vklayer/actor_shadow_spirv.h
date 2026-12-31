#pragma once

#include "actor_mask_spirv.h"

namespace nlvk::actor_shadow_spirv {
// A split shadow draw used to start gl_DrawID at zero for every record.
// Only batch shaders that cannot observe the change. Search once per module
// and keep single draws even when an unrelated word equals BuiltIn DrawIndex.
inline uint32_t indirectLimit(const actor_spirv::Module& m,uint32_t deviceLimit){
    if(deviceLimit<=1||!m.entry(0))return 1;
    constexpr uint32_t DrawIndex=4426;
    for(size_t i=5;i<m.words;++i)if(m.code[i]==DrawIndex)return 1;
    return deviceLimit;
}

// Reproject the final animated clip position only. The original model and
// fragment inputs, textures, cutouts and animation remain in the stock stages.
// The appended set contains a matrix for (clip.x, clip.y, clip.w, 1).
// Model projection starts at c2. DetailDoodad uses c4, without bones.
inline constexpr uint32_t projectionRow(bool grass){return grass?21u:19u;}
inline std::vector<uint32_t> vertex(const actor_spirv::Module& m,bool* guardsProjection=nullptr,bool grass=false){
    using namespace actor_spirv;
    enum : uint32_t {TypeFloat=22,TypeVector=23,TypeMatrix=24,VectorShuffle=79,CompositeInsert=82,
                     CompositeConstruct=80,CompositeExtract=81,ArrayLength=68,IAdd=128,MatrixTimesVector=145,
                     All=155,LogicalAnd=167,Select=169,UGreaterThanEqual=174,ULessThan=176,FOrdEqual=180,
                     ConstantFalse=42,ConstantComposite=44,ReturnValue=254,
                     ColMajor=5,MatrixStride=7};
    if(guardsProjection)*guardsProjection=false;
    if(!actor_spirv::vertex(m))return {};
    const auto* entry=m.find(EntryPoint,4,[](const auto* op){return op[1]==0;});
    const uint32_t* firstType=nullptr;
    // The logical SPIR-V layout places annotations ahead of every type.
    for(const auto* op:m.instructions)if(opcode(op)>=19&&opcode(op)<=39){firstType=op;break;}
    const auto* firstFunction=m.find(Function,5,[](const auto*){return true;});
    if(!entry||!firstType||!firstFunction)return {};

    uint32_t vectorType=0,floatType=0,indexType=0,indexZero=0;
    const uint32_t* positionStore=nullptr;
    for(const auto* op:m.instructions){
        if(opcode(op)!=AccessChain||length(op)!=5)continue;
        const auto* output=m.find(Variable,4,[&](const auto* var){return var[2]==op[3]&&var[3]==Output;});
        const auto* ptr=output?m.definition(TypePointer,output[1],4):nullptr;
        const auto* member=m.find(Constant,4,[&](const auto* id){return id[2]==op[4]&&id[3]==0;});
        if(!ptr||!member)continue;
        const auto* decoration=m.find(MemberDecorate,5,[&](const auto* d){
            return d[1]==ptr[3]&&d[2]==0&&d[3]==BuiltIn&&d[4]==0; // Position
        });
        const auto* position=decoration?m.definition(TypePointer,op[1],4):nullptr;
        const auto* vector=position?m.definition(TypeVector,position[3],4):nullptr;
        const auto* scalar=vector?m.definition(TypeFloat,vector[2],3):nullptr;
        if(!scalar||scalar[2]!=32||vector[3]!=4)continue;
        for(const auto* store:m.instructions)if(opcode(store)==Store&&length(store)==3&&store[1]==op[2]){
            if(positionStore)return {};
            positionStore=store;
            vectorType=vector[1];floatType=scalar[1];indexType=member[1];indexZero=member[2];
        }
    }
    const auto* indexDef=m.definition(TypeInt,indexType,4);
    if(!positionStore||!indexDef||indexDef[2]!=32)return {};

    const auto records=m.drawRecords();
    const auto* rows=m.find(Variable,4,[&](const auto* op){
        return (op[3]==Uniform||op[3]==StorageBuffer)&&m.decorated(op[2],DescriptorSet,3)&&m.decorated(op[2],Binding,1);
    });
    const auto* rowPtr=rows?m.definition(TypePointer,rows[1],4):nullptr;
    const auto* rowBlock=rowPtr?m.definition(TypeStruct,rowPtr[3],3):nullptr;
    const auto* rowArray=rowBlock&&length(rowBlock)==3?m.definition(TypeRuntimeArray,rowBlock[2],3):nullptr;
    const auto* recordVar=m.find(Variable,4,[&](const auto* op){return op[2]==records.variable;});
    const auto* recordPtr=recordVar?m.definition(TypePointer,recordVar[1],4):nullptr;
    const auto* recordBlock=recordPtr?m.definition(TypeStruct,recordPtr[3],3):nullptr;
    const auto* recordArray=recordBlock?m.definition(TypeRuntimeArray,recordBlock[2],3):nullptr;
    const auto* record=recordArray?m.definition(TypeStruct,recordArray[2],10):nullptr;
    const auto* instance=m.find(Variable,4,[&](const auto* op){return op[3]==Input&&m.decorated(op[2],BuiltIn,InstanceIndex);});
    const auto* instancePtr=instance?m.definition(TypePointer,instance[1],4):nullptr;
    const auto* instanceType=instancePtr?m.definition(TypeInt,instancePtr[3],4):nullptr;
    const bool guard=guardsProjection&&rowArray&&rowArray[2]==vectorType&&m.decorated(rowArray[1],ArrayStride,16)&&
        m.offset(rowBlock[1],0,0)&&m.decoration(rowBlock[1],rows[3]==Uniform?BufferBlock:Block,3)&&
        record&&record[8]==records.type&&instanceType&&instanceType[2]==32;
    if(guardsProjection)*guardsProjection=guard;

    auto next=m.code[3];
    const auto existing=m.find(TypeMatrix,4,[&](const auto* type){return type[2]==vectorType&&type[3]==4;});
    const uint32_t matrix=existing?existing[1]:next++;
    const auto prior=m.find(TypePointer,4,[&](const auto* p){return p[2]==Uniform&&p[3]==matrix;});
    const uint32_t matrixPtr=prior?prior[1]:next++;
    const uint32_t block=next++,blockPtr=next++,uniform=next++,one=next++;
    const uint32_t input=next++,homogeneous=next++,pointer=next++,transform=next++,output=next++;
    uint32_t boolean=0,bools=0,recordUint=0,rowVector=0,noPosition=0,checkType=0,check=0,rejected=0;
    bool newBoolean=false,newBools=false,newRecordUint=false,newRowVector=false,newCheckType=false;
    const uint32_t p=projectionRow(grass);
    const uint32_t rowConstants[]{0,1,5,6,p,p+1,p+2,p+3};
    uint32_t indexes[8]{};
    bool newIndexes[8]{};
    if(guard){
        const auto* boolType=m.find(TypeBool,2,[](const auto*){return true;});
        newBoolean=!boolType;boolean=boolType?boolType[1]:next++;
        const auto* boolVec=m.find(TypeVector,4,[&](const auto* op){return op[2]==boolean&&op[3]==4;});
        newBools=!boolVec;bools=boolVec?boolVec[1]:next++;
        const auto* ru=m.find(TypePointer,4,[&](const auto* op){return op[2]==records.storage&&op[3]==records.type;});
        newRecordUint=!ru;recordUint=ru?ru[1]:next++;
        const auto* rv=m.find(TypePointer,4,[&](const auto* op){return op[2]==rows[3]&&op[3]==vectorType;});
        newRowVector=!rv;rowVector=rv?rv[1]:next++;
        const auto* func=m.find(TypeFunction,3,[&](const auto* op){return length(op)==3&&op[2]==boolean;});
        newCheckType=!func;checkType=func?func[1]:next++;
        for(unsigned i=0;i<8;++i){
            const auto* constant=m.find(Constant,4,[&](const auto* op){return op[1]==records.type&&op[3]==rowConstants[i];});
            newIndexes[i]=!constant;indexes[i]=constant?constant[2]:next++;
        }
        noPosition=next++;check=next++;rejected=next++;
    }
    std::vector<uint32_t> code(m.code,m.code+5);
    auto emit=[&](uint32_t op,std::initializer_list<uint32_t> args){
        code.push_back((uint32_t(args.size()+1)<<16)|op);
        code.insert(code.end(),args);
    };
    const auto id=[&](uint32_t op,uint32_t type,std::initializer_list<uint32_t> args){
        const auto result=next++;
        code.push_back((uint32_t(args.size()+3)<<16)|op);
        code.push_back(type);code.push_back(result);code.insert(code.end(),args);
        return result;
    };
    // The indirect command supplies gl_InstanceIndex at execution time.
    // Reject invalid ranges before reading their records or register rows.
    const auto emitProjectionGuard=[&](){
        const auto require=[&](uint32_t value){
            const auto failure=next++,success=next++;
            emit(SelectionMerge,{success,0});
            emit(BranchConditional,{value,success,failure});
            emit(Label,{failure});emit(ReturnValue,{rejected});
            emit(Label,{success});
        };
        emit(Function,{boolean,check,0,checkType});
        emit(Label,{next++});
        const auto zero=indexes[0],uintType=records.type;
        const auto originalIndex=id(Load,instanceType[1],{instance[2]});
        const auto drawIndex=instanceType[1]==uintType?originalIndex:id(Bitcast,uintType,{originalIndex});
        const auto recordCount=id(ArrayLength,uintType,{records.variable,0});
        const auto hasRecord=id(LogicalAnd,boolean,{id(INotEqual,boolean,{drawIndex,zero}),id(ULessThan,boolean,{drawIndex,recordCount})});
        require(hasRecord);
        if(!grass){
            const auto bone=id(Load,uintType,{id(AccessChain,recordUint,{records.variable,zero,drawIndex,indexes[2]})});
            require(id(INotEqual,boolean,{bone,zero}));
        }
        const auto base=id(Load,uintType,{id(AccessChain,recordUint,{records.variable,zero,drawIndex,indexes[3]})});
        require(id(INotEqual,boolean,{base,zero}));
        const auto rowCount=id(ArrayLength,uintType,{rows[2],0});
        const auto last=id(IAdd,uintType,{base,indexes[7]});
        const auto hasRows=id(LogicalAnd,boolean,{id(UGreaterThanEqual,boolean,{last,base}),id(ULessThan,boolean,{last,rowCount})});
        require(hasRows);
        const auto expected=id(Load,matrix,{id(AccessChain,matrixPtr,{uniform,indexes[1]})});
        uint32_t valid=0;
        for(unsigned i=0;i<4;++i){
            const auto row=id(IAdd,uintType,{base,indexes[4+i]});
            const auto actual=id(Load,vectorType,{id(AccessChain,rowVector,{rows[2],zero,row})});
            const auto expect=id(CompositeExtract,vectorType,{expected,i});
            const auto equal=id(All,boolean,{id(FOrdEqual,bools,{actual,expect})});
            valid=valid?id(LogicalAnd,boolean,{valid,equal}):equal;
        }
        emit(ReturnValue,{valid});emit(FunctionEnd,{});
    };
    for(const auto* op:m.instructions){
        if(op==firstType){
            emit(Decorate,{block,Block});
            emit(MemberDecorate,{block,0,ColMajor});
            emit(MemberDecorate,{block,0,MatrixStride,16});
            emit(MemberDecorate,{block,0,Offset,0});
            if(guard){
                emit(MemberDecorate,{block,1,ColMajor});
                emit(MemberDecorate,{block,1,MatrixStride,16});
                emit(MemberDecorate,{block,1,Offset,64});
            }
            emit(Decorate,{uniform,DescriptorSet,4});
            emit(Decorate,{uniform,Binding,0});
        }
        if(op==firstFunction){
            if(!existing)emit(TypeMatrix,{matrix,vectorType,4});
            if(guard)emit(TypeStruct,{block,matrix,matrix});
            else emit(TypeStruct,{block,matrix});
            emit(TypePointer,{blockPtr,Uniform,block});
            // Vulkan prohibits duplicate non-aggregate type declarations.
            if(!prior)emit(TypePointer,{matrixPtr,Uniform,matrix});
            emit(Constant,{floatType,one,0x3f800000});
            emit(Variable,{blockPtr,uniform,Uniform});
            if(guard){
                if(newBoolean)emit(TypeBool,{boolean});
                if(newBools)emit(TypeVector,{bools,boolean,4});
                if(newRecordUint)emit(TypePointer,{recordUint,records.storage,records.type});
                if(newRowVector)emit(TypePointer,{rowVector,rows[3],vectorType});
                if(newCheckType)emit(TypeFunction,{checkType,boolean});
                emit(ConstantFalse,{boolean,rejected});
                for(unsigned i=0;i<8;++i)if(newIndexes[i])emit(Constant,{records.type,indexes[i],rowConstants[i]});
                const auto outside=next++;
                emit(Constant,{floatType,outside,0x40000000});
                emit(ConstantComposite,{vectorType,noPosition,outside,outside,outside,one});
            }
        }
        if(op==entry){
            std::vector<uint32_t> extra;
            const auto add=[&](uint32_t var){
                if(!entryPointHasInterface(op,var)&&std::find(extra.begin(),extra.end(),var)==extra.end())extra.push_back(var);
            };
            if(m.code[1]>=0x00010400)add(uniform);
            if(guard){
                add(instance[2]);
                if(m.code[1]>=0x00010400){add(records.variable);add(rows[2]);}
            }
            code.push_back(((length(op)+uint32_t(extra.size()))<<16)|EntryPoint);
            code.insert(code.end(),op+1,op+length(op));
            code.insert(code.end(),extra.begin(),extra.end());
        }else if(op==positionStore){
            emit(VectorShuffle,{vectorType,input,op[2],op[2],0,1,3,3});
            emit(CompositeInsert,{vectorType,homogeneous,one,input,3});
            emit(AccessChain,{matrixPtr,pointer,uniform,indexZero});
            emit(Load,{matrix,transform,pointer});
            emit(MatrixTimesVector,{vectorType,output,transform,homogeneous});
            if(guard){
                const auto valid=id(FunctionCall,boolean,{check});
                const auto condition=id(CompositeConstruct,bools,{valid,valid,valid,valid});
                emit(Store,{op[1],id(Select,vectorType,{condition,output,noPosition})});
            }else emit(Store,{op[1],output});
        }else code.insert(code.end(),op,op+length(op));
    }
    if(guard)emitProjectionGuard();
    code[3]=next;
    return code;
}
}
