#include "fog_clouds.h"
#include "geometry_validation.h"
#include "actor_texture.h"
#include "shader_row_copy.h"
#include "position_bounds_scan.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <algorithm>
#include <fstream>
#include <vector>

using Byte=std::uint8_t;
namespace Geo=NorthlightGeometryValidation;
namespace Fog=NorthlightFogClouds;
namespace Tex=NorthlightActorTexture;
static volatile unsigned observed;

template<class Run>
void measure(const char* label,int iterations,Run run){
    double ns[9];
    for(double& elapsed:ns){
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<iterations;i++){
#if defined(_MSC_VER)
            _ReadWriteBarrier();
#else
            asm volatile("":::"memory");
#endif
            observed=run();
        }
        elapsed=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/iterations;
    }
    std::sort(ns,ns+9);
    std::printf(" %s=%.1f",label,ns[4]);
}
static void validateBounds(){
    namespace Bounds=NorthlightPositionBounds;
    for(unsigned stride:{0u,12u,13u,16u,20u,32u,64u})for(unsigned n:{1u,31u,32u,33u,65u,1024u}){
        const unsigned length=(n-1)*stride+12;
        std::vector<Byte> bytes(length+3,0xff);
        auto* p=bytes.data()+3;
        for(unsigned i=0;i<n;++i){
            const float v[]={float(i)-31.f,float(i+1),float(int(i%13)-5)};
            std::memcpy(p+i*stride,v,12);
        }
        auto check=[&]{
            float a[3],b[3],c[3],d[3];
            const bool valid=Bounds::detail::scanPositionsScalar(p,n,stride,a,b);
            assert(Bounds::scanPositions(p,n,stride,c,d)==valid);
            assert(!std::memcmp(a,c,12)&&!std::memcmp(b,d,12));
        };
        check();
        for(unsigned j:{0u,1u,n/2,n-1})for(unsigned k=0;k<3;++k)for(unsigned bits:{0x80000000u,1u,0x80000001u,0x7f800000u,0xff800000u,0x7f800123u}){
            Byte* q=p+std::min(j,n-1)*stride+4*k;
            Byte old[4];std::memcpy(old,q,4);
            std::memcpy(q,&bits,4);check();std::memcpy(q,old,4);
        }
    }
}
static void validateColors(){
    for(unsigned width=1;width<=128;++width)for(unsigned pad:{0u,1u,13u}){
        const unsigned pitch=4*width+pad;
        std::vector<Byte> src(9*pitch),dst;
        for(unsigned i=0;i<src.size();++i)src[i]=Byte(i*73+19);
        for(auto f:{Tex::Format::BGRA8,Tex::Format::BGRX8}){
            assert(Tex::decode(src.data(),src.size(),width,9,pitch,f,dst));
            for(unsigned y=0;y<9;++y)for(unsigned x=0;x<width;++x){
                auto* a=&src[y*pitch+4*x];auto* b=&dst[(y*width+x)*4];
                assert(b[0]==a[2]&&b[1]==a[1]&&b[2]==a[0]&&b[3]==(f==Tex::Format::BGRA8?a[3]:255));
            }
        }
    }
}
static void validateGeometry(){
    assert(Geo::vertices(nullptr,0)&&Geo::triangles(nullptr,0,0,0));
    for(unsigned n=1;n<80;++n){
        std::vector<Byte> bytes(n*32+n%32);
        auto* p=bytes.data()+n%32;
        assert(Geo::vertices(p,n)&&Geo::triangles(p,n,5,9));
        assert(!Geo::triangles(p,n,0,1)&&!Geo::triangles(p,n,1,0));
        for(unsigned j=0;j<n*8;++j){
            for(unsigned value:{0x7f800000u,0xff800000u,0x7f800001u,0xffc00001u,0x7f7fffffu,0x80000000u,1u}){
                std::memcpy(p+4*j,&value,4);
                assert(Geo::vertices(p,n)==((value&0x7fffffffu)<0x7f800000u));
            }
            if(j<n*4){
                unsigned limit=j%4==3?9:5;
                for(unsigned value:{limit-1,limit,0xffffffffu}){
                    std::memcpy(p+4*j,&value,4);
                    assert(Geo::triangles(p,n,5,9)==(value<limit));
                }
            }
            std::memset(p+4*j,0,4);
        }
    }
}
int main(int argc,char** argv){
    assert(argc>=2);
    validateGeometry();validateColors();validateBounds();
    std::ofstream out(argv[1],std::ios::binary);
    assert(out);
    for(auto seed:{Fog::Seed,0u,7231u,0xffffffffu}){
        auto volume=Fog::generate(seed);
        out.write(reinterpret_cast<const char*>(volume.data()),volume.size());
    }
    out.close();assert(out);
    std::printf("SCENE_SIMD selected=%s",NorthlightSimd::name(NorthlightSimd::support().selected));
    if(argc>2){
        std::vector<Byte> data(65536,0),rgba;
        measure("vertices2048",1000,[&]{return Geo::vertices(data.data(),2048);});
        measure("triangles4096",1000,[&]{return Geo::triangles(data.data(),4096,1024,256);});
        std::vector<Byte> bank(4096),packet(4096);
        measure("single216",100000,[&]{
            NorthlightShaderRows::copy(packet.data()+8,data.data(),216);
            return packet[8];
        });
        measure("mirror216",100000,[&]{
            NorthlightShaderRows::copy(packet.data()+8,data.data(),216,bank.data()+4);
            return packet[8]+bank[4];
        });
        float l[3],h[3];
        for(unsigned i=0;i<data.size();i+=4){float v=float(i);std::memcpy(data.data()+i,&v,4);}
        measure("xyz12",500,[&]{return NorthlightPositionBounds::scanPositions(data.data(),2048,12,l,h)&&h[2]>10.f;});
        measure("xyz32",500,[&]{return NorthlightPositionBounds::scanPositions(data.data(),2048,32,l,h)&&h[2]>10.f;});
        measure("fog64",1,[&]{return Fog::generate()[1786];});
        for(unsigned i=0;i<data.size();i++)data[i]=Byte(i*19);
        measure("bgra128",1000,[&]{return Tex::decode(data.data(),data.size(),128,128,512,Tex::Format::BGRA8,rgba)&&rgba[1];});
        measure("bgrx128",1000,[&]{return Tex::decode(data.data(),data.size(),128,128,512,Tex::Format::BGRX8,rgba)&&rgba[1];});
    }
    std::puts("");
}
