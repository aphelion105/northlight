#if defined(_M_X64)||defined(__x86_64__)
#include "windows_worker_policy.h"
#endif
#include "world_gi.h"
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
#include "world_probe_cache.h"
#include "gi_solve_pool.h"
#include "probe_first_hit_count_hook.h"
#endif
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace NorthlightGI;
static void bits(float x){uint32_t u;std::memcpy(&u,&x,4);std::printf("%08x",u);}
static void vector(Vec3 v){bits(v.x);bits(v.y);bits(v.z);}
static void emit(const Probe& p){
    vector(p.position);bits(p.maxDistance);
    for(const auto& sh:p.sh)vector(sh);
    for(const auto& m:p.moments){bits(m.mean);bits(m.meanSquare);}
    std::printf("/%u/%u/%u\n",p.samples,p.backFaceSamples,unsigned(p.valid));
}
static BVH floor(bool cutout,bool fast){
    WorldScene s;s.materials.emplace_back();auto& m=s.materials[0];
    m.albedo={.4f,.7f,.9f};
    if(cutout){m.width=m.height=2;m.rgba={255,64,32,0,32,128,255,255,64,255,32,255,32,64,255,0};}
    s.vertices={{{-32,-32,0},{0,0,1},0,0},{{32,-32,0},{0,0,1},3,0},
                {{32,32,0},{0,0,1},3,3},{{-32,32,0},{0,0,1},0,3}};
    s.triangles={{0,1,2,0},{0,2,3,0}};BVH b;std::string error;assert(b.build(std::move(s),error,fast));return b;
}
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
using Bits=std::vector<uint32_t>;
static void add(Bits& out,float value){uint32_t u;std::memcpy(&u,&value,4);out.push_back(u);}
static void add(Bits& out,Vec3 v){add(out,v.x);add(out,v.y);add(out,v.z);}
static void add(Bits& out,const Probe& p){
    add(out,p.position);add(out,p.maxDistance);
    for(const auto& sh:p.sh)add(out,sh);
    for(const auto& m:p.moments){add(out,m.mean);add(out,m.meanSquare);}
    out.insert(out.end(),{p.samples,p.backFaceSamples,uint32_t(p.valid)});
}
static void resetSearches(){northlightFirstSearches.clear();northlightPathSearches=0;}
struct Solved{Bits bits;size_t first;unsigned path;};
static Solved solveWith(const BVH& b,Vec3 p,const PreparedLighting& l,unsigned rays,uint32_t seed,bool response,const ProbeFirstHits* supplied){
    resetSearches();Bits bits;
    if(response){
        ProbeResponse r;AngularSkyResponse a{};add(bits,solveProbeResponse(b,p,l,rays,seed,r,&a,supplied));add(bits,r.fixed);
        for(const auto& source:r.sources)for(const auto& sh:source)add(bits,sh);
        for(const auto& sector:a.sectors)for(const auto& sh:sector)add(bits,sh);
    }else add(bits,solveProbePrepared(b,p,l,rays,seed,nullptr,supplied));
    return {bits,northlightFirstSearches.size(),northlightPathSearches};
}
// The CPU's own first hits, standing in for a complete precomputed result.
static ProbeFirstHits record(const BVH& b,Vec3 p,const PreparedLighting& l,unsigned rays,uint32_t seed){
    solveWith(b,p,l,rays,seed,false,nullptr);
    ProbeFirstHits f;f.position=p;f.seed=seed;f.rays=rays;f.maxDistance=l.values().maxDistance;
    for(size_t i=0;i<northlightFirstSearches.size();++i){f.hits[i]=northlightFirstSearches[i];f.ready|=uint64_t(1)<<i;}
    return f;
}
static void compareSupplied(const BVH& b,Vec3 p,const PreparedLighting& l,unsigned rays,uint32_t seed){
    const auto full=record(b,p,l,rays,seed);
    for(bool response:{false,true}){
        const auto cpu=solveWith(b,p,l,rays,seed,response,nullptr);
        const size_t searched=rays<=64?rays:0;assert(cpu.first==searched);
        const auto check=[&](const ProbeFirstHits& f,size_t first){
            const auto got=solveWith(b,p,l,rays,seed,response,&f);
            assert(got.bits==cpu.bits&&got.first==first&&got.path==cpu.path);
        };
        check(full,0);
        auto partial=full;partial.ready&=0x5555555555555555ull;
        size_t kept=0;for(unsigned i=0;i<64;++i)kept+=partial.ready>>i&1;
        check(partial,searched-kept);
        auto rejected=full;rejected.ready=0;check(rejected,searched);
        auto other=full;other.seed^=1;check(other,searched);
        other=full;other.position.x+=.5f;check(other,searched);
        other=full;++other.rays;check(other,searched);
        other=full;other.maxDistance*=.5f;check(other,searched);
    }
}
static Lighting suppliedLight(float reach,float sun){
    Lighting light;light.maxDistance=reach;light.sunIrradiance={sun,sun,sun};
    light.points.push_back({{2,2,1},{3,2,1},1,32});return light;
}
static void testSuppliedMatrix(){
    for(bool fast:{false,true})for(bool cutout:{false,true}){
        const auto b=floor(cutout,fast);
        for(float reach:{2.f,64.f})for(unsigned rays:{6u,32u,64u,65u})
        for(Vec3 p:{Vec3{0,0,-1},Vec3{0,0,.001f},Vec3{0,0,1},Vec3{32,32,4},Vec3{100,0,4}})
            compareSupplied(b,p,prepareLighting(suppliedLight(reach,1)),rays,71);
    }
}
static void testSuppliedTies(){
    WorldScene s;WorldMaterial green,red;green.albedo={0,1,0};red.albedo={1,0,0};s.materials={green,red};
    const auto quad=[&](uint32_t material){
        const uint32_t n=uint32_t(s.vertices.size());
        for(Vec3 v:{Vec3{-2,-2,2},Vec3{2,-2,2},Vec3{2,2,2},Vec3{-2,2,2}})s.vertices.push_back({v,{0,0,-1},0,0});
        s.triangles.push_back({n,n+1,n+2,material});s.triangles.push_back({n,n+2,n+3,material});
    };
    quad(0);
    uint32_t state=7;const auto random=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return float(state>>8)/16777216.f*2-1;};
    for(unsigned i=0;i<3000;++i){
        const float x=random()*40,y=random()*40,z=random()*40+50;const Vec3 c(x,y,z);
        const uint32_t n=uint32_t(s.vertices.size());
        for(unsigned k=0;k<3;++k){const float dx=random(),dy=random(),dz=random();s.vertices.push_back({c+Vec3(dx,dy,dz),{0,0,1},.5f,.5f});}
        s.triangles.push_back({n,n+1,n+2,i%2});
    }
    quad(1);
    const uint32_t firstDuplicate=uint32_t(s.triangles.size())-2;
    const auto l=prepareLighting(suppliedLight(64,1));
    for(bool fast:{false,true}){
        BVH b;std::string error;WorldScene copy=s;assert(b.build(std::move(copy),error,fast));
        const Vec3 p{.3f,.2f,0};compareSupplied(b,p,l,64,71);
        const auto f=record(b,p,l,64,71);unsigned tied=0;
        for(const auto& h:f.hits)if(h.hit&&(h.triangle<2||h.triangle>=firstDuplicate)){
            ++tied;const bool low=h.triangle<2;assert(low?h.albedo.y>.99f:h.albedo.x>.99f);
            if(fast)assert(low);
        }
        assert(tied);
    }
}
static void testSuppliedBoundary(){
    const auto l=prepareLighting(suppliedLight(64,1));
    for(bool fast:{false,true}){
        const auto b=floor(false,fast);const Vec3 p{0,0,1};
        const auto full=record(b,p,l,32,71);
        unsigned ray=0;while(ray<32&&!full.hits[ray].hit)++ray;assert(ray<32);
        for(float distance:{std::nextafterf(.02f,0.f),.02f,std::nextafterf(.02f,1.f)}){
            auto f=full;f.hits[ray].distance=distance;const bool valid=distance>=.02f;
            assert(solveProbePrepared(b,p,l,32,71,nullptr,&f).valid==valid);
            ProbeResponse r;assert(solveProbeResponse(b,p,l,32,71,r,nullptr,&f).valid==valid);
        }
    }
}
static void testSuppliedCache(){
    const auto before=prepareLighting(suppliedLight(64,1)),after=prepareLighting(suppliedLight(64,3));
    const auto b=floor(false,true);const ProbeGridKey key{0,0,0};const uint32_t seed=probeSeed(key);
    for(Vec3 p:{Vec3{0,0,1},Vec3{0,0,-1}}){
        const auto f=record(b,p,before,32,seed);
        ProbeRelightCache reference,candidate;Bits expected,actual;
        reference.configure(before,32);candidate.configure(before,32);
        add(expected,reference.solve(b,key,p,before,32,seed));resetSearches();
        add(actual,candidate.solve(b,key,p,before,32,seed,&f));assert(northlightFirstSearches.empty());
        reference.configure(after,32);candidate.configure(after,32);
        add(expected,reference.solve(b,key,p,after,32,seed));resetSearches();
        add(actual,candidate.solve(b,key,p,after,32,seed));
        assert(northlightFirstSearches.empty()&&!northlightPathSearches&&candidate.stats().hits==1);
        assert(actual==expected);
        ProbeFirstHitBatch batch{3,7,{f}};
        const auto searches=[&](uint64_t request,uint64_t geometry){
            ProbeRelightCache relight;relight.configure(before,32);ProbeVisibilityCache visibility;
            StaticProbeSolve<ProbeRelightCache> solver{relight,visibility,b,before,32};
            solver.firstHits=&batch;solver.request=request;solver.geometry=geometry;
            resetSearches();solver(key,p);return northlightFirstSearches.size();
        };
        assert(searches(3,7)==0);assert(searches(4,7)==32);assert(searches(3,8)==32);
    }
}
#endif
int main(){
    unsigned invalid=0,valid=0;
    for(bool fast:{false,true})for(bool cutout:{false,true}){
        auto b=floor(cutout,fast);auto moving=floor(!cutout,fast);
        for(unsigned bounces:{0u,1u,3u})for(unsigned rays:{6u,16u,32u,64u,65u,256u})for(uint32_t seed:{1u,71u})
        for(Vec3 p:{Vec3{0,0,-1},Vec3{0,0,.001f},Vec3{0,0,1},Vec3{32,32,4},Vec3{100,0,4}}){
            Lighting light;light.maxDistance=64;light.maxBounces=bounces;
            light.points.push_back({{2,2,8},{3,2,1},1,32});
            light.additionalDirections.push_back({normalized({-.2f,.3f,.8f}),{.2f,.3f,.1f}});
            const auto l=prepareLighting(light);assert(l.valid());
            auto direct=solveProbePrepared(b,p,l,rays,seed);emit(direct);valid+=direct.valid;invalid+=!direct.valid;
            ProbeResponse response;auto responseProbe=solveProbeResponse(b,p,l,rays,seed,response);emit(responseProbe);emit(response.fixed);
            for(const auto& source:response.sources)for(const auto& sh:source)vector(sh);
            emit(relightProbe(response,l));emit(solveProbePrepared(b,p,l,rays,seed,&moving));
        }
    }
    assert(valid&&invalid);std::printf("PREFLIGHT_CASES valid=%u invalid=%u\n",valid,invalid);
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
    testSuppliedMatrix();testSuppliedTies();testSuppliedBoundary();testSuppliedCache();
    std::puts("FIRST_HIT_CASES");
#endif
}
