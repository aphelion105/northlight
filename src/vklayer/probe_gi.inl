// D3D9's probe GI on the layer (lights-gi plan step 14): the solver thread (shared ProbeCache, solve order, relight/visibility caches,
// SolvePool and coarse cascade), the render-thread request, and the atlas textures it uploads for WorldGI and the lighting entries.
// The probe layout, centre and atlas shapes come from src/gi (probe_centre.h, probe_atlas_layout.h), the writers from
// probe_texture_upload.h, exactly as D3D9's atlas uses them. Dynamic probes (actor roots, step 15) correct the atlas with D3D9's DynamicProbeLayer; the roots come from actor_probe_roots.inl.

namespace probegi {
using V=NorthlightGI::Vec3;
constexpr float Pi=3.14159265f,LightRadius=520.f,GeometryReuse=32.f;

// Solver-thread state: geometry, the shared solve caches and the pool.
struct Worker {
    std::filesystem::path cacheRoot;
    NorthlightGI::SceneSourceCache sources;
    NorthlightGI::LocalSceneCache cache{NorthlightGI::LocalSceneCache::Limits{16u*1024u*1024u}};
    NorthlightGI::BVH geometry;
    nlvk::ProbeGi::Request geometrySource;
    bool haveGeometry=false;
    std::string missingMap;   // the map whose missing geometry was logged (once per map)
    std::unique_ptr<NorthlightLocalLights::Cache> lights;
    NorthlightGI::ProbeCache probeCache;
    NorthlightGI::ProbeVisibilityCache visibility;
    NorthlightGI::ProbeRelightCache relight;
    NorthlightGI::CoarseProbeLayer coarse;
    NorthlightGI::Lighting lastLight;
    NorthlightGI::PreparedLighting prepared;
    bool haveLight=false;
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
bool loadGeometry(Worker& w,const nlvk::ProbeGi::Request& request,std::atomic<bool>& stop,bool& changed){
    using namespace NorthlightGI;
    changed=false;
    const auto offset=request.geometryCentre-w.geometrySource.geometryCentre;
    if(w.haveGeometry&&w.geometrySource.map==request.map&&w.geometrySource.fast==request.fast&&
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
    std::string error;
    const auto admit=[&](uint64_t bytes){return !stop.load(std::memory_order_relaxed)&&bytes<=96u*1024u*1024u;};
    const auto revision=[&](const std::string& path){return w.sources.findIdentity(path);};
    if(!centre||!w.cache.build(files,NorthlightFiles::pathUtf8(root/"models"),request.map,low,high,geometry,error,admit,
                               request.fast,w.sources.provider(),revision)||geometry.scene().triangles.empty())return false;
    w.geometry=std::move(geometry);
    w.geometrySource=request;
    w.haveGeometry=true;
    changed=true;
    return true;
}

// One request, solved the way D3D9's worker solves the static grid. Returns false when the geometry is unavailable (retry later).
bool solve(nlvk::ProbeGi& gi,Worker& w,const nlvk::ProbeGi::Request& r,std::atomic<bool>& stop){
    using namespace NorthlightGI;
    const auto superseded=[&]{
        std::lock_guard<std::mutex> lock(gi.mutex);
        return gi.stopping||(gi.pending&&!gi.request.sameSolve(r));
    };
    const auto started=GetTickCount64();
    bool geometryChanged=false;
    if(!loadGeometry(w,r,stop,geometryChanged)){
        if(w.missingMap!=r.map){w.missingMap=r.map;logf("LOCALPROBEGI geometry missing map=%s",r.map.c_str());}
        return false;
    }
    w.missingMap.clear();
    const auto actorScene=[&]{return w.actorBvh?&w.actorBvh->scene():nullptr;};
    // Another actor set: its box BVH is built here, on the solver thread; a pose-only change keeps the static generation.
    if(r.actorHash!=w.actorHash){
        w.actorBvh.reset();
        if(!r.actors.empty()){
            auto next=std::make_shared<BVH>();
            std::string error;
            if(next->build(nlvk::actorBoxScene(r.actors),error,r.fast))w.actorBvh=next;
            else logf("LOCALPROBEGI actor BVH rejected: %s",error.c_str());
        }
        if((w.actorHash!=0)!=!r.actors.empty())logf("LOCALPROBEGI actors map=%s count=%u",r.map.c_str(),unsigned(r.actors.size()));   // none <-> some
        w.actorHash=r.actorHash;
        w.dynamic.observe(actorScene());
    }

    Lighting light;
    light.sunDirection=r.sunDirection;light.sunIrradiance=r.sunIrradiance;light.skyRadiance=r.sky;light.maxBounces=r.bounces;
    light.additionalDirections.push_back({r.moonDirection,r.moonIrradiance});
    light.moonClouds=r.moonClouds;
    light.aurora=r.aurora;
    // As D3D9: every cache light within 520 yards of the geometry centre that does not need the native client, diffuse x pi.
    std::vector<NorthlightLocalLights::Light> raw;
    const float eye[]={r.geometryCentre.x,r.geometryCentre.y,r.geometryCentre.z};
    if(w.lights&&w.lights->loadLights(r.map,eye,LightRadius,raw))
        for(const auto& l:raw)if(!(l.flags&NorthlightLocalLights::RequiresNative))
            light.points.push_back({Vec3(l.position[0],l.position[1],l.position[2]),
                                    Vec3(l.diffuse[0],l.diffuse[1],l.diffuse[2])*Pi,l.attenuationStart,l.attenuationEnd});
    if(geometryChanged||!w.haveLight||!sameStaticLighting(w.lastLight,light)){
        if(geometryChanged){w.relight.reset();w.visibility.reset();}
        w.probeCache.clear();
        w.lastLight=light;w.haveLight=true;
        if(!light.points.empty())logf("LOCALPROBEGI catalogue bounce map=%s points=%u",r.map.c_str(),unsigned(light.points.size()));
        w.prepared=prepareLighting(light);
        w.relight.configure(w.prepared,r.rays);
        ++w.generation;
        w.fallback.clear();
        w.dynamic.reset(actorScene());   // every correction is stale under new geometry or lighting
        uint64_t heldNs=0;
        {
            std::lock_guard<std::mutex> lock(gi.mutex);   // display continuity only; never solver input
            const auto copyStart=nlvk::FramePacing::nowNs();
            if(gi.published&&gi.published->map==r.map)w.fallback=gi.published->atlas;
            heldNs=nlvk::FramePacing::nowNs()-copyStart;
        }
        if(heldNs>=1000000&&NorthlightDiagnostics::enabled())logf("LOCALPROBEGI fallback copy held the render thread's lock for %.2f ms",double(heldNs)/1e6);
    }
    if(!w.prepared.valid())return false;
    if(r.threads!=w.poolThreads){
        w.pool.reset();
        if(r.threads>1)w.pool=std::make_unique<SolvePool>(r.threads-1,[]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);});
        w.poolThreads=r.threads;
    }
    const auto origin=probeWindowOrigin(r.centre);
    unsigned validCount=0;
    // The static atlas with the dynamic correction applied by the last completed `apply`; empty until then.
    nlvk::ProbeGi::Atlas corrected;
    bool haveCorrected=false;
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
        // One solver publishes. Keep the comparison outside the render thread's lock.
        std::shared_ptr<const nlvk::ProbeGi::Snapshot> prior;
        uint64_t base=0;
        {std::lock_guard<std::mutex> lock(gi.mutex);prior=gi.published;base=gi.serial;}
        if(prior)snapshot->delta.compare(base,prior->map,prior->atlas,prior->coarse.get(),
                                         snapshot->map,snapshot->atlas,snapshot->coarse.get());
        std::lock_guard<std::mutex> lock(gi.mutex);
        gi.published=std::move(snapshot);++gi.serial;
    };
    const auto solveStatic=[&](ProbeGridKey key,Vec3 p){
        auto value=w.relight.solve(w.geometry,key,p,w.prepared,r.rays,probeSeed(key));
        if(value.valid)value.localVisibility=w.visibility.get(w.geometry,key,p);
        return value;
    };
    const auto order=probeSolveOrder(r.centre);
    uint64_t lastPublish=started;
    bool cancelled=false;
    solveProbePass(w.pool.get(),w.probeCache,origin,order,solveStatic,
        [&](unsigned){
            if(superseded()){cancelled=true;return false;}
            if(const auto now=GetTickCount64();now-lastPublish>=250){publish(false,w.coarse.atlas(r.map));lastPublish=now;}
            return true;
        },
        [](Vec3){},   // a window position outside the grid has no probe: skipped
        [&](bool,bool valid){if(valid)++validCount;});
    if(cancelled){publish(false,w.coarse.atlas(r.map));return true;}   // the caches keep what was solved
    // The static pass is complete: solve the moving correction (D3D9's final apply). An actor change cancels it, not the static pass.
    corrected=w.probeCache.atlas();
    unsigned dynamicReused=0,dynamicSolved=0;
    const bool applied=w.dynamic.apply(corrected,
        [&](ProbeGridKey key,Vec3 p,StaticPathRecord* paths){
            if(paths&&w.actorBvh)return solveProbeMoving(w.geometry,p,w.prepared,r.rays,probeSeed(key),*w.actorBvh,*paths,w.generation,&w.moving);
            return solveProbePrepared(w.geometry,p,w.prepared,r.rays,probeSeed(key),w.actorBvh.get());},
        [&]{
            std::lock_guard<std::mutex> lock(gi.mutex);
            return gi.stopping||(gi.pending&&(!gi.request.sameSolve(r)||gi.request.actorHash!=r.actorHash));
        },
        dynamicReused,dynamicSolved);
    if(!applied){publish(false,w.coarse.atlas(r.map));return true;}   // the newer request solves the corrections it needs
    haveCorrected=true;
    w.detail.refine(r.camera,w.generation,r.map,w.pool.get(),w.geometry,w.prepared,r.rays,superseded,DetailProbeVolume::Count);
    publish(true,w.coarse.atlas(r.map));
    w.coarse.run(r.centre,r.geometryCentre,r.radius,w.geometry,w.prepared,r.rays,w.generation,r.map,superseded,
                 [&](auto atlas){publish(true,atlas);},[]{return uint32_t(GetTickCount());});
    gi.solved.fetch_add(1);
    return true;
}

