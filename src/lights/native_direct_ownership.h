#pragma once
#include "equipment_lights.h"
#include <cstring>
#include "northlight_mem.h"

// Authored lights can prove presence in the receiver's actual slots even when
// the scene inventory is incomplete. Ambiguous sources keep the original draw.
namespace NorthlightNativeDirect {
// Alpha-only blend factors do not depend on the RGB bank being handed off.
// Room WMO layers use SRCALPHA/ZERO and INVSRCALPHA/ONE with depth writes.
// Leaving those on the endpoint fallback can leave two of four lamps unshadowed.
inline bool independentBlend(unsigned source,unsigned destination,unsigned operation){
    const auto alpha=[](unsigned factor){return factor==1||factor==2||(factor>=5&&factor<=8);};
    return operation==1&&alpha(source)&&alpha(destination);
}
inline bool receiverOwnership(bool terrain,bool wmo,bool writes,bool blend,unsigned source,unsigned destination,unsigned operation){
    return (writes||terrain)&&(!blend||terrain||(wmo&&independentBlend(source,destination,operation)));
}
// Terrain stores camera-relative world positions, RGB and denominator in
// interleaved triples. Normalize to the model bank before exact source matching.
inline bool terrainBank(const float* source,const float* view,float* bank){
    if(!source||!view||!bank)return false;std::fill_n(bank,44,0.f);
    for(unsigned i=0;i<12;++i)if(!std::isfinite(view[i]))return false;
    for(unsigned slot=0;slot<3;++slot)for(unsigned k=0;k<4;++k){
        bank[4*slot+k]=source[12*slot+4+k];
        if(k<3){for(unsigned j=0;j<3;++j)bank[4*(4+slot)+k]+=source[12*slot+j]*view[4*j+k];
            bank[4*(8+k)+slot]=source[12*slot+8+k];}
    }
    return true;
}
inline bool close(float a,float b,float tolerance){return std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<=tolerance*std::max({1.f,std::fabs(a),std::fabs(b)});}
// Match the selected transport and fade. Identity and the actual native slot
// are checked by the caller; source classification grants no RGB/shadow link.
template<class Source> inline float ownershipGain(const NorthlightLocalLights::Light& selected,const Source& point,const float* resolved=nullptr){
    if(selected.kind!=2||(selected.flags&NorthlightLocalLights::Flash))return 0;
    NorthlightLocalLights::Light raw=selected;std::copy_n(point.position,3,raw.position);std::copy_n(point.color,3,raw.diffuse);
    const auto full=NorthlightLocalLights::nativeTransport(raw,point.attenuation);
    if(!NorthlightLocalLights::valid(selected)||!NorthlightLocalLights::valid(full))return 0;
    for(unsigned k=0;k<3;++k){const float position=resolved?resolved[k]:full.position[k];if(!std::isfinite(position)||std::fabs(selected.position[k]-position)>.005f)return 0;}
    if(!close(selected.attenuationStart,full.attenuationStart,.0001f)||!close(selected.attenuationEnd,full.attenuationEnd,.0001f))return 0;
    const unsigned peak=unsigned(std::max_element(full.diffuse,full.diffuse+3)-full.diffuse);
    const float gain=selected.diffuse[peak]/full.diffuse[peak];if(!std::isfinite(gain)||gain<=0||gain>1.0001f)return 0;
    for(unsigned k=0;k<3;++k)if(!close(selected.diffuse[k],full.diffuse[k]*gain,.0001f))return 0;
    return std::clamp(gain,0.f,1.f);
}
// Prove the selected light against the snapshot that supplied it. Match the
// draw's slot against the current point, which follows the animated emitter.
inline float sceneOwnershipGain(const NorthlightLocalLights::Light& selected,const NorthlightNativeLights::Point& current,
                                const NorthlightNativeLights::Point& published,const float* resolved){
    if(published.id!=current.id)return 0;
    return ownershipGain(selected,published,resolved);
}
// Draw-derived sources already feed the renderer's selected local-light pass.
// They can hand off RGB without a scene identity; this grants no shadow intent.
inline float observedOwnershipGain(const NorthlightLocalLights::Light& selected,const NorthlightEquipmentLights::Tracker::Entry& entry,std::uint32_t now){
    if((selected.sourceId>>52)!=0xfec||selected.sourceId!=(0xfec0000000000000ull|entry.id)||std::uint32_t(now-entry.seen)>=NorthlightEquipmentLights::FreshMilliseconds)return 0;
    const float* position=entry.published?entry.publishedPosition.data():entry.source.position;
    float resolved[3];for(unsigned k=0;k<3;++k)resolved[k]=position[k]+entry.emitterOffset[k];
    return ownershipGain(selected,entry.source,resolved);
}
inline float observedOwnershipGain(const NorthlightLocalLights::Light& selected,const NorthlightEquipmentLights::Tracker::Entry& entry,std::uint32_t now,const NorthlightNativeLights::Snapshot& scene){
    // A current value for THIS identity supersedes a draw observation. An
    // unrelated source in a partial inventory cannot revoke RGB ownership.
    if(entry.nativeId&&scene.valid&&NorthlightNativeLights::wellFormed(scene))
        for(unsigned i=0;i<scene.count;++i)if(scene.lights[i].id==entry.nativeId)return 0;
    return observedOwnershipGain(selected,entry,now);
}
template<class Source> inline bool same(const NorthlightEquipmentLights::Native& a,const Source& b){
    for(unsigned k=0;k<3;++k)if(std::fabs(a.position[k]-b.position[k])>.005f||!close(a.color[k],b.color[k],.0001f)||!close(a.attenuation[k],b.attenuation[k],.0001f))return false;
    return true;
}
inline void copyObservation(NorthlightNativeLights::Point& point,const NorthlightEquipmentLights::Native& source){
    std::copy_n(source.position,3,point.position);
    std::copy_n(source.color,3,point.color);
    std::copy_n(source.attenuation,3,point.attenuation);
}
inline const NorthlightEquipmentLights::Tracker::Entry* observedSlot(const NorthlightEquipmentLights::Tracker& tracker,
                                                                     const NorthlightEquipmentLights::Native& value){
    const NorthlightEquipmentLights::Tracker::Entry* found=nullptr;
    for(unsigned i=0;i<tracker.count;++i){
        const auto& entry=tracker.entries[i];
        if(!same(value,entry.source))continue;
        if(found)return nullptr;
        found=&entry;
    }
    return found;
}
// The first world draw can be terrain. A later model draw may supply a new
// pose, or the first fresh observation after a long frame. No stale slot is
// eligible for matching while the binding waits for this evidence.
template<class Binding> inline bool refreshObserved(Binding& binding,const NorthlightEquipmentLights::Tracker::Entry& entry,std::uint32_t now){
    if(!binding.drawWitness||binding.sourceId!=(0xfec0000000000000ull|entry.id)||entry.nativeId||
       (binding.native&&same(entry.source,binding.observed)))return false;
    const float gain=observedOwnershipGain(*binding.selected,entry,now);
    if(!(gain>0)&&!binding.native)return false;
    copyObservation(binding.observed,entry.source);
    binding.ownerGain=gain;
    binding.native=gain>0?&binding.observed:nullptr;
    return true;
}
inline bool authoredSlot(const NorthlightLocalLights::Light& light,const NorthlightEquipmentLights::Native& point){
    if(light.kind!=2||(light.flags&NorthlightLocalLights::Flash))return false;
    for(unsigned k=0;k<3;++k)if(!std::isfinite(light.position[k])||!std::isfinite(point.position[k])||std::fabs(light.position[k]-point.position[k])>.005f||!std::isfinite(point.color[k])||point.color[k]<0||!std::isfinite(point.attenuation[k])||point.attenuation[k]<0)return false;
    NorthlightLocalLights::Light native=light;std::copy_n(point.position,3,native.position);std::copy_n(point.color,3,native.diffuse);
    native=NorthlightLocalLights::nativeTransport(native,point.attenuation);
    for(unsigned k=0;k<3;++k)if(!close(light.diffuse[k],native.diffuse[k],.0001f))return false;
    return close(light.attenuationStart,native.attenuationStart,.0001f)&&close(light.attenuationEnd,native.attenuationEnd,.0001f);
}
inline bool sameAuthored(const NorthlightLocalLights::Light& a,const NorthlightLocalLights::Light& b){
    if(a.kind!=2||b.kind!=2||(a.flags&NorthlightLocalLights::Flash)||(b.flags&NorthlightLocalLights::Flash))return false;
    for(unsigned k=0;k<3;++k)if(!std::isfinite(a.position[k])||!std::isfinite(b.position[k])||std::fabs(a.position[k]-b.position[k])>.005f||!close(a.diffuse[k],b.diffuse[k],.0001f))return false;
    return close(a.attenuationStart,b.attenuationStart,.0001f)&&close(a.attenuationEnd,b.attenuationEnd,.0001f);
}
// One immutable binding generation. A slot within .005 of a source can only
// occupy its own 1/32-unit X cell or a neighbour. Hash collisions only add
// exact tests. Never discard an ambiguity witness, even one with zero gain.
class BindingIndex {
    static constexpr unsigned Capacity=320,Cells=256;
    std::array<std::uint16_t,Cells> heads_;
    std::array<std::uint16_t,Capacity> next_;
    unsigned size_=0;
    static bool usable(float x){return std::fabs(x)<1048576.f;}
    static unsigned cell(float x){return unsigned(int(x*32.f))&(Cells-1);}
public:
    template<class Binding> void rebuild(const Binding* bindings,unsigned count){
        size_=0;
        if(!bindings||count<12||count>Capacity)return;
        heads_.fill(0);
        for(unsigned n=count;n>0;--n){
            const auto& b=bindings[n-1];
            if(!b.authored&&!b.native)continue;
            const float x=b.authored?b.authored->position[0]:b.native->position[0];
            if(!usable(x))return;
            auto& head=heads_[cell(x)];
            next_[n-1]=head;head=std::uint16_t(n);
        }
        size_=count;
    }
    template<class Matches> static int unique(const BindingIndex* index,unsigned count,float x,Matches matches){
        int found=-1;
        const auto visit=[&](unsigned i){
            if(!matches(i))return true;
            if(found>=0)return false;
            found=int(i);return true;
        };
        if(index&&index->size_&&index->size_==count&&usable(x)){
            const auto first=cell(x)-1;
            for(unsigned j=0;j<3;++j)
                for(auto n=index->heads_[(first+j)&(Cells-1)];n;n=index->next_[n-1])
                    if(!visit(n-1))return -2;
        }else for(unsigned i=0;i<count;++i)if(!visit(i))return -2;
        return found;
    }
};
template<class Binding> inline void ownExtraBank(bool terrain,float* bank,const float* inverseView,const float* camera,const Binding* bindings,unsigned bindingCount,const BindingIndex* index=nullptr){
    if(!bank||!inverseView||!camera||(!bindings&&bindingCount))return;
        for(unsigned slot=0;slot<(terrain?5u:4u);++slot){
            NorthlightEquipmentLights::Native value;bool valid=true;
            if(terrain){for(unsigned k=0;k<3;++k){value.position[k]=inverseView[12+k]+bank[12*slot+k];value.color[k]=bank[12*slot+4+k];value.attenuation[k]=bank[12*slot+8+k];
                    valid=valid&&std::isfinite(value.position[k])&&std::isfinite(value.color[k])&&value.color[k]>=0&&std::isfinite(value.attenuation[k])&&value.attenuation[k]>=0;}}
            else valid=NorthlightEquipmentLights::Detail::decodeSlot(bank,slot,inverseView,camera,value);
            if(!valid)continue;
            const int match=BindingIndex::unique(index,bindingCount,value.position[0],[&](unsigned i){
                const auto& binding=bindings[i];
                if(!(binding.ownerGain>0&&binding.ownerGain<=1))return false;
                return binding.authored?authoredSlot(*binding.authored,value):binding.native&&same(value,*binding.native);
            });
            if(match>=0)for(unsigned k=0;k<3;++k)bank[(terrain?12*slot+4:4*slot)+k]*=1-bindings[unsigned(match)].ownerGain;
        }
}
// Slot ownership is fixed until the next binding rebuild. Extra slots only
// consider positive gains. The base bank still needs all ambiguity witnesses.
template<std::size_t Capacity> class ExtraOwners {
    struct Owner {
        const NorthlightNativeLights::Point* native;
        const NorthlightLocalLights::Light* authored;
        float ownerGain;
    };
    std::array<Owner,Capacity> owners_{};
    BindingIndex index_;
    unsigned count_=0,words_=0;
    float view_[16]{},camera_[3]{},input_[60]{},output_[60]{};
public:
    void reset(){count_=words_=0;}
    bool active()const{return count_!=0;}
    template<class Binding> void rebuild(const std::array<Binding,Capacity>& bindings,unsigned count){
        reset();
        for(unsigned i=0;i<count;++i){
            const auto& b=bindings[i];
            if(b.ownerGain>0&&b.ownerGain<=1)owners_[count_++]={b.native,b.authored,b.ownerGain};
        }
        index_.rebuild(owners_.data(),count_);
    }
private:
    bool modelUnchanged_=false;
    void resolve(bool terrain,const float* bank,const float* view,const float* camera){
        // The model test and the draw share this result. A rebuild clears
        // words_, and changes to any input invalidate both decisions.
        const unsigned words=terrain?60:44;
        const auto bytes=words*sizeof(float);
        if(words_==words&&!NorthlightMem::compare(input_,bank,bytes)&&
           !NorthlightMem::compare(view_,view,sizeof view_)&&!NorthlightMem::compare(camera_,camera,sizeof camera_))return;
        std::memcpy(input_,bank,bytes);
        std::memcpy(view_,view,sizeof view_);
        std::memcpy(camera_,camera,sizeof camera_);
        std::memcpy(output_,bank,bytes);
        ownExtraBank(terrain,output_,view,camera,owners_.data(),count_,&index_);
        // Only c236..239 can change in a model bank.
        modelUnchanged_=!terrain&&!NorthlightMem::compare(input_,output_,16*sizeof(float));
        words_=words;
    }
public:
    bool preservesModel(const float* bank,const float* view,const float* camera){
        if(!bank||!view||!camera)return false;
        if(!active())return true;
        resolve(false,bank,view,camera);
        return modelUnchanged_;
    }
    void apply(bool terrain,float* bank,const float* view,const float* camera){
        if(!active()||!bank||!view||!camera)return;
        resolve(terrain,bank,view,camera);
        std::memcpy(bank,output_,words_*sizeof(float));
    }
};
inline bool uniqueAuthoredSlot(const NorthlightLocalLights::Light& light,const NorthlightEquipmentLights::Native* values,const bool* valid,unsigned count,unsigned slot){
    if(count>4||slot>=count||!valid[slot]||!authoredSlot(light,values[slot]))return false;
    for(unsigned i=0;i<count;++i)if(i!=slot&&valid[i]&&authoredSlot(light,values[i]))return false;
    return true;
}
// Pure counterpart of the receiver's slot-by-slot binding search. Indices
// keep ambiguity distinct from absence without retaining external pointers.
template<class Binding> inline std::array<int,4> matchDecoded(const NorthlightEquipmentLights::Native* values,const bool* valid,unsigned count,const Binding* bindings,unsigned bindingCount,const BindingIndex* index=nullptr){
    std::array<int,4> result{{-1,-1,-1,-1}};
    if(!values||!valid||count>4||(!bindings&&bindingCount))return result;
    for(unsigned slot=0;slot<count;++slot)if(valid[slot]){
        result[slot]=BindingIndex::unique(index,bindingCount,values[slot].position[0],[&](unsigned i){
            const auto& b=bindings[i];
            return b.authored?uniqueAuthoredSlot(*b.authored,values,valid,count,slot):b.native&&same(values[slot],*b.native);
        });
    }
    return result;
}
struct BankMatch {
    NorthlightEquipmentLights::Native values[4]{};bool valid[4]{};
    std::array<int,4> bindings{{-1,-1,-1,-1}};
    unsigned matchedMask=0;
};
template<class Binding> inline unsigned ownedBank(const float* bank,unsigned count,const BankMatch& match,const Binding* bindings,float* rgb){
    std::copy_n(bank,16,rgb);unsigned mask=0;
    for(unsigned slot=0;slot<std::min(count,4u);++slot)if(match.valid[slot]&&match.bindings[slot]>=0){
        const float gain=bindings[unsigned(match.bindings[slot])].ownerGain;
        if(!std::isfinite(gain)||gain<=0||gain>1)continue;
        for(unsigned k=0;k<3;++k)rgb[4*slot+k]*=1-gain;
        mask|=1u<<slot;
    }
    return mask;
}
// Recent banks share the owner's binding generation. The owner resets before
// rebuilding bindings. Cube usability and fade stay checked at submission.
class BankMemo {
    static constexpr unsigned Capacity=64;
    struct Entry {
        BankMatch result;
        float bank[44]{};
        unsigned count=~0u;
        bool matches(const float* value,unsigned points)const{
            return count==points&&!NorthlightMem::compare(bank,value,sizeof bank);
        }
    };
    std::array<Entry,Capacity> entries_;
    BindingIndex index_;
    BankMatch invalid_;
    float view_[16]{},camera_[3]{};
    unsigned last_=Capacity,bindingCount_=0;
    const void* bindingIdentity_=nullptr;
public:
    void reset(){
        if(last_!=Capacity)for(auto& entry:entries_)entry.count=~0u;
        last_=Capacity;
    }
    template<class Binding> const BankMatch& resolve(const float* bank,unsigned count,const float* view,const float* camera,const Binding* bindings,unsigned bindingCount,bool& hit){
        hit=false;
        if(!bank||!view||!camera||count>4||(!bindings&&bindingCount)){
            reset();invalid_={};
            NorthlightEquipmentLights::decodeBank(bank,count,view,camera,invalid_.values,invalid_.valid);
            return invalid_;
        }
        if(last_!=Capacity&&(bindings!=bindingIdentity_||bindingCount!=bindingCount_||
            NorthlightMem::compare(camera_,camera,sizeof camera_)||NorthlightMem::compare(view_,view,sizeof view_)))reset();
        if(last_==Capacity){
            std::memcpy(view_,view,sizeof view_);std::memcpy(camera_,camera,sizeof camera_);
            bindingCount_=bindingCount;bindingIdentity_=bindings;
            index_.rebuild(bindings,bindingCount);
        }else if(entries_[last_].matches(bank,count)){
            hit=true;
            return entries_[last_].result;
        }

        // Positions distribute model banks cheaply. Exact bytes and point
        // count still decide whether an entry belongs to this draw.
        std::uint32_t x,y,nextX;
        std::memcpy(&x,bank+16,sizeof x);
        std::memcpy(&y,bank+17,sizeof y);
        std::memcpy(&nextX,bank+20,sizeof nextX);
        const auto hash=(x*0x9e3779b9u)^(y*0x85ebca6bu)^(nextX*0xc2b2ae35u);
        last_=(hash^(hash>>16))&(Capacity-1);
        auto& entry=entries_[last_];
        hit=entry.matches(bank,count);
        if(!hit){
            entry.count=count;std::memcpy(entry.bank,bank,sizeof entry.bank);entry.result={};
            NorthlightEquipmentLights::decodeBank(bank,count,view,camera,entry.result.values,entry.result.valid);
            entry.result.bindings=matchDecoded(entry.result.values,entry.result.valid,count,bindings,bindingCount,&index_);
            for(unsigned i=0;i<count;++i)if(entry.result.bindings[i]>=0)entry.result.matchedMask|=1u<<i;
        }
        return entry.result;
    }
};
inline const NorthlightNativeLights::Point* source(const NorthlightLocalLights::Light& light,const NorthlightNativeLights::Snapshot& scene){
    if(light.kind!=2||(light.flags&NorthlightLocalLights::Flash)||!scene.valid||scene.count>NorthlightNativeLights::Capacity)return nullptr;
    const NorthlightNativeLights::Point* match=nullptr;
    for(unsigned i=0;i<scene.count;++i){const auto& point=scene.lights[i];
        NorthlightEquipmentLights::Native value;std::copy_n(point.position,3,value.position);std::copy_n(point.color,3,value.color);std::copy_n(point.attenuation,3,value.attenuation);
        if(authoredSlot(light,value)){if(match)return nullptr;match=&point;}
    }
    return match;
}
inline const NorthlightNativeLights::Point* slot(const NorthlightEquipmentLights::Native& value,const NorthlightNativeLights::Snapshot& scene){
    const NorthlightNativeLights::Point* match=nullptr;if(!scene.valid||scene.count>NorthlightNativeLights::Capacity)return nullptr;
    for(unsigned i=0;i<scene.count;++i)if(same(value,scene.lights[i])){if(match)return nullptr;match=&scene.lights[i];}
    return match;
}
} // namespace NorthlightNativeDirect
