// Included after water_scene_copy.inl inside the Vulkan layer's namespace.
#include "tideglass_surface_depth_frag.h"
#include "tideglass_foreground_frag.h"
#include "tideglass_foreground_apply_frag.h"
#include "tideglass_surface_neutral_frag.h"
#include "tideglass_surface_detail.h"
#include "tideglass_surface_slopes.h"
#include "tideglass_surface_composite.h"
#include "tideglass_surface_composite_fine.h"
#include "tideglass_lamp_glints.h"
#include "tideglass_surface_fxaa.h"
#include "tideglass_smoothed_water_frag.h"
#include "tideglass_wakes.inl"
#include "tideglass_ripples.inl"
#include "tideglass_sky.inl"

void tideglassViewRows(float (*rows)[4],const nlvk::FrameState& state,const VkViewport& viewport,unsigned w,unsigned h){
    const auto& p=state.projection;
    const float a=(viewport.maxDepth-viewport.minDepth)*p.farZ/(p.farZ-p.nearZ);
    rows[0][0]=viewport.x;rows[0][1]=viewport.y;rows[0][2]=viewport.width;rows[0][3]=viewport.height;
    rows[1][0]=1.f/w;rows[1][1]=1.f/h;
    rows[2][0]=p.px;rows[2][1]=p.py;
    rows[3][0]=viewport.minDepth+a;rows[3][1]=-p.nearZ*a;rows[3][2]=viewport.maxDepth;rows[3][3]=1;
    std::memcpy(rows+4,state.inverseView,sizeof state.inverseView);
    rows[8][3]=1;
}

// At most four lamps, picked the way D3D9 picks them for its water glints.
bool drawTideglassLampGlints(Device* dev,VkCommandBuffer cb,HostFrame& frame,HostPass pass,const float (&water)[96][4],
                             const nlvk::FrameState& state,unsigned limit){
    constexpr unsigned Count=4,Positions=91,Colours=Positions+Count;
    NorthlightLocalLightSelection::Selection lamps;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& resident=dev->catalogueLamps.resident;
        if(resident.map==state.map)
            lamps=NorthlightLocalLightSelection::select(resident.lights,state.position,std::min(limit,Count));
    }
    if(!lamps.count)return false;
    if(hostFloatScene(frame))boostSceneEmitters(lamps);
    float rows[Colours+Count][4]{};
    std::memcpy(rows,water,sizeof water);
    for(unsigned i=0;i<Count;++i){
        std::copy_n(lamps.position[i].data(),4,rows[Positions+i]);
        std::copy_n(lamps.color[i].data(),4,rows[Colours+i]);
    }
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.name="Tideglass lamp glints";pass.code=tideglass_lamp_glints_spv;pass.bytes=sizeof tideglass_lamp_glints_spv;
    pass.colorOutputs=1;
    pass.blend.blendEnable=VK_TRUE;
    pass.blend.srcColorBlendFactor=pass.blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
    pass.blend.colorBlendOp=VK_BLEND_OP_ADD;
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass);
}

// A failed pass leaves the painted water as it was.
bool smoothTideglassSurface(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& surface,const float (&water)[96][4]){
    const auto& world=hostColour(frame);
    const HostTarget* smoothed;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        smoothed=hostTarget(dev,frame,"Tideglass smoothed water",world.key.w,world.key.h,world.colorFormat);
    }
    const auto* painted=smoothed?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    if(!painted)return false;
    HostPass smooth;
    smooth.name="Tideglass edge smoothing";smooth.target=smoothed;
    smooth.code=tideglass_surface_fxaa_spv;smooth.bytes=sizeof tideglass_surface_fxaa_spv;
    smooth.rows=water;smooth.rowCount=2;
    smooth.textures[0]={surface.view};smooth.textures[2]={painted->view,true};
    if(!hostDraw(dev,cb,frame,smooth,nlvk::Family::Tideglass))return false;
    HostPass apply;
    apply.name="Tideglass smoothed water";
    apply.code=tideglass_smoothed_water_frag_spv;apply.bytes=sizeof tideglass_smoothed_water_frag_spv;
    apply.textures[0]={surface.view};apply.textures[1]={smoothed->view};
    apply.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    return hostDraw(dev,cb,frame,apply,nlvk::Family::Tideglass);
}

