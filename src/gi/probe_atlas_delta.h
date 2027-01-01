#pragma once
#include "world_probe_cache.h"
#include "probe_blend.h"
#include <cstring>
#include <string>

namespace NorthlightGI {
// A patch is valid only on the exact publication used for comparison. No
// snapshot, tile or geometry lifetime is extended by the published patch.
struct ProbeAtlasDelta {
    using Atlas=std::vector<ProbeAtlasEntry>;
    uint64_t baseSerial=0;
    std::vector<unsigned> slots[2];
    bool visibility=false,keys=false;

    // Flattened fine and coarse tile indices for persistent atlas storage.
    // Visibility can change without a corresponding SH or key change.
    std::vector<unsigned> visibilitySlots;
    const std::vector<unsigned>* sparseVisibility(size_t layerSize)const{
        return visibility&&!visibilitySlots.empty()&&visibilitySlots.size()<=layerSize/4?&visibilitySlots:nullptr;
    }
    size_t bytes()const{
        const size_t count=slots[0].capacity()+slots[1].capacity()+visibilitySlots.capacity();
        return count*sizeof(unsigned);
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        memory.vector(NorthlightMemoryFootprint::Probes,visibilitySlots);
        for(const auto& bank:slots)memory.vector(NorthlightMemoryFootprint::Probes,bank);
    }

    bool matches(uint64_t serial)const{return serial&&baseSerial==serial;}
    bool empty()const{return slots[0].empty()&&slots[1].empty();}

    // Each publisher owns its serial space. A map change, a lost bank or
    // an allocation failure requires the next consumer to pack both layers.
    template<bool TrackVisibility=true>
    void compare(uint64_t serial,const std::string& oldMap,const Atlas& oldFine,const Atlas* oldCoarse,
                 const std::string& map,const Atlas& fine,const Atlas* coarse){
        *this={};
        if(!serial||oldMap!=map||bool(oldCoarse)!=bool(coarse))return;
        try{
            if(!collect<TrackVisibility>(0,oldFine,fine)||
               (oldCoarse!=coarse&&!collect<TrackVisibility>(1,*oldCoarse,*coarse))){*this={};return;}
            baseSerial=serial;
        }catch(const std::bad_alloc&){*this={};}
    }
    template<class Snapshot> void compare(const Snapshot& before,const Snapshot& after){
        compare(before.serial,before.map,before.atlas,before.coarseAtlas.get(),
                after.map,after.atlas,after.coarseAtlas.get());
    }
private:
    template<bool TrackVisibility>
    bool collect(unsigned layer,const Atlas& before,const Atlas& after){
        if(before.size()!=after.size())return false;
        for(unsigned i=0;i<after.size();++i){
            const auto& a=before[i];const auto& b=after[i];
            const bool av=a.occupied&&a.probe.valid,bv=b.occupied&&b.probe.valid;
            if(TrackVisibility&&(av?a.probe.localVisibility.get():nullptr)!=(bv?b.probe.localVisibility.get():nullptr)){
                visibility=true;
                // Dense changes use the existing sequential mirror walk.
                if(visibilitySlots.size()<=after.size()/4)
                    visibilitySlots.push_back(unsigned(layer*after.size()+i));
            }
            // Invalid slots also have packed keys, SH and moments. Compare the
            // float representations so signed zero and NaN payloads survive.
            if(a.occupied!=b.occupied||av!=bv||!(a.key==b.key))keys=true;
            else{
                static_assert(sizeof a.probe.sh==48&&sizeof a.probe.moments==48);
                if(NorthlightProbeBlend::sameCoefficients(a.probe.sh,b.probe.sh)&&
                   NorthlightProbeBlend::sameCoefficients(a.probe.moments,b.probe.moments))continue;
            }
            // Dense publications use the contiguous full-layer packer.
            if(slots[layer].size()>=after.size()/4)return false;
            slots[layer].push_back(i);
        }
        return true;
    }
};
}
