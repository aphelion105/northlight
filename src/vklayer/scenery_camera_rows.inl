// What nlvk::SceneryCamera needs from this frame: the placed models around the shadowed lamps, and the palettes of their draws.
// Included before updateFrameState.

// The lamps' casters already hold the models around them. Loaded for the last frame's lamps, so a new map starts without any.
void sceneryPlacements(Device* dev,const nlvk::FrameState& state){
    auto& scenery=dev->sceneryCamera;
    const auto& c=dev->pointCubes;
    std::vector<std::shared_ptr<const DeviceArena>> casters;
    if(c.trackerMap==state.map)for(unsigned slot=0;slot<c.slots;++slot)
        if(const auto& resident=c.perSlot[slot].casters.resident;resident&&std::find(casters.begin(),casters.end(),resident)==casters.end())casters.push_back(resident);
    if(std::equal(casters.begin(),casters.end(),dev->sceneryCasters.begin(),dev->sceneryCasters.end(),
                  [](const auto& now,const auto& known){return now==known.lock();}))return;
    scenery.placements.clear();
    for(const auto& item:casters)for(const auto& model:item->placedModels)
        scenery.place(model.matrix,{model.translation.x,model.translation.y,model.translation.z});
    dev->sceneryCasters.assign(casters.begin(),casters.end());
}

void readSceneryRows(Device* dev,const OpenPass& pass){
    auto& scenery=dev->sceneryCamera;
    scenery.rows.clear();
    if(scenery.placements.size()<scenery.Needed)return;
    std::scoped_lock guard(replayLock,objectLock);
    const auto add=[&](VkDescriptorSet handle,uint32_t instance){
        const auto set=dev->sets.find(handle);
        if(set==dev->sets.end())return;
        const SetBinding *records=nullptr,*rows=nullptr;
        for(const auto& b:set->second)if(b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
            if(b.binding==0)records=&b;
            if(b.binding==1)rows=&b;
        }
        if(!records||!rows)return;
        uint32_t bones=0;
        if(const auto* record=bufferBytes(dev,records->buffer,records->offset+VkDeviceSize(instance)*160+148,sizeof bones))std::memcpy(&bones,record,sizeof bones);
        nlvk::BuildingRows row;
        const auto* palette=bones?bufferBytes(dev,rows->buffer,rows->offset+VkDeviceSize(bones)*16,sizeof row):nullptr;
        if(!palette)return;
        std::memcpy(&row,palette,sizeof row);
        scenery.add(row);
    };
    // The box is in world space, so a draw far from every placement needs no read.
    const auto mayShow=[&](const CulledDraws::Draw& draw){
        constexpr float Margin=.5f;
        return std::any_of(scenery.placements.begin(),scenery.placements.end(),[&](const auto& p){
            for(unsigned k=0;k<3;++k)if(!(p.at[k]>=draw.low[k]-Margin&&p.at[k]<=draw.high[k]+Margin))return false;
            return true;
        });
    };
    std::vector<CulledDraws> culled;
    std::vector<VkDescriptorSet> culledSets;
    std::vector<HazeDraw> direct;
    for(VkCommandBuffer cb:pass.secondaries){
        const auto it=dev->replayLists.find(cb);
        if(it==dev->replayLists.end()||!it->second->active||it->second->broken)continue;
        for(const auto& op:it->second->ops){
            if(op.kind!=ReplayOp::Actor)continue;
            if(op.instances)direct.push_back(op.actor);
            else if(op.indirect.indexed&&op.indirect.count&&culledOnGpu(dev,op.indirect)){culled.push_back({&op.indirect});culledSets.push_back(op.actor.set);}
        }
    }
    for(size_t i=0;i<culled.size();++i)if(!culled[i].searched)readCulledDraws(dev,culled,i);
    for(size_t i=0;i<culled.size();++i)for(const auto& draw:culled[i].draws)
        if(scenery.rows.size()<scenery.MaxRows&&mayShow(draw))add(culledSets[i],draw.firstInstance);
    // These have no box, so they may all be characters. They come last.
    for(const auto& draw:direct)if(scenery.rows.size()<scenery.MaxRows)add(draw.set,draw.instance);
}
