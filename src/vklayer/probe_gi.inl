// D3D9's probe GI on the layer (lights-gi plan step 14): the solver thread (shared ProbeCache, solve order, relight/visibility caches,
// SolvePool and coarse cascade), the render-thread request, and the atlas textures it uploads for WorldGI and the lighting entries.
// The probe layout, centre and atlas shapes come from src/gi (probe_centre.h, probe_atlas_layout.h), the writers from
// probe_texture_upload.h, exactly as D3D9's atlas uses them. Dynamic probes (actor roots, step 15) correct the atlas with D3D9's DynamicProbeLayer; the roots come from actor_probe_roots.inl.

#include "gpu_probe_solve_comp.h"
#include <unordered_set>

namespace probegi {
using V=NorthlightGI::Vec3;
constexpr float Pi=3.14159265f,GeometryReuse=32.f;

// NORTHLIGHT_VKLAYER_GI_MEASURE=1 logs static GI solve cost and how long requested probes take to reach a frame.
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
    double captureMs=0,convertMs=0; // this crop's work for the GPU scene, zero once logged
    double lastDynMs=0,lastDetailMs=0; // diagnostic sub-timers for the last solve
    uint64_t gpuSceneGeneration=0; // device-wide identity of the scene prepared for this crop
    nlvk::static_world::Ticket pendingSceneTicket{}; // prepared but unsubmitted build ticket rescued across same-revision cancels
    uint64_t pendingSceneRevision=0;
    double pendingPrepMs=0,pendingTotalMb=0;
    bool pendingSceneLogged=false;
    uint64_t gpuRefusedRevision=0; // GPU refusal scoped to this geometry revision
    bool gpuFaultLogged=false;     // the device's GPU solves ended for good
    uint64_t gpuBatchSerial=0;     // unique batch id for GPU solve measurements
    uint64_t staticPasses=0;       // names the pass a batch of GPU probes belongs to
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
    ~Worker(){
        if(pendingSceneTicket&&dev&&dev->staticScene)
            dev->staticScene->complete(pendingSceneTicket,VK_ERROR_UNKNOWN,false);
    }
};

void discardPendingScene(Worker& w){
    if(w.pendingSceneTicket&&w.dev&&w.dev->staticScene)
        w.dev->staticScene->complete(w.pendingSceneTicket,VK_ERROR_UNKNOWN,false);
    w.pendingSceneTicket={};
    w.pendingSceneRevision=0;
    w.pendingPrepMs=w.pendingTotalMb=0;
    w.pendingSceneLogged=false;
}

