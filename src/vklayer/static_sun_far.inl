constexpr float FarCasterRadius=512.f,FarDepthSpan=1280.f;
// The base crop must cover the far cascade's cached square (StaticRadius half-width) at its corners; a grown far
// radius (flight, with terrain ground and reach loaded) widens it through farCropRadius.
static_assert(FarCasterRadius>=NorthlightShadowCascades::StaticRadius*1.4143f,"far caster crop must cover the far cascade");

// Static depth uses position, UV and exact nearest-sample coverage. Only the
// reflection pass needs a ray tree, per-vertex normals and diffuse images.
using CubeLists=std::array<std::vector<uint32_t>,6>;
struct RasterCasterVertex { NorthlightGI::Vec3 position;float u,v; };
static_assert(sizeof(RasterCasterVertex)==20);

Arena packRasterCasters(const Location& here,const NorthlightGI::WorldScene& scene,
                        const NorthlightCasterCoverage::Atlas* atlas,float radius,
                        uint64_t limit,std::string& error,const CubeLists* lists=nullptr){
    using namespace NorthlightGI;
    size_t triangles=scene.triangles.size();
    if(lists){
        triangles=0;
        for(const auto& list:*lists)triangles+=list.size();
    }
    if(!triangles){error="no casters in range";return {};}
    if(atlas&&atlas->planes.size()!=scene.materials.size()){error="missing cutout planes";return {};}
    const uint64_t size=sizeof(MirrorArenaHeader)+triangles*sizeof(WorldTriangle)+
        scene.vertices.size()*sizeof(RasterCasterVertex)+(atlas?
        scene.materials.size()*sizeof(MirrorArenaMaterial)+atlas->words.size()*4ull:0);
    if(size>limit){
        error="arena byte limit exceeded";
        Arena rejected;rejected.overBudget=true;return rejected;
    }
    Arena result{here,{}};
    result.radius=radius;
    auto& words=result.words;
    words.reserve(size_t(size/4));
    words.resize(sizeof(MirrorArenaHeader)/4);
    auto append=[&](const auto& value){
        const auto offset=words.size();
        words.resize(offset+sizeof value/4);
        std::memcpy(words.data()+offset,&value,sizeof value);
    };
    MirrorArenaHeader head{};
    head.faces=uint32_t(words.size());
    if(lists){
        for(unsigned f=0;f<lists->size();++f){
            for(auto index:(*lists)[f])append(scene.triangles[index]);
            result.cubeOffsets[f+1]=result.cubeOffsets[f]+uint32_t((*lists)[f].size());
        }
    }else if(const auto* data=scene.triangles.data();data&&!scene.triangles.spooled()){
        const auto bytes=triangles*sizeof(WorldTriangle);
        words.resize(head.faces+bytes/4);
        std::memcpy(words.data()+head.faces,data,bytes);
    }else for(const auto& face:scene.triangles)append(face);
    head.vertices=uint32_t(words.size());
    if(const auto* src=scene.vertices.data();!lists&&src&&!scene.vertices.spooled()){
        constexpr auto stride=sizeof(RasterCasterVertex)/4;
        const auto count=scene.vertices.size();
        words.resize(head.vertices+count*stride);
        auto* dst=words.data()+head.vertices;
        for(size_t i=0;i<count;++i,dst+=stride){
            const RasterCasterVertex v{src[i].position,src[i].u,src[i].v};
            std::memcpy(dst,&v,sizeof v);
        }
    }else for(const auto& v:scene.vertices)append(RasterCasterVertex{v.position,v.u,v.v});
    head.materials=uint32_t(words.size());
    if(atlas){
        for(size_t i=0;i<scene.materials.size();++i){
            const auto& m=scene.materials[i];
            const auto& p=atlas->planes[i];
            append(MirrorArenaMaterial{{},p.width?m.alphaCutoff:0.f,p.offset,p.width,p.height,
                                       m.addressU|(m.addressV<<4),{}});
        }
        head.texels=uint32_t(words.size());
        words.insert(words.end(),atlas->words.begin(),atlas->words.end());
    }
    head.faceCount=uint32_t(triangles);head.version=4;
    std::memcpy(words.data(),&head,sizeof head);
    if(!lists)result.sunPages=NorthlightShadowBounds::DirectionalPages::build(scene,nlvk::SunPageDraw::Limit);
    return result;
}

// The crop half-width that covers the far cascade's cached square at its corners (512 at the base far radius).
float farCropRadius(float farRadius){
    return std::max(FarCasterRadius,std::ceil(farRadius*NorthlightShadowCascades::CacheScale*1.4143f/64.f)*64.f);
}

