#pragma once
#include "job_system.h"
#include "windows_worker_policy.h"
#include <cstddef>
#if (defined(NORTHLIGHT_WINDOWS_CPU) || defined(NORTHLIGHT_WINDOWS_GI_WORKERS)) && (defined(__SSE2__) || defined(_M_X64))
#include <xmmintrin.h>
#endif

namespace NorthlightJobs {
struct RangeResult {
    std::size_t onWorkers=0;
    bool parallel=false;
};

// Callers supply frozen inputs, disjoint outputs and a deterministic body.
// Each range is joined before returning. Only failed ranges are retried on
// the caller, so a partially written range must be safe to repeat.
template<class Work> RangeResult parallelRanges(System& pool,std::size_t count,std::size_t grain,const Work& work){
    if(!count)return {};
    const std::size_t lanes=std::min<std::size_t>(pool.workers()+1,count/std::max<std::size_t>(1,grain));
    if(lanes<2){work(0,count);return {};}
    struct Range {
        const Work* work;
        std::size_t first,end;
        std::thread::id thread;
        bool completed;
        void operator()(){
            thread=std::this_thread::get_id();
            (*work)(first,end);
            completed=true;
        }
    };
    Range tasks[MaxWorkers+1];
    Counter done;
    // Keep contiguous outputs on the same core. The last lane also runs
    // through the pool so the waiting owner can assist other pending jobs.
    std::size_t first=0;
    for(std::size_t i=0;i<lanes;++i){
        const std::size_t end=first+count/lanes+(i<count%lanes);
        tasks[i]={&work,first,end,{},false};
        pool.kick(done,tasks[i]);
        first=end;
    }
    pool.wait(done);
    RangeResult result{0,true};
    const auto owner=std::this_thread::get_id();
    for(std::size_t i=0;i<lanes;++i){
        const auto& task=tasks[i];
        if(!task.completed)work(task.first,task.end);
        else if(task.thread!=owner)result.onWorkers+=task.end-task.first;
    }
    return result;
}

// The probe worker also uses these modes in offline solver tests on POSIX.
#if defined(NORTHLIGHT_WINDOWS_CPU) || defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
struct FloatMode {
    // x64 uses SSE for floating point. The 32-bit client also needs x87.
    // Keep both control words within the geometry plan's four-byte field.
    unsigned short x87=0,sse=0;
    static FloatMode current() noexcept{
        FloatMode mode;
#if defined(__i386__)
        asm volatile("fnstcw %0":"=m"(mode.x87));
#endif
#if defined(__SSE2__) || defined(_M_X64)
        mode.sse=static_cast<unsigned short>(_mm_getcsr()&0xffc0u);
#endif
        return mode;
    }
    bool exceptionsMasked()const{
#if defined(__i386__)
        if((x87&63u)!=63u)return false;
#endif
        return (sse&0x1f80u)==0x1f80u;
    }
    bool operator==(const FloatMode& m)const{return x87==m.x87&&sse==m.sse;}
    bool operator!=(const FloatMode& m)const{return !(*this==m);}
};

// Reused pool threads can have different rounding, precision and denormal
// modes. Apply the submitting thread's mode for each independent range and
// restore the worker's state even when a failed range needs a serial retry.
class ScopedFloatMode {
#if defined(__i386__)
    unsigned char environment[28];
#endif
#if defined(__SSE2__) || defined(_M_X64)
    unsigned saved=_mm_getcsr();
#endif
public:
    explicit ScopedFloatMode(const FloatMode& mode)noexcept{
#if defined(__i386__)
        asm volatile("fnstenv %0; fnclex; fldcw %1":"=m"(environment):"m"(mode.x87):"memory");
#endif
#if defined(__SSE2__) || defined(_M_X64)
        _mm_setcsr(mode.sse);
#endif
    }
    ScopedFloatMode(const ScopedFloatMode&)=delete;
    ScopedFloatMode& operator=(const ScopedFloatMode&)=delete;
    ~ScopedFloatMode(){
#if defined(__SSE2__) || defined(_M_X64)
        _mm_setcsr(saved);
#endif
#if defined(__i386__)
        asm volatile("fldenv %0"::"m"(environment):"memory");
#endif
    }
};
template<class Work> RangeResult parallelFloatRanges(System& pool,std::size_t count,std::size_t grain,const Work& work){
    const auto mode=FloatMode::current();
    return parallelRanges(pool,count,grain,[&](std::size_t first,std::size_t end){
        ScopedFloatMode restore(mode);
        work(first,end);
    });
}
#endif
}
