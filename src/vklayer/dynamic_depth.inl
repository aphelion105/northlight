struct DynamicDepthStage {
    std::string name;
    VkSpecializationInfo specialization{};
    std::vector<VkSpecializationMapEntry> entries;
    std::vector<unsigned char> data;
    std::shared_ptr<const std::vector<uint32_t>> code;
    ModuleClass classification;
    bool filteredActor=false;
};

struct DynamicDepthCopy {
    VkGraphicsPipelineCreateInfo info{};
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<DynamicDepthStage> stageData;
    VkPipelineVertexInputStateCreateInfo vertex{};
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    VkPipelineTessellationStateCreateInfo tessellation{};
    VkPipelineViewportStateCreateInfo viewport{};
    std::vector<VkViewport> viewports;
    std::vector<VkRect2D> scissors;
    VkPipelineRasterizationStateCreateInfo raster{};
    VkPipelineMultisampleStateCreateInfo multisample{};
    std::vector<VkSampleMask> sampleMask;
    VkPipelineDepthStencilStateCreateInfo depth{};
    VkPipelineColorBlendStateCreateInfo blend{};
    std::vector<VkPipelineColorBlendAttachmentState> attachments;
    VkPipelineDynamicStateCreateInfo dynamic{};
    std::vector<VkDynamicState> states;
    uint64_t layoutIdentity=0,passIdentity=0;
};

struct DynamicDepthPending {
    std::condition_variable ready;
    VkPipeline pipeline=VK_NULL_HANDLE;
    bool complete=false;
};

struct DynamicDepthRecord {
    uint32_t mask=0;
    bool writesMarks=false; // receiver mark bits, while its dynamic stencil test is on
    std::unique_ptr<DynamicDepthCopy> copy;
    bool retired=false;
    bool failureLogged=false;
    bool undefinedLogged=false;
    std::unordered_map<nlvk::DepthKey,std::shared_ptr<DynamicDepthPending>,nlvk::DepthKeyHash> keys;
    void retire(){
        retired=true;
        // Readers can abandon the copy now. Destruction still waits for the creator.
        for(const auto& entry:keys)if(!entry.second->complete)entry.second->ready.notify_all();
    }
};

template<class T>
const T* copyPipelineArray(std::vector<T>& into,const T* data,size_t count){
    if(!count)return nullptr;
    into.assign(data,data+count);
    return into.data();
}

template<class T>
bool copyPipelineState(T& into,const T*& state){
    if(!state)return true;
    if(state->pNext)return false;
    into=*state;
    state=&into;
    return true;
}

template<class RenderPassInfo>
void trackDynamicDepthPass(Device* dev,VkRenderPass handle,const RenderPassInfo& info){
    auto& registry=dev->dynamicDepth;
    DynamicDepthPass pass;
    pass.subpasses.reserve(info.subpassCount);
    for(uint32_t i=0;i<info.subpassCount;++i){
        const auto& subpass=info.pSubpasses[i];
        bool color=false;
        for(uint32_t j=0;j<subpass.colorAttachmentCount;++j)
            color|=subpass.pColorAttachments[j].attachment!=VK_ATTACHMENT_UNUSED;
        pass.subpasses.push_back({color,subpass.pDepthStencilAttachment&&
            subpass.pDepthStencilAttachment->attachment!=VK_ATTACHMENT_UNUSED});
    }
    std::unique_lock<std::shared_mutex> guard(registry.objects);
    pass.identity=++registry.nextIdentity;
    registry.passes.insert_or_assign(handle,std::move(pass));
}

