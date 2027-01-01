#include "StaticSunComposite_frag.h"
#include "static_sun_map_frag.h"
#include "static_sun_map_vert.h"
#include "static_sun_far.inl"
#include "StaticSunCompositeExternal_frag.h"
#include "static_sun_convert_frag.h"
#include "static_sun_convert_actor_frag.h"

constexpr uint32_t SunMapSize=1024;
inline unsigned sunMapResolutionSlot(uint32_t size){return size==512u?0u:size==2048u?2u:size==4096u?3u:1u;}
using SunRasterRows=float[4][4];

struct StaticSunSource {
    const HostTarget *nearMap=nullptr,*farMap=nullptr;
    float nearRows[3][4]{},farRows[3][4]{};
    float nearOffset[3]{},farOffset[3]{};
    float fade[4]{};
    float strength=0;
    // Actor casters (step 9): merged into the cascades' converted maps, and the detail map with its D3D9 c68 rows.
    const HostTarget *nearActors=nullptr,*farActors=nullptr,*detailMap=nullptr;
    float actorMatrix[16]{};
    float sunFade=0;
    // D3D9-form light matrices (c7/c11), the quantised source direction and the far extent for the compiled receiver.
    float nearMatrix[16]{},farMatrix[16]{},direction[3]{},farRadius=NorthlightShadowCascades::FarRadius;
    uint32_t mapSize=SunMapSize;
    bool mapsReady=false,farConverted=false;
    bool actorCoverage=false;
    // Direction crossfade (step 7a), per cascade: set while the cascade's slot fades. The history is the old map in D3D9's form.
    bool fading[2]={};
    float fadeWeight[2]={1.f,1.f},farDirection[3]{},previousDirection[2][3]{},previousRadius[2]{};
    NorthlightWorldMath::ShadowFrame previousFrame[2];
    const HostTarget* history[2]={};
};

struct StaticSunStats {
    unsigned cascadesRendered=0,cascadesReused=0;
    unsigned terrainDraws=0;
    unsigned actorDirect=0,actorIndirect=0;
    unsigned actorMaps=0;
    unsigned farSources=0,detailSources=0;
};

struct StaticSunFrame {
    StaticSunSource sources[2];   // 0 = sun, 1 = moon
    StaticSunStats stats;
    nlvk::TemporalHistory::Snapshot* recording=nullptr;
    bool required[2]{};
    bool farRequired=false,farTerrain=false;
    // Set by drawStaticSun (render maps) for drawStaticSunApply, which runs after the pre-AO copy.
    const HostTarget *normals=nullptr,*modelNormals=nullptr;
    // Set by drawStaticSunVisibility: this frame's world normals and dual-channel directional visibility (.r sun, .g moon).
    const HostTarget* visibility=nullptr;
    bool normalsDrawn=false;
    bool anyReady()const{return sources[0].mapsReady||sources[1].mapsReady;}
    void stageReplacement(nlvk::ShadowHandoff::Pending request,bool applied,nlvk::ShadowHandoff* immediate=nullptr)const{
        if((!recording&&!immediate)||!applied||!visibility||(!required[0]&&!required[1]))return;
        // A missing moon during a crossfade still permits the sun pass. It
        // cannot justify hiding the stock shadows for the whole receiver.
        for(unsigned i=0;i<2;++i)if(required[i]){
            const auto& source=sources[i];
            if(!source.mapsReady||!source.nearMap)return;
            // The receiver lights uncovered far cells if the far map or
            // its conversion failed. Keep the stock contribution there.
            if(farRequired&&!source.farConverted)return;
            if(!source.actorCoverage||(farRequired&&!source.farActors))request.keepActorPolicy();
        }
        // A models-only far map can carry actor shadows while the terrain
        // arena is still loading. Keep the user's terrain policy until then.
        if(farRequired&&!farTerrain)request.keepTerrainPolicy();
        if(recording)recording->sunHandoff=request;
        else immediate->publish(request);
    }
};

using SunSourceCascades=HostState::SunSourceCascades;
using SunDeviceCascades=HostState::SunDeviceCascades;
nlvk::TemporalHistory::Snapshot* temporalRecording(Device*,VkCommandBuffer,HostFrame&,uint64_t);

