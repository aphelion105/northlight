// Optional evidence for the observed stock indirect-count sky batch.
extern std::mutex replayLock;
bool auroraCaptureEnabled=false;

void auroraFreeReadback(Device* dev){
    auto& read=dev->aurora.read;
    if(read.mapped)dev->UnmapMemory(dev->handle,read.memory);
    if(read.done)dev->DestroyEvent(dev->handle,read.done,nullptr);
    if(read.buffer)dev->DestroyBuffer(dev->handle,read.buffer,nullptr);
    if(read.memory)dev->FreeMemory(dev->handle,read.memory,nullptr);
    read={};
}

void auroraFreeDevice(Device* dev){
    auroraFreeReadback(dev);
    for(auto& variant:dev->aurora.variants){
        for(auto pipeline:{variant.second.screen,variant.second.screenRepaired,variant.second.stars})
            if(pipeline)dev->DestroyPipeline(dev->handle,pipeline,nullptr);
        if(variant.second.styled)dev->DestroyPipeline(dev->handle,variant.second.styled,nullptr);
        if(variant.second.repaired)dev->DestroyPipeline(dev->handle,variant.second.repaired,nullptr);
        if(variant.second.angularStyled)dev->DestroyPipeline(dev->handle,variant.second.angularStyled,nullptr);
        if(variant.second.angularRepaired)dev->DestroyPipeline(dev->handle,variant.second.angularRepaired,nullptr);
    }
    for(auto& layout:dev->aurora.layouts){
        if(layout.second.repaired)dev->DestroyPipelineLayout(dev->handle,layout.second.repaired,nullptr);
        if(layout.second.angular)dev->DestroyPipelineLayout(dev->handle,layout.second.angular,nullptr);
    }
    for(VkPipelineLayout layout:dev->aurora.retiredLayouts)
        if(layout)dev->DestroyPipelineLayout(dev->handle,layout,nullptr);
    dev->aurora.retiredLayouts.clear();
    for(auto module:{dev->aurora.screenFragment,dev->aurora.screenRepairedFragment,dev->aurora.starFragment,dev->aurora.dualStarFragment})
        if(module)dev->DestroyShaderModule(dev->handle,module,nullptr);
    if(dev->aurora.fragment)dev->DestroyShaderModule(dev->handle,dev->aurora.fragment,nullptr);
    if(dev->aurora.repairedFragment)dev->DestroyShaderModule(dev->handle,dev->aurora.repairedFragment,nullptr);
    if(dev->aurora.angularGeom)dev->DestroyShaderModule(dev->handle,dev->aurora.angularGeom,nullptr);
    if(dev->aurora.angularFragment)dev->DestroyShaderModule(dev->handle,dev->aurora.angularFragment,nullptr);
    if(dev->aurora.angularRepairedFragment)dev->DestroyShaderModule(dev->handle,dev->aurora.angularRepairedFragment,nullptr);
    auroraFreeAngular(dev);
    auroraFreeMask(dev);
}

void auroraBegin(Device* dev,VkCommandBuffer cb){
    if(!replayEnabled)return;
    std::lock_guard<std::mutex> guard(objectLock);
    dev->aurora.uploads.erase(cb);
}

