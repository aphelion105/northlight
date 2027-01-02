// Exercise the real two-cascade solve, geometry cache and request queue without a GPU.
#if defined(_M_X64)||defined(__x86_64__)
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#else
#include <vulkan/vulkan_core.h>
#endif
#include <bitset>
#include "frame_pacing.h"
#include "probe_gi_state.h"
#include "ray_query_device.h"
#include "regional_fog.h"
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_probe_queue.h"
#endif
#include <cassert>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
using GI=nlvk::ProbeGi;
#ifndef _WIN32
int GetCurrentThread(){return 0;}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=-1;
void SetThreadPriority(int,int){}
unsigned GetTickCount(){return 0;}
uint64_t GetTickCount64(){return nlvk::FramePacing::nowNs()/1000000;}
#endif
std::vector<std::string> logged;   // solver thread only
void logf(const char* format,...){
    char line[1024];
    va_list args;
    va_start(args,format);
    std::vsnprintf(line,sizeof line,format,args);
    va_end(args);
    logged.emplace_back(line);
}
unsigned errors=0;
#define CHECK(test) do{if(!(test)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#test);++errors;}}while(false)
std::atomic<unsigned long long> presents{0};
#if defined(_M_X64)||defined(__x86_64__)
#include "probe_worker_mock.inc"
constexpr uint32_t gpu_probe_solve_comp_spv[4]={0x07230203u,0x00010400u,0,1};
struct Device:ProbeQueueDevice {
    GI probeGi;
    uint64_t deviceGeneration=1;
    VkPipelineCache northlightPipelineCache=VK_NULL_HANDLE;
    std::unique_ptr<nlvk::GpuStaticWorldScene<Device>> staticScene;
    nlvk::GpuProbeQueue<Device> probeQueue;
    explicit Device(bool rays=false){
        rayQuery.ready=rays;
        staticScene=std::make_unique<nlvk::GpuStaticWorldScene<Device>>(*this);
    }
};
#else
struct Device {
    VkDevice handle=VK_NULL_HANDLE;
    PFN_vkDestroyBuffer DestroyBuffer=nullptr;
    PFN_vkFreeMemory FreeMemory=nullptr;
    nlvk::RayQueryDevice rayQuery;
    GI probeGi;
};
#endif
bool failLight=false;
void failLightAllocation(){if(failLight)throw std::bad_alloc();}
// Check from a second thread to avoid recursively locking a non-recursive mutex.
GI* current=nullptr;
unsigned copies=0,unlocked=0;
struct CheckedFallback : GI::Atlas {
    void operator=(const GI::Atlas& old){
        ++copies;
        std::thread([&]{
            std::unique_lock<std::mutex> g(current->mutex,std::try_to_lock);
            if(g.owns_lock())++unlocked;
        }).join();
        GI::Atlas::operator=(old);
    }
};
bool failActor=false;
std::shared_ptr<NorthlightGI::BVH> actorAllocation(){
    if(failActor)throw std::bad_alloc();
    return std::make_shared<NorthlightGI::BVH>();
}
bool rejectActor=false;
template<class... Args> bool buildActor(NorthlightGI::BVH& next,Args&&... args){
    return !rejectActor&&next.buildActor(std::forward<Args>(args)...);
}
#include "probe_worker_solve.inc"

// Inject a one-shot launch failure. A successful worker exits without consuming
// the request so the test can check the pending/submitted pair deterministically.
unsigned starts=0;
namespace probegi {
auto newLights(const std::string& path){
    if(++starts==1)throw std::bad_alloc();
    return std::make_unique<NorthlightLocalLights::Cache>(path);
}
#include "probe_worker_loop.inc"
}
unsigned launches=0;
template<class... Args> std::thread launch(Args&&...){
    if(++launches==1)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    return std::thread([]{});
}
void submit(GI& gi,GI::Request request){
    using namespace probegi;
    const char* layerDir="layer";
    Device* dev=nullptr;
    const auto actors=std::move(request.actors);
#include "probe_worker_submit.inc"
}
}

