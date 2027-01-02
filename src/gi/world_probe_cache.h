#pragma once
#include <optional>
#include "world_gi.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <iterator>
#include <list>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace NorthlightGI {

// Coordinates are integer cells on the fixed, world-aligned eight-unit grid.
struct ProbeGridKey {
    int32_t x=0,y=0,z=0;
    bool operator==(const ProbeGridKey& other)const {
        return x==other.x&&y==other.y&&z==other.z;
    }
};

// Solved request grid around the camera (cells of 8 units): n x n horizontal,
// nz vertical, in a cubic wrapping atlas of `atlas` cells per axis. Both window
// extents stay 2 below the atlas so world keys never wrap onto each other.
// 0.3.153 GIDistance: n is runtime (10..40 even), configured once before the
// worker starts and fixed for the process; n=14 is the 0.3.151 14^3 in 16^3.
struct ProbeLayout {
    unsigned n=14,nz=14,atlas=16;
    unsigned count()const{return n*n*nz;}
    size_t atlasSize()const{return size_t(atlas)*atlas*atlas;}
};
inline constexpr unsigned ProbeGridNz=14,ProbeGridMaxN=40;
inline ProbeLayout probeLayoutFor(unsigned n){ProbeLayout l;l.n=n;l.atlas=std::max(n,ProbeGridNz)+2;return l;}
inline bool validProbeLayout(const ProbeLayout& l){
    return l.n>=2&&l.n%2==0&&l.nz>=2&&l.nz%2==0&&l.n<=ProbeGridMaxN&&l.n+2<=l.atlas&&l.nz+2<=l.atlas&&l.atlas<=ProbeGridMaxN+2;
}
namespace detail {inline ProbeLayout probeLayoutValue;}
inline const ProbeLayout& probeLayout(){return detail::probeLayoutValue;}
// Call before any worker, cache or atlas exists; a rejected layout keeps the current one.
inline bool configureProbeLayout(const ProbeLayout& layout){
    if(!validProbeLayout(layout))return false;
    detail::probeLayoutValue=layout;return true;
}
struct ProbeAtlasEntry {
    ProbeGridKey key;
    Probe probe;
    bool occupied=false;
};
inline void accountProbeAtlas(NorthlightMemoryFootprint::Counter& memory,const std::vector<ProbeAtlasEntry>& atlas){
    memory.vector(NorthlightMemoryFootprint::Probes,atlas);
    for(const auto& e:atlas)e.probe.accountVisibility(memory);
}
template<int32_t N> inline size_t fixedProbeAtlasIndex(ProbeGridKey key){
    const auto wrap=[](int32_t cell){const int32_t r=cell%N;return size_t(r<0?r+N:r);};
    return wrap(key.x)+wrap(key.y)*N+wrap(key.z)*N*N;
}
#if defined(_MSC_VER) && !defined(__clang__)
__forceinline
#else
inline __attribute__((always_inline))
#endif
size_t probeAtlasIndex(ProbeGridKey key) {
    // Signed remainder must be corrected for negative world coordinates. This
    // also handles INT_MIN without negation or signed multiplication overflow.
    const int32_t n=int32_t(probeLayout().atlas);
    switch(n){case 16:return fixedProbeAtlasIndex<16>(key);case 18:return fixedProbeAtlasIndex<18>(key);case 20:return fixedProbeAtlasIndex<20>(key);case 22:return fixedProbeAtlasIndex<22>(key);case 24:return fixedProbeAtlasIndex<24>(key);}
    if(n>0&&(n&(n-1))==0){const auto mask=uint32_t(n-1);
        return size_t(uint32_t(key.x)&mask)+size_t(uint32_t(key.y)&mask)*size_t(n)+size_t(uint32_t(key.z)&mask)*size_t(n)*size_t(n);}
    const auto wrap=[n](int32_t cell)->size_t {
        const int32_t remainder=cell%n;
        return size_t(remainder<0?remainder+n:remainder);
    };
    return wrap(key.x)+wrap(key.y)*size_t(n)+wrap(key.z)*size_t(n)*size_t(n);
}

