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
    GROUP_AFFINITY preferred_{},lanes_{};
    Query threadQuery_=nullptr;
    Select threadSelect_=nullptr;
    HANDLE laneThreads_[2]{};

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
    static bool selected(Query query,HANDLE handle,ULONG_PTR mask){
        GROUP_AFFINITY value{};
        USHORT count=0;
        return query(handle,&value,1,&count)&&count==1&&value.Group==0&&value.Mask==mask;
    }
    bool placeLane(HANDLE& slot,DWORD id){
        HANDLE thread=OpenThread(THREAD_QUERY_INFORMATION|THREAD_SET_INFORMATION,FALSE,id);
        if(!thread)return false;
        if(GetProcessIdOfThread(thread)!=GetCurrentProcessId()||!unassigned(threadQuery_,thread)||
           !threadSelect_(thread,&lanes_,1)){
            CloseHandle(thread);
            return false;
        }
        // Keep the actual handle through reset so a recycled TID is never touched.
        slot=thread;
        return selected(threadQuery_,thread,lanes_.Mask);
    }
public:
    CachePlacement()=default;
    CachePlacement(const CachePlacement&)=delete;
    CachePlacement& operator=(const CachePlacement&)=delete;
    ~CachePlacement(){reset();}
    void reset()noexcept{
        // A later selection by the user or a launcher takes precedence.
        if(preferred_.Mask&&selected(query_,GetCurrentProcess(),preferred_.Mask))select_(GetCurrentProcess(),nullptr,0);
        preferred_={};
        for(auto& thread:laneThreads_)if(thread){
            if(selected(threadQuery_,thread,lanes_.Mask))threadSelect_(thread,nullptr,0);
            CloseHandle(thread);
            thread=nullptr;
        }
        lanes_={};
    }
    DWORD_PTR laneMask()const noexcept{return lanes_.Mask;}
    DWORD_PTR start(DWORD game,DWORD replay,bool preferReplay=false)noexcept{
        if(!game||!replay||game==replay||game!=GetCurrentThreadId()||preferred_.Mask)return 0;
        // "cores" keeps producer, replay and workers on the large L3 while
        // asking Windows to avoid scheduling two of them on SMT siblings.
        wchar_t setting[8]{};
        const auto length=GetEnvironmentVariableW(L"NORTHLIGHT_CACHE_PLACEMENT",setting,8);
        if(length==1&&setting[0]==L'0')return 0;
        using Policy=NorthlightCacheTopology::Policy;
        auto policy=preferReplay&&!length?Policy::Replay:Policy::Shared;
        if(length==6&&!std::memcmp(setting,L"replay",6*sizeof(wchar_t)))policy=Policy::Replay;
        if(length==5&&!std::memcmp(setting,L"cores",5*sizeof(wchar_t)))policy=Policy::Cores;
        if(length==5&&!std::memcmp(setting,L"split",5*sizeof(wchar_t)))policy=Policy::Split;
        auto kernel=GetModuleHandleW(L"kernel32.dll");
        if(!kernel)return 0;
        threadQuery_=cpuSetFunction<Query>(kernel,"GetThreadSelectedCpuSetMasks");
        query_=cpuSetFunction<Query>(kernel,"GetProcessDefaultCpuSetMasks");
        select_=cpuSetFunction<Select>(kernel,"SetProcessDefaultCpuSetMasks");
        auto process=GetCurrentProcess();
        if(!threadQuery_||!query_||!select_)return 0;
        const auto plan=NorthlightCacheTopology::placement(process,policy);
        const auto mask=plan.workers;
        DWORD_PTR allowed=0,system=0;
        if(!mask||!GetProcessAffinityMask(process,&allowed,&system)||system!=allowed||
           !eligible(threadQuery_,game,system)||!eligible(threadQuery_,replay,system)||!unassigned(query_,process))return 0;
        if(plan.lanes){
            threadSelect_=cpuSetFunction<Select>(kernel,"SetThreadSelectedCpuSetMasks");
            lanes_.Mask=plan.lanes;
            if(!threadSelect_||(policy==Policy::Split&&!placeLane(laneThreads_[0],game))||
               !placeLane(laneThreads_[1],replay)){
                reset();
                if(policy!=Policy::Replay)return 0;
            }
        }
        GROUP_AFFINITY preference{};
        preference.Mask=mask;
        if(!unassigned(query_,process)||!select_(process,&preference,1)){reset();return 0;}
        preferred_=preference;
        if(!selected(query_,process,mask)){reset();return 0;}
        return mask;
    }
};
}
