#pragma once
// Included after the scalar particle routines in native_particle_quads.h.
// A wave owns scratch space only while the producer is inside one M2 draw.
// Workers finish before the client resumes. Only the producer publishes.
#include "native_m2_workers.h"
#include "particle_group_mode.h"
#include "shader_row_copy.h"
#include <memory>
#include <cfloat>

namespace NorthlightParticleQuads {
template<bool Audit>
__attribute__((force_align_arg_pointer)) inline void __fastcall dispatch(Ptr,unsigned,Vertex*,unsigned,Ptr);
}
namespace NorthlightParticleGroups {
namespace Q=NorthlightParticleQuads;
using Q::Ptr;
using Q::get;
using Q::u;
using Draw=void(__thiscall*)(Ptr,unsigned,Ptr,unsigned*,unsigned);
using Multiply=Ptr(__cdecl*)(Ptr,Ptr,Ptr);
constexpr unsigned MaxLists=1024,MaxParticles=24576,MaxBytes=4u<<20,Group=12;
constexpr Q::Bounds initial{{FLT_MAX,FLT_MAX,FLT_MAX},{-FLT_MAX,-FLT_MAX,-FLT_MAX}};
struct Particle {unsigned id;unsigned char data[32];};
struct Matrix {float a[16];Ptr bytes(){return reinterpret_cast<Ptr>(a);}};
inline Matrix billboardView(Ptr scene){
    Matrix view=get<Matrix>(scene,0x84);
    const auto offset=Q::transform(view.bytes(),get<Q::Vec>(scene,0xc4+48));
    std::memcpy(view.a+12,&offset,sizeof offset);
    return view;
}
inline void project(Matrix& out,Ptr e,Ptr frame,Matrix& view){
    // Use the client's pure matrix product with caller-owned operands.
    // The usual RenderParticlesPrep writes a process-wide scratch matrix.
    auto eye=get<Q::Vec>(e,0x1c4);
    Matrix translation{{1,0,0,0,0,1,0,0,0,0,1,0,-eye.x,-eye.y,-eye.z,1}},tmp;
    if(u(e,0x134)&0x200)frame=e+0x184;
    auto multiply=reinterpret_cast<Multiply>(0x4c1f00);
    auto local=frame?multiply(tmp.bytes(),frame,translation.bytes()):translation.bytes();
    multiply(out.bytes(),local,view.bytes());
}

// Keep the original particle address for the client's twinkle and spin
// rules. A live list, its keys or the projection may change between calls.
// Reject the entire result on any input change before touching the stream.
struct List {
    Ptr e,frame,pool,data;
    Particle* input;
    unsigned count,stride,vertices;
    Matrix projection;
    Q::Bounds bounds;
    unsigned char atlas[12],motion[48],tracks[52],keys[88];
    unsigned scale;
    bool valid,worker;

