// D3D9's probe GI on the layer (lights-gi plan step 14): the solver thread (shared ProbeCache, solve order, relight/visibility caches,
// SolvePool and coarse cascade), the render-thread request, and the atlas textures it uploads for WorldGI and the lighting entries.
// The probe layout, centre and atlas shapes come from src/gi (probe_centre.h, probe_atlas_layout.h), the writers from
// probe_texture_upload.h, exactly as D3D9's atlas uses them. Dynamic probes (actor roots, step 15) correct the atlas with D3D9's DynamicProbeLayer; the roots come from actor_probe_roots.inl.

#include "probe_first_hit_comp.h"

namespace probegi {
using V=NorthlightGI::Vec3;
constexpr float Pi=3.14159265f,GeometryReuse=32.f;

// NORTHLIGHT_VKLAYER_GI_MEASURE=1 logs static first-hit cost and how long requested probes take to reach a frame.
bool measureEnabled(){
    static const bool on=[]{const char* v=getenv("NORTHLIGHT_VKLAYER_GI_MEASURE");return v&&!std::strcmp(v,"1");}();
    return on;
}

// Solver-thread state: geometry, the shared solve caches and the pool.
struct Worker {
    Device* dev=nullptr;
    unsigned cancellations=0;   // since the layer started
    nlvk::ProbeGi::Request measured;                   // the last solved request, with its arrival tag as solved
    uint64_t measuredGeneration=0;                     // `generation` it was solved under
    std::filesystem::path cacheRoot;
    NorthlightGI::SceneSourceCache sources;
    NorthlightGI::LocalSceneCache cache{NorthlightGI::LocalSceneCache::Limits{16u*1024u*1024u}};
    NorthlightGI::BVH geometry;
    NorthlightGI::StaticSelection selection;
    nlvk::ProbeGi::Request geometrySource;
    bool haveGeometry=false;
    uint64_t geometryRevision=0;   // counts the geometries installed, 0 before the first
    nlvk::ProbeIndexSlot<Device> index;   // GPU copy of `geometry`, when the device can trace it
    uint64_t staticPasses=0;       // names the pass a batch of GPU hits belongs to
    std::string missingMap;   // the map whose missing geometry was logged (once per map)
    std::unique_ptr<NorthlightLocalLights::Cache> lights;
    NorthlightGI::ProbeCache probeCache;
    NorthlightGI::ProbeVisibilityCache visibility;
    NorthlightGI::ProbeRelightCache relight;
    NorthlightGI::CoarseProbeLayer coarse;
    NorthlightGI::Lighting lastLight;
    NorthlightGI::PreparedLighting prepared;
    unsigned preparedRays=0;   // zero until the geometry, lighting and solve caches agree
    uint64_t generation=0;
    NorthlightGI::DetailProbeLayer detail;
    std::unique_ptr<NorthlightGI::SolvePool> pool;
    unsigned poolThreads=0;
    nlvk::ProbeGi::Atlas fallback;
    // Dynamic probes (step 15): the actor-box BVH of the applied request's roots, D3D9's correction layer over the static atlas.
    NorthlightGI::DynamicProbeLayer dynamic;
    std::shared_ptr<NorthlightGI::BVH> actorBvh;
    uint64_t actorHash=0;
    NorthlightGI::MovingSolveStats moving;
};

// The .fg3 crop around the request's geometry centre (radius 288*GIChunkRadius, +-320 z). False when the centre tile is missing.
bool loadGeometry(Worker& w,const nlvk::ProbeGi::Request& request,std::atomic<bool>& stop,
                  const NorthlightGI::SceneBuildCheck& current){
    using namespace NorthlightGI;
    if(request.backdrop){
        if(!w.haveGeometry||w.geometrySource.backdrop!=request.backdrop||w.geometrySource.map!=request.map){
            w.haveGeometry=false;
            w.preparedRays=0;
            w.relight.reset();w.visibility.reset();
            w.selection={};
            w.geometrySource=request;
            w.haveGeometry=true;
        }
        return true;
    }
    const auto offset=request.geometryCentre-w.geometrySource.geometryCentre;
    if(w.haveGeometry&&!w.geometrySource.backdrop&&w.geometrySource.map==request.map&&w.geometrySource.fast==request.fast&&
       w.geometrySource.radius==request.radius&&dot(offset,offset)<GeometryReuse*GeometryReuse)return true;
    const Vec3 extent(request.radius,request.radius,320.f),low=request.geometryCentre-extent,high=request.geometryCentre+extent;
    const auto tile=[](float v){return int(std::floor((NorthlightRegionalFog::WorldZero-v)/NorthlightRegionalFog::TileSize));};
    const auto root=w.cacheRoot;
    std::vector<std::string> files;
    bool centre=false;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/request.map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        std::error_code error;
        if(!std::filesystem::is_regular_file(path,error))continue;
        centre|=x==tile(request.geometryCentre.y)&&y==tile(request.geometryCentre.x);
        files.push_back(NorthlightFiles::pathUtf8(path));
    }
    BVH geometry;
    StaticSelection selection;
    std::string error;
    const auto admit=[&](uint64_t bytes){return !stop.load(std::memory_order_relaxed)&&bytes<=96u*1024u*1024u;};
    const auto revision=[&](const std::string& path){return w.sources.findIdentity(path);};
    NorthlightJobs::GeometrySahScope lanes(request.geometryBuildLanes);
    if(!centre||!w.cache.build(files,NorthlightFiles::pathUtf8(root/"models"),request.map,low,high,geometry,error,admit,
                               request.fast,w.sources.provider(),revision,false,nullptr,{},current,&selection)||
       !current()||geometry.scene().triangles.empty())return false;
    // A retry can reuse the new geometry even if preparing its lighting throws.
    // Invalidate the old solve before publishing the replacement crop.
    w.haveGeometry=false;
    w.preparedRays=0;
    w.relight.reset();w.visibility.reset();
    w.geometrySource=request;
    w.geometry=std::move(geometry);
    ++w.geometryRevision;
    selection.revision=w.geometryRevision;
    w.selection=std::move(selection);
    w.haveGeometry=true;
    return true;
}

