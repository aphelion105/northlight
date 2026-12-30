// The client keeps its native encoded attachments. Both HDR modes share images
// between world and presentation commands, ordered by the WSI adapter.
bool layerHdrRequested(){
    std::lock_guard<std::mutex> guard(aoLock);
    return nlvk::hdrAvailable(layerSettings.evidence)&&
        layerSettings.hdr[NorthlightHdrSettingsContract::Enabled]>.5f;
}

bool layerHdrColorSpacePq(){
    std::lock_guard<std::mutex> guard(aoLock);
    constexpr auto HDRColorSpace=NorthlightHdrSettingsContract::ColorSpace;
    return layerSettings.hdr[HDRColorSpace]>.5f;
}

VkRenderPass skyEmissionPass(Device* dev){
    std::lock_guard<std::mutex> guard(hostLock);
    return hostRenderPass(dev,VK_FORMAT_R16G16B16A16_SFLOAT,VK_ATTACHMENT_LOAD_OP_CLEAR,
        VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
float skyAuroraGain(){
    std::lock_guard<std::mutex> guard(aoLock);
    return NorthlightAuroraSource::hdrGain(NorthlightHdrPipeline::Controls(layerSettings.hdr).legacyExpansion);
}
void boostSceneEmitters(NorthlightLocalLightSelection::Selection& lamps){
    if(!lamps.count)return;
    std::lock_guard<std::mutex> guard(aoLock);
    NorthlightLocalLightSelection::EmitterLighting(layerSettings.hdr[NorthlightHdrSettingsContract::LightBoost]).apply(lamps);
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
    float rows[11][4]{};
    StockHdrRecording pending{};
    bool replaceDome=false;
    StockHdrImages* working=nullptr;
    const HostTarget *opaque=nullptr,*material=nullptr,*coverage=nullptr,*water=nullptr,*reference=nullptr;

    const HostTarget* target(const char* name,unsigned w,unsigned h){
        std::lock_guard<std::mutex> guard(hostLock);
        return hostTarget(dev,f,name,w,h,Format);
    }
    bool draw(const char* name,nlvk::WorldLightingShader shader,const HostTarget* out,
              const HostTarget& scene,const HostTarget* aux=nullptr,const HostTarget* extra=nullptr,bool depth=false){
        namespace slot=nlvk::worldlighting::hdr;
        if(!out)return false;
        HostPass pass;
        pass.name=name;pass.code=shader.code;pass.bytes=shader.bytes;pass.target=out;
        pass.rows=rows;pass.rowCount=8;
        pass.textures[slot::HdrScene]={scene.view,true};
        if(depth)pass.textures[slot::HdrAux]={f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        else pass.textures[slot::HdrAux]={(aux?aux:&scene)->view};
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
        const HostTarget* encoded=&scene;
        if(!working&&opaque&&coverage&&water){
            const auto* native=target("hdr native",scene.w,scene.h);
            if(native&&resolve(scene,*opaque,native,water,coverage,true))encoded=native;
        }
        const auto* stats=expansion>0?measure(*encoded,true):nullptr;
        const bool protect=stats&&f.depth;
        decodeRows(rows[2],rows[7],stats?expansion:0,scene.w,scene.h,0,1,false,protect);
        return draw("hdr decode",nlvk::hdrDecodeWorld(),out,*encoded,nullptr,stats,protect);
    }
    bool resolve(const HostTarget& scene,const HostTarget& light,const HostTarget* out,
                 const HostTarget* names=nullptr,const HostTarget* emitters=nullptr,bool native=false,
                 VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,bool prepare=false,
                 const HostTarget* sky=nullptr,const HostTarget* layers=nullptr){
        HostPass p;
        p.name=native?"hdr native colour":out?"hdr restore light":"hdr stock colour";
        p.code=stock_hdr_resolve_frag_spv;p.bytes=sizeof stock_hdr_resolve_frag_spv;p.target=out;
        p.textures[0]={scene.view,false,layout};
        p.textures[1]={light.view,false,light.view==scene.view?layout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        p.textures[2]=names?HostTexture{names->view}:p.textures[0];
        p.textures[3]=emitters?HostTexture{emitters->view}:p.textures[0];
        const auto* auxiliary=native?material:reference;
        p.textures[4]=auxiliary?HostTexture{auxiliary->view}:p.textures[0];
        p.textures[5]=sky?HostTexture{sky->view}:p.textures[0];
        p.textures[6]=layers?HostTexture{layers->view}:p.textures[0];
        p.textures[7]=(sky||layers)?HostTexture{f.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}:p.textures[0];
        rows[0][3]=auxiliary?1.f:0.f;
        rows[0][2]=emitters?1.f:0.f;
        rows[0][0]=prepare?(opaque?-2.f:-3.f):native?-1.f:out?1.f:0.f;
        rows[0][1]=!out&&working?2.f:names?1.f:0.f;
        if(prepare&&(sky||layers))rows[0][1]=2.f;
        rows[1][2]=sky?1.f:0.f;
        rows[1][3]=layers?1.f:0.f;
        p.rows=rows;p.rowCount=prepare&&(sky||layers)?(replaceDome?11u:2u):1u;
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
        compact.horizontal(rows[2],w,controls.deband);
        if(!draw("hdr horizontal",nlvk::hdrBloomHorizontal(),x,scene))return nullptr;
        compact.vertical(rows[2],controls.deband);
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
    // The pair is reserved through capture. Its linear image is scratch
    // until the final decode and is consumed here before that overwrite.
    const auto* base=p.working?&p.working->linear:p.target("hdr base",scene.w,scene.h);
    // The early resolve consumed the material replay. Reuse its FP16
    // storage only on the working scene, never on a deferred fallback.
    auto* light=p.working&&p.material?p.material:p.target("hdr lighting",scene.w,scene.h);
    const float expansion=Controls(settings()).legacyExpansion;
    const bool fused=p.working&&expansion<=0;
    if(!light)return nullptr;
    if(fused){
        // Stencil draws can leave pixels untouched. Seed those pixels directly
        // in the destination and eliminate the full-screen HDR base copy.
        if(marks.levels&&p.f.depthStencil&&!p.decode(scene,light,0))return nullptr;
    }else if(!base||!p.decode(scene,base,expansion))return nullptr;
    if(!drawWorldComposite(p.dev,p.cb,p.f,lighting,scene,marks,fog,effect,fused?nullptr:base,light))return nullptr;
    return p.resolve(scene,*light,nullptr)?light:nullptr;
}

bool display(Passes& p,const HostTarget& proxy,float displayPeak,const StockHdrRecording& record,
             const HdrCalibrationBatch* calibration=nullptr);

bool registerWrite(Passes& p,StockHdrRecording& record){
    record.generation=p.dev->hdrWsi.generation.load();
    {
        std::lock_guard<std::mutex> guard(replayLock);
        const auto owner=p.dev->waterCommandPools.find(p.cb);
        if(owner==p.dev->waterCommandPools.end())return false;
        record.pool=owner->second;
    }
    auto& hdr=p.dev->hdrWorld;
    {
        // Register the potential write before the first copy. Even a failed
        // resolve must wait for the last reader and invalidate stale content.
        std::lock_guard<std::mutex> guard(hdr.lock);
        hdr.recordings.insert_or_assign(p.cb,record);
        hdr.used.store(true,std::memory_order_release);
    }
    return true;
}

// The original game keeps its UNORM target and its native UI. Northlight
// effects run against a single encoded FP16 scene. A prepared copy returns
// the visible colour to the client without changing any client attachment.
struct Scene {
    Passes& p;
    const ReplayList* repairedAurora=nullptr;
    HostSceneScope route;
    HostPass restore;
    HostDrawState prepared{};
    bool skyEmission(const OpenPass& pass,const HostTarget& scratch){
        const auto rp=skyEmissionPass(p.dev);
        if(!rp)return false;
        VkFramebuffer fb{};
        {
            std::lock_guard<std::mutex> guard(hostLock);
            fb=hostFramebuffer(p.dev,p.f,rp,{scratch.view},scratch.w,scratch.h);
        }
        if(!fb)return false;
        HostStage timing(p.dev,p.cb,"sky emission",nlvk::Family::Sky);
        VkClearValue black{};
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass=rp;info.framebuffer=fb;info.renderArea={{0,0},{scratch.w,scratch.h}};
        info.clearValueCount=1;info.pClearValues=&black;
        p.dev->CmdBeginRenderPass(p.cb,&info,VK_SUBPASS_CONTENTS_INLINE);
        unsigned draws=0;
        for(auto secondary:pass.secondaries){
            const ReplayList* list=nullptr;
            {
                std::lock_guard<std::mutex> guard(replayLock);
                auto found=p.dev->replayLists.find(secondary);
                if(found!=p.dev->replayLists.end())list=found->second.get();
            }
            if(!list||list->broken||!list->active||!list->skyEmitterDraws)continue;
            unsigned remaining=list->skyEmitterDraws;
            for(const auto& op:list->ops){
                if(op.kind==ReplayOp::State)op.run(p.dev,p.cb);
                if(op.kind!=ReplayOp::SkyEmission)continue;
                op.run(p.dev,p.cb);++draws;
                if(!--remaining)break;
            }
        }
        // The game replay admits at most one repaired ribbon. Keep it
        // after the native draws and bind the very same mask and records.
        if(repairedAurora){
            const auto& current=repairedAurora->aurora;
            for(size_t i=0;i<current.lateStateEnd;++i){
                const auto& op=repairedAurora->ops[i];
                if(op.kind==ReplayOp::State)op.run(p.dev,p.cb);
            }
            emitSkyLight(p.dev,p.cb,ribbonScreen(current.late),lateAuroraDraw(current.lateCall));
            ++draws;
        }
        p.dev->CmdEndRenderPass(p.cb);
        if(draws&&!p.dev->hdrSkyLogged.exchange(true))logf("HDR sky emission draws=%u",draws);
        return draws!=0;
    }
    void begin(bool emitters,const OpenPass& pass,bool skyDraws,const HostTarget* layers,
               const nlvk::FrameState& state,const nlvk::SkyFrame* dome){
        const auto& w=p.f.world;
        auto* pair=images(p.dev,w.key.w,w.key.h,Format);
        if(!pair)return;
        restore.name="hdr client colour";
        restore.code=effect_copy_frag_spv;restore.bytes=sizeof effect_copy_frag_spv;
        restore.textures[0]={pair->reference.view};
        {
            std::lock_guard<std::mutex> guard(hostLock);
            if(!hostPrepareDraw(p.dev,p.f,restore,prepared))return;
        }
        if(!registerWrite(p,p.pending))return;
        // The linear world is not needed until relighting. Reuse its image
        // here and consume it in the existing scene resolve, before any write.
        const bool sky=(skyDraws||repairedAurora)&&p.coverage&&p.water&&skyEmission(pass,pair->linear);
        if((p.opaque||emitters||sky||dome)&&p.coverage&&p.water){
            // Replacing a transmission-only background after emission would
            // erase all the starlight. Fold the gradient into the same draw.
            if(dome&&layers){
                p.replaceDome=true;
                p.rows[1][0]=state.projection.px;p.rows[1][1]=state.projection.py;
                std::memcpy(&p.rows[2],state.inverseView,3*sizeof(p.rows[2]));
                for(unsigned i=0;i<6;++i)std::copy_n(dome->environment.sky.color[i],3,p.rows[5+i]);
            }
            HostTarget stock;
            stock.image=w.colorImage;stock.view=w.key.color;stock.format=w.colorFormat;
            stock.w=w.key.w;stock.h=w.key.h;
            const auto layout=w.colorLayout==VK_IMAGE_LAYOUT_GENERAL?w.colorLayout:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            hostColorReadBarrier(p.dev,p.cb,w,layout,true);
            const bool ok=p.resolve(stock,p.opaque?*p.opaque:stock,&pair->reference,p.water,p.coverage,true,layout,true,
                sky?&pair->linear:nullptr,sky||p.replaceDome?layers:nullptr);
            hostColorReadBarrier(p.dev,p.cb,w,layout,false);
            if(!ok)return;
        }else if(!hostSceneCopy(p.dev,p.cb,p.f,nlvk::Family::Hdr,"","hdr float scene",&pair->reference))return;
        p.working=pair;
        route.enter(p.f,pair->reference);
    }
    void finish(){
        if(!route.frame)return;
        route.leave();
        HostStage timing(p.dev,p.cb,restore.name,nlvk::Family::Hdr);
        hostRecordDraw(p.dev,p.cb,p.f,restore,prepared);
    }
    ~Scene(){finish();}
};

void capture(Passes& p,const nlvk::FrameState& state,const float nightAmbient[3],const HostTarget* lighting,
             const HostTarget* restoredNames,const HostTarget* emitters){
    const auto& w=p.f.world;
    auto* pair=p.working?p.working:images(p.dev,w.key.w,w.key.h,w.colorFormat);
    if(!pair)return;
    // Keep the generation observed before the first write even if WSI
    // has been recreated while recording the remaining world passes.
    StockHdrRecording record=std::move(p.pending);
    if(!p.working&&!registerWrite(p,record))return;
    auto& hdr=p.dev->hdrWorld;
    if(!p.working&&!hostSceneCopy(p.dev,p.cb,p.f,nlvk::Family::Hdr,"","hdr before interface",&pair->reference))return;
    const bool relit=lighting!=nullptr&&!p.reference;
    if(p.working){
        // The entire post stack has already acted on the encoded FP16 scene.
        // Expansion was consumed at the lighting boundary, if one ran.
        if(!p.decode(pair->reference,&pair->linear,relit?0.f:Controls(settings()).legacyExpansion))return;
    }else if(!lighting&&emitters){
        lighting=p.target("hdr base",pair->reference.w,pair->reference.h);
        if(!lighting||!p.decode(pair->reference,lighting,Controls(settings()).legacyExpansion))return;
    }
    if(!p.working&&lighting){
        if(!p.resolve(pair->reference,*lighting,&pair->linear,restoredNames,emitters))return;
    }else if(!p.working&&!p.decode(pair->reference,&pair->linear,Controls(settings()).legacyExpansion))return;

    record.images=pair;
    if(state.camera)record.camera.accept({state.map,state.position[0],state.position[1],state.position[2]});
    if(state.sky)record.reference=NorthlightNightFloor::exposureReference(state.ambient,nightAmbient);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // The test has no WSI. Present directly into its readable UNORM colour,
    // with a manual EV that fits several units of radiance into [0,1].
    if(getenv("NORTHLIGHT_TEST_HDR_LIGHTING")){
        const bool ok=display(p,pair->reference,layerHdrPeak(p.dev),record);
        logf("HDR fixture linearLighting=%d output=%d",int(relit),int(ok));
    }
#endif
    std::lock_guard<std::mutex> guard(hdr.lock);
    hdr.recordings.insert_or_assign(p.cb,std::move(record));
    if(!hdr.logged){
        hdr.logged=true;
        logf("HDR stock world %ux%u linearLighting=%d storage=%s",w.key.w,w.key.h,int(relit),p.working?"fp16":"legacy");
    }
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
VkResult submit(Device* dev,VkQueue queue,uint32_t count,const Submit* batches,EffectCpuScope& cpu,Call&& driver){
    const auto call=[&](uint32_t n,const Submit* batch){
        cpu.pause();
        const VkResult result=driver(n,batch);
        cpu.resume();
        return result;
    };
    auto& hdr=dev->hdrWorld;
    if(!hdr.used.load(std::memory_order_relaxed))return call(count,batches);
    const nlvk::CpuFamilyScope scope(nlvk::Family::Hdr,"HDR world submission");
    StockHdrRecording last;
    bool writes=false;
    {
        std::lock_guard<std::mutex> guard(hdr.lock);
        const auto visit=[&](VkCommandBuffer cb){
            auto i=hdr.recordings.find(cb);
            if(i!=hdr.recordings.end()){last=i->second;writes=true;}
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
    if(!writes)return call(count,batches);
    auto& wsi=dev->hdrWsi;
    HdrWsiTurn order(wsi,true);
    cpu.pause();
    const VkResult waited=hdrWsiWait(dev,queue);
    cpu.resume();
    if(waited!=VK_SUCCESS)return waited;
    // Append a signal batch to the same submission. Leave the client's
    // semaphore arrays, pNext chains, protected batches and fence intact.
    // The usual single-queue device has no timeline and takes the direct path.
    const auto publish=[&]{
        if(!order.active)return call(count,batches);
        const auto timeline=wsi.timeline.load();
        const uint64_t value=wsi.lastUse+1;
        std::array<Submit,8> local;
        std::vector<Submit> many;
        if(count>=local.size())many.resize(size_t(count)+1);
        auto* all=many.empty()?local.data():many.data();
        std::copy_n(batches,count,all);
        auto& signal=all[count];
        VkTimelineSemaphoreSubmitInfo point{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkSemaphoreSubmitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        if constexpr(std::is_same_v<Submit,VkSubmitInfo>){
            point.signalSemaphoreValueCount=1;
            point.pSignalSemaphoreValues=&value;
            signal={VK_STRUCTURE_TYPE_SUBMIT_INFO,&point};
            signal.signalSemaphoreCount=1;
            signal.pSignalSemaphores=&timeline;
        }else{
            info.semaphore=timeline;
            info.value=value;
            info.stageMask=VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            signal={VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            signal.signalSemaphoreInfoCount=1;
            signal.pSignalSemaphoreInfos=&info;
        }
        const auto result=call(count+1,all);
        if(result==VK_SUCCESS){
            wsi.lastQueue=queue;
            wsi.lastUse=value;
        }
        return result;
    };
    const VkResult result=publish();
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
    const bool ready=adaptation(controls,float(now-hdr.updated)*.001f,view.reference,hdr.updated!=0&&hdr.exposureGeneration==record.generation,
                                hdr.previous.cut(view),p.rows[3],p.rows[4]);
    if(!p.draw("hdr adapt",nlvk::hdrAdapt(),next,*stats,ready?&hdr.exposure[hdr.index]:stats))return nullptr;
    hdr.pending=now;
    return next;
}
bool display(Passes& p,const HostTarget& proxy,float displayPeak,const StockHdrRecording& record,
             const HdrCalibrationBatch* calibration){
    auto& hdr=p.dev->hdrWorld;
    const auto values=settings();
    const Controls controls(values);
    const auto output=NorthlightHdrSettingsContract::outputNits(values,displayPeak);
    const HostTarget* graded=nullptr;
    bool bloomSampled=false;
    if(record.images)hdr.pending=0;
    if(controls.requested&&record.images){
        const auto& scene=record.images->linear;
        const auto* ev=stockhdr::adapt(p,controls,record);
        NorthlightBloom::Layout halo;
        const auto* glow=p.bloom(scene,controls,halo);
        presentation(controls,output,ev!=nullptr,glow!=nullptr,halo,scene.w,scene.h,p.rows);
        const auto* world=p.target("hdr graded",proxy.w,proxy.h);
        if(p.draw("hdr grade",nlvk::hdrWorldLinearOnly(),world,scene,ev,glow)){
            graded=world;bloomSampled=glow!=nullptr;
        }
    }
    if(record.images&&!graded)hdr.pending=0;
    HostPass pass;
    // Use this swapchain's actual target. A pending setting or an scRGB
    // fallback must not change the transfer of an already-created chain.
    const bool pq=NorthlightVulkanHdr::packed(p.f.world.colorFormat);
    pass.name=pq?"hdr HDR10 output":"hdr scRGB output";
    pass.code=stock_hdr_output_frag_spv;pass.bytes=sizeof stock_hdr_output_frag_spv;
    pass.textures[0]={proxy.view};pass.textures[1]={graded?record.images->reference.view:proxy.view,true};
    pass.textures[2]={graded?graded->view:proxy.view};
    float displayRows[1+2*std::extent_v<decltype(HdrCalibrationBatch::patches)>][4];
    displayRows[0][0]=controls.requested?scRgb(output.uiWhite):1.f;
    displayRows[0][1]=graded?1.f:0.f;
    displayRows[0][2]=pq?1.f:0.f;
    const unsigned patches=calibration?calibration->count:0;
    displayRows[0][3]=float(patches);
    for(unsigned i=0;i<patches;++i){
        std::copy_n(calibration->patches[i].rect,4,displayRows[1+2*i]);
        std::copy_n(calibration->patches[i].colour,4,displayRows[2+2*i]);
    }
    pass.rows=displayRows;pass.rowCount=1+2*patches;
    const bool drawn=hostDraw(p.dev,p.cb,p.f,pass,nlvk::Family::Hdr);
    if(drawn&&bloomSampled&&!p.dev->hdrBloomLogged.exchange(true))logf("HDR world bloom active");
    return drawn;
}
} // namespace stockhdr

bool recordHdrOutput(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& proxy,float displayPeak,uint64_t generation,
                     const HdrCalibrationBatch* calibration){
    StockHdrRecording record;
    {
        std::lock_guard<std::mutex> guard(dev->hdrWorld.lock);
        // A retired chain may still present its own SDR proxy while the new
        // chain owns a world capture. It cannot consume that capture or EV.
        if(generation==dev->hdrWsi.generation.load()){
            dev->hdrWorld.pending=0;
            if(generation==dev->hdrWorld.submitted.generation)record=dev->hdrWorld.submitted;
        }
    }
    stockhdr::Passes p{dev,cb,frame};
    return stockhdr::display(p,proxy,displayPeak,record,calibration);
}

void stockHdrPresentEnded(Device* dev,VkResult result,uint64_t generation){
    auto& hdr=dev->hdrWorld;
    if(!hdr.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> guard(hdr.lock);
    if(generation!=dev->hdrWsi.generation.load())return;
    if(hdr.pending&&hdr.submitted.generation==generation&&(result==VK_SUCCESS||result==VK_SUBOPTIMAL_KHR)){
        hdr.exposureGeneration=generation;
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
