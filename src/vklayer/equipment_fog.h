#pragma once

#include "../lights/equipment_lights.h"
#include "../lights/particle_lights.h"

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

// D3D9's per-frame equipment flow (world_atmosphere_frame.inl:62-76) for draw banks only, with no scene or particle input:
// observe, publish, drop what the static lamps or the selection now hold, then the particle stage that orders the output.
inline void publish(NorthlightEquipmentLights::Tracker& equipment,NorthlightParticleLights::Frame& particles,
                    NorthlightLocalLightSelection::Tracker& selection,const std::vector<NorthlightLocalLights::Light>& fixed,
                    const NorthlightEquipmentLights::Native* banks,unsigned count,const float* camera,
                    std::uint32_t now,float dt,bool attachedShadows){
    equipment.nextFrame();
    equipment.attachedShadows=attachedShadows;
    for(unsigned i=0;i<count;++i)equipment.observe(banks[i],now,fixed,camera);
    equipment.publish(now,&fixed);
    if(equipment.suppressedCount){
        auto ids=equipment.suppressed;
        std::sort(ids.begin(),ids.begin()+equipment.suppressedCount);
        selection.forgetSorted(ids.data(),equipment.suppressedCount);
    }
    NorthlightEquipmentLights::replaceFadingDuplicates(selection,equipment.output.data(),equipment.outputCount);
    particles.publish(equipment.output.data(),equipment.outputCount,fixed,camera,selection,dt);
}
}
