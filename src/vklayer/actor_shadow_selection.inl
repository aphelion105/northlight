// Which skinned draws the actor sun map receives: D3D9's ActorShadowRadius, ActorShadowBudgetMiB,
// MinSkinnedTriangles and ActorShadowCpuMs, through actor_selection.h. Included from actor_shadow_draw.inl.
//
// Where the Vulkan stream carries the inputs D3D9 samples from vertex-shader constants (decisions log, task 4.1):
// - position: the draw's palette block. The record (set 3 binding 0, stride 160) holds boneBaseOffset at +148,
//   the first row of the bone palette in the rows SSBO (binding 1); bone 0's three registers give the root;
// - group: boneBaseOffset (the draws of one actor share its palette block);
// - identity key: the pipeline, the draw's triangle count and the record's texture indices (+128);
// - size: the triangle count the hook records on the ReplayOp (the stream has no buffer sizes).
// Indirect draws carry none of these (their range is read by the GPU) and are always kept.
struct ActorSelectionDevice {
    nlvk::actor_selection::Selector selector;
    std::vector<nlvk::actor_selection::Candidate> candidates;
    std::vector<const ReplayOp*> ops;
    std::vector<char> keep;
    LARGE_INTEGER lastEnd{};
    bool logged=false;unsigned lastLog=0;
    std::unordered_set<uint32_t> inDetail; // palette groups whose caster is in the detail map (Stay hysteresis)
};
std::unordered_map<Device*,ActorSelectionDevice> actorSelections;

// The CPU time of one drawWorldEffects (the layer's effects and the actor replay recording they hold) feeds
// D3D9's controller; its level lowers the actor radius. Budget 0 records nothing.
struct ActorCpuTimer {
    Device* dev;unsigned budget;LARGE_INTEGER start{};
    ActorCpuTimer(Device* d,unsigned b):dev(d),budget(b){if(budget)QueryPerformanceCounter(&start);}
    ~ActorCpuTimer(){
        if(!budget)return;
        LARGE_INTEGER end,frequency;QueryPerformanceCounter(&end);QueryPerformanceFrequency(&frequency);
        if(frequency.QuadPart<=0)return;
        const float ms=float(double(end.QuadPart-start.QuadPart)*1000.0/double(frequency.QuadPart));
        std::lock_guard<std::mutex> guard(hostLock);
        try{
            auto& state=actorSelections[dev];
            const float dt=state.lastEnd.QuadPart?float(double(end.QuadPart-state.lastEnd.QuadPart)/double(frequency.QuadPart)):0.f;
            state.lastEnd=end;
            state.selector.updateCpu(budget,ms,dt);
        }catch(const std::bad_alloc&){}
    }
};

const unsigned char* actorBinding(Device* dev,const SetBinding& binding,VkDeviceSize offset,size_t size){
    if(offset>binding.range||size>binding.range-offset||offset>UINT64_MAX-binding.offset)return nullptr;
    return bufferBytes(dev,binding.buffer,binding.offset+offset,size);
}

