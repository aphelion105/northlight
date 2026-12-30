using TerrainAutoSample = NorthlightX64World::StockPrecipitationSample;
using TerrainAutoRecording = TerrainWeatherAutoState::Recording;

bool stockFrameStorage(){
    return stockMaterialsStartup||terrainWeatherAuto.load(std::memory_order_relaxed);
}

uint32_t deviceMemoryType(Device*,uint32_t,VkMemoryPropertyFlags);

void freeTerrainAutoStorage(Device* dev){
    auto& state=dev->terrainAuto;
    const VkDevice device=dev->handle;
    if(state.mapped)dev->UnmapMemory(device,state.memory);
    if(state.pool)dev->DestroyDescriptorPool(device,state.pool,nullptr);
    if(state.regs)dev->DestroyBuffer(device,state.regs,nullptr);
    if(state.memory)dev->FreeMemory(device,state.memory,nullptr);
    if(state.setLayout)dev->DestroyDescriptorSetLayout(device,state.setLayout,nullptr);
    state.mapped=nullptr;state.pool=VK_NULL_HANDLE;state.regs=VK_NULL_HANDLE;
    state.memory=VK_NULL_HANDLE;state.setLayout=VK_NULL_HANDLE;state.set=VK_NULL_HANDLE;
}

bool createTerrainAutoStorage(Device* dev){
    auto& state=dev->terrainAuto;
    const VkDevice device=dev->handle;
    const VkDescriptorType type=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    VkShaderStageFlags stages=VK_SHADER_STAGE_FRAGMENT_BIT;
    if(dev->wallTessellation&&stockGeometryKinds)
        stages|=VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT|VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
    const VkDescriptorSetLayoutBinding binding{0,type,1,stages,nullptr};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount=1;layout.pBindings=&binding;
    if(dev->CreateDescriptorSetLayout(device,&layout,nullptr,&state.setLayout)!=VK_SUCCESS)return false;
    VkDescriptorPoolSize size{type,1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&size;
    if(dev->CreateDescriptorPool(device,&pool,nullptr,&state.pool)!=VK_SUCCESS)return false;
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set.descriptorPool=state.pool;set.descriptorSetCount=1;set.pSetLayouts=&state.setLayout;
    if(dev->AllocateDescriptorSets(device,&set,&state.set)!=VK_SUCCESS)return false;

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    buffer.size=state.alignment*TerrainWeatherAutoState::Capacity;
    if(dev->CreateBuffer(device,&buffer,nullptr,&state.regs)!=VK_SUCCESS)return false;
    VkMemoryRequirements requirements{};
    dev->GetBufferMemoryRequirements(device,state.regs,&requirements);
    constexpr auto coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mem.allocationSize=requirements.size;mem.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,coherent);
    void* mapped=nullptr;
    if(mem.memoryTypeIndex==~0u||dev->AllocateMemory(device,&mem,nullptr,&state.memory)!=VK_SUCCESS||
       dev->BindBufferMemory(device,state.regs,state.memory,0)!=VK_SUCCESS||
       dev->MapMemory(device,state.memory,0,VK_WHOLE_SIZE,0,&mapped)!=VK_SUCCESS)return false;
    state.mapped=static_cast<unsigned char*>(mapped);
    const VkDescriptorBufferInfo row{state.regs,0,sizeof(nlvk::stock_material::Frame)};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=state.set;write.descriptorCount=1;write.descriptorType=type;write.pBufferInfo=&row;
    dev->UpdateDescriptorSets(device,1,&write,0,nullptr);
    return true;
}

