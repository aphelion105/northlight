// Exact primary/secondary draw identity for the stock TalkToMe materials.
// Cull inputs are kept only for this recording. The native indirect command
// still determines actual visibility and instance order on the GPU.
struct QuestCullInput {
    VkBuffer input=VK_NULL_HANDLE;
    VkDeviceSize offset=0,range=0;
    std::unordered_map<uint64_t,std::vector<VkDrawIndexedIndirectCommand>> candidates;
};

namespace quest {
using namespace NorthlightQuestMarker;
using Command=VkDrawIndexedIndirectCommand;
constexpr uint32_t MaxCommands=32;

bool coherent(Device* dev,VkBuffer buffer){
    const auto b=dev->buffers.find(buffer);
    if(b==dev->buffers.end())return false;
    const auto memory=dev->memories.find(b->second.memory);
    return memory!=dev->memories.end()&&(memory->second.flags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
}

// A mixed batch must keep the original shader and blend. Never infer every
// instance from the first draw. Caller holds objectLock.
unsigned commands(Device* dev,ReplayList& list,const ReplayIndirect& call,Command* out){
    if(!call.indexed||!call.max||call.max>MaxCommands)return 0;
    uint32_t count=0;
    if((call.count&&!coherent(dev,call.count))||!readIndirectCount(dev,call,count))return 0;
    if(count){
        if(!coherent(dev,call.args))return 0;
        const auto stride=call.stride?call.stride:sizeof(Command);
        if(stride<sizeof(Command)||stride>4096)return 0;
        const auto* data=bufferBytes(dev,call.args,call.argsOffset,(count-1)*stride+sizeof(Command));
        if(!data)return 0;
        for(uint32_t i=0;i<count;++i){
            std::memcpy(&out[i],data+i*stride,sizeof(Command));
            if(!possibleCount(out[i].indexCount))return 0;
        }
        return count;
    }
    const SetBinding *items=nullptr,*args=nullptr,*counts=nullptr;
    uint32_t limit=0;
    uint64_t key=0;
    if(!cullBindings(dev,call,items,args,counts)||!coherent(dev,items->buffer)||
       !cullOutputSlot(call,*args,*counts,key,limit)||limit!=call.max)return 0;
    auto& seen=list.questCull;
    if(!seen||items->buffer!=seen->input||items->offset!=seen->offset||items->range!=seen->range){
        seen=std::make_shared<QuestCullInput>();
        seen->input=items->buffer;seen->offset=items->offset;seen->range=items->range;
        // Older inputs follow this frame. Once a slot contains a different
        // draw, no later item may fill a hole in the proven prefix.
        std::bitset<65536> stopped;
        constexpr unsigned stride=64,pageSize=64;
        static_assert(sizeof(CulledDraws::Draw)<=stride);
        const auto size=unsigned(std::min<VkDeviceSize>(seen->range/stride,8192));
        alignas(64) unsigned char page[pageSize*stride];
        for(unsigned base=0;base<size;base+=pageSize){
            const auto take=std::min(pageSize,size-base);
            const auto* data=actorBinding(dev,*items,base*stride,take*stride);
            if(!data)break;
            NorthlightMappedRead::copy(page,data,take*stride);
            for(unsigned i=0;i<take;++i){
                CulledDraws::Draw draw;std::memcpy(&draw,page+i*stride,sizeof draw);
                if(draw.countSlot>=stopped.size()||stopped[draw.countSlot])continue;
                if(draw.instances!=1||!possibleCount(draw.indices)){
                    stopped.set(draw.countSlot);
                    continue;
                }
                const auto slot=(uint64_t(draw.countSlot)<<32)|draw.commandBase;
                auto& group=seen->candidates[slot];
                if(group.size()>=MaxCommands)continue;
                group.push_back({draw.indices,draw.instances,draw.firstIndex,draw.vertexOffset,draw.firstInstance});
            }
        }
    }
    const auto group=seen->candidates.find(key);
    if(group==seen->candidates.end()||group->second.size()<limit)return 0;
    std::copy_n(group->second.data(),limit,out);
    return limit;
}

unsigned identify(Device* dev,std::unique_lock<std::mutex>& lock,const QuestPipeline& pipe,
                  const Command& draw,const blobshadow::Bind& bound,const menugeom::Bound& buffers){
    if(!possibleCount(draw.indexCount)||draw.instanceCount!=1)return None;
    const auto source=stockSampledImage(dev,bound,draw.firstInstance,0,pipe.translated);
    const auto& images=dev->skyTextures.images;
    const auto it=images.find(source);
    if(it==images.end()||!it->second.questArt)return None;
    const auto& art=it->second;
    const NorthlightTextureIdentity::Identity image{art.emissionHash,0,art.emissionFormat,art.emissionWidth,art.emissionHeight};
    const auto eligible=[&](const Proof& proof){
        return proof.count==draw.indexCount&&texture(proof,image)&&blendMatches(proof.blend,pipe.blend);
    };
    if(std::none_of(std::begin(proofs),std::end(proofs),eligible))return None;

    // Some client builds use a pooled, rebased index buffer. Hash only this
    // batch, never the entire pool. A readable mismatch is final.
    if(buffers.indexType==VK_INDEX_TYPE_UINT16&&coherent(dev,buffers.index)){
        const auto offset=VkDeviceSize(draw.firstIndex)*2;
        uint64_t indices=0;
        if(buffers.indexOffset<=UINT64_MAX-offset&&readUpload(lock,dev,buffers.index,
            buffers.indexOffset+offset,draw.indexCount*2,[&](auto* bytes){indices=hashIndices(bytes,draw.indexCount);})){
            for(const auto& proof:proofs)if(eligible(proof)&&proof.indices==indices)return proof.tone;
            return None;
        }
    }
    // With a device-only index buffer require the exact position stream
    // and section range, just as the D3D11 uploader does.
    const auto& pos=pipe.position;
    const auto vb=buffers.vertex[pos.binding];
    if(draw.vertexOffset<0||!coherent(dev,vb))return None;
    const auto at=VkDeviceSize(draw.vertexOffset)*pos.stride+unsigned(pos.offset);
    if(buffers.vertexOffset[pos.binding]>UINT64_MAX-at)return None;
    for(const auto& proof:proofs){
        if(!eligible(proof)||proof.first!=draw.firstIndex)continue;
        uint64_t mesh=0;
        if(readUpload(lock,dev,vb,buffers.vertexOffset[pos.binding]+at,(proof.vertices-1)*pos.stride+12,
            [&](auto* bytes){mesh=hashPositions(bytes,pos.stride,proof.vertices);})&&mesh==proof.mesh)return proof.tone;
    }
    return None;
}

VkPipeline prepare(Device* dev,VkCommandBuffer cb,ReplayList& list,const Command& direct,const ReplayIndirect& indirect,unsigned& tone){
    const auto& viewport=list.aurora.viewport;
    if(!list.active||list.broken||list.activeQueries||!list.inheritedPass||
       !nlvk::sceneViewport(viewport))return VK_NULL_HANDLE;
    const auto& buffers=menugeom::bound;
    if(buffers.cb!=cb||!buffers.index)return VK_NULL_HANDLE;
    std::shared_ptr<QuestPipeline> entry;
    {
        std::shared_lock<std::shared_mutex> guard(classLock);
        const auto it=dev->questPipelines.find(boundEffectPipeline);
        if(it==dev->questPipelines.end())return VK_NULL_HANDLE;
        entry=it->second;
    }
    if(entry->dynamicTopology&&list.dynamicTopology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)return VK_NULL_HANDLE;
    const auto& bound=blobshadow::bind(dev,cb);
    if(bound.cb!=cb||!bound.pipeline)return VK_NULL_HANDLE;
    {
        std::unique_lock<std::mutex> lock(objectLock);
        // A secondary may leave its framebuffer unspecified. Still require
        // a learned world pass, compatible subpass contract and exact extent.
        if(!std::any_of(dev->worldPasses.begin(),dev->worldPasses.end(),[&](const auto& pair){
            const auto [rp,handle]=pair.first;
            if((list.inheritedFramebuffer&&handle!=list.inheritedFramebuffer)||
               !compatibleScenePassLocked(dev,rp,list.inheritedPass))return false;
            const auto fb=dev->framebuffers.find(handle);
            return fb!=dev->framebuffers.end()&&nlvk::sceneViewport(viewport,fb->second.width,fb->second.height);
        }))return VK_NULL_HANDLE;
        Command draws[MaxCommands];draws[0]=direct;
        const auto n=indirect.args?commands(dev,list,indirect,draws):1u;
        if(!n)return VK_NULL_HANDLE;
        for(unsigned i=0;i<n;++i){
            const auto id=identify(dev,lock,*entry,draws[i],bound,buffers);
            if(!id||(i&&tone!=id))return VK_NULL_HANDLE;
            tone=id;
        }
    }
    return questPipeline(dev,boundEffectPipeline,*entry,tone);
}
}

template<class Draw> bool questMarkerDraw(Device* dev,VkCommandBuffer cb,const VkDrawIndexedIndirectCommand& direct,
                                          const ReplayIndirect& indirect,const Draw& draw){
    if(!questMarkersWanted.load(std::memory_order_relaxed)||boundCb!=cb||
       !dev->skyTextures.questArtSeen.load(std::memory_order_relaxed)||
       (!indirect.args&&!NorthlightQuestMarker::possibleCount(direct.indexCount)))return false;
    auto* list=replayOf(cb);
    if(!list)return false;
    unsigned tone=0;
    VkPipeline variant=VK_NULL_HANDLE;
    try{
        variant=quest::prepare(dev,cb,*list,direct,indirect,tone);
        if(!variant)return false;
        list->ops.push_back({ReplayOp::SceneDraw,boundEffectPipeline,draw});
    }catch(const std::bad_alloc&){return false;}
    auto& op=list->ops.back();
    op.usesDrawPipeline=true;op.nameDraw=true;op.nameViewport=list->aurora.viewport;
    ++list->nameDraws;++list->sceneDraws;
    dev->CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,variant);
    draw(dev,cb);
    restoreEffectBind(dev,cb,boundEffectPipeline);
    if(!(dev->questReported.fetch_or(1u<<tone)&(1u<<tone)))
        logf("QUESTMARKER active tone=%u indirect=%u",tone,unsigned(indirect.args!=VK_NULL_HANDLE));
    return true;
}
