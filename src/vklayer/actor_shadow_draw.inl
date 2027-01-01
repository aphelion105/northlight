struct ActorRows {const SetBinding *records=nullptr,*rows=nullptr;};
ActorRows actorRows(Device* dev,const ReplayOp& op){
    auto set=dev->sets.find(op.actor.set);
    if(set==dev->sets.end())return {};
    ActorRows out;
    for(const auto& item:set->second)if(item.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER){
        if(item.binding==0)out.records=&item;
        if(item.binding==1)out.rows=&item;
    }
    return out;
}

bool actorProjectionMatches(Device* dev,const ReplayOp& op,const nlvk::Projection& world){
    const bool grass=op.kind==ReplayOp::Grass;
    if(!op.instances||op.instances>64||(!grass&&!skinnedActor(dev,op)))return false;
    std::lock_guard<std::mutex> guard(objectLock);
    const auto [records,rows]=actorRows(dev,op);
    if(!records||!rows)return false;
    const auto bytes=[&](const SetBinding& binding,VkDeviceSize offset,size_t size){
        if(offset>binding.range||size>binding.range-offset||offset>UINT64_MAX-binding.offset)
            return static_cast<const unsigned char*>(nullptr);
        return bufferBytes(dev,binding.buffer,binding.offset+offset,size);
    };
    for(uint32_t i=0;i<op.instances;++i){
        const auto* record=bytes(*records,(VkDeviceSize(op.actor.instance)+i)*160+152,4);
        if(!record)return false;
        uint32_t block;std::memcpy(&block,record,sizeof block);
        const auto* matrix=block?bytes(*rows,(VkDeviceSize(block)+nlvk::actor_shadow_spirv::projectionRow(grass))*16,64):nullptr;
        if(!matrix)return false;
        float values[16];std::memcpy(values,matrix,sizeof values);
        nlvk::Projection p;
        if(!projectionAt(values,p)||p.px!=world.px||p.py!=world.py||p.nearZ!=world.nearZ||p.farZ!=world.farZ)return false;
    }
    return true;
}

// The descriptor is owned by the command recording, like the other effect inputs.
bool actorReplaySet(Device* dev,HostFrame& frame){
    if(!frame.actorSunSet){
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=dev->actorSun.pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&dev->actorSun.constants;
        if(dev->AllocateDescriptorSets(dev->handle,&alloc,&frame.actorSunSet)!=VK_SUCCESS)return false;
        const VkDescriptorBufferInfo buffer{frame.regs,0,128};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=frame.actorSunSet;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo=&buffer;
        dev->UpdateDescriptorSets(dev->handle,1,&write,0,nullptr);
    }
    return true;
}

// The executable journal and its descriptor bindings belong to this world
// pass. Keep only the resolved handles and operation addresses until the last
// projection. No mapped pointer, pose or handle survives command recording.
// Build once for the current world pass. Indexing the decision by command
// avoids hashing ReplayOp addresses again in each of the three projections.
enum class ActorRegion : unsigned char { Near,Detail,Dropped };
struct ActorCommand {
    const ReplayOp* op=nullptr; // null starts a new secondary, invalidating the current pipeline
    VkPipeline pipeline{};
    VkPipelineLayout layout{};
    uint32_t split=0; // 1-based index for a mixed indirect op, otherwise zero
    ActorRegion region=ActorRegion::Near;
    bool multiDraw=false,grouped=false; // grouped uses split to index lampGroups
    VkPipeline unculled{};
};
using GrassCommands=std::vector<ActorCommand>;
struct ActorFunnel {
    uint32_t lists=0,skipped=0,actors=0,notCast=0,noGeometry=0,badProjection=0,indirect=0;
};
template<class Emit> void visitActorCommands(Device* dev,const OpenPass& world,const nlvk::FrameState& state,
        const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,Emit emit,ActorFunnel& counts,bool grass=false){
    for(const auto secondary:world.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> guard(replayLock);
            const auto journal=dev->replayLists.find(secondary);
            if(journal!=dev->replayLists.end())list=journal->second.get();
        }
        ++counts.lists;
        if(!list||list->broken||!list->active||!(grass?list->grassDraws:list->actorDraws)||!list->inheritedPass){++counts.skipped;continue;}
        if(grass){
            std::lock_guard<std::mutex> guard(objectLock);
            if(!compatibleScenePassLocked(dev,world.rp,list->inheritedPass))continue;
        }
        VkPipeline current=VK_NULL_HANDLE;
        nlvk::actor_shadow::Variant variant{};
        emit(ActorCommand{},current,false);
        for(const auto& op:list->ops){
            if(op.kind==ReplayOp::State){emit(ActorCommand{&op},current,false);continue;}
            if(op.kind!=(grass?ReplayOp::Grass:ReplayOp::Actor))continue;
            if(current!=op.pipeline){
                std::lock_guard<std::mutex> guard(objectLock);
                current=op.pipeline;
                const auto found=variants.find(current);
                variant=found==variants.end()?nlvk::actor_shadow::Variant{}:found->second;
            }
            ++counts.actors;
            if(!variant.pipeline){++counts.notCast;continue;}
            if(op.indirect.args)++counts.indirect;
            if(!op.instances||!op.primitives)++counts.noGeometry;
            const bool uniform=grass&&!op.actor.instance&&op.instances==1;
            const bool guarded=!op.instances;
            if(!guarded){
                if(!uniform&&!actorProjectionMatches(dev,op,state.projection)){++counts.badProjection;continue;}
            }else{
                if(!variant.indirect)continue;
                std::lock_guard<std::mutex> guard(objectLock);
                if(!compatibleScenePassLocked(dev,world.rp,list->inheritedPass))continue;
                const auto [records,rows]=actorRows(dev,op);
                if(!records||!rows)continue;
            }
            ActorCommand command{&op,op.instances?variant.pipeline:variant.indirect,variant.layout};
            command.unculled=op.instances?variant.unculled:variant.unculledIndirect;
            command.multiDraw=variant.multiDraw;
            emit(command,current,variant.rigid);
        }
    }
}

