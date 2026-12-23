#pragma once
#include "memory_admission_probe.h"
#include <windows.h>
#include <atomic>

namespace NorthlightMemoryAdmission {
// No cross-thread lifetime or consistency requirement. Even unrelated samples
// can only select addresses for a new VirtualQuery on the owning thread.
inline std::atomic<uintptr_t> hintFirst{0},hintLast{0};
inline void publishHint(uintptr_t first,uintptr_t last){
    hintFirst.store(first,std::memory_order_relaxed);hintLast.store(last,std::memory_order_relaxed);
}
inline uint64_t locateFreeBlock(uint64_t bytes){
    if(!bytes||bytes>SIZE_MAX)return 0;
    auto* region=VirtualAlloc(nullptr,SIZE_T(bytes),MEM_RESERVE,PAGE_NOACCESS);
    if(!region)return 0;
    const auto address=reinterpret_cast<uintptr_t>(region);
    return VirtualFree(region,0,MEM_RELEASE)?address:0;
}
inline NorthlightGeometryMemory::Sample processSample(Probe& probe,NorthlightGeometryMemory::Budget budget,bool* exact=nullptr,uint64_t optionalTick=0){
    // Remember only candidate addresses. Every admission gets current
    // aggregate availability and a fresh query of the candidate free block.
    // Only retryable x86 resources use bounded fallback. No page is committed.
    Hints hints;
    const bool bounded=sizeof(void*)==4&&optionalTick;
    if(bounded)hints={hintFirst.load(std::memory_order_relaxed),hintLast.load(std::memory_order_relaxed),locateFreeBlock};
    const auto result=probe.sample(budget,
        [](uint64_t& available){MEMORYSTATUSEX info={};info.dwLength=sizeof info;
            if(!GlobalMemoryStatusEx(&info))return false;available=NorthlightGeometryMemory::corrected(info.ullAvailVirtual);return true;},
        [](uint64_t address,NorthlightMemoryAdmission::Region& output){MEMORY_BASIC_INFORMATION region={};
            if(VirtualQuery(reinterpret_cast<const void*>(uintptr_t(address)),&region,sizeof region)!=sizeof region)return false;
            output.base=uint64_t(reinterpret_cast<uintptr_t>(region.BaseAddress));output.size=uint64_t(region.RegionSize);output.free=region.State==MEM_FREE;return true;},
        uint64_t(std::numeric_limits<uintptr_t>::max()),optionalTick,bounded?&hints:nullptr);
    if(exact)*exact=result.fullScan;
    return result.memory;
}

// A driver may fault before it can return an allocation failure. A reservation
// tests the aligned address range without committing or touching any pages.
inline bool canReserve(uint64_t bytes){
    return locateFreeBlock(bytes)!=0;
}
}
