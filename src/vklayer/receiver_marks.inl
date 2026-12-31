// Receiver marks (lights-gi step 9 Part B). D3D9 stencil-marks the draws whose baked lighting must survive the lighting composite
// (src/world/world_composite.h, unlit_receiver.h) and composites them with WorldUnlitComposite/WorldPrelitComposite. The layer
// does the same for WMO and M2 draws its classifier (nlvk::receiverKind, vklayer_logic.h) calls authored. The client keeps no stencil after
// its world pass and draws most walls from GPU-filled batches, so the marks are written afterwards: each room draw is replayed with
// an EQUAL depth test into stencil bits 0x70. The world composite skips marked pixels, the room passes (world_composite.inl) redraw
// them, and a last pass clears bits 0x70 again.
// Only proven lit M2 vertex programs have fresh direct, ambient and directional rows.
// Any state the marks cannot rely on is a fallback: logged once as RECEIVERMARK fallback=<reason>, every receiver ordinary from then on.
namespace receivermarks {
using NorthlightUnlitReceiver::RoomRef;
std::atomic<bool> wanted{false};   // Lights or GI on with live effects (rebuildAoSettings); variants are made only while it is set
constexpr const char* FallbackText[]={"none","no-stencil-aspect","variant-creation-failed","depth-stencil-cannot-be-bound",
                                      "client-pipeline-writes-0x70","reset-skipped","unknown"};
void fallback(Device* dev,ReceiverMarks::Fallback why,const std::string& detail=std::string()){
    auto& m=dev->marks;
    unsigned none=ReceiverMarks::None;
    m.failure.compare_exchange_strong(none,why);
    const unsigned bit=1u<<why;
    if(!(m.logged.fetch_or(bit)&bit))logf("RECEIVERMARK fallback=%s%s%s",FallbackText[why],detail.empty()?"":" ",detail.c_str());
}
void forget(Device* dev,VkPipeline pipeline){
    VkPipeline variant=VK_NULL_HANDLE;
    {
        std::unique_lock<std::shared_mutex> w(classLock);
        const auto i=dev->marks.variants.find(pipeline);
        if(i==dev->marks.variants.end())return;
        variant=i->second.pipeline;dev->marks.variants.erase(i);
    }
    dev->DestroyPipeline(dev->handle,variant,nullptr);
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

// Both pipelines use the same subpass. Keep the client's fragment shader for
// alpha tests and discard its location 0 output without binding a colour image.
constexpr VkPipelineColorBlendAttachmentState NoColourWrites{};

// The layer's own pass over the world's stencil. The depth stays as the client left it.
VkRenderPass stencilPass(Device* dev,VkFormat format,VkImageLayout layout){
    std::lock_guard<std::mutex> g(dev->marks.lock);
    for(const auto& e:dev->marks.resets)if(e.depth==format&&e.layout==layout)return e.pass;
    VkAttachmentDescription a{0,format,VK_SAMPLE_COUNT_1_BIT,VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,
                              VK_ATTACHMENT_LOAD_OP_LOAD,VK_ATTACHMENT_STORE_OP_STORE,layout,layout};
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference colour{VK_ATTACHMENT_UNUSED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sp.pDepthStencilAttachment=&ref;
    sp.colorAttachmentCount=1;sp.pColorAttachments=&colour;
    const VkPipelineStageFlags tests=VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkSubpassDependency deps[2]={
        {VK_SUBPASS_EXTERNAL,0,tests|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,tests,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,0},
        {0,VK_SUBPASS_EXTERNAL,tests,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,0}};
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount=1;rc.pAttachments=&a;rc.subpassCount=1;rc.pSubpasses=&sp;rc.dependencyCount=2;rc.pDependencies=deps;
    VkRenderPass pass=VK_NULL_HANDLE;
    if(dev->CreateRenderPass(dev->handle,&rc,nullptr,&pass)!=VK_SUCCESS)return VK_NULL_HANDLE;
    dev->marks.resets.push_back({format,layout,pass,VK_NULL_HANDLE});
    return pass;
}

// The variant that writes only the mark, where this very draw is what the client left on screen.
std::string make(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& c,nlvk::DrawClass cls){
    const auto* ds=c.pDepthStencilState;
    if(checkClientWriter(dev,original,c))return "fallback:client-writer";
    if(!wanted.load(std::memory_order_relaxed))return "fallback:not-wanted";
    if(cls!=nlvk::DrawClass::Wmo&&cls!=nlvk::DrawClass::Model&&cls!=nlvk::DrawClass::Liquid)return "";
    if(cls==nlvk::DrawClass::Model&&!opaqueActorPipeline(c))return "fallback:see-through";
    if(!ds||!ds->depthTestEnable||!ds->depthWriteEnable||ds->stencilTestEnable||!c.pColorBlendState||!c.pColorBlendState->attachmentCount||
       !c.pColorBlendState->pAttachments||!(c.pColorBlendState->pAttachments[0].colorWriteMask&7)||!c.renderPass||c.subpass||
       !c.pMultisampleState||c.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT||
       (c.flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR))return "fallback:ineligible-state";
    // The client can leave its stencil masks unset while its stencil test is off, so the variant brings its own.
    std::vector<VkDynamicState> dynamic{VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    if(c.pDynamicState)for(uint32_t i=0;i<c.pDynamicState->dynamicStateCount;++i){
        const auto s=c.pDynamicState->pDynamicStates[i];
        if(s==VK_DYNAMIC_STATE_STENCIL_REFERENCE||s==VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK||s==VK_DYNAMIC_STATE_STENCIL_WRITE_MASK)continue;
        if(!replayableDynamic(s))return "fallback:dynamic-state-not-replayed";
        dynamic.push_back(s);
    }
    VkFormat format=VK_FORMAT_UNDEFINED;bool known=false,unlit=false;
    {
        std::lock_guard<std::mutex> g(objectLock);
        if(cls==nlvk::DrawClass::Model){
            auto mode=nlvk::ModelLighting::Unknown;
            for(uint32_t s=0;s<c.stageCount;++s)if(c.pStages[s].stage==VK_SHADER_STAGE_VERTEX_BIT){
                const auto module=dev->moduleClasses.find(c.pStages[s].module);
                if(module!=dev->moduleClasses.end())mode=module->second.modelLighting;
            }
            if(mode==nlvk::ModelLighting::Unknown)return "fallback:no-model-light-bank";
            unlit=mode==nlvk::ModelLighting::Unlit;
        }
        const auto i=dev->passShapes.find(c.renderPass);
        if(i!=dev->passShapes.end()&&i->second.depth<0)known=true;   // a pass without a depth attachment: no stencil aspect
        else if(i!=dev->passShapes.end()&&size_t(i->second.depth)<i->second.attachments.size()){
            format=i->second.attachments[size_t(i->second.depth)].format;known=true;
        }
    }
    if(!known){fallback(dev,ReceiverMarks::UnknownPass,fmt("pipeline=%llx rp=%llx",hid(original),hid(c.renderPass)));return "fallback:unknown";}
    const std::string attachment=fmt("pipeline=%llx depthFormat=%d",hid(original),int(format));
    if(!hasStencil(format)){fallback(dev,ReceiverMarks::NoStencil,attachment);return "fallback:no-stencil-aspect";}
    VkPipelineDepthStencilStateCreateInfo depth=*ds;
    depth.depthWriteEnable=VK_FALSE;depth.depthCompareOp=VK_COMPARE_OP_EQUAL;depth.stencilTestEnable=VK_TRUE;
    depth.front=depth.back={VK_STENCIL_OP_KEEP,VK_STENCIL_OP_REPLACE,VK_STENCIL_OP_KEEP,VK_COMPARE_OP_ALWAYS,0xFF,0x70,0};
    VkPipelineDynamicStateCreateInfo state{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    state.dynamicStateCount=uint32_t(dynamic.size());state.pDynamicStates=dynamic.data();
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount=1;blend.pAttachments=&NoColourWrites;
    VkGraphicsPipelineCreateInfo v=c;
    v.pNext=nullptr;v.flags&=~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);v.basePipelineHandle=VK_NULL_HANDLE;v.basePipelineIndex=-1;
    v.pDepthStencilState=&depth;v.pDynamicState=&state;v.pColorBlendState=&blend;
    v.renderPass=stencilPass(dev,format,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    VkPipeline variant=VK_NULL_HANDLE;
    if(!v.renderPass||dev->createNorthlightPipeline(v,&variant)!=VK_SUCCESS||!variant){
        fallback(dev,ReceiverMarks::VariantFailed,attachment);
        return "fallback:variant-creation-failed";
    }
    bool rigid=false;
    if(cls==nlvk::DrawClass::Model&&!nlvk::hasDynamicState(c.pDynamicState,VK_DYNAMIC_STATE_VERTEX_INPUT_EXT)&&c.pVertexInputState){
        std::vector<uint32_t> locations;
        for(uint32_t i=0;i<c.pVertexInputState->vertexAttributeDescriptionCount;++i)
            locations.push_back(c.pVertexInputState->pVertexAttributeDescriptions[i].location);
        rigid=nlvk::rigidVertexInputs(locations.data(),locations.size());
    }
    {std::unique_lock<std::shared_mutex> w(classLock);dev->marks.variants[original]={variant,rigid,unlit};}
    if(!dev->marks.activeLogged.exchange(true))logf("RECEIVERMARK room marks available (%s)",attachment.c_str());
    return "variant";
}
// Whether the draw being recorded can be replayed as a room mark.
bool recordable(Device* dev,bool& rigid,bool& unlit){
    if(!wanted.load(std::memory_order_relaxed)||dev->marks.failure.load(std::memory_order_relaxed))return false;
    std::shared_lock<std::shared_mutex> r(classLock);
    const auto i=dev->marks.variants.find(boundEffectPipeline);
    if(i==dev->marks.variants.end())return false;
    rigid=i->second.rigid;unlit=i->second.unlit;
    return true;
}

ReceiverMarkStats stats;
bool evidence(){return layerSettings.evidence.has(nlvk::Family::Lights);}
// Wraps make(): under the Lights evidence token, logs one line per Wmo/Model pipeline with the render pass shape and the decision.
void pipeline(Device* dev,VkPipeline original,const VkGraphicsPipelineCreateInfo& c,nlvk::DrawClass cls){
    const std::string why=make(dev,original,c,cls);
    if(why.empty()||cls==nlvk::DrawClass::Liquid||!evidence())return;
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
    const bool variant=why=="variant";
    {
        std::lock_guard<std::mutex> g(stats.lock);
        ++stats.pipelines;stats.variants+=variant;++stats.byClass[wmo?0:1][variant?0:1];
        if(!variant)++stats.reasons[why.substr(9)];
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
    logf("RECEIVERMARK summary pipelines=%u variants=%u fallbacks{%s} byClass{wmo:%u/%u, model:%u/%u} marksThisFrame=%u wmoDraws=%u wmoDrawsMarked=%u",
         stats.pipelines,stats.variants,reasons.c_str(),stats.byClass[0][0],stats.byClass[0][1],stats.byClass[1][0],stats.byClass[1][1],marks,
         stats.wmoDraws.load(),stats.wmoMarked.load());
}

// The room level that a light bank gives, or -1 when the object takes the outdoor light.
int roomLevel(const ReplayOp& op,const float* bank,const nlvk::FrameState& state,bool preserveRigidRoomLight){
    const unsigned kind=nlvk::receiverKind(op.receiver,bank,state.ambient,state.direct,false,!op.rigidReceiver,
        preserveRigidRoomLight,false,&state.outdoorLightHistory,state.camera?bank+8:nullptr,state.inverseView,state.lightDirection);
    return nlvk::receiverRoomLevel(op.receiver,kind);
}

// The bytes of a binding when all of them are mapped, else 0. Under objectLock.
VkDeviceSize mappedRange(Device* dev,const SetBinding& binding){
    const auto buffer=dev->buffers.find(binding.buffer);
    if(buffer==dev->buffers.end()||binding.offset>=buffer->second.size)return 0;
    const auto size=std::min(binding.range,buffer->second.size-binding.offset);
    return actorBinding(dev,binding,0,size_t(size))?size:0;
}

struct RoomDraw {
    const ReplayOp* op=nullptr;
    unsigned level=0;
    VkDrawIndexedIndirectCommand draw{};   // indexCount 0: repeat the recorded draw as it is
};
// The room draws of one command buffer, in order. A batch is split, because each of its draws has its own light.
// below: the camera is under water. D3D9 draws the surface above it from a scene without the lighting composite, so its marks keep
// that light away. The client still reports an outdoor sky under the Dalaran sewers, so this cannot depend on being indoors.
void roomDraws(Device* dev,const ReplayList& list,const nlvk::FrameState& state,bool below,bool preserveRigidRoomLight,std::vector<RoomDraw>& out){
    // The client keeps this data in video memory, where a single read takes about a microsecond. So the reads are grouped.
    struct Drawn {
        RoomDraw room;
        const SetBinding* rows;
        const unsigned char* record;   // null: a room without a light bank
        uint32_t block;
    };
    static thread_local std::vector<Drawn> drawn;
    static thread_local std::vector<unsigned char> args;
    drawn.clear();
    std::lock_guard<std::mutex> g(objectLock);
    std::vector<const ReplayOp*> ops;
    std::vector<CulledDraws> culled;
    for(const auto& op:list.ops)if(op.kind==ReplayOp::Receiver){
        ops.push_back(&op);
        if(!op.unlitReceiver&&!op.instances&&op.indirect.indexed&&op.indirect.count&&culledOnGpu(dev,op.indirect))culled.push_back({&op.indirect});
    }
    for(size_t i=0;i<culled.size();++i)if(!culled[i].searched)readCulledDraws(dev,culled,i);
    size_t next=0;
    for(const auto* op:ops){
        // Every instance uses this same unlit shader. Replay the original
        // draw intact, including GPU culling, without consulting any bank.
        if(op->unlitReceiver){drawn.push_back({{op},nullptr,nullptr,0});continue;}
        const bool onGpu=next<culled.size()&&culled[next].call==&op->indirect;
        const auto* batch=onGpu?&culled[next++].draws:nullptr;
        if(op->receiver==nlvk::DrawClass::Liquid){
            if(below)drawn.push_back({{op,NorthlightUnlitReceiver::authoredLevel(true)},nullptr,nullptr,0});
            continue;
        }
        const auto set=actorRows(dev,*op);
        if(!set.records||!set.rows||!state.sky)continue;
        const VkDeviceSize whole=mappedRange(dev,*set.records);
        const auto* records=whole?actorBinding(dev,*set.records,0,size_t(whole)):nullptr;
        const auto record=[&](uint32_t instance)->const unsigned char*{   // instance zero has its light in inline registers
            const auto at=VkDeviceSize(instance)*160+152;
            if(!instance)return nullptr;
            return records?at+4<=whole?records+at:nullptr:actorBinding(dev,*set.records,at,4);
        };
        if(op->instances){
            if(const auto* bytes=record(op->actor.instance))drawn.push_back({{op},set.rows,bytes,0});
            continue;
        }
        const auto add=[&](const VkDrawIndexedIndirectCommand& draw){
            for(uint32_t i=0;i<std::min(draw.instanceCount,1024u);++i){
                const auto* bytes=record(draw.firstInstance+i);
                if(!bytes)continue;
                drawn.push_back({{op,0,draw},set.rows,bytes,0});
                auto& one=drawn.back().room.draw;
                one.firstInstance=draw.firstInstance+i;one.instanceCount=1;
            }
        };
        if(batch){
            for(const auto& d:*batch)add({d.indices,d.instances,d.firstIndex,d.vertexOffset,d.firstInstance});
            continue;
        }
        const auto& call=op->indirect;
        uint32_t count=call.max;
        if(call.count){
            const auto* bytes=bufferBytes(dev,call.count,call.countOffset,sizeof count);
            if(!bytes)continue;
            std::memcpy(&count,bytes,sizeof count);
            count=std::min(count,call.max);
        }
        const uint32_t size=call.indexed?sizeof(VkDrawIndexedIndirectCommand):sizeof(VkDrawIndirectCommand),stride=call.stride?call.stride:size;
        const size_t need=count?size_t(count-1)*stride+size:0;
        const auto* mapped=need?bufferBytes(dev,call.args,call.argsOffset,need):nullptr;
        if(!mapped)continue;
        args.resize(need);
        NorthlightMappedRead::copy(args.data(),mapped,need);
        for(uint32_t i=0;i<count;++i){
            const auto* bytes=args.data()+size_t(i)*stride;
            VkDrawIndexedIndirectCommand draw{};
            if(call.indexed)std::memcpy(&draw,bytes,size);
            else{
                VkDrawIndirectCommand plain;std::memcpy(&plain,bytes,size);
                draw={plain.vertexCount,plain.instanceCount,plain.firstVertex,0,plain.firstInstance};
            }
            if(draw.indexCount)add(draw);
        }
    }
    static thread_local std::vector<NorthlightMappedRead::Piece> pieces;
    pieces.clear();
    for(auto& d:drawn)if(d.record)pieces.push_back({d.record,&d.block});
    NorthlightMappedRead::gather<4>(pieces);

    // Vertex registers c10 through c12 start at block + 17 + 10.
    struct Bank {const unsigned char* bytes;float values[12];};
    static thread_local std::vector<Bank> banks;
    static thread_local std::unordered_map<uint64_t,uint32_t> known;
    banks.clear();known.clear();
    const SetBinding* rows=nullptr;uint32_t rowsIndex=0;
    for(auto& d:drawn)if(d.record){
        if(d.rows!=rows){rows=d.rows;++rowsIndex;}
        const auto [entry,added]=known.try_emplace(uint64_t(rowsIndex)<<32|d.block,uint32_t(banks.size()));
        if(added)banks.push_back({actorBinding(dev,*d.rows,(VkDeviceSize(d.block)+27)*16,sizeof(Bank::values))});
        d.block=entry->second;
    }
    pieces.clear();
    for(auto& bank:banks)if(bank.bytes)pieces.push_back({bank.bytes,bank.values});
    NorthlightMappedRead::gather<sizeof(Bank::values)>(pieces);

    for(const auto& d:drawn){
        if(d.record){
            const auto& bank=banks[d.block];
            const int level=bank.bytes?roomLevel(*d.room.op,bank.values,state,preserveRigidRoomLight):-1;
            if(level<0)continue;
            // Neighbours with the same light stay one draw.
            if(d.room.draw.indexCount&&!out.empty()){
                auto& last=out.back();
                if(last.op==d.room.op&&last.level==unsigned(level)&&last.draw.firstIndex==d.room.draw.firstIndex&&
                   last.draw.indexCount==d.room.draw.indexCount&&last.draw.vertexOffset==d.room.draw.vertexOffset&&
                   last.draw.firstInstance+last.draw.instanceCount==d.room.draw.firstInstance){++last.draw.instanceCount;continue;}
            }
            out.push_back(d.room);out.back().level=unsigned(level);
        }else out.push_back(d.room);
    }
}

// Clears bits 0x70 of the world's stencil with a layer-owned full-screen draw: stencil ALWAYS, REPLACE 0, write mask 0x70, no colour.
// It is its own render pass because a read-only depth-stencil pass cannot write stencil. Run after hostDepthBarrier(false).
VkPipeline clearPipeline(Device* dev,const HostWorld& w){
    const auto pass=stencilPass(dev,w.depthFormat,w.depthLayout);
    if(!pass)return VK_NULL_HANDLE;
    std::lock_guard<std::mutex> g(dev->marks.lock);
    const auto r=std::find_if(dev->marks.resets.begin(),dev->marks.resets.end(),[&](const auto& e){return e.pass==pass;});
    if(r->pipeline)return r->pipeline;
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
    cbs.attachmentCount=1;cbs.pAttachments=&NoColourWrites;
    const VkDynamicState dyn[2]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};ds.dynamicStateCount=2;ds.pDynamicStates=dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount=1;gp.pStages=&stage;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;gp.pRasterizationState=&rs;
    gp.pMultisampleState=&ms;gp.pDepthStencilState=&depth;gp.pColorBlendState=&cbs;gp.pDynamicState=&ds;gp.layout=dev->host.layout;gp.renderPass=pass;
    VkPipeline pipe=VK_NULL_HANDLE;
    if(dev->createNorthlightPipeline(gp,&pipe)!=VK_SUCCESS)return VK_NULL_HANDLE;
    r->pipeline=pipe;
    return pipe;
}
// Starts the stencil pass with the mark bits cleared. The caller ends it. False: nothing was recorded.
bool beginCleared(Device* dev,VkCommandBuffer cb,HostFrame& f){
    const HostWorld& w=f.world;
    const auto pipeline=f.depthStencil?clearPipeline(dev,w):VK_NULL_HANDLE;
    if(!pipeline)return false;
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass=stencilPass(dev,w.depthFormat,w.depthLayout);bi.renderArea={{0,0},{w.key.w,w.key.h}};
    {
        std::lock_guard<std::mutex> g(hostLock);
        bi.framebuffer=hostFramebuffer(dev,f,bi.renderPass,{f.depthStencil},w.key.w,w.key.h);
    }
    if(!bi.framebuffer)return false;
    if(auto* list=replayListOf(cb))list->stencilFreePass=VK_NULL_HANDLE;
    dev->CmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    const VkViewport vpt{0,0,float(w.key.w),float(w.key.h),0,1};
    dev->CmdSetViewport(cb,0,1,&vpt);dev->CmdSetScissor(cb,0,1,&bi.renderArea);
    dev->CmdDraw(cb,3,1,0,0);
    return true;
}
bool reset(Device* dev,VkCommandBuffer cb,HostFrame& f){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    if(!beginCleared(dev,cb,f))return false;
    dev->CmdEndRenderPass(cb);
    return true;
}

// Marks the rooms this world pass drew. Runs outside a render pass, with the depth still in the client's layout.
ReceiverFrame mark(Device* dev,VkCommandBuffer cb,HostFrame& f,const OpenPass& pass,const nlvk::FrameState& state,bool below,bool preserveRigidRoomLight){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    ReceiverFrame out;
    if(dev->marks.failure.load(std::memory_order_relaxed))return out;
    struct Rooms {const ReplayList* list;std::vector<RoomDraw> draws;};
    std::vector<Rooms> rooms;
    unsigned recorded=0,marked=0;
    for(const auto secondary:pass.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> g(replayLock);
            const auto found=dev->replayLists.find(secondary);
            if(found!=dev->replayLists.end())list=found->second.get();
        }
        if(!list||!list->active||list->broken||!list->receiverDraws)continue;
        recorded+=list->receiverDraws;
        Rooms entry{list,{}};
        roomDraws(dev,*list,state,below,preserveRigidRoomLight,entry.draws);
        if(!entry.draws.empty())rooms.push_back(std::move(entry));
    }
    if(rooms.empty())return out;
    HostStage timing(dev,cb,"room marks",nlvk::Family::Lights);
    if(!beginCleared(dev,cb,f)){fallback(dev,ReceiverMarks::DepthBind);return out;}
    for(const auto& [list,draws]:rooms){
        VkPipeline bound=VK_NULL_HANDLE;
        size_t next=0;
        for(const auto& op:list->ops){
            if(next==draws.size())break;
            if(op.kind==ReplayOp::State){op.run(dev,cb);bound=VK_NULL_HANDLE;continue;}
            for(;next<draws.size()&&draws[next].op==&op;++next){
                const auto& room=draws[next];
                if(!bound){
                    std::shared_lock<std::shared_mutex> r(classLock);
                    const auto variant=dev->marks.variants.find(op.pipeline);
                    if(variant!=dev->marks.variants.end())bound=variant->second.pipeline;
                    if(bound)dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,bound);
                }
                if(!bound)continue;
                dev->CmdSetStencilReference(cb,VK_STENCIL_FACE_FRONT_AND_BACK,uint32_t(op.unlitReceiver?NorthlightUnlitReceiver::Bit:RoomRef[room.level]));
                const auto& d=room.draw;
                if(!d.indexCount)op.run(dev,cb);
                else if(op.indirect.indexed)dev->CmdDrawIndexed(cb,d.indexCount,d.instanceCount,d.firstIndex,d.vertexOffset,d.firstInstance);
                else dev->CmdDraw(cb,d.indexCount,d.instanceCount,d.firstIndex,d.firstInstance);
                out.levels|=op.unlitReceiver?ReceiverUnlit:1u<<room.level;++marked;
            }
            if(op.kind==ReplayOp::Receiver)bound=VK_NULL_HANDLE;   // the next draw can use another pipeline
        }
    }
    dev->CmdEndRenderPass(cb);
    record(cb,fmt("NORTHLIGHT_ROOM_MARKS draws=%u",marked));
    if(evidence()){
        stats.wmoDraws.fetch_add(recorded,std::memory_order_relaxed);
        stats.wmoMarked.fetch_add(marked,std::memory_order_relaxed);stats.marksNow.fetch_add(marked,std::memory_order_relaxed);
    }
    return out;
}
void gone(Device* dev){
    for(const auto& e:dev->marks.variants)dev->DestroyPipeline(dev->handle,e.second.pipeline,nullptr);
    for(const auto& e:dev->marks.resets){if(e.pipeline)dev->DestroyPipeline(dev->handle,e.pipeline,nullptr);dev->DestroyRenderPass(dev->handle,e.pass,nullptr);}
}
}   // namespace receivermarks
