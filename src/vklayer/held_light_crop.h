#pragma once
// Which static casters a point-light shadow loads: exactly around a fixed lamp, or a wider crop that a held light can walk in.
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace nlvk {
struct PointCasterKey {
    std::string map;
    uint64_t source=0;
    std::array<float,4> pose{};
    float slack=0;   // yards per axis the light may move from `pose` with these casters; pose[3] includes them
    bool skipOwnModel=false;
    uint64_t skipUid=0;
    std::string skipModelKey;
    friend uint64_t casterTag(const PointCasterKey& key){return key.source;}
    bool operator==(const PointCasterKey& other)const{
        return source==other.source&&pose==other.pose&&slack==other.slack&&map==other.map&&
               skipOwnModel==other.skipOwnModel&&skipUid==other.skipUid&&skipModelKey==other.skipModelKey;
    }
};

// A held light moves every frame and a crop takes longer than that to load. Its crop is wider than its range, and the next one
// is loaded once the light is Follow yards from the middle.
namespace held_crop {
inline constexpr float Slack=4.f,Follow=2.f;
inline bool holds(const PointCasterKey& key,const PointCasterKey& light,float yards){
    if(!key.slack||key.source!=light.source||key.map!=light.map||light.pose[3]>key.pose[3]-key.slack)return false;
    for(unsigned axis=0;axis<3;++axis)if(!(std::fabs(light.pose[axis]-key.pose[axis])<=yards))return false;
    return true;
}
// `pending` (null: nothing loads) stays wanted while the light is inside it, so a load is never abandoned halfway.
inline PointCasterKey follow(const PointCasterKey& light,const PointCasterKey* pending,const PointCasterKey& resident,const PointCasterKey& rejected){
    if(pending&&holds(*pending,light,Slack))return *pending;
    for(const auto* key:{&resident,&rejected})if(holds(*key,light,Follow))return *key;
    PointCasterKey next=light;
    for(unsigned axis=0;axis<3;++axis)next.pose[axis]=std::round(light.pose[axis]);
    next.slack=Slack;next.pose[3]=std::ceil(light.pose[3])+Slack;
    return next;
}
// Cube faces that can see the box from anywhere within `slack` yards of `centre` on each axis.
inline unsigned faces(const float* centre,float slack,const float* low,const float* high){
    float lo[3],hi[3],nearest[3];
    for(unsigned axis=0;axis<3;++axis){
        lo[axis]=low[axis]-centre[axis]-slack;hi[axis]=high[axis]-centre[axis]+slack;
        nearest[axis]=lo[axis]>0?lo[axis]:hi[axis]<0?-hi[axis]:0;
    }
    unsigned mask=0;
    for(unsigned face=0;face<6;++face){
        const unsigned axis=face/2;
        const float ahead=(face&1)?-lo[axis]:hi[axis],reach=ahead*1.02f+.05f;   // the faces overlap by half a texel
        if(ahead>0&&nearest[(axis+1)%3]<=reach&&nearest[(axis+2)%3]<=reach)mask|=1u<<face;
    }
    return mask;
}
}
}
