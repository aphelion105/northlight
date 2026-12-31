#include "lamp_sight.h"
#include "lamp_arrivals.h"
#include "../src/core/quality_settings.h"
#include "../src/lights/local_light_selection.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
using NorthlightGI::Vec3;
using Light=NorthlightLocalLights::Light;

static void check(bool ok,const char* what,float value){
    std::printf("%s: %.3f\n",what,value);
    if(!ok){std::puts("FAILED");std::exit(1);}
}
static void quad(NorthlightGI::WorldScene& scene,Vec3 a,Vec3 b,Vec3 c,Vec3 d){
    const auto first=uint32_t(scene.vertices.size());
    for(const auto& p:{a,b,c,d}){NorthlightGI::WorldVertex v{};v.position=p;v.normal=Vec3(0,0,1);scene.vertices.push_back(v);}
    for(const auto& t:{std::array<uint32_t,3>{0,1,2},std::array<uint32_t,3>{0,2,3}}){
        NorthlightGI::WorldTriangle triangle{};
        triangle.v0=first+t[0];triangle.v1=first+t[1];triangle.v2=first+t[2];
        scene.triangles.push_back(triangle);
    }
}
// A floor with a tall wall at x=30. The camera is on the low side.
static bool walled(const std::string& map,Vec3,NorthlightGI::BVH& world,const std::atomic<bool>&){
    if(map!="town")return false;
    NorthlightGI::WorldScene scene;
    scene.materials.push_back({});
    quad(scene,{-250,-250,0},{250,-250,0},{250,250,0},{-250,250,0});
    quad(scene,{30,-250,0},{30,250,0},{30,250,200},{30,-250,200});
    std::string error;
    return world.build(std::move(scene),error);
}
static Light lamp(float x,float y,float z,float radius,uint64_t id){
    Light l{};
    l.position[0]=x;l.position[1]=y;l.position[2]=z;
    l.attenuationStart=1;l.attenuationEnd=radius;l.diffuse[0]=l.diffuse[1]=l.diffuse[2]=1;
    l.sourceId=id;l.kind=3;l.flags=NorthlightLocalLights::CastShadow;
    return l;
}
// A room with a small opening at x=4 looking out to open sky.
static bool roomScene(const std::string&,Vec3,NorthlightGI::BVH& world,const std::atomic<bool>&){
    NorthlightGI::WorldScene scene;
    scene.materials.push_back({});
    for(float z:{0.f,12.f})quad(scene,{-12,-12,z},{4,-12,z},{4,12,z},{-12,12,z});
    for(float y:{-12.f,12.f})quad(scene,{-12,y,0},{4,y,0},{4,y,12},{-12,y,12});
    quad(scene,{-12,-12,0},{-12,12,0},{-12,12,12},{-12,-12,12});
    quad(scene,{-12,4,0},{4,4,0},{4,4,12},{-12,4,12});
    for(float y:{-12.f,12.f}){
        const float edge=y<0?-.2f:.2f;
        quad(scene,{4,y,0},{4,edge,0},{4,edge,12},{4,y,12});
    }
    quad(scene,{4,-.2f,0},{4,.2f,0},{4,.2f,5},{4,-.2f,5});
    quad(scene,{4,-.2f,7},{4,.2f,7},{4,.2f,12},{4,-.2f,12});
    std::string error;
    return world.build(std::move(scene),error);
}
int main(){
    {
        const auto limit=[](const char* settings){
            std::istringstream input(std::string("[Quality]\nLocalLightLimitsVersion=2\n")+settings);
            std::vector<std::string> problems;
            return NorthlightQuality::load(&input,nullptr,problems).localLightLimit;
        };
        check(limit("")==128,"Vulkan Quality default",float(limit("")));
        check(limit("LocalLightLimit=256")==256,"Vulkan maximum",float(limit("LocalLightLimit=256")));
        check(limit("LocalLightLimit=257")==128,"invalid limit keeps preset",1);
        check(limit("LocalLightLimit=0")==0&&limit("LocalLightLimit=64")==64,"explicit lower limits",1);
        check(limit("Preset=Balanced")==40&&limit("Preset=Performance")==24,"lower presets unchanged",1);
        std::vector<Light> crowd;
        for(unsigned i=1;i<=270;++i)crowd.push_back(lamp(i*.1f,0,4,6,i));
        const float origin[]={0,0,4};
        NorthlightLocalLightSelection::Tracker full;
        auto result=full.update(crowd,origin,300,1/60.f,false);
        check(result.count==256&&result.sources[255].sourceId==256,"full selection in distance order",float(result.count));
        crowd.erase(crowd.begin(),crowd.begin()+8);
        result=full.update(crowd,origin,256,1/60.f,true);
        check(result.count==264&&result.sources[263].sourceId==8,"all eight fading slots after 256",float(result.count));
    }
    std::vector<Light> lamps;
    for(int i=0;i<100;++i)lamps.push_back(lamp(45+float(i%10),-45+float(i)*.9f,4,8,uint64_t(i+1)));   // behind the wall
    for(int i=0;i<40;++i)lamps.push_back(lamp(-120,-60+float(i)*3,4,8,uint64_t(i+1001)));             // in sight, farther away
    lamps.push_back(lamp(27,0,4,8,2001));   // lights the camera-facing side
    lamps.push_back(lamp(33,0,4,8,2003));   // radius overlaps the room through the wall
    lamps.push_back(lamp(-20,0,90,8,2002)); // in the open air, touching nothing
    const Vec3 eye(0,0,6),forward(0,1,0);
    nlvk::lampsight::Watcher watcher(walled);
    uint64_t now=1000;
    const auto settle=[&](const std::string& map,uint64_t revision){
        const std::vector<uint64_t>* hidden=nullptr;
        for(int i=0;i<4000;++i){
            hidden=&watcher.update(map,eye,forward,revision,lamps,now);
            now+=10;
            if(i>100&&!watcher.busy())break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return *hidden;
    };
    const auto& early=watcher.update("town",eye,forward,1,lamps,now);
    check(early.empty(),"hidden lamps before the first answer",float(early.size()));
    const auto hidden=settle("town",1);
    const auto hides=[&](uint64_t id){return std::binary_search(hidden.begin(),hidden.end(),id);};
    check(hides(2003),"radius cannot light the back of a wall",float(hides(2003)));
    check(hidden.size()==102,"hidden lamps",float(hidden.size()));
    check(hides(1)&&hides(100)&&hides(2002),"lamps behind the wall and in open air are hidden",1);
    check(!hides(1001)&&!hides(1040)&&!hides(2001),"lamps that light a visible surface are not",1);
    check(watcher.hides(lamp(60,0,4,6,3001))&&!watcher.hides(lamp(5,5,2,6,3002)),"carried lights get the same test",1);

    // A panel just in front of the bulb belongs to one lamp only.
    for(bool wall:{false,true}){
        NorthlightGI::WorldScene scene;
        scene.materials.resize(2);
        scene.materials[0].lampSourceId=4001;
        quad(scene,{30,-250,-200},{30,250,-200},{30,250,200},{30,-250,200});
        if(wall){
            quad(scene,{29.8f,-250,-200},{29.8f,250,-200},{29.8f,250,200},{29.8f,-250,200});
            for(unsigned i=2;i<4;++i)scene.triangles[i].material=1;
        }
        NorthlightGI::BVH world;
        std::string error;
        check(world.build(std::move(scene),error),"fixture scene ready",1);
        nlvk::lampsight::Eye sample;
        std::atomic<bool> stop{false};
        const std::vector<Light> bulbs={lamp(30.2f,0,4,8,4001),lamp(30.2f,0,4,8,4002)};
        check(nlvk::lampsight::look(world,eye,bulbs,stop,sample),"sample fixture",1);
        const std::vector<uint64_t> expected=wall?std::vector<uint64_t>{4001,4002}:std::vector<uint64_t>{4002};
        check(sample.hidden==expected,"skip own fixture only and stop at the next wall",float(sample.hidden.size()));
        check(nlvk::lampsight::look(world,{-60,0,6},bulbs,stop,sample)&&sample.hidden.empty(),
              "sparse distant samples keep the conservative radius fallback",float(sample.hidden.size()));
    }

    // Only a yard apart, but on opposite sides of the wall at x=30.
    // A vertical view keeps the predicted orbit out of this cache test.
    {
        nlvk::lampsight::Watcher rooms(walled);
        const auto visit=[&](float x){
            const std::vector<uint64_t>* ids=nullptr;
            for(int i=0;i<4000;++i){
                ids=&rooms.update("town",{x,0,6},{0,0,-1},1,lamps,now++);
                if(!rooms.busy())break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            check(!rooms.busy()&&rooms.eyes()>0,"camera sample ready",float(rooms.eyes()));
            return std::binary_search(ids->begin(),ids->end(),uint64_t(50));
        };
        check(!visit(30.5f),"outside lamp visible from outside",1);
        check(visit(29.5f),"nearby outside sample cannot reveal a lamp through the wall",1);
        check(visit(27.5f)&&rooms.eyes()==2,"clear nearby samples still share visibility",float(rooms.eyes()));
        check(!visit(30.5f)&&rooms.eyes()==1,"turning back reuses the outside sample",float(rooms.eyes()));
    }

    // The very first update after a camera move cannot have its new worker answer yet.
    for(bool enclosed:{false,true}){
        unsigned loads=0;
        nlvk::lampsight::Watcher moving([&](const auto& map,Vec3 c,auto& world,const auto& stop){
            ++loads;
            return (enclosed?roomScene:walled)(map,c,world,stop);
        });
        const auto step=[&](float x,uint64_t revision=1){
            moving.update("town",{x,0,6},{0,0,-1},revision,lamps,now++);
        };
        const auto ready=[&](float x){
            step(x);
            for(int i=0;i<4000&&moving.busy();++i){
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                step(x);
            }
            check(!moving.busy()&&moving.eyes()>0,"movement sample ready",float(moving.eyes()));
        };
        ready(0);
        step(-6);
        check(moving.busy()&&moving.eyes()==unsigned(enclosed),"reuse a clear indoor sample only",float(moving.eyes()));
        if(enclosed){
            step(5);
            check(!moving.eyes(),"do not carry room visibility outside through an opening",float(moving.eyes()));
            moving.update("town",{0,6,6},{0,0,-1},1,lamps,now++);
            check(!moving.eyes(),"no reuse through a wall",float(moving.eyes()));
            step(-6,2);
            check(!moving.eyes(),"no reuse across revisions",float(moving.eyes()));
        }else{
            ready(-40);
            check(loads==1,"short trip keeps loaded geometry",float(loads));
            ready(-70);
            check(loads==2,"leaving geometry coverage reloads",float(loads));
        }
    }

    // Enter a different room before the worker has sampled it. All 140 distant
    // lamps are behind walls. The new room has its own light near the camera.
    {
        auto town=lamps;
        town.push_back(lamp(-4,0,4,6,5001));
        town.push_back(lamp(80,0,6,2,5002)); // visible through the narrow opening
        town.push_back(lamp(-50,0,6,2,5003));
        nlvk::lampsight::Watcher transition(roomScene);
        const auto move=[&](Vec3 camera,uint64_t revision=1)->const std::vector<uint64_t>&{
            return transition.update("town",camera,{0,0,-1},revision,town,now++);
        };
        const Vec3 firstRoom(0,7,6);
        move(firstRoom);
        for(int i=0;i<4000&&transition.busy();++i){
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            move(firstRoom);
        }
        check(!transition.busy()&&transition.eyes()==1,"first room ready",float(transition.eyes()));
        const auto& ids=move(eye);
        check(transition.busy()&&!transition.eyes(),"new room needs its own sample",float(transition.eyes()));
        const float camera[]={0,0,6};
        NorthlightLocalLightSelection::Tracker tracker;
        NorthlightLocalLightSelection::Preference prefer;
        prefer.hidden=ids.data();prefer.hiddenCount=unsigned(ids.size());
        const auto selected=tracker.update(town,camera,128,1/60.f,false,nullptr,nullptr,0,nullptr,0,0,{},nullptr,0,&prefer);
        check(selected.count<128&&!prefer.hides(5001)&&prefer.hides(1001),
              "no full-budget spike on the first frame in the next room",float(selected.count));
        check(!prefer.hides(5002),"keep a distant bulb seen through a narrow opening",1);
        check(!prefer.hides(5003),"keep extra range while nearby samples are sparse",1);
        check(move({5,0,6}).empty(),"open sky clears temporary exclusions",1);
        check(move(eye,2).empty(),"new lamp revision starts unfiltered",1);
    }

    // Leave the room before the next view is ready. The camera sees open sky,
    // but a wall still separates it from a street full of lamps behind it.
    for(float facing:{1.f,-1.f}){
        std::vector<Light> street;
        for(unsigned i=0;i<160;++i)street.push_back(lamp(-70,30+i*.1f,6,3,6000+i));
        street.push_back(lamp(-10,0,6,2,7000)); // clear through the window
        street.push_back(lamp(0,3,6,3,7001));   // nearby
        street.push_back(lamp(65,0,6,3,7002));  // outside
        nlvk::lampsight::Watcher doorway(roomScene);
        const auto warm=[&](){doorway.update("town",{0,7,6},{0,0,-1},1,street,now++);};
        warm();
        for(int i=0;i<4000&&doorway.busy();++i){
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            warm();
        }
        const float inv[]={0,-facing,0,0, 0,0,1,0, facing,0,0,0, 5,0,6,1},projection[]={1,1,1};
        const auto view=NorthlightLocalLightScissor::view(inv,projection,.2f,.1f,1280,720);
        const auto& ids=doorway.update("town",{5,0,6},{facing,0,0},1,street,now++,&view);
        NorthlightLocalLightSelection::Preference pref;
        pref.hidden=ids.data();pref.hiddenCount=unsigned(ids.size());
        NorthlightLocalLightSelection::Tracker tracker;
        auto visible=tracker.update(street,inv+12,128,1/60.f,false,&view,nullptr,0,nullptr,0,0,{},nullptr,0,&pref);
        check(!doorway.eyes()&&visible.count==(facing>0?3u:128u),"doorway selection protects the current picture",float(visible.count));
        check(!pref.hides(7000)&&!pref.hides(7001)&&!pref.hides(7002),"window, nearby and clear lamps stay eligible",1);
    }

    // An indoor view has three useful lamps and plenty of spare slots.
    {
        const float camera[]={eye.x,eye.y,eye.z};
        const std::vector<Light> room={lamps[0],lamps[1],lamps[100],lamps[101],lamps[140]};
        const auto carried=lamp(60,0,4,6,3001);
        auto blocked=hidden;
        blocked.push_back(carried.sourceId);
        NorthlightLocalLightSelection::Tracker tracker;
        NorthlightLocalLightSelection::Preference prefer;
        const auto selectRoom=[&]{
            return tracker.update(room,camera,128,1/60.f,tracker.count!=0,nullptr,&carried,1,nullptr,0,0,{},nullptr,0,&prefer);
        };
        const auto loading=selectRoom();
        check(loading.count==6,"no sight data keeps all candidates",float(loading.count));
        prefer.hidden=blocked.data();prefer.hiddenCount=unsigned(blocked.size());
        const auto indoor=selectRoom();
        check(indoor.count==3,"hidden lamps leave spare slots empty immediately",float(indoor.count));
        for(unsigned i=0;i<indoor.count;++i)
            check(!prefer.hides(indoor.sources[i].sourceId),"no hidden fixed or carried lamp",float(indoor.sources[i].sourceId));
        prefer={};
        const auto fallback=selectRoom();
        check(fallback.count==6,"losing sight data restores eligibility",float(fallback.count));
    }

    // The camera looks along -x or +x with 100 nearer lamps behind the wall. Only 64 slots.
    const auto litInSight=[&](bool ranked){
        const float inverseView[16]={0,1,0,0, 0,0,1,0, -1,0,0,0, eye.x,eye.y,eye.z,1},projection[3]={.3f,1.f,1};
        const auto view=NorthlightLocalLightScissor::view(inverseView,projection,.2f,.1f,1280,720);
        std::vector<Light> town=lamps;
        for(auto& l:town)if(l.sourceId<=100){l.position[0]=-l.position[0];}   // same ids, now in front of the camera
        NorthlightLocalLightSelection::Tracker tracker;
        NorthlightLocalLightSelection::Preference prefer;
        prefer.hidden=hidden.data();prefer.hiddenCount=unsigned(hidden.size());
        NorthlightLocalLightSelection::Selection chosen;
        for(int i=0;i<120;++i)chosen=tracker.update(town,inverseView+12,64,1/60.f,i>0,&view,nullptr,0,nullptr,0,0,{},nullptr,0,ranked?&prefer:nullptr);
        unsigned lit=0;
        for(unsigned i=0;i<chosen.count;++i)lit+=chosen.sources[i].sourceId>1000&&chosen.sources[i].sourceId<=1040&&chosen.sources[i].diffuse[0]>.5f;
        return lit;
    };
    check(litInSight(false)<40,"lamps in sight that are lit without the ranking",float(litInSight(false)));
    check(litInSight(true)==40,"lamps in sight that are lit with it",float(litInSight(true)));

    check(watcher.update("town",eye,forward,2,lamps,now).empty(),"changed lamps count as visible until tested",0);
    check(settle("town",2).size()==102,"changed lamps after the test",102);
    check(settle("nowhere",2).empty(),"a map without geometry hides nothing",0);
    // Destroying it with a job running must not hang.
    {nlvk::lampsight::Watcher leaving(walled);leaving.update("town",eye,forward,1,lamps,1);}
    std::puts("lamp sight ok");
}
