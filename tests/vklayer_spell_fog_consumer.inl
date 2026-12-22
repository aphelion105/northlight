// The stock translucent combiner draw of the SpellFog layer cases. The fixture only records the stock pipeline; the
// layer folds the fog into a rewritten copy of its fragment module and binds that variant (set 4 is the layer's lease).
struct SpellFogConsumerFixture {
    StockMaterialData material;
    VkDevice device{};
    VkPipelineLayout layout{};
    VkPipeline stock{};
    struct Quad {float rect[4],color[4],depth,distance;};

    template<class Module,class CreatePipeline>
    int create(VkDevice vk,VkGraphicsPipelineCreateInfo gp,Module module,CreatePipeline createPipeline){
        device=vk;
        if(material.create(device,false))return 1;

        // Instance one uses both its register block in set 3 and texture 1 in set 2.
        void* mapped;
        VKCHECK(vkMapMemory(device,material.bufferMemory,0,VK_WHOLE_SIZE,0,&mapped));
        if(std::getenv("NORTHLIGHT_TEST_SPELL_FOG_FLAME")){
            auto* texels=static_cast<unsigned char*>(mapped);
            for(unsigned pixel=0;pixel<StockMaterialData::Size*StockMaterialData::Size;++pixel)
                std::memset(texels+4*pixel,255,3);
        }
        const uint32_t bindless=1;
        std::memcpy(static_cast<unsigned char*>(mapped)+StockMaterialData::DrawOffset+160+128,&bindless,sizeof bindless);
        vkUnmapMemory(device,material.bufferMemory);
        const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0,128};
        const VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,4,material.layouts,1,&range};
        VKCHECK(vkCreatePipelineLayout(device,&layoutInfo,nullptr,&layout));

        // The client's installed stock pixel shader when the test supplies it, else the stock-shaped fixture.
        VkShaderModule vertex{},original{};
        if(!module("spell_fog_consumer.vert.spv",vertex)||
           (!module("SpellFogInstalledStock.spv",original)&&!module("SpellFogStockFallback.spv",original)))
            FAIL("missing SpellFog consumer shader");
        VkPipelineShaderStageCreateInfo stages[]={gp.pStages[0],gp.pStages[1]};
        stages[0].module=vertex;stages[1].module=original;
        gp.pStages=stages;gp.layout=layout;
        const auto result=createPipeline(gp,&stock);
        for(const auto shader:{vertex,original})vkDestroyShaderModule(device,shader,nullptr);
        VKCHECK(result);
        return 0;
    }

    void produce(VkCommandBuffer cb)const{material.upload(cb);}

    void draw(VkCommandBuffer secondary)const{
        vkCmdBindDescriptorSets(secondary,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,4,material.sets,0,nullptr);
        vkCmdBindPipeline(secondary,VK_PIPELINE_BIND_POINT_GRAPHICS,stock);
        setFixtureDepth(secondary,VK_FALSE,VK_COMPARE_OP_LESS_OR_EQUAL);
        const char* mode=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_BLEND");
        const bool flame=std::getenv("NORTHLIGHT_TEST_SPELL_FOG_FLAME")!=nullptr;
        const float distance=flame||(mode&&std::atoi(mode)>=4)?192.f:12.f;
        Quad quads[]={{{-.9f,-.6f,0,.65f},{.88f,.6f,.37f,.8f},.895f,distance},
                            {{0,-.6f,.9f,.65f},{.7f,.8f,.44f,.56f},.895f,distance}};
        if(flame){
            quads[0].color[0]=1.f;
            quads[0].color[1]=.64f;
            quads[0].color[2]=.12f;
            quads[0].color[3]=1.f;
        }
        for(unsigned instance=0;instance<2;++instance){
            vkCmdPushConstants(secondary,layout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(Quad),&quads[instance]);
            vkCmdDraw(secondary,4,1,0,instance);
        }
    }

    ~SpellFogConsumerFixture(){
        if(!device)return;
        vkDestroyPipeline(device,stock,nullptr);
        vkDestroyPipelineLayout(device,layout,nullptr);
        material.destroy(device);
    }
};
