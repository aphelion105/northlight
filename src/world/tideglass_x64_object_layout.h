#pragma once
#include "tideglass_x64_lists.h"

namespace NorthlightTideglassX64 {
namespace ObjectProof {
using namespace NorthlightX64World;
using ListProof::sentinel;

inline bool visible(CodeCursor c,int manager,uintptr_t origin){
    ClientOperand first{},link{};
    uintptr_t end=0,empty=0;
    return c.op(0x8b,true,first)&&!first.registers&&first.base==manager&&first.displacement==0x148&&
           sentinel(c,first.reg)&&c.branch(5,origin,end)&&c.registers(0x85,true,first.reg,first.reg)&&
           c.branch(4,origin,empty)&&empty==end&&end>origin+c.at&&c.op(0x8b,true,link)&&
           !link.registers&&link.base==manager&&link.displacement==0x138;
}

// GUID lookup masks the key, multiplies the bucket by 3, then addresses
// the list in units of 8 bytes. Check the first pointer and link offset.
inline bool buckets(CodeCursor c,int manager,uintptr_t origin){
    ClientOperand mask{},op{};
    uintptr_t empty=0,finished=0;
    if(!c.op(0x8b,false,mask)||mask.registers||mask.base!=manager||mask.displacement!=0x40||
       !c.registers(0x83,false,7,mask.reg)||!c.byte(0xff)||!c.branch(4,origin,empty))return false;
    int rows=-1,bucket=-1,tripled=-1,key=-1;
    for(unsigned n=0;n<6&&(rows<0||tripled<0);++n){
        int dst=0,src=0,index=-1;
        if(c.op(0x8b,true,op)){
            if(op.registers||op.base!=manager||op.displacement!=0x30||rows>=0)return false;
            rows=op.reg;
        }else if(c.op(0x23,false,op)||c.op(0x23,true,op)){
            if(!op.registers||bucket>=0||!(op.reg==mask.reg||(op.reg==key&&op.base==mask.reg)))return false;
            bucket=op.reg;
        }else if(c.op(0x8d,true,op,0,&index,1)){
            if(bucket<0||index!=bucket||op.base!=bucket||op.displacement)return false;
            tripled=op.reg;
        }else if(c.move(false,dst,src)&&dst!=mask.reg)key=dst;
        else return false;
    }
    int index=-1;
    if(rows<0||tripled<0)return false;
    if(c.op(0x8d,true,op,0,&index,3)){
        if(op.base!=rows||index!=tripled||op.displacement)return false;
        rows=op.reg;tripled=-1;
    }
    if(!c.op(0x8b,true,op,0,&index,tripled<0?0:3)||op.registers||op.base!=rows||index!=tripled||
       op.displacement!=16||!sentinel(c,op.reg)||!c.branch(5,origin,finished)||finished!=empty)return false;
    if(tripled<0)return true;
    return c.op(0x8b,true,op,0,&index,3)&&op.base==rows&&index==tripled&&!op.displacement;
}

struct Manager {
    uintptr_t tls=0;
    uint32_t slot=0;
    bool conflict=false;
    void observe(uintptr_t index,uint32_t offset){
        if(tls&&(index!=tls||offset!=slot))conflict=true;
        tls=index;slot=offset;
    }
};

// The Windows x64 TLS vector is accessed through GS:[0x58]. The client
// module index and the manager offset are both operands of the lookup.
template<class Visit>
void observe(CodeView view,size_t start,size_t tlsRead,Visit visit){
    CodeCursor c{view.bytes,start};
    ClientOperand slot{},op{};
    if(!c.op(0x8b,false,slot)||slot.base!=-1)return;
    const auto index=c.global(view.rva,slot);
    if(!index||(index&3)||!slot.reg)return;
    int key=0;
    if(c.at<tlsRead){
        if(c.op(0x8d,true,op)){
            if(op.registers||op.reg!=8||op.base!=4||op.displacement<=0)return;
            key=op.displacement;
        }else if(!c.op(0x33,false,op)||!op.registers||op.base!=op.reg||op.reg==slot.reg)return;
    }
    if(c.at!=tlsRead)return;
    c.at+=9;
    if(key&&!c.field(0x89,true,1,4,key))return;
    int displacement=-1;
    uint32_t offset=0;
    for(unsigned n=0;n<4;++n){
        if(c.op(0x33,false,op)){
            if(!op.registers||op.base!=op.reg||op.reg==slot.reg||op.reg==displacement)return;
        }else if(displacement<0&&c.literal(displacement,offset)){
            if(!offset||(offset&7)||offset>=0x100000||displacement==slot.reg||!displacement)return;
        }else break;
    }
    int scaled=-1,other=-1;
    if(displacement<0||!c.op(0x8b,true,op,0,&scaled,3)||op.base!=0||scaled!=slot.reg||op.displacement)return;
    const int block=op.reg;
    if(block==displacement||(key&&!c.copy(false,2,1)))return;
    if(!c.op(0x8b,true,op,0,&other)||op.displacement||
       !((op.base==block&&other==displacement)||(other==block&&op.base==displacement)))return;
    visit(c,op.reg,index,offset);
}

template<class Visit>
void managers(CodeView view,Visit visit){
    forOpcode(view,std::string_view{"\x65\x48\x8b\x04\x25\x58\x00\x00\x00",9},[&](uintptr_t address){
        const auto at=address-view.rva;
        for(auto p=at>12?at-12:0;p+6<=at;++p)observe(view,p,at,visit);
    });
}

inline bool listCalls(CodeCursor c,int manager,uintptr_t origin,const ListProof::Walk& walk){
    uintptr_t first=0,step=0,end=0;
    ClientOperand inc{};
    if(!c.field(0x8d,true,1,manager,0x138)||!c.call(origin,first)||first!=walk.first||
       !c.registers(0x85,true,0,0)||!c.branch(4,origin,end))return false;
    ListProof::alignment(c);
    return c.copy(true,2,0)&&c.field(0x8d,true,1,manager,0x138)&&c.op(0xff,false,inc)&&inc.registers&&
        inc.reg==0&&c.call(origin,step)&&step==walk.step;
}

inline bool bucketAddress(CodeView view,uintptr_t target){
    CodeCursor c{view.bytes,target-view.rva};
    int key=0,src=0,scaled=0;
    ClientOperand triple{},rows{},result{};
    return c.move(false,key,src)&&src==2&&key!=1&&c.op(0x8d,true,triple,0,&scaled,1)&&
        !triple.displacement&&triple.base==key&&scaled==key&&triple.reg!=1&&
        c.op(0x8b,true,rows)&&!rows.registers&&rows.base==1&&rows.displacement==8&&rows.reg!=triple.reg&&
        c.op(0x8d,true,result,0,&scaled,3)&&result.reg==0&&!result.displacement&&
        result.base==rows.reg&&scaled==triple.reg&&c.byte(0xc3);
}

// A GUID lookup masks the hash, addresses a bucket of 24 bytes, then calls
// the same First and Next helpers as the transport walk.
inline bool guidLookup(CodeView view,CodeView reader,const ListProof::Walk& walk){
    unsigned matches=0;
    for(size_t p=0;p<reader.bytes.size();++p){
        CodeCursor c{reader.bytes,p};
        ClientOperand mask{},key{},link{},advance{};
        uintptr_t miss=0,slot=0,first=0,next=0;
        int node=0,src=0,index=0;
        if(!c.op(0x8b,false,mask)||mask.registers||mask.base!=1||mask.displacement!=0x40||
           !c.registers(0x83,false,7,mask.reg)||!c.byte(0xff)||!c.branch(4,reader.rva,miss)||
           !c.op(0x23,false,key)||!key.registers||key.reg!=mask.reg||key.reg!=2||
           !c.registers(0x83,true,0,1)||!c.byte(0x28)||!c.call(reader.rva,slot)||!bucketAddress(view,slot)||
           !c.copy(true,1,0)||!c.op(0x8b,true,link)||link.registers||link.base||link.displacement||
           !preservedRegister(link.reg)||!c.call(reader.rva,first)||first!=walk.first||
           !c.move(true,node,src)||!preservedRegister(node)||src||node==link.reg||
           !c.registers(0x85,true,0,0)||!c.branch(4,reader.rva,miss)||!c.op(0x8d,true,advance,0,&index)||
           advance.reg!=1||advance.displacement||advance.base!=node||index!=link.reg||!c.call(reader.rva,next))continue;
        if(next==walk.next)++matches;
    }
    return matches==1;
}

template<class FunctionBody>
Manager calledObjects(CodeView view,ImageRange data,const ListProof::Walk& walk,FunctionBody body){
    Manager list,lookup;
    unsigned lists=0,lookups=0;
    managers(view,[&](CodeCursor c,int manager,uintptr_t index,uint32_t offset){
        if(!data.contains(index,4))return;
        if(listCalls(c,manager,view.rva,walk)){list.observe(index,offset);++lists;}
        int saved=0,src=0;
        uintptr_t find=0,miss=0,remove=0;
        if(!c.copy(true,1,manager)||!c.call(view.rva,find)||!c.move(true,saved,src)||src||!preservedRegister(saved)||
           !c.registers(0x85,true,0,0)||!c.branch(4,view.rva,miss)||!c.copy(true,2,0)||
           !c.field(0x8d,true,1,manager,0x138)||!c.call(view.rva,remove)||!c.registers(0x85,false,0,0)||
           !guidLookup(view,view.slice(body(find)),walk))return;
        lookup.observe(index,offset);++lookups;
    });
    if(lists!=1||lookups!=1||list.tls!=lookup.tls||list.slot!=lookup.slot)return {};
    return list;
}
} // namespace ObjectProof

} // namespace NorthlightTideglassX64
