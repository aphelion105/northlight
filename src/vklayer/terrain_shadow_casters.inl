// Terrain casters out to the regional shadow reach (`terrain_radius` in shadow-range-profiles.ini), in an arena of their
// own beside the far models: D3D9 widens only the terrain caster load (world_region_build.inl), so there is no third map;
// the arena is drawn into the existing far map. Reach rule: terrain_shadow_reach.h. A crop that exceeds the geometry cap,
// arena budget or device storage range is retried at the base reach (NorthlightTerrainReach::memoryRefused).

// Terrain ground and the flight reach it implies are read back from the finished arena (D3D9: world_region_build.inl:220-224).
Arena buildTerrainCasters(const std::filesystem::path& root,Location here,float reach,float flightReach,uint64_t arenaLimit){
    using namespace NorthlightGI;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const Vec3 center=here.eye;
    const auto refused=[&](bool overBudget){
        Arena result;
        result.location=std::move(here);result.reach=reach;result.overBudget=overBudget;
        return result;
    };
    const bool extended=NorthlightTerrainReach::extended(reach);
    const float fullRadius=std::max(NorthlightRegionalShadow::DefaultRadius,flightReach);
    std::function<bool(Vec3,Vec3)> terrainFilter,chunkFilter;
    if(extended){
        terrainFilter=[center,fullRadius](Vec3 lo,Vec3 hi){return NorthlightRegionalShadow::selected(center,lo,hi,fullRadius);};
        chunkFilter=[center,fullRadius](Vec3 lo,Vec3 hi){return NorthlightRegionalShadow::selectedChunk(center,lo,hi,fullRadius);};
    }
    const int tx=int(std::floor((NorthlightRegionalFog::WorldZero-center.y)/NorthlightRegionalFog::TileSize));
    const int ty=int(std::floor((NorthlightRegionalFog::WorldZero-center.x)/NorthlightRegionalFog::TileSize));
    const int tiles=int(std::ceil(reach/NorthlightRegionalFog::TileSize));
    std::vector<std::string> files;
    const double zero=NorthlightRegionalFog::WorldZero,size=NorthlightRegionalFog::TileSize;
    for(int y=ty-tiles;y<=ty+tiles;++y)for(int x=tx-tiles;x<=tx+tiles;++x){
        if(terrainFilter&&!terrainFilter(Vec3(float(zero-(y+1)*size),float(zero-(x+1)*size),-100000.f),Vec3(float(zero-y*size),float(zero-x*size),100000.f)))continue;
        const auto path=root/here.map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        std::error_code error;
        if(std::filesystem::is_regular_file(path,error))files.push_back(NorthlightFiles::pathUtf8(path));
    }
    if(files.empty()){
        logf("STATICSUN terrain cache refused map=%s tiles=0 reason=terrain tiles unavailable",here.map.c_str());
        return refused(false);
    }
    WorldScene scene;
    std::string error;
    NorthlightCasterCoverage::Atlas coverage(arenaLimit);
    if(!loadDepthCasters(files,NorthlightFiles::pathUtf8(root/"models"),Vec3(center.x-reach,center.y-reach,-100000.f),
                            Vec3(center.x+reach,center.y+reach,center.z+reach),scene,error,1,
                            [](uint64_t bytes){return bytes<=ResidentBudget;},coverage.projection(),terrainFilter,chunkFilter)){
        logf("STATICSUN terrain cache refused map=%s tiles=%zu reason=%s",here.map.c_str(),files.size(),error.empty()?"geometry load failed":error.c_str());
        return refused(coverage.overBudget||error==RegionGeometryLimit);
    }
    const float ground=NorthlightFlightShadow::ground(scene,center);
    float flight=flightReach;
    if(!flight&&std::isfinite(ground)&&center.z-ground>128.f)
        flight=NorthlightFlightShadow::terrainReach(NorthlightFlightShadow::coverage(center,ground,4096.f).radius);
    auto result=packRasterCasters(here,scene,&coverage,reach,arenaLimit,error);
    if(result.words.empty()){
        logf("STATICSUN terrain cache refused map=%s tiles=%zu reason=%s",here.map.c_str(),files.size(),error.c_str());
        return refused(result.overBudget);
    }
    result.reach=reach;result.overBudget=false;
    result.ground=ground;result.flight=flight;
    return result;
}