void terrainAutoLayout(Device* dev,VkPipelineLayout original,const VkPipelineLayoutCreateInfo& info){
    if(!stockFrameStorage()||!dev->terrainAuto.alignment||info.pNext||info.flags||
       info.setLayoutCount!=4||info.pushConstantRangeCount!=1||
       info.pPushConstantRanges[0].offset!=0||info.pPushConstantRanges[0].size!=128)return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    if(!state.tried){
        state.tried=true;
        state.viable=createTerrainAutoStorage(dev);
        if(!state.viable)freeTerrainAutoStorage(dev);
    }
    if(!state.viable)return;
    const VkDescriptorSetLayout layouts[]={info.pSetLayouts[0],info.pSetLayouts[1],info.pSetLayouts[2],info.pSetLayouts[3],state.setLayout};
    auto child=info;
    child.setLayoutCount=5;child.pSetLayouts=layouts;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    if(dev->CreatePipelineLayout(dev->handle,&child,nullptr,&layout)==VK_SUCCESS)state.layouts.emplace(original,layout);
}

void terrainAutoForgetLayout(Device* dev,VkPipelineLayout original){
    if(!stockFrameStorage())return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto found=state.layouts.find(original);
    if(found==state.layouts.end())return;
    // Recorded variants and descriptor binds can keep using the compatible layout.
    state.retiredLayouts.push_back(found->second);
    state.layouts.erase(found);
}

void terrainAutoPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    if(!terrainWeatherAuto.load(std::memory_order_relaxed))return;
    unsigned fragment=0;
    if(stockSurfaceFragment(dev,info,false,&terrainAuto,fragment)!=&terrainAuto)return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto layout=state.layouts.find(info.layout);
    if(layout==state.layouts.end())return;
    VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module.codeSize=terrainAuto.size;module.pCode=terrainAuto.code;
    VkShaderModule shader=VK_NULL_HANDLE;
    if(dev->CreateShaderModule(dev->handle,&module,nullptr,&shader)!=VK_SUCCESS)return;
    VkPipelineShaderStageCreateInfo stages[]={info.pStages[0],info.pStages[1]};
    stages[fragment].module=shader;
    auto create=info;
    create.layout=layout->second;create.pStages=stages;
    VkPipeline variant=VK_NULL_HANDLE;
    const auto result=dev->createNorthlightPipeline(create,&variant);
    dev->DestroyShaderModule(dev->handle,shader,nullptr);
    if(result!=VK_SUCCESS||!variant){
        if(variant)dev->DestroyPipeline(dev->handle,variant,nullptr);
        return;
    }
    // DisableOriginalTerrainShadows twin of the wet variant, same layout; terrainAutoDraw picks it while hidden.
    VkPipeline noShadow=VK_NULL_HANDLE;
    if(shadowsFamilyOn()){
        VkShaderModuleCreateInfo twin{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        twin.codeSize=terrainAutoNoShadow.size;twin.pCode=terrainAutoNoShadow.code;
        VkShaderModule twinShader=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&twin,nullptr,&twinShader)==VK_SUCCESS){
            stages[fragment].module=twinShader;
            if(dev->createNorthlightPipeline(create,&noShadow)!=VK_SUCCESS&&noShadow){
                dev->DestroyPipeline(dev->handle,noShadow,nullptr);noShadow=VK_NULL_HANDLE;
            }
            dev->DestroyShaderModule(dev->handle,twinShader,nullptr);
        }
    }
    state.variants.emplace(original,TerrainWeatherAutoState::Variant{original,variant,layout->second,noShadow});
}