std::unique_ptr<DynamicDepthCopy> copyDynamicDepthInfo(Device* dev,const VkGraphicsPipelineCreateInfo& info,
                                                       uint32_t mask,const char*& why,bool lifetimeHeld=false){
    why="unsupported pipeline shape";
    if(info.pNext||(info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)||!info.stageCount)return {};
    auto& registry=dev->dynamicDepth;
    std::shared_lock<std::shared_mutex> lifetime(registry.objects,std::defer_lock);
    if(!lifetimeHeld)lifetime.lock(); // Dynamic clone registration already pins these objects.
    const auto layout=registry.layouts.find(info.layout);
    const auto pass=registry.passes.find(info.renderPass);
    if(layout==registry.layouts.end()||pass==registry.passes.end()||info.subpass>=pass->second.subpasses.size()){
        why="pipeline layout or render pass unavailable";
        return {};
    }
    const auto& subpass=pass->second.subpasses[info.subpass];
    auto copy=std::make_unique<DynamicDepthCopy>();
    auto& ci=copy->info;
    ci=info;
    copy->layoutIdentity=layout->second;
    copy->passIdentity=pass->second.identity;
    if(!copyPipelineState(copy->dynamic,ci.pDynamicState))return {};
    const auto& dynamic=copy->dynamic;
    const auto has=[&](VkDynamicState state){
        return std::find(dynamic.pDynamicStates,dynamic.pDynamicStates+dynamic.dynamicStateCount,state)!=
            dynamic.pDynamicStates+dynamic.dynamicStateCount;
    };
    if(has(VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT)||has(VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT)){
        why="dynamic viewport or scissor count";
        return {};
    }
    for(uint32_t i=0;i<dynamic.dynamicStateCount;++i){
        const auto state=dynamic.pDynamicStates[i];
        if(!nlvk::dynamicDepthBit(state)&&!replayableDynamic(state)){
            why="unsupported dynamic state";
            return {};
        }
    }
    if(!copyPipelineState(copy->raster,ci.pRasterizationState)||!ci.pRasterizationState||
       copy->raster.rasterizerDiscardEnable||!subpass.depthStencil){
        why="depth and stencil state unused or indeterminate";
        return {};
    }
    if(!subpass.color)ci.pColorBlendState=nullptr;
    bool hasVertex=false,hasTessellation=false;
    for(uint32_t i=0;i<ci.stageCount;++i){
        hasVertex|=ci.pStages[i].stage==VK_SHADER_STAGE_VERTEX_BIT;
        hasTessellation|=ci.pStages[i].stage==VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
    }
    if(!hasVertex)return {};
    if(!hasTessellation)ci.pTessellationState=nullptr;
    if(!copyPipelineState(copy->vertex,ci.pVertexInputState)||
       !copyPipelineState(copy->assembly,ci.pInputAssemblyState)||
       !copyPipelineState(copy->tessellation,ci.pTessellationState)||
       !copyPipelineState(copy->viewport,ci.pViewportState)||
       !copyPipelineState(copy->multisample,ci.pMultisampleState)||
       !copyPipelineState(copy->depth,ci.pDepthStencilState)||
       !copyPipelineState(copy->blend,ci.pColorBlendState))return {};
    if(!ci.pDepthStencilState){
        constexpr uint32_t required=nlvk::DepthTest|nlvk::DepthWrite|nlvk::DepthCompare|nlvk::StencilTest|nlvk::StencilOps;
        if((mask&required)!=required||
           (dev->depthBoundsFeature&&(!(mask&nlvk::DepthBoundsTest)||!has(VK_DYNAMIC_STATE_DEPTH_BOUNDS)))||
           !has(VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK)||!has(VK_DYNAMIC_STATE_STENCIL_WRITE_MASK)||
           !has(VK_DYNAMIC_STATE_STENCIL_REFERENCE)){
            why="missing fixed depth or stencil state";
            return {};
        }
        copy->depth.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        copy->depth.depthCompareOp=VK_COMPARE_OP_ALWAYS;
        copy->depth.maxDepthBounds=1;
        ci.pDepthStencilState=&copy->depth;
    }
    auto& vi=copy->vertex;
    vi.pVertexBindingDescriptions=copyPipelineArray(copy->bindings,vi.pVertexBindingDescriptions,vi.vertexBindingDescriptionCount);
    vi.pVertexAttributeDescriptions=copyPipelineArray(copy->attributes,vi.pVertexAttributeDescriptions,vi.vertexAttributeDescriptionCount);
    auto& vp=copy->viewport;
    vp.pViewports=has(VK_DYNAMIC_STATE_VIEWPORT)?nullptr:copyPipelineArray(copy->viewports,vp.pViewports,vp.viewportCount);
    vp.pScissors=has(VK_DYNAMIC_STATE_SCISSOR)?nullptr:copyPipelineArray(copy->scissors,vp.pScissors,vp.scissorCount);
    auto& ms=copy->multisample;
    if(ms.pSampleMask)ms.pSampleMask=copyPipelineArray(copy->sampleMask,ms.pSampleMask,(uint32_t(ms.rasterizationSamples)+31)/32);
    auto& cb=copy->blend;
    cb.pAttachments=copyPipelineArray(copy->attachments,cb.pAttachments,cb.attachmentCount);
    copy->states=nlvk::withoutDepth(info.pDynamicState);
    copy->dynamic.dynamicStateCount=uint32_t(copy->states.size());
    copy->dynamic.pDynamicStates=copy->states.empty()?nullptr:copy->states.data();
    ci.pStages=copyPipelineArray(copy->stages,ci.pStages,ci.stageCount);
    copy->stageData.resize(ci.stageCount);
    std::lock_guard<std::mutex> objects(objectLock);
    for(uint32_t i=0;i<ci.stageCount;++i){
        auto& stage=copy->stages[i];
        auto& data=copy->stageData[i];
        if(stage.pNext)return {};
        const auto code=registry.shaders.find(stage.module);
        const auto classification=dev->moduleClasses.find(stage.module);
        if(code==registry.shaders.end()||classification==dev->moduleClasses.end()){
            why="shader code or classification unavailable";
            return {};
        }
        data.code=code->second;
        data.classification=classification->second;
        data.filteredActor=dev->actorFragments.count(stage.module)!=0;
        data.name=stage.pName;
        stage.pName=data.name.c_str();
        stage.module=VK_NULL_HANDLE;
        if(const auto* spec=stage.pSpecializationInfo){
            data.specialization=*spec;
            data.specialization.pMapEntries=copyPipelineArray(data.entries,spec->pMapEntries,spec->mapEntryCount);
            data.specialization.pData=copyPipelineArray(data.data,static_cast<const unsigned char*>(spec->pData),spec->dataSize);
            stage.pSpecializationInfo=&data.specialization;
        }
    }
    return copy;
}