// Preserve the renderer's existing world-coordinate random sequence, including
// negative coordinates. Unsigned multiplication makes wraparound well-defined.
inline uint32_t probeSeed(ProbeGridKey key) {
    return uint32_t(key.x)*73856093u ^ uint32_t(key.y)*19349663u ^
           uint32_t(key.z)*83492791u;
}

// Reject off-grid positions instead of silently aliasing two different probes.
// Failure leaves key unchanged. A renderer can also construct integer keys
// directly while iterating the probe grid.
inline bool probeGridKey(Vec3 position,ProbeGridKey& key) {
    const float values[]={position.x,position.y,position.z};
    int32_t cells[3];
    for(unsigned i=0;i<3;++i) {
        const double cell=double(values[i])/8.0;
        if(!std::isfinite(cell))return false;
        if(cell>=double(std::numeric_limits<int32_t>::min())&&cell<=double(std::numeric_limits<int32_t>::max())){
            const auto whole=int32_t(cell);if(double(whole)==cell){cells[i]=whole;continue;}
        }
        const double rounded=std::round(cell);
        if(std::fabs(cell-rounded)>.00001 ||
           rounded<double(std::numeric_limits<int32_t>::min()) ||
           rounded>double(std::numeric_limits<int32_t>::max()))return false;
        cells[i]=int32_t(rounded);
    }
    key={cells[0],cells[1],cells[2]};return true;
}

// Worker-thread-only cache: no D3D objects and no internal synchronization.
// Caller MUST clear when map, geometry, lighting, ray count, or solver settings
// change. Invalid probes are cached too; invalidity is a useful solve result.
// LRU retention keeps recently visited orbit positions without unbounded growth.
class ProbeCache {
    struct Hash {
        size_t operator()(ProbeGridKey key)const noexcept{return probeSeed(key);}
    };
    struct Entry {ProbeGridKey key;Probe value;};
    using Entries=std::list<Entry>;
    Entries entries_;
    std::unordered_map<ProbeGridKey,Entries::iterator,Hash> lookup_;
    size_t capacity_;
public:
    // Default: one entry per atlas slot (4096 at the 0.3.151 layout), >=1.5x every window.
    static constexpr size_t MaxCapacity=size_t(ProbeGridMaxN+2)*(ProbeGridMaxN+2)*(ProbeGridMaxN+2);
    explicit ProbeCache(size_t capacity=probeLayout().atlasSize()):capacity_(std::max<size_t>(1,std::min<size_t>(capacity,MaxCapacity))) {
        lookup_.reserve(capacity_);
    }
    ProbeCache(const ProbeCache&)=delete;
    ProbeCache& operator=(const ProbeCache&)=delete;
    ProbeCache(ProbeCache&&)=delete;
    ProbeCache& operator=(ProbeCache&&)=delete;