#include "actor_shadow_selection.inl"

// The same pass-local handles and state commands are used for each projection.
// Grass never enters the skinned actor selector, AO mask or coverage decision.
GrassCommands selectGrassCasters(Device* dev,const OpenPass& world,const nlvk::FrameState& state,bool enabled)try{
    GrassCommands commands;
    if(!enabled)return commands;
    using Budget=NorthlightDetailShadow::Budget;
    Budget budget;
    ActorFunnel counts;
    size_t kept=0;
    visitActorCommands(dev,world,state,dev->actorSun.variants,[&](const ActorCommand& command,VkPipeline,bool){
        if(!command.op)commands.resize(kept);
        if(budget.draws>=Budget::MaxDraws||budget.vertices>=Budget::MaxVertices)return;
        if(!command.op||command.op->kind==ReplayOp::State){commands.push_back(command);return;}
        const auto& op=*command.op;
        // The journal stores triangle counts, not the vertex range of an indexed draw.
        // Count its indices as an upper bound. An opaque indirect batch has a
        // draw-count bound but no host-visible vertex counts.
        if(op.instances){
            const auto upper=uint64_t(op.primitives)*3*op.instances;
            if(upper>Budget::MaxVertices-budget.vertices||!upper)return;
            ++budget.draws;budget.vertices+=unsigned(upper);
        }else{
            if(!op.indirect.args||!op.indirect.max||op.indirect.max>Budget::MaxDraws-budget.draws)return;
            budget.draws+=op.indirect.max;
        }
        commands.push_back(command);
        kept=commands.size();
    },counts,true);
    commands.resize(kept);
    return commands;
}catch(const std::bad_alloc&){return {};}

