// Native tests of src/stream/command_queue.h, stream_wait.h and the generated src/generated/command_stream.inl.
// Built by test_command_stream.py against a generated D3D9 stub (d3d9_stub.h) and generated cases (cs_generated.inc).
// Modes: no argument = everything; "threads" = only the threaded cases (the TSan build).
// 0.3.196 (task 12): count waitReplayed() targets that were not recorded with kFlagWaitTarget (Queue::unflaggedWaits)
#define NORTHLIGHT_STREAM_CHECK_WAIT 1
#define NORTHLIGHT_TEST_REPLAY_UPLOAD 1
#include <algorithm>
#include "model_group_plan.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>
#include "d3d9_stub.h"
#include "command_queue.h"
#include "command_stream.inl"
#include "stream_device.h"
#include "windows_timer_period.h"  // µs sleep_for on Windows
using namespace NorthlightStream;

// Refuse a specific allocation on the game thread without disturbing the fake replay device.
static thread_local std::size_t refuseAllocationBytes=0;
// The atlas harness has its own fault injector and TSan supplies allocator interposers.
#if !__has_feature(thread_sanitizer) && !defined(NORTHLIGHT_STREAM_TEST_EXTERNAL_ALLOCATOR)
void* operator new(std::size_t bytes){
    if(refuseAllocationBytes&&bytes==refuseAllocationBytes)throw std::bad_alloc();
    if(void* p=std::malloc(bytes?bytes:1))return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t bytes,const std::nothrow_t&)noexcept{
    try{return ::operator new(bytes);}catch(...){return nullptr;}
}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete(void* p,const std::nothrow_t&)noexcept{std::free(p);}
#endif

#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"CHECK failed %s:%d: %s\n",__FILE__,__LINE__,#c);std::abort();}}while(0)

// ---- trace helpers shared by the generated formatters, fakes and cases ----
static std::vector<std::string> gTrace;
static std::atomic<unsigned> gSyncDelayMs{0};
static bool gNormalize=false;
template<class T> static std::string fv(T v){if constexpr(std::is_pointer<T>::value)return gNormalize?(v?"ptr":"null"):std::to_string((std::uintptr_t)v);else return std::to_string((double)v);}
static std::string fb(const void* p,std::size_t n){if(!p)return "null";std::string s="[";char b[4];for(std::size_t i=0;i<n;++i){std::snprintf(b,sizeof b,"%02x",((const unsigned char*)p)[i]);s+=b;}return s+"]";}
// gNormalize: pointers print as ids by first appearance (two runs allocate differently); otherwise the TestTr arithmetic is visible.
static std::unordered_map<std::uintptr_t,int> gPtrIds;
static int gNextPtrId=0;
static std::string ptrId(std::uintptr_t p){auto it=gPtrIds.find(p);if(it==gPtrIds.end())it=gPtrIds.emplace(p,++gNextPtrId).first;return "#"+std::to_string(it->second);}
// The fake Target's raw object = its exposed object shifted by this (command_stream_targets.h). Far above any real address, so a raw value
// can never equal another object's exposed one (a 4 MiB shift did under TSan's allocator, and the id maps then confused two objects).
constexpr std::uintptr_t kRawShift=sizeof(void*)==8?(std::uintptr_t(1)<<62):std::uintptr_t(0x40000000);
static void forgetPtr(const void* p){gPtrIds.erase(reinterpret_cast<std::uintptr_t>(p));gPtrIds.erase(reinterpret_cast<std::uintptr_t>(p)+kRawShift);}   // a freed object's address may come back as a new object
template<bool Inner,class T> static std::string fi(T* p){if(!p)return "null";if(gNormalize)return ptrId((std::uintptr_t)p);return std::to_string((std::uintptr_t)p-(Inner?0x10000u:0u));}
template<class T> static std::string fa(T* p){if(!p)return "null";return gNormalize?"ptr":std::to_string((std::uintptr_t)p);}
template<class T> static std::string fo(T* p){return p?"out":"null";}
static const std::string dummy_unused;

template<class T> struct SelfOf{static T* proxy(){return nullptr;}static T* fake(){return nullptr;}};

// What the replay thread's translator does, reduced to arithmetic: proxy -> inner = +0x10000 (the receiver marker maps
// to its fake object), toProxy = +0x20000, so a wrong or missing translation shows in the trace.
struct TestTr {
    std::vector<int32_t> results;unsigned skips=0;std::set<std::uintptr_t> dead;
    IDirect3DDevice9* device();
    template<class T> T* inner(T* p){
        if(!p||dead.count((std::uintptr_t)p))return nullptr;
        if(p==SelfOf<T>::proxy())return SelfOf<T>::fake();
        return reinterpret_cast<T*>((std::uintptr_t)p+0x10000);
    }
    template<class T> T* toProxy(T* p){return p?reinterpret_cast<T*>((std::uintptr_t)p+0x20000):nullptr;}
    std::vector<NorthlightM2Draw::Section>* nativeSections=nullptr;
    std::vector<NorthlightAdtBounds::Evidence>* terrainBounds=nullptr;
    void result(Cmd cmd,HRESULT hr){
        if(nativeSections&&cmd==Cmd::Device_DrawIndexedPrimitive)
            nativeSections->push_back(NorthlightM2Draw::current?*NorthlightM2Draw::current:NorthlightM2Draw::Section{});
        if(terrainBounds&&cmd==Cmd::Device_DrawIndexedPrimitive)
            terrainBounds->push_back(NorthlightAdtBounds::current?*NorthlightAdtBounds::current:NorthlightAdtBounds::Evidence{});
        results.push_back(hr);
    }
    void skipped(Cmd){++skips;}
    IDirect3DDevice9* ext(){return nullptr;}   // the generated cases run through the Device path; direct replay is covered by the stream tests
    template<class T> T* raw(T* p,bool& ok){ok=false;(void)p;return nullptr;}
    void direct(){}
};
// The class hosting NORTHLIGHT_STREAM_*_METHODS in the real code provides these; here the minimum that records its use.
struct HostBase {
    Queue q;unsigned observed=0,answered=0;bool answerYes=false;
    Queue& streamQueue(){return q;}
    HRESULT recordVertexConstants(UINT r,const float* d,UINT n){record_Device_SetVertexShaderConstantF(q,r,d,n);return D3D_OK;}
    struct Scope{};Scope callScope(std::uint16_t){return {};}   // 0.3.204 (task 21): the generated bodies open a timing scope
    template<Cmd C,class... A> bool redundant(CmdTag<C>,A&&...){return false;}
    template<Cmd C,class... A> void observe(CmdTag<C>,A&&...){++observed;}
    template<Cmd C,class... A> bool answer(CmdTag<C>,A&&...){++answered;return answerYes;}
    template<Cmd C,class... A> typename MethodTraits<C>::Ret local(CmdTag<C>,A&&...){return typename MethodTraits<C>::Ret();}
    template<Cmd C,class... A> typename MethodTraits<C>::Ret syncCall(CmdTag<C> t,A... a){return runSync(q,t,a...);}
    template<Cmd C,class... A> typename MethodTraits<C>::Ret syncGet(CmdTag<C> t,A... a){return runSync(q,t,a...);}
};

// The consumer: executes generated commands against TestTr until a Stop command.
struct ReplayThread {
    Queue& q;TestTr& tr;std::thread t;
    ReplayThread(Queue& q_,TestTr& tr_):q(q_),tr(tr_),t([this]{loop();}){}
    void loop(){
        for(;;){
            const CommandHeader* h=q.next(true);
            if(!h)continue;
            if(h->id==(std::uint16_t)Cmd::Stop){q.retire(h);return;}
            if(h->id==(std::uint16_t)Cmd::Sync){
                SyncCall* sc;std::memcpy(&sc,h+1,sizeof sc);
                if(auto ms=gSyncDelayMs.load())std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                CHECK(executeSync(*sc,tr));
            }else CHECK(dispatchGenerated(h,tr));
            q.retire(h);
        }
    }
    void stop(){q.reserve((std::uint16_t)Cmd::Stop,0);q.commit();q.publish();t.join();}
};

#include "cs_generated.inc"
IDirect3DDevice9* TestTr::device(){return SelfOf<IDirect3DDevice9>::fake();}

// ---- queue unit tests (plain bytes) ----
static std::uint64_t mix(std::uint64_t x){x^=x<<13;x^=x>>7;x^=x<<17;return x;}
static void fillPayload(void* p,std::size_t n,std::uint64_t seq){auto* b=static_cast<unsigned char*>(p);std::memcpy(b,&seq,8);for(std::size_t i=8;i<n;++i)b[i]=(unsigned char)(seq*31+i);}
static bool checkPayload(const void* p,std::size_t n,std::uint64_t seq){auto* b=static_cast<const unsigned char*>(p);std::uint64_t s;std::memcpy(&s,b,8);if(s!=seq)return false;for(std::size_t i=8;i<n;++i)if(b[i]!=(unsigned char)(seq*31+i))return false;return true;}
static void record(Queue& q,std::uint16_t id,std::uint32_t n,std::uint64_t seq){void* p=q.reserve(id,n);CHECK(((std::uintptr_t)p&7)==0);fillPayload(p,n,seq);q.commit();}
static void recordFlagged(Queue& q,std::uint16_t id,std::uint32_t n,std::uint64_t seq){void* p=q.reserve(id,n,kFlagWaitTarget);CHECK(((std::uintptr_t)p&7)==0);fillPayload(p,n,seq);q.commit();}
static bool waitFor(const std::function<bool()>& c,int ms=10000){for(int i=0;i<ms;++i){if(c())return true;std::this_thread::sleep_for(std::chrono::milliseconds(1));}return false;}