// A compatible set-4 layout extends the stock ABI. Build against the actual
// pixel module, including a twin without baked terrain shadows when needed.
void stockMaterialPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    if(!stockMaterialsStartup)return;
    auto& state=dev->terrainAuto;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(state.lock);
        const auto found=state.layouts.find(info.layout);
        if(found==state.layouts.end())return;
        layout=found->second;
    }
    ModuleClass pixel;
    bool wall=false;
    unsigned fragment=0;
    stockSurfaceFragment(dev,info,false,nullptr,fragment,&wall,&pixel);
    if(!pixel.material||!pixel.words)return;
    const auto kind=pixel.material.kind;
    const StockPatchPlan plan=stockPatchPlan(dev,pixel,info);
    const auto build=[&](const std::vector<uint32_t>& source,bool& patch)->VkPipeline{
        std::vector<uint32_t> result;
        using namespace nlvk::stock_material;
        const bool ok=kind==Model?fold(source.data(),source.size(),ModelDonor_spv,pixel.material,result):
                                  fold(source.data(),source.size(),SurfaceDonor_spv,pixel.material,result);
        if(!ok)return VK_NULL_HANDLE;
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize=result.size()*sizeof(uint32_t);module.pCode=result.data();
        VkShaderModule shader=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&module,nullptr,&shader)!=VK_SUCCESS)return VK_NULL_HANDLE;
        VkPipelineShaderStageCreateInfo stages[]={info.pStages[0],info.pStages[1]};
        stages[fragment].module=shader;
        auto create=info;
        create.layout=layout;create.pStages=stages;
        VkPipeline pipeline=VK_NULL_HANDLE;
        if(plan.program){
            pipeline=stockPatchPipeline(dev,plan,create);
            patch=pipeline!=VK_NULL_HANDLE;
        }
        if(!pipeline&&(!wall||!createWallPipeline(dev,VK_NULL_HANDLE,create,nullptr,&pipeline))){
            if(dev->createNorthlightPipeline(create,&pipeline)!=VK_SUCCESS&&pipeline){
                dev->DestroyPipeline(dev->handle,pipeline,nullptr);
                pipeline=VK_NULL_HANDLE;
            }
        }
        dev->DestroyShaderModule(dev->handle,shader,nullptr);
        return pipeline;
    };
    TerrainWeatherAutoState::Material entry;
    entry.kind=kind;entry.layout=layout;
    entry.dynamicTopology=plan.dynamicTopology;
    entry.pipeline=build(*pixel.words,entry.patch);
    if(!entry.pipeline)return;
    if(kind==nlvk::stock_material::Terrain&&shadowsFamilyOn()){
        const nlvk::actor_spirv::Module stock(pixel.words->data(),pixel.words->size());
        auto hidden=nlvk::terrain_shadow::rewrite(stock);
        if(hidden.status==nlvk::terrain_shadow::Status::Rewritten)entry.noShadow=build(hidden.code,entry.noShadowPatch);
    }
    bool published=false;
    try{
        std::lock_guard<std::mutex> g(state.lock);
        published=state.materials.emplace(original,entry).second;
    }catch(const std::bad_alloc&){}
    if(!published){
        if(entry.noShadow)dev->DestroyPipeline(dev->handle,entry.noShadow,nullptr);
        dev->DestroyPipeline(dev->handle,entry.pipeline,nullptr);
    }
}

void terrainAutoForgetPipeline(Device* dev,VkPipeline original){
    if(!stockFrameStorage())return;
    auto& state=dev->terrainAuto;
    TerrainWeatherAutoState::Material material;
    TerrainWeatherAutoState::Variant weather;
    {
        std::lock_guard<std::mutex> guard(state.lock);
        if(auto node=state.variants.extract(original))weather=node.mapped();
        if(auto node=state.materials.extract(original))material=node.mapped();
    }
    for(auto pipeline:{material.pipeline,material.noShadow,weather.pipeline,weather.noShadow})
        if(pipeline)dev->DestroyPipeline(dev->handle,pipeline,nullptr);
}

void releaseTerrainAutoSlot(TerrainWeatherAutoState& state,TerrainAutoRecording& recording){
    if(recording.slot!=TerrainWeatherAutoState::NoSlot)state.freeSlots.push_back(recording.slot);
    recording.slot=TerrainWeatherAutoState::NoSlot;
}

