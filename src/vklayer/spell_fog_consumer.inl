#include "SpellFogDonor_frag.h"

using SpellState=SpellFogConsumerState;

bool spellFogConsumerEnabled(){
    return gatedSpellFog.load(std::memory_order_relaxed);
}

bool spellConsumerTrace(){
    static const char* setting=getenv("NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE");
    return setting&&std::strcmp(setting,"1")==0;
}

void freeSpellStorage(Device* dev){
    auto& s=dev->spellConsumer;
    const auto vk=dev->handle;
    if(s.neutral)dev->UnmapMemory(vk,s.memory);
    if(s.pool)dev->DestroyDescriptorPool(vk,s.pool,nullptr);
    if(s.buffer)dev->DestroyBuffer(vk,s.buffer,nullptr);
    if(s.memory)dev->FreeMemory(vk,s.memory,nullptr);
    if(s.setLayout)dev->DestroyDescriptorSetLayout(vk,s.setLayout,nullptr);
    s.neutral=nullptr;s.pool=VK_NULL_HANDLE;s.buffer=VK_NULL_HANDLE;s.memory=VK_NULL_HANDLE;
    s.setLayout=VK_NULL_HANDLE;s.set=VK_NULL_HANDLE;
}

bool createSpellStorage(Device* dev){
    auto& s=dev->spellConsumer;
    const auto vk=dev->handle;
    constexpr auto type=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    const VkDescriptorSetLayoutBinding binding{0,type,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    const VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,nullptr,0,1,&binding};
    if(dev->CreateDescriptorSetLayout(vk,&layout,nullptr,&s.setLayout)!=VK_SUCCESS)return false;
    const VkDescriptorPoolSize count{type,1};
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,1,1,&count};
    if(dev->CreateDescriptorPool(vk,&pool,nullptr,&s.pool)!=VK_SUCCESS)return false;
    const VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,s.pool,1,&s.setLayout};
    if(dev->AllocateDescriptorSets(vk,&set,&s.set)!=VK_SUCCESS)return false;

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer.size=s.alignment*SpellState::Capacity;
    if(dev->CreateBuffer(vk,&buffer,nullptr,&s.buffer)!=VK_SUCCESS)return false;
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(vk,s.buffer,&req);
    constexpr auto coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    const VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,deviceMemoryType(dev,req.memoryTypeBits,coherent)};
    void* mapped=nullptr;
    if(memory.memoryTypeIndex==~0u||dev->AllocateMemory(vk,&memory,nullptr,&s.memory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,s.buffer,s.memory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,s.memory,0,VK_WHOLE_SIZE,0,&mapped)!=VK_SUCCESS)return false;
    s.neutral=static_cast<unsigned char*>(mapped);
    const VkDescriptorBufferInfo range{s.buffer,0,SpellState::SlotBytes};
    const VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,s.set,0,0,1,type,nullptr,&range,nullptr};
    dev->UpdateDescriptorSets(vk,1,&write,0,nullptr);
    return true;
}

void spellConsumerLayout(Device* dev,VkPipelineLayout original,const VkPipelineLayoutCreateInfo& info){
    if(!spellFogConsumerEnabled()||!dev->spellConsumer.alignment||info.pNext||info.flags||
       info.setLayoutCount!=4||info.pushConstantRangeCount!=1||!info.pPushConstantRanges||
       info.pPushConstantRanges[0].offset!=0||info.pPushConstantRanges[0].size!=128)return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    if(!s.tried){s.tried=true;s.usable=createSpellStorage(dev);if(!s.usable)freeSpellStorage(dev);}
    if(!s.usable)return;
    const VkDescriptorSetLayout sets[]={info.pSetLayouts[0],info.pSetLayouts[1],info.pSetLayouts[2],info.pSetLayouts[3],s.setLayout};
    auto create=info;create.pSetLayouts=sets;create.setLayoutCount=5;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    if(dev->CreatePipelineLayout(dev->handle,&create,nullptr,&layout)==VK_SUCCESS)s.layouts.emplace(original,layout);
}

void spellConsumerForgetLayout(Device* dev,VkPipelineLayout original){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto it=s.layouts.find(original);
    if(it==s.layouts.end())return;
    s.retiredLayouts.push_back(it->second);
    s.layouts.erase(it);
}

void spellConsumerPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    if(!spellFogConsumerEnabled()||!dev->waterSceneDevice||info.stageCount!=2||!info.pStages)return;
    const unsigned mode=nlvk::spellFogBlendState(info);
    if(!mode)return;
    unsigned fragment=0,bit=0;
    nlvk::DrawClass cls=nlvk::DrawClass::Unknown;
    std::shared_ptr<const std::vector<uint32_t>> words;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        ModuleClass vertex,pixel;
        for(unsigned i=0;i<2;++i){
            const auto shader=dev->moduleClasses.find(info.pStages[i].module);
            if(shader==dev->moduleClasses.end())return;
            if(info.pStages[i].stage==VK_SHADER_STAGE_VERTEX_BIT)vertex=shader->second;
            if(info.pStages[i].stage==VK_SHADER_STAGE_FRAGMENT_BIT){fragment=i;pixel=shader->second;}
        }
        cls=nlvk::pipelineClass(vertex.value,vertex.listed,pixel.value,pixel.listed);
        bit=nlvk::spellFogClassBit(cls,mode);
        words=pixel.words;
        if(!bit||!words)return;
        const auto pass=dev->passShapes.find(info.renderPass);
        if(pass==dev->passShapes.end()||!pass->second.simple||pass->second.colors.size()!=1||pass->second.depth<0)return;
        const auto colour=pass->second.colors[0].attachment;
        if(colour>=pass->second.attachments.size()||pass->second.attachments[colour].format!=VK_FORMAT_B8G8R8A8_UNORM)return;
    }
    auto& s=dev->spellConsumer;
    std::vector<uint32_t> folded;
    bool built=nlvk::foldSpellFog(words->data(),words->size(),SpellFogDonor_frag_spv,std::size(SpellFogDonor_frag_spv),mode,folded);
    std::lock_guard<std::mutex> guard(s.lock);
    if(built){
        const auto layout=s.layouts.find(info.layout);
        if(layout==s.layouts.end())return;
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize=folded.size()*sizeof(uint32_t);module.pCode=folded.data();
        VkShaderModule shader=VK_NULL_HANDLE;
        built=dev->CreateShaderModule(dev->handle,&module,nullptr,&shader)==VK_SUCCESS;
        if(built){
            VkPipelineShaderStageCreateInfo stages[]={info.pStages[0],info.pStages[1]};
            stages[fragment].module=shader;
            auto create=info;create.layout=layout->second;create.pStages=stages;
            create.flags&=~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);
            create.basePipelineHandle=VK_NULL_HANDLE;create.basePipelineIndex=-1;
            VkPipeline variant=VK_NULL_HANDLE;
            const auto result=dev->createNorthlightPipeline(create,&variant);
            dev->DestroyShaderModule(dev->handle,shader,nullptr);
            built=result==VK_SUCCESS&&variant;
            if(built){
                s.variants.emplace(original,SpellState::Variant{variant,layout->second,mode,bit,cls});
                const unsigned logBit=1u<<mode;
                if(!(s.loggedVariants&logBit)){
                    s.loggedVariants|=logBit;
                    if(mode==3)logf("SPELLFOG stock additive pipeline matched");
                    else logf("SPELLFOG stock pipeline matched blend=%u",mode);
                }
            }else if(variant)dev->DestroyPipeline(dev->handle,variant,nullptr);
        }
    }
    // The stock pipeline stays when the fold or the variant fails; say so once per class and blend.
    const uint64_t key=uint64_t(1)<<(unsigned(cls)*4+mode-2);
    if(!built&&!(s.loggedRefusals&key)){
        s.loggedRefusals|=key;
        logf("SPELLFOG rewrite refused class=%s blend=%u",nlvk::drawClassName(cls),mode);
    }
}

void spellConsumerForgetPipeline(Device* dev,VkPipeline original){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto it=s.variants.find(original);
    if(it==s.variants.end())return;
    dev->DestroyPipeline(dev->handle,it->second.pipeline,nullptr);
    s.variants.erase(it);
}

void spellConsumerAllocate(Device* dev,const VkCommandBufferAllocateInfo& info,const VkCommandBuffer* list){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    for(unsigned i=0;i<info.commandBufferCount;++i)s.recordings[list[i]]={info.commandPool,info.level};
}

void spellConsumerRelease(SpellState& s,SpellState::Recording& r){
    if(r.slot!=SpellState::NoSlot)s.freeSlots[s.freeCount++]=r.slot;
    r={r.pool,r.level};
}

