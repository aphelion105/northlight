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
bool actorSelfPosition(Device* dev,unsigned present,float (&out)[3]){
    std::lock_guard<std::mutex> guard(hostLock);
    const auto& state=dev->actorSun.selection;
    if(!state.hasSelf||present-state.selfPresent>4u)return false;
    std::memcpy(out,state.selfAt,sizeof out);
    return true;
}

// One controller sample per drawWorldEffects. Only actor selection and replay for directional and lamp maps
// count towards the radius budget. Keep partial costs local to this recording, including on early returns.
struct ActorCpuTimer {
    Device* dev;unsigned budget;
    int64_t ticks=0,ended=0;
    ActorCpuTimer(Device* d,unsigned b):dev(d),budget(b){}
    struct Span {
        ActorCpuTimer& timer;
        LARGE_INTEGER start{};
        explicit Span(ActorCpuTimer& t):timer(t){if(timer.budget)QueryPerformanceCounter(&start);}
        ~Span(){
            if(!timer.budget)return;
            LARGE_INTEGER end{};QueryPerformanceCounter(&end);
            if(end.QuadPart<=start.QuadPart)return;
            timer.ticks+=end.QuadPart-start.QuadPart;
            timer.ended=end.QuadPart;
        }
    };
    ~ActorCpuTimer(){
        auto& state=dev->actorSun.selection;
        if(!budget){
            if(!state.lastEnd.load(std::memory_order_relaxed))return;
            std::lock_guard<std::mutex> guard(hostLock);
            state.selector.updateCpu(0,0,0);
            state.lastEnd.store(0,std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            state.lastSteady={};
#endif
            return;
        }
        if(!ticks)return;
        LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
        if(frequency.QuadPart<=0)return;
        const float ms=float(double(ticks)*1000.0/double(frequency.QuadPart));
        std::lock_guard<std::mutex> guard(hostLock);
        const auto previous=state.lastEnd.load(std::memory_order_relaxed);
        if(ended<=previous)return;
        float dt=previous?float(double(ended-previous)/double(frequency.QuadPart)):0.f;
        state.lastEnd.store(ended,std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(getenv("NORTHLIGHT_TEST_CLOCK_OFFSET_MS")){
            const auto steady=fixtureSteadyNow();
            dt=state.lastSteady.time_since_epoch().count()?std::chrono::duration<float>(steady-state.lastSteady).count():0.f;
            state.lastSteady=steady;
        }
#endif
        state.selector.updateCpu(budget,ms,dt);
    }
};

// The draws the selection leaves out, and (with an actor detail map) the kept draws that lie inside it. D3D9 tests each caster's
// bounds against Inset and Stay of the map; the stream carries only the palette root, so the root is tested against those limits
// minus DetailRootMargin yards of body (decisions log, task 4.2; nlvk::actor_selection::detailInside).
// One indirect op batches many actors. A flag of 1 sends a sub-draw to the detail map. Keep 0 in the near cascade.
struct ActorSelection {
    std::vector<ActorCommand> commands;
    std::vector<std::vector<char>> split;
    std::vector<uint32_t> lampDraws;
    std::vector<nlvk::lamp_actors::Group> lampGroups;
    std::deque<ReplayOp> expanded; // direct draw ops expanded from GPU-culled indirect batches
    bool complete=true,hasDetail=false,knownCaster=false;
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
bool indirectCommands(Device* dev,const ReplayIndirect& in,std::vector<nlvk::actor_selection::IndirectCommand>& out,
                      std::vector<uint32_t>* snapshot=nullptr){
    uint32_t n;
    if(!readIndirectCount(dev,in,n))return false;
    const uint32_t size=in.indexed?20u:16u,stride=in.stride?in.stride:size;
    out.clear();
    if(!n)return true;
    const size_t need=size_t(n-1)*stride+size;
    const unsigned char* mapped=bufferBytes(dev,in.args,in.argsOffset,need);
    if(!mapped)return false;
    static thread_local std::vector<unsigned char> commands;
    commands.resize(need);
    NorthlightMappedRead::copy(commands.data(),mapped,need);
    if(snapshot)nlvk::lamp_actors::snapshotDraws(*snapshot,commands.data(),n,stride,size);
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
        nlvk::actor_selection::Source source,const float* detailMatrix) try {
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
                        if(single.instances&&single.primitives)result.knownCaster=true;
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
        auto& device=dev->actorSun.selection;
        auto& inDetail=device.inDetail[unsigned(source)];
        if(candidates.empty()&&indirects.empty()&&culledSplits.empty()){
            inDetail.clear();
            return result;
        }
        const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
        if(selfPick.found){std::memcpy(device.selfAt,selfPick.at,sizeof device.selfAt);device.selfPresent=present;device.hasSelf=true;}
        nlvk::actor_selection::Report report;
        if(!candidates.empty()){
            report=device.selector.select(candidates,device.keep,config,state.position,pivot,source);
            for(size_t i=0;i<ops.size();++i){
                if(device.keep[i])result.knownCaster=true;
                else result.commands[ops[i]].region=ActorRegion::Dropped;
            }
        }
        if(detailMatrix){
            std::unordered_set<uint32_t> now;
            for(size_t i=0;i<ops.size();++i){
                if(!device.keep[i]||!candidates[i].hasRoot)continue;
                if(A::detailInside(candidates[i].root,detailMatrix,inDetail.count(candidates[i].group)!=0)){
                    result.commands[ops[i]].region=ActorRegion::Detail;now.insert(candidates[i].group);
                }
            }
            for(auto& read:indirects){
                std::vector<char> flags(read.subs.size(),0);
                bool any=false;
                for(size_t i=0;i<read.subs.size();++i){
                    const auto& sub=read.subs[i];
                    if(!sub.instances)continue;
                    result.knownCaster=true;
                    const bool stay=inDetail.count(sub.bone)!=0;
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
                    const bool stay=inDetail.count(sub.bone)!=0;
                    bool in=true;
                    for(uint32_t k=0;k<sub.instances&&in;++k)in=A::detailInside(&cs.read.roots[sub.first+3*size_t(k)],detailMatrix,stay);
                    if(!in)continue;
                    result.commands[cs.firstCommand+i].region=ActorRegion::Detail;
                    any=true;now.insert(sub.bone);++detailDraws;
                }
                if(any)++splitOps;
            }
            result.hasDetail=!now.empty();
            inDetail.swap(now);
        }else inDetail.clear();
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