void registerDynamicDepthPipeline(Device* dev,VkPipeline pipeline,const VkGraphicsPipelineCreateInfo& info,uint32_t mask){
    auto& registry=dev->dynamicDepth;
    auto record=std::make_shared<DynamicDepthRecord>();
    record->mask=mask;
    if(!(info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)&&info.pRasterizationState){
        const bool dynamicDiscard=nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE);
        std::shared_lock<std::shared_mutex> guard(registry.objects);
        const auto pass=registry.passes.find(info.renderPass);
        if((dynamicDiscard||!info.pRasterizationState->rasterizerDiscardEnable)&&
           pass!=registry.passes.end()&&info.subpass<pass->second.subpasses.size()&&
           pass->second.subpasses[info.subpass].depthStencil){
            receivermarks::checkClientWriter(dev,pipeline,info);
            record->writesMarks=(mask&nlvk::StencilTest)&&receivermarks::canWriteMarks(info);
        }
    }
    const char* why=nullptr;
    record->copy=copyDynamicDepthInfo(dev,info,mask,why);
    if(!record->copy)logf("DYNDEPTH unsupported pipeline=%llx why=%s",hid(pipeline),why);
    std::lock_guard<std::mutex> guard(registry.lock);
    registry.pipelines.emplace(pipeline,std::move(record));
}

