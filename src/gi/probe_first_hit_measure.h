#pragma once
// Opt-in timing of the static first-hit search. x64 only: the x86 solver is compiled without it.
#if defined(_M_X64)||defined(__x86_64__)
#define NORTHLIGHT_PROBE_MEASURE 1
#include <atomic>
#include <chrono>
#include <cstdint>

namespace NorthlightGI {
inline uint64_t probeMeasureNs(){
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// One probe solve. `traced` stays false when a cache answered it; `rays` counts only probes that take the first-hit preflight.
struct ProbeFirstHitSample {
    bool timed=false,traced=false;
    uint32_t rays=0;
    uint64_t hitNs=0;
};
inline thread_local ProbeFirstHitSample* probeFirstHitSample=nullptr;

struct ProbeFirstHitScope {
    ProbeFirstHitSample* previous;
    explicit ProbeFirstHitScope(ProbeFirstHitSample& s):previous(probeFirstHitSample){probeFirstHitSample=&s;}
    ~ProbeFirstHitScope(){probeFirstHitSample=previous;}
};

struct ProbeFirstHitTimer {
    ProbeFirstHitSample* sample;
    uint64_t start=0;
    explicit ProbeFirstHitTimer(unsigned rays):sample(probeFirstHitSample){
        if(!sample)return;
        sample->rays+=rays;
        if(sample->timed)start=probeMeasureNs();
    }
    ~ProbeFirstHitTimer(){if(start)sample->hitNs+=probeMeasureNs()-start;}
};

// Totals of one static pass, added to by the solve pool. Index 1 holds the timed groups, 0 the uninstrumented control.
struct ProbeFirstHitTotals {
    std::atomic<bool> timing{true};
    std::atomic<uint64_t> probes[2]{},solveNs[2]{};
    std::atomic<uint64_t> eligibleRays{0},hitNs{0};
    void add(const ProbeFirstHitSample& s,uint64_t ns){
        if(!s.traced)return;
        ++probes[s.timed];solveNs[s.timed]+=ns;
        eligibleRays+=s.rays;hitNs+=s.hitNs;
    }
};
}
#endif
