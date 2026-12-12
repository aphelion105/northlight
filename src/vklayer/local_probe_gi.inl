#include "local_probe_gi_frag.h"

bool loadLocalProbeGeometry(nlvk::LocalProbeGi::Worker& worker,const nlvk::LocalProbeGi::Request& request,
                            const std::filesystem::path& root){
    using namespace NorthlightGI;
    constexpr float ReuseRadius=24.f;
    const auto offset=request.center-worker.geometrySource.center;
    if(worker.geometrySource.map==request.map&&worker.geometrySource.fast==request.fast&&
       dot(offset,offset)<ReuseRadius*ReuseRadius)return true;
    const Vec3 extent(112.f,112.f,112.f),low=request.center-extent,high=request.center+extent;
    const auto tile=[](float v){return int(std::floor((NorthlightRegionalFog::WorldZero-v)/NorthlightRegionalFog::TileSize));};
    std::vector<std::string> files;
    bool center=false;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/request.map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        std::error_code error;
        if(!std::filesystem::is_regular_file(path,error))continue;
        center|=x==tile(request.center.y)&&y==tile(request.center.x);
        files.push_back(NorthlightFiles::pathUtf8(path));
    }
    BVH geometry;
    std::string error;
    const auto admit=[&](uint64_t bytes){return !worker.stop.load(std::memory_order_relaxed)&&bytes<=96u*1024u*1024u;};
    const auto revision=[&](const std::string& path){return worker.sources.findIdentity(path);};
    if(!center||!worker.cache.build(files,NorthlightFiles::pathUtf8(root/"models"),request.map,low,high,geometry,
                                   error,admit,request.fast,worker.sources.provider(),revision)||
       geometry.scene().triangles.empty())return false;
    worker.geometry=std::move(geometry);
    worker.geometrySource=request;
    return true;
}

nlvk::LocalProbeGi::Field solveLocalProbeGi(nlvk::LocalProbeGi::Worker& worker,nlvk::LocalProbeGi::Request request,
                                          const std::filesystem::path& root){
    using namespace NorthlightGI;
    using GI=nlvk::LocalProbeGi;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    GI::Field field;
    field.source=std::move(request);
    if(!loadLocalProbeGeometry(worker,field.source,root)||worker.stop.load())return field;
    // Include the bounced part of the directional source. The stock scene
    // already contributes direct sun and sky ambient.
    Lighting light;
    light.sunDirection=field.source.direction;
    light.sunIrradiance=field.source.direct*3.14159265f;
    light.skyRadiance={};
    light.maxBounces=field.source.bounces;
    light.maxDistance=64.f;
    light.points.assign(field.source.points.begin(),field.source.points.begin()+field.source.pointCount);
    const auto prepared=prepareLighting(light);
    field.origin=field.source.center-Vec3(GI::Spacing,GI::Spacing,GI::Spacing);
    const ProbeGridKey first{int(std::lround(field.origin.x/GI::Spacing)),int(std::lround(field.origin.y/GI::Spacing)),
                             int(std::lround(field.origin.z/GI::Spacing))};
    for(unsigned i=0;i<GI::Count&&!worker.stop.load(std::memory_order_relaxed);++i){
        const ProbeGridKey key{first.x+int(i%GI::Side),first.y+int(i/GI::Side%GI::Side),first.z+int(i/(GI::Side*GI::Side))};
        const Vec3 position(key.x*GI::Spacing,key.y*GI::Spacing,key.z*GI::Spacing);
        const auto probe=solveProbePrepared(worker.geometry,position,prepared,field.source.rays,probeSeed(key));
        if(!probe.valid)continue;
        auto* rows=field.rows.data()+i*GI::RowsPerProbe;
        for(unsigned j=0;j<4;++j){
            rows[0][j]=probe.sh[j].x;
            rows[1][j]=probe.sh[j].y;
            rows[2][j]=probe.sh[j].z;
        }
        rows[3][0]=1.f;
        for(unsigned axis=0;axis<3;++axis){
            const auto& positive=probe.moments[axis*2];
            const auto& negative=probe.moments[axis*2+1];
            rows[4+axis]={positive.mean,positive.meanSquare,negative.mean,negative.meanSquare};
        }
        ++field.valid;
    }
    if(worker.stop.load())field.valid=0;
    return field;
}

