// Optional isolated x86 timings. Each process runs one ceiling and reports
// the median of 13 warm-cache measurements in nanoseconds per invocation.
#include "native_particle_step.h"
#include "native_m2_palette.h"
#include "material_byte_ops.h"
#include "replay_constants.h"
#include "northlight_mem.h"
// Use the renderer's SSE2 memcmp in the baseline register scan. The default
// Zig runtime would otherwise compare one byte at a time in this executable.
extern "C" __attribute__((no_builtin("memcmp"),no_builtin("bcmp"))) int memcmp(const void* a,const void* b,size_t n){return NorthlightMem::compare(a,b,n);}
#include <chrono>
#include <algorithm>
#include <cstdio>
namespace M=NorthlightMaterialBytes;
namespace R=NorthlightReplayConstants::Detail;
namespace P=NorthlightParticleStep;
namespace B=NorthlightM2Palette;
using Byte=unsigned char;
static volatile unsigned sink;
template<class Fn>void bench(const char* name,int reps,Fn fn){
    double ns[13];
    for(double &s:ns){
        auto t=std::chrono::steady_clock::now();
        for(int i=0;i<reps;++i){
            asm volatile("":::"memory");
            fn();
        }
        s=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-t).count()/reps;
    }
    std::sort(ns,ns+13);
    std::printf(" %s=%.3f",name,ns[6]);
}
static Byte pose[256*64],table[512],out[256*48],particles[512*32],em[0x230],idx[512*4];
static Byte tex[65536],dst[65536];
static float a[1024],b[1024];
int main(){
    DWORD_PTR current,system;
    if(GetProcessAffinityMask(GetCurrentProcess(),&current,&system)&&current)
        SetThreadAffinityMask(GetCurrentThread(),current&(-current));
    std::printf("CPU_SIMD_NS selected=%s",NorthlightSimd::name(NorthlightSimd::support().selected));
    for(unsigned i=0;i<256;i++)P::set(table,2*i,(unsigned short)((i*83)&255));
    for(unsigned i=0;i<256*64;i+=4)P::set(pose,i,i*.001f);
    bench("bones72",30000,[]{B::gather(pose,table,72,out);});
    bench("bones12",100000,[]{B::gather(pose,table,12,out);});
    for(unsigned i=0;i<512;i++){
        P::set(idx,4*i,i);
        for(unsigned j=4;j<28;j+=4)P::set(particles,32*i+j,.001f*(i+j));
    }
    P::set(em,0x34,particles);P::set(em,0x54,idx);P::set(em,0xb4,1.3f);
    P::set(em,0xa4,1.e8f);P::set(em,0xa8,1.f);
    P::set(em,0x50,128u);
    bench("motion128",4000,[]{P::advanceList(em,.0125f);});
    P::set(em,0x168,.1f);
    bench("drag128",4000,[]{P::advanceList(em,.0125f);});
    P::set(em,0x178,1.e7f);P::set(em,0x174,1.f);P::set(em,0x134,0x80000u);
    bench("follow128",4000,[]{P::advanceList(em,.0125f);});
    P::set(em,0x50,8u);
    bench("follow8",30000,[]{P::advanceList(em,.0125f);});
    bench("equal216",100000,[]{sink=R::knownFloatSpan(a,b,216).count;});
    b[4*9]=1;b[4*12]=.1f;
    bench("early216",100000,[]{sink=R::knownFloatSpan(a,b,216).count;});
    b[0]=1;b[4*215]=1;
    bench("ends216",500000,[]{sink=R::knownFloatSpan(a,b,216).count;});
    for(unsigned i=0;i<65536;i++)tex[i]=Byte(i|4);
    bench("alpha16k",10000,[]{sink=M::minimumAlpha(tex,16384);});
    bench("swap16k",10000,[]{M::swapRedBlue(tex,dst,16384);});
    bench("swap1k",30000,[]{M::swapRedBlue(tex,dst,1024);});
    std::puts("");
}