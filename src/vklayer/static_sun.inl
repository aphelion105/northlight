#include "StaticSunComposite_frag.h"
#include "static_sun_map_frag.h"
#include "static_sun_map_vert.h"
#include "static_sun_far.inl"
#include "StaticSunCompositeExternal_frag.h"
#include "static_sun_convert_frag.h"
#include "static_sun_convert_actor_frag.h"

constexpr uint32_t SunMapSize=1024;
using SunRasterRows=float[4][4];

struct StaticSunFrame {
    const HostTarget *nearMap=nullptr,*farMap=nullptr;
    float nearRows[3][4]{},farRows[3][4]{};
    float nearOffset[3]{},farOffset[3]{};
    float fade[4]{};
    float strength=0;
    // Set by drawStaticSun (render maps) for drawStaticSunApply, which runs after the pre-AO copy.
    const HostTarget *normals=nullptr;
    // Actor casters (step 9): merged into the cascades' converted maps, and the detail map with its D3D9 c68 rows.
    const HostTarget *nearActors=nullptr,*farActors=nullptr,*detailMap=nullptr;
    float actorMatrix[16]{};
    float sunFade=0;
    // D3D9-form light matrices (c7/c11), the quantised sun direction and the far extent for the compiled receiver.
    float nearMatrix[16]{},farMatrix[16]{},sunDirection[3]{},farRadius=NorthlightShadowCascades::FarRadius;
    bool mapsReady=false;
    // Direction crossfade (step 7a), per cascade: set while the cascade's slot fades. The history is the old map in D3D9's form.
    bool fading[2]={};
    float fadeWeight[2]={1.f,1.f},farDirection[3]{},previousDirection[2][3]{};
    NorthlightWorldMath::ShadowFrame previousFrame[2];
    const HostTarget* history[2]={};
    // Set by drawStaticSunVisibility: this frame's world normals and directional visibility (the lighting buffer reads them).
    const HostTarget* visibility=nullptr;
    bool normalsDrawn=false;
};

// Per-device cascade cadence: the kept maps, the rows they were drawn with and what they were drawn from.
struct SunDeviceCascades {
    nlvk::SunCascadeState state;
    const HostTarget* targets[2]={};
    const void* casters[2]={};
    const void* farTerrain=nullptr;   // the terrain arena the far map was drawn from
    float actorCenter[3]{};bool actorCenterValid=false; // the detail map's leashed centre
};
std::unordered_map<Device*,SunDeviceCascades> sunDeviceCascades;
// Rasters the selected actors for this frame's cascades (actor_shadow_draw.inl): the detail map, and the casters
// merged into the near and far maps.
void drawSunActors(Device*,VkCommandBuffer,HostFrame&,const OpenPass&,const nlvk::FrameState&,const nlvk::AoSettings&,
                   SunDeviceCascades&,const nlvk::SunCascadeState&,const nlvk::SunMatrixRows& nearRows,const nlvk::SunMatrixRows* farRows,
                   NorthlightGI::Vec3 direction,StaticSunFrame&);

#include "static_sun_receiver.inl"

// The fade's clock: GetTickCount like D3D9's visualTime(); the offscreen fixture steps it by environment.
uint32_t sunClockMs(){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* now=getenv("NORTHLIGHT_TEST_SUN_CLOCK_MS"))return uint32_t(std::strtoul(now,nullptr,10));
#endif
    return uint32_t(GetTickCount());
}

// One line per fade start: the direction fade is rare and the line shows the quantised direction that reached the layer.
void logSunFade(const char* cascade,const nlvk::SunFade& fade,NorthlightGI::Vec3 direction){
    logf("STATICSUN fade start cascade=%s weight=%.2f direction=%.5f,%.5f,%.5f",cascade,fade.slot.weight(),direction.x,direction.y,direction.z);
}