void run(nlvk::ProbeGi* gi,std::filesystem::path cacheRoot,std::atomic<bool>* stop){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    Worker worker;
    worker.cacheRoot=cacheRoot;
    worker.lights=std::make_unique<NorthlightLocalLights::Cache>(NorthlightFiles::pathUtf8(cacheRoot/"lights"));
    for(;;){
        nlvk::ProbeGi::Request request;
        {
            std::unique_lock<std::mutex> lock(gi->mutex);
            gi->wake.wait(lock,[&]{return gi->stopping||gi->pending;});
            if(gi->stopping){stop->store(true);return;}
            request=gi->request;gi->pending=false;
        }
        bool ok=false;
        gi->solving.store(true,std::memory_order_relaxed);
        const auto solveStart=nlvk::FramePacing::nowNs();
        try{ok=solve(*gi,worker,request,*stop);}
        catch(const std::exception& error){logf("LOCALPROBEGI solve failed: %s",error.what());}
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
        gi->request=request;gi->pending=true;
    }
}
}   // namespace probegi

// Render thread: configure the process-wide probe layout once, then request a solve whenever the window, lighting or crop moved.
void probeGiRequest(Device* dev,const nlvk::FrameState& state,const nlvk::AoSettings& settings,float sunScale,
                    const std::vector<NorthlightGI::Vec3>& actors,const nlvk::SkyFrame& skyFrame,
                    const NorthlightMoonClouds::Field& moonClouds,
                    const std::shared_ptr<const NorthlightAuroraSource::Snapshot>& aurora){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    using namespace probegi;
    auto& gi=dev->probeGi;
    if(!NorthlightLocalLights::safeMap(state.map))return;
    // GIDistance fixes the grid for the process (D3D9: the first renderer's value); a later change needs a restart.
    static NorthlightQuality::Settings quality;
    static const unsigned grid=[&]{quality.giDistance=settings.gi.distance;return NorthlightQuality::giProbeGrid(quality);}();
    static const bool configured=NorthlightGI::configureProbeLayout(NorthlightGI::probeLayoutFor(grid));
    if(!configured)return;
    nlvk::ProbeGi::Request request;
    request.map=state.map;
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
        const bool sun=state.lightDirection[2]>0.f&&sunScale>0.f;
        request.sunIrradiance=sun?V(state.direct[0],state.direct[1],state.direct[2])*(Pi*sunScale):V();
        request.sky=V(state.ambient[0],state.ambient[1],state.ambient[2]);
    }
    request.rays=settings.gi.rays;request.bounces=settings.gi.bounces;request.fast=settings.gi.fastBvh;
    request.threads=std::max(1u,settings.gi.threads);
    request.radius=288.f*float(std::clamp(settings.gi.chunkRadius,1u,3u));
    request.actors=actors;request.actorHash=nlvk::actorRootsHash(actors);
    std::lock_guard<std::mutex> lock(gi.mutex);
    if(!gi.thread.joinable()){
        const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
        gi.thread=std::thread(probegi::run,&gi,root,&gi.stopFlag);
    }
    const bool solveInFlight=gi.pending||gi.solving.load(std::memory_order_relaxed);
    if(gi.haveSubmitted&&request.map==gi.submitted.map&&
       !nlvk::ProbeRequest::moonCloudsModeChanged(request.moonClouds,gi.submitted.moonClouds)&&
       (solveInFlight||!nlvk::ProbeRequest::moonCloudsMoved(request.moonClouds,gi.submitted.moonClouds))){
        request.moonClouds=gi.submitted.moonClouds;
    }
    if(gi.haveSubmitted&&request.redundantAfter(gi.submitted,GeometryReuse))return;
    if(gi.haveSubmitted&&request.deferAnimatedAuroraAfter(gi.submitted,solveInFlight,GeometryReuse))return;
    gi.submitted=request;gi.haveSubmitted=true;
    gi.request=request;gi.pending=true;
    gi.wake.notify_one();
}

