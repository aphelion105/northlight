// The standalone layer preserves stock draws and replays the repaired ribbons
// over the completed sky, behind the stock opaque scene.
extern bool replayEnabled;
extern bool auroraCaptureEnabled;
extern std::mutex frameLock;
extern std::mutex replayLock;
ReplayList* replayOf(VkCommandBuffer cb);
const unsigned char* bufferBytes(Device* dev,VkBuffer buffer,VkDeviceSize offset,VkDeviceSize need);
uint32_t deviceMemoryType(Device* dev,uint32_t bits,VkMemoryPropertyFlags flags);
template<class F> void replayDraw(VkCommandBuffer cb,nlvk::DrawClass cls,F&& draw,uint64_t primitives=1,bool direct=false,bool felMagma=false,uint32_t firstInstance=0,uint32_t instances=0,bool inspectSky=true);
template<class Submit> void replayStarDraw(VkCommandBuffer,ReplayList&,const Submit&,bool,nlvk::aurora::Draw* foreground=nullptr);
namespace { VkRenderPass skyLayersRenderPass(Device* dev); }
VkImage skyFallbackImage(Device* dev,VkCommandBuffer cb,uint32_t binding);

VkPipelineColorBlendAttachmentState skyTransmissionBlend(VkBlendFactor dst){
    VkPipelineColorBlendAttachmentState out{};
    out.blendEnable=VK_TRUE;
    out.colorBlendOp=out.alphaBlendOp=VK_BLEND_OP_ADD;
    out.srcColorBlendFactor=out.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;
    out.dstColorBlendFactor=out.dstAlphaBlendFactor=dst;
    out.colorWriteMask=0xf;
    return out;
}
template<class F> void replayActorDraw(VkCommandBuffer cb,uint32_t first,uint32_t count,uint32_t primitives,const ReplayIndirect& indirect,F&& draw);

void auroraShader(Device* dev,VkShaderModule shader,uint64_t hash){
    using namespace nlvk::aurora;
    if(replayEnabled&&(hash==stockVertex||hash==stockFragment||
       (dev->hdrPipelines&&(hash==starVertex||hash==starVertexStatic||hash==starFragment||
          hash==dualStarVertex||hash==dualStarVertexLit||hash==dualStarFragment))))
        dev->aurora.shaders[shader]=hash;   // objectLock is held by the shader hook
}

void auroraLayout(Device* dev,VkPipelineLayout layout,const VkPipelineLayoutCreateInfo& info){
    if(!replayEnabled||info.setLayoutCount!=4||info.pushConstantRangeCount!=1)return;
    const auto& push=info.pPushConstantRanges[0];
    if(push.offset!=0||push.size!=nlvk::aurora::pushBytes||push.stageFlags!=nlvk::aurora::stages||info.pNext)return;
    std::lock_guard<std::mutex> guard(objectLock);
    auto& tracked=dev->aurora.layouts[layout];
    std::copy_n(info.pSetLayouts,4,tracked.sets.begin());
    tracked.flags=info.flags;
}

void auroraForgetLayout(Device* dev,VkPipelineLayout layout){
    std::lock_guard<std::mutex> guard(objectLock);
    const auto found=dev->aurora.layouts.find(layout);
    if(found==dev->aurora.layouts.end())return;
    if(found->second.repaired)dev->aurora.retiredLayouts.push_back(found->second.repaired);
    if(found->second.angular)dev->aurora.retiredLayouts.push_back(found->second.angular);
    dev->aurora.layouts.erase(found);
}

void auroraPipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& info){
    using namespace nlvk::aurora;
    if(!replayEnabled||info.stageCount!=2||!info.renderPass||info.subpass||
       (info.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR))return;
    const auto* depth=info.pDepthStencilState;
    const auto* blend=info.pColorBlendState;
    if(!depth||!depth->depthTestEnable||depth->depthWriteEnable||depth->stencilTestEnable||
       depth->depthCompareOp!=VK_COMPARE_OP_LESS_OR_EQUAL||!blend||blend->attachmentCount!=1||
       !blend->pAttachments||blend->logicOpEnable||!info.pMultisampleState||
       info.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT)return;
    const auto& colour=blend->pAttachments[0];
    const bool over=colour.dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA&&
                    colour.srcColorBlendFactor==VK_BLEND_FACTOR_SRC_ALPHA;
    if(!colour.blendEnable||(!over&&colour.dstColorBlendFactor!=VK_BLEND_FACTOR_ONE)||
       colour.colorBlendOp!=VK_BLEND_OP_ADD||(colour.colorWriteMask&7)!=7||
       (colour.srcColorBlendFactor!=VK_BLEND_FACTOR_ONE&&colour.srcColorBlendFactor!=VK_BLEND_FACTOR_SRC_ALPHA))return;
    int fragment=-1;uint64_t vsHash=0,psHash=0;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        if(!dev->aurora.layouts.count(info.layout))return;
        const auto shape=dev->passShapes.find(info.renderPass);
        if(shape==dev->passShapes.end()||!shape->second.simple||shape->second.colors.size()!=1||shape->second.depth<0)return;
        const auto& pass=shape->second;
        const auto index=pass.colors[0].attachment;
        if(index>=pass.attachments.size())return;
        const auto format=pass.attachments[index].format;
        if(format!=VK_FORMAT_B8G8R8A8_UNORM&&format!=VK_FORMAT_R8G8B8A8_UNORM)return;
        for(int i=0;i<2;++i){
            const auto& stage=info.pStages[i];
            const auto module=dev->aurora.shaders.find(stage.module);
            if(module==dev->aurora.shaders.end()||std::strcmp(stage.pName,"main"))return;
            if(stage.stage==VK_SHADER_STAGE_FRAGMENT_BIT){fragment=i;psHash=module->second;}
            else if(stage.stage==VK_SHADER_STAGE_VERTEX_BIT)vsHash=module->second;
            else return;
        }
    }
    const unsigned stars=dev->hdrPipelines?starCombiner(vsHash,psHash):0;
    const bool ribbon=!over&&vsHash==stockVertex&&psHash==stockFragment;
    if(fragment<0||(!ribbon&&!stars))return;
    Variant result;
    result.original=original;result.layout=info.layout;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        dev->aurora.variants[original]=result;
    }
    if(auroraCaptureEnabled)logf("AURORA stock pipeline=%llx layout=%llx next=%d vertexNext=%d fragmentNext=%d specialization=%d",
        hid(original),hid(info.layout),info.pNext!=nullptr,info.pStages[1-fragment].pNext!=nullptr,
        info.pStages[fragment].pNext!=nullptr,info.pStages[fragment].pSpecializationInfo!=nullptr);
    if(info.pNext||info.pStages[0].pNext||info.pStages[1].pNext||info.pStages[fragment].pSpecializationInfo)return;

    std::lock_guard<std::mutex> creation(dev->aurora.pipelineLock);
    const auto fragmentModule=[&](VkShaderModule& handle,const uint32_t* code,size_t bytes){
        if(handle)return true;
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize=bytes;module.pCode=code;
        return dev->CreateShaderModule(dev->handle,&module,nullptr,&handle)==VK_SUCCESS;
    };
    // A one-colour replay uses the same vertex program and RGB blending
    // as the native draw. Visibility is tested against the completed depth
    // and cloud transmission when the light joins the FP16 scene.
    auto screen=[&](VkPipelineLayout layout,VkShaderModule& module,const uint32_t* code,size_t bytes,VkPipeline& out,bool transmission=false){
        if(!dev->hdrPipelines||!layout||!fragmentModule(module,code,bytes))return;
        auto pass=transmission?skyLayersRenderPass(dev):skyEmissionPass(dev);
        if(!pass)return;
        VkPipelineShaderStageCreateInfo stages[]={info.pStages[0],info.pStages[1]};
        stages[fragment].module=module;
        auto attachment=colour;attachment.colorWriteMask=7;
        if(transmission)attachment=skyTransmissionBlend(colour.dstColorBlendFactor);
        auto colorBlend=*blend;colorBlend.pAttachments=&attachment;
        VkPipelineDepthStencilStateCreateInfo noDepth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        auto copy=info;
        copy.pStages=stages;copy.pDepthStencilState=&noDepth;copy.pColorBlendState=&colorBlend;
        copy.renderPass=pass;copy.layout=layout;
        copy.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
        copy.basePipelineHandle=VK_NULL_HANDLE;copy.basePipelineIndex=-1;
        dev->createNorthlightPipeline(copy,&out);
    };
    result.combiner=stars;
    if(stars==1)screen(info.layout,dev->aurora.starFragment,stock_hdr_stars_frag_spv,sizeof stock_hdr_stars_frag_spv,result.stars);
    else if(stars)screen(info.layout,dev->aurora.dualStarFragment,stock_hdr_starsDual_frag_spv,sizeof stock_hdr_starsDual_frag_spv,result.stars);
    if(result.stars&&colour.dstColorBlendFactor==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA){
        // The shader discards the actual star records in the transmission
        // pass, even when the game has already unmapped the descriptor data.
        auto& module=stars==1?dev->aurora.starFragment:dev->aurora.dualStarFragment;
        screen(info.layout,module,nullptr,0,result.starTransmission,true);
    }
    if(!ribbon){
        std::lock_guard<std::mutex> guard(objectLock);
        dev->aurora.variants[original]=result;
        return;
    }
    if(!fragmentModule(dev->aurora.fragment,AuroraStock_frag_spv,sizeof AuroraStock_frag_spv))return;
    screen(info.layout,dev->aurora.screenFragment,AuroraScreen_frag_spv,sizeof AuroraScreen_frag_spv,result.screen);
    VkPipelineShaderStageCreateInfo shaders[]={info.pStages[0],info.pStages[1]};
    shaders[fragment].module=dev->aurora.fragment;
    auto variant=info;
    variant.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
    variant.basePipelineHandle=VK_NULL_HANDLE;variant.basePipelineIndex=-1;
    variant.pStages=shaders;
    const auto created=dev->createNorthlightPipeline(variant,&result.styled);
    if(auroraCaptureEnabled)logf("AURORA variant pipeline=%llx status=%d",hid(original),int(created));
    if(auroraMask(dev)&&fragmentModule(dev->aurora.repairedFragment,AuroraRepaired_frag_spv,sizeof AuroraRepaired_frag_spv)){
        {
            std::lock_guard<std::mutex> guard(objectLock);
            auto& current=dev->aurora.layouts.at(info.layout);
            if(!current.repaired){
                const VkDescriptorSetLayout sets[]={current.sets[0],current.sets[1],current.sets[2],current.sets[3],dev->aurora.mask.layout};
                const VkPushConstantRange range{nlvk::aurora::stages,0,nlvk::aurora::pushBytes};
                VkPipelineLayoutCreateInfo extended{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
                extended.flags=current.flags;extended.setLayoutCount=uint32_t(std::size(sets));extended.pSetLayouts=sets;
                extended.pushConstantRangeCount=1;extended.pPushConstantRanges=&range;
                dev->CreatePipelineLayout(dev->handle,&extended,nullptr,&current.repaired);
            }
            result.repairedLayout=current.repaired;
        }
        if(result.repairedLayout){
            shaders[fragment].module=dev->aurora.repairedFragment;variant.layout=result.repairedLayout;
            auto attachment=colour;
            attachment.colorWriteMask&=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
            auto repairedBlend=*blend;repairedBlend.pAttachments=&attachment;
            variant.pColorBlendState=&repairedBlend;
            const auto repaired=dev->createNorthlightPipeline(variant,&result.repaired);
            if(result.repaired)screen(result.repairedLayout,dev->aurora.screenRepairedFragment,
                AuroraScreenRepaired_frag_spv,sizeof AuroraScreenRepaired_frag_spv,result.screenRepaired);
            if(auroraCaptureEnabled)logf("AURORA repaired pipeline=%llx status=%d",hid(original),int(repaired));
        }
    }
    if(dev->aurora.geometryShader&&info.pRasterizationState&&auroraAngularInit(dev)&&
       fragmentModule(dev->aurora.angularGeom,aurora_angular_geom_spv,sizeof aurora_angular_geom_spv)&&
       fragmentModule(dev->aurora.angularFragment,AuroraAngularStock_frag_spv,sizeof AuroraAngularStock_frag_spv)){
        {
            std::lock_guard<std::mutex> guard(objectLock);
            auto& current=dev->aurora.layouts.at(info.layout);
            if(!current.angular){
                const VkDescriptorSetLayout sets[]={current.sets[0],current.sets[1],current.sets[2],current.sets[3],dev->aurora.angular.setLayout};
                const VkPushConstantRange range{nlvk::aurora::stages,0,nlvk::aurora::pushBytes};
                VkPipelineLayoutCreateInfo extended{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
                extended.flags=current.flags;extended.setLayoutCount=uint32_t(std::size(sets));extended.pSetLayouts=sets;
                extended.pushConstantRangeCount=1;extended.pPushConstantRanges=&range;
                dev->CreatePipelineLayout(dev->handle,&extended,nullptr,&current.angular);
            }
            result.angularLayout=current.angular;
        }
        if(result.angularLayout){
            VkPipelineShaderStageCreateInfo geomStage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            geomStage.stage=VK_SHADER_STAGE_GEOMETRY_BIT;geomStage.module=dev->aurora.angularGeom;geomStage.pName="main";
            VkPipelineShaderStageCreateInfo fragStage=info.pStages[fragment];
            fragStage.module=dev->aurora.angularFragment;
            VkPipelineShaderStageCreateInfo angularStages[3]={info.pStages[1-fragment],geomStage,fragStage};
            VkPipelineDepthStencilStateCreateInfo noDepth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            VkPipelineRasterizationStateCreateInfo raster=*info.pRasterizationState;
            raster.cullMode=VK_CULL_MODE_NONE;raster.depthClampEnable=VK_FALSE;
            VkPipelineColorBlendAttachmentState add{};
            add.blendEnable=VK_TRUE;
            add.srcColorBlendFactor=VK_BLEND_FACTOR_ONE;add.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;add.colorBlendOp=VK_BLEND_OP_ADD;
            add.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;add.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;add.alphaBlendOp=VK_BLEND_OP_ADD;
            add.colorWriteMask=0xf;
            VkPipelineColorBlendStateCreateInfo addBlend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            addBlend.attachmentCount=1;addBlend.pAttachments=&add;
            std::vector<VkDynamicState> dynStates;
            bool hasVp=false,hasSc=false;
            if(info.pDynamicState&&info.pDynamicState->pDynamicStates){
                for(uint32_t i=0;i<info.pDynamicState->dynamicStateCount;++i){
                    const auto ds=info.pDynamicState->pDynamicStates[i];
                    if(ds==VK_DYNAMIC_STATE_VIEWPORT)hasVp=true;
                    if(ds==VK_DYNAMIC_STATE_SCISSOR)hasSc=true;
                    dynStates.push_back(ds);
                }
            }
            if(!hasVp)dynStates.push_back(VK_DYNAMIC_STATE_VIEWPORT);
            if(!hasSc)dynStates.push_back(VK_DYNAMIC_STATE_SCISSOR);
            VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dyn.dynamicStateCount=uint32_t(dynStates.size());dyn.pDynamicStates=dynStates.data();
            VkPipelineViewportStateCreateInfo vpState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vpState.viewportCount=1;vpState.scissorCount=1;
            auto angularVariant=info;
            angularVariant.flags&=~VK_PIPELINE_CREATE_DERIVATIVE_BIT;
            angularVariant.basePipelineHandle=VK_NULL_HANDLE;angularVariant.basePipelineIndex=-1;
            angularVariant.stageCount=3;angularVariant.pStages=angularStages;
            angularVariant.pViewportState=&vpState;
            angularVariant.pRasterizationState=&raster;
            angularVariant.pDepthStencilState=&noDepth;
            angularVariant.pColorBlendState=&addBlend;
            angularVariant.pDynamicState=&dyn;
            angularVariant.layout=result.angularLayout;
            angularVariant.renderPass=dev->aurora.angular.renderPass;
            angularVariant.subpass=0;
            dev->createNorthlightPipeline(angularVariant,&result.angularStyled);
            if(auroraMask(dev)&&fragmentModule(dev->aurora.angularRepairedFragment,AuroraAngularRepaired_frag_spv,sizeof AuroraAngularRepaired_frag_spv)){
                angularStages[2].module=dev->aurora.angularRepairedFragment;
                dev->createNorthlightPipeline(angularVariant,&result.angularRepaired);
            }
        }
    }
    std::lock_guard<std::mutex> guard(objectLock);
    dev->aurora.variants[original]=result;
}

void auroraForgetPipeline(Device* dev,VkPipeline pipeline){
    nlvk::aurora::Variant variant;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        const auto found=dev->aurora.variants.find(pipeline);
        if(found!=dev->aurora.variants.end()){
            variant=found->second;
            dev->aurora.variants.erase(found);
        }
    }
    for(auto handle:{variant.screen,variant.screenRepaired,variant.stars,variant.starTransmission})
        if(handle)dev->DestroyPipeline(dev->handle,handle,nullptr);
    if(variant.styled)dev->DestroyPipeline(dev->handle,variant.styled,nullptr);
    if(variant.repaired)dev->DestroyPipeline(dev->handle,variant.repaired,nullptr);
    if(variant.angularStyled)dev->DestroyPipeline(dev->handle,variant.angularStyled,nullptr);
    if(variant.angularRepaired)dev->DestroyPipeline(dev->handle,variant.angularRepaired,nullptr);
}

