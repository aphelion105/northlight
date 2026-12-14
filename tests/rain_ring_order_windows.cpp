#include "splash_order.h"
#include "../tideglass/src/render/splash_pick.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <limits>
#include <random>
#include <vector>

struct Splash { float x, y, z, age; };
struct Candidate { float distance; Splash splash; };
static water::SplashOrder order;

static void original(std::vector<Candidate>& items, std::vector<Splash>& out){
    std::partial_sort(items.begin(),items.begin()+out.size(),items.end(),
        [](const Candidate& a,const Candidate& b){return a.distance<b.distance;});
    for(unsigned i=0;i<out.size();++i)out[i]=items[i].splash;
}
static bool check(const std::vector<Candidate>& data, unsigned kept){
    std::vector<Splash> actual(kept),expected(kept);
    auto reference=data;
    original(reference,expected);
    const bool sorted=order.copyNearest(data.data(),data.size(),actual.data(),kept);
    if(!sorted){
        for(const auto& item:actual)assert(item.age==0);
        auto copy=data;
        original(copy,actual);
    }
    assert(!kept||!std::memcmp(expected.data(),actual.data(),kept*sizeof(Splash)));
    return sorted;
}
int main(){
    std::mt19937 rng(1246);
    for(unsigned n:{0u,1u,255u,256u,257u,1024u,4097u,8192u,8193u,16384u,16385u}){
        std::vector<Candidate> items;
        for(unsigned i=0;i<n;++i){
            items.push_back({float(i)*.001f,{float(i),1,-float(i),.3f}});
        }
        if(n)items[0].distance=std::numeric_limits<float>::denorm_min();
        std::shuffle(items.begin(),items.end(),rng);
        for(unsigned k:{0u,n/2,n,std::min(8192u,n)})assert(check(items,k)==(n>=256&&n<=16384&&k));
        if(n>=256){
            items[0].distance=items[1].distance=0;
            assert(!check(items,n));
            assert(!check(items,1));
            items[0].distance=items[1].distance=25;
            assert(check(items,n-2)==(n<=16384));
            assert(!check(items,n-1));
            items[0].distance=-0.f;
            assert(!check(items,n));
        }
    }
    {
        std::vector<Candidate> items(512);
        std::vector<Splash> output(512);
        for(unsigned i=0;i<512;++i)items[i]={float(i+1),{float(i),0,1,.6f}};
        items[63].distance=items[64].distance;
        assert(!order.copyNearest(items.data(),512,output.data(),512,.955f));
        items[64].splash.y=8;
        assert(!order.copyNearest(items.data(),512,output.data(),64,.955f));
        assert(order.copyNearest(items.data(),512,output.data(),512,.955f));
        assert(output[63].x==63&&output[64].x==64);
        items[65].distance=items[64].distance;
        assert(!order.copyNearest(items.data(),512,output.data(),512,.955f));
    }
    {
        water::SplashPicks cache;
        std::mt19937 sequence(2212);
        for(unsigned pass=0;pass<6;++pass){
            assert(cache.prepare());
            sequence.seed(2212);
            for(unsigned i=0;i<65536;++i){
                const float x=i?float(int(sequence()%32000001)-16000000)*.001f:0.f;
                const float y=i?float(int(sequence()%32000001)-16000000)*.001f:0.f;
                const float h=std::sin(x*12.9898f+y*78.233f)*43758.5453f;
                const float expected=h-std::floor(h);
                const float value=cache.pick(x,y,true),again=cache.pick(x,y,true);
                assert(!std::memcmp(&value,&expected,4)&&!std::memcmp(&again,&expected,4));
            }
        }
        std::puts("PASS rain ring picks: 393216 exact float32 values, repeat hits and key collisions");
    }
    for(unsigned j=0;j<90;++j){
        std::vector<Candidate> items;
        const unsigned n=256+rng()%14000;
        for(unsigned i=0;i<n;++i){
            auto bits=uint32_t(rng()%0x41c80001u);
            float d=0;std::memcpy(&d,&bits,sizeof d);
            items.push_back({d,{float(i),1,-float(i),.8f}});
        }
        check(items,rng()%n);
    }
    std::puts("PASS rain rings: exact order and contents, full and partial selections, ties, limits and randomized float32");
}
