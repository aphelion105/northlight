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
// Finds the draws of calls[first] and of every other call with the same buffers. Returns the items read. Under objectLock.
uint32_t readCulledDraws(Device* dev,std::vector<CulledDraws>& calls,size_t first){
    constexpr VkDeviceSize ItemStride=64;
    constexpr uint32_t MaxItems=8192;   // this frame's items come first, older frames' after them
    const auto& wanted=*calls[first].call;
    for(auto& item:calls)if(item.call->args==wanted.args&&item.call->count==wanted.count)item.searched=true;
    const SetBinding *items=nullptr,*args=nullptr,*counts=nullptr;
    const auto matches=[&](VkDescriptorSet handle){
        const auto set=dev->sets.find(handle);
        if(set==dev->sets.end())return false;
        items=args=counts=nullptr;
        for(const auto& b:set->second)if(b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
            if(b.binding==0)items=&b;
            if(b.binding==1&&b.buffer==wanted.args)args=&b;
            if(b.binding==2&&b.buffer==wanted.count)counts=&b;
        }
        return items&&args&&counts;
    };
    auto& known=dev->pointCubes.cullSets;
    if(std::none_of(known.begin(),known.end(),matches)){
        const auto found=std::find_if(dev->sets.begin(),dev->sets.end(),[&](const auto& set){return matches(set.first);});
        if(found==dev->sets.end())return 0;
        if(known.size()==8)known.erase(known.begin());
        known.push_back(found->first);
    }
    std::unordered_map<uint64_t,size_t> slots;
    for(size_t i=first;i<calls.size();++i){
        const auto& in=*calls[i].call;
        if(in.args!=wanted.args||in.count!=wanted.count||in.argsOffset<args->offset||in.countOffset<counts->offset||!in.max)continue;
        slots[uint64_t((in.countOffset-counts->offset)/4)<<32|uint32_t((in.argsOffset-args->offset)/sizeof(VkDrawIndexedIndirectCommand))]=i;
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
        if(item.draws.size()>=std::min(item.limit,item.call->max))slots.erase(slot);
    }
    return i;
}

// True for a batch the game culls on the GPU. Any other batch has its count written already. Under objectLock.
bool culledOnGpu(Device* dev,const ReplayIndirect& call){
    uint32_t count=1;
    if(const auto* bytes=call.count?bufferBytes(dev,call.count,call.countOffset,4):nullptr)std::memcpy(&count,bytes,4);
    return !count;
}