void auroraImage(Device* dev,VkImage image,const VkImageCreateInfo& info){
    if(!replayEnabled||info.imageType!=VK_IMAGE_TYPE_2D||info.arrayLayers!=1||
       !(info.usage&VK_IMAGE_USAGE_SAMPLED_BIT))return;
    std::lock_guard<std::mutex> guard(objectLock);
    const nlvk::aurora::ImageShape shape{info.extent,info.format};
    if(auroraCaptureEnabled||(dev->aurora.maskSupported&&nlvk::aurora::failedTextureShape(shape)))dev->aurora.shapes[image]=shape;
    const unsigned bytes=nlvk::aurora::blockBytes(info.format);
    if(!bytes)return;
    for(uint32_t level=0;level<info.mipLevels&&level<32;++level)
        if((info.extent.width>>level)==32&&(info.extent.height>>level)==16){
            dev->aurora.images[image]={level,0,0,bytes};
            return;
        }
}

void auroraView(Device* dev,VkImageView view,const VkImageViewCreateInfo& info){
    // The image-view hook holds objectLock.
    const auto image=dev->aurora.images.find(info.image);
    if(image==dev->aurora.images.end()||info.viewType!=VK_IMAGE_VIEW_TYPE_2D||
       nlvk::aurora::blockBytes(info.format)!=image->second.bytes)return;
    const auto& range=info.subresourceRange;
    if(range.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT&&range.baseMipLevel<=image->second.mip&&
       image->second.mip-range.baseMipLevel<range.levelCount)dev->aurora.views.emplace(view,info.image);
}