VkPipeline createDynamicDepthCopy(Device* dev,const DynamicDepthCopy& copy,const nlvk::DepthKey& key,
                                 const char*& why,bool& actorMaskAvailable){
    auto& registry=dev->dynamicDepth;
    std::shared_lock<std::shared_mutex> lifetime(registry.objects);
    const auto layout=registry.layouts.find(copy.info.layout);
    const auto pass=registry.passes.find(copy.info.renderPass);
    if(layout==registry.layouts.end()||layout->second!=copy.layoutIdentity||
       pass==registry.passes.end()||pass->second.identity!=copy.passIdentity){
        why="pipeline layout or render pass was destroyed";
        return VK_NULL_HANDLE;
    }
    auto info=copy.info;
    auto stages=copy.stages;
    info.pStages=stages.data();
    const auto depth=nlvk::bakeDepthKey(copy.depth,key);
    info.pDepthStencilState=&depth;
    info.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    info.basePipelineHandle=VK_NULL_HANDLE;
    info.basePipelineIndex=-1;
    // Registration can allocate after a handle is created. Own only the stages
    // already replaced, since the remaining handles belong to the application.
    struct Resources {
        Device* dev;
        std::vector<VkPipelineShaderStageCreateInfo>& stages;
        size_t modules=0;
        VkPipeline pipeline=VK_NULL_HANDLE;
        bool registering=false;
        ~Resources(){
            if(pipeline){
                if(registering)destroyGraphicsPipeline(dev,pipeline,nullptr);
                else dev->DestroyPipeline(dev->handle,pipeline,nullptr);
            }
            for(size_t i=0;i<modules;++i)destroyShaderModule(dev,stages[i].module,nullptr);
        }
    } resources{dev,stages};
    for(size_t available=0;available<stages.size();++available){
        const auto& stage=copy.stageData[available];
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.pCode=stage.code->data();
        module.codeSize=stage.code->size()*sizeof(uint32_t);
        auto& handle=stages[available].module;
        if(dev->CreateShaderModule(dev->handle,&module,nullptr,&handle)!=VK_SUCCESS||!handle){
            why="shader module creation failed";
            return VK_NULL_HANDLE;
        }
        ++resources.modules;
        registerShaderModule(dev,&module,handle,&stage.classification);
        if(stage.filteredActor){
            std::lock_guard<std::mutex> objects(objectLock);
            actorMaskAvailable&=dev->actorFragments.count(handle)!=0;
        }
    }
    const auto result=createStockSurfaceReplacement(dev,dev->northlightPipelineCache,info,nullptr,&resources.pipeline)?
        VK_SUCCESS:dev->createNorthlightPipeline(info,&resources.pipeline);
    if(result!=VK_SUCCESS||!resources.pipeline){
        why="pipeline creation failed";
        return VK_NULL_HANDLE;
    }
    resources.registering=true;
    const auto clone=resources.pipeline;
    registerGraphicsPipelines(dev,1,&info,&clone,true,actorMaskAvailable);
    resources.pipeline=VK_NULL_HANDLE;
    return clone;
}