    bool get(ProbeGridKey key,Probe& output) {
        auto found=lookup_.find(key);if(found==lookup_.end())return false;
        entries_.splice(entries_.begin(),entries_,found->second);
        output=found->second->value;return true;
    }
    // The worker needs validity only; update LRU without copying a whole probe.
    bool touchValidity(ProbeGridKey key,bool& valid) {
        auto found=lookup_.find(key);if(found==lookup_.end())return false;
        entries_.splice(entries_.begin(),entries_,found->second);
        valid=found->second->value.valid;return true;
    }
    void put(ProbeGridKey key,const Probe& value) {
        auto found=lookup_.find(key);
        if(found!=lookup_.end()) {
            found->second->value=value;
            entries_.splice(entries_.begin(),entries_,found->second);return;
        }
        putMissing(key,value);
    }
    // Only after get() returned false and before this cache is changed.
    void putMissing(ProbeGridKey key,const Probe& value) {
        if(entries_.size()==capacity_) {
            // reserve(capacity_) keeps reinsertion below the rehash threshold.
            // Recycle both nodes: a rolling solve window needs no allocations.
            auto oldest=std::prev(entries_.end());
            auto node=lookup_.extract(oldest->key);
            node.key()=key;lookup_.insert(std::move(node));
            *oldest={key,value};entries_.splice(entries_.begin(),entries_,oldest);return;
        }
        entries_.push_front({key,value});
        try{lookup_.emplace(key,entries_.begin());}
        catch(...){entries_.pop_front();throw;}
    }
    // Membership without touching LRU order (GIThreads prefetch; 0.3.138).
    bool contains(ProbeGridKey key)const{return lookup_.count(key)!=0;}
    void clear(){lookup_.clear();entries_.clear();}
    size_t size()const{return entries_.size();}
    size_t capacity()const{return capacity_;}
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        using namespace NorthlightMemoryFootprint;
        if(!memory.visit(this))return;
        memory.add(Metadata,sizeof(*this));
        for(const auto& entry:entries_){memory.allocation(Probes,&entry,sizeof(entry));entry.value.accountVisibility(memory);}
        for(const auto& entry:lookup_)memory.allocation(Metadata,&entry,sizeof(entry));
        // Node links and the implementation's bucket array are allocator/STL
        // overhead; their sizes are deliberately not claimed as measured bytes.
    }
    // Export persistent world slots, independent of the current solve window.
    // Most recently touched entry wins a modulo collision. Consumers MUST
    // compare the full key before sampling; matching modulo index is not enough.
    // Occupancy and probe validity differ: a solved invalid probe occupies its
    // slot and must prevent an older colliding valid probe from leaking through.
    std::vector<ProbeAtlasEntry> atlas()const {
        std::vector<ProbeAtlasEntry> result(probeLayout().atlasSize());
        const auto fill=[&](auto size){constexpr int32_t n=decltype(size)::value;for(const auto& entry:entries_) {
            size_t index;
            if constexpr(n!=0)index=fixedProbeAtlasIndex<n>(entry.key);
            else index=probeAtlasIndex(entry.key);
            auto& slot=result[index];
            if(slot.occupied)continue;
            slot.key=entry.key;slot.probe=entry.value;slot.occupied=true;
        }};
        switch(probeLayout().atlas){
        case 16:fill(std::integral_constant<int32_t,16>{});break;case 18:fill(std::integral_constant<int32_t,18>{});break;
        case 20:fill(std::integral_constant<int32_t,20>{});break;case 22:fill(std::integral_constant<int32_t,22>{});break;
        case 24:fill(std::integral_constant<int32_t,24>{});break;default:fill(std::integral_constant<int32_t,0>{});break;
        }
        return result;
    }
};
struct ProbeRelightEpochs {
    uint64_t epoch=0,geometryEpoch=0;
    bool ready=false,angular=false;
    bool valid()const{return ready&&epoch!=0&&geometryEpoch!=0;}
    bool operator==(const ProbeRelightEpochs& other)const{
        return epoch==other.epoch&&geometryEpoch==other.geometryEpoch&&ready==other.ready&&angular==other.angular;
    }
};

struct CompletedProbe {
    ProbeGridKey key{};
    Vec3 position{};
    uint32_t seed=0;
    unsigned rays=0;
    float reach=0;
    ProbeRelightEpochs epochs{};
    ProbeResponse response{};
    std::optional<AngularSkyResponse> angular;
};

struct PreservedProbeHit {
    unsigned cursor=0;
    ProbeGridKey key{};
    Vec3 position{};
    uint32_t seed=0;
    unsigned rays=0;
    float reach=0;
    ProbeRelightEpochs epochs{};
    Probe probe{};
    bool invalidGeometry=false;
};

