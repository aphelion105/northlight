#include "tideglass_slime_depth_frag.h"
#include "tideglass_slime_composite.h"
#include "tideglass_slime_composite_fine.h"

// The client knows the zone and the child area. The fog archive only has the zone of the terrain, so a city below
// the ground gets the zone above it.
nlvk::SlimeArea tideglassSlimeArea(Device* dev,const nlvk::FrameState& state,const char*& source){
    nlvk::SlimeArea area;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // "zone,child" for each world frame in turn, the last one stays.
    if(const char* list=std::getenv("NORTHLIGHT_TEST_SLIME_AREA")){
        static const auto first=worldFrame();
        for(auto skip=worldFrame()-first;skip;--skip){
            const char* next=std::strchr(list,';');
            if(!next)break;
            list=next+1;
        }
        std::sscanf(list,"%u,%u",&area.zone,&area.subzone);
        source="fixture";
        return area;
    }
#endif
    if(const auto base=NorthlightX64World::worldImage().base;
       base&&NorthlightTideglassX64::readArea(base,NorthlightTideglassX64::waterLayout(),area.zone,area.subzone)){
        source="client";
        return area;
    }
    if(NorthlightCelestialProfiles::hasRegionalAreaData(state.map)){
        const auto root=settingsRoot();
        std::lock_guard<std::mutex> guard(hostLock);
        area={dev->host.slimeZone.at(root,state.map,state.position[0],state.position[1],false),0};
    }
    source=area.zone?"terrain":"none";
    return area;
}

// The style of the area the player is in, on its way from the last one.
nlvk::RegionalSlime tideglassRegionalSlime(Device* dev,const nlvk::FrameState& state,const Config& config,nlvk::SlimeArea& area,const char*& source){
    area=tideglassSlimeArea(dev,state,source);
    auto clock=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* step=std::getenv("NORTHLIGHT_TEST_SLIME_AREA_MS"))clock=double(worldFrame())*std::atof(step)*.001;
#endif
    std::lock_guard<std::mutex> guard(hostLock);
    return dev->host.slimeTransition.update(config,state.map,area,clock);
}

// Paints the slime over its stock pixels. Until the last pass draws, the frame keeps its stock slime.
bool drawTideglassSlime(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& journal,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const HostTarget& liquids,const HostTarget& effect,const HostTarget* foreground,
                        const VkViewport& liquidViewport,float trackedRain,float storm,const nlvk::SkyFrame& sky,const TideglassGroundMap& ground){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    if(!tideglassSurfaceReady(frame,cb,state,settings,liquidViewport))return false;
    const auto& config=settings.water->config;
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const HostTarget *prefixColor=nullptr,*prefixDepth=nullptr,*surface,*neutral;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!tideglassPrefix(frame,prefixColor,prefixDepth))return false;
        surface=hostTarget(dev,frame,"Tideglass slime depth",w,h,VK_FORMAT_R32G32_SFLOAT);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
    }
    if(!surface||!neutral)return false;
    drawTideglassSubmergedActors(dev,cb,frame,journal,state,liquidViewport,prefixColor,prefixDepth);
    const auto* after=hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass);
    if(!after||!clearTideglassNeutral(dev,cb,frame,*neutral))return false;

    HostPass depth;
    depth.name="Tideglass slime depth";depth.code=tideglass_slime_depth_frag_spv;
    depth.bytes=sizeof tideglass_slime_depth_frag_spv;depth.target=surface;
    depth.textures[0]={liquids.view};
    depth.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    depth.textures[2]={prefixDepth->view};depth.textures[3]={foreground?neutral->view:effect.view};
    if(!hostDraw(dev,cb,frame,depth,nlvk::Family::Tideglass))return false;

    const char* source="none";
    nlvk::SlimeArea area;
    const auto region=tideglassRegionalSlime(dev,state,config,area,source);

    const float rain=config.testRain>=0.f?config.testRain:trackedRain;
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,region.style,liquidViewport,w,h,rain,storm,ground,false);
    TideglassRippleSurface ripple;
    if(settings.tideglassRipples&&config.ripples)
        ripple=advanceTideglassRipples(dev,cb,frame,journal,state,config,*neutral,true,region.strength,ground,prefixDepth,c);
    else tideglassRipplesReset(dev);
    tideglassRippleRows(c,ripple);
    for(unsigned i=0;i<3;++i)c[20][i]*=region.style.shallowColor[i];
    // Slime reads the height of its shore folds and its own glow where water has its crest shape and open foam.
    // Only slime on the terrain has a bank to fold against.
    const bool shore=ground.bed.view&&ground.slime&&config.slimeShoreWaves>0;
    c[33][2]=shore?config.slimeShoreWaves:0.f;c[33][3]=region.style.bodyGlow;

    HostPass pass;
    pass.rows=c;pass.rowCount=std::size(c);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={surface->view};pass.textures[1]={prefixDepth->view};
    pass.textures[2]={prefixColor->view,true};pass.textures[3]={after->view};
    if(const auto* remembered=rememberTideglassSky(dev,cb,frame,state,c,*surface,*prefixDepth,*after,*neutral)){
        pass.textures[5]={remembered->view};c[45][3]=0;
    }
    if(ripple.state)pass.textures[6]={ripple.state->view,true};
    if(shore){pass.textures[7]=ground.bed;pass.textures[8]=ground.shore;}
    const auto reflection=water::SelectReflection(config);
    if(settings.tideglassSlimeReflections&&reflection.screen&&config.reflectionScenery){
        const bool scenery=settings.tideglassSlimeMirror&&reflection.producer==water::ReflectionProducer::Owned;
        if(!drawTideglassReflections(dev,cb,frame,pass,journal,state,config,reflection,scenery,false,nullptr,c,
                                     pass.textures[12],pass.textures[13],true))c[55][2]=0;
    }
    const bool fine=config.fineHighlights&&config.specular>0;
    pass.name="Tideglass slime";
    pass.code=fine?tideglass_slime_composite_fine_spv:tideglass_slime_composite_spv;
    pass.bytes=fine?sizeof tideglass_slime_composite_fine_spv:sizeof tideglass_slime_composite_spv;
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    if(foreground)drawTideglassForeground(dev,cb,frame,*surface,*foreground);

    static std::atomic<uint64_t> loggedArea{~0ull};
    static std::atomic<unsigned> logged{0};
    const uint64_t key=uint64_t(area.zone)<<32|area.subzone;
    if(loggedArea.exchange(key)!=key&&(logged.fetch_add(1,std::memory_order_relaxed)<16||NorthlightDiagnostics::enabled()))
        logf("TIDEGLASS slime active map=%s zone=%u area=%u source=%s strength=%.2f highlights=%s",state.map,area.zone,area.subzone,source,
             config.slimeStrengthFor(area.zone,area.subzone),fine?"fine":"standard");
    record(cb,"NORTHLIGHT_TIDEGLASS_SLIME_PASS");
    if(ripple.state)record(cb,"NORTHLIGHT_TIDEGLASS_SLIME_RIPPLES_PASS");
    if(shore)record(cb,"NORTHLIGHT_TIDEGLASS_SLIME_SHORE_PASS");
    return true;
}