static void orderingAcrossChunks(){
    Queue q;std::vector<std::uint32_t> sizes;std::uint64_t r=88172645463325252ull;
    for(int i=0;i<3000;++i){r=mix(r);sizes.push_back(8+std::uint32_t(r%3000));}
    for(std::size_t i=0;i<sizes.size();++i){record(q,(std::uint16_t)(100+i%7),sizes[i],i);if(i%251==0)q.publish();}
    q.publish();
    CHECK(get(q.stats.chunkAllocs)>=4);   // ~4.5 MB recorded: the chain crossed several chunk boundaries
    for(std::size_t i=0;i<sizes.size();++i){
        const CommandHeader* h=q.next(false);CHECK(h);
        CHECK(h->id==100+i%7&&h->flags==0&&h->size==8+((sizes[i]+7u)&~7u));
        CHECK(checkPayload(h+1,sizes[i],i));
        for(std::size_t k=sizes[i];k<((sizes[i]+7u)&~7u);++k)CHECK(((const unsigned char*)(h+1))[k]==0);   // deterministic padding
        q.retire(h);CHECK(q.replayedSeq()==i+1);
    }
    CHECK(!q.next(false)&&q.recordedSeq()==sizes.size()&&q.depth()==0);
    CHECK(get(q.stats.commands)==sizes.size()&&get(q.stats.chunksLive)==1);   // consumed chunks went back to the pool
}
static void publishRules(){
    {
        Queue q;record(q,1,16,0);q.publish();const auto* first=q.next(false);CHECK(first);
        record(q,2,16,1);record(q,3,16,2);CHECK(!q.publishedAfter(first));
        q.publish();const auto* second=q.publishedAfter(first);CHECK(second&&second->id==2);
        const auto* third=q.publishedAfter(second);CHECK(third&&third->id==3&&!q.publishedAfter(third));
        q.retire(first);CHECK(q.next(false)==second);q.retire(second);CHECK(q.next(false)==third);q.retire(third);
    }
    {
        Queue q;struct Work {unsigned effect=0,checks=0;bool ready=false;} work;
        std::thread poster([&]{q.runExpress(+[](void* arg){
            auto& value=static_cast<Work*>(arg)->effect;CHECK(value==1);value=2;
        },&work,nullptr,ExpressKind::Query,+[](void* arg){auto& w=*static_cast<Work*>(arg);++w.checks;return w.ready;});});
        const auto drain=[&]{CHECK(work.effect==0);work.effect=1;};
        while(!work.checks){q.serveExpress(kExpressIdle,drain);std::this_thread::yield();}
        CHECK(work.effect==0);work.ready=true;q.serveExpress(kExpressIdle,drain);CHECK(work.effect==2);
        poster.join();
    }
    {
        Queue q;
        record(q,1,16,0);record(q,2,16,1);q.publish();
        struct Work {std::atomic<bool> posted{false},parked{false},called{false};} work;
        std::thread poster([&]{
            q.runExpress([](void* p){
                auto& w=*static_cast<Work*>(p);w.parked.store(true);
                while(!w.called.load())std::this_thread::yield();
            },&work,nullptr,ExpressKind::Lifecycle,nullptr,1,[](void* p){
                auto& w=*static_cast<Work*>(p);w.posted.store(true);
                while(!w.parked.load())std::this_thread::yield();
                w.called.store(true);
            });
        });
        CHECK(waitFor([&]{return work.posted.load();}));
        q.serveExpress(kExpressIdle);CHECK(!work.parked.load());
        const auto* prior=q.next(false);CHECK(prior&&prior->id==1);q.retire(prior);
        q.serveExpress(1);poster.join();CHECK(work.called.load()&&q.replayedSeq()==1);
        const auto* later=q.next(false);CHECK(later&&later->id==2);q.retire(later);
    }
    {Queue q;for(int i=0;i<10;++i)record(q,1,16,i);CHECK(!q.next(false));   // unpublished commands are invisible
     q.publish();for(int i=0;i<10;++i){auto* h=q.next(false);CHECK(h);q.retire(h);}CHECK(!q.next(false));}
    {Queue q;for(int i=0;i<63;++i)record(q,1,8,i);CHECK(!q.next(false));record(q,1,8,63);CHECK(q.next(false));}   // 64 commands auto-publish
    {Queue q;for(int i=0;i<7;++i)record(q,1,8184,i);CHECK(!q.next(false));record(q,1,8184,7);CHECK(q.next(false));}   // 64 KiB auto-publish
    {   // a chunk switch publishes the closed chunk; the command being reserved stays invisible until published
        Queue q;for(int i=0;i<3;++i)record(q,1,(std::uint32_t)MaxInlinePayload,i);
        for(int i=0;i<10;++i)record(q,2,16,i);
        for(int i=0;i<3;++i){auto* h=q.next(false);CHECK(h&&h->id==1);q.retire(h);}
        CHECK(!q.next(false));
        q.reserve(3,(std::uint32_t)MaxInlinePayload);   // does not fit the first chunk's remainder: closes it
        for(int i=0;i<10;++i){auto* h=q.next(false);CHECK(h&&h->id==2);q.retire(h);}
        CHECK(!q.next(false));q.commit();q.publish();{auto* h=q.next(false);CHECK(h&&h->id==3);q.retire(h);}
    }
    {   // the GetData rule: a spin on a result the replay thread produces ends because the spinner publishes each round
        Queue q;std::atomic<bool> done{false};
        std::thread consumer([&]{auto* h=q.next(true);CHECK(h);done.store(true);q.retire(h);});
        record(q,1,8,0);int rounds=0;
        while(!done.load()){q.publish();++rounds;std::this_thread::yield();}
        consumer.join();CHECK(rounds>=1);
    }
}
static void blocksAndInline(){
    Queue q;
    {void* p=q.reserve(5,(std::uint32_t)MaxInlinePayload);std::memset(p,0xAB,MaxInlinePayload);q.commit();q.publish();auto* h=q.next(false);CHECK(h&&h->size==8+MaxInlinePayload);q.retire(h);}
    {void* p=q.reserve(5,0);(void)p;q.commit();q.publish();auto* h=q.next(false);CHECK(h&&h->size==8);q.retire(h);}
    Block* b=q.tryAllocBlock(300*1024);CHECK(b&&b->capacity==512*1024&&((std::uintptr_t)b->data()&7)==0);
    CHECK(get(q.stats.blocksLive)==1&&get(q.stats.blockBytes)==512*1024);
    fillPayload(b->data(),300*1024,77);b->used=300*1024;
    auto* extra=static_cast<std::uint32_t*>(q.reserveWithBlock(6,8,b));extra[0]=0xC0FFEE;extra[1]=300*1024;q.commit();q.publish();
    auto* h=q.next(false);CHECK(h&&h->id==6&&(h->flags&kFlagBlock));
    CHECK(Queue::blockOf(h)==b&&checkPayload(Queue::blockOf(h)->data(),300*1024,77));
    CHECK(((const std::uint32_t*)Queue::payload(h))[0]==0xC0FFEE);
    q.retire(h);CHECK(get(q.stats.blocksLive)==0&&get(q.stats.blockBytes)==0);   // retire released the block
    Block* c=q.tryAllocBlock(400*1024);CHECK(c==b&&get(q.stats.blockReuses)==1&&get(q.stats.blockAllocs)==1);   // same class: pooled
    q.freeBlock(c);
    q.trim();Block* d=q.tryAllocBlock(400*1024);CHECK(get(q.stats.blockAllocs)==2);q.freeBlock(d);   // trim released the pool
    Block* tiny=q.tryAllocBlock(1);CHECK(tiny&&tiny->capacity==4096);q.freeBlock(tiny);
    CHECK(q.tryAllocBlock(std::size_t(1)<<31)==nullptr);
}
#if !__has_feature(thread_sanitizer)
static void allocationRecovery(){
    Queue q;
    Block* block=q.tryAllocBlock(4096);CHECK(block);
    refuseAllocationBytes=sizeof(Block*);
    q.freeBlock(block);
    refuseAllocationBytes=0;
    CHECK(get(q.stats.blocksLive)==0&&get(q.stats.blockBytes)==0&&get(q.stats.blockPoolBytes)==0);

    q.reserve(1,0);q.commit();
    BufferState buffer;
    buffer.sliceSeq=q.recordedSeq();
    refuseAllocationBytes=sizeof(BufferState::PendingRef);
    pushPending(q,buffer,buffer.sliceSeq,0,4096);
    refuseAllocationBytes=0;
    CHECK(buffer.pend.empty()&&overlapSeq(q,buffer,8192,8196)==buffer.sliceSeq);
    q.publish();
    const auto* cmd=q.next(false);CHECK(cmd);q.retire(cmd);
    CHECK(overlapSeq(q,buffer,8192,8196)==0);

    std::puts("PASS queue allocation failures: drop optional pool entries and protect untracked zero-copy readers");
}
#endif
static void budgetRules(){
    {   // a request that alone exceeds the budget, and one that does not fit once drained: nullptr
        Queue q(2u<<20);
        CHECK(q.tryAllocBlock(3u<<20)==nullptr&&get(q.stats.blockRefused)==1);
        Block* a=q.tryAllocBlock(1u<<20);CHECK(a);   // 1 chunk + 1 MiB = budget
        CHECK(q.tryAllocBlock(1u<<20)==nullptr&&get(q.stats.blockRefused)==2);   // nothing queued to wait for: refused, not blocked
        q.freeBlock(a);CHECK(q.canAdmit(1u<<20));q.addShadowBytes(1u<<20);CHECK(q.canAdmit(1u<<20)&&q.shadowAdmit(1u<<20)&&!q.shadowAdmit(ShadowBudgetBytes));q.addShadowBytes(-(1<<20));   // shadows have their own cap, outside the queue budget
    }
    {   // memory pressure halves the budget
        Queue q(4u<<20);Block* a=q.tryAllocBlock(1500*1024);CHECK(a);q.freeBlock(a);
        q.setPressure(true);CHECK(q.budget()==2u<<20);CHECK(q.tryAllocBlock(1500*1024)==nullptr);q.setPressure(false);
        a=q.tryAllocBlock(1500*1024);CHECK(a);q.freeBlock(a);
    }
    {   // backpressure on chunks: the producer blocks at the budget until the consumer retires
        Queue q(3u<<20);std::atomic<bool> finished{false};const int N=5000;
        std::thread producer([&]{for(int i=0;i<N;++i)record(q,1,1000,i);q.publish();finished.store(true);});
        CHECK(waitFor([&]{return get(q.stats.backpressureWaits)>=1;}));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));CHECK(!finished.load());   // still blocked: nobody consumes
        for(int i=0;i<N;++i){auto* h=q.next(true);CHECK(h&&checkPayload(h+1,1000,i));q.retire(h);}
        producer.join();CHECK(finished.load()&&q.recordedSeq()==N&&get(q.stats.highWaterBytes)<=3u<<20&&get(q.stats.backpressureNs)>0);
    }
    {   // backpressure on blocks
        Queue q(6u<<20);std::atomic<bool> finished{false};std::atomic<int> got{0};
        std::thread producer([&]{for(int i=0;i<20;++i){Block* b=q.tryAllocBlock(900*1024);CHECK(b);b->used=8;fillPayload(b->data(),8,i);q.reserveWithBlock(7,0,b);q.commit();got.fetch_add(1);}q.publish();finished.store(true);});
        CHECK(waitFor([&]{return get(q.stats.backpressureWaits)>=1;}));
        std::this_thread::sleep_for(std::chrono::milliseconds(30));CHECK(!finished.load()&&got.load()<20);
        for(int i=0;i<20;++i){auto* h=q.next(true);CHECK(h&&checkPayload(Queue::blockOf(h)->data(),8,i));q.retire(h);}
        producer.join();CHECK(get(q.stats.blocksLive)==0&&get(q.stats.blockBytes)==0&&get(q.stats.blockAllocs)<=20);   // (the idle Block pool keeps at most 4 MiB, so reuse is partial)
    }
}
static void reuseAfterWarmup(){
    Queue q;std::uint64_t chunks=0,blocks=0;
    for(int round=0;round<4;++round){
        for(int i=0;i<700;++i)record(q,1,4000,i);
        Block* b=q.tryAllocBlock(1u<<20);CHECK(b);q.reserveWithBlock(2,0,b);q.commit();q.publish();
        while(auto* h=q.next(false))q.retire(h);
        if(round==1){chunks=get(q.stats.chunkAllocs);blocks=get(q.stats.blockAllocs);CHECK(chunks>=3);}   // warm-up: the first two frames
        else if(round>1)CHECK(get(q.stats.chunkAllocs)==chunks&&get(q.stats.blockAllocs)==blocks);   // no growth after warm-up
    }
    CHECK(get(q.stats.chunksLive)==1&&get(q.stats.blocksLive)==0&&get(q.stats.blockReuses)>=3);
}
static void counters(){
    Queue q;record(q,1,8,0);record(q,1,24,1);q.publish();
    CHECK(get(q.stats.commands)==2&&get(q.stats.bytes)==16+32&&get(q.stats.publishes)==1&&get(q.stats.highWaterDepth)==2);
    char line[600];CHECK(formatCounters(line,sizeof line,q.stats)>0&&std::strstr(line,"cmds=2"));
    CHECK(std::string(cmdName(Cmd::Sync))=="Sync"&&std::string(cmdName(Cmd::Device_Clear))=="Device::Clear"&&std::string(cmdName(Cmd::Count))=="?");
}
static void interruptAndEvents(){
    {Queue q;std::atomic<int> state{0};
     std::thread t([&]{CHECK(q.next(true)==nullptr);state.store(1);q.clearInterrupt();auto* h=q.next(true);CHECK(h&&h->id==9);state.store(2);q.retire(h);});
     std::this_thread::sleep_for(std::chrono::milliseconds(20));CHECK(state.load()==0);q.interrupt();CHECK(waitFor([&]{return state.load()==1;}));
     record(q,9,8,0);q.publish();t.join();CHECK(state.load()==2&&get(q.stats.consumerSleeps)>=1);}
    {Event e;CHECK(!e.wait(1).signaled);e.set();CHECK(e.wait(1).signaled&&!e.wait(1).signaled);   // auto-reset
     Event m(true);m.set();CHECK(m.wait(1).signaled&&m.wait(1).signaled);m.reset();CHECK(!m.wait(1).signaled);}
    {static int hooks;static bool sawFlag;hooks=0;sawFlag=false;pumpHook=[]{++hooks;sawFlag=inPumpedWait;};
     Event e;CHECK(!inPumpedWait);auto r=e.waitPumped(15);CHECK(!r.signaled&&r.ns>=10000000&&hooks>=1&&sawFlag&&!inPumpedWait);pumpHook=nullptr;
     e.set();CHECK(e.waitPumped(1000).signaled);}
}
// A shadow is memory the replay thread cannot free: registered shadows must not turn a producer within the queue budget into a
// serialized one (it used to wait for a full drain at every chunk).
static void producerNotSerializedByShadows(){
    Queue q;q.addShadowBytes(40<<20);const int N=4000;std::atomic<std::uint64_t> consumerNs{0};
    std::thread consumer([&]{const auto t0=nowNs();for(int i=0;i<N;++i){auto* h=q.next(true);CHECK(h);std::this_thread::sleep_for(std::chrono::microseconds(100));q.retire(h);}consumerNs.store(nowNs()-t0);});
    const auto t0=nowNs();for(int i=0;i<N;++i)record(q,1,1000,i);q.publish();const auto producerNs=nowNs()-t0;
    consumer.join();
    CHECK(get(q.stats.backpressureWaits)==0);   // 4 MiB in flight, 48 MiB budget: never blocked
    CHECK(producerNs<consumerNs.load()/2);       // recording ran well ahead of the slow replay
    q.addShadowBytes(-(40<<20));
    // a block that fits after a wait must be granted
    Queue b(4u<<20);std::atomic<int> got{0};
    std::thread consume2([&]{for(int i=0;i<8;++i){auto* h=b.next(true);CHECK(h);std::this_thread::sleep_for(std::chrono::milliseconds(2));b.retire(h);}});
    for(int i=0;i<8;++i){Block* blk=b.tryAllocBlock(1500u<<10);CHECK(blk);b.reserveWithBlock(2,0,blk);b.commit();b.publish();got.fetch_add(1);}
    consume2.join();CHECK(got.load()==8);
}
// A missed wake of a sleeping consumer would cost the 250 ms safety timeout: a ping-pong must never see one.
static void wakeHandshakeStress(){
    Queue q;std::atomic<int> acked{0};const int N=20000;
    std::thread consumer([&]{for(int i=0;i<N;++i){auto* h=q.next(true);CHECK(h);q.retire(h);acked.store(i+1,std::memory_order_release);}});
    std::uint64_t worst=0;
    for(int i=0;i<N;++i){
        if(i%7==0)std::this_thread::sleep_for(std::chrono::microseconds(150));   // let the consumer fall asleep
        const auto t0=nowNs();record(q,1,8,i);q.publish();
        while(acked.load(std::memory_order_acquire)<=i)std::this_thread::yield();
        const auto d=nowNs()-t0;if(d>worst)worst=d;
    }
    consumer.join();CHECK(worst<100000000ull);   // no round trip waited for a timeout
    // 0.3.196 (task 12): the same ping-pong through waitReplayed on a kFlagWaitTarget command, with retire() fencing only for flagged commands: no single WAIT may take the 50 ms timeout
    {Queue w;const int M=20000;std::thread cons([&]{for(int i=0;i<M+M/5;++i){auto* h=w.next(true);CHECK(h);w.retire(h);}});   // M flagged + M/5 unflagged (i%5==1)
     std::uint64_t worstWait=0;
     for(int i=0;i<M;++i){
         if(i%7==0)std::this_thread::sleep_for(std::chrono::microseconds(150));   // the consumer falls asleep after retiring the last waited command
         recordFlagged(w,1,8,i);const auto seq=w.recordedSeq();
         const auto t0=nowNs();w.waitReplayed(seq);const auto d=nowNs()-t0;if(d>worstWait)worstWait=d;
         if(i%5==1){record(w,2,8,i);w.publish();}   // an unflagged command in between: never waited for
     }
     w.publish();cons.join();CHECK(worstWait<40000000ull&&w.unflaggedWaits()==0);}   // no single wait took >= 40 ms
}
// 0.3.196 (task 12): wait scenarios of the lighter retire(). (a) Present-style: wait on an OLDER flagged command while the consumer keeps executing slow commands after it.
static void presentStyleWait(){
    Queue q;const int rounds=40,tail=30;std::atomic<int> run{0};
    std::thread cons([&]{for(int r=0;r<rounds;++r)for(int i=0;i<1+tail;++i){auto* h=q.next(true);CHECK(h);if(i>0)std::this_thread::sleep_for(std::chrono::milliseconds(2));q.retire(h);run.fetch_add(1);}});
    std::uint64_t worst=0;
    for(int r=0;r<rounds;++r){
        while(q.replayedSeq()<q.recordedSeq())std::this_thread::sleep_for(std::chrono::milliseconds(1));   // the previous round's tail has run: the flagged command is the next to execute
        recordFlagged(q,1,8,r);const auto seq=q.recordedSeq();
        for(int i=0;i<tail;++i)record(q,2,8,i);   // slow unflagged commands behind it
        q.publish();
        if(r%3==0)std::this_thread::sleep_for(std::chrono::microseconds(100*(r%7)));
        const auto t0=nowNs();q.waitReplayed(seq,WaitKind::Present);const auto d=nowNs()-t0;if(d>worst)worst=d;
        CHECK(q.replayedSeq()>=seq);
    }
    q.publish();cons.join();CHECK(worst<40000000ull&&q.unflaggedWaits()==0&&q.depth()==0);   // the tail alone is ~60 ms per round: the wake came at the flagged retire
}
// (b) the consumer retires the waited command and goes to sleep at once; (c) backpressure waits (chunk freed by advance(), and a drain by an unflagged last command).
static void retireThenSleepAndBackpressure(){
    {Queue q;const int N=3000;std::thread cons([&]{for(int i=0;i<N;++i){auto* h=q.next(true);CHECK(h);q.retire(h);if(i%3==0)std::this_thread::sleep_for(std::chrono::microseconds(300));}});   // idle at once: next(true) sleeps
     std::uint64_t worst=0;
     for(int i=0;i<N;++i){recordFlagged(q,1,8,i);const auto seq=q.recordedSeq();if(i%2)std::this_thread::sleep_for(std::chrono::microseconds(20*(i%9)));const auto t0=nowNs();q.waitReplayed(seq);const auto d=nowNs()-t0;if(d>worst)worst=d;}
     cons.join();CHECK(worst<40000000ull&&q.unflaggedWaits()==0);}
    {   // a chunk freed by the consumer's advance() wakes a producer blocked in backpressure
     Queue b(2u<<20);
     for(int i=0;i<4;++i)record(b,1,(std::uint32_t)MaxInlinePayload,i);   // 3 fill chunk 1, the 4th opens chunk 2: 2 MiB in flight
     b.publish();
     std::thread cons([&]{for(int i=0;i<4;++i){auto* h=b.next(true);CHECK(h);std::this_thread::sleep_for(std::chrono::milliseconds(3));b.retire(h);}});
     const auto t0=nowNs();Block* blk=b.tryAllocBlock(1u<<20);const auto d=nowNs()-t0;   // needs chunk 1 back: 1 MiB + 2 MiB in flight > 2 MiB until then
     cons.join();CHECK(blk&&d<40000000ull&&get(b.stats.backpressureWaits)>=1);b.freeBlock(blk);}
    {   // the drain: the consumer retires the LAST command (unflagged) and the producer, blocked on bytes only the drain makes irrelevant, must come out at once
     Queue b(2560u<<10);Block* held=b.tryAllocBlock(1u<<20);CHECK(held);   // 1 MiB of live Block + the open chunk
     record(b,1,64,0);b.publish();
     std::thread cons([&]{auto* h=b.next(true);CHECK(h);std::this_thread::sleep_for(std::chrono::milliseconds(5));b.retire(h);});
     const auto t0=nowNs();Block* blk=b.tryAllocBlock(1u<<20);const auto d=nowNs()-t0;   // over budget until drained; refused when it still does not fit
     cons.join();CHECK(d<40000000ull);if(blk)b.freeBlock(blk);b.freeBlock(held);}
}
// The idle backstop signals progress at most once per waited seq while the consumer spins (and once more, forced, before it sleeps).
static void backstopSignalsOncePerSeq(){
    Queue q;q.testArmWait(1);   // a producer 'waits' for seq 1 and never wakes
    std::thread cons([&]{auto* h=q.next(true);CHECK(h);q.retire(h);CHECK(q.next(true)==nullptr);});
    record(q,1,8,0);q.publish();
    CHECK(waitFor([&]{return q.replayedSeq()==1;}));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));   // the consumer spins ~50 us, then sleeps
    q.interrupt();cons.join();
    CHECK(q.backstopSignals()>=1&&q.backstopSignals()<=3);   // not one per 64-spin batch
}
// 0.3.200 (pipeline): retire() remembers the wait it signalled, so the spinning backstop does not signal the same seq again: only the forced pre-sleep one remains.
static void retireSignalRemembered(){
    Queue q;q.testArmWait(1);
    std::thread cons([&]{auto* h=q.next(true);CHECK(h);q.retire(h);CHECK(q.next(true)==nullptr);});
    record(q,1,8,0);q.publish();
    CHECK(waitFor([&]{return q.replayedSeq()==1;}));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    q.interrupt();cons.join();
    CHECK(q.backstopSignals()==1);   // (0.3.199: the spin loop signalled seq 1 again after retire did: 2)
}
// A sleeper wakes on the first automatic batch, even if the producer stops
// submitting. Explicit publication and dense traffic preserve ordered playback.
static void wakeOncePerSleep(){
    auto asleep=[](Queue& q){CHECK(waitFor([&]{return get(q.stats.consumerSleeps)>=1;}));std::this_thread::sleep_for(std::chrono::milliseconds(5));};
    {Queue q;std::thread cons([&]{auto* h=q.next(true);CHECK(h);q.retire(h);});
     asleep(q);for(int i=0;i<5;++i){record(q,1,8,i);q.publish();}
     cons.join();CHECK(q.wakeSignals()==1);while(auto* h=q.next(false))q.retire(h);}
    {Queue q;std::atomic<int> got{0};std::thread cons([&]{for(int i=0;i<(int)kAutoPublishCommands;++i){auto* h=q.next(true);CHECK(h);q.retire(h);got.fetch_add(1);}});
     asleep(q);for(int i=0;i<(int)kAutoPublishCommands;++i)record(q,1,8,i);q.publish(); // An early partial publication can leave a final short batch.
     CHECK(waitFor([&]{return got.load()==(int)kAutoPublishCommands;}));
     cons.join();CHECK(q.wakeSignals()>=1&&got.load()==(int)kAutoPublishCommands);}
    {Queue q;const int n=(int)kLazyWakeCommands;std::atomic<int> got{0};std::thread cons([&]{for(int i=0;i<n;++i){auto* h=q.next(true);CHECK(h);q.retire(h);got.fetch_add(1);}});
     asleep(q);const auto t0=nowNs();for(int i=0;i<n;++i)record(q,1,8,i);q.publish();
     CHECK(waitFor([&]{return got.load()==n;}));CHECK(nowNs()-t0<200000000ull&&q.wakeSignals()>=1);cons.join();}   // woken by the automatic publish, not by the 250 ms timeout
}
// A wait on a command that was not recorded with kFlagWaitTarget is caught (and, in a build without the check, rescued by the idle backstop / the 50 ms timeout).
static void unflaggedWaitIsCaught(){
    Queue q;std::thread cons([&]{for(int i=0;i<3;++i){auto* h=q.next(true);CHECK(h);q.retire(h);}});
    recordFlagged(q,1,8,0);const auto a=q.recordedSeq();record(q,2,8,1);const auto b=q.recordedSeq();recordFlagged(q,1,8,2);const auto c=q.recordedSeq();q.publish();
    q.waitReplayed(a);CHECK(q.unflaggedWaits()==0);q.waitReplayed(c);CHECK(q.unflaggedWaits()==0);q.waitReplayed(b);CHECK(q.unflaggedWaits()==1);   // the middle one is unflagged
    q.waitReplayed(0);CHECK(q.unflaggedWaits()==1);cons.join();
    // the flagged-only helpers of production are flagged: a Sync command and a Quiesce are what runSync/runTask record
    CHECK((kFlagWaitTarget&kFlagBlock)==0);
}
// The stream shares a 32-bit address space: the caps are 16 MiB each, a spike's idle chunks do not stay, and a quiet window returns the rest.
static void memoryCapsAndPools(){
    static_assert(BudgetBytes==(16u<<20)&&TextureShadowBudgetBytes==(16u<<20)&&ShadowBudgetBytes==(16u<<20),"the 16 MiB caps");
    static_assert(SnapshotPool::DefaultCap*sizeof(GameSnapshot)<=(1u<<20),"the snapshot pool reserves at most 1 MiB");
    static_assert(SnapshotPool::DefaultCap>=2*3+2,"2 frames x 3 triggers (FrameStart, World, Ui) in flight, plus slack");
    {SnapshotPool pool;std::vector<GameSnapshot*> held;for(std::size_t i=0;i<SnapshotPool::DefaultCap;++i){auto* x=pool.acquire();CHECK(x);held.push_back(x);}
     CHECK(pool.acquire()==nullptr&&pool.reservedBytes()<=(1u<<20));pool.release(held[0]);CHECK(pool.acquire()==held[0]);for(std::size_t i=1;i<held.size();++i)pool.release(held[i]);}
    // a spike of 12 chunks in flight: once consumed only kPoolMaxChunks stay pooled
    Queue q;const std::size_t base=q.reservedBytes();
    for(int i=0;i<12*3;++i)record(q,1,(std::uint32_t)MaxInlinePayload,i);   // 3 per chunk
    q.publish();CHECK(get(q.stats.chunksHeap)>=12);
    while(auto* h=q.next(false))q.retire(h);
    std::size_t chunks=0,blocks=0;q.poolState(chunks,blocks);CHECK(chunks==kPoolMaxChunks&&get(q.stats.chunksHeap)==kPoolMaxChunks+1);   // (+1: the chunk being written)
    // a quiet window returns the pool down to the reserve; a window that drew the pool down does not
    PoolTuner tuner;for(unsigned i=0;i<PoolTuner::kWindow-1;++i)tuner.sample(q);
    for(int i=0;i<4*3;++i)record(q,1,(std::uint32_t)MaxInlinePayload,i);   // the pool is used inside the window
    while(auto* h=q.next(false))q.retire(h);q.publish();
    {std::size_t mid=0,b=0;q.poolState(mid,b);(void)b;}
    tuner.sample(q);   // window closes: its minimum was 0 chunks, nothing trimmed
    std::size_t c2=0;q.poolState(c2,blocks);CHECK(c2>0);   // refilled by the retire above
    for(unsigned i=0;i<PoolTuner::kWindow;++i)tuner.sample(q);
    q.poolState(chunks,blocks);CHECK(chunks<=kReserveChunks&&q.reservedBytes()<base+(kReserveChunks+2)*ChunkBytes);
    // Blocks: pooled Blocks of a quiet window go too
    for(int i=0;i<3;++i){Block* b=q.tryAllocBlock(1u<<20);CHECK(b);q.freeBlock(b);}
    q.poolState(chunks,blocks);CHECK(blocks>0);
    for(unsigned i=0;i<2*PoolTuner::kWindow;++i)tuner.sample(q);
    q.poolState(chunks,blocks);CHECK(blocks==0&&get(q.stats.blockPoolBytes)==0);
    // trim() empties every idle pool and the accounting follows
    for(int i=0;i<3;++i){Block* b=q.tryAllocBlock(1u<<20);q.freeBlock(b);}q.trim();q.poolState(chunks,blocks);CHECK(chunks==0&&blocks==0&&get(q.stats.blockPoolBytes)==0);
}

