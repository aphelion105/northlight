#pragma once

namespace nlvk::static_world {
template<class D> Page<D>::~Page(){
    if(mapped)dev.UnmapMemory(dev.handle,memory);
    if(buffer)dev.DestroyBuffer(dev.handle,buffer,nullptr);
    if(memory)dev.FreeMemory(dev.handle,memory,nullptr);
    if(charged)budget.release(charged);
}

template<class D> const char* Page<D>::allocate(){
    const bool host=kind==Kind::Staging;
    VkBufferCreateInfo info{};
    info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size=size;
    info.usage=host?VK_BUFFER_USAGE_TRANSFER_SRC_BIT:VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    switch(kind){
    case Kind::Geometry:
    case Kind::Instances:
        info.usage|=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|
                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        break;
    case Kind::Index:info.usage|=VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;break;
    case Kind::Scratch:info.usage|=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;break;
    case Kind::Staging:break;
    }
    VkBuffer created{};
    if(dev.CreateBuffer(dev.handle,&info,nullptr,&created)!=VK_SUCCESS||!created)return "Static buffer creation failed";
    buffer=created;
    VkMemoryRequirements req{};
    dev.GetBufferMemoryRequirements(dev.handle,buffer,&req);
    if(req.size<size||!req.alignment)return "Invalid static buffer memory requirements";
    required=req.size;
    if(auto reason=budget.refusal(req.size))return reason;
    const VkMemoryPropertyFlags flags=host?VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT:VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    uint32_t type=UINT32_MAX;
    for(uint32_t i=0;i<dev.memory.memoryTypeCount;++i){
        const auto& t=dev.memory.memoryTypes[i];
        if(!(req.memoryTypeBits&(1u<<i))||(t.propertyFlags&flags)!=flags||
           t.heapIndex>=dev.memory.memoryHeapCount||dev.memory.memoryHeaps[t.heapIndex].size<req.size)continue;
        type=i;
        coherent=(t.propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
        if(!host||coherent)break;
    }
    if(type==UINT32_MAX)return host?"No mapped staging memory":"No device-local static memory";
    VkMemoryAllocateFlagsInfo addressFlags{};
    addressFlags.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    addressFlags.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo alloc{};
    alloc.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.pNext=host?nullptr:&addressFlags;
    alloc.allocationSize=req.size;
    alloc.memoryTypeIndex=type;
    if(!budget.charge(req.size))return "Static memory reservation failed";
    charged=req.size;
    VkDeviceMemory allocated{};
    if(dev.AllocateMemory(dev.handle,&alloc,nullptr,&allocated)!=VK_SUCCESS||!allocated)return "Static memory allocation failed";
    memory=allocated;
    if(dev.BindBufferMemory(dev.handle,buffer,memory,0)!=VK_SUCCESS)return "Static buffer binding failed";
    if(host){
        void* ptr=nullptr;
        if(dev.MapMemory(dev.handle,memory,0,VK_WHOLE_SIZE,0,&ptr)!=VK_SUCCESS||!ptr)return "Static staging map failed";
        mapped=ptr;
    }else{
        VkBufferDeviceAddressInfo query{};
        query.sType=VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        query.buffer=buffer;
        address=dev.rayQuery.GetBufferDeviceAddress(dev.handle,&query);
        if(!address||address%4||address>UINT64_MAX-size)return "Invalid static buffer device address";
    }
    return nullptr;
}
}

namespace nlvk {
template<class D> void GpuStaticWorldScene<D>::collect(){
    generations_.remove_if([&](const auto& g){return &g!=pending_&&g.view.use_count()==1;});
    cache_.remove_if([](const auto& m){return !m->ready&&m.use_count()==1;});
    pages_.remove_if([](const auto& p){return p.use_count()==1;});
}

template<class D> bool GpuStaticWorldScene<D>::evict(){
    auto oldest=cache_.end();
    for(auto it=cache_.begin();it!=cache_.end();++it)
        if(it->use_count()==1&&(oldest==cache_.end()||(*it)->lastUse<(*oldest)->lastUse))oldest=it;
    if(oldest==cache_.end())return false;
    cache_.erase(oldest);
    pages_.remove_if([](const auto& p){return p.use_count()==1;});
    return true;
}

template<class D> const char* GpuStaticWorldScene<D>::reserve(Slice& out,Kind kind,Bytes size,Bytes alignment){
    using namespace static_world;
    const Bytes range=dev_.rayQuery.limits.maxStorageBufferRange;
    if(!size||size>budget_.cap)return "Static slice exceeds memory budget";
    if((kind==Kind::Geometry||kind==Kind::Instances)&&size>range)return "Static storage range exceeded";
    const Bytes target=kind==Kind::Geometry?std::min(16*MiB,range):
                       kind==Kind::Index?8*MiB:kind==Kind::Staging?4*MiB:size;
    for(;;){
        unsigned count=0;
        for(auto& page:pages_)if(page->kind==kind){
            ++count;
            if(out.take(page,size,alignment))return nullptr;
        }
        if(kind==Kind::Geometry&&count>=GeometryPages){
            if(evict())continue;
            return "Static geometry page limit reached";
        }
        const Bytes bytes=std::max(size,std::min(target,budget_.cap/8));
        auto page=std::make_shared<Page>(dev_,budget_,kind,bytes);
        if(auto reason=page->allocate()){
            if(page->required&&page->required<=budget_.cap&&budget_.refusal(page->required)&&evict())continue;
            return reason;
        }
        pages_.push_back(page);
        if(!out.take(page,size,alignment))return "Invalid static slice alignment";
        return nullptr;
    }
}

template<class D> const char* GpuStaticWorldScene<D>::upload(const Slice& dst,uint8_t*& ptr){
    auto& copy=pending_->uploads.emplace_back();
    copy.destination=&dst;
    if(auto reason=reserve(copy.source,Kind::Staging,dst.size,4))return reason;
    ptr=copy.source.mapped();
    return nullptr;
}

template<class D> const char* GpuStaticWorldScene<D>::reserveScratch(Bytes bytes){
    const Bytes alignment=dev_.rayQuery.scratchAlignment;
    if(!alignment||bytes>UINT64_MAX-(alignment-1))return "Static scratch size overflow";
    const Bytes size=bytes+alignment-1;
    if(scratch_&&scratch_->size>=size)return nullptr;
    scratch_.reset();
    if(size>budget_.cap)return "Static scratch exceeds memory budget";
    for(;;){
        auto page=std::make_shared<Page>(dev_,budget_,Kind::Scratch,size);
        if(auto reason=page->allocate()){
            if(page->required&&page->required<=budget_.cap&&budget_.refusal(page->required)&&evict())continue;
            return reason;
        }
        if(!static_world::alignSize(page->address,alignment,scratchAddress_))return "Static scratch address overflow";
        scratch_=std::move(page);
        return nullptr;
    }
}

template<class D> const char* GpuStaticWorldScene<D>::reserveIndex(Index& index,bool top){
    auto& build=index.build;
    build.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    build.type=top?VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR:VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    build.flags=top?VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR:VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    build.pGeometries=index.geometry;
    auto& ray=dev_.rayQuery;
    if(!build.geometryCount||build.geometryCount>ray.maxGeometry)return "Static geometry count exceeds device limit";
    VkAccelerationStructureBuildSizesInfoKHR sizes{};
    sizes.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    ray.GetAccelerationStructureBuildSizesKHR(dev_.handle,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&build,index.counts,&sizes);
    if(!sizes.accelerationStructureSize)return "Invalid static index size";
    pending_->scratch=std::max(pending_->scratch,sizes.buildScratchSize);
    if(auto reason=reserve(index.storage,Kind::Index,sizes.accelerationStructureSize,256))return reason;
    VkAccelerationStructureCreateInfoKHR create{};
    create.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    create.type=build.type;
    create.buffer=index.storage.page->buffer;
    create.offset=index.storage.offset;
    create.size=index.storage.size;
    VkAccelerationStructureKHR handle{};
    if(ray.CreateAccelerationStructureKHR(dev_.handle,&create,nullptr,&handle)!=VK_SUCCESS||!handle)
        return "Static acceleration structure creation failed";
    build.dstAccelerationStructure=index.handle=handle;
    VkAccelerationStructureDeviceAddressInfoKHR query{};
    query.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    query.accelerationStructure=handle;
    index.address=ray.GetAccelerationStructureDeviceAddressKHR(dev_.handle,&query);
    return index.address?nullptr:"Missing static index device address";
}

template<class D> const char* GpuStaticWorldScene<D>::storeModel(Model& model,const static_world::PackedModel& packed){
    using namespace static_world;
    if(packed.triangles.size()>dev_.rayQuery.maxPrimitives)return "Static primitive count exceeds device limit";
    model.key=packed.key;
    model.vertices=uint32_t(packed.vertices.size());
    model.triangles=uint32_t(packed.triangles.size());
    model.solid=packed.solidCount;
    // packModel bounds all three counts to uint32. Align bases to whole
    // records including the separate, tightly packed uint32 index triples.
    model.materialOffset=(Bytes(model.vertices)+1)/2*32;
    if(!alignSize(model.materialOffset+packed.materials.size()*sizeof(Material),12,model.indexOffset))
        return "Static model offset overflow";
    const Bytes size=model.indexOffset+Bytes(model.triangles)*16;
    if(auto reason=reserve(model.data,Kind::Geometry,size,96))return reason;
    uint8_t* ptr=nullptr;
    if(auto reason=upload(model.data,ptr))return reason;
    std::memset(ptr,0,size);
    std::memcpy(ptr,packed.vertices.data(),packed.vertices.size()*sizeof(Vertex));
    std::memcpy(ptr+model.materialOffset,packed.materials.data(),packed.materials.size()*sizeof(Material));
    auto indices=ptr+model.indexOffset;
    auto ids=indices+Bytes(model.triangles)*12;
    for(const auto& triangle:packed.triangles){
        std::memcpy(indices,&triangle,12);
        std::memcpy(ids,&triangle.material,4);
        indices+=12;ids+=4;
    }
    auto& bottom=model.bottom;
    for(unsigned part=0;part<2;++part){
        const auto count=part?model.triangles-model.solid:model.solid;
        if(!count)continue;
        const unsigned i=bottom.build.geometryCount++;
        bottom.counts[i]=count;
        auto& g=bottom.geometry[i];
        g.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        g.geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        g.flags=part?0:VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto& t=g.geometry.triangles;
        t.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        t.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;
        t.vertexStride=sizeof(Vertex);
        t.maxVertex=model.vertices-1;
        t.vertexData.deviceAddress=model.data.address();
        t.indexType=VK_INDEX_TYPE_UINT32;
        t.indexData.deviceAddress=model.data.address()+model.indexOffset+(part?Bytes(model.solid)*12:0);
    }
    return reserveIndex(bottom,false);
}

template<class D> template<class Selection>
std::string GpuStaticWorldScene<D>::populate(Generation& gen,const static_world::Request<Selection>& r){
    using namespace static_world;
    auto& ray=dev_.rayQuery;
    const auto& limits=ray.limits;
    if(!ray.ready)return "Static ray queries unavailable";
    if(!limits.maxBoundDescriptorSets||limits.maxPerStageDescriptorStorageBuffers<GeometryPages+1||
       limits.maxDescriptorSetStorageBuffers<GeometryPages+1||limits.maxPerStageResources<GeometryPages+2)
        return "Insufficient static scene descriptors";
    if(limits.maxComputeWorkGroupSize[0]<64||limits.maxComputeWorkGroupInvocations<64||
       !limits.maxComputeWorkGroupCount[0])return "Insufficient static compute limits";
    if(r.map.empty()||!r.bounds.covers(r.bounds)||r.selection.models.empty())return "Invalid static scene selection";
    auto& view=*gen.view;
    view.map=r.map;view.bounds=r.bounds;view.revision=r.revision;
    view.complete=r.complete;view.generation=serial_;
    // Pin every cache hit before allocating for any miss. An early miss
    // must never evict a later hit from the same selection.
    uint32_t count=0;
    for(const auto& input:r.selection.models){
        if(input.placements.empty()||input.placements.size()>(1u<<24)-count)return "Invalid static placement count";
        count+=uint32_t(input.placements.size());
        if(count>ray.maxInstance)return "Static instance count exceeds device limit";
        ModelKey key{};
        if(!resolveKey(input,r.sources,key))return "Invalid static source revision";
        auto& slot=gen.models.emplace_back();
        for(auto& m:cache_)if(m->key==key){slot=m;break;}
    }
    for(size_t i=0;i<gen.models.size();++i){
        auto& slot=gen.models[i];
        if(slot)continue;
        PackedModel packed{};
        std::string error;
        if(!packModel(r.selection.models[i],r.sources,packed,error))
            return error.empty()?"Static model packing failed":error;
        for(auto& m:cache_)if(m->key==packed.key){slot=m;break;}
        if(slot)continue;
        slot=std::make_shared<Model>();
        if(auto reason=storeModel(*slot,packed))return reason;
        cache_.push_back(slot);
    }

    unsigned pages=0;
    for(auto& m:gen.models){
        auto& p=*m->data.page;
        unsigned i=0;
        while(i<pages&&view.geometry[i].buffer!=p.buffer)++i;
        if(i==pages)view.geometry[pages++]={p.buffer,0,p.size};
    }
    const Bytes placementBytes=Bytes(count)*sizeof(Placement);
    const Bytes bytes=placementBytes+Bytes(count)*sizeof(Instance);
    if(auto reason=reserve(gen.instances,Kind::Instances,bytes,16))return reason;
    if(gen.instances.address()%16)return "Misaligned static instance address";
    view.placements={gen.instances.page->buffer,gen.instances.offset,placementBytes};
    uint8_t* ptr=nullptr;
    if(auto reason=upload(gen.instances,ptr))return reason;
    std::memset(ptr,0,bytes);
    auto& top=gen.top;
    top.build.geometryCount=1;
    top.counts[0]=count;
    auto& g=top.geometry[0];
    g.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    g.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    g.geometry.instances.data.deviceAddress=gen.instances.address()+placementBytes;
    if(auto reason=reserveIndex(top,true))return reason;
    view.top=top.handle;
    if(auto reason=reserveScratch(gen.scratch))return reason;
    return {};
}

template<class D> template<class Selection>
static_world::Ticket GpuStaticWorldScene<D>::prepare(const static_world::Request<Selection>& request){
    if(pending_)return {0,nullptr,"Static build already pending"};
    if(serial_==UINT64_MAX)return {0,nullptr,"Static generation exhausted"};
    collect();
    ++serial_;
    std::string reason;
    try{
        pending_=&generations_.emplace_back();
        reason=populate(*pending_,request);
        if(reason.empty())return {serial_,pending_->view.get(),{}};
    }catch(const std::bad_alloc&){
        pending_=nullptr;
        collect();
        return {0,nullptr,"Out of memory"};
    }
    pending_=nullptr;
    collect();
    return {0,nullptr,std::move(reason)};
}

// Command emission belongs to the incremental builder. Reservations alone
// are never usable as a built acceleration structure.
template<class D> const char* GpuStaticWorldScene<D>::record(VkCommandBuffer){
    return "Static build recording unavailable";
}

template<class D> bool GpuStaticWorldScene<D>::complete(const Ticket& ticket,VkResult result){
    if(!pending_||ticket.generation!=serial_||ticket.pending!=pending_->view.get()||
       result==VK_TIMEOUT||result==VK_NOT_READY)return false;
    auto& gen=*pending_;
    pending_=nullptr;
    gen.uploads.clear();
    const bool publish=result==VK_SUCCESS&&gen.recorded;
    if(publish){
        for(auto& m:gen.models){m->ready=true;m->lastUse=serial_;}
        std::lock_guard lock(mutex_);
        published_=gen.view;
    }
    collect();
    return publish;
}

template<class D> bool GpuStaticWorldScene<D>::drain(){
    if(pending_)return false;
    {
        std::lock_guard lock(mutex_);
        published_.reset();
    }
    collect();
    while(evict()){}
    scratch_.reset();
    return generations_.empty();
}
}
