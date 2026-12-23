// Receiver marks (lights-gi step 9 Part B). D3D9 stencil-marks the draws whose baked lighting must survive the lighting composite
// (src/world/world_composite.h, unlit_receiver.h) and composites them with WorldUnlitComposite/WorldPrelitComposite. The layer
// does the same for WMO draws its classifier (nlvk::receiverKind, vklayer_logic.h) calls authored: the draw runs on a twin of the
// client's pipeline that writes the mark into stencil bits 0x70 (REPLACE, write mask 0x70, dynamic reference), the world composite
// skips marked pixels, the room passes (world_composite.inl) redraw them, and a layer-owned pass clears bits 0x70 afterwards.
// Rigid M2 marking is implemented in the classifier but stays inactive (second probe run pending); there is no unlit hash list.
// Any state the marks cannot rely on is a fallback: logged once as RECEIVERMARK fallback=<reason>, every receiver ordinary from then on.
namespace receivermarks {
using NorthlightUnlitReceiver::RoomRef;
std::atomic<bool> wanted{false};   // Lights or GI on with live effects (rebuildAoSettings); twins are made only while it is set
thread_local VkCommandBuffer setCb=VK_NULL_HANDLE;
thread_local VkDescriptorSet set3=VK_NULL_HANDLE;
constexpr const char* FallbackText[]={"none","no-stencil-aspect","stencil-store-op-not-store","stencil-load-op-dont-care","twin-creation-failed",
                                      "depth-stencil-cannot-be-bound","client-pipeline-writes-0x70","stencil-cleared-after-marks","reset-skipped","unknown"};
void fallback(Device* dev,ReceiverMarks::Fallback why,const std::string& detail=std::string()){
    auto& m=dev->marks;
    unsigned none=ReceiverMarks::None;
    m.failure.compare_exchange_strong(none,why);
    const unsigned bit=1u<<why;
    if(!(m.logged.fetch_or(bit)&bit))logf("RECEIVERMARK fallback=%s%s%s",FallbackText[why],detail.empty()?"":" ",detail.c_str());
}
void sets(VkCommandBuffer cb,uint32_t first,uint32_t count,const VkDescriptorSet* list){
    if(first<=3&&3<first+count){setCb=cb;set3=list[3-first];}
}
void begin(Device* dev,VkCommandBuffer cb){
    if(setCb==cb)set3=VK_NULL_HANDLE;
    std::lock_guard<std::mutex> g(dev->marks.lock);
    dev->marks.marked.erase(cb);
}
void forget(Device* dev,VkPipeline pipeline){
    VkPipeline twin=VK_NULL_HANDLE;
    {
        std::unique_lock<std::shared_mutex> w(classLock);
        const auto i=dev->marks.twins.find(pipeline);
        if(i==dev->marks.twins.end())return;
        twin=i->second;dev->marks.twins.erase(i);
    }
    dev->DestroyPipeline(dev->handle,twin,nullptr);
}
bool hasStencil(VkFormat f){return f==VK_FORMAT_D32_SFLOAT_S8_UINT||f==VK_FORMAT_D24_UNORM_S8_UINT||f==VK_FORMAT_D16_UNORM_S8_UINT;}

// Whether the pipeline can write the mark bits once its stencil test is on.
bool canWriteMarks(const VkGraphicsPipelineCreateInfo& info){
    const auto* ds=info.pDepthStencilState;
    return nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_STENCIL_WRITE_MASK)||
        (ds&&((ds->front.writeMask|ds->back.writeMask)&0x70));
}
// A dynamic stencil test is only known per draw, see effectDepthPipeline.
bool checkClientWriter(Device* dev,VkPipeline pipeline,const VkGraphicsPipelineCreateInfo& info){
    const auto* ds=info.pDepthStencilState;
    if(nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE)||!ds||!ds->stencilTestEnable||!canWriteMarks(info))return false;
    if(nlvk::hasDynamicState(info.pDynamicState,VK_DYNAMIC_STATE_STENCIL_WRITE_MASK))fallback(dev,ReceiverMarks::ClientWriter,"dynamic write mask");
    else fallback(dev,ReceiverMarks::ClientWriter,fmt("pipeline=%llx writeMask=%x/%x",hid(pipeline),ds->front.writeMask,ds->back.writeMask));
    return true;
}
void drawWithStencil(Device* dev,VkPipeline pipeline){
    if(!dev->marks.failure.load(std::memory_order_relaxed))
        fallback(dev,ReceiverMarks::ClientWriter,fmt("pipeline=%llx dynamic stencil test",hid(pipeline)));
}