void auroraAtSubmit(Device* dev,VkCommandBuffer cb){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    using namespace nlvk::aurora;
    if(!replayEnabled)return;
    std::lock_guard<std::mutex> guard(objectLock);
    auto& aurora=dev->aurora;
    const auto uploads=aurora.uploads.find(cb);
    if(uploads!=aurora.uploads.end()){
        for(const auto& upload:uploads->second){
            const auto image=aurora.images.find(upload.image);
            const unsigned rowBytes=upload.rowBytes,rows=upload.rows;
            const auto* bytes=upload.pitch?bufferBytes(dev,upload.source,upload.offset,(rows-1)*upload.pitch+rowBytes):nullptr;
            uint64_t hash=14695981039346656037ull;
            if(bytes)for(unsigned row=0;row<rows;++row)
                for(unsigned i=0;i<rowBytes;++i)hash=(hash^bytes[row*upload.pitch+i])*1099511628211ull;
            if(image==aurora.images.end()){
                if(const auto shape=aurora.shapes.find(upload.image);shape!=aurora.shapes.end())shape->second.hash=bytes?hash:0;
                continue;
            }
            auto& target=image->second;
            if(auroraCaptureEnabled&&aurora.probeUploads++<180)
                logf("AURORA probe upload mip=%u %ux%u hash=%016llx image=%llx",upload.mip,upload.width,upload.height,
                     static_cast<unsigned long long>(bytes?hash:0),hid(upload.image));
            if(upload.mip!=target.mip)continue;
            const unsigned identity=bytes?material(hash,target.bytes):0;
            if(auroraCaptureEnabled&&identity&&target.material!=identity)
                logf("AURORA texture mip=%u 32x16 BC%u hash=%016llx image=%llx",target.mip,target.bytes==8?1u:3u,
                     static_cast<unsigned long long>(hash),hid(upload.image));
            target.material=identity;
            target.proofHash=bytes?hash:0;
        }
        aurora.uploads.erase(uploads);
    }

    auto& read=aurora.read;
    if(read.owner!=cb||!read.records.empty())return;
    const auto bound=dev->sets.find(read.witness.call.records);
    if(bound==dev->sets.end())return;
    for(const auto& binding:bound->second){
        if(binding.binding||binding.type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)continue;
        const auto buffer=dev->buffers.find(binding.buffer);
        if(buffer==dev->buffers.end()||binding.offset>=buffer->second.size)return;
        const auto bytes=std::min(binding.range,buffer->second.size-binding.offset);
        constexpr VkDeviceSize maxRecordBytes=8*1024*1024;
        if(bytes>maxRecordBytes)return;
        if(const auto* data=bufferBytes(dev,binding.buffer,binding.offset,bytes))
            read.records.assign(data,data+bytes);
        return;
    }
}

bool auroraCreateReadback(Device* dev,nlvk::aurora::Readback& read,VkDeviceSize bytes){
    const auto device=dev->handle;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;buffer.size=bytes;
    if(dev->CreateBuffer(device,&buffer,nullptr,&read.buffer)!=VK_SUCCESS)return false;
    VkMemoryRequirements requirements{};
    dev->GetBufferMemoryRequirements(device,read.buffer,&requirements);
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize=requirements.size;
    memory.memoryTypeIndex=deviceMemoryType(dev,requirements.memoryTypeBits,
                                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    const VkEventCreateInfo event{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
    return memory.memoryTypeIndex!=~0u&&dev->AllocateMemory(device,&memory,nullptr,&read.memory)==VK_SUCCESS&&
           dev->BindBufferMemory(device,read.buffer,read.memory,0)==VK_SUCCESS&&
           dev->MapMemory(device,read.memory,0,VK_WHOLE_SIZE,0,&read.mapped)==VK_SUCCESS&&
           dev->CreateEvent(device,&event,nullptr,&read.done)==VK_SUCCESS;
}

void auroraRecordPass(Device* dev,VkCommandBuffer cb,const OpenPass& pass){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if(!auroraCaptureEnabled||!capturing.load(std::memory_order_relaxed))return;
    nlvk::aurora::Witness witness;
    {
        std::lock_guard<std::mutex> guard(replayLock);
        for(const auto secondary:pass.secondaries){
            const auto capture=dev->replayLists.find(secondary);
            if(capture!=dev->replayLists.end()&&capture->second->aurora.witness.call.records){
                witness=capture->second->aurora.witness;
                break;
            }
        }
    }
    const auto& call=witness.call;
    constexpr VkDeviceSize word=sizeof(uint32_t),stride=sizeof(VkDrawIndexedIndirectCommand);
    if(!call.max||call.max>64||call.stride!=stride)return;
    const VkDeviceSize bytes=call.max*stride;
    auto& read=dev->aurora.read;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        if(read.owner||read.reported)return;
        const auto canCopy=[&](VkBuffer buffer,VkDeviceSize offset,VkDeviceSize size){
            const auto found=dev->buffers.find(buffer);
            return found!=dev->buffers.end()&&(found->second.usage&VK_BUFFER_USAGE_TRANSFER_SRC_BIT)&&
                   offset<=found->second.size&&size<=found->second.size-offset;
        };
        if(!canCopy(call.args,call.argsOffset,bytes)||!canCopy(call.count,call.countOffset,word)){
            logf("AURORA witness unavailable for the indirect buffer range");
            return;
        }
        if(!auroraCreateReadback(dev,read,bytes+word)){
            auroraFreeReadback(dev);
            return;
        }
        read.witness=witness;read.owner=cb;read.argsBytes=bytes;
    }

    VkMemoryBarrier source{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    source.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;source.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&source,0,nullptr,0,nullptr);
    const VkBufferCopy args{call.argsOffset,0,bytes},count{call.countOffset,bytes,word};
    dev->CmdCopyBuffer(cb,call.args,read.buffer,1,&args);
    dev->CmdCopyBuffer(cb,call.count,read.buffer,1,&count);
    VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    dev->CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&ready,0,nullptr,0,nullptr);
    dev->CmdSetEvent(cb,read.done,VK_PIPELINE_STAGE_TRANSFER_BIT);
}

