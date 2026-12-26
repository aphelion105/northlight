#pragma once
#include "job_system.h"
#include "quality_settings.h"

namespace NorthlightJobs {
// 'cores' already excludes a running replay thread. A process may have a
// smaller affinity mask, or only SMT siblings available. Grow beyond four
// only after confirming at least eight independent cores. Reserve logical
// processors for the game, driver and replay. No affinity is changed.
struct Topology { unsigned logical=0,physical=0; };
inline unsigned replayWorkers(unsigned cores,Topology t){
    if(!t.logical)return workerCount(cores);
    const unsigned available=std::min(cores,t.logical-1);
    const unsigned baseline=workerCount(available);
    if(t.physical<8||t.physical>t.logical||available<=6)return baseline;
    return std::min({MaxWorkers,t.physical-2,available-2});
}

// Set the implicit D3D9 solver budget once, before the background worker
// starts. Explicit INI settings (including GIThreads=1) always win.
inline void defaultSolverThreads(NorthlightQuality::Settings& s,Topology t){
    if(!s.gi||!s.replayJobs||s.giThreads!=1||t.physical<8||t.physical>t.logical)return;
    std::size_t i=0;
    for(const auto& key:NorthlightQuality::Keys){
        if(key.field==&NorthlightQuality::Settings::giThreads){
            if(s.origin[i]=='d'||s.origin[i]=='p')
                s.giThreads=t.logical<12?2u:t.physical<10?3u:4u;
            return;
        }
        ++i;
    }
}
}

#if defined(_WIN32) && defined(__i386__)
#include <windows.h>
#include <vector>
namespace NorthlightJobs {
inline Topology processTopology() noexcept try{
    DWORD_PTR mask=0,system=0;
    if(!GetProcessAffinityMask(GetCurrentProcess(),&mask,&system)||!mask)return {};
    Topology result;
    for(auto bits=mask;bits;bits&=bits-1)++result.logical;
    // A 32-bit mask cannot describe the complete layout on larger hosts.
    if(result.logical<8||GetActiveProcessorGroupCount()!=1||GetActiveProcessorCount(0)>sizeof(mask)*8)return result;
    DWORD bytes=0;
    using Entry=SYSTEM_LOGICAL_PROCESSOR_INFORMATION;
    if(GetLogicalProcessorInformation(nullptr,&bytes)||GetLastError()!=ERROR_INSUFFICIENT_BUFFER||
       !bytes||bytes%sizeof(Entry))return result;
    std::vector<Entry> records(bytes/sizeof(Entry));
    if(!GetLogicalProcessorInformation(records.data(),&bytes))return result;
    DWORD_PTR covered=0;
    unsigned cores=0;
    for(std::size_t i=0;i<bytes/sizeof(Entry);++i){
        const auto& entry=records[i];
        if(entry.Relationship!=RelationProcessorCore)continue;
        const auto allowed=entry.ProcessorMask&mask;
        if(!allowed)continue;
        if(allowed&covered)return result;
        covered|=allowed;
        ++cores;
    }
    if(covered==mask)result.physical=cores;
    return result;
}catch(...){return {};}
}
#endif