void auroraForgetView(Device* dev,VkImageView view){
    // The image-view hook holds objectLock.
    const auto remove=[&](auto& sets){
        for(auto& set:sets)
            for(auto slot=set.second.begin();slot!=set.second.end();)
                if(slot->second==view)slot=set.second.erase(slot);
                else ++slot;
    };
    if(dev->aurora.views.erase(view))remove(dev->aurora.descriptors);
    if(dev->aurora.maskSupported||auroraCaptureEnabled)remove(dev->aurora.allDescriptors);
}

void auroraUpload(Device* dev,VkCommandBuffer cb,VkBuffer source,VkImage image,uint32_t count,const VkBufferImageCopy* regions){
    if(!replayEnabled)return;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto candidate=dev->aurora.images.find(image);
    if(candidate==dev->aurora.images.end()){
        const auto shape=dev->aurora.shapes.find(image);
        if(shape==dev->aurora.shapes.end())return;
        const auto extent=shape->second.extent;
        if(!nlvk::aurora::failedTextureShape(shape->second))return;
        for(uint32_t i=0;i<count;++i){
            const auto& r=regions[i];
            if(r.imageSubresource.mipLevel||r.imageSubresource.layerCount!=1||r.imageOffset.x||r.imageOffset.y||
               r.imageOffset.z||r.imageExtent.width!=extent.width||r.imageExtent.height!=extent.height||r.imageExtent.depth!=1)continue;
            const uint32_t pitch=std::max(extent.width,r.bufferRowLength)*4;
            dev->aurora.uploads[cb].push_back({source,image,r.bufferOffset,pitch,extent.width,extent.height,0,extent.width*4,extent.height});
        }
        return;
    }
    for(uint32_t i=0;i<count;++i){
        const auto& r=regions[i];
        const auto mip=r.imageSubresource.mipLevel;
        const auto proof=candidate->second.mip;
        if(mip!=proof&&(!auroraCaptureEnabled||mip>proof||proof-mip>2))continue;
        const uint32_t width=32u<<(proof-mip),height=width/2;
        const bool full=r.imageSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT&&r.imageSubresource.layerCount==1&&
            !r.imageOffset.x&&!r.imageOffset.y&&!r.imageOffset.z&&r.imageExtent.width==width&&r.imageExtent.height==height&&
            r.imageExtent.depth==1&&r.bufferRowLength<=65536&&(!r.bufferRowLength||r.bufferRowLength>=width);
        const uint32_t bytes=candidate->second.bytes;
        const uint32_t pitch=full?std::max(width,r.bufferRowLength)/4*bytes:0;
        dev->aurora.uploads[cb].push_back({source,image,r.bufferOffset,pitch,width,height,mip,width/4*bytes,height/4});
    }
}

