#pragma once
#include "blp_mip_guard.h"
#include "native_m2_workers.h"
#include "m2_light_mode.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <xmmintrin.h>

#if defined(__i386__) || defined(_M_IX86)
// Build 12340, producer thread. Only the ordered SetupLighting walk after
// AnimateST has a stable grid. No command-stream or GPU resources are touched.
namespace NorthlightCrowdLights {
using Ptr=unsigned char*;
using Query=void(__thiscall*)(void*,void*);
using Extra=void*(__thiscall*)(void*);
inline Extra extra=nullptr;
inline void (*report)(const char*)=nullptr;

template<class T> inline T field(const void* p,unsigned at){
    T v;std::memcpy(&v,static_cast<const unsigned char*>(p)+at,sizeof v);return v;
}
inline Ptr next(Ptr p){return field<Ptr>(p,0x68);}
inline void add(Ptr receiver,Ptr light){reinterpret_cast<Query>(0x834f60)(receiver,light);}
inline void original(Ptr scene,Ptr receiver){reinterpret_cast<Query>(0x81e400)(scene,receiver);}

// Radius is zero for this caller. The two cells straddle floor(c*0.05-0.5).
// Near a cell edge leave both floors to the original x87 code, regardless
// of the current x87 precision control.
inline bool firstCell(float c,unsigned& first){
    if(!(std::fabs(c)<=32768.f))return false;
    const float t=c*0.05f-0.5f;
    const float lo=std::floor(t);
    if(!(t-lo>0.001f&&t-lo<0.999f))return false;
    first=static_cast<unsigned>(static_cast<int>(lo))&63;
    return true;
}
struct alignas(16) Quad {
    float x[4],y[4],z[4];
    Ptr light[4];
};
struct Cell {
    unsigned id,begin,count;
    Ptr head;
};
struct Grid {
    static constexpr unsigned Quads=2048,Cells=64;
    Quad packed[Quads];
    Cell cells[Cells];
    unsigned used=0,size=0;
    Ptr scene=nullptr,grid=nullptr,expected=nullptr;
    unsigned stamp=0;
    bool attempted=false;
    void reset(){size=used=0;expected=nullptr;attempted=false;}
    void enter(Ptr owner,Ptr table,unsigned frame,Ptr model){
        if(owner!=scene||table!=grid||stamp!=frame||expected!=model)reset();
        scene=owner;grid=table;stamp=frame;
        // The loop pops the next root immediately before calling SetupLighting.
        // A model that has not finished animation can still move or relink lights.
        Ptr nextRoot=field<Ptr>(owner,0x28);
        expected=nextRoot&&field<unsigned>(nextRoot,0x3c)==frame?nextRoot:nullptr;
    }
    const Cell* find(unsigned id){
        const auto head=field<Ptr>(grid,id*4);
        if(!head)return nullptr;
        for(unsigned i=0;i<size;++i)if(cells[i].id==id)
            return cells[i].head==head?cells+i:nullptr;
        if(size==Cells)return nullptr;
        Cell cell{id,used,0,head};
        for(Ptr p=head;p;p=next(p)){
            const unsigned q=used+cell.count/4,lane=cell.count%4;
            if(q>=Quads||field<unsigned>(p,8)!=1||!field<unsigned>(p,96))return nullptr;
            auto& block=packed[q];
            block.x[lane]=field<float>(p,12);block.y[lane]=field<float>(p,16);block.z[lane]=field<float>(p,20);
            if(!(std::fabs(block.x[lane])<=65536.f&&std::fabs(block.y[lane])<=65536.f&&
                 std::fabs(block.z[lane])<=65536.f))return nullptr;
            block.light[lane]=p;
            ++cell.count;
        }
        used+=(cell.count+3)/4;
        cells[size]=cell;
        return &cells[size++];
    }
    bool matches(const Cell& cell)const{
        Ptr p=cell.head;
        for(unsigned i=0;i<cell.count;++i){
            const auto& b=packed[cell.begin+i/4];const auto j=i%4;
            if(!p||p!=b.light[j]||field<unsigned>(p,8)!=1||!field<unsigned>(p,96)||
               field<float>(p,12)!=b.x[j]||field<float>(p,16)!=b.y[j]||field<float>(p,20)!=b.z[j])return false;
            p=next(p);
        }
        return !p;
    }
};

struct Counters {
    unsigned frames=0,stamp=0,roots=0,other=0,hits=0,misses=0,invalid=0;
    unsigned long long considered=0,forwarded=0;
    void begin(unsigned frame){
        if(stamp==frame)return;
        stamp=frame;
        if(++frames<60)return;
        if(report){
            char s[320];
            std::snprintf(s,sizeof s,"CROWD_LIGHTS frames=%u roots=%u other=%u hits=%u misses=%u invalid=%u candidates=%llu forwarded=%llu",
                frames,roots,other,hits,misses,invalid,considered,forwarded);
            report(s);
        }
        *this={};stamp=frame;
    }
};
// Do not reserve a 128 KiB grid in TLS for every client and DXVK thread.
// The verified post-animation walk is serial. Leave other callers native.
inline Grid cache{};
inline Counters stats{};
inline std::atomic<DWORD> producer{0};
inline bool ownsGrid(){
    const DWORD id=GetCurrentThreadId();
    DWORD owner=producer.load(std::memory_order_relaxed);
    return owner==id||(!owner&&producer.compare_exchange_strong(owner,id,std::memory_order_relaxed));
}

namespace Workers=NorthlightM2Workers;
namespace Trial=NorthlightM2LightMode;
inline bool automatic=false;

inline bool locate(Grid& g,const float* pos,const Cell** cells){
    unsigned x,y;
    if(!firstCell(pos[0],x)||!firstCell(pos[1],y)||!(std::fabs(pos[2])<=65536.f))return false;
    const unsigned ids[]={x+64*y,x+64*((y+1)&63),((x+1)&63)+64*y,((x+1)&63)+64*((y+1)&63)};
    for(unsigned i=0;i<4;++i){
        cells[i]=nullptr;
        if(!field<Ptr>(g.grid,ids[i]*4))continue;
        if(!(cells[i]=g.find(ids[i])))return false;
    }
    return true;
}

inline __m128 distances(const Quad& q,__m128 x,__m128 y,__m128 z){
    const auto dx=_mm_sub_ps(_mm_load_ps(q.x),x),dy=_mm_sub_ps(_mm_load_ps(q.y),y),dz=_mm_sub_ps(_mm_load_ps(q.z),z);
    return _mm_add_ps(_mm_mul_ps(dx,dx),_mm_add_ps(_mm_mul_ps(dy,dy),_mm_mul_ps(dz,dz)));
}

// Input references only the producer's frozen grid. Opaque light addresses
// travel back as values. No worker follows a client pointer or calls AddLight.
struct alignas(64) Job {
    static constexpr unsigned Capacity=96;
    Ptr model;
    float pos[3];
    const Cell* cells[4];
    Ptr lights[Capacity];
    unsigned count;
    bool append(Ptr p){
        if(count==Capacity){count=0;return false;}
        lights[count++]=p;return true;
    }
    void filter(const Grid& g){
        count=0;
        const auto x=_mm_set1_ps(pos[0]),y=_mm_set1_ps(pos[1]),z=_mm_set1_ps(pos[2]);
        auto low=_mm_set1_ps(std::numeric_limits<float>::max()),second=low;
        // Two independent witnesses in each SIMD lane give an upper bound
        // on the eighth distance. Ignore partial quads for this proof.
        for(auto c:cells)if(c){
            for(unsigned i=0;i<c->count/4;++i){
                const auto d=distances(g.packed[c->begin+i],x,y,z);
                second=_mm_min_ps(second,_mm_max_ps(low,d));
                low=_mm_min_ps(low,d);
            }
        }
        auto both=_mm_max_ps(second,_mm_movehl_ps(second,second));
        const float worst=_mm_cvtss_f32(_mm_max_ss(both,_mm_shuffle_ps(both,both,0x55)));
        if(worst==std::numeric_limits<float>::max())return;
        // All eight witnesses survive. Preserve ties, x87 rounding margins,
        // and traversal order, including any displacements to the extra bank.
        const auto bound=_mm_set1_ps(worst*1.00001f+1.e-10f);
        for(auto c:cells)if(c){
            unsigned i=0;
            for(;i+4<=c->count;i+=4){
                const auto& q=g.packed[c->begin+i/4];
                // Keep the first four insertions even when all are far.
                // With a full primary bank the extension spills the incoming
                // x87 distance to binary32 before shifting equal entries.
                // Changing when that starts can reverse near ties.
                unsigned mask=count<4?15u:_mm_movemask_ps(_mm_cmple_ps(distances(q,x,y,z),bound));
                while(mask){
                    if(!append(q.light[__builtin_ctz(mask)]))return;
                    mask&=mask-1;
                }
            }
            for(;i<c->count;++i)if(!append(g.packed[c->begin+i/4].light[i%4]))return;
        }
    }
};

struct Batch {
    static constexpr unsigned Limit=1024,Minimum=64;
    Job jobs[Limit];
    const Grid* source;
    Workers::Precision fp;
    alignas(64) std::atomic<unsigned> cursor{0};
    unsigned size=0,index=0;
    unsigned drain(){
        unsigned done=0;
        for(;;){
            unsigned i=cursor.fetch_add(4,std::memory_order_relaxed);
            if(i>=size)return done;
            for(unsigned end=i+4;i<end&&i<size;++i){jobs[i].filter(*source);++done;}
        }
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* arg,PTP_WORK){
        auto& b=*static_cast<Batch*>(arg);
        Workers::ScopedPrecision precision(b.fp);
        b.drain();
    }
    unsigned run(const Grid& g,unsigned lanes){
        source=&g;
        fp=Workers::Precision();
        cursor.store(0,std::memory_order_relaxed);
        auto work=CreateThreadpoolWork(worker,this,nullptr);
        if(!work){size=0;return 0;}
        for(unsigned n=1;n<lanes;++n)SubmitThreadpoolWork(work);
        const auto caller=drain();
        WaitForThreadpoolWorkCallbacks(work,TRUE);
        CloseThreadpoolWork(work);
        return size-caller;
    }
    // Same root walk as SetupLighting. Stop before any unfinished animation,
    // foreign callback or unverified list. The client still owns the walk.
    void prepare(Grid& g,Ptr first,const float* position){
        using Transform=void(__cdecl*)(float*,Ptr,Ptr);
        unsigned points=0;
        for(auto m=first;m&&size<Limit;m=m==first?field<Ptr>(g.scene,0x28):Workers::next(m)){
            if((size&&m==first)||!Workers::root(m)||field<Ptr>(m,0x28)!=g.scene||field<unsigned>(m,0x3c)!=g.stamp)break;
            const auto callback=field<unsigned>(m,0x2ac);
            if(callback&&callback!=0x780cd0)break;
            auto& j=jobs[size];
            j.model=m;
            if(m==first)std::memcpy(j.pos,position,sizeof j.pos);
            else reinterpret_cast<Transform>(0x4c21b0)(j.pos,m+0x124,g.scene+0xc4);
            if(!locate(g,j.pos,j.cells))break;
            for(auto c:j.cells)if(c)points+=c->count;
            ++size;
        }
        if(size<Minimum||points<(automatic?1000000u:100000u)){size=0;return;}
        const unsigned offloaded=run(g,Workers::lanes);
        if(Trial::mode==Trial::Mode::Rotate||Trial::mode==Trial::Mode::Audit)
            Trial::block.offloaded+=offloaded;
        else if(offloaded&&report){
            static bool logged=false;
            if(!logged){
                logged=true;
                char msg[160];
                std::snprintf(msg,sizeof msg,"M2 light workers automatic=%u roots=%u candidates=%u offloaded=%u",
                    unsigned(automatic),size,points,offloaded);
                report(msg);
            }
        }
    }
    Job* take(Grid& g,Ptr model,const float* pos,const Cell** cells){
        // Avoid even the lookahead walk on sparse maps. Only the automatic
        // policy waits for 256 packed quads in the current grid.
        if(!g.attempted){
            if(automatic&&g.used<256)return nullptr;
            size=index=0;
        }
        if(index==size){
            size=index=0;
            if(g.attempted||!g.expected)return nullptr;
            g.attempted=true;
            prepare(g,model,pos);
            if(!size)return nullptr;
        }
        auto& j=jobs[index++];
        if(j.model!=model||std::memcmp(j.pos,pos,sizeof j.pos)||std::memcmp(j.cells,cells,sizeof j.cells)){
            index=size;return nullptr;
        }
        return j.count>=8?&j:nullptr;
    }
};
inline Batch batch;

inline void submit(Ptr receiver,const Job& job){
    for(unsigned i=0;i<job.count;++i)add(receiver,job.lights[i]);
}

// Audit on the producer only. Populate both banks in native order first,
// then reuse that very ring entry for the short list. Never consume a second
// slot or expose the speculative result to subsequent client callbacks.
struct Audit {
    unsigned checks=0,errors=0;
    unsigned long long candidates=0,forwarded=0;
    void compare(Ptr receiver,const Job& job){
        for(auto c:job.cells)if(c){
            candidates+=c->count;
            for(unsigned i=0;i<c->count;++i)add(receiver,cache.packed[c->begin+i/4].light[i%4]);
        }
        auto* side=static_cast<Ptr>(extra(receiver));
        if(!side||field<unsigned>(side,4)!=4){++errors;return;}
        unsigned char main[36],tail[36];
        std::memcpy(main,receiver+132,sizeof main);
        std::memcpy(tail,side+4,sizeof tail);
        std::memset(receiver+132,0,sizeof main);
        std::memset(side+4,0,sizeof tail);
        submit(receiver,job);
        ++checks;forwarded+=job.count;
        if(std::memcmp(main,receiver+132,sizeof main)||std::memcmp(tail,side+4,sizeof tail)){
            if(!errors&&report)report("M2_LIGHT_AUDIT_FAILED native banks differ");
            ++errors;
        }
        std::memcpy(receiver+132,main,sizeof main);
        std::memcpy(side+4,tail,sizeof tail);
        if(report&&(checks==1||checks%16384==0)){
            char msg[220];
            std::snprintf(msg,sizeof msg,"M2_LIGHT_AUDIT checks=%u mismatches=%u candidates=%llu forwarded=%llu offloaded=%u",
                checks,errors,candidates,forwarded,Trial::block.offloaded);
            report(msg);
        }
    }
};
inline Audit validation;

// The existing native 4+4 selector owns ranking, ties, eviction and the
// sidecar lifetime. Only reject points farther than a full bank's largest
// distance. Keep a generous error margin for x87 versus SSE rounding.
// The cutoff can only decrease, so a stale upper bound is conservative.
inline float limit(Ptr receiver){
    constexpr float all=std::numeric_limits<float>::max();
    if(field<unsigned>(receiver,164)!=4)return all;
    auto* entry=extra(receiver);
    if(!entry||field<unsigned>(entry,4)!=4)return all;
    float d=field<float>(receiver,160);
    for(unsigned i=0;i<4;++i){
        float e=field<float>(entry,24+4*i);
        if(e>d)d=e;
    }
    return d*1.00001f+1.e-10f;
}

template<bool Audit> inline void scan(const Grid& g,const Cell& cell,Ptr receiver,float& bound){
    const auto x=_mm_set1_ps(field<float>(receiver,4)),y=_mm_set1_ps(field<float>(receiver,8)),
               z=_mm_set1_ps(field<float>(receiver,12));
    if constexpr(Audit)stats.considered+=cell.count;
    unsigned i=0;
    for(;i+4<=cell.count;i+=4){
        const auto& q=g.packed[cell.begin+i/4];
        const auto d=distances(q,x,y,z);
        unsigned mask=_mm_movemask_ps(_mm_cmple_ps(d,_mm_set1_ps(bound)));
        if(!mask)continue;
        do{
            const unsigned lane=__builtin_ctz(mask);
            add(receiver,q.light[lane]);
            if constexpr(Audit)++stats.forwarded;
            mask&=mask-1;
        }while(mask);
        bound=limit(receiver);
    }
    for(;i<cell.count;++i){
        add(receiver,g.packed[cell.begin+i/4].light[i%4]);
        if constexpr(Audit)++stats.forwarded;
    }
}

template<bool Audit>
__attribute__((force_align_arg_pointer)) inline void __fastcall select(Ptr scene,unsigned caller,Ptr receiver){
    if(!ownsGrid())return original(scene,receiver);
    auto& g=cache;
    if(caller!=0x821c25||!scene||!receiver){
        if constexpr(Audit)++stats.other;
        g.reset();return original(scene,receiver);
    }
    const unsigned frame=field<unsigned>(scene,0x14);
    if constexpr(Audit){stats.begin(frame);++stats.roots;}
    // Only the verified SetupLighting frame passes an embedded receiver.
    // Unknown lighting callbacks break the run before they can change a cell.
    const auto model=receiver-0x1d4;
    const Ptr table=field<Ptr>(scene,0x24);
    const auto callback=field<unsigned>(model,0x2ac);
    if(!table||field<Ptr>(model,0x28)!=scene||field<Ptr>(receiver,0)!=scene||
       field<unsigned>(receiver,164)||field<float>(receiver,16)!=0.f||(callback&&callback!=0x780cd0)){
        g.reset();return original(scene,receiver);
    }
    const bool timed=Trial::mode==Trial::Mode::Rotate;
    const auto start=timed?Workers::ticks():0;
    g.enter(scene,table,frame,model);
    const float pos[]={field<float>(receiver,4),field<float>(receiver,8),field<float>(receiver,12)};
    const Cell* cells[4]={};
    [[maybe_unused]] const auto prior=g.used;
    if(!locate(g,pos,cells)){g.reset();return original(scene,receiver);}
    if constexpr(Audit){
        for(auto c:cells)if(c){
            if(c->begin>=prior)++stats.misses;
            else{
                ++stats.hits;
                if(!g.matches(*c)){++stats.invalid;g.reset();return original(scene,receiver);}
            }
        }
    }
    for(auto p=field<Ptr>(scene,0x20);p;p=next(p))add(receiver,p);
    Job* job=nullptr;
    if((Trial::mode==Trial::Mode::Parallel||Trial::mode==Trial::Mode::Audit||(timed&&Trial::enabled))&&
       !field<unsigned>(receiver,164)&&!field<unsigned short>(receiver,22))
        job=batch.take(g,model,pos,cells);
    if(job){
        if(Trial::mode==Trial::Mode::Audit)validation.compare(receiver,*job);
        else submit(receiver,*job);
    }else{
        float bound=std::numeric_limits<float>::max();
        for(auto c:cells)if(c)scan<Audit>(g,*c,receiver,bound);
    }
    if(timed){
        Trial::block.lightTicks+=Workers::ticks()-start;
        ++Trial::block.roots;
        Trial::block.prepared+=job!=nullptr;
    }
}

// Called only after the setup, world, QueryLights and MoreLights checks.
// A different layout or an unverified offscreen-light policy keeps the
// unmodified query, including its stale-light removal side effects.
inline unsigned entry(const unsigned char* query,std::uintptr_t getter){
    using namespace NorthlightBlpMipGuard;
    if(!getter||query[0x148]!=0xeb)return 0;
    unsigned char loop[0x35],animate[0x1d0],callback[0x80];
    if(!read(0x821bf5,loop,sizeof loop)||!digest(loop,sizeof loop,"d930f110b232b125d8f2550ca6fea5749dac2d59ae0ccdd22eaa16e248a26746")||
       !read(0x830dc0,animate,sizeof animate)||!digest(animate,sizeof animate,"e9fe51e399a5daec0d3497fc67e4a660c70995f543741be5c3c0b5fb3c82317a")||
       !read(0x780cd0,callback,sizeof callback)||!digest(callback,sizeof callback,"0e147bdfdc9ca8ecb4e511fe9804eacb3ddc53f64c0d0818c152c3a9aa8096da")||
       *reinterpret_cast<const float*>(0xaf58a0)!=0.05f||*reinterpret_cast<const float*>(0x9e2ec4)!=0.5f)return 0;
    const auto* mode=std::getenv("NORTHLIGHT_CROWD_LIGHTS");
    if(mode&&!std::strcmp(mode,"0"))return 0;
    extra=reinterpret_cast<Extra>(getter);
    Trial::mode=Trial::Mode::Serial;
    automatic=false;
    unsigned char transform[0x5d];
    if(Workers::lanes>=3&&read(0x4c21b0,transform,sizeof transform)&&
       digest(transform,sizeof transform,"fc97a4239f20c1e40267016dd46d38db24f2687ef78755be0a1f832404457460")){
        automatic=!mode&&Workers::lanes==Workers::MaxLanes;
        if(automatic||(mode&&!std::strcmp(mode,"parallel")))Trial::mode=Trial::Mode::Parallel;
        if(mode&&!std::strcmp(mode,"parallel-audit"))Trial::mode=Trial::Mode::Audit;
        if(mode&&!std::strcmp(mode,"rotate"))Trial::mode=Trial::Mode::Rotate;
    }
    return reinterpret_cast<unsigned>(mode&&!std::strcmp(mode,"audit")?&select<true>:&select<false>);
}
} // namespace NorthlightCrowdLights
#endif