#if defined(_M_X64)||defined(__x86_64__)
namespace {
using QueueState=nlvk::GpuProbeQueue<Device>::State;
const VkQueue GameQueue=reinterpret_cast<VkQueue>(uintptr_t(0x10));
constexpr float GpuLight=7;   // far brighter than anything the CPU finds on these maps

bool has(const char* text){
    return std::any_of(logged.begin(),logged.end(),[&](const std::string& line){return line.find(text)!=std::string::npos;});
}
bool sameProbes(const GI::Atlas& a,const GI::Atlas& b){
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[](const auto& x,const auto& y){
        const auto same=[](const auto& p,const auto& q){return p.x==q.x&&p.y==q.y&&p.z==q.z;};
        if(x.occupied!=y.occupied||!(x.key==y.key)||x.probe.valid!=y.probe.valid||x.probe.samples!=y.probe.samples)return false;
        for(unsigned i=0;i<4;++i)if(!same(x.probe.sh[i],y.probe.sh[i]))return false;
        for(unsigned i=0;i<6;++i)
            if(x.probe.moments[i].mean!=y.probe.moments[i].mean||x.probe.moments[i].meanSquare!=y.probe.moments[i].meanSquare)return false;
        return true;
    });
}
unsigned gpuLit(const GI::Atlas& atlas){
    return unsigned(std::count_if(atlas.begin(),atlas.end(),[](const auto& entry){return entry.occupied&&entry.probe.sh[0].x>=GpuLight;}));
}

