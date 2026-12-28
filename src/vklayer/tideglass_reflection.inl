#include "tideglass_reflection.h"
#include "tideglass_static_reflection.h"
#include "tideglass_actor_reflection.h"
#include "tideglass_reflection_color.h"
#include "tideglass_slime_reflection.h"
#include "tideglass_slime_static_reflection.h"
#include "tideglass_reflection_hit.h"

int tideglassReflectionView(const Config& config){
    static const int view=[] {
        const char* value=std::getenv("NORTHLIGHT_VKLAYER_TIDEGLASS_REFLECTION_VIEW");
        return value?std::clamp(std::atoi(value),0,6):-1;
    }();
    return view>=0?view:config.reflectionDebug;
}

unsigned tideglassReflectionPercent(const Config& config){
    unsigned level=gpuBudgetLevel.load(std::memory_order_relaxed);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* value=getenv("NORTHLIGHT_TEST_REFLECTION_RESOLUTION"))return unsigned(std::atoi(value));
    if(const char* value=getenv("NORTHLIGHT_TEST_GPU_BUDGET_LEVEL"))level=unsigned(std::atoi(value));
#endif
    return NorthlightGpuBudget::reflectionPercent(config.reflectionResolution,level);
}

// Geometry for an owned reflection, held by the frame until its recording retires. Empty when there is none to show.
std::shared_ptr<const DeviceArena> tideglassReflectedScene(Device* dev,HostFrame& frame,const nlvk::FrameState& state,const Config& config){
    const bool fixed=config.reflectionProducer==1;
    const auto scene=fixed?fixtureMirrorScene(dev,state):staticMirrorScene(dev,state,config);
    if(scene){
        try {
            std::lock_guard<std::mutex> g(hostLock);
            auto& pins=frame.staticMirrorPins;
            if(std::find(pins.begin(),pins.end(),scene)==pins.end())pins.push_back(scene);
            return scene;
        }catch(const std::bad_alloc&){}
    }
    static std::atomic<bool> logged[2]{};
    if(!logged[fixed].exchange(true))
        logf("TIDEGLASS reflections show the sky: %s map=%s",fixed?"the fixed scene is not available here":"world scenery is not loaded",state.map);
    return {};
}