std::shared_ptr<const nlvk::ProbeGi::Snapshot> probeGiLatest(Device* dev,const nlvk::FrameState& state,uint64_t& serial){
    auto& gi=dev->probeGi;
    nlvk::PacingScope lockTime(framePacing,nlvk::FramePacing::GiLatest);
    std::lock_guard<std::mutex> lock(gi.mutex);
    serial=gi.serial;
    return gi.published&&gi.published->map==state.map?gi.published:nullptr;
}

void probeGiPackWait(nlvk::ProbeGi& gi);

void probeGiFree(Device* dev){
    probeGiPackWait(dev->probeGi);
    auto& a=dev->probeGi.atlas;
    const auto vk=dev->handle;
    const auto free=[&](nlvk::ProbeGi::Image& image){
        if(image.view)dev->DestroyImageView(vk,image.view,nullptr);
        if(image.image)dev->DestroyImage(vk,image.image,nullptr);
        if(image.memory)dev->FreeMemory(vk,image.memory,nullptr);
        if(image.mapped)dev->UnmapMemory(vk,image.stagingMemory);
        if(image.staging)dev->DestroyBuffer(vk,image.staging,nullptr);
        if(image.stagingMemory)dev->FreeMemory(vk,image.stagingMemory,nullptr);
        image=nlvk::ProbeGi::Image{};
    };
    for(auto& image:a.channel)free(image);
    free(a.previous);free(a.local);free(a.detail);a.detailAvailable=a.detailReady=false;a.uploadedDetail.reset();
    if(a.uploaded)dev->DestroyEvent(vk,a.uploaded,nullptr);
    for(VkEvent ev:a.retiredEvents)if(ev)dev->DestroyEvent(vk,ev,nullptr);
    a.retiredEvents.clear();
    a.uploaded=VK_NULL_HANDLE;a.uploadPending=false;a.ready=false;a.n=0;
}

