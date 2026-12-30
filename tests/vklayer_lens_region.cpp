#include "region_retry.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

constexpr int THREAD_PRIORITY_BELOW_NORMAL=0;
int GetCurrentThread(){return 0;}
void SetThreadPriority(int,int){}
uint64_t clockMs=100,loadMillis=0;
uint64_t GetTickCount64(){return clockMs;}
namespace NorthlightFiles {
std::filesystem::path pathFromUtf8(const std::string& path){return path;}
}
namespace NorthlightRegionalFog {constexpr float TileSize=512,WorldZero=256;}
namespace NorthlightGI {
struct Vec3 {
    float x,y,z;
    Vec3(float a=0,float b=0,float c=0):x(a),y(b),z(c){}
};
Vec3 operator+(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 operator-(Vec3 a,Vec3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
struct BVH {bool occluded(Vec3,Vec3,float)const{return false;}};
unsigned builds=0;
bool available=false;
struct LocalSceneCache {
    struct {unsigned bytes;} budget;
    template<class Allow> bool build(const std::vector<std::string>&,const std::string&,const std::string&,
                                    Vec3,Vec3,BVH&,std::string&,Allow){
        ++builds;
        return available;
    }
};
}
namespace NorthlightWeatherShelter {bool openSky(const NorthlightGI::BVH&,NorthlightGI::Vec3){return true;}}
namespace NorthlightLocalLights {
constexpr unsigned FirePulse=1;
struct Light {unsigned flags=FirePulse;};
unsigned loads=0;
bool available=false;
bool empty=false;
bool safeMap(const std::string& map){return !map.empty();}
bool valid(const Light&){return true;}
struct Cache {
    explicit Cache(std::string){}
    bool loadLights(const std::string&,const float*,float range,std::vector<Light>& out){
        ++loads;
        clockMs+=loadMillis;
        if(!available)return false;
        if(!empty)out.resize(range>50?2:1);
        return true;
    }
};
}
namespace NorthlightWeatherLensHeat {
template<class Occluded> float sample(const std::vector<NorthlightLocalLights::Light>& fires,const float*,std::nullptr_t,Occluded){
    return fires.empty()?0.f:1.f;
}
}
#include "lens_region_subject.inc"

namespace nlvk {
struct LensChecks {
    static void settle(LensWeatherWorld& world){
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        for(;;){
            {std::lock_guard<std::mutex> guard(world.lock);if(!world.searching)return;}
            assert(std::chrono::steady_clock::now()<until);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    static bool combined(LensWeatherWorld& world){
        std::lock_guard<std::mutex> guard(world.lock);
        return world.requested.exposure&&world.requested.range>=64;
    }
};
}
int main(){
    using namespace nlvk;
    std::filesystem::create_directories("cache/Azeroth");
    std::ofstream("cache/Azeroth/0_0.fg3").put('x');
    const float eye[]={0,0,0};
    LensWeatherWorld world("cache");
    const auto sample=[&](uint64_t time,bool exposure=true,float range=24.f){
        clockMs=time;
        world.update("Azeroth",eye,time,exposure,range);
        LensChecks::settle(world);
        return world.update("Azeroth",eye,time,exposure,range);
    };
    assert(sample(100).exposure==LensExposure::Unavailable);
    NorthlightLocalLights::available=NorthlightGI::available=true;
    for(unsigned t:{350,600,850})sample(t);
    assert(NorthlightGI::builds==1&&NorthlightLocalLights::loads==1);
    const auto restored=sample(1100);
    const bool roof=restored.exposure==LensExposure::Outdoors;
    const bool fires=restored.fires&&restored.fires->size()==1;
    assert(NorthlightGI::builds==2&&NorthlightLocalLights::loads==2);
    clockMs=1101;
    assert(world.update("Kalimdor",eye,1101).exposure==LensExposure::Checking);
    LensChecks::settle(world);
    assert(world.update("Kalimdor",eye,1101).exposure==LensExposure::Unavailable);
    std::filesystem::create_directories("cache/Kalimdor");
    std::ofstream("cache/Kalimdor/0_0.fg3").put('x');
    clockMs=2101;
    world.update("Kalimdor",eye,2101);
    LensChecks::settle(world);
    assert(world.update("Kalimdor",eye,2101).exposure==LensExposure::Outdoors);

    LensWeatherWorld distance("cache");
    const auto narrow=distance.update("Azeroth",eye,2000,true,24);
    assert(!narrow.fires);
    LensChecks::settle(distance);
    assert(distance.update("Azeroth",eye,2000,true,24).fires->size()==1);
    const auto broader=distance.update("Azeroth",eye,2001,true,64);
    const bool filtered=!broader.fires;
    LensChecks::settle(distance);
    assert(distance.update("Azeroth",eye,2001,true,64).fires->size()==2);

    LensWeatherWorld mixed("cache");
    mixed.update("Azeroth",eye,3000,false,64);
    LensChecks::settle(mixed);
    const auto incomplete=mixed.update("Azeroth",eye,3000,true,24);
    assert(incomplete.exposure!=LensExposure::Outdoors);
    LensChecks::settle(mixed);
    const bool combined=LensChecks::combined(mixed);
    const auto full=mixed.update("Azeroth",eye,3000,true,64);
    assert(full.exposure==LensExposure::Outdoors&&full.fires&&full.fires->size()==2);

    NorthlightLocalLights::empty=true;
    LensWeatherWorld noFires("cache");
    const auto before=NorthlightLocalLights::loads;
    for(unsigned now:{4000,5000,6000}){
        noFires.update("Azeroth",eye,now);
        LensChecks::settle(noFires);
        const auto env=noFires.update("Azeroth",eye,now);
        assert(env.exposure==LensExposure::Outdoors&&env.fires&&env.fires->empty());
    }
    assert(NorthlightLocalLights::loads==before+1);
    // A refresh queued during a slow query must respect both failure deadlines.
    NorthlightLocalLights::available=NorthlightGI::available=false;
    loadMillis=2000;
    sample(7000);
    assert(clockMs==9000);
    const auto attempts=NorthlightLocalLights::loads,builds=NorthlightGI::builds;
    NorthlightLocalLights::available=NorthlightGI::available=true;
    loadMillis=0;
    sample(9000);
    const bool delayed=NorthlightLocalLights::loads==attempts&&NorthlightGI::builds==builds;
    const auto recovered=sample(10000);
    assert(recovered.exposure==LensExposure::Outdoors&&recovered.fires);
    assert(NorthlightLocalLights::loads==attempts+1&&NorthlightGI::builds==builds+1);
    std::printf("Lens recovery roof=%d fires=%d filtered=%d combined=%d delayed=%d\n",roof,fires,filtered,combined,delayed);
    return roof&&fires&&filtered&&combined&&delayed?0:1;
}
