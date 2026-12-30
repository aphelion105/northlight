#include "tideglass_puddle.h"

NorthlightTideglass::GroundWetness tideglassWetness(Device* dev){
    std::lock_guard<std::mutex> guard(hostLock);
    return dev->host.groundWetness;
}

// Rain puddles on the open terrain. Only the last pass touches the scene, so the ground stays stock when anything is missing.
// actor: null when a mask could not be replayed whole. shore: non-null only when shore swash recorded this frame.
bool drawTideglassPuddles(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                          const TideglassGroundMap& ground,const HostTarget* actor,const HostTarget& liquids,const HostTarget& effect,
                          const nlvk::SkyFrame& sky,float storm,const TideglassShoreInputs* shore=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const auto reject=[](unsigned reason,const char* why){
        static std::atomic<unsigned> observed{0};
        if(!(observed.fetch_or(1u<<reason,std::memory_order_relaxed)&(1u<<reason)))logf("TIDEGLASS puddles skipped: %s",why);
        return false;
    };
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const auto viewport=shore?shore->viewport:VkViewport{0,0,float(w),float(h),0,settings.depthMax};
    if(!tideglassSurfaceReady(frame,cb,state,settings,viewport))return reject(0,"camera or depth unavailable");
    if(!ground.bed.view)return reject(1,"ground heights not known here yet");
    if(!actor)return reject(2,"actor, liquid or effect mask incomplete");
    const HostTarget* neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    const auto* scene=neutral&&clearTideglassNeutral(dev,cb,frame,*neutral)?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    if(!scene)return reject(3,"render targets unavailable");

    const auto& config=settings.water->config;
    const auto wetness=tideglassWetness(dev);
    const bool shoreActive=shore&&shore->visibleTerrain&&ground.shore.view&&ground.liquid;
    const auto style=shoreActive?tideglassWeatheredWater(state,config,storm).style:ConfigFile::WaterStyle(config);
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,style,viewport,w,h,wetness.rain(),storm,ground,shoreActive,shore?shore->ticks:GetTickCount64());
    c[42][0]=wetness.value();c[42][1]=wetness.rain();c[42][2]=config.puddles;c[42][3]=config.rainRingStrength;
    std::copy_n(c[26],3,c[43]);c[43][3]=GroundMap::kCellSize;
    c[57][2]=shoreActive?1.f:0.f;
    // Without the Forever sky there are no sky colours to mirror, and the shader takes the fog colour.
    const bool palette=config.waterAtmosphere&&sky.valid&&sky.foreverSkyActive;
    if(palette){
        c[45][0]=2;
        for(unsigned i=0;i<6;++i)std::copy_n(sky.environment.sky.color[i],3,c[82+i]);
    }

    HostPass pass;
    pass.name="Tideglass puddles";pass.code=tideglass_puddle_spv;pass.bytes=sizeof tideglass_puddle_spv;
    pass.rows=c;pass.rowCount=std::size(c);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[2]={scene->view,true};pass.textures[7]=ground.bed;
    if(shoreActive){pass.textures[8]=ground.shore;pass.textures[12]={shore->visibleTerrain->view};}
    if(ground.rings.view){pass.textures[9]=ground.rings;std::copy_n(ground.ringArea,4,c[44]);}
    pass.textures[13]={actor->view};pass.textures[14]={liquids.view};pass.textures[15]={effect.view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return reject(4,"the pass could not be made");

    static std::atomic<bool> logged[2]{};
    if(!logged[palette].exchange(true))logf("TIDEGLASS puddles active map=%s sky=%s",state.map,palette?"palette":"fog");
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    logf("TIDEGLASS puddles frame=%llu value=%.5f rain=%.2f",worldFrame(),wetness.value(),wetness.rain());
#endif
    record(cb,"NORTHLIGHT_TIDEGLASS_PUDDLES_PASS");
    return true;
}
