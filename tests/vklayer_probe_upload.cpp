// Real pack thread, CPU atlas writers and upload path. The fake device records which
// texels a copy would transfer, and allows a recording to be abandoned deterministically.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "frame_pacing.h"
#include "probe_gi_state.h"
#include <cassert>
#include <cstdio>
#include <set>
#include <system_error>

namespace nlvk {enum class Family{Gi};}
namespace {
using GI=nlvk::ProbeGi;
std::atomic<uint64_t> presents{};
struct Device {
    GI probeGi;
    VkDevice handle{};
    std::vector<std::vector<uint8_t>> buffers;
    std::set<VkBuffer> liveBuffers;
    std::set<VkEvent> liveEvents;
    VkEvent next=0,signaled=0;
    bool failEvent=false;
    unsigned failImage=0;
    unsigned copies=0;
    float red=0,green=0;
    VkResult CreateEvent(VkDevice,const VkEventCreateInfo*,const VkAllocationCallbacks*,VkEvent* event){
        if(failEvent)return VK_ERROR_OUT_OF_HOST_MEMORY;
        *event=++next;
        liveEvents.insert(*event);
        return VK_SUCCESS;
    }
    VkResult GetEventStatus(VkDevice,VkEvent event){return event==signaled?VK_EVENT_SET:VK_EVENT_RESET;}
    void DestroyEvent(VkDevice,VkEvent event,const VkAllocationCallbacks*){assert(liveEvents.erase(event)==1);}
    void DestroyBuffer(VkDevice,VkBuffer buffer,const VkAllocationCallbacks*){assert(liveBuffers.erase(buffer)==1);}
    void DestroyImageView(VkDevice,VkImageView,const VkAllocationCallbacks*){}
    void DestroyImage(VkDevice,VkImage,const VkAllocationCallbacks*){}
    void FreeMemory(VkDevice,VkDeviceMemory,const VkAllocationCallbacks*){}
    void UnmapMemory(VkDevice,VkDeviceMemory){}
    void CmdSetEvent(VkCommandBuffer,VkEvent,VkPipelineStageFlags){}
    void CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags,VkPipelineStageFlags,VkDependencyFlags,
                            uint32_t,const VkMemoryBarrier*,uint32_t,const VkBufferMemoryBarrier*,
                            uint32_t,const VkImageMemoryBarrier*){}
    void CmdCopyBufferToImage(VkCommandBuffer,VkBuffer src,VkImage,VkImageLayout,uint32_t,const VkBufferImageCopy*){
        ++copies;
        const auto& a=probeGi.atlas;
        if(src==a.channel[0].staging)std::memcpy(&red,a.channel[0].mapped,sizeof red);
        if(src==a.channel[1].staging)std::memcpy(&green,a.channel[1].mapped,sizeof green);
    }
};
bool probeGiImage(Device* dev,GI::Image& image,uint32_t width,uint32_t height,VkFormat format,uint32_t stride){
    if(dev->failImage&&!--dev->failImage)return false;
    image.width=width;image.height=height;image.format=format;
    dev->buffers.emplace_back(size_t(width)*height*stride);
    image.mapped=dev->buffers.back().data();
    image.staging=dev->buffers.size();
    dev->liveBuffers.insert(image.staging);
    return true;
}
struct HostStage {HostStage(Device*,VkCommandBuffer,const char*,nlvk::Family){}};
void logf(const char*,...){}
bool failLaunch=true;
std::thread probeGiPackThread(void (*run)(GI*),GI* gi){
    if(failLaunch)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    return std::thread(run,gi);
}

#include "probe_gi_upload.inl"

std::shared_ptr<GI::Snapshot> snapshot(const char* map,bool red){
    auto s=std::make_shared<GI::Snapshot>();
    s->map=map;
    s->atlas.resize(NorthlightGI::probeLayout().atlasSize());
    s->atlas[0].occupied=s->atlas[0].probe.valid=true;
    s->atlas[0].probe.sh[0]=red?GI::V{1,0,0}:GI::V{0,1,0};
    s->valid=1;
    return s;
}
}