struct TideglassWeatheredWater {LiquidStyle style;float overcast;};   // overcast: for c31.w

TideglassWeatheredWater tideglassWeatheredWater(const nlvk::FrameState& state,const Config& config,float storm){
    const auto fogRange=NorthlightWater::fogRange(state.fog.on?state.fog.x:0.f,state.fog.y,state.projection.farZ);
    const float overcast=TideglassUnderwater::overcast(storm,fogRange.end,config.overcastWater);
    const float fogColor[3]={state.fog.r,state.fog.g,state.fog.b};
    return {TideglassUnderwater::weathered(ConfigFile::WaterStyle(config),fogColor,overcast),overcast};
}

// The sun or moon where it stands in the sky. The game's own light keeps a fixed slant, which misplaces the glitter.
WaterEnvironmentLight tideglassSkyLight(const nlvk::FrameState& state,const nlvk::SkyFrame& sky){
    const unsigned body=sky.valid&&sky.sourceWeights[1]>sky.sourceWeights[0]?1:0;
    auto light=water::NativeWaterLight(sky.valid?sky.rawSourceDirections[body]:state.lightDirection,0,body==1,1.f);
    if(!light.moon)std::copy_n(state.direct,3,light.colour);
    return light;
}

// The rows every surface shader reads, for one liquid's style. knownHeight: flatten the surface to the mapped liquid height.
void tideglassSurfaceRows(float (&c)[96][4],const nlvk::FrameState& state,const nlvk::SkyFrame& sky,const Config& config,const LiquidStyle& style,
                          const VkViewport& liquidViewport,unsigned w,unsigned h,float rain,float storm,const TideglassGroundMap& ground,bool knownHeight,
                          uint64_t ticks=GetTickCount64()){
    const auto& p=state.projection;
    auto set=[&](unsigned slot,float x,float y,float z,float a){c[slot][0]=x;c[slot][1]=y;c[slot][2]=z;c[slot][3]=a;};
    auto color=[&](unsigned slot,const float* rgb,float a){set(slot,rgb[0],rgb[1],rgb[2],a);};
    tideglassViewRows(c,state,liquidViewport,w,h);
    const float time=nlvk::liquidSeconds(config.testSeconds,ticks);
    set(9,time,style.waveStrength,style.foamStrength,style.clarity);
    set(10,style.reflection,config.specular,style.stockTint,0);
    const auto light=tideglassSkyLight(state,sky);
    color(11,light.direction,light.visibility);
    color(12,state.direct,1);color(13,state.ambient,1);set(14,state.fog.r,state.fog.g,state.fog.b,1);
    const auto [fogStart,fogEnd]=NorthlightWater::fogRange(state.fog.on?state.fog.x:0.f,state.fog.y,p.farZ);
    set(15,fogStart,fogEnd,1-storm,style.waveSpeed);
    NorthlightWater::surfaceFog(state.fog.on?state.fog.x:0.f,state.fog.y,state.fog.power).controls(config,c[88]);
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
        c[16+i][j]=state.inverseView[j*4+i];
        c[19][j]-=state.position[i]*c[16+i][j];
    }
    c[19][3]=1;
    color(20,light.colour,config.caustics);color(21,style.shallowColor,p.farZ);color(22,style.deepColor,style.gradientDepth);
    set(23,config.underwaterVisibility,style.foamDepth,style.stockRelief,1.f-NorthlightRegionalFog::nightFactor(state.dayFraction));
    color(24,style.foamColor,style.foamGlow);
    set(25,style.surfaceTransmission,style.insideBrightness,style.nearReflection,config.reflectionRamp);
    set(27,1,1,config.scatter*style.rippleResponse,style.waveCrestShape);
    if(ground.bed.view)NorthlightTideglass::groundFieldRows(c,ground.origin,knownHeight&&ground.liquid);
    color(28,style.abyssColor,style.abyssDepth);
    set(32,style.surfaceDeepness,float(light.moon),rain,config.rainRingStrength);
    set(33,config.surfaceBlur,config.surfaceVeil,style.waveCrestSharpness,config.openWaterFoam);
    c[45][3]=-1;set(47,float(config.refractionDebug),config.waterSceneExposure,0,1+config.openWaterCrestFoam);
    set(57,config.caustics,0,0,0);
    set(89,config.waterWaveMomentSamples*.5f,config.waveCrestShape,0,0);
}

