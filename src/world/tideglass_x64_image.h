#pragma once
#include "tideglass_x64_layout.h"
#include "world_context_x64_image.h"

namespace NorthlightTideglassX64 {

// An optimized client may not expose the water host API. Use the named
// LiquidType database's loader and GetRecord instead. The loader allocates
// 216-byte rows and reads four-byte flags and sound bank at +0x10 and +0x14.
template<class Functions>
void liquidTable(CodeView view,CodeView load,uintptr_t getRecord,ImageRange data,const Functions& functions,WaterLayout& out){
    const bool compact=view.matches(getRecord,"\x8b\x41\xf4\x3b\xd0\x7c\x13\x3b\x51\xf0\x7f\x0e\x2b\xd0"
                                               "\x48\x8b\x41\x10\x48\x63\xd2\x48\x8b\x04\xd0\xc3\x33\xc0\xc3");
    const auto record=compact?load.unique(
        "\x48\x63\xc6\x48\x69\xf8\xd8\x00\x00\x00\x4a\x8d\x0c\x07\xe8????\x48\x8b\x4b\x28\x48\x8b\xd5\x4c\x8b\x43\x18\x48\x03\xcf\xe8????"):
        load.unique("\x48\x63\xc7\x48\x69\xf0\xd8\x00\x00\x00\x4a\x8d\x0c\x06\xe8????\x48\x8b\x4b\x30\x48\x8b\xd5\x4c\x8b\x43\x18\x48\x03\xce\xe8????");
    if(!record)return;
    const auto reader=load.follow(record+33);
    const auto read=view.slice(functions(reader));
    if(read.rva!=reader)return;
    const auto row=read.unique(
        "\x48\x8d\x57\x10\x89\x74\x24\x28\x45\x33\xc9\x89\x44\x24\x6c\x41\xb8\x04\x00\x00\x00\x48\x89\x74\x24\x20\x48\x8b\xcb\xe8????"
        "\x48\x8d\x57\x14\x89\x74\x24\x28\x45\x33\xc9\x89\x44\x24\x68\x41\xb8\x04\x00\x00\x00\x48\x89\x74\x24\x20\x48\x8b\xcb\xe8????"
        "\x48\x8d\x57\x18");
    if(!row||view.follow(row+29)!=view.follow(row+63)||!ImageRange{view.rva,view.bytes.size()}.contains(view.follow(row+29),1))return;

    // Identify this particular database via a caller of the camera liquid
    // getter. The secondary database interface and row table both moved
    // when the client added a record-size field.
    uintptr_t lookup=0,table=0,rows=0;
    if(compact){
        lookup=view.unique("\xe8????\x33\xff\x8b\xd8\x85\xc0\x74\x38\x48\x8b\x05????\x3b\xd8\x7c\x1c\x3b\x1d????\x7f\x14"
                           "\x8b\xcb\x2b\xc8\x48\x8b\x05????\x48\x63\xd1\x48\x8b\x34\xd0\xeb\x03\x48\x8b\xf7\x48\x85\xf6\x74\x0c\x39\x7e\x30");
        table=view.rip(lookup+24,2,6);rows=view.rip(lookup+36,3,7);
        if(view.rip(lookup+13,3,7)!=table+4||rows!=table+32)return;
    }else if(view.matches(getRecord,Signature::record)){
        lookup=view.unique("\xe8????\x33\xff\x8b\xf0\x85\xc0\x74\x33\x8b\x15????\x2b\xc2\x8b\x0d????\x2b\xca\x3b\xc1"
                           "\x76\x04\x8b\xdf\xeb\x0d\x8b\xc8\x48\x8b\x05????\x48\x8b\x1c\xc8\x48\x85\xdb\x74\x0c\x39\x7b\x30\x74\x07");
        table=view.rip(lookup+21,2,6);rows=view.rip(lookup+39,3,7);
        if(view.rip(lookup+13,2,6)!=table+4||rows!=table+40)return;
    }else{
        lookup=view.unique(Signature::lookup);
        if(view.follow(lookup+23)!=getRecord||!view.matches(getRecord,
            "\x8b\x41\xec\x3b\xd0\x7c\x13\x3b\x51\xe8\x7f\x0e\x2b\xd0\x48\x8b\x41\x10\x48\x63\xd2\x48\x8b\x04\xd0\xc3\x33\xc0\xc3"))return;
        table=view.rip(lookup+16,3,7)-24;rows=table+40;
    }
    if(!lookup||!view.matches(view.follow(lookup),Signature::status)||table%8||!data.contains(table,8)||!data.contains(rows,8))return;
    out.liquidTypes=table;
    out.liquidRows=rows;
    out.liquid=true;
}

// GetSettings indexes a pointer array. Its allocation path names exactly
// CMaterialSettings, independently of the camera and database signatures.
template<class ReadOnlyString>
void liquidMaterials(CodeView view,ImageRange data,ReadOnlyString named,WaterLayout& out){
    const auto direct=view.unique("\x3b\x1d????\x73\x16\x48\x8b\x05????\x8b?\x48\x8b\x04?\x48\x85\xc0\x0f\x85????");
    uintptr_t settings=0,type=0;
    if(direct){
        if(!view.matches(direct+15,"\x8b\xcb\x48\x8b\x04\xc8")&&!view.matches(direct+15,"\x8b\xd3\x48\x8b\x04\xd0"))return;
        settings=view.rip(direct,2,6)-4;
        if(view.rip(direct+8,3,7)!=settings+8)return;
        if(view.matches(direct+30,"\x48\x8b\x0d????\x48\x85\xc9\x75\x1c\x41\xb8\xfe\xff\xff\xff\x48\x8d\x15????"))
            type=view.rip(direct+48,3,7);
        else if(view.matches(direct+30,"\x41\xb9\xfe\xff\xff\xff\x4c\x8d\x05????\x33\xd2\x48\x8d\x0d????"))
            type=view.rip(direct+36,3,7);
    }else{
        const auto call=view.unique("\x48\x8d\x0d????\xe8????\x3b\xd8\x73\x12\x48\x8b\x05????\x8b\xcb\x48\x8b\x04\xc8"
                                    "\x48\x85\xc0\x75\x7e\x41\xb9\xfe\xff\xff\xff\x8b\xf3\x4c\x8d\x05????");
        if(!call||!view.matches(view.follow(call+7),Signature::count))return;
        settings=view.rip(call,3,7);type=view.rip(call+42,3,7);
        if(view.rip(call+16,3,7)!=settings+8)return;
    }
    if(!data.contains(settings,16)||settings%8||!named(type,".?AVCMaterialSettings@Liquid@@"))return;

    // Two arrays at +0x410 and +0x380, six lists of 24 bytes each,
    // initialized by the same constructor. Also prove both GX texture paths.
    const auto lists=view.unique(
        "\x48\x81\xc1\x10\x04\x00\x00\x4c\x8d\x0d????\xba\x18\x00\x00\x00\x41\xb8\x06\x00\x00\x00\xe8????"
        "\x48\x8d\x8b\x80\x03\x00\x00\x4c\x8d\x0d????\xba\x18\x00\x00\x00\x41\xb8\x06\x00\x00\x00\xe8????");
    const ImageRange text{view.rva,view.bytes.size()};
    if(!lists||view.rip(lists+7,3,7)!=view.rip(lists+37,3,7)||view.follow(lists+25)!=view.follow(lists+55)||
       !text.contains(view.rip(lists+7,3,7),1)||!text.contains(view.follow(lists+25),1))return;
    const bool texture=view.unique("\xf6\x41\x48\x04\x74\x17\x48\x8b\x81\xa0\x00\x00\x00\x48\x85\xc0\x74\x13\xf6\x40\x02\x01"
                                   "\x75\x0d\x48\x8b\x40\x18\xc3\x48\x8b\x81\x80\x00\x00\x00\xc3\x33\xc0\xc3")||view.unique(Signature::texture);
    const bool bind=view.unique("\xff\x10\x4c\x8b\x47\x40\x8b\xd5\x48\x8b\xce\xe8????\x8b\x47\x2c\x4c\x8d\x35")||
        view.unique("\x8b\xd5\x4c\x8b\x47\x40\x48\x8b\x01\xff\x90\x08\x02\x00\x00\x8b\x47\x2c\x4c\x8d\x35")||view.unique(Signature::bind);
    if(!texture||!bind)return;
    out.liquidSettings=settings;
    out.materials=true;
}

// The head and the link offset are separate RIP-relative loads. Observe the
// sentinel checks, type part and Move slot, and require a single list.
inline uintptr_t inlineTransports(CodeView view,ImageRange data){
    const auto move=view.unique(
        "\x48\x8b\x1d????\xf6\xc3\x01\x75\x3c\x48\x85\xdb\x74\x37\x0f\x1f\x40\x00\x0f\x1f\x84\x00\x00\x00\x00\x00"
        "\x48\x8b\x8b\xe0\x02\x00\x00\x44\x8b\xc5\x8b\xd7\x48\x8b\x01\xff\x90\x18\x01\x00\x00"
        "\x48\x8b\x05????\x48\x8b\x5c\x18\x08\xf6\xc3\x01\x75\x05\x48\x85\xdb\x75\xd5");
    if(!move)return 0;
    const auto list=view.rip(move+50,3,7);
    return !(list%8)&&data.contains(list,24)&&view.rip(move,3,7)==list+16?list:0;
}

inline bool inlineShipPose(CodeView move){
    const auto route=move.unique("\x0f\x29\xb4\x24\xa0\x00\x00\x00\x89?\x48\xff\x90\x48\x01\x00\x00");
    const auto owner=move.unique("\x48\x8b\x4f\x08\x8b\x45\xff\xf2\x0f\x10\x45\xf7\xf2\x0f\x11\x47\x38\x89\x47\x40"
                                 "\x48\x8d\xb1\xf0\x02\x00\x00\xf3\x0f\x11\x77\x44");
    const auto translation=move.unique(Signature::translation);
    // The last byte of 1.0f is 0x3f, the pattern wildcard. Compare the literal as a word.
    return route&&owner>route&&translation>owner&&move.matches(translation-6,"\xc7\x06????")&&
        NorthlightX64World::operand<uint32_t>(move.bytes,translation-4-move.rva)==0x3f800000&&
        (move.matches(route+8,"\x89\x5f\x48")||move.matches(route+8,"\x89\x77\x48"));
}

// Independent visible-list and GUID lookup paths must use the same TLS
// index and manager slot. The latter proves the mask and 24-byte slot lists.
inline void inlineObjects(CodeView view,WaterLayout& out){
    const auto visible=view.unique(
        "\x8b\x0d????\x33?\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x33?\xba????\x33\xdb\x48\x8b\x04\xc8\x48\x8b\x14\x02");
    const auto hash=view.unique(
        "\x8b\x15????\x65\x48\x8b\x04\x25\x58\x00\x00\x00\x41\xb8????\x48\x8b\x04\xd0\x49\x8b\x14\x00\x8b\x42\x40\x83\xf8\xff");
    const auto other=hash?0:view.unique(
        "\x8b\x0d????\x65\x48\x8b\x04\x25\x58\x00\x00\x00\xba????\x48\x8b\x04\xc8\x48\x8b\x14\x02\x8b\x42\x40\x83\xf8\xff"
        "\x74\x3c\x23\xc3\x48\x8d\x0c\x40\x48\x8b\x42\x30\x48\x8d\x14\xc8\x4c\x8b\x7a\x10\x41\xf6\xc7\x01\x75\x24");
    if(!visible||(!hash&&!other)||view.rip(visible,2,6)!=view.rip(hash?hash:other,2,6))return;
    if(!view.matches(visible+34,"\x48\x8b\x82\x48\x01\x00\x00\xa8\x01\x75\x24\x48\x85\xc0\x74\x1f\x48\x8b\x8a\x38\x01\x00\x00")&&
       !view.matches(visible+34,"\x48\x8b\x8a\x48\x01\x00\x00\xf6\xc1\x01\x75\x1d\x48\x85\xc9\x74\x18\x48\x8b\x82\x38\x01\x00\x00"))return;
    if(hash&&!view.matches(hash+35,"\x74\x58\x4c\x8b\x4a\x30\x23\xc1\x4c\x8d\x04\x40\x4b\x8b\x44\xc1\x10\xa8\x01\x75\x45\x4f\x8b\x04\xc1")&&
       !view.matches(hash+35,"\x74\x55\x48\x8b\x52\x30\x23\xc1\x4c\x8d\x0c\x40\x4e\x8b\x44\xca\x10\x41\xf6\xc0\x01\x75\x40\x4a\x8b\x14\xca"))return;
    const auto slot=NorthlightX64World::operand<uint32_t>(view.bytes,visible-view.rva+20);
    const auto hashSlot=hash?hash+17:other+16;
    if(slot%8||slot>=0x100000||slot!=NorthlightX64World::operand<uint32_t>(view.bytes,hashSlot-view.rva))return;
    out.tlsIndex=view.rip(visible,2,6);
    out.managerSlot=slot;
    out.objects=true;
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
    auto out=resolveWaterLayout(view.bytes,view.rva,image.data,image.readOnly,[&](uintptr_t start){return functions.body(start);});
    const auto method=[&](uintptr_t vtable,unsigned slot)->uintptr_t{
        uint64_t address=0;
        return image.readOnly.contains(vtable,(slot+1)*8)&&get(base+vtable+slot*8,&address,sizeof address)&&
            image.text.contains(address-base,1)?address-base:0;
    };
    if(out.cameraType&&!out.liquid&&world.liquidDbVtable){
        const auto db=world.liquidDbVtable;
        const auto load=view.slice(functions.body(method(db,3)));
        liquidTable(view,load,method(db,10),image.data,functions,out);
        if(out.liquid)liquidMaterials(view,image.data,[&](uintptr_t address,const auto& name){
            char actual[sizeof name];
            return image.readOnly.contains(address,sizeof name)&&get(base+address,actual,sizeof name)&&
                !std::memcmp(name,actual,sizeof name);
        },out);
    }
    const auto move=[&](uintptr_t vtable)->CodeView{
        if(!view.matches(method(vtable,22),"\x8b\x41\x40\xf2\x0f\x10\x41\x38\xf2\x0f\x11\x02\x89\x42\x08\x48\x8b\xc2\xc3")||
           !view.matches(method(vtable,25),"\xf3\x0f\x10\x41\x44\xc3"))return {};
        return view.slice(functions.body(method(vtable,35)));
    };
    if(!out.ships){
        out.transportList=inlineTransports(view,image.data);
        out.shipVtable=world.shipVtable;
        out.transportVtable=world.transportVtable;
        out.ships=out.transportList&&out.shipVtable;
    }
    const auto ship=move(out.shipVtable);
    out.ships=out.ships&&ship.rva;
    out.poses=out.ships&&((out.poses&&ship.unique(Signature::transport)&&ship.unique(Signature::translation))||
                          inlineShipPose(ship));
    out.transports=out.poses&&out.transportVtable&&out.transportVtable!=out.shipVtable&&transportPose(move(out.transportVtable));
    if(out.poses&&!out.objects)inlineObjects(view,out);
    out.objects=out.poses&&out.objects&&image.tlsIndex&&image.tlsIndex==out.tlsIndex;
    return out;
}
} // namespace NorthlightTideglassX64