// Lighting-only changes keep the revision, so they reuse the index.
void updateIndex(Worker& w){
    if(w.dev->probeTracer.off()){w.index.index.reset();return;}
    VkDeviceSize budget=nlvk::probeIndexBudget(w.dev->memory);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_RAY_QUERY");fixture&&!std::strcmp(fixture,"no-budget"))budget=0;
#endif
    const auto start=nlvk::FramePacing::nowNs();
    if(!w.index.update(w.dev,w.geometry,w.geometryRevision,budget))return;
    const unsigned long long revision=w.geometryRevision;
    if(!w.index.index){logf("GIRAYINDEX revision=%llu on the CPU: %s",revision,w.index.refusal);return;}
    const auto& memory=w.index.index->memory;
    const auto mb=[](VkDeviceSize bytes){return double(bytes)/1048576.;};
    logf("GIRAYINDEX revision=%llu prepared triangles=%u input=%.1f index=%.1f scratch=%.1f total=%.1f MB in %.1f ms",revision,
         w.index.index->bottomRanges[0].primitiveCount,mb(memory.input),mb(memory.index),mb(memory.scratch),mb(memory.total()),
         double(nlvk::FramePacing::nowNs()-start)/1e6);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Every ray misses, so the picture shows whether the GPU's answers reach it.
    if(const char* fixture=getenv("NORTHLIGHT_TEST_RAY_QUERY");fixture&&!std::strcmp(fixture,"empty-index"))
        for(auto& range:w.index.index->bottomRanges)range.primitiveCount=0;
#endif
    if(w.dev->probeTracer.usable())return;
    if(const char* failed=w.dev->probeTracer.prepare(w.dev,probe_first_hit_comp_spv,sizeof probe_first_hit_comp_spv,w.dev->northlightPipelineCache)){
        logf("GIRAYTRACE off: %s",failed);
        w.index.index.reset();
    }
}

