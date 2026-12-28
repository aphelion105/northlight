// The rows the ray shaders read ships from: the count, then four rows per ship.
constexpr size_t ShipRowFirst=96;
constexpr size_t ShipRowCount=ShipRowFirst+1+4*nlvk::ship_reflections::Instances;
static_assert(ShipRowCount<=NorthlightEffectRegisters::Rows);

struct TideglassShips {
    std::shared_ptr<const DeviceArena> models;
    unsigned count=0;
};

nlvk::ship_reflections::Build buildShipModels(const std::filesystem::path& root,const nlvk::ship_reflections::DisplaySlots& displays,
                                              VkDeviceSize limit,const std::atomic<bool>& cancelled){
    using namespace NorthlightGI;
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    nlvk::ship_reflections::Build result;
    result.displays=displays;
    auto& words=result.arena.words;
    for(unsigned i=0;i<displays.size()&&!cancelled.load(std::memory_order_relaxed);++i){
        if(!displays[i])continue;
        const auto path=root/"transports"/(std::to_string(displays[i])+".fgs");
        const auto refuse=[&](const char* reason){
            result.unavailable[i]=true;
            logf("TIDEGLASS ship not reflected display=%u reason=%s",displays[i],reason);
        };
        std::error_code missing;
        if(!std::filesystem::is_regular_file(path,missing)){refuse("no model in world-cache/transports, rerun the installer");continue;}
        WorldScene scene;
        BVH tree;
        std::string error;
        const auto admit=[&](uint64_t bytes){return bytes<=ResidentBudget&&!cancelled.load(std::memory_order_relaxed);};
        if(!loadScene(NorthlightFiles::pathUtf8(path).c_str(),scene,error,admit)||!tree.build(std::move(scene),error)){
            if(!cancelled.load(std::memory_order_relaxed))refuse(error.c_str());
            continue;
        }
        // Each model's nodes must start on a multiple of 16 words.
        const size_t aligned=(words.size()+15)&~size_t(15);
        const auto model=packStaticMirror({"display "+std::to_string(displays[i]),{}},tree,true,aligned*4<limit?limit-aligned*4:0);
        if(model.words.empty()){
            // A model rejected from an empty arena cannot fit on this device.
            result.unavailable[i]=words.empty();
            continue;
        }
        words.resize(aligned);
        result.first[i]=uint32_t(aligned);
        result.arena.nodes+=model.nodes;
        words.insert(words.end(),model.words.begin(),model.words.end());
    }
    return result;
}

#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
// "display,x,y,z,yaw;..." in degrees, yards from the camera.
void fixtureShips(const nlvk::FrameState& state,NorthlightTideglassX64::Inputs& inputs){
    const char* list=std::getenv("NORTHLIGHT_TEST_TIDEGLASS_SHIPS");
    for(;list&&*list&&inputs.shipCount<inputs.ships.size();list=std::strchr(list,';'),list=list?list+1:list){
        unsigned display=0;
        float x=0,y=0,z=0,yaw=0;
        if(std::sscanf(list,"%u,%f,%f,%f,%f",&display,&x,&y,&z,&yaw)!=5)continue;
        auto& ship=inputs.ships[inputs.shipCount++];
        const float turn=yaw*3.14159265f/180.f,c=std::cos(turn),s=std::sin(turn);
        const float pose[16]={c,s,0,0, -s,c,0,0, 0,0,1,0, state.position[0]+x,state.position[1]+y,state.position[2]+z,1};
        ship.identity=ship.guid=inputs.shipCount;ship.display=display;ship.known=true;
        std::copy_n(pose,16,ship.transform);
    }
}
#endif

// Fills the ship rows with this frame's poses. The models are held by the frame until its recording retires.
TideglassShips bindTideglassShips(Device* dev,HostFrame& frame,const nlvk::FrameState& state,float (*rows)[4]){
    using namespace NorthlightTideglassX64;
    using namespace nlvk::ship_reflections;
    auto& ships=dev->ships;
    std::lock_guard<std::mutex> guard(ships.lock);
    ships.used.store(true,std::memory_order_relaxed);
    if(ships.map!=state.map){
        ships.map=state.map;
        ships.routes.reset();ships.known={};
    }
    Inputs inputs;
    const auto& layout=waterLayout();
    const auto base=NorthlightX64World::worldImage().base;
    if(base&&layout.ships)readShips(base,layout,inputs);
    if(base&&layout.objects){
        readKnown(base,layout,clientThread,ships.known,[&](float (&eye)[2]){std::copy_n(state.position,2,eye);return true;},inputs);
        if(!ships.known.walked&&!ships.unreadable.exchange(true))
            logf("TIDEGLASS ships moved by the server are not reflected: the client's object list is not readable");
    }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    fixtureShips(state,inputs);
#endif
    ReflectionObject objects[kMaxReflectionObjects];
    const unsigned count=ships.routes.select(inputs,GetTickCount(),state.position,objects);
    std::stable_sort(objects,objects+count,[&](const ReflectionObject& a,const ReflectionObject& b){
        return ReflectionObjectDistanceSquared(a,state.position)<ReflectionObjectDistanceSquared(b,state.position);
    });
    TideglassShips result;
    std::lock_guard<std::mutex> hostGuard(hostLock);
    const auto start=[&](const DisplaySlots& displays,std::shared_ptr<std::atomic<bool>> cancelled){
        const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
        const auto limit=std::min<VkDeviceSize>(ModelBudget,dev->host.staticMirror.maxRange);
        return std::async(std::launch::async,[root,displays,limit,cancelled]{return buildShipModels(root,displays,limit,*cancelled);});
    };
    ships.models.update(objects,count,state.position,GetTickCount64(),start,[&](const Arena& source){
        auto next=uploadStaticMirror(dev,source);
        if(next)logf("TIDEGLASS ship models ready nodes=%u bytes=%llu",source.nodes,static_cast<unsigned long long>(next->bytes));
        return next;
    });
    for(unsigned i=0;i<count&&result.count<Instances;++i){
        const auto first=ships.models.find(objects[i].display);
        if(first!=NoModel&&instanceRows(objects[i],first,rows+ShipRowFirst+1+4*result.count))++result.count;
    }
    if(!result.count)return {};
    try {
        auto& pins=frame.staticMirrorPins;
        if(std::find(pins.begin(),pins.end(),ships.models.active)==pins.end())pins.push_back(ships.models.active);
    }catch(const std::bad_alloc&){return {};}
    result.models=ships.models.active;
    rows[ShipRowFirst][0]=float(result.count);
    if(!ships.logged.exchange(true))logf("TIDEGLASS ship reflections active map=%s ships=%u display=%u",state.map,result.count,objects[0].display);
    return result;
}

void releaseTideglassShips(Device* dev){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    if(!dev->ships.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> guard(dev->ships.lock);
    std::lock_guard<std::mutex> hostGuard(hostLock);
    dev->ships.models.release();
}
