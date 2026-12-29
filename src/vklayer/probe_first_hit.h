#pragma once
// CPU side of probe_first_hit.comp: scene and ray packing, and turning its answers back into the CPU's own hits.
// Kept free of Vulkan.
#include "world_gi.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace nlvk {
// The GPU sees every triangle grown by this many yards in its own plane and reports a ray only when no second
// triangle lies this close to the hit. Rounding on either side stays below it, so a triangle the CPU would hit is
// seen as well. The exception is a ray within about .001 radians of a triangle's plane that also grazes its edge.
inline constexpr float ProbeHitMargin=.01f;
// The CPU test's error grows as a triangle gets thinner: up to this many yards divided by height/length.
// Where that exceeds the margin the triangle is a needle, and every ray that comes near it goes to the CPU.
inline constexpr float ProbeHitNeedleError=2e-4f;
inline constexpr float ProbeHitNeedle=ProbeHitNeedleError/ProbeHitMargin;
// Beyond this distance from the scene centre a float is too coarse for the margin.
inline constexpr float ProbeHitExtent=2048.f;
inline constexpr uint32_t ProbeHitMiss=0xffffffffu,ProbeHitUncertain=0xfffffffeu;

struct ProbeHitRay {float origin[3],reach,direction[3],unused;};
struct ProbeHitResult {uint32_t triangle;float distance;};
struct ProbeHitPush {uint32_t count;float margin,needleError;};
static_assert(sizeof(ProbeHitRay)==32&&sizeof(ProbeHitResult)==8&&sizeof(ProbeHitPush)==12);

struct ProbeHitScene {
    NorthlightGI::Vec3 centre;
    std::vector<float> positions;        // geometry 0, opaque: three xyz corners per triangle, in the scene's order
    std::vector<float> needles;          // geometry 1, not opaque: needles alone, in any order
    float needleError=0;                 // 0 without needles
    std::vector<uint8_t> alwaysOpaque;   // per material
    uint32_t triangles()const{return uint32_t(positions.size()/9);}
};

