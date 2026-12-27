#include "tideglass_magma_cells.h"
#include "tideglass_magma_slope.h"
#include "tideglass_magma_noise.h"
#include "tideglass_magma_foam.h"
#include "tideglass_magma_flow.h"

struct MagmaPatterns {
    struct Pattern {
        HostTarget base;
        VkImageView mipView=VK_NULL_HANDLE;
        uint32_t levels=1;

        VkImageView sampled()const{return mipView?mipView:base.view;}
    };
    enum { Plates, Cells, Noise, Foam, Flow, Table, Random, Count };
    Device* device;
    Pattern images[Count];
    VkSampler point=VK_NULL_HANDLE,linear=VK_NULL_HANDLE;
    VkBuffer staging=VK_NULL_HANDLE;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    VkEvent done=VK_NULL_HANDLE;
    std::weak_ptr<MagmaBakeRecording> pending;
    VkCommandBuffer bakeOwner=VK_NULL_HANDLE;
    VkQueue producer=VK_NULL_HANDLE;
    VkSemaphore ready=VK_NULL_HANDLE;
    std::vector<VkQueue> synchronizedQueues;
    bool resident=false;
    bool bakeRecorded=false,publicationFailed=false;

    explicit MagmaPatterns(Device* device):device(device){}
    ~MagmaPatterns(){
        const auto vk=device->handle;
        for(auto& image:images){
            if(image.mipView)device->DestroyImageView(vk,image.mipView,nullptr);
            hostFreeImage(device,image.base);
        }
        if(point)device->DestroySampler(vk,point,nullptr);
        if(linear)device->DestroySampler(vk,linear,nullptr);
        if(staging)device->DestroyBuffer(vk,staging,nullptr);
        if(memory)device->FreeMemory(vk,memory,nullptr);
        if(done)device->DestroyEvent(vk,done,nullptr);
        if(ready)device->DestroySemaphore(vk,ready,nullptr);
    }
};

VkImageView magmaMipView(Device* dev,const HostTarget& target,uint32_t levels){
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image=target.image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=target.format;
    info.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,levels,0,1};
    VkImageView view=VK_NULL_HANDLE;
    return dev->CreateImageView(dev->handle,&info,nullptr,&view)==VK_SUCCESS?view:VK_NULL_HANDLE;
}

// Matches Native Tideglass's BGRA table packing, mulberry32 and fixed seeds.
void fillMagmaRandom(unsigned char* pixels,uint32_t size,uint32_t seed){
    const auto next=[&](){
        seed+=0x6d2b79f5u;
        uint32_t t=(seed^(seed>>15))*(1u|seed);
        t=(t+((t^(t>>7))*(61u|t)))^t;
        return static_cast<unsigned char>((t^(t>>14))>>24);
    };
    for(size_t i=0;i<size_t(size)*size*4;i+=4){
        pixels[i+2]=next();pixels[i+1]=next();pixels[i]=next();pixels[i+3]=next();
    }
}

bool allocateMagmaPatterns(Device* dev,MagmaPatterns& assets){
    const auto vk=dev->handle;
    constexpr VkImageUsageFlags bake=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr VkImageUsageFlags upload=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    constexpr VkImageUsageFlags mip=bake|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    const auto make=[&](unsigned idx,uint32_t size,VkFormat format,VkImageUsageFlags usage,uint32_t levels=1){
        auto& pattern=assets.images[idx];pattern.levels=levels;
        if(!hostImage(dev,size,size,format,pattern.base,usage,1,VK_IMAGE_ASPECT_COLOR_BIT,levels))return false;
        if(levels==1)return true;
        pattern.mipView=magmaMipView(dev,pattern.base,levels);
        return pattern.mipView!=VK_NULL_HANDLE;
    };
    constexpr auto packed=VK_FORMAT_B8G8R8A8_UNORM;
    if(!make(MagmaPatterns::Plates,1024,packed,bake)||!make(MagmaPatterns::Cells,1024,packed,mip,11)||
       !make(MagmaPatterns::Noise,512,packed,mip,10)||!make(MagmaPatterns::Foam,1024,packed,mip,11)||
       !make(MagmaPatterns::Flow,512,VK_FORMAT_R16G16B16A16_SFLOAT,bake)||
       !make(MagmaPatterns::Table,256,packed,upload)||!make(MagmaPatterns::Random,64,packed,upload))return false;

    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.minFilter=sampler.magFilter=VK_FILTER_NEAREST;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if(dev->CreateSampler(vk,&sampler,nullptr,&assets.point)!=VK_SUCCESS)return false;
    sampler.minFilter=sampler.magFilter=VK_FILTER_LINEAR;sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.maxLod=10.f;
    if(dev->CreateSampler(vk,&sampler,nullptr,&assets.linear)!=VK_SUCCESS)return false;
    VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    if(dev->CreateEvent(vk,&event,nullptr,&assets.done)!=VK_SUCCESS)return false;
    if(dev->host.magmaGraphicsQueues>1){
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&type};
        if(dev->CreateSemaphore(vk,&semaphore,nullptr,&assets.ready)!=VK_SUCCESS)return false;
        assets.synchronizedQueues.reserve(dev->host.magmaGraphicsQueues-1);
    }

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;buffer.size=(256*256+64*64)*4;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&assets.staging)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};dev->GetBufferMemoryRequirements(vk,assets.staging,&req);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    constexpr auto visible=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    memory.allocationSize=req.size;memory.memoryTypeIndex=deviceMemoryType(dev,req.memoryTypeBits,visible);
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&assets.memory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,assets.staging,assets.memory,0)!=VK_SUCCESS)return false;
    void* data=nullptr;
    if(dev->MapMemory(vk,assets.memory,0,buffer.size,0,&data)!=VK_SUCCESS)return false;
    auto* bytes=static_cast<unsigned char*>(data);
    fillMagmaRandom(bytes,256,67603);
    fillMagmaRandom(bytes+256*256*4,64,1337);
    dev->UnmapMemory(vk,assets.memory);
    return true;
}