// M2 bindless images are combined samplers at array binding zero. Track only
// candidates whose full proof mip can be authenticated from an upload.
void auroraDescriptors(Device* dev,uint32_t count,const VkWriteDescriptorSet* writes,
                       uint32_t copies,const VkCopyDescriptorSet* sources){
    if(!replayEnabled)return;
    std::lock_guard<std::mutex> guard(objectLock);
    auto& sets=dev->aurora.descriptors;
    auto& all=dev->aurora.allDescriptors;
    const bool trackAll=dev->aurora.maskSupported||auroraCaptureEnabled;
    for(uint32_t n=0;n<count;++n){
        const auto& w=writes[n];
        if(w.dstBinding||w.descriptorType!=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER||!w.pImageInfo)continue;
        for(uint32_t i=0;i<w.descriptorCount;++i){
            const auto slot=w.dstArrayElement+i;
            const auto view=w.pImageInfo[i].imageView;
            if(trackAll){
                const auto vkView=dev->views.find(view);
                const auto shape=vkView!=dev->views.end()?dev->aurora.shapes.find(vkView->second.image):dev->aurora.shapes.end();
                if(auroraCaptureEnabled||(shape!=dev->aurora.shapes.end()&&nlvk::aurora::failedTextureShape(shape->second)))
                    all[w.dstSet][slot]=view;
                else if(const auto current=all.find(w.dstSet);current!=all.end())current->second.erase(slot);
            }
            if(dev->aurora.views.count(view))sets[w.dstSet][slot]=view;
            else if(const auto current=sets.find(w.dstSet);current!=sets.end())current->second.erase(slot);
        }
    }
    for(uint32_t n=0;n<copies;++n){
        const auto& c=sources[n];
        if(c.dstBinding)continue;
        for(uint32_t i=0;i<c.descriptorCount;++i){
            const auto update=[&](auto& tracked){
                VkImageView image=VK_NULL_HANDLE;
                if(const auto from=tracked.find(c.srcSet);!c.srcBinding&&from!=tracked.end()){
                    const auto src=from->second.find(c.srcArrayElement+i);
                    if(src!=from->second.end())image=src->second;
                }
                if(image)tracked[c.dstSet][c.dstArrayElement+i]=image;
                else if(const auto to=tracked.find(c.dstSet);to!=tracked.end())to->second.erase(c.dstArrayElement+i);
            };
            update(sets);
            if(trackAll)update(all);
        }
    }
}

