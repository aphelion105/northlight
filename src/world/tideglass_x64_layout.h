#pragma once
#include "world_context_x64_layout.h"
#include "tideglass_x64_object_layout.h"
#include "tideglass_x64_materials.h"

namespace NorthlightTideglassX64 {
using NorthlightX64World::ImageRange;
using NorthlightX64World::CodeView;

// Tideglass inputs are identified independently. For example, an unrecognized
// texture binding must not invalidate the verified camera depth or the ships.
struct WaterLayout {
    uintptr_t cameraType=0,cameraDepth=0,liquidTypes=0,liquidSettings=0,transportList=0,shipVtable=0;
    uintptr_t liquidRows=0,cameraStatus=0;
    uintptr_t zone=0,subzone=0;   // the player's zone and its child area, both AreaTable ids
    bool liquid=false,materials=false,ships=false;
    // Whether the ship type part's Move proves the owner, route time and world matrix offsets.
    bool poses=false;
    // The GO type 11 transport type part (static boats and lifts) shares the ship's fields.
    // Admit the vtable only after checking the corresponding Move function.
    uintptr_t transportVtable=0;
    bool transports=false;
    // The object manager sits in the main thread's TLS block (TLS index global, slot offset). Its object
    // hash table (at the manager) holds the transports the server moves: with no client route they never
    // join the transport list. The host admits it once the TLS index is the image's own.
    uintptr_t tlsIndex=0;
    uint32_t managerSlot=0;
    bool objects=false;
};

namespace LiquidProof {
using namespace NorthlightX64World;

// SceneCamLiquidStatus writes the depth only when RCX is non-null and
// always returns the camera's liquid type in EAX.
struct CameraLiquid { uintptr_t function=0,depth=0,type=0; };
inline CameraLiquid cameraStatus(CodeView code,ImageRange data){
    CameraLiquid result;
    bool duplicate=false;
    forOpcode(code,"\x48\x85\xc9",[&](uintptr_t address){
        CodeCursor c{code.bytes,address-code.rva+3};
        ClientOperand load{},store{};
        uintptr_t getType=0;
        if(!c.branch(4,code.rva,getType)||!c.op(0x0f10,false,load,0xf3))return;
        const auto depth=c.global(code.rva,load);
        if(!c.op(0x0f11,false,store,0xf3)||store.registers||store.base!=1||
           store.displacement||store.reg!=load.reg||code.rva+c.at!=getType||
           !c.op(0x8b,false,load)||load.reg!=0)return;
        const auto type=c.global(code.rva,load);
        if(!c.byte(0xc3)||type==depth||((type|depth)&3)||!data.contains(type,4)||!data.contains(depth,4))return;
        if(result.function)duplicate=true;
        result={address,depth,type};
    });
    return duplicate?CameraLiquid{}:result;
}

// GetZonePVPInfo first indexes AreaTable with the child area and then
// retries with the zone. Both indices subtract the same minimum and are
// compared to the same range. Verify the table and flag access as well.
inline bool areaPair(CodeCursor c,uintptr_t origin,ImageRange data,uintptr_t& zone,uintptr_t& child){
    ClientOperand min{},sub{},max{},rows{},entry{},flags{},parent{},set{};
    if(!c.op(0x8b,false,min)||min.base!=-1)return false;
    const auto minimum=c.global(origin,min);
    int dst=0,src=0,flag=0;
    uint32_t invalid=0;
    if(!c.move(true,dst,src)||!preservedRegister(dst)||src!=1||
       !c.op(0x8b,false,sub)||sub.base!=-1)return false;
    const auto area=c.global(origin,sub);
    if(!c.literal(flag,invalid)||invalid!=UINT32_MAX||!c.op(0x8b,false,max)||
       c.global(origin,max)+4!=minimum||!data.contains(minimum-4,8)||
       !c.registers(0x2b,false,sub.reg,min.reg)||!c.op(0x8b,true,rows)||
       !data.contains(c.global(origin,rows),8)||!c.registers(0x2b,false,max.reg,min.reg)||
       !c.registers(0x3b,false,sub.reg,max.reg))return false;
    uintptr_t lookup=0,skip=0,absent=0;
    int index=0;
    if(!c.branch(6,origin,lookup)||!c.registers(0x33,false,sub.reg,sub.reg)||
       !c.jump(origin,skip)||origin+c.at!=lookup||!c.op(0x8b,true,entry,0,&index,3)||
       entry.base!=rows.reg||index!=sub.reg||entry.displacement||!c.registers(0x85,true,entry.reg,entry.reg)||
       !c.branch(4,origin,absent)||!c.op(0x8b,false,flags)||flags.registers||flags.base!=entry.reg||
       flags.reg!=flag||flags.displacement!=16||skip!=absent||origin+c.at!=skip)return false;
    ClientOperand clear{};
    if(!c.op(0x33,false,clear)||!clear.registers||clear.reg!=clear.base||
       !c.registers(0x85,true,entry.reg,entry.reg)||!c.op(0x8b,false,parent))return false;
    const auto fallback=c.global(origin,parent);
    if(!c.op(0x0f95,false,set)||!set.registers||set.base!=clear.reg||
       !c.registers(0x2b,false,parent.reg,min.reg)||!c.registers(0x3b,false,parent.reg,max.reg)||
       !c.branch(6,origin,lookup)||!data.contains(area,4)||!data.contains(fallback,4)||
       fallback==area||((area|fallback)&3))return false;
    zone=fallback;child=area;
    return true;
}

inline void areas(CodeView reader,ImageRange data,WaterLayout& out){
    uintptr_t zone=0,child=0;
    unsigned matches=0;
    for(size_t p=0;p<reader.bytes.size();++p){
        if(areaPair({reader.bytes,p},reader.rva,data,zone,child))++matches;
    }
    if(matches==1){out.zone=zone;out.subzone=child;}
}
// Prove that the two adjacent bounds belong to the same indexed lookup.
// Compilers can subtract the minimum directly from memory or cache it first.
struct Record { int maximum=0,minimum=0,rows=0; };
inline Record recordReader(CodeView code,uintptr_t function){
    if(!ImageRange{code.rva,code.bytes.size()}.contains(function,1))return {};
    CodeCursor c{code.bytes,function-code.rva};
    ClientOperand a{},b{},rows{},index{};
    if(!c.op(0x8b,false,a)||a.registers||a.base!=1)return {};
    int minimum=0,maximum=0;
    uintptr_t reject=0,success=0;
    if(c.registers(0x3b,false,2,a.reg)){
        // Signed range checks and a sign-extended row index.
        uintptr_t above=0;
        if(!c.branch(12,code.rva,reject)||!c.op(0x3b,false,b)||b.registers||b.base!=1||b.reg!=2||
           !c.branch(15,code.rva,above)||above!=reject||!c.registers(0x2b,false,2,a.reg))return {};
        minimum=a.displacement;maximum=b.displacement;
    }else{
        int range=0;
        if(c.registers(0x2b,false,2,a.reg)){
            if(!c.op(0x8b,false,b)||b.registers||b.base!=1||!c.registers(0x2b,false,b.reg,a.reg))return {};
            minimum=a.displacement;maximum=b.displacement;range=b.reg;
        }else{
            ClientOperand rhs{};
            if(!c.op(0x2b,false,b)||b.registers||b.base!=1||b.reg!=a.reg||
               !c.op(0x2b,false,rhs)||rhs.registers||rhs.base!=1||rhs.reg!=2||rhs.displacement!=b.displacement)return {};
            maximum=a.displacement;minimum=b.displacement;range=a.reg;
        }
        if(!c.registers(0x3b,false,2,range)||!c.branch(6,code.rva,success)||
           !c.registers(0x33,false,0,0)||!c.byte(0xc3)||code.rva+c.at!=success)return {};
    }
    int key=-1;
    if(maximum>=0||maximum< -4096||minimum!=maximum+4||!c.op(0x8b,true,rows)||
       rows.registers||rows.base!=1||rows.displacement<8||rows.displacement>4096||
       (rows.displacement&7)||(reject&&!c.registers(0x63,true,2,2))||
       !c.op(0x8b,true,index,0,&key,3)||index.reg!=0||index.base!=rows.reg||index.displacement||key!=2||
       !c.byte(0xc3))return {};
    if(reject&&(code.rva+c.at!=reject||!c.registers(0x33,false,0,0)||!c.byte(0xc3)))return {};
    return {maximum,minimum,rows.displacement};
}

// The water service copies flags, sound bank and material id from the
// same row into consecutive fields of its result.
inline bool exportedRow(CodeView view){
    unsigned matches=0;
    forOpcode(view,"\x8b",[&](uintptr_t address){
        const auto start=address-view.rva;
        if(view.bytes.size()-start<3||uint8_t(view.bytes[start+2])!=0x10)return;
        CodeCursor c{view.bytes,start};
        ClientOperand before{},after{};
        int row=-1,result=-1;
        constexpr int fields[]={0x10,0x14,0x40};
        for(int i=0;i<3;++i){
            if(!c.op(0x8b,false,before)||before.registers||before.displacement!=fields[i]||
               !c.op(0x89,false,after)||after.registers||after.reg!=before.reg||after.displacement!=12+4*i)return;
            if(!i){row=before.base;result=after.base;}
            if(before.base!=row||after.base!=result||row==result||!preservedRegister(result))return;
        }
        ++matches;
    });
    return matches==1;
}

// A client exposing the water service may use the record reader directly.
// Resolve the bounds and row pointer relative to the interface it passes.
inline void exportedLiquid(CodeView view,ImageRange data,WaterLayout& out){
    if(!out.cameraStatus)return;
    uintptr_t table=0,rows=0;
    unsigned matches=0;
    forOpcode(view,"\xe8",[&](uintptr_t at){
        if(view.follow(at)!=out.cameraStatus)return;
        CodeCursor c{view.bytes,at-view.rva+5};
        ClientOperand zero{},arg{};
        int dst=0,src=0;
        uintptr_t miss=0,read=0;
        if(!c.op(0x33,false,zero)||!zero.registers||zero.reg!=zero.base||!preservedRegister(zero.reg)||
           !c.move(false,dst,src)||!preservedRegister(dst)||dst==zero.reg||src||
           !c.registers(0x85,false,0,0)||!c.branch(4,view.rva,miss)||!c.copy(false,2,0)||
           !c.op(0x8d,true,arg)||arg.reg!=1)return;
        const auto iface=c.global(view.rva,arg);
        if(!iface||(iface&7)||!c.call(view.rva,read)||!c.move(true,dst,src)||!preservedRegister(dst)||src||
           !c.registers(0x85,true,0,0)||!c.branch(4,view.rva,miss)||!c.field(0x39,false,zero.reg,0,0x30))return;
        const auto offsets=recordReader(view,read);
        if(!offsets.rows||iface<uintptr_t(-offsets.maximum)||!data.contains(iface+offsets.maximum,8)||
           !data.contains(iface+offsets.rows,8))return;
        table=iface+offsets.maximum;
        rows=iface+offsets.rows;
        ++matches;
    });
    if(matches!=1||!exportedRow(view))return;
    out.liquidTypes=table;
    out.liquidRows=rows;
    out.liquid=true;
    const auto bank=MaterialProof::exportedSettings(view,data);
    if(!bank||!MaterialProof::exportedList(view)||!MaterialProof::textureAccess(view)||!MaterialProof::deviceBinding(view))return;
    out.liquidSettings=bank;
    out.materials=true;
}
} // namespace LiquidProof

namespace PoseProof {
using namespace NorthlightX64World;

// The live reader uses owner + 0x2f0 for the 4x4 transform. The compiler
// can address its translation row through either the owner or the matrix.
struct Assignment {
    int part=-1,destination=-1,offset=0;
};
inline Assignment translation(CodeCursor c){
    Assignment result;
    for(int axis=0;axis<3;++axis){
        ClientOperand load{},store{},saved{};
        if(!c.op(0x8b,false,load)||load.registers||load.displacement!=0x38+4*axis||
           !preservedRegister(load.base))return {};
        if(c.op(0x8d,true,saved)&&saved.reg==load.reg)return {};
        if(!c.op(0x89,false,store)||store.registers||store.base<0||store.reg!=load.reg)return {};
        if(!axis)result={load.base,store.base,store.displacement};
        if(result.part!=load.base||result.destination!=store.base||result.offset+4*axis!=store.displacement)return {};
    }
    return result;
}

inline bool positionStores(CodeView move,int part){
    unsigned aliases=0;
    for(size_t p=0;p<move.bytes.size();++p){
        CodeCursor c{move.bytes,p};
        ClientOperand xy{},z{};
        if(c.op(0x8d,true,xy)&&!xy.registers&&xy.base==part&&xy.displacement==0x38&&preservedRegister(xy.reg)){
            aliases|=1u<<xy.reg;continue;
        }
        c.at=p;
        if(!c.op(0x0f11,false,xy,0xf2)||xy.registers||xy.base<0||
           !((xy.base==part&&xy.displacement==0x38)||(!xy.displacement&&(aliases&(1u<<xy.base)))))continue;
        for(auto q=c.at;q<c.at+16&&q<move.bytes.size();++q){
            CodeCursor store{move.bytes,q};
            if(store.op(0x89,false,z)&&!z.registers&&z.base==xy.base&&z.displacement==xy.displacement+8)return true;
        }
    }
    return false;
}

inline bool routeTime(CodeView move,int part,bool ship){
    for(size_t p=0;p<move.bytes.size();++p){
        CodeCursor c{move.bytes,p};
        ClientOperand route{},method{};
        if(!c.op(0x89,false,route)||route.registers||route.base!=part||route.displacement!=0x48)continue;
        if(!ship)return true;
        if(c.op(0xff,false,method)&&!method.registers&&method.reg==2&&method.displacement==0x148)return true;
    }
    return false;
}

inline bool identity(CodeView block,int owner,int matrix){
    unsigned diagonal=0;
    for(size_t p=0;p<block.bytes.size();++p){
        CodeCursor c{block.bytes,p};
        ClientOperand store{};
        uint32_t bits=0;
        if(!(c.op(0xc7,false,store)||c.op(0xc7,true,store))||store.registers||store.reg||
           !c.dword(bits)||bits!=0x3f800000)continue;
        const auto displacement=store.displacement;
        for(int i=0;i<4;++i){
            if((store.base==matrix&&displacement==20*i)||
               (store.base==owner&&displacement==0x2f0+20*i))diagonal|=1u<<i;
        }
    }
    return diagonal==15;
}

inline bool rotation(CodeView block,int owner,int matrix){
    for(size_t p=0;p<block.bytes.size();++p){
        CodeCursor c{block.bytes,p};
        ClientOperand op{};
        int dst=0,src=0;
        uintptr_t target=0;
        if(!c.op(0xff,false,op)||op.registers||op.reg!=2||op.displacement!=0x88||
           !c.move(true,dst,src)||dst!=2||src!=0)continue;
        if(c.move(true,dst,src)){
            if(dst!=1||src!=matrix)continue;
        }else if(!c.op(0x8d,true,op)||op.registers||op.reg!=1||op.base!=owner||op.displacement!=0x2f0)continue;
        if(c.call(block.rva,target)&&c.at==block.bytes.size())return true;
    }
    return false;
}

// Trace the owner from the same type part as the position and route time.
// A moving ship resets to identity. A lift uses the owner's rotation.
inline bool matrixSource(CodeView before,Assignment copy,bool ship){
    const auto length=before.bytes.size();
    for(auto at=length>224?length-224:0;at<length;++at){
        CodeCursor c{before.bytes,at};
        ClientOperand owner{};
        if(!c.op(0x8b,true,owner)||owner.registers||owner.base!=copy.part||owner.displacement!=8)continue;
        const CodeView block{before.bytes.substr(c.at),before.rva+c.at};
        for(auto q=c.at;q<length;++q){
            CodeCursor addr{before.bytes,q};
            ClientOperand op{};
            uint32_t displacement=0;
            int matrix=-1;
            if(addr.op(0x8d,true,op)&&!op.registers&&op.base==owner.reg&&op.displacement==0x2f0)matrix=op.reg;
            else if(addr.registers(0x81,true,0,owner.reg)&&addr.dword(displacement)&&displacement==0x2f0)matrix=owner.reg;
            if(matrix<0)continue;
            if(!((copy.destination==owner.reg&&copy.offset==0x320)||
                 (copy.destination==matrix&&copy.offset==0x30)))continue;
            if(ship?identity(block,owner.reg,matrix):rotation(block,owner.reg,matrix))return true;
        }
    }
    return false;
}

inline bool pose(CodeView move,bool ship){
    for(size_t p=0;p<move.bytes.size();++p){
        const auto copy=translation({move.bytes,p});
        if(copy.part<0||!matrixSource({move.bytes.substr(0,p),move.rva},copy,ship))continue;
        if(positionStores(move,copy.part)&&routeTime(move,copy.part,ship))return true;
    }
    return false;
}

} // namespace PoseProof

inline bool transportPose(CodeView move){return PoseProof::pose(move,false);}

inline void inlineObjects(CodeView view,WaterLayout& out){
    using namespace NorthlightX64World;
    ObjectProof::Manager list,lookup;
    ObjectProof::managers(view,[&](CodeCursor c,int manager,uintptr_t index,uint32_t offset){
        if(ObjectProof::visible(c,manager,view.rva))list.observe(index,offset);
        if(ObjectProof::buckets(c,manager,view.rva))lookup.observe(index,offset);
    });
    if(!list.tls||list.conflict||lookup.conflict||list.tls!=lookup.tls||list.slot!=lookup.slot)return;
    out.tlsIndex=list.tls;
    out.managerSlot=list.slot;
    out.objects=true;
}

inline bool scaleAccessor(std::string_view code){
    using namespace NorthlightX64World;
    CodeCursor c{code,0};
    ClientOperand fields{};
    return c.op(0x8b,true,fields)&&!fields.registers&&fields.base==1&&fields.displacement==0x10&&
        c.field(0x0f10,false,0,fields.reg,0x10,0xf3)&&c.byte(0xc3);
}

// A type part must return its position and speed from the same fields
// checked in Move. The order of the scalar and vector copies may differ.
inline bool positionAccessors(CodeView view,uintptr_t position,uintptr_t speed){
    using namespace NorthlightX64World;
    CodeCursor c{view.bytes,position-view.rva},velocity{view.bytes,speed-view.rva};
    ClientOperand op{};
    int xy=-1,z=-1;
    unsigned stored=0;
    for(int n=0;n<4;++n){
        if(z<0&&c.op(0x8b,false,op)){
            if(op.registers||op.base!=1||op.displacement!=0x40||op.reg==2)return false;
            z=op.reg;
        }else if(xy<0&&c.op(0x0f10,false,op,0xf2)){
            if(op.registers||op.base!=1||op.displacement!=0x38)return false;
            xy=op.reg;
        }else if(z>=0&&c.field(0x89,false,z,2,8))stored|=1;
        else if(xy>=0&&c.field(0x0f11,false,xy,2,0,0xf2))stored|=2;
        else return false;
    }
    return stored==3&&c.copy(true,0,2)&&c.byte(0xc3)&&velocity.field(0x0f10,false,0,1,0x44,0xf3)&&velocity.byte(0xc3);
}

template<class FunctionBody,class Move>
WaterLayout resolveWaterLayout(CodeView view,ImageRange data,ImageRange readOnly,CodeView zoneApi,
                               const NorthlightX64World::Layout& world,FunctionBody body,Move move){
    WaterLayout out{};
    const auto status=LiquidProof::cameraStatus(view,data);
    out.cameraStatus=status.function;
    out.cameraDepth=status.depth;
    out.cameraType=status.type;
    LiquidProof::areas(zoneApi,data,out);
    if(!world.liquidRecordVtable)LiquidProof::exportedLiquid(view,data,out);

    ListProof::Walk walk;
    out.transportList=inlineTransports(view,data);
    if(!out.transportList){
        walk=ListProof::calledTransports(view,data);
        out.transportList=walk.list;
    }
    if(!out.transportList)return out;
    out.shipVtable=world.shipVtable?world.shipVtable:ListProof::constructor(view,readOnly,true);
    if(!out.shipVtable)return out;
    const auto ship=move(out.shipVtable);
    out.ships=ship.rva!=0;
    out.poses=out.ships&&PoseProof::pose(ship,true);
    if(!out.poses)return out;
    out.transportVtable=world.transportVtable?world.transportVtable:ListProof::constructor(view,readOnly,false);
    if(out.transportVtable==out.shipVtable)out.transportVtable=0;
    out.transports=out.transportVtable&&transportPose(move(out.transportVtable));
    if(walk.first){
        const auto manager=ObjectProof::calledObjects(view,data,walk,body);
        out.tlsIndex=manager.tls;
        out.managerSlot=manager.slot;
        out.objects=manager.tls!=0;
    }else inlineObjects(view,out);
    return out;
}
}