// One device and its solver. The game's submits run on a thread of their own.
struct Session {
    Device device;
    probegi::Worker worker;
    std::function<void()> whenReady;   // replaces the submit hook
    explicit Session(bool rays=true,bool registerQueue=true):device(rays){
        logged.clear();
        worker.dev=&device;worker.cacheRoot="world-cache";
        if(registerQueue)device.probeQueue.addQueue(&device,GameQueue,0);
        ProbeQueueDevice::light=GpuLight;
    }
    ~Session(){
        current=&device.probeGi;
        ProbeQueueDevice::failCall={};
        if(ProbeQueueDevice::waitStatus==VK_TIMEOUT)ProbeQueueDevice::waitStatus=VK_SUCCESS;
        device.probeQueue.drain(&device,device.staticScene.get());
        CHECK(device.staticScene->drain()&&!device.staticScene->budget().used);
        CHECK(!ProbeQueueDevice::liveObjects&&IndexDevice::empty()&&!ProbeQueueDevice::freedEarly);
    }
    bool solve(const GI::Request& r){return solve(r,worker);}
    bool solve(const GI::Request& r,probegi::Worker& requester){
        current=&device.probeGi;
        std::atomic<bool> done{false};
        std::thread game([&]{
            while(!done){
                if(device.probeQueue.state()==QueueState::Ready){
                    if(whenReady)whenReady();
                    else device.probeQueue.onSubmit(&device,GameQueue,VK_SUCCESS);
                }
                std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        });
        const bool solved=probegi::solve(device.probeGi,requester,r,device.probeGi.stopFlag);
        done=true;game.join();
        return solved;
    }
    // Ask for another map, as the render thread does when the player teleports.
    void supersede(const GI::Request& r){
        std::lock_guard<std::mutex> lock(device.probeGi.mutex);
        device.probeGi.request=r;device.probeGi.request.map="elsewhere";device.probeGi.pending=true;
    }
    void resume(){std::lock_guard<std::mutex> lock(device.probeGi.mutex);device.probeGi.pending=false;}
    const GI::Atlas& atlas()const{return device.probeGi.published->atlas;}
    bool complete()const{return device.probeGi.published&&device.probeGi.published->complete;}
};

void loginBackdrop(GI::Request r){
    using namespace NorthlightGI;
    r.map="login";
    // The entire floor samples the red texel. Averaging the texture would turn it purple.
    const auto floor=[](bool simplified){
        WorldScene scene;
        scene.vertices.push_back({{-160,-160,-2},{0,0,1},.25f,.5f});
        scene.vertices.push_back({{160,-160,-2},{0,0,1},.25f,.5f});
        scene.vertices.push_back({{0,160,-2},{0,0,1},.25f,.5f});
        scene.triangles.push_back({0,1,2,0});
        WorldMaterial material;
        material.width=2;material.height=1;
        material.rgba={255,0,0,255,0,0,255,255};
        scene.materials.push_back(material);
        if(simplified)CHECK(simplifyStaticMaterial(material,scene.materials.front()));
        auto geometry=std::make_shared<BVH>();
        std::string error;
        CHECK(geometry->build(std::move(scene),error));
        return geometry;
    };
    GI::Atlas textured;
    {
        Session cpu(false);
        r.backdrop=floor(false);
        CHECK(cpu.solve(r)&&cpu.complete());
        textured=cpu.atlas();
        r.backdrop=floor(true);
        CHECK(cpu.solve(r)&&cpu.complete()&&!sameProbes(cpu.atlas(),textured));
    }
    Session session;
    CHECK(r.fast&&session.device.rayQuery.supportsProbeSolve());
    r.backdrop=floor(false);
    CHECK(session.solve(r)&&session.complete()&&sameProbes(session.atlas(),textured));
    CHECK(!has("GIRAYINDEX")&&!session.device.staticScene->budget().used);
    CHECK(!session.worker.gpuBatchSerial&&!ProbeQueueDevice::submits);
}

void equalSceneRevisions(GI::Request r){
    Session session;
    auto& scene=*session.device.staticScene;
    CHECK(session.solve(r)&&session.complete()&&gpuLit(session.atlas())==56);
    const auto first=scene.acquire();
    if(!first){CHECK(first);return;}

    // Another worker on the same device starts at revision one with different bounds.
    probegi::Worker other;
    other.dev=&session.device;other.cacheRoot="world-cache";
    auto shifted=r;
    shifted.geometryCentre.z+=16;
    CHECK(session.solve(shifted,other)&&session.complete());
    CHECK(other.geometryRevision==session.worker.geometryRevision);
    const auto second=scene.acquire();
    if(!second){CHECK(second);return;}
    CHECK(second->generation!=first->generation&&second->bounds.low!=first->bounds.low);
    CHECK(gpuLit(session.atlas())==56);

    // Force fresh probes without replacing the first worker's crop.
    r.rays*=2;
    CHECK(session.solve(r)&&session.complete()&&gpuLit(session.atlas())==56);
    const auto restored=scene.acquire();
    CHECK(restored&&restored->generation!=second->generation&&restored->bounds.low==first->bounds.low);
    r.rays*=2;
    CHECK(session.solve(r)&&session.complete()&&gpuLit(session.atlas())==64);
}

void preparationTimes(GI::Request r){
    Session session;
    auto& w=session.worker;
    const auto prepared=[]{
        std::vector<std::string> lines;
        for(const auto& line:logged)if(line.find(" prepared built=")!=std::string::npos)lines.push_back(line);
        return lines;
    };
    r.measure.id=71;
    w.captureMs=w.convertMs=-1;
    CHECK(probegi::loadGeometry(w,r,session.device.probeGi.stopFlag,[]{return true;})&&w.captureMs>=0&&w.convertMs>=0);
    w.captureMs=12.5;w.convertMs=3.25;
    CHECK(session.solve(r)&&session.complete());
    auto lines=prepared();
    CHECK(lines.size()==1&&lines[0].find("GIRAYINDEX revision=1 prepared built=1 reused=0 instances=1 total=")==0);
    CHECK(lines.size()==1&&lines[0].find(" ms capture=12.500 convert=3.250 record=")!=std::string::npos);
    CHECK(!w.captureMs&&!w.convertMs);
    CHECK(has("GIPREP revision=1 pass=1 ")&&has(" resolve=")&&has(" scan=")&&has(" load=")&&has(" blas=")&&has(" tlas="));
    CHECK(has("GIRAYQUEUE pass=1 fetched=")&&has(" submitBuckets=")&&has(" gpuBuckets="));
    CHECK(has("GICACHE request=71 arrival=71 pass=1 angular=0 initialCpu=8 ")&&has(" tailCpu=0 lostHits=0 "));
    CHECK(has("GIACTOR pass=1 applied=1 ")&&has("GIDETAIL pass=1 checks=4000 ")&&has(" accepted=")&&has(" timeout=none"));

    // More probes on the published scene prepare nothing.
    r.rays*=2;
    CHECK(session.solve(r)&&session.complete()&&prepared().size()==1);

    // Another requester takes the scene over, so the same crop is prepared again.
    probegi::Worker other;
    other.dev=&session.device;other.cacheRoot="world-cache";
    auto shifted=r;
    shifted.geometryCentre.z+=16;
    CHECK(session.solve(shifted,other)&&prepared().size()==2);
    r.rays*=2;
    CHECK(session.solve(r)&&session.complete());
    lines=prepared();
    CHECK(lines.size()==3&&lines[2].find("GIRAYINDEX revision=1 prepared built=0 reused=1 ")==0);
    CHECK(lines.size()==3&&lines[2].find(" ms capture=0.000 convert=0.000 record=")!=std::string::npos);
}

void gpuFailures(const GI::Request& r){
    GI::Atlas cpu;
    {
        Session session(false);
        CHECK(session.solve(r)&&session.complete());
        cpu=session.atlas();
        CHECK(!gpuLit(cpu)&&!has("GIRAY"));
    }
    {
        Session session;
        CHECK(session.solve(r)&&session.complete()&&ProbeQueueDevice::submits==1);
        CHECK(gpuLit(session.atlas())&&!sameProbes(session.atlas(),cpu)&&has("supplied=56 discarded=0"));
    }
    {
        Session session(true,false);
        CHECK(session.solve(r)&&session.complete()&&sameProbes(session.atlas(),cpu));
        CHECK(has("GIRAYINDEX revision=1 on the CPU: no compute queue registered"));
        session.device.probeQueue.addQueue(&session.device,GameQueue,0);
        auto retry=r;
        retry.rays*=2;
        CHECK(session.solve(retry)&&session.complete()&&!ProbeQueueDevice::submits);
        retry.geometryCentre.z+=64;
        retry.rays=r.rays;
        CHECK(session.solve(retry)&&session.complete()&&ProbeQueueDevice::submits);
    }
    struct Failure {const char* reason;unsigned submits;std::function<void(Session&)> inject;};
    const Failure failures[]={
        {"GIRAYINDEX revision=1 on the CPU: Static slice exceeds memory budget",0,[](Session& s){s.device.staticScene->budget().cap=0;}},
        {"GIRAYINDEX revision=1 on the CPU: GPU probe dispatch prepare refused",0,[](Session&){ProbeQueueDevice::failCall="CreateComputePipelines";}},
        {"GIRAYTRACE off: revision=1 Failed to create probe command resources",0,[](Session&){ProbeQueueDevice::failCall="CreateFence";}},
        {"GIRAYTRACE off: revision=1 Probe QueueSubmit failed",1,[](Session&){ProbeQueueDevice::submitStatus=VK_ERROR_OUT_OF_DEVICE_MEMORY;}},
        {"GIRAYTRACE off: revision=1 Device lost during probe QueueSubmit",1,[](Session&){ProbeQueueDevice::submitStatus=VK_ERROR_DEVICE_LOST;}},
        {"GIRAYINDEX revision=1 on the CPU: GPU probe solve timed out after 1000 ms",0,[](Session& s){s.whenReady=[]{};}},
        {"GIRAYINDEX revision=1 on the CPU: GPU probe solve timed out after 1000 ms",1,[](Session&){ProbeQueueDevice::waitStatus=VK_TIMEOUT;}},
        {"GIRAYTRACE off: revision=1 Probe fence wait failed",1,[](Session&){ProbeQueueDevice::waitStatus=VK_ERROR_UNKNOWN;}},
        {"GIRAYTRACE off: revision=1 Probe fence reset failed",1,[](Session&){ProbeQueueDevice::failCall="ResetFences";}},
        {"GIRAYTRACE off: revision=1 Device lost while waiting for probe fence",1,[](Session&){ProbeQueueDevice::waitStatus=VK_ERROR_DEVICE_LOST;}},
        {"GIRAYINDEX revision=1 on the CPU: GPU probe decode failed",1,[](Session& s){
            s.device.memory.memoryTypes[1].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
            ProbeQueueDevice::failCall="InvalidateMappedMemoryRanges";
        }},
        {"GIRAYINDEX revision=1 on the CPU: GPU probe decode failed",1,[](Session&){ProbeQueueDevice::light=0;}},
    };
    for(const auto& failure:failures){
        const auto before=errors;
        Session session;
        failure.inject(session);
        CHECK(session.solve(r)&&session.complete());
        CHECK(has(failure.reason)&&ProbeQueueDevice::submits==failure.submits);
        CHECK(has(" prepared built=")==(failure.submits||has("timed out")));
        CHECK(sameProbes(session.atlas(),cpu));
        if(errors!=before){
            std::fprintf(stderr,"expected: %s\n",failure.reason);
            for(const auto& line:logged)std::fprintf(stderr,"  %s\n",line.c_str());
        }
    }
    {
        auto median=r;median.fast=false;
        Session reference(false);
        CHECK(reference.solve(median));
        const auto expected=reference.atlas();
        Session session;
        CHECK(session.solve(median)&&session.complete()&&sameProbes(session.atlas(),expected));
        CHECK(!ProbeQueueDevice::submits&&has("GIRAYINDEX revision=1 on the CPU: GIFastBVH=0"));
    }

    // A replaced or stopped request drops its batch: no CPU retry, no completion and no late answer in the caches.
    enum class When {BeforeClaim,AfterClaim,Stop};
    for(const auto when:{When::BeforeClaim,When::AfterClaim,When::Stop}){
        Session session;
        auto& gi=session.device.probeGi;
        ProbeQueueDevice::waitStatus=VK_TIMEOUT;
        if(when==When::BeforeClaim)session.whenReady=[&]{session.supersede(r);};
        else ProbeQueueDevice::duringSubmit=[&]{
            if(when==When::AfterClaim)session.supersede(r);
            else{std::lock_guard<std::mutex> lock(gi.mutex);gi.stopping=true;}
        };
        CHECK(session.solve(r)&&!session.complete()&&session.worker.cancellations==1);
        CHECK(!has("on the CPU")&&!has("GIRAYTRACE off")&&!has("supplied=56"));
        CHECK(ProbeQueueDevice::submits==unsigned(when!=When::BeforeClaim));
        CHECK(session.device.probeQueue.state()==(when==When::BeforeClaim?QueueState::Idle:QueueState::Pending));
        if(when==When::Stop)continue;   // torn down with the batch still out
        ProbeQueueDevice::duringSubmit={};
        ProbeQueueDevice::waitStatus=VK_SUCCESS;
        CHECK(session.device.probeQueue.reclaim(&session.device,*session.device.staticScene));
        session.resume();
        session.device.rayQuery.ready=false;
        CHECK(session.solve(r)&&session.complete()&&sameProbes(session.atlas(),cpu));
    }

    // A batch that never ends holds the slot, so the next geometry stays on the CPU.
    {
        auto next=r;next.map="B";
        GI::Atlas expected;
        {Session reference(false);CHECK(reference.solve(next));expected=reference.atlas();}
        Session session;
        ProbeQueueDevice::waitStatus=VK_TIMEOUT;
        ProbeQueueDevice::duringSubmit=[&]{session.supersede(r);};
        CHECK(session.solve(r)&&session.worker.cancellations==1);
        session.resume();
        CHECK(session.solve(next)&&session.complete()&&sameProbes(session.atlas(),expected));
        CHECK(has("GIRAYINDEX revision=2 on the CPU: previous GPU probe solve still in flight")&&ProbeQueueDevice::submits==1);
    }

    // The batch of a cancelled pass can still fail. The next pass has to say why the GPU is off, without waiting for it.
    for(const bool submit:{true,false}){
        auto next=r;next.map="B";
        GI::Atlas expected;
        {Session reference(false);CHECK(reference.solve(next));expected=reference.atlas();}
        Session session;
        ProbeQueueDevice::waitStatus=VK_TIMEOUT;
        ProbeQueueDevice::duringSubmit=[&]{session.supersede(r);};
        if(submit)ProbeQueueDevice::submitStatus=VK_ERROR_OUT_OF_DEVICE_MEMORY;
        CHECK(session.solve(r)&&session.worker.cancellations==1);
        session.resume();
        if(!submit)ProbeQueueDevice::waitStatus=VK_ERROR_UNKNOWN;
        CHECK(session.solve(next)&&session.complete()&&sameProbes(session.atlas(),expected));
        CHECK(has(submit?"GIRAYTRACE off: revision=2 Probe QueueSubmit failed":"GIRAYTRACE off: revision=2 Probe fence wait failed"));
        CHECK(!has("still in flight"));
        next.sky={.5f,.5f,.5f};
        CHECK(session.solve(next));
        CHECK(std::count_if(logged.begin(),logged.end(),[](const auto& line){return line.find("GIRAYTRACE off")==0;})==1);
    }
}
}
#endif

