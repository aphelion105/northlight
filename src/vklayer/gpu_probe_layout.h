#pragma once
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_static_world_data.h"
#include <cstring>
#include <span>

namespace nlvk::gpu_probe {
using NorthlightGI::Vec3;
constexpr unsigned MaxBatch=1024;
// Keep the first response short. Later batches amortize the wait for submission.
constexpr unsigned batchLimit(unsigned rays,bool expanded){
    return std::min(expanded?MaxBatch:512u,(expanded?65536u:32768u)/std::max(1u,rays));
}
struct Input { Vec3 position; uint32_t seed; };
struct Answer {
    Input key{};
    NorthlightGI::ProbeResponse response{};
    std::unique_ptr<NorthlightGI::AngularSkyResponse> angular;
};
struct alignas(16) Vector {
    float x,y,z,w;
    Vec3 rgb()const{return {x,y,z};}
    bool finite()const{return std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z)&&std::isfinite(w);}
};
inline Vector pack(Vec3 v,float w=0){return {v.x,v.y,v.z,w};}
struct alignas(16) Key { uint32_t offset,index,seed,serial; };
struct Header {
    uint32_t rays,bounces,points,sectors;
    Vector upReach,sunBias,sunPower,moon,moonPower;
};
struct Point { Vector positionStart,powerEnd; };
struct Request { float x,y,z;uint32_t seed;Key key; };
struct Result {
    Key key;
    uint32_t samples,backs,valid,sectors;
    Vector moments[6],coefficients[16];
};
constexpr unsigned Sectors=NorthlightAuroraSource::SectorCount;
static_assert(NorthlightAuroraSource::AzimuthCount==8&&NorthlightAuroraSource::HeightCount==4);
static_assert(sizeof(Header)==96&&offsetof(Header,upReach)==16&&offsetof(Header,sunBias)==32&&
              offsetof(Header,sunPower)==48&&offsetof(Header,moon)==64&&offsetof(Header,moonPower)==80);
static_assert(sizeof(Point)==32&&offsetof(Point,powerEnd)==16&&sizeof(Request)==32&&
              offsetof(Request,seed)==12&&offsetof(Request,key)==16);
static_assert(sizeof(Result)==384&&offsetof(Result,samples)==16&&offsetof(Result,moments)==32&&
              offsetof(Result,coefficients)==128);
inline uint32_t stride(bool angular){return sizeof(Result)+(angular?Sectors*4*sizeof(Vector):0);}

inline bool decode(std::span<const std::byte> data,std::span<const Input> keys,const Header& h,
                   uint32_t serial,std::vector<Answer>& answers){
    if((h.sectors&&h.sectors!=Sectors)||keys.empty()||keys.size()>MaxBatch||
       data.size()!=keys.size()*stride(h.sectors!=0))return false;
    std::vector<Answer> batch(keys.size());
    for(size_t i=0;i<keys.size();++i){
        const auto offset=i*stride(h.sectors!=0);
        Result r{};
        std::memcpy(&r,data.data()+offset,sizeof r);
        if(r.key.offset!=offset/16||r.key.index!=i||r.key.seed!=keys[i].seed||r.key.serial!=serial||
           r.samples!=h.rays||r.backs>r.samples||r.valid>1||r.sectors!=h.sectors||
           (r.valid&&r.backs>r.samples/4))return false;
        auto& a=batch[i];
        a.key=keys[i];
        auto& p=a.response.fixed;
        p.position=a.key.position;p.maxDistance=h.upReach.w;
        p.samples=r.samples;p.backFaceSamples=r.backs;p.valid=r.valid!=0;
        for(unsigned j=0;j<6;++j){
            const auto m=r.moments[j];
            if(!m.finite()||m.x<0||m.y<0)return false;
            p.moments[j]={m.x,m.y};
        }
        if(h.sectors)a.angular=std::make_unique<NorthlightGI::AngularSkyResponse>();
        for(unsigned j=0;j<16+4*h.sectors;++j){
            Vector v{};
            std::memcpy(&v,data.data()+offset+offsetof(Result,coefficients)+j*sizeof(Vector),sizeof v);
            if(!v.finite()||(!p.valid&&(v.x||v.y||v.z)))return false;
            if(j<12)a.response.sources[j/4][j%4]=v.rgb();
            else if(j<16)p.sh[j%4]=v.rgb();
            else a.angular->sectors[j/4-4][j%4]=v.rgb();
        }
    }
    answers.swap(batch);
    return true;
}
}
#endif
