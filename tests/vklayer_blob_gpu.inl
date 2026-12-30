// The client's blob decal for the Vulkan layer's blob filter (src/vklayer/blob_shadow.inl): a 32x32 image holding the
// reference decal, written into element 1 of the stock material's bindless set 2 and uploaded from a mapped buffer
// before any draw is recorded (the layer judges an image when its upload is recorded). Draw 1 of the stock material
// fixture then samples it; draw 0 samples element 0 and stays the control.
// NORTHLIGHT_TEST_UPLOAD_READS: stages the pixels in the program's own pages (a driver mapping cannot be protected) and traps every CPU read of the staged pixels. At each one another thread creates an image view
// through the layer, which hangs if the reading hook holds the lock that object creation needs. The same pages then hold a batch of raindrops for a rain draw.
struct UploadReads {
    static constexpr DWORD Timeout=1500;
    static constexpr size_t Pages=65536;
    static inline UploadReads* active=nullptr;
    static inline thread_local bool rearm=false;
    VkDevice device{};
    VkImageViewCreateInfo view{};
    void* pages=nullptr;
    HANDLE ask=CreateEventW(nullptr,FALSE,FALSE,nullptr),done=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    std::atomic<bool> stop{false};
    std::atomic<unsigned> reads{0},blocked{0};
    std::atomic<size_t> last{0};
    std::thread worker;
    void* handler=nullptr;

