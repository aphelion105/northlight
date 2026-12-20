#pragma once
#include "native_particle_quads.h"
#include "cpu_simd.h"

#if defined(__i386__) || defined(_M_IX86)
// 12340, CParticleEmitter2::InternalUpdate. Keep the original substeps,
// allocation, emission, seeds and live list order. Only fuse aging and
// motion for independent sprites with an empty DestroyParticle callback.
namespace NorthlightParticleStep {
using namespace NorthlightParticleQuads;
using Step=void(__thiscall*)(Ptr,float,int);
using Sync=void(__thiscall*)(Ptr);
using Emit=void(__thiscall*)(Ptr,float,Ptr);
inline constexpr unsigned Original=0x97dd20;
template<class T> inline void set(Ptr p,unsigned offset,T value){
    std::memcpy(p+offset,&value,sizeof value);
}

inline bool eligible(Ptr e,float dt){
    // Models, children and radial termination have additional side effects.
    if(!(dt>0)||u(e,0x98)||u(e,0x6c)||(u(e,0x134)&0x1000))return false;
    const auto table=get<Ptr>(e,0);
    return u(table,12)==0x632050&&u(table,0)==0x97edf0&&compatible();
}
inline float flush(float x){
    // Native FlushDenormals keeps both signed zeros and the threshold.
    const auto bits=get<unsigned>(&x,0)&0x7fffffffu;
    return bits&&bits<0x322bcc77u?0.f:x;
}

struct Motion {
    double dt,gravity,drop,drag,life,variation;
    bool follow;
    explicit Motion(Ptr e,double t):dt(t),gravity(f(e,0xb4)*t),drop(gravity*t*0.5),
        drag(f(e,0x168)*t),life(f(e,0xa4)),variation(f(e,0xa8)),follow(u(e,0x134)&0x80000){
        if(drag>1.)drag=1.;
    }
    // The pair of horizontal axes has no gravity. Use packed doubles for
    // both, with float spills at the same points as the client.
    static inline __m128d xy(Ptr p){
        return _mm_cvtps_pd(_mm_castsi128_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(p))));
    }
    static inline __m128 flushLanes(__m128 v){
        const auto bits=_mm_castps_si128(v);
        const auto magnitude=_mm_and_si128(bits,_mm_set1_epi32(0x7fffffff));
        const auto tiny=_mm_and_si128(_mm_cmpgt_epi32(magnitude,_mm_setzero_si128()),
                                      _mm_cmplt_epi32(magnitude,_mm_set1_epi32(0x322bcc77)));
        return _mm_castsi128_ps(_mm_andnot_si128(tiny,bits));
    }
    static inline __m128 flushXY(__m128d v){return flushLanes(_mm_cvtpd_ps(v));}
    // The client compares the unrounded age after storing its float copy.
    inline bool alive(Ptr p,float& stored)const{
        const double age=f(p,0)+dt;
        const double end=variation?get<short>(p,28)*variation*0x1.0002p-15+life:life;
        stored=float(age);
        set(p,0,stored);
        return !(age>=(end>0.001f?end:0.001f));
    }
