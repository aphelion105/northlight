#pragma once
// What one probe solve needs (lights-gi plan steps 14-15), kept free of Vulkan so tests/vklayer_logic.cpp can include it:
// the request, the actor roots that feed D3D9's DynamicProbeLayer and the box scene built from them.

#include "../gi/world_probe_progress.h"
#include "../sky/aurora_source.h"
#include "../sky/moon_cloud_field.h"
#include "probe_arrival_measure.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nlvk {
using ProbeVec=NorthlightGI::Vec3;

// `centre` is the probe window's centre (GIProbeAhead applied), `geometryCentre` the geometry crop's. `actors` are the actor roots
// (quantizeActorRoots output); `actorHash` is 0 when there are none.
struct ProbeRequest {
    using V=ProbeVec;
    std::string map;
    V camera,centre,geometryCentre,sunDirection,sunIrradiance,sky;
    V moonDirection{0,0,1},moonIrradiance{0,0,0};
    NorthlightMoonClouds::Field moonClouds;
    std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora;
    unsigned rays=32,bounces=2,threads=1;
    unsigned geometryBuildLanes=0;
    float radius=288.f;
    bool fast=true;
    std::vector<V> actors;
    uint64_t actorHash=0;
    ProbeArrivalTag measure;   // never part of the comparisons below

    static bool moonCloudsModeChanged(const NorthlightMoonClouds::Field& a,const NorthlightMoonClouds::Field& b){
        if(a.active()!=b.active())return true;
        if(!a.active())return false;
        return std::abs(a.layer[0]-b.layer[0])>=.005f||a.layer[1]!=b.layer[1];
    }
    static bool moonCloudsMoved(const NorthlightMoonClouds::Field& a,const NorthlightMoonClouds::Field& b){
        if(!a.active()||!b.active())return false;
        const float dx=std::remainder(a.layer[2]-b.layer[2],1.f),dy=std::remainder(a.layer[3]-b.layer[3],1.f);
        if(std::hypot(dx,dy)*NorthlightMoonClouds::TileYards>=3.f)return true;
        const auto close3=[](const float* p,const float* q,float tol){
            const float d0=p[0]-q[0],d1=p[1]-q[1],d2=p[2]-q[2];
            return d0*d0+d1*d1+d2*d2<=tol*tol;
        };
        return !close3(a.moon,b.moon,.002f)||!close3(a.sun,b.sun,.002f);
    }
    static bool sameMoonClouds(const NorthlightMoonClouds::Field& a,const NorthlightMoonClouds::Field& b){
        return !moonCloudsModeChanged(a,b)&&!moonCloudsMoved(a,b);
    }
    static bool sameAurora(const std::shared_ptr<const NorthlightAuroraSource::Snapshot>& a,
                           const std::shared_ptr<const NorthlightAuroraSource::Snapshot>& b){
        if(a==b)return true;
        if(!a||!b)return false;
        return a->selection==b->selection&&a->revision==b->revision;
    }

    // The inputs that make an existing probe stale (D3D9's sameStaticLighting plus the solver settings).
    bool sameLightingWithoutAuroraRevision(const ProbeRequest& o)const{
        const auto close=[](V a,V b,float tolerance){const V d=a-b;return NorthlightGI::dot(d,d)<=tolerance*tolerance;};
        return map==o.map&&rays==o.rays&&bounces==o.bounces&&fast==o.fast&&radius==o.radius&&
            close(sunDirection,o.sunDirection,.02f)&&close(sunIrradiance,o.sunIrradiance,.02f)&&
            close(moonDirection,o.moonDirection,.02f)&&close(moonIrradiance,o.moonIrradiance,.02f)&&
            close(sky,o.sky,.02f)&&sameMoonClouds(moonClouds,o.moonClouds);
    }
    bool sameLighting(const ProbeRequest& o)const{
        return sameLightingWithoutAuroraRevision(o)&&sameAurora(aurora,o.aurora);
    }
    // True when only an animated Aurora revision changed (same selection) while a solve is in flight.
    bool deferAnimatedAuroraAfter(const ProbeRequest& submitted,bool solveInFlight,float geometryReuse)const{
        if(!solveInFlight||!aurora||!submitted.aurora||aurora->selection!=submitted.aurora->selection)return false;
        const auto a=NorthlightGI::probeWindowOrigin(centre),b=NorthlightGI::probeWindowOrigin(submitted.centre);
        if(a.x!=b.x||a.y!=b.y||a.z!=b.z||!sameActors(submitted)||!sameLightingWithoutAuroraRevision(submitted))return false;
        const auto moved=geometryCentre-submitted.geometryCentre;
        return NorthlightGI::dot(moved,moved)<geometryReuse*geometryReuse;
    }
    // Whether a solve for `o` would produce the same static probes as one for this request. Actor-blind: an actor-only change
    // must not cancel a running static pass.
    bool sameSolve(const ProbeRequest& o)const{
        const auto a=NorthlightGI::probeWindowOrigin(centre),b=NorthlightGI::probeWindowOrigin(o.centre);
        return sameLighting(o)&&a.x==b.x&&a.y==b.y&&a.z==b.z;
    }
    bool sameActors(const ProbeRequest& o)const{return actorHash==o.actorHash;}
    // True when `submitted` already covers this request: same solve, same actors, geometry centre moved less than `geometryReuse`.
    bool redundantAfter(const ProbeRequest& submitted,float geometryReuse)const{
        // A scheduling change needs a worker update even at a stationary camera.
        // It does not change the lighting or invalidate already solved probes.
        if(threads!=submitted.threads||geometryBuildLanes!=submitted.geometryBuildLanes||
           !sameSolve(submitted)||!sameActors(submitted))return false;
        const auto moved=geometryCentre-submitted.geometryCentre;
        return NorthlightGI::dot(moved,moved)<geometryReuse*geometryReuse;
    }
};

