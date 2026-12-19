#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace NorthlightPointShadow {
// Exclude tagged glass only from the cube of its owning emitter. The same
// triangle still blocks sunlight and other lamps. Zero never proves ownership.
inline bool ownEmitter(uint64_t source,uint64_t materialSource){
    return source!=0&&source==materialSource;
}

// Build on immutable geometry, then look up only the current emitter's
// batches, placement/material pairs or material IDs. Never index untagged
// geometry. A source may own several disconnected parts.
template<class Part>
class EmitterIndex {
    using Entry=std::pair<uint64_t,Part>;
    using Iterator=typename std::vector<Entry>::const_iterator;
    std::vector<Entry> entries;
public:
    struct Range {
        Iterator first,second;
        bool contains(const Part& part)const{
            if(first==second)return false;
            if(second-first==1)return first->second==part;
            const auto it=std::lower_bound(first,second,part,[](const Entry& e,const Part& p){return e.second<p;});
            return it!=second&&it->second==part;
        }
    };
    void add(uint64_t owner,Part part){if(owner)entries.emplace_back(owner,part);}
    void seal(){std::sort(entries.begin(),entries.end());}
    void clear(){std::vector<Entry>().swap(entries);}
    Range find(uint64_t source)const{
        if(!source||entries.empty())return {entries.end(),entries.end()};
        const auto first=std::lower_bound(entries.begin(),entries.end(),source,[](const Entry& e,uint64_t id){return e.first<id;});
        const auto end=std::upper_bound(first,entries.end(),source,[](uint64_t id,const Entry& e){return id<e.first;});
        return {first,end};
    }
};

// Subtract sorted emitter intervals after culling. Spans are in the caller's
// units (triangles for replay, vertices for a packed geometry bank).
struct CasterRun {
    uint32_t first,end;
    template<class Runs> void exclude(uint32_t begin,uint32_t after,Runs& out){
        if(begin>first)out.push_back({first,std::min(begin,end)-first});
        first=std::min(end,std::max(first,after));
    }
    template<class Runs> void finish(Runs& out)const{
        if(first<end)out.push_back({first,end-first});
    }
};
template<class Mask,class Runs>
void casterRuns(const Mask& owned,Runs& out){
    out.clear();
    CasterRun run{0,uint32_t(owned.size())};
    for(uint32_t i=0;i<run.end;++i)if(owned[i])run.exclude(i,i+1,out);
    run.finish(out);
}
}