void auroraWorld(Device* dev,const nlvk::FrameState& frame,const nlvk::AoSettings& settings){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    const auto style=NorthlightAurora::style(frame.map,settings.aurora,
                                            settings.live&&!settings.debug&&frame.camera&&frame.sky,
                                            frame.dayFraction,settings.foreverCelestial);
    const auto display=NorthlightAuroraSource::display(style);
    std::lock_guard<std::mutex> lock(objectLock);
    dev->aurora.enabled=display.changed();
    dev->aurora.angularEnabled.store(style.enabled,std::memory_order_relaxed);
    std::copy(display.emission.begin(),display.emission.end(),dev->aurora.style);
    dev->aurora.style[3]=display.intensity;
}

void auroraBindSets(VkCommandBuffer cb,VkPipelineLayout layout,uint32_t first,uint32_t count,const VkDescriptorSet* sets){
    if(first>2||count<=2-first)return;
    if(auto* replay=replayOf(cb)){
        replay->aurora.bindless=sets[2-first];
        replay->aurora.bindlessLayout=layout;
    }
}

void auroraPush(VkCommandBuffer cb,VkPipelineLayout layout,VkShaderStageFlags stages,uint32_t offset,uint32_t bytes,const void* values){
    if(!(stages&nlvk::aurora::stages))return;
    if(auto* replay=replayOf(cb)){
        auto& current=replay->aurora;
        if(stages==nlvk::aurora::stages&&offset==0&&bytes==nlvk::aurora::pushBytes){
            current.pushLayout=layout;
            std::memcpy(current.nativePush.data(),values,bytes);
        }else current.pushLayout=VK_NULL_HANDLE;
    }
}