// One request, solved the way D3D9's worker solves the static grid. Returns false when the geometry is unavailable (retry later).
bool solve(nlvk::ProbeGi& gi,Worker& w,const nlvk::ProbeGi::Request& r,std::atomic<bool>& stop){
    using namespace NorthlightGI;
    const auto superseded=[&]{
        std::lock_guard<std::mutex> lock(gi.mutex);
        return gi.stopping||(gi.pending&&!gi.request.sameSolve(r));
    };
    const auto started=GetTickCount64();
    nlvk::ProbeArrivalTag tag;
    const auto continueTag=[&](bool cacheKept){tag=nlvk::continueArrival(w.measured.measure,r.measure,r.sameSolve(w.measured),cacheKept);};
    // Keeps the tag for the successor on every exit.
    const auto remember=[&]{if(r.measure.id){w.measured=r;w.measured.measure=tag;w.measuredGeneration=w.generation;}};
    bool abandoned=false;
    const auto currentGeometry=regionCheck(abandoned,[&]{
        std::lock_guard<std::mutex> lock(gi.mutex);
        return !gi.stopping&&(!gi.pending||gi.request.acceptsGeometry(r));
    });
    if(!currentGeometry()||!loadGeometry(w,r,stop,std::cref(currentGeometry))){
        if(abandoned||stop.load(std::memory_order_relaxed)){
            ++w.cancellations;
            continueTag(false);remember();
            return true; // Consume the successor immediately, without a missing-file retry.
        }
        if(w.missingMap!=r.map){w.missingMap=r.map;logf("LOCALPROBEGI geometry missing map=%s",r.map.c_str());}
        continueTag(false);remember();
        return false;
    }
    w.missingMap.clear();
    const auto& geometry=r.backdrop?*r.backdrop:w.geometry;
    if(r.threads!=w.poolThreads){
        w.pool.reset();
        w.pool=makeSolvePool(r.threads);
        w.poolThreads=r.threads;
    }
    const auto actorScene=[&]{return w.actorBvh?&w.actorBvh->scene():nullptr;};
    // Another actor set: its box BVH is built here, on the solver thread; a pose-only change keeps the static generation.
    if(r.actorHash!=w.actorHash){
        std::shared_ptr<BVH> next;
        if(!r.actors.empty()){
            next=std::make_shared<BVH>();
            std::string error;
            if(!next->buildActor(nlvk::actorBoxScene(r.actors),error,r.fast,w.pool.get())){
                logf("LOCALPROBEGI actor BVH rejected: %s",error.c_str());
                continueTag(w.measuredGeneration==w.generation);remember();
                return false;   // keep the previous actor key and let the worker retry
            }
        }
        try{w.dynamic.observe(next?&next->scene():nullptr);}
        catch(const std::bad_alloc&){w.preparedRays=0;throw;}   // rebuild partially changed bounds on retry
        if((w.actorHash!=0)!=!r.actors.empty())logf("LOCALPROBEGI actors map=%s count=%u",r.map.c_str(),unsigned(r.actors.size()));   // none <-> some
        w.actorBvh=std::move(next);
        w.actorHash=r.actorHash;
    }

    Lighting light;
    light.sunDirection=r.sunDirection;light.sunIrradiance=r.sunIrradiance;light.skyRadiance=r.sky;light.maxBounces=r.bounces;
    light.additionalDirections.push_back({r.moonDirection,r.moonIrradiance});
    light.moonClouds=r.moonClouds;
    light.aurora=r.aurora;
    std::vector<NorthlightLocalLights::Light> raw;
    const float eye[]={r.geometryCentre.x,r.geometryCentre.y,r.geometryCentre.z};
    if(!r.backdrop&&w.lights&&w.lights->loadLights(r.map,eye,NorthlightLocalLights::BounceRadius,raw))
        NorthlightLocalLights::appendBounce(raw,light.points);
    if(!w.preparedRays||w.preparedRays!=r.rays||!sameStaticLighting(w.lastLight,light)){
        w.preparedRays=0;
        w.probeCache.clear();
        if(!light.points.empty())logf("LOCALPROBEGI catalogue bounce map=%s points=%u",r.map.c_str(),unsigned(light.points.size()));
        w.prepared=prepareLighting(light);
        if(!w.prepared.valid()){continueTag(false);remember();return false;}
        w.relight.configure(w.prepared,r.rays);
        w.fallback.clear();
        w.dynamic.reset(actorScene());   // every correction is stale under new geometry or lighting
        // A single worker owns publication. Pin the immutable source under
        // the render mutex, then copy only the fine layer outside it. Keeping
        // the entire snapshot would retain its coarse and detail resources.
        std::shared_ptr<const nlvk::ProbeGi::Snapshot> previous;
        {std::lock_guard<std::mutex> lock(gi.mutex);previous=gi.published;}
        if(previous&&previous->map==r.map)w.fallback=previous->atlas;
        w.lastLight=std::move(light);
        w.preparedRays=r.rays;
        ++w.generation;
    }
    continueTag(w.measuredGeneration==w.generation);
    const auto origin=probeWindowOrigin(r.centre);
    unsigned validCount=0,newProbes=0;
    // The static atlas with the dynamic correction applied by the last completed `apply`; empty until then.
    nlvk::ProbeGi::Atlas corrected;
    bool haveCorrected=false;
    std::vector<nlvk::ProbeGi::TracedProbe> traced;   // one per group that had hits from the GPU
    const auto publish=[&](bool complete,std::shared_ptr<const nlvk::ProbeGi::Atlas> coarse){
        auto snapshot=std::make_shared<nlvk::ProbeGi::Snapshot>();
        snapshot->map=r.map;snapshot->origin=origin;
        snapshot->detail=w.detail.atlas(r.map);
        if(haveCorrected)snapshot->atlas=corrected;
        else{
            snapshot->atlas=w.probeCache.atlas();
            unsigned reused=0;
            w.dynamic.applyCached(snapshot->atlas,[]{return false;},reused);   // partial publishes keep earlier corrections, solve none
        }
        retainProbeDisplayFallback(snapshot->atlas,w.fallback);
        snapshot->coarse=std::move(coarse);snapshot->valid=validCount;snapshot->complete=complete;
        snapshot->measure=tag;
        snapshot->measure.complete=complete;   // a continued tag may already be complete, a partial publication never is
        for(const auto& probe:traced){
            ProbeGridKey key;
            if(!probeGridKey(probe.position,key))continue;
            const auto& entry=snapshot->atlas[probeAtlasIndex(key)];
            if(entry.occupied&&entry.key==key&&entry.probe.valid){snapshot->traced=probe;break;}
        }
        // One solver publishes. Keep the comparison outside the render thread's lock.
        std::shared_ptr<const nlvk::ProbeGi::Snapshot> prior;
        uint64_t base=0;
        {
            std::lock_guard<std::mutex> lock(gi.mutex);
            if(gi.stopping||(gi.pending&&gi.request.map!=r.map))return;
            prior=gi.published;base=gi.serial;
        }
        if(prior)snapshot->delta.compare(base,prior->map,prior->atlas,prior->coarse.get(),
                                         snapshot->map,snapshot->atlas,snapshot->coarse.get());
        std::lock_guard<std::mutex> lock(gi.mutex);
        // Same-map partial publications keep movement responsive, but a
        // cancelled world must never replace a newer world's display bank.
        if(gi.stopping||base!=gi.serial||(gi.pending&&gi.request.map!=r.map))return;
        gi.published=std::move(snapshot);++gi.serial;
    };
    StaticProbeSolve<decltype(w.relight)> solveStatic{w.relight,w.visibility,geometry,w.prepared,r.rays};
    const auto order=probeSolveOrder(r.centre);
    using Batches=nlvk::ProbeBatchSchedule<nlvk::ProbeIndex<Device>>;
    Batches batches(w.dev->probeBatches,{++w.staticPasses,w.geometryRevision,geometry,w.probeCache,w.relight,origin,order,
                                         r.rays,w.prepared.values().maxDistance});
    solveStatic.firstHits=&batches.hits;solveStatic.request=w.staticPasses;solveStatic.geometry=w.geometryRevision;
    uint64_t lastPublish=started;
    bool cancelled=false;
    ProbeFirstHitTotals totals;
    if(r.measure.id)solveStatic.measure=&totals;
    const auto passStart=nlvk::FramePacing::nowNs();
    const auto report=[&](const char* outcome){
        if(!r.measure.id)return;
        const unsigned long long traced=totals.probes[0]+totals.probes[1];
        const auto average=[&](unsigned i){return totals.probes[i]?double(totals.solveNs[i])/1e6/double(totals.probes[i]):0.;};
        logf("LOCALPROBEGI measure %s %s%s new=%u traced=%llu relit=%llu eligibleRays=%llu pass=%.1fms "
             "timed probes=%llu solve=%.3fms firstHit=%.3fms per probe, control probes=%llu solve=%.3fms per probe, "
             "cancellations=%u geometryReplacements=%u",
             nlvk::measureIds(r.measure.id,tag).c_str(),outcome,newProbes?"":" (cache reuse only)",newProbes,traced,
             (unsigned long long)(newProbes>traced?newProbes-traced:0),(unsigned long long)totals.eligibleRays.load(),
             double(nlvk::FramePacing::nowNs()-passStart)/1e6,(unsigned long long)totals.probes[1].load(),average(1),
             totals.probes[1]?double(totals.hitNs)/1e6/double(totals.probes[1]):0.,
             (unsigned long long)totals.probes[0].load(),average(0),w.cancellations,unsigned(w.geometryRevision-1));
    };
    solveProbePass(w.pool.get(),w.probeCache,origin,order,solveStatic,
        [&](unsigned cursor){
            totals.timing.store((cursor/8)%2==0,std::memory_order_relaxed);
            for(const auto& probe:batches.hits.probes)if(probe.ready){
                traced.push_back({w.staticPasses,probe.position,unsigned(std::bitset<64>(probe.ready).count())});
                break;
            }
            if(superseded()){cancelled=true;return false;}
            if(const auto now=GetTickCount64();now-lastPublish>=250){publish(false,w.coarse.atlas(r.map));lastPublish=now;}
            if(cursor&&!r.backdrop){   // the nearest group goes first, so lighting is not held up
                if(w.dev->probeTracer.off()||(w.index.stale(w.dev,w.geometryRevision)&&batches.wants(cursor)))updateIndex(w);
                batches.advance(cursor,w.index.find(w.geometryRevision));
            }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            // Room for a few frames per batch, however fast this CPU is.
            static const unsigned groupMs=[]{const char* v=getenv("NORTHLIGHT_TEST_PROBE_GROUP_MS");return v?unsigned(std::atoi(v)):0u;}();
            if(groupMs&&cursor<1024)std::this_thread::sleep_for(std::chrono::milliseconds(groupMs));
            // The wrong answers have to reach the probes in view, so none of them may be late.
            if(const char* fixture=getenv("NORTHLIGHT_TEST_RAY_QUERY");!r.backdrop&&cursor==16&&fixture&&!std::strcmp(fixture,"empty-index"))
                for(unsigned waited=0;waited<2000&&batches.hits.probes.empty();++waited){
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    batches.advance(cursor,w.index.find(w.geometryRevision));
                }
#endif
            return true;
        },
        [](Vec3){},   // a window position outside the grid has no probe: skipped
        [&](bool cached,bool valid){
            if(!cached)++newProbes;
            if(valid){++validCount;if(!cached)++tag.solved;}
        });
    if(const auto& n=batches.counts;n.batches)
        logf("GIRAYBATCH pass=%llu offered=%u probes=%u supplied=%u discarded=%u",(unsigned long long)w.staticPasses,n.batches,n.probes,n.supplied,n.discarded);
    if(cancelled){++w.cancellations;report("cancelled");publish(false,w.coarse.atlas(r.map));remember();return true;}   // the caches keep what was solved
    report("static pass done");
    // The static pass is complete: solve the moving correction (D3D9's final apply). An actor change cancels it, not the static pass.
    corrected=w.probeCache.atlas();
    unsigned dynamicReused=0,dynamicSolved=0;
    MovingProbeGroup moving(geometry,w.actorBvh.get(),w.prepared,r.rays,w.generation,w.moving,w.pool.get());
    const bool applied=w.dynamic.apply(corrected,std::ref(moving),
        [&]{
            std::lock_guard<std::mutex> lock(gi.mutex);
            return gi.stopping||(gi.pending&&(!gi.request.sameSolve(r)||gi.request.actorHash!=r.actorHash));
        },
        dynamicReused,dynamicSolved);
    if(!applied){publish(false,w.coarse.atlas(r.map));remember();return true;}   // the newer request solves the corrections it needs
    haveCorrected=true;
    w.detail.refine(r.camera,w.generation,r.map,w.pool.get(),geometry,w.prepared,r.rays,superseded,DetailProbeVolume::Count);
    tag.complete=true;
    remember();
    publish(true,w.coarse.atlas(r.map));
    w.coarse.run(r.centre,r.geometryCentre,r.radius,geometry,w.prepared,r.rays,w.generation,r.map,superseded,
                 [&](auto atlas){tag.distant=true;remember();publish(true,atlas);},[]{return uint32_t(GetTickCount());},
                 0,coarseSolvePool(w.pool.get(),geometry));
    gi.solved.fetch_add(1);
    return true;
}

