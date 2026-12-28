using nlvk::static_mirror::Arena;
using nlvk::static_mirror::ArenaBudget;
using nlvk::static_mirror::CoverageRadius;
using nlvk::static_mirror::DeviceArena;
using nlvk::static_mirror::Location;
using nlvk::static_mirror::Request;
using nlvk::static_mirror::ResidentBudget;

struct MirrorArenaHeader {uint32_t nodes,faces,vertices,materials,texels,nodeCount,faceCount,version;};
struct MirrorArenaMaterial {
    NorthlightGI::Vec3 albedo;
    float cutoff;
    uint32_t offset,width,height,address;
    NorthlightGI::Vec3 room;
};
static_assert(sizeof(MirrorArenaHeader)==32&&sizeof(MirrorArenaMaterial)==44&&
              sizeof(NorthlightGI::WorldVertex)==32&&sizeof(NorthlightGI::WorldTriangle)==16);

std::vector<std::string> casterTileFiles(const std::filesystem::path& root,const Location& here,
                                         NorthlightGI::Vec3 low,NorthlightGI::Vec3 high,bool complete=false){
    auto tile=[](float v){return int(std::floor((NorthlightRegionalFog::WorldZero-v)/NorthlightRegionalFog::TileSize));};
    std::vector<std::string> files;
    bool center=false;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/here.map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        std::error_code error;
        if(!std::filesystem::is_regular_file(path,error)){
            if(complete)return {};
            continue;
        }
        center|=x==tile(here.eye.y)&&y==tile(here.eye.x);
        files.push_back(NorthlightFiles::pathUtf8(path));
    }
    if(!center)files.clear();
    return files;
}

Arena refuseStaticMirror(const Location& here,const std::string& reason){
    logf("TIDEGLASS static mirror refused map=%s reason=%s",here.map.c_str(),reason.c_str());
    return {};
}

Arena packStaticMirror(Location here,const NorthlightGI::BVH& tree,bool lit=true,VkDeviceSize limit=ArenaBudget);

Arena buildStaticMirror(const std::filesystem::path& root,const Request& wanted,float reach,VkDeviceSize limit,
                        NorthlightGI::LocalSceneCache& cache,const std::atomic<bool>& cancelled){
    using namespace NorthlightGI;
    const auto& here=wanted.at;
    // The eye may move this far before the next build, and the reflection still has to reach.
    const float radius=reach+nlvk::StaticMirrorRange::Rebuild;
    const Vec3 extent{radius,radius,std::max(220.f,reach)};
    const Vec3 low=here.eye-extent,high=here.eye+extent;
    const auto files=casterTileFiles(root,here,low,high);
    if(files.empty())return refuseStaticMirror(here,"missing required tiles");
    BVH tree;
    std::string error;
    if(!cache.build(files,NorthlightFiles::pathUtf8(root/"models"),here.map,low,high,tree,error,
                            [&](uint64_t bytes){return bytes<=ResidentBudget&&!cancelled.load(std::memory_order_relaxed);},
                            true,{},{},false,nullptr,
                            [&](uint32_t category,Vec3 min,Vec3 max){return nlvk::static_mirror::reflects(category,min,max,here.eye,wanted.details);})){
        if(cancelled.load(std::memory_order_relaxed))return {};
        return refuseStaticMirror(here,error);
    }
    auto result=packStaticMirror(here,tree,true,limit);
    result.radius=radius;result.reach=reach;
    return result;
}

// Dense cities don't fit at every distance, so a refused build tries again with less around the eye.
Arena buildStaticMirror(const std::filesystem::path& root,const Request& wanted,VkDeviceSize limit,
                        NorthlightGI::LocalSceneCache& cache,const std::atomic<bool>& cancelled){
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    auto result=buildStaticMirror(root,wanted,wanted.reach,limit,cache,cancelled);
    for(const float reach:{672.f,528.f,480.f,320.f,160.f}){
        if(!result.words.empty()||cancelled.load(std::memory_order_relaxed))break;
        if(reach<wanted.reach)result=buildStaticMirror(root,wanted,reach,limit,cache,cancelled);
    }
    return result;
}

