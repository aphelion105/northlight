#pragma once
#include "model_light_attachment_cache.h"
#include "rigid_geometry.h"
#include "equipment_lights.h"
#include <map>

namespace NorthlightLightAttachments {
// A client draw can repeat the same skin, rebasing each copy's blend
// indices onto a separate palette. FGA witnesses are local to one copy.
struct SkinVertex {
    std::array<float,3> position;
    std::array<uint8_t,4> weights,bones;
};
static_assert(sizeof(SkinVertex)==20);
struct AttachmentBatch {
    struct Part {const Attachment* attachment;unsigned first;};
    std::shared_ptr<const Records> records;
    std::vector<Part> parts;
    unsigned triangles=0;
    const Part* find(uint64_t source)const{
        const Part* hit=nullptr;
        for(const auto& part:parts)if(part.attachment->sourceId==source){
            if(hit)return nullptr;
            hit=&part;
        }
        return hit;
    }
};
struct Tracker {
    std::shared_ptr<const Records> records;
    std::map<uint64_t,std::array<float,3>> positions;
    struct NativeBinding {std::uint64_t id=0;bool present=false,required=false;NorthlightLocalLights::Light light{};std::uint32_t seen=0;};
    std::map<uint64_t,NativeBinding> nativeBindings;
    std::map<uint64_t,const Attachment*> nativeProofs;
    std::vector<uint64_t> retiredNative;
    std::vector<std::uint64_t> sourceIds;
    std::vector<std::size_t> candidates;
    std::array<uint64_t,NorthlightNativeLights::Capacity> claimedNative{};unsigned claimedNativeCount=0;
    const std::vector<NorthlightLocalLights::Light>* checkedSources=nullptr;bool requiresNative=false;
    void reset(){records.reset();positions.clear();nativeBindings.clear();nativeProofs.clear();retiredNative.clear();sourceIds.clear();candidates.clear();claimedNativeCount=0;checkedSources=nullptr;requiresNative=false;}
    void bind(const std::shared_ptr<const Records>& next){if(next!=records){std::vector<uint64_t> retired;for(const auto& binding:nativeBindings)if(binding.second.required)retired.push_back(binding.first);reset();retiredNative=std::move(retired);records=next;
        if(records){for(const auto& record:*records)sourceIds.push_back(record.sourceId);
            for(const auto& record:*records)if(record.flags&NativeSource)nativeProofs.emplace(record.sourceId,&record);
            std::sort(sourceIds.begin(),sourceIds.end());sourceIds.erase(std::unique(sourceIds.begin(),sourceIds.end()),sourceIds.end());}}}
    // Match a root emitter's original world point against the unmodified FGL
    // source, then keep its existing range, shadow flags and identity in motion.
    void observeScene(const NorthlightNativeLights::Snapshot& scene,const std::vector<NorthlightLocalLights::Light>& fixed,std::uint32_t now){
        claimedNativeCount=0;
        if(!active())return;
        for(auto& entry:nativeBindings)if(std::uint32_t(now-entry.second.seen)>=NorthlightEquipmentLights::FreshMilliseconds)entry.second.present=false;
        bool candidatesReady=false;
        const unsigned count=scene.valid&&NorthlightNativeLights::wellFormed(scene)?scene.count:0;
        for(unsigned i=0;i<count;++i){const auto& point=scene.lights[i];
            auto binding=std::find_if(nativeBindings.begin(),nativeBindings.end(),[&](const auto& entry){return entry.second.id==point.id;});
            if(!(point.flags&NorthlightNativeLights::RootAnchor)){if(binding!=nativeBindings.end())binding->second.present=false;continue;}
            if(binding==nativeBindings.end()){
                if(!candidatesReady){candidates.clear();
                    if(std::is_sorted(fixed.begin(),fixed.end(),[](const auto& a,const auto& b){return a.sourceId<b.sourceId;})){
                        auto id=sourceIds.begin();for(std::size_t k=0;k<fixed.size();++k){while(id!=sourceIds.end()&&*id<fixed[k].sourceId)++id;
                            if(id!=sourceIds.end()&&*id==fixed[k].sourceId&&fixed[k].kind==2)candidates.push_back(k);}
                    }else for(std::size_t k=0;k<fixed.size();++k)if(fixed[k].kind==2&&std::binary_search(sourceIds.begin(),sourceIds.end(),fixed[k].sourceId))candidates.push_back(k);
                    candidatesReady=true;}
                const auto matches=[&](const auto index){const auto& candidate=fixed[index];
                    const auto proof=nativeProofs.find(candidate.sourceId);
                    const bool required=candidate.flags&NorthlightLocalLights::RequiresNative;
                    if(required&&proof==nativeProofs.end())return false;
                    // Reader reserves 64 IDs per model; low six bits identify
                    // the authored native record even for coincident bulbs.
                    if(proof!=nativeProofs.end()&&((point.id>>52)!=0xfea||((point.id-1)&63)!=proof->second->bone))return false;
                    const float* anchor=proof!=nativeProofs.end()?proof->second->offset:candidate.position;
                    if(NorthlightEquipmentLights::distance2(point.anchor,anchor)>=.25f*.25f||
                       !NorthlightEquipmentLights::hueClose(point.color,candidate.diffuse))return false;
                    const auto used=nativeBindings.find(candidate.sourceId);return used==nativeBindings.end()||!used->second.present;};
                const auto light=std::find_if(candidates.begin(),candidates.end(),matches);
                if(light==candidates.end())continue;
                if(nativeProofs.count(fixed[*light].sourceId)&&std::find_if(light+1,candidates.end(),matches)!=candidates.end())continue;
                binding=nativeBindings.insert_or_assign(fixed[*light].sourceId,NativeBinding{point.id,false,bool(fixed[*light].flags&NorthlightLocalLights::RequiresNative),fixed[*light]}).first;
            }
            binding->second.seen=now;
            binding->second.present=std::max({point.color[0],point.color[1],point.color[2]})>=.01f;
            if(!binding->second.present)continue;
            const auto proof=nativeProofs.find(binding->first);
            auto light=binding->second.light;
            std::copy_n(point.position,3,light.position);
            if(proof!=nativeProofs.end()){
                if(binding->second.required){std::copy_n(point.color,3,light.diffuse);light=NorthlightLocalLights::nativeTransport(light,point.attenuation);}
                light.flags&=~NorthlightLocalLights::RequiresNative;
                // The content-matched live profile is authoritative when
                // available. A placed proof must not add its correction twice.
                const float* offset=point.flags&NorthlightNativeLights::ResolvedEmitter?point.emitterOffset:proof->second->point;
                for(unsigned k=0;k<3;++k)light.position[k]=point.position[k]+offset[k];
                if(!NorthlightLocalLights::valid(light)){binding->second.present=false;continue;}
            }
            // The selected emitter and its binding must describe the same
            // pose, including roots tracked without an authored offset.
            binding->second.light=light;std::copy_n(light.position,3,positions[binding->first].begin());
        }
        // Claims outlive a missing observation only for the same bounded fresh
        // interval as RGB ownership; a reader stall cannot create a ghost lamp.
        for(const auto& binding:nativeBindings)if(binding.second.present&&nativeProofs.count(binding.first)&&claimedNativeCount<claimedNative.size())
            claimedNative[claimedNativeCount++]=binding.second.id;
        std::sort(claimedNative.begin(),claimedNative.begin()+claimedNativeCount);
    }
    void releaseScene(){nativeBindings.clear();claimedNativeCount=0;}
    bool active()const{return records&&!records->empty();}
    bool needsDrawPose()const{return positions.size()>nativeBindings.size();}
    void forgetInactive(NorthlightLocalLightSelection::Tracker& selection){
        for(unsigned i=0;i<selection.count;){const auto id=selection.entries[i].id;
            const auto proof=nativeProofs.find(id);const auto binding=nativeBindings.find(id);
            if((proof!=nativeProofs.end()&&binding!=nativeBindings.end()&&binding->second.required&&!binding->second.present)||
               (proof==nativeProofs.end()&&std::binary_search(retiredNative.begin(),retiredNative.end(),id)))selection.forget(id);
            else ++i;
        }
        retiredNative.clear();
    }
    void prune(const std::vector<NorthlightLocalLights::Light>& lights,const float* camera){
        auto light=lights.begin(); // Both source IDs and position keys are sorted.
        for(auto at=positions.begin();at!=positions.end();){
            while(light!=lights.end()&&light->sourceId<at->first)++light;
            bool keep=light!=lights.end()&&light->sourceId==at->first;
            if(keep){float d2=0;for(unsigned k=0;k<3;++k){const float d=at->second[k]-camera[k];d2+=d*d;}
                const float reach=256+light->attenuationEnd;keep=d2<reach*reach;}
            if(keep)++at;else{nativeBindings.erase(at->first);at=positions.erase(at);}
        }
    }
    // A fixed reference bone plus the exact skin triangle identifies a placed
    // source even while its emitting bone rotates, translates or scales.
    const Attachment* observe(const std::array<float,9>& witness,const float* constants,unsigned paletteBase,const float* inverseView,
                              unsigned paletteSize=75,bool* recognized=nullptr){
        if(!active()||!constants||!inverseView)return nullptr;
        for(float v:witness)if(!std::isfinite(v))return nullptr;
        const Attachment* owner=nullptr;bool ambiguous=false;
        auto at=std::lower_bound(records->begin(),records->end(),witness,[](const Attachment& a,const auto& key){return a.witness<key;});
        unsigned previousReference=75,previousBone=75;float baseReference[12],source[12];bool referenceValid=false,sourceValid=false;
        for(;at!=records->end()&&at->witness==witness;++at){const auto& a=*at;
            if(a.flags&NativeSource)continue;
            if(recognized)*recognized=true;
            if(std::max(a.bone,a.reference)>=paletteSize)continue;
            if(paletteBase+3*std::max(a.bone,a.reference)+2>=256)continue;
            if(previousReference!=a.reference){previousReference=a.reference;referenceValid=NorthlightRigidGeometry::worldBone(constants+4*(paletteBase+3*a.reference),inverseView,baseReference);}
            if(!referenceValid)continue;
            if(previousBone!=a.bone){previousBone=a.bone;sourceValid=NorthlightRigidGeometry::worldBone(constants+4*(paletteBase+3*a.bone),inverseView,source);}
            if(!sourceValid)continue;
            float reference[12];std::copy_n(baseReference,12,reference);
            for(unsigned k=0;k<3;++k)for(unsigned j=0;j<3;++j)reference[9+k]-=reference[3*j+k]*a.offset[j];
            if(!NorthlightRigidGeometry::staticPlacement(reference+9,reference,a.placement+9,a.placement))continue;
            std::array<float,3> point{};bool valid=true;
            for(unsigned k=0;k<3;++k){point[k]=source[9+k];for(unsigned j=0;j<3;++j)point[k]+=source[3*j+k]*a.point[j];
                valid=valid&&std::isfinite(point[k])&&std::fabs(point[k])<100000;}
            if(valid){
                positions[a.sourceId]=point;
                if(owner&&owner->sourceId!=a.sourceId)ambiguous=true;
                owner=&a;
            }
        }
        return ambiguous?nullptr:owner;
    }
    // Only scan draws with a known first triangle. Verify the whole repeated
    // topology and every weighted lane before interpreting any later palette.
    template<class Read>
    std::unique_ptr<AttachmentBatch> observeBatch(const std::array<float,9>& witness,const float* constants,unsigned paletteBase,
                                                 const float* inverseView,unsigned triangles,Read read){
        if(triangles<2||triangles>4096||paletteBase>=256)return {};
        SkinVertex first;
        if(!read(0,first)||!first.weights[0])return {};
        for(unsigned size=1;size<=triangles/2;++size){
            if(triangles%size)continue;
            SkinVertex next;
            if(!read(3*size,next))return {};
            if(next.position!=first.position||next.bones[0]<=first.bones[0])continue;
            const unsigned copies=triangles/size,stride=next.bones[0]-first.bones[0];
            if(copies*stride>(256-paletteBase)/3)continue;
            bool exact=true;
            for(unsigned i=0;i<3*size&&exact;++i){
                SkinVertex original;
                if(!read(i,original))return {};
                for(unsigned copy=1;copy<copies&&exact;++copy){
                    SkinVertex other;
                    if(!read(3*copy*size+i,other))return {};
                    exact=original.position==other.position&&original.weights==other.weights;
                    for(unsigned k=0;k<4;++k)if(original.weights[k]&&
                        (original.bones[k]>=stride||other.bones[k]!=original.bones[k]+copy*stride))exact=false;
                }
            }
            if(!exact)continue;
            auto batch=std::make_unique<AttachmentBatch>();
            batch->records=records;batch->triangles=size;
            for(unsigned copy=0;copy<copies;++copy){
                const auto* part=observe(witness,constants,paletteBase+copy*stride*3,inverseView,stride);
                if(part)batch->parts.push_back({part,copy*size});
            }
            return batch;
        }
        return {};
    }
    const std::vector<NorthlightLocalLights::Light>& apply(const std::vector<NorthlightLocalLights::Light>& fixed,std::vector<NorthlightLocalLights::Light>& output){
        if(checkedSources!=&fixed){checkedSources=&fixed;requiresNative=std::any_of(fixed.begin(),fixed.end(),[](const auto& l){return l.flags&NorthlightLocalLights::RequiresNative;});}
        if(!nativeBindings.empty()||!nativeProofs.empty()||requiresNative){
            output.clear();output.reserve(fixed.size());
            for(auto light:fixed){const auto binding=nativeBindings.find(light.sourceId);
                if(light.flags&NorthlightLocalLights::RequiresNative){
                    if(binding!=nativeBindings.end()&&binding->second.present&&nativeProofs.count(light.sourceId))output.push_back(binding->second.light);
                    continue;
                }
                if(binding!=nativeBindings.end()&&!binding->second.present&&nativeProofs.find(light.sourceId)==nativeProofs.end())continue;
                const auto position=positions.find(light.sourceId);if(position!=positions.end())std::copy(position->second.begin(),position->second.end(),light.position);
                output.push_back(light);}
            return output;
        }
        if(positions.empty())return fixed;
        if(positions.size()>8&&std::is_sorted(fixed.begin(),fixed.end(),[](const auto& a,const auto& b){return a.sourceId<b.sourceId;})){
            output=fixed;auto at=positions.begin();for(auto& light:output){while(at!=positions.end()&&at->first<light.sourceId)++at;if(at!=positions.end()&&at->first==light.sourceId)std::copy(at->second.begin(),at->second.end(),light.position);}return output;
        }
        output=fixed;for(auto& light:output){auto at=positions.find(light.sourceId);if(at!=positions.end())std::copy(at->second.begin(),at->second.end(),light.position);}
        return output;
    }
};
} // namespace NorthlightLightAttachments
