#pragma once
// Immutable FGS3 colours for the bounded x86 region builder. All generations
// share one address budget. The backing store still counts against commit.
#if defined(_WIN32) && !defined(_WIN64)
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

namespace NorthlightGI::TexelWindow {
constexpr unsigned Page=64u<<10, Limit=32u<<20;
// Full-image comparisons can pin two views while other workers sample.
// Oversized custom assets keep their original direct storage.
constexpr unsigned MaxImage=Limit/4;
struct Stats {
    uint64_t waitNs=0,serviceNs=0,maxMissNs=0;
    unsigned timedMisses=0;
    unsigned mapped=0,peak=0,backing=0,maps=0,evictions=0,failures=0;
};
struct View;
struct Cache {
    SRWLOCK lock=SRWLOCK_INIT;
    View* hand=nullptr;
    Stats stats;
};
inline Cache cache;
struct Guard {
    Guard(){AcquireSRWLockExclusive(&cache.lock);}
    ~Guard(){ReleaseSRWLockExclusive(&cache.lock);}
};
inline Stats stats(){Guard lock;return cache.stats;}

// CLOCK eviction. A reader pins the mapping before touching its address.
// Only misses and teardown take the global lock. A mapped view is linked
// exactly once, including full-image views used by the shadow upload plan.
struct View {
    static constexpr unsigned Open=1u<<31,Recent=1u<<30;
    std::atomic<unsigned> state{0};
    View* prev=nullptr;
    View* next=nullptr;
    uint8_t* address=nullptr;
    unsigned bytes=0;
    void unlink(){
        if(!address)return;
        if(cache.hand==this)cache.hand=next==this?nullptr:next;
        prev->next=next;next->prev=prev;
        UnmapViewOfFile(address);address=nullptr;
        cache.stats.mapped-=bytes;
    }
    static bool evict(){
        for(unsigned n=0;cache.hand&&n<2*(Limit/Page);++n){
            auto* p=cache.hand;cache.hand=p->next;
            unsigned expected=Open;
            if(p->state.compare_exchange_strong(expected,0,std::memory_order_acq_rel)){
                p->unlink();++cache.stats.evictions;return true;
            }
            if(expected&Recent)p->state.fetch_and(~Recent,std::memory_order_relaxed);
        }
        return false;
    }
    bool pin(){
        unsigned value=state.load(std::memory_order_relaxed);
        while(value&Open){
            if(state.compare_exchange_weak(value,(value+1)|Recent,std::memory_order_acquire))return true;
        }
        return false;
    }
    void acquire(HANDLE backing,unsigned offset,unsigned size){
        if(pin())return;
        // Only misses read a clock. Include contended rechecks, and separate
        // time waiting on the CLOCK lock from eviction and mapping work.
        using Clock=std::chrono::steady_clock;
        const auto start=Clock::now();
        Guard lock;
        struct MissCost {
            Clock::time_point start,locked;
            ~MissCost(){
                using namespace std::chrono;
                const auto end=Clock::now();auto& s=cache.stats;
                ++s.timedMisses;
                s.waitNs+=duration_cast<nanoseconds>(locked-start).count();
                s.serviceNs+=duration_cast<nanoseconds>(end-locked).count();
                const uint64_t ns=duration_cast<nanoseconds>(end-start).count();
                if(ns>s.maxMissNs)s.maxMissNs=ns;
            }
        } cost{start,Clock::now()};
        if(pin())return;
        bytes=size;
        do {
            if(bytes<=Limit-cache.stats.mapped){
                address=static_cast<uint8_t*>(MapViewOfFile(backing,FILE_MAP_WRITE,0,offset,bytes));
                if(address){
                    if(auto* h=cache.hand){prev=h->prev;next=h;prev->next=this;h->prev=this;}
                    else cache.hand=prev=next=this;
                    auto& s=cache.stats;s.mapped+=bytes;++s.maps;
                    if(s.mapped>s.peak)s.peak=s.mapped;
                    state.store(Open|Recent|1,std::memory_order_release);return;
                }
            }
        }while(evict());
        ++cache.stats.failures;throw std::bad_alloc();
    }
};

struct Section {
    const unsigned size;
    std::unique_ptr<View[]> views;
    HANDLE handle=nullptr;
    explicit Section(unsigned bytes):size((bytes+Page-1)&~(Page-1)),views(std::make_unique<View[]>(size/Page+1)){
        handle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,size,nullptr);
        Guard lock;
        if(!handle){++cache.stats.failures;throw std::bad_alloc();}
        cache.stats.backing+=size;
    }
    ~Section(){
        {Guard lock;for(unsigned i=0;i<=size/Page;++i)views[i].unlink();cache.stats.backing-=size;}
        CloseHandle(handle);
    }
    View* acquire(unsigned offset,bool whole){
        const bool full=whole&&size>Page;
        const unsigned page=offset/Page;
        auto* v=&views[full?size/Page:page];
        v->acquire(handle,full?0:page*Page,full?size:Page);
        return v;
    }
};
struct Pin {
    View* view=nullptr;
    Pin()=default;
    explicit Pin(View* v):view(v){}
    Pin(const Pin& p):view(p.view){if(view)view->state.fetch_add(1,std::memory_order_relaxed);}
    Pin(Pin&& p)noexcept:view(std::exchange(p.view,nullptr)){}
    Pin& operator=(Pin p)noexcept{std::swap(view,p.view);return *this;}
    ~Pin(){if(view)view->state.fetch_sub(1,std::memory_order_release);}
};
struct Slice {
    std::shared_ptr<Section> section;
    unsigned offset=0;
    // Like a TexelView, a sampling pin borrows its material for the call.
    const uint8_t* sample(unsigned i,Pin& pin)const{
        const unsigned pos=offset+i;
        if(pin.view!=&section->views[pos/Page])pin=Pin(section->acquire(pos,false));
        return pin.view->address+(pos%Page);
    }
};
class Writer {
    std::shared_ptr<Section> small;
    unsigned used=Page;
public:
    std::shared_ptr<const Slice> reserve(unsigned bytes){
        if(!bytes||bytes>MaxImage||bytes%4)throw std::bad_alloc();
        auto result=std::make_shared<Slice>();
        if(bytes<=Page/2){
            if(bytes>Page-used){small=std::make_shared<Section>(Page);used=0;}
            result->section=small;result->offset=used;used+=bytes;
        }else result->section=std::make_shared<Section>(bytes);
        return result;
    }
    std::shared_ptr<const Slice> put(const uint8_t* data,unsigned bytes){
        if(!data)throw std::bad_alloc();
        auto result=reserve(bytes);
        Pin pin(result->section->acquire(0,true));
        std::memcpy(pin.view->address+result->offset,data,bytes);
        return result;
    }
};
}
#endif
