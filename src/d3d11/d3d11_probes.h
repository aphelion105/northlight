#pragma once
#include "gi_solve_pool.h"
#include "moving_probe_group.h"
#include "replay_worker_budget.h"
#include "d3d11_probe_atlas.h"
#include "d3d11_probe_lights.h"
#include "scene_source_cache.h"
#include "scene_coverage.h"
#include "world_dynamic_probes.h"
#include "quality_settings.h"
#include "../world/receiver_light_bank.h"
#include "utf8_path.h"
#include <future>

namespace nl11 {
class Probes {
    using V=NorthlightGI::Vec3;
public:
    struct GeometryPublication {
        uint64_t id=0,triangles=0,reusedTriangles=0,retainedBytes=0;
        V center;
        double buildMs=0,bvhMs=0;
        unsigned atlasSize=0;
        bool prioritized=false;
    };
private:
    struct StaticInput {
        std::string map;
        V eye,direction,direct,ambient;
        bool differsFrom(const char* scene,const StaticInput& other) const {
            auto changed=[](V a,V b,float limit){return dot(a-b,a-b)>limit*limit;};
            return map!=scene || changed(eye,other.eye,8) || changed(direction,other.direction,.025f) ||
                changed(direct,other.direct,.04f) || changed(ambient,other.ambient,.04f);
        }
    };
    struct Request : StaticInput {
        std::vector<NorthlightGI::PointLight> points;
        std::shared_ptr<const NorthlightGI::BVH> captured;
        std::shared_ptr<const NorthlightGI::BVH> moving;
        std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora;
    };
    // Match the static rebuild thresholds. Poses and angular relights can
    // change every frame and must not defeat backoff or pin a failed bank.
    static constexpr ULONGLONG RetryMs=5000;
    struct Retry {
        StaticInput input;
        std::weak_ptr<const NorthlightGI::BVH> captured;
        bool angular=false;
        ULONGLONG until=0;
        void defer(Request&& r,ULONGLONG now) {
            captured=r.captured; angular=bool(r.aurora);
            input=std::move(r); until=now+RetryMs;
        }
        bool blocks(const char* scene,const Request& r,ULONGLONG now) const {
            return now<until && !input.differsFrom(scene,r) && angular==bool(r.aurora) &&
                !captured.owner_before(r.captured) && !r.captured.owner_before(captured);
        }
    };
    struct Bank {
        Request request;
        std::shared_ptr<const NorthlightGI::BVH> geometry;
        GeometryPublication geometryBuild;
        unsigned size=0;
        unsigned movingProbes=0;
        ProbeTextures::Layers layers;
        std::shared_ptr<const NorthlightGI::DetailProbeVolume> detail;
        NorthlightGI::ProbeAtlasDelta delta;
    };
    std::filesystem::path root;
    NorthlightQuality::Settings settings;
    const NorthlightJobs::WorkerBudget budget;
    // At most one solve future owns the pool. acquire() joins it before
    // another submission and the destructor joins it before freeing helpers.
    std::unique_ptr<NorthlightGI::SolvePool> pool;
    bool poolInitialized=false;
    template<class Work> void solveSlots(size_t count,const Work& work) {
        if (pool) pool->run(count,work);
        else for (size_t i=0;i<count;++i) work(i);
    }
    static constexpr size_t MiB=1024u*1024u;
    NorthlightGI::SceneSourceCache sources;
    NorthlightGI::LocalSceneCache cache;
    ProbeLights lights;
    std::shared_ptr<const NorthlightGI::BVH> geometry,residentGeometry;
    std::string geometryMap;
    V geometryCenter;
    uint64_t geometrySerial=0;
    GeometryPublication currentGeometryBuild,publishedGeometryBuild;
    Request submitted,resident,staticRequest;
    Bank staticBank;
    std::array<std::vector<NorthlightGI::ProbeResponse>,NorthlightGI::ProbeCascadeCount> responses;
    std::array<std::vector<NorthlightGI::AngularSkyResponse>,NorthlightGI::ProbeCascadeCount> angularResponses;
    NorthlightGI::DynamicProbeLayer dynamic;
    uint64_t generation=0;
    NorthlightGI::DetailProbeLayer detailProbes;
    unsigned residentMoving=0;
    std::atomic<bool> stop{false};
    std::future<Bank> pending;
    bool obsolete=false;
    Retry retry;
    std::weak_ptr<const NorthlightGI::DetailProbeVolume> failedDetail;
    ULONGLONG detailRetryAt=0,startedAt=GetTickCount64();
    ProbeTextures atlas;