void terrainAutoAllocate(Device* dev,const VkCommandBufferAllocateInfo& info,const VkCommandBuffer* list){
    if(!stockFrameStorage())return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    for(unsigned i=0;i<info.commandBufferCount;++i){
        auto& recording=state.recordings[list[i]];
        recording.pool=info.commandPool;recording.level=info.level;
    }
}

void terrainAutoBegin(Device* dev,VkCommandBuffer cb,const VkCommandBufferBeginInfo& info){
    if(!stockFrameStorage())return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto found=state.recordings.find(cb);
    if(found==state.recordings.end())return;
    auto& recording=found->second;
    releaseTerrainAutoSlot(state,recording);
    const auto pool=recording.pool;
    const auto level=recording.level;
    recording={};recording.pool=pool;recording.level=level;recording.generation=++state.generation;
    recording.once=(info.flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)&&!(info.flags&VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT);
    const auto* inherited=info.pInheritanceInfo;
    if(level==VK_COMMAND_BUFFER_LEVEL_SECONDARY&&(info.flags&VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT)&&inherited&&
       !inherited->pNext&&!inherited->subpass&&!inherited->occlusionQueryEnable&&!inherited->queryFlags&&!inherited->pipelineStatistics){
        recording.pass=inherited->renderPass;recording.framebuffer=inherited->framebuffer;
    }
}

void terrainAutoForgetCommands(Device* dev,VkCommandPool pool,uint32_t count,const VkCommandBuffer* list,bool reset){
    if(!stockFrameStorage())return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    auto erase=[&](auto it){
        auto& recording=it->second;
        releaseTerrainAutoSlot(state,recording);
        if(!reset)return state.recordings.erase(it);
        const auto owner=recording.pool;
        const auto level=recording.level;
        recording={};recording.pool=owner;recording.level=level;
        return ++it;
    };
    if(list){
        for(unsigned i=0;i<count;++i){
            const auto found=state.recordings.find(list[i]);
            if(found!=state.recordings.end())erase(found);
        }
    }else{
        for(auto it=state.recordings.begin();it!=state.recordings.end();)
            if(it->second.pool==pool)it=erase(it);else ++it;
    }
}

void terrainAutoFree(Device* dev){
    auto& state=dev->terrainAuto;
    for(const auto& [key,variant]:state.materials){
        dev->DestroyPipeline(dev->handle,variant.pipeline,nullptr);
        if(variant.noShadow)dev->DestroyPipeline(dev->handle,variant.noShadow,nullptr);
    }
    for(const auto& [key,variant]:state.variants){
        dev->DestroyPipeline(dev->handle,variant.pipeline,nullptr);
        if(variant.noShadow)dev->DestroyPipeline(dev->handle,variant.noShadow,nullptr);
    }
    for(const auto& [key,layout]:state.layouts)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    for(auto layout:state.retiredLayouts)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    freeTerrainAutoStorage(dev);
}

enum class TerrainAutoStage {Bind,Draw,World,Submit};

bool terrainAutoSample(TerrainAutoSample& sample,[[maybe_unused]] TerrainAutoStage stage){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_TERRAIN_AUTO_SAMPLE")){
        using NorthlightWeather::Kind;
        const std::string_view mode=fixture;
        if(mode=="closed"||(mode=="closed-submit"&&stage==TerrainAutoStage::Submit))return false;
        sample.frameSerial=27;sample.updateTick=623;sample.worldFrame=0x10000;sample.weather=0x20000;
        sample.kind=mode=="snow"||mode=="snow-observed"?Kind::Snow:mode=="dry"?Kind::None:Kind::Rain;
        const bool observed=mode=="rain-observed"||mode=="snow-observed";
        sample.rawIntensity=sample.kind==Kind::None?0.f:observed?0.85f:1.f;
        sample.intensity=observed?0.8f:sample.rawIntensity;
        if(mode=="stale-tick"&&stage==TerrainAutoStage::World)++sample.updateTick;
        if(mode=="stale-submit"&&stage==TerrainAutoStage::Submit)++sample.frameSerial;
        return true;
    }
