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
    if(!state.hazeInputs)return "world-scope";
    if(!frame||(pass.legacySecondary&&pass.earlySpellStamp!=frame))return "primary-frame";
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
    struct Draw {const ReplayOp* op;uint32_t first,count;};
    std::vector<Draw> draws;
    std::vector<CulledDraws> culled;
    std::vector<const ReplayOp*> culledOps;
    std::vector<nlvk::actor_selection::IndirectCommand> commands;
    const auto add=[&](const ReplayOp& op,uint32_t first,uint32_t count){
        // Instance zero reads the registers of the draw itself.
        if(!first||!count||count>64){++seen.instance;return;}
        draws.push_back({&op,first,count});
    };
    for(const auto cb:pass.secondaries){
        const auto journal=dev->replayLists.find(cb);
        if(journal==dev->replayLists.end())continue;
        const auto& list=*journal->second;
        if(!list.active||list.broken||!list.oneTime||!compatibleScenePassLocked(dev,pass.rp,list.inheritedPass)||
           (list.inheritedFramebuffer&&list.inheritedFramebuffer!=pass.fb))continue;
        if(list.earlySpellStamp!=frame){++seen.stale;continue;}
        ++seen.journals;
        for(const auto& op:list.ops){
            if(op.kind!=ReplayOp::Actor||!op.equipmentBank)continue;
            ++seen.entries;
            if(op.instances){add(op,op.actor.instance,op.instances);continue;}
            ++seen.indirect;
            if(op.indirect.indexed&&op.indirect.count&&culledOnGpu(dev,op.indirect)){
                culled.push_back({&op.indirect});culledOps.push_back(&op);
            }else if(op.indirect.args&&indirectCommands(dev,op.indirect,commands)){
                for(const auto& command:commands)add(op,command.firstInstance,command.instances);
            }else ++seen.missing;
        }
    }
    for(size_t i=0;i<culled.size();++i){
        if(!culled[i].searched)readCulledDraws(dev,culled,i);
        for(const auto& draw:culled[i].draws)add(*culledOps[i],draw.firstInstance,draw.instances);
    }
    static_assert(FirstRow==ProjectionRow);
    struct Instance {const ReplayOp* op;const SetBinding* rows;};
    std::vector<Instance> instances;
    std::vector<const unsigned char*> blocks;   // where each instance names its rows
    for(const auto& draw:draws){
        if(seen.reads==readLimit)break;
        const auto [records,rows]=actorRows(dev,*draw.op);
        if(!records||!rows){++seen.missing;continue;}
        for(uint32_t i=0;i<draw.count&&seen.reads<readLimit;++i,++seen.reads){
            instances.push_back({draw.op,rows});
            blocks.push_back(bytes(*records,(VkDeviceSize(draw.first)+i)*160+152,4));
        }
    }
    const auto read=nlvk::readMappedBlocks<BankSpan>(blocks,[&](size_t instance,uint32_t block){
        return bytes(*instances[instance].rows,(VkDeviceSize(block)+FirstRow)*16,BankSpan);
    });
    for(size_t i=0;i<instances.size();++i){
        const auto* data=read.at(i);
        if(!data){++seen.missing;continue;}
        if(std::memcmp(data,state.projectionRows,64)){++seen.projection;continue;}
        float bank[BankFloats];
        std::memcpy(bank,data+(BankRow-FirstRow)*16,sizeof bank);
        for(unsigned slot=0;slot<instances[i].op->equipmentBank;++slot){
            const float* colour=bank+4*slot;
            if(colour[0]==0&&colour[1]==0&&colour[2]==0){++seen.neutral;continue;}
            NorthlightEquipmentLights::Native light;
            if(!decodeLight(bank,slot,state.inverseView,state.position,light)){++seen.invalid;continue;}
            each(light);
        }
    }
    return nullptr;
}

// The equipment lights one world pass read, each once. Not complete: another reader must read the banks itself.
struct EquipmentRead {
    nlvk::EquipmentBanks banks;
    EquipmentFogObservation seen;
    uint64_t frame=0;
    bool complete=false;
};

bool appendEquipmentFog(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,
                        NorthlightLocalLightSelection::Selection& lights,unsigned limit,const EquipmentRead* read){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Fog);
    using NorthlightEquipmentLights::Native;
    EquipmentFogObservation seen;
    const uint64_t frame=state.hazeInputs?spellFogOpenFrame(false):0;
    const auto report=[&](const char* reason){reportEquipmentFog(dev,state,seen,pass.earlySpellStamp,frame,reason);};
    if(lights.count>=std::min(limit,64u)){report("catalogue-budget");return false;}

    NorthlightLocalLights::Light nearest{};
    const auto overridesFile=settingsRoot()/L"northlight-light-overrides.json";
    float best=NorthlightEquipmentLights::MaxDistance*NorthlightEquipmentLights::MaxDistance;
    const auto consider=[&](const Native& light){
        if(nlvk::equipment_fog::matchesAuthored(light,lights)){++seen.duplicate;return;}
        const float distance=NorthlightEquipmentLights::distance2(light.position,state.position);
        if(distance>=best)return;
        auto edited=NorthlightEquipmentLights::light(light,1,1.f);
        nlvk::lightEmitterControl().withCarried(overridesFile,[&](auto& carried,const auto& store){
            NorthlightLightOverrides::editCarried(edited,light,carried.types,store);});
        if(NorthlightLocalLights::valid(edited)){best=distance;nearest=edited;}
    };
    if(read&&read->complete&&read->frame==frame){
        seen=read->seen;
        std::for_each_n(read->banks.banks.begin(),read->banks.count,consider);
    }else if(const char* why=readEquipmentBanks(dev,pass,state,seen,nlvk::equipment_fog::ReadLimit,frame,consider)){report(why);return false;}
    if(best>=NorthlightEquipmentLights::MaxDistance*NorthlightEquipmentLights::MaxDistance){report("no-eligible-bank");return false;}
    if(frame!=spellFogOpenFrame(false)){report("frame-advanced");return false;}
    const bool accepted=nlvk::equipment_fog::append(lights,nearest,state.position);
    report(accepted?"accepted":"source-range");
    return accepted;
}