bool probeGiImage(Device* dev,nlvk::ProbeGi::Image& image,uint32_t width,uint32_t height,VkFormat format,uint32_t texelBytes){
    const auto vk=dev->handle;
    HostTarget target;
    if(!hostImage(dev,width,height,format,target,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT)){hostFreeImage(dev,target);return false;}
    image.image=target.image;image.memory=target.memory;image.view=target.view;
    image.width=width;image.height=height;image.format=format;image.bytes=VkDeviceSize(width)*height*texelBytes;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;buffer.size=image.bytes;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&image.staging)!=VK_SUCCESS)return false;
    VkMemoryRequirements requirements{};
    dev->GetBufferMemoryRequirements(vk,image.staging,&requirements);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize=requirements.size;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped=nullptr;
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&image.stagingMemory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,image.staging,image.stagingMemory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,image.stagingMemory,0,image.bytes,0,&mapped)!=VK_SUCCESS)return false;
    image.mapped=static_cast<uint8_t*>(mapped);
    std::memset(image.mapped,0,size_t(image.bytes));
    return true;
}

// Waits for an in-flight pack job and drops its result (the atlas is about to be freed). Render thread.
void probeGiPackWait(nlvk::ProbeGi& gi){
    auto& pack=gi.pack;
    if(!pack.inFlight)return;
    std::unique_lock<std::mutex> lock(pack.mutex);
    pack.finished.wait(lock,[&]{return pack.done;});
    pack.done=false;pack.inFlight=false;
    pack.result=nlvk::ProbeGi::Packed{};
}

