#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace NorthlightX64World {
struct ImageRange {
    uintptr_t rva=0, size=0;
    bool overlaps(ImageRange other) const {
        return size&&other.size&&(rva<=other.rva?other.rva-rva<size:rva-other.rva<other.size);
    }
    bool fitsAt(uintptr_t base) const {
        return rva<=UINTPTR_MAX-base&&size<=UINTPTR_MAX-base-rva;
    }
    bool contains(uintptr_t at, uintptr_t count) const {
        return count<=size&&at>=rva&&at-rva<=size-count;
    }
};

template<class T>
inline T operand(std::string_view bytes,size_t at){
    T value;
    std::memcpy(&value,bytes.data()+at,sizeof value);
    return value;
}

struct CodeView {
    std::string_view bytes;
    uintptr_t rva=0;
    // Image-relative target of the rel32 operand at bytes[at+displacement] of an instruction this long.
    uintptr_t target(size_t at,unsigned displacement,unsigned length) const {
        if(at>=bytes.size()||length>bytes.size()-at||length<4||displacement>length-4)return 0;
        int32_t delta;
        std::memcpy(&delta,bytes.data()+at+displacement,sizeof delta);
        const int64_t result=int64_t(rva)+int64_t(at)+length+delta;
        return result>0?uintptr_t(result):0;
    }
    // Use image RVAs throughout a chain of references, including the first one.
    uintptr_t rip(uintptr_t address,unsigned displacement,unsigned length) const {
        return address>=rva?target(address-rva,displacement,length):0;
    }
    CodeView slice(ImageRange range) const {
        if(!ImageRange{rva,bytes.size()}.contains(range.rva,range.size))return {};
        return {bytes.substr(range.rva-rva,range.size),range.rva};
    }
    // Target of the call or jump (rel32) at an image-relative address.
    uintptr_t follow(uintptr_t address) const {return address>=rva?target(address-rva,1,5):0;}
};

// Enumerate a single opcode, then check its operands against independent
// readers/writers. No instruction has an assumed location in the image.
template<class Visit>
inline void forOpcode(CodeView code,std::string_view opcode,Visit visit){
    for(auto at=code.bytes.find(opcode);at!=code.bytes.npos;at=code.bytes.find(opcode,at+1))
        visit(code.rva+at);
}

// Windows x64 integer registers that survive a call, excluding RSP.
inline bool preservedRegister(int reg){
    return reg==3||reg==5||reg==6||reg==7||(reg>=12&&reg<=15);
}

