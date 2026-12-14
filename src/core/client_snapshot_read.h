#pragma once
#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <cstring>

extern "C" int __cdecl NorthlightCopyClientInput(void*,const void*,unsigned);

namespace NorthlightClientSnapshot {
class Scope;
inline thread_local Scope* active=nullptr;

// The last capture supplies addresses, never contents or permission to
// read. Validate current mappings together, once per producer observation.
// Unknown, swapped, guarded or changing pages keep the system reader.
struct PageHints {
    static constexpr unsigned Capacity=1024;
    PSAPI_WORKING_SET_EX_INFORMATION entries[Capacity]{};
    unsigned count=0;

    static bool readable(PSAPI_WORKING_SET_EX_BLOCK page){
        if(!page.Valid||page.Bad)return false;
        switch(page.Win32Protection){
        case PAGE_READONLY:case PAGE_READWRITE:case PAGE_WRITECOPY:
        case PAGE_EXECUTE_READ:case PAGE_EXECUTE_READWRITE:case PAGE_EXECUTE_WRITECOPY:return true;
        default:return false;
        }
    }
    bool check(){
        using Query=BOOL(WINAPI*)(HANDLE,PVOID,DWORD);
        static const Query query=[]{
            const auto proc=GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"K32QueryWorkingSetEx");
            Query value;
            static_assert(sizeof(value)==sizeof(proc));
            std::memcpy(&value,&proc,sizeof value);
            return value;
        }();
        return query&&count>=12&&query(GetCurrentProcess(),entries,count*sizeof(*entries));
    }
};

// Each slot identifies a page validated for this capture only. Check a
// bounded run of neighbors so simultaneously visible records can share
// a hash bucket. A full run falls back to ReadProcessMemory.
class Scope {
    static constexpr unsigned Slots=2*PageHints::Capacity;
    // At most two Win32 x86 pages, including unaligned model arrays.
    static constexpr unsigned MaxRead=4096;
    static constexpr std::uintptr_t Observed=1u<<31;
    std::uintptr_t pages[Slots]{};
    unsigned char bytes[MaxRead];
    Scope* previous;
    PageHints* next;

    std::uintptr_t* locate(std::uintptr_t page){
        const unsigned start=page^(page>>11);
        for(unsigned i=0;i<8;++i){
            auto& current=pages[(start+i)&(Slots-1)];
            if(!current||(current&~Observed)==page)return &current;
        }
        return nullptr;
    }
    void remember(std::uintptr_t page,std::uintptr_t* slot){
        if(!slot||*slot==(page|Observed))return;
        *slot=page|Observed;
        if(next&&next->count<PageHints::Capacity){
            auto& hint=next->entries[next->count++];
            hint.VirtualAddress=reinterpret_cast<void*>(page<<12);
            hint.VirtualAttributes.Flags=0;
        }
    }
public:
    explicit Scope(PageHints* hints=nullptr):previous(active),next(active?nullptr:hints){
        if(next){
            if(next->check())for(unsigned i=0;i<next->count;++i){
                auto& hint=next->entries[i];
                if(!PageHints::readable(hint.VirtualAttributes))continue;
                const auto page=reinterpret_cast<std::uintptr_t>(hint.VirtualAddress)>>12;
                if(auto* slot=locate(page))*slot=page;
            }
            next->count=0;
        }
        active=this;
    }
    Scope(const Scope&)=delete;
    Scope& operator=(const Scope&)=delete;
    ~Scope(){active=previous;}
    static int __cdecl read(std::uintptr_t address,void* out,std::size_t size){
        const auto* source=reinterpret_cast<const void*>(address);
        SIZE_T copied=0;
        const auto systemRead=[&]{return ReadProcessMemory(GetCurrentProcess(),source,out,size,&copied)&&copied==size;};
        if(!active||!out||!size||size>MaxRead||address<65536||address>UINTPTR_MAX-size)return systemRead();
        auto& scope=*active;
        const auto first=address>>12,last=(address+size-1)>>12;
        auto* low=scope.locate(first);
        auto* high=first==last?low:scope.locate(last);
        if(!low||!*low||!high||!*high){
            if(!ReadProcessMemory(GetCurrentProcess(),source,scope.bytes,size,&copied)||copied!=size)return 0;
        }else if(!NorthlightCopyClientInput(scope.bytes,source,unsigned(size))){
            // Page one is below the accepted range. Keep other colliding
            // entries reachable after a permission change or decommit.
            *low=*high=1;
            return 0;
        }
        scope.remember(first,low);
        // Two missing pages may have found the same free slot.
        if(first!=last)scope.remember(last,high==low?scope.locate(last):high);
        std::memcpy(out,scope.bytes,size);
        return 1;
    }
};
}
