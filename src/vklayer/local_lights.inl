// D3D9's local-lighting buffer (src/world/world_local_lighting.h drawDirect), step 7 of the lights-gi plan: the half-resolution
// CurrentLocalLighting image, cleared each frame it is used and filled by scissored additive LocalDirect16 / LocalFlash /
// LocalDirect1 / LocalDirect batches (glint variants where batchReflection picks one) compiled from D3D9's HLSL (world_lighting.h).
// Step 8's WorldComposite reads it.

// The one source that adds a reflection glint (world_local_lighting.h:39-56, direct lamps only; point slots are step 13), -1 for none.
// `gain` is the Materials family's local surface specular (D3D9: foreverCelestial and a valid material palette); 0 until it is wired.
int localReflectedLamp(const NorthlightLocalLightSelection::Selection& lamps,const float* camera,float gain,unsigned budgetLevel){
    if(!(gain>0))return -1;
    int pick=-1;float best=0;
    for(unsigned i=0;i<lamps.count;++i){
        const auto& light=lamps.sources[i];
        if(light.flags&(NorthlightLocalLights::Baked|NorthlightLocalLights::Flash|NorthlightLocalLights::CastShadow))continue;
        const bool moonwell=(light.flags&NorthlightLocalLights::Moonwell)!=0;
        if(!NorthlightLocalLightSelection::glintAllowed(budgetLevel,moonwell))continue;
        float d2=0;
        for(unsigned axis=0;axis<3;++axis){const float delta=light.position[axis]-camera[axis];d2+=delta*delta;}
        const float reach=moonwell?light.attenuationEnd+4.f:30.f;
        const float value=d2<reach*reach?std::max({light.diffuse[0],light.diffuse[1],light.diffuse[2]})/(1+.05f*d2):0.f;
        if(value>best){best=value;pick=int(i);}
    }
    return pick;
}

struct LocalLightingStats {
    unsigned batches=0,wide=0,flash=0,glints=0;
    uint32_t width=0,height=0;
};

