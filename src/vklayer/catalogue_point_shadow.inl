
// The static caster mirror of one light, cropped to its range, built on a worker and uploaded when ready (step 13: one worker per cube slot,
// all over the same `geometry`). Uploads are kept by lamp in `library`, so a lamp returning in any slot reuses its upload.
std::shared_ptr<const DeviceArena> cataloguePointCasters(Device* dev,nlvk::CataloguePointCasters& cache,
                                                         nlvk::PointCasterLibrary<nlvk::CataloguePointCasters::Key,DeviceArena>& library,
                                                         const std::shared_ptr<nlvk::PointCasterGeometry>& geometry,
                                                         const nlvk::CataloguePointCasters::Key& wanted,unsigned workers){
    // The wider crop of a held light lists many triangles in several faces.
    const uint32_t FaceLimit=wanted.slack?32768:16384;
    auto& jobs=dev->pointCubes.jobs;
    const uint64_t ByteLimit=wanted.slack?jobs.HeldArenaBytes:jobs.ArenaBytes;
    bool wait=false,reference=false;
    uint32_t faceLimit=FaceLimit,delay=0;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW")){
        wait=true;
        reference=!std::strcmp(fixture,"unclipped");
        if(!std::strcmp(fixture,"budget"))faceLimit=1;
    }
    const auto& ahead=dev->pointCubes.ahead;
    const char* slow=getenv("NORTHLIGHT_TEST_CASTERS_AHEAD");   // a lamp id, or "duplicate" for every lamp
    if(slow&&std::any_of(ahead.begin(),ahead.end(),[&](const auto& load){return &load==&cache;})&&
       (!std::strcmp(slow,"duplicate")||std::strtoull(slow,nullptr,10)==wanted.source))delay=50;
