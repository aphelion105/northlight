#pragma once

#include "../lights/equipment_lights.h"

namespace nlvk::equipment_fog {
// Translated stock Diffuse_T1:13 consumes one point light through c17,
// c21 and the x lanes of c25–c27.
constexpr bool singlePointShader(uint64_t hash){
    return hash==0x4cd00b681436dedbull;
}
constexpr uint32_t BankRow=34; // ReadVertexReg(c) reads shadowBase + 17 + c.
constexpr size_t BankFloats=44;

inline bool decode(const float* bank,const float* inverseView,const float* position,
                   NorthlightEquipmentLights::Native& light){
    return bank[3]==1.f&&bank[19]==1.f&&
        NorthlightEquipmentLights::decode(bank,0,inverseView,position,light);
}

// NorthlightEquipmentLights::light marks its output with this id prefix. The cache can hold kind 2 records too, so kind alone no longer says "equipment".
inline bool isEquipmentLight(const NorthlightLocalLights::Light& light){return (light.sourceId>>52)==0xfecull;}
inline bool matchesAuthored(const NorthlightEquipmentLights::Native& light,
                            const NorthlightLocalLightSelection::Selection& selected){
    for(unsigned i=0;i<selected.count;++i){
        const auto& authored=selected.sources[i];
        if(NorthlightEquipmentLights::distance2(light.position,authored.position)<.25f*.25f&&
           NorthlightEquipmentLights::hueClose(light.color,authored.diffuse))return true;
    }
    return false;
}

inline bool append(NorthlightLocalLightSelection::Selection& destination,
                   const NorthlightEquipmentLights::Native& source,const float* camera){
    if(destination.count>=destination.sources.size())return false;
    const auto light=NorthlightEquipmentLights::light(source,1,1.f);
    const auto selection=NorthlightLocalLightSelection::select({light},camera,1);
    if(!selection.count)return false;
    const unsigned at=destination.count++;
    destination.sources[at]=selection.sources[0];
    destination.position[at]=selection.position[0];
    destination.color[at]=selection.color[0];
    return true;
}
}
