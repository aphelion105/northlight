#pragma once

#include "held_light_crop.h"
#include "../lights/local_light_selection.h"
#include "../lights/local_light_batches.h"
#include "../lights/equipment_lights.h"
#include "../lights/particle_lights.h"
#include "../lights/light_emitter_overrides.h"
#include "../lights/carried_light_types.h"
#include "lamp_arrivals.h"
#include "tideglass_static_mirror_state.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <utility>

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
        std::shared_ptr<const std::vector<NorthlightLocalLights::Light>> baseAll; // unmodified region lights
        std::shared_ptr<const NorthlightLightOverrides::Metadata> metadata;
        bool metadataMissing=false;
        std::vector<NorthlightLocalLights::Light> all;      // everything in the region after overrides, with windows at full night
        std::vector<NorthlightLocalLights::Light> lights;   // what is lit at the current hour
        uint64_t overrideRevision=UINT64_MAX;
        float night=-1.f;
        bool missing=false;   // the world cache has no lights file for the map

        void applyOverrides(const NorthlightLightOverrides::Store& store){
            if(overrideRevision==store.revision)return;
            overrideRevision=store.revision;
            if(baseAll)store.apply(*baseAll,metadata.get(),all);
            else all.clear();
            night=-1.f;
        }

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
    std::string metadataMap;
    std::shared_ptr<const NorthlightLightOverrides::Metadata> metadataCache;
    bool metadataCacheMissing=false;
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
    using Key=PointCasterKey;
    struct Build {static_mirror::Arena arena;std::string rejection;uint32_t triangles=0;};
    Key pendingKey,residentKey,rejectedKey;
    std::future<Build> pending;
    std::shared_ptr<const static_mirror::DeviceArena> resident;
    uint64_t retryAt=0;
    std::atomic<bool> drew{false};
    std::atomic<bool> noEligible{false};

    // The crop to ask for, for a held light with `light` as its exact key.
    Key follow(const Key& light)const{return held_crop::follow(light,pending.valid()?&pendingKey:nullptr,residentKey,rejectedKey);}
};

// Shared state between the Vulkan layer's catalogueLamps and the in-game Light Emitters UI.
struct LightEmitterControlState {
    std::mutex mutex;
    NorthlightLightOverrides::Store store;
    bool loaded=false;
    bool dirty=false;
    std::string loadError;
    std::string map;
    std::array<float,3> camera{};
    bool hasCamera=false;
    std::shared_ptr<const std::vector<NorthlightLocalLights::Light>> baseLights;
    std::shared_ptr<const NorthlightLightOverrides::Metadata> metadata;
    bool metadataMissing=false;
    NorthlightLightOverrides::CarriedLights carried;

    void ensureLoadedLocked(const std::filesystem::path& file){
        if(loaded)return;
        loaded=true;
        std::string err;
        if(!store.loadJson(file,&err))loadError=std::move(err);
        else loadError.clear();
        dirty=false;
    }

    uint64_t ensureLoadedAndRevision(const std::filesystem::path& file){
        std::lock_guard<std::mutex> lock(mutex);
        ensureLoadedLocked(file);
        return store.revision;
    }

    void applyToRegion(const std::filesystem::path& file,CatalogueLamps::Region& region){
        std::lock_guard<std::mutex> lock(mutex);
        ensureLoadedLocked(file);
        region.applyOverrides(store);
    }

    template<class F> void withCarried(const std::filesystem::path& file,F&& use){
        std::lock_guard<std::mutex> lock(mutex);
        ensureLoadedLocked(file);
        use(carried,std::as_const(store));
    }

    void clearCarried(){
        std::lock_guard<std::mutex> lock(mutex);
        carried.live.clear();
    }

    void publishRegion(const CatalogueLamps::Region& region){
        std::lock_guard<std::mutex> lock(mutex);
        map=region.map;
        baseLights=region.baseAll;
        metadata=region.metadata;
        metadataMissing=region.metadataMissing;
    }

    void publishCamera(const char* currentMap,const float* pos){
        std::lock_guard<std::mutex> lock(mutex);
        if(currentMap&&*currentMap&&map.empty())map=currentMap;
        std::copy_n(pos,3,camera.begin());
        hasCamera=true;
    }

    bool resolveSkipOwnModel(uint64_t sourceId,uint64_t& uidOut,std::string& modelKeyOut){
        std::lock_guard<std::mutex> lock(mutex);
        if(!metadata||store.empty())return false;
        uint64_t uid=0;
        const auto* entry=metadata->find(sourceId,&uid);
        if(!entry||!NorthlightLightOverrides::isM2Category(entry->category))return false;
        NorthlightLightOverrides::Override ov;
        if(!store.resolve(sourceId,metadata.get(),ov)||!ov.hasSkipOwnShadow||!ov.skipOwnShadow)return false;
        uidOut=uid;
        modelKeyOut=NorthlightLightOverrides::modelKeyForType(entry->id);
        return true;
    }
};

inline LightEmitterControlState& lightEmitterControl(){
    static LightEmitterControlState state;
    return state;
}
}
