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
    std::vector<char> keep;
    LARGE_INTEGER lastEnd{};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    std::chrono::steady_clock::time_point lastSteady{};
#endif
    bool logged=false;unsigned lastLog=0;
    std::unordered_set<uint32_t> inDetail; // palette groups whose caster is in the detail map (Stay hysteresis)
    float selfAt[3]={};unsigned selfPresent=0;bool hasSelf=false;
};
std::unordered_map<Device*,ActorSelectionDevice> actorSelections;

bool actorSelfPosition(Device* dev,unsigned present,float (&out)[3]){
    std::lock_guard<std::mutex> guard(hostLock);
    const auto found=actorSelections.find(dev);
    if(found==actorSelections.end()||!found->second.hasSelf||present-found->second.selfPresent>4u)return false;
    std::memcpy(out,found->second.selfAt,sizeof out);
    return true;
}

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
            float dt=state.lastEnd.QuadPart?float(double(end.QuadPart-state.lastEnd.QuadPart)/double(frequency.QuadPart)):0.f;
            state.lastEnd=end;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(getenv("NORTHLIGHT_TEST_CLOCK_OFFSET_MS")){
                const auto steady=fixtureSteadyNow();
                dt=state.lastSteady.time_since_epoch().count()?std::chrono::duration<float>(steady-state.lastSteady).count():0.f;
                state.lastSteady=steady;
            }
#endif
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
// One indirect op batches many actors. A flag of 1 sends a sub-draw to the detail map. Keep 0 in the near cascade.
struct ActorSelection {
    std::vector<ActorCommand> commands;
    std::vector<std::vector<char>> split;
    std::deque<ReplayOp> expanded; // direct draw ops expanded from GPU-culled indirect batches
    bool complete=true;
};

// What the host reads of one indirect draw's command: the first instance's palette block and every instance's root
// (instances 0: no range or an unreadable root). Store all positions in
// one array so an indirect batch does not allocate per sub-draw.
struct IndirectSub {uint32_t bone=0,instances=0;size_t first=0;};
struct IndirectRead {
    size_t command=0;
    std::vector<IndirectSub> subs;
    std::vector<float> roots;
};

// The draws an indirect actor op will execute. False when any of them cannot be read. Under objectLock.
bool indirectCommands(Device* dev,const ReplayIndirect& in,std::vector<nlvk::actor_selection::IndirectCommand>& out){
    uint32_t n=in.max;
    if(in.count){
        const unsigned char* c=bufferBytes(dev,in.count,in.countOffset,4);
        if(!c)return false;
        uint32_t written;std::memcpy(&written,c,4);n=std::min(n,written);
    }
    const uint32_t size=in.indexed?20u:16u,stride=in.stride?in.stride:size;
    out.clear();
    if(!n)return true;
    const size_t need=size_t(n-1)*stride+size;
    const unsigned char* mapped=bufferBytes(dev,in.args,in.argsOffset,need);
    if(!mapped)return false;
    static thread_local std::vector<unsigned char> commands;
    commands.resize(need);
    NorthlightMappedRead::copy(commands.data(),mapped,need);
    for(uint32_t i=0;i<n;++i)out.push_back(nlvk::actor_selection::indirectCommand(commands.data()+size_t(i)*stride,in.indexed));
    return true;
}