[[maybe_unused]] VkPipeline dynamicDepthClone(Device* dev,VkPipeline original,const nlvk::DepthKey& key){
    auto& registry=dev->dynamicDepth;
    std::unique_lock<std::mutex> lock(registry.lock);
    const auto found=registry.pipelines.find(original);
    if(found==registry.pipelines.end()||found->second->retired||!found->second->copy)return VK_NULL_HANDLE;
    const auto record=found->second;
    const auto existing=record->keys.find(key);
    if(existing!=record->keys.end()){
        const auto pending=existing->second;
        pending->ready.wait(lock,[&]{return pending->complete||record->retired;});
        return record->retired?VK_NULL_HANDLE:pending->pipeline;
    }
    std::shared_ptr<DynamicDepthPending> pending;
    try{
        pending=std::make_shared<DynamicDepthPending>();
        record->keys.emplace(key,pending);
    }catch(const std::exception&){return VK_NULL_HANDLE;}
    lock.unlock();

    const auto started=std::chrono::steady_clock::now();
    const char* why=nullptr;
    bool actorMaskAvailable=true;
    VkPipeline clone=VK_NULL_HANDLE;
    try{
        clone=createDynamicDepthCopy(dev,*record->copy,key,why,actorMaskAvailable);
    }catch(...){
        // All requests for this key must observe the same terminal failure.
        why="exception creating pipeline copy";
    }
    const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();

    lock.lock();
    if(record->retired&&clone){
        lock.unlock();
        destroyGraphicsPipeline(dev,clone,nullptr);
        lock.lock();
    }
    if(!record->retired)pending->pipeline=clone;
    pending->complete=true;
    pending->ready.notify_all();
    if(!record->retired){
        if(clone){
            if(++registry.clones<=64)
                logf("DYNDEPTH clone P=%llx key=%u/%u/op%d/bounds%u/stencil%u/%d,%d,%d,%d/%d,%d,%d,%d clone=%llx ms=%.3f",
                     hid(original),key.depthTest,key.depthWrite,int(key.compare),key.depthBoundsTest,key.stencilTest,
                     int(key.front.fail),int(key.front.pass),int(key.front.depthFail),int(key.front.compare),
                     int(key.back.fail),int(key.back.pass),int(key.back.depthFail),int(key.back.compare),hid(clone),ms);
        }else{
            ++registry.failed;
        }
        if((!clone||!actorMaskAvailable)&&!record->failureLogged){
            logf("DYNDEPTH unsupported pipeline=%llx why=%s",hid(original),why?why:"filtered actor shader unavailable");
            record->failureLogged=true;
        }
        registry.worstMs=std::max(registry.worstMs,ms);
        const auto attempts=registry.clones+registry.failed;
        if(attempts==1||attempts%64==0)
            logf("DYNDEPTH stats pipelines=%zu clones=%u failed=%u worstMs=%.3f",
                 registry.pipelines.size(),registry.clones,registry.failed,registry.worstMs);
    }
    return pending->pipeline;
}

void destroyDynamicDepthRecord(Device* dev,const std::shared_ptr<DynamicDepthRecord>& record){
    for(const auto& entry:record->keys){
        const auto& pending=entry.second;
        std::unique_lock<std::mutex> lock(dev->dynamicDepth.lock);
        pending->ready.wait(lock,[&]{return pending->complete;});
        const auto pipeline=pending->pipeline;
        lock.unlock();
        if(pipeline)destroyGraphicsPipeline(dev,pipeline,nullptr);
    }
}

void retireDynamicDepthPipeline(Device* dev,VkPipeline pipeline){
    auto& registry=dev->dynamicDepth;
    std::unique_lock<std::mutex> lock(registry.lock);
    auto node=registry.pipelines.extract(pipeline);
    if(node.empty())return;
    node.mapped()->retire();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Destroy the application's handles normally and leave the layer's copies for the device drain.
    if(std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_DRAIN")){
        for(const auto& [key,pending]:node.mapped()->keys){
            if(!pending->complete||!pending->pipeline)continue;
            node.key()=pending->pipeline;
            registry.pipelines.insert(std::move(node));
            logf("DYNDEPTH fixture deferred copies for device drain P=%llx",hid(pipeline));
            return;
        }
    }
#endif
    lock.unlock();
    // Effect draws are submitted with the game draws that reference this pipeline.
    destroyDynamicDepthRecord(dev,node.mapped());
}

void drainDynamicDepth(Device* dev){
    auto& registry=dev->dynamicDepth;
    decltype(registry.pipelines) retired;
    {
        std::lock_guard<std::mutex> lock(registry.lock);
        retired.swap(registry.pipelines);
        for(auto& entry:retired)entry.second->retire();
    }
    for(const auto& entry:retired)destroyDynamicDepthRecord(dev,entry.second);
    if(registry.clones||registry.failed)
        logf("DYNDEPTH stats pipelines=0 clones=%u failed=%u worstMs=%.3f",registry.clones,registry.failed,registry.worstMs);
}