#endif
    return sampleTerrainWeather(sample)==TerrainWeatherRead::Ready;
}

bool terrainAutoWet(const TerrainAutoSample& sample){
    return sample.intensity>0.f&&(sample.kind==NorthlightWeather::Kind::Rain||sample.kind==NorthlightWeather::Kind::Snow);
}

void terrainAutoBind(Device* dev,VkCommandBuffer cb,VkPipeline pipeline,bool resolveAtDraw){
    if(!terrainWeatherAuto.load(std::memory_order_relaxed))return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto found=state.recordings.find(cb);
    if(found==state.recordings.end()||!found->second.pass||!found->second.once)return;
    auto& recording=found->second;
    recording.bound=VK_NULL_HANDLE;
    TerrainAutoSample sample;
    if((!resolveAtDraw&&!state.variants.count(pipeline))||
       !terrainAutoSample(sample,TerrainAutoStage::Bind)||!terrainAutoWet(sample))return;
    recording.bound=pipeline;recording.bind=sample;
}

VkPipeline terrainAutoDraw(Device* dev,VkCommandBuffer cb,VkPipeline effect,bool materialBound=false){
    if(!terrainWeatherAuto.load(std::memory_order_relaxed))return VK_NULL_HANDLE;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto found=state.recordings.find(cb);
    if(found==state.recordings.end()||!found->second.bound||found->second.conflicted)return VK_NULL_HANDLE;
    auto& recording=found->second;
    const auto variant=state.variants.find(effect);
    if(variant==state.variants.end())return VK_NULL_HANDLE;
    TerrainAutoSample current;
    if(!terrainAutoSample(current,TerrainAutoStage::Draw)||
       !NorthlightX64World::admitStockPrecipitation(recording.bind,current,current.frameSerial)||
       (recording.drawn&&!NorthlightX64World::admitStockPrecipitation(recording.draw,current,current.frameSerial))){
        recording.conflicted=true;
        return VK_NULL_HANDLE;
    }
    if(!state.reserve(recording))return VK_NULL_HANDLE;
    recording.drawn=true;recording.draw=current;recording.drawnPipeline=effect;
    if(capturing.load(std::memory_order_relaxed))
        record(cb,fmt("TERRAINWEATHER_AUTO_DRAW pipeline=%llx generation=%llu serial=%llu tick=%u kind=%s intensity=%.4f",
            hid(recording.bound),(unsigned long long)recording.generation,(unsigned long long)current.frameSerial,
            current.updateTick,NorthlightWeather::kindName(current.kind),current.intensity));
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_TERRAIN_AUTO_SAMPLE"))logf("TERRAINWEATHER_AUTO fixture recorded shader=Terrain3:18");
#endif
    // A linked surface already has this frame row. Keep its relief and the
    // validated precipitation in a single draw.
    if(materialBound)return VK_NULL_HANDLE;
    const uint32_t offset=uint32_t(state.alignment*recording.slot);
    const bool hidden=dev->host.temporal.shadows.hideTerrain()&&variant->second.noShadow;
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,hidden?variant->second.noShadow:variant->second.pipeline);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,variant->second.layout,4,1,&state.set,1,&offset);
    return terrainShadowBound(dev,variant->second.original);   // restore what the stock bind would have been
}

void terrainAutoWorld(Device* dev,VkCommandBuffer primary,const OpenPass& pass){
    if(!terrainWeatherAuto.load(std::memory_order_relaxed)||!pass.legacySecondary)return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto parent=state.recordings.find(primary);
    if(parent==state.recordings.end()||!parent->second.once||parent->second.level!=VK_COMMAND_BUFFER_LEVEL_PRIMARY)return;
    TerrainAutoSample sample;
    bool read=false;
    for(auto cb:pass.secondaries){
        const auto found=state.recordings.find(cb);
        if(found==state.recordings.end())continue;
        const auto& recording=found->second;
        if(!recording.drawn||recording.conflicted||recording.pass!=pass.rp||
           (recording.framebuffer&&recording.framebuffer!=pass.fb))continue;
        if(!read){
            if(!terrainAutoSample(sample,TerrainAutoStage::World))return;
            read=true;
        }
        if(NorthlightX64World::admitStockPrecipitation(recording.draw,sample,sample.frameSerial))
            parent->second.children.push_back({cb,recording.generation});
    }
}

