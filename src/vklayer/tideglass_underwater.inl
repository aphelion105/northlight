#include "tideglass_underwater_foam.h"
#include "tideglass_underwater_shared.h"
#include "tideglass_underwater_scenery.h"
#include "tideglass_slime_underwater_scenery.h"
#include "tideglass_underwater_mirror.h"

struct TideglassCamera {
    WaterHostLiquidKind camera=WaterHostLiquidUnknown;
    float depth=0;
    const char* source="none";
    bool dry=false;
};

NorthlightWeather::State underwaterWeather(Device* dev,const nlvk::FrameState& state,const NorthlightWeather::State& drawn){
    if(!state.outdoorFog&&!state.submergedOutdoors)return {};
    NorthlightX64World::StockPrecipitationSample sample;
    bool read=nlvk::readStockWeather(sample)==NorthlightX64World::StockPrecipitationStatus::Ready;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* rain=std::getenv("NORTHLIGHT_TEST_CLIENT_RAIN")){
        sample.kind=NorthlightWeather::Kind::Rain;sample.intensity=float(std::atof(rain));
        read=true;
    }
#endif
    std::lock_guard<std::mutex> guard(frameLock);
    return dev->submergedWeather.update(read?&sample:nullptr,drawn,GetTickCount64());
}

// The fog, the lens and the sky need this with every water effect off as well.
TideglassCamera underwaterCamera(Device* dev,const nlvk::FrameState& frame,const nlvk::AoSettings& settings){
    using namespace NorthlightTideglassX64;
    if(settings.debug||!settings.masks||!frame.camera||!frame.sky||!frame.projectionLive)return {};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* medium=std::getenv("NORTHLIGHT_TEST_UNDERWATER")){
        if(std::strcmp(medium,"water")==0)return {WaterHostLiquidWater,4.f,"fixture"};
        if(std::strcmp(medium,"slime")==0)return {WaterHostLiquidSlime,4.f,"fixture"};
        return {};
    }
    if(std::getenv("NORTHLIGHT_TEST_WATER_SCENE"))return {WaterHostLiquidUnknown,0,"fixture",true};
#endif
    const auto base=NorthlightX64World::worldImage().base;
    if(!base)return {};
    const auto& layout=waterLayout();
    unsigned id=0;
    if(layout.cameraType&&read(base+layout.cameraType,id)){
        if(!id)return {WaterHostLiquidUnknown,0,"client",true};
        if(layout.liquid){
            Inputs input;
            readCameraLiquid(base,layout,liquidTypes(base,layout),input);
            if(input.camera==WaterHostLiquidWater||input.camera==WaterHostLiquidSlime)return {input.camera,input.depth,"client"};
            if(input.camera!=WaterHostLiquidUnknown)return {};
        }
    }

    std::lock_guard<std::mutex> g(hostLock);
    auto* archive=tideglassLiquidArchive(dev);
    if(!archive)return {};
    float depth=0;
    const auto kind=WaterHostLiquidKind(archive->sample(frame.map,frame.position,depth));
    if((kind==WaterHostLiquidWater||kind==WaterHostLiquidSlime)&&std::isfinite(depth)&&depth>0&&depth<=1024.f)
        return {kind,depth,"archive"};
    return {};
}

const HostTarget* drawExactDepthMask(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& pass,
                                    ReplayMask kind,bool inspection,unsigned& draws,bool emptyAllowed);

