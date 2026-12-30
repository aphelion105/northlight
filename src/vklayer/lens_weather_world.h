#pragma once
#include "../sky/regional_fog.h"
#include "../sky/weather_lens_heat.h"
#include "../sky/weather_shelter.h"
#include "region_retry.h"

namespace nlvk {
enum class LensExposure { Unavailable, Checking, Sheltered, Outdoors };

using LensFires=std::vector<NorthlightLocalLights::Light>;
struct LensEnvironment {
    LensExposure exposure=LensExposure::Unavailable;
    float heat=0.f;
    std::shared_ptr<const LensFires> fires;
};

// Build and query a narrow camera-local crop off the recording thread. The
// stock client still owns the world precipitation and its own roof behavior.
class LensWeatherWorld {
    using V=NorthlightGI::Vec3;
    struct Location {
        std::string map;
        V eye;
        uint64_t tick=0;
        int tileX=0,tileY=0;
        bool exposure=true;
        float range=24.f;
        float distance2(const Location& other)const{
            const auto travel=eye-other.eye;
            return dot(travel,travel);
        }
        bool sameTile(const Location& other)const{
            return map==other.map&&tileX==other.tileX&&tileY==other.tileY;
        }
    };
    struct Sample { Location location; LensEnvironment value; };
    std::string root;
    NorthlightLocalLights::Cache lights;
    NorthlightGI::LocalSceneCache cache{{8u*1024u*1024u}};
    NorthlightGI::BVH geometry;
    std::shared_ptr<const LensFires> fires;
    Location fireCrop;
    Location crop;
    bool cropReady=false;
    RegionRetry fireRetry,cropRetry;
    std::mutex lock;
    std::condition_variable wake;
    Location requested;
    Sample resident;
    bool queued=false,searching=false,stop=false;
    std::thread worker;

    static int tile(float p){
        using namespace NorthlightRegionalFog;
        return int(std::floor((WorldZero-p)/TileSize));
    }
    bool buildRegion(const Location& here){
        constexpr unsigned Budget=64u*1024u*1024u;
        const auto directory=root+"/"+here.map+"/";
        const V low=here.eye-V(32,32,32),high=here.eye+V(32,32,104);
        std::vector<std::string> files;
        bool center=false;
        for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
            auto path=directory+std::to_string(x)+"_"+std::to_string(y)+".fg3";
            std::error_code error;
            if(!std::filesystem::is_regular_file(NorthlightFiles::pathFromUtf8(path),error))continue;
            center|=x==here.tileX&&y==here.tileY;
            files.push_back(std::move(path));
        }
        std::string error;
        if(!center||!cache.build(files,root+"/models",here.map,low,high,geometry,error,
                                 [](uint64_t bytes){return bytes<=Budget;})){
            geometry=NorthlightGI::BVH{};
            return false;
        }
        return true;
    }
    Sample query(const Location& here){
        const float eye[]={here.eye.x,here.eye.y,here.eye.z};
        // Dry frames and sheltered forges need only the light catalogue.
        if(here.range>fireCrop.range||!fireCrop.sameTile(here)||fireCrop.distance2(here)>16.f*16.f||here.tick<fireCrop.tick){
            fires.reset();fireRetry={};
        }
        // A request may predate a slow load. Time each retry from the worker's failure.
        if(!fires&&!fireRetry.waiting(GetTickCount64())){
            fireCrop=here;
            try{
                auto list=std::make_shared<LensFires>();
                if(lights.loadLights(here.map,eye,here.range+16.f,*list)){
                    list->erase(std::remove_if(list->begin(),list->end(),[](const auto& light){
                        return !(light.flags&NorthlightLocalLights::FirePulse)||!NorthlightLocalLights::valid(light);
                    }),list->end());
                    fires=std::move(list); // A valid empty catalogue is still a complete result.
                }
            }catch(const std::exception&){fires.reset();}
            if(fires)fireRetry={};else fireRetry.fail(GetTickCount64());
        }
        if(!here.exposure)return {here,{LensExposure::Checking,0,fires}};
        if(!crop.sameTile(here)||crop.distance2(here)>16.f*16.f||here.tick<crop.tick){
            cropReady=false;cropRetry={};
        }
        if(!cropReady&&!cropRetry.waiting(GetTickCount64())){
            crop=here;
            try{cropReady=buildRegion(here);}
            catch(const std::exception&){geometry=NorthlightGI::BVH{};}
            if(cropReady)cropRetry={};else cropRetry.fail(GetTickCount64());
        }
        if(!cropReady)return {here,{LensExposure::Unavailable,0,fires}};
        if(!NorthlightWeatherShelter::openSky(geometry,here.eye))return {here,{LensExposure::Sheltered,0,fires}};
        if(!fires)return {here,{LensExposure::Outdoors,0,{}}};
        const float heat=NorthlightWeatherLensHeat::sample(*fires,eye,nullptr,[this](const float* start,const float* end){
            const V origin(start[0],start[1],start[2]),delta(end[0]-start[0],end[1]-start[1],end[2]-start[2]);
            const float distance=std::sqrt(dot(delta,delta));
            return distance>.1f&&geometry.occluded(origin,delta,distance-.1f);
        });
        return {here,{LensExposure::Outdoors,heat,fires}};
    }
    void work(){
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        for(;;){
            Location here;
            {
                std::unique_lock<std::mutex> guard(lock);
                wake.wait(guard,[this]{return queued||stop;});
                if(stop)return;
                here=requested;
                queued=false;
            }
            Sample completed;
            try{completed=query(here);}
            catch(const std::exception&){crop={};cropReady=false;completed.location=std::move(here);}
            {
                std::lock_guard<std::mutex> guard(lock);
                resident=std::move(completed);
                searching=queued;
            }
        }
    }

public:
    explicit LensWeatherWorld(std::string path):root(std::move(path)),lights(root+"/lights"),worker([this]{work();}){}
    ~LensWeatherWorld(){
        {
            std::lock_guard<std::mutex> guard(lock);
            stop=true;
        }
        wake.notify_one();
        worker.join();
    }

    LensEnvironment update(const std::string& map,const float* eye,uint64_t now,bool exposure=true,float range=24.f){
        if(!NorthlightLocalLights::safeMap(map)||!std::all_of(eye,eye+3,[](float x){return std::isfinite(x)&&std::abs(x)<100000.f;}))return {};
        Location here{map,{eye[0],eye[1],eye[2]},now,tile(eye[1]),tile(eye[0]),exposure,range};
        std::lock_guard<std::mutex> guard(lock);
        const bool refresh=!here.sameTile(requested)||here.distance2(requested)>.25f||now-requested.tick>=250;
        if(refresh||range>requested.range||(exposure&&!requested.exposure)){
            // Heat and lens passes may upgrade different parts of the same
            // request. Keep both until the usual spatial or time refresh.
            if(!refresh){
                here.range=std::max(range,requested.range);
                here.exposure=exposure||requested.exposure;
            }
            requested=here;
            queued=searching=true;
            wake.notify_one();
        }
        const auto age=now-resident.location.tick;
        const auto distance=here.distance2(resident.location);
        if(here.sameTile(resident.location)&&age<1000){
            if(distance<=4.f&&range<=resident.location.range)return resident.value;
            if(resident.location.exposure&&(distance<=4.f||(age<100&&distance<=40.f*40.f)))
                return {resident.value.exposure,0,{}};
        }
        return {searching?LensExposure::Checking:LensExposure::Unavailable,0,{}};
    }
};
} // namespace nlvk
