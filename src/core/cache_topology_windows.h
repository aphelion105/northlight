#pragma once
#include <windows.h>
#include <vector>

// The photo launcher and the live renderer use the same topology proof.
// Leave symmetric CPUs, partial visibility and multiple groups alone.
namespace NorthlightCacheTopology {
inline unsigned population(ULONG_PTR bits){
    unsigned count=0;
    while(bits){bits&=bits-1;++count;}
    return count;
}

inline ULONG_PTR largerL3(const SYSTEM_LOGICAL_PROCESSOR_INFORMATION* records,
                          std::size_t count,ULONG_PTR system){
    ULONG_PTR masks[2]{};
    DWORD sizes[2]{};
    unsigned caches=0;
    for(std::size_t i=0;i<count;++i){
        const auto& entry=records[i];
        if(entry.Relationship!=RelationCache||entry.Cache.Level!=3||entry.Cache.Type!=CacheUnified)continue;
        if(caches==2)return 0;
        masks[caches]=entry.ProcessorMask;
        sizes[caches++]=entry.Cache.Size;
    }
    if(caches!=2||!masks[0]||!masks[1]||!sizes[0]||!sizes[1]||
       (masks[0]&masks[1])||(masks[0]|masks[1])!=system||
       population(masks[0])!=population(masks[1]))return 0;
    const unsigned large=sizes[1]>sizes[0]?1:0;
    return sizes[large]/sizes[1-large]>=2?masks[large]:0;
}

// Pick a single logical processor on each core sharing this cache. Logical
// processor numbers need not be adjacent. Keep the original preference on
// incomplete or mixed SMT topologies, or if a core spans the cache boundary.
struct Placement {
    ULONG_PTR workers=0,lanes=0;
};
enum class Policy { Shared, Cores, Split, Replay };

// Keep the full cache available to the process. On an eight-core or
// larger cache, the ordered replay thread can share its CPUs while
// avoiding the physical core that fields processor 0's interrupts.
inline ULONG_PTR replayMask(const SYSTEM_LOGICAL_PROCESSOR_INFORMATION* records,
                            std::size_t count,ULONG_PTR cache) noexcept {
    if(!records||!(cache&1))return 0;
    ULONG_PTR covered=0,primary=0;
    unsigned cores=0,width=0;
    for(std::size_t i=0;i<count;++i){
        const auto& item=records[i];
        if(item.Relationship!=RelationProcessorCore)continue;
        const auto mask=item.ProcessorMask;
        if(!(mask&cache))continue;
        if((mask&~cache)||(mask&covered))return 0;
        const auto threads=population(mask);
        if(threads>2||(width&&width!=threads))return 0;
        width=threads;
        covered|=mask;
        if(mask&1)primary=mask;
        ++cores;
    }
    return cores>=8&&covered==cache?cache&~primary:0;
}
inline Placement layout(const SYSTEM_LOGICAL_PROCESSOR_INFORMATION* records,
                        std::size_t count,ULONG_PTR cache,Policy policy){
    if(!cache||policy==Policy::Shared)return {cache,0};
    if(policy==Policy::Replay)return {cache,replayMask(records,count,cache)};
    ULONG_PTR covered=0,selected=0,high=0,next=0;
    for(std::size_t i=0;i<count;++i){
        const auto& entry=records[i];
        if(entry.Relationship!=RelationProcessorCore)continue;
        const auto pair=entry.ProcessorMask;
        if(!(pair&cache))continue;
        if((pair&cache)!=pair||(pair&covered)||population(pair)!=2)return {cache,0};
        covered|=pair;
        selected|=pair&(~pair+1);
        // Keep the choice deterministic even if Windows reorders records.
        if(pair>high){next=high;high=pair;}
        else if(pair>next)next=pair;
    }
    if(covered!=cache)return {cache,0};
    if(policy==Policy::Cores)return {selected,0};
    // Keep at least six physical cores for the backend and other workers.
    if(population(selected)<8)return {cache,0};
    const auto lanes=high|next;
    return {cache&~lanes,selected&lanes};
}

inline Placement placement(HANDLE process,Policy policy) noexcept try{
    DWORD_PTR allowed=0,system=0;
    if(GetActiveProcessorGroupCount()!=1||GetActiveProcessorCount(0)>sizeof(ULONG_PTR)*8||
       !GetProcessAffinityMask(process,&allowed,&system)||allowed!=system)return {};
    DWORD bytes=0;
    if(GetLogicalProcessorInformation(nullptr,&bytes)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||
       !bytes||bytes%sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION))return {};
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> records(bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if(!GetLogicalProcessorInformation(records.data(),&bytes))return {};
    const auto count=bytes/sizeof(records.front());
    const auto cache=largerL3(records.data(),count,system);
    return layout(records.data(),count,cache,policy);
}catch(...){return {};}

inline ULONG_PTR preferred(HANDLE process) noexcept {
    return placement(process,Policy::Shared).workers;
}
}