// Wmo pipelines with safe stencil settings can get a receiver twin.
std::string make(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& c,nlvk::DrawClass cls){
    const auto* ds=c.pDepthStencilState;
    bool dynamicReference=false,dynamicMasks=false;
    if(c.pDynamicState)for(uint32_t i=0;i<c.pDynamicState->dynamicStateCount;++i){
        const auto s=c.pDynamicState->pDynamicStates[i];
        if(s==VK_DYNAMIC_STATE_STENCIL_REFERENCE)dynamicReference=true;
        if(s==VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK||s==VK_DYNAMIC_STATE_STENCIL_WRITE_MASK)dynamicMasks=true;
    }
    if(checkClientWriter(dev,original,c))return "fallback:client-writer";
    if(!wanted.load(std::memory_order_relaxed))return "fallback:not-wanted";
    if(cls!=nlvk::DrawClass::Wmo){
        if(cls==nlvk::DrawClass::Model&&!dev->marks.m2Logged.exchange(true))logf("RECEIVERMARK m2=unconfirmed (rigid M2 marking inactive; unlit=none, no hash list)");
        return cls==nlvk::DrawClass::Model?"fallback:m2-inactive":"";
    }
    if(!ds||!ds->depthTestEnable||!ds->depthWriteEnable||ds->stencilTestEnable||!c.pColorBlendState||!c.pColorBlendState->attachmentCount||
       !c.pColorBlendState->pAttachments||!(c.pColorBlendState->pAttachments[0].colorWriteMask&7)||!c.renderPass||
       (c.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR))return "fallback:ineligible-state";
    // The game can leave these masks unset while its stencil test is disabled.
    if(dynamicMasks)return "fallback:dynamic-stencil-masks";
    VkFormat format=VK_FORMAT_UNDEFINED;VkAttachmentLoadOp load=VK_ATTACHMENT_LOAD_OP_LOAD;VkAttachmentStoreOp store=VK_ATTACHMENT_STORE_OP_STORE;bool known=false;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto i=dev->passShapes.find(c.renderPass);
        if(i!=dev->passShapes.end()&&i->second.depth<0)known=true;   // a pass without a depth attachment: no stencil aspect
        else if(i!=dev->passShapes.end()&&size_t(i->second.depth)<i->second.attachments.size()){
            const auto& a=i->second.attachments[size_t(i->second.depth)];
            format=a.format;load=a.stencilLoadOp;store=a.stencilStoreOp;known=true;
        }
    }
    if(!known){fallback(dev,ReceiverMarks::UnknownPass,fmt("pipeline=%llx rp=%llx",hid(original),hid(c.renderPass)));return "fallback:unknown";}
    const std::string attachment=fmt("pipeline=%llx depthFormat=%d stencilLoad=%d stencilStore=%d",hid(original),int(format),int(load),int(store));
    if(!hasStencil(format)){fallback(dev,ReceiverMarks::NoStencil,attachment);return "fallback:no-stencil-aspect";}
    if(store!=VK_ATTACHMENT_STORE_OP_STORE){fallback(dev,ReceiverMarks::StoreOp,attachment);return "fallback:stencil-store-op-not-store";}
    if(load==VK_ATTACHMENT_LOAD_OP_DONT_CARE){fallback(dev,ReceiverMarks::LoadDontCare,attachment);return "fallback:stencil-load-op-dont-care";}
    VkPipelineDepthStencilStateCreateInfo depth=*ds;
    depth.stencilTestEnable=VK_TRUE;
    depth.front=depth.back={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_KEEP,VK_COMPARE_OP_ALWAYS,0xFF,0x70,0};
    std::vector<VkDynamicState> dynamic;
    if(c.pDynamicState)dynamic.assign(c.pDynamicState->pDynamicStates,c.pDynamicState->pDynamicStates+c.pDynamicState->dynamicStateCount);
    if(!dynamicReference)dynamic.push_back(VK_DYNAMIC_STATE_STENCIL_REFERENCE);
    VkPipelineDynamicStateCreateInfo state{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    state.dynamicStateCount=uint32_t(dynamic.size());state.pDynamicStates=dynamic.data();
    VkGraphicsPipelineCreateInfo v=c;
    v.flags&=~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);v.basePipelineHandle=VK_NULL_HANDLE;v.basePipelineIndex=-1;
    v.pDepthStencilState=&depth;v.pDynamicState=&state;
    VkPipeline twin=VK_NULL_HANDLE;
    if(dev->createNorthlightPipeline(v,&twin)!=VK_SUCCESS||!twin){fallback(dev,ReceiverMarks::TwinFailed,attachment);return "fallback:twin-creation-failed";}
    {std::unique_lock<std::shared_mutex> w(classLock);dev->marks.twins[original]=twin;}
    if(!dev->marks.activeLogged.exchange(true))logf("RECEIVERMARK twins active (%s) m2=unconfirmed unlit=none",attachment.c_str());
    return "twin";
}

