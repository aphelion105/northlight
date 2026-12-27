// Ripples of swimmers on the liquid surface: the grid and the shader of the D3D9 renderer (ripple_grid.h, ripple_ps.hlsl).
// Each liquid has two textures, one with the waves so far and one that receives the next step. They belong to the
// device, because the world framebuffer changes from frame to frame.

// What the surface shaders need to read the grid. No state: the water is drawn without ripples.
struct TideglassRippleSurface {
    const HostTarget* state=nullptr;
    float area[4]{};
};

// World roots of every model draw, three floats each. Most skinned draws are culled on the GPU, so their commands are
// not written yet and the culling input is read instead. Takes objectLock: the caller must not hold hostLock.
std::vector<float> tideglassActorRoots(Device* dev,const OpenPass& world,const nlvk::FrameState& state){
    namespace A=nlvk::actor_selection;
    std::vector<const ReplayOp*> written,culledOps;
    std::vector<CulledDraws> culled;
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
            if(!op.indirect.args){
                if(op.instances&&op.primitives&&op.instances<=64&&actorProjectionMatches(dev,op,state.projection))written.push_back(&op);
                continue;
            }
            bool onGpu=false;
            if(op.indirect.indexed&&op.indirect.count){
                std::lock_guard<std::mutex> guard(objectLock);
                onGpu=culledOnGpu(dev,op.indirect);
            }
            if(onGpu){culled.push_back({&op.indirect});culledOps.push_back(&op);}
            else written.push_back(&op);
        }
    }
    // A group counts only when all its roots are readable.
    struct Group {size_t first,count;};
    std::vector<Group> groups;
    // One entry per instance. They point into tracked objects, so objectLock is held until the last read.
    std::vector<const unsigned char*> bones;
    std::vector<const SetBinding*> palettes;
    std::vector<A::IndirectCommand> commands;
    A::PaletteReads reads;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        const auto want=[&](const ActorRows& set,uint32_t first,uint32_t count){
            if(!count||count>64)return Group{};
            const Group group{bones.size(),count};
            for(uint32_t i=0;i<count;++i){
                bones.push_back(actorBinding(dev,*set.records,(VkDeviceSize(first)+i)*160+148,4));
                palettes.push_back(set.rows);
            }
            return group;
        };
        const auto wantEach=[&](const ActorRows& set,uint32_t first,uint32_t count){
            const auto group=want(set,first,count);
            for(size_t i=0;i<group.count;++i)groups.push_back({group.first+i,1});
        };
        for(const auto* op:written){
            const auto set=actorRows(dev,*op);
            if(!set.records||!set.rows)continue;
            if(!op->indirect.args){wantEach(set,op->actor.instance,op->instances);continue;}
            if(!indirectCommands(dev,op->indirect,commands))continue;
            for(const auto& command:commands)
                if(const auto group=want(set,command.firstInstance,command.instances);group.count)groups.push_back(group);
        }
        for(size_t i=0;i<culled.size();++i){
            if(!culled[i].searched)readCulledDraws(dev,culled,i);
            const auto set=actorRows(dev,*culledOps[i]);
            if(!set.records||!set.rows)continue;
            for(const auto& draw:culled[i].draws)wantEach(set,draw.firstInstance,draw.instances);
        }
        reads=A::readPalettes(bones,state.inverseView,[&](size_t instance,uint32_t bone){
            return actorBinding(dev,*palettes[instance],VkDeviceSize(bone)*16,48);
        });
    }
    std::vector<float> roots;
    roots.reserve(3*bones.size());
    for(const auto& group:groups){
        const auto start=roots.size();
        for(size_t i=0;i<group.count;++i){
            const auto* pose=reads.pose(group.first+i);
            if(!pose){roots.resize(start);break;}
            roots.insert(roots.end(),pose->root,pose->root+3);
        }
    }
    return roots;
}

void tideglassRipplesReset(Device* dev){
    std::lock_guard<std::mutex> guard(hostLock);
    auto& ripples=dev->host.tideglassRipples;
    for(auto& grid:ripples.grids){
        grid.current.state.valid=false;
        if(grid.recording.cb)grid.superseded.push_back(grid.recording.cb);
        grid.recording={};
    }
    ripples.contacts.reset();
}

