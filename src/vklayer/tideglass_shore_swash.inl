#include "tideglass_shore_swash.h"
#include "tideglass_shore_ao_coverage.h"

// Exactly one recording owns this preparation. All pointers refer to stable targets on its HostFrame.
// Keep the copy and sheet ready, but sample the scene only after caustics and opaque lighting.
struct TideglassShoreFrame {
    TideglassShoreInputs inputs;
    const HostTarget *aoCoverage=nullptr,*aoDepth=nullptr;
    HostPass copy,swash;
    HostDrawState copyDraw,swashDraw;
    float rows[96][4]{};
};

bool prepareTideglassShoreAoCoverage(Device* dev,VkCommandBuffer cb,HostFrame& frame,const TideglassGroundMap& ground,
                                    const HostTarget& prefixDepth,const HostTarget& water,const HostTarget& effect,
                                    const HostTarget& visibleActor,const HostTarget& neutral,TideglassShoreFrame& shore){
    const auto& inputs=shore.inputs;
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        shore.aoCoverage=hostTarget(dev,frame,"Tideglass shore ao coverage",w,h,VK_FORMAT_R8_UNORM);
        if(shore.aoCoverage)shore.aoDepth=hostTarget(dev,frame,"Tideglass shore ao depth",w,h,VK_FORMAT_R32_SFLOAT);
    }
    if(!shore.aoDepth||!clearTideglassNeutral(dev,cb,frame,neutral))return false;
    HostPass pass;
    pass.name="Tideglass shore ao coverage";
    pass.code=tideglass_shore_ao_coverage_spv;pass.bytes=sizeof tideglass_shore_ao_coverage_spv;
    pass.target=shore.aoCoverage;pass.more[0]=shore.aoDepth;
    pass.rows=shore.rows;pass.rowCount=std::size(shore.rows);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral.view});
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[1]={prefixDepth.view};
    pass.textures[7]=ground.bed;
    pass.textures[8]=ground.shore;
    pass.textures[10]={water.view};
    pass.textures[11]={inputs.opaqueActor->view};
    pass.textures[12]={inputs.opaqueTerrain->view};
    pass.textures[13]={visibleActor.view};
    pass.textures[14]={inputs.visibleTerrain->view};
    pass.textures[15]={effect.view};
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass);
}

// Preflight the dry sheet before changing the wet edge. Ordinary water stays available on any failure.
bool prepareTideglassShore(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& journal,
                           const nlvk::FrameState& state,const nlvk::AoSettings& settings,const TideglassGroundMap& ground,
                           const VkViewport& viewport,const nlvk::SkyFrame& sky,float storm,const HostTarget& actor,
                           unsigned actorDraws,const HostTarget& liquids,const HostTarget& effect,bool ao,TideglassShoreFrame& shore){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const auto& world=hostColour(frame);
    if(!world.sampledColor||!tideglassSurfaceReady(frame,cb,state,settings,viewport))return false;
    const unsigned w=world.key.w,h=world.key.h;
    const HostTarget *prefixColor=nullptr,*prefixDepth=nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!tideglassPrefix(frame,prefixColor,prefixDepth)||!prefixColor->view||!prefixDepth->view)return false;
    }
    auto& inputs=shore.inputs;
    unsigned draws=0;
    inputs.visibleTerrain=drawExactDepthMaskOn(dev,cb,frame,journal,ReplayMask::Terrain,false,draws,false,-1,VK_NULL_HANDLE,"terrain mask");
    if(!inputs.visibleTerrain)return false;
    const auto* opaqueDepth=restoreOpaqueDepth(dev,cb,frame,*prefixDepth);
    if(!opaqueDepth)return false;
    inputs.opaqueTerrain=drawExactDepthMaskOn(dev,cb,frame,journal,ReplayMask::Terrain,false,draws,false,-1,opaqueDepth->view,"opaque terrain mask");
    if(!inputs.opaqueTerrain)return false;
    // The replay count measures submitted draw commands, independent of depth-test outcomes.
    // With none, the already cleared visible mask covers both sides, even on an empty beach.
    inputs.opaqueActor=actorDraws?drawExactDepthMaskOn(dev,cb,frame,journal,ReplayMask::Actor,false,draws,false,-1,
                                                   opaqueDepth->view,"opaque actor mask"):&actor;
    if(!inputs.opaqueActor)return false;

    const HostTarget *neutral,*scene;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
        if(!neutral)return false;
        scene=hostTarget(dev,frame,"scene",w,h,world.colorFormat);
        if(!scene)return false;
    }
    inputs.viewport=viewport;
    inputs.ticks=GetTickCount64();
    const auto& config=settings.water->config;
    const auto [style,overcast]=tideglassWeatheredWater(state,config,storm);
    auto& c=shore.rows;
    tideglassSurfaceRows(c,state,sky,config,style,viewport,w,h,0.f,storm,ground,true,inputs.ticks);
    c[31][3]=overcast;
    const bool palette=config.waterAtmosphere&&sky.valid&&sky.foreverSkyActive;
    if(palette){
        c[45][0]=2;
        for(unsigned i=0;i<6;++i)std::copy_n(sky.environment.sky.color[i],3,c[82+i]);
    }

    auto& pass=shore.swash;
    pass.name="Tideglass shore swash";pass.code=tideglass_shore_swash_spv;pass.bytes=sizeof tideglass_shore_swash_spv;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view,true};
    pass.textures[7]=ground.bed;
    pass.textures[8]=ground.shore;
    pass.textures[12]={inputs.visibleTerrain->view};
    pass.textures[13]={actor.view};
    pass.textures[14]={liquids.view};
    pass.textures[15]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    shore.copy=hostSceneCopyPass(world,*scene,"scene copy");
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!hostPrepareDraw(dev,frame,shore.copy,shore.copyDraw))return false;
        if(!hostPrepareDraw(dev,frame,pass,shore.swashDraw))return false;
    }
    return !ao||prepareTideglassShoreAoCoverage(dev,cb,frame,ground,*prefixDepth,liquids,effect,actor,*neutral,shore);
}

// After caustics and before puddles. No remaining allocations, pipeline lookups or optional draws.
void drawTideglassShoreSwash(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,TideglassShoreFrame& shore){
    const auto& world=hostColour(frame);
    const auto layout=shore.copy.textures[0].layout;
    {
        const HostStage stage(dev,cb,shore.copy.name,nlvk::Family::Tideglass);
        hostColorReadBarrier(dev,cb,world,layout,true);
        hostRecordDraw(dev,cb,frame,shore.copy,shore.copyDraw);
        hostColorReadBarrier(dev,cb,world,layout,false);
    }
    {
        const HostStage stage(dev,cb,shore.swash.name,nlvk::Family::Tideglass);
        shore.swash.rows=shore.rows;shore.swash.rowCount=std::size(shore.rows);
        hostRecordDraw(dev,cb,frame,shore.swash,shore.swashDraw);
    }
    const bool palette=shore.rows[45][0]==2;
    static std::atomic<bool> logged[2]{};
    if(!logged[palette].exchange(true))logf("TIDEGLASS shore swash active map=%s sky=%s",state.map,palette?"palette":"fog");
    record(cb,"NORTHLIGHT_TIDEGLASS_SHORE_SWASH_PASS");
}
