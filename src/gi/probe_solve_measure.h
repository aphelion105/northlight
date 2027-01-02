#pragma once
// Opt-in timing of static probe solves (CPU and GPU). x64 only: the x86 solver is compiled without it.
#if defined(_M_X64)||defined(__x86_64__)
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace NorthlightGI {
#ifndef NORTHLIGHT_PROBE_MEASURE
#define NORTHLIGHT_PROBE_MEASURE 1
inline uint64_t probeMeasureNs(){
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

// One CPU probe solve. `traced` stays false when a cache or GPU batch answered it.
struct ProbeSolveSample {
    bool timed=false,traced=false;
};
inline thread_local ProbeSolveSample* probeSolveSample=nullptr;

struct ProbeSolveScope {
    ProbeSolveSample* previous;
    explicit ProbeSolveScope(ProbeSolveSample& s):previous(probeSolveSample){probeSolveSample=&s;}
    ~ProbeSolveScope(){probeSolveSample=previous;}
};

// Only the worker changes these ranges, between groups. The pool reads them
// while solving. Atlas slots are unique within one probe window.
struct ProbeBatchMeasure {
    std::vector<unsigned> hitCursor; // one-based cursor of a hit skipped when collecting GPU misses
    unsigned begin=0,end=0;
    bool initial=false,tail=false;
    std::atomic<uint64_t> initialCpu{0},tailCpu{0},lostHits{0},lostHitNs{0};
    void trace(std::size_t slot,uint64_t ns){
        if(initial)++initialCpu;
        else if(tail)++tailCpu;
        else if(slot<hitCursor.size()&&hitCursor[slot]>begin&&hitCursor[slot]<=end){
            ++lostHits;
            lostHitNs+=ns;
        }
    }
};

// Totals of one static pass. Index 1 holds timed CPU solves, 0 the uninstrumented CPU control.
// GPU counts and elapsed batch time are kept distinct from CPU solve timing.
struct ProbeSolveTotals {
    std::atomic<bool> timing{true};
    bool detailed=false;
    ProbeBatchMeasure batch;
    std::atomic<uint64_t> probes[2]{},solveNs[2]{};
    std::atomic<uint64_t> gpuProbes{0},gpuBatches{0},gpuNs{0};
    std::atomic<uint64_t> gpuVisNs{0},gpuReclaimNs{0},gpuSubmitWaitNs{0},gpuWaitNs{0},gpuDecodeNs{0};
    void addCpu(const ProbeSolveSample& s,uint64_t ns){
        if(!s.traced)return;
        ++probes[s.timed];solveNs[s.timed]+=ns;
    }
    void addGpuProbe(uint64_t count=1){
        gpuProbes+=count;
    }
    void addGpuVis(uint64_t ns){
        gpuVisNs+=ns;
    }
    void addGpuTiming(uint64_t submitWaitNs,uint64_t waitNs,uint64_t decodeNs){
        gpuSubmitWaitNs+=submitWaitNs;
        gpuWaitNs+=waitNs;
        gpuDecodeNs+=decodeNs;
    }
    void addGpuBatch(uint64_t elapsedNs){
        ++gpuBatches;gpuNs+=elapsedNs;
    }
    void addGpuBatchOnce(uint64_t batchId,uint64_t elapsedNs){
        if(!batchId)return;
        uint64_t prev=lastGpuBatch_.load(std::memory_order_relaxed);
        while(prev!=batchId){
            if(lastGpuBatch_.compare_exchange_weak(prev,batchId,std::memory_order_relaxed)){
                ++gpuBatches;gpuNs+=elapsedNs;
                return;
            }
        }
    }
    uint64_t traced()const{
        return probes[0].load(std::memory_order_relaxed)+
               probes[1].load(std::memory_order_relaxed)+
               gpuProbes.load(std::memory_order_relaxed);
    }
private:
    std::atomic<uint64_t> lastGpuBatch_{0};
};
}
#endif
