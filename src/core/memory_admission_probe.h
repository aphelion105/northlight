#pragma once
#include "geometry_memory.h"
#include <algorithm>
#include <cstdint>
#include <limits>

// One instance per owning thread. Retain candidate ADDRESSES only; neither a previous
// region size nor the age of a background sample proves current free space.
// A fresh status + free-region query precedes every successful fast sample.
namespace NorthlightMemoryAdmission {
struct Region {std::uint64_t base=0,size=0;bool free=false;};
struct Observation {
    NorthlightGeometryMemory::Sample memory;
    bool witnessOnly=false,fullScan=false;
    unsigned regionQueries=0;
};
// Candidate locations only. A producer may be stale or offer no hint at all.
// The optional fallback returns the address of a released reservation.
struct Hints {
    std::uint64_t first=0,last=0;
    std::uint64_t (*locate)(std::uint64_t)=nullptr;
};
struct Stats {
    std::uint64_t hintHits=0,reserveChecks=0,reserveHits=0,boundedMisses=0;
    std::uint64_t requests=0,witnessHits=0,fullScans=0,regionQueries=0,statusFailures=0,malformedRegions=0,shortTotals=0,deferredScans=0;
};
// A refusal only postpones optional work. A recovery signal asks for a fresh
// admission and can never authorize an allocation by itself.
struct Retry {
    std::uint64_t until=0,total=0,gap=0;
    void denied(std::uint64_t now,NorthlightGeometryMemory::Budget need,
                NorthlightGeometryMemory::Sample observed,std::uint64_t knownGap){
        until=now+250;
        total=observed.available<need.available?need.available:0;
        gap=!total&&knownGap<need.largest?need.largest:0;
    }
    template<class Available>
    bool ready(std::uint64_t now,std::uint64_t knownGap,Available available)const{
        return now>=until||(total&&available()>=total)||(gap&&knownGap>=gap);
    }
};
class Probe {
    bool remembered_=false;
    std::uint64_t first_=0,last_=0;
    Stats stats_;
    // Optional render work may defer a retry for an unavailable block. This
    // never grants an allocation and never supplies a measurement to callers.
    std::uint64_t retryAt_=0,failedLargest_=0;
    static bool validRange(std::uint64_t address,const Region& region,std::uint64_t maximum){
        // Avoid base+size overflow, accept the final address-space byte, and
        // require the fresh answer to contain the actual requested address.
        return address<=maximum&&region.base<=address&&region.size&&
            region.base<=maximum&&region.size-1<=maximum-region.base&&
            address-region.base<region.size;
    }
    void remember(const Region& region){
        remembered_=true;first_=region.base;last_=region.base+(region.size-1);
    }
public:
    void invalidate(){remembered_=false;retryAt_=failedLargest_=0;}
    const Stats& stats()const{return stats_;}
    // Status: bool(uint64_t& available), fresh GlobalMemoryStatusEx equivalent.
    // Query: bool(uint64_t address,Region&), fresh VirtualQuery equivalent.
    // A successful interior query may describe only the suffix from that page.
    template<class Status,class Query>
    Observation sample(const NorthlightGeometryMemory::Budget& required,Status status,Query query,
                       std::uint64_t maximum=std::numeric_limits<std::uintptr_t>::max(),
                       std::uint64_t optionalTick=0,const Hints* hints=nullptr){
        Observation out;++stats_.requests;
        if(!status(out.memory.available)){
            out.memory={};++stats_.statusFailures;invalidate();return out;
        }
        if(optionalTick&&out.memory.available<required.available){
            ++stats_.shortTotals;return out;
        }
        auto read=[&](std::uint64_t address,Region& region){
            ++out.regionQueries;++stats_.regionQueries;
            if(!query(address,region))return false;
            if(!validRange(address,region,maximum)){++stats_.malformedRegions;return false;}
            return true;
        };
        auto witness=[&](std::uint64_t address){
            Region region;
            if(!read(address,region)||!region.free||region.size<required.largest)return false;
            out.memory.largest=region.size;out.memory.valid=true;
            out.witnessOnly=true;++stats_.witnessHits;remember(region);return true;
        };
        if(remembered_&&first_<=maximum&&last_<=maximum){
            // These values choose where to ASK. Only the current response can
            // authorize a budget; splits, allocations and merges are rechecked.
            const auto first=first_,last=last_;
            if(witness(first))return out;
            // VirtualQuery reports only the suffix from the queried page. Ask
            // at the start of a sufficiently large tail window, not its last
            // byte, when an allocation has occupied/split the old base.
            const auto needed=std::max<std::uint64_t>(1,required.largest);
            // Keep the end address useful after a small tail witness. A later
            // larger budget may ask farther back; the fresh answer still has
            // to prove the entire requirement, even outside the old suffix.
            if(needed-1<=last){
                const auto tail=last-(needed-1);
                if(tail!=first&&witness(tail))return out;
                // After a successful tail query, even a small top-down
                // allocation can shorten that suffix below the threshold.
                // Ask once just below it before walking thousands of regions.
                if(tail==first&&first>=needed&&witness(first-needed))return out;
            }
        }
        // A sampler hint never carries a size into the admission decision.
        if(optionalTick&&hints){
            const auto need=std::max<std::uint64_t>(1,required.largest);
            if((hints->first&&hints->first<=maximum&&witness(hints->first))||
               (hints->last&&hints->last<=maximum&&hints->last>=need&&witness(hints->last-(need-1)))){
                ++stats_.hintHits;return out;
            }
        }
        // The fresh witness above can detect an early recovery. Smaller
        // requests and mandatory work bypass this optional retry delay.
        if(optionalTick&&optionalTick<retryAt_&&required.largest>=failedLargest_){
            ++stats_.deferredScans;return out;
        }
        if(optionalTick&&hints){
            if(hints->locate&&required.valid&&required.largest){
                ++stats_.reserveChecks;
                const auto address=hints->locate(required.largest);
                if(address&&address<=maximum&&witness(address)){++stats_.reserveHits;return out;}
            }
            // Optional work retries on a new usable hint or after the delay.
            // Mandatory callers still use the full scan below.
            ++stats_.boundedMisses;failedLargest_=required.largest;retryAt_=optionalTick+100;
            return out;
        }
        // A missing, occupied, malformed or too-small witness never rejects an
        // otherwise sufficient process: run the original full sweep instead.
        // Like the original walker, an API failure ends the observed scan.
        invalidate();out.fullScan=true;++stats_.fullScans;
        std::uint64_t address=0;
        for(;;){
            Region region;if(!read(address,region))break;
            if(region.free&&region.size>out.memory.largest){out.memory.largest=region.size;remember(region);}
            const auto last=region.base+(region.size-1);
            if(last==maximum)break;
            address=last+1;
        }
        out.memory.valid=out.memory.largest>0;
        if(optionalTick&&out.memory.valid&&out.memory.largest<required.largest){
            failedLargest_=required.largest;
            retryAt_=optionalTick+100;
        }
        return out;
    }
};
}