void spellConsumerBegin(Device* dev,VkCommandBuffer cb,const VkCommandBufferBeginInfo& info){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto it=s.recordings.find(cb);
    if(it==s.recordings.end())return;
    auto& r=it->second;
    spellConsumerRelease(s,r);
    r.once=(info.flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)&&!(info.flags&VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT);
    const auto* inherited=info.pInheritanceInfo;
    if(r.once&&r.level==VK_COMMAND_BUFFER_LEVEL_SECONDARY&&(info.flags&VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT)&&inherited&&
       !inherited->pNext&&!inherited->subpass&&!inherited->occlusionQueryEnable&&!inherited->queryFlags&&!inherited->pipelineStatistics){
        r.pass=inherited->renderPass;r.framebuffer=inherited->framebuffer;
        if(r.pass&&r.framebuffer)r.frame=spellFogOpenFrame(true,true);
    }
}

void spellConsumerForgetCommands(Device* dev,VkCommandPool pool,uint32_t count,const VkCommandBuffer* list,bool reset){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    auto forget=[&](auto it){spellConsumerRelease(s,it->second);return reset?std::next(it):s.recordings.erase(it);};
    if(list){
        for(unsigned i=0;i<count;++i){
            const auto it=s.recordings.find(list[i]);
            if(it!=s.recordings.end())forget(it);
        }
    }else{
        for(auto it=s.recordings.begin();it!=s.recordings.end();)
            if(it->second.pool==pool)it=forget(it);else ++it;
    }
}

void spellConsumerBind(Device* dev,VkCommandBuffer cb,VkPipeline pipeline){
    if(!spellFogConsumerEnabled())return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto it=s.recordings.find(cb);
    const auto variant=s.variants.find(pipeline);
    const bool exists=variant!=s.variants.end();
    // SpellLayerClasses applies live: a variant of a switched-off class is never bound.
    const bool match=exists&&(spellFogClasses.load(std::memory_order_relaxed)&variant->second.bit);
    uint64_t traceStart=300;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* text=getenv("NORTHLIGHT_TEST_SPELL_TRACE_START"))traceStart=strtoull(text,nullptr,10);   // the fixture renders a few frames
#endif
    if(exists&&nlvk::spellTraceActive(spellTraceFrames.load(std::memory_order_relaxed),s.traceFirst,worldFrame(),traceStart))
        logf("SPELLTRACE frame=%llu class=%s blend=%u folded=%d",worldFrame(),nlvk::drawClassName(variant->second.cls),
             variant->second.blend,int(match));
    if(it!=s.recordings.end())it->second.bound=match?pipeline:VK_NULL_HANDLE;
    if(match&&spellConsumerTrace()&&!s.loggedBind){
        s.loggedBind=true;
        logf("SPELLFOG exact pipeline bound cb=%llx tracked=%d",hid(cb),int(it!=s.recordings.end()));
    }
}

void spellConsumerBindSets(Device* dev,VkCommandBuffer cb,uint32_t first,uint32_t count){
    if(!spellFogConsumerEnabled()||!count||(first<4&&count<=4-first))return;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto it=s.recordings.find(cb);
    if(it!=s.recordings.end())it->second.extendedSets=true;
}

VkPipeline spellConsumerDraw(Device* dev,VkCommandBuffer cb){
    if(!spellFogConsumerEnabled())return VK_NULL_HANDLE;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto record=s.recordings.find(cb);
    if(record==s.recordings.end()||!record->second.bound)return VK_NULL_HANDLE;
    auto& r=record->second;
    const auto rejected=[&](unsigned reason,const char* text){
        const unsigned bit=1u<<(2*reason+unsigned(r.level==VK_COMMAND_BUFFER_LEVEL_SECONDARY));
        if(spellConsumerTrace()&&!(s.tracedFallbacks&bit)){
            s.tracedFallbacks|=bit;
            logf("SPELLFOG exact draw retained stock reason=%s secondary=%d oneTime=%d pass=%llx fb=%llx frame=%llu",
                 text,int(r.level==VK_COMMAND_BUFFER_LEVEL_SECONDARY),int(r.once),hid(r.pass),hid(r.framebuffer),
                 (unsigned long long)r.frame);
        }
        return VK_NULL_HANDLE;
    };
    if(!r.frame)return rejected(0,"missing-frame");
    if(r.extendedSets)return rejected(1,"app-extended-sets");
    const auto variant=s.variants.find(r.bound);
    if(variant==s.variants.end()||spellFogOpenFrame(false)!=r.frame)return rejected(2,"stale-frame");
    if(r.slot==SpellState::NoSlot){
        if(s.freeCount)r.slot=s.freeSlots[--s.freeCount];
        else if(s.slots<SpellState::Capacity)r.slot=s.slots++;
        if(r.slot==SpellState::NoSlot)return rejected(3,"lease-capacity");
        std::memset(s.neutral+s.alignment*r.slot,0,SpellState::SlotBytes);
    }
    const uint32_t offset=uint32_t(s.alignment*r.slot);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,variant->second.pipeline);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,variant->second.layout,4,1,&s.set,1,&offset);
    const unsigned mode=variant->second.blend;
    const unsigned bit=1u<<mode;
    if(!(s.loggedDraws&bit)){
        s.loggedDraws|=bit;
        if(mode==3)logf("SPELLFOG stock additive draw leased frame=%llu",(unsigned long long)r.frame);
        else logf("SPELLFOG stock draw leased blend=%u frame=%llu",mode,(unsigned long long)r.frame);
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_TEST_SPELL_FOG_LAYER"))logf("SPELLFOG fixture additive lease bound slot=%u",r.slot);
#endif
    return r.bound;
}