void terrainAutoSubmit(Device* dev,VkCommandBuffer primary,std::vector<TerrainWeatherAutoState::Reference>& activated){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Materials);
    if(!terrainWeatherAuto.load(std::memory_order_relaxed))return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    const auto parent=state.recordings.find(primary);
    if(parent==state.recordings.end()||parent->second.children.empty())return;
    TerrainAutoSample sample;
    const bool ready=terrainAutoSample(sample,TerrainAutoStage::Submit);
    for(const auto& owner:parent->second.children){
        const auto found=state.recordings.find(owner.secondary);
        if(found==state.recordings.end())continue;
        auto& recording=found->second;
        if(recording.generation!=owner.generation||recording.submitted)continue;
        recording.submitted=true;
        const bool current=ready&&!recording.conflicted&&
            NorthlightX64World::admitStockPrecipitation(recording.draw,sample,sample.frameSerial);
        if(capturing.load(std::memory_order_relaxed))
            logf("TERRAINWEATHER_AUTO_SUBMIT primary=%llx secondary=%llx generation=%llu serial=%llu tick=%u active=%u kind=%s intensity=%.4f",
                 hid(primary),hid(owner.secondary),(unsigned long long)owner.generation,(unsigned long long)recording.draw.frameSerial,
                 recording.draw.updateTick,unsigned(current),NorthlightWeather::kindName(recording.draw.kind),recording.draw.intensity);
        if(!current)continue;
        activated.push_back({owner.secondary,owner.generation,primary});
        state.write(recording.slot,float(recording.draw.kind),recording.draw.intensity);
    }
}

void terrainAutoSubmitResult(Device* dev,const std::vector<TerrainWeatherAutoState::Reference>& activated,VkResult result){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Materials);
    if(activated.empty()||(result!=VK_SUCCESS&&result!=VK_ERROR_OUT_OF_HOST_MEMORY&&result!=VK_ERROR_OUT_OF_DEVICE_MEMORY))return;
    auto& state=dev->terrainAuto;
    std::lock_guard<std::mutex> guard(state.lock);
    for(const auto& owner:activated){
        const auto found=state.recordings.find(owner.secondary);
        if(found==state.recordings.end()||found->second.generation!=owner.generation)continue;
        const auto& recording=found->second;
        if(result!=VK_SUCCESS){state.write(recording.slot);continue;}
        const auto& sample=recording.draw;
        const char* kind=NorthlightWeather::kindName(sample.kind);
        if(!state.loggedActive){
            state.loggedActive=true;
            logf("TERRAINWEATHER_AUTO active shader=Terrain3:18 kind=%s intensity=%.4f",kind,sample.intensity);
        }
        auto& traced=state.traceActivations[unsigned(sample.kind)];
        if(!terrainWeatherTrace.load(std::memory_order_relaxed)||traced>=8)continue;
        ++traced;
        logf("TERRAINWEATHER_AUTO_LIVE primary=%llx secondary=%llx pipeline=%llx generation=%llu serial=%llu tick=%u vertex=Terrain:25 shader=Terrain3:18 kind=%s intensity=%.4f raw=%.4f",
             hid(owner.primary),hid(owner.secondary),hid(recording.drawnPipeline),(unsigned long long)owner.generation,
             (unsigned long long)sample.frameSerial,sample.updateTick,kind,sample.intensity,sample.rawIntensity);
    }
}