nlvk::aurora::Draw auroraDraw(Device* dev,VkCommandBuffer cb,nlvk::aurora::Indirect indirect,bool screenOnly=false){
    using namespace nlvk::aurora;
    auto* replay=replayOf(cb);
    const bool sky=replay&&skyViewport(replay->aurora.viewport);
    const bool probe=auroraCaptureEnabled&&indirect.max==18&&capturing.load(std::memory_order_relaxed);
    if(probe){
        std::lock_guard<std::mutex> guard(objectLock);
        if(dev->aurora.probeDraws++<4)logf("AURORA probe indirect cb=%llx recording=%d pipeline=%llx sky=%d depth=%.8f..%.8f bindless=%llx set3=%llx",
            hid(cb),replay!=nullptr,hid(replay?replay->aurora.pipeline:VK_NULL_HANDLE),sky,
            replay?replay->aurora.viewport.minDepth:0.f,replay?replay->aurora.viewport.maxDepth:0.f,
            hid(replay?replay->aurora.bindless:VK_NULL_HANDLE),hid(replay?replay->set3:VK_NULL_HANDLE));
    }
    if(!sky||!replay->aurora.bindless||(!screenOnly&&!indirect.max))return {};
    auto& current=replay->aurora;
    Draw result;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        const auto variant=dev->aurora.variants.find(current.pipeline);
        if(variant==dev->aurora.variants.end()||(!variant->second.styled&&!variant->second.screen))return {};
        const auto slots=dev->aurora.descriptors.find(current.bindless);
        const auto all=dev->aurora.allDescriptors.find(current.bindless);
        const auto descriptor=[&](uint32_t slot){
            if(all==dev->aurora.allDescriptors.end())return VkImageView{};
            const auto found=all->second.find(slot);
            return found==all->second.end()?VkImageView{}:found->second;
        };
        const auto defaultView=descriptor(0);
        const auto backing=[&](VkImageView view){
            const auto found=dev->views.find(view);
            return found==dev->views.end()?VkImage{}:found->second.image;
        };
        const auto defaultImage=backing(defaultView);
        unsigned count=0,materials=0;
        bool repair=false;
        if(slots!=dev->aurora.descriptors.end())
            for(const auto& entry:slots->second){
                const auto view=dev->aurora.views.find(entry.second);
                if(view==dev->aurora.views.end())continue;
                const auto image=dev->aurora.images.find(view->second);
                if(!entry.first||entry.first>65535||image==dev->aurora.images.end()||!image->second.material)continue;
                if(count==slotLimit)return {};
                const unsigned tag=image->second.material;
                result.push.slots[count++]=(tag<<16)|entry.first;
                materials|=1u<<tag;
                // The authored green ribbon's adjacent second slot is still checked
                // by the fragment's actual record and must bind the native fallback.
                if(tag==4&&entry.first<65535){
                    const auto adjacent=descriptor(entry.first+1);
                    const auto adjacentImage=backing(adjacent);
                    const auto shape=dev->aurora.shapes.find(adjacentImage);
                    if(probe&&dev->aurora.probeDraws<=4){
                        const auto detail=shape!=dev->aurora.shapes.end()?shape->second:ImageShape{};
                        logf("AURORA probe fallback ribbonSlot=%u maskSlot=%u view=%llx image=%llx default=%llx:%llx format=%d size=%ux%u hash=%016llx",
                            entry.first,entry.first+1,hid(adjacent),hid(adjacentImage),hid(defaultView),hid(defaultImage),int(detail.format),
                            detail.extent.width,detail.extent.height,static_cast<unsigned long long>(detail.hash));
                    }
                    if(variant->second.repaired&&dev->aurora.maskResident.load(std::memory_order_acquire)&&indirect.max==18&&
                       indirect.stride==sizeof(VkDrawIndexedIndirectCommand)&&shape!=dev->aurora.shapes.end()&&failedTexture(shape->second)){
                        if(count==slotLimit)return {};
                        result.push.slots[count++]=(fallbackMask<<16)|(entry.first+1);
                        repair=true;
                    }
                }
            }
        indirect.records=replay->set3;
        if(!screenOnly&&capturing.load(std::memory_order_relaxed)&&indirect.records)current.witness={indirect,result.push,current.bindless};
        const auto pair=[](unsigned tags){
            return ((tags&0x1e)&&(tags&(1u<<5)))||
                   ((tags&((1u<<4)|(1u<<8)))&&(tags&(1u<<6)))||
                   ((tags&0x700)&&(tags&(1u<<11)));
        };
        const bool hasPair=pair(materials);
        const auto layout=variant->second.layout;
        if(probe&&dev->aurora.probeDraws<=4)logf("AURORA probe slots=%u materials=%x style=%d pushLayout=%llx bindlessLayout=%llx expected=%llx",
            count,materials,dev->aurora.enabled,hid(current.pushLayout),hid(current.bindlessLayout),hid(layout));
        const auto bound=dev->aurora.layouts.find(current.bindlessLayout);
        const auto expected=dev->aurora.layouts.find(layout);
        const bool angularOn=dev->aurora.angularEnabled.load(std::memory_order_relaxed);
        const VkPipeline styledPipe=dev->aurora.enabled?(repair?variant->second.repaired:variant->second.styled):VK_NULL_HANDLE;
        const VkPipeline angularPipe=angularOn?(repair?variant->second.angularRepaired:variant->second.angularStyled):VK_NULL_HANDLE;
        // HDR reserves one word for gain and the exact fallback sampler
        // identities. The native and angular transfers retain all 28 slots.
        if(count<slotLimit&&!replay->activeQueries&&layerHdrPeak(dev)>0&&replay->set3){
            unsigned available=materials;
            for(unsigned binding=0;binding<2;++binding){
                const auto image=dev->aurora.images.find(skyFallbackImage(dev,cb,binding));
                if(image==dev->aurora.images.end())continue;
                const auto tag=image->second.material;
                if(!tag||tag>11)continue;
                available|=1u<<tag;
                result.screenFallback|=uint16_t(tag<<(binding*8));
            }
            if(repair||pair(available))
                result.screen=repair?(styledPipe?variant->second.screenRepaired:VK_NULL_HANDLE):variant->second.screen;
        }
        if((!result.screen&&((!repair&&!hasPair)||(!styledPipe&&!angularPipe)))||!dev->aurora.layouts.count(current.pushLayout)||
           bound==dev->aurora.layouts.end()||expected==dev->aurora.layouts.end()||
           !std::equal(bound->second.sets.begin(),bound->second.sets.begin()+3,expected->second.sets.begin()))return {};
        result.original=variant->second.original;result.originalLayout=layout;
        result.styled=hasPair||repair?styledPipe:VK_NULL_HANDLE;
        result.styledLayout=repair?variant->second.repairedLayout:layout;
        result.angular=hasPair||repair?angularPipe:VK_NULL_HANDLE;
        result.angularLayout=variant->second.angularLayout;
        if(repair)result.mask=dev->aurora.mask.descriptor;
        result.previous=current.nativePush;
        std::copy_n(dev->aurora.style,4,result.push.style);
        if(!screenOnly&&current.witness.call.records&&!repair&&result.styled)current.witness.styled=true;
        if(!dev->aurora.readyLogged){
            logf("AURORA material table verified slots=%u day transfer=(%.3f %.3f %.3f %.2f)",
                count,result.push.style[0],result.push.style[1],result.push.style[2],result.push.style[3]);
            dev->aurora.readyLogged=true;
        }
    }
    return result;
}

template<class Submit> void auroraSubmit(Device* dev,VkCommandBuffer cb,const nlvk::aurora::Draw& draw,const Submit& submit,bool game=false){
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.styled);
    if(draw.mask)dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.styledLayout,4,1,&draw.mask,0,nullptr);
    dev->CmdPushConstants(cb,draw.styledLayout,nlvk::aurora::stages,0,sizeof draw.push,&draw.push);
    submit(dev,cb);
    dev->CmdPushConstants(cb,draw.originalLayout,nlvk::aurora::stages,0,uint32_t(draw.previous.size()),draw.previous.data());
    if(game)restoreEffectBind(dev,cb,draw.original);
    else dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.original);
}

template<class Submit>
void emitSkyLight(Device* device,VkCommandBuffer command,const nlvk::aurora::Draw& draw,const Submit& submit){
    device->CmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.screen);
    if(draw.mask)device->CmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.styledLayout,4,1,&draw.mask,0,nullptr);
    device->CmdPushConstants(command,draw.styledLayout,nlvk::aurora::stages,0,sizeof draw.push,&draw.push);
    submit(device,command);
}