struct ActorProjectionDraws {unsigned direct=0,indirect=0,calls=0,groups=0,saved=0;};
// Which sub-draws of a split indirect op a pass replays: Whole ignores the split, Near the sub-draws the detail map does not take.
enum class SplitPass {Whole,Near,Detail};
ActorProjectionDraws replayActorProjection(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,
                               const nlvk::FrameState& state,
                               const std::unordered_map<VkPipeline,nlvk::actor_shadow::Variant>& variants,
                               VkRenderPass pass,VkFramebuffer framebuffer,uint32_t width,uint32_t height,
                               const float (&matrix)[4][4],bool colour,const char* name,nlvk::Family family,const VkViewport* projectedViewport=nullptr,
                               const ActorSelection* selection=nullptr,SplitPass splitPass=SplitPass::Whole,
                               const GrassCommands* grass=nullptr){
    float constants[8][4];
    std::memcpy(constants,matrix,sizeof matrix);
    std::memcpy(constants+4,state.projectionRows,sizeof state.projectionRows);
    HostPass rows{};
    rows.rows=constants;rows.rowCount=8;
    hostRecordRows(dev,cb,frame,rows,selection?&selection->lampDraws:nullptr);

    HostStage stage(dev,cb,name,family);
    VkClearValue clears[2]{};clears[0].depthStencil={1.f,0};
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=pass;begin.framebuffer=framebuffer;begin.renderArea={{0,0},{width,height}};
    begin.clearValueCount=colour?2:1;begin.pClearValues=clears;
    dev->CmdBeginRenderPass(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport=projectedViewport?*projectedViewport:VkViewport{0,0,float(width),float(height),0,1};
    const VkRect2D scissor{{0,0},{width,height}};
    ActorProjectionDraws draws;
    VkPipeline bound=VK_NULL_HANDLE;
    VkPipelineLayout layout=VK_NULL_HANDLE;
    const auto submit=[&](const ActorCommand& command,VkPipeline,bool){
        if(!command.op){bound=VK_NULL_HANDLE;return;}
        const auto& op=*command.op;
        if(op.kind==ReplayOp::State){bound=VK_NULL_HANDLE;op.run(dev,cb);return;}
        if(command.region==ActorRegion::Dropped)return;
        const std::vector<char>* flags=nullptr;
        if(splitPass!=SplitPass::Whole&&op.kind!=ReplayOp::Grass){
            if(command.split){if(!command.grouped)flags=&selection->split[command.split-1];}
            else if((command.region==ActorRegion::Detail)!=(splitPass==SplitPass::Detail))return;
        }
        const char want=splitPass==SplitPass::Detail;
        if(flags&&std::find(flags->begin(),flags->end(),want)==flags->end())return;
        if(op.instances)++draws.direct;else ++draws.indirect;
        const VkPipeline pipeline=!colour&&command.unculled?command.unculled:command.pipeline;
        if(bound!=pipeline||layout!=command.layout){
            bound=pipeline;layout=command.layout;
            dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,bound);
            dev->CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,4,1,&frame.actorSunSet,0,nullptr);
            dev->CmdSetViewport(cb,0,1,&viewport);
            dev->CmdSetScissor(cb,0,1,&scissor);
            if(!colour)dev->CmdSetDepthBias(cb,0.f,0.f,NorthlightActorShadowMap::slopeBias(splitPass==SplitPass::Detail));
        }
        if(command.grouped){
            const auto& group=selection->lampGroups[command.split-1];
            ++draws.calls;++draws.groups;draws.saved+=group.saved;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(std::getenv("NORTHLIGHT_TEST_ACTOR_INDIRECT"))
                logf("ACTORSHADOW group indexed=%u records=%u saved=%u",unsigned(op.indirect.indexed),group.count,group.saved);
#endif
            if(op.indirect.indexed)dev->CmdDrawIndexedIndirect(cb,frame.lampDraws,group.offset,group.count,20);
            else dev->CmdDrawIndirect(cb,frame.lampDraws,group.offset,group.count,16);
            return;
        }
        if(!flags){++draws.calls;op.run(dev,cb);return;}
        // Preserve the original offsets and firstInstance of every sub-draw.
        const auto& in=op.indirect;
        const uint32_t stride=in.stride?in.stride:(in.indexed?20u:16u);
        const uint32_t limit=command.multiDraw?dev->actorSun.indirectLimit:1u;
        for(size_t i=0;i<flags->size();){
            if((*flags)[i]!=want){++i;continue;}
            const size_t first=i++;
            while(i<flags->size()&&i-first<limit&&(*flags)[i]==want)++i;
            ++draws.calls;
            const auto count=uint32_t(i-first);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(std::getenv("NORTHLIGHT_TEST_ACTOR_INDIRECT"))
                logf("ACTORSHADOW range indexed=%u first=%zu records=%u",unsigned(in.indexed),first,count);
#endif
            const VkDeviceSize offset=in.argsOffset+VkDeviceSize(first)*stride;
            if(in.indexed)dev->CmdDrawIndexedIndirect(cb,in.args,offset,count,stride);
            else dev->CmdDrawIndirect(cb,in.args,offset,count,stride);
        }
    };
    if(selection&&selection->complete){
        for(const auto& command:selection->commands)submit(command,VK_NULL_HANDLE,false);
    }else{
        // A single reflection and allocation failures use the streaming path.
        ActorFunnel unused;
        visitActorCommands(dev,world,state,variants,submit,unused);
    }
    if(grass&&!colour)for(const auto& command:*grass)submit(command,VK_NULL_HANDLE,false);
    dev->CmdEndRenderPass(cb);
    return draws;
}

