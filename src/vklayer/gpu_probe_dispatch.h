#pragma once
#if defined(_M_X64)||defined(__x86_64__)
#include "gpu_probe_layout.h"
#include "gpu_static_world_scene.h"
#include <cstdlib>
#include <cstring>

namespace nlvk {
// GPU tests pick a failure by name. It replaces the Vulkan call, so validation stays clean.
inline bool probeFault([[maybe_unused]]const char* name){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    const char* fixture=std::getenv("NORTHLIGHT_TEST_RAY_QUERY");
    return fixture&&!std::strcmp(fixture,name);
#else
    return false;
#endif
}

// One worker, one outstanding command buffer. The queue owner supplies its fence
// after successful submit and keeps the fence and any pending scene ticket alive.
template<class Device> class GpuProbeDispatch {
    using Scene=GpuStaticWorldScene<Device>;
    using Lease=typename Scene::Lease;
    using Bytes=VkDeviceSize;
    Device& dev;
    static_world::Budget& budget;
    struct Buffer {
        Device& dev;
        static_world::Budget& budget;
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        void* mapped{};
        Bytes size{},capacity{},charge{};
        bool coherent{};
        ~Buffer(){clear();}
        void clear(){
            if(mapped)dev.UnmapMemory(dev.handle,memory);
            if(buffer)dev.DestroyBuffer(dev.handle,buffer,nullptr);
            if(memory)dev.FreeMemory(dev.handle,memory,nullptr);
            if(charge)budget.release(charge);
            mapped=nullptr;buffer={};memory={};charge=capacity=size=0;coherent=false;
        }
        bool ensure(Bytes bytes,VkBufferUsageFlags usage,bool host,bool cached=false){
            if(probeFault("allocation"))return false;
            if(buffer&&capacity>=bytes){
                size=bytes;
                return true;
            }
            clear();
            return allocate(bytes,usage,host,cached);
        }
        bool allocate(Bytes bytes,VkBufferUsageFlags usage,bool host,bool cached=false){
            if(probeFault("allocation"))return false;
            VkBufferCreateInfo info{};
            info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;info.size=bytes;info.usage=usage;
            if(dev.CreateBuffer(dev.handle,&info,nullptr,&buffer)!=VK_SUCCESS)return false;
            VkMemoryRequirements req{};
            dev.GetBufferMemoryRequirements(dev.handle,buffer,&req);
            if(req.size<bytes||!budget.charge(req.size))return false;
            charge=req.size;capacity=bytes;size=bytes;
            VkMemoryAllocateInfo alloc{};
            alloc.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;alloc.allocationSize=req.size;
            const VkMemoryPropertyFlags required=host?VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT:VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            const VkMemoryPropertyFlags preferred=host&&cached?(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT):required;
            for(uint32_t pass=0;pass<(preferred!=required?2u:1u);++pass){
                const VkMemoryPropertyFlags need=pass==0?preferred:required;
                for(uint32_t i=0;i<dev.memory.memoryTypeCount;++i){
                    const auto flags=dev.memory.memoryTypes[i].propertyFlags;
                    if(!(req.memoryTypeBits&(1u<<i))||(flags&need)!=need)continue;
                    coherent=(flags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)!=0;
                    alloc.memoryTypeIndex=i;
                    if(dev.AllocateMemory(dev.handle,&alloc,nullptr,&memory)!=VK_SUCCESS)return false;
                    if(dev.BindBufferMemory(dev.handle,buffer,memory,0)!=VK_SUCCESS)return false;
                    return !host||dev.MapMemory(dev.handle,memory,0,VK_WHOLE_SIZE,0,&mapped)==VK_SUCCESS;
                }
            }
            return false;
        }
        VkMappedMemoryRange range()const{
            VkMappedMemoryRange r{};
            r.sType=VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;r.memory=memory;r.size=VK_WHOLE_SIZE;
            return r;
        }
    };
    Buffer input{dev,budget},output{dev,budget},readback{dev,budget};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkFence fence{};
    Lease lease;
    gpu_probe::Header header{};
    std::vector<gpu_probe::Input> keys;
    uint32_t serial=0;
    bool recorded=false;

    bool create(const uint32_t* code,size_t bytes,VkPipelineCache cache){
        VkDescriptorSetLayoutBinding slots[8]{};
        for(unsigned i=0;i<8;++i)
            slots[i]={i,i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
                      1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo b{};
        b.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;b.bindingCount=8;b.pBindings=slots;
        if(dev.CreateDescriptorSetLayout(dev.handle,&b,nullptr,&bindings)!=VK_SUCCESS)return false;
        VkDescriptorPoolSize sizes[]={{slots[0].descriptorType,1},{slots[1].descriptorType,7}};
        VkDescriptorPoolCreateInfo p{};
        p.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;p.maxSets=1;p.poolSizeCount=2;p.pPoolSizes=sizes;
        if(dev.CreateDescriptorPool(dev.handle,&p,nullptr,&pool)!=VK_SUCCESS)return false;
        VkDescriptorSetAllocateInfo a{};
        a.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;a.descriptorPool=pool;
        a.descriptorSetCount=1;a.pSetLayouts=&bindings;
        if(dev.AllocateDescriptorSets(dev.handle,&a,&set)!=VK_SUCCESS)return false;
        VkPipelineLayoutCreateInfo l{};
        l.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;l.setLayoutCount=1;l.pSetLayouts=&bindings;
        if(dev.CreatePipelineLayout(dev.handle,&l,nullptr,&layout)!=VK_SUCCESS)return false;
        VkShaderModuleCreateInfo s{};
        s.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;s.codeSize=bytes;s.pCode=code;
        VkShaderModule module{};
        if(dev.CreateShaderModule(dev.handle,&s,nullptr,&module)!=VK_SUCCESS)return false;
        VkComputePipelineCreateInfo c{};
        c.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;c.layout=layout;
        c.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        c.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;c.stage.module=module;c.stage.pName="main";
        const auto status=dev.CreateComputePipelines(dev.handle,cache,1,&c,nullptr,&pipeline);
        dev.DestroyShaderModule(dev.handle,module,nullptr);
        return status==VK_SUCCESS;
    }
    void resetBatch(){
        keys.clear();lease.reset();recorded=false;
    }
    void releaseBuffers(){
        input.clear();output.clear();readback.clear();
        resetBatch();
    }
public:
    GpuProbeDispatch(Device& d,Scene& scene):dev(d),budget(scene.budget()){}
    GpuProbeDispatch(const GpuProbeDispatch&)=delete;
    ~GpuProbeDispatch(){drain();}
    void drain(){
        if(fence&&dev.WaitForFences(dev.handle,1,&fence,VK_TRUE,UINT64_MAX)!=VK_SUCCESS)
            dev.DeviceWaitIdle(dev.handle);
        fence={};
        releaseBuffers();
        if(pipeline)dev.DestroyPipeline(dev.handle,pipeline,nullptr);
        if(layout)dev.DestroyPipelineLayout(dev.handle,layout,nullptr);
        if(pool)dev.DestroyDescriptorPool(dev.handle,pool,nullptr);
        if(bindings)dev.DestroyDescriptorSetLayout(dev.handle,bindings,nullptr);
        pipeline={};layout={};pool={};bindings={};set={};
    }
    // Return the prefix that fits. A zero count leaves no partially prepared batch.
    uint32_t prepare(const uint32_t* code,size_t bytes,const NorthlightGI::PreparedLighting& lighting,
                     std::span<const gpu_probe::Input> probes,uint32_t rays,bool angular,VkPipelineCache cache={}){
        using namespace gpu_probe;
        const auto& l=lighting.values();
        if(fence||recorded||!keys.empty()||!dev.rayQuery.supportsProbeSolve()||!lighting.valid()||
           l.additionalDirections.size()>1||l.points.size()>UINT32_MAX||probes.empty()||
           rays<6||rays>32768||(!angular&&l.aurora)||!code||!bytes||bytes%4)return 0;
        const auto& limits=dev.rayQuery.limits;
        const Bytes fixed=sizeof(Header)+l.points.size()*sizeof(Point);
        const Bytes range=limits.maxStorageBufferRange;
        if(fixed>=range)return 0;
        const Bytes step=stride(angular);
        // Account for both the device output and the mapped copy. Allocation alignment
        // can still reduce this upper bound when the scene is close to the cap.
        const Bytes held=input.charge+output.charge+readback.charge;
        const Bytes otherUsed=budget.used>=held?budget.used-held:0;
        if(budget.cap<=otherUsed){releaseBuffers();return 0;}
        const Bytes free=budget.cap-otherUsed;
        if(free<=fixed){releaseBuffers();return 0;}
        const Bytes capacity=(free-fixed)/(sizeof(Request)+2*step);
        uint32_t count=uint32_t(std::min<Bytes>({batchLimit(rays,true),probes.size(),limits.maxComputeWorkGroupCount[0],
                                                capacity,(range-fixed)/sizeof(Request),range/step}));
        if(!count)return 0;
        for(auto& p:probes.first(count))if(!pack(p.position).finite())return 0;
        if(!pipeline&&!create(code,bytes,cache)){drain();return 0;}
        if(budget.used>budget.cap)releaseBuffers();
        while(count){
            if(input.ensure(fixed+count*sizeof(Request),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true,false)&&
               output.ensure(count*step,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT,false,false)&&
               readback.ensure(count*step,VK_BUFFER_USAGE_TRANSFER_DST_BIT,true,true))break;
            releaseBuffers();count/=2;
        }
        if(!count)return 0;
        try{keys.assign(probes.begin(),probes.begin()+count);}
        catch(const std::bad_alloc&){releaseBuffers();return 0;}
        header={rays,l.maxBounces,uint32_t(l.points.size()),angular?Sectors:0,
                pack(l.worldUp,l.maxDistance),pack(l.sunDirection,l.rayBias),pack(l.sunIrradiance),{},{}};
        if(!l.additionalDirections.empty()){
            header.moon=pack(l.additionalDirections.front().direction);
            header.moonPower=pack(l.additionalDirections.front().irradiance);
        }
        auto dst=static_cast<std::byte*>(input.mapped);
        auto append=[&](const auto& value){std::memcpy(dst,&value,sizeof value);dst+=sizeof value;};
        append(header);
        for(auto& light:l.points)append(Point{pack(light.position,light.attenuationStart),
                                             pack(light.irradiance,light.attenuationEnd)});
        ++serial;
        for(uint32_t i=0;i<count;++i){
            const auto& k=keys[i];
            append(Request{k.position.x,k.position.y,k.position.z,k.seed,{uint32_t(i*step/16),i,k.seed,serial}});
        }
        auto rangeInfo=input.range();
        if(!input.coherent&&dev.rayQuery.FlushMappedMemoryRanges(dev.handle,1,&rangeInfo)!=VK_SUCCESS){
            releaseBuffers();return 0;
        }
        return count;
    }

    bool record(VkCommandBuffer cmd,Lease scene){
        if(!scene||!recordView(cmd,*scene))return false;
        lease=std::move(scene);return true;
    }
    bool record(VkCommandBuffer cmd,const static_world::Ticket& ticket){
        return ticket.pending&&recordView(cmd,*ticket.pending);
    }
    void submitted(VkFence completion){fence=completion;}
    void discard(bool releaseMemory=true){
        if(fence)return;
        if(releaseMemory)releaseBuffers();
        else resetBatch();
    }
    bool decode(std::vector<gpu_probe::Answer>& answers){
        if(!recorded||!fence||dev.WaitForFences(dev.handle,1,&fence,VK_TRUE,0)!=VK_SUCCESS)return false;
        fence={};
        return decodeCompleted(answers);
    }
    // The queue already checked its own fence and retains ownership until reset.
    bool decodeCompleted(std::vector<gpu_probe::Answer>& answers){
        if(!recorded||fence)return false;
        auto range=readback.range();
        bool ok=false;
        if(!probeFault("invalidate")&&(readback.coherent||dev.InvalidateMappedMemoryRanges(dev.handle,1,&range)==VK_SUCCESS)){
            if(probeFault("corrupt"))std::memset(readback.mapped,0xff,size_t(readback.size));
            try{
                ok=gpu_probe::decode({static_cast<const std::byte*>(readback.mapped),size_t(readback.size)},
                                     keys,header,serial,answers);
            }catch(const std::bad_alloc&){}
        }
        if(ok)resetBatch();
        else releaseBuffers();
        return ok;
    }
private:
    bool recordView(VkCommandBuffer cmd,const static_world::View& view){
        if(!cmd||recorded||keys.empty()||!view.top||!view.complete||
           !dev.rayQuery.limits.minStorageBufferOffsetAlignment)return false;
        VkDescriptorBufferInfo buffers[7]{};
        buffers[0]=view.placements;
        for(unsigned i=0;i<4;++i)buffers[1+i]=view.geometry[i].buffer?view.geometry[i]:view.geometry[0];
        buffers[5]={input.buffer,0,input.size};buffers[6]={output.buffer,0,output.size};
        const auto& limits=dev.rayQuery.limits;
        for(auto& b:buffers)if(!b.buffer||!b.range||b.range>limits.maxStorageBufferRange||
                                b.offset%limits.minStorageBufferOffsetAlignment)return false;
        VkWriteDescriptorSetAccelerationStructureKHR top{};
        top.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        top.accelerationStructureCount=1;top.pAccelerationStructures=&view.top;
        VkWriteDescriptorSet writes[8]{};
        for(unsigned i=0;i<8;++i){
            auto& w=writes[i];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet=set;w.dstBinding=i;w.descriptorCount=1;
            w.descriptorType=i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            if(i)w.pBufferInfo=&buffers[i-1];else w.pNext=&top;
        }
        dev.UpdateDescriptorSets(dev.handle,8,writes,0,nullptr);
        dev.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        dev.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        dev.CmdDispatch(cmd,uint32_t(keys.size()),1,1);
        auto barrier=[&](VkPipelineStageFlags from,VkAccessFlags src,VkPipelineStageFlags to,VkAccessFlags dst){
            VkMemoryBarrier m{};m.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;m.srcAccessMask=src;m.dstAccessMask=dst;
            dev.CmdPipelineBarrier(cmd,from,to,0,1,&m,0,nullptr,0,nullptr);
        };
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        VkBufferCopy copy{0,0,output.size};
        dev.rayQuery.CmdCopyBuffer(cmd,output.buffer,readback.buffer,1,&copy);
        barrier(VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        recorded=true;return true;
    }
};
}
#endif
