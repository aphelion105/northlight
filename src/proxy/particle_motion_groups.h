#pragma once
// Included after the scalar particle step. Limit deferral to the verified
// root AnimateST loop, between the animation join and SetupLighting.
namespace NorthlightEmitterMotion {
namespace Q=NorthlightParticleQuads;
namespace S=NorthlightParticleStep;
namespace G=NorthlightParticleGroups;
namespace W=NorthlightM2Workers;
using S::Ptr;
using S::u;
using S::get;
using JobFn=void(__thiscall*)(Ptr);
constexpr unsigned Limit=8192,Chunk=24;
struct Job {Ptr e;float dt;unsigned count;};
struct Queue {
    Job jobs[Limit];
    Ptr keys[Limit*2];
    unsigned used=0,total=0;
    alignas(64) std::atomic<unsigned> next{0},offloaded{0},mismatch{0};
    W::Precision precision;
    static unsigned key(Ptr e){return ((reinterpret_cast<unsigned>(e)>>3)*2654435761u)>>(32-14);}
    unsigned locate(Ptr e)const{
        unsigned k=key(e);
        while(keys[k]&&keys[k]!=e)k=(k+1)%(Limit*2);
        return k;
    }
    void drain(bool other){
        W::ScopedPrecision fp(precision);
        std::unique_ptr<S::Snapshot> copy;
        if(G::mode==G::Mode::Audit)copy.reset(new(std::nothrow) S::Snapshot);
        unsigned done=0,bad=0;
        for(;;){
            const auto first=next.fetch_add(Chunk,std::memory_order_relaxed);
            if(first>=used)break;
            for(unsigned i=first;i<first+Chunk&&i<used;++i){
                const auto j=jobs[i];
                if(copy){
                    copy->copy(j.e);
                    S::advanceList(copy->emitter,j.dt);
                }
                S::advanceList(j.e,j.dt);
                if(G::mode==G::Mode::Audit&&(!copy||!copy->matches(j.e)))++bad;
                done+=j.count;
            }
        }
        if(other)offloaded.fetch_add(done,std::memory_order_relaxed);
        if(bad)mismatch.fetch_add(bad,std::memory_order_relaxed);
    }
    static void CALLBACK worker(PTP_CALLBACK_INSTANCE,void* context,PTP_WORK){
        static_cast<Queue*>(context)->drain(true);
    }
    void flush(){
        if(!used)return;
        if(used<Chunk*2||total<2048){
            for(unsigned i=0;i<used;++i)S::advanceList(jobs[i].e,jobs[i].dt);
        }else{
            next.store(0,std::memory_order_relaxed);
            offloaded.store(0,std::memory_order_relaxed);
            mismatch.store(0,std::memory_order_relaxed);
            precision=W::Precision();
            G::runWorkers(*this,W::lanes,used,Chunk);
            G::errors+=mismatch.load(std::memory_order_relaxed);
            G::block.motion+=total;
            G::block.motionWorkers+=offloaded.load(std::memory_order_relaxed);
            if(G::mode==G::Mode::Audit)G::block.motionVerified+=total;
        }
        used=total=0;
        std::memset(keys,0,sizeof keys);
    }
    bool enqueue(Ptr e,float dt){
        const unsigned n=u(e,0x50);
        if(!n||u(e,0x30)>S::Snapshot::Limit||u(e,0x60)>S::Snapshot::Limit||
           n>S::Snapshot::Limit-u(e,0x60)||!get<Ptr>(e,0x34)||!get<Ptr>(e,0x54)||!get<Ptr>(e,0x64))return false;
        if(used==Limit)flush();
        auto k=locate(e);
        if(keys[k])return false;
        keys[k]=e;
        jobs[used++]={e,dt,n};total+=n;
        return true;
    }
};
inline std::unique_ptr<Queue> storage;
inline std::atomic_flag busy=ATOMIC_FLAG_INIT;
inline thread_local Queue* pending=nullptr;
inline void beforeStep(Ptr e){
    // Expiration and reuse of a slot must be visible to a second substep.
    if(auto q=pending)if(q->used&&q->keys[q->locate(e)])q->flush();
}
inline void finish(Ptr scene){
    auto previous=pending;
    if(previous)previous->flush();
    pending=nullptr;
    const bool own=!previous&&G::enabled()&&!G::errors&&Q::compatible()&&!busy.test_and_set(std::memory_order_acquire);
    if(own){
        if(!storage)storage.reset(new(std::nothrow) Queue{});
        pending=storage.get();
    }
    const auto start=G::measuring()?Q::ticks():0;
    // Keep tree order, emission, seeds, transforms, children, callbacks
    // and allocation on the client thread. Only independent sprite lists
    // are advanced in groups. No callbacks run during the actual drain.
    for(auto m=get<Ptr>(scene,0x28);m;m=W::next(m))
        if(W::root(m))reinterpret_cast<JobFn>(0x828a00)(m);
    if(pending)pending->flush();
    if(G::measuring())G::block.animation+=Q::ticks()-start;
    pending=previous;
    if(own)busy.clear(std::memory_order_release);
}
inline bool supported(){
    const auto setting=std::getenv("NORTHLIGHT_PARTICLE_GROUPS");
    if(!setting||(std::strcmp(setting,"rotate")&&std::strcmp(setting,"audit")&&std::strcmp(setting,"1")))return false;
    struct Proof {unsigned address,size;const char* sha;};
    constexpr Proof proof[]={
        {0x821bee,0x1b,"112b67c2cb4ad4b9c0b8c2ef7fe575d70106663963bd429c344f60681900eea2"},
        {0x828a00,0x590,"a1b7a34377e313a3c04a247799cb2002f73903f092f3a11388953dcfba5e7d7e"},
        {0x8309c0,0x400,"5d37fae47aa20d85aed9e86046a3d687eb418b86301d4e446d81499cbc1751a1"},
        {0x97eb10,0x2e0,"51dd653583f4623b6c9d5178849a24136bf9b6d781fb10f28d60b2afb2f29177"}
    };
    unsigned char bytes[0x590];
    for(const auto& item:proof)
        if(!NorthlightBlpMipGuard::read(item.address,bytes,item.size)||
           !NorthlightBlpMipGuard::digest(bytes,item.size,item.sha))return false;
    return true;
}
} // namespace NorthlightEmitterMotion