bool rasterStaticSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const DeviceArena& casters,
                     const HostTarget& target,const SunRasterRows& rows,const char* name,bool keep=false){
    HostPass pass;
    pass.name=name;pass.code=static_sun_map_frag_spv;pass.bytes=sizeof static_sun_map_frag_spv;
    pass.vertexCode=static_sun_map_vert_spv;pass.vertexBytes=sizeof static_sun_map_vert_spv;
    pass.vertexCount=casters.faceCount*3;pass.target=&target;pass.clearTarget=!keep;pass.loadTarget=keep;   // keep: add to the map an earlier arena drew
    pass.extraLayout=dev->host.staticMirror.pipelineLayout;pass.extraSet=casters.set;
    pass.rows=rows;pass.rowCount=std::size(rows);
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,VK_COLOR_COMPONENT_R_BIT};
    return hostDraw(dev,cb,frame,pass);
}

bool drawStaticSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,StaticSunFrame& output){
    auto nearCasters=staticSunNearCasters(dev,state);
    float knownFarRadius=NorthlightShadowCascades::FarRadius;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto known=sunDeviceCascades.find(dev);
        if(known!=sunDeviceCascades.end())knownFarRadius=known->second.state.farRadius;
    }
    auto farCasters=settings.staticShadowFar?staticSunFarCasters(dev,state,knownFarRadius):nullptr;
    auto terrainCasters=settings.staticShadowFar?staticSunTerrainCasters(dev,state):nullptr;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Let the offscreen fixture publish its tiny generated caches in a single recording.
    if(const char* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");pose&&!std::strncmp(pose,"static-sun",10)){
        {
            std::lock_guard<std::mutex> guard(hostLock);
            if(dev->host.staticSunNear.pending.valid())dev->host.staticSunNear.pending.wait();
            if(dev->host.staticSunFar.pending.valid())dev->host.staticSunFar.pending.wait();
            if(dev->host.staticSunTerrain.pending.valid())dev->host.staticSunTerrain.pending.wait();
        }
        if(!nearCasters)nearCasters=staticSunNearCasters(dev,state);
        if(!farCasters&&settings.staticShadowFar)farCasters=staticSunFarCasters(dev,state,knownFarRadius);
        if(!terrainCasters&&settings.staticShadowFar)terrainCasters=staticSunTerrainCasters(dev,state);
    }
