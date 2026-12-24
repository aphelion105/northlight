#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>

// Admission estimates, not a guarantee against allocations by the game/driver.
// The owner queries process address space immediately before each costly stage.
namespace NorthlightGeometryMemory {
constexpr uint64_t MiB=1024ull*1024ull;
// Keep 256 MiB for unrelated game/driver allocations. Entry adds a separate
// 256 MiB working allowance; interior/upload checks still re-sample current VA
// and enforce request-sized headroom plus the unchanged contiguous margins.
constexpr uint64_t ProcessReserve=256*MiB;

// x86: both workers use one host-owned admission ledger. Above 512 MiB
// independent builds may overlap. Under pressure keep only one transient
// workspace live. Published scenes stay usable without holding a claim.
class RegionBudget {
    std::atomic<unsigned> owners{0};
public:
    enum Owner : unsigned { Geometry=1,Reflection=2 };
    static constexpr uint64_t WaterEntry=320*MiB;
    // A compact replacement can reuse a live scene. It shares the same
    // exclusion bit as a full import and cannot start below the reserve.
    bool acquire(Owner owner,uint64_t available,bool compact=false){
        if(owner==Reflection&&available<(compact?ProcessReserve:WaterEntry))return false;
        unsigned active=owners.load(std::memory_order_relaxed);
        if((active&owner)||(active&&available<2*ProcessReserve))return false;
        return owners.compare_exchange_strong(active,active|owner,std::memory_order_acq_rel);
    }
    void release(Owner owner){owners.fetch_and(~unsigned(owner),std::memory_order_release);}
};
inline RegionBudget regionBudget;
class GeometryClaim {
    bool held=false;
public:
    GeometryClaim()=default;
    GeometryClaim(const GeometryClaim&)=delete;
    GeometryClaim& operator=(const GeometryClaim&)=delete;
    bool acquire(uint64_t bytes){return held||(held=regionBudget.acquire(RegionBudget::Geometry,bytes));}
    void release(){if(held){regionBudget.release(RegionBudget::Geometry);held=false;}}
    ~GeometryClaim(){release();}
};

// The ordinary surface guard also protects weather targets. Let water resume
// with resident data before admitting another archive import. Never trigger a
// new VirtualQuery walk here. A missing gap sample cannot override a pause.
struct ReflectionPressure {
    enum Mode : unsigned { Full,Resident,Paused };
    Mode mode=Full;
    // The host samples every 200 ms. Require ten complete intervals of stable
    // headroom before starting another full import. Pressure always wins.
    // A compact import has an immutable seed and never builds the horizon.
    // The full surface policy needs a 40 MiB recovery gap. Holding a
    // resident scene does not require the same contiguous workspace.
    static bool compactReady(Mode current,uint64_t available,uint64_t largest){
        return current==Resident&&available>=ProcessReserve&&largest>=16*MiB;
    }
    static constexpr unsigned RecoverySamples=11;
    unsigned healthy=0;
    Mode update(uint64_t available,uint64_t largest,bool surfacePause){
        if(available<160*MiB||(largest&&largest<10*MiB)||
           (mode==Paused&&(available<180*MiB||largest<12*MiB))||
           (surfacePause&&(!largest||available<180*MiB||largest<12*MiB))){healthy=0;return mode=Paused;}
        if(surfacePause||available<(mode==Full?RegionBudget::WaterEntry:368*MiB)||
           (mode!=Full&&largest<24*MiB)){healthy=0;return mode=Resident;}
        if(mode!=Full&&++healthy<RecoverySamples)return mode=Resident;
        healthy=0;return mode=Full;
    }
};
// Recreating the same committed pressure payload after Reset may retain one
// additional 16 MiB mapped allocator chunk on DXVK. Only that replay may spend
// this allowance; CPU builds and new scene uploads keep ProcessReserve.
// These are admission floors, not post-Create guarantees about driver mappings.
constexpr uint64_t ResetReplayAllowance=16*MiB;
constexpr uint64_t ResetReplayReserve=ProcessReserve-ResetReplayAllowance;
// System D3D9 uses bounded blocks for a hard region change and stages
// the file-backed plan directly into static device resources. Preserve the
// game's large-allocation reserve while allowing for fragmented free VA.
constexpr uint64_t NativeColdReserve=128*MiB;
// Contiguous headroom above the largest single allocation of a stage. A 32-bit
// process whose largest free region shrank to ~20 MiB still reported 2.5 GiB
// free before one silent exit; every large allocation now needs this margin.
constexpr uint64_t ContiguousMargin=32*MiB;
// Bounded native x86 staging leaves room for the observed 23,402,183-byte
// model allocation even when the largest gap is slightly below 32 MiB.
constexpr uint64_t NativeColdContiguous=30*MiB;
// Keep a crowded frame's immutable sources through native staging only
// with room for an extra 16 MiB of meshes and 4 MiB of indices. Leave
// room for pending pages and use separate exit thresholds to avoid churn.
inline bool retainColdSources(uint64_t available,uint64_t largest,bool retained){
    return available>=(retained?NativeColdReserve+80*MiB:ProcessReserve+20*MiB)&&
           largest>=NativeColdContiguous+(retained?8:28)*MiB;
}
constexpr uint64_t ChunkMargin=16*MiB;
// Aggregate headroom required at stage entry (buildBudget).
constexpr uint64_t EntryHeadroom=256*MiB;
// Aggregate headroom kept for allocations INSIDE a build that already passed buildBudget at stage entry.
// Entry reserved the build's own headroom (EntryHeadroom); re-requiring it per allocation double-counts the
// memory the build itself consumes. Interior checks keep the process reserve plus this guard.
constexpr uint64_t InBuildHeadroom=128*MiB;
struct Sample { uint64_t available=0,largest=0;bool valid=false; };
// task 42: Wine's GlobalMemoryStatusEx ullAvailVirtual does not subtract reserve-only regions (a
// 1.9 GiB MEM_RESERVE test read 2656 MiB available with 389 MiB actually free). Every full
// VirtualQuery walk on Wine records how far the API overstates the walked total.
// Native Windows needs no calibration: a large change during the walk can be
// real client streaming, and must never bias subsequent independent samples.
constexpr uint64_t BiasFloor=64*MiB;
inline std::atomic<uint64_t>& availableBias(){static std::atomic<uint64_t> bias{0};return bias;}
// After a full walk: returns the trustworthy available value (the walked free total when the API overstates it).
inline uint64_t noteWalk(uint64_t apiAvailable,uint64_t walkedFree,bool wine){
    if(!wine)return apiAvailable<walkedFree?apiAvailable:walkedFree;
    const uint64_t over=apiAvailable>walkedFree?apiAvailable-walkedFree:0;
    availableBias().store(over>=BiasFloor?over:0,std::memory_order_relaxed);
    return over>=BiasFloor?walkedFree:apiAvailable;
}
// API-only sample: subtract the last walk's overstatement.
inline uint64_t corrected(uint64_t apiAvailable){
    const uint64_t bias=availableBias().load(std::memory_order_relaxed);
    return apiAvailable>bias?apiAvailable-bias:0;
}
struct Budget { uint64_t available=0,largest=0;bool valid=false; };
inline Budget replayBudget(Budget budget,bool sameCommittedReplay){
    if(!sameCommittedReplay||!budget.valid)return budget;
    if(budget.available<ProcessReserve)return {};
    budget.available-=ResetReplayAllowance;return budget;
}
inline bool add(uint64_t a,uint64_t b,uint64_t& out){
    if(b>std::numeric_limits<uint64_t>::max()-a)return false;
    out=a+b;return true;
}
inline Budget budgetWith(uint64_t headroom,uint64_t largestAllocation){
    // Aggregate: process reserve plus headroom; contiguous: the stage's largest block plus a margin.
    Budget b;if(!add(largestAllocation,ContiguousMargin,b.largest)||!add(ProcessReserve,headroom,b.available))return {};
    b.valid=true;return b;
}
// Small caster jobs never admit a full building or a model source cache.
constexpr uint64_t SmallStaticBytes=2*MiB,SmallStaticWork=4*MiB;
inline Budget smallStaticBudget(){return {ProcessReserve+8*MiB,8*MiB,true};}
inline bool smallStaticJob(uint64_t file,uint64_t packed,uint64_t scratch,uint64_t used){
    return used<SmallStaticBytes&&file<=SmallStaticBytes&&packed<=SmallStaticBytes-used&&scratch<=SmallStaticWork;
}
inline Budget staticUploadBudget(uint64_t bytes,uint64_t reserved,bool staged){
    const bool small=staged&&bytes<=SmallStaticBytes&&reserved<=SmallStaticBytes-bytes;
    Budget b;
    if(!add(bytes,reserved,b.available)||!add(b.available,ProcessReserve+(small?8:64)*MiB,b.available)||
       !add(bytes,small?8*MiB:ChunkMargin,b.largest))return {};
    b.valid=true;return b;
}
inline Budget buildBudget(uint64_t largestAllocation=0){return budgetWith(EntryHeadroom,largestAllocation);}
// Chunked local builds avoid large contiguous buffers; keep the process and interior reserves unchanged.
inline Budget chunkBuildBudget(){return budgetWith(EntryHeadroom-32*MiB,MiB);}
// Bounded recovery (including a replacement with one retained generation).
// Pressure staging spills disposable geometry/pages to private temporary files
// and omits optional source/acceleration caches. Entry reserves a bounded
// 48 MiB candidate; each large request independently preserves ProcessReserve.
constexpr uint64_t ColdInBuildHeadroom=2*MiB,ColdEntryHeadroom=48*MiB;
// Only bounded x86 cold builds may shrink the local BVH. Size it before
// allocating triangles. Dense Dalaran needed about 167/205/263 MiB to build
// 96/128/160 yards including shadow pages. Leave room for streaming while
// preserving every allocation check and the independent terrain shadow plan.
inline float localBuildRadius(float requested,bool boundedCold,uint64_t available,uint64_t reserve,bool retry=false){
    if(!boundedCold)return requested;
    const uint64_t room=available>reserve?(available-reserve)/MiB:0;
    if(room>=416&&!retry)return requested;
    const float radius=room>=352?192.f:room>=320?160.f:room>=256?128.f:
                       room>=224?112.f:room>=192?96.f:room>=160?80.f:64.f;
    // A previous refusal can mean a denser tile or shrinking free address
    // space while building. Do not retry the same large allocation in a loop.
    return std::min(requested,retry?std::max(64.f,radius-32.f):radius);
}
// A single published region can overlap one file-backed, 64-yard replacement.
// Keep more aggregate headroom than first entry. The contiguous reserve is
// independent of the actual allocation, including two driver copies at upload.
constexpr uint64_t ReplacementReserve=136*MiB,ReplacementGap=8*MiB,ReplacementEntry=64*MiB;
inline Budget replacementBudget(uint64_t bytes=0,bool entry=false,bool upload=false){
    Budget b;uint64_t block=bytes,growth=bytes;
    if(upload&&(!add(bytes,bytes,block)||!add(block,bytes,growth)))return {};
    const auto headroom=entry?ReplacementEntry:ColdInBuildHeadroom;
    b.valid=add(ReplacementReserve,std::max(headroom,growth),b.available)&&
            add(ReplacementGap,std::max(MiB,block),b.largest);
    return b;
}
inline Budget coldChunkBuildBudget(){return budgetWith(ColdEntryHeadroom,MiB);}
// A retired same-map region can leave no game-sized gap at all. Only
// rebuild in small holes then, keeping the aggregate reserve unchanged.
constexpr uint64_t RecoveryContiguous=16*MiB;
inline Budget nativeColdBuildBudget(uint64_t request=0,bool entry=false,bool recovery=false){
    Budget b;
    const auto headroom=entry?ColdEntryHeadroom:std::max(request,ColdInBuildHeadroom);
    // Geometry chunks allocate top-down into available holes. Check the
    // requested size and the game's reserve independently before each block.
    b.largest=std::max(NativeColdContiguous,request);
    if(recovery&&!add(RecoveryContiguous,request,b.largest))return {};
    b.valid=add(NativeColdReserve,headroom,b.available);
    return b;
}
inline uint64_t coldRefusalEntry(uint64_t entry,uint64_t observed,uint64_t required,uint64_t entryFloor=ProcessReserve+ColdEntryHeadroom){
    // Account for bounded staging, not the intervening native world load.
    // A contiguous-only refusal must never lift the aggregate floor.
    if(observed>=required)return entryFloor;
    return entry>observed&&entry-observed>ColdEntryHeadroom?observed+ColdEntryHeadroom:entry;
}
inline Budget coldInBuildBudget(uint64_t request=0){return budgetWith(request>ColdInBuildHeadroom?request:ColdInBuildHeadroom,request);}
// Interior allocation: the process reserve must survive the request itself, so a request above the guard raises the floor.
inline Budget inBuildBudget(uint64_t largestAllocation=0){
    return budgetWith(largestAllocation>InBuildHeadroom?largestAllocation:InBuildHeadroom,largestAllocation);
}
inline uint64_t roundUp(uint64_t bytes,uint64_t step){
    if(!step)return bytes;uint64_t rounded=0;
    if(!add(bytes,step-1,rounded))return bytes;return rounded-rounded%step;
}
// Growth of a DYNAMIC buffer: the driver keeps two or three renamed slices of
// the new capacity alive, and the new backing must fit one contiguous block.
inline Budget dynamicBudget(uint64_t capacityBytes){
    Budget b;uint64_t twice=0;
    if(!add(capacityBytes,capacityBytes,twice)||!add(twice,ChunkMargin,b.largest)||
       !add(twice,capacityBytes,b.available)||!add(b.available,ProcessReserve,b.available))return {};
    b.valid=true;return b;
}
// The renderer never CPU-locks DEFAULT render/depth targets or renames them
// like dynamic buffers. Real 4K/MSAA8 creation+use tests on D3D9/DXVK2/3
// show no additional mapped VA for the target group. Keep bounded CPU metadata
// headroom; actual HRESULT failure still rolls back the complete target group.
inline Budget defaultTargetBudget(){
    Budget b;b.available=ProcessReserve+2*MiB;b.largest=MiB;b.valid=true;return b;
}
constexpr uint64_t SmallPageCapacityLimit=512ull*1024ull;
// After the complete generation passed full upload admission, each bounded
// MANAGED page may use a fresh GlobalMemoryStatusEx available-VA sample instead
// of another full VirtualQuery sweep. This checks aggregate reserve only: it
// does not assert any contiguous block exists. Actual Create*Buffer failures
// must retain the old complete generation and enter the normal retry path.
// Reserve three capacities as for other growth, and debit successes from the
// shared sample before admitting another allocation in the same frame.
inline bool admitsSmallPageGrowth(bool valid,uint64_t available,uint64_t capacityBytes,uint64_t reserve=ProcessReserve){
    if(!valid||!capacityBytes||capacityBytes>SmallPageCapacityLimit||reserve<ResetReplayReserve||reserve>ProcessReserve)return false;
    uint64_t twice=0,reserved=0,required=0;
    return add(capacityBytes,capacityBytes,twice)&&add(twice,capacityBytes,reserved)&&
           add(reserve,reserved,required)&&available>=required;
}
// A fresh sample can cover the consecutive local VB/IB allocation transaction.
// Reserve the same three-capacity allowance used by dynamicBudget after each
// successful growth; never credit a released old buffer before re-sampling.
// This is a conservative reservation estimate, not a guarantee against other
// threads or driver fragmentation. Keep the existing admission margins/checks.
inline void debitGrowth(Sample& sample,uint64_t capacityBytes){
    uint64_t twice=0,reserved=0;
    if(!sample.valid||!add(capacityBytes,capacityBytes,twice)||!add(twice,capacityBytes,reserved)){
        sample={};return;
    }
    sample.available=reserved>=sample.available?0:sample.available-reserved;
    sample.largest=reserved>=sample.largest?0:sample.largest-reserved;
}
inline Budget uploadBudget(uint64_t vertexBytes,uint64_t indexBytes,
                           uint64_t textureBytes,uint64_t largestTextureBytes){
    Budget b;uint64_t bytes=0,doubled=0;
    if(largestTextureBytes>textureBytes||!add(vertexBytes,indexBytes,bytes)||
       !add(bytes,textureBytes,bytes)||!add(bytes,bytes,doubled)||
       !add(ProcessReserve+64*MiB,doubled,b.available))return {};
    uint64_t largest=vertexBytes>indexBytes?vertexBytes:indexBytes;
    if(largestTextureBytes>largest)largest=largestTextureBytes;
    // Twice the largest resource plus a chunk margin: driver sub-allocation
    // chunks and the managed host copy both need contiguous space.
    if(!add(largest,largest,b.largest)||!add(b.largest,ChunkMargin,b.largest))return {};
    b.valid=true;return b;
}
// File-backed candidates upload bounded pages into DEFAULT resources; each
// growth is rechecked, so admission need not reserve a second full CPU copy.
inline Budget coldUploadBudget(uint64_t largestTexture=0){uint64_t twice=0;if(!add(largestTexture,largestTexture,twice))return {};return budgetWith((ColdInBuildHeadroom>twice?ColdInBuildHeadroom:twice),(MiB>largestTexture?MiB:largestTexture));}
inline Budget nativeColdUploadBudget(uint64_t capacity=0,bool recovery=false){
    auto b=dynamicBudget(capacity);
    if(b.valid){
        b.available=std::max(NativeColdReserve+2*MiB,b.available-(ProcessReserve-NativeColdReserve));
        // dynamicBudget still requires two capacities plus a 16 MiB margin.
        if(!recovery)b.largest=std::max(NativeColdContiguous+capacity,b.largest);
    }
    return b;
}
inline bool admits(Sample sample,Budget budget){
    return sample.valid&&budget.valid&&sample.available>=budget.available&&
           sample.largest>=budget.largest;
}
// Which limit of `budget` refuses `sample` (aggregate first), for logs only; limit=="none" when admitted.
struct Refusal { const char* limit="none";uint64_t need=0; };
inline Refusal refusal(Sample sample,Budget budget){
    if(!budget.valid)return {"budget",0};
    if(!sample.valid)return {"sample",0};
    if(sample.available<budget.available)return {"available",budget.available};
    if(sample.largest<budget.largest)return {"largest",budget.largest};
    return {};
}
// A non-exact `largest` is only the witnessed lower bound of a block, never a measurement: print ">=N".
inline void formatLargestMiB(char* out,size_t size,uint64_t bytes,bool exact){
    std::snprintf(out,size,exact?"%llu":">=%llu",(unsigned long long)(bytes>>20));
}
// A build refused for memory AFTER it passed stage entry frees its work and would pass
// entry again at once: the same BVH was rebuilt every second (162 and 482 attempts in one
// player log). The refusal raises the entry floor to what that attempt would have needed
// at entry (its entry sample plus the refused check's shortfall). The raise expires after
// LiftMs, so an estimate that includes concurrent game allocations never locks builds out.
constexpr uint32_t LiftMs=30000;
constexpr uint64_t LiftCap=512*MiB; // above the plain entry budget
struct EntryLift {
    uint64_t available=0,largest=0;uint32_t since=0;bool armed=false;
    // entry: available at the refused attempt's entry; required/observed: the refused check's
    // aggregate floor and sample; requiredLargest: its contiguous floor (a refusal for want of
    // one free block has no aggregate shortfall and would otherwise retry at once). True when armed.
    bool refused(uint64_t entry,uint64_t required,uint64_t observed,uint32_t now,uint64_t requiredLargest=0){
        uint64_t floor=0;
        if(!add(entry,required>observed?required-observed:0,floor))floor=std::numeric_limits<uint64_t>::max();
        const uint64_t cap=buildBudget().available+LiftCap;
        available=floor<cap?floor:cap;largest=requiredLargest;since=now;armed=true;return true;
    }
    bool active(uint32_t now){if(armed&&uint32_t(now-since)>=LiftMs)armed=false;return armed;}
    // The entry budget with the raised aggregate and contiguous floors while the lift is active.
    Budget apply(Budget budget,uint32_t now){
        if(budget.valid&&active(now)){
            if(available>budget.available)budget.available=available;
            if(largest>budget.largest)budget.largest=largest;
        }
        return budget;
    }
    void clear(){armed=false;}
};

// Worker-owned only. Weak ownership counts real retained generations without
// prolonging them; aliases sharing a control block count as one generation.
template<class T,size_t Limit=2> class Generations {
    static_assert(Limit>0,"generation limit must be positive");
    std::array<std::weak_ptr<T>,Limit> entries_;
public:
    size_t live(){size_t count=0;for(auto& e:entries_){if(e.expired())e.reset();else ++count;}return count;}
    bool canAdmit(){return live()<Limit;}
    // Diagnostics visit only immutable completed generations. The short local
    // lease protects a concurrent final retirement without changing the limit.
    template<class Visit> void forEach(Visit&& visit)const {for(const auto& entry:entries_)if(auto owner=entry.lock())visit(*owner);}
    bool track(const std::shared_ptr<T>& value){
        if(!value)return false;
        live();
        for(const auto& e:entries_)if(!e.expired()&&!e.owner_before(value)&&!value.owner_before(e))return true;
        for(auto& e:entries_)if(e.expired()){e=value;return true;}
        return false;
    }
};
// 0.3.156 watchdog (log only): one generation-admission stall episode. The builder
// marks each deferral and clears on admission; the render thread reports once per
// episode that outlives `ms`. The owner guards it with its own mutex.
struct StallWatch {
    // 0.3.157: an explicit armed flag (since=now|1 could lie one tick in the future: now-since wrapped to
    // 0xFFFFFFFF and the watchdog fired at once with ms=4294967295).
    uint32_t since=0;bool armed=false,reported=false;
    void deferred(uint32_t now){if(!armed){armed=true;since=now;}}
    void admitted(){armed=false;reported=false;}
    bool due(uint32_t now,uint32_t ms){if(!armed||reported||uint32_t(now-since)<ms)return false;reported=true;return true;}
};
} // namespace NorthlightGeometryMemory
