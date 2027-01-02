#pragma once
// GIThreads>1 (northlight-quality.ini): helper threads for independent probe
// solves. Each job writes only its own output slot and a probe depends only
// on (BVH, lighting, position, rays, per-key seed), so results are identical
// to the serial loop whatever the scheduling. The caller commits the outputs
// in index order. helpers==0 is never constructed (GIThreads=1 keeps the
// original serial loop). Portable; `init` sets the platform thread priority.
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <memory>
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
#include "parallel_ranges.h"
#endif
#include "worker_description_windows.h"
#include <thread>
#include <array>
#include <vector>
#include <limits>
#include "world_probe_progress.h"
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
#include "probe_local_visibility.h"
#endif
#include "probe_solve_measure.h"

namespace NorthlightGI {
class SolvePool {
public:
    SolvePool(unsigned helpers,std::function<void()> init){
        // A helper that cannot start must not leave the started ones joinable (std::terminate): join them, then report it.
        try{for(unsigned i=0;i<helpers;++i)threads_.emplace_back([this,init]{if(init)init();loop();});}catch(...){stop();throw;}
    }
    ~SolvePool(){stop();}
    SolvePool(const SolvePool&)=delete;SolvePool& operator=(const SolvePool&)=delete;
    unsigned helpers()const{return unsigned(threads_.size());}
    // Runs job(0..count-1) on the caller plus the helpers; returns when all
    // have finished. The first exception of any job is rethrown here.
    template<class Job> void run(size_t count,const Job& job){
        if(!count)return;
        {std::lock_guard<std::mutex> lock(mutex_);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        // Publish the submitting thread's mode with this generation.
        submittedMode_=NorthlightJobs::FloatMode::current();
#endif
        job_=&job;invoke_=[](const void* p,size_t i){(*static_cast<const Job*>(p))(i);};count_=count;fastClaim_=count<=std::numeric_limits<size_t>::max()-threads_.size()-1;next_=0;active_=unsigned(threads_.size());error_=nullptr;++generation_;}
        wake_.notify_all();
        work(&job,invoke_);
        std::unique_lock<std::mutex> lock(mutex_);done_.wait(lock,[&]{return active_==0;});
        job_=nullptr;if(error_){auto e=error_;error_=nullptr;std::rethrow_exception(e);}
    }
private:
    void stop(){{std::lock_guard<std::mutex> lock(mutex_);stopping_=true;}wake_.notify_all();for(auto& t:threads_)t.join();}
    bool claim(size_t& index){
        if(fastClaim_){index=next_.fetch_add(1,std::memory_order_relaxed);return index<count_;}
        index=next_.load(std::memory_order_relaxed);
        while(index<count_){if(next_.compare_exchange_weak(index,index+1,std::memory_order_relaxed))return true;}
        return false;
    }
    using Invoke=void(*)(const void*,size_t);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    NorthlightJobs::FloatMode submittedMode_;
#endif
    void work(const void* job,Invoke invoke){
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
        // One scope per participating thread, including the caller.
        NorthlightJobs::ScopedFloatMode restore(submittedMode_);
#endif
        size_t index;
        while(claim(index)){
            try{invoke(job,index);}catch(...){std::lock_guard<std::mutex> lock(mutex_);if(!error_)error_=std::current_exception();next_=count_;}
        }
    }
    void loop(){
        uint64_t seen=0;
        for(;;){
            const void* job;Invoke invoke;
            {std::unique_lock<std::mutex> lock(mutex_);wake_.wait(lock,[&]{return stopping_||generation_!=seen;});if(stopping_)return;seen=generation_;job=job_;invoke=invoke_;}
            if(job)work(job,invoke);
            bool completed;{std::lock_guard<std::mutex> lock(mutex_);completed=--active_==0;}
            if(completed)done_.notify_one();
        }
    }
    std::vector<std::thread> threads_;
    std::mutex mutex_;std::condition_variable wake_,done_;
    const void* job_=nullptr;Invoke invoke_=nullptr;size_t count_=0;std::atomic<size_t> next_{0};unsigned active_=0;uint64_t generation_=0;
    std::exception_ptr error_;bool stopping_=false,fastClaim_=false;
};

// The GI owner is one of the requested threads. SolvePool joins any
// helpers it managed to start before reporting a creation failure.
inline std::unique_ptr<SolvePool> makeSolvePool(unsigned threads)noexcept{
    if(threads<=1)return {};
    try{
        return std::make_unique<SolvePool>(threads-1,[](){
#if defined(NORTHLIGHT_WINDOWS_CPU) && !defined(NL_STUB)
            NorthlightWorker::describe(L"Northlight GI helper");
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
        });
    }catch(...){return {};}
}

// Small coarse slices need more geometry to amortize a worker wakeup.
inline SolvePool* coarseSolvePool(SolvePool* pool,const BVH& geometry,bool slice=false){
    return pool&&pool->helpers()>=2&&geometry.triangleCount()>=(slice?1000000u:200000u)?pool:nullptr;
}

#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
template<class Cache> struct StaticProbeSolve {
    Cache& relight;
    ProbeVisibilityCache& visibility;
    const BVH& bvh;
    const PreparedLighting& light;
    unsigned rays;
#ifdef NORTHLIGHT_PROBE_MEASURE
    ProbeSolveTotals* solveMeasure=nullptr;
#endif
    // Optional immutable batch of pre-solved static probes (e.g. GPU) for misses.
    const CompletedProbeBatch* completed=nullptr;
    Probe operator()(ProbeGridKey key,Vec3 p)const{
#ifdef NORTHLIGHT_PROBE_MEASURE
        if(solveMeasure){
            ProbeSolveSample solveSample;
            solveSample.timed=solveMeasure->timing.load(std::memory_order_relaxed);
            const ProbeSolveScope solveScope(solveSample);
            const auto start=probeMeasureNs();
            bool fromGpu=false;
            auto value=solve(key,p,&fromGpu);
            const auto elapsed=probeMeasureNs()-start;
            if(!fromGpu){
                solveMeasure->addCpu(solveSample,elapsed);
                if(solveMeasure->detailed&&solveSample.traced)
                    solveMeasure->batch.trace(probeAtlasIndex(key),elapsed);
            }
            return value;
        }
#endif
        return solve(key,p);
    }
    Probe solve(ProbeGridKey key,Vec3 p,bool* fromGpu=nullptr)const{
        if(fromGpu)*fromGpu=false;
        const uint32_t seed=probeSeed(key);
        if constexpr(std::is_same_v<Cache,ProbeRelightCache>)if(completed){
            if(const auto* ready=completed->find(key,p,rays,seed,light.values().maxDistance)){
                Probe value;bool cacheHit=false;
                if(relight.admit(*ready,light,value,&cacheHit)){
                    if(!cacheHit){
                        if(fromGpu)*fromGpu=true;
#ifdef NORTHLIGHT_PROBE_MEASURE
                        if(solveMeasure){
                            solveMeasure->addGpuProbe();
                            solveMeasure->addGpuBatchOnce(completed->batchId(),completed->elapsedNs());
                        }
#endif
                    }
                    if(value.valid){
#ifdef NORTHLIGHT_PROBE_MEASURE
                        if(solveMeasure&&solveMeasure->detailed&&!cacheHit){
                            const auto visStart=probeMeasureNs();
                            value.localVisibility=visibility.get(bvh,key,p);
                            solveMeasure->addGpuVis(probeMeasureNs()-visStart);
                        }else
#endif
                        value.localVisibility=visibility.get(bvh,key,p);
                    }
                    return value;
                }
            }
            if(const auto* preserved=completed->findPreserved(key,p,rays,seed,light.values().maxDistance)){
                Probe value;
                if(relight.consumePreserved(*preserved,light,value)){
                    if(value.valid)value.localVisibility=visibility.get(bvh,key,p);
                    return value;
                }
            }
        }
        auto value=relight.solve(bvh,key,p,light,rays,seed);
        if(value.valid)value.localVisibility=visibility.get(bvh,key,p);
        return value;
    }
    unsigned serialGroup(const ProbeCache& cache,Vec3 origin,const std::vector<unsigned>& order,
                         unsigned cursor,std::array<Probe,8>& out)const{
        unsigned slots[8];Vec3 points[8];ProbeGridKey keys[8];
        const auto n=std::min(8u,unsigned(order.size()-cursor));
        for(unsigned i=0;i<n;++i){
            slots[i]=i;points[i]=probeWindowPosition(origin,order[cursor+i]);
            if(!probeGridKey(points[i],keys[i])||cache.contains(keys[i]))return 0;
            for(unsigned j=0;j<i;++j)if(keys[j]==keys[i])return 0;
        }
        return cached(n,slots,keys,points,out)?(1u<<n)-1:0;
    }
    bool cached(unsigned n,const unsigned* slots,const ProbeGridKey* keys,
                const Vec3* points,std::array<Probe,8>& out)const{
        if(!relight.relightGroup(light,n,slots,keys,points,out))return false;
        // The visibility cache has its own generation. Never nest the two
        // locks, and retry the original lookup when visibility is cold.
        if(visibility.reuseGroup(bvh,n,slots,keys,out))return true;
        for(unsigned i=0;i<n;++i){
            auto& p=out[slots[i]];
            if(p.valid)p.localVisibility=visibility.get(bvh,keys[i],points[i]);
        }
        return true;
    }
};
#endif
// One 8-probe group of the worker's window loop (cursor%8==0): solve the
// positions not yet in `cache` in parallel into out[j]; bit j of the result
// marks a prefetched slot. Does not touch the cache or its LRU order: the loop
// still performs every get/put in the original sequence, and a slot evicted
// within the group is solved serially exactly as before.
template<class Solve>
unsigned prefetchProbeGroup(SolvePool& pool,const ProbeCache& cache,Vec3 origin,const std::vector<unsigned>& order,
                            unsigned cursor,Solve solve,std::array<Probe,8>& out){
    unsigned n=0,slots[8];Vec3 points[8];ProbeGridKey keys[8];
    for(unsigned j=0;j<8&&cursor+j<order.size();++j){const Vec3 q=probeWindowPosition(origin,order[cursor+j]);ProbeGridKey k;
        if(probeGridKey(q,k)&&!cache.contains(k)){slots[n]=j;points[n]=q;keys[n]=k;++n;}}
    unsigned mask=0;for(unsigned i=0;i<n;++i)mask|=1u<<slots[i];
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    // Relight hits already serialize on one cache mutex. Complete the
    // group on the caller without waking helpers or crossing a boundary.
    if constexpr(std::is_same_v<Solve,StaticProbeSolve<ProbeRelightCache>>)
        if(n>1&&solve.cached(n,slots,keys,points,out))return mask;
#endif
    const auto job=[&](size_t i){out[slots[i]]=solve(keys[i],points[i]);};
    // A single independent solve needs no helper wake-up or completion wait.
    if(n==1)job(0);else pool.run(n,job);
    return mask;
}
// The worker's static window pass, shared by D3D9's worker and the Vulkan layer's solver: visit `order` nearest first, take a
// probe from `cache` or solve it (a group of 8 in parallel on `pool`, when given), and cache the result.
//   boundary(cursor)  at the start of every 8-probe group; false stops the pass (the caller reads why: cancellation, publication cadence)
//   invalidKey(p)     a window position outside the probe grid (D3D9 throws, the layer skips it)
//   visit(cached,valid) once per visited probe
// Returns true when every probe was visited.
template<class SolveStatic,class Boundary,class InvalidKey,class Visit>
bool solveProbePass(SolvePool* pool,ProbeCache& cache,Vec3 origin,const std::vector<unsigned>& order,SolveStatic solveStatic,
                    Boundary boundary,InvalidKey invalidKey,Visit visit){
    std::array<Probe,8> prefetched;unsigned prefetchedMask=0;
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    // Only try the serial shortcut in a fresh lighting window. Disable it
    // for the rest of the pass on any miss, collision or repeated key.
    [[maybe_unused]] bool serialWarm=!pool&&cache.size()==0;
#endif
    for(unsigned cursor=0;cursor<order.size();++cursor){
        if(cursor%8==0){
            if(!boundary(cursor))return false;
            // GIThreads>1: solve this group's uncached probes in parallel. A pure, per-key-seeded function, consumed
            // below in the original order and cache sequence.
            if(pool)prefetchedMask=prefetchProbeGroup(*pool,cache,origin,order,cursor,solveStatic,prefetched);
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
            else if constexpr(std::is_same_v<SolveStatic,StaticProbeSolve<ProbeRelightCache>>){
                if(serialWarm){
                    prefetchedMask=solveStatic.serialGroup(cache,origin,order,cursor,prefetched);
                    serialWarm=prefetchedMask!=0;
                }
            }
#endif
        }
        const Vec3 p=probeWindowPosition(origin,order[cursor]);
        ProbeGridKey key;
        if(!probeGridKey(p,key)){invalidKey(p);continue;}
        bool valid=false;
        const bool cached=cache.touchValidity(key,valid);
        if(!cached){
            const auto probe=prefetchedMask&(1u<<(cursor%8))?prefetched[cursor%8]:solveStatic(key,p);
            cache.putMissing(key,probe);valid=probe.valid;
        }
        visit(cached,valid);
    }
    return true;
}
} // namespace NorthlightGI