#endif
    if(!nearCasters||!nearCasters->faceCount)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *nearMap,*farMap=nullptr,*normals;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        nearMap=hostTarget(dev,frame,"static sun map",SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
        if(farCasters||terrainCasters)farMap=hostTarget(dev,frame,"static sun far map",SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
        if(!nearMap||!normals)return false;
        try {
            auto& pins=frame.staticMirrorPins;
            for(const auto& casters:{nearCasters,farCasters,terrainCasters})
                if(casters&&std::find(pins.begin(),pins.end(),casters)==pins.end())pins.push_back(casters);
        }catch(const std::bad_alloc&){return false;}
    }

    using namespace NorthlightGI;
    const Vec3 sun(state.lightDirection[0],state.lightDirection[1],state.lightDirection[2]);
    SunDeviceCascades* cascades;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        try {cascades=&sunDeviceCascades[dev];}catch(const std::bad_alloc&){return false;}
    }
    auto& sunState=cascades->state;
    const float forward[3]={state.inverseView[8],state.inverseView[9],state.inverseView[10]};
    const uint32_t now=sunClockMs();
    const Vec3 center=nlvk::sunCascadePivot(sunState,state.position,forward,settings.shadow.pivotCorrection!=0,now,state.map);
    ++sunState.passes;
    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    const bool logCascades=sunState.logDue(present);
    nlvk::SunCascadeInput request;
    request.center=center;request.rawSun=sun;
    request.directionSteps=std::max(1u,unsigned(settings.shadow.directionSteps));
    request.nearInterval=std::max(1u,unsigned(settings.shadow.nearInterval));
    request.farInterval=std::max(1u,unsigned(settings.shadow.farInterval));
    request.actorShadows=settings.actorShadows;request.presentFrame=present;
    request.alignFarShadows=NorthlightFrameParityClock::alignFarShadowPresents();
    request.cascade=0;request.radius=NorthlightShadowCascades::NearRadius;
    request.mapUsable=cascades->targets[0]==nearMap&&cascades->casters[0]==nearCasters.get();
    const auto nearStep=nlvk::beginSunCascade(sunState,request,now);
    const auto& nearPlan=nearStep.plan;
    if(logCascades)logf("STATICSUN cascade near action=%c reason=%s interval=%u",nearPlan.action,nearPlan.reason?nearPlan.reason:"none",nearPlan.interval);
    // The old map becomes the fade's history before the raster below overwrites it.
    const HostTarget* history[2]={};
    if(nearStep.preserve)history[0]=convertSunMap(dev,cb,frame,*nearMap,"static sun history near","static sun history near convert");
    if(nearPlan.render&&!rasterStaticSun(dev,cb,frame,*nearCasters,*nearMap,nearPlan.rows,"static sun map")){
        nlvk::sunCascadeFailed(sunState,0);return false;
    }
    if(nlvk::finishSunCascade(sunState,0,nearStep,now,history[0]!=nullptr)&&nearStep.preserve)logSunFade("near",sunState.fade[0],nearPlan.direction);
    cascades->targets[0]=nearMap;cascades->casters[0]=nearCasters.get();
    nlvk::SunMatrixRows farRows{};float farRadius=NorthlightShadowCascades::FarRadius;
    if(farMap){
        {   // Terrain ground and reach let flight growth widen the far cascade (D3D9: flightCoverage).
            std::lock_guard<std::mutex> guard(hostLock);
            const auto& loaded=dev->host.staticSunTerrain;
            sunState.terrainGround=terrainCasters?loaded.ground:std::numeric_limits<float>::quiet_NaN();
            sunState.terrainReach=terrainCasters?loaded.reach:0.f;
        }
        const auto coverage=nlvk::sunFarCoverage(sunState,center);
        farRadius=coverage.radius;
        request.cascade=1;request.center=coverage.center;request.radius=farRadius;request.nearRenderedFresh=nearPlan.render;
        request.mapUsable=cascades->targets[1]==farMap&&cascades->casters[1]==farCasters.get()&&cascades->farTerrain==terrainCasters.get();
        const auto farStep=nlvk::beginSunCascade(sunState,request,now);
        const auto& farPlan=farStep.plan;
        if(logCascades)logf("STATICSUN cascade far action=%c reason=%s interval=%u",farPlan.action,farPlan.reason?farPlan.reason:"none",farPlan.interval);
        std::memcpy(farRows,farPlan.rows,sizeof farRows);
        if(farStep.preserve)history[1]=convertSunMap(dev,cb,frame,*farMap,"static sun history far","static sun history far convert");
        // Models first (clearing the map), then the terrain arena added to it; either may be absent.
        bool farDrawn=true;
        if(farPlan.render){
            if(farCasters)farDrawn=rasterStaticSun(dev,cb,frame,*farCasters,*farMap,farPlan.rows,"static sun far map");
            if(farDrawn&&terrainCasters)farDrawn=rasterStaticSun(dev,cb,frame,*terrainCasters,*farMap,farPlan.rows,"static sun far terrain map",farCasters!=nullptr);
        }
        if(!farDrawn){
            nlvk::sunCascadeFailed(sunState,1);farMap=nullptr;
        }else{
            if(nlvk::finishSunCascade(sunState,1,farStep,now,history[1]!=nullptr)&&farStep.preserve)logSunFade("far",sunState.fade[1],farPlan.direction);
            cascades->targets[1]=farMap;cascades->casters[1]=farCasters.get();cascades->farTerrain=terrainCasters.get();
        }
    }else{nlvk::sunCascadeFailed(sunState,1);cascades->targets[1]=nullptr;cascades->farTerrain=nullptr;}
    const auto& nearRows=nearPlan.rows;

    output.nearMap=nearMap;output.farMap=farMap;
    std::memcpy(output.nearRows,nearRows,sizeof output.nearRows);
    for(unsigned i=0;i<3;++i)output.nearOffset[i]=state.position[i]-nearRows[3][i];
    // D3D9's near-to-far blend band (shadowNearBlend): full near to .72 of its radius, far only past .90.
    output.fade[0]=NorthlightShadowCascades::NearRadius*.72f;output.fade[1]=NorthlightShadowCascades::NearRadius*.9f;
    if(farMap){
        std::memcpy(output.farRows,farRows,sizeof output.farRows);
        for(unsigned i=0;i<3;++i)output.farOffset[i]=state.position[i]-farRows[3][i];
        output.fade[2]=farRadius*(5.f/6.f);
        output.fade[3]=farRadius;
    }
    // At low sun angles distant off-cache geometry can cast into this crop.
    const float sunFade=std::clamp((sun.z-.15f)*10.f,0.f,1.f);
    output.strength=settings.staticShadows*.01f*sunFade;
    output.sunFade=sunFade;
    output.normals=normals;
    // The kept frames, in D3D9's matrix form: camera-independent world rows, so the compiled receiver needs no anchor.
    NorthlightWorldMath::shadowMatrixFrom(sunState.cascade[0].frame,NorthlightShadowCascades::NearRadius,output.nearMatrix);
    if(farMap)NorthlightWorldMath::shadowMatrixFrom(sunState.cascade[1].frame,farRadius,output.farMatrix);
    output.farRadius=farRadius;
    // The kept maps' own directions: a reused map pairs with the direction it was drawn for, not the one just quantised.
    const auto keptNear=sunState.cascade[0].direction,keptFar=farMap?sunState.cascade[1].direction:keptNear;
    output.sunDirection[0]=keptNear.x;output.sunDirection[1]=keptNear.y;output.sunDirection[2]=keptNear.z;
    output.farDirection[0]=keptFar.x;output.farDirection[1]=keptFar.y;output.farDirection[2]=keptFar.z;
    for(unsigned c=0;c<2;++c){
        const auto& fade=sunState.fade[c];
        const HostTarget* old=nullptr;
        if((c==0||farMap)&&fade.slot.fading()){
            std::lock_guard<std::mutex> guard(hostLock);
            old=hostExistingTarget(frame,c?"static sun history far":"static sun history near",SunMapSize,SunMapSize,VK_FORMAT_R32_SFLOAT);
        }
        output.fading[c]=old!=nullptr;
        if(!old)continue;
        const auto previous=fade.slot.previous();
        output.history[c]=old;output.fadeWeight[c]=fade.slot.weight();output.previousFrame[c]=fade.previous;
        output.previousDirection[c][0]=previous.x;output.previousDirection[c][1]=previous.y;output.previousDirection[c][2]=previous.z;
    }
    if(settings.actorShadows)drawSunActors(dev,cb,frame,world,state,settings,*cascades,sunState,nearRows,farMap?&farRows:nullptr,keptNear,output);
    output.mapsReady=true;
    return true;
}

