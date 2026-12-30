#pragma once
#include "world_context_x64_layout.h"

namespace NorthlightX64World {
namespace MatrixProof {

// Called copies move all sixteen words between the two argument pointers.
inline bool matrixCopy(CodeView code,uintptr_t copy){
    if(!ImageRange{code.rva,code.bytes.size()}.contains(copy,1))return false;
    CodeCursor c{code.bytes,copy-code.rva};
    for(int i=0;i<16;++i){
        ClientOperand load{},store{};
        if(!c.op(0x8b,false,load)||load.registers||load.base!=2||load.displacement!=i*4||
           load.reg==1||load.reg==2||!c.op(0x89,false,store)||store.registers||store.base!=1||
           store.displacement!=i*4||store.reg!=load.reg)return false;
    }
    int dst=0,src=0;
    return c.move(true,dst,src)&&dst==0&&src==1&&c.byte(0xc3);
}

// A 3D position copied as XY and Z followed by a separate scalar update.
inline uintptr_t originAt(CodeCursor c,uintptr_t origin,ImageRange data){
    ClientOperand xy{},store{},z{},scalar{};
    if(!c.op(0x0f10,false,xy,0xf2)||xy.registers||xy.base<0||xy.displacement||
       !c.op(0x0f11,false,store,0xf2)||store.reg!=xy.reg)return 0;
    const auto position=c.global(origin,store);
    if(!data.contains(position,12)||(position&3)||!c.op(0x8b,false,z)||z.registers||
       z.base!=xy.base||z.displacement!=8||!c.op(0x89,false,store)||store.reg!=z.reg||
       c.global(origin,store)!=position+8||!c.op(0x0f10,false,scalar,0xf3)||
       scalar.registers||scalar.base<0||scalar.displacement||
       !c.op(0x0f11,false,store,0xf3)||store.reg!=scalar.reg||store.base!=-1)return 0;
    return position;
}

inline uintptr_t destination(CodeCursor& cursor,uintptr_t origin,int& reg){
    ClientOperand op{};
    if(!cursor.op(0x8d,true,op))return 0;
    reg=op.reg;
    return cursor.global(origin,op);
}

// The inlined copy skips a self-assignment, then moves four float4 rows.
// After row zero the compiler can fold the index back into a SIB address.
inline bool copyRows(CodeCursor& c,uintptr_t origin,int dst,uintptr_t global,int src,
                     int device=-1,int index=-1,int stack=0){
    uintptr_t end=0;
    if(!c.registers(0x3b,true,dst,src)||!c.branch(4,origin,end))return false;
    for(int row=0;row<4;++row){
        ClientOperand load{},store{};
        int indexed=-1;
        if(!c.op(0x0f10,false,load,0,&indexed)||load.registers)return false;
        if(indexed>=0){
            // With scale one, [device+offset] and [offset+device] are equivalent.
            if(!((indexed==index&&load.base==device)||(indexed==device&&load.base==index))||
               load.displacement!=stack+16*row)return false;
        }else if(load.base!=src||load.displacement!=row*16)return false;
        if(!c.op(0x0f11,false,store)||store.reg!=load.reg||c.global(origin,store)!=global+row*16)return false;
    }
    return origin+c.at==end;
}

// Track the operands of the translated view row. A compiler can keep the
// four rows in registers for a math helper, or fold them into MULPS/ADDPS.
// In the latter case the only valid store is x*row0 + y*row1 + z*row2 + row3.
// Unrelated loads (e.g. identity-matrix constants) overwrite the old value.
inline bool vectorTranslation(CodeCursor c,uintptr_t origin,uintptr_t view){
    enum Kind { Unknown,Scalar,Broadcast,Row,Sum };
    struct Value {Kind kind;unsigned mask;};
    Value xmm[16]{};
    const auto source=[&](const ClientOperand& op)->Value{
        if(op.registers)return xmm[op.base];
        const auto offset=c.global(origin,op)-view;
        if(offset>48||(offset&15))return {Unknown,0};
        return {Row,1u<<(offset/16)};
    };
    const auto terms=[](Value v)->unsigned{
        return (v.kind==Sum||(v.kind==Row&&v.mask==8))?v.mask:0;
    };
    bool arithmetic=false;
    for(unsigned n=0;n<32;++n){
        ClientOperand op{};
        if(c.op(0x0f10,false,op,0xf3)){ // MOVSS from the returned position
            if(op.registers||op.base||op.displacement<0||op.displacement>8||(op.displacement&3))return false;
            xmm[op.reg]={Scalar,1u<<(op.displacement/4)};
        }else if(c.op(0x0fc6,false,op)){ // SHUFPS broadcasts a component
            if(!op.registers||!c.byte(0)||op.base!=op.reg||xmm[op.reg].kind!=Scalar)return false;
            xmm[op.reg].kind=Broadcast;
        }else if(c.op(0x0f10,false,op)||c.op(0x0f28,false,op)||c.op(0x0f6f,false,op,0x66)){
            // MOVUPS, MOVAPS and MOVDQA all copy 128 bits. Interleaved
            // constant loads must invalidate any partial sum in the destination.
            xmm[op.reg]=source(op);
        }else if(c.op(0x0f59,false,op)){
            const auto a=xmm[op.reg],b=source(op);
            if(a.mask!=b.mask||!((a.kind==Broadcast&&b.kind==Row)||(a.kind==Row&&b.kind==Broadcast)))return false;
            xmm[op.reg]={Sum,a.mask};
            arithmetic=true;
        }else if(c.op(0x0f58,false,op)){
            const auto a=terms(xmm[op.reg]),b=terms(source(op));
            if(!a||!b||(a&b))return false;
            xmm[op.reg]={Sum,a|b};
            arithmetic=true;
        }else if(c.op(0x0f11,false,op)||c.op(0x0f29,false,op)){
            if(op.registers){xmm[op.base]=xmm[op.reg];continue;}
            if(op.base==4||op.base==5)continue; // independent stack spills
            return c.global(origin,op)==view+48&&terms(xmm[op.reg])==15;
        }else{
            // A math helper can take the fully prepared inputs. Never
            // accept a partially reduced expression or cross a branch.
            uintptr_t target=0;
            if(arithmetic||!c.call(origin,target)||!target)return false;
            unsigned rows=0,axes=0;
            for(const auto& v:xmm){
                if(v.kind==Row)rows|=v.mask;
                if(v.kind==Broadcast)axes|=v.mask;
            }
            return rows==15&&axes==7;
        }
    }
    return false;
}

inline bool translation(CodeView update,size_t start,uintptr_t position,uintptr_t view,int viewReg){
    unsigned matches=0;
    forOpcode(update,"\x48\x8d\x0d",[&](uintptr_t address){
        if(address-update.rva<start||update.rip(address,3,7)!=position)return;
        CodeCursor c{update.bytes,address-update.rva+7};
        uintptr_t target=0;
        if(!c.call(update.rva,target))return;
        if(vectorTranslation(c,update.rva,view)){++matches;return;}
        int dst=0,src=0;
        if(!c.move(true,dst,src)||dst!=2||src!=0)return;
        if(viewReg>=0){
            if(!c.move(true,dst,src)||dst!=1||src!=viewReg)return;
        }else if(destination(c,update.rva,dst)!=view||dst!=1)return;
        if(c.call(update.rva,target))++matches;
    });
    return matches==1;
}

inline bool copies(CodeView code,CodeView update,CodeCursor c,int device,ImageRange data,const Layout& layout,
                   uintptr_t position,uintptr_t& view,uintptr_t& projection){
    int viewReg=-1,projReg=-1;
    view=destination(c,update.rva,viewReg);
    const bool inlined=view!=0;
    ClientOperand slot{},address{};
    if(!c.op(0x8b,false,slot)||slot.registers||slot.base!=device||slot.displacement!=int(layout.viewSlot)||
       !c.op(0x8d,true,address)||address.registers||address.base!=device||
       address.displacement!=int(layout.viewStack)||address.reg==slot.reg||slot.reg==device||
       !c.registers(0xc1,true,4,slot.reg)||!c.byte(6))return false;
    if(!inlined){
        view=destination(c,update.rva,viewReg);
        if(!view||viewReg!=1||address.reg!=2)return false;
    }
    if(!c.registers(0x03,true,address.reg,slot.reg))return false;
    ClientOperand logical{};
    if(inlined){
        if(!copyRows(c,update.rva,viewReg,view,address.reg,device,slot.reg,address.displacement)||
           !c.op(0x8d,true,logical)||logical.registers||logical.base!=device||
           logical.displacement<=0||(logical.displacement&3))return false;
        projection=destination(c,update.rva,projReg);
        if(!copyRows(c,update.rva,projReg,projection,logical.reg))return false;
    }else{
        uintptr_t first=0,second=0;
        uint32_t field=0;
        if(!c.call(update.rva,first)||!matrixCopy(code,first)||!c.op(0x8b,true,logical)||
           logical.reg!=2||c.global(update.rva,logical)!=layout.gxDevice)return false;
        projection=destination(c,update.rva,projReg);
        if(projReg!=1||!c.registers(0x81,true,0,2)||!c.dword(field)||!field||(field&3)||field>0x100000||
           !c.call(update.rva,second)||first!=second)return false;
    }
    if(!data.contains(view,64)||!data.contains(projection,64)||(view&3)||(projection&3)||
       ImageRange{view,64}.overlaps({projection,64})||ImageRange{position,12}.overlaps({view,64})||
       ImageRange{position,12}.overlaps({projection,64}))return false;
    return translation(update,c.at,position,view,inlined?viewReg:-1);
}

} // namespace MatrixProof

// CWorldScene::Update copies the camera origin, the current Gx view stack
// entry and the logical projection. Require all three in one unwind range,
// then check the origin used to translate this view. The per-draw decoder
// still checks the camera, translation and projection against the actual draw.
template<class Function>
void resolveRenderMatrices(CodeView code,ImageRange data,Function function,Layout& out){
    out.renderOrigin=out.renderView=out.renderProjection=0;
    unsigned matches=0,candidates=0;
    uintptr_t origin=0,view=0,projection=0;
    forOpcode(code,"\xf2",[&](uintptr_t at){
        if(matches>1||candidates>16)return;
        const auto position=MatrixProof::originAt({code.bytes,at-code.rva},code.rva,data);
        if(!position||++candidates>16)return;
        const auto update=code.slice(function(at));
        forPointerLoad(update,[&](CodeCursor c,int device,uintptr_t address){
            if(address!=out.gxDevice||update.rva+c.at-7<=at)return;
            uintptr_t v=0,p=0;
            if(!MatrixProof::copies(code,update,c,device,data,out,position,v,p))return;
            origin=position;view=v;projection=p;
            ++matches;
        });
    });
    if(matches==1&&candidates<=16){
        out.renderOrigin=origin;out.renderView=view;out.renderProjection=projection;
    }
}
} // namespace NorthlightX64World
