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
static std::atomic<uint64_t> cpuResponseCalls{0};
namespace NorthlightGI {
static Probe gatedSolve(const BVH& b,Vec3 p,const PreparedLighting& l,unsigned rays,uint32_t seed,ProbeResponse& out,AngularSkyResponse* angular){
    ++cpuResponseCalls;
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

static void checkCompletedProbeBatchAndPool(){
    using namespace NorthlightGI;
    WorldScene s;s.materials.emplace_back();
    s.vertices={{{-64,-64,0},{0,0,1}},{{64,-64,0},{0,0,1}},{{64,64,0},{0,0,1}},{{-64,64,0},{0,0,1}}};
    s.triangles={{0,1,2,0},{0,2,3,0}};
    BVH floor;std::string error;assert(floor.build(std::move(s),error));

    Lighting l;l.sunDirection={0,0,1};l.sunIrradiance={1.5f,1.2f,.9f};l.skyRadiance={.2f,.3f,.4f};l.maxDistance=32.f;
    const auto light=prepareLighting(l);assert(light.valid());
    const unsigned rays=16;
    const Vec3 origin{0,0,8};
    // Build a custom order covering 24 probes including a repeated key and a wrapping atlas collision.
    const auto fullOrder=probeSolveOrder(origin);
    std::vector<unsigned> order;
    for(unsigned i=0;i<20;++i)order.push_back(fullOrder[i]);
    order.push_back(fullOrder[0]); // repeated key in a later group
    order.push_back(fullOrder[2]); // repeated key in the same group as [20]

#ifdef NORTHLIGHT_PROBE_MEASURE
    // A hit skipped during collection is displaced by a different world key
    // in the same cache slot. Only a real trace inside the accepted range counts.
    {
        ProbeRelightCache relight;ProbeVisibilityCache vis;
        relight.configure(light,rays);
        StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,light,rays};
        const auto p=probeWindowPosition(origin,order[0]);
        ProbeGridKey k;assert(probeGridKey(p,k));
        auto alias=k;alias.x+=int(probeLayout().atlas);
        auto other=p;other.x+=8.f*probeLayout().atlas;
        solver(k,p);
        assert(!relight.isMiss(k,p,rays,probeSeed(k),l.maxDistance));
        ProbeSolveTotals totals;
        totals.detailed=true;
        totals.batch.hitCursor.resize(probeLayout().atlasSize());
        totals.batch.hitCursor[probeAtlasIndex(k)]=2;
        totals.batch.end=2;
        solver.solveMeasure=&totals;
        solver(k,p);
        assert(!totals.traced()&&!totals.batch.lostHits);
        // Evict from outside the measured window, whose own atlas slots are unique.
        const auto evict=[&]{relight.solve(floor,alias,other,light,rays,probeSeed(alias));};
        evict();
        solver(k,p);
        assert(totals.traced()==1&&totals.batch.lostHits==1);
        totals.batch.end=1;
        evict();
        solver(k,p);
        assert(totals.traced()==2&&totals.batch.lostHits==1);
    }
#endif
    // Reference CPU run (serial, plain solver).
    ProbeRelightCache refRelight;ProbeVisibilityCache refVis;ProbeCache refProbes;
    refRelight.configure(light,rays);
    std::vector<unsigned> refVisits;
    const auto refSolve=[&](ProbeGridKey key,Vec3 p){
        auto v=refRelight.solve(floor,key,p,light,rays,probeSeed(key));
        if(v.valid)v.localVisibility=refVis.get(floor,key,p);
        return v;
    };
    assert(solveProbePass(nullptr,refProbes,origin,order,refSolve,[](unsigned){return true;},
                          [](Vec3){assert(false);},[&](bool cached,bool valid){refVisits.push_back(unsigned(cached)*2+valid);}));
    const auto refAtlas=refProbes.atlas();

    // Test both pool size 1 (serial / nullptr) and pool size 4 (caller + 3 helpers).
    SolvePool pool4(3,[]{});
    for(int poolSize:{1,4}){
        SolvePool* pool=poolSize==4?&pool4:nullptr;
        // 1. Full GPU batch: zero CPU transport calls, exact match to CPU reference.
        {
            ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
            relight.configure(light,rays);
            const auto epochs=relight.epochs();assert(epochs.valid());
            std::vector<CompletedProbe> ready;
            for(unsigned idx:order){
                const Vec3 p=probeWindowPosition(origin,idx);
                ProbeGridKey k;assert(probeGridKey(p,k));
                CompletedProbe cp{};
                cp.key=k;cp.position=p;cp.seed=probeSeed(k);cp.rays=rays;cp.reach=light.values().maxDistance;cp.epochs=epochs;
                solveProbeResponse(floor,p,light,rays,cp.seed,cp.response,nullptr);
                ready.push_back(cp);
            }
            const CompletedProbeBatch batch(std::move(ready),101,500000);
            StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,light,rays};
            solver.completed=&batch;
            cpuResponseCalls=0;
            std::vector<unsigned> visits;
            assert(solveProbePass(pool,probes,origin,order,solver,[](unsigned){return true;},
                                  [](Vec3){assert(false);},[&](bool cached,bool valid){visits.push_back(unsigned(cached)*2+valid);}));
            assert(cpuResponseCalls==0);
            assert(visits==refVisits);
            const auto gotAtlas=probes.atlas();
            for(size_t i=0;i<refAtlas.size();++i){
                assert(gotAtlas[i].occupied==refAtlas[i].occupied&&gotAtlas[i].key==refAtlas[i].key);
                if(!refAtlas[i].occupied)continue;
                const auto& a=refAtlas[i].probe;const auto& b=gotAtlas[i].probe;
                assert(!std::memcmp(&a.position,&b.position,sizeof(Vec3)));
                for(unsigned j=0;j<4;++j){const Vec3 d=a.sh[j]-b.sh[j];assert(dot(d,d)<1e-9f);}
                assert(!std::memcmp(a.moments,b.moments,sizeof a.moments)&&a.valid==b.valid&&a.samples==b.samples);
            }
            // Colour-only relight pass reuses admitted entries without new dispatch or CPU tracing.
            probes.clear();
            auto tinted=l;tinted.sunIrradiance={.5f,.8f,1.4f};tinted.skyRadiance={0,0,0};
            const auto tintedLight=prepareLighting(tinted);
            relight.configure(tintedLight,rays);
            StaticProbeSolve<ProbeRelightCache> relightSolver{relight,vis,floor,tintedLight,rays};
            const auto before=relight.stats();
            cpuResponseCalls=0;
            assert(solveProbePass(pool,probes,origin,order,relightSolver,[](unsigned){return true;},
                                  [](Vec3){assert(false);},[](bool,bool){}));
            assert(cpuResponseCalls==0&&relight.stats().misses==before.misses&&relight.stats().hits>=20);
        }
        // 2. Partial GPU batch: first half covered by GPU, second half solved on CPU.
        {
            ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
            relight.configure(light,rays);
            const auto epochs=relight.epochs();
            std::vector<CompletedProbe> partial;
            for(unsigned i=0;i<10;++i){
                const Vec3 p=probeWindowPosition(origin,order[i]);
                ProbeGridKey k;assert(probeGridKey(p,k));
                CompletedProbe cp{};
                cp.key=k;cp.position=p;cp.seed=probeSeed(k);cp.rays=rays;cp.reach=light.values().maxDistance;cp.epochs=epochs;
                solveProbeResponse(floor,p,light,rays,cp.seed,cp.response,nullptr);
                partial.push_back(cp);
            }
            const CompletedProbeBatch batch(std::move(partial),102,250000);
            StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,light,rays};
            solver.completed=&batch;
            cpuResponseCalls=0;
            assert(solveProbePass(pool,probes,origin,order,solver,[](unsigned){return true;},
                                  [](Vec3){assert(false);},[](bool,bool){}));
            assert(cpuResponseCalls==10);
            const auto gotAtlas=probes.atlas();
            for(size_t i=0;i<refAtlas.size();++i){
                assert(gotAtlas[i].occupied==refAtlas[i].occupied&&gotAtlas[i].key==refAtlas[i].key);
                if(!refAtlas[i].occupied)continue;
                const auto& a=refAtlas[i].probe;const auto& b=gotAtlas[i].probe;
                for(unsigned j=0;j<4;++j){const Vec3 d=a.sh[j]-b.sh[j];assert(dot(d,d)<1e-9f);}
                assert(!std::memcmp(a.moments,b.moments,sizeof a.moments)&&a.valid==b.valid&&a.samples==b.samples);
            }
        }
        // 3. Trim during flight: release() before pass rejects GPU batch and falls back to CPU.
        {
            ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
            relight.configure(light,rays);
            const auto epochs=relight.epochs();
            std::vector<CompletedProbe> ready;
            for(unsigned i=0;i<8;++i){
                const Vec3 p=probeWindowPosition(origin,order[i]);
                ProbeGridKey k;assert(probeGridKey(p,k));
                CompletedProbe cp{};
                cp.key=k;cp.position=p;cp.seed=probeSeed(k);cp.rays=rays;cp.reach=light.values().maxDistance;cp.epochs=epochs;
                solveProbeResponse(floor,p,light,rays,cp.seed,cp.response,nullptr);
                ready.push_back(cp);
            }
            const CompletedProbeBatch batch(std::move(ready),103,100000);
            relight.release(); // trim during flight
            StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,light,rays};
            solver.completed=&batch;
            std::vector<unsigned> smallOrder(order.begin(),order.begin()+8);
            assert(solveProbePass(pool,probes,origin,smallOrder,solver,[](unsigned){return true;},
                                  [](Vec3){assert(false);},[](bool,bool){}));
            assert(relight.stats().bytes==0);
            const auto gotAtlas=probes.atlas();
            for(unsigned i=0;i<8;++i){
                const Vec3 p=probeWindowPosition(origin,smallOrder[i]);
                ProbeGridKey k;assert(probeGridKey(p,k));
                Probe got;assert(probes.get(k,got));
                Probe expected;assert(refProbes.get(k,expected));
                assert(!std::memcmp(got.sh,expected.sh,sizeof got.sh));
            }
        }
    }
    std::puts("PASS completed probe solves: serial and 4-thread pool, partial fallback and trim during flight");
}

