// Exercise creation under memory pressure without exhausting a real device.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "point_shadow_cubes_state.h"
#include "effect_gpu_costs.h"
#include "shadow_counter_options.h"
#include "weather_texture_data.h"
#include <cassert>
#include <cstdio>
#include <list>
#include <map>
#include <set>

namespace NorthlightGI {
bool loadSceneWithCutoutTexels(const char*,WorldScene&,std::string&,const AllocationAdmission&){assert(false);return false;}
}

namespace nlvk {
using NorthlightPerformance::Family;
constexpr uint32_t kCasterVertexBinding=18;
struct WorldLightingShader {const uint32_t* code;size_t bytes;};
const uint32_t code[]={1,2};
WorldLightingShader localShadowArenaVS(){return {code,4};}
WorldLightingShader localShadowPS(){return {code+1,4};}
}

namespace {
#include "immutable_upload_types.inc"
struct HostFrame {std::list<std::pair<const char*,HostTarget>> targets;};
struct HostPass {VkPipelineLayout extraLayout{};};
HostPass lampMergePass(){return {};}
std::mutex hostLock;
constexpr unsigned HostTextures=16,RegsBinding=16,WeatherArtBinding=17,RegsBytes=4096;
constexpr uint32_t effect_vert_spv[]={1};
struct HostTimer {
    static constexpr unsigned Slots=2,Stages=128;
    VkQueryPool pool{},statistics{};
    bool shadowStats=false;
    double msPerTick{};
    uint64_t mask{};
};
struct Pools : std::vector<VkDescriptorPool> {
    bool fail=false;
    void push_back(VkDescriptorPool pool){
        if(fail)throw std::bad_alloc();
        std::vector<VkDescriptorPool>::push_back(pool);
    }
};
uint64_t clockMs=100;
void logf(const char*,...){}
struct Device {
    VkDevice handle{};
    nlvk::PointShadowCubes pointCubes;
    struct {nlvk::CatalogueLamps::Region resident;} catalogueLamps;
    bool staticSunFormat=true,depth32Format=true;
    struct {
        bool tried=true,ok=true;
        nlvk::RegionRetry initRetry;
        VkSampler nearest{},linear{};
        VkDescriptorSetLayout setLayout=9876;
        VkPipelineLayout layout{};
        VkShaderModule vertex{};
        VkBuffer regs{};
        VkDeviceMemory regsMemory{};
        Pools pools;
        HostImmutableTexture menuSnowArt,menuRoofArt,menuZeroMask;
        unsigned timestampBits=32;
        float timestampPeriod=1.f;
        HostTimer timer;
        struct {
            VkDescriptorSetLayout setLayout;
            VkPipelineLayout pipelineLayout,shipPipelineLayout;
        } staticMirror{9877,9878,9879};
        std::map<const uint32_t*,VkShaderModule> modules;
    } host;

