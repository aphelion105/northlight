#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <vector>
#include "northlight_mem.h"
extern "C" int memcmp(const void* a,const void* b,size_t n){return NorthlightMem::compare(a,b,n);}
#include "replay_constants.h"
using NorthlightReplayConstants::DirtySpan;
static inline DirtySpan reference(const float* a,const float* b,unsigned count){
    if(!count||!std::memcmp(a,b,size_t(count)*16))return {};
    unsigned first=0,last=count;
    while(first<last&&!std::memcmp(a+first*4,b+first*4,16))++first;
    while(last>first&&!std::memcmp(a+(last-1)*4,b+(last-1)*4,16))--last;
    return {first,last-first};
}
__attribute__((noinline)) static DirtySpan oldSpan(const float* a,const float* b,unsigned count){return reference(a,b,count);}
__attribute__((noinline)) static DirtySpan newSpan(const float* a,const float* b,unsigned count){
    return count>=192?NorthlightReplayConstants::Detail::knownFloatSpan(a,b,count):oldSpan(a,b,count);
}
// Reconstruct the consumer bank from two ordered uploads. In particular,
// never treat two NaNs, signed zeros or a one-byte edge change as equal.
static void checkInteriorRuns(){
    using NorthlightReplayConstants::Detail::interiorFloatRun;
    assert(!interiorFloatRun(nullptr,nullptr,0).count);
    for(unsigned offset=0;offset<4;++offset)for(unsigned n=2;n<=256;++n){
        std::vector<float> old(n*4+offset),desired(old);
        auto* a=old.data()+offset;
        auto* b=desired.data()+offset;
        const unsigned qnan=0x7fc00001u;
        std::memcpy(a+4*(n/2),&qnan,4);
        std::memcpy(b+4*(n/2),&qnan,4);
        b[0]=1;b[4*n-1]=2;
        const auto initial=interiorFloatRun(a,b,n);
        assert(n<96?!initial.count:(initial.first==1&&initial.count==n-2));
        if(n<96)continue;
        for(unsigned i=1;i<n-1;++i){
            auto* byte=reinterpret_cast<unsigned char*>(b+i*4)+(i==n/2?0:15);
            *byte^=i==n/2?2:128;
            const auto hole=interiorFloatRun(a,b,n);
            if(hole.count){
                const unsigned tail=hole.first+hole.count;
                assert(hole.first&&hole.count>=48&&tail<n);
                assert(i<hole.first||i>=tail);
                float out[4*256];
                std::memcpy(out,a,n*16);
                std::memcpy(out,b,hole.first*16);
                std::memcpy(out+4*tail,b+4*tail,(n-tail)*16);
                assert(!std::memcmp(out,b,n*16));
            }
            *byte^=i==n/2?2:128;
        }
    }
}
static volatile unsigned sink=0;
int main(int argc,char**){
    checkInteriorRuns();
    unsigned random=991;
    for(unsigned test=0;test<20000;++test){
        random=random*1664525+1013904223;const unsigned count=random%257,offset=(random>>16)%4;
        std::vector<float> a(count*4+offset),b(a.size());
        for(size_t i=0;i<a.size();++i){random=random*1664525+1013904223;std::memcpy(a.data()+i,&random,4);}
        b=a;
        if(count&&test%7){random=random*1664525+1013904223;reinterpret_cast<unsigned char*>(b.data()+offset)[random%(count*16)]^=1;}
        const auto expected=reference(a.data()+offset,b.data()+offset,count);
        const auto got=NorthlightReplayConstants::Detail::knownFloatSpan(a.data()+offset,b.data()+offset,count);
        assert(expected.first==got.first&&expected.count==got.count);
        std::vector<float> uploaded=a;
        if(got.count)std::memcpy(uploaded.data()+offset+got.first*4,b.data()+offset+got.first*4,got.count*16);
        if(!b.empty())assert(!std::memcmp(uploaded.data(),b.data(),b.size()*4));
    }
    assert(!NorthlightReplayConstants::Detail::knownFloatSpan(nullptr,nullptr,0).count);
    std::puts("PASS material spans: 20000 exact arbitrary-bit/alignment/range cases; identical uploaded banks");
    if(argc>1)return 0;
    for(unsigned count:{32u,64u,128u,192u,256u})for(unsigned kind=0;kind<5;++kind){
        std::vector<float> a(count*4),b(a);const unsigned changed=kind==0?0:kind==1?4:kind==2?31:count-1;
        if(kind<4)b[changed*4]=1;else for(unsigned i=0;i<count;++i)b[i*4]=1;
        std::vector<double> times[2];
        for(unsigned round=0;round<14;++round)for(unsigned turn=0;turn<2;++turn){
            const unsigned mode=(round+turn)&1;auto start=std::chrono::steady_clock::now();
            for(unsigned repeat=0;repeat<20000;++repeat){std::atomic_signal_fence(std::memory_order_seq_cst);const auto span=mode?newSpan(a.data(),b.data(),count):oldSpan(a.data(),b.data(),count);sink=span.first+span.count;}
            times[mode].push_back(std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/20000);
        }
        for(auto& v:times)std::sort(v.begin(),v.end());
        std::printf("registers=%u case=%u oldNs=%.3f newNs=%.3f ratio=%.4f\n",count,kind,times[0][7],times[1][7],times[1][7]/times[0][7]);
    }
}
