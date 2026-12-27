#include "stream_cache_placement.h"
#include <algorithm>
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

    SYSTEM_LOGICAL_PROCESSOR_INFORMATION cores[6]{};
    // The logical siblings deliberately use non-adjacent indices.
    for(unsigned i=0;i<4;++i){
        cores[i].Relationship=RelationProcessorCore;
        cores[i].ProcessorMask=0x11u<<i;
    }
    cores[4].Relationship=RelationCache;cores[4].ProcessorMask=255;
    cores[5].Relationship=RelationProcessorCore;cores[5].ProcessorMask=0x300u;
    const auto onePerCore=[](const auto* rows,unsigned count,ULONG_PTR mask){
        return layout(rows,count,mask,Policy::Cores).workers;
    };
    assert(!layout(cores,6,0xff,Policy::Split).lanes);
    assert(onePerCore(cores,6,0xff)==0x0f);
    assert(onePerCore(cores,6,0xcc)==0x0c);
    assert(onePerCore(cores,6,0)==0);
    assert(onePerCore(cores,3,0xff)==0xff);
    assert(onePerCore(cores,6,0x7f)==0x7f);
    cores[3].ProcessorMask=0x08;
    assert(onePerCore(cores,6,0xff)==0xff);
    cores[3].ProcessorMask=0x81;
    assert(onePerCore(cores,6,0xff)==0xff);
    cores[3].ProcessorMask=0x8c;
    assert(onePerCore(cores,6,0xff)==0xff);
    std::puts("PASS physical cores, non-adjacent siblings, incomplete and conflicting masks");

    SYSTEM_LOGICAL_PROCESSOR_INFORMATION group[8]{};
    for(unsigned i=0;i<8;++i){
        group[i].Relationship=RelationProcessorCore;
        group[i].ProcessorMask=3u<<(2*i);
    }
    std::swap(group[0],group[7]);
    const auto replay=layout(group,8,0xffff,Policy::Replay);
    assert(replay.workers==0xffff&&replay.lanes==0xfffc);
    assert(!replayMask(group,8,0x3fff));
    assert(!replayMask(group,8,0xfffc));
    assert(!replayMask(group,7,0xffff));
    assert(!replayMask(nullptr,8,0xffff));
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION other[9]{};
    for(unsigned i=0;i<8;++i){
        other[i].Relationship=RelationProcessorCore;
        other[i].ProcessorMask=ULONG_PTR{1}<<i;
    }
    assert(replayMask(other,8,255)==254);
    for(unsigned i=0;i<8;++i)other[i].ProcessorMask|=ULONG_PTR{1}<<(31-i);
    assert(replayMask(other,8,0xff0000ffu)==0x7f0000feu);
    std::reverse(other,other+8);
    assert(replayMask(other,8,0xff0000ffu)==0x7f0000feu);
    other[8]=other[1];
    assert(!replayMask(other,9,0xff0000ffu));
    other[0].ProcessorMask=0x80;
    assert(!replayMask(other,8,0xfe0000ffu));
    other[0].ProcessorMask=0x1000080;
    assert(!replayMask(other,8,0xfe0000ffu));
#if defined(_WIN64)
    // An SMT sibling may be in the upper half of the 64-bit processor mask.
    for(unsigned i=0;i<8;++i)other[i].ProcessorMask=(ULONG_PTR{1}<<i)|(ULONG_PTR{1}<<(63-i));
    const auto wide=layout(other,8,0xff000000000000ffull,Policy::Replay);
    assert(wide.workers==0xff000000000000ffull&&wide.lanes==0x7f000000000000feull);
#endif
    const auto split=layout(group,8,0xffff,Policy::Split);
    assert(split.workers==0xfff&&split.lanes==0x5000);
    group[2].ProcessorMask=group[3].ProcessorMask;
    const auto ambiguous=layout(group,8,0xffff,Policy::Split);
    assert(ambiguous.workers==0xffff&&!ambiguous.lanes);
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
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",nullptr));
        const auto ordered=NorthlightCacheTopology::placement(process,Policy::Replay);
        assert(placement.start(caller,worker,true)==hint);
        assert(selection(queryProcess,process)==hint);
        assert(selection(query,handle)==ordered.lanes&&placement.laneMask()==ordered.lanes);
        assert(!selection(query,GetCurrentThread()));
        placement.reset();
        assert(!selection(queryProcess,process)&&!selection(query,handle));
        if(ordered.lanes){
            assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"replay"));
            assert(placement.start(caller,worker)==hint&&placement.laneMask()==ordered.lanes);
            assert(select(handle,&chosen,1));
            placement.reset();
            assert(selection(query,handle)==chosen.Mask);
            assert(!placement.start(caller,worker,true)&&!selection(queryProcess,process));
            assert(select(handle,nullptr,0));
            std::puts("PASS replay CPU set ownership and replacement");
        }
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"shared"));
        assert(placement.start(caller,worker,true)==hint&&!placement.laneMask());
        assert(!selection(query,handle)&&!selection(query,GetCurrentThread()));
        placement.reset();
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"cores"));
        const auto physical=NorthlightCacheTopology::placement(process,Policy::Cores).workers;
        assert(physical&&(physical&hint)==physical);
        assert(placement.start(caller,worker)==physical);
        assert(selection(queryProcess,process)==physical);
        assert(!selection(query,handle)&&!selection(query,GetCurrentThread()));
        placement.reset();
        assert(!selection(queryProcess,process));
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"split"));
        const auto plan=NorthlightCacheTopology::placement(process,Policy::Split);
        assert(placement.start(caller,worker)==plan.workers);
        assert(selection(queryProcess,process)==plan.workers);
        assert(placement.laneMask()==plan.lanes&&selection(query,handle)==plan.lanes);
        assert(selection(query,GetCurrentThread())==plan.lanes);
        placement.reset();
        assert(!selection(queryProcess,process)&&!selection(query,GetCurrentThread())&&!selection(query,handle));
        if(plan.lanes){
            assert(placement.start(caller,worker)==plan.workers);
            assert(select(handle,&chosen,1));
            placement.reset();
            assert(selection(query,handle)==chosen.Mask);
            assert(!selection(query,GetCurrentThread())&&!selection(queryProcess,process));
            assert(!placement.start(caller,worker));
            assert(select(handle,nullptr,0));
            std::puts("PASS split lane ownership, cleanup and user override");
        }
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"cores-extra"));
        assert(placement.start(caller,worker)==hint);
        placement.reset();
        assert(!selection(queryProcess,process));
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",L"0"));
        assert(!placement.start(caller,worker)&&!selection(queryProcess,process));
        assert(SetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",nullptr));
        std::puts("PASS scoped process defaults, thread overrides, user changes and opt-out");
    }
    assert(SetEvent(event)&&WaitForSingleObject(handle,5000)==WAIT_OBJECT_0);
    CloseHandle(handle);CloseHandle(event);
    std::printf("PASS optional Windows placement topology=%llx selected=%llx\n",static_cast<unsigned long long>(topology),static_cast<unsigned long long>(hint));
}
