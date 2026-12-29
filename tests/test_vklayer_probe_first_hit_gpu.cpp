// One hardware ray query per static GI probe ray, checked against the CPU solver's own first hits.
#define VK_NO_PROTOTYPES
#include "windows_worker_policy.h"
#include <windows.h>
#include <vulkan/vulkan.h>
#include "catalogue_bounce.h"
#include "gi_solve_pool.h"
#include "probe_first_hit.h"
#include "scene_source_cache.h"
#include "utf8_path.h"
#include "probe_first_hit_comp.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace NorthlightGI;
using namespace nlvk;

#define REQUIRE(ok,...) do{if(!(ok)){std::fprintf(stderr,"FAIL %d: ",__LINE__);std::fprintf(stderr,__VA_ARGS__);std::fputc('\n',stderr);std::exit(1);}}while(0)
#define VKCHECK(call) do{const VkResult r_=(call);REQUIRE(r_==VK_SUCCESS,"%s: %d",#call,int(r_));}while(0)

namespace {
double nowMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}

#define INSTANCE_FUNCS(X) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceProperties2) \
    X(GetPhysicalDeviceFeatures2) X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceFormatProperties) \
    X(EnumerateDeviceExtensionProperties) X(CreateDevice) X(GetDeviceProcAddr) X(DestroyInstance)
#define DEVICE_FUNCS(X) X(GetDeviceQueue) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) \
    X(BindBufferMemory) X(MapMemory) X(GetBufferDeviceAddress) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) \
    X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetCommandBuffer) X(CmdPipelineBarrier) X(CmdBindPipeline) X(CmdBindDescriptorSets) \
    X(CmdPushConstants) X(CmdDispatch) X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) X(QueueSubmit) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) \
    X(DestroyPipelineLayout) X(CreateComputePipelines) X(DestroyPipeline) X(CreateDescriptorPool) X(DestroyDescriptorPool) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(DestroyDevice) X(CreateAccelerationStructureKHR) \
    X(DestroyAccelerationStructureKHR) X(GetAccelerationStructureBuildSizesKHR) X(CmdBuildAccelerationStructuresKHR) \
    X(GetAccelerationStructureDeviceAddressKHR)
#define DECLARE(fn) PFN_vk##fn vk##fn;
INSTANCE_FUNCS(DECLARE)
DEVICE_FUNCS(DECLARE)

struct Buffer {VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;void* map=nullptr;VkDeviceSize bytes=0;};

class Gpu {
public:
    static constexpr uint32_t MaxRays=512*64;
    Gpu(){
        const HMODULE loader=LoadLibraryW(L"vulkan-1.dll");
        if(!loader)unsupported("no Vulkan loader");
        const auto gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(loader,"vkGetInstanceProcAddr")));
        const auto create=reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr,"vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="northlight-vklayer-test";app.apiVersion=VK_API_VERSION_1_2;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo=&app;
        VKCHECK(create(&ici,nullptr,&instance_));