static void spscStress(){
    Queue q;const std::uint64_t N=300000;
    std::thread consumer([&]{
        for(std::uint64_t i=0;i<N;++i){
            auto* h=q.next(true);CHECK(h&&h->id==1);
            const std::uint32_t n=h->size-8;CHECK(n>=8&&checkPayload(h+1,n>16?16:n,i));
            if(n>16){std::uint32_t tail;std::memcpy(&tail,reinterpret_cast<const unsigned char*>(h+1)+n-4,4);CHECK(tail==(std::uint32_t)(i^n));}
            q.retire(h);
        }
    });
    std::uint64_t r=1234567;
    for(std::uint64_t i=0;i<N;++i){
        r=mix(r);std::uint32_t n=8+std::uint32_t(r%200);if(r%97==0)n=8+std::uint32_t(r%30000);n=(n+7)&~7u;
        auto* p=static_cast<unsigned char*>(q.reserve(1,n,i%20011==0?kFlagWaitTarget:0));fillPayload(p,n>16?16:n,i);if(n>16){const std::uint32_t tail=(std::uint32_t)(i^n);std::memcpy(p+n-4,&tail,4);}q.commit();
        if(i%997==0)q.publish();
        if(i%20011==0){const auto seq=q.recordedSeq();q.waitReplayed(seq);CHECK(q.replayedSeq()>=seq);}
    }
    q.publish();consumer.join();CHECK(q.replayedSeq()==N&&q.depth()==0&&q.unflaggedWaits()==0);
}

