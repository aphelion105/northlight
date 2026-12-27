// The stock client rejects the installed mask because its last 1x1 mip is absent.
// Validate the local file and upload the ten authored mips as a complete view.
uint32_t deviceMemoryType(Device* dev,uint32_t bits,VkMemoryPropertyFlags flags);

void auroraFreeMask(Device* dev){
    auto& mask=dev->aurora.mask;
    const auto vk=dev->handle;
    if(mask.uploaded)dev->DestroyEvent(vk,mask.uploaded,nullptr);
    if(mask.visible)dev->DestroySemaphore(vk,mask.visible,nullptr);
    if(mask.pool)dev->DestroyDescriptorPool(vk,mask.pool,nullptr);
    if(mask.layout)dev->DestroyDescriptorSetLayout(vk,mask.layout,nullptr);
    if(mask.sampler)dev->DestroySampler(vk,mask.sampler,nullptr);
    if(mask.view)dev->DestroyImageView(vk,mask.view,nullptr);
    if(mask.image)dev->DestroyImage(vk,mask.image,nullptr);
    if(mask.memory)dev->FreeMemory(vk,mask.memory,nullptr);
    if(mask.staging)dev->DestroyBuffer(vk,mask.staging,nullptr);
    if(mask.stagingMemory)dev->FreeMemory(vk,mask.stagingMemory,nullptr);
    mask={};
}

bool auroraAllocateMask(Device* dev,nlvk::aurora::Mask& mask,const std::vector<char>& file){
    const auto vk=dev->handle;
    constexpr VkDeviceSize first=1172;
    const auto field=[&](size_t offset){
        uint32_t value=0;std::memcpy(&value,file.data()+offset,sizeof value);return value;
    };
    size_t end=first;
    for(unsigned level=0;level<mask.mips.size();++level){
        const uint32_t w=1024u>>level,h=512u>>level;
        const size_t bytes=((w+3)/4)*((h+3)/4)*16;
        if(field(20+level*4)!=end||field(84+level*4)!=bytes||end+bytes>file.size())return false;
        auto& copy=mask.mips[level];
        copy.bufferOffset=end-first;
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,0,1};
        copy.imageExtent={w,h,1};
        end+=bytes;
    }
    if(end!=file.size()||fnv(file.data()+field(20+5*4),512)!=nlvk::aurora::textures[4])return false;

    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType=VK_IMAGE_TYPE_2D;image.format=VK_FORMAT_BC3_UNORM_BLOCK;image.extent={1024,512,1};
    image.mipLevels=uint32_t(mask.mips.size());image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;
    image.tiling=VK_IMAGE_TILING_OPTIMAL;image.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    if(dev->CreateImage(vk,&image,nullptr,&mask.image)!=VK_SUCCESS)return false;
    VkMemoryRequirements requirements{};
    dev->GetImageMemoryRequirements(vk,mask.image,&requirements);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize=requirements.size;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&mask.memory)!=VK_SUCCESS||
       dev->BindImageMemory(vk,mask.image,mask.memory,0)!=VK_SUCCESS)return false;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image=mask.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=image.format;
    view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,image.mipLevels,0,1};
    if(dev->CreateImageView(vk,&view,nullptr,&mask.view)!=VK_SUCCESS)return false;
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.minFilter=sampler.magFilter=VK_FILTER_LINEAR;sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.maxLod=float(image.mipLevels-1);
    if(dev->CreateSampler(vk,&sampler,nullptr,&mask.sampler)!=VK_SUCCESS)return false;

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;buffer.size=end-first;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&mask.staging)!=VK_SUCCESS)return false;
    dev->GetBufferMemoryRequirements(vk,mask.staging,&requirements);
    memory.allocationSize=requirements.size;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,
                                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&mask.stagingMemory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,mask.staging,mask.stagingMemory,0)!=VK_SUCCESS)return false;
    void* data=nullptr;
    if(dev->MapMemory(vk,mask.stagingMemory,0,buffer.size,0,&data)!=VK_SUCCESS)return false;
    std::memcpy(data,file.data()+first,size_t(buffer.size));
    dev->UnmapMemory(vk,mask.stagingMemory);

    const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount=1;layout.pBindings=&binding;
    if(dev->CreateDescriptorSetLayout(vk,&layout,nullptr,&mask.layout)!=VK_SUCCESS)return false;
    const VkDescriptorPoolSize slots{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&slots;
    if(dev->CreateDescriptorPool(vk,&pool,nullptr,&mask.pool)!=VK_SUCCESS)return false;
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=mask.pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&mask.layout;
    if(dev->AllocateDescriptorSets(vk,&alloc,&mask.descriptor)!=VK_SUCCESS)return false;
    const VkDescriptorImageInfo sampled{mask.sampler,mask.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=mask.descriptor;write.descriptorCount=1;write.descriptorType=binding.descriptorType;write.pImageInfo=&sampled;
    dev->UpdateDescriptorSets(vk,1,&write,0,nullptr);
    const VkSemaphoreTypeCreateInfo timeline{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,nullptr,VK_SEMAPHORE_TYPE_TIMELINE,0};
    const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&timeline};
    const VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    return dev->CreateSemaphore(vk,&semaphore,nullptr,&mask.visible)==VK_SUCCESS&&
           dev->CreateEvent(vk,&event,nullptr,&mask.uploaded)==VK_SUCCESS;
}

