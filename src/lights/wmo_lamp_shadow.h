#pragma once
#include "world_local_lights.h"
#include "point_shadow_clip.h"
#include "world_gi.h"
#include <cmath>
#include <cstddef>
#include <vector>
#include <algorithm>
#include <utility>
#include <limits>

// A bounded FGS2 fixture tag is resolved to its exact FGL source identity on
// FGS3 instance expansion. Incomplete or ambiguous enclosures fail closed.
namespace NorthlightWmoLampShadow {
// Mesh metadata is immutable within a generation. Index only tagged fixtures;
// validation below still proves ownership against the current light and mesh.
class SourceIndex {
    using Entry=std::pair<uint64_t,size_t>;
    std::vector<Entry> entries;
    const void* data=nullptr;size_t count=0;uint64_t generation=0;bool valid=false;
public:
    using Range=std::pair<std::vector<Entry>::const_iterator,std::vector<Entry>::const_iterator>;
    void clear(){std::vector<Entry>().swap(entries);data=nullptr;count=0;valid=false;}
    template<class Batches> bool prepare(const Batches& batches,uint64_t revision){
        if(valid&&data==batches.data()&&count==batches.size()&&generation==revision)return true;
        valid=false;
        try {
            entries.clear();
            for(size_t i=0;i<batches.size();++i)if(!batches[i].terrain&&batches[i].lampSourceId)
                entries.emplace_back(batches[i].lampSourceId,i);
            std::sort(entries.begin(),entries.end());
            data=batches.data();count=batches.size();generation=revision;valid=true;return true;
        }catch(...){clear();return false;} // Allocation failure retains the linear ownership proof.
    }
    Range find(uint64_t source)const{
        return {std::lower_bound(entries.begin(),entries.end(),Entry{source,0}),
                std::upper_bound(entries.begin(),entries.end(),Entry{source,size_t(-1)})};
    }
};
inline bool matches(const NorthlightLocalLights::Light& light,uint64_t sourceId,unsigned triangles,
                    NorthlightGI::Vec3 low,NorthlightGI::Vec3 high){
    const bool native=(light.kind==2||(light.kind==3&&!(light.flags&NorthlightLocalLights::GlassEmitter)))&&(light.flags&NorthlightLocalLights::CastShadow);
    if((!native&&(!(light.flags&NorthlightLocalLights::GlassEmitter)||(light.kind!=1&&light.kind!=3)))||
       !NorthlightPointShadow::ownEmitter(light.sourceId,sourceId)||(native?(!triangles||triangles>4096):triangles!=8)||
       !(light.attenuationEnd>0.f)||!std::isfinite(light.attenuationEnd)||
       light.attenuationStart<0.f||!std::isfinite(light.attenuationStart))return false;
    const float radius=light.kind==1||native?light.attenuationEnd:light.attenuationStart;
    if(!(radius>0.f))return false;
    const float lo[3]={low.x,low.y,low.z},hi[3]={high.x,high.y,high.z};float distance=0;
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(lo[i])||!std::isfinite(hi[i])||lo[i]>hi[i]||hi[i]-lo[i]>2.f*radius||
           !std::isfinite(light.position[i]))return false;
        if((light.kind==1||native)&&(light.position[i]<lo[i]-.02f||light.position[i]>hi[i]+.02f))return false;
        const float delta=(lo[i]+hi[i])*.5f-light.position[i];distance+=delta*delta;
    }
    const float tolerance=.02f+.12f*radius;
    return light.kind==1||native||distance<=tolerance*tolerance;
}
template<class Batches>
inline size_t unique(const NorthlightLocalLights::Light& light,const Batches& batches,const SourceIndex::Range* candidates=nullptr){
    size_t found=size_t(-1);
    if(!(light.flags&NorthlightLocalLights::CastShadow))return found;
    const size_t count=candidates?size_t(candidates->second-candidates->first):batches.size();
    for(size_t at=0;at<count;++at){const size_t i=candidates?(candidates->first+at)->second:at;const auto& b=batches[i];
        if(!b.terrain&&matches(light,b.lampSourceId,b.count,b.boundsLow,b.boundsHigh)){
            if(found!=size_t(-1))return size_t(-1);found=i;
        }}
    return found;
}
// One M2 bulb can span several materials/components. Ownership comes from the
// same FGS3 instance/source identity; keep the legacy WMO uniqueness contract.
template<class Batches>
std::vector<size_t> parts(const NorthlightLocalLights::Light& light,const Batches& batches,const SourceIndex::Range* candidates=nullptr){
    if(light.kind==1||(light.flags&NorthlightLocalLights::GlassEmitter)){
        const size_t i=unique(light,batches,candidates);return i==size_t(-1)?std::vector<size_t>{}:std::vector<size_t>{i};
    }
    std::vector<size_t> result;unsigned triangles=0;NorthlightGI::Vec3 lo{},hi{};
    const size_t count=candidates?size_t(candidates->second-candidates->first):batches.size();
    for(size_t at=0;at<count;++at){const size_t i=candidates?(candidates->first+at)->second:at;const auto& b=batches[i];
        if(b.terrain||!NorthlightPointShadow::ownEmitter(light.sourceId,b.lampSourceId))continue;
        if(!b.lampTriangles||b.lampTriangles->size()!=b.count||b.count>4096-triangles)return {};
        const float low[]={b.boundsLow.x,b.boundsLow.y,b.boundsLow.z},high[]={b.boundsHigh.x,b.boundsHigh.y,b.boundsHigh.z};
        for(unsigned k=0;k<3;++k)if(!std::isfinite(low[k])||!std::isfinite(high[k])||low[k]>high[k])return {};
        for(size_t other:result)if(b.lampTriangles==batches[other].lampTriangles)return {};
        if(result.empty()){lo=b.boundsLow;hi=b.boundsHigh;}
        else {lo={std::min(lo.x,b.boundsLow.x),std::min(lo.y,b.boundsLow.y),std::min(lo.z,b.boundsLow.z)};
              hi={std::max(hi.x,b.boundsHigh.x),std::max(hi.y,b.boundsHigh.y),std::max(hi.z,b.boundsHigh.z)};}
        triangles+=b.count;result.push_back(i);
    }
    if(!matches(light,light.sourceId,triangles,lo,hi))return {};
    return result;
}
// In a view -> world round trip the common translation can lose several
// float steps on a large axis (four at x = -8487 in Stormwind). Do not
// expand other axes or allow that error to change the shape of the glass.
inline constexpr float VertexTolerance=.0025f;
inline constexpr float MaxRoundTripTolerance=.006f;
inline float axisTolerance(float low,float high){
    const float scale=std::max(std::fabs(low),std::fabs(high));
    return std::clamp(5.f*std::numeric_limits<float>::epsilon()*scale,VertexTolerance,MaxRoundTripTolerance);
}
inline bool coincidentAxis(float a,float b,float c,float tolerance){
    if(!(std::fabs(a)<=tolerance&&std::fabs(b)<=tolerance&&std::fabs(c)<=tolerance))return false;
    return tolerance==VertexTolerance||std::max({std::fabs(a),std::fabs(b),std::fabs(c)})<=VertexTolerance||
        std::max({a,b,c})-std::min({a,b,c})<=VertexTolerance;
}
// Bounds only reject candidates. Every submitted triangle must coincide with
// this source's tagged shell; a frame/foreign/coincident-bounds mesh stays.
template<class Triangles> std::vector<bool> matching(const Triangles& shell,const Triangles& submitted,bool viewRoundTrip){
    if(shell.empty()||shell.size()>4096||submitted.empty()||submitted.size()>4096)return {};
    auto low=shell.front()[0],high=low;
    for(const auto& triangle:shell)for(const auto& point:triangle){
        low.x=std::min(low.x,point.x);low.y=std::min(low.y,point.y);low.z=std::min(low.z,point.z);
        high.x=std::max(high.x,point.x);high.y=std::max(high.y,point.y);high.z=std::max(high.z,point.z);
    }
    const float tx=viewRoundTrip?axisTolerance(low.x,high.x):VertexTolerance;
    const float ty=viewRoundTrip?axisTolerance(low.y,high.y):VertexTolerance;
    const float tz=viewRoundTrip?axisTolerance(low.z,high.z):VertexTolerance;
    // Bounded proof; unusually expensive/ambiguous geometry keeps casting.
    size_t work=0;std::vector<bool> result,used(shell.size());result.reserve(submitted.size());
    for(const auto& t:submitted){bool found=false,duplicate=false;
        // A triangle that matches the shell must have its first vertex in
        // the expanded shell box. Preserve the original matching work limit.
        const auto& p=t[0];
        if(low.x-p.x>tx||p.x-high.x>tx||low.y-p.y>ty||p.y-high.y>ty||
           low.z-p.z>tz||p.z-high.z>tz){
            work+=shell.size();
            if(work>1u<<20)return {};
            result.push_back(false);
            continue;
        }
        for(size_t i=0;i<shell.size();++i){const auto& s=shell[i];if(++work>1u<<20)return {};bool same=false;
            for(unsigned k=0;k<3&&!same;++k){
                const auto& a=s[k];
                if(std::fabs(p.x-a.x)>tx||std::fabs(p.y-a.y)>ty||std::fabs(p.z-a.z)>tz)continue;
                const auto aligned=[&](const auto& b,const auto& c){
                    return coincidentAxis(p.x-a.x,t[1].x-b.x,t[2].x-c.x,tx)&&
                           coincidentAxis(p.y-a.y,t[1].y-b.y,t[2].y-c.y,ty)&&
                           coincidentAxis(p.z-a.z,t[1].z-b.z,t[2].z-c.z,tz);
                };
                same=aligned(s[(k+1)%3],s[(k+2)%3])||aligned(s[(k+2)%3],s[(k+1)%3]);
            }
            if(same){if(used[i])duplicate=true;else{used[i]=true;found=true;break;}}}
        if(!found&&duplicate)return {}; // Cannot distinguish coincident frame/overlay triangles.
        result.push_back(found);
    }
    return result;
}
}
