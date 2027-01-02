// The game culls most skinned draws and building exteriors on the GPU: while the pass is recorded their commands are
// unwritten and their count is zero.
// The culling shader's input holds the draws, each with the command range and the count slot it goes to.
struct CulledDraws {
    const ReplayIndirect* call=nullptr;
    uint32_t limit=UINT32_MAX;   // draws wanted
    struct Draw {float low[4],high[4];   // world bounds
                 uint32_t indices,instances,firstIndex;int32_t vertexOffset;uint32_t firstInstance,commandBase,countSlot;};
    std::vector<Draw> draws;
    bool searched=false;
};
// A cull dispatch can target a subrange of a shared output buffer. Require
// whole, aligned output slots before using the draw's command and count IDs.
bool cullOutputSlot(const ReplayIndirect& call,const SetBinding& args,const SetBinding& counts,
                    uint64_t& key,uint32_t& limit){
    constexpr VkDeviceSize stride=sizeof(VkDrawIndexedIndirectCommand);
    if(!call.max||call.args!=args.buffer||call.count!=counts.buffer||
       call.argsOffset<args.offset||call.countOffset<counts.offset)return false;
    const auto command=call.argsOffset-args.offset,count=call.countOffset-counts.offset;
    if(command%stride||count%4||command/stride>UINT32_MAX||count/4>UINT32_MAX||
       count>counts.range||counts.range-count<4||command>=args.range)return false;
    limit=uint32_t(std::min<VkDeviceSize>(call.max,(args.range-command)/stride));
    key=uint64_t(count/4)<<32|uint32_t(command/stride);
    return limit!=0;
}
// Under objectLock. A GPU-generated count is never a host-side draw list.
// Identify the input records by all three bindings and the output window.
bool cullBindings(Device* dev,const ReplayIndirect& wanted,const SetBinding*& items,
                  const SetBinding*& args,const SetBinding*& counts){
    const auto matches=[&](VkDescriptorSet handle){
        const auto set=dev->sets.find(handle);
        if(set==dev->sets.end())return false;
        items=args=counts=nullptr;
        for(const auto& b:set->second)if(b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
            if(b.binding==0)items=&b;
            if(b.binding==1&&b.buffer==wanted.args)args=&b;
            if(b.binding==2&&b.buffer==wanted.count)counts=&b;
        }
        uint64_t key;uint32_t limit;
        return items&&args&&counts&&cullOutputSlot(wanted,*args,*counts,key,limit);
    };
    auto& known=dev->pointCubes.cullSets;
    if(std::none_of(known.begin(),known.end(),matches)){
        const auto found=std::find_if(dev->sets.begin(),dev->sets.end(),[&](const auto& set){return matches(set.first);});
        if(found==dev->sets.end())return false;
        if(known.size()==8)known.erase(known.begin());
        known.push_back(found->first);
    }
    return true;
}

// Find calls sharing the same cull descriptors. Returns items read. Under objectLock.
uint32_t readCulledDraws(Device* dev,std::vector<CulledDraws>& calls,size_t first){
    constexpr VkDeviceSize ItemStride=64;
    constexpr uint32_t MaxItems=8192;   // this frame's items come first, older frames' after them
    const auto& wanted=*calls[first].call;
    calls[first].searched=true;
    const SetBinding *items=nullptr,*args=nullptr,*counts=nullptr;
    if(!cullBindings(dev,wanted,items,args,counts))return 0;
    std::unordered_map<uint64_t,size_t> slots;
    for(size_t i=first;i<calls.size();++i){
        auto& item=calls[i];
        if(i!=first&&item.searched)continue;
        uint64_t key;uint32_t limit;
        if(!cullOutputSlot(*item.call,*args,*counts,key,limit))continue;
        item.searched=true;
        item.limit=std::min(item.limit,limit);
        slots[key]=i;
    }
    // The game writes these items into write-combined memory, so they are read a page at a time.
    constexpr uint32_t PageItems=64;
    alignas(64) unsigned char page[PageItems*ItemStride];
    uint32_t i=0,start=0,read=0;
    // The buffer can retain draws from previous frames beyond the bound input range.
    const auto itemCount=uint32_t(std::min<VkDeviceSize>(MaxItems,items->range/ItemStride));
    for(;i<itemCount&&!slots.empty();++i){
        if(i==read){
            uint32_t count=std::min(PageItems,itemCount-i);
            const unsigned char* bytes=nullptr;
            while(count&&!(bytes=bufferBytes(dev,items->buffer,items->offset+i*ItemStride,count*ItemStride)))count/=2;
            if(!bytes)break;
            NorthlightMappedRead::copy(page,bytes,size_t(count*ItemStride));
            start=i;read=i+count;
        }
        CulledDraws::Draw draw;std::memcpy(&draw,page+(i-start)*ItemStride,sizeof draw);
        if(!draw.indices||!draw.instances)continue;   // a free item keeps its old slot numbers
        const auto slot=slots.find(uint64_t(draw.countSlot)<<32|draw.commandBase);
        if(slot==slots.end())continue;
        auto& item=calls[slot->second];
        item.draws.push_back(draw);
        if(item.draws.size()>=item.limit)slots.erase(slot);
    }
    return i;
}

// True for a batch the game culls on the GPU. Any other batch has its count written already. Under objectLock.
bool culledOnGpu(Device* dev,const ReplayIndirect& call){
    uint32_t count=1;
    if(const auto* bytes=call.count?bufferBytes(dev,call.count,call.countOffset,4):nullptr)std::memcpy(&count,bytes,4);
    return !count;
}

// Hands the first draws of recorded batches to each(set,instance) until it returns false. Under objectLock.
struct FirstBatchDraws {
    static constexpr uint32_t PerBatch=2;
    template<class F> bool add(Device* dev,const DrawBatch& batch,F&& each){
        const auto& call=batch.call;
        if(culledOnGpu(dev,call)){culled.push_back({&call,PerBatch});sets.push_back(batch.set);return true;}
        uint32_t written;
        if(!readIndirectCount(dev,call,written))return true;
        for(uint32_t i=0;i<std::min(written,PerBatch);++i){
            VkDrawIndexedIndirectCommand draw;
            const auto* bytes=bufferBytes(dev,call.args,call.argsOffset+VkDeviceSize(i)*call.stride,sizeof draw);
            if(!bytes)break;
            std::memcpy(&draw,bytes,sizeof draw);
            if(draw.indexCount&&draw.instanceCount&&!each(batch.set,draw.firstInstance))return false;
        }
        return true;
    }
    // Once every batch is added, so they share one search of the culling input.
    template<class F> bool addCulled(Device* dev,F&& each){
        for(size_t i=0;i<culled.size();++i){
            if(!culled[i].searched)readCulledDraws(dev,culled,i);
            for(const auto& draw:culled[i].draws)if(!each(sets[i],draw.firstInstance))return false;
        }
        return true;
    }
private:
    std::vector<CulledDraws> culled;
    std::vector<VkDescriptorSet> sets;
};