// Once a frame: what touches the liquids, from this frame's draws.
void sampleTideglassContacts(Device* dev,const OpenPass& world,const nlvk::FrameState& state,unsigned long long frameId,unsigned now){
    auto& ripples=dev->host.tideglassRipples;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if(ripples.contactsSampled&&ripples.contactFrame==frameId)return;
    }
    const auto roots=tideglassActorRoots(dev,world,state);
    std::lock_guard<std::mutex> guard(hostLock);
    if(std::strcmp(ripples.contactMap,state.map)){
        std::snprintf(ripples.contactMap,sizeof ripples.contactMap,"%s",state.map);
        ripples.contacts.reset();
    }
    const auto& window=dev->host.underwaterArchive.tiles.window;
    ripples.contacts.sampleWindow(roots.data(),roots.size()/3,state.position,now,window);
    ripples.contactFrame=frameId;ripples.contactsSampled=true;
}

// How long the glow along the edges of slime takes to follow what is found there.
constexpr float SlimeContactEaseSeconds=.3f;

// Marks where something crosses the surface and spreads its foam into the next texture of the grid, after its steps.
// The scene must be the one before any liquid. Water needs the ground, or its own shore would count as a contact.
bool markTideglassContacts(Device* dev,VkCommandBuffer cb,HostFrame& frame,const HostTarget& before,const TideglassGroundMap& ground,
                           const float (&surfaceRows)[96][4],const HostTarget& neutral,bool slime,double seconds,
                           const HostTarget& marks,const HostTarget& spread,const HostTarget& state,const HostTarget& next){
    float rows[96][4];
    std::memcpy(rows,surfaceRows,sizeof rows);
    NorthlightTideglass::groundFieldRows(rows,ground.origin,ground.liquid);
    rows[60][0]=slime?0.f:1.f;rows[60][1]=rows[60][2]=rows[60][3]=0;
    HostPass find;
    find.name="Tideglass contact marks";find.code=tideglass_contact_marks_spv;find.bytes=sizeof tideglass_contact_marks_spv;
    find.target=&marks;find.rows=rows;find.rowCount=std::size(rows);
    find.textures[1]={before.view};find.textures[4]={neutral.view};find.textures[7]=ground.bed;
    if(!hostDraw(dev,cb,frame,find,nlvk::Family::Tideglass))return false;

    constexpr float cell=1.f/ripples::kRippleCells;
    const auto step=[&](const HostTarget& target,const float (&way)[4],const HostTarget& from,const HostTarget& held,const HostTarget& counted){
        const float rise=std::clamp(1.f-std::exp(-float(seconds)/(slime?SlimeContactEaseSeconds:ripples::kContactFoamRiseSeconds)),0.f,1.f);
        const float constants[2][4]={{way[0],way[1],way[2],way[3]},{rise,slime?1.f:0.f,0,0}};
        HostPass pass;
        pass.name="Tideglass contact spread";pass.code=tideglass_contact_spread_spv;pass.bytes=sizeof tideglass_contact_spread_spv;
        pass.target=&target;pass.rows=constants;pass.rowCount=std::size(constants);
        pass.textures[0]={from.view};pass.textures[1]={held.view};pass.textures[2]={counted.view};
        return hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass);
    };
    // Slime keeps what was found where the camera can't look this frame.
    return step(spread,{slime?1.f:0.f,0,0,cell},marks,slime?state:neutral,neutral)&&
           step(marks,{cell,0,1,cell},spread,neutral,neutral)&&
           step(next,{0,cell,2,cell},marks,state,spread);
}