#ifdef NORTHLIGHT_X86_VARIANTS
    // One 32-byte record is [age,x,y,z] and [vx,vy,vz,ID]. Never
    // convert the ID into floating point. Expiration changes age alone.
    __attribute__((target("avx"),always_inline))
    inline bool advanceAvx(Ptr e,Ptr p)const{
        const auto ageXYZ=_mm_loadu_ps(reinterpret_cast<const float*>(p));
        const auto raw=_mm_loadu_ps(reinterpret_cast<const float*>(p+16));
        const auto v=_mm_blend_ps(_mm_castsi128_ps(_mm_slli_si128(_mm_castps_si128(raw),4)),_mm_set1_ps(1.f),1);
        auto velocity=_mm256_cvtps_pd(v);
        const auto pos=_mm256_sub_pd(_mm256_cvtps_pd(ageXYZ),_mm256_setr_pd(0.,0.,0.,drop));
        const auto moved=_mm256_add_pd(_mm256_mul_pd(velocity,_mm256_set1_pd(dt)),pos);
        const double age=_mm_cvtsd_f64(_mm256_castpd256_pd128(moved));
        // Even a zero acceleration cutoff can affect a delayed particle.
        if(age<0.)return advance(e,p);
        const double end=variation?get<short>(p,28)*variation*0x1.0002p-15+life:life;
        if(age>=(end>0.001f?end:0.001f)){
            set(p,0,float(age));
            return false;
        }
        _mm_storeu_ps(reinterpret_cast<float*>(p),_mm256_cvtpd_ps(moved));
        const auto falling=_mm256_sub_pd(velocity,_mm256_setr_pd(0.,0.,0.,gravity));
        if(drag!=0.){
            velocity=_mm256_cvtps_pd(_mm256_cvtpd_ps(falling));
            velocity=_mm256_sub_pd(velocity,_mm256_mul_pd(velocity,_mm256_set1_pd(drag)));
        }else velocity=falling;
        const auto result=flushLanes(_mm256_cvtpd_ps(velocity));
        const auto shifted=_mm_castsi128_ps(_mm_srli_si128(_mm_castps_si128(result),4));
        _mm_storeu_ps(reinterpret_cast<float*>(p+16),_mm_blend_ps(shifted,raw,8));
        return true;
    }
#endif
    inline bool advance(Ptr e,Ptr p)const{
        float stored;
        if(!alive(p,stored))return false;
        const auto step=_mm_set1_pd(dt);
        auto velocity=xy(p+16),position=xy(p+4);
        float vz=get<float>(p,24),z=get<float>(p,12);
        if(f(e,0x178)>stored){
            velocity=_mm_cvtps_pd(flushXY(_mm_add_pd(_mm_mul_pd(xy(e+0x16c),step),velocity)));
            vz=flush(float(f(e,0x174)*dt+vz));
        }
        if(follow&&dt+dt<stored){
            position=_mm_cvtps_pd(_mm_cvtpd_ps(_mm_add_pd(xy(e+0x200),position)));
            z=float(f(e,0x208)+z);
        }
        const auto moved=_mm_add_pd(_mm_mul_pd(velocity,step),position);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(p+4),_mm_castps_si128(_mm_cvtpd_ps(moved)));
        set(p,12,float(vz*dt+(z-drop)));
        vz=float(vz-gravity);
        if(drag!=0.){
            velocity=_mm_sub_pd(velocity,_mm_mul_pd(velocity,_mm_set1_pd(drag)));
            vz=float(vz-drag*vz);
        }
        _mm_storel_epi64(reinterpret_cast<__m128i*>(p+16),_mm_castps_si128(flushXY(velocity)));
        set(p,24,flush(vz));
        return true;
    }
};