    template<bool Lit> bool build(Matrix& view,const Q::Vec& normal,bool swap){
        auto ids=get<Ptr>(e,0x54);
        pool=get<Ptr>(e,0x34);
        const auto capacity=u(e,0x30);
        auto key=get<Ptr>(e,0x11c);
        if(!pool||!ids||!key||capacity<count||capacity>0xffffffffu/32)return false;
        project(projection,e,frame,view);
        std::memcpy(atlas,e+12,sizeof atlas);
        std::memcpy(motion,e+0xa4,sizeof motion);
        std::memcpy(tracks,e+0x118,sizeof tracks);
        std::memcpy(keys,key,sizeof keys);
        scale=u(e,0x1ec);
        Q::Vec dummy{};
        Q::Vertex v{data,Lit?data+12:reinterpret_cast<Ptr>(&dummy),data+stride-12,data+stride-8,
                    stride,Lit?36u:0u,stride,stride,0};
        bounds=initial;
        for(unsigned i=0;i<count;++i){
            const auto id=u(ids,i*4);
            if(id>=capacity)return false;
            auto p=pool+32*id;
            input[i].id=id;
            std::memcpy(input[i].data,p,32);
            Q::Geometry g;
            const auto result=Q::expand(e,p,g,projection.bytes(),swap);
            if(result<0)return false; // native fallback only on the owner
            if(result)Q::emit<Lit>(g,v,bounds,normal);
        }
        vertices=v.count;
        return true;
    }
    bool matches(const Q::Vertex& v,unsigned n,const Q::Vec& normal,bool swap)const{
        if(!valid||n!=count||v.stride!=stride||get<Ptr>(e,0x34)!=pool||
           u(e,0x1ec)!=scale||std::memcmp(e+0x218,&initial,sizeof initial)||
           std::memcmp(&projection,reinterpret_cast<Ptr>(0xb2d550),64)||
           std::memcmp(&normal,reinterpret_cast<Ptr>(0xb2d540),12)||
           swap!=(u(*reinterpret_cast<Ptr*>(0xc5df88),0x228)==1)||
           std::memcmp(atlas,e+12,sizeof atlas)||std::memcmp(motion,e+0xa4,sizeof motion)||
           std::memcmp(tracks,e+0x118,32)||std::memcmp(tracks+36,e+0x13c,16)||!get<Ptr>(e,0x11c)||
           std::memcmp(keys,get<Ptr>(e,0x11c),sizeof keys))return false;
        const auto ids=get<Ptr>(e,0x54);
        if(!ids)return false;
        const auto capacity=u(e,0x30);
        for(unsigned i=0;i<n;++i){
            const unsigned id=input[i].id;
            if(id>=capacity||u(ids,i*4)!=id||std::memcmp(pool+32*id,input[i].data,32))return false;
        }
        return true;
    }
    void publish(Q::Vertex& v,Ptr inverse,const Q::Vec& normal){
        const auto world=Q::worldBounds(e,bounds,inverse);
        const auto bytes=stride*vertices;
        const auto rendered=vertices/u(e,0x8c);
        if(mode==Mode::Audit){
            auto* start=v.position;
            Q::generate<true>(e,v,count,inverse);
            if(v.count!=vertices||std::memcmp(start,data,bytes)||std::memcmp(e+0x218,&world,sizeof world)||
               u(e,0x1c)!=rendered||(stride==24&&vertices&&std::memcmp(v.normal,&normal,12)))++errors;
            block.verified+=count;
            return;
        }
        if(bytes){
            if(pipeline&&!(bytes%16))NorthlightShaderRows::copy(v.position,data,bytes/16);
            else std::memcpy(v.position,data,bytes);
            if(stride==24)std::memcpy(v.normal,&normal,12);
            else v.normal+=bytes;
            v.position+=bytes;v.color+=bytes;v.uv+=bytes;v.count=vertices;
        }
        std::memcpy(e+0x218,&world,sizeof world);
        std::memcpy(e+0x1c,&rendered,4);
    }
};
struct Storage {
    List lists[MaxLists];
    Particle particles[MaxParticles];
    alignas(64) unsigned char bytes[MaxBytes];
};
inline std::unique_ptr<Storage> storage;

// The owner may resume client code while this job is in flight. All pointers
// followed by expand refer to job storage. Freeze the address bits used for
// spin and twinkle. Resolve table-dependent spin on the owner.
struct FrozenList {
    std::atomic<bool> ready{false};
    unsigned char emitter[0x1f0];
    Q::Appearance* appearance;
    bool accepted,hasFrame;
    unsigned seedBase;
    bool deferred,randomize,rotatedStyle;
    bool capture(List& l,Q::Appearance* values){
        ready.store(false,std::memory_order_relaxed);
        auto e=l.e;
        auto ids=get<Ptr>(e,0x54),key=get<Ptr>(e,0x11c);
        l.pool=get<Ptr>(e,0x34);
        const auto capacity=u(e,0x30);
        if(!l.pool||!ids||!key||capacity<l.count||capacity>0xffffffffu/32)return false;
        // Preserve the selected transform while the caller owns the model.
        // Reuse the frame and camera fields of the private emitter. The
        // worker must never follow l.frame or l.e back into live memory.
        const auto frame=(u(e,0x134)&0x200)?e+0x184:l.frame;
        hasFrame=frame!=nullptr;
        if(hasFrame)__builtin_memcpy(emitter+0x184,frame,sizeof(Matrix));
        __builtin_memcpy(emitter+0x1c4,e+0x1c4,sizeof(Q::Vec));
        const auto copy=[&](unsigned off,auto& dst){
            __builtin_memcpy(&dst,e+off,sizeof dst);
            __builtin_memcpy(emitter+off,&dst,sizeof dst);
        };
        copy(12,l.atlas);copy(0xa4,l.motion);copy(0x118,l.tracks);copy(0x1ec,l.scale);
        __builtin_memcpy(l.keys,key,sizeof l.keys);
        Ptr keys=l.keys;__builtin_memcpy(emitter+0x11c,&keys,sizeof keys);
        appearance=values;
        const bool rotated=(u(e,0x134)&4)&&(Q::f(e,0xc8)!=0.||Q::f(e,0xcc)!=0.);
        const bool table=rotated&&(Q::f(e,0xc4)!=0.||Q::f(e,0xcc)!=0.);
        deferred=!table;
        if(deferred){
            // Preserve only address bits used for twinkle and reverse spin.
            // No client memory is dereferenced from a worker.
            seedBase=(reinterpret_cast<unsigned>(l.pool)>>5)&127u;
            randomize=Q::f(e,0x140)<1.||Q::f(e,0x148)!=0.;
            rotatedStyle=rotated;
            for(unsigned i=0;i<l.count;++i){
                const unsigned id=u(ids,i*4);
                if(id>=capacity)return false;
                l.input[i].id=id;__builtin_memcpy(l.input[i].data,l.pool+32*id,32);
            }
            return true;
        }
        for(unsigned i=0;i<l.count;++i){
            const auto id=u(ids,i*4);
            if(id>=capacity)return false;
            auto p=l.pool+32*id;
            l.input[i].id=id;__builtin_memcpy(l.input[i].data,p,32);
            const auto age=Q::f(p,0);
            if(!(age>=0.&&age<=Q::f(e,0xa4)))return false;
            auto& style=appearance[i];
            double rnd;
            style.visible=Q::visible(e,p,age,rnd);style.random=float(rnd);
            if(rotated&&style.visible){
                style.reversed=(reinterpret_cast<unsigned>(p)&32)!=0;
                if(table)reinterpret_cast<Q::Spin>(0x97a130)(e,p,&style.spin,&style.rate);
                else{style.spin=get<float>(e,0xc0);style.rate=get<float>(e,0xc8);}
            }
        }
        return true;
    }
    template<bool Lit> bool build(List& l,Matrix& view,const Q::Vec& normal,bool swap,const float* twinkle){
        project(l.projection,emitter,hasFrame?emitter+0x184:nullptr,view);
        Q::Vec dummy{};
        auto p=l.data;
        Q::Vertex v{p,Lit?p+12:reinterpret_cast<Ptr>(&dummy),p+l.stride-12,p+l.stride-8,
                    l.stride,Lit?36u:0u,l.stride,l.stride,0};
        l.bounds=initial;
        Q::Appearance shared{};
        if(deferred){
            shared.visible=true;shared.random=twinkle[0];
            if(rotatedStyle){shared.spin=get<float>(emitter,0xc0);shared.rate=get<float>(emitter,0xc8);}
        }
        for(unsigned i=0;i<l.count;++i){
            Q::Geometry g;
            if(deferred){
                const auto seed=seedBase+l.input[i].id;
                shared.reversed=(seed&1u)!=0;
                if(randomize){
                    const auto age=Q::f(l.input[i].data,0);
                    if(!(age>=0.&&age<=Q::f(emitter,0xa4)))return false;
                    const auto which=(unsigned(Q::integer(Q::f(emitter,0x13c)*age))+seed)&127u;
                    shared.random=twinkle[which];
                    shared.visible=!(Q::f(emitter,0x140)<1.&&Q::f(emitter,0x140)<shared.random);
                }
            }
            const int result=Q::expand(emitter,l.input[i].data,g,l.projection.bytes(),swap,deferred?&shared:appearance+i);
            if(result<0)return false;
            if(result)Q::emit<Lit>(g,v,l.bounds,normal);
        }
        l.vertices=v.count;return true;
    }
};
struct FrozenStorage {
    float twinkle[128];
    FrozenList lists[MaxLists];
    Q::Appearance particles[MaxParticles];
};
inline std::unique_ptr<FrozenStorage> frozenStorage;
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;
// The producer participates in every wave. When the pool is unavailable
// or a callback has not started yet, the producer owns all remaining work.
template<class Work> inline void runWorkers(Work& q,unsigned width,unsigned size,unsigned step){
    auto work=CreateThreadpoolWork(Work::worker,&q,nullptr);
    if(work)for(unsigned i=1;i<width&&i*step<size;++i)SubmitThreadpoolWork(work);
    q.drain(false);
    if(work){
        WaitForThreadpoolWorkCallbacks(work,TRUE);
        CloseThreadpoolWork(work);
    }
}
struct Pass {
    Storage& scratch;
    Matrix view;
    Q::Vec normal;
    Ptr sceneBase,elements;
    unsigned* indices;
    unsigned size,end;
    bool swap;
    unsigned cursor=0,used=0,read=0;
    alignas(64) std::atomic<unsigned> next{0};
    NorthlightM2Workers::Precision precision;

