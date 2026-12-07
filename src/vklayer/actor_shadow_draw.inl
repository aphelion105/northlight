struct ActorRows {const SetBinding *records=nullptr,*rows=nullptr;};
ActorRows actorRows(Device* dev,const ReplayOp& op){
    auto set=dev->sets.find(op.actor.set);
    if(set==dev->sets.end())return {};
    ActorRows out;
    for(const auto& item:set->second)if(item.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
        if(item.binding==0)out.records=&item;
        if(item.binding==1)out.rows=&item;
    }
    return out;
}

bool actorProjectionMatches(Device* dev,const ReplayOp& op,const nlvk::Projection& world){
    if(!op.instances||op.instances>64||!skinnedActor(dev,op))return false;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto [records,rows]=actorRows(dev,op);
    if(!records||!rows)return false;
    const auto bytes=[&](const SetBinding& binding,VkDeviceSize offset,size_t size){
        if(offset>binding.range||size>binding.range-offset||offset>UINT64_MAX-binding.offset)
            return static_cast<const unsigned char*>(nullptr);
        return bufferBytes(dev,binding.buffer,binding.offset+offset,size);
    };
    for(uint32_t i=0;i<op.instances;++i){
        const auto* record=bytes(*records,(VkDeviceSize(op.actor.instance)+i)*160+152,4);
        if(!record)return false;
        uint32_t block;std::memcpy(&block,record,sizeof block);
        const auto* matrix=block?bytes(*rows,(VkDeviceSize(block)+ProjectionRow)*16,64):nullptr;
        if(!matrix)return false;
        float values[16];std::memcpy(values,matrix,sizeof values);
        nlvk::Projection p;
        if(!projectionAt(values,p)||p.px!=world.px||p.py!=world.py||p.nearZ!=world.nearZ||p.farZ!=world.farZ)return false;
    }
    return true;
}

// The descriptor is owned by the command recording, like the other effect inputs.
bool actorReplaySet(Device* dev,HostFrame& frame){
    if(!frame.actorSunSet){
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=dev->actorSun.pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&dev->actorSun.constants;
        if(dev->AllocateDescriptorSets(dev->handle,&alloc,&frame.actorSunSet)!=VK_SUCCESS)return false;
        const VkDescriptorBufferInfo buffer{frame.regs,0,128};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=frame.actorSunSet;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo=&buffer;
        dev->UpdateDescriptorSets(dev->handle,1,&write,0,nullptr);
    }
    return true;
}

#include "actor_shadow_selection.inl"

struct ActorProjectionDraws {unsigned direct=0,indirect=0;};
ActorProjectionDraws replayActorProjection(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,
                               const nlvk::FrameState& state,
                               const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,
                               VkRenderPass pass,VkFramebuffer framebuffer,uint32_t width,uint32_t height,
                               const float (&matrix)[4][4],bool colour,const char* name,const VkViewport* projectedViewport=nullptr,
                               const std::unordered_set<const ReplayOp*>* dropped=nullptr){
    constexpr auto shaders=VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_UNIFORM_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT};
    dev->CmdPipelineBarrier(cb,shaders,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&before,0,nullptr,0,nullptr);
    float constants[32];
    std::memcpy(constants,matrix,sizeof matrix);
    std::memcpy(constants+16,state.projectionRows,sizeof state.projectionRows);
    dev->CmdUpdateBuffer(cb,frame.regs,0,sizeof constants,constants);
    const VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_UNIFORM_READ_BIT};
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,shaders,0,1,&after,0,nullptr,0,nullptr);

    HostStage stage(dev,cb,name);
    VkClearValue clears[2]{};clears[0].depthStencil={1.f,0};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=pass;begin.framebuffer=framebuffer;begin.renderArea={{0,0},{width,height}};
    begin.clearValueCount=colour?2:1;begin.pClearValues=clears;
    dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport=projectedViewport?*projectedViewport:VkViewport{0,0,float(width),float(height),0,1};
    const VkRect2D scissor{{0,0},{width,height}};
    ActorProjectionDraws draws;
    for(const auto secondary:world.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> guard(replayLock);
            const auto journal=dev->replayLists.find(secondary);
            if(journal!=dev->replayLists.end())list=journal->second.get();
        }
        if(!list||list->broken||!list->active||!list->actorDraws||!list->inheritedPass)continue;
        nlvk::actor_shadow::Variant variant;
        for(const auto& op:list->ops){
            if(op.kind==ReplayOp::State){op.run(dev,cb);continue;}
            if(op.kind==ReplayOp::Pipeline){
                std::lock_guard<std::mutex> guard(objectLock);
                const auto found=variants.find(op.pipeline);
                variant=found==variants.end()?nlvk::actor_shadow::Variant{}:found->second;
                continue;
            }
            if(op.kind!=ReplayOp::Actor||!variant.pipeline)continue;
            VkPipeline pipeline=variant.pipeline;
            if(dropped&&dropped->count(&op))continue;
            if(op.instances){
                if(!actorProjectionMatches(dev,op,state.projection))continue;
                ++draws.direct;
            }else{
                if(!variant.indirect||list->inheritedPass!=world.rp)continue;
                std::lock_guard<std::mutex> guard(objectLock);
                const auto [records,rows]=actorRows(dev,op);
                if(!records||!rows)continue;
                pipeline=variant.indirect;
                ++draws.indirect;
            }
            dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
            dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,variant.layout,4,1,&frame.actorSunSet,0,nullptr);
            dev->CmdSetViewport(cb,0,1,&viewport);
            dev->CmdSetScissor(cb,0,1,&scissor);
            op.run(dev,cb);
        }
    }
    dev->CmdEndRenderPass(cb);
    return draws;
}

