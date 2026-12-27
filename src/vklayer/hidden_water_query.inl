// Asks the GPU whether any liquid pixel passed the depth test, and leaves Tideglass out while none does (hidden_water.h).

void readWaterQueries(Device* dev){   // under hostLock
    auto& water=dev->host.hiddenWater;
    for(uint32_t i=0;i<water.Slots;++i){
        auto& slot=water.slots[i];
        if(!slot.pending)continue;
        // Until the reset has run on the GPU, the query can still hold the answer of an older frame.
        const bool executed=dev->GetEventStatus(dev->handle,slot.reset)==VK_EVENT_SET;
        uint64_t samples[2]{};
        const bool ready=executed&&dev->GetQueryPoolResults(dev->handle,water.pool,i,1,sizeof samples,samples,sizeof samples,
            VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT)==VK_SUCCESS&&samples[1];
        const auto state=nlvk::timerSlot(executed,ready,!slot.owner,false);
        if(state==nlvk::TimerSlot::Busy)continue;
        slot.pending=false;
        if(state==nlvk::TimerSlot::Complete)water.state.answer(slot.epoch,samples[0]!=0);
    }
}

// Outside a render pass. Returns the query for this frame's liquid mask, or -1 when there is none to give.
int openWaterQuery(Device* dev,VkCommandBuffer cb){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& water=dev->host.hiddenWater;
    if(!water.tried){
        water.tried=true;
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType=VK_QUERY_TYPE_OCCLUSION;info.queryCount=water.Slots;
        if(dev->CreateQueryPool(dev->handle,&info,nullptr,&water.pool)!=VK_SUCCESS)water.pool=VK_NULL_HANDLE;
    }
    if(!water.pool)return -1;
    readWaterQueries(dev);
    const auto slot=std::find_if(std::begin(water.slots),std::end(water.slots),[](const auto& item){return !item.pending;});
    if(slot==std::end(water.slots))return -1;
    if(!slot->reset){
        const VkEventCreateInfo info{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        if(dev->CreateEvent(dev->handle,&info,nullptr,&slot->reset)!=VK_SUCCESS){slot->reset=VK_NULL_HANDLE;return -1;}
    }else if(dev->ResetEvent(dev->handle,slot->reset)!=VK_SUCCESS)return -1;
    slot->owner=cb;slot->epoch=0;slot->pending=true;
    const int query=int(slot-std::begin(water.slots));
    dev->CmdResetQueryPool(cb,water.pool,uint32_t(query),1);
    dev->CmdSetEvent(cb,slot->reset,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    return query;
}

// True when this frame can leave Tideglass out. `query` counted the liquid mask of `draws` draws.
bool waterHidden(Device* dev,const char* map,unsigned draws,int query){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& water=dev->host.hiddenWater;
    if(query<0||water.map!=map){water.state.restart();water.map=map;}
    const unsigned epoch=water.state.frame(draws);
    if(query>=0)water.slots[query].epoch=epoch;
    const bool skip=water.state.skip();
    if(skip&&!water.logged){
        water.logged=true;
        logf("TIDEGLASS left out while no water is visible map=%s",map);
    }
    return skip;
}
