// 0.3.200 (jobs): native test of job_system.h (built by test_job_system.py at -O2, ASan+UBSan and TSan).
#define NORTHLIGHT_TEST_JOB_WRAP 1
#include "job_system.h"
#include "parallel_ranges.h"
#include "replay_worker_budget.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <thread>
#include <vector>

#ifndef NORTHLIGHT_TEST_TSAN
static std::atomic<long> allocations{0};
void* operator new(std::size_t n){allocations.fetch_add(1,std::memory_order_relaxed);if(void* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
#endif

using NorthlightJobs::System;using NorthlightJobs::Counter;
struct Add {std::atomic<long>* sum;long value;void operator()(){sum->fetch_add(value,std::memory_order_relaxed);}};

// The static builder and replay can each run the other's ranges while waiting.
static void concurrentOwners(unsigned workers){
    using namespace NorthlightJobs;
    System s;assert(s.startWithWorkers(workers)&&s.workers()==workers);
    Counter held,full;
    std::atomic<unsigned> arrived{0};
    std::atomic<bool> release{false},blocked{false},helped{false};
    auto hold=[&]{++arrived;while(!release.load())std::this_thread::yield();};
    for(unsigned i=0;i<workers;++i)assert(s.kick(held,hold));
    while(arrived!=workers)std::this_thread::yield();
    std::atomic<long> sum{0};Add add{&sum,1};
    for(unsigned i=0;i<Capacity;++i)assert(s.kick(full,add));

    auto owner=[&](unsigned role){
#if defined(_WIN32) && defined(__i386__) && defined(__SSE2__)
        // Mask exceptions, with distinct rounding, precision and FTZ per submitter.
        const unsigned short cw=role?0x067f:0x0b7f;
        const unsigned csr=role?0xbf81u:0x5f81u;
        // Seed masked invalid flags in both units before borrowing another mode.
        asm volatile("fnclex; fldcw %0; fldz; fldz; fdivp; fstp %%st(0)"::"m"(cw):"memory","st","st(1)");
        _mm_setcsr(csr);
        const auto mode=FloatMode::current();
#endif
        const auto thread=std::this_thread::get_id();
        auto batch=[&](unsigned pass){
            const unsigned count=257-pass%31;
            unsigned output[257]={},attempts=0,foreign=0;
            auto work=[&](size_t first,size_t end){
                assert(first<end&&end<=count);
#if defined(_WIN32) && defined(__i386__) && defined(__SSE2__)
                assert(FloatMode::current()==mode);
                const unsigned short dirty=0x037f;
                asm volatile("fldcw %0"::"m"(dirty):"memory");
                _mm_setcsr(0x1f80);
#endif
                if(!pass&&!role){
                    // The first caller is busy. The second caller must help it
                    // before reaching its own ranges at the back of the FIFO.
                    if(!first){blocked=true;while(!helped.load())std::this_thread::yield();}
                    else if(end==count){
                        if(!foreign++){assert(std::this_thread::get_id()!=thread);throw 2;}
                        assert(std::this_thread::get_id()==thread);
                    }else assert(std::this_thread::get_id()!=thread);
                }
                if(!first){
                    if(!attempts++){output[0]=99;throw 1;}
                    assert(std::this_thread::get_id()==thread);
                }
                for(size_t i=first;i<end;++i){assert(!i||!output[i]);output[i]=1+role+pass+unsigned(i);}
            };
#if defined(_WIN32) && defined(__i386__) && defined(__SSE2__)
            auto result=parallelFloatRanges(s,count,1,work);
            unsigned short status;
            asm volatile("fnstsw %0":"=m"(status)::"memory");
            assert(FloatMode::current()==mode&&(_mm_getcsr()&1)&&(status&1));
#else
            auto result=parallelRanges(s,count,1,work);
#endif
            assert(result.parallel&&attempts==2);
            if(!pass&&!role)assert(foreign==2&&result.onWorkers==count-(count+workers)/(workers+1)-count/(workers+1));
            for(unsigned i=0;i<count;++i)assert(output[i]==1+role+pass+i);
        };
        if(!role){
            batch(1); // The ring is full, including for the failed range.
            assert(s.take().inlineJobs==workers+1&&s.wait(full)&&sum==Capacity);
            batch(0);
        }else{
            while(!blocked.load())std::this_thread::yield();
            batch(0);helped=true;
        }
        while(!release.load())std::this_thread::yield();
        for(unsigned pass=2;pass<130;++pass)batch(pass);
    };
    std::thread replay(owner,0),builder(owner,1);
    while(!helped.load())std::this_thread::yield();
    release=true;
    replay.join();builder.join();
    assert(s.wait(held)&&s.wait(full));
    s.shutdown();
}

namespace NorthlightJobs {
struct WrapTest {
    static void run(std::size_t start){
        System pool;
        pool.head_.store(start);
        pool.tail_.store(start);
        for(unsigned i=0;i<Capacity;++i){
            const auto pos=start+i;
            pool.cells_[pos&(Capacity-1)].sequence.store(pos);
        }
        // Check the empty consumer, then hold the only worker to force
        // a full producer queue and a synchronous fallback across wrap.
        System::Job empty;
        assert(!pool.pop(empty));
        assert(pool.start(3)&&pool.workers()==1);
        std::atomic<bool> entered{false},release{false};
        Counter held,queued;
        auto pause=[&]{entered=true;while(!release.load())std::this_thread::yield();};
        assert(pool.kick(held,pause));
        while(!entered.load())std::this_thread::yield();
        std::atomic<long> sum{0};
        Add add{&sum,1};
        for(unsigned pass=0;pass<3;++pass){
            for(unsigned i=0;i<Capacity;++i)assert(pool.kick(queued,add));
            assert(!pool.kick(queued,add)&&sum==long(pass*(Capacity+1)+1));
            assert(pool.wait(queued)&&sum==long((pass+1)*(Capacity+1)));
            assert(!pool.pop(empty));
        }
        release=true;
        assert(pool.wait(held));
        pool.shutdown();
    }
};
}

int main(){
    constexpr std::size_t sign=~std::size_t{0}/2+1;
    for(const auto boundary:{sign,std::size_t{0}}){
        NorthlightJobs::WrapTest::run(boundary-1);
        NorthlightJobs::WrapTest::run(boundary-NorthlightJobs::Capacity/2);
    }
    std::puts("job queue sequence wrap ok");
    for(auto count:{1u,5u,6u,8u})concurrentOwners(count);
    std::puts("concurrent range owners ok");
#if defined(NORTHLIGHT_WINDOWS_CPU) && (defined(__SSE2__) || defined(_M_X64))
    {
        using NorthlightJobs::FloatMode;
        System pool;
        assert(pool.startWithWorkers(1));
        const auto owner=std::this_thread::get_id();
        const auto caller=FloatMode::current();
        auto alternate=caller;
#if defined(__i386__)
        alternate.x87^=0x0400u;
#endif
        alternate.sse^=0xa000u;
        auto unmasked=caller;
        unmasked.sse&=~0x80u;
        assert(caller.exceptionsMasked()&&!unmasked.exceptionsMasked());
        auto set=[](FloatMode mode){
#if defined(__i386__)
            asm volatile("fldcw %0"::"m"(mode.x87):"memory");
#endif
            _mm_setcsr(mode.sse);
        };
        auto worker=[&](auto task){
            Counter done;
            assert(pool.kick(done,task));
            while(!done.done())std::this_thread::yield();
            assert(!done.failed());
        };
        worker([&]{set(alternate);assert(FloatMode::current()==alternate);});
        for(bool fail:{false,true}){
            std::atomic<int> entered{0};
            unsigned seen[2]={};
            auto batch=NorthlightJobs::parallelFloatRanges(pool,2,1,[&](size_t first,size_t end){
                assert(first<2&&end==first+1&&FloatMode::current()==caller);
                // One blocked range forces the other participant to join.
                ++entered;
                while(entered.load()<2)std::this_thread::yield();
                if(fail&&std::this_thread::get_id()!=owner)throw std::runtime_error("recover mode");
                set(alternate);
                ++seen[first];
            });
            assert(batch.parallel&&batch.onWorkers==(fail?0u:1u)&&entered==(fail?3:2));
            assert(seen[0]==1&&seen[1]==1&&FloatMode::current()==caller);
            worker([&]{assert(FloatMode::current()==alternate);});
        }
    }
#endif
    {
        System pool;
        std::vector<unsigned> seen(2051);
        auto mark=[&](size_t first,size_t end){
            assert(first<end&&end<=seen.size());
            for(size_t i=first;i<end;++i)++seen[i];
        };
        assert(!NorthlightJobs::parallelRanges(pool,0,3,mark).parallel);
        assert(!NorthlightJobs::parallelRanges(pool,seen.size(),3,mark).parallel);
        assert(pool.start(6));
        assert(!NorthlightJobs::parallelRanges(pool,5,3,mark).parallel);
        const auto batch=NorthlightJobs::parallelRanges(pool,seen.size(),1024,mark);
        assert(batch.parallel&&batch.onWorkers<=seen.size());
        for(size_t i=0;i<seen.size();++i)assert(seen[i]==2u+unsigned(i<5));
        // A failed range must be retried after the join, never an adjacent one.
        bool fail=true;
        const auto owner=std::this_thread::get_id();
        NorthlightJobs::parallelRanges(pool,seen.size(),3,[&](size_t first,size_t end){
            if(first==0){
                if(fail){fail=false;throw std::runtime_error("range retry");}
                assert(std::this_thread::get_id()==owner);
            }
            mark(first,end);
        });
        assert(!fail);
        for(size_t i=0;i<seen.size();++i)assert(seen[i]==3u+unsigned(i<5));
    }
    // worker count: clamp(hw-3,1,4); 0 (unknown) -> 1
    // worker count from the cores left after the replay thread (hardware-1 with the stream): clamp(cores-2,1,4) = clamp(hw-3,1,4); 0 (unknown) -> 1
    assert(NorthlightJobs::workerCount(0)==1&&NorthlightJobs::workerCount(1)==1&&NorthlightJobs::workerCount(3)==1&&NorthlightJobs::workerCount(4)==2
        &&NorthlightJobs::workerCount(5)==3&&NorthlightJobs::workerCount(6)==4&&NorthlightJobs::workerCount(63)==4);
    {   // The default budget remains conservative. SMT alone cannot qualify.
        using NorthlightJobs::replayWorkers;
        assert(replayWorkers(0,{})==1&&replayWorkers(31,{})==4);
        assert(replayWorkers(31,{4,4})==1&&replayWorkers(31,{6,6})==3);
        assert(replayWorkers(31,{8,4})==4&&replayWorkers(31,{8,0})==4);
        assert(replayWorkers(7,{8,8})==5&&replayWorkers(15,{16,8})==6);
        assert(replayWorkers(31,{32,16})==8&&replayWorkers(31,{16,6})==4);
        assert(replayWorkers(3,{32,16})==1&&replayWorkers(31,{8,16})==4);
        auto gi=[](const char* text,NorthlightJobs::Topology t){
            std::istringstream file(std::string("[Quality]\n")+text);
            std::vector<std::string> problems;
            auto s=NorthlightQuality::load(&file,nullptr,problems);
            assert(problems.empty());
            NorthlightJobs::defaultSolverThreads(s,t);
            return s.giThreads;
        };
        assert(gi("",{32,16})==4&&gi("",{16,8})==3&&gi("",{8,8})==2);
        assert(gi("",{16,6})==1&&gi("",{})==1&&gi("GI=0",{32,16})==1);
        assert(gi("ReplayJobs=0",{32,16})==1&&gi("GIThreads=1",{32,16})==1);
        assert(gi("GIThreads=2",{32,16})==2&&gi("Preset=Balanced",{16,8})==3);
        auto budget=[](const char* text,NorthlightJobs::Topology t,unsigned cores=32u){
            std::istringstream file(std::string("[Quality]\n")+text);
            std::vector<std::string> problems;
            const auto q=NorthlightQuality::load(&file,nullptr,problems);
            assert(problems.empty());
            return NorthlightJobs::workerBudget(q,cores,t);
        };
        const auto deep=budget("",{32,16});
        assert(deep.replayWorkers==8&&deep.solverThreads==4&&deep.geometryBuildLanes==12);
        const auto narrow=budget("",{16,8});
        assert(narrow.replayWorkers==6&&narrow.solverThreads==3&&narrow.geometryBuildLanes==8);
        const auto unknown=budget("",{});
        assert(unknown.replayWorkers==4&&unknown.solverThreads==1&&!unknown.geometryBuildLanes);
        const auto disabled=budget("ReplayJobs=0",{32,16});
        assert(!disabled.replayWorkers&&disabled.solverThreads==1&&!disabled.geometryBuildLanes);
        const auto noGi=budget("GI=0",{32,16});
        assert(noGi.replayWorkers==8&&!noGi.solverThreads&&!noGi.geometryBuildLanes);
        const auto serial=budget("GIThreads=1",{32,16});
        assert(serial.replayWorkers==8&&serial.solverThreads==1&&!serial.geometryBuildLanes);
        const auto forced=budget("GIThreads=3\nReplayJobs=0",{32,16});
        assert(!forced.replayWorkers&&forced.solverThreads==3&&!forced.geometryBuildLanes);
        assert(budget("GIThreads=4",{2,2}).solverThreads==1);
        assert(budget("GIThreads=4",{32,16},3).solverThreads==2);
        System pool;
        assert(!pool.startWithWorkers(0)&&pool.workers()==0);
        static std::atomic<unsigned> initialized{0};
        assert(pool.startWithWorkers(99,[]() noexcept{++initialized;})&&pool.workers()==NorthlightJobs::MaxWorkers);
        std::vector<unsigned> records(8193,0);
        const auto batch=NorthlightJobs::parallelRanges(pool,records.size(),128,[&](size_t first,size_t end){
            for(auto i=first;i<end;++i)++records[i];
        });
        assert(batch.parallel&&pool.take().jobs==NorthlightJobs::MaxWorkers+1);
        for(auto count:records)assert(count==1);
        pool.shutdown();
        assert(initialized==NorthlightJobs::MaxWorkers);
        assert(pool.startWithWorkers(2)&&pool.workers()==2);
    }
    {   // no workers: every kick runs inline, results identical
        System s;Counter c;std::atomic<long> sum{0};Add a{&sum,3};
        for(int i=0;i<10;++i)assert(!s.kick(c,a));
        assert(c.done()&&s.wait(c)&&sum==30);const auto st=s.take();assert(st.jobs==10&&st.inlineJobs==10);
    }
    {   // correctness: many rounds, each result written by exactly one job; a full queue falls back inline
        System s;assert(s.start(7)&&s.workers()==4&&s.started());
        std::vector<long> out(1000,0);std::vector<Add> adds;std::atomic<long> sum{0};
        struct Slot {std::vector<long>* out;std::size_t i;void operator()(){(*out)[i]=long(i)*long(i);}};
        std::vector<Slot> slots;for(std::size_t i=0;i<out.size();++i)slots.push_back({&out,i});
        unsigned inlined=0;
        for(int round=0;round<50;++round){Counter c;
            for(auto& slot:slots)inlined+=!s.kick(c,slot);
            assert(s.wait(c)&&c.done());
            for(std::size_t i=0;i<out.size();++i){assert(out[i]==long(i)*long(i));out[i]=0;}
        }
        // The workers may drain all cells while these jobs are submitted; saturation is tested below.
        Counter c;Add a{&sum,1};for(int i=0;i<200;++i)s.kick(c,a);s.wait(c);assert(sum==200);
        std::printf("correctness ok inlined=%u\n",inlined);
    }
    {   // Deterministic saturation: hold the only worker, fill every queue cell, then force inline fallback.
        System s;assert(s.start(3)&&s.workers()==1);Counter held,queued;
        std::atomic<bool> started{false},release{false};std::atomic<long> sum{0};Add add{&sum,1};
        auto block=[&]{started=true;while(!release.load())std::this_thread::yield();};
        assert(s.kick(held,block));while(!started.load())std::this_thread::yield();
        for(unsigned i=0;i<NorthlightJobs::Capacity;++i)assert(s.kick(queued,add));
        assert(!s.kick(queued,add)&&sum==1);release=true;
        assert(s.wait(held)&&s.wait(queued)&&sum==NorthlightJobs::Capacity+1);
    }
    {   // wait-help: the only worker is held by a blocking job; the waiter runs the other job itself
        System s;assert(s.start(3)&&s.workers()==1);
        std::atomic<bool> started{false},release{false};std::thread::id ranOn;
        auto block=[&]{started=true;while(!release.load())std::this_thread::yield();};
        auto other=[&]{ranOn=std::this_thread::get_id();std::this_thread::sleep_for(std::chrono::milliseconds(2));release=true;}; /* a measurable duration: a sub-tick job reads 0 ns on a coarse steady_clock */
        Counter a,b;assert(s.kick(a,block));while(!started.load())std::this_thread::yield();
        assert(s.kick(b,other));s.timing(true);assert(s.wait(b));
        assert(ranOn==std::this_thread::get_id());assert(s.wait(a));
        const auto st=s.take();assert(st.jobs==2&&st.helpedNs>0&&st.waitNs>0);
        std::printf("wait-help ok\n");
    }
    {   // exception safety: a throwing job completes its counter as failed; the pool keeps working
        System s;s.start(7);Counter c;std::atomic<long> sum{0};Add a{&sum,1};
        auto boom=[]{throw std::runtime_error("job");};
        for(int i=0;i<8;++i){s.kick(c,a);s.kick(c,boom);}
        assert(!s.wait(c)&&c.done()&&c.failed()&&sum==8);
        c.clearFailure();for(int i=0;i<8;++i)s.kick(c,a);assert(s.wait(c)&&sum==16);
        System none;Counter d;assert(!none.kick(d,boom)&&d.done()&&!none.wait(d)); /* inline throw: the same contract */
        std::printf("exceptions ok\n");
    }
    {   // nested: a job kicks and waits on its own sub-jobs (help on a worker), no deadlock
        System s;s.start(7);std::atomic<long> sum{0};
        struct Parent {System* s;std::atomic<long>* sum;void operator()(){Counter sub;Add a{sum,1};for(int i=0;i<16;++i)s->kick(sub,a);s->wait(sub);}};
        std::vector<Parent> parents(16,Parent{&s,&sum});Counter c;for(auto& p:parents)s.kick(c,p);
        assert(s.wait(c)&&sum==256);std::printf("nested ok\n");
    }
#ifndef NORTHLIGHT_TEST_TSAN // TSan owns operator new; optimized and ASan builds check allocations.
    {   // no allocation per job in the steady state
        System s;s.start(7);std::atomic<long> sum{0};Add a{&sum,1};Counter warm;s.kick(warm,a);s.wait(warm);
        const long before=allocations.load();
        for(int round=0;round<200;++round){Counter c;for(int i=0;i<16;++i)s.kick(c,a);s.timing(round&1);s.wait(c);s.take();}
        assert(allocations.load()==before&&sum==1+200*16);std::printf("allocation-free ok\n");
    }
#endif
    {   // shutdown: queued jobs still run, threads joined; later kicks run inline; idempotent
        std::atomic<long> sum{0};
        {System s;s.start(7);Counter c;
         auto slow=[&]{std::this_thread::sleep_for(std::chrono::microseconds(200));sum.fetch_add(1);};
         for(int i=0;i<40;++i)s.kick(c,slow);
         s.shutdown();assert(c.done()&&sum==40&&s.workers()==0&&!s.started());
         Add a{&sum,1};assert(!s.kick(c,a)&&sum==41);s.shutdown();}
        {System s;s.start(7);} /* destructor with idle workers */
        {Counter c;Add a{&sum,1};System s;s.start(7);for(int i=0;i<30;++i)s.kick(c,a);} /* destructor drains (the job's objects outlive the pool) */
        assert(sum==71);std::printf("shutdown ok\n");
    }
    {   // stress: several owners' counters interleaved, results exact (TSan: no race)
        System s;s.start(7);
        for(int round=0;round<300;++round){std::atomic<long> x{0},y{0};Counter cx,cy;Add ax{&x,2},ay{&y,3};
            for(int i=0;i<20;++i){s.kick(cx,ax);s.kick(cy,ay);}
            s.wait(cy);assert(y==60);s.wait(cx);assert(x==40);}
        std::printf("stress ok\n");
    }
    std::printf("PASS job system\n");
    return 0;
}