// Draws the batches of `lamps` (already without the shadowed lamp of the interim branch). Null when there is nothing to draw or a
// target or pass is unavailable; the frame then has no local-lighting buffer (D3D9: debug==0&&localDirectCount).
const HostTarget* drawLocalLighting(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                                    const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,
                                    const NorthlightLocalLightSelection::Selection& lamps,const WorldLightingFrame& lighting,
                                    LocalLightingStats* statsOut=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    using namespace nlvk::worldlighting::localDirect;
    using Rect=NorthlightLocalLightScissor::Rect;
    constexpr unsigned N=NorthlightLocalLightSelection::DirectBatchSize;
    if(!lamps.count||!lighting.raw||!lighting.baseline||!lighting.normals||!lighting.zero)return nullptr;
    const uint32_t half_w=lighting.raw->w,half_h=lighting.raw->h;
    const HostTarget* local;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        local=hostTarget(dev,frame,"local lighting",half_w,half_h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!local){logf("LOCALLIGHTS target unavailable %ux%u",half_w,half_h);return nullptr;}
    if(!lightHistoryClear(dev,cb,frame,*local))return nullptr;

    // D3D9's per-batch scissor rects (world_atmosphere_frame.inl:113): one per 8-lamp batch, from the same view as the selection.
    const auto view=catalogueLampView(state,frame.world.key.w,frame.world.key.h);
    std::array<Rect,NorthlightLocalLightSelection::Slots/NorthlightLocalLightSelection::FogBatchSize> fogRects;
    std::array<Rect,NorthlightLocalLightSelection::Slots/N> directRects;
    NorthlightLocalLightScissor::pairedBatchRects<NorthlightLocalLightSelection::FogBatchSize>(view,lamps.position,lamps.count,
                                                                                               fogRects.data(),directRects.data());

    // The sun's lighting-pass rows (GridInfo.z, the camera rows) plus the local rows. Material detail is off (c73.x 0, the
    // neutral BumpMaterial); WaterInfo c30.x 0 ignores the cleared WaterMask.
    float rows[166][4];
    std::memcpy(rows,lighting.rows,sizeof rows);
    std::copy_n(state.position,3,rows[15]);rows[15][3]=0.f;
    const float gain=NorthlightLocalLightSelection::lampGains(NorthlightRegionalFog::nightFactor(state.dayFraction)).surface;
    const float sunlitCut=NorthlightLocalLightSelection::sunlitCut(nlvk::lampSunWeight(settings,sky),lighting.shadowed);
    const int reflection=localReflectedLamp(lamps,state.position,0.f,gpuBudgetLevel.load(std::memory_order_relaxed));
    const float reflectionGain=0.f;

    HostStage timing(dev,cb,"local lighting",nlvk::Family::Lights);   // one timing stage for every batch
    HostPass pass;
    pass.target=local;pass.loadTarget=true;pass.rows=rows;pass.rowCount=166;
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,0xf};
    for(auto& texture:pass.textures)texture={lighting.zero->view};   // every declared sampler needs a valid view
    pass.textures[Depth]=lighting.receiverDepth(frame);
    pass.textures[NormalBuffer]={lighting.normals->view};
    pass.textures[BaselineLighting]={lighting.baseline->view};
    const Rect whole{0,0,long(half_w),long(half_h)};
    const auto flashes=[&](unsigned begin,unsigned end){
        for(unsigned i=begin;i<std::min(end,lamps.count);++i)if(lamps.color[i][3]<0)return true;
        return false;
    };
    const auto draw=[&](const char* name,const nlvk::WorldLightingShader& shader,const Rect& rect)->bool{
        if(!rect.area())return true;   // no pixel of the batch can be non-zero
        pass.name=name;pass.code=shader.code;pass.bytes=shader.bytes;
        pass.scissor={{int32_t(rect.left),int32_t(rect.top)},{uint32_t(rect.right-rect.left),uint32_t(rect.bottom-rect.top)}};
        HostDrawState prepared;
        {
            std::lock_guard<std::mutex> guard(hostLock);
            if(!hostPrepareDraw(dev,frame,pass,prepared))return false;
        }
        hostRecordDraw(dev,cb,frame,pass,prepared);
        return true;
    };
    const auto glint=[&](unsigned first,unsigned count){return reflection>=int(first)&&reflection<int(first+count);};
    const auto reflected=[&]{
        std::copy_n(lamps.position[reflection].data(),4,rows[157]);std::copy_n(lamps.color[reflection].data(),4,rows[158]);
    };
    // Negative gain asks for the wide stone sheen of the tagged well source.
    const float glintGain=reflection>=0&&(lamps.sources[reflection].flags&NorthlightLocalLights::Moonwell)?-std::min(1.f,reflectionGain*2.f):reflectionGain;
    unsigned batches=0,wide=0,flash=0,glints=0;
    for(unsigned first=0;first<lamps.count;){
        const unsigned index=first/N;
        const bool flashBatch=flashes(first,first+N);
        const bool pair=first+N<lamps.count&&!flashBatch&&!flashes(first+N,first+2*N);
        const Rect& a=view.valid?directRects[index]:whole;
        const Rect& b=view.valid&&pair?directRects[index+1]:whole;
        if(pair&&NorthlightLocalLightBatches::wide(a,b)){
            const auto batch=lamps.directBatch<2*N>(first);
            const bool lit=glint(first,batch.count);
            if(lit)reflected();
            std::copy_n(batch.position[0].data(),4*2*N,rows[84]);std::copy_n(batch.color[0].data(),4*2*N,rows[100]);
            const float info[4]={float(batch.count),gain,sunlitCut,lit?glintGain:0.f};
            std::copy_n(info,4,rows[52]);
            if(!draw("local direct 16",lit?nlvk::localDirect16Glint():nlvk::localDirect16(),NorthlightLocalLightBatches::unite(a,b)))return nullptr;
            ++batches;++wide;glints+=lit;first+=2*N;continue;
        }
        const auto batch=lamps.directBatch<N>(first);
        const bool lit=!flashBatch&&glint(first,batch.count);
        if(lit)reflected();
        std::copy_n(batch.position[0].data(),4*N,rows[36]);std::copy_n(batch.color[0].data(),4*N,rows[44]);
        const float info[4]={float(batch.count),gain,sunlitCut,lit?glintGain:0.f};
        std::copy_n(info,4,rows[52]);
        const bool single=batch.count==1;
        const auto shader=flashBatch?nlvk::localFlash():lit?(single?nlvk::localDirect1Glint():nlvk::localDirectGlint()):
                          (single?nlvk::localDirect1():nlvk::localDirect());
        if(!draw(flashBatch?"local flash":"local direct",shader,directRects[index]))return nullptr;
        ++batches;flash+=flashBatch;glints+=lit;first+=N;
    }
    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    const int key=int(lamps.count)|int(batches)<<9|int(wide)<<17;
    auto& logged=dev->localLightsLogKey;
    const int before=logged.exchange(key);
    if(before<0||(NorthlightDiagnostics::enabled()&&(before!=key||(present&&present%600==0))))
        logf("LOCALLIGHTS active map=%s count=%u batches=%u wide=%u flash=%u glint=%u size=%ux%u",state.map,lamps.count,batches,wide,
             flash,glints,half_w,half_h);
    if(statsOut)*statsOut={batches,wide,flash,glints,half_w,half_h};
    return local;
}

#include "local_lighting_view_frag.h"
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "local_lighting_magnified_view_frag.h"
#endif
// Replaces the world colour (RGB) with the local-lighting buffer (or a neutral zero target), upscaled.
bool drawLocalLightingView(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& local,bool magnified=false){
    HostPass pass;
    pass.name="local lighting view";
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    pass.code=magnified?local_lighting_magnified_view_frag_spv:local_lighting_view_frag_spv;
    pass.bytes=magnified?sizeof local_lighting_magnified_view_frag_spv:sizeof local_lighting_view_frag_spv;
#else
    (void)magnified;
    pass.code=local_lighting_view_frag_spv;
    pass.bytes=sizeof local_lighting_view_frag_spv;
#endif
    pass.textures[0]={local.view,true};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Lights);
}
