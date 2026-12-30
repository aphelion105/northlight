#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
// Pause exactly after tracing and before publishing the response.
#include "world_gi.h"
#include <thread>
#include <cassert>
#include <cstdio>
#include <atomic>
using namespace NorthlightGI;
static std::atomic<int> stage{2};
namespace NorthlightGI {
static Probe gatedSolve(const BVH& b,Vec3 p,const PreparedLighting& l,unsigned rays,uint32_t seed,ProbeResponse& out,AngularSkyResponse* angular
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
    ,const ProbeFirstHits* =nullptr
#endif
    ){
    Probe answer=solveProbeResponse(b,p,l,rays,seed,out,angular);
    if(stage==0){
        stage=1;
        while(stage==1)std::this_thread::yield();
    }
    return answer;
}
}
#define solveProbeResponse gatedSolve
#include "world_probe_cache.h"
#undef solveProbeResponse
#include "gi_solve_pool.h"
static void checkConcurrentMiss(){
    BVH bvh;std::string error;assert(bvh.build({},error));
    ProbeRelightCache cache;const ProbeGridKey key{1,1,1};const Vec3 p{8,8,8};
    for(unsigned variant=0;variant<4;++variant){
        Lighting a;a.skyRadiance={.2f,.4f,.3f};a.sunDirection={0,0,1};
        Lighting b=a;b.sunDirection={.7f,.4f,.1f};
        if(variant==3){
            auto aurora=std::make_shared<NorthlightAuroraSource::Snapshot>();
            aurora->complete=true;aurora->revision=1;aurora->selection=3;
            a.aurora=aurora;
        }
        auto before=prepareLighting(a),after=prepareLighting(b);
        assert(before.valid()&&after.valid());
        cache.release();cache.configure(before,32);assert(cache.stats().bytes);
        stage=0;
        std::thread worker([&]{auto old=cache.solve(bvh,key,p,before,32,1);assert(old.samples==32);});
        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(stage!=1){assert(std::chrono::steady_clock::now()<limit);std::this_thread::yield();}
        if(variant==1)cache.reset();
        if(variant==2)cache.release();
        if(variant!=2)cache.configure(after,16);
        const auto stats=cache.stats();
        stage=2;worker.join();
        if(variant==2){assert(!cache.stats().bytes);cache.configure(after,16);}
        const auto value=cache.solve(bvh,key,p,after,16,1);
        const auto end=cache.stats();
        std::printf("variant=%u requested=16 samples=%u hits=%llu misses=%llu\n",variant,value.samples,
                    (unsigned long long)(end.hits-stats.hits),(unsigned long long)(end.misses-stats.misses));
        assert(value.samples==16&&end.misses==stats.misses+1&&end.hits==stats.hits);
    }
}

