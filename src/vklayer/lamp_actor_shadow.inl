// Actor casters of the lamp cubes. Each face an actor reaches is rastered like the actor sun maps, into a shared depth image,
// then merged into the face with MIN. Included after actor_shadow_draw.inl.
#include "lamp_actor_merge_frag.h"

// `commands` is the whole journal, with every GPU-culled op replaced by its direct draws, which `direct` keeps.
// Only draws with readable roots become casters. Takes objectLock.
nlvk::lamp_actors::Casters lampActorCasters(Device* dev,const OpenPass& world,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                            std::vector<ActorCommand>& commands,std::vector<uint32_t>& subDraws,std::deque<ReplayOp>& direct,uint32_t& culledItems,
                                            nlvk::PacingSteps& steps){
    namespace A=nlvk::actor_selection;
    nlvk::lamp_actors::Casters out;
    float radius=0;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        A::Config config;config.radius=settings.shadow.actorRadius;config.cpuMs=settings.shadow.actorCpuMs;
        radius=float(actorSelections[dev].selector.radius(config));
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
            subDraws.push_back(0);
            const auto set=actorRows(dev,op);
            if(set.records&&set.rows)want(commands.size()-1,0,set,op.actor.instance,op.instances);
        };
        std::vector<A::IndirectCommand> indirect;
        size_t nextCulled=0;
        for(const auto& [command,rigid]:visited){
            if(!command.op||command.op->kind!=ReplayOp::Actor){commands.push_back(command);subDraws.push_back(0);continue;}
            const auto& op=*command.op;
            if(op.instances){
                const uint64_t triangles=uint64_t(op.primitives)*op.instances;
                if(triangles&&!NorthlightReplayShadowPolicy::small(true,uint32_t(std::min<uint64_t>(triangles,UINT32_MAX)),settings.shadow.minSkinnedTriangles,rigid))addDirect(command);
                continue;
            }
            if(nextCulled<culled.size()&&culled[nextCulled].call==&op.indirect){
                for(const auto& draw:culled[nextCulled++].draws){
                    if(draw.instances>64)continue;
                    auto& single=direct.emplace_back();
                    single.kind=ReplayOp::Actor;single.pipeline=op.pipeline;single.actor={op.actor.set,draw.firstInstance};
                    single.instances=draw.instances;single.primitives=draw.indices/3;
                    single.run=[draw](Device* d,VkCommandBuffer c){
                        d->CmdDrawIndexed(c,draw.indices,draw.instances,draw.firstIndex,draw.vertexOffset,draw.firstInstance);
                    };
                    ActorCommand one=command;one.op=&single;
                    addDirect(one);
                }
                continue;
            }
            const auto set=actorRows(dev,op);
            if(!op.indirect.args||!set.records||!set.rows||!indirectCommands(dev,op.indirect,indirect))continue;
            commands.push_back(command);
            subDraws.push_back(uint32_t(indirect.size()));
            for(uint32_t i=0;i<indirect.size();++i)
                if(const auto& sub=indirect[i];sub.instances>=1&&sub.instances<=64)want(commands.size()-1,i,set,sub.firstInstance,sub.instances);
        }
        reads=A::readPalettes(bones,state.inverseView,[&](size_t instance,uint32_t bone){
            return actorBinding(dev,*palettes[instance],VkDeviceSize(bone)*16,48);
        });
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
                                   {state.inverseView[8],state.inverseView[9],state.inverseView[10]},radius);
    return out;
}

// The commands one face replays. Secondaries without a caster for it are left out, and so is the state after the last one.
ActorSelection lampFaceSelection(const std::vector<ActorCommand>& commands,const std::vector<uint32_t>& subDraws,
                                 const nlvk::lamp_actors::Casters& casters,const nlvk::lamp_actors::Lamp& lamp,unsigned face){
    ActorSelection out;
    size_t next=0,kept=0;
    for(size_t i=0;i<commands.size();++i){
        if(!commands[i].op)out.commands.resize(kept);
        if(!commands[i].op||commands[i].op->kind!=ReplayOp::Actor){out.commands.push_back(commands[i]);continue;}
        bool any=false;
        std::vector<char> flags(subDraws[i],0);
        for(;next<casters.draws.size()&&casters.draws[next].command==i;++next){
            if(!((lamp.masks[next]>>face)&1u))continue;
            any=true;
            if(!flags.empty())flags[casters.draws[next].sub]=1;
        }
        if(!any)continue;
        out.commands.push_back(commands[i]);
        out.commands.back().region=ActorRegion::Detail;
        if(!flags.empty()){out.split.push_back(std::move(flags));out.commands.back().split=uint32_t(out.split.size());}
        kept=out.commands.size();
    }
    out.commands.resize(kept);
    return out;
}

