// Exercise the real two-cascade solve, geometry cache and request queue without a GPU.
#include <vulkan/vulkan_core.h>
#include <bitset>
#include "frame_pacing.h"
#include "probe_gi_state.h"
#include "probe_index.h"
#include "probe_batch.h"
#include "regional_fog.h"
#include <cassert>
#include <cstdio>
#include <system_error>

namespace {
using GI=nlvk::ProbeGi;
#ifndef _WIN32
int GetCurrentThread(){return 0;}
constexpr int THREAD_PRIORITY_BELOW_NORMAL=-1;
void SetThreadPriority(int,int){}
unsigned GetTickCount(){return 0;}
uint64_t GetTickCount64(){return 0;}
#endif
void logf(const char*,...){}
std::atomic<unsigned long long> presents{0};
// A device without ray queries.
struct Device {
    VkDevice handle=VK_NULL_HANDLE;
    PFN_vkDestroyBuffer DestroyBuffer=nullptr;
    PFN_vkFreeMemory FreeMemory=nullptr;
    nlvk::RayQueryDevice rayQuery;
    struct {bool off()const{return false;}} probeTracer;
    nlvk::ProbeBatchMailbox<nlvk::ProbeIndex<Device>> probeBatches;
    GI probeGi;
};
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

int main(){
    unsigned errors=0;
#define CHECK(test) do{if(!(test)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#test);++errors;}}while(false)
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
