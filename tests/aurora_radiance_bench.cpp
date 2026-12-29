// Optional x64 CPU measurement. Run test_aurora_source.py --benchmark-radiance.
// Keep capture and driver time separate from the cost of the 32x32 integration.
#include "aurora_angular_integrate.h"
#include <chrono>
#include <cstdio>
#include <vector>

namespace {
using namespace NorthlightAuroraAngular;
using NorthlightAuroraSource::Snapshot;
constexpr unsigned N=32,Face=N*N*4;
using Cube=std::array<std::uint16_t,6*Face>;
using Clock=std::chrono::steady_clock;
volatile float check=0;

bool integrate(const Cube& data,Snapshot& out,unsigned route){
    const std::uint16_t* faces[6];
    Cube copy;
    if(route==2)std::memcpy(copy.data(),data.data(),sizeof(copy));
    for(unsigned f=0;f<6;++f)faces[f]=(route==2?copy:data).data()+f*Face;
    if(!route){
        Accumulator a;
        for(unsigned f=0;f<6;++f)a.addFaceDirect(f,faces[f],N,N*8);
        return a.finalize(3,17,out);
    }
    return integrateFaces(faces,N,N*8,3,17,out);
}
double observe(const Cube& data,unsigned route,Snapshot& out){
    const auto start=Clock::now();
    const bool lit=integrate(data,out,route);
    const auto stop=Clock::now();
    check=check+out.radiance[7][2]+float(lit);
    return std::chrono::duration<double,std::micro>(stop-start).count();
}
}

int main(){
    Cube input{};
    Snapshot ref{},other{};
    for(auto scene:{"empty","sparse","dense"}){
        std::uint32_t seed=0x9fe5a12b;
        for(auto& h:input){
            seed=1664525u*seed+1013904223u;
            h=scene[0]=='e'||(scene[0]=='s'&&seed%97)?0:std::uint16_t((seed>>16)%0x5100);
        }
        const double first=observe(input,1,other);
        std::printf("scene=%s first_us=%.2f\n",scene,first);
        for(unsigned i=0;i<3;++i){
            if(integrate(input,ref,0)!=integrate(input,other,i)||
               std::memcmp(&ref.radiance,&other.radiance,sizeof(ref.radiance)))return 1;
        }
        std::vector<double> samples[3];
        for(auto& s:samples)s.reserve(1200);
        for(int i=-20;i<600;++i){
            for(unsigned r:{0u,1u,2u,2u,1u,0u}){
                const double us=observe(input,r,other);
                if(i>=0)samples[r].push_back(us);
            }
        }
        const char* names[]={"direct","grid","copy-grid"};
        for(unsigned i=0;i<3;++i){
            auto& v=samples[i];
            std::sort(v.begin(),v.end());
            std::printf("scene=%s route=%s n=%zu p50_us=%.2f p95_us=%.2f p99_us=%.2f\n",
                        scene,names[i],v.size(),v[599],v[1139],v[1187]);
        }
    }
    return check>0?0:1;
}