int main(){
    assert(NorthlightGI::configureProbeLayout({2,2,4}));
    Device dev;
    auto& pack=dev.probeGi.pack;
    const auto upload=[&](const auto& s,uint64_t serial){return probeGiUpload(&dev,{},s,serial,1.f);};
    const auto finish=[&]{
        std::unique_lock<std::mutex> lock(pack.mutex);
        assert(pack.inFlight);
        assert(pack.finished.wait_for(lock,std::chrono::seconds(5),[&]{return pack.done;}));
    };
    const auto a=snapshot("A",true),b=snapshot("B",false);
    try{assert(!upload(a,1));}
    catch(const std::system_error&){assert(false&&"pack launch failure escaped recording");}
    assert(!pack.inFlight&&!pack.queued&&!pack.job.snapshot&&dev.liveEvents.empty());
    failLaunch=false;
    assert(!upload(a,1));
    finish();
    assert(upload(a,1)&&dev.red==1&&dev.green==0); // Ordered read in the writer's recording.
    dev.signaled=dev.next;
    assert(upload(a,1));
    assert(!upload(b,2)); // The first B pack is queued. A must never be exposed as B.
    finish();
    assert(upload(b,2)&&dev.red==0&&dev.green==1);
    assert(!upload(a,3)); // Transfer not signaled.
    assert(!upload(b,2)); // A separate recording cannot rely on its predecessor executing.
    dev.signaled=dev.next;
    assert(upload(b,2));
    dev.failEvent=true;
    assert(!upload(a,3));
    assert(upload(b,3)); // Same-map last good result survives event allocation failure.
    dev.failEvent=false;
    assert(!upload(a,3));
    finish();
    assert(!upload(b,4)); // Drop an obsolete pack after a second switch.
    assert(!upload(b,4));
    finish();
    assert(upload(b,4)&&dev.red==0&&dev.green==1);
    dev.signaled=dev.next;
    const auto unchanged=snapshot("B",false);
    unchanged->delta.baseSerial=4;
    const auto before=dev.copies;
    assert(upload(unchanged,5));
    finish();
    assert(upload(unchanged,5)&&dev.copies==before); // Confirmed same-map delta.

    // Abandon an A transfer, then ask for an empty delta against it. Even if the
    // retired event fires later, only the replacement's own event can authorize reuse.
    assert(!upload(a,6));
    finish();
    assert(upload(a,6)&&dev.red==1&&dev.green==0);
    const auto abandoned=dev.next;
    const auto oldBuffer=dev.probeGi.atlas.channel[0].staging;
    const auto retry=snapshot("A",true);
    retry->delta.baseSerial=6;
    presents=300;
    assert(!upload(retry,7)&&!pack.inFlight);
    presents=301;
    dev.failImage=2;
    assert(!upload(retry,7)&&!pack.inFlight);
    assert(dev.liveBuffers.count(oldBuffer)&&dev.liveEvents.count(abandoned));
    dev.signaled=0;
    const auto copies=dev.copies;
    assert(!upload(retry,7));
    finish();
    assert(upload(retry,7)&&dev.copies==copies+GI::Channels+2);
    assert(dev.probeGi.atlas.channel[0].staging!=oldBuffer);
    assert(!upload(retry,7));
    const auto allocated=dev.buffers.size();
    presents=602;
    assert(!upload(retry,7)&&!pack.inFlight&&dev.buffers.size()==allocated);
    // The first set finally completed. Its storage is safe to reuse, but the
    // old serial is not a valid delta base for the replacement recording.
    dev.signaled=abandoned;
    const auto full=dev.copies;
    assert(!upload(retry,7)&&pack.inFlight&&dev.buffers.size()==allocated);
    finish();
    assert(upload(retry,7)&&dev.copies==full+GI::Channels+2);
    assert(dev.probeGi.atlas.channel[0].staging==oldBuffer);
    assert(!upload(retry,7));
    dev.signaled=dev.next;
    assert(upload(retry,7));
    probeGiFree(&dev);
    assert(dev.liveBuffers.empty()&&dev.liveEvents.empty());
    std::puts("PASS asynchronous Vulkan probe atlas publication");
}
