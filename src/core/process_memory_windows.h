#pragma once
#include "memory_admission_probe.h"
#include <windows.h>

namespace NorthlightMemoryAdmission {
inline NorthlightGeometryMemory::Sample processSample(Probe& probe,NorthlightGeometryMemory::Budget budget,bool* exact=nullptr){
    // Remember only candidate addresses. Every admission gets current
    // aggregate availability and a fresh query of the candidate free block.
    // A stale/small witness falls back to the complete address-space walk.
    const auto result=probe.sample(budget,
        [](uint64_t& available){MEMORYSTATUSEX info={};info.dwLength=sizeof info;
            if(!GlobalMemoryStatusEx(&info))return false;available=NorthlightGeometryMemory::corrected(info.ullAvailVirtual);return true;},
        [](uint64_t address,NorthlightMemoryAdmission::Region& output){MEMORY_BASIC_INFORMATION region={};
            if(VirtualQuery(reinterpret_cast<const void*>(uintptr_t(address)),&region,sizeof region)!=sizeof region)return false;
            output.base=uint64_t(reinterpret_cast<uintptr_t>(region.BaseAddress));output.size=uint64_t(region.RegionSize);output.free=region.State==MEM_FREE;return true;},
        uint64_t(std::numeric_limits<uintptr_t>::max()));
    if(exact)*exact=result.fullScan;
    return result.memory;
}

// A driver may fault before it can return an allocation failure. A reservation
// tests the aligned address range without committing or touching any pages.
inline bool canReserve(uint64_t bytes){
    if(!bytes||bytes>SIZE_MAX)return false;
    auto* region=VirtualAlloc(nullptr,SIZE_T(bytes),MEM_RESERVE,PAGE_NOACCESS);
    if(!region)return false;
    VirtualFree(region,0,MEM_RELEASE);
    return true;
}
}
