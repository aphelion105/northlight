// Keep the stock stage bytes and immutable state, not the application's
// temporary VkShaderModule handles. Compile only after a marker draw matches.
struct QuestPipeline {
    std::unique_ptr<DynamicDepthCopy> source;
    nlvk::PositionInput position{};
    NorthlightQuestMarker::Blend blend=NorthlightQuestMarker::Blend::Other;
    VkFormat depth=VK_FORMAT_UNDEFINED;
    bool translated=false,dynamicTopology=false;
    unsigned pixel=0;
    std::mutex lock;
    VkPipeline tones[4]{};
    bool attempted[4]{};
    void release(Device* dev){
        for(const auto handle:tones)if(handle)dev->DestroyPipeline(dev->handle,handle,nullptr);
    }
};

void forgetQuestPipeline(Device* dev,VkPipeline pipeline){
    if(!stockMaterialsStartup)return;
    std::shared_ptr<QuestPipeline> entry;
    {
        std::unique_lock<std::shared_mutex> w(classLock);
        if(auto node=dev->questPipelines.extract(pipeline))entry=std::move(node.mapped());
    }
    if(entry)entry->release(dev);
}

void freeQuestPipelines(Device* dev){
    for(auto& [key,entry]:dev->questPipelines)entry->release(dev);
    dev->questPipelines.clear();
}

void registerQuestPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info,bool effectCopy){
    using Blend=NorthlightQuestMarker::Blend;
    const auto* cb=info.pColorBlendState;
    const auto* ds=info.pDepthStencilState;
    if(info.pNext||info.stageCount!=2||!info.renderPass||info.subpass||!info.pDynamicState||
       !cb||cb->attachmentCount!=1||!cb->pAttachments||cb->logicOpEnable||
       !ds||!ds->depthTestEnable||ds->depthBoundsTestEnable||ds->stencilTestEnable||
       (ds->depthCompareOp!=VK_COMPARE_OP_LESS&&ds->depthCompareOp!=VK_COMPARE_OP_LESS_OR_EQUAL&&ds->depthCompareOp!=VK_COMPARE_OP_EQUAL)||
       !info.pMultisampleState||info.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT||
       info.pMultisampleState->alphaToCoverageEnable||!info.pInputAssemblyState||info.pInputAssemblyState->primitiveRestartEnable||
       !nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_VIEWPORT))return;
    const auto& rt=cb->pAttachments[0];
    if((rt.colorWriteMask&7)!=7)return;
    Blend blend=Blend::Opaque;
    if(rt.blendEnable){
        if(rt.srcColorBlendFactor!=VK_BLEND_FACTOR_SRC_ALPHA||rt.colorBlendOp!=VK_BLEND_OP_ADD)return;
        if(rt.dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)blend=Blend::Alpha;
        else if(rt.dstColorBlendFactor==VK_BLEND_FACTOR_ONE)blend=Blend::Additive;
        else return;
    }
    const auto position=nlvk::positionInput(info.pVertexInputState,info.pDynamicState);
    const bool dynamic=nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY);
    if(position.offset<0||position.binding>=4||position.stride<12||position.stride>128||
       (!dynamic&&info.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST))return;
    const unsigned pixel=info.pStages[0].stage==VK_SHADER_STAGE_FRAGMENT_BIT?0:1;
    if(info.pStages[pixel].stage!=VK_SHADER_STAGE_FRAGMENT_BIT||info.pStages[1-pixel].stage!=VK_SHADER_STAGE_VERTEX_BIT)return;
    VkFormat depth=VK_FORMAT_UNDEFINED;
    {
        std::lock_guard<std::mutex> objects(objectLock);
        for(unsigned j=0;j<2;++j){
            const auto mod=dev->moduleClasses.find(info.pStages[j].module);
            if(mod==dev->moduleClasses.end()||!mod->second.listed||mod->second.value!=nlvk::DrawClass::Model||
               info.pStages[j].pSpecializationInfo||std::strcmp(info.pStages[j].pName,"main"))return;
        }
        const auto pass=dev->passShapes.find(info.renderPass);
        if(pass==dev->passShapes.end()||!pass->second.simple||pass->second.colors.size()!=1||pass->second.depth<0)return;
        const auto& shape=pass->second;
        const auto index=shape.colors[0].attachment;
        if(index>=shape.attachments.size()||unsigned(shape.depth)>=shape.attachments.size())return;
        const auto colour=shape.attachments[index].format;
        if(colour!=VK_FORMAT_B8G8R8A8_UNORM&&colour!=VK_FORMAT_R8G8B8A8_UNORM)return;
        depth=shape.attachments[shape.depth].format;
    }
    const char* why=nullptr;
    auto copy=copyDynamicDepthInfo(dev,info,0,why,effectCopy);
    if(!copy)return;
    const auto& words=*copy->stageData[pixel].code;
    bool translated=false;
    if(!nlvk::quest_marker::sampler({words.data(),words.size()},translated))return;
    auto entry=std::make_shared<QuestPipeline>();
    entry->position=position;entry->blend=blend;entry->depth=depth;
    entry->source=std::move(copy);entry->translated=translated;
    entry->dynamicTopology=dynamic;entry->pixel=pixel;
    std::unique_lock<std::shared_mutex> w(classLock);
    dev->questPipelines.emplace(original,std::move(entry));
}

