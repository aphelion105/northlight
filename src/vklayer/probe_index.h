#pragma once
// The GPU's searchable copy of the static GI triangles (an acceleration structure), one per geometry revision.
// `Dev` is the layer's Device, or anything with the same Vulkan members.
#include "probe_batch.h"
#include "ray_query_device.h"
#include <new>

namespace nlvk {
inline constexpr VkDeviceSize ProbeIndexBudget=VkDeviceSize(256)<<20;

struct ProbeIndexMemory {
    VkDeviceSize input=0,index=0,scratch=0,rays=0,readback=0;
    VkDeviceSize total()const{return input+index+scratch+rays+readback;}
};

// Small video memory heaps (integrated GPUs) get less than the full budget.
inline VkDeviceSize probeIndexBudget(const VkPhysicalDeviceMemoryProperties& memory){
    VkDeviceSize heap=0;
    for(uint32_t i=0;i<memory.memoryHeapCount;++i)
        if(memory.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)heap=std::max(heap,memory.memoryHeaps[i].size);
    return std::min(ProbeIndexBudget,heap/8);
}

// Memory, uploaded triangles and build commands. Freed with the object, so keep it alive until the GPU is done with it.
template<class Dev> class ProbeIndex {
public:
    struct Buffer {VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;};

    explicit ProbeIndex(Dev* dev):dev_(dev){}
    ProbeIndex(const ProbeIndex&)=delete;
    ProbeIndex& operator=(const ProbeIndex&)=delete;
    ~ProbeIndex(){
        for(auto level:{top,bottom})if(level)dev_->rayQuery.DestroyAccelerationStructureKHR(dev_->handle,level,nullptr);
        for(Buffer* b:{&input_,&storage_,&scratch_}){
            if(b->buffer)dev_->DestroyBuffer(dev_->handle,b->buffer,nullptr);
            if(b->memory)dev_->FreeMemory(dev_->handle,b->memory,nullptr);
        }
    }

    // Null when the builds are ready to record, otherwise why this geometry stays on the CPU.
    const char* prepare(const NorthlightGI::BVH& bvh,VkDeviceSize budget){
        const VkDeviceSize count=bvh.scene().triangles.size();
        // Checked before anything is copied: a big scene can't afford the CPU copy either.
        if(count>dev_->rayQuery.maxPrimitives)return "too many triangles for this device";
        if(count*TriangleBytes>budget)return "over the memory budget";
        if(!prepareProbeHitScene(bvh,scene))return "scene can't be searched on the GPU";
        const VkDeviceSize ordinary=scene.positions.size()*sizeof(float),needles=scene.needles.size()*sizeof(float);
        counts_[0]=scene.triangles();counts_[1]=uint32_t(needles/TriangleBytes);
        if(VkDeviceSize(counts_[0])+counts_[1]>dev_->rayQuery.maxPrimitives)return "too many triangles for this device";

        describe();
        const uint32_t one=1;
        const auto bottomSize=sizes(bottomBuild,counts_),topSize=sizes(topBuild,&one);
        const VkDeviceSize topOffset=align(bottomSize.accelerationStructureSize,StorageAlignment);
        const VkDeviceSize scratchAlignment=dev_->rayQuery.scratchAlignment;
        memory.input=InstanceBytes+ordinary+needles;
        memory.index=topOffset+topSize.accelerationStructureSize;
        memory.scratch=std::max(bottomSize.buildScratchSize,topSize.buildScratchSize)+scratchAlignment;
        memory.rays=VkDeviceSize(ProbeBatchRays)*sizeof(ProbeHitRay);
        memory.readback=VkDeviceSize(ProbeBatchRays)*sizeof(ProbeHitResult);
        if(memory.total()>budget)return "over the memory budget";

        constexpr VkMemoryPropertyFlags host=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if(!allocate(input_,memory.input,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,host)||
           !allocate(storage_,memory.index,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)||
           !allocate(scratch_,memory.scratch,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)||
           !create(bottom,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,0,bottomSize.accelerationStructureSize)||
           !create(top,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,topOffset,topSize.accelerationStructureSize))
            return "allocation failed";

        const VkDeviceAddress input=address(input_),scratch=align(address(scratch_),scratchAlignment);
        geometry_[0].geometry.triangles.vertexData.deviceAddress=input+InstanceBytes;
        geometry_[1].geometry.triangles.vertexData.deviceAddress=input+InstanceBytes+ordinary;
        instances_.geometry.instances.data.deviceAddress=input;
        bottomBuild.dstAccelerationStructure=bottom;topBuild.dstAccelerationStructure=top;
        bottomBuild.scratchData.deviceAddress=topBuild.scratchData.deviceAddress=scratch;

        VkAccelerationStructureInstanceKHR instance{};
        instance.transform.matrix[0][0]=instance.transform.matrix[1][1]=instance.transform.matrix[2][2]=1;
        instance.mask=0xff;
        VkAccelerationStructureDeviceAddressInfoKHR where{};
        where.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        where.accelerationStructure=bottom;
        instance.accelerationStructureReference=dev_->rayQuery.GetAccelerationStructureDeviceAddressKHR(dev_->handle,&where);
        void* mapped=nullptr;
        if(dev_->MapMemory(dev_->handle,input_.memory,0,VK_WHOLE_SIZE,0,&mapped)!=VK_SUCCESS)return "allocation failed";
        auto* write=static_cast<uint8_t*>(mapped);
        std::memcpy(write,&instance,sizeof instance);
        std::memcpy(write+InstanceBytes,scene.positions.data(),size_t(ordinary));
        if(needles)std::memcpy(write+InstanceBytes+ordinary,scene.needles.data(),size_t(needles));
        dev_->UnmapMemory(dev_->handle,input_.memory);
        // Reading the results back only needs the centre, the needle error and the materials.
        scene.positions=std::vector<float>();
        scene.needles=std::vector<float>();
        return nullptr;
    }

    ProbeHitScene scene;   // without its triangles once prepared
    ProbeIndexMemory memory;
    VkAccelerationStructureKHR bottom=VK_NULL_HANDLE,top=VK_NULL_HANDLE;
    // Both use the same scratch memory, and the top one reads the bottom one: record a barrier between them.
    VkAccelerationStructureBuildGeometryInfoKHR bottomBuild{},topBuild{};
    VkAccelerationStructureBuildRangeInfoKHR bottomRanges[2]{},topRange{};
    bool built=false;   // queue owner only: the builds were submitted

private:
    static constexpr VkDeviceSize TriangleBytes=9*sizeof(float),InstanceBytes=sizeof(VkAccelerationStructureInstanceKHR);
    static constexpr VkDeviceSize StorageAlignment=256;   // required of an acceleration structure's offset in its buffer
    static VkDeviceSize align(VkDeviceSize value,VkDeviceSize to){return (value+to-1)/to*to;}

    void describe(){
        for(uint32_t i=0;i<2;++i){
            geometry_[i]={};
            geometry_[i].sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geometry_[i].geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            geometry_[i].flags=i?0:VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& t=geometry_[i].geometry.triangles;
            t.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            t.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;t.vertexStride=3*sizeof(float);
            t.maxVertex=counts_[i]?counts_[i]*3-1:0;t.indexType=VK_INDEX_TYPE_NONE_KHR;
            bottomRanges[i].primitiveCount=counts_[i];
        }
        instances_={};
        instances_.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        instances_.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
        instances_.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        topRange.primitiveCount=1;
        const auto fill=[](VkAccelerationStructureBuildGeometryInfoKHR& build,VkAccelerationStructureTypeKHR type,
                           const VkAccelerationStructureGeometryKHR* geometry,uint32_t count){
            build={};
            build.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
            build.type=type;build.flags=VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
            build.mode=VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
            build.geometryCount=count;build.pGeometries=geometry;
        };
        fill(bottomBuild,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,geometry_,counts_[1]?2:1);
        fill(topBuild,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,&instances_,1);
    }
    VkAccelerationStructureBuildSizesInfoKHR sizes(const VkAccelerationStructureBuildGeometryInfoKHR& build,const uint32_t* counts){
        VkAccelerationStructureBuildSizesInfoKHR out{};
        out.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        dev_->rayQuery.GetAccelerationStructureBuildSizesKHR(dev_->handle,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&build,counts,&out);
        return out;
    }
    bool allocate(Buffer& out,VkDeviceSize bytes,VkBufferUsageFlags usage,VkMemoryPropertyFlags wanted){
        VkBufferCreateInfo info{};
        info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size=bytes;info.usage=usage|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        if(dev_->CreateBuffer(dev_->handle,&info,nullptr,&out.buffer)!=VK_SUCCESS)return false;
        VkMemoryRequirements need{};
        dev_->GetBufferMemoryRequirements(dev_->handle,out.buffer,&need);
        uint32_t type=0;
        const auto& types=dev_->memory;
        while(type<types.memoryTypeCount&&(!(need.memoryTypeBits>>type&1)||(types.memoryTypes[type].propertyFlags&wanted)!=wanted))++type;
        if(type==types.memoryTypeCount)return false;
        VkMemoryAllocateFlagsInfo flags{};
        flags.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
        flags.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo request{};
        request.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;request.pNext=&flags;
        request.allocationSize=need.size;request.memoryTypeIndex=type;
        return dev_->AllocateMemory(dev_->handle,&request,nullptr,&out.memory)==VK_SUCCESS&&
            dev_->BindBufferMemory(dev_->handle,out.buffer,out.memory,0)==VK_SUCCESS;
    }
    bool create(VkAccelerationStructureKHR& out,VkAccelerationStructureTypeKHR type,VkDeviceSize offset,VkDeviceSize bytes){
        VkAccelerationStructureCreateInfoKHR info{};
        info.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        info.buffer=storage_.buffer;info.offset=offset;info.size=bytes;info.type=type;
        return dev_->rayQuery.CreateAccelerationStructureKHR(dev_->handle,&info,nullptr,&out)==VK_SUCCESS;
    }
    VkDeviceAddress address(const Buffer& b){
        VkBufferDeviceAddressInfo info{};
        info.sType=VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        info.buffer=b.buffer;
        return dev_->rayQuery.GetBufferDeviceAddress(dev_->handle,&info);
    }

    Dev* dev_;
    Buffer input_,storage_,scratch_;
    uint32_t counts_[2]{};
    VkAccelerationStructureGeometryKHR geometry_[2]{},instances_{};
};

// The index for the solver's current geometry. A refused revision is not tried again, the CPU traces it.
template<class Dev> struct ProbeIndexSlot {
    std::shared_ptr<ProbeIndex<Dev>> index;   // null: trace on the CPU
    uint64_t revision=0;                      // the geometry `index` or `refusal` belongs to
    const char* refusal=nullptr;

    // Null while `geometry` has no index of its own.
    std::shared_ptr<ProbeIndex<Dev>> find(uint64_t geometry)const{return geometry==revision?index:nullptr;}

    // Whether an index could still be prepared for `geometry`.
    bool stale(const Dev* dev,uint64_t geometry)const{return dev->rayQuery.ready&&geometry!=revision;}

    // True when this geometry was new and the slot changed. An index the GPU still has isn't replaced yet: two would not fit
    // the budget, and its last owner would then free it on the frame path.
    bool update(Dev* dev,const NorthlightGI::BVH& bvh,uint64_t geometry,VkDeviceSize budget){
        if(!stale(dev,geometry)||(index&&index.use_count()>1))return false;
        revision=geometry;
        index.reset();   // before the new one is allocated, so only one counts against the budget
        try{
            auto next=std::make_shared<ProbeIndex<Dev>>(dev);
            refusal=next->prepare(bvh,budget);
            if(!refusal)index=std::move(next);
        }catch(const std::bad_alloc&){refusal="out of memory";}
        return true;
    }
};
}