Arena packStaticMirror(Location here,const NorthlightGI::BVH& tree,bool lit,VkDeviceSize limit){
    using namespace NorthlightGI;
    const auto& scene=tree.scene();
    std::vector<BVH::RayNode> boxes;
    std::vector<uint32_t> order;
    tree.exportRayTree(boxes,order);
    const auto pairs=nlvk::static_mirror::pairTree(boxes);
    // Nodes start on a multiple of 16 words.
    constexpr size_t NodesAt=16;
    const uint64_t fixed=NodesAt*4+pairs.nodes.size()*sizeof(nlvk::static_mirror::PairNode)+order.size()*sizeof(WorldTriangle)+
                         scene.vertices.size()*sizeof(WorldVertex)+scene.materials.size()*sizeof(MirrorArenaMaterial);
    if(boxes.empty()||order.empty())return refuseStaticMirror(here,"no casters in range");
    if(fixed+sizeof(uint32_t)>limit)return refuseStaticMirror(here,"arena byte limit exceeded");
    // The shader's stack holds 32 waiting children. A search that needs more gives up.
    if(pairs.depth>32)logf("TIDEGLASS static mirror tree deeper than the search stack depth=%u stack=32 map=%s",pairs.depth,here.map.c_str());

    Arena result{std::move(here),{},uint32_t(pairs.nodes.size())};
    auto& words=result.words;
    words.reserve(size_t(fixed/4));
    words.resize(sizeof(MirrorArenaHeader)/4);
    auto append=[&](const auto& value){
        const auto start=words.size();
        words.resize(start+sizeof value/4);
        std::memcpy(words.data()+start,&value,sizeof value);
    };
    MirrorArenaHeader head{};
    words.resize(NodesAt);
    head.nodes=uint32_t(words.size());for(const auto& n:pairs.nodes)append(n);
    head.faces=uint32_t(words.size());for(auto i:order)append(scene.triangles[i]);
    head.vertices=uint32_t(words.size());for(const auto& v:scene.vertices)append(v);
    head.materials=uint32_t(words.size());

    std::vector<uint32_t> texels{0xffffffffu};
    std::unordered_map<const uint8_t*,uint32_t> textureOffsets;
    for(size_t i=0;i<scene.materials.size();++i){
        const auto& material=tree.material(i);
        MirrorArenaMaterial value{material.albedo,lit?material.alphaCutoff:-1.f,0,1,1,
                                  material.addressU|(material.addressV<<4),material.roomDiffuse};
        const auto bytes=material.texels();
        if(material.width&&material.height&&bytes.size()==uint64_t(material.width)*material.height*4){
            value.width=material.width;value.height=material.height;
            const auto prior=textureOffsets.emplace(bytes.data(),uint32_t(texels.size()));
            value.offset=prior.first->second;
            if(prior.second){
                if(fixed+texels.size()*4+bytes.size()>limit)return refuseStaticMirror(result.location,"arena byte limit exceeded");
                texels.resize(texels.size()+bytes.size()/4);
                std::memcpy(texels.data()+value.offset,bytes.data(),bytes.size());
            }
        }
        append(value);
    }
    head.texels=uint32_t(words.size());words.insert(words.end(),texels.begin(),texels.end());
    head.nodeCount=result.nodes;head.faceCount=uint32_t(order.size());head.version=2;
    std::memcpy(words.data(),&head,sizeof head);
    return result;
}

