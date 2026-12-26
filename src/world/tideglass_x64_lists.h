#pragma once
#include "x64_code_view.h"

namespace NorthlightTideglassX64 {
using NorthlightX64World::CodeView;
using NorthlightX64World::ImageRange;

namespace ListProof {
using namespace NorthlightX64World;

inline bool sentinel(CodeCursor& c,int node){
    return (!node&&c.byte(0xa8)&&c.byte(1))||(c.registers(0xf6,false,0,node)&&c.byte(1));
}

// Alignment is irrelevant to the loop. A NOP may have both a size prefix
// and a SIB operand, even when it performs no memory access.
inline void alignment(CodeCursor& c){
    for(int n=0;n<16;++n){
        auto next=c;
        ClientOperand op{};
        int index=0;
        next.byte(0x66);
        if(!next.byte(0x90)&&!(next.op(0x0f1f,false,op,0,&index)&&!op.reg))break;
        c=next;
    }
}

// Both the inlined list walk and the helper-based walk pass two arguments
// to the same virtual Move method on the node's type part.
inline bool moveCall(CodeCursor& c,int node){
    ClientOperand part{},table{},dispatch{};
    if(!c.op(0x8b,true,part)||part.registers||part.base!=node||part.reg!=1||part.displacement!=0x2e0)return false;
    unsigned args=0;
    for(int i=0;i<2;++i){
        int dst=0,src=0;
        if(!c.move(false,dst,src)||!preservedRegister(src))return false;
        args|=1u<<dst;
    }
    return args==((1u<<2)|(1u<<8))&&c.op(0x8b,true,table)&&!table.registers&&table.base==1&&
        !table.displacement&&table.reg!=1&&table.reg!=2&&table.reg!=8&&c.op(0xff,false,dispatch)&&
        !dispatch.registers&&dispatch.reg==2&&dispatch.base==table.reg&&dispatch.displacement==35*8;
}
// When the list helpers are emitted out of line, First and Step must
// converge on the very same sentinel reader. Step adds the offset stored
// in the list to the address of the current object.
struct Walk { uintptr_t list=0,first=0,step=0,next=0; };

inline bool helpers(CodeView view,Walk& walk){
    CodeCursor first{view.bytes,walk.first-view.rva},step{view.bytes,walk.step-view.rva};
    uintptr_t link=0,next=0,member=0,end=0;
    if(!first.registers(0x83,true,0,1)||!first.byte(8)||!first.jump(view.rva,walk.next)||
       !step.registers(0x83,true,5,4)||!step.byte(40)||!step.call(view.rva,link)||
       !step.copy(true,1,0)||!step.registers(0x83,true,0,4)||!step.byte(40)||
       !step.jump(view.rva,next)||walk.next!=next)return false;
    CodeCursor value{view.bytes,next-view.rva},node{view.bytes,link-view.rva};
    int zero=0,index=0;
    uint32_t literal=0;
    if(!value.field(0x8b,true,0,1,8)||!value.literal(zero,literal)||literal||!zero||
       !sentinel(value,0)||!value.registers(0x0f45,true,0,zero)||!value.byte(0xc3)||
       !node.copy(true,0,2)||!node.registers(0x85,true,2,2)||!node.branch(4,view.rva,end)||
       !node.field(0x8b,true,2,1,0)||!node.copy(true,1,0)||!node.jump(view.rva,member)||
       end!=view.rva+node.at)return false;
    CodeCursor add{view.bytes,member-view.rva};
    ClientOperand sum{};
    return add.op(0x8d,true,sum,0,&index)&&sum.reg==0&&!sum.displacement&&
        ((sum.base==1&&index==2)||(sum.base==2&&index==1))&&add.byte(0xc3);
}

inline Walk calledTransports(CodeView view,ImageRange data){
    Walk walk;
    unsigned matches=0;
    forOpcode(view,"\x48\x8d\x0d",[&](uintptr_t address){
        Walk candidate;
        candidate.list=view.rip(address,3,7);
        if(!data.contains(candidate.list,24)||(candidate.list&7))return;
        CodeCursor c{view.bytes,address-view.rva+7};
        int node=0,src=0;
        uintptr_t end=0;
        ClientOperand list{};
        if(!c.call(view.rva,candidate.first)||!c.move(true,node,src)||!preservedRegister(node)||src||
           !c.registers(0x85,true,0,0)||!c.branch(4,view.rva,end))return;
        alignment(c);
        if(!moveCall(c,node)||!c.copy(true,2,node)||!c.op(0x8d,true,list)||list.reg!=1||
           c.global(view.rva,list)!=candidate.list||!c.call(view.rva,candidate.step)||
           end<view.rva+c.at||!helpers(view,candidate))return;
        walk=candidate;++matches;
    });
    return matches==1?walk:Walk{};
}

// Constructor stores distinguish a ship's route from a lift's four
// cleared fields and initial state. No function prologue is assumed.
inline uintptr_t constructor(CodeView view,ImageRange readOnly,bool ship){
    uintptr_t vtable=0;
    unsigned matches=0;
    forOpcode(view,"\x8d",[&](uintptr_t at){
        if(at==view.rva)return;
        CodeCursor c{view.bytes,at-view.rva-1};
        ClientOperand table{},store{},zero{};
        if(!c.op(0x8d,true,table)||table.base!=-1)return;
        const auto address=c.global(view.rva,table);
        if(!c.op(0x89,true,store)||store.registers||!preservedRegister(store.base)||store.displacement||store.reg!=table.reg)return;
        uint32_t state=0;
        if(ship){
            uintptr_t route=0;
            if(!c.field(0x8d,true,1,store.base,0x58)||!c.call(view.rva,route)||
               !c.field(0xc7,false,0,store.base,0xb0)||!c.dword(state)||state)return;
        }else{
            if(!c.op(0x33,false,zero)||!zero.registers||zero.reg!=zero.base||zero.reg==store.base)return;
            for(int offset=0x58;offset<=0x70;offset+=8)if(!c.field(0x89,true,zero.reg,store.base,offset))return;
            if(!c.field(0xc7,false,0,store.base,0x78)||!c.dword(state)||state!=506)return;
        }
        vtable=address;++matches;
    });
    return matches==1&&!(vtable&7)&&readOnly.contains(vtable,36*8)?vtable:0;
}
} // namespace ListProof

// The head and the link offset are separate RIP-relative loads. Require
// the two exit checks and the loop back edge to agree with the list walk.
inline uintptr_t inlineTransports(CodeView view,ImageRange data){
    using namespace NorthlightX64World;
    uintptr_t result=0;
    unsigned matches=0;
    forPointerLoad(view,[&](CodeCursor c,int node,uintptr_t head){
        if(!preservedRegister(node)||head<16||(head&7)||!data.contains(head-16,24))return;
        uintptr_t done=0,empty=0,exit=0,again=0;
        if(!ListProof::sentinel(c,node)||!c.branch(5,view.rva,done)||!c.registers(0x85,true,node,node)||
           !c.branch(4,view.rva,empty)||empty!=done)return;
        ListProof::alignment(c);
        const auto loop=view.rva+c.at;
        ClientOperand link{},next{};
        int index=-1;
        if(!ListProof::moveCall(c,node)||!c.op(0x8b,true,link)||link.reg==node||
           c.global(view.rva,link)!=head-16||!c.op(0x8b,true,next,0,&index)||next.reg!=node||
           !((next.base==link.reg&&index==node)||(next.base==node&&index==link.reg))||next.displacement!=8||
           !ListProof::sentinel(c,node)||!c.branch(5,view.rva,exit)||exit!=done||
           !c.registers(0x85,true,node,node)||!c.branch(5,view.rva,again)||again!=loop||view.rva+c.at!=done)return;
        ++matches;result=head-16;
    });
    return matches==1?result:0;
}

} // namespace NorthlightTideglassX64
