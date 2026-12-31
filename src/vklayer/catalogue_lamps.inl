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
                                                        const NorthlightParticleLights::Sample* skyFlash=nullptr,
                                                        const NorthlightParticleLights::ScreenSamples* emitters=nullptr){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    if(!NorthlightLocalLights::safeMap(state.map))return {};
    constexpr float RefreshDistance=48.f,MaxDistance=64.f;
    const auto overridesFile=settingsRoot()/L"northlight-light-overrides.json";
    auto& emitterControl=nlvk::lightEmitterControl();
    emitterControl.publishCamera(state.map,state.position);
    std::lock_guard<std::mutex> guard(hostLock);
    auto& lamps=dev->catalogueLamps;
    const auto nowMs=GetTickCount64();
    try {
        if(!lamps.pending.valid()){
            const bool nearby=lamps.resident.covers(state.map,state.position,RefreshDistance);
            if(lamps.requestedMap!=state.map){
                lamps.requestedMap=state.map;
                lamps.retry={};lamps.checkAt=0;
            }
            if(!lamps.retry.waiting(nowMs)&&(!nearby||nowMs>=lamps.checkAt)){
                if(!lamps.files){
                    const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache"/"lights";
                    lamps.files=std::make_shared<nlvk::CatalogueLamps::Files>(NorthlightFiles::pathUtf8(root));
                }
                std::array<float,3> eye{};
                std::copy_n(state.position,3,eye.begin());
                lamps.pending=std::async(std::launch::async,[files=lamps.files,map=lamps.requestedMap,eye]{
                    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                    return files->load(map,eye.data(),RefreshDistance,NorthlightLocalLightSelection::VisibilityEnd+MaxDistance);
                });
            }
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(const auto* pose=getenv("NORTHLIGHT_TEST_HAZE_SCENE");
           lamps.pending.valid()&&pose&&(!std::strcmp(pose,"static-sun-contact")||
               !std::strncmp(pose,"catalogue-",10)||!std::strcmp(pose,"tideglass-sun")||!std::strcmp(pose,"local-probe-gi")))lamps.pending.wait();
#endif
        if(lamps.pending.valid()&&lamps.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            auto ready=lamps.pending.get();
            if(ready.covers(state.map,state.position,MaxDistance)){
                if(ready.missing){
                    lamps.retry.fail(nowMs);
                    if(lamps.missingMap!=ready.map){lamps.missingMap=ready.map;logf("LOCALLIGHTS cache missing map=%s",ready.map.c_str());}
                }else{
                    lamps.retry={};lamps.missingMap.clear();
                }
                lamps.checkAt=ready.missing?lamps.retry.next:nowMs+nlvk::CatalogueLamps::FileCheckMs;
                // Unchanged files must preserve the applied overrides and quantized dusk step.
                if(ready.missing||ready.baseAll!=lamps.resident.baseAll||ready.metadata!=lamps.resident.metadata){
                    lamps.resident=std::move(ready);
                    emitterControl.publishRegion(lamps.resident);
                }
            }
        }
    }catch(const std::exception&){lamps.retry.fail(nowMs);}
    const bool residentReady=lamps.resident.covers(state.map,state.position,MaxDistance);
    if(!residentReady&&!skyFlash&&!equipment&&!emitters)return {};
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
    if(emitters)emitters->publish(lamps.particles,state.position);
    lamps.trackerMap=state.map;lamps.lastUpdate=now;
    const auto view=catalogueLampView(state,width,height);
    const uint32_t tick=uint32_t(fixtureClockMs());
    if(skyFlash){
        lamps.particles.observeSky(*skyFlash);
        lamps.particles.projectSky(nullptr,state.position); // pollSkyFlash supplied a world direction.
    }
    if(!equipment){
        lamps.equipment.setAttachedShadows(false,lamps.tracker);
        emitterControl.clearCarried();
    }
    if(equipment){
        emitterControl.withCarried(overridesFile,[&](auto& carried,const auto& store){
            nlvk::equipment_fog::publish(lamps.equipment,lamps.particles,lamps.tracker,fixed,equipment->banks.data(),equipment->count,
                                         state.position,tick,dt,attachedShadows,&carried,&store);});
        lamps.equipmentOn=true;
    }else if(skyFlash||emitters){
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