// Rasters the selected actors for one source's cascades (actor_shadow_draw.inl): the detail map, and the casters
// merged into the near and far maps.
bool actorSelfPosition(Device*,unsigned present,float (&out)[3]);
struct ActorCpuTimer;
void drawSunActors(Device*,VkCommandBuffer,HostFrame&,const OpenPass&,const nlvk::FrameState&,const nlvk::AoSettings&,
                   unsigned source,SunSourceCascades&,const nlvk::SunCascadeState&,const nlvk::SunMatrixRows& nearRows,const nlvk::SunMatrixRows* farRows,
                   NorthlightGI::Vec3 direction,StaticSunSource&,ActorCpuTimer&,StaticSunStats&);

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
    auto* pages=casters.sunPages.get();
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_TEST_FULL_SUN"))pages=nullptr;
#endif
    const nlvk::SunPageDraw draw(rows,casters.faceCount,pages);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(pages)logf("STATICSUN pages total=%u submitted=%u",casters.faceCount,draw.faces);
#endif
    // Still clear (or load the previous arena) when all pages were rejected.
    pass.vertexCount=draw.faces*3;pass.target=&target;pass.clearTarget=!keep;pass.loadTarget=keep;
    pass.extraLayout=dev->host.staticMirror.pipelineLayout;pass.extraSet=casters.set;
    pass.rows=draw.rows;pass.rowCount=draw.rowCount;
    pass.blend={VK_TRUE,VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,
                VK_BLEND_FACTOR_ONE,VK_BLEND_FACTOR_ONE,VK_BLEND_OP_MAX,VK_COLOR_COMPONENT_R_BIT};
    return hostDraw(dev,cb,frame,pass,nlvk::Family::Shadows);
}

