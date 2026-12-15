// Terrain casters out to the regional shadow reach (`terrain_radius` in shadow-range-profiles.ini), in an arena of their
// own beside the far models: D3D9 widens only the terrain caster load (world_region_build.inl), so there is no third map;
// the arena is drawn into the existing far map. Reach rule: terrain_shadow_reach.h. The layer has no memory sample, so
// the arena budget is the only limit: a build it refuses is retried at the base reach (NorthlightTerrainReach::memoryRefused).

// Terrain ground and the flight reach it implies are read back from the finished arena (D3D9: world_region_build.inl:220-224).
Arena buildTerrainCasters(const std::filesystem::path& root,Location here,float reach,float flightReach){
    using namespace NorthlightGI;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    const Vec3 center=here.eye;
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
        return Arena{};
    }
    WorldScene scene;
    std::string error;
    NorthlightCasterCoverage::Atlas coverage(ArenaBudget);
    if(!loadDepthCasters(files,NorthlightFiles::pathUtf8(root/"models"),Vec3(center.x-reach,center.y-reach,-100000.f),
                            Vec3(center.x+reach,center.y+reach,center.z+reach),scene,error,1,
                            [](uint64_t bytes){return bytes<=ResidentBudget;},coverage.projection(),terrainFilter,chunkFilter)){
        logf("STATICSUN terrain cache refused map=%s tiles=%zu reason=%s",here.map.c_str(),files.size(),error.empty()?"geometry load failed":error.c_str());
        Arena rejected;rejected.overBudget=coverage.overBudget||error==RegionGeometryLimit;return rejected;
    }
    const float ground=NorthlightFlightShadow::ground(scene,center);
    float flight=flightReach;
    if(!flight&&std::isfinite(ground)&&center.z-ground>128.f)
        flight=NorthlightFlightShadow::terrainReach(NorthlightFlightShadow::coverage(center,ground,4096.f).radius);
    auto result=packRasterCasters(here,scene,&coverage,reach,ArenaBudget,error);
    if(result.words.empty())logf("STATICSUN terrain cache refused map=%s tiles=%zu reason=%s",here.map.c_str(),files.size(),error.c_str());
    result.reach=reach;result.overBudget=result.overBudget&&result.words.empty();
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

// Per device: the shared fallback state, and what the last SHADOWRANGE line said. Guarded by hostLock.
struct TerrainReachMemo {
    NorthlightTerrainReach::State reach;
    std::string map;
    uint32_t zone=~0u;
    float logged=0.f;
};
std::unordered_map<Device*,TerrainReachMemo> terrainReachMemo;
LayerZone terrainZone;

std::shared_ptr<const DeviceArena> staticSunTerrainCasters(Device* dev,const nlvk::FrameState& frame){
    if(!NorthlightLocalLights::safeMap(frame.map)||
       !std::all_of(frame.position,frame.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
    const Location here{frame.map,{frame.position[0],frame.position[1],frame.position[2]}};
    std::lock_guard<std::mutex> guard(hostLock);
    auto& state=dev->host.staticSunTerrain;
    TerrainReachMemo* memo;
    try {memo=&terrainReachMemo[dev];}catch(const std::bad_alloc&){return {};}
    if(memo->map!=frame.map){memo->map=frame.map;memo->reach=NorthlightTerrainReach::State();memo->zone=~0u;memo->logged=0.f;}
    const auto now=GetTickCount64();
    const uint32_t tick=uint32_t(now);
    if(state.pending.valid()&&state.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try {
            auto source=state.pending.get();
            const bool covered=terrainCasterCovers(source.location,here),over=source.overBudget;
            const float used=source.reach;
            adoptSunArena(dev,state,"terrain",here,now,std::move(source),covered);
            // An extended reach the arena refused is rebuilt at the base reach at once.
            if(over&&NorthlightTerrainReach::memoryRefused(memo->reach,used,tick)){
                logf("SHADOWRANGE map=%s reach reduced from=%.0f to=%.0f reason=arena budget",here.map.c_str(),used,NorthlightTerrainReach::BaseReach);
                state.retryAt=0;
            }
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    bool wait=false;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    wait=pose&&!std::strncmp(pose,"static-sun",10);
#endif
    const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
    const uint32_t zone=terrainZone.at(settingsRoot(),frame.map,here.eye.x,here.eye.y,wait);
    const float profile=nlvk::terrainProfileReach(shadowRangeTable(),frame.map,zone);
    const float wanted=nlvk::terrainWantedReach(memo->reach,profile,state.flight,tick);
    const auto delta=state.active?here.eye-state.active->location.eye:NorthlightGI::Vec3{};
    const bool warm=!state.active||state.active->location.map!=here.map||
        std::abs(delta.x)>160.f||std::abs(delta.y)>160.f||std::abs(delta.z)>96.f||wanted>state.reach;
    if(warm&&!state.pending.valid()&&state.retiring.expired()&&now>=state.retryAt){
        try {
            const auto snap=[](float value){return std::round(value/128.f)*128.f;};
            const Location key{frame.map,{snap(here.eye.x),snap(here.eye.y),snap(here.eye.z)}};
            if(zone!=memo->zone||wanted!=memo->logged){
                logf("SHADOWRANGE map=%s zone=%u reach=%.0f profile=%.0f flight=%.0f",frame.map,zone,wanted,profile,state.flight);
                memo->zone=zone;memo->logged=wanted;
            }
            const float flight=state.flight;
            state.requested=wanted;
            state.pending=std::async(std::launch::async,[root,key,wanted,flight]{return buildTerrainCasters(root,key,wanted,flight);});
        }catch(const std::exception&){state.retryAt=now+3000;}
    }
    return state.active&&terrainCasterCovers(state.active->location,here)?state.active:nullptr;
}