namespace probehit {
struct Point {double x,y,z;};
inline Point operator-(Point a,Point b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Point operator+(Point a,Point b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Point operator*(Point a,double s){return {a.x*s,a.y*s,a.z*s};}
inline double dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Point cross(Point a,Point b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline double length(Point a){return std::sqrt(dot(a,a));}

// Height over the longest edge. `longest` is that edge's first corner.
inline double thinness(const Point (&p)[3],unsigned& longest){
    double edge[3];
    for(unsigned i=0;i<3;++i)edge[i]=length(p[(i+1)%3]-p[i]);
    longest=unsigned(std::max_element(edge,edge+3)-edge);
    return length(cross(p[1]-p[0],p[2]-p[0]))/(edge[longest]*edge[longest]);
}
// A right triangle around the bounding rectangle, which grows by `along` the longest edge and by `across` it.
inline void box(Point (&p)[3],unsigned longest,double along,double across){
    const Point base=p[longest],edge=p[(longest+1)%3]-base,side=p[(longest+2)%3]-base;
    const double width=length(edge);
    const Point x=edge*(1/width),rise=side-x*dot(side,x);
    const double height=length(rise);
    const Point y=rise*(1/height),corner=base-x*along-y*across;
    p[0]=corner;
    p[1]=corner+x*(2*(width+2*along));
    p[2]=corner+y*(2*(height+2*across));
}
// Moves all three edges outwards by margin. A sharp corner would run far away, so those triangles get the box.
inline void grow(Point (&p)[3],unsigned longest,double margin){
    Point along[3],moved[3];
    for(unsigned i=0;i<3;++i){const Point e=p[(i+1)%3]-p[i];along[i]=e*(1/length(e));}
    const double limit=std::max(16*margin,.1*length(p[(longest+1)%3]-p[longest]));
    for(unsigned i=0;i<3;++i){
        const Point next=along[i],previous=along[(i+2)%3]*-1;
        const Point offset=(next+previous)*(-margin/length(cross(next,previous)));
        if(!(length(offset)<=limit)){box(p,longest,margin,margin);return;}
        moved[i]=p[i]+offset;
    }
    for(unsigned i=0;i<3;++i)p[i]=moved[i];
}
inline void store(const Point (&p)[3],float* to){
    for(unsigned k=0;k<3;++k){to[k*3]=float(p[k].x);to[k*3+1]=float(p[k].y);to[k*3+2]=float(p[k].z);}
}
}

// False: the whole scene stays on the CPU.
inline bool prepareProbeHitScene(const NorthlightGI::BVH& bvh,ProbeHitScene& out){
    using namespace NorthlightGI;
    const auto& scene=bvh.scene();
    out={};
    if(!bvh.fast()||scene.triangles.empty()||scene.triangles.size()>=ProbeHitUncertain)return false;
    Vec3 low=scene.vertices[scene.triangles[0].v0].position,high=low;
    for(const auto& t:scene.triangles)for(uint32_t v:{t.v0,t.v1,t.v2}){
        const Vec3 p=scene.vertices[v].position;
        low={std::min(low.x,p.x),std::min(low.y,p.y),std::min(low.z,p.z)};
        high={std::max(high.x,p.x),std::max(high.y,p.y),std::max(high.z,p.z)};
    }
    // Whole yards, so subtracting it from a far away position does not round.
    out.centre={std::floor((low.x+high.x)*.5f),std::floor((low.y+high.y)*.5f),std::floor((low.z+high.z)*.5f)};
    const Vec3 reach=high-out.centre;
    if(!(std::max({reach.x,reach.y,reach.z})<ProbeHitExtent))return false;
    out.alwaysOpaque=bvh.opaqueMaterials();
    out.positions.resize(scene.triangles.size()*9);
    float* write=out.positions.data();
    for(uint32_t i=0;i<scene.triangles.size();++i,write+=9){
        // A NaN x keeps the triangle's index but takes it out of the search.
        std::fill(write,write+9,std::numeric_limits<float>::quiet_NaN());
        if(!bvh.traceable(i))continue;
        const auto& t=scene.triangles[i];
        const uint32_t corner[]={t.v0,t.v1,t.v2};
        probehit::Point p[3];
        for(unsigned k=0;k<3;++k){
            const Vec3 v=scene.vertices[corner[k]].position;
            p[k]={double(v.x)-out.centre.x,double(v.y)-out.centre.y,double(v.z)-out.centre.z};
        }
        unsigned longest;
        const double thin=probehit::thinness(p,longest);
        if(thin>=ProbeHitNeedle){
            probehit::grow(p,longest,ProbeHitMargin);
            probehit::store(p,write);
            continue;
        }
        const double error=std::min(ProbeHitNeedleError/thin,double(ProbeHitExtent));
        probehit::box(p,longest,ProbeHitMargin+error,ProbeHitMargin);
        out.needles.resize(out.needles.size()+9);
        probehit::store(p,out.needles.data()+out.needles.size()-9);
        out.needleError=std::max(out.needleError,float(error)*1.001f);
    }
    return true;
}

// Fills `rays` entries. False: this probe is too far out, trace it on the CPU.
inline bool packProbeHitRays(const ProbeHitScene& scene,NorthlightGI::Vec3 position,uint32_t seed,unsigned rays,
                             float reach,ProbeHitRay* out){
    using namespace NorthlightGI;
    const Vec3 o=position-scene.centre;
    if(rays<6||rays>64||!(std::max({std::fabs(o.x),std::fabs(o.y),std::fabs(o.z),reach})<ProbeHitExtent))return false;
    std::array<Vec3,64> directions;
    probeFirstHitDirections(seed,rays,directions);
    for(unsigned i=0;i<rays;++i){
        const Vec3 d=normalized(directions[i]);
        out[i]={{o.x,o.y,o.z},reach,{d.x,d.y,d.z},0};
    }
    return true;
}

// True when `hit` is what BVH::trace would return, bit for bit. Otherwise the ray needs that trace.
// The grazing rays described at ProbeHitMargin can return true with another triangle or a miss.
inline bool readProbeHit(const NorthlightGI::BVH& bvh,const ProbeHitScene& scene,NorthlightGI::Vec3 origin,
                         NorthlightGI::Vec3 direction,float reach,const ProbeHitResult& result,NorthlightGI::RayHit& hit){
    hit={};
    if(result.triangle==ProbeHitUncertain)return false;
    if(result.triangle==ProbeHitMiss){hit.distance=reach;return true;}
    return bvh.surfaceHit(result.triangle,origin,direction,.0005f,reach,scene.alwaysOpaque,hit)&&
        std::fabs(hit.distance-result.distance)<=ProbeHitMargin&&
        std::fabs(hit.distance-.02f)>ProbeHitMargin;   // .02 decides whether the probe is valid
}

// The solver traces every ray left without its ready bit.
inline NorthlightGI::ProbeFirstHits readProbeHits(const NorthlightGI::BVH& bvh,const ProbeHitScene& scene,
                                                  NorthlightGI::Vec3 position,uint32_t seed,unsigned rays,float reach,
                                                  const ProbeHitResult* results){
    using namespace NorthlightGI;
    ProbeFirstHits out;
    out.position=position;out.seed=seed;out.rays=rays;out.maxDistance=reach;
    std::array<Vec3,64> directions;
    probeFirstHitDirections(seed,rays,directions);
    for(unsigned i=0;i<rays&&i<64;++i)
        if(readProbeHit(bvh,scene,position,directions[i],reach,results[i],out.hits[i]))out.ready|=uint64_t(1)<<i;
    return out;
}
}
