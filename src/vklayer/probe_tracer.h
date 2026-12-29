#pragma once
// The queue owner's half of the probe ray batches: records a batch, submits it, and picks the answers up on a later submit.
// `Dev` is the layer's Device, or anything with the same Vulkan members.
#include "probe_index.h"
#include <atomic>

namespace nlvk {
template<class Dev> class ProbeTracer {
public:
    using Index=ProbeIndex<Dev>;
    using Mailbox=ProbeBatchMailbox<Index>;
    struct Counts {unsigned builds=0,submitted=0,answered=0;};

    // Solver thread. False: nobody will answer a batch.
    bool usable()const{return ready_.load(std::memory_order_acquire)&&!off_.load(std::memory_order_relaxed);}
    bool off()const{return off_.load(std::memory_order_relaxed);}

    // Solver thread, before its first batch, so compiling the shader costs no frame time. Null when ready, otherwise why not.
    const char* prepare(Dev* dev,const uint32_t* code,size_t bytes,VkPipelineCache cache){
        std::lock_guard<std::mutex> lock(mutex_);
        const char* failed=create(dev,code,bytes,cache);
        if(failed){destroy(dev);off_.store(true,std::memory_order_relaxed);}
        else ready_.store(true,std::memory_order_release);
        return failed;
    }

    // Only for unprotected queues.
    void addQueue(Dev* dev,VkQueue queue,uint32_t family){
        if(!dev->rayQuery.ready||!queue||family!=dev->rayQuery.queueFamily)return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(std::find(queues_.begin(),queues_.end(),queue)==queues_.end())queues_.push_back(queue);
    }

    // After each game submit, by the thread that owns `queue`. Never waits. Returns the reason when tracing just ended for good.
    const char* pump(Dev* dev,Mailbox& mailbox,VkQueue queue){
        if(!usable())return nullptr;
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock||off())return nullptr;
        if(pending_){
            const VkResult done=dev->WaitForFences(dev->handle,1,&fence_,VK_TRUE,0);
            if(done==VK_TIMEOUT)return nullptr;
            // The GPU may still be using everything, so all of it stays until drain().
            if(done!=VK_SUCCESS)return stop(mailbox,"lost the fence");
            pending_=false;
            if(!answer(dev,mailbox))return stop(mailbox,"can't read the results");
        }
        // One queue only: the index is built on it and nothing carries it over to another.
        if(queue_?queue!=queue_:std::find(queues_.begin(),queues_.end(),queue)==queues_.end())return nullptr;
        batch_=mailbox.take();
        if(!batch_)return nullptr;
        const VkResult sent=submit(dev,queue);
        if(sent==VK_SUCCESS){
            queue_=queue;pending_=true;failures_=0;++counts_.submitted;
            if(!batch_->index->built){batch_->index->built=true;++counts_.builds;}
            return nullptr;
        }
        if(sent==VK_ERROR_DEVICE_LOST)return stop(mailbox,"device lost");
        const char* ended=nullptr;
        if(++failures_>=MaxFailures)ended=stop(mailbox,"submits keep failing");
        else mailbox.finish({});
        batch_.reset();
        return ended;
    }

    // Waits for the GPU and frees everything. The solver thread must have ended.
    Counts drain(Dev* dev,Mailbox& mailbox){
        std::lock_guard<std::mutex> lock(mutex_);
        if(pending_&&dev->WaitForFences(dev->handle,1,&fence_,VK_TRUE,UINT64_MAX)!=VK_SUCCESS)dev->DeviceWaitIdle(dev->handle);
        pending_=false;
        mailbox.finish({});
        batch_.reset();
        destroy(dev);
        ready_.store(false,std::memory_order_release);
        queues_.clear();queue_=VK_NULL_HANDLE;
        return counts_;
    }

private:
    static constexpr unsigned MaxFailures=3;
    struct Buffer {VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;void* map=nullptr;bool coherent=false;};

    const char* stop(Mailbox& mailbox,const char* why){
        off_.store(true,std::memory_order_relaxed);
        mailbox.finish({});
        return why;
    }

    bool answer(Dev* dev,Mailbox& mailbox){
        if(dev->ResetFences(dev->handle,1,&fence_)!=VK_SUCCESS)return false;
        if(!hits_.coherent){
            VkMappedMemoryRange range{};
            range.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;range.memory=hits_.memory;range.size=VK_WHOLE_SIZE;
            if(dev->InvalidateMappedMemoryRanges(dev->handle,1,&range)!=VK_SUCCESS)return false;
        }
        const auto* hits=static_cast<const ProbeHitResult*>(hits_.map);
        mailbox.finish(typename Mailbox::Results(hits,hits+batch_->input.size()));
        batch_.reset();
        ++counts_.answered;
        return true;
    }

