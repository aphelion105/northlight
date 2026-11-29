#include "world_dynamic_probes.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace NorthlightGI;
// The relight cache frees its slots on release() (memory trim, map change) and allocates them again on the next
// configure(); in between every solve is the plain solver, with identical results.
int main(){
    BVH bvh;std::string error;assert(bvh.build({},error));
    Lighting light;light.sunDirection={0,0,1};light.sunIrradiance={1,1,1};light.skyRadiance={.2f,.3f,.4f};
    const PreparedLighting prepared=prepareLighting(light);assert(prepared.valid());
    const ProbeGridKey key{0,0,0};const Vec3 position{4,4,4};const unsigned rays=16;const uint32_t seed=probeSeed(key);
    const Probe direct=solveProbePrepared(bvh,position,prepared,rays,seed);
    ProbeRelightCache cache;cache.configure(prepared,rays);assert(cache.stats().bytes>0);
    const Probe first=cache.solve(bvh,key,position,prepared,rays,seed),second=cache.solve(bvh,key,position,prepared,rays,seed);
    assert(cache.stats().hits==1&&cache.stats().misses==1&&first.valid==direct.valid&&second.valid==direct.valid);
    cache.release();assert(cache.stats().bytes==0);
    const Probe released=cache.solve(bvh,key,position,prepared,rays,seed);
    assert(cache.stats().hits==1&&!std::memcmp(released.sh,direct.sh,sizeof direct.sh)); // no stale slot answers after release
    cache.configure(prepared,rays);assert(cache.stats().bytes>0);
    (void)cache.solve(bvh,key,position,prepared,rays,seed);(void)cache.solve(bvh,key,position,prepared,rays,seed);
    assert(cache.stats().hits==2);
    WorldScene s;s.materials.emplace_back();
    s.vertices={{{-64,-64,0},{0,0,1}},{{64,-64,0},{0,0,1}},{{64,64,0},{0,0,1}},{{-64,64,0},{0,0,1}}};
    s.triangles={{0,1,2,0},{0,2,3,0}};BVH floor;assert(floor.build(std::move(s),error));
    cache.reset();cache.configure(prepared,32);const ProbeGridKey buried{0,0,-1};const Vec3 below{0,0,-8};
    assert(!cache.solve(floor,buried,below,prepared,32,91).valid);
    auto changed=light;changed.sunDirection={1,0,.1f};changed.maxBounces=1;changed.rayBias=.01f;
    changed.worldUp={0,1,0};changed.points.push_back({{4,4,4},{3,2,1},1,32});
    auto next=prepareLighting(changed);cache.configure(next,32);auto stats=cache.stats();
    auto reused=cache.solve(floor,buried,below,next,32,91),plain=solveProbePrepared(floor,below,next,32,91);
    assert(!reused.valid&&cache.stats().misses==stats.misses&&cache.stats().invalidHits==stats.invalidHits+1);
    assert(!std::memcmp(reused.sh,plain.sh,sizeof plain.sh)&&!std::memcmp(reused.moments,plain.moments,sizeof plain.moments));
    assert(reused.samples==plain.samples&&reused.backFaceSamples==plain.backFaceSamples);
    // Lattice, reach and geometry changes still require a solve.
    cache.configure(next,64);stats=cache.stats();cache.solve(floor,buried,below,next,64,91);assert(cache.stats().misses==stats.misses+1);
    changed.maxDistance=16;next=prepareLighting(changed);cache.configure(next,64);stats=cache.stats();cache.solve(floor,buried,below,next,64,91);assert(cache.stats().misses==stats.misses+1);
    stats=cache.stats();cache.solve(floor,buried,below,next,64,92);assert(cache.stats().misses==stats.misses+1);
    cache.reset();cache.configure(next,64);stats=cache.stats();assert(cache.solve(bvh,buried,below,next,64,92).valid);assert(cache.stats().misses==stats.misses+1);
    auto lunar=light;lunar.sunIrradiance={};lunar.maxDistance=32.f;
    lunar.additionalDirections.push_back({{0,0,1},{2,.8f,.4f}});
    lunar.moonClouds={{.55f,520,0,0},{0,0,1,0}};
    Vec3 bright,dark;float brightest=0,darkest=1;
    // Find a cloud edge spanning two probes on the same floor.
    for(unsigned tile=0;tile<256&&!(brightest>.95f&&darkest<.15f);++tile){
        lunar.moonClouds.layer[2]=(tile%16)/16.f;lunar.moonClouds.layer[3]=(tile/16)/16.f;
        brightest=0;darkest=1;
        for(float y:{-40.f,0.f,40.f})for(float x:{-40.f,0.f,40.f}){
            const float p[]={x,y,8.f};const float t=lunar.moonClouds.transmission(p);
            if(t>brightest){brightest=t;bright={x,y,8};}
            if(t<darkest){darkest=t;dark={x,y,8};}
        }
    }
    assert(brightest>.95f&&darkest<.15f);
    auto clear=lunar;clear.moonClouds={};
    auto sky=clear;sky.additionalDirections.clear();
    const auto clearPrepared=prepareLighting(clear);
    const auto skyPrepared=prepareLighting(sky);
    const auto cloudyPrepared=prepareLighting(lunar);
    auto drifted=lunar;drifted.moonClouds.layer[2]+=.01f;
    assert(!sameStaticLighting(clear,lunar)&&!sameStaticLighting(lunar,drifted));
    cache.reset();cache.configure(clearPrepared,32);
    const auto check=[&](const Probe& result,const Probe& ambient,const Probe& lit,float t){
        assert(result.valid&&ambient.valid&&lit.valid);
        const Vec3 moon=lit.sh[0]-ambient.sh[0];
        assert(dot(moon,moon)>.001f);
        for(unsigned i=0;i<4;++i){
            const Vec3 diff=result.sh[i]-(ambient.sh[i]+(lit.sh[i]-ambient.sh[i])*t);
            assert(dot(diff,diff)<1e-9f);
        }
        assert(!std::memcmp(result.moments,lit.moments,sizeof result.moments));
    };
    for(const Vec3 p:{bright,dark}){
        ProbeGridKey cloudKey;assert(probeGridKey(p,cloudKey));
        const uint32_t seed=probeSeed(cloudKey);
        const auto lit=cache.solve(floor,cloudKey,p,clearPrepared,32,seed);
        const auto ambient=solveProbePrepared(floor,p,skyPrepared,32,seed);
        const float xyz[]={p.x,p.y,p.z},t=lunar.moonClouds.transmission(xyz);
        cache.configure(cloudyPrepared,32);
        const auto warmed=cache.stats();
        check(cache.solve(floor,cloudKey,p,cloudyPrepared,32,seed),ambient,lit,t);
        assert(cache.stats().hits==warmed.hits+1&&cache.stats().resets==warmed.resets);
        check(solveProbePrepared(floor,p,cloudyPrepared,32,seed),ambient,lit,t);
        StaticPathRecord record;
        check(solveProbeMoving(floor,p,cloudyPrepared,32,seed,bvh,record,1),ambient,lit,t);
        check(solveProbeMoving(floor,p,cloudyPrepared,32,seed,bvh,record,1),ambient,lit,t);
        cache.reset();cache.configure(cloudyPrepared,32);
        check(cache.solve(floor,cloudKey,p,cloudyPrepared,32,seed),ambient,lit,t);
        cache.configure(clearPrepared,32);
    }
    std::printf("PASS lunar probe transmission: bright=%.4f shaded=%.4f; sky and visibility retained\n",brightest,darkest);
    auto solar=sky;solar.sunDirection={0,0,1};solar.sunIrradiance={2,.8f,.4f};
    const auto sunClear=prepareLighting(solar);
    solar.moonClouds=lunar.moonClouds;
    std::copy_n(solar.moonClouds.moon,3,solar.moonClouds.sun);
    std::fill_n(solar.moonClouds.moon,4,0.f);
    const auto sunCovered=prepareLighting(solar);
    cache.reset();cache.configure(sunClear,32);
    for(const Vec3 p:{bright,dark}){
        ProbeGridKey key;assert(probeGridKey(p,key));
        const uint32_t seed=probeSeed(key);
        const auto lit=cache.solve(floor,key,p,sunClear,32,seed);
        const auto ambient=solveProbePrepared(floor,p,skyPrepared,32,seed);
        const float xyz[]={p.x,p.y,p.z},t=solar.moonClouds.transmission(xyz,0);
        cache.configure(sunCovered,32);
        const auto warmed=cache.stats();
        check(cache.solve(floor,key,p,sunCovered,32,seed),ambient,lit,t);
        assert(cache.stats().hits==warmed.hits+1&&cache.stats().resets==warmed.resets);
        check(solveProbePrepared(floor,p,sunCovered,32,seed),ambient,lit,t);
        cache.configure(sunClear,32);
    }
    std::puts("PASS solar probe transmission: cloud-dependent bounce and unchanged sky");
    std::puts("PASS relight cache: release frees the slots, plain solves meanwhile, configure allocates again");
}
