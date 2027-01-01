// Actor casters of the lamp cubes. Each face an actor reaches is rastered like the actor sun maps, into a shared depth image,
// then merged into the face with MIN. Included after actor_shadow_draw.inl.
#include "lamp_actor_merge_frag.h"

// `commands` is the whole journal, with every GPU-culled op replaced by its direct draws, which `direct` keeps.
// Only draws with readable roots become casters. Takes objectLock.
nlvk::lamp_actors::Casters lampActorCasters(Device* dev,const OpenPass& world,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                            std::vector<ActorCommand>& commands,std::vector<nlvk::lamp_actors::Batch>& subDraws,std::deque<ReplayOp>& direct,uint32_t& culledItems,
                                            nlvk::PacingSteps& steps,const std::vector<PointCubeWork>& cubes,std::vector<uint32_t>* records){
    namespace A=nlvk::actor_selection;
    nlvk::lamp_actors::Casters out;
    float radius=0;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        A::Config config;config.radius=settings.shadow.actorRadius;config.cpuMs=settings.shadow.actorCpuMs;
        radius=float(dev->actorSun.selection.selector.radius(config));
    }
    ActorFunnel unused;
    struct Visited {ActorCommand command;bool rigid;};
    std::vector<Visited> visited;
    std::vector<CulledDraws> culled;
    visitActorCommands(dev,world,state,dev->actorSun.variants,[&](const ActorCommand& command,VkPipeline,bool rigid){
        const bool actor=command.op&&command.op->kind==ReplayOp::Actor;
        if(actor&&!command.unculled)return;
        visited.push_back({command,rigid});
        if(actor)visited.back().command.pipeline=command.unculled;
        if(actor&&!command.op->instances&&command.op->indirect.indexed&&command.op->indirect.count)
            culled.push_back({&command.op->indirect});
    },unused);
    steps.next(nlvk::FramePacing::LampActorCulled);
    {
        std::lock_guard<std::mutex> guard(objectLock);
        culled.erase(std::remove_if(culled.begin(),culled.end(),[&](const CulledDraws& item){return !culledOnGpu(dev,*item.call);}),culled.end());
        for(size_t i=0;i<culled.size();++i)if(!culled[i].searched)culledItems+=readCulledDraws(dev,culled,i);
    }
    // Timed as a whole: a clock read per draw would add to what it measures.
    steps.next(nlvk::FramePacing::LampActorRoots);
    struct Wanted {size_t command;uint32_t sub,count;};
    std::vector<Wanted> wanted;
    // One entry per instance of `wanted`. They point into tracked objects, so objectLock is held until the last read.
    std::vector<const unsigned char*> bones;
    std::vector<const SetBinding*> palettes;
    A::PaletteReads reads;
    const auto readPoses=[&]{
        return A::readPalettes(bones,state.inverseView,[&](size_t instance,uint32_t bone){
            return actorBinding(dev,*palettes[instance],VkDeviceSize(bone)*16,48);
        });
    };
    {
        std::lock_guard<std::mutex> guard(objectLock);
        const auto want=[&](size_t command,uint32_t sub,const ActorRows& set,uint32_t first,uint32_t count){
            wanted.push_back({command,sub,count});
            for(uint32_t i=0;i<count;++i){
                bones.push_back(actorBinding(dev,*set.records,(VkDeviceSize(first)+i)*160+148,4));
                palettes.push_back(set.rows);
            }
        };
        const auto addDirect=[&](const ActorCommand& command){
            const auto& op=*command.op;
            commands.push_back(command);
            subDraws.emplace_back();
            const auto set=actorRows(dev,op);
            if(set.records&&set.rows)want(commands.size()-1,0,set,op.actor.instance,op.instances);
        };
        std::vector<A::IndirectCommand> indirect;
        // Reading a position is slow, so most culled draws are left out by their box first.
        std::vector<nlvk::lamp_actors::Box> boxes;
        for(const auto& item:culled)for(const auto& draw:item.draws)
            boxes.push_back({{draw.low[0],draw.low[1],draw.low[2]},{draw.high[0],draw.high[1],draw.high[2]}});
        std::vector<char> kept;
        if(!boxes.empty()){
            std::vector<NorthlightGI::Vec3> others;   // the bodies that are not in the culling input
            if(radius>0){
                const auto add=[&](const ActorRows& set,uint32_t first,uint32_t count){
                    for(uint32_t i=0;i<count;++i){
                        bones.push_back(actorBinding(dev,*set.records,(VkDeviceSize(first)+i)*160+148,4));
                        palettes.push_back(set.rows);
                    }
                };
                size_t next=0;
                for(const auto& [command,rigid]:visited){
                    if(!command.op||command.op->kind!=ReplayOp::Actor)continue;
                    const auto& op=*command.op;
                    if(!op.instances&&next<culled.size()&&culled[next].call==&op.indirect){++next;continue;}
                    const auto set=actorRows(dev,op);
                    if(!set.records||!set.rows)continue;
                    if(op.instances)add(set,op.actor.instance,op.instances);
                    else if(op.indirect.args&&indirectCommands(dev,op.indirect,indirect))
                        for(const auto& sub:indirect)if(sub.instances<=64)add(set,sub.firstInstance,sub.instances);
                }
                const auto poses=readPoses();
                for(size_t i=0;i<bones.size();++i)if(const auto* pose=poses.pose(i))others.push_back({pose->root[0],pose->root[1],pose->root[2]});
                bones.clear();palettes.clear();
            }
            kept=nlvk::lamp_actors::nearBoxes(boxes,others,{state.position[0],state.position[1],state.position[2]},
                                              {state.inverseView[8],state.inverseView[9],state.inverseView[10]},radius,cubes);
        }
        size_t nextCulled=0,nextBox=0;
        for(const auto& [command,rigid]:visited){
            if(!command.op||command.op->kind!=ReplayOp::Actor){commands.push_back(command);subDraws.emplace_back();continue;}
            const auto& op=*command.op;
            if(op.instances){
                const uint64_t triangles=uint64_t(op.primitives)*op.instances;
                if(triangles&&!NorthlightReplayShadowPolicy::small(true,uint32_t(std::min<uint64_t>(triangles,UINT32_MAX)),settings.shadow.minSkinnedTriangles,rigid))addDirect(command);
                continue;
            }
            if(nextCulled<culled.size()&&culled[nextCulled].call==&op.indirect){
                for(const auto& draw:culled[nextCulled++].draws){
                    if(!kept[nextBox++]||draw.instances>64)continue;
                    auto& single=direct.emplace_back();
                    single.kind=ReplayOp::Actor;single.pipeline=op.pipeline;single.actor={op.actor.set,draw.firstInstance};
                    single.instances=draw.instances;single.primitives=draw.indices/3;
                    const VkDrawIndexedIndirectCommand call{draw.indices,draw.instances,draw.firstIndex,draw.vertexOffset,draw.firstInstance};
                    single.run=[call](Device* d,VkCommandBuffer c){
                        d->CmdDrawIndexed(c,call.indexCount,call.instanceCount,call.firstIndex,call.vertexOffset,call.firstInstance);
                    };
                    ActorCommand one=command;one.op=&single;
                    addDirect(one);
                }
                continue;
            }
            const auto set=actorRows(dev,op);
            auto* snapshot=command.multiDraw?records:nullptr;
            const auto first=snapshot?snapshot->size():0;
            if(!op.indirect.args||!set.records||!set.rows||!indirectCommands(dev,op.indirect,indirect,snapshot))continue;
            commands.push_back(command);
            subDraws.push_back({uint32_t(indirect.size()),first});
            for(uint32_t i=0;i<indirect.size();++i)
                if(const auto& sub=indirect[i];sub.instances>=1&&sub.instances<=64)want(commands.size()-1,i,set,sub.firstInstance,sub.instances);
        }
        reads=readPoses();
    }
    size_t instance=0;
    for(const auto& draw:wanted){
        const size_t from=instance,first=out.roots.size();
        instance+=draw.count;
        bool readable=true;
        for(size_t i=from;i<instance&&readable;++i)readable=reads.pose(i)!=nullptr;
        if(!readable)continue;
        for(size_t i=from;i<instance;++i){
            const auto& pose=*reads.pose(i);
            out.roots.push_back({pose.root[0],pose.root[1],pose.root[2]});
            std::copy_n(pose.axes,9,out.axes.emplace_back().begin());
        }
        out.draws.push_back({draw.command,draw.sub,first,draw.count});
    }
    steps.next(nlvk::FramePacing::LampActorTests);
    framePacing.count(nlvk::FramePacing::ActorDraws,unsigned(out.draws.size()));
    framePacing.count(nlvk::FramePacing::ActorInstances,unsigned(out.roots.size()));
    framePacing.count(nlvk::FramePacing::ActorCulledItems,culledItems);
    nlvk::lamp_actors::limitRadius(out,{state.position[0],state.position[1],state.position[2]},
                                   {state.inverseView[8],state.inverseView[9],state.inverseView[10]},radius,cubes);
    return out;
}

