// Lights-gi step 10: D3D9's equipment lights from the actor replay light banks. Read before catalogueLamps, whose Tracker::update
// takes the published lights; the bank read needs the world pass's fog and projection rows (state.hazeInputs, see the decisions log).
// The lamp fog takes the same read later in the pass.
unsigned readEquipmentLights(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,EquipmentRead& read){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Lights);
    read={};
    auto& out=read.banks;
    bool full=false;
    read.frame=state.hazeInputs?spellFogOpenFrame(false):0;
    const char* why=readEquipmentBanks(dev,pass,state,read.seen,nlvk::equipment_fog::ReadLimit,read.frame,
        [&](const NorthlightEquipmentLights::Native& light){
            // Every model near a torch reports it.
            const auto end=out.banks.begin()+out.count;
            if(std::any_of(out.banks.begin(),end,[&](const auto& known){return !std::memcmp(&known,&light,sizeof light);}))return;
            if(out.count<out.banks.size())out.banks[out.count++]=light;
            else full=true;
        });
    // A stock frame that advanced while the journals were read describes another frame's banks.
    const bool current=!why&&read.frame==spellFogOpenFrame(false);
    if(!current)out.count=0;
    read.complete=current&&!full;
    if(out.count&&!dev->equipmentLightsLogged.exchange(true))logf("EQUIPMENTLIGHTS active map=%s banks=%u",state.map,out.count);
    return out.count;
}