template<class Draw> void drawWithSpellFog(Device* dev,VkCommandBuffer cb,const Draw& draw){
    const auto restore=spellConsumerDraw(dev,cb);
    draw();
    if(restore)dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,restore);
}

using SpellCopies=std::array<VkBufferImageCopy,SpellState::Capacity>;

unsigned spellConsumerCopies(Device* dev,VkCommandBuffer primary,const OpenPass& pass,SpellCopies* copies=nullptr){
    if(!spellFogConsumerEnabled()||!pass.earlySpellStamp||spellFogOpenFrame(false)!=pass.earlySpellStamp)return 0;
    auto& s=dev->spellConsumer;
    std::lock_guard<std::mutex> guard(s.lock);
    const auto owner=s.recordings.find(primary);
    if(owner==s.recordings.end()||!owner->second.once||owner->second.level!=VK_COMMAND_BUFFER_LEVEL_PRIMARY)return 0;
    std::array<bool,SpellState::Capacity> leased{};
    unsigned count=0;
    for(const auto cb:pass.secondaries){
        const auto it=s.recordings.find(cb);
        if(it==s.recordings.end())continue;
        const auto& r=it->second;
        if(r.slot==SpellState::NoSlot||r.frame!=pass.earlySpellStamp||r.pass!=pass.rp||r.framebuffer!=pass.fb)continue;
        if(r.slot>=leased.size()||leased[r.slot]||count==SpellState::Capacity)return 0;
        leased[r.slot]=true;
        // Slots are unique to one-time, non-simultaneous secondary recordings.
        // A primary displaced by relinking that secondary cannot execute this copy.
        if(copies){
            auto& copy=(*copies)[count];
            copy.bufferOffset=s.alignment*r.slot;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            copy.imageExtent={SpellState::Texels,1,1};
        }
        ++count;
    }
    return count;
}

void spellConsumerPublish(Device* dev,VkCommandBuffer primary,const OpenPass& pass,const HostTarget& curve){
    SpellCopies copies{};
    const unsigned count=spellConsumerCopies(dev,primary,pass,&copies);
    if(!count)return;
    auto& s=dev->spellConsumer;
    const std::lock_guard<std::mutex> guard(s.lock);
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,nullptr,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,
        VK_ACCESS_TRANSFER_READ_BIT,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,curve.image,{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    dev->CmdPipelineBarrier(primary,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                            0,0,nullptr,0,nullptr,1,&image);
    dev->CmdCopyImageToBuffer(primary,curve.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,s.buffer,count,copies.data());
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    std::swap(image.oldLayout,image.newLayout);
    const VkMemoryBarrier published{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT};
    dev->CmdPipelineBarrier(primary,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            0,1,&published,0,nullptr,1,&image);
    if(!s.logged){
        s.logged=true;
        logf("SPELLFOG medium published frame=%llu texels=%u secondary leases=%u",
             (unsigned long long)pass.earlySpellStamp,SpellState::Texels,count);
    }
}

void spellConsumerFree(Device* dev){
    auto& s=dev->spellConsumer;
    for(const auto& [key,variant]:s.variants)dev->DestroyPipeline(dev->handle,variant.pipeline,nullptr);
    for(const auto& [key,layout]:s.layouts)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    for(auto layout:s.retiredLayouts)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    freeSpellStorage(dev);
}
