// The local client supplies both shaders and compressed art. Two draw
// records share an indirect call. Only one samples the proven emitter.
struct HdrSkyArt {
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory memory{};
    int upload(VkDevice device,VkQueue queue,VkCommandPool pool,StockMaterialData& material,
               const char* path,uint32_t slot,uint32_t w,uint32_t h){
        const VkDeviceSize bytes=w*h; // BC3, block-aligned extents
        VkBuffer buffer{};
        VkDeviceMemory staging{};
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=bytes;bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        VKCHECK(vkCreateBuffer(device,&bi,nullptr,&buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device,buffer,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no sky transfer memory");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&staging));
        VKCHECK(vkBindBufferMemory(device,buffer,staging,0));
        void* mapped;
        VKCHECK(vkMapMemory(device,staging,0,VK_WHOLE_SIZE,0,&mapped));
        FILE* file=std::fopen(path,"rb");
        if(!file)FAIL("missing HDR sky art");
        const auto count=std::fread(mapped,1,size_t(bytes),file);
        std::fclose(file);
        if(count!=bytes)FAIL("incomplete BC3 HDR sky art");
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType=VK_IMAGE_TYPE_2D;ii.format=VK_FORMAT_BC3_UNORM_BLOCK;ii.extent={w,h,1};
        ii.mipLevels=1;ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;
        ii.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VKCHECK(vkCreateImage(device,&ii,nullptr,&image));
        vkGetImageMemoryRequirements(device,image,&req);
        alloc.allocationSize=req.size;alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no HDR sky memory");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&memory));
        VKCHECK(vkBindImageMemory(device,image,memory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VKCHECK(vkCreateImageView(device,&vi,nullptr,&view));
        VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool=pool;ci.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ci.commandBufferCount=1;
        VkCommandBuffer cb;VKCHECK(vkAllocateCommandBuffers(device,&ci,&cb));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VKCHECK(vkBeginCommandBuffer(cb,&begin));
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=image;barrier.subresourceRange=vi.subresourceRange;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent=ii.extent;
        vkCmdCopyBufferToImage(cb,buffer,image,barrier.newLayout,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VKCHECK(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cb;
        VKCHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));VKCHECK(vkQueueWaitIdle(queue));
        vkUnmapMemory(device,staging);vkDestroyBuffer(device,buffer,nullptr);vkFreeMemory(device,staging,nullptr);
        const VkDescriptorImageInfo sampled{material.sampler,view,barrier.newLayout};
        const bool bound=std::getenv("NORTHLIGHT_TEST_SKY_BOUND")!=nullptr;
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,material.sets[bound?0:2],
                                         bound?slot-1u:0u,bound?0u:slot,1,
                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&sampled,nullptr,nullptr};
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        return 0;
    }
    void destroy(VkDevice device){
        if(!image)return;
        vkDestroyImageView(device,view,nullptr);vkDestroyImage(device,image,nullptr);vkFreeMemory(device,memory,nullptr);
    }
};
