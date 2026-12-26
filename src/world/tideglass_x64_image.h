#pragma once
#include "tideglass_x64_layout.h"
#include "world_context_x64_image.h"

namespace NorthlightTideglassX64 {

namespace LiquidProof {

// Both database interfaces are identified by their RTTI. Locate the static
// object by the two vtable assignments, including the displacement recorded
// in the secondary complete-object locator.
inline uintptr_t objectFor(CodeView view,ImageRange data,uintptr_t primary,uintptr_t secondary,uintptr_t offset){
    if(!primary||!secondary||primary==secondary||!offset)return 0;
    uintptr_t result=0;
    unsigned matches=0;
    forOpcode(view,"\x8d",[&](uintptr_t at){
        if(at==view.rva||view.rip(at,2,6)!=primary)return;
        CodeCursor c{view.bytes,at-view.rva-1};
        ClientOperand op{};
        if(!c.op(0x8d,true,op)||op.base!=-1)return;
        uintptr_t values[16]{},object=0;
        values[op.reg]=primary;
        for(unsigned n=0;n<12;++n){
            if(c.op(0x89,true,op)){
                const auto slot=c.global(view.rva,op);
                if(!data.contains(slot,8)||(slot&7))return;
                if(values[op.reg]==primary&&!object)object=slot;
                else if(values[op.reg]==secondary&&object&&slot==object+offset){
                    ++matches;result=object;return;
                }else return;
            }else if(c.op(0x8d,true,op)){
                values[op.reg]=c.global(view.rva,op);
            }else if(!(c.op(0x0f57,false,op)||c.op(0x0f7f,false,op,0x66)||c.byte(0x90)))return;
        }
    });
    return matches==1?result:0;
}

// The row decoder reads a four-byte flags field followed by a four-byte
// sound bank. Require the same reader and row base at both calls.
inline bool fieldRead(CodeCursor& c,uintptr_t origin,int field,int& row,uintptr_t& target){
    ClientOperand op{};
    if(!c.op(0x8d,true,op)||op.registers||op.reg!=2||op.base<0||op.displacement!=field||
       (row>=0&&row!=op.base))return false;
    row=op.base;
    bool size=false,source=false;
    for(unsigned n=0;n<10;++n){
        int reg=0,src=0;
        uint32_t width=0;
        if(c.literal(reg,width)){
            if(reg!=8||width!=4||size)return false;
            size=true;
        }else if(c.move(true,reg,src)){
            if(reg!=1||source||!preservedRegister(src))return false;
            source=true;
        }else if(c.op(0x89,false,op)||c.op(0x89,true,op)){
            if(op.registers||op.base!=4)return false;
        }else if(!c.registers(0x33,false,9,9)){
            return size&&source&&c.call(origin,target);
        }
    }
    return false;
}
inline bool rowFields(CodeView reader,ImageRange text){
    unsigned matches=0;
    for(size_t p=0;p<reader.bytes.size();++p){
        CodeCursor c{reader.bytes,p};
        int row=-1;
        uintptr_t flags=0,sound=0;
        ClientOperand next{};
        if(fieldRead(c,reader.rva,16,row,flags)&&fieldRead(c,reader.rva,20,row,sound)&&flags==sound&&
           text.contains(sound,1)&&c.op(0x8d,true,next)&&!next.registers&&next.reg==2&&
           next.base==row&&next.displacement==24)++matches;
    }
    return matches==1;
}

template<class Functions>
bool loadsRows(CodeView view,CodeView loader,const Functions& functions){
    const ImageRange text{view.rva,view.bytes.size()};
    unsigned matches=0;
    for(size_t p=0;p<loader.bytes.size();++p){
        CodeCursor c{loader.bytes,p};
        ClientOperand size{},item{},block{},extra{};
        int index=0,dst=0,src=0;
        uint32_t stride=0;
        uintptr_t init=0,read=0;
        if(!c.op(0x69,true,size)||!size.registers||!preservedRegister(size.reg)||!c.dword(stride)||stride!=216||
           !c.op(0x8d,true,item,0,&index)||item.reg!=1||item.displacement||
           (item.base!=size.reg&&index!=size.reg)||!c.call(loader.rva,init)||!text.contains(init,1)||
           !c.op(0x8b,true,block)||block.registers||block.reg!=1||block.base<0||block.displacement<=0||
           !c.move(true,dst,src)||dst!=2||!preservedRegister(src)||!c.op(0x8b,true,extra)||
           extra.registers||extra.reg!=8||extra.base!=block.base||!c.registers(0x03,true,1,size.reg)||
           !c.call(loader.rva,read))continue;
        if(rowFields(view.slice(functions.body(read)),text))++matches;
    }
    return matches==1;
}

// Independent users of the camera liquid ID must consume either this
// interface or this exact set of inlined min/max and row references.
inline bool cameraLookup(CodeView view,uintptr_t status,uintptr_t record,uintptr_t iface,uintptr_t table,uintptr_t rows){
    if(!status)return false;
    bool found=false;
    forOpcode(view,"\xe8",[&](uintptr_t at){
        if(found||view.follow(at)!=status)return;
        unsigned bounds=0;
        for(size_t p=at-view.rva+5;p<at-view.rva+96&&p<view.bytes.size();++p){
            CodeCursor c{view.bytes,p};
            ClientOperand op{};
            uintptr_t callee=0;
            if(c.op(0x8d,true,op)){
                if(op.reg==1&&c.global(view.rva,op)==iface&&c.call(view.rva,callee)&&callee==record){
                    found=true;return;
                }
            }else if(c.op(0x8b,true,op)){
                const auto target=c.global(view.rva,op);
                if(target==rows)bounds|=4;
                if(target==table+4)bounds|=2;
            }else if(c.op(0x8b,false,op)||c.op(0x3b,false,op)||c.op(0x2b,false,op)){
                const auto target=c.global(view.rva,op);
                if(target==table)bounds|=1;
                if(target==table+4)bounds|=2;
            }else if(bounds==7&&c.op(0x39,false,op)&&!op.registers&&op.base>=0&&op.displacement==0x30){
                found=true;return;
            }
        }
    });
    return found;
}

template<class Functions>
void liquidTable(CodeView view,CodeView loader,uintptr_t record,ImageRange data,const Layout& world,
                 const Functions& functions,uintptr_t status,WaterLayout& out){
    const auto object=objectFor(view,data,world.liquidDbVtable,world.liquidRecordVtable,world.liquidRecordOffset);
    const auto fields=recordReader(view,record);
    if(!object||!fields.rows||uintptr_t(-fields.maximum)>world.liquidRecordOffset)return;
    const auto iface=object+world.liquidRecordOffset;
    const auto table=iface+fields.maximum,rows=iface+fields.rows;
    if((table&7)||!data.contains(table,8)||!data.contains(rows,8)||
       !loadsRows(view,loader,functions)||!cameraLookup(view,status,record,iface,table,rows))return;
    out.liquidTypes=table;
    out.liquidRows=rows;
    out.liquid=true;
}

} // namespace LiquidProof

template<class ReadOnlyString>
void liquidMaterials(CodeView view,ImageRange data,ReadOnlyString named,WaterLayout& out){
    const auto settings=MaterialProof::settingsBank(view,data,named);
    if(!settings||!MaterialProof::textureLists(view)||!MaterialProof::textureAccess(view)||
       !MaterialProof::deviceBinding(view))return;
    out.liquidSettings=settings;
    out.materials=true;
}

template<class Reader>
WaterLayout inspectWaterLayout(const NorthlightX64World::VerifiedImage& image,Reader get){
    const auto base=image.world.base;
    const auto& world=image.world.layout;
    if(!base)return {};
    std::unique_ptr<char[]> code(new(std::nothrow) char[image.text.size]);
    if(!code||!get(base+image.text.rva,code.get(),image.text.size))return {};
    const CodeView view{{code.get(),image.text.size},image.text.rva};
    const NorthlightX64World::ImageFunctions<Reader> functions{base,image.text,image.readOnly,image.exceptions,get};
    const auto method=[&](uintptr_t vtable,unsigned slot)->uintptr_t{
        uint64_t address=0;
        return image.readOnly.contains(vtable,(slot+1)*8)&&get(base+vtable+slot*8,&address,sizeof address)&&
            image.text.contains(address-base,1)?address-base:0;
    };
    const auto move=[&](uintptr_t vtable)->CodeView{
        if(!positionAccessors(view,method(vtable,22),method(vtable,25)))return {};
        return view.slice(functions.body(method(vtable,35)));
    };
    auto out=resolveWaterLayout(view,image.data,image.readOnly,view.slice(functions.body(world.zoneFunction)),
        world,[&](uintptr_t start){return functions.body(start);},move);
    if(out.cameraType&&!out.liquid&&world.liquidDbVtable){
        const auto db=world.liquidDbVtable;
        const auto load=view.slice(functions.body(method(db,3)));
        LiquidProof::liquidTable(view,load,method(world.liquidRecordVtable,1),image.data,world,
                                 functions,out.cameraStatus,out);
        if(out.liquid)liquidMaterials(view,image.data,[&](uintptr_t address,const auto& name){
            char actual[sizeof name];
            return image.readOnly.contains(address,sizeof name)&&get(base+address,actual,sizeof name)&&
                !std::memcmp(name,actual,sizeof name);
        },out);
    }
    out.objects=out.poses&&out.objects&&image.tlsIndex&&image.tlsIndex==out.tlsIndex;
    return out;
}
} // namespace NorthlightTideglassX64
