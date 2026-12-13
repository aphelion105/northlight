
// The static caster mirror of one light, cropped to its range, built on a worker and uploaded when ready (step 13: one cache per cube slot,
// all over the same `geometry`).
std::shared_ptr<const DeviceArena> cataloguePointCasters(Device* dev,nlvk::CataloguePointCasters& cache,
                                                         const std::shared_ptr<NorthlightGI::LocalSceneCache>& geometry,
                                                         const nlvk::CataloguePointCasters::Key& wanted){
    constexpr uint32_t FaceLimit=16384;
    constexpr uint64_t ByteLimit=8ull*1024*1024;
    bool wait=false;
    uint32_t faceLimit=FaceLimit;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW")){
        wait=true;
        if(!std::strcmp(fixture,"budget"))faceLimit=1;
    }
#endif
    std::lock_guard<std::mutex> guard(hostLock);
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    const uint64_t now=GetTickCount64();
    auto poll=[&]{
        if(!cache.pending.valid()||cache.pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        std::string reason="cache build failed";
        try {
            auto built=cache.pending.get();
            if(!(cache.pendingKey==wanted))return;
            reason=std::move(built.rejection);
            if(cache.retiring.expired()&&!built.arena.words.empty()){
                if(auto uploaded=uploadStaticMirror(dev,built.arena)){
                    cache.residentKey=wanted;
                    cache.retiring=cache.resident;
                    cache.resident=std::move(uploaded);
                    logf("CATALOGUEPOINTSHADOW caster cache ready map=%s id=%llu triangles=%u bytes=%llu",wanted.map.c_str(),
                         (unsigned long long)wanted.source,cache.resident->faceCount,(unsigned long long)cache.resident->bytes);
                    return;
                }
                reason="caster upload failed";
            }
        }catch(const std::exception&){}
        if(!(cache.rejectedKey==wanted))
            logf("CATALOGUEPOINTSHADOW caster cache rejected map=%s id=%llu reason=%s",wanted.map.c_str(),
                 (unsigned long long)wanted.source,reason.empty()?"no usable casters":reason.c_str());
        cache.rejectedKey=wanted;
        cache.retryAt=now+3000;
    };
    poll();
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    if(!cache.pending.valid()&&cache.retiring.expired()&&(!(cache.rejectedKey==wanted)||now>=cache.retryAt)){
        try {
            cache.cache=geometry;
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            const Location here{wanted.map,{wanted.pose[0],wanted.pose[1],wanted.pose[2]}};
            // The receiver normal and depth comparison use a 0.065-yard bias.
            const float radius=wanted.pose[3]+.125f;
            const NorthlightGI::Vec3 extent(radius,radius,radius);
            cache.pendingKey=wanted;
            cache.pending=std::async(std::launch::async,[root,here,extent,faceLimit,geometry=cache.cache]{
                nlvk::CataloguePointCasters::Build built;
                built.arena=buildStaticMirror(root,here,*geometry,extent,true,faceLimit,ByteLimit,&built.rejection);
                return built;
            });
            if(wait){cache.pending.wait();poll();}
        }catch(const std::exception&){}
    }
    return cache.resident&&cache.residentKey==wanted?cache.resident:nullptr;
}
