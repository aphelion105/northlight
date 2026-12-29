// Best case for hardware first hits: record a static pass's first hits, rerun the identical pass with them
// already available, and compare against repeated CPU runs. Same passes and caches as the Vulkan layer's solver.
#include "catalogue_bounce.h"
#include "gi_solve_pool.h"
#include "probe_detail_volume.h"
#include "probe_first_hit_replay_hook.h"
#include "scene_source_cache.h"
#include "utf8_path.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <unordered_map>

using namespace NorthlightGI;

namespace {
enum class Mode {Cpu,Record,Replay};
Mode mode=Mode::Cpu;
struct Hits {std::array<RayHit,64> ray{};uint64_t recorded=0;};
struct KeyHash {size_t operator()(ProbeGridKey k)const{return probeSeed(k);}};
std::unordered_map<ProbeGridKey,Hits,KeyHash> recording;
std::mutex recordingMutex;
std::atomic<uint64_t> replayed{0},missing{0};
uint64_t epoch=1;

Hits* hitsFor(Vec3 position){
    thread_local Vec3 last;thread_local uint64_t lastEpoch=0;thread_local Hits* entry=nullptr;
    if(lastEpoch==epoch&&last.x==position.x&&last.y==position.y&&last.z==position.z)return entry;
    ProbeGridKey key;entry=nullptr;
    if(probeGridKey(position,key)){
        if(mode==Mode::Record){std::lock_guard<std::mutex> lock(recordingMutex);entry=&recording[key];}
        else{const auto found=recording.find(key);if(found!=recording.end())entry=&found->second;}
    }
    last=position;lastEpoch=epoch;return entry;
}
void require(bool ok,const char* what){if(!ok){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
double nowMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
}

RayHit northlightReplayFirstHit(const BVH& bvh,Vec3 position,Vec3 direction,unsigned ray,float maxDistance){
    if(mode==Mode::Cpu)return bvh.trace(position,direction,.0005f,maxDistance);
    Hits* hits=hitsFor(position);
    if(mode==Mode::Replay){
        if(hits&&hits->recorded>>ray&1){replayed.fetch_add(1,std::memory_order_relaxed);return hits->ray[ray];}
        ++missing;
    }
    const RayHit hit=bvh.trace(position,direction,.0005f,maxDistance);
    if(mode==Mode::Record&&hits){hits->ray[ray]=hit;hits->recorded|=uint64_t(1)<<ray;}
    return hit;
}

namespace {
void append(std::string& out,const void* data,size_t size){out.append(static_cast<const char*>(data),size);}
std::string bytes(const std::vector<ProbeAtlasEntry>& atlas){
    std::string out;
    for(const auto& e:atlas){
        if(!e.occupied)continue;
        const Probe& p=e.probe;
        append(out,&e.key,sizeof(e.key));append(out,p.sh,sizeof(p.sh));append(out,p.moments,sizeof(p.moments));
        append(out,&p.samples,sizeof(p.samples));append(out,&p.backFaceSamples,sizeof(p.backFaceSamples));
        out.push_back(char(p.valid));
    }
    return out;
}

struct Pass {double staticMs=0,detailMs=0;unsigned fresh=0,valid=0;std::string atlas;};
struct Caches {ProbeCache probes;ProbeVisibilityCache visibility;ProbeRelightCache relight;DetailProbeLayer detail;};

// The worker's static pass plus the detail refine that precedes its complete publish.
Pass solve(Caches& c,SolvePool* pool,const BVH& geometry,const PreparedLighting& light,unsigned rays,
           const std::string& map,Vec3 camera,Mode how){
    mode=how;++epoch;
    Pass pass;
    c.relight.configure(light,rays);
    const auto origin=probeWindowOrigin(camera);
    const auto order=probeSolveOrder(camera);
    StaticProbeSolve<ProbeRelightCache> solveStatic{c.relight,c.visibility,geometry,light,rays};
    const auto start=nowMs();
    solveProbePass(pool,c.probes,origin,order,solveStatic,[](unsigned){return true;},[](Vec3){},
                   [&](bool cached,bool valid){pass.fresh+=!cached;pass.valid+=valid;});
    pass.staticMs=nowMs()-start;
    mode=Mode::Cpu;
    const auto detailStart=nowMs();
    c.detail.refine(camera,1,map,pool,geometry,light,rays,[]{return false;},DetailProbeVolume::Count);
    pass.detailMs=nowMs()-detailStart;
    pass.atlas=bytes(c.probes.atlas());
    return pass;
}

struct Spread {double median,low,high;};
Spread spread(std::vector<double> values){
    std::sort(values.begin(),values.end());
    return {values[values.size()/2],values.front(),values.back()};
}
}

// Usage: replay <world-cache> <runs> <rays> <bounces> <threads> <name> <map> <x> <y> <z> <step>
// step 0 times a cold window; otherwise the window at x is solved first and the one `step` yards further is timed.
int main(int argc,char** argv){
    require(argc==12,"usage");
    const std::filesystem::path root=NorthlightFiles::pathFromUtf8(argv[1]);
    const unsigned runs=std::atoi(argv[2]),rays=std::atoi(argv[3]),bounces=std::atoi(argv[4]),threads=std::atoi(argv[5]);
    const std::string name=argv[6],map=argv[7];
    const Vec3 start{float(std::atof(argv[8])),float(std::atof(argv[9])),float(std::atof(argv[10]))};
    const float step=float(std::atof(argv[11]));
    const Vec3 camera{start.x+step,start.y,start.z};
    require(runs>0&&rays>=6&&rays<=64,"runs and rays (the preflight takes at most 64)");

    // The layer's crop around the request (probe_gi.inl loadGeometry).
    const float radius=288.f;
    const Vec3 extent(radius,radius,320.f),low=start-extent,high=start+extent;
    const auto tile=[](float v){return int(std::floor((17066.666015625f-v)/533.333313f));};
    std::vector<std::string> files;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        if(std::filesystem::is_regular_file(path))files.push_back(NorthlightFiles::pathUtf8(path));
    }
    require(!files.empty(),"no world cache tiles at this position");
    SceneSourceCache sources;
    LocalSceneCache cache{LocalSceneCache::Limits{16u*1024u*1024u}};
    BVH geometry;std::string error;
    const auto loadStart=nowMs();
    require(cache.build(files,NorthlightFiles::pathUtf8(root/"models"),map,low,high,geometry,error,
                        [](uint64_t bytes){return bytes<=96u*1024u*1024u;},true,sources.provider(),
                        [&](const std::string& path){return sources.findIdentity(path);}),error.c_str());
    const double loadMs=nowMs()-loadStart;
    require(!geometry.scene().triangles.empty(),"empty geometry");

    Lighting lighting;
    lighting.sunDirection={.35f,-.4f,.85f};lighting.sunIrradiance={3.f,2.8f,2.5f};
    lighting.skyRadiance={.3f,.4f,.6f};lighting.maxBounces=bounces;
    NorthlightLocalLights::Cache lamps(NorthlightFiles::pathUtf8(root/"lights"));
    std::vector<NorthlightLocalLights::Light> raw;
    const float eye[]={start.x,start.y,start.z};
    if(lamps.loadLights(map,eye,NorthlightLocalLights::BounceRadius,raw))NorthlightLocalLights::appendBounce(raw,lighting.points);
    const auto light=prepareLighting(lighting);
    require(light.valid(),"lighting");
    const auto pool=makeSolvePool(threads);

    const auto run=[&](Mode how){
        Caches c;
        if(step!=0)solve(c,pool.get(),geometry,light,rays,map,start,Mode::Cpu);
        return solve(c,pool.get(),geometry,light,rays,map,camera,how);
    };
    const Pass reference=run(Mode::Record);
    uint64_t probes=0,hits=0;
    for(const auto& entry:recording){++probes;hits+=__builtin_popcountll(entry.second.recorded);}
    run(Mode::Replay);   // warm-up, with the CPU pass recorded above

    std::vector<double> cpu,replay,cpuTotal,replayTotal;
    for(unsigned i=0;i<runs;++i)for(unsigned k=0;k<2;++k){
        const Mode how=(i+k)%2?Mode::Replay:Mode::Cpu;   // alternate which goes first
        replayed=0;
        const Pass pass=run(how);
        require(pass.atlas==reference.atlas&&pass.fresh==reference.fresh&&pass.valid==reference.valid,"probe results changed");
        require(how==Mode::Cpu||replayed==hits,"replay did not serve every recorded hit");
        (how==Mode::Cpu?cpu:replay).push_back(pass.staticMs);
        (how==Mode::Cpu?cpuTotal:replayTotal).push_back(pass.staticMs+pass.detailMs);
    }
    require(missing==0,"replay searched for a hit that was not recorded");

    const auto c=spread(cpu),r=spread(replay),ct=spread(cpuTotal),rt=spread(replayTotal);
    const double gain=ct.median-rt.median,noise=ct.high-ct.low;
    std::printf("REPLAY %s map=%s threads=%u rays=%u bounces=%u triangles=%zu load=%.0fms new=%u valid=%u "
                "eligibleProbes=%llu eligibleRays=%llu\n",name.c_str(),map.c_str(),threads,rays,bounces,
                geometry.triangleCount(),loadMs,reference.fresh,reference.valid,
                (unsigned long long)probes,(unsigned long long)hits);
    std::printf("  static   cpu %.1f [%.1f-%.1f] ms, ideal %.1f [%.1f-%.1f] ms\n",c.median,c.low,c.high,r.median,r.low,r.high);
    std::printf("  complete cpu %.1f [%.1f-%.1f] ms, ideal %.1f [%.1f-%.1f] ms, gain %.1f ms (%.1f%%), "
                "with load %.1f%%, cpu variation %.1f ms: %s\n",ct.median,ct.low,ct.high,rt.median,rt.low,rt.high,
                gain,100*gain/ct.median,100*gain/(ct.median+loadMs),noise,gain>noise?"BEYOND_VARIATION":"WITHIN_VARIATION");
}