void magmaImageBarrier(Device* dev,VkCommandBuffer cb,VkImage image,uint32_t level,VkImageLayout oldLayout,
                       VkImageLayout layout,VkPipelineStageFlags src,VkPipelineStageFlags dst,VkAccessFlags access,VkAccessFlags next){
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image=image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,level,1,0,1};
    barrier.oldLayout=oldLayout;barrier.newLayout=layout;barrier.srcAccessMask=access;barrier.dstAccessMask=next;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    dev->CmdPipelineBarrier(cb,src,dst,0,0,nullptr,0,nullptr,1,&barrier);
}

void uploadMagmaTable(Device* dev,VkCommandBuffer cb,VkBuffer data,VkDeviceSize offset,const HostTarget& target){
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT,fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    magmaImageBarrier(dev,cb,target.image,0,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      transfer|fragment,transfer,0,VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy{};
    copy.bufferOffset=offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={target.w,target.h,1};
    dev->CmdCopyBufferToImage(cb,data,target.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
    magmaImageBarrier(dev,cb,target.image,0,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      transfer,fragment,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
}

void generateMagmaMips(Device* dev,VkCommandBuffer cb,const HostTarget& base,uint32_t levels){
    if(levels<=1)return;
    const auto image=base.image;
    constexpr auto fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto readOnly=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr auto source=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,target=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    auto earlier=readOnly;
    int32_t w=int32_t(base.w),h=int32_t(base.h);
    for(uint32_t level=1;level<levels;++level){
        magmaImageBarrier(dev,cb,image,level-1,earlier,source,fragment|transfer|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                          transfer,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        magmaImageBarrier(dev,cb,image,level,VK_IMAGE_LAYOUT_UNDEFINED,target,fragment|transfer,transfer,0,VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageBlit blit{};
        blit.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level-1,0,1};blit.srcOffsets[1]={w,h,1};
        w=std::max(1,w/2);h=std::max(1,h/2);
        blit.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,1};blit.dstOffsets[1]={w,h,1};
        dev->CmdBlitImage(cb,image,source,image,target,1,&blit,VK_FILTER_LINEAR);
        magmaImageBarrier(dev,cb,image,level-1,source,readOnly,transfer,fragment,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_SHADER_READ_BIT);
        earlier=target;
    }
    magmaImageBarrier(dev,cb,image,levels-1,target,readOnly,transfer,fragment,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
}

bool bakeMagmaPatterns(Device* dev,VkCommandBuffer cb,HostFrame& frame,const MagmaPatterns& assets){
    using M=MagmaPatterns;
    uploadMagmaTable(dev,cb,assets.staging,0,assets.images[M::Table].base);
    uploadMagmaTable(dev,cb,assets.staging,256*256*4,assets.images[M::Random].base);
    const struct {const char* name;const uint32_t* code;size_t bytes;unsigned output;} bakes[]{
        {"Tideglass magma cells",tideglass_magma_cells_spv,sizeof tideglass_magma_cells_spv,M::Plates},
        {"Tideglass magma slope",tideglass_magma_slope_spv,sizeof tideglass_magma_slope_spv,M::Cells},
        {"Tideglass magma noise",tideglass_magma_noise_spv,sizeof tideglass_magma_noise_spv,M::Noise},
        {"Tideglass magma foam",tideglass_magma_foam_spv,sizeof tideglass_magma_foam_spv,M::Foam},
        {"Tideglass magma flow",tideglass_magma_flow_spv,sizeof tideglass_magma_flow_spv,M::Flow},
    };
    for(const auto& bake:bakes){
        const auto& pattern=assets.images[bake.output];
        const float rows[][4]={{1.f/pattern.base.w,0,0,0}};
        HostPass pass;
        pass.name=bake.name;pass.code=bake.code;pass.bytes=bake.bytes;pass.target=&pattern.base;
        pass.rows=rows;pass.rowCount=1;
        if(bake.output==M::Cells)pass.textures[0]={assets.images[M::Plates].sampled(),true,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,assets.linear};
        pass.textures[1]={assets.images[M::Table].sampled(),false,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,assets.point};
        if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
        generateMagmaMips(dev,cb,pattern.base,pattern.levels);
    }
    dev->CmdSetEvent(cb,assets.done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    logf("TIDEGLASS magma patterns baked cells=1024 slope=1024 noise=512 foam=1024 flow=512");
    return true;
}

const MagmaPatterns* magmaPatterns(Device* dev,VkCommandBuffer cb,HostFrame& frame){
    auto& host=dev->host;
    bool oneTime=false;
    {
        std::lock_guard<std::mutex> guard(replayLock);
        const auto record=dev->replayLists.find(cb);
        oneTime=record!=dev->replayLists.end()&&record->second->oneTime;
    }
    const MagmaPatterns* assets;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!host.magmaPatternsSupported)return nullptr;
        if(!host.magmaPatterns){
            if(!oneTime)return nullptr;
            auto candidate=std::make_shared<MagmaPatterns>(dev);
            if(!allocateMagmaPatterns(dev,*candidate)){
                host.magmaPatternsSupported=false;
                logf("TIDEGLASS magma patterns unavailable: allocation failed");
                return nullptr;
            }
            host.magmaPatterns=std::move(candidate);
            if(host.magmaPatterns->ready)host.magmaQueueSyncUsed.store(true,std::memory_order_release);
            logf("TIDEGLASS magma pattern textures allocated");
        }
        auto& state=*host.magmaPatterns;
        if(state.publicationFailed)return nullptr;
        if(state.resident)return &state;
        if((!state.ready||state.producer)&&dev->GetEventStatus(dev->handle,state.done)==VK_EVENT_SET){
            state.resident=true;
            host.magmaBakeTracked.store(false,std::memory_order_relaxed);
            logf("TIDEGLASS magma patterns resident: reuse device textures");
            return &state;
        }
        // A discarded primary releases its token on reset. An unexecuted bake must not become resident.
        if(!oneTime||!state.pending.expired())return nullptr;
        frame.magmaBake=std::make_shared<MagmaBakeRecording>();
        state.pending=frame.magmaBake;state.bakeOwner=cb;state.bakeRecorded=false;assets=&state;
        host.magmaBakeTracked.store(true,std::memory_order_relaxed);
    }
    if(!bakeMagmaPatterns(dev,cb,frame,*assets))return nullptr;
    if(assets->ready){
        std::lock_guard<std::mutex> guard(hostLock);
        host.magmaPatterns->bakeRecorded=true;
    }
    return assets;
}

VkResult synchronizeMagmaPatterns(Device* dev,VkQueue queue,VkSemaphore semaphore,bool wait){
    const uint64_t value=1;
    const VkPipelineStageFlags stages=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO,&timeline};
    if(wait){
        timeline.waitSemaphoreValueCount=1;timeline.pWaitSemaphoreValues=&value;
        submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&semaphore;submit.pWaitDstStageMask=&stages;
    }else{
        timeline.signalSemaphoreValueCount=1;timeline.pSignalSemaphoreValues=&value;
        submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&semaphore;
    }
    return dev->QueueSubmit(queue,1,&submit,VK_NULL_HANDLE);
}

template<class HasCommand,class Submit> VkResult submitMagmaPatterns(Device* dev,VkQueue queue,const HasCommand& hasCommand,const Submit& submit){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    auto& host=dev->host;
    if(!host.magmaQueueSyncUsed.load(std::memory_order_acquire))return submit();
    VkSemaphore wait=VK_NULL_HANDLE,signal=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        auto& state=*host.magmaPatterns;
        if(!state.publicationFailed){
            if(!state.producer&&state.bakeRecorded&&!state.pending.expired()&&hasCommand(state.bakeOwner)){
                signal=state.ready;
            }else if(state.resident&&queue!=state.producer&&
                     std::find(state.synchronizedQueues.begin(),state.synchronizedQueues.end(),queue)==state.synchronizedQueues.end()){
                for(const auto& [key,frame]:host.frames)if(frame.usesMagmaPatterns&&hasCommand(key.owner)){
                    wait=state.ready;break;
                }
            }
        }
    }
    if(wait){
        // This queue's later fragment reads acquire the immutable textures before the app submit.
        const auto result=synchronizeMagmaPatterns(dev,queue,wait,true);
        if(result!=VK_SUCCESS)return result;
        std::lock_guard<std::mutex> guard(hostLock);
        host.magmaPatterns->synchronizedQueues.push_back(queue);
        logf("TIDEGLASS magma patterns synchronized consumer queue=%llx",hid(queue));
    }
    const auto result=submit();
    if(signal&&result==VK_SUCCESS){
        // Publish only after the actual rendering queue has accepted the bake and then its signal.
        const auto publication=synchronizeMagmaPatterns(dev,queue,signal,false);
        std::lock_guard<std::mutex> guard(hostLock);
        auto& state=*host.magmaPatterns;
        if(publication==VK_SUCCESS){
            state.producer=queue;
            logf("TIDEGLASS magma patterns published producer queue=%llx",hid(queue));
        }else{
            state.publicationFailed=true;
            logf("TIDEGLASS magma patterns unavailable: timeline publication failed (%d)",int(publication));
        }
    }
    return result;
}
