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

// The draws the selection leaves out, and (with an actor detail map) the kept draws that lie inside it. D3D9 tests each caster's
// bounds against Inset and Stay of the map; the stream carries only the palette root, so the root is tested against those limits
// minus DetailRootMargin yards of body (decisions log, task 4.2; nlvk::actor_selection::detailInside).
// An indirect op batches the draws of many actors, near and far, so the detail decision is made per draw inside it:
// split[op][i] is 1 when sub-draw i of the op belongs to the detail map and 0 when the near cascade keeps it.
struct ActorSelection {
    std::unordered_set<const ReplayOp*> dropped,inside;
    std::unordered_map<const ReplayOp*,std::vector<char>> split;
};

// What the host reads of one indirect draw's command: the first instance's palette block and every instance's root
// (empty `roots`, instances 0: no instance range or an unreadable root, so the sub-draw is not a detail candidate).
struct IndirectSub {uint32_t bone=0,instances=0;std::vector<float> roots;};
struct IndirectRead {const ReplayOp* op=nullptr;std::vector<IndirectSub> subs;};

// Reads the commands an indirect actor op will execute (count, args, records, rows are host-mapped). False when any
// read fails: the op then replays whole, as before. Takes objectLock; the caller must not hold hostLock.
bool readIndirect(Device* dev,const ReplayOp& op,const nlvk::FrameState& state,IndirectRead& out){
    namespace A=nlvk::actor_selection;
    const auto& in=op.indirect;
    std::lock_guard<std::mutex> guard(objectLock);
    uint32_t n=in.max;
    if(in.count){
        const unsigned char* c=bufferBytes(dev,in.count,in.countOffset,4);
        if(!c)return false;
        uint32_t written;std::memcpy(&written,c,4);n=std::min(n,written);
    }
    const auto [records,rows]=actorRows(dev,op);
    if(!records||!rows)return false;
    const uint32_t size=in.indexed?20u:16u,stride=in.stride?in.stride:size;
    out.op=&op;out.subs.assign(n,{});
    for(uint32_t i=0;i<n;++i){
        const unsigned char* cmd=bufferBytes(dev,in.args,in.argsOffset+VkDeviceSize(i)*stride,size);
        if(!cmd)return false;
        const auto command=A::indirectCommand(cmd,in.indexed);
        if(command.instances<1||command.instances>64)continue;
        auto& sub=out.subs[i];
        for(uint32_t k=0;k<command.instances;++k){
            uint32_t bone=0;float root[3];
            if(const auto* b=actorBinding(dev,*records,(VkDeviceSize(command.firstInstance)+k)*160+148,4))std::memcpy(&bone,b,4);
            if(!bone||!A::paletteRoot(actorBinding(dev,*rows,VkDeviceSize(bone)*16,48),state.inverseView,root)){sub.roots.clear();break;}
            if(!k)sub.bone=bone;
            sub.roots.insert(sub.roots.end(),root,root+3);
        }
        if(!sub.roots.empty())sub.instances=command.instances;
    }
    return true;
}
// What one direct actor op's draw record holds: its texture indices, its palette block and, when the palette is readable, the root.
// Takes objectLock. `rows` is false when the op's set bindings are unknown (the op is then not read at all).
struct ActorRecord {bool rows=false,hasRoot=false;uint32_t bone=0,textures[4]={};float root[3]={};};
ActorRecord readActorRecord(Device* dev,const ReplayOp& op,const nlvk::FrameState& state){
    namespace A=nlvk::actor_selection;
    ActorRecord out;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto [records,rows]=actorRows(dev,op);
    if(!records||!rows)return out;
    out.rows=true;
    const VkDeviceSize record=VkDeviceSize(op.actor.instance)*160;
    if(const auto* bytes=actorBinding(dev,*records,record+148,4))std::memcpy(&out.bone,bytes,4);
    if(const auto* bytes=actorBinding(dev,*records,record+128,16))std::memcpy(out.textures,bytes,16);
    out.hasRoot=out.bone&&A::paletteRoot(actorBinding(dev,*rows,VkDeviceSize(out.bone)*16,48),state.inverseView,out.root);
    return out;
}
ActorSelection selectActorCasters(Device* dev,const OpenPass& world,const nlvk::FrameState& state,
        const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,const float* pivot,const nlvk::AoSettings& settings,
        const float* detailMatrix=nullptr){
    namespace A=nlvk::actor_selection;
    ActorSelection result;
    auto& dropped=result.dropped;
    const A::Config config{settings.shadow.actorRadius,settings.shadow.actorBudgetMiB,settings.shadow.actorCpuMs,settings.shadow.minSkinnedTriangles};
    std::vector<A::Candidate> candidates;std::vector<const ReplayOp*> ops;
    uint32_t unreadable=0x80000000u;
    // Collection funnel, logged with the selection: where actor ops leave before becoming candidates.
    uint32_t lists=0,listsSkipped=0,actorOps=0,notCast=0,noGeometry=0,badProjection=0,noRows=0;
    uint32_t indirectOps=0,splitOps=0,detailDraws=0;
    std::vector<IndirectRead> indirects;
    for(const auto secondary:world.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> guard(replayLock);
            const auto journal=dev->replayLists.find(secondary);
            if(journal!=dev->replayLists.end())list=journal->second.get();
        }
        ++lists;
        if(!list||list->broken||!list->active||!list->actorDraws||!list->inheritedPass){++listsSkipped;continue;}
        bool cast=false,rigid=false,indirectCast=false;VkPipeline current=VK_NULL_HANDLE;
        for(const auto& op:list->ops){
            if(op.kind==ReplayOp::Pipeline){
                std::lock_guard<std::mutex> guard(objectLock);
                const auto found=variants.find(op.pipeline);
                cast=found!=variants.end()&&found->second.pipeline;rigid=found!=variants.end()&&found->second.rigid;
                indirectCast=cast&&found->second.indirect!=VK_NULL_HANDLE;current=op.pipeline;
                continue;
            }
            if(op.kind!=ReplayOp::Actor)continue;
            ++actorOps;
            if(!cast){++notCast;continue;}
            if(op.indirect.args){
                // The gates the draw path applies to an indirect op; it is split per sub-draw after the selector runs.
                ++indirectOps;
                if(detailMatrix&&indirectCast&&list->inheritedPass==world.rp){
                    indirects.emplace_back();
                    if(!readIndirect(dev,op,state,indirects.back()))indirects.pop_back();
                }
            }
            if(!op.instances||!op.primitives){++noGeometry;continue;}
            if(!actorProjectionMatches(dev,op,state.projection)){++badProjection;continue;}
            A::Candidate candidate;
            candidate.triangles=uint32_t(std::min<uint64_t>(uint64_t(op.primitives)*op.instances,UINT32_MAX));
            const auto record=readActorRecord(dev,op,state);
            if(!record.rows){++noRows;continue;}
            const uint32_t bone=record.bone;
            if(record.hasRoot){std::memcpy(candidate.root,record.root,sizeof candidate.root);candidate.hasRoot=true;}
            candidate.group=bone?bone:unreadable++;
            candidate.rigid=rigid;
            candidate.key=A::drawKey(uint64_t(reinterpret_cast<uintptr_t>(current)),candidate.triangles,record.textures);
            candidates.push_back(candidate);ops.push_back(&op);
        }
    }
    if(candidates.empty()&&indirects.empty())return result;
    std::lock_guard<std::mutex> guard(hostLock);
    try{
        auto& device=actorSelections[dev];
        nlvk::actor_selection::Report report;
        if(!candidates.empty()){
            report=device.selector.select(candidates,device.keep,config,state.position,pivot);
            for(size_t i=0;i<ops.size();++i)if(!device.keep[i])dropped.insert(ops[i]);
        }
        if(detailMatrix){
            std::unordered_set<uint32_t> now;
            for(size_t i=0;i<ops.size();++i){
                if(!device.keep[i]||!candidates[i].hasRoot)continue;
                if(A::detailInside(candidates[i].root,detailMatrix,device.inDetail.count(candidates[i].group)!=0)){
                    result.inside.insert(ops[i]);now.insert(candidates[i].group);
                }
            }
            for(auto& read:indirects){
                std::vector<char> flags(read.subs.size(),0);
                bool any=false;
                for(size_t i=0;i<read.subs.size();++i){
                    const auto& sub=read.subs[i];
                    if(!sub.instances)continue;
                    const bool stay=device.inDetail.count(sub.bone)!=0;
                    bool in=true;
                    for(uint32_t k=0;k<sub.instances&&in;++k)in=A::detailInside(&sub.roots[3*size_t(k)],detailMatrix,stay);
                    if(!in)continue;
                    flags[i]=1;any=true;now.insert(sub.bone);++detailDraws;
                }
                if(any){result.split.emplace(read.op,std::move(flags));++splitOps;}
            }
            device.inDetail.swap(now);
        }else device.inDetail.clear();
        const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
        if(!device.logged||present-device.lastLog>=600u){
            device.logged=true;device.lastLog=present;
            logf("ACTORSHADOW selected=%zu radius=%u level=%u candidates=%zu small=%zu mode=%d",
                 report.selected,report.radius,report.level,report.candidates,report.small,int(report.mode));
            logf("ACTORSHADOW funnel lists=%u skipped=%u actorOps=%u notCast=%u noGeometry=%u badProjection=%u noRows=%u candidates=%zu indirectOps=%u splitOps=%u detailDraws=%u eye=(%.1f,%.1f,%.1f) pivot=(%.1f,%.1f,%.1f)",
                 lists,listsSkipped,actorOps,notCast,noGeometry,badProjection,noRows,candidates.size(),indirectOps,splitOps,detailDraws,
                 state.position[0],state.position[1],state.position[2],
                 pivot?pivot[0]:0.f,pivot?pivot[1]:0.f,pivot?pivot[2]:0.f);
        }
    }catch(const std::bad_alloc&){dropped.clear();result.inside.clear();result.split.clear();}
    return result;
}