VkPipeline questPipeline(Device* dev,VkPipeline original,QuestPipeline& entry,unsigned tone){
    if(tone<1||tone>3)return VK_NULL_HANDLE;
    std::lock_guard<std::mutex> build(entry.lock);
    if(entry.attempted[tone])return entry.tones[tone];
    entry.attempted[tone]=true;
    auto& registry=dev->dynamicDepth;
    const auto& copy=*entry.source;
    std::shared_lock<std::shared_mutex> lifetime(registry.objects);
    const auto layout=registry.layouts.find(copy.info.layout);
    const auto pass=registry.passes.find(copy.info.renderPass);
    if(layout==registry.layouts.end()||layout->second!=copy.layoutIdentity||
       pass==registry.passes.end()||pass->second.identity!=copy.passIdentity)return VK_NULL_HANDLE;
    std::vector<uint32_t> result;
    if(!nlvk::quest_marker::fold(*copy.stageData[entry.pixel].code,stock_quest_colour_frag_spv,tone,result))return VK_NULL_HANDLE;
    auto stages=copy.stages;
    auto info=copy.info;
    info.pStages=stages.data();info.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    info.basePipelineHandle=VK_NULL_HANDLE;info.basePipelineIndex=-1;
    struct Modules {
        Device* dev;
        std::vector<VkPipelineShaderStageCreateInfo>& stages;
        ~Modules(){for(auto& stage:stages)if(stage.module)dev->DestroyShaderModule(dev->handle,stage.module,nullptr);}
    } modules{dev,stages};
    for(unsigned i=0;i<2;++i){
        const auto& words=i==entry.pixel?result:*copy.stageData[i].code;
        VkShaderModuleCreateInfo shader{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        shader.codeSize=words.size()*sizeof(uint32_t);shader.pCode=words.data();
        VkShaderModule module=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&shader,nullptr,&module)!=VK_SUCCESS)return VK_NULL_HANDLE;
        stages[i].module=module;
    }
    auto blend=copy.blend;
    auto output=copy.attachments[0];
    if(tone==NorthlightQuestMarker::GrayGlow)output.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
    blend.pAttachments=&output;info.pColorBlendState=&blend;
    const auto make=[&]()->VkPipeline{
        VkPipeline pipeline=VK_NULL_HANDLE;
        if(dev->createNorthlightPipeline(info,&pipeline)==VK_SUCCESS)return pipeline;
        if(pipeline)dev->DestroyPipeline(dev->handle,pipeline,nullptr);
        return VK_NULL_HANDLE;
    };
    bool maskReady=false;
    {std::shared_lock<std::shared_mutex> g(classLock);maskReady=dev->nameMaskVariants.count(original)!=0;}
    if(!maskReady){
        const auto mask=maskPass(dev,entry.depth,true);
        if(!mask)return VK_NULL_HANDLE;
        auto depth=copy.depth;
        depth.depthWriteEnable=VK_FALSE;
        if(copy.depth.depthWriteEnable)depth.depthCompareOp=VK_COMPARE_OP_EQUAL;
        const auto prior=output;
        output={VK_TRUE,VK_BLEND_FACTOR_ZERO,prior.blendEnable?VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:VK_BLEND_FACTOR_ZERO,
                VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_COLOR_COMPONENT_R_BIT};
        info.renderPass=mask;info.pDepthStencilState=&depth;
        const auto handle=make();
        if(!handle)return VK_NULL_HANDLE;
        bool inserted=false;
        try{
            std::unique_lock<std::shared_mutex> w(classLock);
            inserted=dev->nameMaskVariants.emplace(original,handle).second;
        }catch(const std::bad_alloc&){
            dev->DestroyPipeline(dev->handle,handle,nullptr);
            return VK_NULL_HANDLE;
        }
        if(!inserted)dev->DestroyPipeline(dev->handle,handle,nullptr);
        output=prior;info.renderPass=copy.info.renderPass;info.pDepthStencilState=&copy.depth;
    }
    return entry.tones[tone]=make();
}