// Over the rows of tideglassSurfaceRows, once the grid has moved.
void tideglassRippleRows(float (&c)[96][4],const TideglassRippleSurface& ripple){
    if(!ripple.state)return;
    std::copy_n(ripple.area,4,c[26]);
    c[27][0]=1.f/ripples::kRippleCells;c[27][1]=ripples::kRippleCellSize;
}

bool tideglassSurfaceReady(const HostFrame& frame,VkCommandBuffer cb,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                           const VkViewport& viewport){
    const auto& p=state.projection;
    return settings.water&&settings.water->config.enable&&frame.world.key.owner==cb&&state.camera&&state.sky&&state.projectionLive&&
           p.px>0&&p.py>0&&p.nearZ>0&&p.farZ>p.nearZ&&viewport.maxDepth>viewport.minDepth&&viewport.minDepth>=0&&viewport.maxDepth<=1;
}

// The scene as it was before any liquid. The caller holds hostLock.
bool tideglassPrefix(const HostFrame& frame,const HostTarget*& color,const HostTarget*& depth){
    for(const auto& [name,target]:frame.targets){
        if(std::strcmp(name,WaterSceneColor)==0)color=&target;
        if(std::strcmp(name,WaterSceneDepth)==0)depth=&target;
    }
    return color&&depth;
}

bool clearTideglassNeutral(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& neutral){
    HostPass clear;
    clear.name="Tideglass neutral";clear.code=tideglass_surface_neutral_frag_spv;
    clear.bytes=sizeof tideglass_surface_neutral_frag_spv;clear.target=&neutral;
    return hostDraw(dev,cb,frame,clear,nlvk::Family::Tideglass);
}

const HostTarget* drawExactDepthMask(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& pass,
                                    ReplayMask kind,bool inspection,unsigned& draws,bool emptyAllowed,int waterQuery=-1);

// The effects in front of the liquids, apart from the stock liquid behind them. Null keeps the stock liquid under every effect.
const HostTarget* tideglassForeground(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const HostTarget& effect){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    unsigned draws=0;
    const auto* liquid=drawExactDepthMask(dev,cb,frame,world,ReplayMask::StockLiquid,false,draws,false);
    const auto* scene=liquid?hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass):nullptr;
    HostPass split;
    split.name="Tideglass foreground";split.code=tideglass_foreground_frag_spv;split.bytes=sizeof tideglass_foreground_frag_spv;
    const HostTarget *prefixColor=nullptr,*prefixDepth=nullptr;
    if(scene){
        std::lock_guard<std::mutex> guard(hostLock);
        if(tideglassPrefix(frame,prefixColor,prefixDepth))
            split.target=hostTarget(dev,frame,split.name,frame.world.key.w,frame.world.key.h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(split.target){
        split.textures[0]={scene->view};split.textures[1]={prefixColor->view};
        split.textures[2]={liquid->view};split.textures[3]={effect.view};
        if(hostDraw(dev,cb,frame,split,nlvk::Family::Tideglass))return split.target;
    }
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS keeps the stock liquid under rain and other effects: a pass or its target was unavailable");
    return nullptr;
}

void drawTideglassForeground(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& surface,const HostTarget& foreground){
    HostPass apply;
    apply.name="Tideglass foreground apply";
    apply.code=tideglass_foreground_apply_frag_spv;apply.bytes=sizeof tideglass_foreground_apply_frag_spv;
    apply.textures[0]={surface.view};apply.textures[1]={foreground.view};
    apply.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_SRC_ALPHA,VK_BLEND_OP_ADD,
                 VK_BLEND_FACTOR_ZERO,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_ADD,
                 VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT};
    static std::atomic<bool> logged{false};
    if(!hostDraw(dev,cb,frame,apply,nlvk::Family::Tideglass)&&!logged.exchange(true))logf("TIDEGLASS could not draw the effects over the liquid");
}

