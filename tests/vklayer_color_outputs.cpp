// Capture the descriptions Vulkan consumes, without a loader or GPU.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <list>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "weather_texture_data.h"
#include "screen_neutral.h"

bool failCache=false;
template<class T> struct CacheAllocator : std::allocator<T> {
    template<class U> struct rebind {using other=CacheAllocator<U>;};
    CacheAllocator()=default;
    template<class U> CacheAllocator(const CacheAllocator<U>&){}
    T* allocate(size_t n){
        if(failCache)throw std::bad_alloc();
        return std::allocator<T>::allocate(n);
    }
};
template<class T> using CacheVector=std::vector<T,CacheAllocator<T>>;
template<class K,class V> using CacheMap=std::unordered_map<K,V,std::hash<K>,std::equal_to<K>,CacheAllocator<std::pair<const K,V>>>;
struct Device;
#include "color_outputs_state.inc"

struct Device {
    VkDevice handle=VK_NULL_HANDLE;
    HostState host;
    std::unordered_map<int,VkRenderPass> depthRestorePasses;
    std::unordered_map<int,VkPipeline> depthRestorePipelines;
    bool independentBlend=true;
    struct Pass {
        std::vector<uint32_t> slots;
        std::vector<VkAttachmentDescription> images;
    };
    std::vector<Pass> passes;
    unsigned pipelines=0,framebuffers=0,modules=1,sets=0,writes=0;
    VkPhysicalDeviceMemoryProperties memory{};
    Device(){
        memory.memoryTypeCount=1;
        memory.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    }
    std::vector<unsigned char> upload;

    uint64_t serial=100;
    std::unordered_set<uint64_t> live;
    unsigned views=0,buffers=0,images=0;
    VkColorComponentFlags expectedMask=7;
    enum Failure {None,Buffer,Image,Memory,View,Stencil,BindBuffer,BindImage,RenderPass,Pipeline,Unsupported,Map} failure=None;
    VkResult create(uint64_t* out,Failure step){
        if(failure==step){
            *out=UINT64_MAX; // The output handle is undefined on failure and must never reach destruction.
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        }
        live.insert(++serial);*out=serial;return VK_SUCCESS;
    }
    void release(uint64_t handle){if(handle)assert(live.erase(handle)==1);}
    VkResult CreateImageView(VkDevice,const VkImageViewCreateInfo* info,const VkAllocationCallbacks*,VkImageView* result){
        ++views;
        return create(result,(info->subresourceRange.aspectMask&VK_IMAGE_ASPECT_STENCIL_BIT)?Stencil:View);
    }
    VkResult CreateImage(VkDevice,const VkImageCreateInfo*,const VkAllocationCallbacks*,VkImage* result){
        ++images;return create(result,Image);
    }
    VkResult CreateBuffer(VkDevice,const VkBufferCreateInfo*,const VkAllocationCallbacks*,VkBuffer* result){
        ++buffers;return create(result,Buffer);
    }
    void GetBufferMemoryRequirements(VkDevice,VkBuffer,VkMemoryRequirements* req){req->size=4096;req->memoryTypeBits=1;}
    void GetImageMemoryRequirements(VkDevice,VkImage,VkMemoryRequirements* req){req->size=8192;req->memoryTypeBits=1;}
    VkResult AllocateMemory(VkDevice,const VkMemoryAllocateInfo*,const VkAllocationCallbacks*,VkDeviceMemory* result){
        return create(result,Memory);
    }
    VkResult BindBufferMemory(VkDevice,VkBuffer,VkDeviceMemory,VkDeviceSize){return failure==BindBuffer?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;}
    VkResult BindImageMemory(VkDevice,VkImage,VkDeviceMemory,VkDeviceSize){return failure==BindImage?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;}
    void DestroyImageView(VkDevice,VkImageView view,const VkAllocationCallbacks*){release(view);}
    void DestroyImage(VkDevice,VkImage image,const VkAllocationCallbacks*){release(image);}
    void DestroyBuffer(VkDevice,VkBuffer buffer,const VkAllocationCallbacks*){release(buffer);}
    void FreeMemory(VkDevice,VkDeviceMemory memory,const VkAllocationCallbacks*){release(memory);}
    VkResult MapMemory(VkDevice,VkDeviceMemory handle,VkDeviceSize,VkDeviceSize,VkMemoryMapFlags,void** data){
        assert(live.count(handle));
        if(failure==Map)return VK_ERROR_MEMORY_MAP_FAILED;
        using namespace NorthlightWeatherArt;
        upload.resize(kFrostWidth*kFrostHeight+kNoiseWidth*kNoiseHeight+kSnowWidth*kSnowHeight);
        *data=upload.data();
        return VK_SUCCESS;
    }
    void UnmapMemory(VkDevice,VkDeviceMemory handle){assert(live.count(handle));}
    void UpdateDescriptorSets(VkDevice,uint32_t,const VkWriteDescriptorSet*,uint32_t,const VkCopyDescriptorSet*){++writes;}