    bool protect(DWORD mode)const{DWORD old;return VirtualProtect(pages,Pages,mode,&old)!=0;}
    static LONG CALLBACK trap(EXCEPTION_POINTERS* e){
        auto* self=active;
        const auto& record=*e->ExceptionRecord;
        if(!self)return EXCEPTION_CONTINUE_SEARCH;
        if(record.ExceptionCode==EXCEPTION_SINGLE_STEP&&rearm){
            rearm=false;self->protect(PAGE_NOACCESS);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        if(record.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||record.ExceptionInformation[1]-reinterpret_cast<uintptr_t>(self->pages)>=Pages)
            return EXCEPTION_CONTINUE_SEARCH;
        self->protect(PAGE_READWRITE);
        ++self->reads;
        self->last=std::max(self->last.load(),size_t(record.ExceptionInformation[1]-reinterpret_cast<uintptr_t>(self->pages)));
        SetEvent(self->ask);
        if(WaitForSingleObject(self->done,Timeout)==WAIT_OBJECT_0){rearm=true;e->ContextRecord->EFlags|=0x100;}
        else ++self->blocked;   // leaves the pages readable, so the hook can finish and release its lock
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    bool begin(VkDevice d,const VkImageViewCreateInfo& info,void* mapped){
        device=d;view=info;pages=mapped;
        worker=std::thread([this]{
            while(WaitForSingleObject(ask,INFINITE)==WAIT_OBJECT_0&&!stop){
                VkImageView made{};
                if(vkCreateImageView(device,&view,nullptr,&made)==VK_SUCCESS)vkDestroyImageView(device,made,nullptr);
                SetEvent(done);
            }
        });
        active=this;
        handler=AddVectoredExceptionHandler(1,trap);
        return handler&&protect(PAGE_NOACCESS);
    }
    void end(const char* what){
        protect(PAGE_READWRITE);
        RemoveVectoredExceptionHandler(handler);
        active=nullptr;
        stop=true;SetEvent(ask);worker.join();
        CloseHandle(ask);CloseHandle(done);
        std::printf("%s reads=%u blocked=%u last=%zu\n",what,reads.load(),blocked.load(),last.load());
    }
};

struct BlobDecalData {
    VkBuffer buffer{};
    VkDeviceMemory bufferMemory{},imageMemory{};
    VkImage image{};
    VkImageView view{};
    VkDescriptorPool inlinePool{};
    void* stagedPages=nullptr;
    VkDescriptorSet inlineSet{};   // NORTHLIGHT_TEST_BLOB_DECAL_PATH=inline: a set 0 holding the decal at binding 0

    int create(VkDevice device,uint32_t family,const StockMaterialData& material){
        std::vector<uint8_t> pixels=NorthlightShadowBlobModel::referencePixels();
        // NORTHLIGHT_TEST_MIST_TEXTURE: the rain mist art's shape instead (src/vklayer/weather_textures.inl): 8x32 B8G8R8A8, bytes i*7+3.
        const bool mist=std::getenv("NORTHLIGHT_TEST_MIST_TEXTURE")!=nullptr;
        // NORTHLIGHT_TEST_BACKDROP_TEXTURE: the synthetic menu backdrop upload (src/vklayer/menu_backdrop.inl): 16x16 B8G8R8A8, bytes i*7+3.
        const bool backdrop=std::getenv("NORTHLIGHT_TEST_BACKDROP_TEXTURE")!=nullptr;
        const uint32_t width=mist?8:backdrop?16:32,height=backdrop?16:32;
        if(mist||backdrop){pixels.resize(size_t(width)*height*4);for(size_t i=0;i<pixels.size();++i)pixels[i]=uint8_t(i*7+3);}
        const bool watched=std::getenv("NORTHLIGHT_TEST_UPLOAD_READS")!=nullptr;
        constexpr auto host=VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
        VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,nullptr,host};
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,watched?&external:nullptr};
        bi.size=pixels.size();bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|(watched?VK_BUFFER_USAGE_VERTEX_BUFFER_BIT:0);
        VKCHECK(vkCreateBuffer(device,&bi,nullptr,&buffer));
        VkMemoryRequirements req;vkGetBufferMemoryRequirements(device,buffer,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkImportMemoryHostPointerInfoEXT import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,nullptr,host};
        if(watched){
            alloc.allocationSize=UploadReads::Pages;
            stagedPages=import.pHostPointer=VirtualAlloc(nullptr,UploadReads::Pages,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
            const auto properties=reinterpret_cast<PFN_vkGetMemoryHostPointerPropertiesEXT>(vkGetDeviceProcAddr(device,"vkGetMemoryHostPointerPropertiesEXT"));
            VkMemoryHostPointerPropertiesEXT types{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
            if(!properties||!import.pHostPointer)FAIL("cannot import host memory");
            VKCHECK(properties(device,host,import.pHostPointer,&types));
            alloc.memoryTypeIndex=memoryType(req.memoryTypeBits&types.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            alloc.pNext=&import;
        }
        if(alloc.memoryTypeIndex==~0u)FAIL("no mapped decal storage");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&bufferMemory));
        VKCHECK(vkBindBufferMemory(device,buffer,bufferMemory,0));
        void* mapped;
        VKCHECK(vkMapMemory(device,bufferMemory,0,VK_WHOLE_SIZE,0,&mapped));   // stays mapped: the layer reads the upload through it
        const char* mutation=std::getenv("NORTHLIGHT_TEST_BLOB_UPLOAD");
        const bool abandoned=mutation&&!std::strcmp(mutation,"abandoned");
        if(abandoned)std::memset(mapped,0,pixels.size());
        else std::memcpy(mapped,pixels.data(),pixels.size());
        alloc.pNext=nullptr;

        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType=VK_IMAGE_TYPE_2D;ii.format=mist||backdrop?VK_FORMAT_B8G8R8A8_UNORM:VK_FORMAT_R8G8B8A8_UNORM;ii.extent={width,height,1};
        ii.mipLevels=1;ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.tiling=VK_IMAGE_TILING_OPTIMAL;
        ii.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VKCHECK(vkCreateImage(device,&ii,nullptr,&image));
        vkGetImageMemoryRequirements(device,image,&req);
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no decal texture memory");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&imageMemory));
        VKCHECK(vkBindImageMemory(device,image,imageMemory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VKCHECK(vkCreateImageView(device,&vi,nullptr,&view));

        const VkDescriptorImageInfo sampled{material.sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,material.sets[2],0,1,1,
                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&sampled,nullptr,nullptr};
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);

        if(const char* path=std::getenv("NORTHLIGHT_TEST_BLOB_DECAL_PATH");path&&!std::strcmp(path,"inline")){
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,StockMaterialData::TextureCount};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&size;
            VKCHECK(vkCreateDescriptorPool(device,&pi,nullptr,&inlinePool));
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool=inlinePool;ai.descriptorSetCount=1;ai.pSetLayouts=&material.layouts[0];
            VKCHECK(vkAllocateDescriptorSets(device,&ai,&inlineSet));
            const uint32_t slots[]={0,1,2,4,5,6,7,8};
            VkDescriptorImageInfo stock{material.sampler,material.views[0],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet inlineWrites[StockMaterialData::TextureCount];
            for(unsigned i=0;i<StockMaterialData::TextureCount;++i)
                inlineWrites[i]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,inlineSet,slots[i],0,1,
                                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,i?&stock:&sampled,nullptr,nullptr};
            vkUpdateDescriptorSets(device,StockMaterialData::TextureCount,inlineWrites,0,nullptr);
        }

        VkQueue queue;vkGetDeviceQueue(device,family,0,&queue);
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pci.queueFamilyIndex=family;
        VkCommandPool pool;VKCHECK(vkCreateCommandPool(device,&pci,nullptr,&pool));
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool=pool;cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;cai.commandBufferCount=1;
        VkCommandBuffer cb;VKCHECK(vkAllocateCommandBuffers(device,&cai,&cb));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VKCHECK(vkBeginCommandBuffer(cb,&begin));
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=image;barrier.subresourceRange=vi.subresourceRange;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
        if(watched){
            UploadReads watch;
            const bool guarded=watch.begin(device,vi,mapped);
            if(guarded)vkCmdCopyBufferToImage(cb,buffer,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            watch.end("upload");
            if(!guarded)FAIL("cannot guard the staged pixels: %lu",GetLastError());
        }else vkCmdCopyBufferToImage(cb,buffer,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VKCHECK(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cb;
        if(mutation&&!std::strcmp(mutation,"rewritten"))std::memset(mapped,0,pixels.size());
        VKCHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        VKCHECK(vkQueueWaitIdle(queue));
        if(abandoned||(mutation&&!std::strcmp(mutation,"cleared"))){
            // Both paths leave ordinary pixels on the device. Only one
            // records a matching upload, and that recording never executes.
            VKCHECK(vkResetCommandPool(device,pool,0));
            VKCHECK(vkBeginCommandBuffer(cb,&begin));
            std::swap(barrier.srcAccessMask,barrier.dstAccessMask);
            std::swap(barrier.oldLayout,barrier.newLayout);
            vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
            if(abandoned){
                std::memcpy(mapped,pixels.data(),pixels.size());
                vkCmdCopyBufferToImage(cb,buffer,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            }else{
                const VkClearColorValue zero{};
                vkCmdClearColorImage(cb,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&zero,1,&vi.subresourceRange);
            }
            std::swap(barrier.srcAccessMask,barrier.dstAccessMask);
            std::swap(barrier.oldLayout,barrier.newLayout);
            vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
            VKCHECK(vkEndCommandBuffer(cb));
            if(!abandoned){
                VKCHECK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
                VKCHECK(vkQueueWaitIdle(queue));
            }
        }
        vkDestroyCommandPool(device,pool,nullptr);
        return 0;
    }

    // Draws one batch of raindrops from the trapped pages, in the client's layout: a triangle per drop, all three corners at the same
    // place. The empty scissor keeps the picture.
    int drawRain(VkDevice device,VkCommandBuffer cb)const{
        struct Corner {float x,y,z;uint32_t corner;float start,end;};
        constexpr unsigned Corners=42;
        static_assert(Corners*sizeof(Corner)<=8*32*4);
        auto* corners=static_cast<Corner*>(stagedPages);
        for(unsigned i=0;i<Corners;++i)corners[i]={float(i/3),2.f,3.f,(i%3)<<24,.1f,.6f};
        const VkDeviceSize start=0;
        const VkViewport viewport{0,0,1,1,0,1};
        const VkRect2D nothing{};
        vkCmdBindVertexBuffers(cb,0,1,&buffer,&start);
        vkCmdSetViewport(cb,0,1,&viewport);
        vkCmdSetScissor(cb,0,1,&nothing);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=VK_FORMAT_B8G8R8A8_UNORM;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        UploadReads watch;
        const bool guarded=watch.begin(device,vi,stagedPages);
        if(guarded)vkCmdDraw(cb,Corners,1,0,0);
        watch.end("rain");
        if(!guarded)FAIL("cannot guard the raindrops: %lu",GetLastError());
        return 0;
    }

    void destroy(VkDevice device)const{
        if(inlinePool)vkDestroyDescriptorPool(device,inlinePool,nullptr);
        vkDestroyImageView(device,view,nullptr);
        vkDestroyImage(device,image,nullptr);
        vkFreeMemory(device,imageMemory,nullptr);
        vkDestroyBuffer(device,buffer,nullptr);
        vkFreeMemory(device,bufferMemory,nullptr);
        if(stagedPages)VirtualFree(stagedPages,0,MEM_RELEASE);
    }
};