struct FogCloudInputs;
bool drawTideglassReflectedClouds(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                  const FogCloudInputs& clouds,const HostPass& water,const float (&waterRows)[96][4]);

// One projection and clock sample for the wet edge, AO coverage, dry sheet and puddle exclusion.
struct TideglassShoreInputs {
    VkViewport viewport{};
    uint64_t ticks=0;
    const HostTarget* opaqueActor=nullptr;
    const HostTarget* opaqueTerrain=nullptr;
    const HostTarget* visibleTerrain=nullptr;
};

bool drawTideglassSurface(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& journal,const nlvk::FrameState& state,
                         const nlvk::AoSettings& settings,const HostTarget& strictWater,const HostTarget& effect,const HostTarget* foreground,
                         const VkViewport& liquidViewport,float trackedRain,float storm,const nlvk::SkyFrame& sky,const TideglassGroundMap& ground,unsigned lampLimit,const HostTarget*& fogSurface,WorldLightingFrame* lighting,
                         const FogCloudInputs* clouds,const HostTarget** caustics,const TideglassShoreInputs* shoreInputs=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    const auto& world=hostColour(frame);
    if(!tideglassSurfaceReady(frame,cb,state,settings,liquidViewport))return false;
    const auto& config=settings.water->config;
    if(!config.surface)return false;
    const auto [style,overcast]=tideglassWeatheredWater(state,config,storm);
    const unsigned w=world.key.w,h=world.key.h;

    const HostTarget *receiver=nullptr,*transmitted=nullptr,*gathered=nullptr;
    const bool inspecting=config.refractionDebug||tideglassReflectionView(config);
    const HostTarget *prefixColor=nullptr,*prefixDepth=nullptr,*surface,*neutral,*detail,*slopes;
    {
        std::lock_guard<std::mutex> g(hostLock);
        if(!tideglassPrefix(frame,prefixColor,prefixDepth))return false;
        if(lighting&&dev->independentBlend&&world.area.offset.x==0&&world.area.offset.y==0&&
           world.area.extent.width==w&&world.area.extent.height==h&&tideglassReflectionView(config)==0){
            receiver=hostTarget(dev,frame,"Tideglass lighting receiver",w,h,VK_FORMAT_R32G32_SFLOAT);
            if(receiver)transmitted=hostTarget(dev,frame,"Tideglass transmitted",w,h,VK_FORMAT_R8G8B8A8_UNORM);
        }
        if(caustics&&config.caustics>0&&dev->independentBlend&&!inspecting&&!config.seabedDebug&&world.area.offset.x==0&&world.area.offset.y==0&&
           world.area.extent.width==w&&world.area.extent.height==h)
            gathered=hostTarget(dev,frame,"Tideglass caustic light",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        surface=hostTarget(dev,frame,"Tideglass surface depth",w,h,VK_FORMAT_R32G32_SFLOAT);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
        detail=hostTarget(dev,frame,"Tideglass surface detail",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        slopes=hostTarget(dev,frame,"Tideglass surface slopes",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!surface||!neutral||!detail||!slopes)return false;
    const auto* after=hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass);
    if(!after)return false;

    if(!clearTideglassNeutral(dev,cb,frame,*neutral))return false;

    HostPass depth;
    depth.name="Tideglass surface depth";depth.code=tideglass_surface_depth_frag_spv;
    depth.colorOutputs=2;
    depth.bytes=sizeof tideglass_surface_depth_frag_spv;depth.target=surface;
    depth.textures[0]={strictWater.view};
    depth.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    depth.textures[2]={prefixDepth->view};depth.textures[3]={foreground?neutral->view:effect.view};
    if(transmitted)depth.more[0]=receiver;
    if(!hostDraw(dev,cb,frame,depth,nlvk::Family::Tideglass)){
        if(!depth.more[0])return false;
        depth.more[0]=transmitted=nullptr;
        if(!hostDraw(dev,cb,frame,depth,nlvk::Family::Tideglass))return false;
    }

    const float rain=config.testRain>=0.f?config.testRain:trackedRain;
    float c[96][4]{};
    tideglassSurfaceRows(c,state,sky,config,style,liquidViewport,w,h,rain,storm,ground,true,shoreInputs?shoreInputs->ticks:GetTickCount64());
    c[31][3]=overcast;
    TideglassRippleSurface ripple;
    if(settings.tideglassRipples&&config.ripples)
        ripple=advanceTideglassRipples(dev,cb,frame,journal,state,config,*neutral,false,0.f,ground,prefixDepth,c);
    else tideglassRipplesReset(dev);
    tideglassRippleRows(c,ripple);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_TIDEGLASS_FLAT_RIPPLES"))c[89][1]=0;
#endif

    const auto* remembered=rememberTideglassSky(dev,cb,frame,state,c,*surface,*prefixDepth,*after,*neutral);
    HostPass pass;
    pass.rows=c;pass.rowCount=std::size(c);
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    pass.textures[0]={surface->view};pass.textures[1]={prefixDepth->view};
    pass.textures[2]={prefixColor->view,true};pass.textures[3]={after->view};
    if(remembered){pass.textures[5]={remembered->view};c[45][3]=0;}
    if(ground.rings.view){pass.textures[9]=ground.rings;std::copy_n(ground.ringArea,4,c[44]);}
    if(ripple.state)pass.textures[6]={ripple.state->view,true};
    const bool shore=ground.bed.view&&ground.liquid;
    if(shore){pass.textures[7]=ground.bed;pass.textures[8]=ground.shore;}
    float wakeRows[WakeRowCount][4]{};
    unsigned boats=0;
    if(settings.tideglassWakes){
        std::memcpy(wakeRows,c,sizeof c);
        boats=bindTideglassWakes(dev,state,wakeRows);
        if(boats){pass.rows=wakeRows;pass.rowCount=WakeRowCount;}
    }
    pass.name="Tideglass surface detail";pass.code=tideglass_surface_detail_spv;
    pass.bytes=sizeof tideglass_surface_detail_spv;pass.target=detail;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    pass.name="Tideglass surface slopes";pass.code=tideglass_surface_slopes_spv;
    pass.bytes=sizeof tideglass_surface_slopes_spv;pass.target=slopes;
    if(!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;

    pass.rows=c;pass.rowCount=std::size(c);
    pass.textures[10]={detail->view};pass.textures[11]={slopes->view};
    std::optional<TideglassReceiverOwnership> ownership;
    const auto reflection=water::SelectReflection(config);
    if(settings.tideglassReflections&&reflection.screen){
        const bool scenery=settings.tideglassStaticMirror&&reflection.producer==water::ReflectionProducer::Owned;
        const bool movingActor=scenery&&config.reflectionProducer==3&&dev->actorSun.mirror&&settings.tideglassActorMirror;
        bool needPlane=scenery&&(movingActor||tideglassReflectionView(config)==6);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        needPlane=needPlane||std::getenv("NORTHLIGHT_TEST_TIDEGLASS_RECEIVER_PLANE");
#endif
        if(needPlane)ownership=drawTideglassReceiverOwnership(dev,cb,frame,state,pass,c);
        if(!drawTideglassReflections(dev,cb,frame,pass,journal,state,config,reflection,scenery,movingActor,
                                ownership?&*ownership:nullptr,c,pass.textures[12],pass.textures[13]))c[55][2]=0;
        else if(clouds&&!tideglassReflectionView(config))drawTideglassReflectedClouds(dev,cb,frame,state,settings,*clouds,pass,c);
    }
    const bool shoreEdge=shoreInputs&&shoreInputs->opaqueActor&&shoreInputs->opaqueTerrain&&
                         shore&&!inspecting&&!config.seabedDebug;
    if(shoreEdge){
        pass.textures[14]={shoreInputs->opaqueActor->view};
        pass.textures[15]={shoreInputs->opaqueTerrain->view};
    }
    c[57][2]=shoreEdge?1.f:0.f;
    const bool fine=config.fineHighlights&&config.specular>0;
    pass.name="Tideglass surface";pass.target=nullptr;
    pass.colorOutputs=3;
    pass.code=fine?tideglass_surface_composite_fine_spv:tideglass_surface_composite_spv;
    pass.bytes=fine?sizeof tideglass_surface_composite_fine_spv:sizeof tideglass_surface_composite_spv;
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    // Only the surface writes transmission. Lamp glints must leave the lighting inputs intact.
    bool wroteTransmission=false;
    if(transmitted||gathered){
        HostTarget scene{};
        scene.view=world.key.color;scene.w=w;scene.h=h;scene.format=world.colorFormat;
        HostPass composite=pass;
        composite.target=&scene;composite.more[0]=transmitted;composite.more[1]=gathered;composite.clearTarget=true;
        c[57][1]=gathered?1.f:0.f;
        wroteTransmission=hostDraw(dev,cb,frame,composite,nlvk::Family::Tideglass);
        c[57][1]=0;
        if(wroteTransmission){
            if(transmitted){lighting->bottom=receiver;lighting->transmitted=transmitted;}
            if(gathered)*caustics=gathered;
        }
    }
    if(!wroteTransmission&&!hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass))return false;
    if(fine&&lampLimit&&!inspecting&&
       drawTideglassLampGlints(dev,cb,frame,pass,c,state,lampLimit)){
        static std::atomic<bool> glintsLogged{false};
        if(!glintsLogged.exchange(true))logf("TIDEGLASS lamp glints active map=%s",state.map);
    }
    if(config.antiAliasing&&!inspecting){
        static std::atomic<bool> smoothingLogged{false},skipLogged{false};
        if(smoothTideglassSurface(dev,cb,frame,*surface,c)){
            if(!smoothingLogged.exchange(true))logf("TIDEGLASS edge smoothing active");
            record(cb,"NORTHLIGHT_TIDEGLASS_EDGE_SMOOTHING_PASS");
        }else if(!skipLogged.exchange(true))logf("TIDEGLASS edge smoothing skipped: a pass or its target was unavailable");
    }
    if(foreground)drawTideglassForeground(dev,cb,frame,*surface,*foreground);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(ownership&&std::getenv("NORTHLIGHT_TEST_TIDEGLASS_RECEIVER_PLANE"))inspectTideglassReceiverOwnership(dev,cb,frame,*ownership);
#endif
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true))logf("TIDEGLASS surface active material=water prefix=verified");
    record(cb,"NORTHLIGHT_TIDEGLASS_SURFACE_PASS");
    if(boats){
        if(!dev->wakeActive.exchange(true))logf("TIDEGLASS ship wakes active map=%s boats=%u",state.map,boats);
        record(cb,"NORTHLIGHT_TIDEGLASS_SHIP_WAKES_PASS");
    }
    if(ripple.state)record(cb,"NORTHLIGHT_TIDEGLASS_CONTACT_RIPPLES_PASS");
    if(shore)record(cb,"NORTHLIGHT_TIDEGLASS_SHORE_PASS");
    if(rain>0.f&&config.rainRingStrength>0.f){
        static std::atomic<bool> ringsLogged{false};
        if(!ringsLogged.exchange(true))logf("TIDEGLASS rain rings active model=%s intensity=%.3f",ground.rings.view?"native":"analytic",rain);
        record(cb,"NORTHLIGHT_TIDEGLASS_RAIN_RINGS_PASS");
    }
    fogSurface=surface;
    return true;
}