// Operand forms used by the client state accessors. Decode just the
// instructions each reader understands. Unknown forms end that proof.
struct ClientOperand { int reg, base; int32_t displacement; bool registers; };
struct CodeCursor {
    std::string_view code;
    size_t at;
    bool op(unsigned opcode, bool wide, ClientOperand& out, unsigned prefix=0, int* index=nullptr, unsigned scale=0){
        size_t i=at;
        auto take=[&](unsigned byte){if(i>=code.size()||uint8_t(code[i])!=byte)return false;++i;return true;};
        if(prefix&&!take(prefix))return false;
        unsigned rex=0;
        if(i<code.size()&&(uint8_t(code[i])&0xf0)==0x40)rex=uint8_t(code[i++]);
        if(bool(rex&8)!=wide||(opcode>255&&!take(opcode>>8))||!take(opcode&255)||i>=code.size())return false;
        unsigned m=uint8_t(code[i++]),mod=m>>6,rm=m&7;
        int base=int(rm+(rex&1)*8),reg=int(((m>>3)&7)+(rex&4)*2);
        int indexed=-1;
        if(mod!=3&&rm==4){
            if(!index){
                if(!take(0x24)||(rex&2))return false; // unindexed stack address
            }else{
                if(i==code.size())return false;
                const auto sib=uint8_t(code[i++]);
                if(unsigned(sib>>6)!=scale)return false;
                base=(!mod&&(sib&7)==5)?-2:(sib&7)+(rex&1)*8; // indexed disp32 without a base
                indexed=((sib>>3)&7)+(rex&2)*4;
                if(indexed==4)indexed=-1;
            }
        }
        int32_t d=0;
        if((mod==0&&rm==5)||mod==2||base==-2){
            if(code.size()-i<4)return false;
            d=operand<int32_t>(code,i);i+=4;
            if(!mod&&rm==5)base=-1; // RIP-relative
        }else if(mod==1){
            if(i==code.size())return false;
            d=int8_t(code[i++]);
        }
        if(scale&&indexed<0)return false;
        if(index)*index=indexed;
        at=i;out={reg,base,d,mod==3};return true;
    }
    bool byte(unsigned value){
        if(at>=code.size()||uint8_t(code[at])!=value)return false;
        ++at;return true;
    }
    bool dword(uint32_t& value){
        if(at>code.size()||code.size()-at<4)return false;
        value=operand<uint32_t>(code,at);at+=4;return true;
    }
    // Compute a reference only after consuming the entire instruction,
    // including the immediate for a memory comparison or store.
    uintptr_t relative(uintptr_t origin,int32_t displacement) const {
        const auto address=int64_t(origin)+int64_t(at)+displacement;
        return address>0?uintptr_t(address):0;
    }
    uintptr_t global(uintptr_t origin,const ClientOperand& op) const {
        return op.base==-1?relative(origin,op.displacement):0;
    }
    bool call(uintptr_t origin,uintptr_t& target){
        if(at>=code.size()||code.size()-at<5||!byte(0xe8))return false;
        at+=4;
        target=relative(origin,operand<int32_t>(code,at-4));
        return true;
    }
    // Same condition, short and near branch encodings.
    bool branch(unsigned condition,uintptr_t origin,uintptr_t& target){
        if(at>=code.size()||code.size()-at<2)return false;
        if(byte(0x70+condition)){
            ++at;target=relative(origin,int8_t(code[at-1]));return true;
        }
        if(code.size()-at<6||uint8_t(code[at])!=0x0f||uint8_t(code[at+1])!=0x80+condition)return false;
        at+=6;target=relative(origin,operand<int32_t>(code,at-4));return true;
    }
    bool jump(uintptr_t origin,uintptr_t& target){
        if(at>=code.size()||code.size()-at<2)return false;
        if(byte(0xeb)){
            ++at;target=relative(origin,int8_t(code[at-1]));return true;
        }
        if(code.size()-at<5||!byte(0xe9))return false;
        at+=4;target=relative(origin,operand<int32_t>(code,at-4));return true;
    }
    // A register-to-register move can be encoded in either direction.
    bool move(bool wide,int& dst,int& src){
        auto next=*this;
        ClientOperand m{};
        if(next.op(0x8b,wide,m)){
            if(!m.registers)return false;
            dst=m.reg;src=m.base;
        }
        else if(next.op(0x89,wide,m)&&m.registers){dst=m.base;src=m.reg;}
        else return false;
        at=next.at;return true;
    }
    bool literal(int& dst,uint32_t& value){
        size_t p=at;
        if(p>=code.size())return false;
        const int ext=uint8_t(code[p])==0x41?8:0;
        if(ext)++p;
        if(code.size()-p<5||(uint8_t(code[p])&0xf8)!=0xb8)return false;
        dst=ext+(uint8_t(code[p])&7);
        at=p+1;return dword(value);
    }
    bool registers(unsigned opcode,bool wide,int dst,int src,unsigned prefix=0){
        auto next=*this;
        ClientOperand opnd{};
        if(!next.op(opcode,wide,opnd,prefix)||!opnd.registers||opnd.reg!=dst||opnd.base!=src)return false;
        at=next.at;return true;
    }
    bool copy(bool wide,int dst,int src){
        auto next=*this;
        int to=0,from=0;
        if(!next.move(wide,to,from)||to!=dst||from!=src)return false;
        at=next.at;return true;
    }
    bool field(unsigned opcode,bool wide,int reg,int base,int32_t offset,unsigned prefix=0){
        auto next=*this;
        ClientOperand m{};
        if(!next.op(opcode,wide,m,prefix)||m.registers||m.reg!=reg||m.base!=base||m.displacement!=offset)return false;
        at=next.at;return true;
    }
    void padding(){
        while(byte(0x90)){}
    }
};

// Enumerate MOV reg64,[rip+disp32], including high destination registers.
// Test the addressing mode before decoding the following instructions.
template<class Visit>
inline void forPointerLoad(CodeView code,Visit visit){
    forOpcode(code,"\x8b",[&](uintptr_t address){
        const auto i=address-code.rva;
        if(!i||code.bytes.size()-i<6||(uint8_t(code.bytes[i-1])&0xfb)!=0x48||
           (uint8_t(code.bytes[i+1])&0xc7)!=5)return;
        CodeCursor c{code.bytes,i-1};
        ClientOperand load{};
        if(c.op(0x8b,true,load))visit(c,load.reg,c.global(code.rva,load));
    });
}
} // namespace NorthlightX64World