#define LOAD_INSTANCE(fn) vk##fn=reinterpret_cast<PFN_vk##fn>(gipa(instance_,"vk" #fn));REQUIRE(vk##fn,"missing vk" #fn);
        INSTANCE_FUNCS(LOAD_INSTANCE)
        selectDevice();
        createDevice();
        createPipeline();
    }
    ~Gpu(){
        dropScene();
        for(Buffer* b:{&rays_,&hits_})destroy(*b);
        vkDestroyFence(device_,fence_,nullptr);vkDestroyCommandPool(device_,pool_,nullptr);
        vkDestroyDescriptorPool(device_,descriptors_,nullptr);vkDestroyPipeline(device_,pipeline_,nullptr);
        vkDestroyPipelineLayout(device_,layout_,nullptr);vkDestroyDescriptorSetLayout(device_,setLayout_,nullptr);
        vkDestroyDevice(device_,nullptr);vkDestroyInstance(instance_,nullptr);
    }
    Gpu(const Gpu&)=delete;Gpu& operator=(const Gpu&)=delete;

    // Replaces the index. Returns its size in bytes.
    VkDeviceSize load(const ProbeHitScene& scene){
        dropScene();
        const VkBufferUsageFlags input=VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        REQUIRE(scene.triangles()<=limits_.maxPrimitiveCount,"scene has too many triangles for this device");
        needleError_=scene.needleError;
        const uint32_t counts[]={scene.triangles(),uint32_t(scene.needles.size()/9)},geometries=counts[1]?2:1;
        const size_t split=scene.positions.size()*sizeof(float),tail=scene.needles.size()*sizeof(float);
        Buffer vertices=make(split+tail,input,HostWrite);
        std::memcpy(vertices.map,scene.positions.data(),split);
        if(tail)std::memcpy(static_cast<char*>(vertices.map)+split,scene.needles.data(),tail);
        VkAccelerationStructureGeometryKHR triangles[2]{};
        for(uint32_t i=0;i<geometries;++i){
            triangles[i].sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            triangles[i].geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            triangles[i].flags=i?0:VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& t=triangles[i].geometry.triangles;
            t.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            t.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;t.vertexData.deviceAddress=address(vertices)+(i?split:0);t.vertexStride=12;
            t.maxVertex=counts[i]*3-1;t.indexType=VK_INDEX_TYPE_NONE_KHR;
        }
        Buffer instances=make(sizeof(VkAccelerationStructureInstanceKHR),input,HostWrite);
        VkAccelerationStructureGeometryKHR top{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        top.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
        top.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        top.geometry.instances.data.deviceAddress=address(instances);

        auto bottomBuild=describe(triangles,geometries,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
        auto topBuild=describe(&top,1,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
        Buffer scratch[2];
        const uint32_t instanceCount=1;
        const VkDeviceSize bytes=allocate(bottomBuild,counts,bottom_,bottomStorage_,scratch[0])+
                                 allocate(topBuild,&instanceCount,top_,topStorage_,scratch[1]);
        VkAccelerationStructureInstanceKHR one{};
        one.transform.matrix[0][0]=one.transform.matrix[1][1]=one.transform.matrix[2][2]=1;
        one.mask=0xff;
        VkAccelerationStructureDeviceAddressInfoKHR where{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        where.accelerationStructure=bottom_;
        one.accelerationStructureReference=vkGetAccelerationStructureDeviceAddressKHR(device_,&where);
        std::memcpy(instances.map,&one,sizeof one);

        begin();
        const VkAccelerationStructureBuildRangeInfoKHR all[]={{counts[0],0,0,0},{counts[1],0,0,0}},single{1,0,0,0};
        const auto* range=all;
        vkCmdBuildAccelerationStructuresKHR(commands_,1,&bottomBuild,&range);
        barrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR);
        range=&single;
        vkCmdBuildAccelerationStructuresKHR(commands_,1,&topBuild,&range);
        barrier(VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR);
        submit();
        for(Buffer* b:{&vertices,&instances,&scratch[0],&scratch[1]})destroy(*b);

        VkWriteDescriptorSetAccelerationStructureKHR structure{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
        structure.accelerationStructureCount=1;structure.pAccelerationStructures=&top_;
        const VkDescriptorBufferInfo buffers[]={{rays_.buffer,0,VK_WHOLE_SIZE},{hits_.buffer,0,VK_WHOLE_SIZE}};
        VkWriteDescriptorSet writes[3]{};
        for(uint32_t i=0;i<3;++i){
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet=set_;writes[i].dstBinding=i;writes[i].descriptorCount=1;
            writes[i].descriptorType=i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            if(i)writes[i].pBufferInfo=&buffers[i-1];else writes[i].pNext=&structure;
        }
        vkUpdateDescriptorSets(device_,3,writes,0,nullptr);
        return bytes;
    }
    ProbeHitRay* rays(){return static_cast<ProbeHitRay*>(rays_.map);}
    const ProbeHitResult* hits()const{return static_cast<const ProbeHitResult*>(hits_.map);}
    void trace(uint32_t count){
        REQUIRE(count&&count<=MaxRays,"batch of %u rays",count);
        begin();
        vkCmdBindPipeline(commands_,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_);
        vkCmdBindDescriptorSets(commands_,VK_PIPELINE_BIND_POINT_COMPUTE,layout_,0,1,&set_,0,nullptr);
        const ProbeHitPush push{count,ProbeHitMargin,needleError_};
        vkCmdPushConstants(commands_,layout_,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof push,&push);
        vkCmdDispatch(commands_,(count+63)/64,1,1);
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_HOST_BIT,VK_ACCESS_HOST_READ_BIT);
        submit();
    }

private:
    static constexpr VkMemoryPropertyFlags HostWrite=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    static constexpr VkMemoryPropertyFlags HostRead=HostWrite|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VkInstance instance_=VK_NULL_HANDLE;VkPhysicalDevice physical_=VK_NULL_HANDLE;VkDevice device_=VK_NULL_HANDLE;
    VkQueue queue_=VK_NULL_HANDLE;uint32_t family_=0;
    VkPhysicalDeviceMemoryProperties memory_{};
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkCommandPool pool_=VK_NULL_HANDLE;VkCommandBuffer commands_=VK_NULL_HANDLE;VkFence fence_=VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_=VK_NULL_HANDLE;VkPipelineLayout layout_=VK_NULL_HANDLE;VkPipeline pipeline_=VK_NULL_HANDLE;
    VkDescriptorPool descriptors_=VK_NULL_HANDLE;VkDescriptorSet set_=VK_NULL_HANDLE;
    float needleError_=0;
    Buffer rays_,hits_,bottomStorage_,topStorage_;
    VkAccelerationStructureKHR bottom_=VK_NULL_HANDLE,top_=VK_NULL_HANDLE;

    [[noreturn]] static void unsupported(const char* why){REQUIRE(false,"%s",why);std::abort();}
    void selectDevice(){
        uint32_t count=0;
        VKCHECK(vkEnumeratePhysicalDevices(instance_,&count,nullptr));
        std::vector<VkPhysicalDevice> found(count);
        if(count)VKCHECK(vkEnumeratePhysicalDevices(instance_,&count,found.data()));
        for(const VkPhysicalDevice candidate:found){
            uint32_t n=0;
            vkEnumerateDeviceExtensionProperties(candidate,nullptr,&n,nullptr);
            std::vector<VkExtensionProperties> extensions(n);
            vkEnumerateDeviceExtensionProperties(candidate,nullptr,&n,extensions.data());
            const auto has=[&](const char* name){
                return std::any_of(extensions.begin(),extensions.end(),[&](const auto& e){return !std::strcmp(e.extensionName,name);});
            };
            VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
            vkGetPhysicalDeviceProperties2(candidate,&properties);
            if(properties.properties.apiVersion<VK_API_VERSION_1_2||!has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME)||
               !has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME)||!has(VK_KHR_RAY_QUERY_EXTENSION_NAME))continue;
            VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
            VkPhysicalDeviceAccelerationStructureFeaturesKHR index{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,&query};
            VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,&index};
            VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&v12};
            vkGetPhysicalDeviceFeatures2(candidate,&features);
            VkFormatProperties format{};
            vkGetPhysicalDeviceFormatProperties(candidate,VK_FORMAT_R32G32B32_SFLOAT,&format);
            if(!query.rayQuery||!index.accelerationStructure||!v12.bufferDeviceAddress||
               !(format.bufferFeatures&VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR))continue;
            const bool discrete=properties.properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
            if(physical_&&!discrete)continue;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate,&n,nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate,&n,families.data());
            for(uint32_t f=0;f<n;++f)if(families[f].queueFlags&VK_QUEUE_COMPUTE_BIT){physical_=candidate;family_=f;break;}
            if(physical_==candidate&&discrete)break;
        }
        if(!physical_)unsupported("no device with ray queries");
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&limits_};
        vkGetPhysicalDeviceProperties2(physical_,&properties);
        vkGetPhysicalDeviceMemoryProperties(physical_,&memory_);
        std::printf("DEVICE %s driver=%u\n",properties.properties.deviceName,properties.properties.driverVersion);
    }
    void createDevice(){
        const float priority=1;
        VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue.queueFamilyIndex=family_;queue.queueCount=1;queue.pQueuePriorities=&priority;
        VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        query.rayQuery=VK_TRUE;
        VkPhysicalDeviceAccelerationStructureFeaturesKHR index{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,&query};
        index.accelerationStructure=VK_TRUE;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,&index};
        v12.bufferDeviceAddress=VK_TRUE;
        const char* extensions[]={VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,VK_KHR_RAY_QUERY_EXTENSION_NAME};
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&v12};
        info.queueCreateInfoCount=1;info.pQueueCreateInfos=&queue;info.enabledExtensionCount=3;info.ppEnabledExtensionNames=extensions;
        VKCHECK(vkCreateDevice(physical_,&info,nullptr,&device_));