    void publishDetail(ID3D11Device *d,const std::shared_ptr<const NorthlightGI::DetailProbeVolume>& detail,
                       float seconds,ULONGLONG now) {
        if (detail && now<detailRetryAt && detail==failedDetail.lock()) return;
        if (atlas.uploadDetail(d,detail,seconds)) {
            failedDetail.reset(); detailRetryAt=0;
        } else {
            failedDetail=detail; detailRetryAt=now+RetryMs;
        }
    }

    bool load(const Request &r) {
        using namespace NorthlightGI;
        if (r.captured) {
            currentGeometryBuild={};
            geometryMap=r.map; geometry=r.captured; geometryCenter=r.eye;
            lights.captured(r.points);
            return true;
        }
        if (currentGeometryBuild.id && geometryMap==r.map && dot(r.eye-geometryCenter,r.eye-geometryCenter)<64*64) return true;
        float radius=NorthlightQuality::giGeometryRadius(settings);
        V extent(radius,radius,320),lo=r.eye-extent,hi=r.eye+extent;
        auto tile=[](float v){return int(std::floor((NorthlightRegionalFog::WorldZero-v)/NorthlightRegionalFog::TileSize));};
        std::vector<std::string> tiles;
        std::error_code ec;
        for (int y=tile(hi.x);y<=tile(lo.x);++y) for (int x=tile(hi.y);x<=tile(lo.y);++x) {
            auto path=root/r.map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
            if (std::filesystem::is_regular_file(path,ec)) tiles.push_back(NorthlightFiles::pathUtf8(path));
        }
        std::string error;
        BVH next;
        if (tiles.empty()) return false;
        SceneSourceProvider provider;
        SceneSourceRevision revision;
        const bool fast=settings.giFastBVH!=0;
        if (fast) {
            provider=sources.provider();
            revision=[this](const std::string &path){return sources.findIdentity(path);};
        }
        NorthlightJobs::GeometrySahScope lanes(budget.geometryBuildLanes);
        if (!cache.build(tiles,NorthlightFiles::pathUtf8(root/"models"),r.map,lo,hi,next,error,
            [this](uint64_t){return !stop.load();},fast,provider,revision,false,nullptr,{},
            [this]{return !stop.load();}) || stop.load()) return false;
        // A throw while replacing the worker's lights or BVH must not leave
        // the prior world's cache hit eligible for a partially replaced scene.
        currentGeometryBuild={};
        if (settings.giStrength) lights.world(r.map,r.eye);
        geometry=std::make_shared<BVH>(std::move(next)); geometryMap=r.map; geometryCenter=r.eye;
        const auto &stats=cache.stats();
        currentGeometryBuild={++geometrySerial,geometry->triangleCount(),stats.blasTrianglesReused+stats.chunkTrianglesReused,
                              stats.retainedBytes+sources.liveBytes(),geometryCenter,stats.totalMs,stats.bvhMs,0,fast};
        return true;
    }

