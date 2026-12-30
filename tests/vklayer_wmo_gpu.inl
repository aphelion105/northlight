// Set 0 and instance zero exercise inline registers. Set 2 and instance one
// exercise the bindless sampler and the same register values in set 3.
struct StockMaterialData {
    static constexpr uint32_t Size=16,TextureCount=8;
    static constexpr VkDeviceSize RegsOffset=Size*Size*4*TextureCount,DrawOffset=RegsOffset+1536,RowsOffset=DrawOffset+512;
    static constexpr VkDeviceSize VertexOffset=RowsOffset+96*16;
    static constexpr VkDeviceSize IndexOffset=VertexOffset+4*8*sizeof(float);
    static constexpr VkDeviceSize IndirectOffset=IndexOffset+4*sizeof(uint16_t);
    static constexpr VkDeviceSize CountOffset=IndirectOffset+2*sizeof(VkDrawIndexedIndirectCommand);
    VkDescriptorSetLayout layouts[4]{};
    VkDescriptorSet sets[4]{};
    VkDescriptorPool pool{};
    VkBuffer buffer{};
    VkDeviceMemory bufferMemory{},imageMemory{};
    VkImage image{};
    VkImageView views[TextureCount]{};
    VkSampler sampler{};
    static constexpr VkDeviceSize MipOffset=CountOffset+sizeof(uint32_t);
    static constexpr unsigned MarkerCount=384;
    static constexpr VkDeviceSize MarkerVertices=MipOffset+Size*Size*TextureCount;
    static constexpr VkDeviceSize MarkerIndices=MarkerVertices+128*8*sizeof(float);
    unsigned levels=1;

