#include "tideglass_shore_swash.h"
#include "tideglass_shore_ao_coverage.h"

struct TideglassShoreAoInputs {
    const HostTarget* coverage=nullptr;
    const HostTarget* depth=nullptr;
};

// Separate AO shoreline coverage + opaque-depth view, prepared before enabling either shoreline half when AO is active.
TideglassShoreAoInputs prepareTideglassShoreAoCoverage(
    Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
    const nlvk::AoSettings& settings,const TideglassGroundMap& ground,
    const HostTarget& prefixDepth,const HostTarget& water,const HostTarget& effect,
    const HostTarget& opaqueActor,const HostTarget& opaqueTerrain,
    const HostTarget& visibleActor,const HostTarget& visibleTerrain,
    const nlvk::SkyFrame& sky,float storm){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const VkViewport viewport{0,0,float(w),float(h),0,settings.depthMax};
    if(!tideglassSurfaceReady(frame,cb,state,settings,viewport))return {};
    if(!ground.bed.view||!ground.shore.view||!ground.liquid)return {};
    const HostTarget *neutral=nullptr,*coverage=nullptr,*depth=nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
        coverage=hostTarget(dev,frame,"Tideglass shore ao coverage",w,h,VK_FORMAT_R8_UNORM);
        depth=hostTarget(dev,frame,"Tideglass shore ao depth",w,h,VK_FORMAT_R32_SFLOAT);
    }
    if(!neutral||!coverage||!depth||!clearTideglassNeutral(dev,cb,frame,*neutral))return {};

    const auto& config=settings.water->config;
    const auto [style,overcast]=tideglassWeatheredWater(state,config,storm);
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,style,viewport,w,h,0.f,storm,ground,true);
    c[31][3]=overcast;

    HostPass pass;
    pass.name="Tideglass shore ao coverage";
    pass.code=tideglass_shore_ao_coverage_spv;pass.bytes=sizeof tideglass_shore_ao_coverage_spv;
    pass.target=coverage;pass.more[0]=depth;
    pass.rows=c;pass.rowCount=std::size(c);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[1]={prefixDepth.view};
    pass.textures[7]=ground.bed;
    pass.textures[8]=ground.shore;
    pass.textures[10]={water.view};
    pass.textures[11]={opaqueActor.view};
    pass.textures[12]={opaqueTerrain.view};
    pass.textures[13]={visibleActor.view};
    pass.textures[14]={visibleTerrain.view};
    pass.textures[15]={effect.view};
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return {};
    return {coverage,depth};
}

// Dry-beach swash sheet and wet-sand band after caustic bounce and before rain puddles.
// Gated on drawTideglassSurface success and complete actor/terrain/liquid/effect masks.
bool drawTideglassShoreSwash(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                             const nlvk::AoSettings& settings,const TideglassGroundMap& ground,
                             const HostTarget* actor,const HostTarget* terrain,const HostTarget& liquids,
                             const HostTarget& effect,const nlvk::SkyFrame& sky,float storm){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const auto reject=[](unsigned reason,const char* why){
        static std::atomic<unsigned> observed{0};
        if(!(observed.fetch_or(1u<<reason,std::memory_order_relaxed)&(1u<<reason)))logf("TIDEGLASS shore swash skipped: %s",why);
        return false;
    };
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const VkViewport viewport{0,0,float(w),float(h),0,settings.depthMax};
    if(!tideglassSurfaceReady(frame,cb,state,settings,viewport))return reject(0,"camera or depth unavailable");
    if(!ground.bed.view||!ground.shore.view||!ground.liquid)return reject(1,"ground or shore field unavailable");
    if(!actor||!terrain)return reject(2,"actor or terrain mask incomplete");
    const HostTarget* neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    const auto* scene=neutral&&clearTideglassNeutral(dev,cb,frame,*neutral)?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    if(!scene)return reject(3,"render targets unavailable");

    const auto& config=settings.water->config;
    const auto [style,overcast]=tideglassWeatheredWater(state,config,storm);
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,style,viewport,w,h,0.f,storm,ground,true);
    c[31][3]=overcast;
    const bool palette=config.waterAtmosphere&&sky.valid&&sky.foreverSkyActive;
    if(palette){
        c[45][0]=2;
        for(unsigned i=0;i<6;++i)std::copy_n(sky.environment.sky.color[i],3,c[82+i]);
    }

    HostPass pass;
    pass.name="Tideglass shore swash";pass.code=tideglass_shore_swash_spv;pass.bytes=sizeof tideglass_shore_swash_spv;
    pass.rows=c;pass.rowCount=std::size(c);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view,true};
    pass.textures[7]=ground.bed;
    pass.textures[8]=ground.shore;
    pass.textures[12]={terrain->view};
    pass.textures[13]={actor->view};
    pass.textures[14]={liquids.view};
    pass.textures[15]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return reject(4,"the pass could not be made");

    static std::atomic<bool> logged[2]{};
    if(!logged[palette].exchange(true))logf("TIDEGLASS shore swash active map=%s sky=%s",state.map,palette?"palette":"fog");
    record(cb,"NORTHLIGHT_TIDEGLASS_SHORE_SWASH_PASS");
    return true;
}