// ---- generated code, game-facing methods through the macros ----
static void gameFacing(){
    ProxyDevice dev;TestTr tr;
    dev.SetRenderState((D3DRENDERSTATETYPE)7,9);CHECK(dev.observed==1);
    dev.SetDialogBoxMode(1);
    CHECK(!dev.q.next(false));   // plain records are not published yet
    dev.Clear(0,nullptr,1,2,3.0f,4);
    auto* h=dev.q.next(false);CHECK(h&&h->id==(std::uint16_t)Cmd::Device_SetRenderState);   // Clear published the lot
    gTrace.clear();
    while((h=dev.q.next(false))){CHECK(dispatchGenerated(h,tr));dev.q.retire(h);}
    CHECK(gTrace.size()==3&&gTrace[0]=="Device::SetRenderState 7.000000 9.000000 "&&gTrace[2].rfind("Device::Clear 0.000000 null ",0)==0);
    dev.BeginScene();CHECK(dev.q.next(false));h=dev.q.next(false);dev.q.retire(h);
    // get: answered locally, or a sync call
    IDirect3DSurface9* rt=nullptr;dev.answerYes=true;CHECK(dev.GetRenderTarget(0,&rt)==D3D_OK);CHECK(dev.answered==1&&!dev.q.next(false));
    dev.answerYes=false;
    {ReplayThread rp(dev.q,tr);gTrace.clear();
     CHECK(dev.GetRenderTarget(2,&rt)==5&&rt==(IDirect3DSurface9*)(uintptr_t)(0x5000+1+0x20000));
     DWORD passes=0;CHECK(dev.ValidateDevice(&passes)==5&&dev.TestCooperativeLevel()==5);
     D3DGAMMARAMP ramp;dev.GetGammaRamp(0,&ramp);   // a void sync call
     CHECK(gTrace.size()==4&&get(dev.q.stats.syncCalls)==4);
     rp.stop();}
    // receiver translation and the dead-proxy path
    Queue q2;TestTr t2;t2.dead.insert(0x1234);
    record_Texture_PreLoad(q2,(IDirect3DTexture9*)(uintptr_t)0x1234);record_Texture_PreLoad(q2,SelfOf<IDirect3DTexture9>::proxy());q2.publish();
    gTrace.clear();for(int i=0;i<2;++i){auto* x=q2.next(false);CHECK(x&&dispatchGenerated(x,t2));q2.retire(x);}
    CHECK(t2.skips==1&&gTrace.size()==1&&gTrace[0]=="Texture::PreLoad ");
    // an id the generated switch does not own (a hand-written command) is left to the caller
    {void* p=q2.reserve((std::uint16_t)Cmd::Present,0);(void)p;q2.commit();q2.publish();auto* x=q2.next(false);CHECK(x&&!dispatchGenerated(x,t2));q2.retire(x);}
    // an absurd count is dropped, not recorded
    {Queue q3;D3DRECT rects[1]={};record_Device_Clear(q3,100000,rects,0,0,0.f,0);CHECK(q3.recordedSeq()==0&&get(q3.stats.oversizeDrops)==1);}
}
static void nestedSync(){
    Queue q;
    inPumpedWait=true;CHECK(runSync(q,NORTHLIGHT_STREAM_TAG(Device_TestCooperativeLevel))==D3DERR_INVALIDCALL);inPumpedWait=false;
    CHECK(get(q.stats.nestedSyncs)==1&&q.recordedSeq()==0&&get(q.stats.syncCalls)==0);
    // a recorder entry made from the pump of a real sync wait never blocks on the replay thread
    TestTr tr;ReplayThread rp(q,tr);gSyncDelayMs=40;
    static HRESULT nested;static Queue* qq;qq=&q;nested=12345;
    pumpHook=[]{nested=runSync(*qq,NORTHLIGHT_STREAM_TAG(Device_TestCooperativeLevel));};
    CHECK(runSync(q,NORTHLIGHT_STREAM_TAG(Device_TestCooperativeLevel))==5);
    pumpHook=nullptr;gSyncDelayMs=0;CHECK(nested==D3DERR_INVALIDCALL&&get(q.stats.nestedSyncs)>=2);
    rp.stop();
}

