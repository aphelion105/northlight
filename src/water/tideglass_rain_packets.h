#pragma once
#include "frame_values.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace NorthlightTideglass {
// Rain::RealizePacket writes one PCT triangle per impact. Corners are
// encoded in alpha, with identical positions and packet-relative times.
struct RainVertex {float x,y,z;std::uint32_t corner;float start,end;};
static_assert(sizeof(RainVertex)==24);
inline constexpr unsigned MaxRainParticles=6144;
inline constexpr double RainClockRate=1000./1024.;
inline bool rainTriangle(const RainVertex* v){
    if(!(v->end>v->start && v->end-v->start<1.f && std::abs(v->start)<60.f &&
         std::abs(v->x)<100000.f && std::abs(v->y)<100000.f && std::abs(v->z)<100000.f))return false;
    for(unsigned i=0;i<3;++i)
        if(v[i].corner!=(i<<24)||std::memcmp(v,v+i,12)||v[i].start!=v->start||v[i].end!=v->end)return false;
    return true;
}

class RainPackets {
    struct Packet {RainVertex first;unsigned count;double epoch;std::vector<RainVertex> drops;};
    std::vector<Packet> packets;
    std::size_t stored=0;
    void expire(double now){
        packets.erase(std::remove_if(packets.begin(),packets.end(),[&](const Packet& p){
            if(now-p.epoch<=(p.drops.back().start+kWaterSplashRingSeconds)/RainClockRate)return false;
            stored-=p.count;return true;
        }),packets.end());
    }
public:
    void reset(){packets.clear();stored=0;}
    // read(first,count,out) copies vertices. The game draws a packet for many frames and its
    // memory can be slow to read, so a known packet costs one triangle.
    // The game can reuse the allocation before the last ring has faded.
    // Copy only the first vertex of each verified triangle.
    template<class Read,class=decltype(std::declval<Read&>()(0u,1u,static_cast<RainVertex*>(nullptr)))>
    bool capture(Read read,unsigned count,double now,float age){
        if(!count||count>MaxRainParticles||!(age>=0&&age<60))return false;
        RainVertex tri[3];
        if(!read(0u,3u,tri)||!rainTriangle(tri))return false;
        expire(now);
        const double epoch=now-age/RainClockRate;
        for(auto& p:packets)if(p.count==count&&!std::memcmp(&p.first,tri,sizeof p.first)){
            if(age>0 && std::abs(epoch-p.epoch)<.15)p.epoch=epoch;
            return true;
        }
        if(stored+count>4*MaxRainParticles||packets.size()>=64)return false;
        std::vector<RainVertex> vertices(3*std::size_t(count));
        if(!read(0u,3*count,vertices.data()))return false;
        Packet packet{tri[0],count,epoch,{}};
        packet.drops.reserve(count);
        for(unsigned i=0;i<count;++i){
            if(!rainTriangle(&vertices[3*std::size_t(i)]))return false;
            packet.drops.push_back(vertices[3*std::size_t(i)]);
        }
        std::sort(packet.drops.begin(),packet.drops.end(),[](auto& a,auto& b){return a.start<b.start;});
        packets.push_back(std::move(packet));stored+=count;
        return true;
    }
    bool capture(const void* data,unsigned count,double now,float age){
        return data&&capture([data](unsigned first,unsigned n,RainVertex* out){
            std::memcpy(out,static_cast<const unsigned char*>(data)+first*sizeof *out,n*sizeof *out);
            return true;
        },count,now,age);
    }
    void sample(double now,const float* eye,std::vector<WaterSplash>& out){
        expire(now);out.clear();
        for(const auto& p:packets){
            const auto time=float((now-p.epoch)*RainClockRate);
            for(const auto& d:p.drops){
                if(d.start>time)break;
                const float age=time-d.start,x=d.x-eye[0],y=d.y-eye[1];
                if(age<kWaterSplashRingSeconds && x*x+y*y<=kWaterSplashReach*kWaterSplashReach)
                    out.push_back({d.x,d.y,d.z,age});
            }
        }
        if(out.size()>kWaterMaxSplashes){
            auto distance=[&](const WaterSplash& s){float x=s.x-eye[0],y=s.y-eye[1];return x*x+y*y;};
            std::nth_element(out.begin(),out.begin()+kWaterMaxSplashes,out.end(),
                [&](const auto& a,const auto& b){return distance(a)<distance(b);});
            out.resize(kWaterMaxSplashes);
        }
    }
};
}
