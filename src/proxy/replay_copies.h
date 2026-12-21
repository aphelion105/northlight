#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <unordered_map>
#include <vector>
#ifdef NORTHLIGHT_REPLAY_STAND
#include <cstdlib>
#endif
#include "lock_meter.h"
#include "unlock_source.h"
#if defined(NORTHLIGHT_REPLAY_UPLOAD) && defined(__SSE2__)
#include "shader_row_copy.h"
#include <emmintrin.h>
#endif
#include "../stream/buffer_range_shadow.h"
#include "../core/intrusive_lru.h"
/* 0.3.192 (CS): REPLAY-side CPU copies of game buffers. With the command stream active, geometry capture (draw_snapshot.h,
   geometry_capture.h, terrain_capture_bounds.h) reads these bytes instead of locking a DXVK buffer READONLY, so it no longer depends on how a
   DXVK version treats a read lock (3.x marks the range dirty, then Unlock stages + GPU-copies it; see upload_lock.h readBackLock()).

   Position: a copy equals the real buffer AT THE REPLAY POSITION, never the game thread's (the game is up to StreamFramesAhead frames ahead and has already
   overwritten ring ranges). It is kept current in stream order at ONE choke point: every write the stream replays into a game buffer goes
   through the tracked wrapper NorthlightTrackedBuffers::Buffer on the replay thread (Device::CreateVertexBuffer/CreateIndexBuffer wrap, the
   stream's inner object IS the wrapper): UnlockBuffer payloads (Lock, memcpy, Unlock), first-lock/DISCARD staging (same command), and
   pass-through locks (Lock .. game writes .. Unlock). At a write Lock the wrapper remembers (offset, size, pointer); at Unlock, before it
   forwards, it copies that range out of the still-mapped pointer, or, for the stream's own UnlockBuffer replay, out of the command's source bytes
   (UnlockSourceScope, unlock_source.h: the mapped pointer may be uncached write-combined memory). ProcessVertices (the only GPU-side writer of a buffer) calls written(): the
   copy is dropped for good. Device Reset (invalidateAll) drops every copy. Nothing else writes a game buffer.
   While a write lock is outstanding, a nested lock, or any lock, the copy is not served (the capture falls back to its lock).
   DISCARD: the new contents outside the written range are undefined in D3D9; the copy keeps the old bytes there. A real lock would return
   arbitrary bytes for them, so a capture or revalidate compare that read them would be reading undefined data either way (the revision
   changes with the DISCARD, so no cache keyed on it survives).

   Lookup: the capture gets its buffers from ext->GetStreamSource/GetIndices, which return the RAW DXVK buffer (Device::SetStreamSource/SetIndices unwrap
   before forwarding), not the wrapper. attach() therefore registers a Slot under BOTH the raw and the exposed pointer; read() accepts either.
   Only the buffers the capture actually reads get a copy: the Reader (replay_copy_reader.h) fills one with ONE whole-buffer read of the real
   buffer (the readBackLock() path) on a read of a buffer <= kEagerBytes or a whole-buffer request. Other regular copies require requests in two
   distinct recent frames and at least one quarter of the buffer in requested spans. Repeated requests count because they each need a separate lock.
   The copy stays current from replayed writes.
   32-bit address space: a hard cap (kCapBytes = 16 MiB; the LOCK METER read-back volume is ~0.5-1.7 MiB/frame, and the game's whole VB/IB working set
   that capture touches is a fraction of it) with LRU eviction by last capture read. Under memory pressure, native x86 splits the existing
   8 MiB between whole buffers and exact upload ranges, with up to 4 MiB more for ranges when the current VA sample permits it.
   A buffer above the whole-copy cap/4 needs the separate large-buffer allowance. Thrash guard in FRAMES (advanceFrame(), once per frame from WorldRenderer::endFrame; a frame
   makes hundreds of reads, so reads are no time base): an eviction or invalidation clears the buffer's read-frame count (a big buffer needs 2 more frames
   of reads before it refills); a refill within kThrashFrames of that is a strike; after kMaxStrikes strikes in a row the buffer stays on the fallback for kBackoffFrames.
   LARGE allowance: a buffer above cap/4 may hold a copy of up to kLargeCopyBytes (24 MiB) in a SEPARATE budget of
   kLargeCapBytes (40 MiB; outside kCapBytes, never counted in `used`), only without memory pressure. This fits the game's ~15.8 MiB and 18 MiB dynamic buffers plus the observed 4.5 MiB holder.
   At most one large fill starts per frame. It needs reads in 2 distinct recent
   frames (a whole-buffer request does not shortcut that), not within kLargeRefillFrames of its own eviction/invalidation, and not within kLargeBackoffFrames
   after a pressure edge (the fill is one 16 MB read on the replay thread: it must not repeat). Pressure drops it at once, or at its unpin when pinned
   (never freed while pinned); another large buffer takes the allowance only when the holder is unpinned and unread for kLargeRefillFrames.
   Keep otherwise idle large copies in the pool so a newly visible mesh can read them without a whole-buffer refill.
   A buffer without a valid copy takes today's readBackLock() path.
   Gate: `enabled` (set where the stream starts, with CommandStream=0 it stays false): no wrapper hook copies anything, no Reader changes a call.
   Threads: every writer and every capture site runs on the replay thread; the registry is still mutex-guarded (the wrapper can be released
   elsewhere). A pinned copy (a Reader between lock() and unlock()) is never evicted or freed; a write cannot reach it meanwhile (same thread).
   LIFETIME: the Slot lives inside the wrapper's Record (Buffer::record), freed by ~Buffer. A pin therefore holds a COM reference on the wrapper
   (Slot::owner, AddRef at pin, Release at unpin AFTER the store mutex is dropped, since the last Release runs ~Buffer -> detach() -> that mutex), so
   the wrapper and the Slot outlive every pin and the slot is never touched after its Release. */
