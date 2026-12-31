#pragma once

#include "../lights/carried_light_types.h"
#include "../lights/equipment_lights.h"
#include "../lights/particle_lights.h"
#include <string>
#include <vector>

namespace nlvk::equipment_fog {
// How many point lights a stock model vertex shader reads (colours from c17, positions from c21, one lane each of c25-c27).
// The last digit of its permutation says so: 3, 5, 7 and 9 for one to four. Other shaders leave old lights in those registers.
inline unsigned pointLights(const std::vector<std::string>& names){
    unsigned lights=0;
    for(size_t i=0;i<names.size();++i){
        const auto& name=names[i];
        const auto colon=name.find(':');
        if(name.compare(0,8,"Diffuse_")||colon==std::string::npos||colon+1==name.size()||
           name.find_first_not_of("0123456789",colon+1)!=std::string::npos)return 0;
        const unsigned digit=unsigned(name.back()-'0'),count=digit%2?digit/2:0;
        if(i&&count!=lights)return 0;
        lights=count;
    }
    return lights;
}
constexpr unsigned ReadLimit=128; // model instances whose bank one pass reads
constexpr uint32_t BankRow=17+NorthlightEquipmentLights::BankFirst; // ReadVertexReg(c) reads shadowBase + 17 + c.
constexpr size_t BankFloats=4*NorthlightEquipmentLights::BankRows;
constexpr uint32_t FirstRow=19; // the projection rows, a little before the bank
constexpr size_t BankSpan=(BankRow-FirstRow)*16+BankFloats*sizeof(float);

inline bool decodeLight(const float* bank,unsigned slot,const float* inverseView,const float* position,
                        NorthlightEquipmentLights::Native& light){
    return slot<4&&bank[4*slot+3]==1.f&&bank[16+4*slot+3]==1.f&&
        NorthlightEquipmentLights::decode(bank,slot,inverseView,position,light);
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
                   const NorthlightLocalLights::Light& light,const float* camera){
    if(destination.count>=destination.sources.size())return false;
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
// `carried` (null: no light emitters panel) lists the lights and edits them with the overrides in `edits`.
inline void publish(NorthlightEquipmentLights::Tracker& equipment,NorthlightParticleLights::Frame& particles,
                    NorthlightLocalLightSelection::Tracker& selection,const std::vector<NorthlightLocalLights::Light>& fixed,
                    const NorthlightEquipmentLights::Native* banks,unsigned count,const float* camera,
                    std::uint32_t now,float dt,bool attachedShadows,
                    NorthlightLightOverrides::CarriedLights* carried=nullptr,const NorthlightLightOverrides::Store* edits=nullptr){
    equipment.nextFrame();
    equipment.setAttachedShadows(attachedShadows,selection);
    for(unsigned i=0;i<count;++i)equipment.observe(banks[i],now,fixed,camera);
    equipment.publish(now,&fixed);
    if(carried&&edits)carried->apply(equipment,*edits);
    if(equipment.suppressedCount){
        auto ids=equipment.suppressed;
        std::sort(ids.begin(),ids.begin()+equipment.suppressedCount);
        selection.forgetSorted(ids.data(),equipment.suppressedCount);
    }
    NorthlightEquipmentLights::replaceFadingDuplicates(selection,equipment.output.data(),equipment.outputCount);
    particles.publish(equipment.output.data(),equipment.outputCount,fixed,camera,selection,dt);
}
}