    VkResult CreateRenderPass(VkDevice,const VkRenderPassCreateInfo* info,const VkAllocationCallbacks*,VkRenderPass* out){
        assert(info->subpassCount==1);
        const auto& sub=info->pSubpasses[0];
        if(failure==RenderPass){*out=UINT64_MAX;return VK_ERROR_OUT_OF_HOST_MEMORY;}
        if(!sub.colorAttachmentCount){
            assert(sub.pDepthStencilAttachment&&sub.pDepthStencilAttachment->attachment==0&&info->attachmentCount==1);
            assert(info->pAttachments[0].finalLayout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        }else assert(sub.colorAttachmentCount<=3&&sub.pColorAttachments);
        auto& pass=passes.emplace_back();
        pass.images.assign(info->pAttachments,info->pAttachments+info->attachmentCount);
        for(const auto& image:pass.images)assert(image.format!=VK_FORMAT_UNDEFINED);
        for(unsigned i=0;i<sub.colorAttachmentCount;++i)pass.slots.push_back(sub.pColorAttachments[i].attachment);
        *out=passes.size();
        return VK_SUCCESS;
    }
    VkResult CreateFramebuffer(VkDevice,const VkFramebufferCreateInfo* info,const VkAllocationCallbacks*,VkFramebuffer* out){
        assert(info->attachmentCount==passes.at(info->renderPass-1).images.size());
        for(unsigned i=0;i<info->attachmentCount;++i)assert(info->pAttachments[i]);
        *out=++framebuffers;
        return VK_SUCCESS;
    }
    VkResult CreateShaderModule(VkDevice,const VkShaderModuleCreateInfo*,const VkAllocationCallbacks*,VkShaderModule* out){
        *out=++modules;
        return VK_SUCCESS;
    }
    VkResult createNorthlightPipeline(const VkGraphicsPipelineCreateInfo& info,VkPipeline* out){
        const auto& blend=*info.pColorBlendState;
        const auto& slots=passes.at(info.renderPass-1).slots;
        if(failure==Pipeline){*out=UINT64_MAX;return VK_ERROR_OUT_OF_DEVICE_MEMORY;}
        if(failure==Unsupported){*out=UINT64_MAX;return VK_ERROR_FEATURE_NOT_PRESENT;}
        assert(blend.attachmentCount==slots.size());
        if(slots.empty())assert(info.pDepthStencilState->depthWriteEnable&&info.pDepthStencilState->depthCompareOp==VK_COMPARE_OP_ALWAYS);
        else assert(blend.pAttachments[0].colorWriteMask==expectedMask);
        for(unsigned i=1;i<blend.attachmentCount;++i){
            if(!independentBlend)
                assert(!std::memcmp(blend.pAttachments,blend.pAttachments+i,sizeof(*blend.pAttachments)));
            else if(slots[i]!=VK_ATTACHMENT_UNUSED)assert(blend.pAttachments[i].colorWriteMask==0xf);
        }
        *out=++pipelines;
        return VK_SUCCESS;
    }
};

void logf(const char*,...){}
constexpr VkDeviceSize RegsBytes=4096;
unsigned long long epoch=0;
unsigned long long worldFrame(){return epoch;}
unsigned long long hid(uint64_t handle){return handle;}
bool hostInit(Device*){return true;}
VkDescriptorSet hostAllocateSet(Device* dev,VkDescriptorSetLayout,VkDescriptorPool& owner){owner=7;return ++dev->sets;}
constexpr uint32_t depth_restore_frag_spv[]={1};
#include "color_outputs_host.inc"

void weatherRecovery(){
    Device dev;
    auto& host=dev.host;
    assert(!hostWeatherArt(&dev)&&dev.live.empty()); // No suitable memory type.
    dev.memory.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for(auto failure:{Device::Buffer,Device::Memory,Device::BindBuffer,Device::Map}){
        dev.failure=failure;
        assert(!hostWeatherArt(&dev)&&!host.weatherArt&&!host.weatherArtMemory&&dev.live.empty());
    }
    dev.failure=Device::None;
    assert(hostWeatherArt(&dev)&&hostWeatherArt(&dev)&&dev.buffers==6&&dev.live.size()==2);
    using namespace NorthlightWeatherArt;
    const auto* data=dev.upload.data();
    constexpr size_t ice=kFrostWidth*kFrostHeight,noise=kNoiseWidth*kNoiseHeight,snow=kSnowWidth*kSnowHeight;
    assert(!std::memcmp(data,kFrostTexels,ice));
    assert(!std::memcmp(data+ice,kNoiseTexels,noise));
    assert(!std::memcmp(data+ice+noise,kSnowTexels,snow));
    dev.DestroyBuffer(dev.handle,host.weatherArt,nullptr);
    dev.FreeMemory(dev.handle,host.weatherArtMemory,nullptr);
    assert(dev.live.empty());
}

bool cacheRecovery(){
    Device dev;
    HostFrame frame;
    HostTexture inputs[HostTextures]{};
    constexpr VkFormat color=VK_FORMAT_R8G8B8A8_UNORM;
    constexpr VkFormat formats[3]={color,color,VK_FORMAT_UNDEFINED};
    constexpr auto layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    constexpr auto load=VK_ATTACHMENT_LOAD_OP_LOAD;
    constexpr uint32_t shader=3;
    HostPass p;
    p.code=&shader;p.bytes=sizeof shader;p.blend.colorWriteMask=7;
    bool ok=true;
    const auto fail=[&](auto request,const char* name){
        failCache=true;
        try{assert(!request());}
        catch(const std::bad_alloc&){std::fprintf(stderr,"Cache allocation escaped: %s\n",name);ok=false;}
        failCache=false;
    };
    const auto single=[&]{return hostRenderPass(&dev,color,load,layout,layout);};
    const auto stencil=[&]{return hostRenderPassStencil(&dev,color,VK_FORMAT_D32_SFLOAT_S8_UINT,layout);};
    const auto multi=[&]{return hostRenderPassMulti(&dev,formats,2,load,layout);};
    const auto module=[&]{return hostShaderModule(&dev,p.code,p.bytes,"test");};
    const auto graphics=[&]{return hostSet(&dev,frame,inputs,false);};
    const auto compute=[&]{return hostComputeSet(&dev,frame,inputs,9);};
    fail(single,"colour");fail(stencil,"stencil");fail(multi,"multi");
    fail(module,"module");fail(graphics,"descriptor");fail(compute,"compute descriptor");
    const bool untouched=dev.passes.empty()&&dev.modules==1&&!dev.sets&&!dev.writes;
    const auto pass=single();
    assert(pass&&stencil()&&multi()&&module());
    const auto pipeline=[&]{return hostPipeline(&dev,p,pass,color);};
    fail(pipeline,"pipeline");
    if(!ok||!untouched||dev.pipelines){
        std::fprintf(stderr,"Untracked passes=%zu pipelines=%u sets=%u writes=%u\n",
                     dev.passes.size()-3,dev.pipelines,dev.sets,dev.writes);
        return false;
    }
    assert(pipeline()&&graphics()&&compute());
    // Growth may fail without losing the entries used by earlier draws.
    failCache=true;
    assert(!hostRenderPass(&dev,color,VK_ATTACHMENT_LOAD_OP_CLEAR,layout,layout));
    inputs[0].view=8;
    assert(!graphics()&&!compute());
    inputs[0].view=0;
    assert(single()==pass&&stencil()&&multi()&&module()&&pipeline()&&graphics()&&compute());
    failCache=false;
    return dev.passes.size()==3&&dev.modules==2&&dev.pipelines==1&&dev.sets==2&&dev.writes==2;
}

void privateLayoutRecovery(){
    Device dev;
    dev.expectedMask=VK_COLOR_COMPONENT_R_BIT;
    constexpr auto format=VK_FORMAT_R32_SFLOAT;
    constexpr auto layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr uint32_t shader=3;
    HostPass p;
    p.code=&shader;p.bytes=sizeof shader;p.blend.colorWriteMask=1;p.extraLayout=123;
    VkResult failure=VK_SUCCESS;
    const auto request=[&]{return hostRenderPass(&dev,format,VK_ATTACHMENT_LOAD_OP_LOAD,layout,layout,&failure);};
    failCache=true;
    assert(!request()&&failure==VK_ERROR_OUT_OF_HOST_MEMORY);
    failCache=false;
    dev.failure=Device::RenderPass;
    failure=VK_SUCCESS;
    assert(!request()&&failure==VK_ERROR_OUT_OF_HOST_MEMORY);
    dev.failure=Device::None;
    const auto pass=request();
    assert(pass&&dev.host.passes.size()==1);
    const auto pipeline=[&]{return hostPipeline(&dev,p,pass,format,&failure);};
    dev.failure=Device::Pipeline;
    assert(!pipeline()&&failure==VK_ERROR_OUT_OF_DEVICE_MEMORY);
    dev.failure=Device::Unsupported;
    assert(!pipeline()&&failure==VK_ERROR_FEATURE_NOT_PRESENT);
    assert(dev.host.pipelines.empty());
    // The failed caller released its layout. The driver can recycle its
    // handle for the next layout, whose pipeline must still be creatable.
    dev.failure=Device::None;
    const auto result=pipeline();
    assert(result&&result==pipeline()&&dev.pipelines==1);
}

void shorelineRecovery(){
    Device dev;
    constexpr auto format=VK_FORMAT_D32_SFLOAT;
    dev.failure=Device::RenderPass;
    assert(!opaqueDepthRestorePass(&dev,format));
    assert(!opaqueDepthRestorePipeline(&dev,format,VK_NULL_HANDLE));
    dev.failure=Device::Pipeline;
    const auto pass=opaqueDepthRestorePass(&dev,format);
    assert(pass&&pass!=UINT64_MAX&&!opaqueDepthRestorePipeline(&dev,format,pass));
    dev.failure=Device::None;
    const auto pipeline=opaqueDepthRestorePipeline(&dev,format,pass);
    assert(pipeline&&pipeline!=UINT64_MAX&&opaqueDepthRestorePass(&dev,format)==pass);
    assert(opaqueDepthRestorePipeline(&dev,format,pass)==pipeline&&dev.passes.size()==1&&dev.pipelines==1);

    // Preflight may fail in either stage of the dry-side draw. Retry the same key.
    HostFrame frame;
    frame.world.key.w=64;frame.world.key.h=32;frame.world.key.color=1;
    frame.world.colorFormat=VK_FORMAT_B8G8R8A8_UNORM;
    frame.world.colorLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    constexpr uint32_t shader=2;
    HostPass dry;
    dry.code=&shader;dry.bytes=sizeof shader;dry.blend.colorWriteMask=7;
    HostDrawState prepared;
    dev.failure=Device::RenderPass;
    assert(!hostPrepareDraw(&dev,frame,dry,prepared));
    dev.failure=Device::Pipeline;
    assert(!hostPrepareDraw(&dev,frame,dry,prepared)&&prepared.pass&&prepared.framebuffer);
    dev.failure=Device::None;
    assert(hostPrepareDraw(&dev,frame,dry,prepared)&&prepared.pipeline!=UINT64_MAX);
    assert(dev.passes.size()==2&&dev.pipelines==2&&dev.framebuffers==1);
}

bool resourceRecovery(){
    Device dev;
    HostWorld world;
    world.key.color=10;world.key.depth=11;world.key.depthImage=12;world.key.w=64;world.key.h=32;
    world.colorFormat=VK_FORMAT_B8G8R8A8_UNORM;world.depthFormat=VK_FORMAT_D32_SFLOAT;
    auto owned=world;
    owned.key.owner=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    dev.failure=Device::View;
    assert(!hostFrame(&dev,world));
    dev.failure=Device::BindBuffer;
    assert(!hostFrame(&dev,owned));
    dev.failure=Device::None;
    const bool released=dev.live.empty();
    for(unsigned i=0;i<8;++i)assert(!hostFrame(&dev,world)&&!hostFrame(&dev,owned));
    assert(dev.views==2&&dev.buffers==1);

    // Same name, two formats. A failed HDR target must neither replace nor invalidate the live SDR target.
    HostFrame frame;
    constexpr VkFormat sdr=VK_FORMAT_B8G8R8A8_UNORM,hdr=VK_FORMAT_R16G16B16A16_SFLOAT;
    const auto request=[&](VkFormat format){return hostTarget(&dev,frame,"scene",64,32,format);};
    const auto* stable=request(sdr);
    assert(stable);
    const auto view=stable->view;
    const auto live=dev.live;
    dev.failure=Device::View;
    assert(!request(hdr));
    dev.failure=Device::None;
    for(unsigned i=0;i<8;++i)assert(!request(hdr));
    assert(dev.images==2&&dev.live==live&&!hostExistingTarget(frame,"scene",64,32,hdr));

    ++epoch;
    const auto* plain=hostFrame(&dev,world);
    const auto* snapshot=hostFrame(&dev,owned);
    const auto* target=request(hdr);
    // Resizing creates another entry. In-flight draws still own the original view.
    assert(!hostExistingTarget(frame,"scene",32,16,sdr));
    const auto* resized=hostTarget(&dev,frame,"scene",32,16,sdr);
    assert(resized&&resized!=stable&&resized->view&&resized->view!=view&&resized->w==32&&resized->h==16);
    assert(hostExistingTarget(frame,"scene",32,16,sdr)==resized);
    assert(request(sdr)==stable&&stable->view==view&&dev.live.count(view));
    std::fprintf(stderr,"Host retry depth %d regs %d colour %d partials released %d\n",
                 plain!=nullptr,snapshot!=nullptr,target!=nullptr,int(released));
    if(!plain||!snapshot||!target||!released)return false;
    assert(plain->depth&&!plain->regs&&snapshot->depth&&snapshot->regs&&snapshot->regsMemory);
    assert(target->view&&target->view!=view&&hostExistingTarget(frame,"scene",64,32,hdr)==target);
    const auto handles=dev.live;
    ++epoch;
    assert(hostFrame(&dev,world)==plain&&hostFrame(&dev,owned)==snapshot&&dev.host.frames.size()==2);
    assert(request(hdr)==target&&request(sdr)==stable&&frame.targets.size()==3);
    assert(hostTarget(&dev,frame,"scene",32,16,sdr)==resized);
    return dev.live==handles&&dev.buffers==2&&dev.images==4&&dev.views==8;
}

void failedOutputs(){
    HostWorld world;
    world.key.depthImage=12;world.depthFormat=VK_FORMAT_D24_UNORM_S8_UINT;
    world.key.owner=reinterpret_cast<VkCommandBuffer>(uintptr_t(1));
    for(auto step:{Device::View,Device::Buffer,Device::Memory,Device::BindBuffer}){
        Device dev;dev.failure=step;
        epoch=UINT64_MAX;
        assert(!hostFrame(&dev,world)&&dev.live.empty());
        const auto& pending=dev.host.frames.at(world.key);
        assert(!pending.depth&&!pending.depthStencil&&!pending.regs&&!pending.regsMemory);
        dev.failure=Device::Stencil;
        assert(!hostFrame(&dev,world)); // Same observation, despite the changed failure point.
        ++epoch;
        const auto* ready=hostFrame(&dev,world);
        assert(ready&&ready->depth&&ready->regs&&ready->regsMemory&&!ready->depthStencil&&dev.live.size()==3);
    }
    for(auto step:{Device::Image,Device::Memory,Device::BindImage,Device::View}){
        Device dev;dev.failure=step;
        HostFrame frame;
        const auto request=[&]{return hostTarget(&dev,frame,"scene",64,32,VK_FORMAT_R8G8B8A8_UNORM);};
        epoch=UINT32_MAX;
        assert(!request()&&dev.live.empty());
        const auto& pending=frame.targets.front().second;
        assert(!pending.image&&!pending.memory&&!pending.view);
        dev.failure=Device::None;
        assert(!request()&&dev.images==1);
        ++epoch;
        assert(request()==&pending&&pending.view&&dev.live.size()==3&&dev.images==2);
    }
}

int main(){
    weatherRecovery();
    if(!cacheRecovery())return 1;
    privateLayoutRecovery();
    shorelineRecovery();
    Device dev;
    HostFrame frame;
    auto& w=frame.world;
    w.key.w=64;w.key.h=32;w.key.color=10;
    w.colorFormat=VK_FORMAT_B8G8R8A8_UNORM;
    w.colorLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const HostTarget scene{0,0,10,64,32,w.colorFormat};
    const HostTarget diffuse{0,0,11,64,32,VK_FORMAT_R8G8B8A8_UNORM};
    const HostTarget caustics{0,0,12,64,32,VK_FORMAT_R16G16B16A16_SFLOAT};
    constexpr uint32_t shader=1,unused=VK_ATTACHMENT_UNUSED;
    HostPass p;
    p.code=&shader;p.bytes=sizeof shader;p.blend.colorWriteMask=7;

    auto draw=[&](std::initializer_list<uint32_t> slots,std::initializer_list<VkImageView> views){
        HostDrawState result;
        assert(hostPrepareDraw(&dev,frame,p,result));
        const auto& pass=dev.passes.at(result.pass-1);
        assert(pass.slots==std::vector<uint32_t>(slots));
        assert(frame.framebuffers.at(result.framebuffer-1).views==std::vector<VkImageView>(views));
        const auto& first=pass.images.front();
        if(*views.begin()==w.key.color){
            assert(first.format==w.colorFormat&&first.loadOp==VK_ATTACHMENT_LOAD_OP_LOAD);
            assert(first.initialLayout==w.colorLayout&&first.finalLayout==w.colorLayout);
        }
        for(unsigned i=1;i<pass.images.size();++i){
            const auto& image=pass.images[i];
            assert(image.format==(views.begin()[i]==11?diffuse.format:caustics.format));
            assert(image.loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR&&image.finalLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        return result;
    };

    // Keep shader identity fixed to prove output count and location mapping are cache keys.
    const auto glints=draw({0},{10});
    p.colorOutputs=3;
    const auto world=draw({0,unused,unused},{10});
    assert(glints.pass!=world.pass&&glints.pipeline!=world.pipeline);
    p.target=&scene;p.clearTarget=true;p.more[0]=&diffuse;
    const auto pair=draw({0,1,unused},{10,11});
    p.more[0]=nullptr;p.more[1]=&caustics;
    const auto sparse=draw({0,unused,1},{10,12});
    p.more[0]=&diffuse;
    const auto full=draw({0,1,2},{10,11,12});
    assert(pair.pipeline!=sparse.pipeline&&sparse.pipeline!=full.pipeline&&pair.pipeline!=full.pipeline);
    p.more[0]=nullptr;
    const auto again=draw({0,unused,1},{10,12});
    assert(again.pass==sparse.pass&&again.framebuffer==sparse.framebuffer&&again.pipeline==sparse.pipeline);
    assert(dev.pipelines==5&&dev.framebuffers==5&&dev.passes.size()==5);

    // Surface depth can omit the receiver attachment while still writing location 1.
    p.colorOutputs=2;p.target=&caustics;p.more[1]=nullptr;p.clearTarget=false;
    const auto depth=draw({0,unused},{12});
    assert(dev.passes.at(depth.pass-1).images[0].loadOp==VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    HostDrawState invalid;
    p.stencil.on=true;
    assert(!hostPrepareDraw(&dev,frame,p,invalid));
    p.stencil.on=false;p.colorOutputs=4;
    assert(!hostPrepareDraw(&dev,frame,p,invalid)&&dev.passes.size()==6);

    // On a device without independent blending, unbound slots may differ in the
    // request. Bound slots must use the same blend state as the scene.
    Device limited;
    limited.independentBlend=false;
    HostFrame other;
    other.world=w;
    HostDrawState state;
    p.colorOutputs=3;p.target=nullptr;
    assert(hostPrepareDraw(&limited,other,p,state));
    p.target=&scene;p.more[1]=&caustics;
    assert(!hostPrepareDraw(&limited,other,p,state)&&limited.pipelines==1);
    p.moreBlend[1]=p.blend;
    assert(hostPrepareDraw(&limited,other,p,state)&&limited.pipelines==2);
    if(!resourceRecovery())return 1;
    failedOutputs();
}
