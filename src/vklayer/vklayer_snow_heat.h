#pragma once
#include "../sky/weather_lens_heat.h"
#include <chrono>
#include <future>

namespace nlvk {
// Only snowfall requests the local flame catalog. Map IO and the spatial
// search run on a worker; the render thread samples the small nearby list.
class SnowHeat {
    NorthlightLocalLights::Cache cache;
    std::string requestedMap;
    std::array<float,3> requestedEye{};
    std::vector<NorthlightLocalLights::Light> flames;
    std::future<std::vector<NorthlightLocalLights::Light>> pending;
public:
    explicit SnowHeat(std::string root):cache(std::move(root)) {}
    float sample(const char* map,const float* position) {
        if(!map || !NorthlightLocalLights::safeMap(map))return 0;
        if(pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try { flames=pending.get(); } catch(const std::exception&) { flames.clear(); }
        }
        const float dx=position[0]-requestedEye[0],dy=position[1]-requestedEye[1],dz=position[2]-requestedEye[2];
        if(!pending.valid() && (requestedMap!=map || dx*dx+dy*dy+dz*dz>64)){
            requestedEye={position[0],position[1],position[2]};
            if(requestedMap!=map)flames.clear();
            requestedMap=map;
            try {
                pending=std::async(std::launch::async,[this,name=requestedMap,eye=requestedEye]{
                    std::vector<NorthlightLocalLights::Light> local;
                    cache.loadLights(name,eye.data(),24,local);
                    local.erase(std::remove_if(local.begin(),local.end(),[](const auto& light){
                        return !(light.flags&NorthlightLocalLights::FirePulse);
                    }),local.end());
                    return local;
                });
            } catch(const std::system_error&) { requestedMap.clear(); }
        }
        if(requestedMap!=map)return 0;
        return NorthlightWeatherLensHeat::sample(flames,position,nullptr,[](const float*,const float*){return false;});
    }
};
}
