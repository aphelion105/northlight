#pragma once
#include "world_context_x64_layout.h"

namespace NorthlightX64World {

// Older clients use the same out-of-line 16-float copy for both matrices.
inline bool matrixCopy(CodeView code,uintptr_t copy){
    if(!code.matches(copy,"\x8b\x02\x89\x01")||!code.matches(copy+94,"\x48\x8b\xc1\xc3"))return false;
    for(unsigned i=1;i<16;++i){
        const auto at=copy+4+(i-1)*6;
        if(!code.matches(at,"\x8b\x42?\x89\x41?")||
           code.bytes[at-code.rva+2]!=4*int(i)||code.bytes[at-code.rva+5]!=4*int(i))return false;
    }
    return true;
}

// CWorldScene::Update copies the camera origin, the current Gx view stack
// entry and the logical projection. Require all three in one unwind range,
// then check the origin used to translate this view. The per-draw decoder
// still checks the camera, translation and projection against the actual draw.
template<class Function>
void resolveRenderMatrices(CodeView code,ImageRange data,Function function,Layout& out){
    const auto position=code.unique("\xf2\x0f\x10\x03\xf2\x0f\x11\x05????\x8b\x43\x08\x89\x05????"
                                    "\xf3\x0f\x10\x07\xf3\x0f\x11\x05????");
    if(!position)return;
    const auto update=code.slice(function(position));
    const auto origin=update.rip(position+4,4,8);
    if(!data.contains(origin,12)||update.rip(position+15,2,6)!=origin+8)return;
    const auto inlined=update.unique(
        "\x48\x8b\x05????\x4c\x8d\x35????\x8b\x88????\x48\x8d\x90????\x48\xc1\xe1\x06\x48\x03\xd1"
        "\x4c\x3b\xf2\x74\x37\x0f\x10\x02\x0f\x11\x05????\x0f\x10\x8c\x01????\x0f\x11\x0d????"
        "\x0f\x10\x84\x01????\x0f\x11\x05????\x0f\x10\x8c\x01????\x0f\x11\x0d????"
        "\x48\x8d\x88\x28\x10\x00\x00\x48\x8d\x3d????\x48\x3b\xf9\x74\x2b\x0f\x10\x01\x0f\x11\x05????"
        "\x0f\x10\x49\x10\x0f\x11\x0d????\x0f\x10\x41\x20\x0f\x11\x05????\x0f\x10\x49\x30\x0f\x11\x0d????");
    const auto called=update.unique(
        "\x48\x8b\x0d????\x8b\x81????\x48\x8d\x91????\x48\xc1\xe0\x06\x48\x8d\x0d????\x48\x03\xd0\xe8????"
        "\x48\x8b\x15????\x48\x8d\x0d????\x48\x81\xc2\x28\x10\x00\x00\xe8????");
    if(bool(inlined)==bool(called))return;
    const auto start=inlined?inlined:called;
    const auto field=[&](unsigned at){return operand<uint32_t>(update.bytes,start-update.rva+at);};
    if(start<=position||update.rip(start,3,7)!=out.gxDevice||
       field(inlined?16:9)!=out.viewSlot||field(inlined?23:16)!=out.viewStack)return;
    uintptr_t view=0,projection=0,translate=0;
    if(inlined){
        view=update.rip(start+7,3,7);
        projection=update.rip(start+101,3,7);
        for(unsigned row=0;row<4;++row){
            if((row&&field(38+row*15)!=out.viewStack+row*16)||
               update.rip(start+42+row*15,3,7)!=view+row*16||
               update.rip(start+116+row*11,3,7)!=projection+row*16)return;
        }
        translate=update.unique("\x48\x8d\x0d????\xe8????\x48\x8b\xd0\x49\x8b\xce\xe8????");
        if(!translate){
            // The vectorized translation reads all four rows directly.
            translate=update.unique("\x48\x8d\x0d????\xe8????\x44\x0f\x10\x05????\x44\x0f\x10\x3d????"
                "\xf3\x44\x0f\x10\x30\xf3\x44\x0f\x10\x58\x04\xf3\x0f\x10\x78\x08\x45\x0f\xc6\xf6\x00"
                "\x45\x0f\xc6\xdb\x00\x0f\xc6\xff\x00\x0f\x10\x05????\x0f\x10\x35????");
            if(!translate||update.rip(translate+12,4,8)!=view||update.rip(translate+20,4,8)!=view+16||
               update.rip(translate+58,3,7)!=view+32||update.rip(translate+65,3,7)!=view+48)return;
        }
    }else{
        const auto copy=update.follow(start+34);
        if(update.rip(start+39,3,7)!=out.gxDevice||copy!=update.follow(start+60)||!matrixCopy(code,copy))return;
        view=update.rip(start+24,3,7);
        projection=update.rip(start+46,3,7);
        translate=update.unique("\x48\x8d\x0d????\xe8????\x48\x8b\xd0\x48\x8d\x0d????\xe8????");
        if(!translate||update.rip(translate+15,3,7)!=view)return;
    }
    if(translate<=start||update.rip(translate,3,7)!=origin||
       !data.contains(view,64)||!data.contains(projection,64)||
       (view<projection+64&&projection<view+64)||
       (origin<view+64&&view<origin+12)||(origin<projection+64&&projection<origin+12))return;
    out.renderOrigin=origin;out.renderView=view;out.renderProjection=projection;
}
} // namespace NorthlightX64World