static void nativeDrawPackets(){
    {
        // Only the ordinary DrawBatch shader path may carry the marker.
        std::array<unsigned,32> stack{};
        const auto read=[&](std::uintptr_t p){CHECK(p>=0x1000&&p<0x1080&&!(p&3));return stack[(p-0x1000)/4];};
        const auto matches=[&]{return NorthlightM2Draw::drawBatchFrame(0x1000,0x1080,read);};
        stack[0]=0x1020;stack[1]=0x6a36d1;
        stack[8]=0x1040;stack[9]=0x820610;stack[17]=0x823a88;
        CHECK(matches());
        for(unsigned i:{1u,9u,17u}){
            ++stack[i];CHECK(!matches());--stack[i];
        }
        for(unsigned bad:{0u,0x1000u,0x1020u,0x103fu,0x107cu,0xfffffffcu}){
            stack[8]=bad;CHECK(!matches());
        }
        stack[8]=0x1040;stack[9]=0x820d50;CHECK(!matches());
    }
    using NorthlightM2Draw::Range;
    Queue queue;TestTr tr;std::vector<NorthlightM2Draw::Section> sections;tr.nativeSections=&sections;
    std::vector<NorthlightAdtBounds::Evidence> bounds;tr.terrainBounds=&bounds;
    const Range first{0,0,3,2,1}, second{3,0,3,5,1};
    NorthlightM2Draw::Section section{11,12,13,4,5,first,true,99,127};
    record_Device_DrawIndexedPrimitive(queue,4,0,0,3,2,1,&section);
    section.model=22;section.range=second;section.auditedPalette=100;
    record_Device_DrawIndexedPrimitive(queue,4,0,0,3,0,1);
    NorthlightAdtBounds::Evidence terrain{{5,25,650},{38,58,660},127};
    record_Device_DrawIndexedPrimitive(queue,4,0,0,3,0,1,nullptr,&terrain);
    record_Device_DrawIndexedPrimitive(queue,4,3,0,3,5,1,&section);
    section.model=99;terrain.high[2]=0;queue.publish();
    NorthlightM2Draw::Scope outer(&section);
    NorthlightAdtBounds::Scope terrainOuter(&terrain);
    for(unsigned i=0;i<4;++i){
        auto* h=queue.next(false);CHECK(h&&dispatchGenerated(h,tr));queue.retire(h);
        CHECK(NorthlightM2Draw::current==&section);
        CHECK(NorthlightAdtBounds::current==&terrain);
    }
    CHECK(sections.size()==4&&sections[0].model==11&&sections[1].model==0&&sections[2].model==0&&sections[3].model==22);
    CHECK(sections[0].range==first&&sections[3].range==second);
    CHECK(sections[0].paletteAudited&&sections[0].producerFrame==127&&sections[0].auditedPalette==99&&sections[3].auditedPalette==100);
    CHECK(bounds.size()==4&&bounds[0].producerFrame==0&&bounds[1].producerFrame==0&&bounds[3].producerFrame==0);
    CHECK(bounds[2].producerFrame==127&&bounds[2].low[0]==5&&bounds[2].high[2]==660);
}

static void nativeParticleUploadRange(){
    using namespace NorthlightGx12340;
    std::array<std::uint32_t,64> stack{};
    const auto decode=[&](unsigned& used){
        return decodeParticleUpload(0x1000,0x1100,[&](std::uintptr_t at){return stack.at((at-0x1000)/4);},used);
    };
    stack[0]=0x1020;stack[1]=0x68face;
    stack[8]=0x1040;stack[9]=0x68fafc;stack[10]=0x7000;
    stack[16]=0x1060;stack[17]=0x6c490c;stack[18]=0x7000;stack[19]=864;
    stack[25]=0x6c4c80;
    unsigned used=0;
    CHECK(decode(used)&&used==864);
    stack[25]=0x6c4c41;stack[19]=ParticleUploadReservation;
    CHECK(decode(used)&&used==ParticleUploadReservation);
    stack[19]+=96;CHECK(!decode(used));
    stack[19]=400;CHECK(!decode(used));
    stack[19]=864;stack[25]=0;CHECK(!decode(used));
    stack[17]=0x6c4cbf;CHECK(!decode(used));
    stack[19]=0;CHECK(decode(used)&&used==0);
    stack[18]++;CHECK(!decode(used));
    stack[18]--;stack[0]=0x10fc;CHECK(!decode(used));
    stack[0]=0x1020;stack[9]++;CHECK(!decode(used));
}

#include "command_stream_targets.h"
#include "command_stream_scenarios.h"
#include "particle_texture_stream_scenarios.h"
#include "buffer_range_shadow_scenarios.h"

namespace NorthlightStream {
struct ReplayUploadTestAccess {
    static void drain(Replayer& r){r.loop();}
    static void batch(Replayer& r,const CommandHeader* h,bool skip=false){
        CHECK(!r.canGroup(h));
        r.skipping_=skip;
        r.replayM2(h);
        r.skipping_=false;
    }
    static void group(Replayer& r,const CommandHeader* h,std::uint16_t& last){
        CHECK(r.canGroup(h)&&!r.indexedLookahead());r.replayGroup(h,last);
    }
    static void modelGroup(Replayer& r,const CommandHeader* h,std::uint16_t& last){
        CHECK(r.canGroup(h)&&r.indexedLookahead());r.replayGroup<true>(h,last);
    }
    static bool lookahead(const Replayer& r){
        return r.indexedLookahead();
    }
    static void inlineUpload(Replayer& r,const CommandHeader* h){r.unlockBuffer(h);}
    static void upload(Replayer& r,ProxyBase* p,unsigned char value){
        r.writeBuffer(p,0,1,D3::kLockDiscard,&value);
    }
    static void destroy(Replayer& r,ProxyBase* p){
        p->pendingDestroy.store(1);
        p->use.store(0);
        r.destroy(p);
    }
};
}