// The .fg3 crop around the request's geometry centre (radius 288*GIChunkRadius, +-320 z). False when the centre tile is missing.
bool loadGeometry(Worker& w,const nlvk::ProbeGi::Request& request,std::atomic<bool>& stop,
                  const NorthlightGI::SceneBuildCheck& current){
    using namespace NorthlightGI;
    const auto retireScene=[&]{
        discardPendingScene(w);
        if(w.gpuSceneGeneration&&w.dev&&w.dev->staticScene)
            w.dev->staticScene->retire(w.gpuSceneGeneration);
        w.gpuSceneGeneration=0;
    };
    if(request.backdrop){
        if(!w.haveGeometry||w.geometrySource.backdrop!=request.backdrop||w.geometrySource.map!=request.map){
            w.haveGeometry=false;
            w.preparedRays=0;
            w.relight.reset();w.visibility.reset();
            w.selection={};
            retireScene();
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
#if defined(_M_X64)||defined(__x86_64__)
    // Choose once per crop so a later GPU refusal cannot change surfaces mid-solve.
    const bool capable=request.fast&&w.dev&&w.dev->staticScene&&w.dev->rayQuery.supportsProbeSolve()&&
                       !w.dev->probeQueue.closed()&&!w.dev->probeQueue.faulted();
    const bool simplified=capable&&w.dev->probeQueue.hasQueue();
#endif
    if(!centre||!w.cache.build(files,NorthlightFiles::pathUtf8(root/"models"),request.map,low,high,geometry,error,admit,
                               request.fast,w.sources.provider(),revision,false,nullptr,{},current
#if defined(_M_X64)||defined(__x86_64__)
                               ,&selection,simplified
#endif
                               )||!current()||geometry.scene().triangles.empty())return false;
    // A retry can reuse the new geometry even if preparing its lighting throws.
    // Invalidate the old solve before publishing the replacement crop.
    w.haveGeometry=false;
    retireScene();
    w.preparedRays=0;
    w.relight.reset();w.visibility.reset();
    w.geometrySource=request;
    w.geometry=std::move(geometry);
    ++w.geometryRevision;
    selection.revision=w.geometryRevision;
    w.selection=std::move(selection);
#if defined(_M_X64)||defined(__x86_64__)
    w.captureMs=w.cache.stats().captureMs;
    w.convertMs=w.cache.stats().convertMs;
    if(capable&&!simplified){
        w.gpuRefusedRevision=w.geometryRevision;
        logf("GIRAYINDEX revision=%llu on the CPU: no compute queue registered",(unsigned long long)w.geometryRevision);
    }
#endif
    w.haveGeometry=true;
    return true;
}

constexpr unsigned GpuProbeBatchMinimum=96;
struct GpuBatchCounts {
    uint32_t offered=0,probes=0,supplied=0,discarded=0;
    uint32_t preservedHits=0;
    size_t peakPreservedBytes=0;
    bool prefetched=false;
    unsigned batchEndCursor=0;
    unsigned prefetchStartCursor=0;
    unsigned prefetchNextCursor=0;
    uint32_t prefetchProbes=0;
    std::vector<NorthlightGI::PreservedProbeHit> prefetchedPreserved;
};

using ProbeQueue=nlvk::GpuProbeQueue<Device>;

ProbeQueue::BatchRequest probeRequest(Worker& w,const nlvk::ProbeGi::Request& r){
    ProbeQueue::BatchRequest req{};
    req.map=r.map;
    req.deviceGeneration=w.dev->deviceGeneration;
    req.geometryRevision=w.geometryRevision;
    req.pass=w.staticPasses;
    req.epochs=w.relight.epochs();
    req.lighting=&w.prepared;
    req.rays=r.rays;
    req.reach=w.prepared.values().maxDistance;
    req.angular=w.prepared.values().aurora!=nullptr;
    req.shaderCode=gpu_probe_solve_comp_spv;
    req.shaderBytes=sizeof gpu_probe_solve_comp_spv;
    req.pipelineCache=w.dev->northlightPipelineCache;
    return req;
}

// Fine cells use a different grid spacing. Keep their answers out of the
// static relight cache and overlap the next eligible prefix with CPU visibility.
struct DetailGpuPipeline {
    Worker& w;
    const nlvk::ProbeGi::Request& r;
    bool& enabled;
    bool inFlight=false;
    uint32_t inFlightAccepted=0;
    uint64_t inFlightStartMs=0;
    uint64_t inFlightSceneGen=0;
    std::vector<NorthlightGI::ProbeGridKey> inFlightKeys;
    uint32_t accepted=0,supplied=0,cancelled=0,unused=0;
    uint64_t waitNs=0;
    const char* timeoutReason="none";

    DetailGpuPipeline(Worker& worker,const nlvk::ProbeGi::Request& req,bool& gpuEnabled)
        :w(worker),r(req),enabled(gpuEnabled){}
    DetailGpuPipeline(const DetailGpuPipeline&)=delete;
    ~DetailGpuPipeline(){
        cancelInFlight(true);
    }

    static const char* queueStateName(ProbeQueue::State s){
        switch(s){
        case ProbeQueue::State::Idle:return "idle";
        case ProbeQueue::State::Ready:return "ready";
        case ProbeQueue::State::Submitting:return "submitting";
        case ProbeQueue::State::Pending:return "pending";
        case ProbeQueue::State::Completed:return "completed";
        case ProbeQueue::State::Consumed:return "consumed";
        case ProbeQueue::State::Discarded:return "discarded";
        }
        return "unknown";
    }

    void cancelInFlight(bool countCancelled){
        if(!inFlight)return;
        if(w.dev&&w.dev->staticScene)
            w.dev->probeQueue.cancel(w.dev,*w.dev->staticScene);
        if(countCancelled)cancelled+=inFlightAccepted;
        unused+=inFlightAccepted;
        inFlight=false;
        inFlightAccepted=0;
        inFlightKeys.clear();
    }

    void logFaultIfNeeded(){
        if(w.dev&&w.dev->probeQueue.faulted()&&!w.gpuFaultLogged){
            logf("GIRAYTRACE off: revision=%llu %s",(unsigned long long)w.geometryRevision,w.dev->probeQueue.faultReason());
            w.gpuFaultLogged=true;
        }
    }

    bool enqueueRange(const NorthlightGI::DetailProbeVolume& volume,const std::vector<unsigned>& pending,
                      size_t offset,unsigned remainingBudget){
        using namespace NorthlightGI;
        if(!enabled||inFlight||offset>=pending.size())return false;
        const unsigned avail=unsigned(pending.size()-offset);
        const auto count=std::min({avail,remainingBudget,nlvk::gpu_probe::batchLimit(r.rays,true)});
        if(count<256)return false;
        auto& scene=*w.dev->staticScene;
        auto& queue=w.dev->probeQueue;
        auto req=probeRequest(w,r);
        req.sceneLease=scene.acquire(w.gpuSceneGeneration);
        if(!req.sceneLease){enabled=false;return false;}
        req.inputs.reserve(count);req.keys.reserve(count);
        for(unsigned j=0;j<count;++j){
            const auto key=volume.key(pending[pending.size()-1-offset-j]);
            req.keys.push_back(key);
            req.inputs.push_back({DetailProbeVolume::position(key),probeSeed(key)});
        }
        uint32_t batchAccepted=0;
        std::string reason;
        req.startNs=nlvk::FramePacing::nowNs();
        std::vector<ProbeGridKey> keysCopy(req.keys.begin(),req.keys.end());
        if(queue.enqueue(w.dev,scene,std::move(req),batchAccepted,reason)&&batchAccepted>0){
            keysCopy.resize(std::min<size_t>(keysCopy.size(),batchAccepted));
            inFlight=true;
            inFlightAccepted=batchAccepted;
            inFlightStartMs=GetTickCount64();
            inFlightSceneGen=w.gpuSceneGeneration;
            inFlightKeys=std::move(keysCopy);
            accepted+=batchAccepted;
            return true;
        }
        enabled=false;
        logFaultIfNeeded();
        return false;
    }

    template<class Cancel>
    bool nextBatch(const Cancel& cancel,const NorthlightGI::DetailProbeVolume& volume,
                   const std::vector<unsigned>& pending,unsigned budget,std::vector<NorthlightGI::Probe>& ready){
        using namespace NorthlightGI;
        // Verify identity, budget and scene generation before consuming an in-flight batch.
        if(inFlight){
            const bool validIdentity=inFlightSceneGen==w.gpuSceneGeneration&&
                budget>=inFlightAccepted&&pending.size()>=inFlightAccepted&&
                !inFlightKeys.empty()&&
                inFlightKeys.front()==volume.key(pending[pending.size()-1])&&
                inFlightKeys.back()==volume.key(pending[pending.size()-inFlightAccepted]);
            if(!validIdentity)cancelInFlight(false);
        }
        if(!inFlight){
            if(!enqueueRange(volume,pending,0,budget))return true;
        }
        auto& scene=*w.dev->staticScene;
        auto& queue=w.dev->probeQueue;
        using Status=ProbeQueue::PollResult::Status;
        const uint64_t pollBeginNs=nlvk::FramePacing::nowNs();
        for(;;){
            try {if(cancel()){waitNs+=nlvk::FramePacing::nowNs()-pollBeginNs;cancelInFlight(true);return false;}}
            catch(...){waitNs+=nlvk::FramePacing::nowNs()-pollBeginNs;cancelInFlight(true);throw;}
            const auto qState=queue.state();
            const bool pendingFence=qState==ProbeQueue::State::Pending;
            auto result=queue.poll(w.dev,scene,nlvk::FramePacing::nowNs(),pendingFence?2000000ull:0ull);
            if(result.status==Status::Ready&&result.answers.size()==inFlightAccepted){
                waitNs+=nlvk::FramePacing::nowNs()-pollBeginNs;
                ready.reserve(inFlightAccepted);
                for(const auto& a:result.answers)
                    ready.push_back(relightProbe(a.response,w.prepared,a.angular.get()));
                supplied+=inFlightAccepted;
                const unsigned readyCount=inFlightAccepted;
                inFlight=false;
                inFlightAccepted=0;
                inFlightKeys.clear();
                // Overlap the next eligible prefix with CPU visibility work for this ready block.
                if(enabled&&budget>readyCount)
                    enqueueRange(volume,pending,readyCount,budget-readyCount);
                return true;
            }
            if(result.status!=Status::Waiting)break;
            if(GetTickCount64()-inFlightStartMs>=250){
                timeoutReason=queueStateName(qState);
                waitNs+=nlvk::FramePacing::nowNs()-pollBeginNs;
                cancelInFlight(false);
                enabled=false;
                return true;
            }
            if(!pendingFence)queue.waitBriefly(std::chrono::milliseconds(2));
        }
        waitNs+=nlvk::FramePacing::nowNs()-pollBeginNs;
        inFlight=false;
        inFlightAccepted=0;
        inFlightKeys.clear();
        enabled=false;
        logFaultIfNeeded();
        return true; // finish this bank on the CPU
    }
};

// Prepare the GPU static scene (when needed) and dispatch a whole-probe GPU batch for misses starting at `cursor`.
// Pipelines the next GPU batch so the GPU submit/execute round-trip overlaps with CPU admission and visibility traces.
template<class Superseded,class Publish>
void dispatchGpuBatch(Worker& w,const nlvk::ProbeGi::Request& r,V origin,const std::vector<unsigned>& order,unsigned cursor,
                      Superseded&& superseded,Publish&& publishPartial,NorthlightGI::CompletedProbeBatch& completedBatch,
                      std::vector<nlvk::ProbeGi::TracedProbe>& traced,GpuBatchCounts& counts,
                      NorthlightGI::ProbeSolveTotals& totals,bool& cancelled,std::atomic<bool>& stop){
    using namespace NorthlightGI;
    if(r.backdrop||!w.dev||!w.dev->staticScene||!w.dev->rayQuery.supportsProbeSolve()){
        discardPendingScene(w);
        return;
    }
    if(w.dev->probeQueue.closed()){
        discardPendingScene(w);
        return;
    }
    const auto logFault=[&]{
        if(!w.gpuFaultLogged)logf("GIRAYTRACE off: revision=%llu %s",(unsigned long long)w.geometryRevision,w.dev->probeQueue.faultReason());
        w.gpuFaultLogged=true;
    };
    // A batch can also fail after its pass was cancelled, so the next pass reports it.
    if(w.dev->probeQueue.faulted()){discardPendingScene(w);logFault();return;}
    if(w.gpuRefusedRevision==w.geometryRevision){discardPendingScene(w);return;}
    if(!r.fast){
        // The older tree misses surfaces the GPU finds, so its probes would not match the other probe layers.
        discardPendingScene(w);
        logf("GIRAYINDEX revision=%llu on the CPU: GIFastBVH=0",(unsigned long long)w.geometryRevision);
        w.gpuRefusedRevision=w.geometryRevision;
        return;
    }
    const float reach=w.prepared.values().maxDistance;

    // While the active completedBatch still covers ahead of `cursor`, do not discard it or cancel a prefetched batch
    // just because a single probe was evicted from the direct-mapped relight cache (e.g. under aurora angular storage).
    if(cursor<counts.batchEndCursor)return;

    bool groupNeedsGpu=false;
    for(unsigned j=0;j<8&&cursor+j<order.size();++j){
        const Vec3 p=probeWindowPosition(origin,order[cursor+j]);
        ProbeGridKey key;
        if(!probeGridKey(p,key)||w.probeCache.contains(key))continue;
        const uint32_t seed=probeSeed(key);
        if(!w.relight.isMiss(key,p,r.rays,seed,reach))continue;
        if(completedBatch.find(key,p,r.rays,seed,reach))continue;
        groupNeedsGpu=true;
        break;
    }
    if(!groupNeedsGpu)return;

    auto& scene=*w.dev->staticScene;
    const auto collectMisses=[&](unsigned startCursor,std::vector<nlvk::gpu_probe::Input>& inputs,
                                 std::vector<ProbeGridKey>& keys,std::vector<unsigned>& missCursors,
                                 std::vector<PreservedProbeHit>& preserved,
                                 const std::vector<ProbeGridKey>* priorThreatKeys){
        inputs.clear();keys.clear();missCursors.clear();preserved.clear();
        const auto maxProbes=nlvk::gpu_probe::batchLimit(r.rays,counts.supplied!=0);
        if(totals.detailed&&totals.batch.hitCursor.empty())
            totals.batch.hitCursor.resize(probeLayout().atlasSize());
        if(startCursor>=order.size())return;
        const size_t cap=std::min<size_t>(maxProbes,order.size()-startCursor);
        inputs.reserve(cap);keys.reserve(cap);missCursors.reserve(cap);
        const size_t slotCount=w.relight.slotCount();
        const bool preserveCollisions=slotCount>0&&slotCount<probeLayout().atlasSize();
        const auto epochs=preserveCollisions?w.relight.epochs():ProbeRelightEpochs{};
        std::vector<uint8_t> threatened;
        if(preserveCollisions&&epochs.valid()){
            threatened.assign(slotCount,0);
            if(priorThreatKeys){
                for(const auto& k:*priorThreatKeys){
                    const size_t s=w.relight.slotFor(k);
                    if(s<slotCount)threatened[s]=1;
                }
            }
        }
        std::unordered_set<uint64_t> seen,seenPreserved;
        const auto packKey=[](ProbeGridKey k){
            return (uint64_t(uint32_t(k.x)&0x1fffffu)<<42)|(uint64_t(uint32_t(k.y)&0x1fffffu)<<21)|uint64_t(uint32_t(k.z)&0x1fffffu);
        };
        for(unsigned i=startCursor;i<order.size()&&inputs.size()<maxProbes;++i){
            const Vec3 p=probeWindowPosition(origin,order[i]);
            ProbeGridKey key;
            if(!probeGridKey(p,key)||w.probeCache.contains(key))continue;
            const uint32_t seed=probeSeed(key);
            const bool miss=w.relight.isMiss(key,p,r.rays,seed,reach);
            // A hit that later needs a CPU trace under this same batch was displaced.
            // Keep the cursor so lookahead beyond the accepted prefix cannot count.
            if(totals.detailed)totals.batch.hitCursor[probeAtlasIndex(key)]=miss?0:i+1;
            if(!miss){
                if(!threatened.empty()){
                    const size_t s=w.relight.slotFor(key);
                    if(s<threatened.size()&&threatened[s]&&
                       (preserved.size()+1)*sizeof(PreservedProbeHit)<=CompletedProbeBatch::MaxPreservedBytes&&
                       seenPreserved.insert(packKey(key)).second){
                        PreservedProbeHit hit{};
                        hit.cursor=i;hit.key=key;hit.position=p;hit.seed=seed;
                        hit.rays=r.rays;hit.reach=reach;hit.epochs=epochs;
                        if(w.relight.capturePreserved(key,p,w.prepared,r.rays,seed,epochs,hit.probe,hit.invalidGeometry))
                            preserved.push_back(std::move(hit));
                    }
                }
                continue;
            }
            if(completedBatch.find(key,p,r.rays,seed,reach))continue;
            if(!seen.insert(packKey(key)).second)continue;
            inputs.push_back({p,seed});
            keys.push_back(key);
            missCursors.push_back(i);
            if(!threatened.empty()){
                const size_t s=w.relight.slotFor(key);
                if(s<threatened.size())threatened[s]=1;
            }
        }
    };
    const auto trimPreserved=[](std::vector<PreservedProbeHit>& preserved,unsigned endCursor){
        preserved.erase(std::remove_if(preserved.begin(),preserved.end(),
            [endCursor](const PreservedProbeHit& h){return h.cursor>=endCursor;}),preserved.end());
    };

    bool hasBuild=false;
    unsigned batchNextCursor=cursor;
    uint32_t accepted=0;
    std::vector<PreservedProbeHit> activePreserved;
    if(counts.prefetched&&cursor<counts.prefetchStartCursor){
        w.dev->probeQueue.cancel(w.dev,scene);
        counts.prefetched=false;
        counts.prefetchStartCursor=counts.prefetchNextCursor=0;
        counts.prefetchProbes=0;
        counts.prefetchedPreserved.clear();
    }
    if(counts.prefetched){
        batchNextCursor=counts.prefetchNextCursor;
        accepted=counts.prefetchProbes;
        activePreserved=std::move(counts.prefetchedPreserved);
        counts.prefetchedPreserved.clear();
        counts.prefetched=false;
        counts.prefetchStartCursor=counts.prefetchNextCursor=0;
        counts.prefetchProbes=0;
    }else{
        auto lease=scene.acquire(w.gpuSceneGeneration);
        const bool havePublished=bool(lease);
        // Until this crop's scene is published, solve the nearest group of 8 on the CPU first.
        if(cursor==0&&!havePublished){
            if(totals.detailed)totals.batch.initial=true;
            return;
        }
        if(!w.dev->probeQueue.hasQueue())return;

        if(!havePublished&&(w.selection.reason!=StaticSelection::Ready||w.selection.revision!=w.geometryRevision||w.selection.models.empty())){
            discardPendingScene(w);
            logf("GIRAYINDEX revision=%llu on the CPU: static selection unavailable",(unsigned long long)w.geometryRevision);
            w.gpuRefusedRevision=w.geometryRevision;
            return;
        }

        std::vector<nlvk::gpu_probe::Input> inputs;
        std::vector<ProbeGridKey> keys;
        std::vector<unsigned> missCursors;
        collectMisses(cursor,inputs,keys,missCursors,activePreserved,nullptr);
        if(inputs.empty())return;
        // On a full probe window with a published scene, small miss tails finish faster on the CPU pool than a GPU submit round-trip.
        if(havePublished&&order.size()>=128&&inputs.size()<GpuProbeBatchMinimum){
            if(totals.detailed)totals.batch.tail=true;
            counts.batchEndCursor=unsigned(order.size());
            return;
        }

        // Wait for any detached ticket from a cancelled pass to finish before preparing a new one.
        if(w.dev->probeQueue.state()!=nlvk::GpuProbeQueue<Device>::State::Idle){
            const uint64_t reclaimNsStart=totals.detailed?nlvk::FramePacing::nowNs():0ull;
            const uint64_t reclaimStart=GetTickCount64();
            for(;;){
                const auto qState=w.dev->probeQueue.state();
                const uint64_t fenceTimeoutNs=(qState==nlvk::GpuProbeQueue<Device>::State::Pending)?2000000ull:0ull;
                const auto pollStart=nlvk::FramePacing::nowNs();
                if(w.dev->probeQueue.reclaim(w.dev,scene,false,fenceTimeoutNs))break;
                if(superseded()){
                    if(totals.detailed)totals.gpuReclaimNs+=nlvk::FramePacing::nowNs()-reclaimNsStart;
                    cancelled=true;
                    return;
                }
                if(w.dev->probeQueue.faulted())break;
                publishPartial();
                if(GetTickCount64()-reclaimStart>=1000){
                    if(totals.detailed)totals.gpuReclaimNs+=nlvk::FramePacing::nowNs()-reclaimNsStart;
                    logf("GIRAYINDEX revision=%llu on the CPU: previous GPU probe solve still in flight",(unsigned long long)w.geometryRevision);
                    w.gpuRefusedRevision=w.geometryRevision;
                    return;
                }
                if(fenceTimeoutNs==0ull||nlvk::FramePacing::nowNs()-pollStart<1000000ull)
                    w.dev->probeQueue.waitBriefly(std::chrono::milliseconds(2));
            }
            if(totals.detailed)totals.gpuReclaimNs+=nlvk::FramePacing::nowNs()-reclaimNsStart;
            if(w.dev->probeQueue.faulted()){discardPendingScene(w);logFault();return;}
        }

        auto req=probeRequest(w,r);
        nlvk::static_world::Ticket sceneTicket{};
        double prepMs=0,totalMb=0;
        bool sceneAlreadyLogged=false;
        if(!havePublished){
            if(w.pendingSceneTicket&&w.pendingSceneRevision==w.geometryRevision){
                sceneTicket=std::move(w.pendingSceneTicket);
                w.pendingSceneRevision=0;
                prepMs=w.pendingPrepMs;
                totalMb=w.pendingTotalMb;
                sceneAlreadyLogged=w.pendingSceneLogged;
                w.pendingPrepMs=w.pendingTotalMb=0;
                w.pendingSceneLogged=false;
            }else{
                discardPendingScene(w);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
                if(const char* fixture=getenv("NORTHLIGHT_TEST_RAY_QUERY");fixture&&!std::strcmp(fixture,"no-budget"))
                    scene.budget().cap=0;
#endif
                const nlvk::static_world::Sources sources{
                    w.sources.provider(),
                    [&](const std::string& path){return w.sources.findIdentity(path);},
                    [&](uint64_t bytes){return !stop.load(std::memory_order_relaxed)&&bytes<=96u*1024u*1024u;}
                };
                nlvk::static_world::PrepareTimes phases;
                const nlvk::static_world::Request<StaticSelection> sceneReq{
                    w.selection.map,
                    {{w.selection.low.x,w.selection.low.y,w.selection.low.z},{w.selection.high.x,w.selection.high.y,w.selection.high.z}},
                    w.geometryRevision,
                    w.selection,
                    true,
                    sources,totals.detailed?&phases:nullptr
                };
                const auto start=nlvk::FramePacing::nowNs();
                sceneTicket=scene.prepare(sceneReq);
                prepMs=double(nlvk::FramePacing::nowNs()-start)/1e6;
                if(!sceneTicket){
                    logf("GIRAYINDEX revision=%llu on the CPU: %s",(unsigned long long)w.geometryRevision,sceneTicket.reason.c_str());
                    w.gpuRefusedRevision=w.geometryRevision;
                    return;
                }
                if(totals.detailed)
                    logf("GIPREP revision=%llu pass=%llu total=%.3fms placements=%.3fms lookup=%.3fms resolve=%.3fms scan=%.3fms load=%.3fms pack=%.3fms "
                         "reserve=%.3fms copy=%.3fms blas=%.3fms instances=%.3fms tlas=%.3fms",
                         (unsigned long long)w.geometryRevision,(unsigned long long)w.staticPasses,prepMs,
                         phases.placements,phases.lookup,phases.resolve,phases.scan,phases.load,phases.pack,
                         phases.reserve,phases.copy,phases.bottom,phases.instances,phases.top);
                w.gpuSceneGeneration=sceneTicket.generation;
                totalMb=double(scene.budget().used)/1048576.;
                // Keep the prepared scene across same-revision cancellations instead of rebuilding it on the next request.
                if(superseded()){
                    if(!stop.load(std::memory_order_relaxed)){
                        w.pendingSceneTicket=std::move(sceneTicket);
                        w.pendingSceneRevision=w.geometryRevision;
                        w.pendingPrepMs=prepMs;
                        w.pendingTotalMb=totalMb;
                        w.pendingSceneLogged=false;
                    }else{
                        scene.complete(sceneTicket,VK_ERROR_UNKNOWN,false);
                    }
                    cancelled=true;
                    return;
                }
            }
        }
        const uint32_t built=sceneTicket.blasBuilds,reused=sceneTicket.blasReuses,instances=sceneTicket.instances;

        req.inputs=std::move(inputs);
        req.keys=std::move(keys);
        req.hasBuild=!havePublished;
        req.sceneTicket=std::move(sceneTicket);
        req.sceneLease=std::move(lease);
        req.startNs=nlvk::FramePacing::nowNs();

        std::string enqueueErr;
        double recordMs=0;
        if(!w.dev->probeQueue.enqueue(w.dev,scene,std::move(req),accepted,enqueueErr,&recordMs)){
            if(w.dev->probeQueue.faulted())logFault();
            else logf("GIRAYINDEX revision=%llu on the CPU: %s",(unsigned long long)w.geometryRevision,enqueueErr.c_str());
            w.gpuRefusedRevision=w.geometryRevision;
            return;
        }
        batchNextCursor=(accepted&&accepted<=missCursors.size())?(missCursors[accepted-1]+1):unsigned(order.size());
        trimPreserved(activePreserved,batchNextCursor);
        if(!havePublished&&!sceneAlreadyLogged){
            // A revision can be prepared more than once, so its crop's share goes into the first line only.
            logf("GIRAYINDEX revision=%llu prepared built=%u reused=%u instances=%u total=%.1f MB in %.1f ms capture=%.3f convert=%.3f record=%.3f ms",
                 (unsigned long long)w.geometryRevision,built,reused,instances,totalMb,prepMs,w.captureMs,w.convertMs,recordMs);
            w.captureMs=w.convertMs=0;
        }
        hasBuild=!havePublished;
        ++counts.offered;
        counts.probes+=accepted;
    }

    const uint64_t waitStart=GetTickCount64();
    for(;;){
        if(superseded()){
            nlvk::static_world::Ticket rescued{};
            const bool wantRescue=hasBuild&&!stop.load(std::memory_order_relaxed);
            w.dev->probeQueue.cancel(w.dev,scene,wantRescue?&rescued:nullptr);
            if(rescued){
                w.pendingSceneTicket=std::move(rescued);
                w.pendingSceneRevision=w.geometryRevision;
                w.pendingSceneLogged=true;
            }
            cancelled=true;
            return;
        }
        publishPartial();
        const auto qState=w.dev->probeQueue.state();
        const uint64_t fenceTimeoutNs=(qState==nlvk::GpuProbeQueue<Device>::State::Pending)?2000000ull:0ull;
        const auto pollStart=nlvk::FramePacing::nowNs();
        auto res=w.dev->probeQueue.poll(w.dev,scene,nlvk::FramePacing::nowNs(),fenceTimeoutNs);
        using Status=typename nlvk::GpuProbeQueue<Device>::PollResult::Status;
        if(res.status==Status::Ready){
            if(totals.detailed)totals.addGpuTiming(res.submitWaitNs,res.gpuWaitNs,res.decodeNs);
            std::vector<CompletedProbe> batch;
            batch.reserve(res.answers.size());
            for(size_t i=0;i<res.answers.size();++i){
                CompletedProbe cp{};
                cp.key=res.keys[i];
                cp.position=res.answers[i].key.position;
                cp.seed=res.answers[i].key.seed;
                cp.rays=res.rays;
                cp.reach=res.reach;
                cp.epochs=res.epochs;
                cp.response=res.answers[i].response;
                if(res.answers[i].angular)cp.angular=*res.answers[i].angular;
                if(cp.response.fixed.valid&&traced.size()<16)traced.push_back({w.staticPasses,cp.position,res.rays});
                batch.push_back(std::move(cp));
            }
            counts.preservedHits+=uint32_t(activePreserved.size());
            completedBatch=CompletedProbeBatch(std::move(batch),++w.gpuBatchSerial,res.elapsedNs,std::move(activePreserved));
            counts.peakPreservedBytes=std::max(counts.peakPreservedBytes,completedBatch.preservedBytes());
            counts.supplied+=uint32_t(res.answers.size());
            counts.batchEndCursor=batchNextCursor;
            if(totals.detailed){totals.batch.begin=cursor;totals.batch.end=batchNextCursor;}

            // Pipeline the next batch so GPU submit/execution overlaps with CPU admission and localVisibility traces.
            if(!superseded()&&!stop.load(std::memory_order_relaxed)&&batchNextCursor<order.size()){
                if(auto nextLease=scene.acquire(w.gpuSceneGeneration)){
                    std::vector<nlvk::gpu_probe::Input> nextInputs;
                    std::vector<ProbeGridKey> nextKeys;
                    std::vector<unsigned> nextMissCursors;
                    std::vector<PreservedProbeHit> nextPreserved;
                    collectMisses(batchNextCursor,nextInputs,nextKeys,nextMissCursors,nextPreserved,&res.keys);
                    const unsigned minNext=order.size()>=128?GpuProbeBatchMinimum:1u;
                    if(nextInputs.size()>=minNext){
                        auto nextReq=probeRequest(w,r);
                        nextReq.inputs=std::move(nextInputs);
                        nextReq.keys=std::move(nextKeys);
                        nextReq.sceneLease=std::move(nextLease);
                        nextReq.startNs=nlvk::FramePacing::nowNs();
                        uint32_t nextAccepted=0;
                        std::string nextErr;
                        if(w.dev->probeQueue.enqueue(w.dev,scene,std::move(nextReq),nextAccepted,nextErr)){
                            ++counts.offered;
                            counts.probes+=nextAccepted;
                            counts.prefetched=true;
                            counts.prefetchStartCursor=batchNextCursor;
                            counts.prefetchNextCursor=(nextAccepted&&nextAccepted<=nextMissCursors.size())?(nextMissCursors[nextAccepted-1]+1):unsigned(order.size());
                            counts.prefetchProbes=nextAccepted;
                            trimPreserved(nextPreserved,counts.prefetchNextCursor);
                            counts.prefetchedPreserved=std::move(nextPreserved);
                        }else if(w.dev->probeQueue.faulted()){
                            logFault();
                        }
                    }
                }
            }
            return;
        }
        if(res.status==Status::Failed){
            counts.discarded+=accepted;
            if(res.permanentFault)logFault();
            else logf("GIRAYINDEX revision=%llu on the CPU: %s",(unsigned long long)w.geometryRevision,res.reason.c_str());
            w.gpuRefusedRevision=w.geometryRevision;
            return;
        }
        if(res.status==Status::Detached){
            counts.discarded+=accepted;
            return;
        }
        if(GetTickCount64()-waitStart>=1000){
            w.dev->probeQueue.cancel(w.dev,scene);
            counts.discarded+=accepted;
            logf("GIRAYINDEX revision=%llu on the CPU: GPU probe solve timed out after 1000 ms",(unsigned long long)w.geometryRevision);
            w.gpuRefusedRevision=w.geometryRevision;
            return;
        }
        if(fenceTimeoutNs==0ull||nlvk::FramePacing::nowNs()-pollStart<1000000ull)
            w.dev->probeQueue.waitBriefly(std::chrono::milliseconds(2));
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
    CompletedProbeBatch completedBatch;
    StaticProbeSolve<decltype(w.relight)> solveStatic{w.relight,w.visibility,geometry,w.prepared,r.rays};
    solveStatic.completed=&completedBatch;
    const auto order=probeSolveOrder(r.centre);
    ++w.staticPasses;
    GpuBatchCounts batchCounts{};
    uint64_t lastPublish=started;
    bool cancelled=false;
    ProbeSolveTotals totals;
    if(r.measure.id){
        totals.detailed=NorthlightDiagnostics::enabled();
        solveStatic.solveMeasure=&totals;
    }
    uint64_t firstStart=0,firstNs=0;
    const auto passStart=nlvk::FramePacing::nowNs();
    const auto report=[&](const char* outcome){
        if(!r.measure.id)return;
        const unsigned long long tracedCount=totals.traced();
        const auto average=[&](unsigned i){return totals.probes[i]?double(totals.solveNs[i])/1e6/double(totals.probes[i]):0.;};
        if(totals.detailed){
            logf("LOCALPROBEGI measure %s %s%s new=%u traced=%llu relit=%llu gpuProbes=%llu gpuBatches=%llu gpu=%.1fms pass=%.1fms "
                 "timed probes=%llu solve=%.3fms per probe, control probes=%llu solve=%.3fms per probe, "
                 "cancellations=%u geometryReplacements=%u reclaim=%.1fms submitWait=%.1fms gpuWait=%.1fms decode=%.1fms vis=%.1fms",
                 nlvk::measureIds(r.measure.id,tag).c_str(),outcome,newProbes?"":" (cache reuse only)",newProbes,tracedCount,
                 (unsigned long long)(newProbes>tracedCount?newProbes-tracedCount:0),
                 (unsigned long long)totals.gpuProbes.load(),(unsigned long long)totals.gpuBatches.load(),
                 double(totals.gpuNs.load())/1e6,
                 double(nlvk::FramePacing::nowNs()-passStart)/1e6,(unsigned long long)totals.probes[1].load(),average(1),
                 (unsigned long long)totals.probes[0].load(),average(0),w.cancellations,unsigned(w.geometryRevision-1),
                 double(totals.gpuReclaimNs.load())/1e6,double(totals.gpuSubmitWaitNs.load())/1e6,
                 double(totals.gpuWaitNs.load())/1e6,double(totals.gpuDecodeNs.load())/1e6,double(totals.gpuVisNs.load())/1e6);
            logf("GICACHE %s pass=%llu angular=%u initialCpu=%llu initialGroup=%.3fms tailCpu=%llu lostHits=%llu lostCpu=%.3fms",
                 nlvk::measureIds(r.measure.id,tag).c_str(),(unsigned long long)w.staticPasses,unsigned(w.prepared.values().aurora!=nullptr),
                 (unsigned long long)totals.batch.initialCpu.load(),double(firstNs)/1e6,(unsigned long long)totals.batch.tailCpu.load(),
                 (unsigned long long)totals.batch.lostHits.load(),double(totals.batch.lostHitNs.load())/1e6);
        }else{
            logf("LOCALPROBEGI measure %s %s%s new=%u traced=%llu relit=%llu gpuProbes=%llu gpuBatches=%llu gpu=%.1fms pass=%.1fms "
                 "timed probes=%llu solve=%.3fms per probe, control probes=%llu solve=%.3fms per probe, "
                 "cancellations=%u geometryReplacements=%u",
                 nlvk::measureIds(r.measure.id,tag).c_str(),outcome,newProbes?"":" (cache reuse only)",newProbes,tracedCount,
                 (unsigned long long)(newProbes>tracedCount?newProbes-tracedCount:0),
                 (unsigned long long)totals.gpuProbes.load(),(unsigned long long)totals.gpuBatches.load(),
                 double(totals.gpuNs.load())/1e6,
                 double(nlvk::FramePacing::nowNs()-passStart)/1e6,(unsigned long long)totals.probes[1].load(),average(1),
                 (unsigned long long)totals.probes[0].load(),average(0),w.cancellations,unsigned(w.geometryRevision-1));
        }
    };
    const auto publishPartial=[&]{
        if(const auto now=GetTickCount64();now-lastPublish>=250){publish(false,w.coarse.atlas(r.map));lastPublish=now;}
    };
    solveProbePass(w.pool.get(),w.probeCache,origin,order,solveStatic,
        [&](unsigned cursor){
            if(firstStart){
                firstNs=probeMeasureNs()-firstStart;
                totals.batch.initial=false;
                firstStart=0;
            }
            totals.timing.store((cursor/8)%2==0,std::memory_order_relaxed);
            if(superseded()){cancelled=true;return false;}
            publishPartial();
            dispatchGpuBatch(w,r,origin,order,cursor,superseded,publishPartial,completedBatch,traced,batchCounts,totals,cancelled,stop);
            if(cancelled)return false;
            if(totals.batch.initial)firstStart=probeMeasureNs();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            // Room for a few frames per batch, however fast this CPU is.
            static const unsigned groupMs=[]{const char* v=getenv("NORTHLIGHT_TEST_PROBE_GROUP_MS");return v?unsigned(std::atoi(v)):0u;}();
            if(groupMs&&cursor<1024)std::this_thread::sleep_for(std::chrono::milliseconds(groupMs));
#endif
            return true;
        },
        [](Vec3){},   // a window position outside the grid has no probe: skipped
        [&](bool cached,bool valid){
            if(!cached)++newProbes;
            if(valid){++validCount;if(!cached)++tag.solved;}
        });
    if(firstStart)firstNs=probeMeasureNs()-firstStart;
    if(batchCounts.prefetched&&w.dev&&w.dev->staticScene){
        w.dev->probeQueue.cancel(w.dev,*w.dev->staticScene);
        batchCounts.prefetched=false;
    }
    if(batchCounts.offered){
        logf("GIRAYBATCH pass=%llu offered=%u probes=%u supplied=%u discarded=%u preserved=%u preservedPeakKB=%.1f",
             (unsigned long long)w.staticPasses,batchCounts.offered,batchCounts.probes,batchCounts.supplied,
             batchCounts.discarded,batchCounts.preservedHits,double(batchCounts.peakPreservedBytes)/1024.0);
        if(totals.detailed&&w.dev){
            const auto qs=w.dev->probeQueue.queueStats();
            logf("GIRAYQUEUE pass=%llu fetched=%u submitted=%u answered=%u discarded=%u "
                 "submitWaitAvg=%.3fms submitWaitMax=%.3fms submitBuckets=%u,%u,%u,%u,%u,%u "
                 "gpuWaitAvg=%.3fms gpuWaitMax=%.3fms gpuBuckets=%u,%u,%u,%u,%u,%u",
                 (unsigned long long)w.staticPasses,qs.fetchedQueues,qs.submitted,qs.answered,qs.discarded,
                 qs.submitWait.avgMs(),qs.submitWait.maxMs(),
                 qs.submitWait.buckets[0],qs.submitWait.buckets[1],qs.submitWait.buckets[2],
                 qs.submitWait.buckets[3],qs.submitWait.buckets[4],qs.submitWait.buckets[5],
                 qs.gpuWait.avgMs(),qs.gpuWait.maxMs(),
                 qs.gpuWait.buckets[0],qs.gpuWait.buckets[1],qs.gpuWait.buckets[2],
                 qs.gpuWait.buckets[3],qs.gpuWait.buckets[4],qs.gpuWait.buckets[5]);
        }
    }
    w.lastDynMs=w.lastDetailMs=0;
    if(cancelled){++w.cancellations;report("cancelled");publish(false,w.coarse.atlas(r.map));remember();return true;}   // the caches keep what was solved
    report("static pass done");
    // The static pass is complete: solve the moving correction (D3D9's final apply). An actor change cancels it, not the static pass.
    corrected=w.probeCache.atlas();
    unsigned dynamicReused=0,dynamicSolved=0;
    MovingProbeGroup moving(geometry,w.actorBvh.get(),w.prepared,r.rays,w.generation,w.moving,w.pool.get());
    const bool diagTiming=NorthlightDiagnostics::enabled();
    const bool postStats=diagTiming&&totals.detailed;
    DynamicProbeLayer::ApplyStats actor;
    const auto pathsBefore=w.moving;
    const uint64_t dynStart=diagTiming?nlvk::FramePacing::nowNs():0ull;
    const bool applied=w.dynamic.apply(corrected,std::ref(moving),
        [&]{
            std::lock_guard<std::mutex> lock(gi.mutex);
            return gi.stopping||(gi.pending&&(!gi.request.sameSolve(r)||gi.request.actorHash!=r.actorHash));
        },
        dynamicReused,dynamicSolved,DynamicSolveBudget,postStats?&actor:nullptr);
    if(diagTiming)w.lastDynMs=double(nlvk::FramePacing::nowNs()-dynStart)/1e6;
    if(postStats)
        logf("GIACTOR pass=%llu applied=%u bounds=%u candidates=%u selected=%u reused=%u solved=%u selection=%.3fms total=%.3fms "
             "recorded=%llu replayed=%llu retraced=%llu",
             (unsigned long long)w.staticPasses,unsigned(applied),actor.bounds,actor.candidates,actor.selected,dynamicReused,dynamicSolved,
             actor.selectionMs,w.lastDynMs,(unsigned long long)(w.moving.recorded-pathsBefore.recorded),
             (unsigned long long)(w.moving.replayed-pathsBefore.replayed),(unsigned long long)(w.moving.retraced-pathsBefore.retraced));
    if(!applied){publish(false,w.coarse.atlas(r.map));remember();return true;}   // the newer request solves the corrections it needs
    haveCorrected=true;
    DetailProbeLayer::RefineStats detail;
    const uint64_t detailStart=diagTiming?nlvk::FramePacing::nowNs():0ull;
    bool gpuDetail=order.size()>=128&&r.fast&&!r.backdrop&&w.dev&&w.dev->staticScene&&w.gpuSceneGeneration&&
                   w.gpuRefusedRevision!=w.geometryRevision&&w.dev->probeQueue.usable(w.dev);
    const auto refineStart=GetTickCount64();
    bool early=gpuDetail&&newProbes&&tag.solved&&lastPublish==started;
    const auto cancelDetail=[&]{
        if(superseded())return true;
        if(early&&GetTickCount64()-refineStart>=16){
            early=false;
            publish(false,w.coarse.atlas(r.map));
        }
        return false;
    };
    DetailGpuPipeline detailPipe(w,r,gpuDetail);
    const auto batch=[&](const auto& volume,const auto& pending,unsigned budget,auto& ready){
        return detailPipe.nextBatch(cancelDetail,volume,pending,budget,ready);
    };
    w.detail.refine(r.camera,w.generation,r.map,w.pool.get(),geometry,w.prepared,r.rays,cancelDetail,
                    DetailProbeVolume::Count,postStats?&detail:nullptr,batch);
    detailPipe.cancelInFlight(true);
    if(diagTiming)w.lastDetailMs=double(nlvk::FramePacing::nowNs()-detailStart)/1e6;
    if(postStats)
        logf("GIDETAIL pass=%llu checks=%u reused=%u solved=%u remaining=%u begin=%.3fms total=%.3fms gpu=%u "
             "accepted=%u consumed=%u unused=%u cancelled=%u wait=%.3fms vis=%.3fms timeout=%s",
             (unsigned long long)w.staticPasses,detail.checks,detail.reused,detail.solved,detail.remaining,
             detail.beginMs,w.lastDetailMs,detailPipe.supplied,detailPipe.accepted,detail.gpuConsumed,
             detail.gpuUnused+detailPipe.unused,detailPipe.cancelled,double(detailPipe.waitNs)/1e6,
             detail.visibilityMs,detailPipe.timeoutReason);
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
        if(NorthlightDiagnostics::enabled())logf("LOCALPROBEGI solve %s in %.1f ms map=%s threads=%u dyn=%.1fms detail=%.1fms",ok?"finished":"needs retry",double(nlvk::FramePacing::nowNs()-solveStart)/1e6,
             request.map.c_str(),request.threads,worker?worker->lastDynMs:0.,worker?worker->lastDetailMs:0.);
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
void probeQueueOnSubmit(Device* dev,VkQueue queue,VkResult submitted){
    if(submitted!=VK_SUCCESS)return;
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    dev->probeQueue.onSubmit(dev,queue,submitted);
}

template<class HasCommand> void probeAtlasOnSubmit(Device* dev,const HasCommand& hasCommand,VkResult submitted){
    if(submitted!=VK_SUCCESS)return;
    std::lock_guard<std::mutex> guard(hostLock);
    dev->probeGi.atlas.onSubmit(hasCommand,dev->host.worldQueues.shared());
}

void probeQueueFree(Device* dev){
    const auto counts=dev->probeQueue.drain(dev,dev->staticScene.get());
    if(counts.submitted)logf("GIRAYTRACE ended builds=%u submitted=%u answered=%u",counts.builds,counts.submitted,counts.answered);
    if(dev->staticScene){
        dev->staticScene->drain();
        dev->staticScene.reset();
    }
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
    constexpr VkMemoryPropertyFlags coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,coherent|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if(memory.memoryTypeIndex==~0u)memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,coherent);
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

float probeGiSeconds(){
    static const uint64_t start=GetTickCount64();
    return nlvk::probeSeconds(GetTickCount64(),start);
}

ProbeGiFrame probeGiFrame(Device* dev,VkCommandBuffer cb,const nlvk::FrameState& state,const nlvk::AoSettings& settings,float now){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    ProbeGiFrame frame;
    if(!settings.gi.on)return frame;
    nlvk::PacingScope frameTime(framePacing,nlvk::FramePacing::GiFrame);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The fixture renders a handful of frames: let the first solve of the requested window finish so they see its probes.
    // Do not block the render thread while ray-query GPU solving is active, or vkQueueSubmit cannot claim the batch.
    if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");pose&&(!std::strcmp(pose,"local-probe-gi")||!std::strcmp(pose,"static-sun-actor"))&&
       !(dev->rayQuery.supportsProbeSolve()&&settings.gi.fastBvh)){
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
        logf("GIRAYLIT pass=%llu probe=%.0f,%.0f,%.0f gpuRays=%u uploaded=%llu drawn=%llu",(unsigned long long)a.traced.pass,p.x,p.y,p.z,
             a.traced.gpuRays,(unsigned long long)a.traced.serial,(unsigned long long)a.publication.serial);
    }
    return frame;
}