// The apply's rows and resolve pass, built by the visibility half and read by the composite half.
struct StaticSunApplyWork {
    float rows[116][4]{};
    HostPass resolve;
};

// Visibility half of the apply: the scene copy, world normals and the D3D9 receiver's directional visibility (output.visibility).
// The lighting buffer reads the same visibility without the composite half below.
bool drawStaticSunVisibility(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                             const nlvk::AoSettings& settings,const HostTarget& water,StaticSunFrame& output,
                             StaticSunApplyWork& work){
    if(!output.mapsReady)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *farMap=output.farMap,*normals=output.normals;
    const float sunFade=output.sunFade;
    const auto* scene=hostSceneCopy(dev,cb,frame,"scene","static sun copy");
    if(!scene)return false;
    const auto& projection=state.projection;
    auto& rows=work.rows;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(output.nearOffset,3,rows[6]);
    std::memcpy(rows[7],output.nearRows,sizeof output.nearRows);
    rows[14][0]=rows[14][2]=1.f;
    std::copy_n(state.lightDirection,3,rows[16]);
    std::copy_n(state.direct,3,rows[17]);std::copy_n(state.ambient,3,rows[18]);
    NorthlightDirectionalShadow::Tuning(settings.staticShadows,settings.staticShadowSoftness,
                                        settings.staticShadowContactRadius).write(rows[21]);
    const auto& fog=state.fog;
    if(fog.on&&fog.x<0.f){
        rows[23][0]=(1.f-fog.y)/fog.x;rows[23][1]=-fog.y/fog.x;
        rows[24][0]=fog.r;rows[24][1]=fog.g;rows[24][2]=fog.b;rows[24][3]=fog.power;
    }
    std::copy_n(output.fade,4,rows[38]);
    if(farMap){
        std::memcpy(rows[34],output.farRows,sizeof output.farRows);
        std::copy_n(output.farOffset,3,rows[37]);
        rows[39][0]=1.f;
    }
    rows[76][0]=sunFade;rows[76][1]=1.f;
    // D3D9's inline lighting terms for the receiver's visibility: ShadowStrength/100 (c115.x) and GridInfo.z (c20.z).
    rows[115][0]=settings.staticShadows*.01f;
    rows[20][2]=NorthlightDirectionalShadow::receiverGain(settings.staticShadows);

    HostPass& resolve=work.resolve;
    resolve.name="world normals";resolve.code=world_normals_frag_spv;resolve.bytes=sizeof world_normals_frag_spv;
    resolve.target=normals;resolve.rows=rows;resolve.rowCount=std::size(rows);
    resolve.textures[0]={scene->view};
    resolve.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,resolve))return false;
    output.normalsDrawn=true;
    const HostTarget* visibility=drawSunReceiver(dev,cb,frame,state,settings,water,output);
    if(!visibility)return false;
    output.visibility=visibility;
    return true;
}

