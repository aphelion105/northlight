#pragma once
// D3D9's probe GI on the layer (lights-gi plan step 14): the world-keyed probe grid, solved off the render thread with the shared
// solver pieces, and the atlas textures it uploads. One ProbeGi per Device.

#include "probe_request.h"
#include "../gi/gi_solve_pool.h"
#include "../gi/moving_probe_group.h"
#include "../gi/probe_atlas_layout.h"
#include "../gi/probe_centre.h"
#include "../gi/probe_cascade.h"
#include "../gi/probe_atlas_patch.h"
#include "../gi/scene_source_cache.h"
#include "../gi/world_dynamic_probes.h"
#include "../gi/world_probe_cache.h"
#include "../gi/probe_detail_volume.h"
#include "../lights/catalogue_bounce.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace nlvk {
struct ProbeGi {
    using V=NorthlightGI::Vec3;
    using Atlas=std::vector<NorthlightGI::ProbeAtlasEntry>;

    using Request=ProbeRequest;
    // A probe solved with hits from the GPU, followed until a frame draws from it.
    struct TracedProbe {uint64_t pass=0;V position;unsigned hits=0;uint64_t serial=0;bool uploaded=false;};
    // One published solve: the near atlas, the coarse bank and the window origin they belong to.
    struct Snapshot {
        std::string map;
        V origin;
        Atlas atlas;
        NorthlightGI::ProbeAtlasDelta delta;
        std::shared_ptr<const Atlas> coarse;
        std::shared_ptr<const NorthlightGI::DetailProbeVolume> detail;
        unsigned valid=0;
        bool complete=false;
        ProbeArrivalTag measure;
        TracedProbe traced;
    };
    ProbeArrival arrival;            // render thread only
    uint64_t measureRequests=0;      // render thread only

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
    std::atomic<bool> solving{false};    // true while solver thread is running solve()
    std::atomic<unsigned> solved{0};

    // The atlas textures (render thread only). Each is device-local, filled from its own host-visible staging buffer.
    struct Image {
        VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;
        VkBuffer staging=VK_NULL_HANDLE;VkDeviceMemory stagingMemory=VK_NULL_HANDLE;uint8_t* mapped=nullptr;
        uint32_t width=0,height=0;VkFormat format=VK_FORMAT_UNDEFINED;VkDeviceSize bytes=0;
    };
    static constexpr unsigned Channels=NorthlightGI::ProbeAtlasChannels,Layers=NorthlightGI::ProbeCascadeCount;
    struct AtlasImages {
        Image channel[Channels],previous,local,detail;
        VkEvent uploaded=VK_NULL_HANDLE;
        VkCommandBuffer writer=VK_NULL_HANDLE;
        uint32_t n=0;
        bool detailAvailable=false;
        std::optional<unsigned> detailFailure;
    };
    struct Atlas3 : AtlasImages {
        // Only the render thread publishes a serial. A recorded copy is usable in
        // its own command buffer, but not a patch base until its event signals.
        struct Publication {
            std::string map;
            uint64_t serial=0;
            V origin;
            bool pending=false;
            uint64_t pendingSince=0;
            bool submitted=false;   // pending copy is on the queue, later frames can read it
            bool matches(const std::string& requested)const{return serial&&map==requested;}
        } publication;
        // A timeout cannot prove abandonment. Keep at most one spare set and
        // reuse its storage only after its own copy completes.
        std::optional<AtlasImages> retired;
        // Only a reset, re-record, free or failed end proves the recording
        // cannot execute later. A timeout or failed submit does not.
        void forgetRecordings(uint32_t count,const VkCommandBuffer* list){
            const auto forget=[&](AtlasImages& images){
                if(images.writer&&std::find(list,list+count,images.writer)!=list+count)
                    images.writer=VK_NULL_HANDLE;
            };
            forget(*this);
            if(retired)forget(*retired);
        }
        // only after a successful submit, a dropped recording never runs its copy
        template<class HasCommand> void onSubmit(const HasCommand& has,bool oneQueue){
            if(publication.pending&&writer&&has(writer))publication.submitted=oneQueue;
        }
        bool detailReady=false;
        std::weak_ptr<const NorthlightGI::DetailProbeVolume> uploadedDetail;
        std::array<float,8> detailWindow{};
        NorthlightProbeActivation activation,coarseActivation;
        NorthlightProbeBlend::Mirror blend,coarseBlend;
        NorthlightProbeUpload::LocalVisibilityMirror localMirror;
        std::weak_ptr<const Atlas> uploadedCoarse;
        TracedProbe traced;bool tracedLogged=false;
    } atlas;

    // The CPU half of an atlas upload (texel selection and staging writes) runs on its own thread, so the render thread only
    // records the copies. While a job is in flight (`inFlight`) the worker owns `atlas`'s blend, activation and staging state.
    struct Packed {
        enum class Outcome{Skipped,Unchanged,Copy};
        std::shared_ptr<const Snapshot> snapshot;
        std::string newMap;
        uint64_t serial=0,baseSerial=0;
        bool sameMap=false;
        float now=0;
        Outcome outcome=Outcome::Skipped;
        bool patch=false;
        unsigned count=0;
        bool changeDetail=false;
        Image* images[Channels+3]{};
    };
    struct Pack {
        std::mutex mutex;
        std::condition_variable wake,finished;
        std::thread thread;
        bool stopping=false,queued=false,done=false;
        bool inFlight=false;   // render thread only
        Packed job,result;
        // Same single writer and handoff as staging. Keep the region storage
        // off the render stack and out of the per-frame Packed moves.
        struct Transfers {
            unsigned count=0;
            VkBufferImageCopy regions[NorthlightProbeUpload::PatchRows::Limit]{};
        } copies[Channels+3];
    } pack;

    // The solver owns Vulkan objects, so it has to end before the device does.
    void stopSolver(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;stopFlag.store(true);}
        wake.notify_all();
        if(thread.joinable())thread.join();
    }

    // Actor roots read from the replay (render thread only). An empty map means no valid sample.
    std::string rootsMap;
    std::chrono::steady_clock::time_point rootsAt;
    std::vector<V> roots;
    void clearRoots(){rootsMap.clear();roots.clear();rootsAt={};}

    ~ProbeGi(){
        stopSolver();
        {std::lock_guard<std::mutex> lock(pack.mutex);pack.stopping=true;}
        pack.wake.notify_all();
        if(pack.thread.joinable())pack.thread.join();
    }
};
}