bool drawStaticSun(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,const nlvk::FrameState& state,
                   const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,StaticSunFrame& output,ActorCpuTimer& cpuTimer){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    const bool skyDual=settings.skyParity&&sky.valid;
    const bool active[2]={
        skyDual?sky.sourceActive[0]:(state.lightDirection[2]>.15f),
        skyDual&&sky.sourceActive[1]
    };
    if(!active[0]&&!active[1])return false;
    output.required[0]=active[0];output.required[1]=active[1];
    output.farRequired=settings.staticShadowFar;
    auto nearCasters=staticSunNearCasters(dev,state);
    auto* recording=nearCasters?temporalRecording(dev,cb,frame,state.serial):nullptr;
    float knownFarRadius=NorthlightShadowCascades::FarRadius;
    if(recording){
        const auto& known=dev->host.sunCascades[recording->sunSlot];
        for(unsigned src=0;src<2;++src)
            if(active[src])knownFarRadius=std::max(knownFarRadius,known.sources[src].state.farRadius);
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
        if(!nearCasters){
            nearCasters=staticSunNearCasters(dev,state);
            if(nearCasters)recording=temporalRecording(dev,cb,frame,state.serial);
        }
        if(!farCasters&&settings.staticShadowFar)farCasters=staticSunFarCasters(dev,state,knownFarRadius);
        if(!terrainCasters&&settings.staticShadowFar)terrainCasters=staticSunTerrainCasters(dev,state);
    }
#endif
    if(!nearCasters||!nearCasters->faceCount)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget* normals=nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
        if(!normals)return false;
        try {
            auto& pins=frame.staticMirrorPins;
            for(const auto& casters:{nearCasters,farCasters,terrainCasters})
                if(casters&&std::find(pins.begin(),pins.end(),casters)==pins.end())pins.push_back(casters);
            if(recording&&!frame.sunMapOwner)frame.sunMapOwner=++dev->host.nextSunMapOwner;
        }catch(const std::bad_alloc&){return false;}
    }
    output.normals=normals;
    output.recording=recording;
    output.farTerrain=terrainCasters&&terrainCasters->faceCount;

    // Only the admitted primary may update the shared maps. Copy once for
    // this recording, including when it contains several world passes.
    // Reset/discard leaves the submitted bank and GPU image contents intact.
    auto& host=dev->host;
    if(recording&&recording->sunSlot==host.temporal.submitted.sunSlot){
        const unsigned next=recording->sunSlot^1u;
        try{host.sunCascades[next]=host.sunCascades[recording->sunSlot];}
        catch(const std::bad_alloc&){return false;}
        recording->sunSlot=next;
    }
    std::optional<SunDeviceCascades> isolated;
    auto& deviceCascades=recording?host.sunCascades[recording->sunSlot]:isolated.emplace();

    using namespace NorthlightGI;
    const float forward[3]={state.inverseView[8],state.inverseView[9],state.inverseView[10]};
    const uint32_t now=sunClockMs();
    const unsigned present=unsigned(presents.load(std::memory_order_relaxed));
    float selfAt[3]={};
    const bool hasSelf=actorSelfPosition(dev,present,selfAt);

    const uint32_t mapSize=settings.shadow.sunMapSize();
    const unsigned resSlot=sunMapResolutionSlot(mapSize);
    for(unsigned src=0;src<2;++src){
        if(!active[src])continue;
        const char* nearName=src?"static moon map":"static sun map";
        const char* farName=src?"static moon far map":"static sun far map";
        const char* histNearName=src?"static moon history near":"static sun history near";
        const char* histFarName=src?"static moon history far":"static sun history far";
        const char* histNearPass=src?"static moon history near convert":"static sun history near convert";
        const char* histFarPass=src?"static moon history far convert":"static sun history far convert";
        const HostTarget *nearMap=nullptr,*farMap=nullptr,*farHistory=nullptr;
        bool farCreated=false;
        {
            std::lock_guard<std::mutex> guard(hostLock);
            // A reusable or overlapping recording renders fresh maps. It
            // cannot overwrite this frame's last submitted near/far images.
            const char* localNear=src?"isolated moon map":"isolated sun map";
            const char* localFar=src?"isolated moon far map":"isolated sun far map";
            nearMap=hostTarget(dev,frame,recording?nearName:localNear,mapSize,mapSize,VK_FORMAT_R32_SFLOAT);
            if(farCasters||terrainCasters){
                // The device's far map keeps FarShadowInterval reuse across the client's rotating command buffers.
                if(recording&&dev->host.worldQueues.shared()){
                    farMap=hostDeviceTarget(dev,dev->host.sunFar[resSlot][src],mapSize,mapSize,VK_FORMAT_R32_SFLOAT,&farCreated);
                    farHistory=farMap?hostDeviceTarget(dev,dev->host.sunFarHistory[resSlot][src],mapSize,mapSize,VK_FORMAT_R32_SFLOAT):nullptr;
                    if(!farHistory)farMap=nullptr;
                }
                if(!farMap)farMap=hostTarget(dev,frame,recording?farName:localFar,mapSize,mapSize,VK_FORMAT_R32_SFLOAT);
            }
        }
        if(!nearMap)continue;

        const float* dirPtr=skyDual?sky.sourceDirections[src]:state.lightDirection;
        const Vec3 dir(dirPtr[0],dirPtr[1],dirPtr[2]);
        auto& cascades=deviceCascades.sources[src];
        auto& sunState=cascades.state;
        if(sunState.map!=state.map)cascades.actorCenterValid=false;
        const Vec3 center=nlvk::sunCascadePivot(sunState,state.position,forward,settings.shadow.pivotCorrection!=0,now,state.map,hasSelf?selfAt:nullptr);
        ++sunState.passes;
        const bool logCascades=NorthlightDiagnostics::enabled()&&sunState.logDue(present);
        nlvk::SunCascadeInput request;
        request.center=center;request.rawSun=dir;
        request.directionSteps=std::max(1u,unsigned(settings.shadow.directionSteps));
        request.nearInterval=std::max(1u,unsigned(settings.shadow.nearInterval));
        request.farInterval=std::max(1u,unsigned(settings.shadow.farInterval));
        request.actorShadows=settings.actorShadows;request.presentFrame=present;
        request.alignFarShadows=NorthlightFrameParityClock::alignFarShadowPresents();
        request.cascade=0;request.radius=NorthlightShadowCascades::NearRadius;request.mapSize=mapSize;
        request.mapUsable=recording&&cascades.inputs[0].matches(frame.sunMapOwner,mapSize,nearCasters);
        const auto nearStep=nlvk::beginSunCascade(sunState,request,now);
        const auto& nearPlan=nearStep.plan;
        if(logCascades)logf("STATICSUN cascade near action=%c reason=%s interval=%u source=%u",nearPlan.action,nearPlan.reason?nearPlan.reason:"none",nearPlan.interval,src);
        // The old map becomes the fade's history before the raster below overwrites it.
        const HostTarget* history[2]={};
        if(nearStep.preserve)history[0]=convertSunMap(dev,cb,frame,*nearMap,histNearName,histNearPass);
        if(nearPlan.render&&!rasterStaticSun(dev,cb,frame,*nearCasters,*nearMap,nearPlan.rows,nearName)){
            nlvk::sunCascadeFailed(sunState,0);continue;
        }
        if(nearPlan.render)++output.stats.cascadesRendered;
        else ++output.stats.cascadesReused;
        if(nlvk::finishSunCascade(sunState,0,nearStep,now,history[0]!=nullptr)&&nearStep.preserve)logSunFade("near",sunState.fade[0],nearPlan.direction);
        cascades.inputs[0]={frame.sunMapOwner,mapSize,nearCasters,{}};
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
            const uint64_t farOwner=farHistory?0:frame.sunMapOwner;
            request.mapUsable=recording&&!farCreated&&cascades.inputs[1].matches(farOwner,mapSize,farCasters,terrainCasters);
            const auto farStep=nlvk::beginSunCascade(sunState,request,now);
            const auto& farPlan=farStep.plan;
            if(logCascades)logf("STATICSUN cascade far action=%c reason=%s interval=%u source=%u",farPlan.action,farPlan.reason?farPlan.reason:"none",farPlan.interval,src);
            std::memcpy(farRows,farPlan.rows,sizeof farRows);
            if(farStep.preserve)history[1]=convertSunMap(dev,cb,frame,*farMap,histFarName,histFarPass,nullptr,farHistory);
            // Models first (clearing the map), then the terrain arena added to it; either may be absent.
            bool farDrawn=true;
            if(farPlan.render){
                if(farCasters){
                    farDrawn=rasterStaticSun(dev,cb,frame,*farCasters,*farMap,farPlan.rows,farName);
                    if(farDrawn)++output.stats.cascadesRendered;
                }
                if(farDrawn&&terrainCasters){
                    farDrawn=rasterStaticSun(dev,cb,frame,*terrainCasters,*farMap,farPlan.rows,
                        src?"static moon far terrain map":"static sun far terrain map",farCasters!=nullptr);
                    if(farDrawn)++output.stats.terrainDraws;
                }
            }else ++output.stats.cascadesReused;
            if(!farDrawn){
                nlvk::sunCascadeFailed(sunState,1);farMap=nullptr;
            }else{
                if(nlvk::finishSunCascade(sunState,1,farStep,now,history[1]!=nullptr)&&farStep.preserve)logSunFade("far",sunState.fade[1],farPlan.direction);
                cascades.inputs[1]={farOwner,mapSize,farCasters,terrainCasters};
            }
        }else{nlvk::sunCascadeFailed(sunState,1);cascades.inputs[1]={};}
        const auto& nearRows=nearPlan.rows;

        auto& outSrc=output.sources[src];
        outSrc.mapSize=mapSize;
        outSrc.nearMap=nearMap;outSrc.farMap=farMap;
        std::memcpy(outSrc.nearRows,nearRows,sizeof outSrc.nearRows);
        for(unsigned i=0;i<3;++i)outSrc.nearOffset[i]=state.position[i]-nearRows[3][i];
        // D3D9's near-to-far blend band (shadowNearBlend): full near to .72 of its radius, far only past .90.
        outSrc.fade[0]=NorthlightShadowCascades::NearRadius*.72f;outSrc.fade[1]=NorthlightShadowCascades::NearRadius*.9f;
        if(farMap){
            std::memcpy(outSrc.farRows,farRows,sizeof outSrc.farRows);
            for(unsigned i=0;i<3;++i)outSrc.farOffset[i]=state.position[i]-farRows[3][i];
            outSrc.fade[2]=farRadius*(5.f/6.f);
            outSrc.fade[3]=farRadius;
        }
        // At low sun angles distant off-cache geometry can cast into this crop.
        const float sunFade=skyDual?std::clamp(sky.sourceWeights[src],0.f,1.f):std::clamp((dir.z-.15f)*10.f,0.f,1.f);
        outSrc.strength=settings.staticShadows*.01f*sunFade;
        outSrc.sunFade=sunFade;
        // The kept frames, in D3D9's matrix form: camera-independent world rows, so the compiled receiver needs no anchor.
        NorthlightWorldMath::shadowMatrixFrom(sunState.cascade[0].frame,NorthlightShadowCascades::NearRadius,outSrc.nearMatrix);
        if(farMap)NorthlightWorldMath::shadowMatrixFrom(sunState.cascade[1].frame,farRadius,outSrc.farMatrix);
        outSrc.farRadius=farRadius;
        // The kept maps' own directions: a reused map pairs with the direction it was drawn for, not the one just quantised.
        const auto keptNear=sunState.cascade[0].direction,keptFar=farMap?sunState.cascade[1].direction:keptNear;
        outSrc.direction[0]=keptNear.x;outSrc.direction[1]=keptNear.y;outSrc.direction[2]=keptNear.z;
        outSrc.farDirection[0]=keptFar.x;outSrc.farDirection[1]=keptFar.y;outSrc.farDirection[2]=keptFar.z;
        for(unsigned c=0;c<2;++c){
            const auto& fade=sunState.fade[c];
            const HostTarget* old=nullptr;
            if((c==0||farMap)&&fade.slot.fading()){
                std::lock_guard<std::mutex> guard(hostLock);
                old=c&&farHistory?farHistory:hostExistingTarget(frame,c?histFarName:histNearName,mapSize,mapSize,VK_FORMAT_R32_SFLOAT);
            }
            outSrc.fading[c]=old!=nullptr;
            if(!old)continue;
            const auto previous=fade.slot.previous();
            outSrc.history[c]=old;outSrc.fadeWeight[c]=fade.slot.weight();outSrc.previousFrame[c]=fade.previous;outSrc.previousRadius[c]=fade.previousRadius;
            outSrc.previousDirection[c][0]=previous.x;outSrc.previousDirection[c][1]=previous.y;outSrc.previousDirection[c][2]=previous.z;
        }
        if(farMap)++output.stats.farSources;
        if(settings.actorShadows)drawSunActors(dev,cb,frame,world,state,settings,src,cascades,sunState,nearRows,farMap?&farRows:nullptr,keptNear,outSrc,cpuTimer,output.stats);
        if(outSrc.detailMap)++output.stats.detailSources;
        outSrc.mapsReady=true;
    }
    return output.anyReady();
}

