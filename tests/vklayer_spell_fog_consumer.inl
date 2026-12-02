// A secondary binds a fixed descriptor before the owning primary writes its
// medium. The descriptor and image are immutable until the queue is drained.
struct SpellFogConsumerFixture {
    struct Recording {
        VkCommandBuffer primary{};
        uint64_t frame{},generation{};
        bool operator==(const Recording& other)const{
            return primary==other.primary&&frame==other.frame&&generation==other.generation;
        }
    } current,published;
    StockMaterialData material;
    VkDevice device{};
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory memory{};
    VkDescriptorSetLayout mediumLayout{};
    VkDescriptorPool pool{};
    VkDescriptorSet mediumSet{};
    VkPipelineLayout stockLayout{},fogLayout{};
    VkPipeline stock{},fog{};
    float opacity=.75f;
    struct Quad {float rect[4],color[4],depth,distance;};

    int allocateMedium(){
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType=VK_IMAGE_TYPE_2D;imageInfo.format=VK_FORMAT_R16G16B16A16_SFLOAT;imageInfo.extent={64,1,1};
        imageInfo.mipLevels=imageInfo.arrayLayers=1;imageInfo.samples=VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling=VK_IMAGE_TILING_OPTIMAL;imageInfo.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VKCHECK(vkCreateImage(device,&imageInfo,nullptr,&image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device,image,&req);
        const auto type=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(type==~0u)FAIL("no device memory for SpellFog medium");
        const VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,type};
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&memory));
        VKCHECK(vkBindImageMemory(device,image,memory,0));
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image=image;viewInfo.viewType=VK_IMAGE_VIEW_TYPE_2D;viewInfo.format=imageInfo.format;
        viewInfo.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VKCHECK(vkCreateImageView(device,&viewInfo,nullptr,&view));
        const VkDescriptorPoolSize count{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};
        const VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,1,1,&count};
        VKCHECK(vkCreateDescriptorPool(device,&poolInfo,nullptr,&pool));
        const VkDescriptorSetAllocateInfo setInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,pool,1,&mediumLayout};
        VKCHECK(vkAllocateDescriptorSets(device,&setInfo,&mediumSet));
        const VkDescriptorImageInfo descriptor{material.sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,mediumSet,0,0,1,
                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&descriptor,nullptr,nullptr};
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        return 0;
    }

    template<class Module>
    int create(VkDevice vk,VkCommandBuffer primary,VkCommandBuffer other,const char* mode,
               VkGraphicsPipelineCreateInfo gp,Module module){
        device=vk;
        current={primary,41,2};
        if(!std::strcmp(mode,"consumer-current")||!std::strcmp(mode,"consumer-neutral"))published=current;
        if(!std::strcmp(mode,"consumer-stale"))published={primary,41,1};
        if(!std::strcmp(mode,"consumer-stale-frame"))published={primary,40,2};
        if(!std::strcmp(mode,"consumer-foreign-owner"))published={other,41,2};
        if(!std::strcmp(mode,"consumer-neutral"))opacity=0.f;
        if(material.create(device,false))return 1;

        // Instance one uses both its register block in set 3 and texture 1 in set 2.
        void* mapped;
        VKCHECK(vkMapMemory(device,material.bufferMemory,0,VK_WHOLE_SIZE,0,&mapped));
        const uint32_t bindless=1;
        std::memcpy(static_cast<unsigned char*>(mapped)+StockMaterialData::DrawOffset+160+128,&bindless,sizeof bindless);
        vkUnmapMemory(device,material.bufferMemory);
        const VkDescriptorSetLayoutBinding samplerBinding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,
                                                           VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        const VkDescriptorSetLayoutCreateInfo descriptorLayout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                                                nullptr,0,1,&samplerBinding};
        VKCHECK(vkCreateDescriptorSetLayout(device,&descriptorLayout,nullptr,&mediumLayout));
        const VkDescriptorSetLayout layouts[]={material.layouts[0],material.layouts[1],material.layouts[2],material.layouts[3],mediumLayout};
        const auto throughLayer=std::strncmp(mode,"consumer-layer",14)==0;
        const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0,throughLayer?128u:uint32_t(sizeof(Quad))};
        VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,4,layouts,1,&range};
        VKCHECK(vkCreatePipelineLayout(device,&layoutInfo,nullptr,&stockLayout));
        layoutInfo.setLayoutCount=5;
        VKCHECK(vkCreatePipelineLayout(device,&layoutInfo,nullptr,&fogLayout));
        if(published.primary&&allocateMedium())return 1;

        VkShaderModule vertex{},original{},fogged{};
        const bool installed=(throughLayer||!std::strcmp(mode,"consumer-installed"))&&module("SpellFogInstalledStock.spv",original);
        if(!module("spell_fog_consumer.vert.spv",vertex)||
           (!installed&&(!std::strcmp(mode,"consumer-installed")||!module("SpellFogStockFallback.spv",original)))||
           !module("SpellFogConsumer.spv",fogged))
            FAIL("missing SpellFog consumer shader");
        VkPipelineShaderStageCreateInfo stages[]={gp.pStages[0],gp.pStages[1]};
        stages[0].module=vertex;stages[1].module=original;
        gp.pStages=stages;gp.layout=stockLayout;
        const auto stockResult=vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&stock);
        gp.layout=fogLayout;stages[1].module=fogged;
        const auto fogResult=vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&gp,nullptr,&fog);
        for(const auto shader:{vertex,original,fogged})vkDestroyShaderModule(device,shader,nullptr);
        VKCHECK(stockResult);
        VKCHECK(fogResult);
        return 0;
    }

    bool hasCurrentMedium() const{return mediumSet&&published==current;}

    void produce(VkCommandBuffer cb)const{
        material.upload(cb);
        if(!hasCurrentMedium()||cb!=current.primary)return;
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,nullptr,0,nullptr,1,&barrier);
        const VkClearColorValue value{{0,0,0,opacity}};
        vkCmdClearColorImage(cb,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&value,1,&barrier.subresourceRange);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0,0,nullptr,0,nullptr,1,&barrier);
    }

    void draw(VkCommandBuffer secondary)const{
        const bool currentMedium=hasCurrentMedium();
        const VkPipelineLayout layout=currentMedium?fogLayout:stockLayout;
        vkCmdBindDescriptorSets(secondary,VK_PIPELINE_BIND_POINT_GRAPHICS,stockLayout,0,4,material.sets,0,nullptr);
        if(currentMedium)vkCmdBindDescriptorSets(secondary,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,4,1,&mediumSet,0,nullptr);
        vkCmdBindPipeline(secondary,VK_PIPELINE_BIND_POINT_GRAPHICS,currentMedium?fog:stock);
        const char* mode=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_BLEND");
        const float distance=mode&&std::atoi(mode)>=4?192.f:12.f;
        const Quad quads[]={{{-.9f,-.6f,0,.65f},{.88f,.6f,.37f,.8f},.895f,distance},
                            {{0,-.6f,.9f,.65f},{.7f,.8f,.44f,.56f},.895f,distance}};
        for(unsigned instance=0;instance<2;++instance){
            vkCmdPushConstants(secondary,layout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(Quad),&quads[instance]);
            vkCmdDraw(secondary,4,1,0,instance);
        }
    }

    ~SpellFogConsumerFixture(){
        if(!device)return;
        vkDestroyPipeline(device,fog,nullptr);
        vkDestroyPipeline(device,stock,nullptr);
        vkDestroyPipelineLayout(device,fogLayout,nullptr);
        vkDestroyPipelineLayout(device,stockLayout,nullptr);
        vkDestroyDescriptorPool(device,pool,nullptr);
        vkDestroyDescriptorSetLayout(device,mediumLayout,nullptr);
        vkDestroyImageView(device,view,nullptr);
        vkDestroyImage(device,image,nullptr);
        vkFreeMemory(device,memory,nullptr);
        material.destroy(device);
    }
};
