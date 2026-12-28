// The heights of the ground and the liquids around the camera (tideglass_ground_field.h). Water, slime and the contact
// ripples read them as sSeabed and sShore. The terrain comes from the world cache, the liquids from their archive.

// This frame's height textures. No bed view: nothing is known here yet, so the liquids are drawn without a shore.
struct TideglassGroundMap {
    HostTexture bed,shore,rings;
    float ringArea[4]{};
    float origin[2]{};
    bool liquid=false;   // some liquid height is known nearby
    bool slime=false;    // the terrain itself holds slime, a pool inside a building has no bank
};

// Terrain triangles close to `at`, without the models that stand on them.
HostState::TideglassGround::Terrain loadTideglassTerrain(const std::filesystem::path& root,const std::string& map,NorthlightGI::Vec3 at,bool coarse){
    using namespace NorthlightGI;
    const float Reach=GroundMap::kArea*(coarse?2.f:.5f)+HostState::TideglassGround::TerrainDrift+48.f;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    HostState::TideglassGround::Terrain result{map,at,{}};
    // Same height range as D3D9. Terrain far below a floating city is not the bed of its canals.
    constexpr float Height=320.f;
    const Vec3 low(at.x-Reach,at.y-Reach,at.z-Height),high(at.x+Reach,at.y+Reach,at.z+Height);
    const auto files=casterTileFiles(root,{map,at},low,high);
    WorldScene scene;
    std::string error="terrain tiles unavailable";
    auto tree=std::make_shared<BVH>();
    if(!files.empty()&&loadDepthCasters(files,NorthlightFiles::pathUtf8(root/"models"),low,high,scene,error,1,
                                        [](uint64_t bytes){return bytes<=ResidentBudget;},
                                        [](uint32_t,const WorldMaterial&,std::string&){return true;})&&
       (scene.triangles.empty()||tree->build(std::move(scene),error))){
        result.known=true;
        if(tree->triangleCount())result.scene=std::move(tree);
    }else{
        static std::atomic<unsigned> logged{0};
        if(logged.fetch_add(1,std::memory_order_relaxed)<16)
            logf("TIDEGLASS terrain heights unavailable map=%s reason=%s",map.c_str(),error.c_str());
    }
    return result;
}

// Takes over finished work and starts what this camera needs next. Under hostLock.
void updateTideglassGround(Device* dev,const nlvk::FrameState& state,HostState::TideglassGround& ground,bool coarse){
    using Ground=HostState::TideglassGround;
    const NorthlightGI::Vec3 eye(state.position[0],state.position[1],state.position[2]);
    const auto now=GetTickCount64();
    if(ground.map!=state.map){
        ground.map=state.map;ground.heights.reset();ground.window={};ground.terrain={};ground.retryAt=0;
    }
    if(ground.loading.valid()&&ground.loading.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        Ground::Terrain loaded;
        try {loaded=ground.loading.get();} catch(const std::exception&){}
        if(!loaded.known)ground.retryAt=now+5000;
        else if(loaded.map==ground.map)ground.terrain=std::move(loaded);
    }
    const auto drift=eye-ground.terrain.at;
    const bool stale=!ground.terrain.known||std::max({std::abs(drift.x),std::abs(drift.y),std::abs(drift.z)})>Ground::TerrainDrift;
    if(stale&&!ground.loading.valid()&&now>=ground.retryAt){
        const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
        try {ground.loading=std::async(std::launch::async,loadTideglassTerrain,root,ground.map,eye,coarse);}
        catch(const std::exception&){ground.retryAt=now+5000;}
    }
    if(auto* archive=tideglassLiquidArchive(dev)){
        float submerged=0;
        archive->sample(ground.map,state.position,submerged);
        // The last window stays in use while the next one loads.
        if(archive->window.cells)ground.window=archive->window;
    }
    ground.wanted=Ground::Field::keyAt(ground.map,state.position,ground.window,ground.terrain.scene);
    ground.field.update(ground.wanted,{coarse,true,!coarse},[]{SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);},
        [&](Ground::Field::Data& data){
            if(!data.liquid&&(coarse||!data.ground))return false;
            try {
                auto next=std::make_shared<Ground::Heights>();
                next->bed=std::move(data.bed);
                // Two channels would do, but filtering them is an optional feature of its own.
                next->shore.resize(2*data.shore.size());
                for(size_t i=0;i<data.shore.size();i+=2){
                    next->shore[2*i]=data.shore[i];next->shore[2*i+1]=data.shore[i+1];
                }
                std::copy_n(data.origin,2,next->origin);
                next->liquid=data.liquid;next->slime=data.slime;
                ground.heights=std::move(next);
                return true;
            } catch(const std::bad_alloc&){return false;}
        });
}