void run(Device* dev,std::filesystem::path cacheRoot){
    auto* gi=&dev->probeGi;
    auto* stop=&gi->stopFlag;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    std::unique_ptr<Worker> worker;
    for(;;){
        nlvk::ProbeGi::Request request;
        {
            std::unique_lock<std::mutex> lock(gi->mutex);
            gi->wake.wait(lock,[&]{return gi->stopping||gi->pending;});
            if(gi->stopping){stop->store(true);return;}
            request=std::move(gi->request);gi->pending=false;
            gi->solving.store(true,std::memory_order_relaxed);
        }
        bool ok=false;
        const auto solveStart=nlvk::FramePacing::nowNs();
        try{
            // Worker construction reserves both solve caches. A failed
            // allocation follows the same interruptible retry as a solve.
            if(!worker){
                auto next=std::make_unique<Worker>();
                next->dev=dev;
                next->cacheRoot=cacheRoot;
                next->lights=std::make_unique<NorthlightLocalLights::Cache>(NorthlightFiles::pathUtf8(cacheRoot/"lights"));
                worker=std::move(next);
            }
            ok=solve(*gi,*worker,request,*stop);
        }catch(const std::exception& error){logf("LOCALPROBEGI solve failed: %s",error.what());}
        gi->solving.store(false,std::memory_order_relaxed);
        if(NorthlightDiagnostics::enabled())logf("LOCALPROBEGI solve %s in %.1f ms map=%s threads=%u",ok?"finished":"needs retry",double(nlvk::FramePacing::nowNs()-solveStart)/1e6,
             request.map.c_str(),request.threads);
        if(ok)continue;
        // Geometry unavailable (not streamed to the world cache yet): retry in 3 s unless a newer request arrives.
        std::unique_lock<std::mutex> lock(gi->mutex);
        auto retryWait=std::chrono::milliseconds(3000);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const char* ms=getenv("NORTHLIGHT_TEST_PROBE_RETRY_MS"))retryWait=std::chrono::milliseconds(std::strtoull(ms,nullptr,10));
#endif
        if(gi->wake.wait_for(lock,retryWait,[&]{return gi->stopping||gi->pending;}))continue;
        gi->request=std::move(request);gi->pending=true;
    }
}
}   // namespace probegi