// The commands one face replays. Secondaries without a caster for it are left out, and so is the state after the last one.
// Keep one mask per participating indirect command for this recording only.
struct LampFaceScratch {
    ActorSelection selection;
    std::vector<uint32_t> slots,selected,upload;
    uint32_t base=0;
};
const ActorSelection& lampFaceSelection(LampFaceScratch& scratch,const std::vector<ActorCommand>& commands,
        const std::vector<nlvk::lamp_actors::Batch>& subDraws,const nlvk::lamp_actors::Casters& casters,const nlvk::lamp_actors::Lamp& lamp,
        unsigned face,const std::vector<uint32_t>& records,uint32_t limit){
    auto& out=scratch.selection;
    out.commands.clear();scratch.upload.clear();out.lampGroups.clear();
    size_t next=0,kept=0;
    for(size_t i=0;i<commands.size();++i){
        if(!commands[i].op)out.commands.resize(kept);
        if(!commands[i].op||commands[i].op->kind!=ReplayOp::Actor){out.commands.push_back(commands[i]);continue;}
        auto& selected=scratch.selected;
        selected.clear();
        for(;next<casters.draws.size()&&casters.draws[next].command==i;++next)
            if((lamp.masks[next]>>face)&1u)selected.push_back(casters.draws[next].sub);
        if(selected.empty())continue;
        out.commands.push_back(commands[i]);
        kept=out.commands.size();
        auto& cmd=out.commands.back();
        cmd.region=ActorRegion::Detail;
        const auto batch=subDraws[i];
        if(!batch.count)continue;
        // The indices are already in source order. Gather directly from
        // them, without allocating or scanning a mask on the grouped path.
        // Only shaders that cannot observe DrawIndex allow multiDraw.
        if(cmd.multiDraw&&limit>1){
            auto group=nlvk::lamp_actors::groupDraws(selected,cmd.op->indirect.indexed,limit,records,batch,scratch.upload,scratch.base);
            if(group.count){
                out.lampGroups.push_back(group);
                cmd.grouped=true;cmd.split=uint32_t(out.lampGroups.size());
                continue;
            }
        }
        if(scratch.slots.empty())scratch.slots.resize(commands.size());
        if(!scratch.slots[i]){
            out.split.emplace_back();
            scratch.slots[i]=uint32_t(out.split.size());
        }
        cmd.split=scratch.slots[i];
        auto& mask=out.split[cmd.split-1];
        mask.assign(batch.count,0);
        for(auto sub:selected)mask[sub]=1;
    }
    out.commands.resize(kept);
    return out;
}

