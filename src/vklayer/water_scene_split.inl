// Vulkan lets a list recorded against one render pass run in any compatible one. Needs objectLock.
bool compatibleWaterPass(Device* dev,VkRenderPass recorded,VkRenderPass executed){
    if(recorded==executed)return true;
    const auto a=dev->passShapes.find(recorded),b=dev->passShapes.find(executed);
    return a!=dev->passShapes.end()&&b!=dev->passShapes.end()&&a->second.waterLayout&&b->second.waterLayout&&
        std::equal(a->second.attachments.begin(),a->second.attachments.end(),b->second.attachments.begin(),b->second.attachments.end(),
                   [](const VkAttachmentDescription& x,const VkAttachmentDescription& y){return x.format==y.format&&x.samples==y.samples;});
}

// Needs replayLock and objectLock.
const ReplayList* waterSecondary(Device* dev,const OpenPass& pass,VkCommandBuffer secondary){
    const auto entry=dev->replayLists.find(secondary);
    if(entry==dev->replayLists.end())return nullptr;
    const auto& list=*entry->second;
    if(list.broken||!compatibleWaterPass(dev,list.inheritedPass,pass.rp)||(list.inheritedFramebuffer&&list.inheritedFramebuffer!=pass.fb))return nullptr;
    return &list;
}

nlvk::WaterCapturePlan waterPlan(Device* dev,const OpenPass& pass){
    return nlvk::planWaterCapture(pass.secondaries.size(),[&](size_t i){
        const auto* list=waterSecondary(dev,pass,pass.secondaries[i]);
        return list?list->liquidOrder:nlvk::LiquidOrder::Unclassified;
    });
}

void blockWaterScene(VkCommandBuffer cb,bool acrossPasses=false,bool blockPrimary=true){
    if(!waterSnapshotEnabled)return;
    if(auto* journal=replayOf(cb)){
        // A directly drawn pass has its copy by the first liquid draw. What follows can't spoil it.
        if(!journal->directWater||!journal->waterDraw)journal->waterUnsupported=true;
        return;
    }
    if(!blockPrimary)return;
    auto* dev=deviceOf(cb);
    if(acrossPasses){
        std::lock_guard<std::mutex> guard(replayLock);
        const auto record=dev->replayLists.find(cb);
        if(record!=dev->replayLists.end())record->second->waterPrimaryGuard=true;
    }
    std::lock_guard<std::mutex> guard(passLock);
    const auto pass=dev->openPasses.find(cb);
    if(pass!=dev->openPasses.end())pass->second.waterBlocked=true;
}

struct MagmaDrawBlock {size_t start=0,end=0;unsigned draws=0;};
struct MagmaBlockCapture {bool depth=false,colour=false;};

MagmaDrawBlock magmaDrawBlock(Device* dev,const ReplayList& list){
    std::shared_lock<std::shared_mutex> guard(classLock);
    MagmaDrawBlock out;
    bool magma=false,closed=false;
    for(size_t i=0;i<list.ops.size();++i){
        const auto& op=list.ops[i];
        if(op.kind==ReplayOp::Pipeline){
            const auto v=dev->surfaceMaskVariants.find(op.pipeline);
            magma=v!=dev->surfaceMaskVariants.end()&&v->second.material==nlvk::LiquidSurface::Magma&&v->second.projected;
            continue;
        }
        if(op.kind!=ReplayOp::Draw&&op.kind!=ReplayOp::SceneDraw)continue;
        if(op.pipeline){
            const auto v=dev->surfaceMaskVariants.find(op.pipeline);
            magma=v!=dev->surfaceMaskVariants.end()&&v->second.material==nlvk::LiquidSurface::Magma&&v->second.projected;
        }
        if(!magma){closed|=out.draws!=0;continue;}
        if(closed||i<list.firstLiquid)return {};
        if(!out.draws)out.start=i;
        out.end=i+1;++out.draws;
    }
    return out;
}

