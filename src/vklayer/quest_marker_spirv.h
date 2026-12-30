#pragma once
#include "fragment_colour_spirv.h"
#include "stock_texture_spirv.h"
#include "quest_marker_material.h"

namespace nlvk::quest_marker {
inline bool sampler(const actor_spirv::Module& stock,bool& translated){
    translated=false;
    const auto routes=stock_texture_spirv::analyze(stock);
    if(routes.mask()!=1||(routes.direct&&routes.translated))return false;
    translated=routes.translated==1;
    return !translated||stock.drawRecords().variable;
}

// The native vertex shader publishes one scalar fog factor at location 10.
// Neutralize that input only on positively identified marker batches.
template<size_t N> bool fold(const std::vector<uint32_t>& code,const uint32_t (&donor)[N],unsigned tone,
                             std::vector<uint32_t>& out){
    using namespace fragment_donor_spirv;
    out.clear();
    if(tone<NorthlightQuestMarker::Native||tone>NorthlightQuestMarker::GrayGlow)return false;
    return link(code.data(),code.size(),donor,N,"questMarkerColour(vf3;f1;",out,[&](Patch& patch){
        if(!fragment_colour::apply(patch,tone))return false;
        uint32_t fog=0;
        for(const auto& item:patch.stock){
            const auto* op=code.data()+item.at;
            if(item.op!=OpDecorate||item.len!=4||op[2]!=DecorationLocation||op[3]!=10)continue;
            const auto v=patch.def.find(op[1]);
            if(fog||v==patch.def.end()||v->second->op!=OpVariable||code[v->second->at+3]!=Input)return false;
            const auto ptr=patch.def.find(code[v->second->at+1]);
            if(ptr==patch.def.end()||ptr->second->op!=TypePointer||code[ptr->second->at+3]!=patch.floatType)return false;
            fog=op[1];
        }
        if(!fog)return true;
        constexpr uint32_t CopyObject=83;
        const auto one=patch.intern(inst(Constant,{patch.floatType,0,0x3f800000u}),2);
        for(size_t i=patch.firstFunction;i<patch.stock.size();++i){
            const auto& item=patch.stock[i];
            const auto* op=code.data()+item.at;
            if(item.op==OpLoad&&item.len==4&&op[3]==fog){
                if(op[1]!=patch.floatType||patch.patched.count(i))return false;
                patch.patched[i]=inst(CopyObject,{patch.floatType,op[2],one});
            }else if((item.op==OpAccessChain||item.op==OpInBoundsAccessChain)&&item.len>=4&&op[3]==fog)return false;
        }
        return true;
    });
}
}