HostPass lampMergePass(){
    HostPass pass;
    pass.name="lamp actor merge";pass.code=lamp_actor_merge_frag_spv;pass.bytes=sizeof lamp_actor_merge_frag_spv;
    pass.loadTarget=true;
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,VK_COLOR_COMPONENT_R_BIT};
    return pass;
}

// The host owns the pass and pipeline. Release only successfully created
// objects, before the cube views disappear or after a failed first use.
void lampMergeFree(Device* dev){
    auto& merge=dev->pointCubes.merge;
    for(auto fb:merge.framebuffers)if(fb)dev->DestroyFramebuffer(dev->handle,fb,nullptr);
    if(merge.layout)dev->DestroyPipelineLayout(dev->handle,merge.layout,nullptr);
    if(merge.setLayout)dev->DestroyDescriptorSetLayout(dev->handle,merge.setLayout,nullptr);
    merge={};
}

// The objects every merge shares, made on first use. False: merges take the effect host's path. Under hostLock.
bool lampMergeReady(Device* dev){
    auto& merge=dev->pointCubes.merge;
    if(merge.pipeline)return true;
    if(merge.unsupported||merge.retry.waiting(GetTickCount64()))return false;
    HostCreate make{dev->handle};
    const VkDescriptorSetLayoutBinding bindings[2]={
        {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
        {RegsBinding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}};
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=2;dl.pBindings=bindings;
    VkPipelineLayoutCreateInfo plc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};plc.setLayoutCount=1;plc.pSetLayouts=&merge.setLayout;
    try{
        merge.pass=hostRenderPass(dev,VK_FORMAT_R32_SFLOAT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,&make.result);
        if(merge.pass&&make(dev->CreateDescriptorSetLayout,dl,merge.setLayout)&&make(dev->CreatePipelineLayout,plc,merge.layout)){
            auto pass=lampMergePass();
            pass.extraLayout=merge.layout;
            merge.pipeline=hostPipeline(dev,pass,merge.pass,VK_FORMAT_R32_SFLOAT,&make.result);
        }
    }catch(const std::bad_alloc&){make.result=VK_ERROR_OUT_OF_HOST_MEMORY;}
    if(merge.pipeline){merge.retry={};return true;}
    const auto previous=merge.retry;
    lampMergeFree(dev);
    merge.unsupported=!hostAllocationFailed(make.result)&&make.result!=VK_PIPELINE_COMPILE_REQUIRED&&make.result!=VK_ERROR_TOO_MANY_OBJECTS;
    if(!previous.delay||merge.unsupported)logf("POINTSHADOW actor merge unavailable r=%d, using the effect host",int(make.result));
    if(!merge.unsupported){merge.retry=previous;merge.retry.fail(GetTickCount64());}
    return false;
}