// Render thread: configure the process-wide probe layout once, then request a solve whenever the window, lighting or crop moved.
void probeGiRequest(Device* dev,const nlvk::FrameState& state,const nlvk::AoSettings& settings,float sunScale,
                    const std::vector<NorthlightGI::Vec3>& actors,const nlvk::SkyFrame& skyFrame,
                    const NorthlightMoonClouds::Field& moonClouds,
                    const std::shared_ptr<const NorthlightAuroraSource::Snapshot>& aurora,
                    const std::shared_ptr<const NorthlightGI::BVH>& backdrop={}){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    using namespace probegi;
    auto& gi=dev->probeGi;
    nlvk::ProbeGi::Request request;
    try{request.map=state.map;}catch(const std::bad_alloc&){return;}
    if(!backdrop&&!NorthlightLocalLights::safeMap(request.map))return;
    request.backdrop=backdrop;
    // GIDistance fixes the grid for the process (D3D9: the first renderer's value); a later change needs a restart.
    static NorthlightQuality::Settings quality;
    static const unsigned grid=[&]{quality.giDistance=settings.gi.distance;return NorthlightQuality::giProbeGrid(quality);}();
    static const bool configured=NorthlightGI::configureProbeLayout(NorthlightGI::probeLayoutFor(grid));
    if(!configured)return;
    request.camera=V(state.position[0],state.position[1],state.position[2]);
    const auto centre=NorthlightGI::probeCentre(request.camera.x,request.camera.y,request.camera.z,state.inverseView[8],state.inverseView[9],
                                                 state.handedness(),settings.gi.ahead);
    request.centre=V(centre.x,centre.y,centre.z);
    request.geometryCentre=request.camera;
    if(settings.skyParity&&skyFrame.valid){
        request.sunDirection=V(skyFrame.sourceDirections[0][0],skyFrame.sourceDirections[0][1],skyFrame.sourceDirections[0][2]);
        request.sunIrradiance=skyFrame.sourceActive[0]
            ?V(skyFrame.sourceColors[0][0],skyFrame.sourceColors[0][1],skyFrame.sourceColors[0][2])*(Pi*skyFrame.nativeSkyVisibility[0]):V();
        request.moonDirection=V(skyFrame.sourceDirections[1][0],skyFrame.sourceDirections[1][1],skyFrame.sourceDirections[1][2]);
        request.moonIrradiance=skyFrame.sourceActive[1]
            ?V(skyFrame.sourceColors[1][0],skyFrame.sourceColors[1][1],skyFrame.sourceColors[1][2])*(Pi*skyFrame.nativeSkyVisibility[1]):V();
        request.sky=V(skyFrame.renderAmbient[0],skyFrame.renderAmbient[1],skyFrame.renderAmbient[2]);
        request.moonClouds=moonClouds;
        if(settings.aurora&&aurora)request.aurora=aurora;
    }else{
        request.sunDirection=V(state.lightDirection[0],state.lightDirection[1],state.lightDirection[2]);
        // The sun term follows the celestial weight (Overrides): none below the horizon or when the weight is 0.
        const bool sun=(backdrop||state.lightDirection[2]>0.f)&&sunScale>0.f;
        request.sunIrradiance=sun?V(state.direct[0],state.direct[1],state.direct[2])*(Pi*sunScale):V();
        request.sky=V(state.ambient[0],state.ambient[1],state.ambient[2]);
    }
    request.rays=settings.gi.rays;request.bounces=settings.gi.bounces;request.fast=settings.gi.fastBvh;
    request.threads=std::max(1u,settings.gi.threads);
    request.geometryBuildLanes=settings.gi.geometryBuildLanes;
    request.radius=288.f*float(std::clamp(settings.gi.chunkRadius,1u,3u));
    request.actorHash=nlvk::actorRootsHash(actors);
    std::lock_guard<std::mutex> lock(gi.mutex);
    if(!gi.thread.joinable()){
        try{
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            gi.thread=std::thread(probegi::run,dev,root);
        }catch(const std::exception&){return;}   // No submission yet. Retry on the next request.
    }
    const bool solveInFlight=gi.pending||gi.solving.load(std::memory_order_relaxed);
    if(gi.haveSubmitted&&request.map==gi.submitted.map&&
       !nlvk::ProbeRequest::moonCloudsModeChanged(request.moonClouds,gi.submitted.moonClouds)&&
       (solveInFlight||!nlvk::ProbeRequest::moonCloudsMoved(request.moonClouds,gi.submitted.moonClouds))){
        request.moonClouds=gi.submitted.moonClouds;
    }
    if(gi.haveSubmitted&&request.redundantAfter(gi.submitted,GeometryReuse))return;
    if(gi.haveSubmitted&&request.deferAnimatedAuroraAfter(gi.submitted,solveInFlight,GeometryReuse))return;
    if(measureEnabled()){
        request.measure.id=++gi.measureRequests;
        request.measure.startNs=nlvk::FramePacing::nowNs();
        request.measure.startFrame=uint64_t(presents.load(std::memory_order_relaxed));
        // keep the start time of the queued request this one replaces
        if(gi.pending)request.measure=nlvk::continueArrival(gi.request.measure,request.measure,request.sameSolve(gi.request),true);
    }
    // Admission compares the hash only. Copy the actor list once, only for
    // an admitted solve, and commit both keys after all allocations succeed.
    try{
        auto work=request;
        work.actors=actors;
        gi.request=std::move(work);
    }catch(const std::bad_alloc&){return;}
    gi.submitted=std::move(request);gi.haveSubmitted=true;gi.pending=true;
    gi.wake.notify_one();
}

