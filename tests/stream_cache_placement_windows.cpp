#include "stream_cache_placement.h"
#include <cassert>
#include <cstdio>

static DWORD WINAPI waitForRelease(void* ready){
    return WaitForSingleObject(ready,30000)==WAIT_OBJECT_0?0:1;
}

int main(){
    using namespace NorthlightCacheTopology;
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION entries[3]{};
    for(auto& cache:entries){
        cache.Relationship=RelationCache;cache.Cache.Level=3;cache.Cache.Type=CacheUnified;
        cache.Cache.Size=32u<<20;
    }
    entries[0].ProcessorMask=15;entries[1].ProcessorMask=240;
    assert(!largerL3(entries,2,255));
    entries[0].Cache.Size=96u<<20;
    assert(largerL3(entries,2,255)==15);
    assert(!largerL3(entries,2,127));
    assert(!largerL3(entries,3,255));
    entries[2].Cache.Level=2;
    assert(largerL3(entries,3,255)==15);
    entries[1].ProcessorMask=241;
    assert(!largerL3(entries,3,255));
    entries[1].ProcessorMask=48;
    assert(!largerL3(entries,3,63));
    entries[1].ProcessorMask=240;std::swap(entries[1],entries[0]);
    assert(largerL3(entries,3,255)==15);
    entries[1].Cache.Size=63u<<20;
    assert(!largerL3(entries,3,255));
    std::puts("PASS L3 topology, uniform caches, restricted visibility, overlap and ambiguity");

    NorthlightStream::CachePlacement placement;
    const auto caller=GetCurrentThreadId();
    assert(!placement.start(caller,caller));
    auto event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(event);
    DWORD worker=0;
    HANDLE handle=CreateThread(nullptr,0,waitForRelease,event,0,&worker);
    assert(handle&&worker&&worker!=caller);
    assert(!placement.start(worker,caller));
    auto topology=preferred(GetCurrentProcess());
    const auto hint=placement.start(caller,worker);
    assert(!hint||hint==topology);
    if(hint){
        const auto kernel=GetModuleHandleW(L"kernel32.dll");
        const auto query=NorthlightStream::cpuSetFunction<BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT,PUSHORT)>(
            kernel,"GetThreadSelectedCpuSetMasks");
        const auto select=NorthlightStream::cpuSetFunction<BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT)>(
            kernel,"SetThreadSelectedCpuSetMasks");
        const auto queryProcess=NorthlightStream::cpuSetFunction<BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT,PUSHORT)>(
            kernel,"GetProcessDefaultCpuSetMasks");
        const auto setProcess=NorthlightStream::cpuSetFunction<BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT)>(
            kernel,"SetProcessDefaultCpuSetMasks");
        const auto selection=[](auto read,HANDLE object){
            GROUP_AFFINITY group{};USHORT n=0;assert(read(object,&group,1,&n));
            return n?group.Mask:0;
        };
        auto process=GetCurrentProcess();
        assert(selection(queryProcess,process)==hint);
        assert(!selection(query,handle)&&!selection(query,GetCurrentThread()));
        assert(!placement.start(caller,worker));
        placement.reset();
        assert(!selection(queryProcess,process));
        GROUP_AFFINITY chosen{};chosen.Mask=hint&(~hint+1);
        assert(select(handle,&chosen,1));
        assert(!placement.start(caller,worker));
        assert(!selection(queryProcess,process)&&selection(query,handle)==chosen.Mask);
        assert(select(handle,nullptr,0));
        assert(setProcess(process,&chosen,1));
        assert(!placement.start(caller,worker));
        assert(selection(queryProcess,process)==chosen.Mask);
        assert(setProcess(process,nullptr,0));
        assert(placement.start(caller,worker)==hint);
        assert(setProcess(process,&chosen,1));
        placement.reset();
        assert(selection(queryProcess,process)==chosen.Mask);
        assert(setProcess(process,nullptr,0));
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"0"));
        assert(!placement.start(caller,worker)&&!selection(queryProcess,process));
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",nullptr));
        std::puts("PASS scoped process defaults, thread overrides, user changes and opt-out");
    }
    assert(SetEvent(event)&&WaitForSingleObject(handle,5000)==WAIT_OBJECT_0);
    CloseHandle(handle);CloseHandle(event);
    std::printf("PASS optional Windows placement topology=%lx selected=%lx\n",static_cast<unsigned long>(topology),static_cast<unsigned long>(hint));
}
