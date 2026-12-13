#pragma once
// D3D9's probe GI on the layer (lights-gi plan step 14): the world-keyed probe grid, solved off the render thread with the shared
// solver pieces, and the atlas textures it uploads. One ProbeGi per Device.

#include "../gi/gi_solve_pool.h"
#include "../gi/probe_atlas_layout.h"
#include "../gi/probe_centre.h"
#include "../gi/probe_cascade.h"
#include "../gi/probe_atlas_patch.h"
#include "../gi/scene_source_cache.h"
#include "../gi/world_dynamic_probes.h"
#include "../gi/world_probe_cache.h"
#include "../lights/world_local_lights.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace nlvk {
struct ProbeGi {
    using V=NorthlightGI::Vec3;
    using Atlas=std::vector<NorthlightGI::ProbeAtlasEntry>;

    // What one solve needs. `centre` is the probe window's centre (GIProbeAhead applied), `geometryCentre` the geometry crop's.
    struct Request {
        std::string map;
        V camera,centre,geometryCentre,sunDirection,sunIrradiance,sky;
        unsigned rays=32,bounces=2,threads=1;
        float radius=288.f;
        bool fast=true;

        // The inputs that make an existing probe stale (D3D9's sameStaticLighting plus the solver settings).
        bool sameLighting(const Request& o)const{
            const auto close=[](V a,V b,float tolerance){const V d=a-b;return NorthlightGI::dot(d,d)<=tolerance*tolerance;};
            return map==o.map&&rays==o.rays&&bounces==o.bounces&&fast==o.fast&&radius==o.radius&&
                close(sunDirection,o.sunDirection,.02f)&&close(sunIrradiance,o.sunIrradiance,.02f)&&close(sky,o.sky,.02f);
        }
        // Whether a solve for `o` would produce the same probes as one for this request.
        bool sameSolve(const Request& o)const{
            const auto a=NorthlightGI::probeWindowOrigin(centre),b=NorthlightGI::probeWindowOrigin(o.centre);
            return sameLighting(o)&&a.x==b.x&&a.y==b.y&&a.z==b.z;
        }
    };
    // One published solve: the near atlas, the coarse bank and the window origin they belong to.
    struct Snapshot {
        std::string map;
        V origin;
        Atlas atlas;
        NorthlightGI::ProbeAtlasDelta delta;
        std::shared_ptr<const Atlas> coarse;
        unsigned valid=0;
        bool complete=false;
    };

    // Everything below `mutex` is shared between the render thread and the solver thread.
    std::mutex mutex;
    std::condition_variable wake;
    std::thread thread;
    bool stopping=false,pending=false;
    Request request;
    std::shared_ptr<const Snapshot> published;
    uint64_t serial=0;          // bumped on every publication
    Request submitted;
    bool haveSubmitted=false,logged=false,faded=false;
    std::atomic<bool> stopFlag{false};   // read by the solver's geometry admission
    std::atomic<unsigned> solved{0};

    // The atlas textures (render thread only). Each is device-local, filled from its own host-visible staging buffer.
    struct Image {
        VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
        VkBuffer staging=VK_NULL_HANDLE;VkDeviceMemory stagingMemory=VK_NULL_HANDLE;uint8_t* mapped=nullptr;
        uint32_t width=0,height=0;VkFormat format=VK_FORMAT_UNDEFINED;VkDeviceSize bytes=0;
    };
    static constexpr unsigned Channels=NorthlightGI::ProbeAtlasChannels,Layers=NorthlightGI::ProbeCascadeCount;
    struct Atlas3 {
        Image channel[Channels],previous,local;
        VkEvent uploaded=VK_NULL_HANDLE;bool uploadPending=false;uint64_t pendingSince=0;
        uint32_t n=0;bool ready=false,hasPrevious=false;
        uint64_t uploadedSerial=0;
        NorthlightProbeActivation activation,coarseActivation;
        NorthlightProbeBlend::Mirror blend,coarseBlend;
        NorthlightProbeUpload::LocalVisibilityMirror localMirror;
        std::weak_ptr<const Atlas> uploadedCoarse;
        std::string uploadedMap;
        V origin;
    } atlas;

    ~ProbeGi(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;stopFlag.store(true);}
        wake.notify_all();
        if(thread.joinable())thread.join();
    }
};
}