std::shared_ptr<const nlvk::ProbeGi::Snapshot> probeGiLatest(Device* dev,const nlvk::FrameState& state,uint64_t& serial){
    auto& gi=dev->probeGi;
    nlvk::PacingScope lockTime(framePacing,nlvk::FramePacing::GiLatest);
    std::lock_guard<std::mutex> lock(gi.mutex);
    serial=gi.serial;
    return gi.published&&gi.published->map==state.map?gi.published:nullptr;
}

// Both submit hooks, once the game's own submit went through.
void probeTracerOnSubmit(Device* dev,VkQueue queue,VkResult submitted){
    if(submitted!=VK_SUCCESS||!dev->probeTracer.usable())return;
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    if(const char* ended=dev->probeTracer.pump(dev,dev->probeBatches,queue))logf("GIRAYTRACE off: %s",ended);
}

template<class HasCommand> void probeAtlasOnSubmit(Device* dev,const HasCommand& hasCommand,VkResult submitted){
    if(submitted!=VK_SUCCESS)return;
    std::lock_guard<std::mutex> guard(hostLock);
    dev->probeGi.atlas.onSubmit(hasCommand,dev->host.worldQueues.shared());
}

void probeTracerFree(Device* dev){
    const auto counts=dev->probeTracer.drain(dev,dev->probeBatches);
    if(counts.submitted)logf("GIRAYTRACE ended builds=%u submitted=%u answered=%u",counts.builds,counts.submitted,counts.answered);
}