// Column-major transform from the stock clip coordinates to a light's clip (conventional, non-reversed depth).
// rows[r] are the light's x, y, depth rows as clip_r = rows[r][0..2] . (world - anchor) + rows[r][3].
void actorMapMatrix(const nlvk::FrameState& state,const float (&rows)[3][4],const float* anchor,bool reversedDepth,float (&matrix)[4][4]){
    std::memset(matrix,0,sizeof matrix);
    for(unsigned row=0;row<3;++row){
        const float sign=row==2&&reversedDepth?-1.f:1.f;
        for(unsigned axis=0;axis<3;++axis){
            float value=0;
            for(unsigned k=0;k<3;++k)value+=rows[row][k]*state.inverseView[axis*4+k];
            const float scale=axis==0?1.f/state.projection.px:axis==1?-1.f/state.projection.py:1.f;
            matrix[axis][row]=value*sign*scale;
        }
        float offset=rows[row][3];
        for(unsigned k=0;k<3;++k)offset+=rows[row][k]*(state.position[k]-(anchor?anchor[k]:0.f));
        matrix[3][row]=row==2&&reversedDepth?1.f-offset:offset;
    }
    matrix[3][3]=1.f;
}

// Rasters the selected actors into a mapSize x mapSize depth map (cleared to 1, nearest kept). null when nothing was drawn.
const HostTarget* drawActorMap(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                               const char* targetName,uint32_t mapSize,const float (&matrix)[4][4],
                               const ActorSelection& selection,SplitPass splitPass,
                               ActorProjectionDraws& draws,bool* recorded=nullptr,const GrassCommands* grass=nullptr){
    if(!dev->actorSun.enabled||!frame.regs||!state.hazeInputs)return nullptr;
    const auto pass=dev->actorSun.pass;
    if(!pass)return nullptr;
    const HostTarget* map=nullptr;
    VkFramebuffer framebuffer=VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        for(const auto& item:frame.targets)
            if(item.second.w==mapSize&&item.second.h==mapSize&&!std::strcmp(item.first,targetName))map=&item.second;
        if(!map){
            try{frame.targets.emplace_back(targetName,HostTarget{});}
            catch(const std::bad_alloc&){return nullptr;}
            auto& target=frame.targets.back().second;
            bool ready=hostImage(dev,mapSize,mapSize,VK_FORMAT_D32_SFLOAT,target,
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,1,VK_IMAGE_ASPECT_DEPTH_BIT);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            if(const char* refused=std::getenv("NORTHLIGHT_TEST_REFUSE_TARGET");ready&&refused&&!std::strcmp(refused,targetName)){
                logf("EFFECTHOST target %s refused by the test",targetName);ready=false;
            }
#endif
            if(!ready){
                hostFreeImage(dev,target);
                frame.targets.pop_back();
                return nullptr;
            }
            map=&target;
        }
        if(!map->view)return nullptr;
        framebuffer=hostFramebuffer(dev,frame,pass,{map->view},mapSize,mapSize);
        if(!framebuffer)return nullptr;
        if(!actorReplaySet(dev,frame))return nullptr;
    }
    draws=replayActorProjection(dev,cb,frame,world,state,dev->actorSun.variants,pass,framebuffer,
                                mapSize,mapSize,matrix,false,targetName,nlvk::Family::Shadows,nullptr,&selection,splitPass,grass);
    if(recorded)*recorded=true;
    if(!draws.direct&&!draws.indirect)return nullptr;
    if(!dev->actorSun.drawn.exchange(true))logf("STATICSUN actors active map=%s direct draws=%u",state.map,draws.direct);
    if(draws.indirect&&!dev->actorSun.indirectDrawn.exchange(true))logf("STATICSUN actor indirect replay batches=%u",draws.indirect);
    return map;
}