// The CPU half of an upload: picks the texels (a patch of the changed probes, else the whole grid) and writes them to the staging
// buffers. No Vulkan calls: it runs on the pack thread, which owns the atlas state while the job is in flight.
void probeGiPack(nlvk::ProbeGi& gi,nlvk::ProbeGi::Packed& job){
    using namespace NorthlightGI;
    using GI=nlvk::ProbeGi;
    using Atlas=GI::Atlas;
    auto& a=gi.atlas;
    const auto& snapshot=*job.snapshot;
    const float now=job.now;
    const unsigned n=probeLayout().atlas;
    job.outcome=GI::Packed::Outcome::Skipped;
    const auto packStart=nlvk::FramePacing::nowNs();
    const bool hadAtlas=a.ready,mapChanged=a.uploadedMap!=snapshot.map;
    const std::string& map=snapshot.map;
    const Atlas& fine=snapshot.atlas;
    const auto& delta=snapshot.delta;
    const bool patch=a.ready&&delta.matches(a.uploadedSerial)&&a.uploadedMap==map;
    if(fine.size()!=probeLayout().atlasSize()||(snapshot.coarse&&snapshot.coarse->size()!=fine.size()))return;
    job.changeDetail=a.detailAvailable&&snapshot.detail&&(!patch||!a.detailReady||a.uploadedDetail.lock()!=snapshot.detail);
    if(patch&&delta.empty()&&!delta.visibility&&!job.changeDetail){
        a.uploadedCoarse=snapshot.coarse;
        job.outcome=GI::Packed::Outcome::Unchanged;
        return;
    }
    const bool checkLocal=!patch||delta.visibility;
    const Atlas empty(snapshot.coarse||!checkLocal?0:fine.size());
    const Atlas& coarse=snapshot.coarse?*snapshot.coarse:empty;
    if(checkLocal&&!a.localMirror.prepare(fine.size()+coarse.size()))return;

    const bool sameCoarse=a.ready&&snapshot.coarse&&a.uploadedCoarse.lock()==snapshot.coarse&&a.uploadedMap==map&&
        !a.coarseBlend.currentDirty()&&!a.coarseBlend.previousDirty();
    a.activation.begin(map);a.coarseActivation.begin(map);a.blend.begin(map);a.coarseBlend.begin(map);
    const NorthlightProbeUpload::Layer layers[]={{fine,a.blend,a.activation},{coarse,a.coarseBlend,a.coarseActivation}};
    layers[0].publish(0,now,patch?&delta:nullptr);
    if(!sameCoarse)layers[1].publish(1,now,patch?&delta:nullptr);
    const bool current=a.blend.currentDirty()||a.coarseBlend.currentDirty();
    const bool history=a.blend.previousDirty()||a.coarseBlend.previousDirty();
    unsigned count=0;
    using Rect=NorthlightProbeUpload::DirtyRect;
    const auto schedule=[&](GI::Image& image,Rect area,unsigned stride){
        if(!area.right)return;
        job.images[count]=&image;
        auto& copy=job.copies[count++];
        copy.bufferOffset=(VkDeviceSize(area.top)*image.width+area.left)*stride;
        copy.bufferRowLength=image.width;
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageOffset={int32_t(area.left),int32_t(area.top),0};
        copy.imageExtent={area.right-area.left,area.bottom-area.top,1};
    };
    for(unsigned i=0;i<=GI::Channels;++i){
        if(patch&&!NorthlightProbeUpload::needsPatch(i,delta,current,history))continue;
        auto& image=i==GI::Channels?a.previous:a.channel[i];
        const size_t pitch=size_t(image.width)*16;
        Rect area{image.width,image.height,0,0};
        for(unsigned level=0;level<GI::Layers;++level){
            if(!patch){
                layers[level].pack(i,image.mapped+level*(image.height/GI::Layers)*pitch,pitch,n,now);
                area={0,0,image.width,image.height};
            }else layers[level].patch(i,level,n,now,delta,[&](unsigned x,unsigned y,const float* value){
                std::memcpy(image.mapped+y*pitch+x*16,value,16);
                area.include(x,y);
            });
        }
        schedule(image,area,16);
    }
    if(checkLocal){
        Rect area{};
        if(a.localMirror.changed(fine,coarse))
            area=a.localMirror.write(a.local.mapped,size_t(a.local.width)*8,n,fine,GI::Layers,coarse);
        if(!patch)area={0,0,a.local.width,a.local.height};
        schedule(a.local,area,8);
    }
    if(job.changeDetail){
        std::memcpy(a.detail.mapped,snapshot.detail->pixels.data(),DetailProbeVolume::Bytes);
        schedule(a.detail,{0,0,a.detail.width,a.detail.height},sizeof(DetailProbeVolume::Texel));
    }
    for(const auto& layer:layers)layer.complete();
    a.uploadedCoarse=snapshot.coarse;a.uploadedMap=map;
    {
        const double packMs=double(nlvk::FramePacing::nowNs()-packStart)/1e6;
        if((!patch||packMs>=1.0)&&NorthlightDiagnostics::enabled())
            logf("LOCALPROBEGI upload %s in %.2f ms serial=%llu uploaded=%llu images=%u complete=%d%s",patch?"patch":"full repack",packMs,
                 (unsigned long long)job.serial,(unsigned long long)a.uploadedSerial,count,int(snapshot.complete),
                 patch?"":!hadAtlas?" (no atlas uploaded yet)":mapChanged?" (map changed)":" (patch base lost: serial gap)");
    }
    job.patch=patch;job.count=count;
    job.outcome=count?GI::Packed::Outcome::Copy:GI::Packed::Outcome::Unchanged;
}

