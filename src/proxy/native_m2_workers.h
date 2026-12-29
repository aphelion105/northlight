#pragma once
#include "blp_mip_guard.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <emmintrin.h>

#if defined(__i386__) || defined(_M_IX86)
// Build 12340. Use only the client's MT interval. A task owns a whole
// attachment tree. The active list, the view and scene time stay immutable
// until all workers return. No Gx calls, light setup or AnimateST on workers.
namespace NorthlightM2Workers {
using Ptr=unsigned char*;
using Animate=void(__thiscall*)(Ptr,Ptr,const float*,const float*,float,float);
using Begin=void(__thiscall*)(Ptr,void(__cdecl*)(Ptr),Ptr);
using Wait=void(__thiscall*)(Ptr);
inline constexpr unsigned Limit=8192,Minimum=128,MaxLanes=8;
inline void (*report)(const char*)=nullptr;
inline unsigned lanes=0;
inline bool audit=false;
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;

template<class T> inline T field(Ptr p,unsigned offset){
    T v;std::memcpy(&v,p+offset,sizeof v);return v;
}
inline Ptr next(Ptr model){return field<Ptr>(model,0x44);}
inline bool root(Ptr model){return !field<Ptr>(model,0x48);}
inline LONGLONG ticks(){LARGE_INTEGER t;QueryPerformanceCounter(&t);return t.QuadPart;}
inline double millis(LONGLONG t){LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);return 1000.*t/hz.QuadPart;}

// Pool threads can be reused by unrelated libraries. Match the client CPU
// environment during a job, then restore both control and exception state.
struct Precision {
    unsigned mxcsr=_mm_getcsr();
    unsigned short cw;
    Precision(){__asm__ volatile("fnstcw %0":"=m"(cw));}
};
struct ScopedPrecision {
    unsigned mxcsr=_mm_getcsr();
    unsigned char env[28];
    explicit ScopedPrecision(const Precision& fp){
        __asm__ volatile("fnstenv %0; fnclex; fldcw %1":"=m"(env):"m"(fp.cw):"memory");
        _mm_setcsr(fp.mxcsr);
    }
    ~ScopedPrecision(){
        _mm_setcsr(mxcsr);
        __asm__ volatile("fldenv %0"::"m"(env):"memory");
    }
};

inline void animate(Ptr model,Ptr view){
    const float white[]={1,1,1},black[]={0,0,0};
    const auto address=(field<unsigned>(model,0x10)&0x1000)?0x82e140:0x82f0f0;
    reinterpret_cast<Animate>(address)(model,view,white,black,1.f,1.f);
}

// Fallback is the original even/odd split, including its event pair.
inline void original(Ptr cache,Ptr scene){
    reinterpret_cast<Begin>(0x81bfa0)(cache,reinterpret_cast<void(__cdecl*)(Ptr)>(0x81ce70),scene);
    for(auto m=field<Ptr>(scene,0x28);m;){
        if(root(m))animate(m,scene+0x84);
        m=next(m);
        if(m)m=next(m);
    }
    reinterpret_cast<Wait>(0x81bfd0)(cache);
}

struct Queue {
    alignas(64) std::atomic<unsigned> cursor{0};
    alignas(64) Ptr models[Limit];
    unsigned count=0;
    Ptr view=nullptr,context=nullptr;
    Precision fp;
    bool collect(Ptr scene){
        count=0;
        for(auto m=field<Ptr>(scene,0x28);m;m=next(m)){
            // Each worker animates the whole tree, including its attachments.
            if(field<Ptr>(m,0x28)!=scene)return false;
            if(!root(m))continue;
            if(count==Limit)return false;
            models[count++]=m;
        }
        view=scene+0x84;
        cursor.store(0,std::memory_order_relaxed);
        return count>=Minimum;
    }
    unsigned drain(){
        unsigned done=0;
        // A single geared character can cost more than dozens of props.
        // Keep claims small enough to balance the end of the queue.
        for(;;){
            const auto first=cursor.fetch_add(2,std::memory_order_relaxed);
            if(first>=count)return done;
            animate(models[first],view);++done;
            if(first+1<count){animate(models[first+1],view);++done;}
        }
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* arg,PTP_WORK){
        auto& q=*static_cast<Queue*>(arg);
        ScopedPrecision precision(q.fp);
        const auto select=reinterpret_cast<void(__cdecl*)(Ptr)>(0x47cbf0);
        const auto previous=reinterpret_cast<Ptr(__cdecl*)()>(0x47cc10)();
        select(q.context);
        q.drain();
        select(previous);
    }
    bool run(Ptr cache,unsigned width,unsigned& caller){
        if(width<2)return false;
        context=field<Ptr>(cache,0x1010);
        fp=Precision();
        auto work=CreateThreadpoolWork(worker,this,nullptr);
        if(!work)return false;
        for(unsigned n=1;n<width;++n)SubmitThreadpoolWork(work);
        caller=drain();
        // All unclaimed tasks are already gone. Cancel callbacks that have
        // not started, join every running one before touching scene state.
        WaitForThreadpoolWorkCallbacks(work,TRUE);
        CloseThreadpoolWork(work);
        return true;
    }
};
inline Queue queue;

struct Sample {
    unsigned frames=0,roots=0,caller=0,stale=0;
    LONGLONG elapsed=0;
};
inline Sample samples[2];

