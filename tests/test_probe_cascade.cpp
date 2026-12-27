#include "probe_cascade.h"
#include <cassert>
#include <cstdio>
using namespace NorthlightGI;
int main(){
    assert(configureProbeLayout({4,4,6}));
    BVH bvh;std::string error;assert(bvh.build({},error));
    Lighting light;light.skyRadiance={.2f,.3f,.4f};auto prepared=prepareLighting(light);
    CoarseProbeLayer layer;unsigned calls=0,publishes=0;uint32_t clock=0;
    std::vector<std::shared_ptr<const std::vector<ProbeAtlasEntry>>> seen;
    auto publish=[&](auto a){++publishes;seen.push_back(a);};
    layer.run({}, {},288,bvh,prepared,64,1,"A",[&]{return ++calls>7;},publish,[&]{return clock+=20;});
    assert(!layer.completeFor({})&&publishes>0&&layer.atlas("A")&&!layer.atlas("B"));
    unsigned occupied=0;for(const auto& e:*seen.front())occupied+=e.occupied;
    calls=0;layer.run({}, {},288,bvh,prepared,64,1,"A",[]{return false;},publish,[&]{return clock+=20;});
    assert(layer.completeFor({}));unsigned count=0;
    for(const auto& e:*layer.atlas("A"))if(e.occupied){++count;assert(e.probe.samples==16);assert(e.probe.position.x==e.key.x*32&&e.probe.position.y==e.key.y*32&&e.probe.position.z==e.key.z*32);assert(e.probe.localVisibility);}
    assert(count==probeLayout().count());unsigned retained=0;for(const auto& e:*seen.front())retained+=e.occupied;assert(retained==occupied);
    // Never gets idle time. Even with repeated preemption, cached cells
    // must not spend the next slice's budget or starve outer cells.
    CoarseProbeLayer sliced;unsigned prior=0;
    for(unsigned n=0;n<32&&!sliced.completeFor({});++n){
        sliced.run({}, {},288,bvh,prepared,64,1,"A",[]{return false;},[](auto){},[]{return 0u;},7);
        unsigned current=0;for(const auto& e:*sliced.atlas("A"))current+=e.occupied;
        assert(current==std::min(count,prior+7));prior=current;
    }
    assert(sliced.completeFor({})&&prior==count);
    sliced.run({64,0,0},{},288,bvh,prepared,64,1,"A",[]{return false;},[](auto){},[]{return 0u;},1);
    assert(!sliced.completeFor({})&&!sliced.completeFor({64,0,0}));
    auto before=layer.atlas("A");layer.run({}, {},288,bvh,prepared,64,1,"A",[&]{++calls;return false;},publish,[&]{return ++clock;});assert(calls==0&&before==layer.atlas("A"));
    assert(!layer.completeFor({64,0,0}));
    layer.run({}, {},288,bvh,prepared,64,2,"B",[]{return true;},publish,[&]{return ++clock;});assert(!layer.atlas("A")&&!layer.atlas("B"));
    assert(coarseProbeSupported({224,0,256},{},288));assert(!coarseProbeSupported({225,0,0},{},288));assert(!coarseProbeSupported({0,0,257},{},288));
    // A slice smaller than the pool still budgets actual missing probes.
    // The solver may check cancellation on any thread. Only the owner may
    // export or advance the publication clock.
    SolvePool pool(3,{});
    const auto owner=std::this_thread::get_id();
    auto tick=[&](){assert(std::this_thread::get_id()==owner);return 0u;};
    using Atlas=std::shared_ptr<const std::vector<ProbeAtlasEntry>>;
    auto emit=[&](Atlas){assert(std::this_thread::get_id()==owner);};
    CoarseProbeLayer parallel,reference;
    auto active=[]{return false;};
    auto occupiedCount=[](Atlas a){unsigned n=0;if(a)for(const auto& e:*a)n+=e.occupied;return n;};
    parallel.run({}, {},288,bvh,prepared,64,1,"A",active,emit,tick,3,&pool);
    auto first=parallel.atlas("A");
    assert(occupiedCount(first)==3&&!parallel.completeFor({}));
    parallel.run({}, {},288,bvh,prepared,64,1,"A",active,emit,tick,7,&pool);
    assert(occupiedCount(first)==3&&occupiedCount(parallel.atlas("A"))==10);
    reference.run({}, {},288,bvh,prepared,64,1,"A",active,emit,tick);
    parallel.run({}, {},288,bvh,prepared,64,1,"A",active,emit,tick,0,&pool);
    assert(parallel.completeFor({}));
    for(size_t i=0;i<first->size();++i){
        const auto& a=(*parallel.atlas("A"))[i];const auto& b=(*reference.atlas("A"))[i];
        assert(a.occupied==b.occupied&&a.key==b.key&&a.probe.valid==b.probe.valid);
        assert(!std::memcmp(a.probe.sh,b.probe.sh,sizeof a.probe.sh)&&!std::memcmp(a.probe.moments,b.probe.moments,sizeof a.probe.moments));
        if(a.occupied)assert(a.probe.localVisibility->planes==b.probe.localVisibility->planes);
    }
    // Supersession after dispatch, before the first cache insertion.
    std::atomic<unsigned> checks{0};
    parallel.run({}, {},288,bvh,prepared,64,2,"B",[&]{return ++checks>8;},emit,tick,0,&pool);
    assert(!parallel.completeFor({})&&!parallel.atlas("A")&&!parallel.atlas("B"));
    parallel.run({}, {},288,bvh,prepared,64,2,"B",active,emit,tick,0,&pool);
    assert(parallel.completeFor({})&&occupiedCount(parallel.atlas("B"))==count);
    // The coarse visibility must see blockers beyond the near cell's 16 units.
    WorldScene s;s.materials.emplace_back();s.vertices={{{20,-100,-100},{-1,0,0},0,0},{{20,-100,100},{-1,0,0},0,0},{{20,100,100},{-1,0,0},0,0},{{20,100,-100},{-1,0,0},0,0}};
    s.triangles={{0,1,2,0},{0,2,3,0}};BVH wall;assert(wall.build(std::move(s),error));
    auto nearMap=LocalProbeVisibility::build(wall,{}),farMap=LocalProbeVisibility::build(wall,{},64);
    assert(LocalProbeVisibility::visibility(nearMap,{24,0,0})>.99f);assert(LocalProbeVisibility::visibility(farMap,{24,0,0})<.01f);
    std::puts("PROBE_CASCADE_PASS idleFill=1 preempt=1 immutable=1 mapReset=1 loadedBounds=1 coarseVisibility=1");
}