bool probeGiImage(Device* dev,nlvk::ProbeGi::Image& image,uint32_t width,uint32_t height,VkFormat format,uint32_t texelBytes){
    const auto vk=dev->handle;
    HostTarget target;
    if(!hostImage(dev,width,height,format,target,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT))return false;
    // Failed calls can overwrite their outputs. Publish only a mapped pair, even for optional detail.
    VkBuffer staging;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;buffer.size=VkDeviceSize(width)*height*texelBytes;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&staging)!=VK_SUCCESS){
        hostFreeImage(dev,target);return false;
    }
    VkMemoryRequirements requirements{};
    dev->GetBufferMemoryRequirements(vk,staging,&requirements);
    VkDeviceMemory stagingMemory;
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize=requirements.size;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&stagingMemory)!=VK_SUCCESS){
        dev->DestroyBuffer(vk,staging,nullptr);hostFreeImage(dev,target);return false;
    }
    void* mapped=nullptr;
    if(dev->BindBufferMemory(vk,staging,stagingMemory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,stagingMemory,0,buffer.size,0,&mapped)!=VK_SUCCESS){
        dev->DestroyBuffer(vk,staging,nullptr);dev->FreeMemory(vk,stagingMemory,nullptr);
        hostFreeImage(dev,target);return false;
    }
    std::memset(mapped,0,size_t(buffer.size));
    image.image=target.image;image.memory=target.memory;image.view=target.view;
    image.width=width;image.height=height;image.format=format;image.bytes=buffer.size;
    image.staging=staging;image.stagingMemory=stagingMemory;image.mapped=static_cast<uint8_t*>(mapped);
    return true;
}