    VkResult submit(Dev* dev,VkQueue queue){
        const auto& batch=*batch_;
        auto& index=*batch.index;
        const uint32_t count=uint32_t(batch.input.size());
        std::memcpy(rays_.map,batch.input.data(),count*sizeof(ProbeHitRay));
        VkWriteDescriptorSetAccelerationStructureKHR scene{};
        scene.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        scene.accelerationStructureCount=1;scene.pAccelerationStructures=&index.top;
        VkWriteDescriptorSet write{};
        write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;write.pNext=&scene;
        write.dstSet=set_;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        dev->UpdateDescriptorSets(dev->handle,1,&write,0,nullptr);

        VkCommandBufferBeginInfo begin{};
        begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if(const VkResult r=dev->BeginCommandBuffer(commands_,&begin);r!=VK_SUCCESS)return r;
        constexpr auto build=VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        constexpr auto wrote=VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,reads=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        if(!index.built){
            const VkAccelerationStructureBuildRangeInfoKHR *bottom=index.bottomRanges,*top=&index.topRange;
            dev->rayQuery.CmdBuildAccelerationStructuresKHR(commands_,1,&index.bottomBuild,&bottom);
            barrier(dev,build,wrote,build,reads|wrote);   // both builds use the same scratch memory
            dev->rayQuery.CmdBuildAccelerationStructuresKHR(commands_,1,&index.topBuild,&top);
            barrier(dev,build,wrote,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,reads);
        }
        dev->CmdBindPipeline(commands_,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_);
        dev->CmdBindDescriptorSets(commands_,VK_PIPELINE_BIND_POINT_COMPUTE,layout_,0,1,&set_,0,nullptr);
        const ProbeHitPush push{count,ProbeHitMargin,index.scene.needleError};
        dev->CmdPushConstants(commands_,layout_,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof push,&push);
        dev->CmdDispatch(commands_,(count+63)/64,1,1);
        barrier(dev,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        if(const VkResult r=dev->EndCommandBuffer(commands_);r!=VK_SUCCESS)return r;
        VkSubmitInfo info{};
        info.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;info.commandBufferCount=1;info.pCommandBuffers=&commands_;
        return dev->QueueSubmit(queue,1,&info,fence_);
    }
    void barrier(Dev* dev,VkPipelineStageFlags from,VkAccessFlags wrote,VkPipelineStageFlags to,VkAccessFlags uses){
        VkMemoryBarrier memory{};
        memory.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;memory.srcAccessMask=wrote;memory.dstAccessMask=uses;
        dev->CmdPipelineBarrier(commands_,from,to,0,1,&memory,0,nullptr,0,nullptr);
    }

    const char* create(Dev* dev,const uint32_t* code,size_t bytes,VkPipelineCache cache){
        const VkDevice vk=dev->handle;
        constexpr VkMemoryPropertyFlags visible=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,coherent=VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if(!allocate(dev,rays_,VkDeviceSize(ProbeBatchRays)*sizeof(ProbeHitRay),visible|coherent,visible|coherent)||
           !allocate(dev,hits_,VkDeviceSize(ProbeBatchRays)*sizeof(ProbeHitResult),visible|VK_MEMORY_PROPERTY_HOST_CACHED_BIT,visible|coherent))
            return "ray buffers failed";

        VkDescriptorSetLayoutBinding bindings[3]{};
        for(uint32_t i=0;i<3;++i)
            bindings[i]={i,i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo sets{};
        sets.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;sets.bindingCount=3;sets.pBindings=bindings;
        const VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};
        VkDescriptorPoolCreateInfo descriptors{};
        descriptors.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        descriptors.maxSets=1;descriptors.poolSizeCount=2;descriptors.pPoolSizes=sizes;
        if(dev->CreateDescriptorSetLayout(vk,&sets,nullptr,&setLayout_)!=VK_SUCCESS||
           dev->CreateDescriptorPool(vk,&descriptors,nullptr,&descriptors_)!=VK_SUCCESS)return "descriptors failed";
        VkDescriptorSetAllocateInfo one{};
        one.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        one.descriptorPool=descriptors_;one.descriptorSetCount=1;one.pSetLayouts=&setLayout_;
        if(dev->AllocateDescriptorSets(vk,&one,&set_)!=VK_SUCCESS)return "descriptors failed";
        const VkDescriptorBufferInfo buffers[]={{rays_.buffer,0,VK_WHOLE_SIZE},{hits_.buffer,0,VK_WHOLE_SIZE}};
        VkWriteDescriptorSet write{};
        write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;write.dstSet=set_;write.dstBinding=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.descriptorCount=1;
        for(const auto& buffer:buffers){
            write.pBufferInfo=&buffer;
            dev->UpdateDescriptorSets(vk,1,&write,0,nullptr);
            ++write.dstBinding;
        }

        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(ProbeHitPush)};
        VkPipelineLayoutCreateInfo layout{};
        layout.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout.setLayoutCount=1;layout.pSetLayouts=&setLayout_;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
        VkShaderModuleCreateInfo shader{};
        shader.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;shader.codeSize=bytes;shader.pCode=code;
        VkShaderModule module=VK_NULL_HANDLE;
        if(dev->CreatePipelineLayout(vk,&layout,nullptr,&layout_)!=VK_SUCCESS||
           dev->CreateShaderModule(vk,&shader,nullptr,&module)!=VK_SUCCESS)return "shader failed";
        VkComputePipelineCreateInfo pipeline{};
        pipeline.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;pipeline.layout=layout_;
        pipeline.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pipeline.stage.module=module;pipeline.stage.pName="main";
        const VkResult compiled=dev->CreateComputePipelines(vk,cache,1,&pipeline,nullptr,&pipeline_);
        dev->DestroyShaderModule(vk,module,nullptr);
        if(compiled!=VK_SUCCESS)return "shader failed";

        VkCommandPoolCreateInfo pool{};
        pool.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=dev->rayQuery.queueFamily;
        if(dev->CreateCommandPool(vk,&pool,nullptr,&pool_)!=VK_SUCCESS)return "command buffer failed";
        VkCommandBufferAllocateInfo commands{};
        commands.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        commands.commandPool=pool_;commands.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;commands.commandBufferCount=1;
        if(dev->AllocateCommandBuffers(vk,&commands,&commands_)!=VK_SUCCESS)return "command buffer failed";
        if(!dev->setDeviceLoaderData)*reinterpret_cast<void**>(commands_)=*reinterpret_cast<void**>(vk);
        else if(dev->setDeviceLoaderData(vk,commands_)!=VK_SUCCESS)return "command buffer failed";
        VkFenceCreateInfo fence{};
        fence.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        return dev->CreateFence(vk,&fence,nullptr,&fence_)==VK_SUCCESS?nullptr:"fence failed";
    }

