// 6-face 32x32 RGBA16F Aurora angular radiance capture and async readback into
// NorthlightAuroraSource::Snapshot for Probe GI (plan slice 5, step 9).
#include "../sky/aurora_angular_integrate.h"

static void auroraFreeAngularResources(Device* dev,nlvk::aurora::AngularCapture& a){
    const VkDevice vk=dev->handle;
    if(a.done){
        if(a.pending)dev->WaitForFences(vk,1,&a.done,VK_TRUE,UINT64_MAX);
        dev->DestroyFence(vk,a.done,nullptr);
    }
    if(a.stagingMapped)dev->UnmapMemory(vk,a.stagingMemory);
    if(a.staging)dev->DestroyBuffer(vk,a.staging,nullptr);
    if(a.stagingMemory)dev->FreeMemory(vk,a.stagingMemory,nullptr);
    if(a.cameraMapped)dev->UnmapMemory(vk,a.cameraMemory);
    if(a.cameraBuffer)dev->DestroyBuffer(vk,a.cameraBuffer,nullptr);
    if(a.cameraMemory)dev->FreeMemory(vk,a.cameraMemory,nullptr);
    if(a.framebuffer)dev->DestroyFramebuffer(vk,a.framebuffer,nullptr);
    if(a.view)dev->DestroyImageView(vk,a.view,nullptr);
    if(a.image)dev->DestroyImage(vk,a.image,nullptr);
    if(a.memory)dev->FreeMemory(vk,a.memory,nullptr);
    if(a.pool)dev->DestroyDescriptorPool(vk,a.pool,nullptr);
    if(a.setLayout)dev->DestroyDescriptorSetLayout(vk,a.setLayout,nullptr);
    if(a.renderPass)dev->DestroyRenderPass(vk,a.renderPass,nullptr);
    a={};
}

void auroraFreeAngular(Device* dev){
    auroraFreeAngularResources(dev,dev->aurora.angular);
    dev->aurora.giSource.reset();
}