int main(){
    assert(NorthlightGI::configureProbeLayout({2,2,4}));
    GI::Request r;
    r.map="A";r.geometryCentre={-2,-2,0};r.sunDirection={0,0,1};r.sky={.25f,.25f,.25f};r.rays=16;
    {
        GI queue;
        try{submit(queue,r);}
        catch(const std::system_error&){CHECK(false&&"solver launch failure escaped recording");}
        CHECK(!queue.pending&&!queue.haveSubmitted&&!queue.thread.joinable());
        submit(queue,r);
        CHECK(launches==2&&queue.thread.joinable()&&queue.pending&&queue.haveSubmitted&&queue.request.map=="A");
        auto tracked=r;
        tracked.actors={{0,0,1},{2,2,3}};
        tracked.actorHash=nlvk::actorRootsHash(tracked.actors);
        submit(queue,tracked);
        CHECK(queue.request.actors.size()==2&&queue.submitted.actors.empty()&&queue.submitted.actorHash==tracked.actorHash);
        queue.pending=false;
        submit(queue,tracked);
        CHECK(!queue.pending);
    }
    {
        Device device;
        GI& startup=device.probeGi;
        startup.pending=true;startup.request=r;
        try{probegi::run(&device,"world-cache");}
        catch(const std::bad_alloc&){CHECK(false&&"worker startup failure escaped the thread");}
        CHECK(starts==2&&startup.published&&startup.published->map=="A"&&!startup.pending);
    }
#if defined(_M_X64)||defined(__x86_64__)
    {
        Session tiny;
        auto measured=r;measured.measure.id=70;
        CHECK(tiny.solve(measured)&&tiny.complete());
        CHECK(has("initialCpu=8 initialGroup=")&&!has("initialGroup=0.000ms"));
    }
    // The CPU takes the eight nearest probes, the GPU gets the other 56.
    assert(NorthlightGI::configureProbeLayout({4,4,6}));
    loginBackdrop(r);
    equalSceneRevisions(r);
    preparationTimes(r);
    {
        // A measured request with diagnostics off keeps just the standard timings.
        Session silent;
        auto quiet=r;quiet.measure.id=72;
        NorthlightDiagnostics::configure(false);
        CHECK(silent.solve(quiet)&&silent.complete());
        NorthlightDiagnostics::configure(true);
        CHECK(has("LOCALPROBEGI measure ")&&!has("GIPREP ")&&!has("GICACHE ")&&!has("GIACTOR ")&&!has("GIDETAIL "));
    }
    {
        Session toggled;
        auto measured=r;measured.measure.id=73;
        toggled.whenReady=[&]{
            NorthlightDiagnostics::configure(false);
            toggled.device.probeQueue.onSubmit(&toggled.device,GameQueue,VK_SUCCESS);
        };
        CHECK(toggled.solve(measured)&&toggled.complete());
        NorthlightDiagnostics::configure(true);
        CHECK(!has("GIACTOR ")&&!has("GIDETAIL "));
    }
    gpuFailures(r);
    assert(NorthlightGI::configureProbeLayout({2,2,4}));
#endif
    GI gi;
    current=&gi;
    Device device;
    probegi::Worker w;
    w.dev=&device;
    w.cacheRoot="world-cache";
    const auto solve=[&]{
        assert(probegi::solve(gi,w,r,gi.stopFlag));
        assert(gi.published&&gi.published->complete&&gi.published->map==r.map);
        assert(gi.published->atlas[0].occupied&&gi.published->coarse&&gi.published->coarse->at(0).occupied);
    };
    solve();
    CHECK(gi.published->atlas[0].probe.samples==16&&gi.published->coarse->at(0).probe.samples==8);
    const auto first=w.generation;
    r.rays=64;
    solve();
    CHECK(w.generation>first);
    CHECK(gi.published->atlas[0].probe.samples==64);
    CHECK(gi.published->coarse->at(0).probe.samples==16);
    CHECK(copies&&copies==unlocked&&!w.fallback.empty());
    const auto high=w.generation;
    solve();
    CHECK(w.generation==high);
    const auto a=gi.published;
    CHECK(a->atlas[0].probe.moments[5].mean>=64.f);

    r.map="B";failLight=true;
    try{solve();CHECK(false&&"missing allocation fault");}catch(const std::bad_alloc&){}
    assert(w.geometrySource.map=="B"&&gi.published==a);
    failLight=false;
    solve();
    CHECK(w.generation>high);
    CHECK(gi.published->atlas[0].probe.moments[5].mean<5.f);
    CHECK(gi.published->atlas[0].probe.samples==64);
    CHECK(w.fallback.empty());
    // An interrupted A solve must not evict the B snapshot just requested again.
    const auto b=gi.published;
    const auto serial=gi.serial;
    gi.request=r;gi.pending=true;r.map="A";
    CHECK(probegi::solve(gi,w,r,gi.stopFlag));
    CHECK(gi.serial==serial&&gi.published==b);
    CHECK(w.geometrySource.map=="B"&&w.missingMap.empty());
    // Same map, but the latest crop is far beyond the in-flight window.
    // Do not load it, publish stale geometry, or enter missing-file backoff.
    gi.request=r;gi.request.geometryCentre.x+=500;
    const auto revision=w.geometryRevision;
    CHECK(probegi::solve(gi,w,r,gi.stopFlag));
    CHECK(w.geometryRevision==revision&&gi.published==b&&w.missingMap.empty());
    // A small move or an actor-only change keeps the build.
    gi.request=r;gi.request.geometryCentre.x+=4;gi.request.actorHash=42;
    CHECK(probegi::solve(gi,w,r,gi.stopFlag));
    CHECK(w.geometrySource.map=="A"&&w.geometryRevision==revision+1);
    gi.pending=false;
    r.actors={{0,0,1}};r.actorHash=nlvk::actorRootsHash(r.actors);
    solve();
    const auto actors=w.actorBvh;
    assert(actors);
    auto next=r;next.actors={{3,0,1}};next.actorHash=nlvk::actorRootsHash(next.actors);
    failActor=true;
    try{probegi::solve(gi,w,next,gi.stopFlag);CHECK(false&&"missing actor allocation fault");}
    catch(const std::bad_alloc&){}
    failActor=false;
    solve();
    CHECK(w.actorBvh==actors&&w.actorHash==r.actorHash);
    rejectActor=true;
    CHECK(!probegi::solve(gi,w,next,gi.stopFlag));
    CHECK(w.actorBvh==actors&&w.actorHash==r.actorHash);
    rejectActor=false;
    r=next;
    solve();
    CHECK(w.actorBvh&&w.actorBvh!=actors&&w.actorHash==next.actorHash);
    return errors?1:0;
}