    int create(VkDevice device,bool terrain){
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        levels=std::getenv("NORTHLIGHT_TEST_MATERIAL_FRAME")?2u:1u;
        const char* indicesPath=std::getenv("NORTHLIGHT_TEST_QUEST_INDICES");
        bi.size=indicesPath?MarkerIndices+MarkerCount*sizeof(uint16_t):MipOffset+(levels>1?Size*Size*TextureCount:0);
        bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|
                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT|VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        VKCHECK(vkCreateBuffer(device,&bi,nullptr,&buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device,buffer,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no mapped WMO fixture storage");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&bufferMemory));
        VKCHECK(vkBindBufferMemory(device,buffer,bufferMemory,0));
        void* mapped;
        VKCHECK(vkMapMemory(device,bufferMemory,0,VK_WHOLE_SIZE,0,&mapped));
        auto* bytes=static_cast<unsigned char*>(mapped);
        std::memset(bytes,0,size_t(bi.size));
        for(unsigned y=0;y<Size;++y)for(unsigned x=0;x<Size;++x){
            auto* p=bytes+4*(y*Size+x);
            p[0]=p[1]=p[2]=x%3==1?80:150;
            p[3]=y<4?64:217;
        }
        for(unsigned texture=1;texture<TextureCount;++texture)
            for(unsigned y=0;y<Size;++y)for(unsigned x=0;x<Size;++x){
                auto* p=bytes+4*((texture*Size+y)*Size+x);
                p[0]=((texture*3+x+y/2)%7<texture+1)?48:210;
                p[3]=255;
            }
        const uint32_t one=1;
        // WMO stage zero uses a real nonzero bindless index. Keep its
        // diffuse texels equal to the inline sampler for the A/B comparison.
        const bool wmo=!terrain && levels==1 && std::getenv("NORTHLIGHT_TEST_WMO_CAVITY");
        if(wmo)std::memcpy(bytes+7*Size*Size*4,bytes,Size*Size*4);
        const uint32_t textureIndices[]={(1u<<16)|(wmo?7u:0u),terrain?(5u<<16)|1u:2u<<16,
                                         terrain?(6u<<16)|2u:3u<<16,terrain?7u<<16:4u<<16};
        std::memcpy(bytes+DrawOffset+160+128,textureIndices,sizeof textureIndices);
        if(std::getenv("NORTHLIGHT_TEST_BLOB_DECAL")){   // draw 1 samples element 1, in a packed high half like the client's records
            const bool inlinePath=std::getenv("NORTHLIGHT_TEST_BLOB_DECAL_PATH")&&!std::strcmp(std::getenv("NORTHLIGHT_TEST_BLOB_DECAL_PATH"),"inline");
            const uint32_t decal[]={0,inlinePath?0u:1u<<16,0,0};   // inline: no bindless slot at all
            std::memcpy(bytes+DrawOffset+160+128,decal,sizeof decal);
        }
        if(const char* rows=std::getenv("NORTHLIGHT_TEST_BACKDROP_ROWS")){   // a menu backdrop's draw rows: projection c2..c5 and lighting c10..c12
            const bool unlit=!std::strcmp(rows,"unlit");   // the direct light's w breaks the c10.w == c11.x link
            const float projection[]={1.2f,0,0,0, 0,2.1f,0,0, 0,0,1.001f,-0.5005f, 0,0,1,0};
            const float lighting[]={.8f,.7f,.6f,unlit?.9f:.4f, .4f,.5f,.6f,.6f, .6f,0,.8f,0};
            std::memcpy(bytes+RowsOffset+(1+17+2)*16,projection,sizeof projection);
            std::memcpy(bytes+RowsOffset+(1+17+10)*16,lighting,sizeof lighting);
            if(std::getenv("NORTHLIGHT_TEST_BACKDROP_GEOMETRY")){
                constexpr uint32_t boneBase=80;
                const float pose[]={1,0,0,0, 0,1,0,0, 0,0,1,3};
                const float points[][8]={{-1.f,-.75f,0,1},{1.f,-.75f,0,1},{0,.8f,0,1}};
                std::memcpy(bytes+DrawOffset+160+148,&boneBase,sizeof boneBase);
                std::memcpy(bytes+RowsOffset+boneBase*16,pose,sizeof pose);
                std::memcpy(bytes+VertexOffset,points,sizeof points);
            }
        }
        std::memcpy(bytes+DrawOffset+160+144,&one,sizeof one);
        std::memcpy(bytes+DrawOffset+160+152,&one,sizeof one);
        const struct { unsigned index; float value[4]; } registers[]={
            {2,{.18f,.31f,.52f,1.f}}, {3,{.125f,0,0,.1f}}, {4,{.75f,0,0,0}},
            {5,{.14f,.02f,0,0}}, {7,{-.09f,-.05f,0,0}}, {9,{.04f,.16f,0,0}}, {11,{-.14f,.08f,0,0}},
            {16,{.4f,0,0,0}},
        };
        for(const auto& row:registers){
            std::memcpy(bytes+RegsOffset+row.index*16,row.value,sizeof row.value);
            std::memcpy(bytes+RowsOffset+(1+row.index)*16,row.value,sizeof row.value);
        }
        if(terrain){
            const float distance=std::getenv("NORTHLIGHT_TEST_TERRAIN_FAR")?160.f:4.f;
            const float fog=std::getenv("NORTHLIGHT_TEST_TERRAIN_FOG_ZERO")?0.f:.8f;
            const float alpha=std::getenv("NORTHLIGHT_TEST_TERRAIN_ALPHA_REJECT")?1.1f:.4f;
            const float lightZ=std::getenv("NORTHLIGHT_TEST_TERRAIN_LIGHT_OFF")?0.f:-1.f;
            const float vertices[][8]={{-distance,-distance,distance,1,0,0,-1,0},
                                       {distance,-distance,distance,1,0,0,-1,0},
                                       {-distance,distance,distance,1,0,0,-1,0},
                                       {distance,distance,distance,1,0,0,-1,0}};
            std::memcpy(bytes+VertexOffset,vertices,sizeof vertices);
            const uint16_t indices[]={0,1,2,3};
            const VkDrawIndexedIndirectCommand draws[]={{4,1,0,0,0},{4,1,0,0,1}};
            std::memcpy(bytes+IndexOffset,indices,sizeof indices);
            std::memcpy(bytes+IndirectOffset,draws,sizeof draws);
            std::memcpy(bytes+CountOffset,&one,sizeof one);
            std::memcpy(bytes+RegsOffset+16*16,&alpha,sizeof alpha);
            std::memcpy(bytes+RowsOffset+17*16,&alpha,sizeof alpha);
            const struct { unsigned index; float value[4]; } nearOffsets[]={
                {4,{-.04f,.05f,0,0}}, {6,{-.02f,-.15f,0,0}}, {8,{.08f,-.15f,0,0}}, {10,{.18f,.12f,0,0}},
            };
            for(const auto& row:nearOffsets){
                std::memcpy(bytes+RegsOffset+row.index*16,row.value,sizeof row.value);
                std::memcpy(bytes+RowsOffset+(1+row.index)*16,row.value,sizeof row.value);
            }
            const float scale=4.f/distance;
            const struct { unsigned index; float value[4]; } vertexRegisters[]={
                {0,{1,0,0,0}}, {1,{0,1,0,0}}, {2,{0,0,1,0}}, {3,{0,0,0,1}},
                {4,{1,0,0,0}}, {5,{0,1,0,0}}, {6,{0,0,.5f,1}}, {7,{0,0,0,0}},
                {12,{0,fog,1,0}}, {13,{.5f,.5f,0,0}}, {14,{.5f,.5f,0,0}}, {15,{.5f,.5f,0,0}},
                {18,{.125f*scale,.125f*scale,0,0}}, {19,{.125f*scale,.125f*scale,0,0}}, {20,{.125f*scale,.125f*scale,0,0}},
                {24,{0,0,lightZ,0}}, {25,{.25f,.31f,.42f,0}}, {26,{.45f,.40f,.35f,0}}, {27,{.18f,.15f,.12f,12.f}},
                {37,{.7f*scale,0,0,0}}, {38,{0,.05f*scale,0,0}}, {39,{0,0,0,.45f}},
                {40,{.375f*scale,0,0,.625f}}, {41,{0,.04f*scale,0,.12f}}, {42,{0,0,0,.5f}},
                {43,{.375f*scale,0,0,-.1f}}, {44,{0,.065f*scale,0,.35f}}, {45,{0,0,0,.53f}},
                {46,{0,0,0,-.6f}}, {47,{0,0,0,.15f}}, {48,{0,0,0,.55f}},
            };
            for(const auto& row:vertexRegisters){
                std::memcpy(bytes+RegsOffset+(17+row.index)*16,row.value,sizeof row.value);
                std::memcpy(bytes+RowsOffset+(18+row.index)*16,row.value,sizeof row.value);
            }
        }
        if(const auto* sky=std::getenv("NORTHLIGHT_TEST_HDR_SKY")){
            const bool ribbon=!std::strcmp(sky,"aurora");
            const float vertices[][8]={{-1,-1,.5f,1},{1,-1,.5f,1},{-1,1,.5f,1},{1,1,.5f,1}};
            const uint16_t indices[]={0,1,2,3};
            const char* overlap=std::getenv("NORTHLIGHT_TEST_SKY_STACK");
            const bool front=overlap&&!std::strcmp(overlap,"star");
            const VkDrawIndexedIndirectCommand draws[]={{4,1,0,0,front?2u:1u},{4,1,0,0,front?1u:2u}};
            const uint32_t two=2;
            std::memcpy(bytes+VertexOffset,vertices,sizeof vertices);
            std::memcpy(bytes+IndexOffset,indices,sizeof indices);
            std::memcpy(bytes+IndirectOffset,draws,sizeof draws);
            std::memcpy(bytes+CountOffset,&two,sizeof two);
            auto row=[&](unsigned index,float x,float y,float z,float w){
                const float values[]={x,y,z,w};std::memcpy(bytes+RowsOffset+index*16,values,sizeof values);
            };
            for(unsigned i=0;i<2;++i){
                // Record 2 has the star in a spare slot, or a ribbon with
                // the wrong second sampler. It must remain exactly native.
                const uint32_t base=60+3*i;
                const bool bound=std::getenv("NORTHLIGHT_TEST_SKY_BOUND")!=nullptr;
                const uint32_t data[]={i&&!ribbon?3u:bound?0u:1u,i?(ribbon?3u:1u):bound?0u:2u,0,0,1,base,1,0};
                std::memcpy(bytes+DrawOffset+(i+1)*160+128,data,sizeof data);
                row(base,.5f,0,0,i&&!overlap?.5f:-.5f);row(base+1,0,1,0,0);row(base+2,0,0,1,0);
            }
            row(17,std::getenv("NORTHLIGHT_TEST_SKY_KILL")?1.1f:1.f/255.f,0,0,0);
            row(20,1,0,0,0);row(21,0,1,0,0);row(22,0,0,1,0);row(23,0,0,0,1);
            row(24,0,0,0,ribbon?17.5f/32:2.5f/128);row(25,0,0,0,ribbon?6.5f/16:104.5f/128);
            row(26,0,0,0,20.5f/32);row(27,0,0,0,12.5f/16);
            row(46,1,1,1,1);row(47,0,0,0,0);row(48,0,1,1,0);
        }
        // The layer reads draw records through the live mapping.
        if(levels>1){
            const uint16_t indices[]={0,1,2};
            std::memcpy(bytes+IndexOffset,indices,sizeof indices);
            std::memcpy(bytes+DrawOffset+160+128,&one,sizeof one);
            std::memcpy(bytes+Size*Size*4,bytes,Size*Size*4);
            if(const auto* grass=std::getenv("NORTHLIGHT_TEST_GRASS_FRAME")){
                if(!std::strcmp(grass,"inline")){
                    // A stale slot names the opaque decoy, but flags require the inline cutout.
                    const uint32_t decoy=2,disabled=0;
                    std::memcpy(bytes+DrawOffset+160+128,&decoy,sizeof decoy);
                    std::memcpy(bytes+DrawOffset+160+144,&disabled,sizeof disabled);
                }
                constexpr float scale=2500.f/(2500.f-.2f);
                const float focal=!std::strcmp(grass,"foreign")?1.7f:1.1f;
                const float projection[]={focal,0,0,0, 0,1.96f,0,0, 0,0,scale,-.2f*scale, 0,0,1,0};
                std::memcpy(bytes+RowsOffset+(1+21)*16,projection,sizeof projection);
                const float reference=!std::strcmp(grass,"fade")?0.f:.4f;
                std::memcpy(bytes+RowsOffset+(1+16)*16,&reference,sizeof reference);
            }
            if(indicesPath){
                FILE* input=std::fopen(indicesPath,"rb");
                if(!input)FAIL("Missing marker index data");
                uint16_t batch[MarkerCount];
                const auto count=std::fread(batch,sizeof(uint16_t),MarkerCount,input);
                std::fclose(input);
                if(count!=MarkerCount||*std::max_element(batch,batch+MarkerCount)>=128)FAIL("Invalid marker batch");
                // Exercise one triangle in the batch. All remaining vertices
                // collapse onto the first corner. The original index proof remains intact.
                const float vertices[][8]={{0,0},{1,0},{0,1}};
                std::memcpy(bytes+MarkerVertices,vertices,sizeof vertices);
                std::memcpy(bytes+MarkerIndices,batch,sizeof batch);
                const VkDrawIndexedIndirectCommand command{MarkerCount,1,0,0,1};
                std::memcpy(bytes+IndirectOffset,&command,sizeof command);
                std::memcpy(bytes+CountOffset,&one,sizeof one);
            }
            // Model height is the high-frequency residual against a lower mip.
            // A one-level fixture should produce a perfectly flat model.
            for(unsigned y=0;y<Size*TextureCount;y+=2)for(unsigned x=0;x<Size;x+=2){
                const auto* src=bytes+4*(y*Size+x);
                auto* dst=bytes+MipOffset+y*Size+2*x;
                for(unsigned channel=0;channel<4;++channel)
                    dst[channel]=uint8_t((src[channel]+src[4+channel]+src[4*Size+channel]+src[4*Size+4+channel]+2)/4);
            }
        }else if(!std::getenv("NORTHLIGHT_TEST_BLOB_DECAL"))vkUnmapMemory(device,bufferMemory);

        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.imageType=VK_IMAGE_TYPE_2D;ii.format=VK_FORMAT_R8G8B8A8_UNORM;ii.extent={Size,Size,1};
        ii.mipLevels=levels;ii.arrayLayers=TextureCount;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.tiling=VK_IMAGE_TILING_OPTIMAL;
        ii.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VKCHECK(vkCreateImage(device,&ii,nullptr,&image));
        vkGetImageMemoryRequirements(device,image,&req);
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(alloc.memoryTypeIndex==~0u)FAIL("no WMO fixture texture memory");
        VKCHECK(vkAllocateMemory(device,&alloc,nullptr,&imageMemory));
        VKCHECK(vkBindImageMemory(device,image,imageMemory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;
        for(unsigned texture=0;texture<TextureCount;++texture){
            vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,levels,texture,1};
            VKCHECK(vkCreateImageView(device,&vi,nullptr,&views[texture]));
        }
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter=si.minFilter=VK_FILTER_LINEAR;si.maxLod=float(levels-1);
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VKCHECK(vkCreateSampler(device,&si,nullptr,&sampler));

        const VkDescriptorType types[]={VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
        const VkShaderStageFlags sharedStages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
        const uint32_t fallbackSlots[]={0,1,2,4,5,6,7,8};
        for(unsigned i=0;i<4;++i){
            VkDescriptorSetLayoutBinding bindings[TextureCount]={{0,types[i],i==2?TextureCount:1u,sharedStages,nullptr},
                                                                {1,types[i],1,sharedStages,nullptr}};
            if(i==0)for(unsigned j=0;j<TextureCount;++j)
                bindings[j]={fallbackSlots[j],types[i],1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
            VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            li.bindingCount=i==0?TextureCount:i==3?2:1;li.pBindings=bindings;
            VKCHECK(vkCreateDescriptorSetLayout(device,&li,nullptr,&layouts[i]));
        }
        const VkDescriptorPoolSize counts[]={{types[0],2*TextureCount},{types[1],1},{types[3],2}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=4;pi.poolSizeCount=3;pi.pPoolSizes=counts;
        VKCHECK(vkCreateDescriptorPool(device,&pi,nullptr,&pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=pool;ai.descriptorSetCount=4;ai.pSetLayouts=layouts;
        VKCHECK(vkAllocateDescriptorSets(device,&ai,sets));
        VkDescriptorImageInfo sampled[TextureCount];
        for(unsigned i=0;i<TextureCount;++i)sampled[i]={sampler,views[i],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const unsigned terrainFallback[]={0,1,2,4,7,6,5,4};
        const unsigned wmoFallback[]={0,1,2,4,3,2,1,0};
        const auto* fallback=terrain?terrainFallback:wmoFallback;
        VkWriteDescriptorSet fallbackWrites[TextureCount];
        for(unsigned i=0;i<TextureCount;++i)
            fallbackWrites[i]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,sets[0],fallbackSlots[i],0,1,types[0],
                               sampled+fallback[i],nullptr,nullptr};
        const VkDescriptorBufferInfo regs{buffer,RegsOffset,81*16},draws{buffer,DrawOffset,std::getenv("NORTHLIGHT_TEST_HDR_SKY")?480u:320u},rows{buffer,RowsOffset,96*16};
        const VkWriteDescriptorSet writes[]={
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,sets[1],0,0,1,types[1],nullptr,&regs,nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,sets[2],0,0,TextureCount,types[2],sampled,nullptr,nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,sets[3],0,0,1,types[3],nullptr,&draws,nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,sets[3],1,0,1,types[3],nullptr,&rows,nullptr},
        };
        vkUpdateDescriptorSets(device,TextureCount,fallbackWrites,0,nullptr);
        vkUpdateDescriptorSets(device,sizeof writes/sizeof writes[0],writes,0,nullptr);
        return 0;
    }

    void upload(VkCommandBuffer cb)const{
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,levels,0,TextureCount};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,TextureCount};copy.imageExtent={Size,Size,1};
        vkCmdCopyBufferToImage(cb,buffer,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        if(levels>1){
            copy.bufferOffset=MipOffset;copy.imageSubresource.mipLevel=1;copy.imageExtent={Size/2,Size/2,1};
            vkCmdCopyBufferToImage(cb,buffer,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        }
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    }

    void destroy(VkDevice device)const{
        vkDestroyDescriptorPool(device,pool,nullptr);
        for(auto layout:layouts)vkDestroyDescriptorSetLayout(device,layout,nullptr);
        vkDestroySampler(device,sampler,nullptr);
        for(auto view:views)vkDestroyImageView(device,view,nullptr);
        vkDestroyImage(device,image,nullptr);
        vkFreeMemory(device,imageMemory,nullptr);
        vkDestroyBuffer(device,buffer,nullptr);
        vkFreeMemory(device,bufferMemory,nullptr);
    }
};
