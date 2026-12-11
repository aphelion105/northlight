constexpr float FarCasterRadius=512.f,FarDepthSpan=1280.f;
// The base crop must cover the far cascade's cached square (StaticRadius half-width) at its corners; a grown far
// radius (flight, with terrain ground and reach loaded) widens it through farCropRadius.
static_assert(FarCasterRadius>=NorthlightShadowCascades::StaticRadius*1.4143f,"far caster crop must cover the far cascade");

// The packed arena of one far-caster build: faces, vertices, materials and the cutout coverage bits, within ArenaBudget.
// A refusal logs and returns an empty arena; `overBudget` marks the one that a smaller crop or reach can cure.
Arena packFarArena(const char* label,const Location& here,size_t tiles,const NorthlightGI::WorldScene& scene,float radius){
    using namespace NorthlightGI;
    const auto refuse=[&](const char* reason,bool budget=false){
        logf("STATICSUN %s cache refused map=%s tiles=%zu reason=%s",label,here.map.c_str(),tiles,reason);
        Arena empty;empty.overBudget=budget;return empty;
    };
    const uint64_t fixed=sizeof(MirrorArenaHeader)+scene.triangles.size()*sizeof(WorldTriangle)+
                         scene.vertices.size()*sizeof(WorldVertex)+scene.materials.size()*sizeof(MirrorArenaMaterial);
    if(scene.triangles.empty())return refuse("geometry crop empty");
    if(fixed>ArenaBudget){
        logf("STATICSUN %s arena size bytes=%llu budget=%llu triangles=%zu vertices=%zu materials=%zu",label,
             (unsigned long long)fixed,(unsigned long long)ArenaBudget,scene.triangles.size(),scene.vertices.size(),scene.materials.size());
        return refuse("geometry exceeds GPU arena budget",true);
    }

    Arena result{here,{}};
    result.radius=radius;
    auto& words=result.words;
    words.reserve(size_t(fixed/4));
    words.resize(sizeof(MirrorArenaHeader)/4);
    auto append=[&](const auto& value){
        const auto offset=words.size();
        words.resize(offset+sizeof value/4);
        std::memcpy(words.data()+offset,&value,sizeof value);
    };
    MirrorArenaHeader head{};
    head.faces=uint32_t(words.size());for(const auto& face:scene.triangles)append(face);
    head.vertices=uint32_t(words.size());for(const auto& vertex:scene.vertices)append(vertex);
    head.materials=uint32_t(words.size());
    std::vector<uint32_t> coverage;
    std::unordered_map<const uint8_t*,std::unordered_map<float,uint32_t>> offsets;
    for(const auto& material:scene.materials){
        MirrorArenaMaterial value{{},material.alphaCutoff,0,1,1,material.addressU|(material.addressV<<4),{}};
        const auto pixels=material.texels();
        // The FGS material contract supplies unit alpha for an untextured
        // material, including legacy metadata with a nonzero cutoff.
        if(!material.width&&!material.height&&pixels.empty())value.cutoff=0.f;
        if(value.cutoff>0.f){
            // The rasterizer samples one nearest texel and compares against
            // the material cutoff. Store that result in one bit per texel.
            if(!material.width||!material.height||pixels.size()!=uint64_t(material.width)*material.height*4)
                return refuse("cutout pixel data incomplete");
            value.width=material.width;value.height=material.height;
            const auto prior=offsets[pixels.data()].emplace(value.cutoff,uint32_t(coverage.size()));
            value.offset=prior.first->second;
            if(prior.second){
                const size_t count=pixels.size()/4,packed=(count+31)/32;
                if(packed>(ArenaBudget-fixed)/4-coverage.size())return refuse("cutout textures exceed GPU arena budget",true);
                coverage.resize(value.offset+packed);
                for(size_t i=0;i<count;++i)
                    if(float(pixels[i*4+3])/255.f>=value.cutoff)coverage[value.offset+i/32]|=uint32_t(1)<<(i%32);
            }
        }
        append(value);
    }
    head.texels=uint32_t(words.size());words.insert(words.end(),coverage.begin(),coverage.end());
    head.faceCount=uint32_t(scene.triangles.size());head.version=3;
    std::memcpy(words.data(),&head,sizeof head);
    return result;
}

// Loads one tile's scene with the cutout texels the arena packs.
std::shared_ptr<const NorthlightGI::WorldScene> loadCasterTile(const std::string& path,std::string& failure,const NorthlightGI::AllocationAdmission& admit){
    auto model=std::make_shared<NorthlightGI::WorldScene>();
    return NorthlightGI::loadSceneWithCutoutTexels(path.c_str(),*model,failure,admit)?model:nullptr;
}

// The crop half-width that covers the far cascade's cached square at its corners (512 at the base far radius).
float farCropRadius(float farRadius){
    return std::max(FarCasterRadius,std::ceil(farRadius*NorthlightShadowCascades::CacheScale*1.4143f/64.f)*64.f);
}