// All six fields belong to the fragment output state. A pipeline with no depth/stencil
// attachment or with rasterization discarded leaves the previous values alone.
constexpr uint32_t FixedStencilReference=1u<<6;
void rememberStaticDepth(Device* dev,uint32_t count,const VkGraphicsPipelineCreateInfo* infos,const VkPipeline* outputs,
                         std::vector<nlvk::BoundaryPipeline>& metadata){
    auto& registry=dev->dynamicDepth;
    std::shared_lock<std::shared_mutex> lifetime(registry.objects);
    std::lock_guard<std::mutex> lock(registry.lock);
    constexpr uint32_t all=nlvk::DepthTest|nlvk::DepthWrite|nlvk::DepthCompare|
        nlvk::DepthBoundsTest|nlvk::StencilTest|nlvk::StencilOps;
    for(uint32_t i=0;i<count;++i){
        if(!outputs[i])continue;
        const auto& info=infos[i];
        const auto pass=registry.passes.find(info.renderPass);
        if(!info.pRasterizationState||info.pRasterizationState->rasterizerDiscardEnable||
           (info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR)||
           pass==registry.passes.end()||info.subpass>=pass->second.subpasses.size()||
           !pass->second.subpasses[info.subpass].depthStencil)continue;
        uint32_t fixed=all&~nlvk::dynamicDepthMask(info.pDynamicState);
        const auto* states=info.pDynamicState;
        bool dynamicReference=false;
        if(states)for(uint32_t j=0;j<states->dynamicStateCount;++j)
            dynamicReference|=states->pDynamicStates[j]==VK_DYNAMIC_STATE_STENCIL_REFERENCE;
        if(!dynamicReference)fixed|=FixedStencilReference;
        metadata[i].capture(info,fixed);
        registry.staticDepth.emplace(outputs[i],metadata[i]);
    }
}

template<class Update>
void changeDepthBinding(Device* dev,VkCommandBuffer cb,Update update){
    auto& registry=dev->dynamicDepth;
    std::lock_guard<std::mutex> lock(registry.commandLock);
    const auto command=registry.commands.find(cb);
    if(command!=registry.commands.end())update(command->second.binding);
}

template<class Update>
void updateDynamicDepth(Device* dev,VkCommandBuffer cb,Update update){
    changeDepthBinding(dev,cb,[&](DynamicDepthBinding& binding){update(binding.values);});
}

void clearDynamicDepth(Device* dev,VkCommandBuffer cb){
    changeDepthBinding(dev,cb,[](DynamicDepthBinding& binding){binding={};});
}

void resetDynamicDepthPool(Device* dev,VkCommandPool pool,bool destroy){
    auto& registry=dev->dynamicDepth;
    std::lock_guard<std::mutex> lock(registry.commandLock);
    if(destroy){
        for(auto it=registry.commands.begin();it!=registry.commands.end();){
            if(it->second.pool==pool)it=registry.commands.erase(it);
            else ++it;
        }
        return;
    }
    for(auto& [cb,command]:registry.commands)if(command.pool==pool)command.binding={};
}

bool bindDynamicDepth(Device* dev,VkCommandBuffer cb,VkPipeline game,VkPipeline live,ReplayList* list){
    auto& registry=dev->dynamicDepth;
    uint32_t fixed=0;
    bool dynamic=false;
    {
        std::lock_guard<std::mutex> lock(registry.lock);
        const auto found=registry.staticDepth.find(game);
        if(found!=registry.staticDepth.end())fixed=found->second.fixed;
        if(list){
            list->stencilPipelineKnown=found!=registry.staticDepth.end();
            list->boundaryPipeline=found!=registry.staticDepth.end()?found->second:nlvk::BoundaryPipeline{};
            if(!list->boundaryPipeline.dynamicViewport)list->boundaryViewport={};
        }
        dynamic=registry.pipelines.count(game)!=0;
    }
    changeDepthBinding(dev,cb,[&](DynamicDepthBinding& binding){
        binding.game=game;
        binding.live=live;
        binding.values.valid&=~fixed;
        if(fixed&nlvk::StencilOps)binding.values.frontValid=binding.values.backValid=false;
        if(fixed&FixedStencilReference){binding.frontReference.reset();binding.backReference.reset();}
    });
    return dynamic;
}

DynamicDepthBinding dynamicDepthBinding(Device* dev,VkCommandBuffer cb){
    DynamicDepthBinding result;
    changeDepthBinding(dev,cb,[&](const DynamicDepthBinding& binding){result=binding;});
    return result;
}

