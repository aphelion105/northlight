#include "catalogue_point_shadow.inl"

// The scissor view of the lamp passes (D3D9 localScissorView).
NorthlightLocalLightScissor::View catalogueLampView(const nlvk::FrameState& state,unsigned width,unsigned height){
    const float projection[3]={state.projection.px,state.projection.py,1.f}; // c1: x and y scales, w from z
    return NorthlightLocalLightScissor::view(state.inverseView,projection,state.projection.nearZ,NorthlightAtmosphere::LampNear,width,height);
}

// `equipment` (null: equipment lights off) holds this pass's decoded banks; they join the selection as D3D9's `additional` input.
// `skyFlash` (null: no sky lightning flash this frame) joins through `lamps.particles` so `LocalFlash` dispatches even without a light cache.
NorthlightLocalLightSelection::Selection catalogueLamps(Device* dev,const nlvk::FrameState& state,unsigned limit,unsigned width,unsigned height,
                                                        const nlvk::EquipmentBanks* equipment=nullptr,bool attachedShadows=false,
                                                        const NorthlightParticleLights::Sample* skyFlash=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    if(!NorthlightLocalLights::safeMap(state.map))return {};
    constexpr float RefreshDistance=48.f,MaxDistance=64.f;
    const auto overridesFile=settingsRoot()/L"northlight-light-overrides.json";
    auto& emitterControl=nlvk::lightEmitterControl();
    emitterControl.publishCamera(state.map,state.position);
    std::lock_guard<std::mutex> guard(hostLock);
    auto& lamps=dev->catalogueLamps;
    try {
        if(!lamps.pending.valid()&&!lamps.resident.covers(state.map,state.position,RefreshDistance)){
            const auto lightsRoot=NorthlightFiles::pathUtf8(std::filesystem::path(layerDir).parent_path()/"world-cache"/"lights");
            if(!lamps.cache)lamps.cache=std::make_shared<NorthlightLocalLights::Cache>(lightsRoot);
            nlvk::CatalogueLamps::Region region;
            region.map=state.map;
            std::copy_n(state.position,3,region.eye.begin());
            const bool reuseMeta=lamps.metadataMap==state.map&&(lamps.metadataCache||lamps.metadataCacheMissing);
            auto cachedMeta=reuseMeta?lamps.metadataCache:nullptr;
            const bool cachedMissing=reuseMeta?lamps.metadataCacheMissing:false;
            lamps.pending=std::async(std::launch::async,[cache=lamps.cache,lightsRoot,cachedMeta,cachedMissing,reuseMeta,region=std::move(region)]() mutable {
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                auto raw=std::make_shared<std::vector<NorthlightLocalLights::Light>>();
                region.missing=!cache->loadLights(region.map,region.eye.data(),NorthlightLocalLightSelection::VisibilityEnd+MaxDistance,*raw,true);
                nlvk::CatalogueLamps::admit(*raw);
                region.baseAll=std::move(raw);
                if(reuseMeta){
                    region.metadata=cachedMeta;
                    region.metadataMissing=cachedMissing;
                }else if(!region.missing){
                    auto meta=std::make_shared<NorthlightLightOverrides::Metadata>();
                    if(NorthlightLightOverrides::readMetadata(lightsRoot+"/"+region.map+".fgm",*meta)){
                        region.metadata=std::move(meta);
                        region.metadataMissing=false;
                    }else{
                        region.metadataMissing=true;
                    }
                }
                return std::move(region);
            });
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
           lamps.pending.valid()&&pose&&(!std::strcmp(pose,"static-sun-contact")||
               !std::strncmp(pose,"catalogue-",10)||!std::strcmp(pose,"tideglass-sun")||!std::strcmp(pose,"local-probe-gi")))lamps.pending.wait();
#endif
        if(lamps.pending.valid()&&lamps.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            auto ready=lamps.pending.get();
            if(ready.map==state.map){
                if(!ready.missing){
                    lamps.missingMap.clear();
                    lamps.metadataMap=ready.map;
                    lamps.metadataCache=ready.metadata;
                    lamps.metadataCacheMissing=ready.metadataMissing;
                }
                else if(lamps.missingMap!=ready.map){lamps.missingMap=ready.map;logf("LOCALLIGHTS cache missing map=%s",ready.map.c_str());}
                lamps.resident=std::move(ready);
                emitterControl.publishRegion(lamps.resident);
            }
        }
    }catch(const std::exception&){return {};}
    const bool residentReady=lamps.resident.covers(state.map,state.position,MaxDistance);
    if(!residentReady&&!skyFlash&&!equipment)return {};
    if(residentReady){
        const uint64_t rev=emitterControl.ensureLoadedAndRevision(overridesFile);
        if(lamps.resident.overrideRevision!=rev)emitterControl.applyToRegion(overridesFile,lamps.resident);
        lamps.resident.setNight(NorthlightRegionalFog::nightFactor(state.dayFraction));
    }
    static const std::vector<NorthlightLocalLights::Light> emptyFixed;
    const auto& fixed=residentReady?lamps.resident.lights:emptyFixed;
    // D3D9's per-frame selection: the shared Tracker (fades, incumbents, view preference), then screen-coherent batches.
    const auto now=fixtureSteadyNow();
    const bool continuous=lamps.trackerMap==state.map&&lamps.lastUpdate.time_since_epoch().count()!=0;
    const float dt=continuous?std::chrono::duration<float>(now-lamps.lastUpdate).count():0.f;
    if(!continuous){lamps.tracker.reset();lamps.arrivals.reset();lamps.equipment.reset();lamps.particles.reset();}
    lamps.particles.nextFrame();
    lamps.trackerMap=state.map;lamps.lastUpdate=now;
    const auto view=catalogueLampView(state,width,height);
    const uint32_t tick=uint32_t(fixtureClockMs());
    if(skyFlash){
        lamps.particles.observeSky(*skyFlash);
        lamps.particles.projectSky(state.inverseView,state.position);
    }
    if(!equipment)emitterControl.clearCarried();
    if(equipment){
        emitterControl.withCarried(overridesFile,[&](auto& carried,const auto& store){
            nlvk::equipment_fog::publish(lamps.equipment,lamps.particles,lamps.tracker,fixed,equipment->banks.data(),equipment->count,
                                         state.position,tick,dt,attachedShadows,&carried,&store);});
        lamps.equipmentOn=true;
    }else if(skyFlash){
        lamps.particles.publish(nullptr,0,fixed,state.position,lamps.tracker,dt);
        lamps.equipmentOn=true;
    }else if(lamps.equipmentOn){lamps.equipment.reset();lamps.particles.reset();lamps.equipmentOn=false;}
    const bool published=lamps.equipmentOn;
    auto& arrivals=lamps.arrivals;
    arrivals.begin(view);
    arrivals.add(fixed.data(),fixed.size());
    if(published){
        arrivals.add(lamps.particles.output.data(),lamps.particles.outputCount);
        arrivals.ids.insert(arrivals.ids.end(),lamps.particles.immediate.begin(),lamps.particles.immediate.begin()+lamps.particles.immediateCount);
    }
    auto selection=lamps.tracker.update(fixed,state.position,limit,dt,continuous,&view,
                                        published?lamps.particles.output.data():nullptr,published?lamps.particles.outputCount:0,
                                        arrivals.ids.data(),unsigned(arrivals.ids.size()),tick);
    NorthlightLocalLightBatches::arrange(selection,view);
    return selection;
}