template<class Submit>
void recordSkyEmission(ReplayList* replay,const nlvk::aurora::Draw& draw,const Submit& submit){
    if(!replay||replay->broken||replay->activeQueries||!draw.screen)return;
    const auto emit=[draw,submit](Device* device,VkCommandBuffer command){
        emitSkyLight(device,command,draw,submit);
        // This is a separate private render pass. No client state is mutated.
    };
    replay->ops.push_back({ReplayOp::SkyEmission,draw.original,emit});
    ++replay->skyEmitterDraws;
}

nlvk::aurora::Draw ribbonScreen(nlvk::aurora::Draw draw){
    draw.push.slots[nlvk::aurora::slotLimit-1]=(uint32_t(skyAuroraGain()*4096.f+0.5f)<<16)|draw.screenFallback;
    return draw;
}

template<class Submit>
void replayRibbonDraw(VkCommandBuffer cb,const nlvk::aurora::Draw& draw,const Submit& original){
    if(draw.screen)recordSkyEmission(replayOf(cb),ribbonScreen(draw),original);
}

template<class Submit>
void auroraIndirectCount(Device* dev,VkCommandBuffer cb,nlvk::DrawClass cls,
                         const nlvk::aurora::Indirect& args,const Submit& original){
    const auto styled=auroraDraw(dev,cb,args);
    // A repaired ribbon becomes visible only if the late pass succeeds.
    if(!styled.mask)replayRibbonDraw(cb,styled,original);
    // Inspect the native call once, before a styled callback could restore
    // a game pipeline inside the private FP16 render pass.
    if(auto* list=replayOf(cb);list&&nlvk::aurora::skyViewport(list->aurora.viewport))
        replayStarDraw(cb,*list,original,false);
    if(styled.angular){
        if(auto* replay=replayOf(cb)){
            replay->aurora.angularDraw=styled;replay->aurora.angularCall=args;
            replay->aurora.angularStateEnd=replay->ops.size();
        }
    }
    if(styled.styled){
        if(styled.mask){
            auto* replay=replayOf(cb);
            replay->aurora.late=styled;replay->aurora.lateCall=args;
            replay->aurora.lateStateEnd=replay->ops.size();
            original(dev,cb);
            replayDraw(cb,cls,original,1,false,false,0,0,false);
        }else{
            const auto draw=[=](Device* device,VkCommandBuffer command){auroraSubmit(device,command,styled,original);};
            auroraSubmit(dev,cb,styled,original,true);
            replayDraw(cb,cls,draw,1,false,false,0,0,false);
        }
    }else{
        original(dev,cb);
        replayDraw(cb,cls,original,1,false,false,0,0,false);
    }
    const ReplayIndirect call{args.args,args.count,args.argsOffset,args.countOffset,args.max,args.stride,true};
    if(args.max)replayActorDraw(cb,0,0,0,call,original);
    if(args.max)replayReceiverDraw(cb,cls,0,0,call,original);
}

auto lateAuroraDraw(const nlvk::aurora::Indirect& call){
    return [call](Device* device,VkCommandBuffer command){
        const auto next=call.khr?device->CmdDrawIndexedIndirectCountKHR:device->CmdDrawIndexedIndirectCount;
        next(command,call.args,call.argsOffset,call.count,call.countOffset,call.max,call.stride);
    };
}

const ReplayList* auroraReplay(Device* dev,VkCommandBuffer cb,const OpenPass& pass,VkRenderPass resume){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if(!resume)return nullptr;
    for(const auto secondary:pass.secondaries){
        ReplayList* list=nullptr;
        {
            std::scoped_lock guard(replayLock,objectLock);
            const auto found=dev->replayLists.find(secondary);
            if(found!=dev->replayLists.end())list=found->second.get();
            if(!list||!compatibleScenePassLocked(dev,pass.rp,list->inheritedPass))continue;
        }
        if(!list->active||list->broken||!list->aurora.late.styled||
           (list->inheritedFramebuffer&&list->inheritedFramebuffer!=pass.fb))continue;
        auto& current=list->aurora;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=resume;begin.framebuffer=pass.fb;begin.renderArea=pass.area;
        VkMemoryBarrier attachments{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        attachments.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        attachments.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|
                                  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        constexpr VkPipelineStageFlags stages=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dev->CmdPipelineBarrier(cb,stages,stages,0,1,&attachments,0,nullptr,0,nullptr);
        dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
        for(size_t i=0;i<current.lateStateEnd;++i){
            const auto& op=list->ops[i];
            if(op.kind==ReplayOp::State)op.run(dev,cb);
        }
        auroraSubmit(dev,cb,current.late,lateAuroraDraw(current.lateCall));
        dev->CmdEndRenderPass(cb);
        if(current.witness.call.records)current.witness.styled=true;
        return current.late.screen?list:nullptr;
    }
    return nullptr;
}
