#pragma once
// Which frame first draws a measured request's probes. Kept free of Vulkan for tests/vklayer_logic.cpp.
#include <cstdint>
#include <string>

namespace nlvk {
// Carried from the request into each publication. id 0: not measured.
struct ProbeArrivalTag {
    uint64_t id=0,startNs=0,startFrame=0;
    unsigned solved=0;                     // valid probes this request added so far; cache reuse is not counted
    bool complete=false,distant=false;     // near window finished; publication carries new coarse probes
};

// A request for the same static probes takes over the measurement: it may find them all cached and replace a publication
// that no frame has drawn yet. Once the cache was cleared, a completed measurement has nothing left to deliver.
inline ProbeArrivalTag continueArrival(const ProbeArrivalTag& previous,const ProbeArrivalTag& next,bool sameSolve,bool cacheKept){
    return next.id&&sameSolve&&previous.id&&(cacheKept||!previous.complete)?previous:next;
}

// Log fields that match a solve's cost to its arrival lines, which carry the predecessor's id after a takeover.
inline std::string measureIds(uint64_t request,const ProbeArrivalTag& tag){
    return "request="+std::to_string(request)+" arrival="+std::to_string(tag.id);
}

// Render thread: feed it the tag of every publication that reaches the atlas.
struct ProbeArrival {
    enum : unsigned {First=1,Complete=2,Distant=4,Abandoned=8};
    uint64_t id=0;
    bool first=false,complete=false,distant=false;
    unsigned consume(const ProbeArrivalTag& tag){
        if(!tag.id)return 0;
        unsigned events=0;
        if(tag.id!=id){
            if(first&&!complete)events|=Abandoned;
            id=tag.id;first=complete=distant=false;
        }
        if(tag.distant&&!distant){distant=true;events|=Distant;}
        if(!tag.solved)return events;
        if(!first){first=true;events|=First;}
        if(tag.complete&&!complete){complete=true;events|=Complete;}
        return events;
    }
};
}
