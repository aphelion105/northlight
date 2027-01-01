// A recording can be discarded. Until completion is observed, another
// recording may upload both images again, even if they were just sampled.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "effect_row_reuse.h"
#include "region_retry.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <future>
#include <mutex>
#include <vector>

namespace nlvk {
enum class Family {Fog,Sky};
struct CpuFamilyScope {CpuFamilyScope(Family,const char*){}};
}
namespace NorthlightEffectRegisters {constexpr unsigned Rows=256;}
namespace NorthlightRegionalFog {
constexpr unsigned N=1;
struct Field {std::array<float,4> texels{};};
}
namespace {
enum class Fault {None,Launch,Bake,Allocate,Throw};
Fault fault=Fault::None;
uint64_t clockMs=100;
uint64_t GetTickCount64(){return clockMs;}
unsigned starts=0,bakes=0;
constexpr int THREAD_PRIORITY_BELOW_NORMAL=0;
int GetCurrentThread(){return 0;}
void SetThreadPriority(int,int){}
template<class Work> auto launch(std::launch,Work work){
    ++starts;
    if(fault==Fault::Launch)throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    std::packaged_task<decltype(work())()> task(std::move(work));
    auto result=task.get_future();
    task();
    return result;
}
namespace NorthlightMoonClouds {
constexpr unsigned Size=1;
std::array<uint8_t,1> atlas(){return {42};}
}
namespace NorthlightFogClouds {
constexpr unsigned N=2;
struct Quantiles {unsigned marker=0;};
std::vector<uint8_t> generate(){
    ++bakes;
    if(fault==Fault::Bake)throw std::bad_alloc();
    return std::vector<uint8_t>(N*N*N,uint8_t(bakes));
}
Quantiles quantiles(const uint8_t* pixels){return {pixels[0]};}
}
std::mutex hostLock;
template<class... Args> void logf(const char*,Args...){}
struct HostTarget {VkImage image=0;VkImageView view=0;};
#include "fog_texture_state.inc"
struct HostState {
    struct {bool storageImages=false;} compute;
    VkBuffer regs=0;
#include "fog_noise_state.inc"
};
struct HostTexture {VkImageView view{};bool linear{};VkImageLayout layout{};VkSampler sampler{};};
struct Device;
struct HostFrame {
    struct {struct {VkCommandBuffer owner{};} key;} world;
#include "fog_terrain_state.inc"
    VkBuffer regs=6;
};
struct HostPass {const float (*rows)[4];unsigned rowCount;};
struct Device {
    VkDevice handle{};
    HostState host;
    unsigned allocations=0,live=0;
    void DestroySampler(VkDevice,VkSampler,const void*){--live;}
    void DestroyEvent(VkDevice,VkEvent,const void*){--live;}
    void DestroyBuffer(VkDevice,VkBuffer,const void*){--live;}
    void FreeMemory(VkDevice,VkDeviceMemory,const void*){--live;}
    struct {uint32_t family=0;} hdrWsi;
    VkPipelineStageFlags before=0,after=0;
    unsigned updates=0,copies=0,barriers=0;
    bool submitted=false,recorded=false;
    VkResult CreateEvent(VkDevice,const VkEventCreateInfo*,const void*,VkEvent* event){*event=7;++live;return VK_SUCCESS;}
    VkResult ResetEvent(VkDevice,VkEvent event){assert(event==7);submitted=false;return VK_SUCCESS;}
    VkResult GetEventStatus(VkDevice,VkEvent event){return event==7&&submitted?VK_EVENT_SET:VK_EVENT_RESET;}
    void CmdSetEvent(VkCommandBuffer,VkEvent event,VkPipelineStageFlags){if(event==7)recorded=true;}
    void submit(){submitted|=recorded;recorded=false;}
    void CmdUpdateBuffer(VkCommandBuffer,VkBuffer,VkDeviceSize,VkDeviceSize,const void*){++updates;}
    void CmdCopyBufferToImage(VkCommandBuffer,VkBuffer,VkImage,VkImageLayout,uint32_t,const VkBufferImageCopy*){++copies;}
    void CmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags src,VkPipelineStageFlags dst,VkDependencyFlags,
                            uint32_t,const VkMemoryBarrier* memory,uint32_t,const VkBufferMemoryBarrier*,
                            uint32_t,const VkImageMemoryBarrier* image){
        ++barriers;
        if(image){
            if(image->dstAccessMask==VK_ACCESS_TRANSFER_WRITE_BIT)before=src;
            if(image->dstAccessMask==VK_ACCESS_SHADER_READ_BIT)after=dst;
        }else if(memory){
            if(memory->srcAccessMask==VK_ACCESS_UNIFORM_READ_BIT)before=src;
            if(memory->dstAccessMask==VK_ACCESS_UNIFORM_READ_BIT)after=dst;
        }
    }
};
void hostFreeImage(Device* dev,HostTarget& image){if(image.image)--dev->live;image={};}
bool hostAllocateImmutable(Device* dev,HostImmutableTexture& tex,const uint8_t* const* levels,uint32_t,
                           uint32_t,uint32_t,uint32_t,VkFormat,uint32_t,bool){
    ++dev->allocations;
    tex.image={1,levels[0][0]};tex.uploaded=2;tex.wrap=3;tex.staging=4;tex.memory=5;
    dev->live+=5;
    if(fault==Fault::Throw)throw std::bad_alloc();
    tex.copies.emplace_back();
    return fault!=Fault::Allocate;
}
struct HostStage {HostStage(Device*,VkCommandBuffer,const char*,nlvk::Family){}};
bool createFogTerrainUpload(Device*,HostFrame::TerrainUpload&,VkDeviceSize){return false;}
#include "vklayer_fog_paths.inl"