// Draws the actors into the faces `cubes` refreshed this frame. Returns the number of faces merged.
unsigned drawLampActors(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const std::vector<PointCubeWork>& cubes) try {
    using nlvk::PointShadowCubes;
    const nlvk::PacingScope actorTime(framePacing,nlvk::FramePacing::LampActorsCpu);
    nlvk::PacingSteps steps(framePacing,nlvk::FramePacing::LampActorVisit);
    auto& c=dev->pointCubes;
    if(!settings.actorShadows||!dev->actorSun.enabled||!dev->actorSun.pass||!frame.regs||!state.hazeInputs)return 0;
    std::vector<ActorCommand> commands;
    std::vector<uint32_t> subDraws;
    std::deque<ReplayOp> direct;
    uint32_t culledItems=0;
    auto casters=lampActorCasters(dev,world,state,settings,commands,subDraws,direct,culledItems,steps);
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
    nlvk::lamp_actors::forgetDrawn(c.actorsDrawn,c.slots,cubes);
    if(lamps.empty())return 0;
    steps.next(nlvk::FramePacing::LampActorDraw);

    const HostTarget* depth=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        for(const auto& item:frame.targets)if(!std::strcmp(item.first,"lamp actor depth"))depth=&item.second;
        if(!depth){
            frame.targets.emplace_back("lamp actor depth",HostTarget{});
            auto& target=frame.targets.back().second;
            if(!hostImage(dev,PointShadowCubes::Size,PointShadowCubes::Size,VK_FORMAT_D32_SFLOAT,target,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,1,VK_IMAGE_ASPECT_DEPTH_BIT)){
                hostFreeImage(dev,target);return 0;
            }
            depth=&target;
        }
        if(!depth->view)return 0;
        framebuffer=hostFramebuffer(dev,frame,dev->actorSun.pass,{depth->view},PointShadowCubes::Size,PointShadowCubes::Size);
        if(!framebuffer||!actorReplaySet(dev,frame))return 0;
    }
    HostStage timing(dev,cb,"point shadow actors",nlvk::Family::Lights);
    constexpr float size=float(PointShadowCubes::Size);
    const VkViewport viewport{0,size,size,-size,0,1};   // y up, like the static face passes
    unsigned faces=0;
    for(const auto& lamp:lamps){
        const auto& cube=*std::find_if(cubes.begin(),cubes.end(),[&](const auto& item){return item.slot==lamp.slot;});
        const auto& light=cube.light;
        const float relative[3]={light.position[0]-state.position[0],light.position[1]-state.position[1],light.position[2]-state.position[2]};
        for(unsigned face=0;face<PointShadowCubes::Faces;++face){
            if(!(lamp.faces&(1u<<face)))continue;
            float matrix[4][4];
            if(!nlvk::lamp_actors::faceFromClip(state,relative,light.attenuationEnd,face,PointShadowCubes::Size,matrix))continue;
            const auto selection=lampFaceSelection(commands,subDraws,casters,lamp,face);
            const auto draws=replayActorProjection(dev,cb,frame,world,state,dev->actorSun.variants,dev->actorSun.pass,framebuffer,
                                                   PointShadowCubes::Size,PointShadowCubes::Size,matrix,false,nullptr,nlvk::Family::Lights,
                                                   &viewport,&selection,SplitPass::Detail);
            if(!draws.direct&&!draws.indirect)continue;
            HostTarget target;
            target.view=c.faceViews[lamp.slot*PointShadowCubes::Faces+face];
            target.w=target.h=PointShadowCubes::Size;target.format=VK_FORMAT_R32_SFLOAT;
            HostPass pass;
            pass.name="lamp actor merge";pass.code=lamp_actor_merge_frag_spv;pass.bytes=sizeof lamp_actor_merge_frag_spv;
            pass.target=&target;pass.loadTarget=true;pass.rows=&cube.sphere;pass.rowCount=1;
            pass.textures[0]={depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,
                        VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MIN,VK_COLOR_COMPONENT_R_BIT};
            HostDrawState prepared;
            {
                std::lock_guard<std::mutex> guard(hostLock);
                if(!hostPrepareDraw(dev,frame,pass,prepared))continue;
            }
            hostRecordDraw(dev,cb,frame,pass,prepared);
            c.actorsDrawn[lamp.slot]=true;
            framePacing.count(nlvk::FramePacing::ActorFacesMerged);
            ++faces;
        }
    }
    if(faces&&!c.actorsLogged.exchange(true))
        logf("POINTSHADOW actors active map=%s lamps=%zu faces=%u draws=%zu culled=%zu of %u items",state.map,lamps.size(),faces,casters.draws.size(),direct.size(),culledItems);
    return faces;
}catch(const std::bad_alloc&){
    return 0;
}