void auroraReadEvidence(Device* dev){
    using namespace nlvk::aurora;
    if(!auroraCaptureEnabled)return;
    std::lock_guard<std::mutex> guard(objectLock);
    auto& read=dev->aurora.read;
    if(!read.owner||read.reported||dev->GetEventStatus(dev->handle,read.done)!=VK_EVENT_SET)return;
    read.reported=true;
    const auto& proof=read.witness;
    const auto* bytes=static_cast<const unsigned char*>(read.mapped);
    uint32_t count=0;std::memcpy(&count,bytes+read.argsBytes,sizeof count);
    const uint32_t executed=std::min(count,proof.call.max);
    const auto identity=[&](uint32_t slot){
        if(!slot)return 0u;
        for(const auto entry:proof.push.slots)if((entry&65535)==slot)return entry>>16;
        return 0u;
    };
    const auto proofHash=[&](uint32_t slot){
        const auto bound=dev->aurora.descriptors.find(proof.bindless);
        if(bound==dev->aurora.descriptors.end())return uint64_t(0);
        const auto descriptor=bound->second.find(slot);
        if(descriptor==bound->second.end())return uint64_t(0);
        const auto view=dev->aurora.views.find(descriptor->second);
        if(view==dev->aurora.views.end())return uint64_t(0);
        const auto image=dev->aurora.images.find(view->second);
        return image==dev->aurora.images.end()?uint64_t(0):image->second.proofHash;
    };
    unsigned admitted=0,light=0,mask=0;
    for(uint32_t i=0;i<executed;++i){
        VkDrawIndexedIndirectCommand draw{};
        std::memcpy(&draw,bytes+i*sizeof draw,sizeof draw);
        if(!draw.indexCount||!draw.instanceCount||draw.instanceCount>256)continue;
        for(uint32_t j=0;j<draw.instanceCount;++j){
            const VkDeviceSize index=VkDeviceSize(draw.firstInstance)+j;
            constexpr VkDeviceSize recordBytes=160;
            if(!index||index>=read.records.size()/recordBytes)continue;
            const auto* row=read.records.data()+index*recordBytes;
            uint32_t flags,slots[2];
            std::memcpy(&flags,row+144,sizeof flags);
            if(!(flags&5))continue;
            std::memcpy(slots,row+128,sizeof slots);
            const auto a=identity(slots[0]&65535),b=identity(slots[1]&65535);
            logf("AURORA probe row firstIndex=%u count=%u instance=%llu flags=%x slots=%u,%u proofs=%016llx,%016llx",
                 draw.firstIndex,draw.indexCount,static_cast<unsigned long long>(index),flags,slots[0]&65535,slots[1]&65535,
                 static_cast<unsigned long long>(proofHash(slots[0]&65535)),static_cast<unsigned long long>(proofHash(slots[1]&65535)));
            if(!pair(a,b)&&!(a==4&&b==fallbackMask&&flags==0x305))continue;
            ++admitted;light=a;mask=b==fallbackMask?5:b;
            logf("AURORA row firstIndex=%u indices=%u instance=%llu slots=%u,%u",draw.firstIndex,draw.indexCount,
                 static_cast<unsigned long long>(index),slots[0]&65535,slots[1]&65535);
        }
    }
    logf("AURORA %s admitted=%u executed=%u ribbon=%016llx mask=%016llx styled=%u records=%zu",
         admitted&&proof.styled?"active":"witness",admitted,executed,
         static_cast<unsigned long long>(light?textures[light-1]:0),
         static_cast<unsigned long long>(mask?textures[mask-1]:0),unsigned(proof.styled),read.records.size()/160);
    read.records.clear();
}