// Caller holds dev->aurora.pipelineLock.
bool auroraAngularInit(Device* dev){
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(dev->aurora.angular.framebuffer)return true;
    }
    if(!dev->aurora.geometryShader)return false;
    nlvk::aurora::AngularCapture a{};
    const VkDevice vk=dev->handle;
    constexpr uint32_t N=nlvk::aurora::AngularCapture::Size;

    VkAttachmentDescription att{};
    att.format=VK_FORMAT_R16G16B16A16_SFLOAT;
    att.samples=VK_SAMPLE_COUNT_1_BIT;
    att.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const VkAttachmentReference colorRef{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount=1;
    subpass.pColorAttachments=&colorRef;
    VkSubpassDependency dep{};
    dep.srcSubpass=0;dep.dstSubpass=VK_SUBPASS_EXTERNAL;
    dep.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount=1;rpi.pAttachments=&att;
    rpi.subpassCount=1;rpi.pSubpasses=&subpass;
    rpi.dependencyCount=1;rpi.pDependencies=&dep;
    if(dev->CreateRenderPass(vk,&rpi,nullptr,&a.renderPass)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    const VkDescriptorSetLayoutBinding bindings[2]={
        {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
        {1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_GEOMETRY_BIT,nullptr},
    };
    VkDescriptorSetLayoutCreateInfo dsl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dsl.bindingCount=2;dsl.pBindings=bindings;
    if(dev->CreateDescriptorSetLayout(vk,&dsl,nullptr,&a.setLayout)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    const VkDescriptorPoolSize poolSizes[2]={
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1},
    };
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets=1;dpi.poolSizeCount=2;dpi.pPoolSizes=poolSizes;
    if(dev->CreateDescriptorPool(vk,&dpi,nullptr,&a.pool)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool=a.pool;dsai.descriptorSetCount=1;dsai.pSetLayouts=&a.setLayout;
    if(dev->AllocateDescriptorSets(vk,&dsai,&a.descriptor)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    constexpr VkDeviceSize cameraBytes=80;
    VkBufferCreateInfo cbi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    cbi.size=cameraBytes;cbi.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if(dev->CreateBuffer(vk,&cbi,nullptr,&a.cameraBuffer)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}
    VkMemoryRequirements creq{};
    dev->GetBufferMemoryRequirements(vk,a.cameraBuffer,&creq);
    const uint32_t cmem=deviceMemoryType(dev,creq.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo cai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    cai.allocationSize=creq.size;cai.memoryTypeIndex=cmem;
    if(cmem==~0u||dev->AllocateMemory(vk,&cai,nullptr,&a.cameraMemory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,a.cameraBuffer,a.cameraMemory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,a.cameraMemory,0,cameraBytes,0,&a.cameraMapped)!=VK_SUCCESS){
        auroraFreeAngularResources(dev,a);return false;
    }
    const VkDescriptorBufferInfo uboInfo{a.cameraBuffer,0,cameraBytes};
    VkWriteDescriptorSet uboWrite{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    uboWrite.dstSet=a.descriptor;uboWrite.dstBinding=1;uboWrite.descriptorCount=1;
    uboWrite.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;uboWrite.pBufferInfo=&uboInfo;
    dev->UpdateDescriptorSets(vk,1,&uboWrite,0,nullptr);

    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType=VK_IMAGE_TYPE_2D;ii.format=VK_FORMAT_R16G16B16A16_SFLOAT;
    ii.extent={N,N,1};ii.mipLevels=1;ii.arrayLayers=6;ii.samples=VK_SAMPLE_COUNT_1_BIT;
    ii.tiling=VK_IMAGE_TILING_OPTIMAL;
    ii.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ii.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
    if(dev->CreateImage(vk,&ii,nullptr,&a.image)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}
    VkMemoryRequirements ireq{};
    dev->GetImageMemoryRequirements(vk,a.image,&ireq);
    const uint32_t imem=deviceMemoryType(dev,ireq.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo iai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    iai.allocationSize=ireq.size;iai.memoryTypeIndex=imem;
    if(imem==~0u||dev->AllocateMemory(vk,&iai,nullptr,&a.memory)!=VK_SUCCESS||
       dev->BindImageMemory(vk,a.image,a.memory,0)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image=a.image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;vi.format=VK_FORMAT_R16G16B16A16_SFLOAT;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,6};
    if(dev->CreateImageView(vk,&vi,nullptr,&a.view)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    VkFramebufferCreateInfo fbi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbi.renderPass=a.renderPass;fbi.attachmentCount=1;fbi.pAttachments=&a.view;
    fbi.width=N;fbi.height=N;fbi.layers=6;
    if(dev->CreateFramebuffer(vk,&fbi,nullptr,&a.framebuffer)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}

    const VkDeviceSize stagingBytes=VkDeviceSize(N)*N*6u*8u;
    VkBufferCreateInfo sbi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    sbi.size=stagingBytes;sbi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if(dev->CreateBuffer(vk,&sbi,nullptr,&a.staging)!=VK_SUCCESS){auroraFreeAngularResources(dev,a);return false;}
    VkMemoryRequirements sreq{};
    dev->GetBufferMemoryRequirements(vk,a.staging,&sreq);
    const uint32_t smem=deviceMemoryType(dev,sreq.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo sai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    sai.allocationSize=sreq.size;sai.memoryTypeIndex=smem;
    const VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if(smem==~0u||dev->AllocateMemory(vk,&sai,nullptr,&a.stagingMemory)!=VK_SUCCESS||
       dev->BindBufferMemory(vk,a.staging,a.stagingMemory,0)!=VK_SUCCESS||
       dev->MapMemory(vk,a.stagingMemory,0,stagingBytes,0,&a.stagingMapped)!=VK_SUCCESS||
       dev->CreateFence(vk,&fci,nullptr,&a.done)!=VK_SUCCESS){
        auroraFreeAngularResources(dev,a);return false;
    }
    {
        std::lock_guard<std::mutex> g(hostLock);
        auto& dst=dev->aurora.angular;
        dst.renderPass=a.renderPass;dst.setLayout=a.setLayout;dst.pool=a.pool;dst.descriptor=a.descriptor;
        dst.cameraBuffer=a.cameraBuffer;dst.cameraMemory=a.cameraMemory;dst.cameraMapped=a.cameraMapped;
        dst.image=a.image;dst.memory=a.memory;dst.view=a.view;dst.framebuffer=a.framebuffer;
        dst.staging=a.staging;dst.stagingMemory=a.stagingMemory;dst.stagingMapped=a.stagingMapped;
        dst.done=a.done;
    }
    return true;
}

// Caller holds hostLock and has verified !a.pending && !a.recordedCb.
void auroraAngularBindMask(Device* dev){
    auto& a=dev->aurora.angular;
    if(a.maskBound||a.pending||a.recordedCb||!a.descriptor||!dev->aurora.mask.view||!dev->aurora.mask.sampler)return;
    const VkDescriptorImageInfo img{dev->aurora.mask.sampler,dev->aurora.mask.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=a.descriptor;write.dstBinding=0;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&img;
    dev->UpdateDescriptorSets(dev->handle,1,&write,0,nullptr);
    a.maskBound=true;
}

void auroraRadianceForgetCommands(Device* dev,VkCommandPool pool,uint32_t count,const VkCommandBuffer* list){
    std::lock_guard<std::mutex> g(hostLock);
    auto& a=dev->aurora.angular;
    if(a.pending||!a.recordedCb)return;
    bool match=(pool&&a.recordedPool==pool);
    for(uint32_t i=0;!match&&i<count;++i)if(list[i]==a.recordedCb)match=true;
    if(match){a.recordedCb=VK_NULL_HANDLE;a.recordedPool=VK_NULL_HANDLE;}
}

template<typename HasCommand>
void auroraRadianceOnSubmit(Device* dev,VkQueue queue,const HasCommand& hasCommand,VkResult submitResult){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if(submitResult!=VK_SUCCESS)return;
    std::lock_guard<std::mutex> g(hostLock);
    auto& a=dev->aurora.angular;
    if(a.pending||!a.recordedCb||!a.done)return;
    if(!hasCommand(a.recordedCb))return;
    a.recordedCb=VK_NULL_HANDLE;a.recordedPool=VK_NULL_HANDLE;
    if(dev->QueueSubmit(queue,0,nullptr,a.done)==VK_SUCCESS)a.pending=true;
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
static std::uint16_t auroraFixtureFloatToHalf(float value){
    if(!(value>0.f))return 0;
    uint32_t bits=0;std::memcpy(&bits,&value,sizeof bits);
    const int exp=int((bits>>23)&0xff)-127+15;
    if(exp<=0)return 0;
    if(exp>=31)return 0x7bffu;
    return std::uint16_t((exp<<10)|((bits>>13)&0x3ffu));
}
#endif

std::shared_ptr<const NorthlightAuroraSource::Snapshot> auroraRadiancePoll(Device* dev,const nlvk::FrameState& state,const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    std::lock_guard<std::mutex> g(hostLock);
    auto& a=dev->aurora.angular;
    const uint64_t nowMs=GetTickCount64();
    const std::string currentMap=state.map;
    if(a.map!=currentMap){
        a.map=currentMap;
        ++a.selection;
        a.nextCaptureMs=0;
        a.sampledMs=0;
        a.logged=false;
        dev->aurora.giSource.reset();
    }
    if(!s.skyParity||!s.aurora){
        dev->aurora.giSource.reset();
        a.sampledMs=0;
    }
    if(a.pending&&a.done&&dev->WaitForFences(dev->handle,1,&a.done,VK_TRUE,0)==VK_SUCCESS){
        if(dev->ResetFences(dev->handle,1,&a.done)==VK_SUCCESS)a.pending=false;
        if(s.skyParity&&s.aurora&&a.stagingMapped&&a.capturedMap==currentMap&&a.capturedSelection==a.selection){
            constexpr uint32_t N=nlvk::aurora::AngularCapture::Size;
            const auto* base=static_cast<const std::uint16_t*>(a.stagingMapped);
            const std::uint16_t* faces[6];
            for(unsigned f=0;f<6;++f)faces[f]=base+std::size_t(f)*N*N*4u;
            auto snap=std::make_shared<NorthlightAuroraSource::Snapshot>();
            if(NorthlightAuroraAngular::integrateFaces(faces,N,N*8u,a.selection,a.revision+1,*snap)){
                ++a.revision;
                float peak=0.f;
                for(const auto& sec:snap->radiance)for(float c:sec)if(c>peak)peak=c;
                dev->aurora.giSource=std::move(snap);
                a.sampledMs=nowMs;
                const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
                if(!a.logged||(present&&present%600==0&&NorthlightDiagnostics::enabled())){
                    a.logged=true;
                    logf("AURORAGI snapshot active map=%s peak=%.4f",currentMap.c_str(),peak);
                }
            }else{
                dev->aurora.giSource.reset();
                a.sampledMs=0;
            }
        }
    }
    if(dev->aurora.giSource&&nowMs-a.sampledMs>=1500){
        dev->aurora.giSource.reset();
        a.sampledMs=0;
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(s.skyParity&&s.aurora){
        if(const char* synth=getenv("NORTHLIGHT_TEST_AURORA_GI");synth&&*synth){
            float r=0.f,gr=0.f,b=0.f;
            if(std::sscanf(synth,"%f,%f,%f",&r,&gr,&b)==3&&(r>0.f||gr>0.f||b>0.f)){
                if(dev->aurora.giSource){
                    a.sampledMs=nowMs;
                }else{
                    constexpr uint32_t N=4;
                    std::vector<std::uint16_t> cube(6*N*N*4u,0);
                    const std::uint16_t hr=auroraFixtureFloatToHalf(r),hg=auroraFixtureFloatToHalf(gr),hb=auroraFixtureFloatToHalf(b);
                    for(size_t i=0;i<6*N*N;++i){cube[i*4+0]=hr;cube[i*4+1]=hg;cube[i*4+2]=hb;cube[i*4+3]=0x3c00u;}
                    const std::uint16_t* faces[6];
                    for(unsigned f=0;f<6;++f)faces[f]=cube.data()+f*N*N*4u;
                    auto snap=std::make_shared<NorthlightAuroraSource::Snapshot>();
                    if(NorthlightAuroraAngular::integrateFaces(faces,N,N*8u,a.selection,a.revision+1,*snap)){
                        ++a.revision;
                        float peak=0.f;
                        for(const auto& sec:snap->radiance)for(float c:sec)if(c>peak)peak=c;
                        dev->aurora.giSource=std::move(snap);
                        a.sampledMs=nowMs;
                        if(!a.logged){a.logged=true;logf("AURORAGI snapshot active map=%s peak=%.4f",currentMap.c_str(),peak);}
                    }
                }
            }
        }
    }
#endif
    return (s.skyParity&&s.aurora)?dev->aurora.giSource:nullptr;
}

bool auroraRadianceRecord(Device* dev,VkCommandBuffer cb,const OpenPass& pass,const nlvk::FrameState& state,const nlvk::AoSettings& s){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if(!s.skyParity||!s.gi.on||!s.aurora||!dev->aurora.angularEnabled.load(std::memory_order_relaxed)||!dev->aurora.geometryShader||!state.camera||!state.projectionLive)return false;
    const uint64_t nowMs=GetTickCount64();
    {
        std::lock_guard<std::mutex> g(hostLock);
        const auto& a=dev->aurora.angular;
        if(a.pending||a.recordedCb!=VK_NULL_HANDLE||nowMs<a.nextCaptureMs||!a.framebuffer)return false;
    }
    ReplayList* list=nullptr;
    VkCommandPool cbPool=VK_NULL_HANDLE;
    {
        std::scoped_lock guard(replayLock,objectLock);
        for(const auto secondary:pass.secondaries){
            const auto found=dev->replayLists.find(secondary);
            if(found==dev->replayLists.end())continue;
            auto* candidate=found->second.get();
            if(!candidate||!candidate->active||candidate->broken||!candidate->aurora.angularDraw.angular||
               !compatibleScenePassLocked(dev,pass.rp,candidate->inheritedPass)||(candidate->inheritedFramebuffer&&candidate->inheritedFramebuffer!=pass.fb))continue;
            list=candidate;
            break;
        }
        if(list){
            const auto pit=dev->waterCommandPools.find(cb);
            if(pit!=dev->waterCommandPools.end())cbPool=pit->second;
        }
    }
    if(!list)return false;
    const auto& current=list->aurora;
    const auto& draw=current.angularDraw;
    const auto& call=current.angularCall;
    {
        std::lock_guard<std::mutex> g(hostLock);
        auto& a=dev->aurora.angular;
        if(a.pending||a.recordedCb!=VK_NULL_HANDLE||!a.framebuffer||!a.cameraMapped)return false;
        if(draw.mask)auroraAngularBindMask(dev);
        float cameraData[20]{};
        std::copy_n(state.inverseView,16,cameraData);
        cameraData[16]=state.projection.px;
        cameraData[17]=state.projection.py;
        cameraData[18]=state.handedness();
        cameraData[19]=0.f;
        std::memcpy(a.cameraMapped,cameraData,sizeof cameraData);
        a.capturedMap=state.map;
        a.capturedSelection=a.selection;
        a.recordedCb=cb;
        a.recordedPool=cbPool;
        a.nextCaptureMs=nowMs+250;
    }

    constexpr uint32_t N=nlvk::aurora::AngularCapture::Size;
    auto& a=dev->aurora.angular;
    {
        // The angular pass also produces local radiance. Attribute the full pass to Sky.
        HostStage timing(dev,cb,"aurora angular",nlvk::Family::Sky);
        VkClearValue clear{};
        clear.color={{0.f,0.f,0.f,0.f}};
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass=a.renderPass;bi.framebuffer=a.framebuffer;bi.renderArea={{0,0},{N,N}};
        bi.clearValueCount=1;bi.pClearValues=&clear;
        dev->CmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
        for(size_t i=0;i<current.angularStateEnd;++i){
            const auto& op=list->ops[i];
            if(op.kind==ReplayOp::State)op.run(dev,cb);
        }
        const VkViewport vp{0.f,0.f,float(N),float(N),0.f,1.f};
        const VkRect2D scissor{{0,0},{N,N}};
        dev->CmdSetViewport(cb,0,1,&vp);
        dev->CmdSetScissor(cb,0,1,&scissor);
        dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.angular);
        dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,draw.angularLayout,4,1,&a.descriptor,0,nullptr);
        dev->CmdPushConstants(cb,draw.angularLayout,nlvk::aurora::stages,0,sizeof draw.push,&draw.push);
        const auto next=call.khr?dev->CmdDrawIndexedIndirectCountKHR:dev->CmdDrawIndexedIndirectCount;
        if(next)next(cb,call.args,call.argsOffset,call.count,call.countOffset,call.max,call.stride);
        dev->CmdEndRenderPass(cb);

        VkBufferImageCopy copy{};
        copy.bufferRowLength=N;copy.bufferImageHeight=N;
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,6};
        copy.imageExtent={N,N,1};
        dev->CmdCopyImageToBuffer(cb,a.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,a.staging,1,&copy);

        VkMemoryBarrier hostReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        hostReady.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        hostReady.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&hostReady,0,nullptr,0,nullptr);
    }
    return true;
}
