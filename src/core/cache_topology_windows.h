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

inline ULONG_PTR preferred(HANDLE process) noexcept try{
    DWORD_PTR allowed=0,system=0;
    if(GetActiveProcessorGroupCount()!=1||GetActiveProcessorCount(0)>sizeof(ULONG_PTR)*8||
       !GetProcessAffinityMask(process,&allowed,&system)||allowed!=system)return 0;
    DWORD bytes=0;
    if(GetLogicalProcessorInformation(nullptr,&bytes)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||
       !bytes||bytes%sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION))return 0;
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> records(bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if(!GetLogicalProcessorInformation(records.data(),&bytes))return 0;
    return largerL3(records.data(),bytes/sizeof(records.front()),system);
}catch(...){return 0;}
}
