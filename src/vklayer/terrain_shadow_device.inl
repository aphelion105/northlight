// DisableOriginalTerrainShadows: a no-shadow twin of every terrain pipeline, bound in place of the original while
// terrainShadowHidden (decided once per frame in drawWorldEffects). Nothing exists with the Shadows family off.
std::atomic<bool> terrainShadowHidden{false};

void terrainShadowModule(Device* dev,const VkShaderModuleCreateInfo* info,VkShaderModule original,uint64_t hash){
    if(!shadowsFamilyOn())return;
    const nlvk::actor_spirv::Module code(info->pCode,info->codeSize/sizeof(uint32_t));
    if(!code.entry(4))return;
    auto result=nlvk::terrain_shadow::rewrite(code);
    if(result.status==nlvk::terrain_shadow::Status::Rewritten){
        VkShaderModuleCreateInfo derived{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        derived.codeSize=result.code.size()*sizeof(uint32_t);derived.pCode=result.code.data();
        VkShaderModule shader=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&derived,nullptr,&shader)==VK_SUCCESS){
            std::lock_guard<std::mutex> g(objectLock);
            dev->terrainShadowFragments.emplace(original,shader);
        }
        return;
    }
    bool first;
    {std::lock_guard<std::mutex> g(objectLock);first=dev->terrainShadowLogged.insert(hash).second;}
    if(first)logf("TERRAINSHADOW unrecognised module=%016llx status=%d",(unsigned long long)hash,int(result.status));
}

void terrainShadowPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info,uint32_t count){
    if(!shadowsFamilyOn()||!info.pStages)return;
    unsigned fragment=0;
    const StockSurfaceProgram* program=nullptr;
    if(const auto* weather=terrainWeatherStartup.load(std::memory_order_relaxed);weather&&count==1&&
       stockSurfaceFragment(dev,info,false,weather,fragment)==weather)
        program=weather==&terrainRain?&terrainRainNoShadow:&terrainSnowNoShadow;
    VkShaderModule derived=VK_NULL_HANDLE;
    uint64_t vertex=0,pixel=0;
    uint32_t index=~0u;
    {
        std::lock_guard<std::mutex> g(objectLock);
        for(uint32_t i=0;i<info.stageCount;++i){
            const auto m=dev->moduleClasses.find(info.pStages[i].module);
            if(m==dev->moduleClasses.end())continue;
            if(info.pStages[i].stage==VK_SHADER_STAGE_VERTEX_BIT)vertex=m->second.hash;
            if(info.pStages[i].stage==VK_SHADER_STAGE_FRAGMENT_BIT){
                pixel=m->second.hash;index=i;
                const auto f=dev->terrainShadowFragments.find(info.pStages[i].module);
                if(f!=dev->terrainShadowFragments.end())derived=f->second;
            }
        }
    }
    if(index==~0u)return;
    VkShaderModule temporary=VK_NULL_HANDLE;
    if(program){
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize=program->size;module.pCode=program->code;
        if(dev->CreateShaderModule(dev->handle,&module,nullptr,&temporary)!=VK_SUCCESS)return;
        derived=temporary;index=fragment;
    }
    if(!derived){
        bool first;
        {std::lock_guard<std::mutex> g(objectLock);first=dev->terrainShadowLogged.insert(vertex^(pixel*0x9e3779b97f4a7c15ull)).second;}
        if(first)logf("TERRAINSHADOW unrecognised vertex=%016llx fragment=%016llx",(unsigned long long)vertex,(unsigned long long)pixel);
        return;
    }
    std::vector<VkPipelineShaderStageCreateInfo> stages(info.pStages,info.pStages+info.stageCount);
    stages[index].module=derived;
    auto create=info;
    create.pStages=stages.data();
    create.flags&=~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);
    create.basePipelineHandle=VK_NULL_HANDLE;create.basePipelineIndex=-1;
    VkPipeline variant=VK_NULL_HANDLE;
    const VkResult result=dev->CreateGraphicsPipelines(dev->handle,VK_NULL_HANDLE,1,&create,nullptr,&variant);
    if(temporary)dev->DestroyShaderModule(dev->handle,temporary,nullptr);
    if(result!=VK_SUCCESS||!variant){
        if(variant)dev->DestroyPipeline(dev->handle,variant,nullptr);
        return;
    }
    {std::unique_lock<std::shared_mutex> w(classLock);dev->terrainShadowVariants[original]=variant;}
    logf("TERRAINSHADOW rewritten pipeline=%llx fragment=%016llx",hid(original),(unsigned long long)pixel);
}

// The pipeline to bind in place of `pipeline` this frame.
VkPipeline terrainShadowBound(Device* dev,VkPipeline pipeline){
    if(!terrainShadowHidden.load(std::memory_order_relaxed))return pipeline;
    std::shared_lock<std::shared_mutex> r(classLock);
    const auto found=dev->terrainShadowVariants.find(pipeline);
    return found==dev->terrainShadowVariants.end()?pipeline:found->second;
}

void terrainShadowForgetPipeline(Device* dev,VkPipeline pipeline){
    VkPipeline variant=VK_NULL_HANDLE;
    {
        std::unique_lock<std::shared_mutex> w(classLock);
        const auto found=dev->terrainShadowVariants.find(pipeline);
        if(found==dev->terrainShadowVariants.end())return;
        variant=found->second;dev->terrainShadowVariants.erase(found);
    }
    dev->DestroyPipeline(dev->handle,variant,nullptr);
}

void terrainShadowFree(Device* dev){
    for(const auto& entry:dev->terrainShadowVariants)dev->DestroyPipeline(dev->handle,entry.second,nullptr);
    for(const auto& entry:dev->terrainShadowFragments)dev->DestroyShaderModule(dev->handle,entry.second,nullptr);
    dev->terrainShadowVariants.clear();dev->terrainShadowFragments.clear();
}
