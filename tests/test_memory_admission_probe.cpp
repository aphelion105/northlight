#include "memory_admission_probe.h"
#include "capture_readback_budget.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace NorthlightGeometryMemory;
using namespace NorthlightMemoryAdmission;
constexpr std::uint64_t AddressMaximum=0xffffffffull;
struct Space {
    // Each cell models one page. Query deliberately returns the suffix from
    // the requested page, as documented for Win32 VirtualQuery.
    std::vector<unsigned char> free=std::vector<unsigned char>(4096,0);
    unsigned statusCalls=0,queries=0;
    bool statusOK=true,queryOK=true;
    std::uint64_t failAt=std::numeric_limits<std::uint64_t>::max();
    void set(unsigned first,unsigned end,bool available){assert(first<=end&&end<=free.size());std::fill(free.begin()+first,free.begin()+end,unsigned(available));}
    bool status(std::uint64_t& available){++statusCalls;if(!statusOK)return false;available=0;for(auto cell:free)if(cell)available+=MiB;return true;}
    bool query(std::uint64_t address,Region& out){
        ++queries;if(!queryOK||address>=free.size()*MiB||address==failAt)return false;
        const auto cell=unsigned(address/MiB);unsigned end=cell+1;while(end<free.size()&&free[end]==free[cell])++end;
        out={cell*MiB,(end-cell)*MiB,free[cell]!=0};return true;
    }
    Observation sample(Probe& probe,Budget budget){return probe.sample(budget,[&](auto& n){return status(n);},[&](auto address,auto& region){return query(address,region);},AddressMaximum);}
    Sample original(){
        Sample sample;if(!status(sample.available))return sample;
        std::uint64_t address=0;Region region;
        while(query(address,region)){
            if(region.free)sample.largest=std::max(sample.largest,region.size);
            const auto next=region.base+region.size;if(next<=address||next>AddressMaximum)break;address=next;
        }
        sample.valid=sample.largest>0;return sample;
    }
};
void parity(Space& space,Probe& probe,Budget budget){
    const auto before=space.statusCalls;const auto actual=space.sample(probe,budget);
    assert(space.statusCalls==before+1); // every fast or slow request is fresh
    const auto expected=space.original();assert(admits(actual.memory,budget)==admits(expected,budget));
    assert(actual.memory.available==expected.available&&actual.memory.largest<=expected.largest);
    if(actual.witnessOnly)assert(actual.memory.valid&&!actual.fullScan&&actual.regionQueries>=1&&actual.regionQueries<=2&&actual.memory.largest>=budget.largest);
    if(actual.fullScan)assert(!actual.witnessOnly&&actual.memory.largest==expected.largest);
}
std::uint64_t randomState=0x4096a64fffull;
unsigned randomWord(){randomState=randomState*6364136223846793005ull+1;return unsigned(randomState>>32);}
int main(){
    {
        Space map;Probe bounded;Budget need{64*MiB,32*MiB,true};
        Hints hints{128*MiB,256*MiB-1,[](std::uint64_t)->std::uint64_t{return 300*MiB;}};
        auto request=[&](unsigned tick){
            return bounded.sample(need,[&](auto& n){return map.status(n);},
                [&](auto a,auto& r){return map.query(a,r);},AddressMaximum,tick,&hints);
        };
        map.set(128,256,true);
        assert(admits(request(1).memory,need)&&bounded.stats().hintHits==1);
        map.set(128,256,false);map.set(600,800,true);
        const auto stale=request(2);
        assert(!stale.memory.valid&&!stale.fullScan&&stale.regionQueries<=5&&bounded.stats().boundedMisses==1);
        assert(!request(3).memory.valid&&bounded.stats().reserveChecks==1);
        hints.first=600*MiB;
        assert(admits(request(4).memory,need)&&bounded.stats().hintHits==2);
        map.set(600,800,false);map.set(300,380,true);
        assert(admits(request(105).memory,need)&&bounded.stats().reserveHits==1);
        map.set(335,380,false);
        assert(!request(106).memory.valid&&bounded.stats().shortTotals==1&&!bounded.stats().fullScans);
        map.set(300,335,false);map.set(800,1000,true);
        auto mandatory=request(0);assert(mandatory.fullScan&&admits(mandatory.memory,need));
        std::puts("PASS bounded addresses, stale and raced reservations, cooldown, fresh recovery, mandatory fallback");
    }
    namespace Readback=NorthlightReadbackBudget;
    const auto bytes=Readback::imageBytes(3840,2160,4);
    const auto surface=Readback::surfaceLockBytes(bytes);
    assert(surface>=33177664&&surface%65536==0&&Readback::surfaceLockBytes(32*MiB)==32*MiB+65536);
    assert(!Readback::imageBytes(UINT32_MAX,UINT32_MAX,4));
    assert(!Readback::surfaceLockBytes(UINT64_MAX-64)&&!Readback::surfaceLockBytes(0));
    unsigned samples=0;
    Sample state{176*MiB,16*MiB,true};
    auto current=[&](Budget request,bool* exact){
        assert(request.valid&&request.largest==surface+ContiguousMargin&&request.available==surface+ProcessReserve);
        ++samples;*exact=true;return state;
    };
    assert(!Readback::check(0,current).allowed&&!Readback::check(UINT64_MAX,current).allowed&&!samples);
    assert(!Readback::check(bytes,current).allowed);
    state.available=512*MiB;assert(!Readback::check(bytes,current).allowed);
    state={176*MiB,128*MiB,true};assert(!Readback::check(bytes,current).allowed);
    state.available=512*MiB;
    const auto allowed=Readback::check(bytes,current);
    assert(allowed.allowed&&allowed.exact&&samples==4);
    state.valid=false;assert(!Readback::check(bytes,current).allowed);
    // Observed x86 pressure at 4K. Even when one mapping fits (43 MiB),
    // unlocking the surface must leave room for the driver upload.
    state={236*MiB,43*MiB,true};assert(!Readback::check(bytes,current).allowed);
    state={179*MiB,16*MiB,true};assert(!Readback::check(bytes,current).allowed);
    state={512*MiB,43*MiB,true};assert(!Readback::check(bytes,current).allowed);
    state={surface+ProcessReserve,surface+ContiguousMargin,true};
    assert(Readback::check(bytes,current).allowed);
    // Dalaran, frames 15455 and 15578: 4K full locks still fail. The
    // bounded strip path fits while preserving both existing margins.
    for(const auto available:{275480576ull,276226048ull}){
        auto replay=[&](Budget,bool* exact){*exact=true;return Sample{available,65130496,true};};
        assert(!Readback::check(bytes,replay).allowed);
        assert(Readback::check(Readback::worldStagingBytes(3840,2160),replay).allowed);
    }
    assert(!Readback::worldStagingBytes(0,0)&&!Readback::worldStagingBytes(UINT32_MAX,UINT32_MAX));
    auto critical=[](Budget,bool*){return Sample{231*MiB,13*MiB,true};};
    assert(!Readback::check(Readback::worldStagingBytes(3840,2160),critical).allowed);
    {
        Space fragmented;Probe optional;
        const auto need=NorthlightGeometryMemory::budgetWith(2*MiB,2*MiB);
        auto ask=[&](uint64_t tick,Budget b){
            return optional.sample(b,[&](auto& n){return fragmented.status(n);},
                [&](auto address,auto& region){return fragmented.query(address,region);},AddressMaximum,tick);
        };
        fragmented.set(0,231,true);
        assert(!admits(ask(1,need).memory,need)&&fragmented.queries==0);
        for(unsigned i=0;i<4096;i+=16)fragmented.set(i,i+16,false);
        for(unsigned i=0;i<4096;i+=16)fragmented.set(i,i+13,true);
        for(unsigned i=0;i<120;++i)assert(!admits(ask(10+i*10,need).memory,need));
        assert(optional.stats().fullScans==12&&optional.stats().deferredScans==108);
        const Budget small{100*MiB,10*MiB,true};
        assert(admits(ask(1201,small).memory,small));
        fragmented.set(256,320,true);
        assert(admits(ask(0,need).memory,need)); // required work sees recovery immediately
        assert(admits(ask(1202,need).memory,need));
        assert(fragmented.statusCalls==124);
    }
    {
        Retry backoff;
        const Budget need{321*MiB,17*MiB,true};
        unsigned checks=0;
        auto total=[&]{++checks;return 238*MiB;};
        backoff.denied(100,need,{238*MiB,0,false},16*MiB);
        assert(!backoff.ready(349,24*MiB,total)&&checks==1);
        assert(backoff.ready(200,16*MiB,[]{return 321*MiB;})); // Early recovery.
        assert(backoff.ready(350,16*MiB,total)&&checks==1);
        backoff.denied(400,need,{500*MiB,16*MiB,true},16*MiB);
        assert(!backoff.ready(401,16*MiB,total)&&checks==1);
        assert(backoff.ready(402,17*MiB,total)&&checks==1);
        Space fragmented;Probe staticCache;
        for(unsigned i=0;i<238;i+=14)fragmented.set(i,i+13,true);
        for(unsigned i=1;i<=120;++i){
            const auto o=staticCache.sample(need,[&](auto& n){return fragmented.status(n);},
                [&](auto address,auto& region){return fragmented.query(address,region);},AddressMaximum,i);
            assert(!admits(o.memory,need)&&!o.fullScan);
        }
        assert(staticCache.stats().shortTotals==120&&fragmented.queries==0);
        fragmented.set(512,1024,true);
        assert(admits(fragmented.sample(staticCache,need).memory,need));
    }
    Probe probe;Space space;space.set(32,2048,true);const auto budget=dynamicBudget(64*MiB);
    auto cold=space.sample(probe,budget);assert(cold.fullScan&&!cold.witnessOnly&&cold.regionQueries==3&&cold.memory.largest==2016*MiB&&admits(cold.memory,budget));
    auto warm=space.sample(probe,budget);assert(warm.witnessOnly&&!warm.fullScan&&warm.regionQueries==1&&warm.memory.largest==cold.memory.largest);
    // Occupying the old base cannot preserve stale size. A fresh tail-window
    // query proves only 144 MiB while the actual process maximum is much larger.
    space.set(32,36,false);auto tail=space.sample(probe,budget);
    assert(tail.witnessOnly&&tail.regionQueries==2&&tail.memory.largest==budget.largest&&admits(tail.memory,budget));
    assert(tail.memory.largest<space.original().largest);
    {
        auto shifted=space;auto suffix=probe;
        shifted.set(2047,2048,false);
        const auto adjacent=shifted.sample(suffix,budget);
        assert(adjacent.witnessOnly&&adjacent.regionQueries==2&&adjacent.memory.largest==287*MiB);
        shifted.set(36,2047,false);
        auto gone=shifted.sample(suffix,budget);
        assert(gone.fullScan&&!admits(gone.memory,budget));
    }
    // A later larger transaction asks farther back from the remembered end.
    // The previous lower bound cannot authorize it; a fresh region must do so.
    const auto larger=dynamicBudget(128*MiB);assert(!admits(tail.memory,larger));
    auto escalation=space.sample(probe,larger);assert(escalation.witnessOnly&&escalation.regionQueries==2&&admits(escalation.memory,larger));
    // Going beyond the original region is harmless: the fresh query fails
    // closed and the complete walk still finds the actual process maximum.
    auto excessive=space.sample(probe,Budget{MiB,3000*MiB,true});
    assert(excessive.fullScan&&!admits(excessive.memory,Budget{MiB,3000*MiB,true}));
    // A tiny interior split can halve the largest free range. Subtracting its
    // bytes from a frame-old size would be unsafe; fresh queries reject it.
    space.set(1023,1024,false);Budget splitBudget{768*MiB,1500*MiB,true};
    auto split=space.sample(probe,splitBudget);assert(split.fullScan&&!admits(split.memory,splitBudget)&&split.memory.largest==1024*MiB);
    space.set(1023,1024,true);parity(space,probe,splitBudget); // merge
    space.set(36,2048,false);space.set(2100,3500,true);parity(space,probe,dynamicBudget(256*MiB)); // stale addresses, new region
    space.set(2100,3500,false);parity(space,probe,budget); // no free block
    space.set(4000,4096,true);auto last=space.sample(probe,dynamicBudget(1*MiB));assert(last.memory.largest==96*MiB&&last.fullScan);
    auto lastWarm=space.sample(probe,dynamicBudget(1*MiB));assert(lastWarm.witnessOnly); // region ends exactly at 2^32
    probe.invalidate();auto forgotten=space.sample(probe,dynamicBudget(1*MiB));assert(forgotten.fullScan);
    // Fresh aggregate reserve can decline while the witnessed hole remains.
    space.set(0,4096,false);space.set(32,2000,true);space.sample(probe,budget);
    const auto belowReserve=unsigned(budget.available/MiB)-1;
    space.set(32+belowReserve,2000,false);parity(space,probe,budget);assert(!admits(space.original(),budget));
    std::puts("PASS fresh address witness: unchanged state, base allocation, interior split, merge, relocation, 32-bit final byte, aggregate reserve and lower-bound escalation");

    const auto beforeQueries=space.queries;space.statusOK=false;auto failed=space.sample(probe,budget);
    assert(!failed.memory.valid&&!failed.fullScan&&!failed.witnessOnly&&failed.regionQueries==0&&space.queries==beforeQueries);
    space.statusOK=true;space.queryOK=false;failed=space.sample(probe,budget);assert(failed.fullScan&&!failed.memory.valid&&failed.regionQueries==1);
    space.queryOK=true;space.set(32,2000,true);auto recovered=space.sample(probe,budget);assert(recovered.fullScan&&admits(recovered.memory,budget));
    // An individual witness query failure falls back to the same observed full
    // sweep. It never authorizes from cached bytes. A sweep that stops after a
    // real free region preserves the original walker's valid partial result.
    space.failAt=32*MiB;failed=space.sample(probe,Budget{512*MiB,2000*MiB,true});assert(failed.fullScan&&!failed.memory.valid);
    space.failAt=2000*MiB;probe.invalidate();parity(space,probe,budget);
    space.failAt=std::numeric_limits<std::uint64_t>::max();
    std::puts("PASS API failures: GlobalMemoryStatusEx failure skips queries; failed witness never uses old size; full-query failure and recovery retain original observed-scan behavior");

    // Malformed fresh answers cannot prove anything. Exhaust the old witness
    // and full-scan paths with ranges missing the queried address or wrapping.
    for(unsigned fault=0;fault<5;++fault){
        Probe broken;unsigned calls=0;
        auto observation=broken.sample(budget,[](auto& available){available=4*1024*MiB;return true;},[&](auto address,Region& r){
            ++calls;switch(fault){
                case 0:r={address,0,true};break;
                case 1:r={address+1,64*MiB,true};break;
                case 2:r={0,0x100000001ull,true};break;
                case 3:r={AddressMaximum,2,true};break;
                case 4:r={std::numeric_limits<std::uint64_t>::max(),std::numeric_limits<std::uint64_t>::max(),true};break;
            }return true;
        },AddressMaximum);
        assert(observation.fullScan&&!observation.memory.valid&&calls==1&&broken.stats().malformedRegions==1);
    }
    Probe upper;unsigned queries=0;
    auto upperSample=upper.sample(Budget{1,1,true},[](auto& n){n=10;return true;},[&](auto address,Region& r){
        ++queries;if(!address)r={0,std::numeric_limits<std::uint64_t>::max(),false};
        else r={address,1,true};return true;
    },std::numeric_limits<std::uint64_t>::max());
    assert(upperSample.memory.valid&&upperSample.memory.largest==1&&queries==2);
    std::puts("PASS fail-closed malformed ranges and 64-bit arithmetic edges");

    Probe randomProbe;Space randomSpace;randomSpace.set(16,4090,true);
    constexpr unsigned Iterations=10000;
    for(unsigned iteration=0;iteration<Iterations;++iteration){
        unsigned first=randomWord()%4096,end=std::min(4096u,first+(randomWord()%400));
        randomSpace.set(first,end,(randomWord()&1)!=0);
        Budget b;switch(iteration%4){
            case 0:b=dynamicBudget((randomWord()%256)*MiB);break;
            case 1:b=buildBudget((randomWord()%256)*MiB);break;
            case 2:b=uploadBudget((randomWord()%32)*MiB,(randomWord()%32)*MiB,64*MiB,(randomWord()%64)*MiB);break;
            default:b={ProcessReserve+64*MiB+(randomWord()%256)*MiB,(16+randomWord()%192)*MiB,true};break;
        }
        parity(randomSpace,randomProbe,b);
    }
    assert(randomProbe.stats().requests==Iterations&&randomProbe.stats().witnessHits>0&&randomProbe.stats().fullScans>0);
    std::printf("PASS %u differential allocation/fragmentation mutations: full-sweep admission parity, fresh aggregate status every request, witnessHits=%llu fullScans=%llu\n",Iterations,
        (unsigned long long)randomProbe.stats().witnessHits,(unsigned long long)randomProbe.stats().fullScans);
}