static void modelGroupPlan(){
    using namespace NorthlightModelGroup;
    Packet a{};
    a.renderer=1;a.shared=2;a.data=3;a.element=4;a.effect=5;a.device=6;a.model=7;
    a.vs=8;a.ps=9;a.light=10;a.shadow=11;a.material=12;a.section=13;
    a.alpha=0x3f800000;a.color=14;a.flags=4;
    Packet b=a;
    b.element=15;b.section=16;b.combo=17;
    auto check=[&]{return plan(a,b,4,7,2,0,5,11);};
    CHECK(check()==Path::Material);
    b.alpha=0;CHECK(check()==Path::Lighting);
    a.alpha=b.alpha=0x7fc00000;CHECK(check()==Path::Lighting);
    a.alpha=b.alpha=0x3f800000;
    ++b.color;CHECK(check()==Path::Lighting);--b.color;
    for(auto field:{&Packet::light,&Packet::material,&Packet::model}){
        ++(b.*field);CHECK(check()==Path::Model);--(b.*field);
    }
    ++b.shadow;CHECK(check()==Path::Model);--b.shadow;
    for(auto field:{&Packet::renderer,&Packet::device,&Packet::data,&Packet::shared,&Packet::effect}){
        ++(b.*field);CHECK(check()==Path::Native);--(b.*field);
    }
    ++b.ps;CHECK(check()==Path::Native);--b.ps;
    ++b.vs;CHECK(check()==Path::Native);--b.vs;
    b.flags=0;CHECK(check()==Path::Native);b.flags=4;
    CHECK(plan(a,b,3,7,2,0,5,11)==Path::Native);
    CHECK(plan(a,b,4,8,2,0,5,11)==Path::Native);
    CHECK(plan(a,b,4,7,3,0,5,11)==Path::Native);
    CHECK(plan(a,b,4,7,2,1,5,11)==Path::Native);
    CHECK(plan(a,b,4,7,2,0,6,11)==Path::Native);
    CHECK(plan(a,b,4,7,2,0,5,12)==Path::Model);
    Geometry g;
    CHECK(!g.make(0,0,0,3)&&!g.make(0,5,0,3)&&!g.make(0,6,65535,2));
    CHECK(g.make(13,6,65534,2));
    NorthlightGx12340::Range out;
    volatile unsigned zeroStride=0;
    CHECK(!g.range([&](auto){return zeroStride;},out));
    CHECK(g.range([](auto x){return x==0xc5df88?100u:x==100+0x28bc?200u:x==224?10u:1u;},out));
    CHECK(out.base==0&&out.start==18&&out.triangles==2&&out.minimum==65534&&out.vertices==2);
    for(unsigned i=0;i<128;++i)CHECK(candidate(i)==(i%64>=16&&i%64<48));
}

static void concurrentDrawPackets(){
    // Exercise automatic and explicit publication, chunk rollover, and an
    // intermittently sleeping consumer. Every uploaded row must be immutable.
    Queue q;
    q.packDraws=true;
    constexpr unsigned records=90000;
    std::thread consumer([&]{
        unsigned seen=0;
        for(;;){
            const auto* packet=q.next(true);
            if(!packet)continue;
            if(packet->id==unsigned(Cmd::Stop)){q.retire(packet);break;}
            CHECK(packet->id==unsigned(Cmd::DrawPacket)&&packet->size<=Queue::DrawLimit);
            const auto* p=reinterpret_cast<const unsigned char*>(packet+1);
            const auto* end=reinterpret_cast<const unsigned char*>(packet)+packet->size;
            unsigned n=0;
            while(p<end){
                const auto* h=reinterpret_cast<const CommandHeader*>(p);
                CHECK(++n<=Queue::DrawOps&&h->id==unsigned(Cmd::Device_SetVertexShaderConstantF));
                CHECK(h->flags==(kDrawRows|(seen%128))&&h->size==sizeof(*h)+16*(1+seen%64));
                const auto* data=reinterpret_cast<const float*>(h+1);
                CHECK(data[0]==float(seen)&&data[4*(1+seen%64)-1]==-float(seen));
                p+=h->size;++seen;
            }
            CHECK(n&&p==end);
            q.retire(packet);
        }
        CHECK(seen==records);
    });
    float rows[256]{};
    for(unsigned i=0;i<records;++i){
        const unsigned n=1+i%64;
        rows[0]=float(i);rows[4*n-1]=-float(i);
        record_Device_SetVertexShaderConstantF(q,i%128,rows,n);
        if(i%71==31)q.publish();
    }
    q.reserve(std::uint16_t(Cmd::Stop),0);q.commit();q.publish();
    consumer.join();
    CHECK(q.depth()==0&&q.draws.ops==records&&q.recordedSeq()==q.draws.packets+1);
}

static void sceneDrawPackets(){
    // Exercise the real recorders, consumer loop and retire path. Compare
    // individual row values and interleaved model/quad order in both modes.
    struct Backend:TargetDevice {
        std::vector<unsigned> calls;
        HRESULT SetRenderState(D3DRENDERSTATETYPE,DWORD v) override{
            calls.push_back(v);return D3D_OK;
        }
        HRESULT SetVertexShaderConstantF(UINT reg,const float* data,UINT count) override{
            CHECK(reg==254&&count==2&&data[0]==3.f&&data[7]==-9.f);
            calls.push_back(reg);return D3D_OK;
        }
        HRESULT SetPixelShaderConstantF(UINT reg,const float* data,UINT count) override{
            CHECK(reg==1&&count==1&&data[3]==6.f);
            calls.push_back(reg);return D3DERR_INVALIDCALL;
        }
        HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type,INT base,UINT min,UINT n,UINT start,UINT count) override{
            CHECK(type==D3DPT_TRIANGLELIST&&n==8);
            if(start)CHECK(start==7&&min==4&&base==-4&&count==2);
            else CHECK(!min&&base==16&&count==4);
            calls.push_back(start);return D3D_OK;
        }
    };
    for(bool enabled:{false,true}){
        Backend backend;
        StreamCore core;core.target=core.ext=&backend;
        MirrorGate gate;CHECK(gate.setExclusive(true));
        Replayer replay(core);replay.packetGate=&gate;
        auto& q=core.q;
        CHECK(!q.packDraws);
        q.packDraws=enabled;
        float rows[]={3.f,4.f,5.f,6.f,0.f,0.f,0.f,-9.f};
        record_Device_SetRenderState(q,(D3DRENDERSTATETYPE)7,42);
        record_Device_SetVertexShaderConstantF(q,254,rows,2);
        record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,-4,4,8,7,2);
        CHECK(q.recordedSeq()==(enabled?1u:3u));
        q.publish();
        record_Device_SetPixelShaderConstantF(q,1,rows,1);
        rows[0]=rows[3]=rows[7]=0;
        record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,16,0,8,0,4);
        // Even a zero-payload boundary must end the current packet.
        q.reserve((std::uint16_t)Cmd::Nop,0,kFlagWaitTarget);q.commit();
        std::vector<unsigned> expected{42,254,7,1,0};
        for(unsigned i=0;i<Queue::DrawOps+1;++i){
            record_Device_SetRenderState(q,(D3DRENDERSTATETYPE)7,300+i);
            expected.push_back(300+i);
        }
        CHECK(q.draws.packets==(enabled?4u:0u)&&q.draws.rows==(enabled?2u:0u));
        CHECK(q.draws.indexed==(enabled?2u:0u)&&q.draws.quads==unsigned(enabled));
        CHECK(q.recordedSeq()==(enabled?5u:expected.size()+1));
        q.reserve((std::uint16_t)Cmd::Stop,0);q.commit();q.publish();
        ReplayUploadTestAccess::drain(replay);
        CHECK(backend.calls==expected&&core.replayFailure.load()&&get(q.stats.replayFailures)==1);
        CHECK(q.replayedSeq()==q.recordedSeq()&&q.depth()==0);
    }
}

static void nativeM2Runs(){
    struct Backend:TargetDevice {
        std::vector<unsigned> calls;
        HRESULT SetVertexShaderConstantF(UINT first,const float* data,UINT count) override{
            CHECK(count==2&&data[0]==3.f&&data[7]==-9.f);
            calls.push_back(first);
            return D3D_OK;
        }
        HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type,INT base,UINT min,UINT n,UINT start,UINT count) override{
            CHECK(type==D3DPT_TRIANGLELIST&&base==-4&&min==4&&n==8&&count==2);
            calls.push_back(start);
            return D3D_OK;
        }
    } backend;
    StreamCore core;core.target=core.ext=&backend;
    Replayer replay(core);
    auto& q=core.q;
    constexpr auto alpha=kFlagM2Run|kFlagBatchAlpha;
    M2Batch::Draw draw{D3DPT_TRIANGLELIST,-4,4,8,7,2};
    float data[]={3,4,5,6,0,0,0,-9};
    float mirror[8]={};
    CHECK(!M2Batch::upload(q,alpha,31,data,2,mirror));
    CHECK(mirror[0]==0&&mirror[7]==0);
    CHECK(!M2Batch::record(q,draw,alpha));
    CHECK(!M2Batch::upload(q,alpha,31,nullptr,2));
    CHECK(!M2Batch::upload(q,alpha,255,data,2));
    CHECK(!M2Batch::upload(q,alpha,31,data,0));
    CHECK(M2Batch::upload(q,alpha,31,data,2,mirror));
    CHECK(!std::memcmp(data,mirror,sizeof data));
    CHECK(M2Batch::record(q,draw,alpha));
    CHECK(M2Batch::upload(q,alpha,254,data,2));
    CHECK(q.recordedSeq()==1&&get(q.stats.commands)==1);
    q.publish();
    CHECK(!M2Batch::upload(q,alpha,31,data,2));
    auto* head=q.next(false);
    const unsigned size=head->size;
    CHECK(size==get(q.stats.bytes));
    CHECK(!M2Batch::record(q,draw,alpha));
    CHECK(head->size==size);
    unsigned windows=0;
    replay.indexedPair=[&](bool open,bool mixed,bool ranges){
        CHECK(!ranges&&!mixed);
        if(open)++windows;
        return false;
    };
    data[0]=0.f;
    ReplayUploadTestAccess::batch(replay,head);
    CHECK(windows==1&&backend.calls==std::vector<unsigned>({7,31,7,254}));
    q.retire(head);
    draw.startIndex=11;
    CHECK(M2Batch::record(q,draw,alpha));
    CHECK(!M2Batch::record(q,draw,kFlagM2Run));
    record_Device_EndScene(q);
    CHECK(!M2Batch::record(q,draw,kFlagM2Run));
    data[0]=3.f;
    CHECK(M2Batch::upload(q,kFlagM2Run,0,data,2));
    q.publish();
    while((head=q.next(false))){
        if(head->flags&kFlagM2Run)ReplayUploadTestAccess::batch(replay,head,q.replayedSeq()==4);
        q.retire(head);
    }
    CHECK(backend.calls==std::vector<unsigned>({7,31,7,254,7,11,11,0}));
    CHECK(windows==1&&get(q.stats.skippedCommands)==1&&q.depth()==0);
    CHECK(!M2Batch::record(q,draw,kFlagM2Run));
    float bank[1024]={};
    for(unsigned i=0;i<3;++i)CHECK(M2Batch::upload(q,kFlagM2Run,0,bank,256));
    CHECK(!M2Batch::upload(q,kFlagM2Run,0,bank,256));
    q.publish();q.retire(q.next(false));
    q.reserve(M2Batch::Id,8,kFlagWaitTarget);q.commit();
    CHECK(!q.extendInline(M2Batch::Id,kFlagWaitTarget,64,8,[](void*){CHECK(false);}));
    q.publish();q.retire(q.next(false));
    CHECK(q.depth()==0);
    // Lookahead remains inside the replay gate until the last matching
    // draw, even when the ordinary 24-command limit falls in the run.
    MirrorGate gate;CHECK(gate.setExclusive(true));
    replay.packetGate=&gate;
    for(bool models:{false,true})for(unsigned n:{2u,3u,4u}){
        unsigned opens=0,closes=0;
        replay.groupModels=&models;
        replay.indexedPair=[&](bool open,bool mixed,bool ranges){
            CHECK(!mixed&&!ranges);
            if(open)++opens;else ++closes;
            return true;
        };
        backend.calls.clear();
        for(unsigned j=0;j<n;++j)
            record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,-4,4,8,7,2);
        record_Device_EndScene(q);q.publish();
        std::uint16_t last=0;
        ReplayUploadTestAccess::modelGroup(replay,q.next(false),last);
        CHECK(opens==unsigned(!models||n>=4)&&closes==opens&&backend.calls.size()==n);
        auto* end=q.next(false);
        CHECK(end&&end->id==unsigned(Cmd::Device_EndScene));q.retire(end);
        replay.groupModels=nullptr;
    }
    for(bool accept:{true,false}){
        unsigned opens=0,closes=0;
        backend.calls.clear();
        replay.indexedPair=[&](bool open,bool mixed,bool ranges){
            CHECK(MirrorGuard::heldByThisThread(gate)&&!ranges);
            if(open){CHECK(mixed&&backend.calls.empty());++opens;return accept;}
            CHECK(backend.calls.size()==27);++closes;return true;
        };
        for(unsigned j=0;j<14;++j){
            if(j)record_Device_SetVertexShaderConstantF(q,10,data,2);
            record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,-4,4,8,7,2);
        }
        record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,-4,4,8,11,2);
        record_Device_EndScene(q);q.publish();
        std::uint16_t last=0;
        ReplayUploadTestAccess::modelGroup(replay,q.next(false),last);
        CHECK(opens==1&&closes==unsigned(accept)&&!MirrorGuard::heldByThisThread(gate));
        CHECK(backend.calls.size()==(accept?27u:24u));
        while((head=q.next(false))){
            if(head->id==unsigned(Cmd::Device_EndScene)){q.retire(head);break;}
            replay.indexedPair=[](bool,bool,bool){return false;};
            ReplayUploadTestAccess::modelGroup(replay,head,last);
        }
        CHECK(backend.calls.size()==28&&backend.calls.back()==11&&q.depth()==0);
        for(unsigned j=0;j<27;++j)CHECK(backend.calls[j]==(j%2?10u:7u));
    }
}