// Actor roots (world positions xyz triples): quantized to 0.25 yd, deduplicated, the `cap` nearest to `camera` kept, then sorted
// lexicographically so equal sets give equal hashes.
inline std::vector<ProbeVec> quantizeActorRoots(const float* xyz,size_t count,ProbeVec camera,size_t cap=128){
    std::vector<ProbeVec> roots;
    const auto snap=[](float v){return std::floor(v*4.f+.5f)/4.f;};
    for(size_t i=0;xyz&&i<count;++i){
        const float x=xyz[3*i],y=xyz[3*i+1],z=xyz[3*i+2];
        if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z))continue;
        roots.push_back({snap(x),snap(y),snap(z)});
    }
    const auto before=[](const ProbeVec& a,const ProbeVec& b){return a.x!=b.x?a.x<b.x:a.y!=b.y?a.y<b.y:a.z<b.z;};
    std::sort(roots.begin(),roots.end(),before);
    roots.erase(std::unique(roots.begin(),roots.end(),[](const ProbeVec& a,const ProbeVec& b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}),roots.end());
    if(roots.size()>cap){
        const auto distance=[&](const ProbeVec& p){const ProbeVec d=p-camera;return NorthlightGI::dot(d,d);};
        std::stable_sort(roots.begin(),roots.end(),[&](const ProbeVec& a,const ProbeVec& b){return distance(a)<distance(b);});
        roots.resize(cap);
        std::sort(roots.begin(),roots.end(),before);
    }
    return roots;
}

// FNV-1a over the quantized quarter-yard coordinates; 0 only for no roots.
inline uint64_t actorRootsHash(const std::vector<ProbeVec>& roots){
    if(roots.empty())return 0;
    uint64_t h=1469598103934665603ull;
    for(const auto& r:roots)for(const float v:{r.x,r.y,r.z}){
        const uint32_t q=uint32_t(int32_t(std::lround(v*4.f)));
        for(unsigned b=0;b<4;++b){h^=(q>>(8*b))&0xffu;h*=1099511628211ull;}
    }
    return h?h:1;
}

// One axis-aligned 1x1x2-yard box standing on each root, outward normals and winding, one material (the root's index) per box:
// DynamicProbeLayer keeps one bounds per material.
inline NorthlightGI::WorldScene actorBoxScene(const std::vector<ProbeVec>& roots){
    using namespace NorthlightGI;
    WorldScene scene;
    scene.materials.resize(roots.size());
    for(size_t i=0;i<roots.size();++i){
        const float centre[3]={roots[i].x,roots[i].y,roots[i].z+1.f},half[3]={.5f,.5f,1.f};
        for(unsigned axis=0;axis<3;++axis)for(const float side:{1.f,-1.f}){
            const unsigned u=(axis+1)%3,v=(axis+2)%3;
            const uint32_t base=uint32_t(scene.vertices.size());
            float normal[3]={};normal[axis]=side;
            // e_u x e_v = e_axis: this corner order is counter-clockwise seen from +axis.
            const float corners[4][2]={{-1,-1},{1,-1},{1,1},{-1,1}};
            for(const auto& c:corners){
                float p[3];p[axis]=centre[axis]+side*half[axis];p[u]=centre[u]+c[0]*half[u];p[v]=centre[v]+c[1]*half[v];
                WorldVertex vertex;vertex.position={p[0],p[1],p[2]};vertex.normal={normal[0],normal[1],normal[2]};
                scene.vertices.push_back(vertex);
            }
            const uint32_t m=uint32_t(i);
            if(side>0){scene.triangles.push_back({base,base+1,base+2,m});scene.triangles.push_back({base,base+2,base+3,m});}
            else{scene.triangles.push_back({base,base+2,base+1,m});scene.triangles.push_back({base,base+3,base+2,m});}
        }
    }
    return scene;
}
}   // namespace nlvk