// Immutable lookup of pre-solved static probes for one batch, safe to share across SolvePool threads.
class CompletedProbeBatch {
    struct Hash {
        size_t operator()(ProbeGridKey key)const noexcept{return probeSeed(key);}
    };
    std::vector<CompletedProbe> probes_;
    std::unordered_map<ProbeGridKey,size_t,Hash> index_;
    std::vector<PreservedProbeHit> preserved_;
    std::unordered_map<ProbeGridKey,size_t,Hash> preservedIndex_;
    uint64_t batchId_=0,elapsedNs_=0;
public:
    static constexpr size_t MaxPreservedBytes=256u*1024u;
    CompletedProbeBatch()=default;
    explicit CompletedProbeBatch(std::vector<CompletedProbe> probes,uint64_t batchId=0,uint64_t elapsedNs=0,
                                 std::vector<PreservedProbeHit> preserved={})
        :probes_(std::move(probes)),preserved_(std::move(preserved)),batchId_(batchId),elapsedNs_(elapsedNs){
        index_.reserve(probes_.size());
        for(size_t i=0;i<probes_.size();++i)index_.emplace(probes_[i].key,i);
        if(!preserved_.empty()){
            preservedIndex_.reserve(preserved_.size());
            for(size_t i=0;i<preserved_.size();++i)preservedIndex_.emplace(preserved_[i].key,i);
        }
    }
    const CompletedProbe* find(ProbeGridKey key,Vec3 position,unsigned rays,uint32_t seed,float reach)const{
        const auto it=index_.find(key);
        if(it==index_.end())return nullptr;
        const auto& p=probes_[it->second];
        if(!(p.key==key)||p.seed!=seed||p.rays!=rays||p.reach!=reach||
           p.position.x!=position.x||p.position.y!=position.y||p.position.z!=position.z)return nullptr;
        return &p;
    }
    const PreservedProbeHit* findPreserved(ProbeGridKey key,Vec3 position,unsigned rays,uint32_t seed,float reach)const{
        if(preservedIndex_.empty())return nullptr;
        const auto it=preservedIndex_.find(key);
        if(it==preservedIndex_.end())return nullptr;
        const auto& p=preserved_[it->second];
        if(!(p.key==key)||p.seed!=seed||p.rays!=rays||p.reach!=reach||
           p.position.x!=position.x||p.position.y!=position.y||p.position.z!=position.z)return nullptr;
        return &p;
    }
    size_t size()const{return probes_.size();}
    bool empty()const{return probes_.empty();}
    size_t preservedCount()const{return preserved_.size();}
    size_t preservedBytes()const{return preserved_.capacity()*sizeof(PreservedProbeHit);}
    uint64_t batchId()const{return batchId_;}
    uint64_t elapsedNs()const{return elapsedNs_;}
};

