// Lights-gi step 10: D3D9's equipment lights from the actor replay light banks. Read before catalogueLamps, whose Tracker::update
// takes the published lights; the bank read needs the world pass's fog and projection rows (state.hazeInputs, see the decisions log).
unsigned readEquipmentLights(Device* dev,const OpenPass& pass,const nlvk::FrameState& state,nlvk::EquipmentBanks& out){
    EquipmentFogObservation seen;
    out.count=0;
    const uint64_t frame=state.hazeInputs&&pass.legacySecondary?spellFogOpenFrame(false):0;
    const char* why=readEquipmentBanks(dev,pass,state,seen,NorthlightEquipmentLights::MaxReadsPerFrame,frame,
        [&](const NorthlightEquipmentLights::Native& light){if(out.count<out.banks.size())out.banks[out.count++]=light;});
    // A stock frame that advanced while the journals were read describes another frame's banks.
    if(why||pass.earlySpellStamp!=spellFogOpenFrame(false))out.count=0;
    if(out.count&&!dev->equipmentLightsLogged.exchange(true))logf("EQUIPMENTLIGHTS active map=%s banks=%u",state.map,out.count);
    return out.count;
}