// Models only (category mask 14): terrain comes from its own arena out to the regional reach (terrain_shadow_casters.inl).
Arena buildFarCasters(const std::filesystem::path& root,Location here,float radius){
    using namespace NorthlightGI;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const auto attempt=[&](float crop)->Arena{
        const Vec3 extent(crop,crop,FarDepthSpan*.5f);
        const Vec3 low=here.eye-extent,high=here.eye+extent;
        const auto files=casterTileFiles(root,here,low,high);
        WorldScene scene;
        std::string error;
        if(files.empty()){
            logf("STATICSUN far cache refused map=%s tiles=0 reason=centre geometry tile unavailable",here.map.c_str());
            return Arena{};
        }
        if(!loadInstancedScenes(files,NorthlightFiles::pathUtf8(root/"models"),low,high,scene,error,14,
                                [](uint64_t bytes){return bytes<=ResidentBudget;},{},{},nullptr,loadCasterTile)){
            logf("STATICSUN far cache refused map=%s tiles=%zu reason=%s",here.map.c_str(),files.size(),error.empty()?"geometry load failed":error.c_str());
            return Arena{};
        }
        return packFarArena("far",here,files.size(),scene,crop);
    };
    auto result=attempt(radius);
    // A grown crop that no longer fits the arena falls back to the base crop rather than losing the far map.
    if(result.words.empty()&&result.overBudget&&radius>FarCasterRadius){
        logf("STATICSUN far cache crop %.0f over budget, retrying at %.0f",radius,FarCasterRadius);
        result=attempt(FarCasterRadius);
    }
    return result;
}

bool farCasterCovers(const Location& location,const Location& here){
    if(location.map!=here.map)return false;
    const auto delta=location.eye-here.eye;
    return std::abs(delta.x)<=96.f&&std::abs(delta.y)<=96.f&&std::abs(delta.z)<=64.f;
}

// Takes a finished build into `state` when its crop still covers the eye; a failed or refused one schedules a retry.
bool adoptFarArena(Device* dev,nlvk::static_mirror::FarState& state,const char* label,const Location& here,uint64_t now,Arena source,bool covered){
    if(!source.words.empty()&&covered&&state.retiring.expired()){
        if(auto next=uploadStaticMirror(dev,source)){
            state.retiring=state.active;state.active=std::move(next);
            state.radius=source.radius;state.reach=source.reach;state.ground=source.ground;state.flight=source.flight;
            dev->host.staticMirror.used.store(true,std::memory_order_relaxed);
            logf("STATICSUN %s cache ready map=%s faces=%u bytes=%llu",label,here.map.c_str(),state.active->faceCount,
                 static_cast<unsigned long long>(state.active->bytes));
            return true;
        }
        state.retryAt=now+3000;
    }else if(source.words.empty())state.retryAt=now+3000;
    return false;
}

std::shared_ptr<const DeviceArena> staticSunFarCasters(Device* dev,const nlvk::FrameState& frame,float farRadius){
    if(!NorthlightLocalLights::safeMap(frame.map)||
       !std::all_of(frame.position,frame.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
    const Location here{frame.map,{frame.position[0],frame.position[1],frame.position[2]}};
    std::lock_guard<std::mutex> guard(hostLock);
    auto& state=dev->host.staticSunFar;
    const auto now=GetTickCount64();
    if(state.pending.valid()&&state.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try {
            auto source=state.pending.get();
            const bool covered=farCasterCovers(source.location,here),over=source.overBudget&&source.words.empty();
            adoptFarArena(dev,state,"far",here,now,std::move(source),covered);
            const auto& at=state.pendingKey.eye;
            if(over)state.rejected.reject(state.pendingKey.map,at.x,at.y,at.z,state.requested);
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    // Warm the next 64-yard cell before the active crop reaches the hold margin, or a wider crop once the far radius grew.
    const auto delta=state.active?here.eye-state.active->location.eye:NorthlightGI::Vec3{};
    const float crop=farCropRadius(farRadius);
    const bool warm=!state.active||state.active->location.map!=here.map||
        std::abs(delta.x)>48.f||std::abs(delta.y)>48.f||std::abs(delta.z)>40.f||crop>state.requested;
    if(warm&&!state.pending.valid()&&state.retiring.expired()&&now>=state.retryAt){
        try {
            const auto snap=[](float value){return std::round(value/64.f)*64.f;};
            const Location key{frame.map,{snap(here.eye.x),snap(here.eye.y),snap(here.eye.z)}};
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            if(state.rejected.blocks(key.map,key.eye.x,key.eye.y,key.eye.z,crop))return state.active&&farCasterCovers(state.active->location,here)?state.active:nullptr;
            state.requested=crop;state.pendingKey=key;
            state.pending=std::async(std::launch::async,[root,key,crop]{return buildFarCasters(root,key,crop);});
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    return state.active&&farCasterCovers(state.active->location,here)?state.active:nullptr;
}

#include "terrain_shadow_casters.inl"