ReceiverMarkStats stats;
bool evidence(){return layerSettings.evidence.has(nlvk::Family::Lights);}
// Wraps make(): under the Lights evidence token, logs one line per Wmo/Model pipeline with the render pass shape and the decision.
void pipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& c,nlvk::DrawClass cls){
    const std::string why=make(dev,original,c,cls);
    if(why.empty()||!evidence())return;
    const bool wmo=cls==nlvk::DrawClass::Wmo;
    VkFormat format=VK_FORMAT_UNDEFINED;int load=-1,store=-1;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto i=dev->passShapes.find(c.renderPass);
        if(i!=dev->passShapes.end()&&i->second.depth>=0&&size_t(i->second.depth)<i->second.attachments.size()){
            const auto& a=i->second.attachments[size_t(i->second.depth)];
            format=a.format;load=int(a.stencilLoadOp);store=int(a.stencilStoreOp);
        }
    }
    const bool twin=why=="twin";
    {
        std::lock_guard<std::mutex> g(stats.lock);
        ++stats.pipelines;stats.twins+=twin;++stats.byClass[wmo?0:1][twin?0:1];
        if(!twin)++stats.reasons[why.substr(9)];
    }
    if(NorthlightDiagnostics::enabled())logf("RECEIVERMARK pipeline=%llx class=%s renderpass=%llx depthFormat=%d hasStencil=%d stencilLoad=%d stencilStore=%d decision=%s",
         hid(original),wmo?"wmo":"model",hid(c.renderPass),int(format),int(hasStencil(format)),load,store,why.c_str());
}
// At each present (endFrameClasses): every 600 presents, the summary line.
void endFrame(unsigned long long frame){
    const unsigned marks=stats.marksNow.exchange(0,std::memory_order_relaxed);
    if(frame%600||!evidence()||!NorthlightDiagnostics::enabled())return;
    std::string reasons;
    std::lock_guard<std::mutex> g(stats.lock);
    for(const auto& e:stats.reasons)reasons+=fmt("%s%s=%u",reasons.empty()?"":",",e.first.c_str(),e.second);
    logf("RECEIVERMARK summary pipelines=%u twins=%u fallbacks{%s} byClass{wmo:%u/%u, model:%u/%u} marksThisFrame=%u wmoDraws=%u wmoDrawsMarked=%u",
         stats.pipelines,stats.twins,reasons.c_str(),stats.byClass[0][0],stats.byClass[0][1],stats.byClass[1][0],stats.byClass[1][1],marks,
         stats.wmoDraws.load(),stats.wmoMarked.load());
}