static void checkStaticPass(){
    using namespace NorthlightGI;
    const auto previous=probeLayout();
    assert(configureProbeLayout(probeLayoutFor(20)));
    {
        BVH bvh;std::string error;assert(bvh.build({},error));
        struct State {ProbeRelightCache relight;ProbeVisibilityCache visibility;ProbeCache probes;};
        State reference,candidate;
        SolvePool pool(3,[]{});
        Lighting l;l.sunDirection={0,0,1};l.skyRadiance={.1f,.2f,.3f};
        const Vec3 camera{1,1,1};const auto order=probeSolveOrder(camera);
        assert(order.size()==5600);
        for(unsigned pass=0;pass<5;++pass){
            if(pass!=3){
                reference.probes.clear();candidate.probes.clear();
                l.skyRadiance.x+=.125f;
            }
            const auto light=prepareLighting(l);const unsigned limit=pass==2?80u:5600u;
            auto run=[&](State& state,auto solve,SolvePool* workers){
                state.relight.configure(light,16);
                std::vector<unsigned> visits;
                const auto done=solveProbePass(workers,state.probes,probeWindowOrigin(camera),order,solve,
                    [&](unsigned i){assert(i==visits.size());return i<limit;},[](Vec3){assert(false);},
                    [&](bool cached,bool valid){visits.push_back(unsigned(cached)*2+valid);});
                assert(done==(limit==5600)&&visits.size()==limit);
                return visits;
            };
            const auto scalar=[&](ProbeGridKey key,Vec3 p){
                auto v=reference.relight.solve(bvh,key,p,light,16,probeSeed(key));
                if(v.valid)v.localVisibility=reference.visibility.get(bvh,key,p);
                return v;
            };
            const StaticProbeSolve<ProbeRelightCache> group{candidate.relight,candidate.visibility,bvh,light,16};
            const auto expected=run(reference,scalar,nullptr);
            assert(run(candidate,group,pass==4?nullptr:&pool)==expected);
            const auto x=reference.relight.stats(),y=candidate.relight.stats();
            assert(x.hits==y.hits&&x.misses==y.misses&&x.invalidHits==y.invalidHits&&x.resets==y.resets);
            assert(y.misses==5600&&(!pass||y.hits>=5600));
            const auto u=reference.visibility.stats(),v=candidate.visibility.stats();
            assert(u.built==v.built&&u.reused==v.reused&&u.failed==v.failed);
            const auto a=reference.probes.atlas(),b=candidate.probes.atlas();
            for(size_t i=0;i<a.size();++i){
                assert(a[i].occupied==b[i].occupied&&a[i].key==b[i].key);
                if(!a[i].occupied)continue;
                const auto& p=a[i].probe;const auto& q=b[i].probe;
                assert(!std::memcmp(&p.position,&q.position,sizeof(Vec3))&&!std::memcmp(p.sh,q.sh,sizeof p.sh));
                assert(!std::memcmp(p.moments,q.moments,sizeof p.moments)&&p.valid==q.valid&&p.samples==q.samples);
                assert(p.backFaceSamples==q.backFaceSamples&&!std::memcmp(&p.maxDistance,&q.maxDistance,sizeof(float)));
                assert(bool(p.localVisibility)==bool(q.localVisibility));
                if(p.localVisibility)for(unsigned j=0;j<ProbeLocalVisibility::Count;++j)
                    assert(p.localVisibility->texel(j)==q.localVisibility->texel(j));
            }
        }
    }
    assert(configureProbeLayout(previous));
}
static void checkRelightGroup(){
    using namespace NorthlightGI;
    BVH bvh;std::string error;assert(bvh.build({},error));
    Lighting l;l.sunDirection={0,0,1};l.skyRadiance={.1f,.2f,.3f};
    const auto light=prepareLighting(l);
    ProbeRelightCache relight;relight.configure(light,16);
    ProbeVisibilityCache vis;
    StaticProbeSolve<ProbeRelightCache> solver{relight,vis,bvh,light,16};
    unsigned slots[8];ProbeGridKey keys[8];Vec3 points[8];std::array<Probe,8> result;
    for(unsigned i=0;i<8;++i){
        slots[i]=7-i;keys[i]={int(i),0,0};points[i]={float(i*8),0,0};
        if(i!=7)solver(keys[i],points[i]);
    }
    const auto before=relight.stats();const auto seen=vis.stats();
    assert(!solver.cached(8,slots,keys,points,result));
    assert(relight.stats().hits==before.hits&&relight.stats().misses==before.misses&&vis.stats().reused==seen.reused);
    solver(keys[7],points[7]);
    assert(solver.cached(8,slots,keys,points,result));
    assert(relight.stats().hits==before.hits+8);
    for(unsigned i=0;i<8;++i){
        const auto expected=solver(keys[i],points[i]);const auto& got=result[slots[i]];
        assert(!std::memcmp(&got.position,&expected.position,sizeof(Vec3))&&!std::memcmp(got.sh,expected.sh,sizeof got.sh));
        assert(!std::memcmp(got.moments,expected.moments,sizeof got.moments)&&got.localVisibility==expected.localVisibility);
    }
    // A wrapping key cannot alias an earlier response. The whole group falls back.
    keys[3].x+=int(probeLayout().atlas);points[3].x=float(keys[3].x*8);
    solver(keys[3],points[3]);keys[3].x=3;points[3].x=24;
    assert(!solver.cached(8,slots,keys,points,result));
    relight.release();
    assert(!solver.cached(8,slots,keys,points,result));
}
#endif
#include "world_dynamic_probes.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace NorthlightGI;
// The relight cache frees its slots on release() (memory trim, map change) and allocates them again on the next
// configure(); in between every solve is the plain solver, with identical results.
int main(){
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    checkConcurrentMiss();checkRelightGroup();checkStaticPass();
#endif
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
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
    const float reach=next.values().maxDistance;
    assert(cache.reusable(buried,below,32,91,reach)&&!cache.reusable(buried,below,64,91,reach)&&!cache.reusable(buried,below,32,91,reach+1));
    assert(!cache.reusable(buried,below,32,92,reach)&&!cache.reusable(buried,{0,0,-7},32,91,reach)&&!cache.reusable({0,0,1},below,32,91,reach));
#endif
    auto reused=cache.solve(floor,buried,below,next,32,91),plain=solveProbePrepared(floor,below,next,32,91);
    assert(!reused.valid&&cache.stats().misses==stats.misses&&cache.stats().invalidHits==stats.invalidHits+1);
    assert(!std::memcmp(reused.sh,plain.sh,sizeof plain.sh)&&!std::memcmp(reused.moments,plain.moments,sizeof plain.moments));
    assert(reused.samples==plain.samples&&reused.backFaceSamples==plain.backFaceSamples);
    // Lattice, reach and geometry changes still require a solve.
    cache.configure(next,64);stats=cache.stats();cache.solve(floor,buried,below,next,64,91);assert(cache.stats().misses==stats.misses+1);
#ifdef NORTHLIGHT_PROBE_FIRST_HITS
    // A valid probe is reusable only until the light layout changes.
    const ProbeGridKey open{0,0,1};const Vec3 above{0,0,8};
    assert(!cache.reusable(open,above,64,91,reach)&&cache.solve(floor,open,above,next,64,91).valid&&cache.reusable(open,above,64,91,reach));
    auto turned=changed;turned.sunDirection={0,1,.1f};cache.configure(prepareLighting(turned),64);
    assert(!cache.reusable(open,above,64,91,reach)&&cache.reusable(buried,below,64,91,reach));
    cache.configure(next,64);
#endif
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