static void nativeReplayGroups(){
    struct Backend:TargetDevice {
        MirrorGate gate;
        unsigned writes=0;
        bool allowPair=false;
        HRESULT SetRenderState(D3DRENDERSTATETYPE s,DWORD v) override{
            CHECK(MirrorGuard::heldByThisThread(gate)&&v==++writes);
            if(writes==4)allowPair=true;
            return TargetDevice::SetRenderState(s,v);
        }
    } backend;
    StreamCore core;core.target=core.ext=&backend;
    Replayer replay(core);replay.packetGate=&backend.gate;
    CHECK(backend.gate.setExclusive(true));
    auto& q=core.q;
    for(unsigned i=1;i<=29;++i)record_Device_SetRenderState(q,(D3DRENDERSTATETYPE)7,i);
    record_Device_EndScene(q);
    q.publish();
    struct Work {Backend* target;std::atomic<bool> posted{false};} work{&backend};
    std::thread poster([&]{
        q.runExpress([](void* arg){
            auto& target=*static_cast<Work*>(arg)->target;
            CHECK(!MirrorGuard::heldByThisThread(target.gate)&&target.writes==2);
        },&work,nullptr,ExpressKind::Query,nullptr,2,[](void* arg){static_cast<Work*>(arg)->posted=true;});
    });
    while(!work.posted.load())std::this_thread::yield();
    std::uint16_t last=kExpressIdle;
    for(unsigned count:{2u,4u,28u,29u}){
        ReplayUploadTestAccess::group(replay,q.next(false),last);
        CHECK(!MirrorGuard::heldByThisThread(backend.gate)&&backend.writes==count);
        CHECK(q.replayedSeq()==count&&last==unsigned(Cmd::Device_SetRenderState));
        if(count==2){
            CHECK(q.expressDue());q.serveExpress(last);poster.join();
            replay.indexedPair=[](bool,bool,bool){return false;};
            CHECK(ReplayUploadTestAccess::lookahead(replay));
            replay.indexedPairAllowed=&backend.allowPair;
        }
        if(count==4){
            CHECK(ReplayUploadTestAccess::lookahead(replay));
            backend.allowPair=false;
        }
    }
    const auto* barrier=q.next(false);
    CHECK(barrier&&barrier->id==unsigned(Cmd::Device_EndScene));q.retire(barrier);
    CHECK(q.depth()==0&&!get(q.stats.replayFailures));
}

static void packedInstanceWindows(){
    // Exercise compact float constants, adjacent short runs, a change
    // of index range, a pixel-state barrier and an explicit publication.
    struct Backend:TargetDevice{
        unsigned draws=0,uploads=0;
        HRESULT SetVertexShaderConstantF(UINT,const float*,UINT) override{++uploads;return D3D_OK;}
        HRESULT SetPixelShaderConstantF(UINT,const float*,UINT) override{++uploads;return D3D_OK;}
        HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE,INT,UINT,UINT,UINT,UINT) override{
            ++draws;return D3D_OK;
        }
    };
    for(bool allowed:{false,true})for(bool accept:{false,true}){
        Backend backend;
        StreamCore core;core.target=core.ext=&backend;
        MirrorGate gate;CHECK(gate.setExclusive(true));
        Replayer replay(core);replay.packetGate=&gate;
        replay.packetInstances=true;
        replay.indexedPairAllowed=&allowed;
        unsigned active=0,opens=0,closes=0;
        replay.indexedPair=[&](bool open,bool mixed,bool ranges){
            CHECK(!ranges&&MirrorGuard::heldByThisThread(gate));
            if(open){
                CHECK(!active&&opens<2);
                CHECK(mixed==(opens==0)&&backend.draws==(opens?6u:0u));
                ++opens;if(accept)active=1;
                return accept;
            }
            CHECK(active&&backend.draws==(closes?13u:6u));
            ++closes;active=0;return true;
        };
        auto& q=core.q;
        q.packDraws=true;
        auto dip=[&](unsigned start){record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,0,0,8,start,2);};
        float data[16]{};
        dip(0);
        record_Device_SetVertexShaderConstantF(q,31,data,4);
        dip(0);
        record_Device_SetVertexShaderConstantF(q,9,data,1);
        for(int i=0;i<4;++i)dip(0);
        dip(3);
        record_Device_SetVertexShaderConstantF(q,32,data,1);
        for(int i=0;i<6;++i)dip(3);
        record_Device_SetPixelShaderConstantF(q,0,data,1);
        // Two short runs would pass the six-instance threshold if the
        // scanner crossed a packet boundary. Neither may open a palette.
        for(int i=0;i<5;++i)dip(3);
        q.publish();
        for(int i=0;i<5;++i)dip(3);
        q.reserve(std::uint16_t(Cmd::Stop),0);q.commit();q.publish();
        ReplayUploadTestAccess::drain(replay);
        CHECK(!active&&opens==(allowed?2u:0u)&&closes==(accept?opens:0u));
        CHECK(backend.draws==23&&backend.uploads==4&&!q.depth());
    }
}

static void sceneParticlePackets(){
    struct Backend:TargetDevice {
        TVertexBuffer* buffer=nullptr;
        unsigned draws=0;
        HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE,INT,UINT,UINT,UINT,UINT) override{
            ++draws;
            CHECK(buffer->mem[95]==0&&buffer->mem[192]==0);
            for(unsigned n=96;n<192;++n)CHECK(buffer->mem[n]==draws);
            return D3D_OK;
        }
    } backend;
    StreamCore core;core.target=core.ext=&backend;core.reg.rawOf=[](IUnknown* p,Kind){return p;};
    Replayer replay(core);
    auto& q=core.q;
    constexpr unsigned usage=D3::kUsageDynamic|D3::kUsageWriteOnly;
    auto* v=new StreamVertexBuffer(&core,512,usage,0,D3::kPoolDefault,false);
    CreateArgs vc{v,{512,usage,0,D3::kPoolDefault},0};
    CHECK(replay.createNow(vc,Cmd::CreateVertexBuffer,nullptr)==D3D_OK);
    backend.buffer=static_cast<TVertexBuffer*>(v->inner);
    q.packDraws=true;
    unsigned char bytes[96];
    for(unsigned n=1;n<=3;++n){
        std::memset(bytes,int(n),sizeof bytes);
        recordInlineVertices(q,{v,96,sizeof bytes,D3::kLockNoOverwrite,1},bytes,n!=3);
        std::memset(bytes,0,sizeof bytes);
        record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,4,0,4,0,2);
    }
    CHECK(q.recordedSeq()==4&&q.draws.uploads==2&&q.draws.quads==3);
    q.reserve((std::uint16_t)Cmd::Stop,0);q.commit();q.publish();
    ReplayUploadTestAccess::drain(replay);
    CHECK(backend.draws==3&&!get(q.stats.replayFailures)&&q.depth()==0);
    ReplayUploadTestAccess::destroy(replay,v);
}