// The cube recording lock protects these device-owned framebuffers. A face
// needs one only after an actor actually drew into the temporary depth map.
bool lampMergeFramebuffer(Device* dev,unsigned index){
    using nlvk::PointShadowCubes;
    auto& c=dev->pointCubes;
    auto& merge=c.merge;
    if(merge.framebuffers[index])return true;
    if(merge.unsupported||merge.retry.waiting(GetTickCount64()))return false;
    VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fc.renderPass=merge.pass;fc.attachmentCount=1;fc.pAttachments=&c.faceViews[index];
    fc.width=fc.height=PointShadowCubes::Size;fc.layers=1;
    HostCreate make{dev->handle};
    if(!make(dev->CreateFramebuffer,fc,merge.framebuffers[index])){
        // Keep previous faces alive for recorded commands. Delay new
        // allocations for the entire pool on a persistent memory failure.
        if(hostAllocationFailed(make.result)||make.result==VK_ERROR_TOO_MANY_OBJECTS)merge.retry.fail(GetTickCount64());
        else merge.unsupported=true;
        return false;
    }
    merge.retry={};
    return true;
}

// The frame's merge inputs: its actor depth and the cubes' constants. Null when they cannot be made. Under hostLock.
VkDescriptorSet lampMergeSet(Device* dev,HostFrame& frame,VkImageView depth){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* path=std::getenv("NORTHLIGHT_TEST_LAMP_MERGE");path&&!std::strcmp(path,"host"))return VK_NULL_HANDLE;
#endif
    if(!lampMergeReady(dev))return VK_NULL_HANDLE;
    if(frame.lampMergeSet)return frame.lampMergeSet;
    const auto& c=dev->pointCubes;
    const VkDescriptorSet set=hostAllocateSet(dev,c.merge.setLayout,frame.lampMergePool);
    if(!set)return VK_NULL_HANDLE;
    const VkDescriptorImageInfo image{c.sampler,depth,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo buffer{c.constants,0,32};
    VkWriteDescriptorSet writes[2]{};
    for(auto& w:writes){w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=set;w.descriptorCount=1;}
    writes[0].dstBinding=0;writes[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[0].pImageInfo=&image;
    writes[1].dstBinding=RegsBinding;writes[1].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;writes[1].pBufferInfo=&buffer;
    dev->UpdateDescriptorSets(dev->handle,2,writes,0,nullptr);
    return frame.lampMergeSet=set;
}

// drawPointShadows uploaded the constants of every refreshed face earlier in this recording.
void recordLampMerge(Device* dev,VkCommandBuffer cb,VkDescriptorSet set,unsigned index){
    using nlvk::PointShadowCubes;
    const auto& merge=dev->pointCubes.merge;
    const VkRect2D bounds{{0,0},{PointShadowCubes::Size,PointShadowCubes::Size}};
    const VkViewport viewport{0,0,float(PointShadowCubes::Size),float(PointShadowCubes::Size),0,1};
    const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,nullptr,merge.pass,merge.framebuffers[index],bounds,0,nullptr};
    const uint32_t offset=uint32_t(index*PointCubeRecord+PointCubePixel);
    dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,merge.pipeline);
    dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,merge.layout,0,1,&set,1,&offset);
    dev->CmdSetViewport(cb,0,1,&viewport);dev->CmdSetScissor(cb,0,1,&bounds);
    dev->CmdDraw(cb,3,1,0,0);
    dev->CmdEndRenderPass(cb);
}