inline std::thread probeGiPackThread(void (*run)(nlvk::ProbeGi*),nlvk::ProbeGi* gi){
    return std::thread([run,gi]{
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        run(gi);
    });
}

#include "probe_gi_upload.inl"

// The textures WorldGI and the lighting entries sample, and the constants that describe them. `ready` is D3D9's GridInfo.w.
struct ProbeGiFrame {
    bool ready=false;
    VkImageView channel[nlvk::ProbeGi::Channels]{},previous=VK_NULL_HANDLE,local=VK_NULL_HANDLE;
    VkImageView detail=VK_NULL_HANDLE;
    std::array<float,8> detailWindow{};
    float n=0,spacing=8.f,columns=0,width=1,height=1;
};

ProbeGiFrame probeGiFrame(Device* dev,VkCommandBuffer cb,const nlvk::FrameState& state,const nlvk::AoSettings& settings,float now){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    ProbeGiFrame frame;
    if(!settings.gi.on)return frame;
    nlvk::PacingScope frameTime(framePacing,nlvk::FramePacing::GiFrame);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The fixture renders a handful of frames: let the first solve of the requested window finish so they see its probes.
    if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");pose&&(!std::strcmp(pose,"local-probe-gi")||!std::strcmp(pose,"static-sun-actor"))){
        for(unsigned waited=0;waited<2000;++waited){
            {std::lock_guard<std::mutex> lock(dev->probeGi.mutex);
             if(dev->probeGi.published&&dev->probeGi.published->map==state.map&&dev->probeGi.published->complete&&!dev->probeGi.pending)break;}
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
#endif
    uint64_t serial=0;
    const auto snapshot=probeGiLatest(dev,state,serial);
    if(!snapshot||!probeGiUpload(dev,cb,snapshot,serial,now))return frame;
    auto& a=dev->probeGi.atlas;
    if(!a.publication.matches(snapshot->map))return frame;
    for(unsigned i=0;i<nlvk::ProbeGi::Channels;++i)frame.channel[i]=a.channel[i].view;
    frame.previous=a.previous.view;frame.local=a.local.view;
    if(a.detailReady){frame.detail=a.detail.view;frame.detailWindow=a.detailWindow;}
    frame.n=float(a.n);
    const auto layout=NorthlightGI::LocalProbeVisibility::atlas(a.n,nlvk::ProbeGi::Layers);
    frame.columns=float(layout.columns);frame.width=float(layout.width);frame.height=float(layout.height);
    frame.ready=true;
    // The copy ran on the GPU in an earlier frame, so this one samples it.
    if(a.traced.uploaded&&!a.tracedLogged){
        a.tracedLogged=true;
        const auto& p=a.traced.position;
        logf("GIRAYLIT pass=%llu probe=%.0f,%.0f,%.0f gpuHits=%u uploaded=%llu drawn=%llu",(unsigned long long)a.traced.pass,p.x,p.y,p.z,
             a.traced.hits,(unsigned long long)a.traced.serial,(unsigned long long)a.publication.serial);
    }
    return frame;
}