// Reads the commands an indirect actor op will execute (count, args, records, rows are host-mapped). False when any
// read fails: the op then replays whole, as before. Takes objectLock; the caller must not hold hostLock.
bool readIndirect(Device* dev,const ReplayOp& op,const nlvk::FrameState& state,IndirectRead& out){
    namespace A=nlvk::actor_selection;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto [records,rows]=actorRows(dev,op);
    std::vector<A::IndirectCommand> commands;
    if(!records||!rows||!indirectCommands(dev,op.indirect,commands))return false;
    out.subs.assign(commands.size(),{});
    out.roots.clear();
    out.roots.reserve(3*commands.size());
    for(size_t i=0;i<commands.size();++i){
        const auto& command=commands[i];
        if(command.instances<1||command.instances>64)continue;
        auto& sub=out.subs[i];sub.first=out.roots.size();
        for(uint32_t k=0;k<command.instances;++k){
            uint32_t bone=0;float root[3];
            if(const auto* b=actorBinding(dev,*records,(VkDeviceSize(command.firstInstance)+k)*160+148,4))std::memcpy(&bone,b,4);
            const auto* palette=bone?actorBinding(dev,*rows,VkDeviceSize(bone)*16,48):nullptr;
            if(!A::paletteRoot(palette,state.inverseView,root)){
                out.roots.resize(sub.first);
                break;
            }
            if(!k)sub.bone=bone;
            out.roots.insert(out.roots.end(),root,root+3);
        }
        if(out.roots.size()>sub.first)sub.instances=command.instances;
    }
    return true;
}
// Reads the roots of draws extracted from a GPU-culled indirect batch (culled_draws.inl).
// Takes objectLock; the caller must not hold hostLock.
bool readCulledIndirect(Device* dev,const ReplayOp& op,const std::vector<CulledDraws::Draw>& draws,const nlvk::FrameState& state,IndirectRead& out){
    namespace A=nlvk::actor_selection;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto [records,rows]=actorRows(dev,op);
    if(!records||!rows)return false;
    out.subs.assign(draws.size(),{});
    out.roots.clear();
    out.roots.reserve(3*draws.size());
    for(size_t i=0;i<draws.size();++i){
        const auto& draw=draws[i];
        if(draw.instances<1||draw.instances>64)continue;
        auto& sub=out.subs[i];sub.first=out.roots.size();
        for(uint32_t k=0;k<draw.instances;++k){
            uint32_t bone=0;float root[3];
            if(const auto* b=actorBinding(dev,*records,(VkDeviceSize(draw.firstInstance)+k)*160+148,4))std::memcpy(&bone,b,4);
            const auto* palette=bone?actorBinding(dev,*rows,VkDeviceSize(bone)*16,48):nullptr;
            if(!A::paletteRoot(palette,state.inverseView,root)){
                out.roots.resize(sub.first);
                break;
            }
            if(!k)sub.bone=bone;
            out.roots.insert(out.roots.end(),root,root+3);
        }
        if(out.roots.size()>sub.first)sub.instances=draw.instances;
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
        const float* detailMatrix=nullptr) try {
    namespace A=nlvk::actor_selection;
    ActorSelection result;
    const A::Config config{settings.shadow.actorRadius,settings.shadow.actorBudgetMiB,settings.shadow.actorCpuMs,settings.shadow.minSkinnedTriangles};
    std::vector<A::Candidate> candidates;std::vector<size_t> ops;
    uint32_t unreadable=0x80000000u;
    ActorFunnel counts;
    uint32_t noRows=0,splitOps=0,detailDraws=0;
    std::vector<IndirectRead> indirects;
    struct CulledSplit {size_t firstCommand=0;IndirectRead read;};
    std::vector<CulledSplit> culledSplits;
    struct Visited {ActorCommand command;VkPipeline current;bool rigid;};
    std::vector<Visited> visited;
    std::vector<CulledDraws> culled;
    visitActorCommands(dev,world,state,variants,[&](const ActorCommand& command,VkPipeline current,bool rigid){
        visited.push_back({command,current,rigid});
        if(detailMatrix&&command.op&&command.op->kind==ReplayOp::Actor&&!command.op->instances&&
           command.op->indirect.indexed&&command.op->indirect.count)
            culled.push_back({&command.op->indirect});
    },counts);
    if(!culled.empty()){
        std::lock_guard<std::mutex> guard(objectLock);
        culled.erase(std::remove_if(culled.begin(),culled.end(),[&](const CulledDraws& item){return !culledOnGpu(dev,*item.call);}),culled.end());
        for(size_t i=0;i<culled.size();++i)if(!culled[i].searched)readCulledDraws(dev,culled,i);
    }
    size_t nextCulled=0;
    for(const auto& [command,current,rigid]:visited){
        if(command.op&&command.op->kind==ReplayOp::Actor&&!command.op->instances&&
           nextCulled<culled.size()&&culled[nextCulled].call==&command.op->indirect){
            const auto& item=culled[nextCulled++];
            if(!item.draws.empty()){
                IndirectRead read;
                if(readCulledIndirect(dev,*command.op,item.draws,state,read)){
                    const size_t firstCommand=result.commands.size();
                    const auto& op=*command.op;
                    for(const auto& draw:item.draws){
                        auto& single=result.expanded.emplace_back();
                        single.kind=ReplayOp::Actor;single.pipeline=op.pipeline;single.actor={op.actor.set,draw.firstInstance};
                        single.instances=draw.instances;single.primitives=draw.indices/3;
                        const VkDrawIndexedIndirectCommand call{draw.indices,draw.instances,draw.firstIndex,draw.vertexOffset,draw.firstInstance};
                        single.run=[call](Device* d,VkCommandBuffer c){
                            d->CmdDrawIndexed(c,call.indexCount,call.instanceCount,call.firstIndex,call.vertexOffset,call.firstInstance);
                        };
                        ActorCommand one=command;one.op=&single;
                        result.commands.push_back(one);
                    }
                    culledSplits.push_back({firstCommand,std::move(read)});
                    continue;
                }
            }
        }
        const size_t index=result.commands.size();
        result.commands.push_back(command);
        if(!command.op||command.op->kind!=ReplayOp::Actor)continue;
        const auto& op=*command.op;
        if(detailMatrix&&op.indirect.args){
            indirects.emplace_back();indirects.back().command=index;
            if(!readIndirect(dev,op,state,indirects.back()))indirects.pop_back();
        }
        if(!op.instances||!op.primitives)continue;
        A::Candidate candidate;
        candidate.triangles=uint32_t(std::min<uint64_t>(uint64_t(op.primitives)*op.instances,UINT32_MAX));
        const auto record=readActorRecord(dev,op,state);
        if(!record.rows){++noRows;continue;}
        const uint32_t bone=record.bone;
        if(record.hasRoot){std::memcpy(candidate.root,record.root,sizeof candidate.root);candidate.hasRoot=true;}
        candidate.group=bone?bone:unreadable++;
        candidate.rigid=rigid;
        candidate.key=A::drawKey(uint64_t(reinterpret_cast<uintptr_t>(current)),candidate.triangles,record.textures);
        candidates.push_back(candidate);ops.push_back(index);
    }
    if(candidates.empty()&&indirects.empty()&&culledSplits.empty())return result;
    A::SelfRayPick selfPick;
    {
        float fwd[3]={state.inverseView[8],state.inverseView[9],state.inverseView[10]};
        const float len=std::sqrt(fwd[0]*fwd[0]+fwd[1]*fwd[1]+fwd[2]*fwd[2]);
        if(len>1e-6f){
            fwd[0]/=len;fwd[1]/=len;fwd[2]/=len;
            for(const auto& c:candidates)if(c.hasRoot)selfPick.consider(c.root,state.position,fwd);
            for(const auto& read:indirects)
                for(const auto& sub:read.subs)
                    for(uint32_t k=0;k<sub.instances;++k)selfPick.consider(&read.roots[sub.first+3*size_t(k)],state.position,fwd);
            for(const auto& cs:culledSplits)
                for(const auto& sub:cs.read.subs)
                    for(uint32_t k=0;k<sub.instances;++k)selfPick.consider(&cs.read.roots[sub.first+3*size_t(k)],state.position,fwd);
        }
    }
    std::lock_guard<std::mutex> guard(hostLock);
    {
        auto& device=actorSelections[dev];
        const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
        if(selfPick.found){std::memcpy(device.selfAt,selfPick.at,sizeof device.selfAt);device.selfPresent=present;device.hasSelf=true;}
        nlvk::actor_selection::Report report;
        if(!candidates.empty()){
            report=device.selector.select(candidates,device.keep,config,state.position,pivot);
            for(size_t i=0;i<ops.size();++i)if(!device.keep[i])result.commands[ops[i]].region=ActorRegion::Dropped;
        }
        if(detailMatrix){
            std::unordered_set<uint32_t> now;
            for(size_t i=0;i<ops.size();++i){
                if(!device.keep[i]||!candidates[i].hasRoot)continue;
                if(A::detailInside(candidates[i].root,detailMatrix,device.inDetail.count(candidates[i].group)!=0)){
                    result.commands[ops[i]].region=ActorRegion::Detail;now.insert(candidates[i].group);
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
                    for(uint32_t k=0;k<sub.instances&&in;++k)in=A::detailInside(&read.roots[sub.first+3*size_t(k)],detailMatrix,stay);
                    if(!in)continue;
                    flags[i]=1;any=true;now.insert(sub.bone);++detailDraws;
                }
                if(any){
                    result.split.push_back(std::move(flags));
                    result.commands[read.command].split=uint32_t(result.split.size());
                    ++splitOps;
                }
            }
            for(const auto& cs:culledSplits){
                bool any=false;
                for(size_t i=0;i<cs.read.subs.size();++i){
                    const auto& sub=cs.read.subs[i];
                    if(!sub.instances)continue;
                    const bool stay=device.inDetail.count(sub.bone)!=0;
                    bool in=true;
                    for(uint32_t k=0;k<sub.instances&&in;++k)in=A::detailInside(&cs.read.roots[sub.first+3*size_t(k)],detailMatrix,stay);
                    if(!in)continue;
                    result.commands[cs.firstCommand+i].region=ActorRegion::Detail;
                    any=true;now.insert(sub.bone);++detailDraws;
                }
                if(any)++splitOps;
            }
            device.inDetail.swap(now);
        }else device.inDetail.clear();
        if(!device.logged||(present-device.lastLog>=600u&&NorthlightDiagnostics::enabled())){
            device.logged=true;device.lastLog=present;
            logf("ACTORSHADOW selected=%zu radius=%u level=%u candidates=%zu small=%zu mode=%d",
                 report.selected,report.radius,report.level,report.candidates,report.small,int(report.mode));
            logf("ACTORSHADOW funnel lists=%u skipped=%u actorOps=%u notCast=%u noGeometry=%u badProjection=%u noRows=%u candidates=%zu indirectOps=%u splitOps=%u detailDraws=%u eye=(%.1f,%.1f,%.1f) pivot=(%.1f,%.1f,%.1f)",
                 counts.lists,counts.skipped,counts.actors,counts.notCast,counts.noGeometry,counts.badProjection,noRows,candidates.size(),counts.indirect,splitOps,detailDraws,
                 state.position[0],state.position[1],state.position[2],
                 pivot?pivot[0]:0.f,pivot?pivot[1]:0.f,pivot?pivot[2]:0.f);
        }
    }
    return result;
}catch(const std::bad_alloc&){
    // No half-built plan: stream all eligible draws to the ordinary maps.
    ActorSelection fallback;fallback.complete=false;return fallback;
}