// Only use a lamp's already scheduled faces. Preserve model priority when
// the face budget is tight, then admit nearby grass with the remaining room.
// A newly admitted lamp has no model commands in this selection.
std::vector<char> addGrassFaces(const std::vector<PointCubeWork>& cubes,const nlvk::FrameState& state,float radius,
                                unsigned slots,size_t casters,std::vector<nlvk::lamp_actors::Lamp>& lamps){
    namespace L=nlvk::lamp_actors;
    std::vector<char> enabled(slots,0);
    unsigned remaining=L::FaceBudget;
    for(const auto& lamp:lamps)remaining-=L::faceCount(lamp.faces);
    const NorthlightGI::Vec3 eye(state.position[0],state.position[1],state.position[2]);
    for(const auto& cube:cubes){
        if(!cube.faces||cube.slot>=slots)continue;
        const auto& p=cube.light.position;
        const float reach=radius+cube.light.attenuationEnd;
        if(radius>0&&L::squaredDistance(eye,{p[0],p[1],p[2]})>reach*reach)continue;
        auto found=std::find_if(lamps.begin(),lamps.end(),[&](const auto& lamp){return lamp.slot==cube.slot;});
        const unsigned prior=found==lamps.end()?0:found->faces;
        const unsigned extra=L::faceCount(cube.faces&~prior);
        if(extra>remaining&&!prior)continue;
        if(found==lamps.end()){
            found=lamps.emplace(lamps.end());
            found->slot=cube.slot;found->masks.resize(casters);
        }
        if(extra<=remaining){found->faces|=cube.faces;remaining-=extra;}
        enabled[cube.slot]=1;
    }
    return enabled;
}