#define LOAD_DEVICE(fn) vk##fn=reinterpret_cast<PFN_vk##fn>(vkGetDeviceProcAddr(device_,"vk" #fn));REQUIRE(vk##fn,"missing vk" #fn);
        DEVICE_FUNCS(LOAD_DEVICE)
        vkGetDeviceQueue(device_,family_,0,&queue_);
        VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=family_;
        VKCHECK(vkCreateCommandPool(device_,&pool,nullptr,&pool_));
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool=pool_;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
        VKCHECK(vkAllocateCommandBuffers(device_,&allocate,&commands_));
        const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VKCHECK(vkCreateFence(device_,&fence,nullptr,&fence_));
        rays_=make(MaxRays*sizeof(ProbeHitRay),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,HostWrite);
        hits_=make(MaxRays*sizeof(ProbeHitResult),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,HostRead);
    }
    void createPipeline(){
        VkDescriptorSetLayoutBinding bindings[3]{};
        for(uint32_t i=0;i<3;++i)
            bindings[i]={i,i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set.bindingCount=3;set.pBindings=bindings;
        VKCHECK(vkCreateDescriptorSetLayout(device_,&set,nullptr,&setLayout_));
        const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(ProbeHitPush)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount=1;layout.pSetLayouts=&setLayout_;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
        VKCHECK(vkCreatePipelineLayout(device_,&layout,nullptr,&layout_));
        VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        code.codeSize=sizeof probe_first_hit_comp_spv;code.pCode=probe_first_hit_comp_spv;
        VkShaderModule module;
        VKCHECK(vkCreateShaderModule(device_,&code,nullptr,&module));
        VkComputePipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipeline.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pipeline.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pipeline.stage.module=module;pipeline.stage.pName="main";
        pipeline.layout=layout_;
        VKCHECK(vkCreateComputePipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&pipeline_));
        vkDestroyShaderModule(device_,module,nullptr);
        const VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,1},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool.maxSets=1;pool.poolSizeCount=2;pool.pPoolSizes=sizes;
        VKCHECK(vkCreateDescriptorPool(device_,&pool,nullptr,&descriptors_));
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocate.descriptorPool=descriptors_;allocate.descriptorSetCount=1;allocate.pSetLayouts=&setLayout_;
        VKCHECK(vkAllocateDescriptorSets(device_,&allocate,&set_));
    }
    Buffer make(VkDeviceSize bytes,VkBufferUsageFlags usage,VkMemoryPropertyFlags wanted){
        Buffer out;out.bytes=bytes;
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size=bytes;info.usage=usage|VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VKCHECK(vkCreateBuffer(device_,&info,nullptr,&out.buffer));
        VkMemoryRequirements need;vkGetBufferMemoryRequirements(device_,out.buffer,&need);
        uint32_t type=0;
        while(type<memory_.memoryTypeCount&&(!(need.memoryTypeBits>>type&1)||(memory_.memoryTypes[type].propertyFlags&wanted)!=wanted))++type;
        REQUIRE(type<memory_.memoryTypeCount,"no memory type with flags %x",unsigned(wanted));
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&flags};
        allocate.allocationSize=need.size;allocate.memoryTypeIndex=type;
        VKCHECK(vkAllocateMemory(device_,&allocate,nullptr,&out.memory));
        VKCHECK(vkBindBufferMemory(device_,out.buffer,out.memory,0));
        if(wanted&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)VKCHECK(vkMapMemory(device_,out.memory,0,VK_WHOLE_SIZE,0,&out.map));
        return out;
    }
    void destroy(Buffer& b){
        if(b.buffer)vkDestroyBuffer(device_,b.buffer,nullptr);
        if(b.memory)vkFreeMemory(device_,b.memory,nullptr);
        b={};
    }
    VkDeviceAddress address(const Buffer& b){
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer=b.buffer;
        return vkGetBufferDeviceAddress(device_,&info);
    }
    static VkAccelerationStructureBuildGeometryInfoKHR describe(const VkAccelerationStructureGeometryKHR* geometry,uint32_t count,VkAccelerationStructureTypeKHR type){
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type=type;info.flags=VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.mode=VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;info.geometryCount=count;info.pGeometries=geometry;
        return info;
    }
    VkDeviceSize allocate(VkAccelerationStructureBuildGeometryInfoKHR& build,const uint32_t* primitives,VkAccelerationStructureKHR& out,Buffer& storage,Buffer& scratch){
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(device_,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&build,primitives,&sizes);
        storage=make(sizes.accelerationStructureSize,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkAccelerationStructureCreateInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        info.buffer=storage.buffer;info.size=sizes.accelerationStructureSize;info.type=build.type;
        VKCHECK(vkCreateAccelerationStructureKHR(device_,&info,nullptr,&out));
        const VkDeviceSize align=limits_.minAccelerationStructureScratchOffsetAlignment;
        scratch=make(sizes.buildScratchSize+align,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        build.dstAccelerationStructure=out;
        build.scratchData.deviceAddress=(address(scratch)+align-1)/align*align;
        return sizes.accelerationStructureSize;
    }
    void dropScene(){
        for(auto* s:{&bottom_,&top_})if(*s){vkDestroyAccelerationStructureKHR(device_,*s,nullptr);*s=VK_NULL_HANDLE;}
        destroy(bottomStorage_);destroy(topStorage_);
    }
    void begin(){
        VKCHECK(vkResetCommandBuffer(commands_,0));
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        info.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VKCHECK(vkBeginCommandBuffer(commands_,&info));
    }
    void barrier(VkPipelineStageFlags from,VkAccessFlags wrote,VkPipelineStageFlags to,VkAccessFlags reads){
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask=wrote;memory.dstAccessMask=reads;
        vkCmdPipelineBarrier(commands_,from,to,0,1,&memory,0,nullptr,0,nullptr);
    }
    void submit(){
        VKCHECK(vkEndCommandBuffer(commands_));
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.commandBufferCount=1;info.pCommandBuffers=&commands_;
        VKCHECK(vkResetFences(device_,1,&fence_));
        VKCHECK(vkQueueSubmit(queue_,1,&info,fence_));
        VKCHECK(vkWaitForFences(device_,1,&fence_,VK_TRUE,10000000000ull));
    }
};

struct Request {Vec3 position;uint32_t seed;};
bool same(float a,float b){return !std::memcmp(&a,&b,sizeof a);}
bool same(Vec3 a,Vec3 b){return same(a.x,b.x)&&same(a.y,b.y)&&same(a.z,b.z);}
bool same(const RayHit& a,const RayHit& b){
    return a.hit==b.hit&&a.backFace==b.backFace&&a.triangle==b.triangle&&same(a.distance,b.distance)&&same(a.position,b.position)&&
        same(a.normal,b.normal)&&same(a.geometricNormal,b.geometricNormal)&&same(a.albedo,b.albedo)&&same(a.roomDiffuse,b.roomDiffuse);
}
bool same(const Probe& a,const Probe& b){
    bool ok=a.valid==b.valid&&a.samples==b.samples&&a.backFaceSamples==b.backFaceSamples&&same(a.maxDistance,b.maxDistance)&&same(a.position,b.position);
    for(unsigned i=0;i<4;++i)ok&=same(a.sh[i],b.sh[i]);
    for(unsigned i=0;i<6;++i)ok&=same(a.moments[i].mean,b.moments[i].mean)&&same(a.moments[i].meanSquare,b.moments[i].meanSquare);
    return ok;
}
bool same(const ProbeResponse& a,const ProbeResponse& b){
    bool ok=same(a.fixed,b.fixed);
    for(unsigned s=0;s<3;++s)for(unsigned i=0;i<4;++i)ok&=same(a.sources[s][i],b.sources[s][i]);
    return ok;
}

struct Tally {
    uint64_t rays=0,ready=0,hits=0,uncertain=0,retracedHits=0,wrong=0,valid=0,invalid=0;
};
void report(const char* name,const Tally& t){
    std::printf("CHECK %s rays=%llu ready=%llu (%.2f%%) readyHits=%llu uncertain=%llu wrong=%llu probes valid=%llu invalid=%llu\n",name,
                (unsigned long long)t.rays,(unsigned long long)t.ready,100.*double(t.ready)/double(t.rays),(unsigned long long)t.hits,
                (unsigned long long)t.uncertain,(unsigned long long)t.wrong,(unsigned long long)t.valid,(unsigned long long)t.invalid);
}
void compareRay(Tally& tally,const RayHit& cpu,const RayHit& gpu,bool ready,uint32_t triangle){
    ++tally.rays;tally.uncertain+=triangle==ProbeHitUncertain;
    if(!ready){tally.retracedHits+=cpu.hit;return;}
    ++tally.ready;tally.hits+=gpu.hit;
    if(same(cpu,gpu))return;
    if(++tally.wrong<=5)std::printf("WRONG cpu hit=%d triangle=%u distance=%.9g, gpu hit=%d triangle=%u distance=%.9g\n",
                                    cpu.hit,cpu.triangle,cpu.distance,gpu.hit,gpu.triangle,gpu.distance);
}

std::vector<ProbeFirstHits> query(Gpu& gpu,const BVH& bvh,const ProbeHitScene& scene,const Request* requests,size_t count,unsigned rays,float reach){
    std::vector<ProbeFirstHits> out(count);
    for(size_t i=0;i<count;++i)
        REQUIRE(packProbeHitRays(scene,requests[i].position,requests[i].seed,rays,reach,gpu.rays()+i*rays),"probe outside the scene");
    gpu.trace(uint32_t(count*rays));
    for(size_t i=0;i<count;++i)out[i]=readProbeHits(bvh,scene,requests[i].position,requests[i].seed,rays,reach,gpu.hits()+i*rays);
    return out;
}

// Every accepted ray and the finished lighting must equal the CPU's, bit for bit.
Tally compareProbes(Gpu& gpu,const BVH& bvh,const ProbeHitScene& scene,const std::vector<Request>& requests,unsigned rays,const PreparedLighting& light){
    Tally tally;
    const float reach=light.values().maxDistance;
    for(size_t at=0;at<requests.size();at+=512){
        const size_t count=std::min<size_t>(512,requests.size()-at);
        const auto supplied=query(gpu,bvh,scene,&requests[at],count,rays,reach);
        for(size_t i=0;i<count;++i){
            const auto& r=requests[at+i];
            std::array<Vec3,64> directions;probeFirstHitDirections(r.seed,rays,directions);
            for(unsigned k=0;k<rays;++k)
                compareRay(tally,bvh.trace(r.position,directions[k],.0005f,reach),supplied[i].hits[k],supplied[i].ready>>k&1,gpu.hits()[i*rays+k].triangle);
            ProbeResponse cpu,gpuResponse;
            const Probe expected=solveProbeResponse(bvh,r.position,light,rays,r.seed,cpu);
            const Probe actual=solveProbeResponse(bvh,r.position,light,rays,r.seed,gpuResponse,nullptr,&supplied[i]);
            REQUIRE(tally.wrong||(same(expected,actual)&&same(cpu,gpuResponse)),"probe response differs");
            REQUIRE(tally.wrong||same(solveProbePrepared(bvh,r.position,light,rays,r.seed),
                                      solveProbePrepared(bvh,r.position,light,rays,r.seed,nullptr,&supplied[i])),"probe differs");
            ++(expected.valid?tally.valid:tally.invalid);
        }
    }
    return tally;
}

PreparedLighting testLight(float reach){
    Lighting light;light.maxDistance=reach;
    light.points.push_back({{2,2,1},{3,2,1},1,32});
    return prepareLighting(light);
}
BVH build(WorldScene scene,bool fast){
    BVH bvh;std::string error;
    REQUIRE(bvh.build(std::move(scene),error,fast),"%s",error.c_str());
    return bvh;
}
ProbeHitScene load(Gpu& gpu,const BVH& bvh){
    ProbeHitScene scene;
    REQUIRE(prepareProbeHitScene(bvh,scene),"scene rejected");
    gpu.load(scene);
    return scene;
}
void quad(WorldScene& s,Vec3 a,Vec3 b,Vec3 c,Vec3 d,Vec3 normal,uint32_t material){
    const uint32_t n=uint32_t(s.vertices.size());
    s.vertices.push_back({a,normal,0,0});s.vertices.push_back({b,normal,3,0});
    s.vertices.push_back({c,normal,3,3});s.vertices.push_back({d,normal,0,3});
    s.triangles.push_back({n,n+1,n+2,material});s.triangles.push_back({n,n+2,n+3,material});
}
WorldScene floorScene(bool cutout){
    WorldScene s;s.materials.emplace_back();auto& m=s.materials[0];
    m.albedo={.4f,.7f,.9f};
    if(cutout){m.width=m.height=2;m.rgba={255,64,32,0,32,128,255,255,64,255,32,255,32,64,255,0};}
    quad(s,{-32,-32,0},{32,-32,0},{32,32,0},{-32,32,0},{0,0,1},0);
    return s;
}
struct Random {
    uint32_t state=7;
    float operator()(){state^=state<<13;state^=state>>17;state^=state<<5;return float(state>>8)/16777216.f*2-1;}
    Vec3 vector(){const float x=(*this)(),y=(*this)(),z=(*this)();return {x,y,z};}
};

void testFloor(Gpu& gpu){
    for(bool cutout:{false,true}){
        const auto bvh=build(floorScene(cutout),true);
        const auto scene=load(gpu,bvh);
        Tally total;
        for(float reach:{2.f,64.f})for(unsigned rays:{6u,32u,64u}){
            std::vector<Request> requests;
            for(Vec3 p:{Vec3{0,0,-1},Vec3{0,0,.001f},Vec3{0,0,1},Vec3{32,32,4},Vec3{100,0,4}})
                for(uint32_t seed:{1u,71u,900u})requests.push_back({p,seed});
            const Tally t=compareProbes(gpu,bvh,scene,requests,rays,testLight(reach));
            REQUIRE(!t.wrong,"floor decisions differ");
            total.rays+=t.rays;total.ready+=t.ready;total.hits+=t.hits;total.uncertain+=t.uncertain;total.valid+=t.valid;total.invalid+=t.invalid;
        }
        report(cutout?"cutout-floor":"floor",total);
        REQUIRE(total.valid&&total.invalid&&total.ready,"floor scene covers too little");
        REQUIRE(cutout?!total.hits:total.hits>0,"cutout hits must be left to the CPU");
    }
}

void testTies(Gpu& gpu){
    WorldScene s;WorldMaterial green,red;green.albedo={0,1,0};red.albedo={1,0,0};s.materials={green,red};
    const auto panel=[&](uint32_t material){quad(s,{-2,-2,2},{2,-2,2},{2,2,2},{-2,2,2},{0,0,-1},material);};
    panel(0);
    Random random;
    for(unsigned i=0;i<3000;++i){
        const Vec3 c=random.vector()*40+Vec3(0,0,50);
        const uint32_t n=uint32_t(s.vertices.size());
        for(unsigned k=0;k<3;++k)s.vertices.push_back({c+random.vector(),{0,0,1},.5f,.5f});
        s.triangles.push_back({n,n+1,n+2,i%2});
    }
    panel(1);
    const uint32_t firstDuplicate=uint32_t(s.triangles.size())-2;
    const auto light=testLight(64);
    {
        const auto bvh=build(s,true);
        const auto scene=load(gpu,bvh);
        const Request request{{.3f,.2f,0},71};
        const Tally t=compareProbes(gpu,bvh,scene,{request},64,light);
        report("ties",t);
        REQUIRE(!t.wrong,"tie decisions differ");
        const auto supplied=query(gpu,bvh,scene,&request,1,64,64);
        std::array<Vec3,64> directions;probeFirstHitDirections(request.seed,64,directions);
        unsigned tied=0;
        for(unsigned i=0;i<64;++i){
            const auto cpu=bvh.trace(request.position,directions[i],.0005f,64);
            if(!cpu.hit||(cpu.triangle>=2&&cpu.triangle<firstDuplicate))continue;
            ++tied;
            REQUIRE(!(supplied[0].ready>>i&1),"a tie was decided on the GPU");
        }
        REQUIRE(tied,"no ray reached the coincident panels");
    }
}

// Far from the origin like real maps, with needles, slivers without area and shared edges.
void testSoup(Gpu& gpu){
    const Vec3 base{-8833,626,94};
    WorldScene s;s.materials.resize(2);s.materials[1].albedo={.9f,.2f,.1f};
    Random random;
    for(int y=-24;y<24;++y)for(int x=-24;x<24;++x){
        const auto at=[&](int i,int j){return base+Vec3(float(i)*4.1666f,float(j)*4.1666f,std::sin(float(i)*.7f)*2+std::cos(float(j)*.9f)*2-6);};
        quad(s,at(x,y),at(x+1,y),at(x+1,y+1),at(x,y+1),{0,0,1},0);
    }
    for(unsigned i=0;i<6000;++i){
        const Vec3 c=base+random.vector()*60;
        const uint32_t n=uint32_t(s.vertices.size());
        const Vec3 a=random.vector()*3,b=random.vector()*3;
        Vec3 d=random.vector()*3;
        if(i%4==1)d=(a+b)*.5f+random.vector()*.002f;
        if(i%4==2&&i%8==2)d=(a+b)*.5f;
        for(Vec3 v:{a,b,d})s.vertices.push_back({c+v,normalized(random.vector()),.5f,.5f});
        s.triangles.push_back({n,n+1,n+2,i%2});
    }
    std::vector<Request> requests;
    for(uint32_t i=0;i<2048;++i)requests.push_back({base+random.vector()*50,i*7919u+1});
    const auto light=testLight(256);
    {
        const auto bvh=build(s,true);
        const auto scene=load(gpu,bvh);
        const Tally t=compareProbes(gpu,bvh,scene,requests,64,light);
        report("soup",t);
        REQUIRE(!t.wrong,"soup decisions differ");
        REQUIRE(t.ready*10>t.rays*8&&t.hits*2>t.ready&&t.valid&&t.invalid,"soup scene covers too little");

        // Rays aimed at corners, edges and just past them. Only one that also runs along the triangle's plane may
        // differ, see ProbeHitMargin.
        Tally edges;uint64_t grazing=0;
        for(unsigned round=0;round<32;++round){
            std::vector<std::pair<Vec3,Vec3>> aimed;
            while(aimed.size()<Gpu::MaxRays){
                const auto& tri=s.triangles[size_t((random()*.5f+.5f)*float(s.triangles.size()-1))];
                const Vec3 a=s.vertices[tri.v0].position,b=s.vertices[tri.v1].position,c=s.vertices[tri.v2].position;
                const float along=random()*.5f+.5f,offset[]={0,1e-6f,-1e-6f,1e-4f,-1e-4f,.003f,-.003f};
                const Vec3 on=aimed.size()%5?a+(b-a)*along:a;
                const Vec3 target=on+(on-c)*offset[aimed.size()%7],origin=base+random.vector()*50;
                aimed.push_back({origin,normalized(target-origin)});
            }
            for(size_t i=0;i<aimed.size();++i){
                const Vec3 o=aimed[i].first-scene.centre,d=normalized(aimed[i].second);
                gpu.rays()[i]={{o.x,o.y,o.z},256,{d.x,d.y,d.z},0};
            }
            gpu.trace(uint32_t(aimed.size()));
            for(size_t i=0;i<aimed.size();++i){
                RayHit hit;const auto& result=gpu.hits()[i];
                const bool ready=readProbeHit(bvh,scene,aimed[i].first,aimed[i].second,256,result,hit);
                const auto cpu=bvh.trace(aimed[i].first,aimed[i].second,.0005f,256);
                if(ready&&cpu.hit&&!same(cpu,hit)&&std::fabs(dot(cpu.geometricNormal,aimed[i].second))<.001f){++grazing;continue;}
                compareRay(edges,cpu,hit,ready,result.triangle);
            }
        }
        report("edges",edges);
        std::printf("GRAZING edge rays the GPU decided differently: %llu\n",(unsigned long long)grazing);
        REQUIRE(!edges.wrong,"edge decisions differ");
        REQUIRE(edges.uncertain&&edges.hits&&grazing*100000<edges.rays,"edge rays cover too little");
    }
}

void testBoundary(Gpu& gpu){
    const auto light=testLight(64);
    const auto bvh=build(floorScene(false),true);
    const auto scene=load(gpu,bvh);
    const auto closest=[&](const Request& r){
        std::array<Vec3,64> directions;probeFirstHitDirections(r.seed,64,directions);
        RayHit best;best.distance=64;
        for(const Vec3 d:directions){const auto h=bvh.trace(r.position,d,.0005f,64);if(h.hit&&h.distance<best.distance)best=h;}
        return best.distance;
    };
    for(float wanted:{std::nextafterf(.02f,0.f),.02f,std::nextafterf(.02f,1.f)}){
        bool found=false;
        for(uint32_t seed=1;seed<200&&!found;++seed){
            float z=.0195f;
            Request r{{1,2,z},seed};
            while(closest(r)<wanted&&z<.0205f)z=std::nextafterf(z,1.f)+(wanted-closest(r)>1e-7f?1e-7f:0),r.position.z=z;
            if(closest(r)!=wanted)continue;
            found=true;
            const Tally t=compareProbes(gpu,bvh,scene,{r},64,light);
            REQUIRE(!t.wrong&&t.valid==(wanted>=.02f),"validity at %.9g",wanted);
            const auto supplied=query(gpu,bvh,scene,&r,1,64,64);
            for(unsigned i=0;i<64;++i)REQUIRE(!(supplied[0].ready>>i&1)||!supplied[0].hits[i].hit||
                                              std::fabs(supplied[0].hits[i].distance-.02f)>ProbeHitMargin,"boundary ray decided on the GPU");
        }
        REQUIRE(found,"no probe with closest distance %.9g",wanted);
    }
    std::printf("CHECK boundary below, at and above .02 retraced\n");
}

void testRejectedScenes(Gpu&){
    ProbeHitScene scene;
    REQUIRE(!prepareProbeHitScene(BVH{},scene),"empty scene accepted");
    REQUIRE(!prepareProbeHitScene(build(floorScene(false),false),scene),"median tree accepted");
    auto wide=floorScene(false);wide.vertices[2].position={5000,32,0};
    REQUIRE(!prepareProbeHitScene(build(std::move(wide),true),scene),"oversized scene accepted");
    std::printf("CHECK unsupported scenes rejected\n");
}

double median(std::vector<double> v){std::sort(v.begin(),v.end());return v[v.size()/2];}
double lowest(const std::vector<double>& v){return *std::min_element(v.begin(),v.end());}
double highest(const std::vector<double>& v){return *std::max_element(v.begin(),v.end());}

// workload <world-cache> <runs> <rays> <bounces> <name> <map> <x> <y> <z> <step>
// step 0 records a cold window; otherwise the one `step` yards on from an already solved window.
void workload(Gpu& gpu,char** argv){
    const std::filesystem::path root=NorthlightFiles::pathFromUtf8(argv[0]);
    const unsigned runs=std::atoi(argv[1]),rays=std::atoi(argv[2]),bounces=std::atoi(argv[3]);
    const std::string name=argv[4],map=argv[5];
    const Vec3 start{float(std::atof(argv[6])),float(std::atof(argv[7])),float(std::atof(argv[8]))};
    const float step=float(std::atof(argv[9]));
    REQUIRE(runs&&rays>=6&&rays<=64,"runs and rays");

    // The layer's crop around the request (probe_gi.inl loadGeometry).
    const Vec3 extent(288,288,320),low=start-extent,high=start+extent;
    const auto tile=[](float v){return int(std::floor((17066.666015625f-v)/533.333313f));};
    std::vector<std::string> files;
    for(int y=tile(high.x);y<=tile(low.x);++y)for(int x=tile(high.y);x<=tile(low.y);++x){
        const auto path=root/map/(std::to_string(x)+"_"+std::to_string(y)+".fg3");
        if(std::filesystem::is_regular_file(path))files.push_back(NorthlightFiles::pathUtf8(path));
    }
    REQUIRE(!files.empty(),"no world cache tiles at this position");
    SceneSourceCache sources;
    LocalSceneCache cache{LocalSceneCache::Limits{16u*1024u*1024u}};
    BVH bvh;std::string error;
    REQUIRE(cache.build(files,NorthlightFiles::pathUtf8(root/"models"),map,low,high,bvh,error,
                        [](uint64_t bytes){return bytes<=96u*1024u*1024u;},true,sources.provider(),
                        [&](const std::string& path){return sources.findIdentity(path);}),"%s",error.c_str());

    Lighting lighting;
    lighting.sunDirection={.35f,-.4f,.85f};lighting.sunIrradiance={3.f,2.8f,2.5f};
    lighting.skyRadiance={.3f,.4f,.6f};lighting.maxBounces=bounces;
    NorthlightLocalLights::Cache lamps(NorthlightFiles::pathUtf8(root/"lights"));
    std::vector<NorthlightLocalLights::Light> raw;
    const float eye[]={start.x,start.y,start.z};
    if(lamps.loadLights(map,eye,NorthlightLocalLights::BounceRadius,raw))NorthlightLocalLights::appendBounce(raw,lighting.points);
    const auto light=prepareLighting(lighting);
    REQUIRE(light.valid(),"lighting");
    const float reach=light.values().maxDistance;

    // Record the uncached probes the layer's static pass asks for, in its order.
    std::vector<Request> requests;
    {
        ProbeCache probes;ProbeVisibilityCache visibility;ProbeRelightCache relight;
        relight.configure(light,rays);
        const StaticProbeSolve<ProbeRelightCache> solver{relight,visibility,bvh,light,rays};
        const auto pass=[&](Vec3 camera){
            requests.clear();
            solveProbePass(nullptr,probes,probeWindowOrigin(camera),probeSolveOrder(camera),
                           [&](ProbeGridKey key,Vec3 p){requests.push_back({p,probeSeed(key)});return solver(key,p);},
                           [](unsigned){return true;},[](Vec3){},[](bool,bool){});
        };
        if(step!=0)pass(start);
        pass({start.x+step,start.y,start.z});
    }
    REQUIRE(!requests.empty(),"the recorded pass solved nothing");

    std::vector<double> packs,builds;
    ProbeHitScene scene;VkDeviceSize indexBytes=0;
    for(unsigned i=0;i<3;++i){
        const double a=nowMs();REQUIRE(prepareProbeHitScene(bvh,scene),"scene rejected");
        const double b=nowMs();indexBytes=gpu.load(scene);
        packs.push_back(b-a);builds.push_back(nowMs()-b);
    }
    const Tally tally=compareProbes(gpu,bvh,scene,requests,rays,light);
    report(name.c_str(),tally);
    REQUIRE(!tally.wrong,"recorded decisions differ");
    std::printf("INDEX %s triangles=%u needles=%zu needleError=%.2f requests=%zu prepare=%.1fms upload+build=%.1fms input=%.1fMiB index=%.1fMiB\n",name.c_str(),
                scene.triangles(),scene.needles.size()/9,scene.needleError,requests.size(),median(packs),median(builds),double(scene.positions.size()*4)/1048576,double(indexBytes)/1048576);

    for(unsigned threads:{1u,4u}){
        const auto pool=makeSolvePool(threads);
        const auto each=[&](size_t count,const auto& job){if(pool)pool->run(count,job);else for(size_t i=0;i<count;++i)job(i);};
        // The last entry replays the whole recorded pass in batches of 512.
        for(size_t batch:{size_t(8),size_t(32),size_t(128),size_t(512),requests.size()}){
            const bool whole=batch==requests.size();
            if(batch>requests.size())continue;
            std::vector<double> cpuHits,cpuSolve,gpuHits,gpuSolve,pack,wait,read;
            std::vector<ProbeFirstHits> supplied(batch);std::vector<ProbeResponse> response(batch);
            for(unsigned run=0;run<runs;++run){
                const Request* r=&requests[whole?0:run*batch%(requests.size()-batch+1)];
                const auto cpu=[&]{
                    double t=nowMs();
                    each(batch,[&](size_t i){
                        std::array<Vec3,64> d;probeFirstHitDirections(r[i].seed,rays,d);
                        for(unsigned k=0;k<rays;++k)supplied[i].hits[k]=bvh.trace(r[i].position,d[k],.0005f,reach);
                    });
                    cpuHits.push_back(nowMs()-t);t=nowMs();
                    each(batch,[&](size_t i){solveProbeResponse(bvh,r[i].position,light,rays,r[i].seed,response[i]);});
                    cpuSolve.push_back(nowMs()-t);
                };
                const auto ray=[&]{
                    double packed=0,waited=0,readBack=0;
                    for(size_t at=0;at<batch;at+=512){
                        const size_t n=std::min<size_t>(512,batch-at);
                        double t=nowMs();
                        each(n,[&](size_t i){packProbeHitRays(scene,r[at+i].position,r[at+i].seed,rays,reach,gpu.rays()+i*rays);});
                        packed+=nowMs()-t;t=nowMs();
                        gpu.trace(uint32_t(n*rays));
                        waited+=nowMs()-t;t=nowMs();
                        each(n,[&](size_t i){
                            auto& s=supplied[at+i];
                            s=readProbeHits(bvh,scene,r[at+i].position,r[at+i].seed,rays,reach,gpu.hits()+i*rays);
                        });
                        readBack+=nowMs()-t;
                    }
                    double t=nowMs();
                    each(batch,[&](size_t i){solveProbeResponse(bvh,r[i].position,light,rays,r[i].seed,response[i],nullptr,&supplied[i]);});
                    const double solved=nowMs()-t;t=nowMs();
                    each(batch,[&](size_t i){
                        std::array<Vec3,64> d;probeFirstHitDirections(r[i].seed,rays,d);
                        for(unsigned k=0;k<rays;++k)if(!(supplied[i].ready>>k&1))supplied[i].hits[k]=bvh.trace(r[i].position,d[k],.0005f,reach);
                    });
                    const double query=packed+waited+readBack;
                    gpuHits.push_back(query+nowMs()-t);gpuSolve.push_back(query+solved);
                    pack.push_back(packed);wait.push_back(waited);read.push_back(readBack);
                };
                if(run%2){ray();cpu();}else{cpu();ray();}
            }
            const double gain=median(cpuSolve)-median(gpuSolve),noise=highest(cpuSolve)-lowest(cpuSolve);
            std::printf("TIMING %s threads=%u %s=%zu firstHits cpu=%.3fms gpu=%.3fms (pack %.3f, submit+wait %.3f, read %.3f), "
                        "solve cpu=%.3f [%.3f-%.3f]ms gpu=%.3f [%.3f-%.3f]ms gain=%.1f%% %s\n",name.c_str(),threads,whole?"recorded":"batch",batch,
                        median(cpuHits),median(gpuHits),median(pack),median(wait),median(read),
                        median(cpuSolve),lowest(cpuSolve),highest(cpuSolve),median(gpuSolve),lowest(gpuSolve),highest(gpuSolve),
                        100*gain/median(cpuSolve),gain<=0?"SLOWER":gain>noise?"BEYOND_VARIATION":"WITHIN_VARIATION");
        }
    }
}
}

int main(int argc,char** argv){
    Gpu gpu;
    if(argc==2&&!std::strcmp(argv[1],"synthetic")){
        testFloor(gpu);testTies(gpu);testSoup(gpu);testBoundary(gpu);testRejectedScenes(gpu);
    }else{
        REQUIRE(argc==12&&!std::strcmp(argv[1],"workload"),"usage");
        workload(gpu,argv+2);
    }
    std::puts("FIRST_HIT_GPU_DONE");
}