bool splitWaterScene(Device* dev,VkCommandBuffer cb,const OpenPass& pass,uint32_t count,const VkCommandBuffer* batch,MagmaBlockCapture& capture){
    if(!waterSnapshotForced&&!waterSurfaceWanted.load(std::memory_order_relaxed))return false;
    if(!pass.legacySecondary||pass.waterCaptured||pass.waterBlocked)return false;
    // indoors a learned world pass can run fewer than 4 lists
    if(pass.executes<4&&!journalWorldPass(dev,pass.rp,pass.fb))return false;
    const size_t batchStart=pass.secondaries.size()-count;
    const ReplayList* mixed=nullptr;
    MagmaDrawBlock magma;
    uint32_t firstLiquid=0;
    const auto replacementOf=[&](VkPipeline copy){
        std::shared_lock<std::shared_mutex> r(classLock);
        const auto found=dev->terrainShadowVariants.find(copy);
        return found==dev->terrainShadowVariants.end()?VkPipeline(VK_NULL_HANDLE):found->second;
    };
    const auto unavailable=[&](const char* reason){
        if(capturing.load(std::memory_order_relaxed))record(cb,fmt("NORTHLIGHT_WATER_SCENE_FALLBACK %s",reason));
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        logf("WATERSCENE fallback: %s",reason);
#endif
        return false;
    };
    {
        // Vulkan keeps these secondary recordings and their pipelines alive while the primary is being recorded.
        std::scoped_lock guard(replayLock,objectLock);
        const auto plan=waterPlan(dev,pass);
        if(plan.status!=nlvk::WaterCaptureStatus::Ready&&plan.status!=nlvk::WaterCaptureStatus::MixedSecondary)return false;
        if(plan.before<batchStart||plan.before-batchStart>=count)return false;
        firstLiquid=uint32_t(plan.before-batchStart);
        for(const auto secondary:pass.secondaries){
            const auto* record=waterSecondary(dev,pass,secondary);
            if(!record||!record->waterJournal||record->waterUnsupported)return unavailable("unsupported secondary recording");
        }
        if(plan.status==nlvk::WaterCaptureStatus::MixedSecondary){
            mixed=waterSecondary(dev,pass,batch[firstLiquid]);
            bool replaced=false;
            for(const auto& op:mixed->ops){
                if(op.kind==ReplayOp::Pipeline){
                    replaced=op.dynamicPipeline&&op.livePipeline!=op.pipeline;
                    if(!op.dynamicPipeline&&!dev->waterReplayPipelines.count(op.pipeline))return unavailable("unsupported graphics pipeline");
                }
                if(op.usesDrawPipeline&&op.kind!=ReplayOp::Actor&&op.kind!=ReplayOp::Receiver&&
                   (!dev->waterReplayPipelines.count(op.pipeline)||(replaced&&!replacementOf(op.pipeline))))
                    return unavailable("unavailable draw pipeline");
            }
            if(!mixed->firstLiquid||mixed->firstLiquid>=mixed->ops.size())return unavailable("missing liquid draw in journal");
            if(magmaBracketWanted.load(std::memory_order_relaxed))magma=magmaDrawBlock(dev,*mixed);
        }
    }
    const auto resume=waterResumePass(dev,pass.rp);
    WaterSceneCopy water;
    if(!resume)return unavailable("no compatible LOAD render pass");
    if(!prepareWaterScene(dev,cb,pass,water))return unavailable("snapshot targets unavailable");
    MagmaAttachmentCopy magmaBefore,magmaAfter,colourBefore,colourAfter;
    capture.depth=magma.draws&&prepareMagmaAttachment(dev,*water.frame,MagmaDepthBefore,false,magmaBefore)&&
                               prepareMagmaAttachment(dev,*water.frame,MagmaDepthAfter,false,magmaAfter);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* magmaMode=getenv("NORTHLIGHT_VKLAYER_MAGMA_RECEIVER_VIEW");
    capture.colour=capture.depth&&magmaMode&&std::strcmp(magmaMode,"5")==0&&
        prepareMagmaAttachment(dev,*water.frame,MagmaColourBefore,true,colourBefore)&&
        prepareMagmaAttachment(dev,*water.frame,MagmaColourAfter,true,colourAfter);
#endif

    VkPipeline bound=VK_NULL_HANDLE; // game handle, even when its live replacement is bound
    bool replaced=false;             // the game bind had a live replacement, so its copy needs one too
    auto begin=[&](VkSubpassContents contents){
        bound=VK_NULL_HANDLE;
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass=resume;info.framebuffer=pass.fb;info.renderArea=pass.area;
        dev->CmdBeginRenderPass(cb,&info,contents);
    };
    auto emit=[&](size_t start,size_t end,bool stateOnly){
        for(size_t i=start;i<end;++i){
            const auto& op=mixed->ops[i];
            if(op.kind==ReplayOp::Pipeline&&!op.dynamicPipeline){
                dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,op.livePipeline);
                bound=op.pipeline;
            }else if(op.kind==ReplayOp::Pipeline){
                replaced=op.livePipeline!=op.pipeline;
                bound=VK_NULL_HANDLE;
            }else if(op.kind==ReplayOp::State)op.run(dev,cb);
            else if(!stateOnly&&(op.kind==ReplayOp::Draw||op.kind==ReplayOp::SceneDraw)){
                if(op.usesDrawPipeline&&bound!=op.pipeline){
                    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,replaced?replacementOf(op.pipeline):op.pipeline);
                    bound=op.pipeline;
                }
                op.run(dev,cb);
            }
        }
    };
    if(firstLiquid)dev->CmdExecuteCommands(cb,firstLiquid,batch);
    dev->CmdEndRenderPass(cb);
    if(mixed){
        begin(VK_SUBPASS_CONTENTS_INLINE);
        emit(0,mixed->firstLiquid,false);
        dev->CmdEndRenderPass(cb);
    }
    snapshotWaterScene(dev,cb,water);
    if(mixed){
        begin(VK_SUBPASS_CONTENTS_INLINE);
        emit(0,mixed->firstLiquid,true);
        if(capture.depth){
            emit(mixed->firstLiquid,magma.start,false);
            dev->CmdEndRenderPass(cb);
            snapshotMagmaAttachment(dev,cb,*water.frame,false,magmaBefore);
            if(capture.colour)snapshotMagmaAttachment(dev,cb,*water.frame,true,colourBefore);
            begin(VK_SUBPASS_CONTENTS_INLINE);
            emit(0,magma.start,true);
            emit(magma.start,magma.end,false);
            dev->CmdEndRenderPass(cb);
            snapshotMagmaAttachment(dev,cb,*water.frame,false,magmaAfter);
            if(capture.colour)snapshotMagmaAttachment(dev,cb,*water.frame,true,colourAfter);
            begin(VK_SUBPASS_CONTENTS_INLINE);
            emit(0,magma.end,true);
            emit(magma.end,mixed->ops.size(),false);
            static std::atomic<bool> bracketLogged{false};
            if(!bracketLogged.exchange(true))logf("TIDEGLASS magma native depth bracket captured draws=%u",magma.draws);
        }else emit(mixed->firstLiquid,mixed->ops.size(),false);
        dev->CmdEndRenderPass(cb);
        ++firstLiquid;
    }
    begin(VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
    if(firstLiquid<count)dev->CmdExecuteCommands(cb,count-firstLiquid,batch+firstLiquid);
    auto& logged=mixed?dev->waterMixedLogged:dev->waterBoundaryLogged;
    if(!logged.exchange(true))logf("WATERSCENE captured prefix=%s",mixed?"mixed-secondary":"secondary-boundary");
    record(cb,mixed?"NORTHLIGHT_WATER_SCENE_SNAPSHOT mixed-secondary":"NORTHLIGHT_WATER_SCENE_SNAPSHOT secondary-boundary");
    return true;
}