nlvk::LocalProbeGi::Field localProbeGi(Device* dev,const nlvk::FrameState& state,const nlvk::AoSettings& settings,
                                     const NorthlightLocalLightSelection::Selection& lamps,float directScale){
    using GI=nlvk::LocalProbeGi;
    if(!NorthlightLocalLights::safeMap(state.map))return {};
    const auto snapped=[](float v){return std::round(v/GI::Spacing)*GI::Spacing;};
    GI::Request request{state.map,{snapped(state.position[0]),snapped(state.position[1]),snapped(state.position[2])},
                        {state.lightDirection[0],state.lightDirection[1],state.lightDirection[2]},
                        {state.direct[0],state.direct[1],state.direct[2]},settings.gi.rays,settings.gi.bounces,settings.gi.fastBvh};
    // Lamp bounce is independent of the visibility of the sun and moon.
    request.direct=request.direct*directScale;
    if(settings.lights.on){
        for(unsigned i=0;i<lamps.count;++i){
            const auto& p=lamps.position[i];const auto& colour=lamps.color[i];
            if(colour[3]<=0.f)continue; // Native static probes exclude transient lights.
            request.points[request.pointCount++]={{p[0],p[1],p[2]},{colour[0],colour[1],colour[2]},
                                                  std::max(0.f,p[3]-1.f/colour[3]),p[3]};
        }
    }
    if(state.lightDirection[2]<=0.f||directScale<=0.f){
        if(!request.pointCount)return {};
        request.direct={};
    }
    auto& gi=dev->localProbeGi;
    std::lock_guard<std::mutex> guard(hostLock);
    const uint64_t now=GetTickCount64();
    try {
        if(!gi.pending.valid()&&!request.similar(gi.submitted)&&now>=gi.retryAt){
            if(!gi.worker)gi.worker=std::make_shared<GI::Worker>();
            const auto cache=std::filesystem::path(layerDir).parent_path()/"world-cache";
            gi.pending=std::async(std::launch::async,[worker=gi.worker,request,cache]{
                return solveLocalProbeGi(*worker,request,cache);
            });
            gi.submitted=request;
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
           gi.pending.valid()&&pose&&!std::strcmp(pose,"local-probe-gi"))gi.pending.wait();
#endif
        if(gi.pending.valid()&&gi.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            auto ready=gi.pending.get();
            if(!ready.valid){gi.submitted={};gi.retryAt=now+3000;}
            else if(ready.source.map==request.map)gi.resident=std::move(ready);
        }
    }catch(const std::exception&){gi.submitted={};gi.retryAt=now+3000;}
    const auto offset=request.center-gi.resident.source.center;
    if(gi.resident.source.map!=request.map||dot(offset,offset)>GI::Spacing*GI::Spacing||
       !gi.resident.source.samePoints(request))return {};
    return gi.resident;
}

bool drawLocalProbeGi(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                      const nlvk::AoSettings& settings,const nlvk::LocalProbeGi::Field& field,
                      const HostTarget& water,const HostTarget& effect){
    using GI=nlvk::LocalProbeGi;
    static_assert(GI::RowCount<=NorthlightEffectRegisters::Rows);
    if(!field.valid)return false;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const auto& projection=state.projection;
    float rows[GI::RowCount][4]{};
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    rows[6][0]=state.position[0]-field.origin.x;
    rows[6][1]=state.position[1]-field.origin.y;
    rows[6][2]=state.position[2]-field.origin.z;
    rows[7][0]=settings.gi.strength/120.f;
    rows[7][1]=std::pow(std::clamp(std::max({state.ambient[0],state.ambient[1],state.ambient[2]}),0.f,1.f),2.2f);
    if(state.fog.on){
        rows[23][0]=state.fog.x;rows[23][1]=state.fog.y;rows[23][2]=state.fog.power;
    }
    for(unsigned i=0;i<field.rows.size();++i)
        std::copy_n(field.rows[i].data(),4,rows[GI::FirstRow+i]);
    const HostTarget* normals;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    const auto* scene=normals?hostSceneCopy(dev,cb,frame):nullptr;
    if(!scene)return false;
    HostPass pass;
    pass.name="world normals";pass.code=world_normals_frag_spv;pass.bytes=sizeof world_normals_frag_spv;
    pass.target=normals;pass.rows=rows;pass.rowCount=34;
    pass.textures[0]={scene->view};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,pass))return false;
    pass.name="local probe GI";pass.code=local_probe_gi_frag_spv;pass.bytes=sizeof local_probe_gi_frag_spv;
    pass.target=nullptr;pass.rowCount=GI::RowCount;
    pass.textures[2]={water.view};pass.textures[3]={effect.view};pass.textures[14]={normals->view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass))return false;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(!dev->localProbeGi.logged){
            logf("LOCALPROBEGI active map=%s probes=%u spacing=%.0f",state.map,field.valid,GI::Spacing);
            dev->localProbeGi.logged=true;
        }
        if(field.source.pointCount&&!dev->localProbeGi.pointBounceLogged){
            logf("LOCALPROBEGI catalogue bounce map=%s points=%u",state.map,field.source.pointCount);
            dev->localProbeGi.pointBounceLogged=true;
        }
    }
    return true;
}