    unsigned calls=0,failAt=0,invalid=0,setAttempts=0,rejectedSets=0;
    unsigned faceAllocations=0;
    VkResult failureCode=VK_ERROR_OUT_OF_DEVICE_MEMORY;
    bool throwAtPipeline=false;
    std::set<uint64_t> live;
    std::vector<uint8_t> mapped;
    VkResult create(uint64_t* out,bool shared=false){
        if(++calls==failAt){*out=~uint64_t(0);return failureCode;}
        *out=calls;
        if(!shared)live.insert(*out);
        return VK_SUCCESS;
    }
    void release(uint64_t value){if(!live.erase(value))++invalid;}
    template<class Info> struct CreateObject {
        Device* dev;
        bool shared=false;
        VkResult operator()(VkDevice,const Info* info,const VkAllocationCallbacks*,uint64_t* out)const{
            if constexpr(std::is_same_v<Info,VkFramebufferCreateInfo>)++dev->faceAllocations;
            if constexpr(std::is_same_v<Info,VkImageCreateInfo>){
                if(info->format==VK_FORMAT_D32_SFLOAT)assert((info->usage&VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)&&
                                                          !(info->usage&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
            }
            if constexpr(std::is_same_v<Info,VkImageViewCreateInfo>){
                if(info->format==VK_FORMAT_D32_SFLOAT)assert(info->subresourceRange.aspectMask==VK_IMAGE_ASPECT_DEPTH_BIT);
            }
            return dev->create(out,shared);
        }
    };
#define CUBE_OBJECT(name) \
    CreateObject<Vk##name##CreateInfo> Create##name{this}; \
    void Destroy##name(VkDevice,Vk##name value,const VkAllocationCallbacks*){release(value);}
    CUBE_OBJECT(Image)
    CUBE_OBJECT(ImageView)
    CUBE_OBJECT(Buffer)
    CUBE_OBJECT(Event)
    CUBE_OBJECT(RenderPass)
    CUBE_OBJECT(Framebuffer)
    CUBE_OBJECT(DescriptorSetLayout)
    CUBE_OBJECT(DescriptorPool)
    CUBE_OBJECT(Sampler)
    CUBE_OBJECT(PipelineLayout)
    CUBE_OBJECT(QueryPool)
#undef CUBE_OBJECT
    CreateObject<VkShaderModuleCreateInfo> CreateShaderModule{this,true}; // Shared host module cache.
    void DestroyShaderModule(VkDevice,VkShaderModule module,const VkAllocationCallbacks*){release(module);}
    VkResult AllocateDescriptorSets(VkDevice,const VkDescriptorSetAllocateInfo*,VkDescriptorSet* out){
        ++setAttempts;
        if(rejectedSets){--rejectedSets;*out=~uint64_t(0);return failureCode;}
        return create(out,true); // Freed with the pool.
    }
    void UpdateDescriptorSets(VkDevice,uint32_t,const VkWriteDescriptorSet*,uint32_t,const VkCopyDescriptorSet*){}
    void GetImageMemoryRequirements(VkDevice,VkImage,VkMemoryRequirements* r){*r={64,1,1};}
    void GetBufferMemoryRequirements(VkDevice,VkBuffer,VkMemoryRequirements* r){*r={64,1,1};}
    CreateObject<VkMemoryAllocateInfo> AllocateMemory{this};
    void FreeMemory(VkDevice,VkDeviceMemory memory,const VkAllocationCallbacks*){release(memory);}
    VkResult BindImageMemory(VkDevice,VkImage,VkDeviceMemory,VkDeviceSize){return ++calls==failAt?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;}
    VkResult BindBufferMemory(VkDevice,VkBuffer,VkDeviceMemory,VkDeviceSize){return ++calls==failAt?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;}
    VkResult MapMemory(VkDevice,VkDeviceMemory memory,VkDeviceSize,VkDeviceSize size,VkMemoryMapFlags,void** out){
        assert(live.count(memory));
        if(++calls==failAt)return VK_ERROR_MEMORY_MAP_FAILED;
        mapped.resize(size);*out=mapped.data();
        return VK_SUCCESS;
    }
    void UnmapMemory(VkDevice,VkDeviceMemory memory){assert(live.count(memory));}
    VkResult ResetEvent(VkDevice,VkEvent event){assert(live.count(event));return VK_SUCCESS;}
    VkResult createNorthlightPipeline(const VkGraphicsPipelineCreateInfo&,VkPipeline* out){
        if(throwAtPipeline)throw std::bad_alloc();
        return create(out);
    }
    void DestroyPipeline(VkDevice,VkPipeline pipeline,const VkAllocationCallbacks*){release(pipeline);}
};

HostTexture hostImmutableTexture(Device*,VkCommandBuffer,HostImmutableTexture& state,nlvk::Family,const char*){
    return {state.usable?state.image.view:VK_NULL_HANDLE};
}
uint32_t deviceMemoryType(Device*,uint32_t,VkMemoryPropertyFlags=0){return 0;}
VkRenderPass hostRenderPass(Device* dev,VkFormat,VkAttachmentLoadOp,VkImageLayout,VkImageLayout,VkResult* error=nullptr){
    VkRenderPass handle{};
    const auto result=dev->create(&handle,true);
    if(error)*error=result;
    return result==VK_SUCCESS?handle:VK_NULL_HANDLE;
}
VkPipeline hostPipeline(Device* dev,const HostPass& pass,VkRenderPass,VkFormat,VkResult* error=nullptr){
    assert(pass.extraLayout);
    if(dev->throwAtPipeline)throw std::bad_alloc();
    VkPipeline handle{};
    const auto result=dev->create(&handle,true);
    if(error)*error=result;
    return result==VK_SUCCESS?handle:VK_NULL_HANDLE;
}
uint32_t worldFrame(){return uint32_t(clockMs);}
#define GetTickCount64() clockMs
#include "point_cube_alloc.inc"

bool startLighting(Device* dev,[[maybe_unused]] const NorthlightLocalLightSelection::Selection& lamps){
    [[maybe_unused]] auto& c=dev->pointCubes;
    [[maybe_unused]] const struct {std::string map;} state{"Kalimdor"};
    const struct {unsigned shadowLimit;} config{64};
#include "point_cube_demand.inc"
    return true;
}
void checkLightingOnly(){
    auto storage=std::make_unique<Device>();auto* dev=storage.get();
    NorthlightLocalLightSelection::Selection selection;
    selection.count=64;
    for(unsigned i=0;i<selection.count;++i){
        auto& lamp=selection.sources[i];
        lamp.sourceId=i+1;lamp.attenuationEnd=12;
        lamp.flags=NorthlightLocalLights::Attached;
    }
    auto& region=dev->catalogueLamps.resident;
    region.map="Kalimdor";
    auto& last=selection.sources[selection.count-1];
    selection.sources[selection.count]=last;
    selection.sources[selection.count].flags|=NorthlightLocalLights::CastShadow;
    const bool ready=startLighting(dev,selection);
    std::fprintf(stderr,"LIGHT_ONLY slots=%u driverCalls=%u live=%zu\n",dev->pointCubes.slots,dev->calls,dev->live.size());
    assert(!ready&&!dev->calls&&dev->live.empty()&&!dev->pointCubes.geometry);
    region.lights.push_back(last);
    assert(!startLighting(dev,selection)&&!dev->calls);
    last.flags|=NorthlightLocalLights::CastShadow;
    assert(startLighting(dev,selection)&&dev->pointCubes.slots==64);
    const auto calls=dev->calls;
    last.flags=NorthlightLocalLights::Attached;
    assert(startLighting(dev,selection)&&dev->calls==calls); // Retire old slots normally.
    pointCubesFree(dev);
    assert(!dev->invalid&&dev->live.empty());

    // Keep the existing lookahead when catalogue geometry may be loaded.
    storage=std::make_unique<Device>();dev=storage.get();
    auto& other=dev->catalogueLamps.resident;
    other.map="Northrend";
    other.lights.push_back(last);
    other.lights.back().flags=NorthlightLocalLights::CastShadow;
    assert(!startLighting(dev,selection)&&!dev->calls);
    other.map="Kalimdor";
    assert(startLighting(dev,selection)&&dev->pointCubes.slots==64);
    pointCubesFree(dev);
    assert(!dev->invalid&&dev->live.empty());
}
#undef GetTickCount64

void releaseHost(Device* dev){
    auto& host=dev->host;
    for(auto pool:host.pools)dev->DestroyDescriptorPool(dev->handle,pool,nullptr);
    if(host.timer.statistics)dev->DestroyQueryPool(dev->handle,host.timer.statistics,nullptr);
    if(host.timer.pool)dev->DestroyQueryPool(dev->handle,host.timer.pool,nullptr);
    hostFreeCore(dev);
    assert(!dev->invalid&&dev->live.empty());
}

// Fail buffer creation, allocation, binding and mapping in turn. None
// may publish a handle or leave resources behind on the range fallback.
void checkLampUpload(){
    for(unsigned fault=0;fault<=4;++fault){
        auto dev=std::make_unique<Device>();
        dev->failAt=fault;
        VkBuffer buffer{};VkDeviceMemory memory{};
        void* mapped=nullptr;
        const bool ok=hostCreateRegs(dev.get(),buffer,memory,nullptr,64,&mapped);
        assert(ok==!fault);
        if(ok){
            assert(buffer&&memory&&mapped==dev->mapped.data());
            dev->UnmapMemory(dev->handle,memory);
            dev->DestroyBuffer(dev->handle,buffer,nullptr);
            dev->FreeMemory(dev->handle,memory,nullptr);
        }else assert(!buffer&&!memory);
        assert(!dev->invalid&&dev->live.empty());
    }
}

bool hostFailure(unsigned fault,bool poolAllocation=false){
    auto dev=std::make_unique<Device>();
    auto& host=dev->host;
    host.tried=host.ok=false;host.setLayout=0;
    host.pools.fail=poolAllocation;
    dev->CreateShaderModule.shared=false;
    dev->failAt=fault;
    if(fault==11||fault==12){
        host.timer.shadowStats=true;
        assert(hostInit(dev.get())&&host.timer.pool&&host.regs);
        assert(bool(host.timer.statistics)==(fault==12));
        releaseHost(dev.get());
        return true;
    }
    if(fault==10){
        // Timestamp support is optional. Losing it must not disable rendering.
        assert(hostInit(dev.get())&&!host.timer.pool&&host.regs);
        releaseHost(dev.get());
        return true;
    }
    try{assert(!hostInit(dev.get()));}
    catch(const std::bad_alloc&){
        std::fprintf(stderr,"host initialisation threw on pool registration: live=%zu\n",dev->live.size());
        return false;
    }
    if(!dev->live.empty()||dev->invalid||host.nearest||host.linear||host.setLayout||host.layout||
       !host.pools.empty()||host.vertex||host.regs||host.regsMemory){
        std::fprintf(stderr,"host initialisation failure %u: live=%zu invalid=%u\n",fault,dev->live.size(),dev->invalid);
        return false;
    }
    const auto calls=dev->calls;
    host.pools.fail=false;
    dev->failAt=0;
    clockMs+=999;
    assert(!hostInit(dev.get())&&dev->calls==calls);
    ++clockMs;
    assert(hostInit(dev.get())&&host.regs&&host.timer.pool&&host.pools.size()==1);
    assert(hostInit(dev.get())&&dev->calls==calls+10);
    releaseHost(dev.get());
    return true;
}

bool textureFailure(){
    bool ok=true;
    uint8_t pixels[16]={42};
    const uint8_t* mip[]={pixels,pixels+12};
    // Fail every image, event, sampler, buffer, memory, bind and map call.
    for(unsigned fault=1;fault<=10;++fault){
        auto dev=std::make_unique<Device>();
        HostImmutableTexture state;
        dev->failAt=fault;
        assert(!hostCreateImmutable(dev.get(),state,mip,2,4,4,1,VK_FORMAT_R8_UNORM,1,true));
        if(dev->invalid||!dev->live.empty()||state.usable||!state.copies.empty()){
            std::fprintf(stderr,"Texture failure %u: invalid destroys=%u retained=%zu\n",fault,dev->invalid,dev->live.size());
            ok=false;
        }
    }
    auto dev=std::make_unique<Device>();
    HostImmutableTexture state;
    const auto upload=[&]{return hostUploadImmutable(dev.get(),state,pixels,4,4,VK_FORMAT_R8_UNORM,1);};
    for(unsigned delay:{1000u,2000u,4000u,8000u,8000u}){
        dev->failAt=dev->calls+1;
        assert(!upload());
        clockMs+=delay-1;
        assert(!upload()&&dev->live.empty());
        ++clockMs;
        if(dev->calls!=dev->failAt){
            std::fprintf(stderr,"Liquid texture retry: attempts=%u expected=%u\n",dev->calls,dev->failAt);
            ok=false;
            break;
        }
    }
    dev->failAt=0;
    if(upload()){
        assert(dev->mapped.front()==42);
        const auto image=state.image.image;
        pixels[0]=29;state.resident=true;
        assert(upload()&&!state.resident&&image==state.image.image&&dev->mapped.front()==29);
        hostFreeImmutable(dev.get(),state);
    }else ok=false;
    const auto menu=[&](auto request,HostImmutableTexture& texture){
        dev->failAt=dev->calls+1;
        assert(!request(dev.get(),nullptr).view);
        clockMs+=999;
        assert(!request(dev.get(),nullptr).view&&dev->calls==dev->failAt);
        ++clockMs;
        const auto view=request(dev.get(),nullptr).view;
        const auto attempts=dev->calls;
        if(!view||request(dev.get(),nullptr).view!=view||dev->calls!=attempts){
            std::fprintf(stderr,"Menu texture did not recover and stay resident\n");
            ok=false;
        }
        hostFreeImmutable(dev.get(),texture);
    };
    menu(hostMenuSnowArt,dev->host.menuSnowArt);
    menu(hostMenuRoofArt,dev->host.menuRoofArt);
    menu(hostMenuZeroMask,dev->host.menuZeroMask);
    return ok&&dev->live.empty()&&!dev->invalid;
}

bool descriptorFailure(VkResult error,unsigned rejected,unsigned attempts,unsigned pools){
    auto dev=std::make_unique<Device>();
    auto& host=dev->host;
    assert(hostAddPool(dev.get())==VK_SUCCESS);
    dev->failureCode=error;dev->rejectedSets=rejected;
    VkDescriptorPool owner{};
    const auto set=hostAllocateSet(dev.get(),host.setLayout,owner);
    const bool success=attempts>rejected;
    const bool valid=dev->setAttempts==attempts&&host.pools.size()==pools&&dev->live.size()==pools&&
        (success?set&&set!=~uint64_t(0)&&owner==host.pools.back():!set&&!owner);
    if(!valid)std::fprintf(stderr,"descriptor error %d: attempts=%u retained pools=%zu owner=%llu\n",
                           int(error),dev->setAttempts,host.pools.size(),(unsigned long long)owner);
    // The first pool must still serve a later request. A failed fresh pool owns no sets.
    dev->rejectedSets=0;
    assert(hostAllocateSet(dev.get(),host.setLayout,owner)&&owner==host.pools.front());
    for(auto pool:host.pools)dev->DestroyDescriptorPool(dev->handle,pool,nullptr);
    assert(!dev->invalid&&dev->live.empty());
    return valid;
}

void permanentFailure(){
    auto dev=std::make_unique<Device>();
    auto& host=dev->host;
    host.tried=host.ok=false;host.setLayout=0;
    dev->failAt=3;dev->failureCode=VK_ERROR_FEATURE_NOT_PRESENT;
    assert(!hostInit(dev.get()));
    clockMs+=60000;
    assert(!hostInit(dev.get())&&dev->calls==3&&dev->live.empty());
    dev=std::make_unique<Device>();
    dev->failAt=1;dev->failureCode=VK_ERROR_FORMAT_NOT_SUPPORTED;
    assert(!pointCubesEnsure(dev.get(),2));
    clockMs+=60000;
    assert(!pointCubesEnsure(dev.get(),2)&&dev->calls==1&&dev->live.empty());
}

bool mirrorFailure(unsigned fault){
    auto dev=std::make_unique<Device>();
    auto& mirror=dev->host.staticMirror;
    mirror={};
    dev->failAt=fault;
    assert(!staticMirrorLayout(dev.get()));
    assert(staticMirrorLayout(dev.get()));
    if(dev->live!=std::set<uint64_t>{mirror.setLayout,mirror.pipelineLayout,mirror.shipPipelineLayout}){
        std::fprintf(stderr,"mirror layout failure %u: live=%zu after retry\n",fault,dev->live.size());
        return false;
    }
    assert(dev->calls==4);
    return true;
}

bool failure(unsigned fault,unsigned slots,bool oom=false){
    auto owner=std::make_unique<Device>();
    auto& dev=*owner;
    dev.failAt=fault;dev.throwAtPipeline=oom;
    assert(!pointCubesEnsure(&dev,slots));
    if(!dev.live.empty()||dev.invalid||dev.pointCubes.geometry){
        std::fprintf(stderr,"lamp allocation %u (%u slots): live=%zu invalid=%u geometry=%d\n",
                     fault,slots,dev.live.size(),dev.invalid,int(bool(dev.pointCubes.geometry)));
        return false;
    }
    const auto calls=dev.calls;
    dev.failAt=0;dev.throwAtPipeline=false;
    clockMs+=999;
    assert(!pointCubesEnsure(&dev,slots)&&dev.calls==calls);
    ++clockMs;
    assert(pointCubesEnsure(&dev,slots)&&dev.pointCubes.geometry&&dev.pointCubes.slots==slots);
    const auto ready=dev.calls;
    assert(pointCubesEnsure(&dev,slots)&&dev.calls==ready);
    pointCubesFree(&dev);
    pointCubesFree(&dev);
    assert(!dev.invalid&&dev.live.empty()&&!dev.pointCubes.slots&&!dev.pointCubes.retry.delay);
    return true;
}

bool mergeFailure(unsigned fault,bool oom=false){
    auto dev=std::make_unique<Device>();
    auto& cubes=dev->pointCubes;
    cubes.slots=64;
    dev->failAt=fault;
    dev->throwAtPipeline=oom;
    bool escaped=false;
    try{assert(!lampMergeReady(dev.get()));}
    catch(const std::bad_alloc&){escaped=true;}
    const auto retained=dev->live.size();
    const auto calls=dev->calls;
    dev->failAt=0;dev->throwAtPipeline=false;
    clockMs+=999;
    const bool delayed=!lampMergeReady(dev.get())&&dev->calls==calls;
    ++clockMs;
    const bool recovered=lampMergeReady(dev.get());
    lampMergeFree(dev.get());
    lampMergeFree(dev.get());
    if(escaped||retained||!delayed||!recovered||!dev->live.empty()||dev->invalid){
        std::fprintf(stderr,"Merge fault %u: escaped=%d retained=%zu delayed=%d recovered=%d invalid=%u\n",
                     fault,int(escaped),retained,int(delayed),int(recovered),dev->invalid);
        return false;
    }
    return true;
}

bool depthFailure(unsigned fault){
    auto dev=std::make_unique<Device>();
    HostFrame frame;
    dev->failAt=fault;
    assert(!lampDepth(dev.get(),frame));
    const auto calls=dev->calls;
    assert(!lampDepth(dev.get(),frame)&&dev->calls==calls);
    ++clockMs;
    auto* depth=lampDepth(dev.get(),frame);
    if(!depth||!depth->view||frame.targets.size()!=1){
        std::fprintf(stderr,"Actor depth fault %u: no recovery on next frame, targets=%zu\n",fault,frame.targets.size());
        return false;
    }
    assert(depth->format==VK_FORMAT_D32_SFLOAT&&depth->w==256&&depth->h==256);
    const auto ready=dev->calls;
    assert(lampDepth(dev.get(),frame)==depth&&dev->calls==ready);
    hostFreeImage(dev.get(),frame.targets.front().second);
    return !dev->invalid&&dev->live.empty();
}

bool mergeAllocations(){
    auto dev=std::make_unique<Device>();dev->pointCubes.slots=64;
    assert(lampMergeReady(dev.get()));
    const auto total=dev->calls;
    assert(total==4&&!dev->faceAllocations);
    auto& merge=dev->pointCubes.merge;
    assert(lampMergeFramebuffer(dev.get(),383));
    const auto last=merge.framebuffers[383];
    assert(last&&dev->faceAllocations==1);
    for(unsigned delay:{1000u,2000u,4000u,8000u,8000u}){
        dev->failAt=dev->calls+1;
        assert(!lampMergeFramebuffer(dev.get(),0)&&!merge.framebuffers[0]);
        clockMs+=delay-1;
        assert(lampMergeReady(dev.get())&&lampMergeFramebuffer(dev.get(),383));
        assert(!lampMergeFramebuffer(dev.get(),1)&&dev->calls==dev->failAt);
        assert(merge.framebuffers[383]==last&&dev->live.count(last));
        ++clockMs;
    }
    for(unsigned i=0;i<384;++i)assert(lampMergeFramebuffer(dev.get(),i));
    assert(!merge.retry.delay&&dev->faceAllocations==384+5);
    const auto ready=dev->calls;
    for(unsigned i=384;i--;)assert(lampMergeFramebuffer(dev.get(),i));
    assert(dev->calls==ready);
    lampMergeFree(dev.get());
    assert(!dev->invalid&&dev->live.empty());
    bool ok=mergeFailure(0,true);
    for(unsigned i=1;i<=total;++i){
        ok&=mergeFailure(i);
        ok&=depthFailure(i);
        auto permanent=std::make_unique<Device>();
        permanent->failureCode=VK_ERROR_FEATURE_NOT_PRESENT;permanent->failAt=i;
        assert(!lampMergeReady(permanent.get()));
        clockMs+=30000;
        assert(!lampMergeReady(permanent.get())&&permanent->calls==i);
        assert(permanent->live.empty()&&!permanent->invalid);
    }
    std::printf("PASS actor merge: zero eager framebuffers, one first use, 384 cached faces and four depth faults\n");
    return ok;
}

bool retry(){
    auto dev=std::make_unique<Device>();
    for(unsigned delay:{1000u,2000u,4000u,8000u,8000u}){
        dev->failAt=dev->calls+1;
        if(pointCubesEnsure(dev.get(),1)||dev->calls!=dev->failAt){
            std::fprintf(stderr,"lamp retry at %llu ms: calls=%u expected=%u\n",
                         (unsigned long long)clockMs,dev->calls,dev->failAt);
            return false;
        }
        clockMs+=delay-1;
        assert(!pointCubesEnsure(dev.get(),1)&&dev->calls==dev->failAt);
        ++clockMs;
    }
    if(!pointCubesEnsure(dev.get(),1))return false;
    pointCubesFree(dev.get());
    return !dev->invalid&&dev->live.empty();
}
}

int main(){
    checkLightingOnly();
    if(!mergeAllocations())return 1;
    checkLampUpload();
    bool hosts=hostFailure(0,true);
    hosts&=textureFailure();
    for(unsigned i=1;i<=12;++i)hosts&=hostFailure(i);
    for(auto error:{VK_ERROR_OUT_OF_DEVICE_MEMORY,VK_ERROR_OUT_OF_HOST_MEMORY,VK_ERROR_DEVICE_LOST})
        hosts&=descriptorFailure(error,64,1,1);
    for(auto error:{VK_ERROR_OUT_OF_POOL_MEMORY,VK_ERROR_FRAGMENTED_POOL}){
        hosts&=descriptorFailure(error,1,2,2);
        hosts&=descriptorFailure(error,64,2,1);
    }
    if(!hosts)return 1;
    permanentFailure();
    for(unsigned i=1;i<=3;++i)if(!mirrorFailure(i))return 1;
    auto dev=std::make_unique<Device>();
    assert(pointCubesEnsure(dev.get(),64));
    const auto last=dev->calls;
    assert(last>800);
    pointCubesFree(dev.get());
    assert(!dev->invalid&&dev->live.empty());
    const bool released=failure(last,64);
    if(!retry()||!released)return 1;
    dev=std::make_unique<Device>();
    assert(pointCubesEnsure(dev.get(),2));
    const auto sites=dev->calls;
    pointCubesFree(dev.get());
    assert(!dev->invalid&&dev->live.empty());
    for(unsigned i=1;i<=sites;++i)if(!failure(i,2))return 1;
    if(!failure(0,2,true))return 1;
    dev=std::make_unique<Device>();
    dev->depth32Format=false;
    assert(!pointCubesEnsure(dev.get(),2)&&!dev->calls&&!dev->pointCubes.geometry);
    std::printf("PASS lamp allocations: %u fault sites, 64-slot pipeline, host allocation failure and retry\n",sites);
}