static void nativeQuadUploads(){
    enum Mode {Join,Off,MissingDraw,WrongBase,IndexGap,Discard,Barrier,RejectVertices,RejectIndices};
    for(Mode mode:{Join,Off,MissingDraw,WrongBase,IndexGap,Discard,Barrier,RejectVertices,RejectIndices}){
        StreamCore core;TargetDevice backend;core.target=core.ext=&backend;core.reg.rawOf=[](IUnknown* p,Kind){return p;};
        Replayer replay(core);replay.quadUploads=mode!=Off;
        auto& q=core.q;
        constexpr unsigned usage=D3::kUsageDynamic|D3::kUsageWriteOnly;
        auto* v=new StreamVertexBuffer(&core,512,usage,0,D3::kPoolDefault,false);
        auto* i=new StreamIndexBuffer(&core,128,usage,101,D3::kPoolDefault,false);
        CreateArgs vc{v,{512,usage,0,D3::kPoolDefault},0},ic{i,{128,usage,101,D3::kPoolDefault},0};
        CHECK(replay.createNow(vc,Cmd::CreateVertexBuffer,nullptr)==D3D_OK);
        CHECK(replay.createNow(ic,Cmd::CreateIndexBuffer,nullptr)==D3D_OK);
        auto* vertices=static_cast<TVertexBuffer*>(v->inner);
        auto* indices=static_cast<TIndexBuffer*>(i->inner);
        gKnobs.rejectUploadSize.store(mode==RejectVertices?192:mode==RejectIndices?24:0);
        auto put=[&](ProxyBase* p,unsigned off,unsigned size,unsigned flags,unsigned tag){
            auto* a=static_cast<UnlockBufferArgs*>(q.reserve(unsigned(Cmd::UnlockBuffer),sizeof(UnlockBufferArgs)+size));
            *a={p,off,size,flags,1};std::memset(a+1,int(tag),size);q.commit();
        };
        for(unsigned j=1;j<=2;++j){
            put(v,j*96,96,mode==Discard&&j==2?D3::kLockDiscard:D3::kLockNoOverwrite,10+j);
            const unsigned at=j*12+(j==2&&mode==IndexGap?2:0);
            put(i,at,12,D3::kLockNoOverwrite,20+j);
            record_Device_SetRenderState(q,(D3DRENDERSTATETYPE)7,0);
            if(j==1||mode!=MissingDraw)
                record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,INT(4*j)+(j==1&&mode==WrongBase),0,4,at/2,2);
            if(j==1&&mode==Barrier)record_Device_EndScene(q);
        }
        q.publish();
        unsigned draws=0;
        while(const auto* h=q.next(false)){
            if(h->id==unsigned(Cmd::UnlockBuffer))ReplayUploadTestAccess::inlineUpload(replay,h);
            if(h->id==unsigned(Cmd::Device_DrawIndexedPrimitive)){
                ++draws;
                CHECK(vertices->mem[draws*96]==10+draws&&indices->mem[draws*12+(draws==2&&mode==IndexGap?2:0)]==20+draws);
            }
            q.retire(h);
        }
        CHECK(draws==(mode==MissingDraw?1u:2u)&&!get(q.stats.replayFailures));
        CHECK(vertices->lockSize==((mode==Join||mode==RejectIndices)?192u:96u));
        CHECK(indices->lockSize==(mode==Join?24u:12u));
        CHECK(vertices->mem[95]==0&&vertices->mem[191]==11&&vertices->mem[287]==12&&vertices->mem[288]==0);
        gKnobs.rejectUploadSize.store(0);
        ReplayUploadTestAccess::destroy(replay,v);ReplayUploadTestAccess::destroy(replay,i);
    }
}

static void nativeVertexBackingReuse(){
    struct Fence : TQuery {
        unsigned issues=0,polls=0;
        bool ready=false;
        HRESULT Issue(DWORD flags) override{CHECK(flags==D3::kIssueEnd);++issues;ready=false;return D3D_OK;}
        HRESULT GetData(void* data,DWORD size,DWORD flags) override{
            CHECK(!flags&&size==sizeof(BOOL));++polls;
            if(!ready)return S_FALSE;
            *static_cast<BOOL*>(data)=1;
            return S_OK;
        }
    };
    struct Backend : TargetDevice {
        Fence* fence=nullptr;
        struct Binding {IDirect3DVertexBuffer9* buffer=nullptr;UINT offset=0,stride=0;} streams[2];
        HRESULT GetDeviceCaps(D3DCAPS9* caps) override{*caps={};caps->MaxStreams=2;return D3D_OK;}
        HRESULT CreateQuery(D3DQUERYTYPE type,IDirect3DQuery9** out) override{
            CHECK(type==D3DQUERYTYPE_EVENT);fence=new Fence;*out=fence;return D3D_OK;
        }
        HRESULT SetStreamSource(UINT stream,IDirect3DVertexBuffer9* vb,UINT offset,UINT stride) override{
            CHECK(stream<2);streams[stream]={vb,offset,stride};return D3D_OK;
        }
        HRESULT GetStreamSource(UINT stream,IDirect3DVertexBuffer9** out,UINT* offset,UINT* stride) override{
            CHECK(stream<2);const auto& b=streams[stream];*out=b.buffer;*offset=b.offset;*stride=b.stride;
            if(*out)(*out)->AddRef();
            return D3D_OK;
        }
    } backend;
    StreamCore core;core.target=core.ext=&backend;core.reg.rawOf=[](IUnknown* p,Kind){return p;};
    Replayer replay(core);
    replay.prepareVertexReuse=[](IDirect3DVertexBuffer9*,UINT,UINT,DWORD){return true;};
    constexpr unsigned size=(sizeof(void*)==4?16u:32u)<<20,usage=D3::kUsageDynamic|D3::kUsageWriteOnly;
    replay.canReserveVertex=[](UINT){return false;};
    auto* limited=new StreamVertexBuffer(&core,size,usage,0,D3::kPoolDefault,false);
    CreateArgs limitedCreate{limited,{size,usage,0,D3::kPoolDefault},0};
    CHECK(replay.createNow(limitedCreate,Cmd::CreateVertexBuffer,nullptr)==D3D_OK&&!backend.fence);
    ReplayUploadTestAccess::destroy(replay,limited);
    replay.canReserveVertex=nullptr;
    auto* proxy=new StreamVertexBuffer(&core,size,usage,0,D3::kPoolDefault,false);
    CreateArgs create{proxy,{size,usage,0,D3::kPoolDefault},0};
    CHECK(replay.createNow(create,Cmd::CreateVertexBuffer,nullptr)==D3D_OK);
    auto* first=static_cast<TVertexBuffer*>(proxy->inner);
    CHECK(backend.SetStreamSource(0,first,12,24)==D3D_OK);
    CHECK(backend.SetStreamSource(1,first,36,48)==D3D_OK);
    const auto upload=[&](unsigned char value){
        ReplayUploadTestAccess::upload(replay,proxy,value);
        auto* current=static_cast<TVertexBuffer*>(proxy->inner);
        CHECK(current->mem[0]==value&&core.reg.findInner(current)==proxy);
        CHECK(backend.streams[0].buffer==current&&backend.streams[0].offset==12&&backend.streams[0].stride==24);
        CHECK(backend.streams[1].buffer==current&&backend.streams[1].offset==36&&backend.streams[1].stride==48);
        return current;
    };
    auto* second=upload(11);
    CHECK(first!=second&&core.reg.findInner(first)==nullptr&&backend.fence->issues==1);
    CHECK(upload(22)==second&&first->mem[0]==0&&backend.fence->issues==1&&backend.fence->polls==1);
    backend.fence->ready=true;
    CHECK(upload(33)==first&&second->mem[0]==22&&backend.fence->issues==2&&backend.fence->polls==2);
    auto* block=new StreamStateBlock(&core);
    CreateArgs capture{block,{1},0}; // D3DSBT_ALL captures the current stream binding.
    CHECK(replay.createNow(capture,Cmd::CreateStateBlock,nullptr)==D3D_OK);
    CHECK(upload(44)==first);
    ReplayUploadTestAccess::destroy(replay,block);
    ReplayUploadTestAccess::destroy(replay,proxy);
    std::puts("PASS native vertex backing: stable stream offsets, pending EVENT fallback, exact bytes and state-block binding");
}

int main(int argc,char** argv){
    modelGroupPlan();
    nativeDrawPackets();
    nativeParticleUploadRange();
    if(argc==1||std::string(argv[1])=="coalesceduploads"){nativeQuadUploads();nativeReplayGroups();nativeM2Runs();sceneDrawPackets();sceneParticlePackets();packedInstanceWindows();}
    if(argc==1||std::string(argv[1])=="vertexpool")nativeVertexBackingReuse();
    if(argc>1&&std::string(argv[1])=="vertexpool")return 0;
    if(argc==1||std::string(argv[1])=="particlewindows")orderedParticleWindows();
    if(argc>1&&std::string(argv[1])=="particlewindows"){std::puts("PASS ordered particle replay windows and barriers");return 0;}
    if(argc>1&&std::string(argv[1])=="coalesceduploads"){coalescedBufferUploads();std::puts("PASS adjacent buffer uploads and exact fallback");return 0;}
    if(argc>1&&std::string(argv[1])=="rangeshadow"){bufferRangeShadowModel();oversizedBufferRangeShadows();oversizedBufferPumpedWrite();return 0;}
    if(argc>1&&std::string(argv[1])=="memorypressure"){pressureKeepsShadows();syncStormDetector();std::puts("PASS pressure shadows and sync-storm attribution");return 0;}
    if(argc>1&&std::string(argv[1])=="imageunlock"){shadowedImageUnlockWithoutBlock();return 0;}
#if !__has_feature(thread_sanitizer)
    if(argc>1&&std::string(argv[1])=="allocationrecovery"){allocationRecovery();return 0;}
    if(argc==1)allocationRecovery();
#endif
    if(argc>1&&std::string(argv[1])=="effecthooks"){effectHookReplay();return 0;}
    if(argc>1&&std::string(argv[1])=="materialtextures"){materialTextureStream();return 0;}
    if(argc>1&&std::string(argv[1])=="particletextures"){particleTextureStream();return 0;}
    if(argc>1&&std::string(argv[1])=="sparseresources"){sparseResourcePublications();std::puts("PASS sparse create/upload publication, exact bytes and no sync calls");return 0;}
    const bool threadsOnly=argc>1&&std::string(argv[1])=="threads";
    concurrentDrawPackets();spscStress();wakeHandshakeStress();presentStyleWait();retireThenSleepAndBackpressure();unflaggedWaitIsCaught();backstopSignalsOncePerSeq();retireSignalRemembered();wakeOncePerSleep();memoryCapsAndPools();producerNotSerializedByShadows();
    budgetRules();interruptAndEvents();publishRules();nestedSync();
    generatedSyncCases();
    if(!threadsOnly){
        orderingAcrossChunks();blocksAndInline();reuseAfterWarmup();counters();generatedRecordCases();gameFacing();sparseResourcePublications();bufferRangeShadowModel();oversizedBufferRangeShadows();oversizedBufferPumpedWrite();
    }
    streamTests(threadsOnly);
    if(!threadsOnly){particleTextureStream();materialTextureStream();}
    std::puts("test_command_stream: all passed");
    return 0;
}