// Project only accepted materials. Peak source lifetime ends with the model,
// even when a dense city has more than 256 MiB of distinct cutout images.
Arena buildSunCasters(const std::filesystem::path& root,const Location& here,
                      const NorthlightGI::Vec3& extent,uint32_t categories,const char* label){
    using namespace NorthlightGI;
    const Vec3 low=here.eye-extent,high=here.eye+extent;
    const auto files=casterTileFiles(root,here,low,high);
    WorldScene scene;
    std::string error;
    NorthlightCasterCoverage::Atlas coverage(ArenaBudget);
    Arena result;
    if(files.empty())error="centre geometry tile unavailable";
    else if(loadDepthCasters(files,NorthlightFiles::pathUtf8(root/"models"),low,high,scene,error,categories,
                                [](uint64_t bytes){return bytes<=ResidentBudget;},coverage.projection()))
        result=packRasterCasters(here,scene,&coverage,extent.x,ArenaBudget,error);
    if(result.words.empty()){
        result.overBudget=result.overBudget||coverage.overBudget||error==RegionGeometryLimit;
        logf("STATICSUN %s cache refused map=%s tiles=%zu reason=%s",label,here.map.c_str(),files.size(),
             error.empty()?"geometry load failed":error.c_str());
    }
    return result;
}

// Models only (category mask 14): terrain has its own arena out to the regional reach.
Arena buildFarCasters(const std::filesystem::path& root,Location here,float radius,bool residentBase){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const auto attempt=[&](float crop){
        return buildSunCasters(root,here,{crop,crop,FarDepthSpan*.5f},14,"far");
    };
    auto result=attempt(radius);
    // A grown crop that no longer fits the arena falls back to the base crop rather than losing the far map.
    if(result.words.empty()&&result.overBudget&&radius>FarCasterRadius){
        // The same cell already owns the complete fallback. Replacing it
        // would duplicate its upload and invalidate the cached cascade.
        if(residentBase){
            result.reuseBase=true;
            logf("STATICSUN far cache crop %.0f over budget, retaining resident crop",radius);
            return result;
        }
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
bool adoptSunArena(Device* dev,nlvk::static_mirror::FarState& state,const char* label,const Location& here,uint64_t now,Arena source,bool covered){
    if(!source.words.empty()&&covered&&state.retiring.expired()){
        if(auto next=uploadStaticMirror(dev,source)){
            state.retiring=state.active;state.active=std::move(next);
            state.radius=source.radius;state.reach=source.reach;state.ground=source.ground;state.flight=source.flight;
            logf("STATICSUN %s cache ready map=%s faces=%u bytes=%llu",label,here.map.c_str(),state.active->faceCount,
                 static_cast<unsigned long long>(state.active->bytes));
            return true;
        }
        state.retryAt=now+3000;
    }else if(source.words.empty())state.retryAt=now+3000;
    return false;
}

// The reflected scenery can't stand in here, it leaves out small and indoor models.
std::shared_ptr<const DeviceArena> staticSunNearCasters(Device* dev,const nlvk::FrameState& frame){
    if(!NorthlightLocalLights::safeMap(frame.map)||
       !std::all_of(frame.position,frame.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
    const Location here{frame.map,{frame.position[0],frame.position[1],frame.position[2]}};
    std::lock_guard<std::mutex> guard(hostLock);
    auto& state=dev->host.staticSunNear;
    const auto now=GetTickCount64();
    if(state.pending.valid()&&state.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try {
            auto source=state.pending.get();
            const bool covered=source.location.covers(here);
            adoptSunArena(dev,state,"near",here,now,std::move(source),covered);
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    if(state.active&&state.active->location.covers(here))return state.active;
    if(!state.pending.valid()&&state.retiring.expired()&&now>=state.retryAt){
        try {
            const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
            state.pending=std::async(std::launch::async,[root,here]{
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                return buildSunCasters(root,here,{CoverageRadius,CoverageRadius,220.f},15,"near");
            });
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    if(state.active&&state.active->location.serves(here))return state.active;
    return {};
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
            // A retained base needs neither a retry delay nor a rejection
            // entry. If the device dropped it, warm below starts a new job.
            if(!source.reuseBase){
                const bool covered=farCasterCovers(source.location,here),over=source.overBudget&&source.words.empty();
                adoptSunArena(dev,state,"far",here,now,std::move(source),covered);
                const auto& at=state.pendingKey.eye;
                if(over)state.rejected.reject(state.pendingKey.map,at.x,at.y,at.z,state.requested);
            }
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
            const bool residentBase=state.active&&state.radius>=FarCasterRadius&&state.active->location.sameCell(key);
            state.pending=std::async(std::launch::async,[root,key,crop,residentBase]{return buildFarCasters(root,key,crop,residentBase);});
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    return state.active&&farCasterCovers(state.active->location,here)?state.active:nullptr;
}

#include "terrain_shadow_casters.inl"
