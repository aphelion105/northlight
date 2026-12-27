// Lights-gi step 10: D3D9's equipment lights from the actor replay light banks. Read before catalogueLamps, whose Tracker::update
// takes the published lights; the bank read needs the world pass's fog and projection rows (state.hazeInputs, see the decisions log).
unsigned readEquipmentLights(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,nlvk::EquipmentBanks& out){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    EquipmentFogObservation seen;
    out.count=0;
    const uint64_t frame=state.hazeInputs?spellFogOpenFrame(false):0;
    const char* why=readEquipmentBanks(dev,pass,state,seen,nlvk::equipment_fog::ReadLimit,frame,
        [&](const NorthlightEquipmentLights::Native& light){
            // Every model near a torch reports it.
            const auto end=out.banks.begin()+out.count;
            if(out.count<out.banks.size()&&std::none_of(out.banks.begin(),end,[&](const auto& known){return !std::memcmp(&known,&light,sizeof light);}))
                out.banks[out.count++]=light;
        });
    // A stock frame that advanced while the journals were read describes another frame's banks.
    if(why||frame!=spellFogOpenFrame(false))out.count=0;
    if(out.count&&!dev->equipmentLightsLogged.exchange(true))logf("EQUIPMENTLIGHTS active map=%s banks=%u",state.map,out.count);
    return out.count;
}