std::shared_ptr<DynamicDepthRecord> dynamicDepthRecord(Device* dev,VkPipeline game){
    auto& registry=dev->dynamicDepth;
    std::lock_guard<std::mutex> lock(registry.lock);
    const auto found=registry.pipelines.find(game);
    return found==registry.pipelines.end()?nullptr:found->second;
}

VkPipeline effectDepthPipeline(Device* dev,VkCommandBuffer cb,const DynamicDepthBinding& binding){
    const auto pipeline=dynamicDepthRecord(dev,binding.game);
    if(!pipeline)return binding.game;
    if(pipeline->writesMarks&&(binding.values.valid&nlvk::StencilTest)&&binding.values.stencilTest)receivermarks::drawWithStencil(dev,binding.game);
    if(!pipeline->copy)return VK_NULL_HANDLE;
    const auto key=nlvk::resolveDepthKey(pipeline->copy->depth,pipeline->mask,binding.values,dev->depthBoundsFeature);
    if(!key){
        std::lock_guard<std::mutex> lock(dev->dynamicDepth.lock);
        if(!pipeline->undefinedLogged){
            logf("DYNDEPTH undefined pipeline=%llx mask=%x valid=%x",hid(binding.game),pipeline->mask,binding.values.valid);
            pipeline->undefinedLogged=true;
        }
        return VK_NULL_HANDLE;
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_DYNAMIC_DEPTH_NO_COPY"))return VK_NULL_HANDLE;
#endif
    const auto effect=dynamicDepthClone(dev,binding.game,*key);
    if(effect&&capturing.load(std::memory_order_relaxed))
        record(cb,fmt("PIPELINE %llx (dyndepth of %llx key=%u/%u/op%d/bounds%u/stencil%u)",hid(effect),hid(binding.game),
                      key->depthTest,key->depthWrite,int(key->compare),key->depthBoundsTest,key->stencilTest));
    return effect;
}

void restoreDynamicDepth(Device* dev,VkCommandBuffer cb){
    const auto binding=dynamicDepthBinding(dev,cb);
    // The application tracker already drops values overwritten by a static bind.
    // Values omitted by the last game pipeline may still be needed by a later draw.
    const auto& state=binding.values;
    const auto valid=state.valid;
#define NL_RESTORE_DEPTH(bit,cmd,field) \
    if(valid&nlvk::bit)(dev->cmd?dev->cmd:dev->cmd##EXT)(cb,state.field)
    NL_RESTORE_DEPTH(DepthTest,CmdSetDepthTestEnable,depthTest);
    NL_RESTORE_DEPTH(DepthWrite,CmdSetDepthWriteEnable,depthWrite);
    NL_RESTORE_DEPTH(DepthCompare,CmdSetDepthCompareOp,compare);
    NL_RESTORE_DEPTH(DepthBoundsTest,CmdSetDepthBoundsTestEnable,depthBoundsTest);
    NL_RESTORE_DEPTH(StencilTest,CmdSetStencilTestEnable,stencilTest);
#undef NL_RESTORE_DEPTH
    const auto set=dev->CmdSetStencilOp?dev->CmdSetStencilOp:dev->CmdSetStencilOpEXT;
    if(state.frontValid)set(cb,VK_STENCIL_FACE_FRONT_BIT,state.front.fail,state.front.pass,state.front.depthFail,state.front.compare);
    if(state.backValid)set(cb,VK_STENCIL_FACE_BACK_BIT,state.back.fail,state.back.pass,state.back.depthFail,state.back.compare);
    if(binding.frontReference)dev->CmdSetStencilReference(cb,VK_STENCIL_FACE_FRONT_BIT,*binding.frontReference);
    if(binding.backReference)dev->CmdSetStencilReference(cb,VK_STENCIL_FACE_BACK_BIT,*binding.backReference);
}

void restoreEffectBind(Device* dev,VkCommandBuffer cb,VkPipeline fallback){
    const auto binding=dynamicDepthBinding(dev,cb);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,binding.live?binding.live:fallback);
    restoreDynamicDepth(dev,cb);
}