// The same copy for a world pass that the client draws into the primary. Runs before its first liquid draw.
void captureDirectWater(Device* dev,VkCommandBuffer cb){
    if(!waterSnapshotForced&&!waterSurfaceWanted.load(std::memory_order_relaxed))return;
    const auto* journal=replayOf(cb);
    if(!journal||!journal->directWater||journal->waterDraw||journal->waterUnsupported)return;
    OpenPass pass;
    {
        std::lock_guard<std::mutex> guard(passLock);
        const auto open=dev->openPasses.find(cb);
        if(open==dev->openPasses.end()||open->second.waterCaptured||open->second.waterBlocked)return;
        const auto held=dev->pendingWorld.find(cb);   // an earlier pass of this frame has the copy
        if(held!=dev->pendingWorld.end()&&held->second.merged.waterCaptured)return;
        pass=open->second;
    }
    const auto resume=waterResumePass(dev,pass.rp);
    WaterSceneCopy water;
    if(!resume||!prepareWaterScene(dev,cb,pass,water))return;
    RestoreState state{dev,cb,{}};
    {
        std::lock_guard<std::mutex> guard(replayLock);
        if(primaryStateOps(dev,cb,state.ops))return;
    }
    dev->CmdEndRenderPass(cb);
    snapshotWaterScene(dev,cb,water);
    VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    info.renderPass=resume;info.framebuffer=pass.fb;info.renderArea=pass.area;
    dev->CmdBeginRenderPass(cb,&info,VK_SUBPASS_CONTENTS_INLINE);
    {
        std::lock_guard<std::mutex> guard(passLock);
        dev->openPasses.at(cb).waterCaptured=true;
    }
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("WATERSCENE captured prefix=direct-draws");
    record(cb,"NORTHLIGHT_WATER_SCENE_SNAPSHOT direct-draws");
}