// The twin to draw with and its stencil reference, or none. Direct WMO draws only; an indirect draw is ordinary.
struct Choice {VkPipeline twin=VK_NULL_HANDLE;uint32_t reference=0;};
Choice choose(Device* dev,VkCommandBuffer cb,uint32_t firstInstance){
    Choice none;
    auto& m=dev->marks;
    if(!wanted.load(std::memory_order_relaxed)||m.failure.load(std::memory_order_relaxed)||boundCb!=cb||setCb!=cb||!set3)return none;
    VkPipeline twin;
    {
        std::shared_lock<std::shared_mutex> r(classLock);
        const auto i=m.twins.find(boundEffectPipeline);
        if(i==m.twins.end())return none;
        twin=i->second;
    }
    float bank[8];
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto s=dev->sets.find(set3);
        if(s==dev->sets.end())return none;
        const SetBinding *records=nullptr,*rows=nullptr;
        for(const auto& b:s->second){if(b.binding==0)records=&b;if(b.binding==1)rows=&b;}
        if(!records||!rows)return none;
        const VkDeviceSize at=VkDeviceSize(firstInstance)*160;
        if(at>records->range||160>records->range-at)return none;
        const auto* record=bufferBytes(dev,records->buffer,records->offset+at,160);
        if(!record)return none;
        uint32_t block;std::memcpy(&block,record+152,4);
        const VkDeviceSize rel=(VkDeviceSize(block)+27)*16;
        if(rel>rows->range||sizeof bank>rows->range-rel)return none;
        const auto* bytes=bufferBytes(dev,rows->buffer,rows->offset+rel,sizeof bank);
        if(!bytes)return none;
        std::memcpy(bank,bytes,sizeof bank);
    }
    float ambient[3],direct[3];
    {
        std::lock_guard<std::mutex> g(frameLock);
        const auto& s=dev->frameState;
        if(!s.sky)return none;
        std::memcpy(ambient,s.ambient,sizeof ambient);std::memcpy(direct,s.direct,sizeof direct);
    }
    const unsigned kind=nlvk::receiverKind(nlvk::DrawClass::Wmo,bank,ambient,direct,false,false,true);
    if(kind<3)return none;
    // Kind 4 here is an authored WMO bank. This path never marks posed models.
    const unsigned level=kind==4?NorthlightUnlitReceiver::authoredLevel(true):kind-5;
    if(kind==3||level>=NorthlightUnlitReceiver::RoomLevelCount)return none;
    {std::lock_guard<std::mutex> g(m.lock);m.marked[cb]|=1u<<level;}
    return {twin,uint32_t(RoomRef[level])};
}
// Records `draw` on the twin when the draw is a marked receiver, restoring the client's pipeline.
template<class F> void drawMarked(Device* dev,VkCommandBuffer cb,uint32_t firstInstance,F&& draw){
    const auto c=choose(dev,cb,firstInstance);
    if(evidence()){
        if(boundCb==cb&&boundClass==nlvk::DrawClass::Wmo)stats.wmoDraws.fetch_add(1,std::memory_order_relaxed);
        if(c.twin){stats.wmoMarked.fetch_add(1,std::memory_order_relaxed);stats.marksNow.fetch_add(1,std::memory_order_relaxed);}
    }
    if(!c.twin){draw();return;}
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,c.twin);
    dev->CmdSetStencilReference(cb,VK_STENCIL_FACE_FRONT_AND_BACK,c.reference);
    draw();
    restoreEffectBind(dev,cb,boundPipeline);
}
// A stencil clear after marks were drawn would drop them before the composite.
void cleared(Device* dev,VkCommandBuffer cb,uint32_t n,const VkClearAttachment* a){
    bool stencil=false;
    for(uint32_t i=0;i<n;++i)stencil|=!!(a[i].aspectMask&VK_IMAGE_ASPECT_STENCIL_BIT);
    if(!stencil)return;
    std::lock_guard<std::mutex> g(dev->marks.lock);
    const auto i=dev->marks.marked.find(cb);
    if(i!=dev->marks.marked.end()&&i->second)fallback(dev,ReceiverMarks::StencilClear);
}
// The levels the pass's command buffers marked (bits 0..5 the room levels).
ReceiverFrame frame(Device* dev,VkCommandBuffer primary,const OpenPass& pass){
    ReceiverFrame out;
    std::lock_guard<std::mutex> g(dev->marks.lock);
    const auto add=[&](VkCommandBuffer cb){const auto i=dev->marks.marked.find(cb);if(i!=dev->marks.marked.end()){out.levels|=i->second;i->second=0;}};
    for(const auto cb:pass.secondaries)add(cb);
    add(primary);
    return out;
}