bool check(bool compute,bool storage,bool extraGraphics=false){
    fault=Fault::None;
    Device dev;
    // A separate compute queue does not support dispatches on the world queue.
    VkQueueFamilyProperties family[2]{};
    family[0].queueFlags=VK_QUEUE_GRAPHICS_BIT;
    if(compute)family[0].queueFlags|=VK_QUEUE_COMPUTE_BIT;
    family[1].queueFlags=VK_QUEUE_COMPUTE_BIT;
    if(extraGraphics)family[1].queueFlags|=VK_QUEUE_GRAPHICS_BIT;
    VkDeviceQueueCreateInfo queues[2]{};
    queues[0].queueCount=queues[1].queueCount=1;queues[1].queueFamilyIndex=1;
    VkDeviceCreateInfo info{};info.queueCreateInfoCount=2;info.pQueueCreateInfos=queues;
    VkFormatProperties format{};
    format.optimalTilingFeatures=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if(storage)format.optimalTilingFeatures|=VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    configure(&dev,&info,family,2,format);
    const bool enabled=compute&&storage&&!extraGraphics;
    bool ok=dev.host.compute.storageImages==enabled;
    const auto expect=[&](const char* path,VkPipelineStageFlags before,VkPipelineStageFlags after){
        if(dev.before!=before||dev.after!=after){
            std::fprintf(stderr,"%s compute=%d storage=%d extraGraphics=%d masks %x/%x expected %x/%x\n",
                         path,compute,storage,extraGraphics,dev.before,dev.after,before,after);
            ok=false;
        }
        dev.before=dev.after=0;
    };
    constexpr auto fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkPipelineStageFlags readers=fragment;
    if(enabled)readers|=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    HostFrame frame;
    frame.terrain.tried=true;frame.terrain.image={1,2};frame.terrain.buffer=5;
    auto ground=std::make_shared<const NorthlightRegionalFog::Field>();
    for(unsigned i=0;i<2;++i){
        uploadFogTerrain(&dev,nullptr,frame,ground);
        expect("terrain",readers|transfer,readers);
        hostAtmosphereNoise(&dev,nullptr);
        expect("noise",readers|transfer,readers);
    }
    auto cb=reinterpret_cast<VkCommandBuffer>(&frame);
    frame.world.key.owner=cb;
    const auto publish=[&](bool transferNeeded){
        const auto updates=dev.updates,copies=dev.copies,barriers=dev.barriers;
        const auto view=uploadFogTerrain(&dev,cb,frame,ground);
        assert(view==frame.terrain.image.view&&view);
        assert(dev.updates-updates==unsigned(transferNeeded));
        assert(dev.copies-copies==unsigned(transferNeeded));
        assert(dev.barriers-barriers==3*unsigned(transferNeeded));
        if(transferNeeded)expect("owned terrain",readers|transfer,readers);
    };
    publish(true);
    dev.recorded=false; // Reset the primary without submitting.
    publish(true);
    dev.submit();
    publish(false);
    assert(!uploadFogTerrain(&dev,nullptr,frame,ground));
    assert(!uploadFogTerrain(&dev,cb,frame,{}));
    publish(false);
    ground=std::make_shared<const NorthlightRegionalFog::Field>();
    publish(true);
    dev.recorded=false;
    publish(true);
    dev.submit();
    publish(false);
    frame.terrain.completion.destroy(&dev);
    hostMoonCloudAtlas(&dev,nullptr);
    expect("sky",fragment|transfer,fragment);
    float rows[1][4]{};
    hostRecordRows(&dev,nullptr,frame,{rows,1});
    expect("uniforms",readers|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,readers|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT);
    return ok;
}
bool recover(bool atlas,Fault first){
    Device dev;
    starts=bakes=0;
    NorthlightFogClouds::Quantiles distribution{99};
    const auto get=[&]{return atlas?hostMoonCloudAtlas(&dev,nullptr):hostAtmosphereNoise(&dev,nullptr,&distribution);};
    fault=first;
    try {if(get().view)return false;}
    catch(const std::exception&){return false;}
    if(dev.live||distribution.marker!=99)return false;
    const auto attempts=dev.allocations;
    fault=Fault::None;
    for(unsigned i=0;i<60;++i)assert(!get().view&&dev.allocations==attempts);
    clockMs+=1000;
    auto view=get().view;
    if(!view)return false;
    assert(get().view==view&&dev.allocations==attempts+1&&dev.live==5);
    if(atlas)assert(view==42&&!starts);
    else {
        assert(distribution.marker==view&&view==bakes&&!dev.host.noise.generation.valid());
        assert(starts==(first==Fault::Launch||first==Fault::Bake?2u:1u));
    }
    hostFreeImmutable(&dev,atlas?dev.host.skyCloudAtlas:dev.host.noise.texture);
    return !dev.live;
}
}
int main(){
    const bool compute=check(true,true),graphics=check(false,true),fallback=check(true,false);
    const bool launchOK=recover(false,Fault::Launch),bakeOK=recover(false,Fault::Bake);
    const bool upload=recover(false,Fault::Allocate),partial=recover(false,Fault::Throw);
    const bool atlas=recover(true,Fault::Allocate),atlasPartial=recover(true,Fault::Throw);
    std::printf("Fog recovery launch=%d bake=%d upload=%d partial=%d atlas=%d atlasPartial=%d\n",
                launchOK,bakeOK,upload,partial,atlas,atlasPartial);
    return compute&&graphics&&fallback&&check(true,true,true)&&launchOK&&bakeOK&&upload&&partial&&atlas&&atlasPartial?0:1;
}