const HostTarget* drawActorSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,
                               const nlvk::FrameState& state,const SunRasterRows& sunRows,const float* pivot,const nlvk::AoSettings& settings){
    if(!dev->actorSun.enabled||!frame.regs||!state.hazeInputs)return nullptr;
    const auto pass=dev->actorSun.pass;
    if(!pass)return nullptr;
    const HostTarget* map=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        for(const auto& item:frame.targets)if(!std::strcmp(item.first,"actor sun map"))map=&item.second;
        if(!map){
            frame.targets.emplace_back("actor sun map",HostTarget{});
            auto& target=frame.targets.back().second;
            if(!hostImage(dev,SunMapSize,SunMapSize,VK_FORMAT_D32_SFLOAT,target,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,1,VK_IMAGE_ASPECT_DEPTH_BIT)){
                hostFreeImage(dev,target);return nullptr;
            }
            map=&target;
        }
        if(!map->view)return nullptr;
        framebuffer=hostFramebuffer(dev,frame,pass,{map->view},SunMapSize,SunMapSize);
        if(!framebuffer)return nullptr;
        if(!actorReplaySet(dev,frame))return nullptr;
    }

    // Column-major transform from the stock clip coordinates to conventional
    // (non-reversed) actor depth. Clip w is the original view-space distance.
    float matrix[4][4]{};
    for(unsigned row=0;row<3;++row){
        const float sign=row==2?-1.f:1.f;
        for(unsigned axis=0;axis<3;++axis){
            float value=0;
            for(unsigned k=0;k<3;++k)value+=sunRows[row][k]*state.inverseView[axis*4+k];
            const float scale=axis==0?1.f/state.projection.px:axis==1?-1.f/state.projection.py:1.f;
            matrix[axis][row]=value*sign*scale;
        }
        float offset=sunRows[row][3];
        for(unsigned k=0;k<3;++k)offset+=sunRows[row][k]*(state.position[k]-sunRows[3][k]);
        matrix[3][row]=row==2?1.f-offset:offset;
    }
    matrix[3][3]=1.f;
    const auto dropped=selectActorCasters(dev,world,state,dev->actorSun.variants,pivot,settings);
    const auto draws=replayActorProjection(dev,cb,frame,world,state,dev->actorSun.variants,pass,framebuffer,
                                           SunMapSize,SunMapSize,matrix,false,"actor sun map",nullptr,&dropped);
    if(!draws.direct&&!draws.indirect)return nullptr;
    if(!dev->actorSun.drawn.exchange(true))logf("STATICSUN actors active map=%s direct draws=%u",state.map,draws.direct);
    if(draws.indirect&&!dev->actorSun.indirectDrawn.exchange(true))logf("STATICSUN actor indirect replay batches=%u",draws.indirect);
    record(cb,fmt("NORTHLIGHT_ACTOR_SUN_PASS direct=%u indirect=%u",draws.direct,draws.indirect));
    return map;
}