namespace NorthlightReplayCopies {
inline constexpr std::uint64_t kCapBytes=16u<<20;
inline constexpr UINT kEagerBytes=64u<<10;
inline constexpr unsigned kMaxStrikes=3;                 // refills within kThrashFrames of an eviction/invalidation before the buffer is left on the fallback
inline constexpr std::uint64_t kLargeCapBytes=40u<<20,kLargeCopyBytes=24u<<20;
inline constexpr std::uint64_t kLargeRefillFrames=60,kLargeBackoffFrames=600;
inline constexpr std::uint64_t kThrashFrames=4,kBackoffFrames=600,kRecentFrames=8;   // frames (advanceFrame) = the time base; kRecentFrames: gap that restarts a buffer's read-frame count
inline std::atomic<bool> enabled{false};
inline bool legacyPartialFills(){
#ifdef NORTHLIGHT_REPLAY_STAND
    static const bool legacy=[] {
        const char* value=std::getenv("NORTHLIGHT_RETRACE_LEGACY_COPY_ADMISSION");
        return value&&std::strcmp(value,"1")==0;
    }();
    return legacy;
#else
    return false;
#endif
}

struct Slot {
    // immutable after attach
    bool attached=false;const void* raw=nullptr;const void* exposed=nullptr;void* owner=nullptr;void(*ref)(void*,bool)=nullptr;UINT size=0;const std::atomic<unsigned>* locks=nullptr;   // locks: the wrapper's outstanding lock count; owner: the wrapper (pins hold a reference)
    // guarded by the store mutex (state is also read lock-free by the wrapper hooks)
    enum State:unsigned char{None,Filling,Valid};
    std::atomic<unsigned char> state{None};
    std::vector<unsigned char> data;
    bool gpuWritten=false,evicted=false,large=false,dropAtUnpin=false,complete=false;unsigned strikes=0,frames=0,pins=0,listAt=0;std::uint64_t used=0,lastFrame=0,evictedFrame=0,parkUntil=0;   // frames: distinct recent frames with a capture read
    bool captureUploads=false,nativeDynamic=false,vertex=false,wantUploads=false;
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
    NorthlightGeometry::Loan* loan=nullptr;
    const unsigned char* source=nullptr;
    UINT begin=0,end=0;
    // Completed runs before [begin,end). Gaps can hold valid earlier
    // writes, alignment padding or future data. Never borrow those bytes.
    struct Run {UINT first,limit;};
    std::vector<Run> prior;
    bool audit=false;
#endif
    NorthlightIntrusiveLRU::Links<Slot> lru;
    std::unique_ptr<NorthlightStream::BufferRangeShadow> uploads;
    UINT requestedSpan=0; // Partial regular fill demand, capped at one quarter of the buffer.
};
// 0.3.196 (task 12): the outstanding write lock of ONE wrapper (a member of the tracked Buffer, no mutex): noteWrite() fills it at Lock, commitWrite() consumes it at Unlock
// under ONE store mutex acquisition. `drop`: the lock cannot be mirrored exactly (nested, null pointer, offset past the end): the copy is dropped at Unlock.
struct PendingWrite {bool active=false,drop=false,discard=false;UINT off=0,end=0;const unsigned char* ptr=nullptr;};
struct Refusals {std::uint64_t budget=0,tooLarge=0,backoff=0,unsafe=0,locked=0,pressure=0,allocation=0;UINT largestBuffer=0;};
struct Store {
    std::mutex m;std::unordered_map<const void*,Slot*> registry;std::vector<Slot*> list;   // list: Filling and Valid slots
    std::uint64_t used=0,clock=0,frame=1,cap=kCapBytes,largeUsed=0,largeBlockUntil=0,lastLargeFillFrame=0;bool pressure=false;
    // 0.3.196 (task 12): the data vector of a slot evicted INSIDE beginFill, held only until that same call sizes the new fill (then freed): at most one vector, never kept across calls.
    std::vector<unsigned char> spare;bool recycling=false;
    bool native=false,pressureUploadHeadroom=false;
    std::size_t uploadBytes=0;
    // Managed buffers can be read from system memory. A miss on a dynamic
    // index buffer, even for a few triangles, can drain the native D3D9 queue.
    // On x86 evict cheap copies first within the same shared byte limit.
    // Native x86 index-buffer read locks can stall until queued draws
    // finish. Evict static data first, dynamic vertices next and indices
    // last. All three lists still share one hard byte allowance.
    NorthlightIntrusiveLRU::List<Slot> uploaded[3];
    auto& uploadsFor(const Slot& c){
        return uploaded[sizeof(void*)==4&&c.nativeDynamic?(c.vertex?1:2):0];
    }
    Slot* oldestUpload()const{
        for(const auto& list:uploaded)if(auto* slot=list.oldest())return slot;
        return nullptr;
    }
    std::uint64_t uploadHits=0,uploadServed=0,uploadLeased=0,uploadLeasedBytes=0,uploadDirectBytes=0;
    std::size_t uploadLimit()const{
        if(!native)return 0;
        if(pressure)return sizeof(void*)==4?(pressureUploadHeadroom?10u:6u)<<20:0;
        return (sizeof(void*)==8?32u:24u)<<20;
    }
    std::uint64_t copyLimit()const{
        // Exact replayed writes avoid synchronizing with the native driver
        // while competing for the same pressure budget as whole-buffer reads.
        if(pressure)return native&&sizeof(void*)==4?2u<<20:kCapBytes/2;
        return native?(sizeof(void*)==8?96u:16u)<<20:kCapBytes;
    }
    std::uint64_t largeCap()const{return native?(sizeof(void*)==8?128u:64u)<<20:kLargeCapBytes;}
    Refusals refusals;
};
inline Store& store(){static Store s;return s;}
inline void configureNativeReads(bool on){
    auto& s=store();std::lock_guard<std::mutex> guard(s.m);
    s.native=on;s.cap=s.copyLimit();
}
inline void pinRef(Slot& c){++c.pins;if(c.owner)c.ref(c.owner,true);}   // a pin holds the wrapper alive (see LIFETIME); store mutex held
namespace detail {
namespace M=NorthlightLockMeter;
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
// Store mutex held throughout. No Reader ever returns a pointer to a game
// slice. Direct copies finish under the mutex. A pin first makes the mirror
// independent, so even a concurrent producer relock cannot move its bytes.
inline void finishLoan(Slot& c,bool keep){
    auto* link=c.loan;
    if(!link)return;
    auto transfer=[&](UINT first,UINT limit){
        const auto n=limit-first;
        auto* dst=c.data.data()+first;
        if(c.audit){
            NorthlightGeometry::current.checked+=n;
            if(std::memcmp(dst,c.source+first,n))++NorthlightGeometry::errors;
        }else if(keep)std::memcpy(dst,c.source+first,n);
        if(keep)NorthlightGeometry::current.restored+=n;
    };
    if(keep||c.audit){
        for(const auto r:c.prior)transfer(r.first,r.limit);
        transfer(c.begin,c.end);
    }
    if(keep)++NorthlightGeometry::current.flushes;
    c.prior.clear();
    c.loan=nullptr;c.source=nullptr;
    link->owner=nullptr;
    link->revoke.store(nullptr,std::memory_order_release);
}
inline void revokeLoan(NorthlightGeometry::Loan& loan){
    std::lock_guard<std::mutex> lock(store().m);
    if(auto* slot=static_cast<Slot*>(loan.owner))finishLoan(*slot,true);
}
inline bool borrow(Slot& c,const PendingWrite& p,const UnlockSource& u){
    if(!u.loan||u.target!=c.exposed||!u.bytes||u.off!=p.off||u.size!=p.end-p.off||
       c.captureUploads||c.pins||c.complete||c.gpuWritten)return false;
    if(c.loan&&(c.loan!=u.loan||c.end>p.off||c.audit!=u.audit||
                c.source+p.off!=u.bytes))finishLoan(c,true);
    if(c.loan&&c.end<p.off){
        if(c.prior.size()>=1024)finishLoan(c,true);
        else{
            try{c.prior.push_back({c.begin,c.end});c.begin=p.off;}
            catch(const std::bad_alloc&){finishLoan(c,true);}
        }
    }
    if(!c.loan){
        if(u.loan->owner)return false;
        c.loan=u.loan;c.source=u.bytes-p.off;c.begin=p.off;c.audit=u.audit;
        c.loan->owner=&c;
    }
    c.end=p.end;
    if(c.audit)std::memcpy(c.data.data()+p.off,u.bytes,u.size);
    c.loan->revoke.store(&revokeLoan,std::memory_order_release);
    ++NorthlightGeometry::current.loans;NorthlightGeometry::current.shared+=u.size;
    return true;
}
#else
inline void finishLoan(Slot&,bool){}
#endif
inline const unsigned char* range(Slot& c,UINT off,UINT n,bool pinned){
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
    if(c.loan&&off<c.end&&off+n>(c.prior.empty()?c.begin:c.prior.front().first)){
        ++NorthlightGeometry::current.reads;NorthlightGeometry::current.demand+=n;
        bool covered=off>=c.begin&&off+n<=c.end;
        if(!pinned&&!covered){
            for(const auto r:c.prior)if(off>=r.first&&off+n<=r.limit){covered=true;break;}
        }
        if(!pinned&&covered){
            if(!c.audit)return c.source+off;
            if(std::memcmp(c.source+off,c.data.data()+off,n))++NorthlightGeometry::errors;
        }else finishLoan(c,true);
    }
#else
    (void)n;(void)pinned;
#endif
    return c.data.data()+off;
}
inline void clearUploads(Store& s,Slot& c){
    if(c.uploads){s.uploadsFor(c).remove(c);s.uploadBytes-=c.uploads->capacity();c.uploads.reset();}
}
inline void gauges(Store& s){auto& m=M::state();m.copyResidentBytes.store(s.used,std::memory_order_relaxed);m.copyResidentBuffers.store(s.list.size(),std::memory_order_relaxed);m.copyCapBytes.store(s.cap,std::memory_order_relaxed);m.copyLargeBytes.store(s.largeUsed,std::memory_order_relaxed);}
enum class Why{Invalidate,Evict,Silent};
// Takes the slot out of the byte budget and the list; the bytes are freed unless a Reader still pins them (unpin frees then).
inline void drop(Store& s,Slot& c,Why why){
    if(c.state.load()==Slot::None)return;
    finishLoan(c,false);
    const std::uint64_t n=c.size;Slot* last=s.list.back();s.list[c.listAt]=last;last->listAt=c.listAt;s.list.pop_back();
    if(c.large){s.largeUsed-=n;M::state().copyLargeDrops.fetch_add(1,std::memory_order_relaxed);c.large=false;}else s.used-=n;
    c.dropAtUnpin=false;c.state.store(Slot::None);
    if(why!=Why::Silent){c.evicted=true;c.evictedFrame=s.frame;c.frames=0;c.requestedSpan=0;}   // a refill needs 2 fresh frames of reads, and counts as a strike when it comes soon
    if(!c.pins){
        if(why==Why::Evict&&s.recycling&&c.data.capacity()>s.spare.capacity())s.spare.swap(c.data);   // beginFill's own eviction: its fill may take this allocation over
        std::vector<unsigned char>().swap(c.data);}
    auto& m=M::state();if(why==Why::Evict)m.copyEvictions.fetch_add(1,std::memory_order_relaxed);else if(why==Why::Invalidate)m.copyInvalidations.fetch_add(1,std::memory_order_relaxed);
    gauges(s);
}
inline bool evictOne(Store& s){
    Slot* victim=nullptr;
    for(Slot* c:s.list)if(!c->large&&c->state.load()==Slot::Valid&&!c->pins&&(!victim||c->used<victim->used))victim=c;
    if(!victim)return false;
    drop(s,*victim,Why::Evict);return true;
}
// Reclaim only unpinned, Valid holders unread for kLargeRefillFrames.
inline bool freeLarge(Store& s,const Slot& c){
    while(s.largeUsed+c.size>s.largeCap()){
        Slot* victim=nullptr;
        for(Slot* o:s.list)if(o->large&&o!=&c&&o->state.load()==Slot::Valid&&!o->pins&&s.frame>=o->lastFrame+kLargeRefillFrames&&(!victim||o->used<victim->used))victim=o;
        if(!victim)return false;
        drop(s,*victim,Why::Evict);
    }
    return true;
}
}
// ---- wrapper side (tracked_buffers.h, replay thread) ----
template<class O> void attach(Slot& c,const void* raw,const void* exposed,O* owner,UINT size,const std::atomic<unsigned>* locks,bool dynamic=false,bool vertex=false){   // owner: the wrapper, AddRef/Release by pins
    if(!size)return;
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    try{s.registry[raw]=&c;s.registry[exposed]=&c;}catch(...){s.registry.erase(raw);s.registry.erase(exposed);return;}   // raw: what ext->GetStreamSource/GetIndices return
    c.attached=true;c.captureUploads=s.native&&(dynamic||vertex);c.nativeDynamic=s.native&&dynamic;c.vertex=vertex;c.raw=raw;c.exposed=exposed;c.owner=owner;c.ref=[](void* o,bool add){if(add)static_cast<O*>(o)->AddRef();else static_cast<O*>(o)->Release();};c.size=size;c.locks=locks;
    // A shadow draw can need the first index upload immediately. Retain the
    // exact replay bytes before the first read has established demand.
    c.wantUploads=c.nativeDynamic&&!vertex;
}
inline void detach(Slot& c){
    if(!c.attached)return;
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    detail::clearUploads(s,c);detail::drop(s,c,detail::Why::Silent);s.registry.erase(c.raw);s.registry.erase(c.exposed);c.attached=false;
}
// A successful write Lock (not READONLY), no mutex (0.3.196, task 12: the Lock/Unlock pair used to take the store mutex twice). before = locks already outstanding on the buffer.
// Only records what Unlock needs; a nested write, an offset past the end or a null pointer cannot be mirrored exactly: commitWrite drops the copy. Size 0 = to the end, a
// range past the end is clamped (as the stream does). A slot that is not Valid now cannot become Valid before the Unlock (beginFill refuses while locks>0), so nothing is recorded.
inline void writeLocked(const Slot& c,PendingWrite& w,unsigned before,UINT off,UINT size,void* ptr,DWORD flags=0){
    if(c.state.load()!=Slot::Valid)return;
    if(w.active||before||!ptr||off>c.size){w.active=true;w.drop=true;return;}   // a pending write of this wrapper means a nested one, as does before
    std::uint64_t end=size?std::uint64_t(off)+size:std::uint64_t(c.size);if(end>c.size)end=c.size;
    w.active=true;w.drop=false;w.discard=(flags&D3DLOCK_DISCARD)!=0;w.off=off;w.end=UINT(end);w.ptr=static_cast<const unsigned char*>(ptr);
}
// Replay-thread preflight only: do not fill/touch the capture cache or allocate.
inline bool unchangedWrite(Slot& c,UINT off,UINT size,const unsigned char* bytes){
    if(c.state.load()!=Slot::Valid)return false;
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    return c.state.load()==Slot::Valid&&c.complete&&!(c.locks&&c.locks->load())&&
        bytes&&size&&std::uint64_t(off)+size<=c.size&&!std::memcmp(c.data.data()+off,bytes,size);
}
// A rejected write Lock, a failed Unlock, a GPU write: the copy no longer mirrors the buffer.
inline void invalidate(Slot& c,bool gpuWrite=false){
    if(!c.attached||(!gpuWrite&&!c.captureUploads&&c.state.load()==Slot::None))return;
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    detail::clearUploads(s,c);
    if(gpuWrite)c.gpuWritten=true;   // never copied again
    detail::drop(s,c,detail::Why::Invalidate);
}
#ifdef NORTHLIGHT_REPLAY_UPLOAD
// A stream payload and the two disjoint destinations can all be unaligned.
// Keep each cache line in registers for both stores. Never read the mapped buffer.
inline void copyUpload(unsigned char* mapped,unsigned char* mirror,const unsigned char* src,UINT n){
#if defined(NORTHLIGHT_X86_VARIANTS) && (!defined(_MSC_VER) || defined(__clang__))
    // The aligned-length prefix shares the unaligned two-destination
    // kernel used by the shader register stream. Never read mapped bytes.
    if(n>=128&&NorthlightSimd::use(NorthlightSimd::Level::Avx)){
        NorthlightShaderRows::wide<true>(mapped,src,n/16,mirror);
        for(UINT i=n&~15u;i<n;++i)mapped[i]=mirror[i]=src[i];
        return;
    }
#endif
#if defined(__SSE2__)
    auto copy16=[&](UINT i){
        const auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+i));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(mapped+i),v);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(mirror+i),v);
    };
    for(;n>=64;n-=64,src+=64,mapped+=64,mirror+=64){
        copy16(0);copy16(16);copy16(32);copy16(48);
    }
    for(;n>=16;n-=16,src+=16,mapped+=16,mirror+=16)copy16(0);