    Pass(Storage& s,Ptr scene,Ptr data,unsigned* order,unsigned n):
        scratch(s),view(billboardView(scene)),normal(get<Q::Vec>(view.a,32)),sceneBase(scene),elements(data),
        indices(order),size(u(scene,0x38)),end(n),swap(u(*reinterpret_cast<Ptr*>(0xc5df88),0x228)==1){}

    PTP_WORK pending=nullptr;
    FrozenStorage* frozen=nullptr;
    void finishJobs(){
        if(!pending)return;
        // Only retire work when recycling its storage or leaving the pass.
        next.store(MaxLists,std::memory_order_relaxed);
        WaitForThreadpoolWorkCallbacks(pending,TRUE);
        CloseThreadpoolWork(pending);pending=nullptr;frozen=nullptr;
    }
    ~Pass(){finishJobs();}
    void drain(bool other){
        NorthlightM2Workers::ScopedPrecision fp(precision);
        for(;;){
            const unsigned i=next.fetch_add(Group,std::memory_order_relaxed);
            if(i>=used)return;
            for(unsigned j=i;j<used&&j<i+Group;++j){
                auto& l=scratch.lists[j];
                l.worker=other;
                if(frozen){
                    auto& job=frozen->lists[j];
                    l.valid=job.accepted&&(l.stride==36?job.build<true>(l,view,normal,swap,frozen->twinkle):job.build<false>(l,view,normal,swap,frozen->twinkle));
                    job.ready.store(true,std::memory_order_release);
                }else l.valid=l.stride==36?l.build<true>(view,normal,swap):l.build<false>(view,normal,swap);
            }
        }
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK){
        static_cast<Pass*>(context)->drain(true);
    }
    bool run(unsigned width){
        if(width<2)return false;
        next.store(0,std::memory_order_relaxed);
        precision=NorthlightM2Workers::Precision();
        precision.mxcsr&=~0x8040u;
        if(pipeline){
            if(!frozenStorage)frozenStorage.reset(new(std::nothrow) FrozenStorage);
            if(!frozenStorage)return false;
            pending=CreateThreadpoolWork(worker,this,nullptr);
            if(!pending)return false;
            frozen=frozenStorage.get();
            __builtin_memcpy(frozen->twinkle,reinterpret_cast<const void*>(0xdce690),sizeof frozen->twinkle);
            NorthlightM2Workers::ScopedPrecision fp(precision);
            for(unsigned i=0;i<used;++i){
                auto& l=scratch.lists[i];
                auto& job=frozen->lists[i];
                job.accepted=job.capture(l,frozen->particles+(l.input-scratch.particles));
                if(job.accepted)block.frozen+=l.count;
            }
            for(unsigned i=1;i<width&&i*Group<used;++i)SubmitThreadpoolWork(pending);
            return true;
        }
        runWorkers(*this,width,used,Group);
        return true;
    }
    bool fill(Ptr start=nullptr){
        finishJobs();
        ++block.attempts;
        unsigned total=0,bytes=0;
        used=read=0;
        // A callback between two emitters is still executed in place.
        // No worker survives a return to the client. Never dereference a
        // saved emitter after that return. Compare against the actual live
        // inputs at consumption and abandon lookahead if the scene moved.
        if(get<Ptr>(sceneBase,0x3c)!=elements||u(sceneBase,0x38)!=size){
            cursor=end;return false;
        }
        while(cursor<end&&used<MaxLists){
            const auto idx=indices[cursor];
            if(idx>=size){cursor=end;break;}
            auto item=elements+68*idx;
            ++cursor;
            if(u(item,0)==5){++block.callbacks;continue;}
            if(u(item,0)!=4)continue;
            const auto e=get<Ptr>(item,0x18);
            if(start&&start!=e)continue;
            start=nullptr;
            ++block.found;
            if(!e||u(e,0x98))continue;
            const auto flags=u(e,0x134);
            const auto per=((flags&4)?4u:0u)+((flags&8)?4u:0u);
            if(!(flags&0x1000000)||(flags&0x20)||!per||((flags&4)&&(flags&0x204000))||u(e,0x8c)!=per)continue;
            auto n=u(e,0x50);
            if(n<2)continue;
            if(n>0x4000/per)n=0x4000/per;
            const auto stride=(u(e,0xd4)&1)?36u:24u;
            const auto need=n*per*stride;
            if(n>MaxParticles-total||need>MaxBytes-bytes){--cursor;break;}
            auto& l=scratch.lists[used++];
            auto model=get<Ptr>(item,4);
            if(!model){--used;continue;}
            l.e=e;l.frame=get<Ptr>(model,0x174);
            l.pool=nullptr;l.stride=stride;l.count=n;l.data=scratch.bytes+bytes;
            l.input=scratch.particles+total;
            bytes+=need;total+=n;
        }
        if(total<1024||used<Group*2||!run(NorthlightM2Workers::lanes)){
            block.small+=used;used=0;cursor=end;return false;
        }
        ++block.waves;
        return true;
    }
    bool consume(Ptr e,Q::Vertex& v,unsigned n,Ptr inverse){
        // A missing texture may skip one or more list entries. The cached
        // bytes are only valid for the exact emitter at this draw.
        while(read<used||cursor<end){
            if(read==used&&!fill(e))break;
            auto& l=scratch.lists[read++];
            if(l.e!=e)continue;
            if(frozen&&!frozen->lists[read-1].ready.load(std::memory_order_acquire)){
                ++block.late;return false;
            }
            if(!l.matches(v,n,normal,swap)){++block.misses;return false;}
            l.publish(v,inverse,normal);
            ++block.emitters;block.prepared+=n;
            if(l.worker)block.offloaded+=n;
            return true;
        }
        return false;
    }
};
inline thread_local Pass* pass=nullptr;

__attribute__((force_align_arg_pointer)) inline void __fastcall draw(
    Ptr renderer,unsigned,unsigned kind,Ptr elements,unsigned* indices,unsigned count){
    const auto native=reinterpret_cast<Draw>(0x823130);
    auto previous=pass;
    pass=nullptr;
    auto scene=get<Ptr>(renderer,0x40);
    if(count>=128&&enabled()){
        ++block.calls;
        if(scene&&get<Ptr>(scene,0x3c)==elements)++block.scenes;
        if(Q::compatible())++block.precise;
    }
    if(!previous&&enabled()&&!errors&&count>=128&&count<=65536&&elements&&indices&&scene&&
       get<Ptr>(scene,0x3c)==elements&&u(scene,0x38)<=0x7fffffffu/68&&
       Q::compatible()&&!busy.test_and_set(std::memory_order_acquire)){
        if(!storage)storage.reset(new(std::nothrow) Storage);
        if(storage){
            Pass work(*storage,scene,elements,indices,count);
            ++block.passes;pass=&work;
            native(renderer,kind,elements,indices,count);
            pass=nullptr;
        }else native(renderer,kind,elements,indices,count);
        busy.clear(std::memory_order_release);
    }else native(renderer,kind,elements,indices,count);
    pass=previous;
}

// Only the first CM2Scene::Draw pass call on 12340, never the doodad list.
// Verify the dispatcher, layout, spin/seed and pure matrix routines before
// allowing any worker to access the frozen inputs.
inline const char* install(HMODULE image=GetModuleHandleW(nullptr),NorthlightBlpMipGuard::MemoryOps ops={},bool accelerated=false){
    using namespace NorthlightBlpMipGuard;
    const auto setting=std::getenv("NORTHLIGHT_PARTICLE_GROUPS");
    bool overlap;
    const auto chosen=requested(setting,accelerated,overlap);
    if(chosen==Mode::Off)return "disabled";
    if(reinterpret_cast<uintptr_t>(image)!=0x400000)return "unsupported-image-base";
    if(NorthlightM2Workers::lanes<2||NorthlightParticleHeads::mode!=NorthlightParticleHeads::Mode::Paired||
       0x97e874u+u(reinterpret_cast<Ptr>(0x97e86f),1)!=reinterpret_cast<unsigned>(&Q::dispatch<false>))
        return "missing-worker-or-vertex-path";
    struct Proof {unsigned address,size;const char* sha;};
    constexpr Proof proof[]={
        {0x823130,0xb80,"57f2f6c2afbfa3e5b9b0feac393ba2f9912dddc36a3a0d747b1e381490ae02ba"},
        {0x821100,0x3e0,"00c5ed0bb3ccdf8497f6bb509bb4a1eb0322b1d0621205df0af66eee5962b36b"},
        {0x97a390,0x1f0,"c63c713ad26b00e9443ef7e62fb5a499a3e0e8633b6350a6158cb3382766f21d"},
        {0x97ea60,0xb0,"5cff44b65ad788592e129c1e7a652d36e5219cb42138aff197f58a6c605c9a9b"},
        {0x97a130,0x130,"d032ad48e508f135c74056ae5f457c5da4725c2628cb75e71668edeb4cc5c264"},
        {0x4c1510,0x80,"929057ad294426628ff8e2280e01d4314eabfc8313d713baa5d8050ffe9adef7"},
        {0x464580,0xb6,"3048e1b137d5f2d5b716ce4e187a8caa18f54c624cb3557478e95f512af99355"},
        {0x4c1f00,0x220,"0d82de567b7ef4bbd78f7c4fc231a07afcf6f095047796f9cca7ab5d2f5fdb75"}
    };
    unsigned char bytes[0xb80];
    for(const auto& item:proof)
        if(!read(item.address,bytes,item.size)||!digest(bytes,item.size,item.sha))return "emitter-layout-mismatch";
    constexpr unsigned entry=0x823cb0,offset=0x823d1f-entry,next=0x823d24;
    unsigned char code[0x9d];
    if(!read(entry,code,sizeof code))return "unsupported-client";
    const unsigned before=0x823130-next,after=reinterpret_cast<unsigned>(&draw)-next;
    const bool active=u(code,offset+1)==after;
    if(active)std::memcpy(code+offset+1,&before,4);
    if(!digest(code,sizeof code,"ec99d63a546eb102dc34e72c6b21674c4a4fa702ac85ac3f1c1fb8b7bf5ec1e2"))return "emitter-pass-mismatch";
    if(active)return "already-active";
    PausedThreads threads;
    if(const auto* err=threads.pause(entry,sizeof code))return err;
    auto target=reinterpret_cast<Ptr>(entry);
    if(std::memcmp(target,code,sizeof code))return "emitter-pass-changed";
    DWORD old=0,ignored=0;
    if(!ops.protect(target,sizeof code,PAGE_EXECUTE_READWRITE,&old))return "code-protection-failed";
    mode=chosen;pipeline=overlap;
    std::memcpy(target+offset+1,&after,4);
    if(ops.flush(GetCurrentProcess(),target,sizeof code)&&ops.protect(target,sizeof code,old,&ignored))return "active";
    mode=Mode::Off;pipeline=false;
    std::memcpy(target+offset+1,&before,4);
    const bool flushed=ops.flush(GetCurrentProcess(),target,sizeof code)!=FALSE;
    return !ops.protect(target,sizeof code,old,&ignored)?"rollback-protection-failed":!flushed?"rollback-cache-failed":"emitter-publication-failed";
}
} // namespace NorthlightParticleGroups
