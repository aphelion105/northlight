#include "catalogue_point_shadow.inl"

// The scissor view of the lamp passes (D3D9 localScissorView).
NorthlightLocalLightScissor::View catalogueLampView(const nlvk::FrameState& state,unsigned width,unsigned height){
    constexpr float LampFogNear=3.5f; // D3D9's c58.x glow start, the scissor view's fog near
    const float projection[3]={state.projection.px,state.projection.py,1.f}; // c1: x and y scales, w from z
    return NorthlightLocalLightScissor::view(state.inverseView,projection,state.projection.nearZ,LampFogNear,width,height);
}

// `equipment` (null: equipment lights off) holds this pass's decoded banks; they join the selection as D3D9's `additional` input.
NorthlightLocalLightSelection::Selection catalogueLamps(Device* dev,const nlvk::FrameState& state,unsigned limit,unsigned width,unsigned height,
                                                        const nlvk::EquipmentBanks* equipment=nullptr,bool attachedShadows=false){
    if(!NorthlightLocalLights::safeMap(state.map))return {};
    constexpr float RefreshDistance=48.f,MaxDistance=64.f;
    std::lock_guard<std::mutex> guard(hostLock);
    auto& lamps=dev->catalogueLamps;
    try {
        if(!lamps.pending.valid()&&!lamps.resident.covers(state.map,state.position,RefreshDistance)){
            if(!lamps.cache){
                const auto root=NorthlightFiles::pathUtf8(std::filesystem::path(layerDir).parent_path()/"world-cache"/"lights");
                lamps.cache=std::make_shared<NorthlightLocalLights::Cache>(root);
            }
            nlvk::CatalogueLamps::Region region;
            region.map=state.map;
            std::copy_n(state.position,3,region.eye.begin());
            lamps.pending=std::async(std::launch::async,[cache=lamps.cache,region=std::move(region)]() mutable {
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                cache->loadLights(region.map,region.eye.data(),NorthlightLocalLightSelection::VisibilityEnd+MaxDistance,region.lights);
                nlvk::CatalogueLamps::admit(region.lights);
                return std::move(region);
            });
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
           lamps.pending.valid()&&pose&&(!std::strncmp(pose,"catalogue-",10)||!std::strcmp(pose,"local-probe-gi")))lamps.pending.wait();
#endif
        if(lamps.pending.valid()&&lamps.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            auto ready=lamps.pending.get();
            if(ready.map==state.map)lamps.resident=std::move(ready);
        }
    }catch(const std::exception&){return {};}
    if(!lamps.resident.covers(state.map,state.position,MaxDistance))return {};
    // D3D9's per-frame selection: the shared Tracker (fades, incumbents, view preference), then screen-coherent batches.
    const auto now=std::chrono::steady_clock::now();
    const bool continuous=lamps.trackerMap==state.map&&lamps.lastUpdate.time_since_epoch().count()!=0;
    const float dt=continuous?std::chrono::duration<float>(now-lamps.lastUpdate).count():0.f;
    if(!continuous){lamps.tracker.reset();lamps.equipment.reset();lamps.particles.reset();}
    lamps.trackerMap=state.map;lamps.lastUpdate=now;
    const auto view=catalogueLampView(state,width,height);
    const uint32_t tick=uint32_t(GetTickCount64());
    if(equipment){
        nlvk::equipment_fog::publish(lamps.equipment,lamps.particles,lamps.tracker,lamps.resident.lights,equipment->banks.data(),equipment->count,
                                     state.position,tick,dt,attachedShadows);
        lamps.equipmentOn=true;
    }else if(lamps.equipmentOn){lamps.equipment.reset();lamps.particles.reset();lamps.equipmentOn=false;}
    const bool published=lamps.equipmentOn;
    auto selection=lamps.tracker.update(lamps.resident.lights,state.position,limit,dt,continuous,&view,
                                        published?lamps.particles.output.data():nullptr,published?lamps.particles.outputCount:0,
                                        published?lamps.particles.immediate.data():nullptr,published?lamps.particles.immediateCount:0,tick);
    NorthlightLocalLightBatches::arrange(selection,view);
    return selection;
}