// Call it outside a render pass. Every caller in one frame gets the same heights.
// coarse: cells four times as wide, no shore texture. The bed's alpha holds the distance to lava instead.
TideglassGroundMap tideglassGroundMap(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,bool coarse=false){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    auto& ground=coarse?dev->host.tideglassFarGround:dev->host.tideglassGround;
    if(!state.camera||!NorthlightLocalLights::safeMap(state.map)||frame.world.key.owner!=cb||
       !std::all_of(state.position,state.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Off unless a test asks for it. The heights load in the background, so which frame first has them is luck.
    const char* wait=std::getenv("NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT");
    if(!wait)return {};
#endif
    std::shared_ptr<const HostState::TideglassGround::Heights> heights;
    auto& upload=coarse?frame.tideglassFarGround:frame.tideglassGround;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(ground.unavailable){
            if(!ground.logged){ground.logged=true;logf("TIDEGLASS ground heights unavailable: %s",ground.unavailable);}
            return {};
        }
        if(const auto frameId=worldFrame();!ground.updated||ground.frame!=frameId){
            ground.updated=true;ground.frame=frameId;
            updateTideglassGround(dev,state,ground,coarse);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            for(const auto end=GetTickCount64()+std::strtoull(wait,nullptr,10);GetTickCount64()<end;updateTideglassGround(dev,state,ground,coarse)){
                if(!ground.loading.valid()&&ground.window.cells&&ground.field.settled(ground.wanted))break;
                Sleep(1);
            }
#endif
            ground.ready=ground.heights&&ground.field.reaches(ground.wanted);
        }
        if(!ground.ready)return {};
        heights=ground.heights;
        if(upload.source!=heights){
            upload.source.reset();
            constexpr uint32_t cells=GroundMap::kCells,texel=4*sizeof(float);
            if(!hostUploadImmutable(dev,upload.bed,heights->bed.data(),cells,cells,VK_FORMAT_R32G32B32A32_SFLOAT,texel)||
               (!coarse&&!hostUploadImmutable(dev,upload.shore,heights->shore.data(),cells,cells,VK_FORMAT_R32G32B32A32_SFLOAT,texel))){
                ground.unavailable="its textures could not be created";
                return {};
            }
            upload.source=heights;
        }
        if(!ground.logged){
            ground.logged=true;
            logf("TIDEGLASS %sground heights active map=%s terrain=%d liquid=%d slime=%d",coarse?"distant ":"",state.map,int(ground.terrain.scene!=nullptr),
                 int(heights->liquid),int(heights->slime));
        }
    }
    TideglassGroundMap out;
    out.bed=hostImmutableTexture(dev,cb,upload.bed,nlvk::Family::Tideglass,"Tideglass ground upload");
    if(!coarse)out.shore=hostImmutableTexture(dev,cb,upload.shore,nlvk::Family::Tideglass,"Tideglass shore upload");
    if(!out.bed.view||(!coarse&&!out.shore.view))return {};
    std::copy_n(heights->origin,2,out.origin);
    out.liquid=heights->liquid;out.slime=heights->slime;
    record(cb,"NORTHLIGHT_TIDEGLASS_GROUND_HEIGHTS");
    return out;
}

// Once a frame, whether or not any liquid is on screen.
void updateTideglassWetness(Device* dev,const nlvk::FrameState& state,const Config& config,float trackedRain){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const auto frameId=worldFrame();
    auto now=GetTickCount64();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Every world frame counts as this many milliseconds.
    if(const char* step=std::getenv("NORTHLIGHT_TEST_GROUND_WETNESS_MS"))now=frameId*std::strtoull(step,nullptr,10);
#endif
    float rain=config.testRain>=0.f?config.testRain:trackedRain;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* last=std::getenv("NORTHLIGHT_TEST_GROUND_RAIN_FRAMES");last&&frameId>std::strtoull(last,nullptr,10))rain=0;
#endif
    std::lock_guard<std::mutex> guard(hostLock);
    auto& wetness=dev->host.groundWetness;
    if(!wetness.advanceOnce(frameId,state.map,now,rain,config.puddleFillSeconds,config.puddleDrySeconds))return;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    logf("TIDEGLASS ground wetness frame=%llu value=%.5f rain=%.2f",frameId,wetness.value(),wetness.rain());
#endif
}