    bool allocate(Dev* dev,Buffer& out,VkDeviceSize bytes,VkMemoryPropertyFlags preferred,VkMemoryPropertyFlags fallback){
        VkBufferCreateInfo info{};
        info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;info.size=bytes;info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if(dev->CreateBuffer(dev->handle,&info,nullptr,&out.buffer)!=VK_SUCCESS)return false;
        VkMemoryRequirements need{};
        dev->GetBufferMemoryRequirements(dev->handle,out.buffer,&need);
        const auto& types=dev->memory;
        const auto find=[&](VkMemoryPropertyFlags wanted){
            uint32_t type=0;
            while(type<types.memoryTypeCount&&(!(need.memoryTypeBits>>type&1)||(types.memoryTypes[type].propertyFlags&wanted)!=wanted))++type;
            return type;
        };
        uint32_t type=find(preferred);
        if(type==types.memoryTypeCount)type=find(fallback);
        if(type==types.memoryTypeCount)return false;
        out.coherent=(types.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
        VkMemoryAllocateInfo request{};
        request.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;request.allocationSize=need.size;request.memoryTypeIndex=type;
        return dev->AllocateMemory(dev->handle,&request,nullptr,&out.memory)==VK_SUCCESS&&
            dev->BindBufferMemory(dev->handle,out.buffer,out.memory,0)==VK_SUCCESS&&
            dev->MapMemory(dev->handle,out.memory,0,VK_WHOLE_SIZE,0,&out.map)==VK_SUCCESS;
    }

    void destroy(Dev* dev){
        const VkDevice vk=dev->handle;
        if(fence_)dev->DestroyFence(vk,fence_,nullptr);
        if(pool_)dev->DestroyCommandPool(vk,pool_,nullptr);
        if(pipeline_)dev->DestroyPipeline(vk,pipeline_,nullptr);
        if(layout_)dev->DestroyPipelineLayout(vk,layout_,nullptr);
        if(descriptors_)dev->DestroyDescriptorPool(vk,descriptors_,nullptr);
        if(setLayout_)dev->DestroyDescriptorSetLayout(vk,setLayout_,nullptr);
        for(Buffer* b:{&rays_,&hits_}){
            if(b->buffer)dev->DestroyBuffer(vk,b->buffer,nullptr);
            if(b->memory)dev->FreeMemory(vk,b->memory,nullptr);   // unmaps
            *b=Buffer{};
        }
        fence_=VK_NULL_HANDLE;pool_=VK_NULL_HANDLE;commands_=VK_NULL_HANDLE;pipeline_=VK_NULL_HANDLE;layout_=VK_NULL_HANDLE;
        descriptors_=VK_NULL_HANDLE;set_=VK_NULL_HANDLE;setLayout_=VK_NULL_HANDLE;
    }

    std::mutex mutex_;
    std::atomic<bool> ready_{false},off_{false};
    std::vector<VkQueue> queues_;
    VkQueue queue_=VK_NULL_HANDLE;   // the one that got the first batch
    std::shared_ptr<const ProbeBatch<Index>> batch_;   // keeps the index alive while the GPU reads it
    bool pending_=false;
    unsigned failures_=0;   // in a row
    Counts counts_;
    Buffer rays_,hits_;
    VkCommandPool pool_=VK_NULL_HANDLE;VkCommandBuffer commands_=VK_NULL_HANDLE;VkFence fence_=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_=VK_NULL_HANDLE;VkDescriptorPool descriptors_=VK_NULL_HANDLE;VkDescriptorSet set_=VK_NULL_HANDLE;
    VkPipelineLayout layout_=VK_NULL_HANDLE;VkPipeline pipeline_=VK_NULL_HANDLE;
};
}