// Consumes the same surface inputs as the Tideglass composite. The screen-space ray pass runs
// once; the two resolves publish the shared premultiplied and typed-hit textures at s12/s13.
// Only the reflection debug views read the hits, so other frames leave `hit` as it is.
// ReflectionResolution reduces the rays only. The resolves give each full-size pixel the rays of its own water.
bool drawTideglassReflections(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostPass& surfaceInputs,
                              const OpenPass& world,const nlvk::FrameState& state,const Config& config,water::ReflectionChoice choice,bool useScenery,bool movingActor,
                              const TideglassReceiverOwnership* ownership,
                              float (&rows)[96][4],HostTexture& color,HostTexture& hit,bool slime=false){
    std::shared_ptr<const DeviceArena> scene;
    float traceRows[ShipRowCount][4]{};
    TideglassShips ships;
    if(choice.producer==water::ReflectionProducer::Owned){
        if(useScenery)scene=tideglassReflectedScene(dev,frame,state,config);
        if(useScenery&&config.reflectionProducer==3)ships=bindTideglassShips(dev,frame,state,traceRows);
        choice=water::ResolveReflection(choice,scene!=nullptr);
    }
    if(!choice.screen)return false;
    const unsigned percent=tideglassReflectionPercent(config);
    const uint32_t w=frame.world.key.w,h=frame.world.key.h;
    const uint32_t width=water::ReflectionExtent(w,percent),height=water::ReflectionExtent(h,percent);
    const int view=tideglassReflectionView(config);
    const HostTarget *rays,*colors,*hits=nullptr;
    {
        std::lock_guard<std::mutex> g(hostLock);
        // A frame keeps the size of its targets, so they stay full size while the setting changes.
        rays=hostTarget(dev,frame,slime?"Tideglass slime reflection rays":"Tideglass reflection rays",w,h,VK_FORMAT_R32G32B32A32_SFLOAT);
        colors=hostTarget(dev,frame,slime?"Tideglass slime reflection colors":"Tideglass reflection colors",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
        if(view)hits=hostTarget(dev,frame,slime?"Tideglass slime reflection hits":"Tideglass reflection hits",w,h,VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    if(!rays||!colors||(view&&!hits))return false;

    rows[46][0]=float(width);rows[46][1]=float(height);
    rows[48][1]=config.reflectionSurfaceFlat?1.f:0.f;
    rows[55][2]=1;
    rows[79][0]=float(w)/width-1;rows[79][1]=float(h)/height-1;rows[79][2]=float(width);rows[79][3]=float(height);
    rows[56][1]=config.reflectionWarp;rows[56][2]=config.reflectionBendReach;
    rows[56][3]=water::ReflectionReach(config.reflectionDistance);

    HostPass trace;
    std::copy(std::begin(surfaceInputs.textures),std::end(surfaceInputs.textures),trace.textures);
    trace.name="Tideglass screen reflection";trace.code=slime?tideglass_slime_reflection_spv:tideglass_reflection_spv;
    trace.bytes=slime?sizeof tideglass_slime_reflection_spv:sizeof tideglass_reflection_spv;
    trace.target=rays;trace.viewport={{0,0},{width,height}};trace.rows=rows;trace.rowCount=std::size(rows);

    HostPass colorResolve;
    std::copy(std::begin(surfaceInputs.textures),std::end(surfaceInputs.textures),colorResolve.textures);
    colorResolve.name="Tideglass reflection color";
    colorResolve.code=tideglass_reflection_color_spv;colorResolve.bytes=sizeof tideglass_reflection_color_spv;
    colorResolve.target=colors;colorResolve.rows=rows;colorResolve.rowCount=std::size(rows);
    colorResolve.textures[2].linear=false;colorResolve.textures[12]={rays->view};

    // Both resolves check actor ownership at the destination when enlarging the ray image.
    if(ownership)colorResolve.textures[15]={ownership->mask->view};
    HostPass hitResolve=colorResolve;
    hitResolve.name="Tideglass reflection hit";
    hitResolve.code=tideglass_reflection_hit_spv;hitResolve.bytes=sizeof tideglass_reflection_hit_spv;
    hitResolve.target=hits;

    bool actorDraw=false;
    if(scene){
        std::memcpy(traceRows,rows,sizeof rows);
        trace.rows=traceRows;trace.rowCount=ShipRowCount;
        trace.extraLayout=dev->host.staticMirror.shipPipelineLayout;
        trace.extraSet=scene->set;trace.secondExtraSet=ships.models?ships.models->set:scene->set;
        trace.name="Tideglass static mirror";
        trace.code=slime?tideglass_slime_static_reflection_spv:tideglass_static_reflection_spv;
        trace.bytes=slime?sizeof tideglass_slime_static_reflection_spv:sizeof tideglass_static_reflection_spv;
        if(ownership&&movingActor&&rows[0][2]==w&&rows[0][3]==h){
            // Replay with the captured liquid viewport origin, at the size of the rays, and use the actor pass's own D32 depth range.
            const VkViewport viewport{rows[0][0]*width/w,rows[0][1]*height/h,float(width),float(height),0,1};
            const auto snapshot=drawTideglassActorMirror(dev,cb,frame,world,state,ownership->plane.height,width,height,&viewport);
            if(snapshot.draws||snapshot.indirect){
                const auto& p=state.projection;
                const float a=p.farZ/(p.farZ-p.nearZ);
                rows[49][0]=snapshot.height;rows[49][1]=a;rows[49][2]=-p.nearZ*a;rows[49][3]=96.f;
                std::copy_n(rows[49],4,traceRows[49]);
                HostPass actors=trace;
                actors.name="Tideglass actor reflection";
                actors.code=tideglass_actor_reflection_spv;actors.bytes=sizeof tideglass_actor_reflection_spv;
                actors.textures[12]={snapshot.colour->view};
                actors.textures[13]={snapshot.depth->view,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
                actors.textures[15]={ownership->mask->view};
                actorDraw=hostDraw(dev,cb,frame,actors,nlvk::Family::Tideglass);
                if(actorDraw){
                    static std::atomic<bool> actorLogged{false};
                    if(!actorLogged.exchange(true))logf("TIDEGLASS actor reflection submitted flat-plane static-cache direct=%u indirect=%u height=%.3f faces=%u",
                                                        snapshot.draws,snapshot.indirect,snapshot.height,scene->faceCount);
                }
            }
        }
    }
    if(!actorDraw&&!hostDraw(dev,cb,frame,trace,nlvk::Family::Tideglass))return false;
    if(!hostDraw(dev,cb,frame,colorResolve,nlvk::Family::Tideglass)||(view&&!hostDraw(dev,cb,frame,hitResolve,nlvk::Family::Tideglass)))return false;
    color={colors->view};
    if(view)hit={hits->view};
    rows[46][2]=1;rows[10][3]=1;
    rows[46][3]=float(view);
    const unsigned source=!scene?0:config.reflectionProducer==1?1:2;
    static std::atomic<bool> logged[2][3]{};
    constexpr const char* sources[]{"host","fixture","world"};
    if(!logged[slime][source].exchange(true))logf("TIDEGLASS %sreflections active mode=screen-space source=%s",slime?"slime ":"",sources[source]);
    record(cb,slime?"NORTHLIGHT_TIDEGLASS_SLIME_REFLECTION_PASS":"NORTHLIGHT_TIDEGLASS_REFLECTION_PASS");
    if(scene){
        static std::atomic<bool> staticLogged{false};
        if(source==2&&!staticLogged.exchange(true))logf("TIDEGLASS static mirror active source=world-cache");
        record(cb,"NORTHLIGHT_TIDEGLASS_STATIC_MIRROR_PASS");
        if(ships.count)record(cb,"NORTHLIGHT_TIDEGLASS_SHIP_REFLECTION_PASS");
    }
    if(actorDraw){
        record(cb,"NORTHLIGHT_TIDEGLASS_ACTOR_REFLECTION_PASS");
    }
    return true;
}