bool auroraMask(Device* dev){
    if(!dev->aurora.maskSupported)return false;
    auto& mask=dev->aurora.mask;
    if(!mask.tried){
        constexpr uint64_t fileHash=0xe19d105098e741c2ull;
        std::vector<char> file;
        if(readFile(layerDir+L"\\aurora-mask.blp",file)){
            if(file.size()!=700244||fnv(file.data(),file.size())!=fileHash||!auroraAllocateMask(dev,mask,file)){
                logf("AURORA local authored mask could not be validated or uploaded");
                auroraFreeMask(dev);
            }else logf("AURORA local authored mask file=%016llx mip=%016llx levels=%zu",
                      static_cast<unsigned long long>(fileHash),static_cast<unsigned long long>(nlvk::aurora::textures[4]),mask.mips.size());
        }
        mask.tried=true;
    }
    return mask.uploaded!=VK_NULL_HANDLE;
}

void auroraUploadMask(Device* dev,VkCommandBuffer cb){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    std::lock_guard<std::mutex> guard(dev->aurora.pipelineLock);
    auto& mask=dev->aurora.mask;
    if(!mask.uploaded||dev->aurora.maskResident.load(std::memory_order_relaxed))return;
    if(mask.signaled&&dev->GetEventStatus(dev->handle,mask.uploaded)==VK_EVENT_SET){
        dev->aurora.maskResident.store(true,std::memory_order_release);
        return;
    }
    if(mask.owner||mask.submitted)return;
    mask.owner=cb;
    constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT,fragment=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=mask.image;
    barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,uint32_t(mask.mips.size()),0,1};
    dev->CmdPipelineBarrier(cb,fragment|transfer,transfer,0,0,nullptr,0,nullptr,1,&barrier);
    dev->CmdCopyBufferToImage(cb,mask.staging,mask.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              uint32_t(mask.mips.size()),mask.mips.data());
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dev->CmdPipelineBarrier(cb,transfer,fragment,0,0,nullptr,0,nullptr,1,&barrier);
    dev->CmdSetEvent(cb,mask.uploaded,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
}

void auroraMaskCommands(Device* dev,VkCommandPool pool,uint32_t count,const VkCommandBuffer* list,bool keep){
    if(!dev->aurora.maskSupported)return;
    std::lock_guard<std::mutex> guard(dev->aurora.pipelineLock);
    auto& owners=dev->aurora.commandPools;
    auto& mask=dev->aurora.mask;
    if(!mask.submitted&&mask.owner){
        if(list){
            for(uint32_t i=0;i<count;++i)if(list[i]==mask.owner)mask.owner=VK_NULL_HANDLE;
        }else if(const auto found=owners.find(mask.owner);found!=owners.end()&&found->second==pool)mask.owner=VK_NULL_HANDLE;
    }
    if(keep)return;
    if(list)for(uint32_t i=0;i<count;++i)owners.erase(list[i]);
    else for(auto i=owners.begin();i!=owners.end();)
        if(i->second==pool)i=owners.erase(i);
        else ++i;
}

template<class HasCommand,class Submit>
VkResult auroraMaskSubmit(Device* dev,VkQueue queue,const HasCommand& hasCommand,const Submit& submit){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    auto& mask=dev->aurora.mask;
    bool uploads=false;
    if(dev->aurora.maskSupported){
        std::lock_guard<std::mutex> guard(dev->aurora.pipelineLock);
        uploads=mask.owner&&!mask.submitted&&hasCommand(mask.owner);
        if(mask.signaled&&std::find(mask.queues.begin(),mask.queues.end(),queue)==mask.queues.end()){
            constexpr uint64_t value=1;
            constexpr VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
            values.waitSemaphoreValueCount=1;values.pWaitSemaphoreValues=&value;
            VkSubmitInfo wait{VK_STRUCTURE_TYPE_SUBMIT_INFO,&values};
            wait.waitSemaphoreCount=1;wait.pWaitSemaphores=&mask.visible;wait.pWaitDstStageMask=&stage;
            const auto result=dev->QueueSubmit(queue,1,&wait,VK_NULL_HANDLE);
            if(result!=VK_SUCCESS)return result;
            mask.queues.push_back(queue);
        }
    }
    const auto result=submit();
    if(uploads){
        std::lock_guard<std::mutex> guard(dev->aurora.pipelineLock);
        mask.owner=VK_NULL_HANDLE;
        if(result==VK_SUCCESS){
            mask.submitted=true;
            constexpr uint64_t value=1;
            VkTimelineSemaphoreSubmitInfo values{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
            values.signalSemaphoreValueCount=1;values.pSignalSemaphoreValues=&value;
            VkSubmitInfo signal{VK_STRUCTURE_TYPE_SUBMIT_INFO,&values};
            signal.signalSemaphoreCount=1;signal.pSignalSemaphores=&mask.visible;
            mask.signaled=dev->QueueSubmit(queue,1,&signal,VK_NULL_HANDLE)==VK_SUCCESS;
            if(mask.signaled)mask.queues.push_back(queue);
        }
    }
    return result;
}
