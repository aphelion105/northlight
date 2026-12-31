#include "lamp_arrivals.h"
#include "point_caster_jobs.h"
#include "point_caster_library.h"
#include "../src/lights/local_light_selection.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <stdexcept>

// A ring of near lamps around the camera and more far ones than the selection holds, seen by a camera that turns.
static std::vector<NorthlightLocalLights::Light> town(){
    std::vector<NorthlightLocalLights::Light> out;
    const auto add=[&](float angle,float distance){
        NorthlightLocalLights::Light l{};
        l.position[0]=std::cos(angle)*distance;l.position[1]=std::sin(angle)*distance;l.position[2]=0;
        l.attenuationStart=1;l.attenuationEnd=5;l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1;
        l.sourceId=out.size()+1;l.kind=3;l.flags=NorthlightLocalLights::CastShadow;
        out.push_back(l);
    };
    for(int i=0;i<12;++i)add(float(i)*.5236f,20);
    for(int i=0;i<240;++i)add(float(i)*.0262f,100);
    return out;
}
static float dimmest(float degreesPerSecond){
    const auto lights=town();
    NorthlightLocalLightSelection::Tracker tracker;
    nlvk::LampArrivals arrivals;
    float worst=1;
    constexpr float dt=1/120.f;
    for(int frame=0;frame<720;++frame){
        const float yaw=float(frame)*dt*degreesPerSecond*3.14159265f/180,x=std::cos(yaw),y=std::sin(yaw);
        const float inverseView[16]={y,-x,0,0, 0,0,1,0, x,y,0,0, 0,0,0,1},projection[3]={1,1.78f,1};
        const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
        arrivals.begin(view,dt);
        arrivals.add(lights.data(),lights.size());
        const auto lamps=tracker.update(lights,inverseView+12,64,dt,frame>0,&view,nullptr,0,nullptr,0,0,{},arrivals.ids.data(),unsigned(arrivals.ids.size()));
        if(frame<120)continue;
        for(unsigned i=0;i<12;++i)if(NorthlightPointShadow::visible(lights[i],&view)){
            float shown=0;
            for(unsigned k=0;k<lamps.count;++k)if(lamps.sources[k].sourceId==lights[i].sourceId)shown=lamps.sources[k].diffuse[0];
            worst=std::min(worst,shown);
        }
    }
    return worst;
}
// Share of the lamps on screen that a turn leaves under half the brightness they reach once the camera stops.
// The town has more lamps in reach than the selection holds, so slots change hands during the turn.
static float lateShare(float degreesPerSecond){
    std::vector<NorthlightLocalLights::Light> lights;
    unsigned seed=7;
    const auto next=[&](float low,float high){seed=seed*1664525u+1013904223u;return low+(high-low)*float(seed>>16)/65535.f;};
    for(unsigned i=0;i<800;++i){
        NorthlightLocalLights::Light l{};
        l.position[0]=next(-150,150);l.position[1]=next(-150,150);l.position[2]=next(-8,12);
        l.attenuationStart=1;l.attenuationEnd=next(6,16);l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1;
        l.sourceId=i+1;l.kind=3;l.flags=NorthlightLocalLights::CastShadow;
        lights.push_back(l);
    }
    constexpr float dt=1/120.f;
    struct Lamps {NorthlightLocalLightSelection::Tracker tracker;nlvk::LampArrivals arrivals;} turning;
    const auto step=[&](Lamps& lamps,const NorthlightLocalLightScissor::View& view,bool continuous){
        const float eye[3]={};
        lamps.arrivals.begin(view,dt);
        lamps.arrivals.add(lights.data(),lights.size());
        return lamps.tracker.update(lights,eye,64,dt,continuous,&view,nullptr,0,nullptr,0,0,{},lamps.arrivals.ids.data(),unsigned(lamps.arrivals.ids.size()));
    };
    unsigned lit=0,late=0;
    for(int frame=0;frame<600;++frame){
        const float yaw=float(frame)*dt*degreesPerSecond*3.14159265f/180,x=std::cos(yaw),y=std::sin(yaw);
        const float inverseView[16]={y,-x,0,0, 0,0,1,0, x,y,0,0, 0,0,0,1},projection[3]={1.1f,1.96f,1};
        const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
        const auto now=step(turning,view,frame>0);
        if(frame<120||frame%20)continue;
        auto still=turning;
        NorthlightLocalLightSelection::Selection settled;
        for(int i=0;i<120;++i)settled=step(still,view,true);
        for(unsigned i=0;i<settled.count;++i){
            const auto& lamp=settled.sources[i];
            if(lamp.diffuse[0]<.2f||!NorthlightPointShadow::visible(lamp,&view))continue;
            float shown=0;
            for(unsigned k=0;k<now.count;++k)if(now.sources[k].sourceId==lamp.sourceId)shown=now.sources[k].diffuse[0];
            ++lit;late+=shown<.5f*lamp.diffuse[0];
        }
    }
    return float(late)/float(std::max(lit,1u));
}
static void check(bool ok,const char* what,float value){
    std::printf("%s: %.3f\n",what,value);
    if(!ok){std::printf("FAILED\n");std::exit(1);}
}
static bool switchWhileLoading(bool ahead){
    using Jobs=nlvk::PointCasterJobs<int>;
    struct Cache { Jobs::Pending pending; };
    struct Slot { Cache casters; };
    Slot slots[1];
    Cache lookahead[1];
    Jobs jobs;
    auto& load=ahead?lookahead[0].pending:slots[0].casters.pending;
    nlvk::PointCasterKey a,b;
    a.map="A";b.map="B";
    std::promise<void> started,release,switching;
    auto running=started.get_future(),changing=switching.get_future();
    auto gate=release.get_future().share();
    unsigned cancelled=0;
    jobs.start(load,a,[&,gate](auto map){
        started.set_value();
        gate.wait();
        if(map.expired())++cancelled;
        return 1;
    });
    running.wait();
    assert(load.active()&&!load.finished()&&!load.available());
    auto change=std::async(std::launch::async,[&]{
        switching.set_value();
        jobs.changeMap(slots,lookahead);
    });
    changing.wait();
    const bool returned=change.wait_for(std::chrono::seconds(1))==std::future_status::ready;
    if(!returned){release.set_value();change.get();return false;}
    change.get();
    assert(!load.active()&&load.available());
    // The new map can finish before the old loader returns.
    jobs.start(load,b,[](auto map){return map.expired()?0:2;});
    load.result.wait();
    assert(load.finished()&&load.key==b&&load.result.get()==2);
    // Fill retirement, then teleport back to A. Further jobs must stay
    // in place, invisible even for an identical key, until they finish.
    unsigned extra=1;
    while(load.available()){
        assert(extra<=Jobs::RetiredArenaBudget/Jobs::HeldArenaBytes);
        jobs.start(load,a,[gate](auto map){gate.wait();return map.expired()?0:1;});
        jobs.changeMap(slots,lookahead);
        if(load.available())++extra;
    }
    assert(extra*Jobs::HeldArenaBytes==Jobs::RetiredArenaBudget);
    for(int i=0;i<8;++i){
        jobs.changeMap(slots,lookahead);
        jobs.start(load,a,[](auto){return 3;});
        assert(!load.active()&&!load.finished()&&!load.available());
    }
    release.set_value();
    load.result.wait();
    assert(!load.finished()&&load.available());
    jobs.drain(slots,lookahead);
    return cancelled==1;
}
static void checkUpload(){
    using Key=nlvk::PointCasterKey;
    struct Arena {std::vector<int> words{1};unsigned bytes=4,faceCount=1;};
    struct Build {Arena arena;std::string rejection;unsigned triangles=1;};
    using Jobs=nlvk::PointCasterJobs<Build>;
    Jobs jobs;
    struct Cache {
        Jobs::Pending pending;
        Key residentKey,rejectedKey;
        std::shared_ptr<const Arena> resident;
        uint64_t retryAt=0;
    } cache;
    nlvk::PointCasterLibrary<Key,Arena> library(1024);
    int dev=0,uploads=0;
    const uint64_t now=10;
    const auto uploadStaticMirror=[&](int,const Arena& a){++uploads;return std::make_shared<Arena>(a);};
    const auto logf=[](const char*,auto...){};
    const auto adopt=[]{};
    Key wanted;
    wanted.map="A";wanted.source=1;wanted.slack=4;
    auto old=wanted;old.pose[0]=10;
#include "lamp_ready.inc"
    const auto finish=[&](const Key& key,bool fail=false){
        jobs.start(cache.pending,key,[=](auto){if(fail)throw std::runtime_error("load failed");return Build{};});
        cache.pending.result.wait();
        poll();
        assert(cache.pending.available());
    };
    finish(old);
    assert(!uploads&&!cache.resident);
    finish(old,true);
    assert(!cache.retryAt);
    finish(wanted);
    assert(uploads==1&&cache.resident&&cache.residentKey==wanted&&!library.has(wanted));
    old.slack=0;
    finish(old);
    assert(uploads==2&&library.has(old));
    finish(old,true);
    assert(!cache.retryAt);
    finish(wanted,true);
    assert(cache.retryAt==now+3000&&cache.rejectedKey==wanted);
}
int main(){
    checkUpload();
    const bool active=switchWhileLoading(false),ahead=switchWhileLoading(true);
    std::printf("map switch returned with blocked loaders: active=%d ahead=%d\n",active,ahead);
    if(!active||!ahead)return 1;
    for(const float speed:{45.f,180.f,360.f,720.f}){
        const float shown=dimmest(speed);
        check(shown>.95f,"dimmest near lamp on screen while turning",shown);
    }
    for(const float speed:{45.f,90.f,180.f,360.f}){
        const float late=lateShare(speed);
        check(late<.01f,"share of lamps lit late with every slot in use",late);
    }
    // A lamp that stays on screen keeps its fade, and the first view has nothing to compare with.
    const auto lights=town();
    const float inverseView[16]={0,-1,0,0, 0,0,1,0, 1,0,0,0, 0,0,0,1},projection[3]={1,1.78f,1};
    const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
    nlvk::LampArrivals arrivals;
    for(int i=0;i<2;++i){
        arrivals.begin(view,1/120.f);arrivals.add(lights.data(),lights.size());
        check(arrivals.ids.empty(),"arrivals of a still camera",float(arrivals.ids.size()));
    }
    // The radius was in the picture all along, but a wall blocked the lamp.
    // A newly clear path should light it immediately, like turning into view.
    const std::vector<uint64_t> blocked={lights[0].sourceId,lights[1].sourceId};
    const std::vector<uint64_t> remaining={lights[1].sourceId};
    arrivals.begin(view,1/120.f);
    arrivals.add(lights.data(),lights.size(),blocked,remaining);
    check(arrivals.ids.size()==1&&arrivals.ids.front()==blocked.front(),
          "newly unblocked lamp skips fade",float(arrivals.ids.size()));
    std::puts("lamp arrivals ok");
}
