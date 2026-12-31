bool actorShadowResources(Device* dev){
    auto& state=dev->actorSun;
    if(state.constants&&state.pool&&(!state.shadows||state.pass)&&(!state.mirror||state.mirrorPass))return true;
    if(!state.constants){
        const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount=1;info.pBindings=&binding;
        if(dev->CreateDescriptorSetLayout(dev->handle,&info,nullptr,&state.constants)!=VK_SUCCESS)return false;
    }
    if(!state.pool){
        constexpr unsigned SetCount=128;
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,SetCount};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool.maxSets=SetCount;pool.poolSizeCount=1;pool.pPoolSizes=&size;
        if(dev->CreateDescriptorPool(dev->handle,&pool,nullptr,&state.pool)!=VK_SUCCESS)return false;
    }
    const auto createPass=[&](VkRenderPass& handle,bool colour){
        const VkAttachmentDescription attachments[]{
            {0,VK_FORMAT_D32_SFLOAT,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,
             VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,
             VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
            {0,VK_FORMAT_B8G8R8A8_UNORM,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_CLEAR,VK_ATTACHMENT_STORE_OP_STORE,
             VK_ATTACHMENT_LOAD_OP_DONT_CARE,VK_ATTACHMENT_STORE_OP_DONT_CARE,
             VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        const VkAttachmentReference depth{0,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        // The shared fragment shader still writes location 0 after its alpha test.
        // Only the mirror needs storage for that output.
        const VkAttachmentReference rgb{colour?1u:VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.pDepthStencilAttachment=&depth;
        subpass.colorAttachmentCount=1;subpass.pColorAttachments=&rgb;
        constexpr auto writes=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT|
                              VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        constexpr auto access=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        const VkSubpassDependency deps[]{
            {VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|writes,writes,0,access,0},
            {0,VK_SUBPASS_EXTERNAL,writes,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,access,VK_ACCESS_SHADER_READ_BIT,0}};
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        info.attachmentCount=colour?2:1;info.pAttachments=attachments;info.subpassCount=1;info.pSubpasses=&subpass;
        info.dependencyCount=uint32_t(std::size(deps));info.pDependencies=deps;
        return dev->CreateRenderPass(dev->handle,&info,nullptr,&handle)==VK_SUCCESS;
    };
    if(state.shadows&&!state.pass&&!createPass(state.pass,false))return false;
    return !state.mirror||state.mirrorPass||createPass(state.mirrorPass,true);
}

void actorShadowLayout(Device* dev,VkPipelineLayout original,const VkPipelineLayoutCreateInfo& info){
    if(!dev->actorSun.enabled||info.setLayoutCount!=4||info.pNext||info.flags)return;
    std::lock_guard<std::mutex> guard(objectLock);
    if(!actorShadowResources(dev))return;
    const VkDescriptorSetLayout sets[]{info.pSetLayouts[0],info.pSetLayouts[1],info.pSetLayouts[2],
                                        info.pSetLayouts[3],dev->actorSun.constants};
    auto extended=info;
    extended.setLayoutCount=uint32_t(std::size(sets));extended.pSetLayouts=sets;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    if(dev->CreatePipelineLayout(dev->handle,&extended,nullptr,&layout)==VK_SUCCESS)
        dev->actorSun.layouts.emplace(original,layout);
}

void actorShadowVertex(Device* dev,VkShaderModule original,const nlvk::actor_spirv::Module& code,bool grass=false){
    if(!dev->actorSun.enabled)return;
    const auto make=[&](auto& store,const std::vector<uint32_t>& words){
        if(words.empty())return false;
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=words.size()*sizeof(uint32_t);info.pCode=words.data();
        VkShaderModule shader=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&info,nullptr,&shader)!=VK_SUCCESS)return false;
        return registerDerivedModule(dev,store,original,shader);
    };
    if(make(dev->actorSun.vertex,nlvk::actor_shadow_spirv::vertex(code,nullptr,grass))&&(dev->actorSun.shadows||dev->actorSun.mirror)){
        bool guardsProjection=false;
        const auto guarded=nlvk::actor_shadow_spirv::vertex(code,&guardsProjection,grass);
        if(guardsProjection)make(dev->actorSun.guardedVertex,guarded);
    }
}

// The AO replay, fog receiver and shadow caster must agree on both
// the colourless prepass and the alpha pass of a depth-writing ghost.
bool opaqueActorPipeline(const VkGraphicsPipelineCreateInfo& info){
    const auto* ds=info.pDepthStencilState;
    const auto* cb=info.pColorBlendState;
    if(!ds||!ds->depthTestEnable||!cb||cb->attachmentCount!=1||!cb->pAttachments)return false;
    const auto& rt=cb->pAttachments[0];
    return NorthlightActorDraw::surface(ds->depthWriteEnable!=0,rt.blendEnable!=0,rt.colorWriteMask)==NorthlightActorDraw::Surface::Opaque;
}

void registerGrassShadow(Device* dev,VkShaderModule original,const nlvk::actor_spirv::Module& code){
    constexpr unsigned needed=(1u<<1)|(1u<<2)|(1u<<11); // fade, texcoord0, draw index
    const bool vertex=code.entry(0);
    const auto mask=nlvk::stock_material::varyings(code,vertex?nlvk::actor_spirv::Output:nlvk::actor_spirv::Input);
    if((mask&needed)!=needed)return;
    if(vertex){actorShadowVertex(dev,original,code,true);return;}
    if(!code.drawRecords().variable)return;
    const auto routes=nlvk::stock_texture_spirv::analyze(code);
    if(routes.translated!=1||(routes.uvRoutes&15)!=2)return;
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize=sizeof stock_detail_shadow_frag_spv;info.pCode=stock_detail_shadow_frag_spv;
    VkShaderModule shader=VK_NULL_HANDLE;
    if(dev->CreateShaderModule(dev->handle,&info,nullptr,&shader)==VK_SUCCESS&&shader)
        registerDerivedModule(dev,dev->actorFragments,original,shader);
}

bool grassFadePipeline(const VkGraphicsPipelineCreateInfo& info){
    const auto* cb=info.pColorBlendState;
    if(!info.pDepthStencilState||!info.pDepthStencilState->depthTestEnable||
       !cb||cb->attachmentCount!=1||!cb->pAttachments)return false;
    const auto& rt=cb->pAttachments[0];
    return rt.blendEnable&&(rt.colorWriteMask&7)&&NorthlightDetailShadow::straightAlpha(true,
        rt.srcColorBlendFactor==VK_BLEND_FACTOR_SRC_ALPHA,rt.dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        rt.colorBlendOp==VK_BLEND_OP_ADD);
}

void actorShadowPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info,bool grass=false){
    const VkBool32 fade=grass&&grassFadePipeline(info);
    const VkSpecializationMapEntry entry{0,0,sizeof fade};
    const VkSpecializationInfo coverage{1,&entry,sizeof fade,&fade};
    if(!dev->actorSun.enabled||info.pNext||info.stageCount!=2||!info.renderPass||info.subpass||
       (info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)||!info.pRasterizationState||!info.pViewportState||
       !info.pMultisampleState||info.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT||
       (!fade&&!opaqueActorPipeline(info))||info.pDepthStencilState->stencilTestEnable||info.pDepthStencilState->depthBoundsTestEnable||
       !info.pDynamicState||info.pDynamicState->dynamicStateCount<2||info.pViewportState->viewportCount!=1||
       info.pViewportState->scissorCount!=1)return;
    const auto compare=info.pDepthStencilState->depthCompareOp;
    if(compare!=VK_COMPARE_OP_LESS&&compare!=VK_COMPARE_OP_LESS_OR_EQUAL)return;
    const auto* dynamic=info.pDynamicState->pDynamicStates;
    const auto* end=dynamic+info.pDynamicState->dynamicStateCount;
    if(std::find(dynamic,end,VK_DYNAMIC_STATE_VIEWPORT)==end||std::find(dynamic,end,VK_DYNAMIC_STATE_SCISSOR)==end||
       !std::all_of(dynamic,end,replayableDynamic))return;

    std::lock_guard<std::mutex> guard(objectLock);
    auto& state=dev->actorSun;
    const auto layout=state.layouts.find(info.layout);
    const auto shape=dev->passShapes.find(info.renderPass);
    if(layout==state.layouts.end()||shape==dev->passShapes.end()||!shape->second.simple||shape->second.depth<0)return;
    VkPipelineShaderStageCreateInfo stages[]{info.pStages[0],info.pStages[1]};
    VkPipelineShaderStageCreateInfo* vertexStage=nullptr;
    VkShaderModule guardedVertex=VK_NULL_HANDLE;
    bool multiDraw=false;
    for(auto& stage:stages){
        if(stage.pNext||std::strcmp(stage.pName,"main"))return;
        const auto originalClass=dev->moduleClasses.find(stage.module);
        if(originalClass==dev->moduleClasses.end()||(originalClass->second.value==nlvk::DrawClass::Detail)!=grass)return;
        if(grass&&stage.stage==VK_SHADER_STAGE_FRAGMENT_BIT)stage.pSpecializationInfo=&coverage;
        const auto& modules=stage.stage==VK_SHADER_STAGE_VERTEX_BIT?state.vertex:dev->actorFragments;
        const auto module=modules.find(stage.module);
        if(module==modules.end())return;
        if(stage.stage==VK_SHADER_STAGE_VERTEX_BIT){
            vertexStage=&stage;
            if(!grass)multiDraw=originalClass->second.actorMultiDraw;
            const auto guarded=state.guardedVertex.find(stage.module);
            if(guarded!=state.guardedVertex.end())guardedVertex=guarded->second;
        }
        stage.module=module->second;
    }
    auto depth=*info.pDepthStencilState;
    depth.depthCompareOp=VK_COMPARE_OP_LESS;
    depth.depthWriteEnable=VK_TRUE;
    auto raster=*info.pRasterizationState;
    raster.depthBiasEnable=VK_TRUE;
    raster.depthBiasConstantFactor=0.f;
    raster.depthBiasClamp=0.f;
    raster.depthBiasSlopeFactor=NorthlightActorShadowMap::slopeBias(false);
    std::vector<VkDynamicState> shadowDynamic(dynamic,end);
    if(grass){
        raster.cullMode=VK_CULL_MODE_NONE;
        std::erase(shadowDynamic,VK_DYNAMIC_STATE_CULL_MODE);
    }
    if(std::find(shadowDynamic.begin(),shadowDynamic.end(),VK_DYNAMIC_STATE_DEPTH_BIAS)==shadowDynamic.end())
        shadowDynamic.push_back(VK_DYNAMIC_STATE_DEPTH_BIAS);
    auto shadowDynamicInfo=*info.pDynamicState;
    shadowDynamicInfo.dynamicStateCount=uint32_t(shadowDynamic.size());
    shadowDynamicInfo.pDynamicStates=shadowDynamic.data();
    const VkPipelineColorBlendAttachmentState unused{};
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount=1;blend.pAttachments=&unused;
    auto variant=info;
    variant.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;variant.basePipelineHandle=VK_NULL_HANDLE;variant.basePipelineIndex=-1;
    variant.pStages=stages;variant.layout=layout->second;variant.renderPass=state.pass;
    variant.pDepthStencilState=&depth;variant.pColorBlendState=&blend;variant.pRasterizationState=&raster;
    variant.pDynamicState=&shadowDynamicInfo;
    const auto make=[&](){
        VkPipeline pipeline=VK_NULL_HANDLE;
        return dev->createNorthlightPipeline(variant,&pipeline)==VK_SUCCESS?pipeline:VK_NULL_HANDLE;
    };
    const auto makeGuarded=[&]()->VkPipeline{
        if(!guardedVertex||!vertexStage)return VK_NULL_HANDLE;
        const auto ordinary=vertexStage->module;
        vertexStage->module=guardedVertex;
        const auto pipeline=make();
        vertexStage->module=ordinary;
        return pipeline;
    };
    if(state.pass)if(const auto depthPipeline=make()){
        const auto indirect=makeGuarded();
        auto unculled=depthPipeline,unculledIndirect=indirect;
        const bool dynamicCull=std::find(shadowDynamic.begin(),shadowDynamic.end(),VK_DYNAMIC_STATE_CULL_MODE)!=shadowDynamic.end();
        if(dynamicCull||raster.cullMode!=VK_CULL_MODE_NONE){
            std::vector<VkDynamicState> kept;
            std::copy_if(shadowDynamic.begin(),shadowDynamic.end(),std::back_inserter(kept),[](VkDynamicState value){return value!=VK_DYNAMIC_STATE_CULL_MODE;});
            auto keptInfo=*info.pDynamicState;
            keptInfo.dynamicStateCount=uint32_t(kept.size());keptInfo.pDynamicStates=kept.data();
            const auto cullMode=raster.cullMode;
            raster.cullMode=VK_CULL_MODE_NONE;variant.pDynamicState=&keptInfo;
            unculled=make();
            unculledIndirect=indirect?makeGuarded():VK_NULL_HANDLE;
            raster.cullMode=cullMode;variant.pDynamicState=&shadowDynamicInfo;
        }
        bool rigid=false;
        if(info.pVertexInputState){
            std::vector<uint32_t> locations;
            for(uint32_t k=0;k<info.pVertexInputState->vertexAttributeDescriptionCount;++k)locations.push_back(info.pVertexInputState->pVertexAttributeDescriptions[k].location);
            rigid=nlvk::rigidVertexInputs(locations.data(),locations.size());
        }
        state.variants.emplace(original,nlvk::actor_shadow::Variant{depthPipeline,layout->second,indirect,rigid,multiDraw,unculled,unculledIndirect});
    }
    if(grass||!state.mirrorPass)return;
    raster=*info.pRasterizationState;
    variant.pDynamicState=info.pDynamicState;
    auto attachment=info.pColorBlendState->pAttachments[0];
    blend.pAttachments=&attachment;
    variant.renderPass=state.mirrorPass;
    if(const auto view=make())
        state.viewVariants.emplace(original,nlvk::actor_shadow::Variant{view,layout->second,makeGuarded()});
    // Replay preserves dynamic culling. Only a fixed front face can be inverted here.
    if(std::find(dynamic,end,VK_DYNAMIC_STATE_FRONT_FACE)==end){
        raster.frontFace=raster.frontFace==VK_FRONT_FACE_CLOCKWISE?VK_FRONT_FACE_COUNTER_CLOCKWISE:VK_FRONT_FACE_CLOCKWISE;
        if(const auto colourPipeline=make())
            state.mirrorVariants.emplace(original,nlvk::actor_shadow::Variant{colourPipeline,layout->second,makeGuarded()});
    }
}

template<class Map,class Key,class Destroy> void forgetActorShadow(Map& map,Key key,Destroy&& destroy){
    std::lock_guard<std::mutex> guard(objectLock);
    const auto found=map.find(key);
    if(found==map.end())return;
    destroy(found->second);
    map.erase(found);
}

void actorShadowDeviceGone(Device* dev){
    auto& state=dev->actorSun;
    const auto destroy=[&](VkPipeline pipeline){dev->DestroyPipeline(dev->handle,pipeline,nullptr);};
    for(const auto& item:state.variants)nlvk::actor_shadow::destroyPipelines(item.second,destroy);
    for(const auto& item:state.mirrorVariants)nlvk::actor_shadow::destroyPipelines(item.second,destroy);
    for(const auto& item:state.viewVariants)nlvk::actor_shadow::destroyPipelines(item.second,destroy);
    for(const auto& item:state.layouts)dev->DestroyPipelineLayout(dev->handle,item.second,nullptr);
    for(const auto layout:state.retiredLayouts)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    for(const auto& item:state.vertex)dev->DestroyShaderModule(dev->handle,item.second,nullptr);
    for(const auto& item:state.guardedVertex)dev->DestroyShaderModule(dev->handle,item.second,nullptr);
    dev->DestroyDescriptorPool(dev->handle,state.pool,nullptr);
    dev->DestroyDescriptorSetLayout(dev->handle,state.constants,nullptr);
    dev->DestroyRenderPass(dev->handle,state.pass,nullptr);
    dev->DestroyRenderPass(dev->handle,state.mirrorPass,nullptr);
}