// Draws the actors into the faces `cubes` refreshed this frame. Returns the number of faces merged.
unsigned drawLampActors(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const std::vector<PointCubeWork>& cubes,ActorCpuTimer& cpuTimer) try {
    using nlvk::PointShadowCubes;
    const nlvk::PacingScope actorTime(framePacing,nlvk::FramePacing::LampActorsCpu);
    nlvk::PacingSteps steps(framePacing,nlvk::FramePacing::LampActorVisit);
    auto& c=dev->pointCubes;
    if(!settings.replayShadowCasters()||!dev->actorSun.enabled||!dev->actorSun.pass||!frame.regs||!state.hazeInputs)return 0;
    const ActorCpuTimer::Span actorCost(cpuTimer);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The tiny actor fixture normally costs less than its 1 ms budget.
    // Exercise the real timer and controller independently of unrelated passes.
    if(std::getenv("NORTHLIGHT_TEST_SLOW_LAMP_ACTORS")){
        Sleep(3);
        std::lock_guard<std::mutex> guard(hostLock);
        if(dev->actorSun.selection.selector.level()==3)logf("POINTSHADOW fixture actor budget level=3");
    }
#endif
    std::vector<ActorCommand> commands;
    std::vector<nlvk::lamp_actors::Batch> subDraws;
    std::deque<ReplayOp> direct;
    uint32_t culledItems=0;
    auto* journal=replayListOf(cb);
    static const bool unpacked=std::getenv("NORTHLIGHT_LAMP_UNPACKED")!=nullptr;
    // A HostFrame keyed by this command buffer cannot be reused until
    // recording begins again. The journal cursor protects earlier faces
    // and earlier world passes in this same recording.
    const bool pack=!unpacked&&frame.world.key.owner==cb&&journal&&journal->oneTime&&
        !journal->simultaneousUse&&dev->actorSun.indirectLimit>1;
    std::vector<uint32_t> records;
    auto casters=lampActorCasters(dev,world,state,settings,commands,subDraws,direct,culledItems,steps,cubes,pack?&records:nullptr);
    nlvk::lamp_actors::dropUnreachable(casters,cubes);
    size_t placementTests=0;
    std::vector<nlvk::lamp_actors::Lamp> lamps;
    if(!casters.draws.empty())for(const auto& cube:cubes){
        auto lamp=nlvk::lamp_actors::reach(cube.light,casters,cube.casters->placedModels,PointShadowCubes::Size);
        lamp.slot=cube.slot;lamp.faces&=cube.faces;placementTests+=lamp.placementTests;
        if(lamp.faces)lamps.push_back(std::move(lamp));
    }
    framePacing.count(nlvk::FramePacing::ActorPlacementTests,unsigned(placementTests));
    const auto countFaces=[&]{
        unsigned total=0;
        if(NorthlightDiagnostics::enabled())for(const auto& lamp:lamps)total+=nlvk::lamp_actors::faceCount(lamp.faces);
        return total;
    };
    const unsigned reached=countFaces();
    nlvk::lamp_actors::admit(lamps,c.actorsDrawn);
    framePacing.count(nlvk::FramePacing::ActorFacesReached,reached);
    framePacing.count(nlvk::FramePacing::ActorFacesOverLimit,reached-std::min(reached,countFaces()));
    const auto grass=selectGrassCasters(dev,world,state,settings.grassShadows);
    const auto useGrass=grass.empty()?std::vector<char>{}:addGrassFaces(cubes,state,float(settings.shadow.actorRadius),c.slots,casters.draws.size(),lamps);
    nlvk::lamp_actors::forgetDrawn(c.actorsDrawn,c.slots,cubes);
    if(lamps.empty())return 0;
    steps.next(nlvk::FramePacing::LampActorDraw);

    const HostTarget* depth=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    VkDescriptorSet mergeSet=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        depth=hostTarget(dev,frame,"lamp actor depth",PointShadowCubes::Size,PointShadowCubes::Size,VK_FORMAT_D32_SFLOAT);
        if(!depth)return 0;
        framebuffer=hostFramebuffer(dev,frame,dev->actorSun.pass,{depth->view},PointShadowCubes::Size,PointShadowCubes::Size);
        if(!framebuffer||!actorReplaySet(dev,frame))return 0;
        mergeSet=lampMergeSet(dev,frame,depth->view);
        if(!records.empty()&&!frame.lampUploadTried){
            frame.lampUploadTried=true;
            hostCreateRegs(dev,frame.lampDraws,frame.lampDrawMemory,nullptr,nlvk::lamp_actors::UploadBytes,&frame.lampMapped);
        }
    }
    HostStage timing(dev,cb,"point shadow actors",nlvk::Family::Lights);
    ShadowStatistics stats(timing,1);
    constexpr float size=float(PointShadowCubes::Size);
    const VkViewport viewport{0,size,size,-size,0,1};   // y up, like the static face passes
    unsigned faces=0,dedicated=0;
    LampFaceScratch scratch;
    for(const auto& lamp:lamps){
        const auto& cube=*std::find_if(cubes.begin(),cubes.end(),[&](const auto& item){return item.slot==lamp.slot;});
        const auto& light=cube.light;
        const float relative[3]={light.position[0]-state.position[0],light.position[1]-state.position[1],light.position[2]-state.position[2]};
        for(unsigned face=0;face<PointShadowCubes::Faces;++face){
            if(!(lamp.faces&(1u<<face)))continue;
            float matrix[4][4];
            if(!nlvk::lamp_actors::faceFromClip(state,relative,light.attenuationEnd,face,PointShadowCubes::Size,matrix))continue;
            const bool grouped=frame.lampDraws&&!records.empty();
            if(grouped)scratch.base=journal->lampBytes;
            const auto& selection=lampFaceSelection(scratch,commands,subDraws,casters,lamp,face,records,
                grouped?dev->actorSun.indirectLimit:1u);
            // Queue submission makes these coherent writes visible. Copy
            // once per face and never touch submitted bytes again.
            if(!scratch.upload.empty()){
                const auto bytes=uint32_t(scratch.upload.size()*4);
                std::memcpy(static_cast<char*>(frame.lampMapped)+scratch.base,scratch.upload.data(),bytes);
                journal->lampBytes+=bytes;
            }
            const auto draws=replayActorProjection(dev,cb,frame,world,state,dev->actorSun.variants,dev->actorSun.pass,framebuffer,
                                                   PointShadowCubes::Size,PointShadowCubes::Size,matrix,false,nullptr,nlvk::Family::Lights,
                                                   &viewport,&selection,SplitPass::Detail,
                                                   lamp.slot<useGrass.size()&&useGrass[lamp.slot]?&grass:nullptr);
            if(!draws.direct&&!draws.indirect)continue;
            if(stats.record){stats.record->draws+=draws.calls;stats.record->groups+=draws.groups;stats.record->saved+=draws.saved;}
            const unsigned index=lamp.slot*PointShadowCubes::Faces+face;
            c.keptFaces.forget(lamp.slot,1u<<face);
            if(mergeSet&&lampMergeFramebuffer(dev,index)){
                recordLampMerge(dev,cb,mergeSet,index);
                ++dedicated;
            }
            else{
                HostTarget target;
                target.view=c.faceViews[index];
                target.w=target.h=PointShadowCubes::Size;target.format=VK_FORMAT_R32_SFLOAT;
                float rows[2][4]{};
                std::copy_n(cube.sphere,4,rows[1]);
                auto pass=lampMergePass();
                pass.target=&target;pass.rows=rows;pass.rowCount=2;
                pass.textures[0]={depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
                HostDrawState prepared;
                {
                    std::lock_guard<std::mutex> guard(hostLock);
                    if(!hostPrepareDraw(dev,frame,pass,prepared))continue;
                }
                hostRecordDraw(dev,cb,frame,pass,prepared);
            }
            if(!selection.commands.empty())c.actorsDrawn[lamp.slot]=true;
            framePacing.count(nlvk::FramePacing::ActorFacesMerged);
            ++faces;
        }
    }
    if(stats.record)stats.record->faces=faces;
    if(faces&&!c.actorsLogged.exchange(true))
        logf("POINTSHADOW actors active map=%s lamps=%zu faces=%u draws=%zu culled=%zu of %u items merge=%s",state.map,lamps.size(),faces,casters.draws.size(),direct.size(),culledItems,
             dedicated==faces?"dedicated":dedicated?"mixed":"host");
    return faces;
}catch(const std::bad_alloc&){
    return 0;
}
