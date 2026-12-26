#pragma once
#include "world_probe_cache.h"
#if defined(_WIN32) && !defined(_WIN64)
#include "probe_blend.h"
#endif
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

#if defined(_WIN32) && !defined(_WIN64)
    // Flattened fine and coarse tile indices for the managed D3D9 atlas.
    // Visibility can change without a corresponding SH or key change.
    std::vector<unsigned> visibilitySlots;
#endif
    size_t bytes()const{
        size_t count=slots[0].capacity()+slots[1].capacity();
#if defined(_WIN32) && !defined(_WIN64)
        count+=visibilitySlots.capacity();
#endif
        return count*sizeof(unsigned);
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
#if defined(_WIN32) && !defined(_WIN64)
        memory.vector(NorthlightMemoryFootprint::Probes,visibilitySlots);
#endif
        for(const auto& bank:slots)memory.vector(NorthlightMemoryFootprint::Probes,bank);
    }

    bool matches(uint64_t serial)const{return serial&&baseSerial==serial;}
    bool empty()const{return slots[0].empty()&&slots[1].empty();}

    // Each publisher owns its serial space. A map change, a lost bank or
    // an allocation failure requires the next consumer to pack both layers.
    void compare(uint64_t serial,const std::string& oldMap,const Atlas& oldFine,const Atlas* oldCoarse,
                 const std::string& map,const Atlas& fine,const Atlas* coarse){
        *this={};
        if(!serial||oldMap!=map||bool(oldCoarse)!=bool(coarse))return;
        try{
            if(!collect(0,oldFine,fine)||
               (oldCoarse!=coarse&&!collect(1,*oldCoarse,*coarse))){*this={};return;}
            baseSerial=serial;
        }catch(const std::bad_alloc&){*this={};}
    }
    template<class Snapshot> void compare(const Snapshot& before,const Snapshot& after){
        compare(before.serial,before.map,before.atlas,before.coarseAtlas.get(),
                after.map,after.atlas,after.coarseAtlas.get());
    }
private:
    bool collect(unsigned layer,const Atlas& before,const Atlas& after){
        if(before.size()!=after.size())return false;
        for(unsigned i=0;i<after.size();++i){
            const auto& a=before[i];const auto& b=after[i];
            const bool av=a.occupied&&a.probe.valid,bv=b.occupied&&b.probe.valid;
            if((av?a.probe.localVisibility.get():nullptr)!=(bv?b.probe.localVisibility.get():nullptr)){
                visibility=true;
#if defined(_WIN32) && !defined(_WIN64)
                // Dense changes use the existing sequential mirror walk.
                if(visibilitySlots.size()<=after.size()/4)
                    visibilitySlots.push_back(unsigned(layer*after.size()+i));
#endif
            }
            // Invalid slots also have packed keys, SH and moments. Compare the
            // float representations so signed zero and NaN payloads survive.
            if(a.occupied!=b.occupied||av!=bv||!(a.key==b.key))keys=true;
#if defined(_WIN32) && !defined(_WIN64) && defined(__SSE2__)
            else{
                static_assert(sizeof a.probe.sh==48&&sizeof a.probe.moments==48);
                if(NorthlightProbeBlend::sameCoefficients(a.probe.sh,b.probe.sh)&&
                   NorthlightProbeBlend::sameCoefficients(a.probe.moments,b.probe.moments))continue;
            }
#else
            else if(!std::memcmp(a.probe.sh,b.probe.sh,sizeof a.probe.sh)&&
                    !std::memcmp(a.probe.moments,b.probe.moments,sizeof a.probe.moments))continue;
#endif
            // Dense publications use the contiguous full-layer packer.
            if(slots[layer].size()>=after.size()/4)return false;
            slots[layer].push_back(i);
        }
        return true;
    }
};
}