// Depth of the surface the client drew overhead. Null when nothing proves which liquid it is.
const HostTarget* tideglassUnderside(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                                     const VkViewport& viewport,const HostTarget& prefixDepth,const HostTarget& effect,bool slime){
    unsigned draws=0,magmaDraws=0;
    const auto* visible=drawExactDepthMask(dev,cb,frame,world,ReplayMask::Surface,false,draws,slime);
    if(!visible)return nullptr;
    // The client draws slime with the magma shaders.
    const auto* magma=slime?drawExactDepthMask(dev,cb,frame,world,ReplayMask::Magma,false,magmaDraws,false):nullptr;
    const auto media=tideglassLiquidMedia(dev,state);
    TideglassLiquids liquids;
    const bool resolved=media&&(media->slime||media->magma)&&
        drawTideglassLiquids(dev,cb,frame,state,viewport,media,*visible,magma,false,liquids);
    if(slime&&!resolved)return nullptr;
    HostPass depth;
    depth.name=slime?"Tideglass slime depth":"Tideglass surface depth";
    depth.code=slime?tideglass_slime_depth_frag_spv:tideglass_surface_depth_frag_spv;
    depth.bytes=slime?sizeof tideglass_slime_depth_frag_spv:sizeof tideglass_surface_depth_frag_spv;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        depth.target=hostTarget(dev,frame,depth.name,frame.world.key.w,frame.world.key.h,VK_FORMAT_R32G32_SFLOAT);
    }
    if(!depth.target)return nullptr;
    depth.textures[0]={(resolved?liquids.waterSlime:visible)->view};
    depth.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    depth.textures[2]={prefixDepth.view};depth.textures[3]={effect.view};
    return hostDraw(dev,cb,frame,depth,nlvk::Family::Tideglass)?depth.target:nullptr;
}

