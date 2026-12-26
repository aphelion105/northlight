struct EquipmentFogObservation {
    unsigned journals=0,stale=0,entries=0,indirect=0,instance=0,reads=0,missing=0,projection=0,neutral=0,invalid=0,duplicate=0;
};

void reportEquipmentFog(Device* dev,const nlvk::FrameState& state,const EquipmentFogObservation& seen,
                        uint64_t passFrame,uint64_t readFrame,const char* result){
    if(!equipmentFogTraceWanted.load(std::memory_order_relaxed))return;
    auto& trace=dev->equipmentFogTrace;
    const auto binds=trace.binds.load(std::memory_order_relaxed);
    if(!binds&&state.serial%240!=1)return;
    if(trace.reports.load(std::memory_order_relaxed)&&state.serial%240!=1)return;
    if(trace.reports.fetch_add(1,std::memory_order_relaxed)>=8)return;
    logf("STOCKM2FOGLIGHT trace map=%s passFrame=%llu readFrame=%llu result=%s binds=%u draws=%u direct=%u indirect=%u withoutJournal=%u "
         "journals=%u stale=%u entries=%u indirectEntries=%u instanceRejected=%u reads=%u missing=%u projectionMismatch=%u neutral=%u invalid=%u duplicate=%u",
         state.map,(unsigned long long)passFrame,(unsigned long long)readFrame,result,binds,trace.draws.load(std::memory_order_relaxed),
         trace.direct.load(std::memory_order_relaxed),trace.indirect.load(std::memory_order_relaxed),trace.withoutJournal.load(std::memory_order_relaxed),
         seen.journals,seen.stale,seen.entries,seen.indirect,seen.instance,seen.reads,seen.missing,seen.projection,seen.neutral,seen.invalid,seen.duplicate);
}

// Walks the actor replay ops flagged equipmentBank of one world pass and hands every decoded bank to `each`. Returns why the
// pass is out of scope (nullptr when it was read). `frame` is the stock frame the caller sampled for this pass.
template<class F> const char* readEquipmentBanks(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,
                                                 EquipmentFogObservation& seen,unsigned readLimit,uint64_t frame,F&& each){
    using namespace nlvk::equipment_fog;
    if(!state.hazeInputs||!pass.legacySecondary)return "world-scope";
    if(!pass.earlySpellStamp||pass.earlySpellStamp!=frame)return "primary-frame";
    std::scoped_lock guard(replayLock,objectLock);
    const auto bytes=[&](const SetBinding& binding,VkDeviceSize relative,size_t size){
        if(relative>binding.range||size>binding.range-relative||relative>UINT64_MAX-binding.offset)
            return static_cast<const unsigned char*>(nullptr);
        const auto buffer=dev->buffers.find(binding.buffer);
        if(buffer==dev->buffers.end())return static_cast<const unsigned char*>(nullptr);
        const auto memory=dev->memories.find(buffer->second.memory);
        if(memory==dev->memories.end()||!(memory->second.flags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            return static_cast<const unsigned char*>(nullptr);
        return bufferBytes(dev,binding.buffer,binding.offset+relative,size);
    };
    for(const auto cb:pass.secondaries){
        const auto journal=dev->replayLists.find(cb);
        if(journal==dev->replayLists.end())continue;
        const auto& list=*journal->second;
        if(!list.active||list.broken||!list.oneTime||!compatibleScenePassLocked(dev,pass.rp,list.inheritedPass)||
           (list.inheritedFramebuffer&&list.inheritedFramebuffer!=pass.fb))continue;
        if(list.earlySpellStamp!=pass.earlySpellStamp){++seen.stale;continue;}
        ++seen.journals;
        for(const auto& op:list.ops){
            if(op.kind!=ReplayOp::Actor||!op.equipmentBank)continue;
            ++seen.entries;
            if(!op.instances){++seen.indirect;continue;}
            if(op.instances!=1||!op.actor.instance){++seen.instance;continue;}
            if(seen.reads==readLimit)break;
            ++seen.reads;
            const auto [records,rows]=actorRows(dev,op);
            if(!records||!rows){++seen.missing;continue;}
            const auto* record=bytes(*records,VkDeviceSize(op.actor.instance)*160+152,4);
            uint32_t block=0;if(record)std::memcpy(&block,record,4);
            if(!block){++seen.missing;continue;}
            const auto* projection=bytes(*rows,(VkDeviceSize(block)+ProjectionRow)*16,64);
            if(!projection){++seen.missing;continue;}
            if(std::memcmp(projection,state.projectionRows,64)){++seen.projection;continue;}
            float bank[BankFloats];
            const auto* data=bytes(*rows,(VkDeviceSize(block)+BankRow)*16,sizeof bank);
            if(!data){++seen.missing;continue;}
            std::memcpy(bank,data,sizeof bank);
            if(bank[0]==0&&bank[1]==0&&bank[2]==0){++seen.neutral;continue;}
            NorthlightEquipmentLights::Native light;
            if(!decode(bank,state.inverseView,state.position,light)){++seen.invalid;continue;}
            each(light);
        }
        if(seen.reads>=readLimit)break;
    }
    return nullptr;
}

bool appendEquipmentFog(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,
                        NorthlightLocalLightSelection::Selection& lights,unsigned limit){
    using NorthlightEquipmentLights::Native;
    constexpr unsigned ReadLimit=16;
    EquipmentFogObservation seen;
    const uint64_t frame=state.hazeInputs&&pass.legacySecondary?spellFogOpenFrame(false):0;
    const auto report=[&](const char* reason){reportEquipmentFog(dev,state,seen,pass.earlySpellStamp,frame,reason);};
    if(lights.count>=std::min(limit,64u)){report("catalogue-budget");return false;}

    Native nearest{};
    float best=NorthlightEquipmentLights::MaxDistance*NorthlightEquipmentLights::MaxDistance;
    if(const char* why=readEquipmentBanks(dev,pass,state,seen,ReadLimit,frame,[&](const Native& light){
        if(nlvk::equipment_fog::matchesAuthored(light,lights)){++seen.duplicate;return;}
        const float distance=NorthlightEquipmentLights::distance2(light.position,state.position);
        if(distance<best){best=distance;nearest=light;}
    })){report(why);return false;}
    if(best>=NorthlightEquipmentLights::MaxDistance*NorthlightEquipmentLights::MaxDistance){report("no-eligible-bank");return false;}
    if(pass.earlySpellStamp!=spellFogOpenFrame(false)){report("frame-advanced");return false;}
    const bool accepted=nlvk::equipment_fog::append(lights,nearest,state.position);
    report(accepted?"accepted":"source-range");
    return accepted;
}
