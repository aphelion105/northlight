#include "../src/vklayer/static_sun_rejection.h"
#include "caster_coverage.h"
#include "flight_shadow.h"
#include "terrain_shadow_reach.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <stdexcept>

// Exercise the real terrain worker and scheduler with controlled load, pack and upload outcomes.
namespace {
enum class Load { RegionLimit, AllocationDeferred, OversizedArena, Fits };
Load scenario=Load::RegionLimit;
constexpr uint64_t ArenaBudget=192,ResidentBudget=2*ArenaBudget;
}
namespace NorthlightGI {
Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
bool loadDepthCasters(const std::vector<std::string>&,const std::string&,Vec3,Vec3,
                      WorldScene&,std::string& error,uint32_t,const AllocationAdmission& admit,
                      const MaterialProjection&,const std::function<bool(Vec3,Vec3)>&,
                      const std::function<bool(Vec3,Vec3)>&){
    // world_gi.cpp reports the region's vertex/triangle cap independently of byte admission.
    if(scenario==Load::RegionLimit){error=RegionGeometryLimit;return false;}
    if(scenario==Load::AllocationDeferred&&!admit(512)){error="Geometry allocation deferred";return false;}
    return true;
}
}
namespace NorthlightLocalLights { bool safeMap(const char*){return true;} }
namespace nlvk { struct FrameState {const char* map;float position[3]{};}; }
namespace {
struct Location {std::string map;NorthlightGI::Vec3 eye;};
struct Arena {Location location;std::vector<uint32_t> words;float reach=0,ground=0,flight=0;bool overBudget=false;};
struct DeviceArena {Location location;};
struct FarState {
    std::future<Arena> pending;
    std::shared_ptr<const DeviceArena> active;
    std::weak_ptr<const DeviceArena> retiring;
    uint64_t retryAt=0;
    float reach=0,flight=0,requested=0;
    Location pendingKey;
};
struct Device {
    struct {
        FarState staticSunTerrain;
        nlvk::TerrainReachMemo terrainReach;
        struct {uint32_t maxRange=ArenaBudget;} staticMirror;
    } host;
};
std::mutex hostLock;
const std::filesystem::path layerDir="terrain-fixture/layer";
std::filesystem::path settingsRoot(){return layerDir.parent_path();}
struct LayerZone {uint32_t at(const std::filesystem::path&,const char*,float,float,bool){return 1;}};
void logf(const char*,...){}
#ifndef _WIN32
constexpr int THREAD_PRIORITY_BELOW_NORMAL=0;
int GetCurrentThread(){return 0;}
void SetThreadPriority(int,int){}
#endif
uint64_t GetTickCount64(){return 1000;}
Arena packRasterCasters(const Location& location,const NorthlightGI::WorldScene&,const NorthlightCasterCoverage::Atlas*,
                        float radius,uint64_t limit,std::string& error){
    const unsigned bytes=radius==NorthlightTerrainReach::BaseReach?32:scenario==Load::OversizedArena?256:128;
    Arena result;
    if(bytes>limit){error="arena byte limit exceeded";result.overBudget=true;}
    else {result.location=location;result.words.resize(bytes/4);}
    return result;
}
void adoptSunArena(Device* dev,FarState& state,const char*,const Location&,uint64_t now,Arena source,bool covered){
    if(source.words.empty()||source.words.size()*4>dev->host.staticMirror.maxRange){state.retryAt=now+3000;return;}
    assert(covered);
    state.active=std::make_shared<DeviceArena>(DeviceArena{source.location});
    state.reach=source.reach;
}
#include "../src/vklayer/terrain_shadow_casters.inl"

void checkTerrain(){
    constexpr float base=NorthlightTerrainReach::BaseReach;
    const nlvk::FrameState a{"Azeroth"},b{"Northrend"};
    if(!std::filesystem::create_directory(settingsRoot()))throw std::runtime_error("Expected a fresh fixture directory");
    const auto tiles=settingsRoot()/"world-cache/Azeroth";
    std::filesystem::create_directories(tiles);
    std::ofstream(tiles/"32_32.fg3");
    std::ofstream(settingsRoot()/"shadow-range-profiles.ini")<<"[default]\nterrain_radius = 2048\n";
    Device dev;
    auto& state=dev.host.staticSunTerrain;
    staticSunTerrainCasters(&dev,a);
    assert(state.pending.valid()&&state.requested==2048);
    state.pending.wait();
    staticSunTerrainCasters(&dev,a);
    assert(state.pending.valid()&&state.requested==base&&state.retryAt==0);
    state.pending.wait();
    staticSunTerrainCasters(&dev,a);
    assert(!state.pending.valid()&&state.retryAt==4000);
    staticSunTerrainCasters(&dev,b);
    assert(state.pending.valid()&&state.requested==2048);
    state.pending.wait();
    staticSunTerrainCasters(&dev,b);
    assert(!state.pending.valid()&&state.retryAt==4000); // Missing tiles.

    scenario=Load::AllocationDeferred;
    staticSunTerrainCasters(&dev,a);
    state.pending.wait();
    staticSunTerrainCasters(&dev,a);
    assert(!state.pending.valid()&&state.retryAt==4000&&!dev.host.terrainReach.reach.refused);

    // The global pack limit and a smaller device storage range both admit the base crop.
    const auto expectBase=[&](Load load,uint32_t maxRange){
        scenario=load;
        Device device;
        device.host.staticMirror.maxRange=maxRange;
        auto& terrain=device.host.staticSunTerrain;
        staticSunTerrainCasters(&device,a);
        assert(terrain.pending.valid()&&terrain.requested==2048);
        terrain.pending.wait();
        staticSunTerrainCasters(&device,a);
        assert(terrain.pending.valid()&&terrain.requested==base&&terrain.retryAt==0);
        terrain.pending.wait();
        auto active=staticSunTerrainCasters(&device,a);
        assert(active&&active->location.map==a.map&&terrain.reach==base&&!terrain.pending.valid());
    };
    expectBase(Load::OversizedArena,ArenaBudget);
    expectBase(Load::Fits,64);

    scenario=Load::OversizedArena;
    staticSunTerrainCasters(&dev,b);
    state.pending.wait();
    staticSunTerrainCasters(&dev,a);
    state.pending.wait();
    staticSunTerrainCasters(&dev,a);
    assert(state.pending.valid()&&state.requested==base&&state.retryAt==0);
    state.pending.wait();
    staticSunTerrainCasters(&dev,b);
    assert(state.pending.valid()&&state.requested==2048&&state.retryAt==0);
    state.pending.wait();

    // Same map, but the result no longer covers the camera.
    staticSunTerrainCasters(&dev,a);
    state.pending.wait();
    const nlvk::FrameState moved{"Azeroth",{512,0,0}};
    staticSunTerrainCasters(&dev,moved);
    assert(state.pending.valid()&&state.requested==2048&&state.retryAt==0);
    state.pending.wait();

    // Let a refused extended job finish after switching away and back to the same map.
    staticSunTerrainCasters(&dev,a);
    auto old=state.pending.get();
    assert(old.overBudget&&old.location.map==a.map&&old.reach==2048);
    std::promise<Arena> deferred;
    state.pending=deferred.get_future();
    staticSunTerrainCasters(&dev,b);
    deferred.set_value(std::move(old));
    staticSunTerrainCasters(&dev,a);
    assert(state.pending.valid()&&state.requested==2048&&state.retryAt==0);
    state.pending.wait();
    staticSunTerrainCasters(&dev,b);
    assert(state.pending.valid()&&state.requested==2048&&state.retryAt==0);
    state.pending.wait();
}
}
int main(){
    checkTerrain();
    NorthlightStaticSun::Rejection memo;
    // Nothing rejected yet: every build is allowed.
    assert(!memo.blocks("Northrend",64,128,192,512));
    memo.reject("Northrend",64,128,192,512);
    // The same snapped location and crop are not rebuilt: an over-budget arena cannot change.
    assert(memo.blocks("Northrend",64,128,192,512));
    // A different cell, crop, or map is a different build and is allowed.
    assert(!memo.blocks("Northrend",128,128,192,512));
    assert(!memo.blocks("Northrend",64,128,192,576));
    assert(!memo.blocks("Azeroth",64,128,192,512));
    // A later rejection replaces the earlier one.
    memo.reject("Northrend",128,128,192,512);
    assert(memo.blocks("Northrend",128,128,192,512)&&!memo.blocks("Northrend",64,128,192,512));
    memo.clear();
    assert(!memo.blocks("Northrend",128,128,192,512));
    return 0;
}