// Composite half of the apply: shades the scene with the visibility the first half produced.
bool drawStaticSunResolve(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                          const HostTarget& water,const HostTarget& effect,const StaticSunFrame& output,StaticSunApplyWork& work){
    const HostTarget *nearMap=output.nearMap,*farMap=output.farMap,*normals=output.normals,*visibility=output.visibility;
    HostPass& resolve=work.resolve;
    resolve.name="static sun resolve";resolve.code=StaticSunCompositeExternal_frag_spv;resolve.bytes=sizeof StaticSunCompositeExternal_frag_spv;
    resolve.target=nullptr;resolve.textures[2]={water.view};resolve.textures[3]={effect.view};
    // The shared resolver statically declares every cascade. Disabled cascades
    // still require valid descriptors even though their coverage flags are off.
    for(unsigned binding=5;binding<=12;++binding)resolve.textures[binding]={nearMap->view};
    if(farMap)resolve.textures[7]={farMap->view};
    resolve.textures[14]={normals->view};resolve.textures[15]={visibility->view,true};
    resolve.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,resolve))return false;
    if(farMap){
        if(!dev->host.staticSunFar.drawn.exchange(true))
            logf("STATICSUN far active map=%s strength=%u",state.map,settings.staticShadows);
        record(cb,"NORTHLIGHT_STATIC_SUN_FAR_PASS");
    }
    return true;
}

// Apply half of the static sun: D3D9 shades shadows after its pre-AO copy, so the caller runs this after that copy.
bool drawStaticSunApply(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const HostTarget& water,const HostTarget& effect,
                        StaticSunFrame& output){
    StaticSunApplyWork work;
    return drawStaticSunVisibility(dev,cb,frame,state,settings,water,output,work)&&
           drawStaticSunResolve(dev,cb,frame,state,settings,water,effect,output,work);
}