// Interim until step 13: the one shadowed lamp is lit into the world colour through Native's PointLightingCatalogueShadow.
// Returns its slot in `selected` (the caller leaves it out of the LocalDirect batches), -1 when none was drawn.
int drawCatalogueShadowedLamp(Device* dev,VkCommandBuffer cb,HostFrame& frame,const nlvk::FrameState& state,
                              const nlvk::AoSettings& settings,const NorthlightLocalLightSelection::Selection& selected,
                              const HostTarget& water,const HostTarget& effect){
    if(!settings.lights.pointShadows||!selected.count)return -1;
    unsigned shadowSource=0;
    const auto* atlas=drawCataloguePointShadow(dev,cb,frame,state,selected,float(settings.lights.shadowDistance),shadowSource);
    if(!atlas)return -1;
    const uint32_t width=frame.world.key.w,height=frame.world.key.h;
    const auto& projection=state.projection;
    float rows[NorthlightEffectRegisters::Rows][4]{};
    NorthlightEffectRegisters::cameraRows({width,height,projection.px,projection.py,projection.nearZ,
                                          projection.farZ,0.f,settings.depthMax},state.inverseView,rows);
    std::copy_n(state.position,3,rows[6]);
    rows[7][0]=1.f;
    rows[7][1]=std::pow(std::clamp(std::max({state.ambient[0],state.ambient[1],state.ambient[2]}),0.f,1.f),2.2f);
    if(state.fog.on){
        rows[23][0]=state.fog.x;rows[23][1]=state.fog.y;rows[23][2]=state.fog.power;
    }
    const float gain=.9f*NorthlightLocalLightSelection::nightGain(NorthlightRegionalFog::nightFactor(state.dayFraction));
    std::copy_n(selected.position[shadowSource].data(),4,rows[128]);
    const float pulse=gain*NorthlightLocalLights::pulseGain(selected.sources[shadowSource],uint32_t(GetTickCount64()));
    for(unsigned rgb=0;rgb<3;++rgb)rows[192][rgb]=pulse*selected.color[shadowSource][rgb];
    rows[192][3]=selected.color[shadowSource][3];
    for(unsigned row=40;row<56;++row)std::fill_n(rows[row],4,-1.f);
    rows[40][0]=0.f;   // shadow bank zero
    const HostTarget* normals;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        normals=hostTarget(dev,frame,"world normals",std::max(1u,width/2),std::max(1u,height/2),VK_FORMAT_R16G16B16A16_SFLOAT);
    }
    const auto* scene=normals?hostSceneCopy(dev,cb,frame):nullptr;
    if(!scene)return -1;
    HostPass pass;
    pass.name="world normals";pass.code=world_normals_frag_spv;pass.bytes=sizeof world_normals_frag_spv;
    pass.target=normals;pass.rows=rows;pass.rowCount=34;
    pass.textures[0]={scene->view};
    pass.textures[1]={frame.depth,false,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    if(!hostDraw(dev,cb,frame,pass))return -1;
    pass.name="catalogue lamps";pass.code=PointLightingCatalogueShadow_frag_spv;pass.bytes=sizeof PointLightingCatalogueShadow_frag_spv;
    pass.target=nullptr;pass.rowCount=192+1;
    pass.textures[2]={water.view};pass.textures[3]={effect.view};pass.textures[14]={normals->view};pass.textures[5]={atlas->view};
    pass.blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
    if(!hostDraw(dev,cb,frame,pass))return -1;
    const auto id=(unsigned long long)selected.sources[shadowSource].sourceId;
    if(!dev->cataloguePointCasters.drew.exchange(true))
        logf("CATALOGUEPOINTSHADOW active map=%s source=%u id=%llu faces=6",state.map,shadowSource,id);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(getenv("NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW"))
        logf("CATALOGUEPOINTSHADOW fixture source=%u id=%llu bank=0 faces=6",shadowSource,id);
#endif
    return int(shadowSource);
}
