#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace NorthlightMoonClouds {
constexpr unsigned Size=256;
constexpr float TileYards=1536.f;
using Atlas=std::array<std::uint8_t,Size*Size>;

// The projected atlas and its two light sources. The W component of
// the moon row is owned by the native sky visibility pass.
inline void layer(float (&row)[4], float coverage, const char* map, double seconds) {
    row[0]=coverage;
    row[1]=map && !std::strcmp(map,"Northrend") ? 1050.f : 520.f;
    row[2]=float(std::fmod(seconds*.0015,1.));
    row[3]=float(std::fmod(seconds*.0007,1.));
}
inline void sources(float (&moon)[4], float (&sun)[4], const float* moonDir, const float* sunDir, float sunWeight) {
    std::copy_n(moonDir,3,moon);
    std::copy_n(sunDir,3,sun);
    sun[3]=sunWeight;
}

inline const Atlas& atlas(){
    static const Atlas pixels=[] {
        Atlas result{};
        const auto lattice=[](unsigned x,unsigned y,unsigned period){
            std::uint32_t n=(x%period)*0x8da6b343u^(y%period)*0xd8163841u^0x6d2b79f5u;
            n^=n>>16;n*=0x7feb352du;n^=n>>15;n*=0x846ca68bu;n^=n>>16;
            return float(n&0xffffu)/65535.f;
        };
        for(unsigned y=0;y<Size;++y)for(unsigned x=0;x<Size;++x){
            float cloud=0,weight=.53f;
            for(unsigned period:{4u,8u,16u,32u,64u}){
                const float u=(x+.5f)*period/Size,v=(y+.5f)*period/Size;
                const unsigned i=unsigned(u),j=unsigned(v);
                const float tx=u-i,ty=v-j,fx=tx*tx*(3-2*tx),fy=ty*ty*(3-2*ty);
                const float a=lattice(i,j,period),b=lattice(i,j+1,period);
                const float low=a+(lattice(i+1,j,period)-a)*fx,high=b+(lattice(i+1,j+1,period)-b)*fx;
                cloud+=weight*(low+(high-low)*fy);
                weight*=.48f;
            }
            result[y*Size+x]=std::uint8_t(std::lround(255.f*std::clamp(cloud,0.f,1.f)));
        }
        return result;
    }();
    return pixels;
}

struct Field {
    // Offsets are bounded to one atlas tile.
    float layer[4]={}; // coverage, world height, offset U, offset V
    float moon[4]={}; // world direction, share of legacy night direct light to replace
    float sun[4]={}; // world direction, visible solar share for the cloud artwork

    bool active()const{return layer[0]>0&&(moon[2]>0||sun[2]>0);}
    bool sameProjection(const Field& other)const{
        if(!active()&&!other.active())return true;
        return std::equal(layer,layer+4,other.layer)&&std::equal(moon,moon+3,other.moon)&&std::equal(sun,sun+3,other.sun);
    }

    float transmission(const float* point,unsigned body=1)const{
        const auto& direction=body==0?sun:moon;
        if(layer[0]<=0||direction[2]<=0||point[2]>=layer[1])return 1.f;
        const float distance=(layer[1]-point[2])/std::max(direction[2],.025f);
        const float u=(point[0]+direction[0]*distance)/TileYards+layer[2];
        const float v=(point[1]+direction[1]*distance)/TileYards+layer[3];
        if(!std::isfinite(u)||!std::isfinite(v))return 1.f;
        const float x=(u-std::floor(u))*Size-.5f,y=(v-std::floor(v))*Size-.5f;
        const int i=int(std::floor(x)),j=int(std::floor(y));
        const float tx=x-i,ty=y-j;
        const auto texel=[](int a,int b){return float(atlas()[(unsigned(b)&(Size-1))*Size+(unsigned(a)&(Size-1))])/255.f;};
        const float a=texel(i,j),b=texel(i,j+1);
        const float low=a+(texel(i+1,j)-a)*tx,high=b+(texel(i+1,j+1)-b)*tx;
        const float density=std::clamp((low+(high-low)*ty-(.88f-.80f*layer[0]))*5.f,0.f,1.f);
        return std::exp2(-density*density*(3-2*density)*(2+6*layer[0])/std::max(direction[2],.18f));
    }
};

// Probe solves retain one projection until its footprint moves by a probe-scale distance.
inline bool projectionModeChanged(const Field& a,const Field& b){
    if(a.active()!=b.active())return true;
    if(!a.active())return false;
    return std::abs(a.layer[0]-b.layer[0])>=.005f||a.layer[1]!=b.layer[1];
}
inline bool projectionMoved(const Field& a,const Field& b){
    if(!a.active()||!b.active())return false;
    const float dx=std::remainder(a.layer[2]-b.layer[2],1.f),dy=std::remainder(a.layer[3]-b.layer[3],1.f);
    if(std::hypot(dx,dy)*TileYards>=3.f)return true;
    const auto close3=[](const float* p,const float* q,float tol){
        const float d0=p[0]-q[0],d1=p[1]-q[1],d2=p[2]-q[2];
        return d0*d0+d1*d1+d2*d2<=tol*tol;
    };
    return !close3(a.moon,b.moon,.002f)||!close3(a.sun,b.sun,.002f);
}
}
