#pragma once
#include "gi_solve_pool.h"
#include "moving_probe_group.h"
#include "replay_worker_budget.h"
#include "d3d11_probe_atlas.h"
#include "scene_source_cache.h"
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
    struct Request {
        std::string map;
        V eye,direction,direct,ambient;
        std::vector<NorthlightGI::PointLight> points;
        std::shared_ptr<const NorthlightGI::BVH> captured;
        std::shared_ptr<const NorthlightGI::BVH> moving;
        std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora;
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
    std::shared_ptr<const NorthlightGI::BVH> geometry,residentGeometry;
    std::string residentMap;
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
    ULONGLONG retryAt=0,startedAt=GetTickCount64();
    ProbeTextures atlas;

    bool load(const Request &r) {
        using namespace NorthlightGI;
        if (r.captured) {
            geometry=r.captured; geometryMap=r.map; geometryCenter=r.eye;
            currentGeometryBuild={};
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
                        [this](uint64_t){return !stop.load();},fast,provider,revision)) return false;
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
        Lighting light;
        light.sunDirection=r.direction; light.sunIrradiance=r.direct*3.14159265f;
        light.skyRadiance=r.ambient; light.maxBounces=settings.giBounces;
        light.points=r.points;
        light.aurora=r.aurora;
        auto prepared=prepareLighting(light);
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
            Lighting relight;
            relight.sunDirection=staticBank.request.direction;relight.sunIrradiance=staticBank.request.direct*3.14159265f;
            relight.skyRadiance=staticBank.request.ambient;relight.maxBounces=settings.giBounces;relight.aurora=r.aurora;
            const auto prepared=prepareLighting(relight);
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
        Lighting light;
        light.sunDirection=staticBank.request.direction; light.sunIrradiance=staticBank.request.direct*3.14159265f;
        light.skyRadiance=staticBank.request.ambient; light.maxBounces=settings.giBounces;
        light.aurora=r.aurora;
        const auto prepared=prepareLighting(light);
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
        return residentMap==map?residentGeometry:nullptr;
    }
    const GeometryPublication *geometryPublication(const char *map) const {
        return publishedGeometryBuild.id && resident.map==map?&publishedGeometryBuild:nullptr;
    }
    Probes(std::filesystem::path path,const NorthlightQuality::Settings &q,NorthlightJobs::WorkerBudget limits):
        root(std::move(path)),settings(q),budget(limits),
        sources(q.giFastBVH?8*MiB:0),cache({(q.giFastBVH?24:32)*MiB}) {}
    ~Probes(){ stop=true; if (pending.valid()) pending.wait(); }
    const ComPtr<ID3D11ShaderResourceView> *acquire(ID3D11Device *d,const char *map,const float *eye,
        const NorthlightWmoContext::Lighting &sky,std::shared_ptr<const NorthlightAuroraSource::Snapshot> aurora,
        float (*rows)[4],std::shared_ptr<const NorthlightGI::BVH> moving={},
        std::shared_ptr<const NorthlightGI::BVH> captured={},const std::vector<NorthlightGI::PointLight> &points={}) {
        using namespace NorthlightGI;
        auto vec=[](const float *v){return V(v[0],v[1],v[2]);};
        Request r{map,vec(eye),vec(sky.lightDirection),vec(sky.direct),vec(sky.ambient)};
        r.captured=std::move(captured);
        r.points=points;
        r.moving=std::move(moving);
        r.aurora=std::move(aurora);
        ULONGLONG now=GetTickCount64();
        const float seconds=secondsAt(now);
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            bool failed=false;
            try { auto bank=pending.get(); if (bank.request.map==map) {
                residentGeometry=bank.geometry; residentMap=map;
                failed=!bank.geometry || (settings.giStrength && (!bank.size || !atlas.upload(d,map,bank.size,std::move(bank.layers),seconds,bank.delta)));
                if (!failed) {
                    atlas.uploadDetail(d,bank.detail,seconds);
                    resident=std::move(bank.request); residentMoving=bank.movingProbes;
                    publishedGeometryBuild=bank.geometryBuild; publishedGeometryBuild.atlasSize=bank.size;
                }
            } }
            catch (const std::exception &) { failed=true; }
            if (failed) { submitted={}; staticRequest={}; retryAt=now+5000; }
        }
        auto changed=[](V a,V b,float limit){return dot(a-b,a-b)>limit*limit;};
        const bool rebuild=r.map!=staticRequest.map || r.captured!=staticRequest.captured ||
            changed(r.eye,staticRequest.eye,8) || changed(r.direction,staticRequest.direction,.025f) ||
            changed(r.direct,staticRequest.direct,.04f) || changed(r.ambient,staticRequest.ambient,.04f) ||
            bool(r.aurora)!=bool(staticRequest.aurora);
        const auto angularRevision=[](const auto &source){return source?source->revision:0;};
        if (!pending.valid() && now>=retryAt && (rebuild || r.moving!=submitted.moving || angularRevision(r.aurora)!=angularRevision(submitted.aurora))) {
            try { pending=std::async(std::launch::async,&Probes::solve,this,r,rebuild); submitted=r;
                if (rebuild) { staticRequest=r; staticRequest.moving.reset(); } }
            catch (const std::system_error &) { retryAt=now+5000; }
        }
        if (resident.map!=r.map || !atlas.atlasSize) return nullptr;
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