// Alternate the two implementations in audit mode only. Never animate a
// live tree twice. Inspect the native postcondition after the join.
__attribute__((force_align_arg_pointer)) inline void __fastcall dispatch(Ptr cache,unsigned,Ptr scene){
    if(busy.test_and_set(std::memory_order_acquire))return original(cache,scene);
    const auto start=audit?ticks():0;
    if(!queue.collect(scene)){
        busy.clear(std::memory_order_release);
        return original(cache,scene);
    }
    unsigned caller=0;
    const bool run=!audit||samples[0].frames>samples[1].frames;
    const bool parallel=run&&queue.run(cache,lanes,caller);
    if(!parallel)original(cache,scene);
    if(audit){
        auto& s=samples[parallel];
        s.elapsed+=ticks()-start;++s.frames;s.roots+=queue.count;s.caller+=caller;
        for(unsigned i=0;i<queue.count;++i){
            auto m=queue.models[i];
            if((field<unsigned>(m,0x10)&1)&&field<unsigned>(m,0x3c)!=field<unsigned>(scene,0x14))++s.stale;
        }
        if(report&&(s.frames==1||s.frames%100==0)){
            char line[256];
            std::snprintf(line,sizeof line,"M2 animation parallel=%u frames=%u roots=%u caller=%u stale=%u meanMs=%.4f cw=%x mxcsr=%x",
                unsigned(parallel),s.frames,s.roots,s.caller,s.stale,millis(s.elapsed)/s.frames,unsigned(queue.fp.cw),queue.fp.mxcsr);
            report(line);
        }
    }
    busy.clear(std::memory_order_release);
}

// A verified optional continuation owns the root AnimateST loop too.
// Keep the original jump target for every other installation.
using Finish=void(*)(Ptr);
inline Finish finish=nullptr;
__attribute__((force_align_arg_pointer)) inline void __fastcall withFinish(Ptr cache,unsigned,Ptr scene){
    dispatch(cache,0,scene);
    finish(scene);
}
inline unsigned availableLanes(){
    DWORD_PTR process=0,system=0;
    if(!GetProcessAffinityMask(GetCurrentProcess(),&process,&system))return 0;
    unsigned cores=0;
    for(;process;process&=process-1)++cores;
    // Leave room for D3D replay, the driver and other game threads.
    return cores>MaxLanes*2?MaxLanes:(cores+1)/2;
}

inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={}){
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    const auto* mode=std::getenv("NORTHLIGHT_M2_PARALLEL");
    if(mode&&!std::strcmp(mode,"0"))return "disabled";
    const auto width=availableLanes();
    if(width<3)return "limited-affinity";
    struct Proof {unsigned address,size;const char* sha;};
    constexpr Proof proof[]={
        {0x81bfa0,0xbb,"897656ce543246fdb9295a1f79d14e76045b7593580027785a09769ea9d9a32d"},
        {0x81ce70,0xa4,"e17f53c967abd99b718c54bd804687c61cb9e30b1f6bf435f066a75f3e20d456"},
        {0x82e140,0x5e0,"73faef6306c9aaa8ecf614251859eff849bc4e99ea834bb0fe71dc81c7a04190"},
        {0x82f0f0,0x187b,"9013a2e63530159b308e4516968185161f8897b675f373c52bcc4576e0bea28c"},
        {0x47cbf0,0x2f,"ecad060a943096b7d43af4d695d2b6a04ea641080ffd0105e1c0a97ebdbb9489"}
    };
    unsigned char bytes[0x187b];
    for(const auto& item:proof)
        if(!read(item.address,bytes,item.size)||!digest(bytes,item.size,item.sha))return "animation-layout-mismatch";

    // Enter only after the native m_flags & 4 branch. Pop its two x87
    // constants, pass the scene on the stack (ECX holds the cache), and
    // resume at AnimateST or at the lighting loop after a verified continuation.
    constexpr unsigned entry=0x821ac0,off=0x11,resume=0x821bee;
    unsigned char code[0x135];
    if(!read(entry,code,sizeof code))return "unsupported-client";
    unsigned char jump[]={0xdd,0xd8,0xdd,0xd8,0x56,0xe8,0,0,0,0,0xe9,0,0,0,0};
    const unsigned call=reinterpret_cast<unsigned>(finish?&withFinish:&dispatch)-(entry+off+10);
    const unsigned skip=(finish?0x821c09u:resume)-(entry+off+sizeof jump);
    std::memcpy(jump+6,&call,4);std::memcpy(jump+11,&skip,4);
    static unsigned char saved[sizeof jump];
    const bool active=!std::memcmp(code+off,jump,sizeof jump);
    if(active)std::memcpy(code+off,saved,sizeof saved);
    if(!digest(code,sizeof code,"64a82918f1e3354b2f4fc4a558a689f80026ea2848a0a994155e57c478f882de"))return "animation-caller-mismatch";
    if(active)return "already-active";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&queue),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(entry,sizeof code))return error;
    auto* target=reinterpret_cast<Ptr>(entry);
    if(std::memcmp(target,code,sizeof code))return "animation-changed-concurrently";
    DWORD old=0,ignored=0;
    if(!ops.protect(target,sizeof code,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    lanes=width;audit=mode&&!std::strcmp(mode,"audit");
    std::memcpy(saved,code+off,sizeof saved);
    std::memcpy(target+off,jump,sizeof jump);
    if(ops.flush(GetCurrentProcess(),target,sizeof code)&&ops.protect(target,sizeof code,old,&ignored))return "active";
    std::memcpy(target+off,saved,sizeof saved);
    const bool flushed=ops.flush(GetCurrentProcess(),target,sizeof code)!=FALSE;
    lanes=0;
    return !ops.protect(target,sizeof code,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"animation-publication-failed";
}
} // namespace NorthlightM2Workers
#endif