#endif
    for(UINT i=0;i<n;++i)mapped[i]=mirror[i]=src[i];
}
inline void offerUpload(const Slot& c,const PendingWrite& w,void* mapped){
    auto& u=unlockSource;
    if(uploadWork.active&&w.active&&!w.drop&&u.target&&u.target==c.exposed&&
       u.bytes&&u.size>=64&&w.off==u.off&&w.end-w.off==u.size&&w.ptr==mapped)
        u.offered=mapped;
}
// Even when mirroring was disabled, the slot was evicted, or the comparison
// matched, a real successful driver lock must receive every requested byte.
inline void finishUpload(const void* target){
    auto& u=unlockSource;
    if(u.deferred&&u.target==target){
        std::memcpy(u.deferred,u.bytes,u.size);
        u.deferred=nullptr;
    }
}
#endif
// Before the wrapper forwards Unlock (the pointer is still mapped): copy the written range into the copy. before = locks outstanding (this one included). ONE mutex acquisition;
// the slot may have been evicted or invalidated since the Lock (evictOne, setPressure, a failed nested Lock): then only the record is cleared.
inline bool beforeUnlock(Slot& c,PendingWrite& w,unsigned before,bool compare=false){
    if(!w.active)return false;   // a READONLY lock's Unlock: nothing was written
    const PendingWrite p=w;w=PendingWrite{};
    if(c.state.load()!=Slot::Valid)return false;
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    if(c.state.load()!=Slot::Valid)return false;
    if(p.drop||before>1){detail::drop(s,c,detail::Why::Invalidate);return false;}   // which lock does this Unlock close? unknown: drop
    // A partial DISCARD can replace bytes outside the write. Those retained
    // bytes may still serve undefined reads, but cannot prove a future upload equal.
    if(p.discard){
        // DISCARD invalidates the entire prior generation. An inaccessible
        // old tail must never justify skipping a driver upload.
        detail::finishLoan(c,false);
        if(p.off||p.end!=c.size)c.complete=false;
    }
    if(p.end>p.off){   // the stream's own replayed write names its source bytes (cached memory, see unlock_source.h); a pass-through lock is read back from the mapped pointer
        const UnlockSource& u=unlockSource;
        const unsigned char* from=u.bytes&&(!u.target||u.target==c.exposed)&&u.off==p.off&&u.size==p.end-p.off?u.bytes:p.ptr;
#ifdef NORTHLIGHT_GEOMETRY_HANDOFF
        if((p.off||p.end!=c.size)&&detail::borrow(c,p,u))return false;
        if(c.loan&&p.off<c.end&&p.end>(c.prior.empty()?c.begin:c.prior.front().first))detail::finishLoan(c,true);
#endif
        if(compare&&c.complete&&!std::memcmp(c.data.data()+p.off,from,p.end-p.off))return true;
#ifdef NORTHLIGHT_REPLAY_UPLOAD
        if(u.deferred&&u.deferred==p.ptr&&u.target==c.exposed&&u.off==p.off&&u.size==p.end-p.off){
            copyUpload(static_cast<unsigned char*>(u.deferred),c.data.data()+p.off,from,u.size);
            unlockSource.deferred=nullptr;
            ++uploadWork.copies;uploadWork.bytes+=u.size;
        }else
#endif
            std::memcpy(c.data.data()+p.off,from,p.end-p.off);
        if(!p.off&&p.end==c.size)c.complete=true;}
    return false;
}
// ---- reader side (replay_copy_reader.h) ----
// Once per frame on replay, for fill admission and eviction age.
inline void advanceFrame(){
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    ++s.frame;
}
namespace detail {
inline void touch(Store& s,Slot& c){   // one capture read in this frame
    if(c.frames&&c.lastFrame==s.frame)return;
    if(c.frames&&s.frame-c.lastFrame<=kRecentFrames)++c.frames;
    else {c.frames=1;c.requestedSpan=0;}
    c.lastFrame=s.frame;
}
inline bool readable(const Slot& c,UINT off,UINT size,bool requireComplete){
    return c.state.load()==Slot::Valid&&(!requireComplete||c.complete)&&
        !(c.locks&&c.locks->load())&&size&&std::uint64_t(off)+size<=c.size;
}
}
// The bytes at [off,off+size) of the buffer at its replay position, pinned until unpin(); null when no valid copy (slot is set when the buffer
// is tracked at all, to let the caller try a fill). key: the raw or the exposed pointer. Not served while any lock is outstanding (a pending write implies one).
inline const unsigned char* read(const void* key,UINT off,UINT size,Slot*& slot,bool requireComplete=false){
    slot=nullptr;Store& s=store();std::lock_guard<std::mutex> g(s.m);
    auto it=s.registry.find(key);if(it==s.registry.end())return nullptr;
    Slot& c=*it->second;slot=&c;detail::touch(s,c);
    if(!detail::readable(c,off,size,requireComplete))return nullptr;
    pinRef(c);c.used=++s.clock;return detail::range(c,off,size,true);
}