static void checkAuroraBatchCollision(){
    using namespace NorthlightGI;
    const auto savedLayout=probeLayout();
    assert(configureProbeLayout(probeLayoutFor(24)));
    struct RestoreLayout { ProbeLayout l; ~RestoreLayout(){configureProbeLayout(l);} } restore{savedLayout};
    WorldScene s;s.materials.emplace_back();
    s.vertices={{{-64,-64,0},{0,0,1}},{{64,-64,0},{0,0,1}},{{64,64,0},{0,0,1}},{{-64,64,0},{0,0,1}}};
    s.triangles={{0,1,2,0},{0,2,3,0}};
    BVH floor;std::string error;assert(floor.build(std::move(s),error));

    Lighting l;l.sunDirection={0,0,1};l.sunIrradiance={1.2f,1.0f,.8f};l.skyRadiance={.2f,.3f,.4f};l.maxDistance=32.f;
    auto aurora=std::make_shared<NorthlightAuroraSource::Snapshot>();
    aurora->complete=true;aurora->revision=1;aurora->selection=2;
    for(unsigned i=0;i<NorthlightAuroraSource::SectorCount;++i){
        aurora->radiance[i][0]=.15f;aurora->radiance[i][1]=.45f;aurora->radiance[i][2]=.25f;
    }
    l.aurora=aurora;
    const auto light=prepareLighting(l);assert(light.valid());
    const unsigned rays=16;
    const Vec3 origin{0,0,8};
    const auto fullOrder=probeSolveOrder(origin);

    // Find two distinct keys in fullOrder that collide in the aurora-sized ProbeRelightCache.
    ProbeRelightCache probeSlots;
    probeSlots.configure(light,rays);
    const Vec3 pMiss=probeWindowPosition(origin,fullOrder[0]);
    ProbeGridKey kMiss;assert(probeGridKey(pMiss,kMiss));
    unsigned hitIdx=0;
    ProbeGridKey kHit{};Vec3 pHit{};
    for(unsigned i=1;i<fullOrder.size();++i){
        const Vec3 p=probeWindowPosition(origin,fullOrder[i]);
        ProbeGridKey k;if(!probeGridKey(p,k)||k==kMiss)continue;
        probeSlots.solve(floor,k,p,light,rays,probeSeed(k));
        assert(!probeSlots.isMiss(k,p,rays,probeSeed(k),l.maxDistance));
        probeSlots.solve(floor,kMiss,pMiss,light,rays,probeSeed(kMiss));
        if(probeSlots.isMiss(k,p,rays,probeSeed(k),l.maxDistance)){
            hitIdx=fullOrder[i];kHit=k;pHit=p;break;
        }
    }
    assert(hitIdx!=0);

    // Order: kMiss at cursor 0 (admitted from GPU batch), kHit at cursor 1 (already cached hit).
    std::vector<unsigned> order={fullOrder[0],hitIdx};
    // CPU reference output.
    const Probe refMiss=solveProbePrepared(floor,pMiss,light,rays,probeSeed(kMiss));
    const Probe refHit=solveProbePrepared(floor,pHit,light,rays,probeSeed(kHit));

    // With Step 3 hit preservation, capturing kHit before kMiss admission avoids the extra CPU trace.
    {
        ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
        relight.configure(light,rays);
        // Pre-populate kHit as a valid relight cache hit.
        relight.solve(floor,kHit,pHit,light,rays,probeSeed(kHit));
        assert(!relight.isMiss(kHit,pHit,rays,probeSeed(kHit),l.maxDistance));
        assert(relight.isMiss(kMiss,pMiss,rays,probeSeed(kMiss),l.maxDistance));
        assert(relight.slotFor(kMiss)==relight.slotFor(kHit));
        assert(relight.stats().bytes<=ProbeRelightCache::BudgetBytes);

        const auto epochs=relight.epochs();assert(epochs.valid()&&epochs.angular);
        CompletedProbe cp{};
        cp.key=kMiss;cp.position=pMiss;cp.seed=probeSeed(kMiss);cp.rays=rays;cp.reach=l.maxDistance;cp.epochs=epochs;
        cp.angular.emplace();
        solveProbeResponse(floor,pMiss,light,rays,cp.seed,cp.response,&*cp.angular);

        // Capture threatened kHit before admitting kMiss.
        PreservedProbeHit preserved{};
        preserved.cursor=1;preserved.key=kHit;preserved.position=pHit;preserved.seed=probeSeed(kHit);
        preserved.rays=rays;preserved.reach=l.maxDistance;preserved.epochs=epochs;
        assert(relight.capturePreserved(kHit,pHit,light,rays,preserved.seed,epochs,preserved.probe,preserved.invalidGeometry));
        assert(!preserved.invalidGeometry);

        const CompletedProbeBatch batch({cp},201,100000,{preserved});
        assert(batch.preservedCount()==1&&batch.preservedBytes()>0&&batch.preservedBytes()<=CompletedProbeBatch::MaxPreservedBytes);

        StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,light,rays};
        solver.completed=&batch;
        const auto statsBefore=relight.stats();
        cpuResponseCalls=0;
        assert(solveProbePass(nullptr,probes,origin,order,solver,[](unsigned){return true;},
                              [](Vec3){assert(false);},[](bool,bool){}));
        assert(cpuResponseCalls==0);
        assert(relight.stats().hits==statsBefore.hits+1&&relight.stats().misses==statsBefore.misses+1);
        assert(relight.stats().bytes<=ProbeRelightCache::BudgetBytes);
        Probe gotMiss,gotHit;
        assert(probes.get(kMiss,gotMiss)&&probes.get(kHit,gotHit));
        for(unsigned j=0;j<4;++j){
            const Vec3 dm=gotMiss.sh[j]-refMiss.sh[j],dh=gotHit.sh[j]-refHit.sh[j];
            assert(dot(dm,dm)<1e-8f&&dot(dh,dh)<1e-8f);
        }

        // Stale epoch rejects preserved hit and falls back to CPU trace.
        Probe staleOut{};
        auto stalePreserved=preserved;stalePreserved.epochs.epoch+=1;
        assert(!relight.consumePreserved(stalePreserved,light,staleOut));
        auto wrongAngular=preserved;wrongAngular.epochs.angular=false;
        assert(!relight.consumePreserved(wrongAngular,light,staleOut));
        auto wrongRays=preserved;wrongRays.rays=rays+8;
        assert(!relight.consumePreserved(wrongRays,light,staleOut));
        auto wrongReach=preserved;wrongReach.reach=l.maxDistance+4.f;
        assert(!relight.consumePreserved(wrongReach,light,staleOut));
        // Duplicate key in order does not double-count or fail.
        std::vector<unsigned> dupOrder={fullOrder[0],hitIdx,hitIdx};
        ProbeCache dupProbes;
        cpuResponseCalls=0;
        assert(solveProbePass(nullptr,dupProbes,origin,dupOrder,solver,[](unsigned){return true;},
                              [](Vec3){assert(false);},[](bool,bool){}));
        assert(cpuResponseCalls==0);
    }

    // Control: non-aurora (no angular storage) has full 4096 slots, so no collision occurs.
    {
        auto noAurora=l;noAurora.aurora.reset();
        const auto plainLight=prepareLighting(noAurora);
        ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
        relight.configure(plainLight,rays);
        relight.solve(floor,kHit,pHit,plainLight,rays,probeSeed(kHit));
        const auto epochs=relight.epochs();assert(epochs.valid()&&!epochs.angular);
        CompletedProbe cp{};
        cp.key=kMiss;cp.position=pMiss;cp.seed=probeSeed(kMiss);cp.rays=rays;cp.reach=noAurora.maxDistance;cp.epochs=epochs;
        solveProbeResponse(floor,pMiss,plainLight,rays,cp.seed,cp.response,nullptr);
        const CompletedProbeBatch batch({cp},202,100000);
        StaticProbeSolve<ProbeRelightCache> solver{relight,vis,floor,plainLight,rays};
        solver.completed=&batch;
        const auto statsBefore=relight.stats();
        cpuResponseCalls=0;
        assert(solveProbePass(nullptr,probes,origin,order,solver,[](unsigned){return true;},
                              [](Vec3){assert(false);},[](bool,bool){}));
        assert(cpuResponseCalls==0);
        assert(relight.stats().hits==statsBefore.hits+1&&relight.stats().misses==statsBefore.misses+1);
    }

    // Control: duplicate keys, cancellation, stale epochs, different seed/position/reach/rays.
    {
        ProbeRelightCache relight;ProbeVisibilityCache vis;ProbeCache probes;
        relight.configure(light,rays);
        relight.solve(floor,kHit,pHit,light,rays,probeSeed(kHit));
        const auto epochs=relight.epochs();
        CompletedProbe badEpoch{};
        badEpoch.key=kMiss;badEpoch.position=pMiss;badEpoch.seed=probeSeed(kMiss);badEpoch.rays=rays;badEpoch.reach=l.maxDistance;
        badEpoch.epochs={epochs.epoch+1,epochs.geometryEpoch,true,true};badEpoch.angular.emplace();
        solveProbeResponse(floor,pMiss,light,rays,badEpoch.seed,badEpoch.response,&*badEpoch.angular);
        Probe out{};
        assert(!relight.admit(badEpoch,light,out));

        auto badRays=badEpoch;badRays.epochs=epochs;badRays.rays=rays+8;
        assert(!relight.admit(badRays,light,out));
        auto badReach=badEpoch;badReach.epochs=epochs;badReach.reach=l.maxDistance+4.f;
        assert(!relight.admit(badReach,light,out));
        auto badPos=badEpoch;badPos.epochs=epochs;badPos.position.x+=1.f;
        assert(!relight.admit(badPos,light,out));
    }
    std::puts("PASS aurora batch collision reproduction and controls");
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
    const float reach=next.values().maxDistance;
    assert(!cache.isMiss(buried,below,32,91,reach)&&cache.isMiss(buried,below,64,91,reach)&&cache.isMiss(buried,below,32,91,reach+1));
    assert(cache.isMiss(buried,below,32,92,reach)&&cache.isMiss(buried,{0,0,-7},32,91,reach)&&cache.isMiss({0,0,1},below,32,91,reach));
    auto reused=cache.solve(floor,buried,below,next,32,91),plain=solveProbePrepared(floor,below,next,32,91);
    assert(!reused.valid&&cache.stats().misses==stats.misses&&cache.stats().invalidHits==stats.invalidHits+1);
    assert(!std::memcmp(reused.sh,plain.sh,sizeof plain.sh)&&!std::memcmp(reused.moments,plain.moments,sizeof plain.moments));
    assert(reused.samples==plain.samples&&reused.backFaceSamples==plain.backFaceSamples);
    // Lattice, reach and geometry changes still require a solve.
    cache.configure(next,64);stats=cache.stats();cache.solve(floor,buried,below,next,64,91);assert(cache.stats().misses==stats.misses+1);
    // A valid probe is reusable only until the light layout changes.
    const ProbeGridKey open{0,0,1};const Vec3 above{0,0,8};
    assert(cache.isMiss(open,above,64,91,reach)&&cache.solve(floor,open,above,next,64,91).valid&&!cache.isMiss(open,above,64,91,reach));
    auto turned=changed;turned.sunDirection={0,1,.1f};cache.configure(prepareLighting(turned),64);
    assert(cache.isMiss(open,above,64,91,reach)&&!cache.isMiss(buried,below,64,91,reach));
    cache.configure(next,64);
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

    // CompletedProbe admission: relight without new dispatch, invalidation triggers, collisions,
    // angular mismatch, invalid geometry reuse, trim during flight and disabled caching.
    {
        auto makeCompleted=[&](const BVH& geom,ProbeGridKey k,Vec3 pos,const PreparedLighting& prep,unsigned r,
                               ProbeRelightEpochs ep,bool withAngular){
            CompletedProbe cp{};
            cp.key=k;cp.position=pos;cp.seed=probeSeed(k);cp.rays=r;cp.reach=prep.values().maxDistance;cp.epochs=ep;
            if(withAngular)cp.angular.emplace();
            solveProbeResponse(geom,pos,prep,r,cp.seed,cp.response,cp.angular?&*cp.angular:nullptr);
            return cp;
        };
        Lighting base;
        base.sunDirection={0,0,1};base.sunIrradiance={1.4f,1.1f,.8f};
        base.skyRadiance={.2f,.3f,.5f};base.maxDistance=32.f;
        base.additionalDirections.push_back({{.3f,.2f,.93f},{.6f,.5f,.4f}});
        base.points.push_back({{4,4,8},{2,1.5f,1},1,24});
        auto auroraA=std::make_shared<NorthlightAuroraSource::Snapshot>();
        auroraA->complete=true;auroraA->revision=1;auroraA->selection=3;
        for(unsigned i=0;i<NorthlightAuroraSource::SectorCount;++i){
            auroraA->radiance[i][0]=.1f;auroraA->radiance[i][1]=.4f;auroraA->radiance[i][2]=.2f;
        }
        base.aurora=auroraA;
        const auto basePrep=prepareLighting(base);assert(basePrep.valid());

        ProbeRelightCache admitCache;
        const ProbeGridKey k1{1,2,1};const Vec3 p1{8,16,8};const uint32_t s1=probeSeed(k1);
        // Disabled caching: before configure(), isMiss is true, admit rejects, solve uses plain CPU.
        assert(!admitCache.epochs().valid()&&admitCache.isMiss(k1,p1,32,s1,32.f));
        auto dummyCp=makeCompleted(floor,k1,p1,basePrep,32,{1,1,true,true},true);
        Probe out{};
        assert(!admitCache.admit(dummyCp,basePrep,out));

        admitCache.configure(basePrep,32);
        const auto ep0=admitCache.epochs();
        assert(ep0.valid()&&ep0.angular&&admitCache.isMiss(k1,p1,32,s1,32.f));

        // Angular mismatch: missing required angular data when aurora is active -> rejected.
        auto missingAng=makeCompleted(floor,k1,p1,basePrep,32,ep0,false);
        assert(!admitCache.admit(missingAng,basePrep,out));
        assert(admitCache.isMiss(k1,p1,32,s1,32.f));

        // Admit valid CompletedProbe with angular data.
        auto goodCp=makeCompleted(floor,k1,p1,basePrep,32,ep0,true);
        bool cacheHit=true;
        const auto stBefore=admitCache.stats();
        assert(admitCache.admit(goodCp,basePrep,out,&cacheHit)&&!cacheHit);
        assert(admitCache.stats().misses==stBefore.misses+1&&admitCache.stats().hits==stBefore.hits);
        assert(!admitCache.isMiss(k1,p1,32,s1,32.f));
        const Probe refBase=solveProbePrepared(floor,p1,basePrep,32,s1);
        for(unsigned i=0;i<4;++i){
            const Vec3 d=out.sh[i]-refBase.sh[i];
            assert(dot(d,d)<1e-8f);
        }

        // Repeated admit for the same key hits the cache without incrementing misses.
        assert(admitCache.admit(goodCp,basePrep,out,&cacheHit)&&cacheHit);
        assert(admitCache.stats().hits==stBefore.hits+1&&admitCache.stats().misses==stBefore.misses+1);

        // Relight without new dispatch for: colour/intensity, sky zero, clouds, aurora radiance.
        auto checkRelightHit=[&](const Lighting& mod){
            const auto prep=prepareLighting(mod);assert(prep.valid());
            admitCache.configure(prep,32);
            assert(!admitCache.isMiss(k1,p1,32,s1,32.f));
            const auto s0=admitCache.stats();
            const Probe relit=admitCache.solve(floor,k1,p1,prep,32,s1);
            assert(admitCache.stats().hits==s0.hits+1&&admitCache.stats().misses==s0.misses);
            const Probe ref=solveProbePrepared(floor,p1,prep,32,s1);
            for(unsigned i=0;i<4;++i){
                const Vec3 d=relit.sh[i]-ref.sh[i];
                assert(dot(d,d)<1e-7f);
            }
        };
        { auto m=base; m.sunIrradiance={3.f,.4f,.2f}; m.additionalDirections[0].irradiance={.2f,.9f,1.1f}; checkRelightHit(m); }
        { auto m=base; m.skyRadiance={0,0,0}; checkRelightHit(m); }
        { auto m=base; m.moonClouds=lunar.moonClouds; checkRelightHit(m); }
        {
            auto m=base;
            auto auroraB=std::make_shared<NorthlightAuroraSource::Snapshot>(*auroraA);
            for(unsigned i=0;i<NorthlightAuroraSource::SectorCount;++i){
                auroraB->radiance[i][0]=.9f;auroraB->radiance[i][1]=.1f;auroraB->radiance[i][2]=.7f;
            }
            m.aurora=auroraB;
            checkRelightHit(m);
        }

        // Require new traces (isMiss==true and stale CompletedProbe rejected) for:
        // direction, source activation, lamp layout/colour, geometry and ray changes.
        auto checkNeedsTrace=[&](const Lighting& mod,unsigned r,bool resetGeom){
            if(resetGeom)admitCache.reset();
            const auto prep=prepareLighting(mod);assert(prep.valid());
            admitCache.configure(prep,r);
            assert(admitCache.isMiss(k1,p1,r,s1,prep.values().maxDistance));
            assert(!admitCache.admit(goodCp,prep,out)); // stale epochs rejected
        };
        { auto m=base; m.sunDirection={.6f,0,.8f}; checkNeedsTrace(m,32,false); } // sun direction
        { auto m=base; m.additionalDirections[0].direction={0,.6f,.8f}; checkNeedsTrace(m,32,false); } // secondary direction
        { auto m=base; m.sunIrradiance={0,0,0}; checkNeedsTrace(m,32,false); } // source activation (sun off)
        { auto m=base; m.additionalDirections[0].irradiance={0,0,0}; checkNeedsTrace(m,32,false); } // source activation (secondary off)
        { auto m=base; m.aurora.reset(); checkNeedsTrace(m,32,false); } // source activation (aurora off)
        { auto m=base; m.points[0].position={12,4,8}; checkNeedsTrace(m,32,false); } // lamp layout
        { auto m=base; m.points[0].irradiance={5,0,0}; checkNeedsTrace(m,32,false); } // lamp colour
        { checkNeedsTrace(base,64,false); } // ray count change
        { checkNeedsTrace(base,32,true); } // geometry reset

        // Angular mismatch (reverse): aurora OFF + unexpected angular payload -> rejected.
        {
            auto noAurora=base;noAurora.aurora.reset();
            const auto noAuroraPrep=prepareLighting(noAurora);
            admitCache.configure(noAuroraPrep,32);
            const auto epNoAng=admitCache.epochs();assert(epNoAng.valid()&&!epNoAng.angular);
            auto unexpectedAng=makeCompleted(floor,k1,p1,noAuroraPrep,32,epNoAng,true);
            assert(!admitCache.admit(unexpectedAng,noAuroraPrep,out));
            auto plainCp=makeCompleted(floor,k1,p1,noAuroraPrep,32,epNoAng,false);
            assert(admitCache.admit(plainCp,noAuroraPrep,out));

            // Collision replacement: k2 maps to the same slot as k1.
            const ProbeGridKey k2{k1.x+int32_t(probeLayout().atlas),k1.y,k1.z};
            const Vec3 p2{float(k2.x*8),float(k2.y*8),float(k2.z*8)};
            auto cp2=makeCompleted(floor,k2,p2,noAuroraPrep,32,epNoAng,false);
            assert(admitCache.isMiss(k2,p2,32,cp2.seed,32.f));
            assert(admitCache.admit(cp2,noAuroraPrep,out,&cacheHit)&&!cacheHit);
            assert(!admitCache.isMiss(k2,p2,32,cp2.seed,32.f));
            assert(admitCache.isMiss(k1,p1,32,s1,32.f)); // k1 was evicted by collision

            // Invalid geometry reuse after GPU-admitted buried probe.
            const ProbeGridKey buriedK{0,0,-1};const Vec3 buriedP{0,0,-8};
            auto buriedCp=makeCompleted(floor,buriedK,buriedP,noAuroraPrep,32,epNoAng,false);
            assert(!buriedCp.response.fixed.valid);
            assert(admitCache.admit(buriedCp,noAuroraPrep,out)&&!out.valid);
            auto dirChanged=noAurora;dirChanged.sunDirection={.8f,0,.6f};
            const auto dirPrep=prepareLighting(dirChanged);
            admitCache.configure(dirPrep,32);
            assert(!admitCache.isMiss(buriedK,buriedP,32,buriedCp.seed,32.f));
            const auto stInv=admitCache.stats();
            const Probe invOut=admitCache.solve(floor,buriedK,buriedP,dirPrep,32,buriedCp.seed);
            assert(!invOut.valid&&admitCache.stats().invalidHits==stInv.invalidHits+1);

            // Trim during flight rejects admission.
            const auto epBeforeTrim=admitCache.epochs();
            auto beforeTrimCp=makeCompleted(floor,k1,p1,dirPrep,32,epBeforeTrim,false);
            admitCache.release();
            assert(!admitCache.admit(beforeTrimCp,dirPrep,out));
        }
        std::puts("PASS CompletedProbe admission: relight, invalidation, collisions, angular mismatch and trim");
    }
#if defined(NORTHLIGHT_WINDOWS_GI_WORKERS)
    checkCompletedProbeBatchAndPool();
    checkAuroraBatchCollision();
#endif
    std::puts("PASS relight cache: release frees the slots, plain solves meanwhile, configure allocates again");
}
