// The client keeps its native encoded attachments. Only scRGB shares images
// between world and presentation commands, ordered by the WSI adapter.
bool layerHdrRequested(){
    std::lock_guard<std::mutex> guard(aoLock);
    return nlvk::familyOn(nlvk::Family::Hdr,layerSettings.evidence)&&
        layerSettings.hdr[NorthlightHdrSettingsContract::Enabled]>.5f;
}

namespace stockhdr {
using namespace NorthlightHdrPipeline;
constexpr auto Format=VK_FORMAT_R16G16B16A16_SFLOAT;

Values settings(){
    std::lock_guard<std::mutex> guard(aoLock);
    return layerSettings.hdr;
}

struct Passes {
    Device* dev;
    VkCommandBuffer cb;
    HostFrame& f;
    float rows[8][4]{};

    const HostTarget* target(const char* name,unsigned w,unsigned h){
        std::lock_guard<std::mutex> guard(hostLock);
        return hostTarget(dev,f,name,w,h,Format);
    }
    bool draw(const char* name,nlvk::WorldLightingShader shader,const HostTarget* out,
              const HostTarget& scene,const HostTarget* aux=nullptr,const HostTarget* extra=nullptr){
        namespace slot=nlvk::worldlighting::hdr;
        if(!out)return false;
        HostPass pass;
        pass.name=name;pass.code=shader.code;pass.bytes=shader.bytes;pass.target=out;
        pass.rows=rows;pass.rowCount=8;
        pass.textures[slot::HdrScene]={scene.view,true};
        pass.textures[slot::HdrAux]={(aux?aux:&scene)->view};
        pass.textures[slot::HdrExtra]={(extra?extra:&scene)->view,true};
        return hostDraw(dev,cb,f,pass,nlvk::Family::Hdr);
    }
    const HostTarget* measure(const HostTarget& input,bool encoded){
        const char* names[]={"hdr meter","hdr reduced","hdr statistics"};
        const char* legacy[]={"hdr meter","hdr reduce","hdr statistics"};
        const char* exposure[]={"hdr exposure meter","hdr exposure reduce","hdr exposure statistics"};
        const auto* source=&input;
        const bool ok=meterScene(rows[2],encoded,[&](unsigned stage,unsigned side){
            auto* out=target(names[stage],side,side);
            if(!draw(encoded?legacy[stage]:exposure[stage],stage?nlvk::hdrReduceLinear():nlvk::hdrMeter(),out,*source))return false;
            source=out;
            return true;
        });
        return ok?source:nullptr;
    }
    bool decode(const HostTarget& scene,const HostTarget* out,float expansion){
        const auto* stats=expansion>0?measure(scene,true):nullptr;
        decodeRows(rows[2],rows[7],stats?expansion:0,scene.w,scene.h);
        return draw("hdr decode",nlvk::hdrDecodeWorld(),out,scene,nullptr,stats);
    }
    bool resolve(const HostTarget& scene,const HostTarget& light,const HostTarget* out,const HostTarget* names=nullptr){
        HostPass p;
        p.name=out?"hdr restore light":"hdr stock colour";
        p.code=stock_hdr_resolve_frag_spv;p.bytes=sizeof stock_hdr_resolve_frag_spv;p.target=out;
        p.textures[0]={scene.view};p.textures[1]={light.view};
        p.textures[2]={names?names->view:scene.view};
        rows[0][0]=out?1.f:0.f;rows[0][1]=names?1.f:0.f;p.rows=rows;p.rowCount=1;
        return hostDraw(dev,cb,f,p,nlvk::Family::Hdr);
    }
    const HostTarget* bloom(const HostTarget& scene,const Controls& controls,NorthlightBloom::Layout& halo){
        if(controls.bloom<=0)return nullptr;
        const auto w=scene.w,h=scene.h;
        if(NorthlightBloom::useWide(controls.bloom,controls.wideBloom)){
            const auto layout=NorthlightBloom::Layout::reduced(w,h);
            const auto [sw,sh]=layout;
            auto* x=target("hdr wide horizontal",sw,h);
            auto* y=target("hdr wide vertical",sw,sh);
            auto* glow=target("hdr wide resolve",sw,sh);
            layout.reduction(rows[2],w,h);
            if(draw("hdr wide horizontal",nlvk::hdrBloomWideHorizontal(),x,scene)&&
               draw("hdr wide vertical",nlvk::hdrBloomWideVertical(),y,*x)){
                layout.resolve(rows[2]);
                if(draw("hdr wide resolve",nlvk::hdrBloomWideResolve(),glow,*y)){halo=layout;return glow;}
            }
        }
        const auto compact=NorthlightBloom::Layout::compact(w,h);
        const auto [bw,bh]=compact;
        auto* x=target("hdr horizontal",bw,bh);
        auto* y=target("hdr vertical",bw,bh);
        compact.horizontal(rows[2],w);
        if(!draw("hdr horizontal",nlvk::hdrBloomHorizontal(),x,scene))return nullptr;
        compact.vertical(rows[2]);
        return draw("hdr vertical",nlvk::hdrBloomVertical(),y,*x)?y:nullptr;
    }
};

// The image pair is never owned by an app command buffer. Render-pass
// dependencies order successive writes and present reads on the same queue.
// Keep old extents alive while framebuffers and descriptor sets refer to them.
StockHdrImages* images(Device* dev,unsigned w,unsigned h,VkFormat format){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& sizes=dev->hdrWorld.sizes;
    for(auto& pair:sizes)
        if(pair.reference.w==w&&pair.reference.h==h&&pair.reference.format==format)return &pair;
    auto& pair=sizes.emplace_back();
    if(hostDeviceTarget(dev,pair.reference,w,h,format)&&hostDeviceTarget(dev,pair.linear,w,h,Format))return &pair;
    hostFreeImage(dev,pair.reference);hostFreeImage(dev,pair.linear);
    sizes.pop_back();
    return nullptr;
}

const HostTarget* composite(Passes& p,const WorldLightingFrame& lighting,const HostTarget& scene,
                            const ReceiverFrame& marks,const nlvk::Fog& fog,const HostTarget* effect){
    auto* base=p.target("hdr base",scene.w,scene.h);
    auto* light=p.target("hdr lighting",scene.w,scene.h);
    if(!base||!light||!p.decode(scene,base,Controls(settings()).legacyExpansion))return nullptr;
    if(!drawWorldComposite(p.dev,p.cb,p.f,lighting,scene,marks,fog,effect,base,light))return nullptr;
    return p.resolve(scene,*light,nullptr)?light:nullptr;
}

bool display(Passes& p,const HostTarget& proxy,float displayPeak,const StockHdrRecording& record);

void capture(Passes& p,const nlvk::FrameState& state,const float nightAmbient[3],const HostTarget* lighting,
             const HostTarget* restoredNames){
    const auto& w=p.f.world;
    auto* pair=images(p.dev,w.key.w,w.key.h,w.colorFormat);
    if(!pair||!hostSceneCopy(p.dev,p.cb,p.f,nlvk::Family::Hdr,"","hdr before interface",&pair->reference))return;
    if(lighting){
        if(!p.resolve(pair->reference,*lighting,&pair->linear,restoredNames))return;
    }else if(!p.decode(pair->reference,&pair->linear,Controls(settings()).legacyExpansion))return;

    StockHdrRecording record;
    record.images=pair;
    if(state.camera)record.camera.accept({state.map,state.position[0],state.position[1],state.position[2]});
    if(state.sky)record.reference=NorthlightNightFloor::exposureReference(state.ambient,nightAmbient);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The test has no WSI. Present directly into its readable UNORM colour,
    // with a manual EV that fits several units of radiance into [0,1].
    if(getenv("NORTHLIGHT_TEST_HDR_LIGHTING")){
        const bool ok=display(p,pair->reference,layerHdrPeak(p.dev),record);
        logf("HDR fixture linearLighting=%d output=%d",int(lighting!=nullptr),int(ok));
    }
#endif
    {
        std::lock_guard<std::mutex> guard(replayLock);
        const auto owner=p.dev->waterCommandPools.find(p.cb);
        if(owner==p.dev->waterCommandPools.end())return;
        record.pool=owner->second;
    }
    auto& hdr=p.dev->hdrWorld;
    std::lock_guard<std::mutex> guard(hdr.lock);
    hdr.recordings.insert_or_assign(p.cb,std::move(record));
    if(!hdr.used.exchange(true))logf("HDR stock world %ux%u linearLighting=%d",w.key.w,w.key.h,int(lighting!=nullptr));
}

void forget(Device* dev,VkCommandPool pool,uint32_t count,const VkCommandBuffer* list){
    auto& hdr=dev->hdrWorld;
    if(!hdr.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> guard(hdr.lock);
    if(list){for(uint32_t i=0;i<count;++i)hdr.recordings.erase(list[i]);}
    else for(auto i=hdr.recordings.begin();i!=hdr.recordings.end();){
        if(i->second.pool==pool)i=hdr.recordings.erase(i);
        else ++i;
    }
}

// Acquire the inter-queue dependency only for a world recording. Publish
// only successful submissions, in command order. Resetting the recording
// later cannot invalidate a previously submitted device image.
template<class Submit,class Call>
VkResult submit(Device* dev,VkQueue queue,uint32_t count,const Submit* batches,Call&& call){
    auto& hdr=dev->hdrWorld;
    if(!hdr.used.load(std::memory_order_relaxed))return call();
    StockHdrRecording last;
    {
        std::lock_guard<std::mutex> guard(hdr.lock);
        const auto visit=[&](VkCommandBuffer cb){
            auto i=hdr.recordings.find(cb);
            if(i!=hdr.recordings.end())last=i->second;
        };
        for(uint32_t i=0;i<count;++i){
            const auto& batch=batches[i];
            if constexpr(std::is_same_v<Submit,VkSubmitInfo>){
                for(uint32_t j=0;j<batch.commandBufferCount;++j)visit(batch.pCommandBuffers[j]);
            }else{
                for(uint32_t j=0;j<batch.commandBufferInfoCount;++j)visit(batch.pCommandBufferInfos[j].commandBuffer);
            }
        }
    }
    if(!last.images)return call();
    HdrWsiTurn order(dev->hdrWsi,true);
    const VkResult waited=hdrWsiWait(dev,queue);
    if(waited!=VK_SUCCESS)return waited;
    const VkResult result=call();
    if(result==VK_SUCCESS){
        std::lock_guard<std::mutex> guard(hdr.lock);
        hdr.submitted=std::move(last);
    }
    return result;
}

const HostTarget* adapt(Passes& p,const Controls& controls,const StockHdrRecording& record){
    auto& hdr=p.dev->hdrWorld;
    const auto& camera=record.camera;
    const View view{camera.map.c_str(),camera.x,camera.y,camera.z,record.reference};
    if(!controls.meterWorld(view.valid()))return nullptr;
    auto* stats=p.measure(record.images->linear,false);
    if(!stats)return nullptr;
    const HostTarget* next;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        next=hostDeviceTarget(p.dev,hdr.exposure[hdr.index^1],1,1,Format);
    }
    const auto now=GetTickCount64();
    const bool ready=adaptation(controls,float(now-hdr.updated)*.001f,view.reference,hdr.updated!=0,
                                hdr.previous.cut(view),p.rows[3],p.rows[4]);
    if(!p.draw("hdr adapt",nlvk::hdrAdapt(),next,*stats,ready?&hdr.exposure[hdr.index]:stats))return nullptr;
    hdr.pending=now;
    return next;
}
bool display(Passes& p,const HostTarget& proxy,float displayPeak,const StockHdrRecording& record){
    auto& hdr=p.dev->hdrWorld;
    const auto values=settings();
    const Controls controls(values);
    const auto output=NorthlightHdrSettingsContract::outputNits(values,displayPeak);
    const HostTarget* graded=nullptr;
    hdr.pending=0;
    if(controls.requested&&record.images){
        const auto& scene=record.images->linear;
        const auto* ev=stockhdr::adapt(p,controls,record);
        NorthlightBloom::Layout halo;
        const auto* glow=p.bloom(scene,controls,halo);
        presentation(controls,output,ev!=nullptr,glow!=nullptr,halo,p.rows);
        const auto* world=p.target("hdr graded",proxy.w,proxy.h);
        if(p.draw("hdr grade",nlvk::hdrWorldLinearOnly(),world,scene,ev,glow))graded=world;
    }
    if(!graded)hdr.pending=0;
    HostPass pass;
    pass.name="hdr scRGB output";pass.code=stock_hdr_output_frag_spv;pass.bytes=sizeof stock_hdr_output_frag_spv;
    pass.textures[0]={proxy.view};pass.textures[1]={graded?record.images->reference.view:proxy.view,true};
    pass.textures[2]={graded?graded->view:proxy.view};
    p.rows[0][0]=controls.requested?scRgb(output.uiWhite):1.f;p.rows[0][1]=graded?1.f:0.f;
    pass.rows=p.rows;pass.rowCount=1;
    return hostDraw(p.dev,p.cb,p.f,pass,nlvk::Family::Hdr);
}
} // namespace stockhdr

bool recordHdrOutput(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& proxy,float displayPeak){
    StockHdrRecording record;
    {
        std::lock_guard<std::mutex> guard(dev->hdrWorld.lock);
        record=dev->hdrWorld.submitted;
    }
    stockhdr::Passes p{dev,cb,frame};
    return stockhdr::display(p,proxy,displayPeak,record);
}

void stockHdrPresentEnded(Device* dev,VkResult result){
    auto& hdr=dev->hdrWorld;
    if(!hdr.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> guard(hdr.lock);
    if(hdr.pending&&(result==VK_SUCCESS||result==VK_SUBOPTIMAL_KHR)){
        hdr.previous=hdr.submitted.camera;
        hdr.index^=1;
        hdr.updated=hdr.pending;
    }else hdr.updated=0;
    hdr.pending=0;
    hdr.submitted={};
}

void stockHdrFree(Device* dev){
    for(auto& pair:dev->hdrWorld.sizes){
        hostFreeImage(dev,pair.reference);hostFreeImage(dev,pair.linear);
    }
    for(auto& target:dev->hdrWorld.exposure)hostFreeImage(dev,target);
}