// Clears bits 0x70 of the world's stencil with a layer-owned full-screen draw: stencil ALWAYS, REPLACE 0, write mask 0x70, no colour.
// It is its own render pass because a read-only depth-stencil pass cannot write stencil. Run after hostDepthBarrier(false).
bool reset(Device* dev,VkCommandBuffer cb,HostFrame& f){
    const HostWorld& w=f.world;
    if(!f.depthStencil)return false;
    ReceiverMarks::Reset r{};
    {
        std::lock_guard<std::mutex> g(dev->marks.lock);
        for(const auto& e:dev->marks.resets)if(e.depth==w.depthFormat&&e.layout==w.depthLayout)r=e;
    }
    if(!r.pass){
        VkAttachmentDescription a{0,w.depthFormat,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,
                                  VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,w.depthLayout,w.depthLayout};
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sp.pDepthStencilAttachment=&ref;
        const VkPipelineStageFlags tests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        VkSubpassDependency deps[2]={
            {VK_SUBPASS_EXTERNAL,0,tests|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,tests,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,0},
            {0,VK_SUBPASS_EXTERNAL,tests,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,0}};
        VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rc.attachmentCount=1;rc.pAttachments=&a;rc.subpassCount=1;rc.pSubpasses=&sp;rc.dependencyCount=2;rc.pDependencies=deps;
        VkRenderPass pass=VK_NULL_HANDLE;
        if(dev->CreateRenderPass(dev->handle,&rc,nullptr,&pass)!=VK_SUCCESS)return false;
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,dev->host.vertex,"main",nullptr};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vp.viewportCount=1;vp.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode=VK_POLYGON_MODE_FILL;rs.cullMode=VK_CULL_MODE_NONE;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.lineWidth=1.f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.stencilTestEnable=VK_TRUE;
        depth.front=depth.back={VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_REPLACE,VK_COMPARE_OP_ALWAYS,0xFF,0x70,0};
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        const VkDynamicState dyn[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};ds.dynamicStateCount=2;ds.pDynamicStates=dyn;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount=1;gp.pStages=&stage;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
        gp.pMultisampleState=&ms;gp.pDepthStencilState=&depth;gp.pColorBlendState=&cbs;gp.pDynamicState=&ds;gp.layout=dev->host.layout;gp.renderPass=pass;
        VkPipeline pipe=VK_NULL_HANDLE;
        if(dev->createNorthlightPipeline(gp,&pipe)!=VK_SUCCESS||!pipe){dev->DestroyRenderPass(dev->handle,pass,nullptr);return false;}
        r={w.depthFormat,w.depthLayout,pass,pipe};
        std::lock_guard<std::mutex> g(dev->marks.lock);
        dev->marks.resets.push_back(r);
    }
    VkFramebuffer fb;
    {
        std::lock_guard<std::mutex> g(hostLock);
        fb=hostFramebuffer(dev,f,r.pass,{f.depthStencil},w.key.w,w.key.h);
    }
    if(!fb)return false;
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass=r.pass;bi.framebuffer=fb;bi.renderArea={{0,0},{w.key.w,w.key.h}};
    dev->CmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,r.pipeline);
    const VkViewport vpt{0,0,float(w.key.w),float(w.key.h),0,1};const VkRect2D scissor=bi.renderArea;
    dev->CmdSetViewport(cb,0,1,&vpt);dev->CmdSetScissor(cb,0,1,&scissor);
    dev->CmdDraw(cb,3,1,0,0);
    dev->CmdEndRenderPass(cb);
    return true;
}
void gone(Device* dev){
    for(const auto& e:dev->marks.twins)dev->DestroyPipeline(dev->handle,e.second,nullptr);
    for(const auto& e:dev->marks.resets){dev->DestroyPipeline(dev->handle,e.pipeline,nullptr);dev->DestroyRenderPass(dev->handle,e.pass,nullptr);}
}
}   // namespace receivermarks
