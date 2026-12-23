// Optional x86 profiling DLL only. Standard replaceable C++ allocation
// functions in this module, with the same CRT ownership and new_handler
// contract. No changes to the game, driver or any other module's allocator.
#if defined(NORTHLIGHT_MEMMAP_SITES) && defined(_WIN32) && !defined(_WIN64)
#include <cstdlib>
#include <new>
#include "address_space_snapshot.h"
#include "memory_switches.h"

namespace {
using Word=std::uintptr_t;
constexpr unsigned Ways=8,Buckets=8192;
struct Slot {std::atomic<Word> key{0},bytes{0},caller{0};};
Slot slots[Buckets][Ways];
std::atomic<unsigned> largeDrops{0},smallDrops{0};
unsigned bucket(Word p,unsigned attempt=0){
    // Independent high bits avoid clustering for aligned CRT allocations.
    constexpr Word factors[]={2654435761u,3266489917u,668265263u,374761393u};
    return ((p>>3)*factors[attempt])>>19;
}
void record(void* ptr,size_t bytes,void* caller){
    if(!NorthlightMemorySwitches::memMap())return;
    // Keep every large request, sample small allocations by address. No
    // changes to allocation sizes, no locks, stack walks or dynamic storage.
    const Word key=reinterpret_cast<Word>(ptr);
    if(bytes<1024&&(((key>>3)*2246822519u)>>27))return;
    for(unsigned probe=0;probe<(bytes>=1024?4u:2u);++probe)for(auto& slot:slots[bucket(key,probe)]){
        if(slot.key.load(std::memory_order_relaxed))continue;
        Word empty=0;
        if(!slot.key.compare_exchange_strong(empty,1,std::memory_order_relaxed))continue;
        slot.caller.store(reinterpret_cast<Word>(caller),std::memory_order_relaxed);
        slot.bytes.store(bytes,std::memory_order_relaxed);
        slot.key.store(key,std::memory_order_release);return;
    }
    (bytes>=1024?largeDrops:smallDrops).fetch_add(1,std::memory_order_relaxed);
}
void release(void* ptr)noexcept{
    if(!ptr)return;
    const Word key=reinterpret_cast<Word>(ptr);
    for(unsigned probe=0;probe<4;++probe)for(auto& slot:slots[bucket(key,probe)])if(slot.key.load(std::memory_order_acquire)==key){
        slot.key.store(0,std::memory_order_release);std::free(ptr);return;
    }
    std::free(ptr);
}
void* allocate(size_t bytes,void* caller){
    for(;;){
        if(auto* p=std::malloc(bytes?bytes:1)){record(p,bytes,caller);return p;}
        if(auto retry=std::get_new_handler())retry();else throw std::bad_alloc();
    }
}
}
void* operator new(size_t n){return allocate(n,__builtin_return_address(0));}
void* operator new[](size_t n){return allocate(n,__builtin_return_address(0));}
void operator delete(void* p)noexcept{release(p);}
void operator delete[](void* p)noexcept{release(p);}
void operator delete(void* p,size_t)noexcept{release(p);}
void operator delete[](void* p,size_t)noexcept{release(p);}

namespace NorthlightMemMap::Detail {
void allocationSites(Collector& cur,Sink sink,const char* label){
    struct Group {Word site,heap;unsigned live;std::uint64_t large,small;};
    static Group groups[2048];
    for(auto& g:groups)g={};
    std::uint64_t total=0,large=0,small=0,process=0,client=0;unsigned hits=0,other=0,tracked=0;
    const auto processHeap=reinterpret_cast<Word>(GetProcessHeap()),clientHeap=reinterpret_cast<Word>(clientRuntimeHeap);
    for(auto& row:slots)for(auto& slot:row){
        const auto key=slot.key.load(std::memory_order_acquire);if(key<=1)continue;
        const auto n=slot.bytes.load(std::memory_order_relaxed),pc=slot.caller.load(std::memory_order_relaxed);
        if(key!=slot.key.load(std::memory_order_acquire))continue;
        total+=n;++tracked;
        const auto* a=cur.find(key);
        if(!a||!targetSegment(*a)||std::uint64_t(key)+n>a->base+a->total)continue;
        ++hits;(n>=1024?large:small)+=n;
        if(a->segmentHeap==processHeap)process+=n;
        if(clientHeap&&a->segmentHeap==clientHeap)client+=n;
        unsigned i=bucket(pc)%2048,steps=0;
        while(groups[i].site&&(groups[i].site!=pc||groups[i].heap!=a->segmentHeap)&&steps<32){i=(i+1)%2048;++steps;}
        if(steps==32){++other;continue;}
        auto& g=groups[i];g.site=pc;g.heap=a->segmentHeap;++g.live;(n>=1024?g.large:g.small)+=n;
    }
    char text[512];
    const auto ld=largeDrops.load(std::memory_order_relaxed),sd=smallDrops.load(std::memory_order_relaxed);
    std::snprintf(text,sizeof text,"MEMMAP cpp-live %s scope=proxy-new sampledAllMiB=%.2f sizeMiB=15.81 samples=%u largeMiB=%.2f smallSampleMiB=%.3f smallRate=1/32 cutoff=1024 droppedTotal=%u ungrouped=%u slots=%u capacity=%u droppedLarge=%u droppedSmall=%u processSampleMiB=%.2f clientSampleMiB=%.2f",
        label,mib(total),hits,mib(large),mib(small),ld+sd,other,tracked,Buckets*Ways,ld,sd,mib(process),mib(client));sink(text);
    auto score=[](const Group& a){return a.large+32*a.small;};
    std::partial_sort(groups,groups+10,groups+2048,[&](const Group& a,const Group& b){return score(a)>score(b);});
    for(unsigned i=0;i<10&&groups[i].live;++i){
        const auto& g=groups[i];auto* a=cur.find(g.site);
        char module[96]={};if(a&&a->type==Image)moduleName(a->base,module,sizeof module);
        std::snprintf(text,sizeof text,"MEMMAP cpp-site %s rank=%u caller=%s+0x%08x samples=%u largeMiB=%.3f smallSampleKiB=%.1f segmentHeap=0x%08x",
            label,i+1,*module?module:"unknown",unsigned(g.site-(a?a->base:0)),g.live,mib(g.large),double(g.small)/1024,unsigned(g.heap));sink(text);
    }
}
}
#endif