// Fixed world slots retain transport across colour changes. Exact geometry /
// direction / light-layout changes invalidate them; there is no brightness
// quantization. Bounded storage and per-access locking also cover GIThreads>1.
class ProbeRelightCache {
    struct Entry {ProbeGridKey key;ProbeResponse response;uint64_t epoch=0,geometryEpoch=0;uint32_t seed=0;};
    std::vector<Entry> entries_;
    std::vector<AngularSkyResponse> angular_;
    Lighting shape_;unsigned rays_=0,mask_=0;uint64_t epoch_=1,geometryEpoch_=1;
    bool ready_=false,allocationTried_=false,angularStorage_=false;
    mutable std::mutex mutex_;
    static bool same(Vec3 a,Vec3 b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
    bool sameShape(const Lighting& l,unsigned rays,unsigned mask)const{
        if(rays_!=rays||mask_!=mask||!same(l.sunDirection,shape_.sunDirection)||!same(l.worldUp,shape_.worldUp)||
           l.maxDistance!=shape_.maxDistance||l.rayBias!=shape_.rayBias||l.maxBounces!=shape_.maxBounces||
           l.additionalDirections.size()!=shape_.additionalDirections.size()||l.points.size()!=shape_.points.size())return false;
        for(size_t i=0;i<l.additionalDirections.size();++i)if(!same(l.additionalDirections[i].direction,shape_.additionalDirections[i].direction))return false;
        for(size_t i=0;i<l.points.size();++i){const auto& a=l.points[i];const auto& b=shape_.points[i];
            if(!same(a.position,b.position)||!same(a.irradiance,b.irradiance)||a.attenuationStart!=b.attenuationStart||a.attenuationEnd!=b.attenuationEnd)return false;}
        return true;
    }
public:
    static constexpr size_t BudgetBytes=4u*1024u*1024u;
    using Epochs=ProbeRelightEpochs;
    struct Stats {uint64_t hits=0,misses=0,resets=0,invalidHits=0;size_t bytes=0;};
private:
    enum class HitKind { None, Valid, InvalidGeometry };
    Stats stats_;
    size_t slotIndex(ProbeGridKey key)const{
        // The default 16-wide atlas wraps signed keys with a low-bit mask.
        const size_t index=probeLayout().atlas==16?
            size_t(uint32_t(key.x)&15)+(size_t(uint32_t(key.y)&15)<<4)+(size_t(uint32_t(key.z)&15)<<8):
            probeAtlasIndex(key),size=entries_.size();
        if(index<size)return index;
        if(size&&(size&(size-1))==0)return index&(size-1);
        return index%size;
    }
    HitKind checkHitLocked(ProbeGridKey key,Vec3 position,unsigned rays,uint32_t seed,float maxDistance,size_t& slot)const{
        if(!ready_||entries_.empty())return HitKind::None;
        slot=slotIndex(key);
        const auto& e=entries_[slot];const auto& f=e.response.fixed;
        if(!(e.key==key)||e.seed!=seed||!same(f.position,position))return HitKind::None;
        if(e.epoch==epoch_)return HitKind::Valid;
        // Rejection depends only on first-hit geometry, ray lattice
        // and reach. Sun/lamps/sky changes cannot make a buried probe
        // valid. Keep its exact moments without tracing it again.
        if(e.geometryEpoch==geometryEpoch_&&!f.valid&&f.samples==rays&&f.maxDistance==maxDistance)return HitKind::InvalidGeometry;
        return HitKind::None;
    }
    bool hitResultLocked(ProbeGridKey key,Vec3 position,const PreparedLighting& prepared,unsigned rays,uint32_t seed,Probe& out){
        size_t slot=0;
        const auto kind=checkHitLocked(key,position,rays,seed,prepared.values().maxDistance,slot);
        if(kind==HitKind::Valid){
            ++stats_.hits;
            out=relightProbe(entries_[slot].response,prepared,angularStorage_?&angular_[slot]:nullptr);
            return true;
        }
        if(kind==HitKind::InvalidGeometry){
            ++stats_.hits;++stats_.invalidHits;
            out=entries_[slot].response.fixed;
            return true;
        }
        return false;
    }
    bool storeLocked(ProbeGridKey key,uint32_t seed,uint64_t expectedEpoch,uint64_t expectedGeometryEpoch,
                     const ProbeResponse& response,const AngularSkyResponse* angular){
        // An in-flight trace belongs to its original configuration only.
        // A trim may also have freed every slot before this lock was taken.
        if(!ready_||entries_.empty()||epoch_!=expectedEpoch||geometryEpoch_!=expectedGeometryEpoch)return false;
        if(angularStorage_&&(!angular||angular_.size()!=entries_.size()))return false;
        const auto slot=slotIndex(key);
        auto& e=entries_[slot];
        e.key=key;e.seed=seed;e.response=response;e.epoch=epoch_;e.geometryEpoch=geometryEpoch_;
        if(angularStorage_)angular_[slot]=*angular;
        return true;
    }
public:
    void reset(){std::lock_guard<std::mutex> lock(mutex_);ready_=false;++epoch_;++geometryEpoch_;}
    // Frees the slots (memory trim, map change); the next configure() allocates them again.
    void release(){std::lock_guard<std::mutex> lock(mutex_);std::vector<Entry>().swap(entries_);std::vector<AngularSkyResponse>().swap(angular_);ready_=allocationTried_=false;angularStorage_=false;++epoch_;++geometryEpoch_;stats_.bytes=0;}
    // Called between solve groups, never while a pool job is running.
    void configure(const PreparedLighting& prepared,unsigned rays){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!prepared.valid()||prepared.values().additionalDirections.size()>1){ready_=false;return;}
        const auto& l=prepared.values();
        const unsigned mask=(dot(l.sunIrradiance,l.sunIrradiance)>=1e-16f?1u:0u)|
            (!l.additionalDirections.empty()&&dot(l.additionalDirections[0].irradiance,l.additionalDirections[0].irradiance)>=1e-16f?2u:0u)|(l.aurora?4u:0u);
        if(ready_&&sameShape(l,rays,mask))return;
        ready_=false;
        try{
            if(angularStorage_!=bool(l.aurora)){
                std::vector<Entry>().swap(entries_);std::vector<AngularSkyResponse>().swap(angular_);
                allocationTried_=false;angularStorage_=bool(l.aurora);stats_.bytes=0;
            }
            if(!allocationTried_){
                allocationTried_=true;
                const size_t count=std::min(probeLayout().atlasSize(),BudgetBytes/(sizeof(Entry)+(angularStorage_?sizeof(AngularSkyResponse):0)));
                entries_.resize(count);if(angularStorage_)angular_.resize(count);
            }
            if(angularStorage_&&angular_.size()!=entries_.size())return;
            if(entries_.empty())return;
            shape_=l;rays_=rays;mask_=mask;++epoch_;++stats_.resets;stats_.bytes=entries_.capacity()*sizeof(Entry)+angular_.capacity()*sizeof(AngularSkyResponse);ready_=true;
        }catch(...){std::vector<Entry>().swap(entries_);std::vector<AngularSkyResponse>().swap(angular_);stats_.bytes=0;ready_=false;} // allocation failure keeps the ordinary solver
    }
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
private:
    template<class> friend struct StaticProbeSolve;
    // A group is eligible only when every requested response is already
    // current. A failed check must not change counters or consume any hit.
    bool relightGroup(const PreparedLighting& light,unsigned count,const unsigned* outputs,
                      const ProbeGridKey* keys,const Vec3* points,std::array<Probe,8>& result){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!ready_||count>result.size())return false;
        size_t slots[8];
        for(unsigned i=0;i<count;++i){
            if(outputs[i]>=result.size())return false;
            slots[i]=slotIndex(keys[i]);
            const auto& e=entries_[slots[i]];
            if(e.epoch!=epoch_||!(e.key==keys[i])||e.seed!=probeSeed(keys[i])||!same(e.response.fixed.position,points[i]))return false;
        }
        for(unsigned i=0;i<count;++i){
            const auto slot=slots[i];
            result[outputs[i]]=relightProbe(entries_[slot].response,light,angularStorage_?&angular_[slot]:nullptr);
        }
        stats_.hits+=count;
        return true;
    }
