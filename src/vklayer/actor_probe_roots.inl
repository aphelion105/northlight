// Dynamic probes (lights-gi plan step 15): the actor roots D3D9's DynamicProbeLayer takes boxes for. A GI-owned walk of the actor
// replay, independent of ActorShadows, the sun, indoors and the shadow variants: every actor op of the world pass, direct (the draw
// record's palette root) or indirect (every sub-draw's roots, whatever the detail map). Included after actor_shadow_draw.inl.

// The quantized roots of one walk. Takes objectLock per op (readActorRecord, readIndirect): the caller must not hold hostLock.
std::vector<NorthlightGI::Vec3> readActorRoots(Device* dev,const OpenPass& world,const nlvk::FrameState& state){
    std::vector<float> xyz;
    for(const auto secondary:world.secondaries){
        const ReplayList* list=nullptr;
        {
            std::lock_guard<std::mutex> guard(replayLock);
            const auto journal=dev->replayLists.find(secondary);
            if(journal!=dev->replayLists.end())list=journal->second.get();
        }
        if(!list||list->broken||!list->active||!list->actorDraws||!list->inheritedPass)continue;
        for(const auto& op:list->ops){
            if(op.kind!=ReplayOp::Actor)continue;
            if(op.indirect.args){
                IndirectRead read;
                if(readIndirect(dev,op,state,read))xyz.insert(xyz.end(),read.roots.begin(),read.roots.end());
                continue;
            }
            if(!op.instances||!op.primitives||!actorProjectionMatches(dev,op,state.projection))continue;
            const auto record=readActorRecord(dev,op,state);
            if(record.hasRoot)xyz.insert(xyz.end(),record.root,record.root+3);
        }
    }
    return nlvk::quantizeActorRoots(xyz.data(),xyz.size()/3,NorthlightGI::Vec3(state.position[0],state.position[1],state.position[2]));
}

// Reuse a walk for 200 ms on the same map, including a successful walk with no actors.
const std::vector<NorthlightGI::Vec3>& actorProbeRoots(Device* dev,const OpenPass& world,const nlvk::FrameState& state,const nlvk::AoSettings& settings){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Gi);
    auto& gi=dev->probeGi;
    if(!settings.gi.dynamicProbes){gi.clearRoots();return gi.roots;}
    const auto now=fixtureSteadyNow();
    if(gi.rootsMap!=state.map||now<gi.rootsAt||now-gi.rootsAt>=std::chrono::milliseconds(200)){
        try{
            gi.roots=readActorRoots(dev,world,state);
            gi.rootsMap=state.map;
            gi.rootsAt=now;
        }catch(const std::bad_alloc&){
            gi.clearRoots(); // Keep the static solve and retry the walk on the next request.
        }
    }
    return gi.roots;
}
