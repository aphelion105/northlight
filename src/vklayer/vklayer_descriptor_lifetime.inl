// Lifetime of client descriptor observations. Layer-owned sets bypass these
// hooks through Device's dispatch table. No driver call holds objectLock.
void forgetSetObservationsLocked(Device* dev,VkDescriptorSet set){
    blobSetGoneLocked(dev,set);
    auto& aurora=dev->aurora;
    aurora.descriptors.erase(set);
    aurora.allDescriptors.erase(set);
    auto& witness=aurora.read.witness;
    if(witness.bindless==set)witness.bindless=VK_NULL_HANDLE;
    if(witness.call.records==set)witness.call.records=VK_NULL_HANDLE;
    auto& known=dev->pointCubes.cullSets;
    known.erase(std::remove(known.begin(),known.end(),set),known.end());
    VkDescriptorSet expected=set;
    dev->lastSet3.compare_exchange_strong(expected,VK_NULL_HANDLE,std::memory_order_relaxed);
}

void forgetSetLocked(Device* dev,VkDescriptorPool pool,VkDescriptorSet set){
    auto& registry=dev->descriptorSets;
    const auto old=registry.owners.find(set);
    // Another pool can already own this raw handle when a successful free
    // returns. The new allocation removed it from the old pool's member list.
    if(old==registry.owners.end()){
        if(registry.incomplete)forgetSetObservationsLocked(dev,set);
        return;
    }
    if(old->second.pool!=pool)return;
    const auto group=registry.pools.find(pool);
    auto& members=group->second;
    if(old->second.index!=members.size()-1){
        members[old->second.index]=members.back();
        registry.owners.find(members.back())->second.index=old->second.index;
    }
    members.pop_back();
    if(members.empty())registry.pools.erase(group);
    registry.owners.erase(old);
    forgetSetObservationsLocked(dev,set);
}

void forgetDescriptorPool(Device* dev,VkDescriptorPool pool){
    std::lock_guard<std::mutex> lock(objectLock);
    auto& registry=dev->descriptorSets;
    if(registry.incomplete){
        // An unindexed set cannot be associated with the reset pool. Drop
        // unowned observations without allocating or losing healthy sets.
        const auto unowned=[&](VkDescriptorSet set){return set&&!registry.owners.count(set);};
        const auto prune=[&](auto& map){
            for(auto i=map.begin();i!=map.end();){
                const auto set=(i++)->first;
                if(unowned(set))forgetSetObservationsLocked(dev,set);
            }
        };
        prune(dev->sets);prune(dev->blobShadow.placed);
        prune(dev->aurora.descriptors);prune(dev->aurora.allDescriptors);
        auto& known=dev->pointCubes.cullSets;
        known.erase(std::remove_if(known.begin(),known.end(),unowned),known.end());
        auto& witness=dev->aurora.read.witness;
        for(auto set:{dev->skyTextures.starSet,witness.bindless,witness.call.records,dev->lastSet3.load(std::memory_order_relaxed)})
            if(unowned(set))forgetSetObservationsLocked(dev,set);
    }
    const auto group=registry.pools.find(pool);
    if(group==registry.pools.end())return;
    for(const auto set:group->second){
        registry.owners.erase(set);
        forgetSetObservationsLocked(dev,set);
    }
    registry.pools.erase(group);
}

VKAPI_ATTR VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice device,const VkDescriptorSetAllocateInfo* info,VkDescriptorSet* out){
    auto* dev=deviceOf(device);
    const auto result=dev->AllocateDescriptorSets(device,info,out);
    if(result==VK_SUCCESS){
        std::lock_guard<std::mutex> lock(objectLock);
        auto& registry=dev->descriptorSets;
        for(uint32_t i=0;i<info->descriptorSetCount;++i){
            const auto set=out[i];
            if(const auto old=registry.owners.find(set);old!=registry.owners.end())
                forgetSetLocked(dev,old->second.pool,set);
            else if(registry.incomplete)forgetSetObservationsLocked(dev,set);
            try{
                auto& members=registry.pools[info->descriptorPool];
                members.push_back(set);
                try{registry.owners.emplace(set,DescriptorLifetime::Owner{info->descriptorPool,members.size()-1});}
                catch(const std::bad_alloc&){members.pop_back();throw;}
            }catch(const std::bad_alloc&){
                // The driver already returned a valid set. Keep the two
                // indices consistent and preserve its result.
                registry.incomplete=true;
                const auto group=registry.pools.find(info->descriptorPool);
                if(group!=registry.pools.end()&&group->second.empty())registry.pools.erase(group);
            }
        }
    }
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL FreeDescriptorSets(VkDevice device,VkDescriptorPool pool,uint32_t count,const VkDescriptorSet* sets){
    auto* dev=deviceOf(device);
    const auto result=dev->FreeDescriptorSets(device,pool,count,sets);
    if(result==VK_SUCCESS){
        std::lock_guard<std::mutex> lock(objectLock);
        for(uint32_t i=0;i<count;++i)if(sets[i])forgetSetLocked(dev,pool,sets[i]);
    }
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL ResetDescriptorPool(VkDevice device,VkDescriptorPool pool,VkDescriptorPoolResetFlags flags){
    auto* dev=deviceOf(device);
    const auto result=dev->ResetDescriptorPool(device,pool,flags);
    if(result==VK_SUCCESS)forgetDescriptorPool(dev,pool);
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyDescriptorPool(VkDevice device,VkDescriptorPool pool,const VkAllocationCallbacks* alloc){
    auto* dev=deviceOf(device);
    if(pool)forgetDescriptorPool(dev,pool);
    dev->DestroyDescriptorPool(device,pool,alloc);
}
