// Real atlas image and staging allocation. A driver may poison an output on failure.
#define VK_USE_64_BIT_PTR_DEFINES 0
#include <vulkan/vulkan_core.h>
#include "frame_pacing.h"
#include "probe_gi_state.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <set>

namespace {
using GI=nlvk::ProbeGi;
enum Fault {None,Image,ImageType,ImageMemory,ImageBind,View,Buffer,BufferType,BufferMemory,BufferBind,Mapping};
struct Device {
    VkDevice handle{};
    Fault fault=None;
    uint64_t serial=0;
    std::set<uint64_t> live,mapped;
    uint8_t bytes[2][64]{};
    unsigned invalid=0;
    VkResult create(Fault step,uint64_t* out){
        if(fault==step){*out=~uint64_t(0);return VK_ERROR_OUT_OF_DEVICE_MEMORY;}
        *out=++serial;live.insert(*out);
        return VK_SUCCESS;
    }
    VkResult CreateImage(VkDevice,const VkImageCreateInfo*,const VkAllocationCallbacks*,VkImage* out){return create(Image,out);}
    VkResult CreateImageView(VkDevice,const VkImageViewCreateInfo*,const VkAllocationCallbacks*,VkImageView* out){return create(View,out);}
    VkResult CreateBuffer(VkDevice,const VkBufferCreateInfo*,const VkAllocationCallbacks*,VkBuffer* out){return create(Buffer,out);}
    void GetImageMemoryRequirements(VkDevice,VkImage,VkMemoryRequirements* req){*req={64,1,1};}
    void GetBufferMemoryRequirements(VkDevice,VkBuffer,VkMemoryRequirements* req){*req={64,1,2};}
    VkResult AllocateMemory(VkDevice,const VkMemoryAllocateInfo* info,const VkAllocationCallbacks*,VkDeviceMemory* out){
        return create(info->memoryTypeIndex?BufferMemory:ImageMemory,out);
    }
    VkResult BindImageMemory(VkDevice,VkImage,VkDeviceMemory,VkDeviceSize){
        return fault==ImageBind?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;
    }
    VkResult BindBufferMemory(VkDevice,VkBuffer,VkDeviceMemory,VkDeviceSize){
        return fault==BufferBind?VK_ERROR_OUT_OF_DEVICE_MEMORY:VK_SUCCESS;
    }
    VkResult MapMemory(VkDevice,VkDeviceMemory memory,VkDeviceSize,VkDeviceSize size,VkMemoryMapFlags,void** out){
        if(fault==Mapping){*out=reinterpret_cast<void*>(uintptr_t(1));return VK_ERROR_MEMORY_MAP_FAILED;}
        assert(size==64&&mapped.size()<2&&live.count(memory));
        *out=bytes[mapped.size()];
        std::memset(*out,0xcc,size);
        mapped.insert(memory);
        return VK_SUCCESS;
    }
    void UnmapMemory(VkDevice,VkDeviceMemory memory){if(!mapped.erase(memory))++invalid;}
    void FreeMemory(VkDevice,VkDeviceMemory memory,const VkAllocationCallbacks*){
        if(mapped.count(memory)||!live.erase(memory))++invalid;
    }
    void DestroyImageView(VkDevice,VkImageView view,const VkAllocationCallbacks*){if(!live.erase(view))++invalid;}
    void DestroyImage(VkDevice,VkImage image,const VkAllocationCallbacks*){if(!live.erase(image))++invalid;}
    void DestroyBuffer(VkDevice,VkBuffer buffer,const VkAllocationCallbacks*){if(!live.erase(buffer))++invalid;}
    void DestroyEvent(VkDevice,VkEvent,const VkAllocationCallbacks*){assert(false);}
};
uint32_t deviceMemoryType(Device* dev,uint32_t bits,VkMemoryPropertyFlags=0){
    if(dev->fault==(bits==1?ImageType:BufferType))return ~0u;
    return bits==1?0:1;
}

#include "probe_image_alloc.inc"

bool attempt(Fault fault,bool detail){
    Device dev;
    GI::AtlasImages atlas;
    auto& sibling=atlas.channel[0];
    assert(probeGiImage(&dev,sibling,2,2,VK_FORMAT_R32G32B32A32_SFLOAT,16));
    sibling.mapped[0]=42;
    const auto live=dev.live,mapped=dev.mapped;
    assert(live.size()==5&&mapped.size()==1);
    auto& image=detail?atlas.detail:atlas.channel[1];
    const auto allocate=[&]{
        return detail?probeGiImage(&dev,image,4,2,VK_FORMAT_R16G16B16A16_SFLOAT,8):
                      probeGiImage(&dev,image,2,2,VK_FORMAT_R32G32B32A32_SFLOAT,16);
    };
    dev.fault=fault;
    assert(!allocate());
    // Optional detail failure leaves the other images in service, with no atlas teardown.
    const bool clean=dev.live==live&&dev.mapped==mapped&&!image.image&&!image.memory&&!image.view&&
        !image.staging&&!image.stagingMemory&&!image.mapped&&!image.bytes;
    if(clean){
        dev.fault=None;
        assert(allocate()&&image.bytes==64&&image.mapped);
        assert(std::all_of(image.mapped,image.mapped+image.bytes,[](uint8_t b){return b==0;}));
        assert(dev.live.size()==10&&dev.mapped.size()==2&&sibling.mapped[0]==42);
    }
    probeGiFreeImages(&dev,atlas);
    const bool ok=clean&&!dev.invalid&&dev.live.empty()&&dev.mapped.empty();
    if(!ok)std::fprintf(stderr,"Probe image failure %u detail=%d clean=%d invalid frees=%u live=%zu mapped=%zu\n",
                        unsigned(fault),int(detail),int(clean),dev.invalid,dev.live.size(),dev.mapped.size());
    return ok;
}
}

int main(){
    bool ok=true;
    for(auto fault:{Image,ImageType,ImageMemory,ImageBind,View,Buffer,BufferType,BufferMemory,BufferBind,Mapping})
        for(bool detail:{false,true})ok&=attempt(fault,detail);
    return ok?0:1;
}
