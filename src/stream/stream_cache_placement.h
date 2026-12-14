#pragma once
#include "cache_topology_windows.h"
#include <cstring>

namespace NorthlightStream {
template<class Function> inline Function cpuSetFunction(HMODULE kernel,const char* name){
    auto proc=GetProcAddress(kernel,name);
    static_assert(sizeof(proc)==sizeof(Function));
    Function result;
    std::memcpy(&result,&proc,sizeof result);
    return result;
}

// On a two-chiplet CPU, keep the game's producer, D3D9 replay and the
// runtime's own workers near the same L3. CPU sets leave affinity alone.
// Process defaults only affect threads with no selection of their own.
class CachePlacement {
    using Query=BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT,PUSHORT);
    using Select=BOOL(WINAPI*)(HANDLE,PGROUP_AFFINITY,USHORT);
    Query query_=nullptr;
    Select select_=nullptr;
    GROUP_AFFINITY preferred_{};

    static bool unassigned(Query query,HANDLE handle){
        GROUP_AFFINITY value{};
        USHORT count=0;
        return query(handle,&value,1,&count)&&!count;
    }
    static bool eligible(Query query,DWORD id,DWORD_PTR system){
        HANDLE thread=OpenThread(THREAD_QUERY_INFORMATION,FALSE,id);
        if(!thread)return false;
        GROUP_AFFINITY group{};
        const bool ok=GetProcessIdOfThread(thread)==GetCurrentProcessId()&&
              GetThreadGroupAffinity(thread,&group)&&group.Group==0&&group.Mask==system&&
              unassigned(query,thread);
        CloseHandle(thread);
        return ok;
    }
    bool selected()const{
        GROUP_AFFINITY value{};
        USHORT count=0;
        return query_(GetCurrentProcess(),&value,1,&count)&&count==1&&value.Group==0&&value.Mask==preferred_.Mask;
    }
public:
    CachePlacement()=default;
    CachePlacement(const CachePlacement&)=delete;
    CachePlacement& operator=(const CachePlacement&)=delete;
    ~CachePlacement(){reset();}
    void reset()noexcept{
        // A later selection by the user or a launcher takes precedence.
        if(preferred_.Mask&&selected())select_(GetCurrentProcess(),nullptr,0);
        preferred_={};
    }
    DWORD_PTR start(DWORD game,DWORD replay)noexcept{
        if(!game||!replay||game==replay||game!=GetCurrentThreadId()||preferred_.Mask)return 0;
        wchar_t setting[2]{};
        if(GetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",setting,2)==1&&setting[0]==L'0')return 0;
        auto kernel=GetModuleHandleW(L"kernel32.dll");
        if(!kernel)return 0;
        const auto threads=cpuSetFunction<Query>(kernel,"GetThreadSelectedCpuSetMasks");
        query_=cpuSetFunction<Query>(kernel,"GetProcessDefaultCpuSetMasks");
        select_=cpuSetFunction<Select>(kernel,"SetProcessDefaultCpuSetMasks");
        auto process=GetCurrentProcess();
        if(!threads||!query_||!select_)return 0;
        const auto mask=NorthlightCacheTopology::preferred(process);
        DWORD_PTR allowed=0,system=0;
        if(!mask||!GetProcessAffinityMask(process,&allowed,&system)||system!=allowed||
           !eligible(threads,game,system)||!eligible(threads,replay,system)||!unassigned(query_,process))return 0;
        GROUP_AFFINITY preference{};
        preference.Mask=mask;
        if(!select_(process,&preference,1))return 0;
        preferred_=preference;
        if(!selected()){reset();return 0;}
        return mask;
    }
};
}