// The draws the selection leaves out, and (with an actor detail map) the kept draws that lie inside it.
// D3D9 tests each caster's bounds against Inset and Stay of the map; the stream carries only the palette root, so the
// root is tested against those limits minus DetailRootMargin yards of body (decisions log, task 4.2).
struct ActorSelection {
    std::unordered_set<const ReplayOp*> dropped,inside;
};
constexpr float DetailRootMargin=2.f;
ActorSelection selectActorCasters(Device* dev,const OpenPass& world,const nlvk::FrameState& state,
        const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,const float* pivot,const nlvk::AoSettings& settings,
        const float* detailMatrix=nullptr){
    namespace A=nlvk::actor_selection;
    ActorSelection result;
    auto& dropped=result.dropped;
    const A::Config config{settings.shadow.actorRadius,settings.shadow.actorBudgetMiB,settings.shadow.actorCpuMs,settings.shadow.minSkinnedTriangles};
    std::vector<A::Candidate> candidates;std::vector<const ReplayOp*> ops;
    uint32_t unreadable=0x80000000u;
    for(const auto secondary:world.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> guard(replayLock);
            const auto journal=dev->replayLists.find(secondary);
            if(journal!=dev->replayLists.end())list=journal->second.get();
        }
        if(!list||list->broken||!list->active||!list->actorDraws||!list->inheritedPass)continue;
        bool cast=false,rigid=false;VkPipeline current=VK_NULL_HANDLE;
        for(const auto& op:list->ops){
            if(op.kind==ReplayOp::Pipeline){
                std::lock_guard<std::mutex> guard(objectLock);
                const auto found=variants.find(op.pipeline);
                cast=found!=variants.end()&&found->second.pipeline;rigid=found!=variants.end()&&found->second.rigid;current=op.pipeline;
                continue;
            }
            if(op.kind!=ReplayOp::Actor||!cast||!op.instances||!op.primitives)continue;
            if(!actorProjectionMatches(dev,op,state.projection))continue;
            A::Candidate candidate;
            candidate.triangles=uint32_t(std::min<uint64_t>(uint64_t(op.primitives)*op.instances,UINT32_MAX));
            uint32_t bone=0,textures[4]={};
            {
                std::lock_guard<std::mutex> guard(objectLock);
                const auto [records,rows]=actorRows(dev,op);
                if(!records||!rows)continue;
                const VkDeviceSize record=VkDeviceSize(op.actor.instance)*160;
                if(const auto* bytes=actorBinding(dev,*records,record+148,4))std::memcpy(&bone,bytes,4);
                if(const auto* bytes=actorBinding(dev,*records,record+128,16))std::memcpy(textures,bytes,16);
                if(bone&&A::paletteRoot(actorBinding(dev,*rows,VkDeviceSize(bone)*16,48),state.inverseView,candidate.root))candidate.hasRoot=true;
            }
            candidate.group=bone?bone:unreadable++;
            candidate.rigid=rigid;
            candidate.key=A::drawKey(uint64_t(reinterpret_cast<uintptr_t>(current)),candidate.triangles,textures);
            candidates.push_back(candidate);ops.push_back(&op);
        }
    }
    if(candidates.empty())return result;
    std::lock_guard<std::mutex> guard(hostLock);
    try{
        auto& device=actorSelections[dev];
        const auto report=device.selector.select(candidates,device.keep,config,state.position,pivot);
        for(size_t i=0;i<ops.size();++i)if(!device.keep[i])dropped.insert(ops[i]);
        if(detailMatrix){
            const float margin=DetailRootMargin/NorthlightActorShadowMap::Radius;
            std::unordered_set<uint32_t> now;
            for(size_t i=0;i<ops.size();++i){
                if(!device.keep[i]||!candidates[i].hasRoot)continue;
                const auto& root=candidates[i].root;
                float c[3];
                for(unsigned axis=0;axis<3;++axis)c[axis]=root[0]*detailMatrix[axis]+root[1]*detailMatrix[4+axis]+root[2]*detailMatrix[8+axis]+detailMatrix[12+axis];
                const float limit=(device.inDetail.count(candidates[i].group)?NorthlightActorShadowMap::Stay:NorthlightActorShadowMap::Inset)-margin;
                if(std::max(std::fabs(c[0]),std::fabs(c[1]))<=limit&&c[2]>0&&c[2]<1){result.inside.insert(ops[i]);now.insert(candidates[i].group);}
            }
            device.inDetail.swap(now);
        }else device.inDetail.clear();
        const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
        if(!device.logged||present-device.lastLog>=600u){
            device.logged=true;device.lastLog=present;
            logf("ACTORSHADOW selected=%zu radius=%u level=%u candidates=%zu small=%zu mode=%d",
                 report.selected,report.radius,report.level,report.candidates,report.small,int(report.mode));
        }
    }catch(const std::bad_alloc&){dropped.clear();result.inside.clear();}
    return result;
}