// The apply's rows and resolve pass, built by the visibility half and read by the composite half.
struct StaticSunApplyWork {
    float rows[116][4]{};
    HostPass resolve;
    unsigned dominantSource=0;
};

// Visibility half of the apply: the scene copy, world normals and the D3D9 receiver's dual-channel directional visibility
// (output.visibility: .r = sun, .g = moon). The lighting buffer reads the same visibility without the composite half below.
bool drawStaticSunVisibility(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                             const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,
                             const NorthlightWeatherEffects::Frame& climate,float underwaterScale,
                             const HostTarget& water,StaticSunFrame& output,StaticSunApplyWork& work){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    if(!output.anyReady())return false;
    const bool skyDual=settings.skyParity&&sky.valid;
    const unsigned domIdx=(output.sources[0].mapsReady&&(!output.sources[1].mapsReady||!skyDual||sky.sourceWeights[0]>=sky.sourceWeights[1]))?0u:1u;
    work.dominantSource=domIdx;
    const auto& dom=output.sources[domIdx];
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const HostTarget *farMap=dom.farMap,*normals=output.normals;
    const float sunFade=dom.sunFade;
    const auto* scene=hostSceneCopy(dev,cb,frame,nlvk::Family::Shadows,"scene","static sun copy");
    if(!scene)return false;
    const auto& projection=state.projection;
    auto& rows=work.rows;
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(dom.nearOffset,3,rows[6]);
    std::memcpy(rows[7],dom.nearRows,sizeof dom.nearRows);
    rows[14][0]=rows[14][2]=1.f;
    std::copy_n(skyDual?sky.rawSourceDirections[domIdx]:state.lightDirection,3,rows[16]);
    std::copy_n(skyDual?sky.sourceColors[domIdx]:state.direct,3,rows[17]);
    std::copy_n(skyDual?sky.renderAmbient:state.ambient,3,rows[18]);
    NorthlightDirectionalShadow::Tuning(settings.staticShadows,settings.staticShadowSoftness,
                                        settings.staticShadowContactRadius).write(rows[21]);
    const auto& fog=state.fog;
    if(fog.on&&fog.x<0.f){
        rows[23][0]=(1.f-fog.y)/fog.x;rows[23][1]=-fog.y/fog.x;
        rows[24][0]=fog.r;rows[24][1]=fog.g;rows[24][2]=fog.b;rows[24][3]=fog.power;
    }
    std::copy_n(dom.fade,4,rows[38]);
    if(farMap){
        std::memcpy(rows[34],dom.farRows,sizeof dom.farRows);
        std::copy_n(dom.farOffset,3,rows[37]);
        rows[39][0]=1.f;
    }
    rows[76][3]=settings.contactShadows?1.f:0.f;
    rows[76][0]=sunFade;rows[76][1]=domIdx==1u?sunFade:1.f;rows[76][2]=domIdx==1u?1.f:0.f;
    // D3D9's inline lighting terms for the receiver's visibility: ShadowStrength/100 (c115.x) and GridInfo.z (c20.z),
    // with per-zone shadow_contrast and rain/underwater direct softening when Sky parity is active.
    rows[115][0]=settings.staticShadows*.01f;
    const float gain=nlvk::resolveShadowReceiverGain(settings.staticShadows,settings,sky);
    const float soften=nlvk::resolveShadowSoften(settings,climate.shadowSoften(),underwaterScale);
    rows[20][2]=gain*(1.f-soften);

    rows[79][0]=output.modelNormals?1.f:0.f;
    HostPass& resolve=work.resolve;
    resolve.name="world normals";resolve.code=world_normals_frag_spv;resolve.bytes=sizeof world_normals_frag_spv;
    resolve.target=normals;resolve.rows=rows;resolve.rowCount=std::size(rows);
    resolve.textures[0]={scene->view};
    resolve.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    resolve.textures[13]={output.modelNormals?output.modelNormals->view:scene->view};
    if(!hostDraw(dev,cb,frame,resolve,nlvk::Family::Shadows))return false;
    output.normalsDrawn=true;
    const HostTarget* visibility=drawSunReceiver(dev,cb,frame,state,settings,water,output);
    if(!visibility)return false;
    output.visibility=visibility;
    return true;
}