public:
#endif
    // Capture both epochs before launching asynchronous probe solves.
    Epochs epochs()const{
        std::lock_guard<std::mutex> lock(mutex_);
        return {epoch_,geometryEpoch_,ready_,angularStorage_};
    }
    // Read-only miss query: true when solve() would trace instead of answering from this cache.
    bool isMiss(ProbeGridKey key,Vec3 position,unsigned rays,uint32_t seed,float reach)const{
        std::lock_guard<std::mutex> lock(mutex_);
        size_t slot=0;
        return checkHitLocked(key,position,rays,seed,reach,slot)==HitKind::None;
    }
    size_t slotCount()const{
        std::lock_guard<std::mutex> lock(mutex_);
        return ready_?entries_.size():0;
    }
    size_t slotFor(ProbeGridKey key)const{
        std::lock_guard<std::mutex> lock(mutex_);
        return (!ready_||entries_.empty())?0:slotIndex(key);
    }
    // Snapshot a currently cached hit under the lock without changing counters,
    // so a conflicting batch admission cannot force a redundant CPU trace.
    bool capturePreserved(ProbeGridKey key,Vec3 position,const PreparedLighting& prepared,unsigned rays,
                          uint32_t seed,ProbeRelightEpochs expectedEpochs,Probe& out,bool& invalidGeometry)const{
        if(!prepared.valid()||!rays||!expectedEpochs.valid())return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(!ready_||entries_.empty())return false;
        if(epoch_!=expectedEpochs.epoch||geometryEpoch_!=expectedEpochs.geometryEpoch||angularStorage_!=expectedEpochs.angular)return false;
        if(rays_!=rays||shape_.maxDistance!=prepared.values().maxDistance)return false;
        if(angularStorage_&&angular_.size()!=entries_.size())return false;
        size_t slot=0;
        const auto kind=checkHitLocked(key,position,rays,seed,prepared.values().maxDistance,slot);
        if(kind==HitKind::Valid){
            out=relightProbe(entries_[slot].response,prepared,angularStorage_?&angular_[slot]:nullptr);
            invalidGeometry=false;
            return true;
        }
        if(kind==HitKind::InvalidGeometry){
            out=entries_[slot].response.fixed;
            invalidGeometry=true;
            return true;
        }
        return false;
    }
    // Consume a previously captured hit after validating epochs and configuration.
    bool consumePreserved(const PreservedProbeHit& preserved,const PreparedLighting& prepared,Probe& out){
        if(!prepared.valid()||!preserved.rays||!preserved.epochs.valid())return false;
        if(prepared.values().maxDistance!=preserved.reach)return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(!ready_||entries_.empty())return false;
        if(epoch_!=preserved.epochs.epoch||geometryEpoch_!=preserved.epochs.geometryEpoch||angularStorage_!=preserved.epochs.angular)return false;
        if(rays_!=preserved.rays||shape_.maxDistance!=preserved.reach)return false;
        ++stats_.hits;
        if(preserved.invalidGeometry)++stats_.invalidHits;
        out=preserved.probe;
        return true;
    }
    // Admit a pre-solved static probe response for the captured epochs.
    // Returns false when stale, trimmed, disabled, mismatched or missing required angular data.
    bool admit(const CompletedProbe& completed,const PreparedLighting& prepared,Probe& out,bool* cacheHit=nullptr){
        if(cacheHit)*cacheHit=false;
        if(!prepared.valid()||!completed.rays||!completed.epochs.valid())return false;
        const auto& fixed=completed.response.fixed;
        if(fixed.samples!=completed.rays||!same(fixed.position,completed.position)||fixed.maxDistance!=completed.reach)return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(!ready_||entries_.empty())return false;
        if(completed.epochs.epoch!=epoch_||completed.epochs.geometryEpoch!=geometryEpoch_)return false;
        if(completed.rays!=rays_||completed.reach!=shape_.maxDistance)return false;
        if(completed.angular.has_value()!=angularStorage_)return false;
        if(angularStorage_&&angular_.size()!=entries_.size())return false;
        if(hitResultLocked(completed.key,completed.position,prepared,completed.rays,completed.seed,out)){
            if(cacheHit)*cacheHit=true;
            return true;
        }
        ++stats_.misses;
        if(!storeLocked(completed.key,completed.seed,completed.epochs.epoch,completed.epochs.geometryEpoch,
                        completed.response,angularStorage_?&*completed.angular:nullptr))return false;
        out=relightProbe(completed.response,prepared,angularStorage_?&*completed.angular:nullptr);
        return true;
    }
    Probe solve(const BVH& bvh,ProbeGridKey key,Vec3 position,const PreparedLighting& prepared,unsigned rays,uint32_t seed){
        uint64_t expectedEpoch=0,expectedGeometryEpoch=0;bool needsAngular=false;
        bool cached=false;
        {std::lock_guard<std::mutex> lock(mutex_);
         Probe hit;
         if(hitResultLocked(key,position,prepared,rays,seed,hit))return hit;
         cached=ready_;
         if(cached){expectedEpoch=epoch_;expectedGeometryEpoch=geometryEpoch_;needsAngular=angularStorage_;}
         ++stats_.misses;}
        if(!cached)return solveProbePrepared(bvh,position,prepared,rays,seed);
        ProbeResponse response;std::optional<AngularSkyResponse> angular;
        if(needsAngular)angular.emplace();
        Probe result=solveProbeResponse(bvh,position,prepared,rays,seed,response,angular?&*angular:nullptr);
        {std::lock_guard<std::mutex> lock(mutex_);
         storeLocked(key,seed,expectedEpoch,expectedGeometryEpoch,response,angular?&*angular:nullptr);}
        return result;
    }
    void accountMemory(NorthlightMemoryFootprint::Counter& memory)const{
        using namespace NorthlightMemoryFootprint;
        std::lock_guard<std::mutex> lock(mutex_);
        if(!memory.visit(this))return;
        memory.add(Metadata,sizeof(*this));memory.vector(Probes,entries_);memory.vector(Probes,angular_);
        memory.vector(Metadata,shape_.points);memory.vector(Metadata,shape_.additionalDirections);
    }
    Stats stats()const{std::lock_guard<std::mutex> lock(mutex_);return stats_;}
};
} // namespace NorthlightGI