struct Cursor {
    Ptr particles,ids,freeIds;
    unsigned count,available;
    explicit Cursor(Ptr e):particles(get<Ptr>(e,0x34)),ids(get<Ptr>(e,0x54)),freeIds(get<Ptr>(e,0x64)),
        count(u(e,0x50)),available(u(e,0x60)){}
    void retire(unsigned i,unsigned id){
        // SyncAllocation reserves a slot for each particle. Visit the swapped ID next.
        set(freeIds,4*available++,id);
        --count;
        set(ids,4*i,u(ids,4*count));
    }
};
#ifdef NORTHLIGHT_X86_VARIANTS
inline bool wideMotion(Ptr e){
    // Short lists have little work to amortize a separate AVX call. Check
    // both signed zeros as bits before changing the caller's DAZ/FTZ mode.
    return u(e,0x50)>=24&&!(u(e,0x134)&0x80000)&&!(u(e,0x178)&0x7fffffffu);
}
__attribute__((target("avx"),noinline))
inline void advanceAvxList(Ptr e,float dt){
    const Motion motion(e,dt);
    Cursor list(e);
    for(unsigned i=0;i<list.count;){
        const unsigned id=u(list.ids,4*i);
        if(motion.advanceAvx(e,list.particles+32*id))++i;
        else list.retire(i,id);
    }
    set(e,0x50,list.count);set(e,0x60,list.available);
}
#endif
__attribute__((always_inline)) inline void advanceSse2List(Ptr e,float dt){
    const Motion motion(e,dt);
    Cursor list(e);
    for(unsigned i=0;i<list.count;){
        const unsigned id=u(list.ids,4*i);
        if(motion.advance(e,list.particles+32*id))++i;
        else list.retire(i,id);
    }
    set(e,0x50,list.count);set(e,0x60,list.available);
}
#ifdef NORTHLIGHT_X86_VARIANTS
// Preserve the pairwise algorithm for complex motion. Compiling it with
// VEX-encoded operations avoids mixing legacy SSE into long AVX workloads.
__attribute__((target("avx"),noinline))
inline void advanceVexList(Ptr e,float dt){
    advanceSse2List(e,dt);
}
#endif
inline void advanceList(Ptr e,float dt){
    const auto mode=_mm_getcsr();
    if(mode&0x8040)_mm_setcsr(mode&~0x8040u);
#ifdef NORTHLIGHT_X86_VARIANTS
    if(NorthlightSimd::use(NorthlightSimd::Level::Avx)){
        if(wideMotion(e))advanceAvxList(e,dt);
        else advanceVexList(e,dt);
    }else
#endif
    {advanceSse2List(e,dt);}
    if(mode&0x8040)_mm_setcsr(mode);
}

// In audit mode re-run the native live loop on an independent copy after
// emission. Suppress only the already executed Sync and EmitNewParticles.
// No random state is drawn twice. Alternate timing order between pairs.
struct Snapshot {
    static constexpr unsigned Limit=4096;
    alignas(16) unsigned char emitter[0x210],particles[Limit*32],live[Limit*4],freeIds[Limit*4];
    void copy(Ptr e){
        std::memcpy(emitter,e,sizeof emitter);
        set(emitter,0x134,u(e,0x134)&~2u);
        set(emitter,0x34,particles);set(emitter,0x54,live);set(emitter,0x64,freeIds);
        std::memcpy(particles,get<Ptr>(e,0x34),32*u(e,0x30));
        std::memcpy(live,get<Ptr>(e,0x54),4*u(e,0x50));
        if(u(e,0x60))std::memcpy(freeIds,get<Ptr>(e,0x64),4*u(e,0x60));
    }
    bool matches(Ptr e){
        return u(e,0x50)==u(emitter,0x50)&&u(e,0x60)==u(emitter,0x60)&&
            !std::memcmp(particles,get<Ptr>(e,0x34),32*u(e,0x30))&&
            !std::memcmp(live,get<Ptr>(e,0x54),4*u(e,0x50))&&
            !std::memcmp(freeIds,get<Ptr>(e,0x64),4*u(e,0x60));
    }
};
inline void auditList(Ptr e,float dt){
    static std::atomic_flag busy=ATOMIC_FLAG_INIT;
    static Snapshot copy;
    static unsigned long long pairs=0,particles=0,bad=0,expired=0,fastTicks=0,oldTicks=0;
    const auto count=u(e,0x50);
    if(u(e,0x30)>Snapshot::Limit||count+u(e,0x60)>Snapshot::Limit||busy.test_and_set(std::memory_order_acquire))
        return advanceList(e,dt);
#ifdef NORTHLIGHT_X86_VARIANTS
    // Audit only. Give both kernels identical hot input at the same address.
    // Exclude the copy and alternate the order to avoid favoring the second.
    static unsigned long long eligibleLists=0,probes=0,items=0,sseTicks=0,avxTicks=0;
    if(wideMotion(e)&&NorthlightSimd::use(NorthlightSimd::Level::Avx)&&!(eligibleLists++%31)){
        const auto mode=_mm_getcsr();
        if(mode&0x8040)_mm_setcsr(mode&~0x8040u);
        for(unsigned pass=0;pass<2;++pass){
            copy.copy(e);
            const bool avx=(probes+pass)&1;
            const auto start=ticks();
            if(avx)advanceAvxList(copy.emitter,dt);else advanceSse2List(copy.emitter,dt);
            (avx?avxTicks:sseTicks)+=ticks()-start;
        }
        if(mode&0x8040)_mm_setcsr(mode);
        ++probes;items+=count;
        if(report&&probes%4096==0){
            LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);
            char line[192];
            std::snprintf(line,sizeof line,"PARTICLE_SIMD probes=%llu particles=%llu sse2Ns=%.3f avxNs=%.3f",
                          probes,items,sseTicks*1.e9/hz.QuadPart/items,avxTicks*1.e9/hz.QuadPart/items);
            report(line);
        }
    }