// Small draw-time reads can finish under the store mutex without a COM pin.
inline bool copy(const void* key,UINT off,UINT size,void* output,bool* hasBuffer=nullptr){
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    const auto it=s.registry.find(key);
    if(hasBuffer)*hasBuffer=it!=s.registry.end()&&it->second->state.load()==Slot::Valid;
    if(it==s.registry.end())return false;
    Slot& c=*it->second;detail::touch(s,c);
    if(detail::readable(c,off,size,false)){
        std::memcpy(output,detail::range(c,off,size,false),size);c.used=++s.clock;return true;
    }
    // Native D3D9 can retain an exact upload range without a whole-buffer copy.
    // Particle probes may consume those bytes, but must never trigger a readback.
    if(!c.captureUploads||!c.uploads||c.gpuWritten||!s.uploadLimit()||
       (c.locks&&c.locks->load())||!size||std::uint64_t(off)+size>c.size||
       !c.uploads->covers(off,size))return false;
    c.uploads->read(output,off,size);s.uploadsFor(c).touch(c);
    ++s.uploadHits;s.uploadServed+=size;
    if(hasBuffer)*hasBuffer=true;
    return true;
}
// Drops one pin; the bytes go if the slot was dropped meanwhile. The wrapper reference is released last, outside the mutex (it may be the final one).
inline void unpin(Slot& c){
    void* const owner=c.owner;void(*const ref)(void*,bool)=c.ref;
    {Store& s=store();std::lock_guard<std::mutex> g(s.m);
     if(c.pins)--c.pins;
     if(!c.pins&&c.dropAtUnpin&&c.large&&c.state.load()!=Slot::None)detail::drop(s,c,detail::Why::Evict);   // pressure began while it was pinned
     if(!c.pins&&c.state.load()==Slot::None)std::vector<unsigned char>().swap(c.data);}
    if(owner)ref(owner,false);   // c may be freed from here on
}
// Reserves room for a whole-buffer copy of c (evicting LRU entries) and pins it; false = stay on the fallback. Store mutex held.
// 0.3.196 (task 12): a slot evicted to make room hands its allocation to this fill when it fits tightly (capacity within 1/8 above the size: the slack is the only memory not charged to
// the budget, <= 12.5% of the slot, and only until the slot is dropped); anything else, and every leftover, is freed before returning.
inline bool beginFillLocked(Store& s,Slot& c,UINT requested){
    auto& m=NorthlightLockMeter::state();
    auto refused=[&](std::uint64_t& reason){++reason;if(c.size>s.refusals.largestBuffer)s.refusals.largestBuffer=c.size;m.copyRefused.fetch_add(1,std::memory_order_relaxed);return false;};
    // Keep multi-megabyte buffers in their own pool even when native has a larger total budget.
    const bool large=c.size>std::min<std::uint64_t>(s.cap,kCapBytes)/4;   // above the regular per-buffer limit: the large allowance or nothing
    if(c.state.load()!=Slot::None||c.pins)return false;
    // On classic D3D9, a whole read of a multi-megabyte WRITEONLY ring can
    // stall a pan for tens of milliseconds. A cold draw needing a small slice
    // reads just that slice. Replayed upload hits above have no device wait.
    if(c.nativeDynamic&&large&&requested<c.size/4)return false;
    const bool eager=!large&&(c.size<=kEagerBytes||requested>=c.size);
    if(!eager){
        if(!large&&!legacyPartialFills()){
            const UINT threshold=(c.size+3)/4;
            const UINT remaining=threshold-c.requestedSpan;
            c.requestedSpan+=requested<remaining?requested:remaining;
            if(c.requestedSpan<threshold)return false;
        }
        if(c.frames<2)return false;
    }
    if(s.frame<c.parkUntil)return refused(s.refusals.backoff);
    if(c.gpuWritten)return refused(s.refusals.unsafe);
    if(c.locks&&c.locks->load())return refused(s.refusals.locked);
    if(large){
        if(c.size>(s.native?std::uint64_t(48)<<20:kLargeCopyBytes))return refused(s.refusals.tooLarge);
        if(s.pressure)return refused(s.refusals.pressure);
        if(s.lastLargeFillFrame==s.frame)return false;   // Serve further misses with exact range locks this frame.
        if(s.frame<s.largeBlockUntil||(c.evicted&&s.frame-c.evictedFrame<kLargeRefillFrames))return refused(s.refusals.backoff);
        if(!detail::freeLarge(s,c))return refused(s.refusals.budget);
    }
    const bool recent=c.evicted&&s.frame-c.evictedFrame<=kThrashFrames;
    if(recent&&c.strikes>=kMaxStrikes){c.parkUntil=s.frame+kBackoffFrames;c.strikes=0;c.evicted=false;return refused(s.refusals.backoff);}   // thrash guard: parked
    struct SpareScope {Store& s;explicit SpareScope(Store& st):s(st){s.recycling=true;}~SpareScope(){s.recycling=false;std::vector<unsigned char>().swap(s.spare);}} spare(s);
    if(!large)while(s.used+c.size>s.cap)if(!detail::evictOne(s))return refused(s.refusals.budget);
    try{
        if(s.spare.capacity()>=c.size&&s.spare.capacity()-c.size<=std::size_t(c.size)/8)c.data.swap(s.spare);   // evicted a moment ago: same allocation, no malloc/free pair
        // The mapped buffer supplies every byte. Reserve without touching
        // the pages under the store mutex.
        c.data.clear();c.data.reserve(c.size);s.list.push_back(&c);
    }catch(...){std::vector<unsigned char>().swap(c.data);return refused(s.refusals.allocation);}
    c.listAt=unsigned(s.list.size()-1);c.state.store(Slot::Filling);c.used=++s.clock;pinRef(c);c.dropAtUnpin=false;c.requestedSpan=0;
    if(large){c.large=true;s.largeUsed+=c.size;s.lastLargeFillFrame=s.frame;m.copyLargeGrants.fetch_add(1,std::memory_order_relaxed);}else s.used+=c.size;
    if(recent)++c.strikes;else c.strikes=0;detail::gauges(s);
    return true;
}
inline bool beginFill(Slot& c,UINT requested){Store& s=store();std::lock_guard<std::mutex> g(s.m);return beginFillLocked(s,c,requested);}
// Only serialized command-stream uploads supply these bytes. A missed range
// still goes through the ordinary capture path. The caller invalidates unknown
// or failed writes before making the unlocked buffer visible to readers.
inline void publishUpload(Slot& c,UINT offset,UINT size,const unsigned char* source,bool discard){
    if(!c.captureUploads)return;
    auto& s=store();std::lock_guard<std::mutex> guard(s.m);
    if(discard||!source)detail::clearUploads(s,c);
    const auto budget=s.uploadLimit();
    constexpr auto smallLimit=NorthlightStream::RangeShadowItemBytes;
    constexpr auto streamedVertexLimit=2*smallLimit;
    // Grass uploads occupy fixed slots in a larger dynamic VB. Fit a full
    // buffer's uploads in the existing shared budget without power-of-two slack.
    const bool streamedVertex=c.nativeDynamic&&c.vertex&&c.size>smallLimit&&c.size<=streamedVertexLimit;
    const auto itemLimit=streamedVertex?streamedVertexLimit:smallLimit;
    if(!source||!budget||(!c.vertex&&!c.wantUploads)||c.gpuWritten||c.state.load()!=Slot::None||
       !size||size>itemLimit||std::uint64_t(offset)+size>c.size){
        // A write that was not retained may overlap an older span.
        if(source)detail::clearUploads(s,c);
        return;
    }
    if(!c.uploads){
        const bool pageRounded=streamedVertex||(sizeof(void*)==4&&c.nativeDynamic&&!c.vertex);
        c.uploads.reset(new(std::nothrow) NorthlightStream::BufferRangeShadow(pageRounded?itemLimit:0));
        if(!c.uploads)return;
        s.uploadsFor(c).append(c);
    }else s.uploadsFor(c).touch(c);
    // Grass can be drawn immediately after its first upload. Retain the recent
    // source even before the first bounds query, within the same byte budget.
    // Keep more small streamed rows within the same x86 address-space
    // budget. The command-stream mirror uses its original granularity.
    constexpr auto minimum=sizeof(void*)==4?1024u:NorthlightStream::RangeShadowMinAllocation;
    const auto requested=c.uploads->spanCapacity(size,minimum);
    while(!c.uploads->covers(offset,size)&&budget-s.uploadBytes<requested){
        auto* victim=s.oldestUpload();
        if(!victim||victim==&c)break;
        detail::clearUploads(s,*victim);
    }
    const auto old=c.uploads->capacity();
    c.uploads->remember(offset,size,source,budget-s.uploadBytes,minimum);
    s.uploadBytes=s.uploadBytes-old+c.uploads->capacity();
    if(!c.uploads->capacity())detail::clearUploads(s,c);
}
// A hit pins the slot or leases/copies the exact upload bytes. A miss may reserve a whole-buffer fill.
inline const unsigned char* readOrBeginFill(const void* key,UINT off,UINT size,Slot*& slot,bool& fill,
                                            std::vector<unsigned char>* uploaded=nullptr,std::shared_ptr<const unsigned char>* lease=nullptr,bool destination=false){
    slot=nullptr;fill=false;Store& s=store();std::lock_guard<std::mutex> g(s.m);
    auto it=s.registry.find(key);if(it==s.registry.end())return nullptr;
    Slot& c=*it->second;slot=&c;detail::touch(s,c);
    if(c.state.load()==Slot::Valid&&!(c.locks&&c.locks->load())&&size&&std::uint64_t(off)+size<=c.size){pinRef(c);c.used=++s.clock;return detail::range(c,off,size,true);}
    if(uploaded&&c.captureUploads&&s.uploadLimit()&&!c.gpuWritten&&size&&std::uint64_t(off)+size<=c.size&&
       !(c.locks&&c.locks->load())){
        c.wantUploads=true;
        if(lease&&c.uploads){
            *lease=c.uploads->lease(off,size);
            if(*lease){
                s.uploadsFor(c).touch(c);++s.uploadHits;s.uploadServed+=size;++s.uploadLeased;s.uploadLeasedBytes+=size;
                slot=nullptr;
                return lease->get();
            }
        }
        if(c.uploads&&c.uploads->covers(off,size)){
            try{uploaded->resize(size);}catch(const std::bad_alloc&){return nullptr;}
            c.uploads->read(uploaded->data(),off,size);s.uploadsFor(c).touch(c);
            ++s.uploadHits;s.uploadServed+=size;
            if(destination)s.uploadDirectBytes+=size;
            slot=nullptr; // The destination owns these bytes independently of later writes.
            return uploaded->data();
        }
    }
    if(size&&std::uint64_t(off)+size<=c.size)fill=beginFillLocked(s,c,size);
    return nullptr;
}
// The fill is done (data written by the caller while the slot was Filling and pinned). ok keeps the pin (the caller reads, then unpin()s).
inline bool endFill(Slot& c,bool ok){
    void* const owner=c.owner;void(*const ref)(void*,bool)=c.ref;
    {Store& s=store();std::lock_guard<std::mutex> g(s.m);auto& m=NorthlightLockMeter::state();
     if(ok&&c.data.size()==c.size&&c.state.load()==Slot::Filling){detail::clearUploads(s,c);c.complete=true;c.state.store(Slot::Valid);m.copyFills.fetch_add(1,std::memory_order_relaxed);m.copyFillBytes.fetch_add(c.size,std::memory_order_relaxed);return true;}
     detail::drop(s,c,detail::Why::Silent);if(c.pins)--c.pins;
     if(!c.pins)std::vector<unsigned char>().swap(c.data);}
    if(owner)ref(owner,false);   // the fill's pin; c may be freed from here on
    return false;
}
// Exact upload bytes can use a small extra allowance while the drawable
// region has address space to spare. Whole buffers keep their existing cap.
inline void setPressureUploadHeadroom(bool on){
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    s.pressureUploadHeadroom=s.pressure&&on;
    while(s.uploadBytes>s.uploadLimit())detail::clearUploads(s,*s.oldestUpload());
}
// The memory guard evicts whole-buffer copies down to the pressure cap.
inline void setPressure(bool on){
    Store& s=store();std::lock_guard<std::mutex> g(s.m);
    if(on!=s.pressure){s.pressure=on;s.pressureUploadHeadroom=false;s.largeBlockUntil=s.frame+kLargeBackoffFrames;}   // either edge: no large grant for kLargeBackoffFrames
    s.cap=s.copyLimit();
    while(s.uploadBytes>s.uploadLimit())detail::clearUploads(s,*s.oldestUpload());
    if(on){std::vector<Slot*> big;for(Slot* c:s.list)if(c->large)big.push_back(c);   // (drop() edits the list)
           for(Slot* c:big){if(c->pins)c->dropAtUnpin=true;else detail::drop(s,*c,detail::Why::Evict);}}
    while(s.used>s.cap&&detail::evictOne(s)){}
    detail::gauges(s);
}
inline void served(UINT bytes){auto& m=NorthlightLockMeter::state();m.copyServed.fetch_add(1,std::memory_order_relaxed);m.copyServedBytes.fetch_add(bytes,std::memory_order_relaxed);}
inline void fallback(){NorthlightLockMeter::state().copyFallback.fetch_add(1,std::memory_order_relaxed);}
struct UploadStats {std::uint64_t hits,served,leased,leasedBytes,directBytes;std::size_t resident;};
inline UploadStats uploadStats(){
    auto& s=store();std::lock_guard<std::mutex> guard(s.m);
    return {s.uploadHits,s.uploadServed,s.uploadLeased,s.uploadLeasedBytes,s.uploadDirectBytes,s.uploadBytes};
}
inline Refusals takeRefusals(){Store& s=store();std::lock_guard<std::mutex> g(s.m);const auto r=s.refusals;s.refusals={};return r;}
}