    Bank solveStatic(Request r) {
        using namespace NorthlightGI;
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Bank result;
        result.request=r;
        if (!load(r) || stop.load()) return result;
        result.geometry=geometry;
        result.geometryBuild=currentGeometryBuild;
        if (!settings.giStrength) return result;
        const auto &prepared=lights.begin(r.direction,r.direct,r.ambient,settings.giBounces,r.aurora);
        const auto layout=probeLayoutFor(NorthlightQuality::giProbeGrid(settings));
        const unsigned n=layout.atlas;
        const float radius=NorthlightQuality::giGeometryRadius(settings);
        if (!poolInitialized) {
            pool=makeSolvePool(budget.solverThreads);
            poolInitialized=true;
        }
        for (unsigned level=0;level<result.layers.size() && !stop.load();++level) {
            auto &layer=result.layers[level];
            layer.resize(layout.atlasSize());
            responses[level].clear();angularResponses[level].clear();
            if(r.aurora) {responses[level].resize(layout.atlasSize());angularResponses[level].resize(layout.atlasSize());}
            const float spacing=8.f*(level?CoarseProbeScale:1.f);
            const int ox=int(std::floor(r.eye.x/spacing))-int(layout.n/2)+1;
            const int oy=int(std::floor(r.eye.y/spacing))-int(layout.n/2)+1;
            const int oz=int(std::floor(r.eye.z/spacing))-int(layout.nz/2)+1;
            solveSlots(layout.count(),[&](size_t i){
                if (stop.load(std::memory_order_relaxed)) return;
                ProbeGridKey key{ox+int(i%layout.n),oy+int(i/layout.n%layout.n),oz+int(i/(layout.n*layout.n))};
                V position(key.x*spacing,key.y*spacing,key.z*spacing);
                if (level && !coarseProbeSupported(position,geometryCenter,radius)) return;
                auto wrap=[n](int k){int v=k%int(n);return unsigned(v<0?v+int(n):v);};
                const auto index=wrap(key.x)+wrap(key.y)*n+wrap(key.z)*n*n;
                auto &slot=layer[index];
                slot.key=key; slot.occupied=true;
                if(r.aurora) slot.probe=solveProbeResponse(*geometry,position,prepared,
                    level?std::max(8u,settings.giRays/4):settings.giRays,probeSeed(key)^(level?0x9e3779b9u:0u),
                    responses[level][index],&angularResponses[level][index]);
                else slot.probe=level?solveCoarseRadiance(*geometry,key,position,prepared,settings.giRays):
                    solveProbePrepared(*geometry,position,prepared,settings.giRays,probeSeed(key));
            });
        }
        if (!stop.load() && !r.aurora)
            result.detail=detailProbes.refine(r.eye,generation+1,r.map,pool.get(),*geometry,prepared,settings.giRays,
                [&]{return stop.load();},DetailProbeVolume::Count);
        if (!stop.load()) result.size=n;
        return result;
    }
    Bank solve(const Request& r,bool rebuildStatic) {
        auto result=solveLayers(r,rebuildStatic);
        if(result.size)atlas.compare(result.delta,r.map,result.layers);
        return result;
    }
    Bank solveLayers(const Request& r,bool rebuildStatic) {
        using namespace NorthlightGI;
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        if (rebuildStatic || staticBank.request.map!=r.map) {
            staticBank=solveStatic(r); staticBank.request.moving.reset(); ++generation;
            dynamic.reset(r.moving?&r.moving->scene():nullptr);
        } else dynamic.observe(r.moving?&r.moving->scene():nullptr);
        const auto revision=[](const auto &source){return source?source->revision:0;};
        if (!rebuildStatic && revision(r.aurora)!=revision(staticBank.request.aurora)) {
            const auto &prepared=lights.relight(r.aurora);
            for(unsigned level=0;level<staticBank.layers.size();++level)
                solveSlots(responses[level].size(),[&](size_t i){
                    auto& slot=staticBank.layers[level][i];
                    if(slot.occupied && !stop.load(std::memory_order_relaxed))
                        slot.probe=relightProbe(responses[level][i],prepared,&angularResponses[level][i]);
                });
            staticBank.request.aurora=r.aurora;++generation;dynamic.reset(r.moving?&r.moving->scene():nullptr);
        }
        Bank result=staticBank; result.request=r;
        if (!result.size || !r.moving || !result.geometry) return result;
        // The moving overlay must see exactly the static generation's lamps.
        const auto &prepared=lights.current();
        unsigned reused=0,computed=0;
        MovingSolveStats stats{};
        MovingProbeGroup movingGroup(*result.geometry,r.moving.get(),prepared,settings.giRays,generation,stats,pool.get());
        dynamic.apply(result.layers[0],std::ref(movingGroup),[&]{return stop.load();},reused,computed);
        result.movingProbes=reused+computed;
        return result;
    }

public:
    float secondsAt(ULONGLONG now) const {return float(now-startedAt)*.001f;}
    bool hasAurora() const {return bool(resident.aurora);}
    unsigned movingProbeCount(const char *map) const { return resident.map==map?residentMoving:0; }
    std::shared_ptr<const NorthlightGI::BVH> sceneFor(const char *map) const {
        return resident.map==map?residentGeometry:nullptr;
    }
    const GeometryPublication *geometryPublication(const char *map) const {
        return publishedGeometryBuild.id && resident.map==map?&publishedGeometryBuild:nullptr;
    }
    Probes(std::filesystem::path path,const NorthlightQuality::Settings &q,NorthlightJobs::WorkerBudget limits):
        root(std::move(path)),settings(q),budget(limits),
        sources(q.giFastBVH?8*MiB:0),cache({(q.giFastBVH?24:32)*MiB}),lights(root) {}
    ~Probes(){ stop=true; if (pending.valid()) pending.wait(); }
    const ComPtr<ID3D11ShaderResourceView> *acquire(ID3D11Device *d,const char *map,const float *eye,
        const NorthlightWmoContext::Lighting &sky,std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora,
        float (*rows)[4],std::shared_ptr<const NorthlightGI::BVH> moving={},
        std::shared_ptr<const NorthlightGI::BVH> captured={},const std::vector<NorthlightGI::PointLight> &points={}) {
        using namespace NorthlightGI;
        auto vec=[](const float *v){return V(v[0],v[1],v[2]);};
        // Borrow the scene name through admission. A resident hit, pending
        // solve or throttled retry needs no new string or point-light vector.
        Request r{{{},vec(eye),vec(sky.lightDirection),vec(sky.direct),vec(sky.ambient)}};
        r.captured=std::move(captured);
        r.moving=std::move(moving);
        r.aurora=std::move(aurora);
        ULONGLONG now=GetTickCount64();
        const float seconds=secondsAt(now);
        // Stop the one in-flight job until it has joined. A return to A after
        // visiting B cannot revive a partially loaded or solved A. Lighting,
        // poses and small camera retargets still let a useful crop finish.
        if (pending.valid() && !obsolete && (submitted.map!=map ||
            (!submitted.captured && !NorthlightSceneCoverage::within(submitted.eye,r.eye)))) {
            obsolete=true;
            stop=true;
        }
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            bool failed=false;
            try {
                auto bank=pending.get();
                if (bank.request.map!=map) obsolete=true;
                if (!obsolete) {
                    failed=!bank.geometry || (settings.giStrength && (!bank.size ||
                        !atlas.upload(d,bank.request.map,bank.size,std::move(bank.layers),seconds,bank.delta)));
                    if (!failed) {
                        // The request owns the staged map string. Publish it and the
                        // geometry together only after the regular bank is usable.
                        if (resident.map!=bank.request.map) detailRetryAt=0;
                        resident=std::move(bank.request); residentGeometry=std::move(bank.geometry);
                        residentMoving=bank.movingProbes;
                        publishedGeometryBuild=bank.geometryBuild; publishedGeometryBuild.atlasSize=bank.size;
                        publishDetail(d,bank.detail,seconds,now);
                    }
                }
            } catch (const std::exception &) { failed=true; }
            if (failed || obsolete) {
                if (!obsolete) retry.defer(std::move(submitted),now);
                submitted={}; staticRequest={};
            }
        }
        const bool rebuild=staticRequest.differsFrom(map,r) || r.captured!=staticRequest.captured ||
            bool(r.aurora)!=bool(staticRequest.aurora);
        const auto angularRevision=[](const auto &source){return source?source->revision:0;};
        if (!pending.valid() && !retry.blocks(map,r,now) &&
            (rebuild || r.moving!=submitted.moving || angularRevision(r.aurora)!=angularRevision(submitted.aurora))) {
            try {
                r.map=map;
                Request base;
                if (rebuild) { base=r; base.moving.reset(); }
                r.points=points;
                stop=false;
                pending=std::async(std::launch::async,&Probes::solve,this,r,rebuild);
                submitted=std::move(r); obsolete=false; retry={};
                if (rebuild) staticRequest=std::move(base);
            } catch (const std::exception &) {
                if (!r.map.empty()) retry.defer(std::move(r),now);
            }
        }
        if (resident.map!=map || !atlas.atlasSize) return nullptr;
        // Retry only the optional detail texture while the static bank owns it.
        if (detailRetryAt && now>=detailRetryAt) publishDetail(d,failedDetail.lock(),seconds,now);
        rows[19][3]=8; rows[20][0]=float(atlas.atlasSize); rows[20][1]=NorthlightQuality::giIntensity(settings); rows[20][3]=1;
        rows[24][3]=seconds;
        rows[83][3]=float(NorthlightGI::ProbeCascadeCount-1);
        rows[66][0]=.01f*settings.giPrelitMix;
        rows[66][1]=.01f*settings.giBrightness;
        rows[66][2]=NorthlightUnlitReceiver::removableFill(settings.giRoomLightRetention);
        rows[66][3]=atlas.maps[6]?1.f:0.f;
        if(atlas.maps[6])std::memcpy(rows[84],atlas.detailWindow.data(),sizeof(atlas.detailWindow));
        return atlas.maps;
    }
};
}