// Records this frame's steps of one liquid's grid. Outside a render pass, and only over water the caller is about to draw.
// before: the depth without any liquid, null when it is unknown.
TideglassRippleSurface advanceTideglassRipples(Device* dev,VkCommandBuffer cb,HostFrame& frame,const OpenPass& world,
                                               const nlvk::FrameState& state,const Config& config,const HostTarget& neutral,bool slime,float regionalStrength,
                                               const TideglassGroundMap& ground,const HostTarget* before,const float (&surfaceRows)[96][4]){
    using Ripples=HostState::TideglassRipples;
    auto& all=dev->host.tideglassRipples;
    auto& grid=all.grids[slime?1:0];
    const char* liquid=slime?"slime":"water";
    const auto physics=slime?ripples::SlimePhysics(config.slimeRippleSpeed,config.slimeStyle.rippleResponse,regionalStrength)
                            :ripples::WaterPhysics(config.shoreWaves);
    const auto surface=[&](const Ripples::History& history){
        TideglassRippleSurface out;
        out.state=&grid.image[history.index];
        out.area[0]=history.state.origin[0];out.area[1]=history.state.origin[1];
        out.area[2]=1.f/ripples::kRippleArea;out.area[3]=config.rippleStrength*physics.rippleResponse;
        return out;
    };
    const auto frameId=worldFrame();
    {
        std::lock_guard<std::mutex> guard(hostLock);
        const auto& queues=dev->host.worldQueues;
        if(const char* reason=all.unavailable?all.unavailable:queues.split?"world passes use more than one queue":nullptr){
            for(auto& each:all.grids)each.current.state.valid=false;
            if(!all.unavailableLogged){
                all.unavailableLogged=true;
                logf("TIDEGLASS contact ripples unavailable: %s",reason);
            }
            return {};
        }
        // One queue has to be known first: its submission order is what orders the two textures.
        if(!queues.shared())return {};
        if(grid.recording.cb==cb&&grid.recording.frame==frameId)return surface(grid.recording.next);
        if(grid.current.state.valid&&grid.current.frame==frameId)return surface(grid.current);
        for(auto& image:grid.image)if(!hostDeviceTarget(dev,image,ripples::kRippleCells,ripples::kRippleCells,VK_FORMAT_R32G32B32A32_SFLOAT)){
            all.unavailable="its textures could not be created";
            return {};
        }
        for(auto& image:all.marks)if(!hostDeviceTarget(dev,image,ripples::kRippleCells,ripples::kRippleCells,VK_FORMAT_R16_SFLOAT)){
            all.unavailable="its contact textures could not be created";
            return {};
        }
    }
    auto clock=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    float testSeconds=config.testSeconds;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Every world frame counts as this many milliseconds.
    if(const char* step=std::getenv("NORTHLIGHT_TEST_TIDEGLASS_RIPPLE_MS")){
        clock=double(frameId)*std::atof(step)*.001;
        testSeconds=-1.f;
    }
#endif
    sampleTideglassContacts(dev,world,state,frameId,unsigned(uint64_t(clock*1000.)));

    Ripples::History next;
    unsigned generation;
    WaterMover movers[kWaterMaxMovers]{};
    int moverCount;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        next=grid.current;generation=grid.generation;
        if(grid.recording.cb)grid.superseded.push_back(grid.recording.cb);
        grid.recording={};
        moverCount=all.contacts.movers(slime?3u:1u,movers);
    }
    NorthlightTideglassX64::RippleView view;
    std::snprintf(view.map,sizeof view.map,"%s",state.map);
    view.width=frame.world.key.w;view.height=frame.world.key.h;
    if(const char* reason=next.state.valid?view.breaks(next.view,clock-next.clock):nullptr){
        next.state.valid=false;
        static std::atomic<unsigned> logged{0};
        if(logged.fetch_add(1,std::memory_order_relaxed)<16||NorthlightDiagnostics::enabled())
            logf("TIDEGLASS contact ripples restarted liquid=%s reason=%s map=%s",liquid,reason,state.map);
    }
    // Over the same square as the ground heights, the shaders look both up at one place.
    float origin[2]={ripples::OriginFor(state.position[0]),ripples::OriginFor(state.position[1])};
    if(ground.bed.view)std::copy_n(ground.origin,2,origin);
    const double seconds=ripples::FrameSeconds(testSeconds,next.testSeconds,next.state.valid?clock-next.clock:0.);
    const bool pulse=std::any_of(movers,movers+moverCount,[](const WaterMover& mover){return !mover.continuous;});
    const auto plan=ripples::AdvanceGrid(next.state,origin,seconds,pulse);
    next.view=view;next.clock=clock;next.testSeconds=testSeconds;next.frame=frameId;

    bool recorded=true;
    if(plan.clear){
        HostPass clear;
        clear.name="Tideglass ripple clear";clear.target=&grid.image[next.index];
        clear.code=tideglass_surface_neutral_frag_spv;clear.bytes=sizeof tideglass_surface_neutral_frag_spv;
        clear.clearTarget=true;
        clear.blend.colorWriteMask=0;   // the shader writes only red, drawing it would leave the other channels undefined
        recorded=hostDraw(dev,cb,frame,clear,nlvk::Family::Tideglass);
    }
    const float liquidClock=nlvk::liquidSeconds(config.testSeconds,GetTickCount64());
    for(int step=0;recorded&&step<plan.passes;++step){
        float rows[ripples::kRippleRows][4];
        ripples::StepRows(rows,physics,next.state,plan,step,liquidClock,movers,moverCount);
        HostPass pass;
        pass.name="Tideglass ripple step";pass.code=tideglass_ripple_step_spv;pass.bytes=sizeof tideglass_ripple_step_spv;
        pass.target=&grid.image[next.index^1];
        pass.rows=rows;pass.rowCount=std::size(rows);
        pass.textures[0]={grid.image[next.index].view};
        // No measured level: the movers were already checked against the liquid's height.
        pass.textures[1]=pass.textures[2]={neutral.view};
        if(physics.usesGround&&ground.bed.view)pass.textures[2]={ground.bed.view};
        recorded=hostDraw(dev,cb,frame,pass,nlvk::Family::Tideglass);
        next.index^=1;
    }
    const bool contacts=before&&ground.bed.view&&ground.liquid;
    if(recorded&&contacts){
        recorded=markTideglassContacts(dev,cb,frame,*before,ground,surfaceRows,neutral,slime,seconds,all.marks[0],all.marks[1],
                                       grid.image[next.index],grid.image[next.index^1]);
        next.index^=1;
        record(cb,"NORTHLIGHT_TIDEGLASS_CONTACT_FOAM");
    }
    std::lock_guard<std::mutex> guard(hostLock);
    if(!recorded){grid.current.state.valid=false;return {};}
    grid.recording={cb,frameId,generation,next};
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    logf("TIDEGLASS ripple step liquid=%s frame=%llu clear=%d passes=%d transport=%d movers=%d foam=%d",liquid,frameId,int(plan.clear),
         plan.passes,int(plan.transportOnly),moverCount,int(contacts));
#endif
    if(moverCount&&!grid.logged){
        grid.logged=true;
        logf("TIDEGLASS contact ripples active liquid=%s map=%s contacts=%d",liquid,state.map,moverCount);
    }
    return surface(next);
}

// A recorded step becomes the state of the waves only once its command buffer was submitted.
template<class HasCommand> void tideglassRipplesOnSubmit(Device* dev,const HasCommand& hasCommand,VkResult result){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    std::lock_guard<std::mutex> guard(hostLock);
    for(auto& grid:dev->host.tideglassRipples.grids){
        // A replaced recording still writes the textures when it is submitted after all.
        const auto ran=std::remove_if(grid.superseded.begin(),grid.superseded.end(),hasCommand);
        if(ran!=grid.superseded.end()){
            grid.superseded.erase(ran,grid.superseded.end());
            grid.current.state.valid=false;++grid.generation;
        }
        if(!grid.recording.cb||!hasCommand(grid.recording.cb))continue;
        if(result==VK_SUCCESS){
            grid.current=grid.recording.next;
            // Another step ran after this one was recorded, so the textures no longer match its plan.
            if(grid.recording.generation!=grid.generation)grid.current.state.valid=false;
            ++grid.generation;
        }
        grid.recording={};
    }
}