// Set zero stays the ordinary effect host ABI. Set one holds the scenery, set two the ship models.
bool staticMirrorLayout(Device* dev){
    auto& state=dev->host.staticMirror;
    if(state.pipelineLayout&&state.shipPipelineLayout)return true;
    if(!state.setLayout){
        const VkDescriptorSetLayoutBinding storage{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,
                                                   VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount=1;info.pBindings=&storage;
        if(dev->CreateDescriptorSetLayout(dev->handle,&info,nullptr,&state.setLayout)!=VK_SUCCESS)return false;
    }
    const VkDescriptorSetLayout layouts[]={dev->host.setLayout,state.setLayout,state.setLayout};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount=2;info.pSetLayouts=layouts;
    if(!state.pipelineLayout&&dev->CreatePipelineLayout(dev->handle,&info,nullptr,&state.pipelineLayout)!=VK_SUCCESS)return false;
    info.setLayoutCount=3;
    return dev->CreatePipelineLayout(dev->handle,&info,nullptr,&state.shipPipelineLayout)==VK_SUCCESS;
}

std::shared_ptr<const DeviceArena> uploadStaticMirror(Device* dev,const Arena& source){
    const VkDeviceSize bytes=source.words.size()*4;
    if(!bytes||bytes>ArenaBudget||bytes>dev->host.staticMirror.maxRange||!staticMirrorLayout(dev))return {};

    auto result=std::make_shared<DeviceArena>();
    result->location=source.location;result->device=dev->handle;
    result->destroyBuffer=dev->DestroyBuffer;result->freeMemory=dev->FreeMemory;result->destroyPool=dev->DestroyDescriptorPool;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size=bytes;buffer.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if(dev->CreateBuffer(dev->handle,&buffer,nullptr,&result->buffer)!=VK_SUCCESS)return {};
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(dev->handle,result->buffer,&req);
    if(req.size>ArenaBudget)return {};
    constexpr VkMemoryPropertyFlags coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type=deviceMemoryType(dev,req.memoryTypeBits,coherent|VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(type==~0u)type=deviceMemoryType(dev,req.memoryTypeBits,coherent);
    if(type==~0u)return {};
    VkMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize=req.size;memory.memoryTypeIndex=type;
    if(dev->AllocateMemory(dev->handle,&memory,nullptr,&result->memory)!=VK_SUCCESS||
       dev->BindBufferMemory(dev->handle,result->buffer,result->memory,0)!=VK_SUCCESS)return {};
    void* mapped=nullptr;
    if(dev->MapMemory(dev->handle,result->memory,0,bytes,0,&mapped)!=VK_SUCCESS)return {};
    // The generation is immutable before it can enter any application queue submission.
    std::memcpy(mapped,source.words.data(),size_t(bytes));
    dev->UnmapMemory(dev->handle,result->memory);

    const VkDescriptorPoolSize storage{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&storage;
    if(dev->CreateDescriptorPool(dev->handle,&pool,nullptr,&result->pool)!=VK_SUCCESS)return {};
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool=result->pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&dev->host.staticMirror.setLayout;
    if(dev->AllocateDescriptorSets(dev->handle,&alloc,&result->set)!=VK_SUCCESS)return {};
    const VkDescriptorBufferInfo range{result->buffer,0,bytes};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet=result->set;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&range;
    dev->UpdateDescriptorSets(dev->handle,1,&write,0,nullptr);
    result->bytes=req.size;
    MirrorArenaHeader header{};
    std::memcpy(&header,source.words.data(),sizeof header);
    result->faceCount=header.faceCount;
    result->cubeOffsets=source.cubeOffsets;
    result->placedModels=source.placedModels;
    // Point cubes also pin uploads when sun shadows and reflections are off.
    dev->host.staticMirror.used.store(true,std::memory_order_relaxed);
    return result;
}

std::shared_ptr<const DeviceArena> staticMirrorScene(Device* dev,const nlvk::FrameState& frame,const Config& config){
    if(!NorthlightLocalLights::safeMap(frame.map)||!std::all_of(frame.position,frame.position+3,[](float v){return std::isfinite(v)&&std::abs(v)<100000.f;}))return {};
    const Request wanted{{frame.map,{frame.position[0],frame.position[1],frame.position[2]}},
                         water::ReflectionReach(config.reflectionDistance),unsigned(config.reflectionProducer),config.reflectionSceneryDetails};
    std::lock_guard<std::mutex> g(hostLock);
    auto& state=dev->host.staticMirror;
    const auto start=[&](const Request& request,std::shared_ptr<std::atomic<bool>> cancelled){
        state.used.store(true,std::memory_order_relaxed);
        if(!state.cache)state.cache=std::make_shared<NorthlightGI::LocalSceneCache>();
        const auto root=std::filesystem::path(layerDir).parent_path()/"world-cache";
        const auto limit=std::min<VkDeviceSize>(ArenaBudget,state.maxRange);
        return std::async(std::launch::async,[root,request,limit,cancelled,cache=state.cache]{
            return buildStaticMirror(root,request,limit,*cache,*cancelled);
        });
    };
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    // Compare the actor and control frames only after the fixture's background
    // build finishes. The normal scene path still handles missing tiles.
    if(std::getenv("NORTHLIGHT_TEST_TIDEGLASS_ACTOR_OCCLUSION")&&state.pending.valid())state.pending.wait();
#endif
    return state.scene(wanted,GetTickCount64(),start,[&](const Arena& source){
        auto next=uploadStaticMirror(dev,source);
        if(next)logf("TIDEGLASS static mirror ready map=%s nodes=%u bytes=%llu radius=%.0f reach=%.0f of %.0f details=%d",source.location.map.c_str(),
                     source.nodes,static_cast<unsigned long long>(next->bytes),source.radius,source.reach,wanted.reach,int(wanted.details));
        return next;
    });
}

// World scenery is switched off. The memory goes back once no recorded frame uses it.
void releaseStaticMirror(Device* dev){
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Tideglass);
    if(!dev->host.staticMirror.used.load(std::memory_order_relaxed))return;
    std::lock_guard<std::mutex> g(hostLock);
    dev->host.staticMirror.disable();
}

// Two boxes over one river in Elwynn Forest, with the colours D3D9 gives them. Too small to need a worker.
Arena buildFixtureMirror(){
    using namespace NorthlightGI;
    const auto fixture=water::RiverFixture();
    WorldScene scene;
    for(unsigned i=0;i<fixture.count;++i){
        const auto& box=fixture.boxes[i];
        const auto base=uint32_t(scene.vertices.size());
        for(unsigned corner=0;corner<8;++corner){
            const auto at=box.Corner(corner);
            WorldVertex vertex{};
            vertex.position={at[0],at[1],at[2]};
            scene.vertices.push_back(vertex);
        }
        const auto& order=water::OwnedFixtureTriangles;
        for(size_t j=0;j<order.size();j+=3)scene.triangles.push_back({base+order[j],base+order[j+1],base+order[j+2],i});
        WorldMaterial material;
        material.albedo={1,1,1};material.alphaCutoff=0;
        material.width=material.height=1;
        material.rgba={uint8_t(box.colour>>16),uint8_t(box.colour>>8),uint8_t(box.colour),255};
        scene.materials.push_back(std::move(material));
    }
    const auto& centre=fixture.boxes[0].centre;
    const Location here{"Azeroth",{centre[0],centre[1],centre[2]}};
    BVH tree;
    std::string error;
    if(!tree.build(std::move(scene),error))return refuseStaticMirror(here,error);
    return packStaticMirror(here,tree,false);
}

std::shared_ptr<const DeviceArena> fixtureMirrorScene(Device* dev,const nlvk::FrameState& frame){
    if(_stricmp(frame.map,"Azeroth")||!water::world::OwnedRiverRegion::Camera(frame.position))return {};
    std::lock_guard<std::mutex> g(hostLock);
    auto& state=dev->host.staticMirror;
    const auto now=GetTickCount64();
    if(!state.fixture&&now>=state.retryAt){
        try {state.fixture=uploadStaticMirror(dev,buildFixtureMirror());}catch(const std::exception&){}
        if(!state.fixture)state.retryAt=now+3000;
    }
    return state.fixture;
}