#endif
    copy.copy(e);
    const auto native=[&]{reinterpret_cast<Step>(Original)(copy.emitter,dt,1);};
    const auto candidate=[&]{advanceList(e,dt);};
    const bool first=(pairs++&1)!=0;
    const auto a=ticks();
    if(first)candidate();else native();
    const auto b=ticks();
    if(first)native();else candidate();
    const auto c=ticks();
    fastTicks+=first?b-a:c-b;oldTicks+=first?c-b:b-a;
    const bool mismatch=!copy.matches(e);
    if(mismatch){
        ++bad;
        set(e,0x50,u(copy.emitter,0x50));set(e,0x60,u(copy.emitter,0x60));
        std::memcpy(get<Ptr>(e,0x34),copy.particles,32*u(e,0x30));
        std::memcpy(get<Ptr>(e,0x54),copy.live,4*u(e,0x50));
        std::memcpy(get<Ptr>(e,0x64),copy.freeIds,4*u(e,0x60));
    }
    expired+=count-u(e,0x50);particles+=count;
    if(report&&(pairs%250000==0||pairs==1||(mismatch&&bad==1))){
        LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);
        char line[256];
        std::snprintf(line,sizeof line,"PARTICLE_STEP pairs=%llu particles=%llu expired=%llu mismatches=%llu nativeNs=%.3f fastNs=%.3f",
            pairs,particles,expired,bad,oldTicks*1.e9/hz.QuadPart/particles,fastTicks*1.e9/hz.QuadPart/particles);
        report(line);
    }
    busy.clear(std::memory_order_release);
}
} // namespace NorthlightParticleStep
#include "particle_motion_groups.h"
namespace NorthlightParticleStep {
template<bool Audit>
__attribute__((force_align_arg_pointer)) inline void __fastcall dispatch(Ptr e,unsigned,float dt,int child){
    namespace Groups=NorthlightEmitterMotion;
    if constexpr(!Audit)Groups::beforeStep(e);
    if(!eligible(e,dt)||u(e,0x60)>u(e,0x5c)||u(e,0x50)>u(e,0x5c)-u(e,0x60))
        return reinterpret_cast<Step>(Original)(e,dt,child);
    // Sync and Emit mutate emitter state and must execute exactly once.
    const auto flags=u(e,0x134);
    if((flags&2)&&(flags&0x41))get<Sync>(get<Ptr>(e,0),0)(e);
    if(!child)reinterpret_cast<Emit>(0x97d8c0)(e,dt,e+0x184);
    // Sync reserves at least the new pool size. Emission only transfers IDs.
    if(!u(e,0x50))return;
    if constexpr(Audit)auditList(e,dt);
    else{
        // Only the single-step branch can defer. Keep burst substeps and
        // parent velocity updates in their original order.
        if(Groups::pending&&!child&&!(flags&0x800)&&
           reinterpret_cast<unsigned>(__builtin_return_address(0))==0x97acfd&&
           Groups::pending->enqueue(e,dt))return;
        advanceList(e,dt);
    }
}

inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={}){
    using namespace NorthlightBlpMipGuard;
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    const auto* mode=std::getenv("NORTHLIGHT_PARTICLE_STEP");
    if(mode&&!std::strcmp(mode,"0"))return "disabled";
    const auto callback=reinterpret_cast<unsigned>(mode&&!std::strcmp(mode,"audit")?&dispatch<true>:&dispatch<false>);
    struct Proof {unsigned address,size;const char* sha;};
    constexpr Proof proof[]={
        {0x97dd20,0x267,"c5931530a8061e034d3d11e5dda14e02a6ba0d2dbbaf302d226d0a0a48ab95b4"},
        {0x97db80,0x1a0,"102b087483b26160f8d5a165f8193cc7b583715a0e873ff672b8b4fe694c878f"},
        {0x979bb0,0x1a9,"610fc201cf9d0842615a0f3eb29e65b4cec7af4440c5ccc43e2c6cb0e4f72b45"},
        {0x978b70,0x68,"59201d8d392bd465f51b82206cbfd184bae93e3717e0fe96bcbd0378fa7eb362"},
        {0x480fd0,0x60,"6f8514ffc7473bf881c24b3dfd7c7d79c7cf3159c7e8e8f5e197c8b919754224"},
        {0x97d7b0,0x6e,"cfb9a7c789a425b384c25d971067b0ec42f9b56572c439fe055be1a2c32765c6"},
        {0x632050,0x3,"e598d0c3ba86d917b177d7adde0556aa99bc355543c57aee0a3e50b684dd7e99"},
        {0x97d8c0,0x2c0,"4f862b26587942ba9dd0d03aeac4ab6b9bca40ab44d9af705dc754a56e4eb337"},
        {0x97edf0,0xd0,"b9c139e1295604df6eece28124e7ef4eaca5bc134ff1dafc2bc9e4910865df57"},
        {0x97e480,0x100,"09fdd9c10ac319d8b965fd4b803fcbf7b26610d4c5849c7aa5ea968022a9fe35"}
    };
    unsigned char bytes[0x2c0];
    for(const auto& item:proof)
        if(!read(item.address,bytes,item.size)||!digest(bytes,item.size,item.sha))return "particle-step-layout-mismatch";
    if(*reinterpret_cast<float*>(0x9e1134)!=0.001f||*reinterpret_cast<float*>(0x9ea0b4)!=0x1.0002p-15f||
        *reinterpret_cast<float*>(0x9e2ec4)!=0.5f||*reinterpret_cast<float*>(0xa9806c)!=1.e-8f)return "particle-step-constant-mismatch";
    constexpr unsigned entry=0x97acb0,sites[]={0x97acf8,0x97add0,0x97ade5};
    unsigned char code[0x142];
    if(!read(entry,code,sizeof code))return "unsupported-client";
    const auto redirect=[&](Ptr p,unsigned destination){
        for(const auto site:sites)set(p,site+1-entry,destination-(site+5));
    };
    bool active=true;
    for(const auto site:sites)active&=u(code,site+1-entry)+site+5==callback;
    if(active)redirect(code,Original);
    if(!digest(code,sizeof code,"14ca4d1b1551db2acdb6859ef492f3df8fe71a860e9a1f7826b82738496f3dbb"))return "particle-step-caller-mismatch";
    if(active)return "already-active";
    HMODULE owner=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(callback),&owner))return "module-pin-failed";
    PausedThreads threads;
    if(const auto* error=threads.pause(entry,sizeof code))return error;
    auto* target=reinterpret_cast<Ptr>(entry);
    if(std::memcmp(target,code,sizeof code))return "particle-step-changed-concurrently";
    DWORD old=0,ignored=0;
    if(!ops.protect(target,sizeof code,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    redirect(target,callback);
    if(ops.flush(GetCurrentProcess(),target,sizeof code)&&ops.protect(target,sizeof code,old,&ignored))return "active";
    redirect(target,Original);
    const bool flushed=ops.flush(GetCurrentProcess(),target,sizeof code)!=FALSE;
    return !ops.protect(target,sizeof code,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"particle-step-publication-failed";
}
} // namespace NorthlightParticleStep
#endif