// Composite half of the apply: shades the scene with the visibility the first half produced.
bool drawStaticSunResolve(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                          const HostTarget& water,const HostTarget& effect,const StaticSunFrame& output,StaticSunApplyWork& work){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    const auto& dom=output.sources[work.dominantSource];
    const HostTarget *nearMap=dom.nearMap,*farMap=dom.farMap,*normals=output.normals,*visibility=output.visibility;
    if(!nearMap||!normals||!visibility)return false;
    HostPass& resolve=work.resolve;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    nlvk::contactFixtureCoverage(work.rows,false);
#endif
    resolve.name="static sun resolve";resolve.code=StaticSunCompositeExternal_frag_spv;resolve.bytes=sizeof StaticSunCompositeExternal_frag_spv;
    resolve.target=nullptr;resolve.textures[2]={water.view};resolve.textures[3]={effect.view};
    // The shared resolver statically declares every cascade. Disabled cascades
    // still require valid descriptors even though their coverage flags are off.
    for(unsigned binding=5;binding<=12;++binding)resolve.textures[binding]={nearMap->view};
    if(farMap)resolve.textures[7]={farMap->view};
    resolve.textures[14]={normals->view};resolve.textures[15]={visibility->view,true};
    resolve.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,resolve,nlvk::Family::Shadows))return false;
    if(farMap){
        if(!dev->host.staticSunFar.drawn.exchange(true))
            logf("STATICSUN far active map=%s strength=%u",state.map,settings.staticShadows);
        record(cb,"NORTHLIGHT_STATIC_SUN_FAR_PASS");
    }
    return true;
}

// Apply half of the static sun: D3D9 shades shadows after its pre-AO copy, so the caller runs this after that copy.
bool drawStaticSunApply(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                        const nlvk::AoSettings& settings,const nlvk::SkyFrame& sky,
                        const NorthlightWeatherEffects::Frame& climate,float underwaterScale,
                        const HostTarget& water,const HostTarget& effect,StaticSunFrame& output){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Shadows);
    StaticSunApplyWork work;
    return drawStaticSunVisibility(dev,cb,frame,state,settings,sky,climate,underwaterScale,water,output,work)&&
           drawStaticSunResolve(dev,cb,frame,state,settings,water,effect,output,work);
}
