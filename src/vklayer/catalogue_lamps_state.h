#pragma once

#include "../lights/local_light_selection.h"
#include "../lights/local_light_batches.h"
#include "../lights/equipment_lights.h"
#include "../lights/particle_lights.h"
#include "lamp_arrivals.h"
#include "tideglass_static_mirror_state.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <memory>

namespace nlvk {
// The decoded equipment light banks one world pass read (equipment_lights.inl).
struct EquipmentBanks {
    std::array<NorthlightEquipmentLights::Native,NorthlightEquipmentLights::MaxReadsPerFrame> banks;
    unsigned count=0;
};
struct CatalogueLamps {
    // The lamps one lamp-fog draw takes (the register rows hold 64); the selection itself holds up to LocalLightLimit.
    static constexpr unsigned Capacity=64;
    // D3D9 admits every cache kind (1 WMO, 2 M2, 3 authored). Records that need a native-client binding go: the x64 client has none.
    static void admit(std::vector<NorthlightLocalLights::Light>& lights){
        lights.erase(std::remove_if(lights.begin(),lights.end(),[](const NorthlightLocalLights::Light& light){
            return (light.flags&NorthlightLocalLights::RequiresNative)!=0;}),lights.end());
    }
    struct Region {
        std::string map;
        std::array<float,3> eye{};
        std::vector<NorthlightLocalLights::Light> all;      // everything in the region, with the windows at full night
        std::vector<NorthlightLocalLights::Light> lights;   // what is lit at the current hour
        float night=-1.f;
        bool missing=false;   // the world cache has no lights file for the map

        // Dusk takes two game hours, so 64 steps are too small to see and rebuild the list rarely.
        void setNight(float value){
            const float step=std::round(std::clamp(value,0.f,1.f)*64.f)/64.f;
            if(step==night)return;
            night=step;NorthlightLocalLights::lightsAt(all,night,lights);
        }

        bool covers(const char* nextMap,const float* nextEye,float radius)const{
            if(map!=nextMap)return false;
            float distance2=0.f;
            for(unsigned axis=0;axis<3;++axis){
                const float delta=nextEye[axis]-eye[axis];
                distance2+=delta*delta;
            }
            return distance2<radius*radius;
        }
    };
    std::shared_ptr<NorthlightLocalLights::Cache> cache;
    std::future<Region> pending;
    Region resident;
    bool logged=false;
    std::string missingMap;   // the map whose missing cache was logged (once per map)
    NorthlightLocalLightSelection::Tracker tracker;
    LampArrivals arrivals;
    // D3D9's equipment flow state (step 10): the bank tracker and the stage that orders its output.
    NorthlightEquipmentLights::Tracker equipment;
    NorthlightParticleLights::Frame particles;
    bool equipmentOn=false;
    std::string trackerMap;
    std::chrono::steady_clock::time_point lastUpdate{};
};

struct CataloguePointCasters {
    struct Key {
        std::string map;
        uint64_t source=0;
        std::array<float,4> pose{};
        friend uint64_t casterTag(const Key& key){return key.source;}
        bool operator==(const Key& other)const{return source==other.source&&pose==other.pose&&map==other.map;}
    };
    struct Build {static_mirror::Arena arena;std::string rejection;uint32_t triangles=0;};
    Key pendingKey,residentKey,rejectedKey;
    std::future<Build> pending;
    std::shared_ptr<const static_mirror::DeviceArena> resident;
    uint64_t retryAt=0;
    std::atomic<bool> drew{false};
    std::atomic<bool> noEligible{false};
};
}