// Terrain crops are wide, so the active arena holds across a 224-yard drift and the next one is warmed past 160.
bool terrainCasterCovers(const Location& location,const Location& here){
    if(location.map!=here.map)return false;
    const auto delta=location.eye-here.eye;
    return std::abs(delta.x)<=224.f&&std::abs(delta.y)<=224.f&&std::abs(delta.z)<=128.f;
}

const NorthlightRegionalShadow::Table& shadowRangeTable(){
    static const NorthlightRegionalShadow::Table table=[]{
        NorthlightRegionalShadow::Table loaded;
        std::string error;
        if(!NorthlightRegionalShadow::load(NorthlightFiles::pathUtf8(settingsRoot()/"shadow-range-profiles.ini"),loaded,error)){
            loaded=NorthlightRegionalShadow::Table();
            logf("SHADOWRANGE profiles unavailable (%s); default reach %.0f",error.c_str(),NorthlightRegionalShadow::DefaultRadius);
        }else logf("SHADOWRANGE profiles loaded");
        return loaded;
    }();
    return table;
}

LayerZone terrainZone;

std::shared_ptr<const DeviceArena> staticSunTerrainCasters(Device* dev,const nlvk::FrameState& frame){
    if(!NorthlightLocalLights::safeMap(frame.map)||
       !std::all_of(frame.position,frame.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
    const Location here{frame.map,{frame.position[0],frame.position[1],frame.position[2]}};
    std::lock_guard<std::mutex> guard(hostLock);
    auto& state=dev->host.staticSunTerrain;
    auto& memo=dev->host.terrainReach;
    if(memo.map!=frame.map){
        memo.map=frame.map;++memo.generation;
        memo.reach={};memo.zone=~0u;memo.logged=0.f;
        state.retryAt=0;
    }
    const auto now=GetTickCount64();
    const uint32_t tick=uint32_t(now);
    if(state.pending.valid()&&state.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        const bool current=memo.pendingGeneration==memo.generation;
        try {
            auto source=state.pending.get();
            // Stale refusals must neither lower the new region's reach nor postpone its first build.
            if(current&&terrainCasterCovers(source.location,here)){
                if(source.overBudget&&NorthlightTerrainReach::memoryRefused(memo.reach,source.reach,tick)){
                    logf("SHADOWRANGE map=%s reach reduced from=%.0f to=%.0f reason=terrain memory budget",here.map.c_str(),source.reach,NorthlightTerrainReach::BaseReach);
                    state.retryAt=0;
                }else adoptSunArena(dev,state,"terrain",here,now,std::move(source),true);
            }
        }catch(const std::exception&){if(current&&terrainCasterCovers(state.pendingKey,here))state.retryAt=now+3000;}
    }
    bool wait=false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    wait=pose&&!std::strncmp(pose,"static-sun",10);
#endif
    const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
    const uint32_t zone=terrainZone.at(settingsRoot(),frame.map,here.eye.x,here.eye.y,wait);
    const float profile=nlvk::terrainProfileReach(shadowRangeTable(),frame.map,zone);
    const bool covered=state.active&&terrainCasterCovers(state.active->location,here);
    const float flight=covered?state.flight:0.f;
    const float wanted=nlvk::terrainWantedReach(memo.reach,profile,flight,tick);
    const auto delta=state.active?here.eye-state.active->location.eye:NorthlightGI::Vec3{};
    const bool warm=!state.active||state.active->location.map!=here.map||
        std::abs(delta.x)>160.f||std::abs(delta.y)>160.f||std::abs(delta.z)>96.f||wanted>state.reach;
    if(warm&&!state.pending.valid()&&state.retiring.expired()&&now>=state.retryAt){
        try {
            const auto snap=[](float value){return std::round(value/128.f)*128.f;};
            const Location key{frame.map,{snap(here.eye.x),snap(here.eye.y),snap(here.eye.z)}};
            if(zone!=memo.zone||wanted!=memo.logged){
                logf("SHADOWRANGE map=%s zone=%u reach=%.0f profile=%.0f flight=%.0f",frame.map,zone,wanted,profile,flight);
                memo.zone=zone;memo.logged=wanted;
            }
            state.requested=wanted;state.pendingKey=key;memo.pendingGeneration=memo.generation;
            const auto limit=std::min<uint64_t>(ArenaBudget,dev->host.staticMirror.maxRange);
            state.pending=std::async(std::launch::async,[root,key,wanted,flight,limit]{return buildTerrainCasters(root,key,wanted,flight,limit);});
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    return covered?state.active:nullptr;
}