void probeGiPackLoop(nlvk::ProbeGi* gi){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    auto& pack=gi->pack;
    for(;;){
        nlvk::ProbeGi::Packed job;
        {
            std::unique_lock<std::mutex> lock(pack.mutex);
            pack.wake.wait(lock,[&]{return pack.stopping||pack.queued;});
            if(pack.stopping)return;
            job=std::move(pack.job);pack.queued=false;
        }
        try{probeGiPack(*gi,job);}
        catch(const std::exception& error){job.outcome=nlvk::ProbeGi::Packed::Outcome::Skipped;logf("LOCALPROBEGI pack failed: %s",error.what());}
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            pack.result=std::move(job);pack.done=true;
        }
        pack.finished.notify_all();
    }
}

// Allocates the atlas once (the layout is fixed) and, when the solver published something new, writes it to the staging buffers and
// records the copies. True when the textures hold a published atlas that WorldGI and the lighting entries can sample.
bool probeGiUpload(Device* dev,VkCommandBuffer cb,const std::shared_ptr<const nlvk::ProbeGi::Snapshot>& latest,uint64_t latestSerial,float now){
    using namespace NorthlightGI;
    using GI=nlvk::ProbeGi;
    auto& pack=dev->probeGi.pack;
    auto& a=dev->probeGi.atlas;
    const unsigned n=probeLayout().atlas;
    if(a.n&&a.n!=n)probeGiFree(dev);
    if(!a.n){
        bool ok=true;
        for(unsigned i=0;ok&&i<GI::Channels;++i){const auto size=probeChannelSize(n,i,GI::Layers);ok=probeGiImage(dev,a.channel[i],size.width,size.height,VK_FORMAT_R32G32B32A32_SFLOAT,16);}
        const auto previous=probePreviousSize(n,GI::Layers);
        const auto local=LocalProbeVisibility::atlas(n,GI::Layers);
        ok=ok&&probeGiImage(dev,a.previous,previous.width,previous.height,VK_FORMAT_R32G32B32A32_SFLOAT,16)&&
              probeGiImage(dev,a.local,local.width,local.height,VK_FORMAT_R16G16B16A16_SFLOAT,8);
        if(!ok){probeGiFree(dev);logf("LOCALPROBEGI atlas allocation failed n=%u",n);a.n=0;return false;}
        a.detailAvailable=probeGiImage(dev,a.detail,DetailProbeVolume::Width,DetailProbeVolume::Height,
                                        VK_FORMAT_R16G16B16A16_SFLOAT,sizeof(DetailProbeVolume::Texel));
        a.n=n;a.ready=false;a.uploadedSerial=0;
        a.blend.reset();a.coarseBlend.reset();a.activation.reset();a.coarseActivation.reset();a.localMirror.reset();
        logf("LOCALPROBEGI atlas n=%u cascades=%u channels=%ux%u previous=%ux%u local=%ux%u",n,GI::Layers,
             a.channel[0].width,a.channel[0].height,a.previous.width,a.previous.height,a.local.width,a.local.height);
    }
    for(auto it=a.retiredEvents.begin();it!=a.retiredEvents.end();){
        if(dev->GetEventStatus(dev->handle,*it)==VK_EVENT_SET){dev->DestroyEvent(dev->handle,*it,nullptr);it=a.retiredEvents.erase(it);}
        else ++it;
    }
    // A previous copy still reading the staging buffers must finish before they are rewritten.
    if(a.uploadPending){
        if(a.uploaded&&dev->GetEventStatus(dev->handle,a.uploaded)==VK_EVENT_SET){
            dev->DestroyEvent(dev->handle,a.uploaded,nullptr);a.uploaded=VK_NULL_HANDLE;a.uploadPending=false;
        }else if(unsigned(presents.load(std::memory_order_relaxed))-unsigned(a.pendingSince)>300){
            if(a.uploaded)a.retiredEvents.push_back(a.uploaded);
            a.uploaded=VK_NULL_HANDLE;a.uploadPending=false;a.ready=false;   // an abandoned recording cannot be a patch base
        }else return a.ready;
    }
    GI::Packed job;
    if(pack.inFlight){
        bool finished=false;
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            if(pack.done){job=std::move(pack.result);pack.done=false;finished=true;}
        }
        if(!finished)return a.ready;
        pack.inFlight=false;
    }else{
        if(a.ready&&latestSerial==a.uploadedSerial)return true;
        // Without a completion signal we cannot safely rewrite staging on the next publish.
        const VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(dev->CreateEvent(dev->handle,&event,nullptr,&a.uploaded)!=VK_SUCCESS)return a.ready;
        job.snapshot=latest;job.serial=latestSerial;job.now=now;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        // Probes fade in over 0.45 s from their first upload; backdate the fixture upload instead of sleeping 550 ms.
        if(const auto* scene=getenv("NORTHLIGHT_TEST_HAZE_SCENE");scene&&!std::strcmp(scene,"local-probe-gi")&&!dev->probeGi.faded){
            dev->probeGi.faded=true;
            job.now=now-0.55f;
        }
        probeGiPack(dev->probeGi,job);   // the fixture renders a handful of frames: pack inline so they see the upload
#else
        {
            std::lock_guard<std::mutex> lock(pack.mutex);
            pack.job=std::move(job);pack.queued=true;
            if(!pack.thread.joinable())pack.thread=std::thread(probeGiPackLoop,&dev->probeGi);
        }
        pack.inFlight=true;
        pack.wake.notify_one();
        return a.ready;
#endif
    }
    // A finished job: nothing to copy, or the copies of its staging writes.
    const auto discard=[&]{dev->DestroyEvent(dev->handle,a.uploaded,nullptr);a.uploaded=VK_NULL_HANDLE;};
    if(job.outcome==GI::Packed::Outcome::Skipped){discard();return a.ready;}
    if(job.snapshot->map!=latest->map){discard();a.ready=false;return false;}
    if(!job.snapshot->detail){a.detailReady=false;a.uploadedDetail.reset();}
    if(job.outcome==GI::Packed::Outcome::Unchanged){
        discard();
        a.uploadedSerial=job.serial;a.origin=job.snapshot->origin;
        return true;
    }
    const auto& snapshot=*job.snapshot;
    const std::string& map=snapshot.map;
    HostStage timing(dev,cb,"probe atlas upload",nlvk::Family::Gi);
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT,fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkImageMemoryBarrier barriers[GI::Channels+3]{};
    for(unsigned i=0;i<job.count;++i){
        auto& b=barriers[i];
        b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout=job.patch&&job.images[i]!=&a.detail?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=job.images[i]->image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    }
    dev->CmdPipelineBarrier(cb,fragment|transfer,transfer,0,0,nullptr,0,nullptr,job.count,barriers);
    for(unsigned i=0;i<job.count;++i){
        dev->CmdCopyBufferToImage(cb,job.images[i]->staging,job.images[i]->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&job.copies[i]);
        barriers[i].srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barriers[i].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barriers[i].oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barriers[i].newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,job.count,barriers);
    dev->CmdSetEvent(cb,a.uploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    a.uploadPending=true;a.pendingSince=presents.load(std::memory_order_relaxed);
    if(job.changeDetail){
        a.detailReady=true;a.detailWindow=snapshot.detail->window(now);a.uploadedDetail=snapshot.detail;
    }
    a.ready=true;a.uploadedSerial=job.serial;a.origin=snapshot.origin;
    // A cold geometry build can trigger a publication before the first probe group.
    // Reserve the one-time activity report for an upload with usable probes.
    if(snapshot.valid&&!dev->probeGi.logged){
        dev->probeGi.logged=true;
        logf("LOCALPROBEGI active map=%s n=%u valid=%u complete=%d coarse=%d threads=%u",map.c_str(),n,snapshot.valid,int(snapshot.complete),
             int(snapshot.coarse!=nullptr),dev->probeGi.submitted.threads);
    }
    return true;
}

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
    if(!a.ready)return frame;
    for(unsigned i=0;i<nlvk::ProbeGi::Channels;++i)frame.channel[i]=a.channel[i].view;
    frame.previous=a.previous.view;frame.local=a.local.view;
    if(a.detailReady){frame.detail=a.detail.view;frame.detailWindow=a.detailWindow;}
    frame.n=float(a.n);
    const auto layout=NorthlightGI::LocalProbeVisibility::atlas(a.n,nlvk::ProbeGi::Layers);
    frame.columns=float(layout.columns);frame.width=float(layout.width);frame.height=float(layout.height);
    frame.ready=true;
    return frame;
}