void drawSunActors(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,unsigned source,SunSourceCascades& cascades,const nlvk::SunCascadeState& sunState,
                   const nlvk::SunMatrixRows& nearRows,const nlvk::SunMatrixRows* farRows,NorthlightGI::Vec3 direction,StaticSunSource& output,ActorCpuTimer& cpuTimer,
                   StaticSunStats& stats){
    const ActorCpuTimer::Span actorCost(cpuTimer);
    const auto firstRows=[](const nlvk::SunMatrixRows& rows)->const float (&)[3][4]{return reinterpret_cast<const float (&)[3][4]>(rows);};
    // The detail map (ActorShadowDetail=1): D3D9's 1024 map around the raw pivot, leashed, placed with the kept source direction.
    float mapMatrix[16]{};
    bool detail=false;
    if(settings.shadow.actorDetail&&sunState.rawPivotValid){
        const NorthlightGI::Vec3 pivot(sunState.rawPivot[0],sunState.rawPivot[1],sunState.rawPivot[2]);
        const NorthlightGI::Vec3 centre=NorthlightActorShadowMap::leash(NorthlightGI::Vec3(cascades.actorCenter[0],cascades.actorCenter[1],cascades.actorCenter[2]),
                                                                    cascades.actorCenterValid,pivot,direction);
        cascades.actorCenter[0]=centre.x;cascades.actorCenter[1]=centre.y;cascades.actorCenter[2]=centre.z;cascades.actorCenterValid=true;
        NorthlightActorShadowMap::matrix(centre,pivot,direction,mapMatrix);
        detail=NorthlightActorShadowMap::finiteMatrix(mapMatrix);
    }
    const auto grass=selectGrassCasters(dev,world,state,settings.grassShadows);
    const auto selection=selectActorCasters(dev,world,state,dev->actorSun.variants,sunState.rawPivotValid?sunState.rawPivot:nullptr,settings,
                                            source?nlvk::actor_selection::Source::Moon:nlvk::actor_selection::Source::Sun,detail?mapMatrix:nullptr);
    float matrix[4][4];
    ActorProjectionDraws draws;
    // Skip detail casters in the near cascade only after their replacement has been recorded.
    output.detailMap=nullptr;
    if(selection.hasDetail){
        float rows[3][4];
        for(unsigned r=0;r<3;++r){for(unsigned k=0;k<3;++k)rows[r][k]=mapMatrix[4*k+r];rows[r][3]=mapMatrix[12+r];}
        actorMapMatrix(state,rows,nullptr,false,matrix);
        output.detailMap=drawActorMap(dev,cb,frame,world,state,source?"actor moon detail map":"actor detail map",NorthlightActorShadowMap::Size,matrix,selection,SplitPass::Detail,draws);
        if(output.detailMap){
            stats.actorDirect+=draws.direct;stats.actorIndirect+=draws.indirect;++stats.actorMaps;
            record(cb,fmt("NORTHLIGHT_ACTOR_DETAIL_PASS direct=%u indirect=%u",draws.direct,draws.indirect));
        }
    }
    actorMapMatrix(state,firstRows(nearRows),nearRows[3],true,matrix);
    const auto nearPass=output.detailMap?SplitPass::Near:SplitPass::Whole;
    bool nearRecorded=false;
    output.nearActors=drawActorMap(dev,cb,frame,world,state,source?"actor moon map":"actor sun map",output.mapSize,matrix,selection,nearPass,draws,&nearRecorded,&grass);
    // An empty near pass is valid when every actor is in the detail map.
    // Recording an indirect op alone cannot prove that the GPU has casters.
    // Use only existing selection reads and keep replaying uncertain batches.
    output.actorCoverage=nearRecorded&&selection.knownCaster&&(output.nearActors||output.detailMap);
    if(output.nearActors){
        stats.actorDirect+=draws.direct;stats.actorIndirect+=draws.indirect;++stats.actorMaps;
        record(cb,fmt("NORTHLIGHT_ACTOR_SUN_PASS direct=%u indirect=%u",draws.direct,draws.indirect));
    }
    // The far cascade replays every selected caster with its own matrix, so actors beyond the near map still cast.
    if(farRows&&output.farMap){
        actorMapMatrix(state,firstRows(*farRows),(*farRows)[3],true,matrix);
        output.farActors=drawActorMap(dev,cb,frame,world,state,source?"actor moon far map":"actor far map",output.mapSize,matrix,selection,SplitPass::Whole,draws,nullptr,&grass);
        if(output.farActors){
            stats.actorDirect+=draws.direct;stats.actorIndirect+=draws.indirect;++stats.actorMaps;
            record(cb,fmt("NORTHLIGHT_ACTOR_FAR_PASS direct=%u indirect=%u",draws.direct,draws.indirect));
        }
    }
    if(!output.detailMap)return;
    // The compiled actor filter reads the map as D3D9's pixel grid does: rows flipped (v = .5 - y/2) and a half texel added.
    // The layer rasters ideally, so the matrix handed to it carries the flip and cancels the half texel.
    constexpr float texel=1.f/NorthlightActorShadowMap::Size;
    std::memcpy(output.actorMatrix,mapMatrix,sizeof mapMatrix);
    for(unsigned k=0;k<4;++k)output.actorMatrix[4*k+1]=-output.actorMatrix[4*k+1];
    output.actorMatrix[12]-=texel;output.actorMatrix[13]+=texel;
    static unsigned lastLog=0;
    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    if(NorthlightDiagnostics::enabled()&&(present-lastLog>=600u||!lastLog)){
        lastLog=present;
        size_t inside=0,dropped=0;
        for(const auto& cmd:selection.commands){
            inside+=cmd.region==ActorRegion::Detail;
            dropped+=cmd.region==ActorRegion::Dropped;
        }
        logf("ACTORSHADOW detail map inside=%zu dropped=%zu split=%zu",inside,dropped,selection.split.size());
    }
}