#endif
    std::lock_guard<std::mutex> guard(hostLock);
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    auto adopt=[&]{
        auto kept=library.find(wanted);
        if(kept){cache.residentKey=wanted;cache.resident=std::move(kept);}
        return cache.resident&&cache.residentKey==wanted;
    };
    if(adopt())return cache.resident;
    const uint64_t now=GetTickCount64();
    auto poll=[&]{
        if(!cache.pending.finished())return;
        const auto& key=cache.pending.key;
        const bool requested=key==wanted;
        // A moved carrier cannot use this crop and held crops never enter the library.
        if(key.slack&&!requested){cache.pending.result={};return;}
        std::string reason="cache build failed";
        try {
            auto built=cache.pending.result.get();
            reason=std::move(built.rejection);
            // A finished build is kept even when this slot moved on: its lamp may come back.
            if(!built.arena.words.empty()){
                if(auto uploaded=uploadStaticMirror(dev,built.arena)){
                    if(key.slack){
                        // Not for the library: a walking carrier would push the uploads of the lamps out of it.
                        cache.residentKey=key;cache.resident=std::move(uploaded);
                        return;
                    }
                    logf("CATALOGUEPOINTSHADOW caster cache ready map=%s id=%llu triangles=%u bytes=%llu faceRefs=%u",key.map.c_str(),
                         (unsigned long long)key.source,built.triangles,(unsigned long long)uploaded->bytes,uploaded->faceCount);
                    const uint64_t bytes=uploaded->bytes;
                    library.keep(key,std::move(uploaded),bytes);
                    adopt();
                    return;
                }
                reason="caster upload failed";
            }
        }catch(const std::exception&){}
        if(!requested)return; // A failure only delays retries of the key that failed.
        if(!(cache.rejectedKey==wanted))
            logf("CATALOGUEPOINTSHADOW caster cache rejected map=%s id=%llu reason=%s",wanted.map.c_str(),
                 (unsigned long long)wanted.source,reason.empty()?"no usable casters":reason.c_str());
        cache.rejectedKey=wanted;
        cache.retryAt=now+3000;
    };
    poll();
    if(cache.resident&&cache.residentKey==wanted)return cache.resident;
    if(cache.pending.available()&&(!(cache.rejectedKey==wanted)||now>=cache.retryAt)){
        try {
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            const Location here{wanted.map,{wanted.pose[0],wanted.pose[1],wanted.pose[2]}};
            // The receiver normal and depth comparison use a 0.065-yard bias.
            const float range=wanted.pose[3],radius=range+.125f;
            const NorthlightGI::Vec3 extent(radius,radius,radius);
            jobs.start(cache.pending,wanted,[root,here,extent,range,faceLimit,byteLimit=ByteLimit,delay,geometry,workers,reference,
                    slack=wanted.slack,source=wanted.source,skipOwnModel=wanted.skipOwnModel,skipUid=wanted.skipUid,
                    skipModelKey=wanted.skipModelKey](auto map){
                nlvk::CataloguePointCasters::Build built;
                if(delay)Sleep(delay);
                if(map.expired())return built;
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                const auto low=here.eye-extent,high=here.eye+extent;
                const auto files=casterTileFiles(root,here,low,high,true);
                NorthlightGI::WorldScene scene;
                // Keep the crop and per-face limits. Only cutouts have shared
                // source texels, only referenced materials need GPU coverage.
                if(files.empty())built.rejection="missing required tiles";
                else if(NorthlightGI::loadInstancedScenes(files,NorthlightFiles::pathUtf8(root/"models"),
                        low,high,scene,built.rejection,15,[byteLimit,&map](uint64_t bytes){return !map.expired()&&bytes<=2*byteLimit;},
                        {},{},nullptr,geometry->sources.provider())){
                    if(map.expired())return built;
                    built.triangles=uint32_t(scene.triangles.size());
                    NorthlightLocalLights::Light light{};
                    light.position[0]=here.eye.x;light.position[1]=here.eye.y;light.position[2]=here.eye.z;
                    light.attenuationEnd=range;
                    float matrices[6][16]{};
                    for(unsigned face=0;face<6;++face){
                        if(!NorthlightPointShadow::faceMatrix(light.position,.1f,range,face,matrices[face],nlvk::PointShadowCubes::Size)){
                            built.rejection="invalid cube projection";
                            return built;
                        }
                    }
                    const NorthlightPointShadow::FaceClip clip(matrices);
                    // Resolve the sparse owner tags once per cube, outside the triangle loop.
                    NorthlightPointShadow::EmitterIndex<size_t> owners;
                    if(source)for(size_t m=0;m<scene.materials.size();++m)
                        if(NorthlightPointShadow::ownEmitter(source,scene.materials[m].lampSourceId))owners.add(source,m);
                    owners.seal();
                    const auto owned=owners.find(source);
                    std::vector<std::pair<uint32_t,uint32_t>> skippedRanges;
                    if(skipOwnModel&&!skipModelKey.empty()){
                        for(const auto& piece:scene.sourcePieces){
                            if((piece.placement.category==1||piece.placement.category==3)&&
                               piece.placement.uid==skipUid&&piece.placement.modelKey==skipModelKey&&piece.triangleCount){
                                skippedRanges.emplace_back(piece.triangleBase,piece.triangleBase+piece.triangleCount);
                            }
                        }
                    }
                    const auto classify=[&](size_t i)->unsigned{
                        const auto& t=scene.triangles[i];
                        if(owned.contains(t.material))return 0;
                        for(const auto& span:skippedRanges)if(i>=span.first&&i<span.second)return 0;
                        const auto a=scene.vertices[t.v0].position,b=scene.vertices[t.v1].position,c=scene.vertices[t.v2].position;
                        const NorthlightGI::Vec3 lo{std::min({a.x,b.x,c.x}),std::min({a.y,b.y,c.y}),std::min({a.z,b.z,c.z})};
                        const NorthlightGI::Vec3 hi{std::max({a.x,b.x,c.x}),std::max({a.y,b.y,c.y}),std::max({a.z,b.z,c.z})};
                        const float low[3]={lo.x,lo.y,lo.z},high[3]={hi.x,hi.y,hi.z};
                        return reference?63:slack?nlvk::held_crop::faces(light.position,slack,low,high):
                            NorthlightPointShadow::staticCasterFaces(clip,light,lo,hi);
                    };
                    // Only classify independent triangles in parallel. Merge in source
                    // order so limits, rejection and the uploaded indices stay identical.
                    constexpr size_t Grain=2048;
                    std::vector<uint8_t> masks;
                    if(workers&&!reference&&built.triangles>=2*Grain){
                        std::call_once(geometry->startMasks,[&]{
                            geometry->maskPool.startWithWorkers(workers,[]() noexcept{
                                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                            });
                        });
                        if(geometry->maskPool.workers())
                            NorthlightPointShadow::classifyMasks(&geometry->maskPool,built.triangles,Grain,masks,classify);
                    }
                    CubeLists lists;
                    for(uint32_t i=0;i<built.triangles;++i){
                        if(i%Grain==0&&map.expired())return built;
                        const unsigned faces=masks.empty()?classify(i):masks[i];
                        for(unsigned f=0;f<6;++f)if(faces&(1u<<f)){
                            // Preserve the per-draw and total work limits. Never truncate a shadow.
                            if(lists[f].size()==faceLimit){built.rejection="triangle limit exceeded";return built;}
                            lists[f].push_back(i);
                        }
                    }
                    if(map.expired())return built;
                    // Preserve the position-only path and its byte budget for opaque scenes.
                    // A cutoff material only contributes a mask when a submitted face uses it.
                    NorthlightCasterCoverage::Atlas coverage(byteLimit);
                    if(std::any_of(scene.materials.begin(),scene.materials.end(),[](const auto& m){return m.alphaCutoff>0;})){
                        std::vector<uint8_t> referenced(scene.materials.size());
                        for(const auto& list:lists)for(auto index:list){
                            const auto material=scene.triangles[index].material;
                            if(material>=referenced.size()){built.rejection="invalid caster material";return built;}
                            referenced[material]=1;
                        }
                        coverage.planes.reserve(referenced.size());
                        for(uint32_t m=0;m<referenced.size();++m){
                            if(map.expired())return built;
                            if(!referenced[m])coverage.planes.emplace_back();
                            else if(!coverage.append(m,scene.materials[m],built.rejection))return built;
                        }
                    }
                    const auto* atlas=coverage.words.empty()?nullptr:&coverage;
                    built.arena=packRasterCasters(here,scene,atlas,extent.x,byteLimit,built.rejection,&lists);
                    if(map.expired())return nlvk::CataloguePointCasters::Build{};
                    const auto placedModel=[&](const NorthlightGI::WorldPlacementCoverage& placement){
                        if(placement.category==1||placement.category==3)built.arena.placedModels.push_back(placement);
                    };
                    for(const auto& piece:scene.sourcePieces)placedModel(piece.placement);
                    for(const auto& placement:scene.completePlacements)placedModel(placement);
                }
                return built;
            });
            if(wait){cache.pending.result.wait();poll();}
        }catch(const std::exception&){}
    }
    return cache.resident&&cache.residentKey==wanted?cache.resident:nullptr;
}