// Colour and depth of the scenery below the surface, as its underside mirrors it. Row 67 must hold the surface height.
bool drawTideglassUnderwaterMirror(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const Config& config,
                                   const nlvk::static_mirror::DeviceArena& scene,float (&rows)[96][4],HostTexture& color,HostTexture& depth){
    float traceRows[ShipRowCount][4]{};
    const auto ships=bindTideglassShips(dev,frame,state,traceRows);
    const unsigned percent=tideglassReflectionPercent(config);
    const uint32_t width=water::ReflectionExtent(frame.world.key.w,percent),height=water::ReflectionExtent(frame.world.key.h,percent);
    const HostTarget *colors,*depths;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        colors=actorMirrorTarget(dev,frame,"Tideglass underwater mirror colour",width,height,VK_FORMAT_R16G16B16A16_SFLOAT,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
        depths=actorMirrorTarget(dev,frame,"Tideglass underwater mirror depth",width,height,VK_FORMAT_R32_SFLOAT,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
    }
    if(!colors||!depths)return false;
    const auto& p=state.projection;
    const float a=p.farZ/(p.farZ-p.nearZ);
    rows[56][3]=water::ReflectionReach(config.reflectionDistance);
    rows[65][1]=rows[67][1];rows[65][2]=float(width);rows[65][3]=float(height);
    rows[66][0]=a;rows[66][1]=-p.nearZ*a;
    std::memcpy(traceRows,rows,sizeof rows);
    HostPass trace;
    trace.name="Tideglass underwater mirror";
    trace.code=tideglass_underwater_mirror_spv;trace.bytes=sizeof tideglass_underwater_mirror_spv;
    trace.target=colors;trace.more[0]=depths;
    trace.rows=traceRows;trace.rowCount=ShipRowCount;
    trace.extraLayout=dev->host.staticMirror.shipPipelineLayout;
    trace.extraSet=scene.set;trace.secondExtraSet=ships.models?ships.models->set:scene.set;
    if(!hostDraw(dev,cb,frame,trace,nlvk::Family::Tideglass))return false;
    rows[65][0]=1;
    color={colors->view};depth={depths->view};
    return true;
}

// airViewport: the verified viewport of the captured scene above the surface. Empty: only the finished frame is known.
bool drawTideglassUnderwater(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                            const nlvk::AoSettings& settings,const TideglassCamera& camera,const HostTarget& effect,
                            const VkViewport& airViewport,float trackedRain,const TideglassGroundMap& ground,float storm){
    if(!settings.water)return false;
    const auto& config=settings.water->config;
    const bool slime=camera.camera==WaterHostLiquidSlime;
    const unsigned w=frame.world.key.w,h=frame.world.key.h;
    const auto* scene=hostSceneCopy(dev,cb,frame,nlvk::Family::Tideglass);
    if(!scene)return false;
    const HostTarget *neutral,*airColor=nullptr,*airDepth=nullptr;
    bool air=airViewport.width>0&&tideglassSurfaceReady(frame,cb,state,settings,airViewport);
    {
        std::lock_guard<std::mutex> guard(hostLock);
        neutral=hostTarget(dev,frame,"Tideglass neutral",1,1,VK_FORMAT_R8_UNORM);
        air=air&&tideglassPrefix(frame,airColor,airDepth);
    }
    if(!neutral||!clearTideglassNeutral(dev,cb,frame,*neutral))return false;
    const auto* underside=air?tideglassUnderside(dev,cb,frame,world,state,airViewport,*airDepth,effect,slime):nullptr;

    const auto fogRange=NorthlightWater::fogRange(state.fog.on?state.fog.x:0.f,state.fog.y,state.projection.farZ);
    const float overcast=TideglassUnderwater::overcast(storm,fogRange.end,config.overcastWater);
    auto style=ConfigFile::WaterStyle(config);
    float regionalStrength=0;
    if(slime){
        nlvk::SlimeArea area;
        const char* source="none";
        const auto region=tideglassRegionalSlime(dev,state,config,area,source);
        style=region.style;regionalStrength=region.strength;
    }else{
        const float fogColor[3]={state.fog.r,state.fog.g,state.fog.b};
        style=TideglassUnderwater::weathered(style,fogColor,overcast);
    }
    const float rain=config.testRain>=0.f?config.testRain:trackedRain;
    const VkViewport whole{0,0,float(w),float(h),0,settings.depthMax};
    float c[96][4]{};
    tideglassSurfaceRows(c,state,config,style,air?airViewport:whole,w,h,rain,storm,ground,!slime);
    TideglassRippleSurface ripple;
    if(settings.tideglassRipples&&config.ripples)
        ripple=advanceTideglassRipples(dev,cb,frame,world,state,config,*neutral,slime,regionalStrength,ground,air?airDepth:nullptr,c);
    else tideglassRipplesReset(dev);
    tideglassRippleRows(c,ripple);
    auto set=[&](unsigned slot,float x,float y,float z,float a){c[slot][0]=x;c[slot][1]=y;c[slot][2]=z;c[slot][3]=a;};
    if(slime){
        c[23][0]=config.slimeVisibility;
        std::copy_n(config.slimeInsideDeepColor,3,c[28]);
        std::copy_n(config.slimeInsideColor,3,c[30]);
    }else{
        std::copy_n(config.twilightShallowColor,3,c[30]);
        c[30][3]=NorthlightTideglassX64::goldenHour(state.dayFraction);
        c[31][3]=overcast;
    }
    set(29,slime?config.slimeWindow:config.underwaterWindow,float(config.underwaterDebug),
        slime?config.slimeGlancingMirror:config.underwaterGlancingMirror,slime?1.f:0.f);
    const float daylight=1-NorthlightRegionalFog::nightFactor(state.dayFraction);
    const auto light=TideglassUnderwater::lighting(!slime,camera.depth,style.gradientDepth,config.underwaterDaylight?daylight:0.f);
    set(66,0,0,light.daylight,light.distanceAsDepth);
    set(67,1,state.position[2]+camera.depth,underside?2.f:0.f,0);

    HostPass pass;
    std::fill(std::begin(pass.textures),std::end(pass.textures),HostTexture{neutral->view});
    const HostTexture depth{frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const HostTexture surface{underside?underside->view:neutral->view};
    pass.textures[1]=air?HostTexture{airDepth->view}:depth;
    if(ripple.state)pass.textures[6]={ripple.state->view,true};
    if(!slime&&ground.bed.view&&ground.liquid){pass.textures[7]=ground.bed;pass.textures[8]=ground.shore;}

    using TideglassUnderwater::Shader;
    // Only the loaded world counts as scenery down here. Without it the view falls back to the plain underside.
    auto reflection=water::SelectReflection(config);
    std::shared_ptr<const nlvk::static_mirror::DeviceArena> scenery;
    if(reflection.producer==water::ReflectionProducer::Owned){
        if(settings.tideglassUnderwaterScenery&&config.reflectionProducer==3)scenery=tideglassReflectedScene(dev,frame,state,config);
        reflection=water::ResolveReflection(reflection,scenery!=nullptr);
    }
    const auto wanted=TideglassUnderwater::passes(slime,config.sharedUnderwaterFoam,config.underwaterScenery,reflection.screen);
    HostTexture mirrorColor=pass.textures[12],mirrorDepth=pass.textures[13];
    const bool mirror=wanted.scenery&&scenery&&
        drawTideglassUnderwaterMirror(dev,cb,frame,state,config,*scenery,c,mirrorColor,mirrorDepth);

    float rows[WakeRowCount][4]{};
    std::memcpy(rows,c,sizeof c);
    const unsigned boats=settings.tideglassWakes&&!slime?bindTideglassWakes(dev,state,rows):0;
    pass.rows=rows;pass.rowCount=boats?uint32_t(WakeRowCount):uint32_t(std::size(c));

    const HostTarget* foam=nullptr;
    if(wanted.foam){
        HostPass cover=pass;
        cover.name="Tideglass underwater foam";
        cover.code=tideglass_underwater_foam_spv;cover.bytes=sizeof tideglass_underwater_foam_spv;
        {
            std::lock_guard<std::mutex> guard(hostLock);
            cover.target=hostTarget(dev,frame,"Tideglass underwater foam",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        }
        cover.textures[0]=surface;
        if(cover.target&&hostDraw(dev,cb,frame,cover,nlvk::Family::Tideglass))foam=cover.target;
    }

    pass.name="Tideglass underwater";
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    pass.textures[0]=depth;
    pass.textures[2]={(air?airColor:scene)->view,true};pass.textures[3]={scene->view};
    pass.textures[15]={effect.view};
    const auto draw=[&](Shader shader){
        const bool foamed=shader==Shader::Foam||shader==Shader::Scenery;
        const bool mirrored=shader==Shader::Scenery||shader==Shader::SlimeScenery;
        pass.textures[10]=foamed?surface:HostTexture{neutral->view};
        pass.textures[11]=foamed?HostTexture{foam->view}:surface;
        pass.textures[12]=mirrored?mirrorColor:HostTexture{neutral->view};
        pass.textures[13]=mirrored?mirrorDepth:HostTexture{neutral->view};
        switch(shader){
            case Shader::Foam:pass.code=tideglass_underwater_shared_spv;pass.bytes=sizeof tideglass_underwater_shared_spv;break;
            case Shader::Scenery:pass.code=tideglass_underwater_scenery_spv;pass.bytes=sizeof tideglass_underwater_scenery_spv;break;
            case Shader::SlimeScenery:pass.code=tideglass_slime_underwater_scenery_spv;pass.bytes=sizeof tideglass_slime_underwater_scenery_spv;break;
            default:pass.code=tideglass_underwater_spv;pass.bytes=sizeof tideglass_underwater_spv;
        }
        return hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass);
    };
    auto shader=TideglassUnderwater::shader(slime,foam!=nullptr,wanted.scenery);
    if(!draw(shader)){
        if(shader==Shader::Basic||!draw(Shader::Basic))return false;
        shader=Shader::Basic;
    }
    const bool mirrored=mirror&&(shader==Shader::Scenery||shader==Shader::SlimeScenery);
    static std::atomic<unsigned> logged{0};
    const unsigned bit=1u<<(unsigned(shader)|(slime?4u:0u)|(air?8u:0u)|(mirrored?16u:0u));
    if(!(logged.fetch_or(bit,std::memory_order_relaxed)&bit)){
        constexpr const char* names[]{"basic","foam","scenery","slime-scenery"};
        logf("TIDEGLASS underwater active medium=%s depth=%.2f source=%s view=%s shader=%s mirror=%s",slime?"slime":"water",camera.depth,
             camera.source,air?"air":"scene",names[unsigned(shader)],mirrored?"world":"none");
    }
    record(cb,"NORTHLIGHT_TIDEGLASS_UNDERWATER_PASS");
    if(mirrored)record(cb,"NORTHLIGHT_TIDEGLASS_UNDERWATER_MIRROR_PASS");
    return true;
}
