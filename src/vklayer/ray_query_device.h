#pragma once
// Optional ray query support for probe GI: whether a device can have it, the extended device request, and the retry without it.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace nlvk {
inline constexpr const char* RayQueryExtensions[]={VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,VK_KHR_RAY_QUERY_EXTENSION_NAME};

struct RayQuerySupport {
    bool requested=false;
    uint32_t instanceApi=0,deviceApi=0;
    bool deferredHostExtension=false,accelerationExtension=false,rayQueryExtension=false;
    bool accelerationStructure=false,rayQuery=false,bufferDeviceAddress=false;
    bool vertexFormat=false;   // R32G32B32_SFLOAT can be an acceleration structure vertex
    uint64_t maxGeometry=0,maxInstance=0,maxPrimitive=0;
    uint32_t stageIndexes=0,setIndexes=0;   // acceleration structures per stage and per descriptor set
    uint32_t scratchAlignment=0;
    uint32_t queueFamily=UINT32_MAX;
#if defined(_M_X64)||defined(__x86_64__)
    VkPhysicalDeviceLimits limits{};
#endif
};

// NORTHLIGHT_VKLAYER_GI_RAY_QUERY: exactly "1" or "0" wins over the saved GIRayQuery setting.
inline bool rayQueryRequested(const char* environment,bool saved){
    if(environment&&!std::strcmp(environment,"1"))return true;
    if(environment&&!std::strcmp(environment,"0"))return false;
    return saved;
}

#if defined(_M_X64)||defined(__x86_64__)
inline bool probeSolveLimitsMet(const VkPhysicalDeviceLimits& limits){
    return limits.maxPerStageDescriptorStorageBuffers>=7&&limits.maxDescriptorSetStorageBuffers>=7&&
           limits.maxPerStageResources>=8&&limits.maxComputeWorkGroupInvocations>=64&&
           limits.maxComputeWorkGroupSize[0]>=64&&limits.maxComputeSharedMemorySize>=16384;
}
#endif

// Null when the device can run gpu_probe_solve.comp, otherwise the first reason it can't.
inline const char* rayQueryRefusal(const RayQuerySupport& s){
    if(!s.requested)return "not requested";
    if(s.instanceApi<VK_API_VERSION_1_2)return "instance is older than Vulkan 1.2";
    if(s.deviceApi<VK_API_VERSION_1_2)return "device is older than Vulkan 1.2";
    if(!s.deferredHostExtension)return "no VK_KHR_deferred_host_operations";
    if(!s.accelerationExtension)return "no VK_KHR_acceleration_structure";
    if(!s.rayQueryExtension)return "no VK_KHR_ray_query";
    if(!s.accelerationStructure)return "no accelerationStructure feature";
    if(!s.rayQuery)return "no rayQuery feature";
    if(!s.bufferDeviceAddress)return "no bufferDeviceAddress feature";
    if(!s.vertexFormat)return "no 32-bit float triangle vertices";
    // One BLAS per model with up to two geometries: opaque and cutout triangles.
    if(s.maxGeometry<2||!s.maxInstance||!s.maxPrimitive||!s.stageIndexes||!s.setIndexes||!s.scratchAlignment)
        return "acceleration structure limits are too low";
    if(s.queueFamily==UINT32_MAX)return "no unprotected compute queue requested";
#if defined(_M_X64)||defined(__x86_64__)
    if(!probeSolveLimitsMet(s.limits))return "probe shader storage or compute limits are too low";
#endif
    return nullptr;
}

// The graphics family first, since that is the queue the game submits its frames to.
inline uint32_t rayQueryQueueFamily(const VkDeviceQueueCreateInfo* queues,uint32_t count,
                                    const VkQueueFamilyProperties* families,uint32_t familyCount){
    uint32_t compute=UINT32_MAX;
    for(uint32_t i=0;i<count;++i){
        const uint32_t f=queues[i].queueFamilyIndex;
        if(queues[i].flags||!queues[i].queueCount||f>=familyCount||!(families[f].queueFlags&VK_QUEUE_COMPUTE_BIT))continue;
        if(families[f].queueFlags&VK_QUEUE_GRAPHICS_BIT)return f;
        if(compute==UINT32_MAX)compute=f;
    }
    return compute;
}

// Size of a pNext node that is safe to copy, 0 for anything else.
inline size_t deviceNodeSize(VkStructureType type){
    switch(type){
    case VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO:return sizeof(VkLayerDeviceCreateInfo);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2:return sizeof(VkPhysicalDeviceFeatures2);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES:return sizeof(VkPhysicalDeviceVulkan11Features);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:return sizeof(VkPhysicalDeviceVulkan12Features);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES:return sizeof(VkPhysicalDeviceVulkan13Features);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:return sizeof(VkPhysicalDeviceBufferDeviceAddressFeatures);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES:return sizeof(VkPhysicalDeviceTimelineSemaphoreFeatures);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES:return sizeof(VkPhysicalDeviceDescriptorIndexingFeatures);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES:return sizeof(VkPhysicalDeviceShaderFloat16Int8Features);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES:return sizeof(VkPhysicalDevice16BitStorageFeatures);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES:return sizeof(VkPhysicalDeviceMultiviewFeatures);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT:return sizeof(VkPhysicalDeviceExtendedDynamicStateFeaturesEXT);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT:return sizeof(VkPhysicalDeviceFaultFeaturesEXT);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:return sizeof(VkPhysicalDeviceAccelerationStructureFeaturesKHR);
    case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR:return sizeof(VkPhysicalDeviceRayQueryFeaturesKHR);
    default:return 0;
    }
}

// A device request with ray queries added. The caller's structures are never written, and must outlive this one.
class RayQueryRequest {
public:
    RayQueryRequest()=default;
    RayQueryRequest(const RayQueryRequest&)=delete;
    RayQueryRequest& operator=(const RayQueryRequest&)=delete;

    // Null when info() is ready, otherwise why the request can't be extended.
    const char* extend(const VkDeviceCreateInfo& base){
        info_=base;
        names_.clear();
        copies_.clear();
        for(uint32_t i=0;i<base.enabledExtensionCount;++i){
            if(!std::strcmp(base.ppEnabledExtensionNames[i],VK_EXT_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME))
                return "VK_EXT_buffer_device_address is enabled";
            enable(base.ppEnabledExtensionNames[i]);
        }
        for(const char* name:RayQueryExtensions)enable(name);

        const VkBaseInStructure *index=nullptr,*query=nullptr,*address=nullptr,*vulkan12=nullptr;
        const VkBaseInStructure* lastEdit=nullptr;
        for(auto* s=static_cast<const VkBaseInStructure*>(base.pNext);s;s=s->pNext){
            const VkBaseInStructure** found=nullptr;
            switch(s->sType){
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:found=&index;break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR:found=&query;break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:found=&address;break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:found=&vulkan12;break;
            case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES_EXT:return "EXT buffer address features are enabled";
            default:continue;
            }
            if(*found)return "duplicate feature structures";
            *found=s;
            if(!*feature(const_cast<VkBaseInStructure*>(s)))lastEdit=s;
        }
        if(address&&vulkan12)return "conflicting buffer address features";

        if(lastEdit){
            const void** link=&info_.pNext;
            for(auto* s=static_cast<const VkBaseInStructure*>(base.pNext);;s=s->pNext){
                const size_t size=deviceNodeSize(s->sType);
                if(!size)return "unknown structure in the feature chain";
                copies_.push_back(std::make_unique<std::max_align_t[]>((size+sizeof(std::max_align_t)-1)/sizeof(std::max_align_t)));
                auto* copy=reinterpret_cast<VkBaseInStructure*>(copies_.back().get());
                std::memcpy(static_cast<void*>(copy),s,size);
                *link=copy;
                link=reinterpret_cast<const void**>(&copy->pNext);
                if(VkBool32* enabled=feature(copy))*enabled=VK_TRUE;
                if(s==lastEdit)break;
            }
        }
        if(!address&&!vulkan12){
            address_={};address_.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
            address_.bufferDeviceAddress=VK_TRUE;
            prepend(address_);
        }
        if(!index){
            index_={};index_.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
            index_.accelerationStructure=VK_TRUE;
            prepend(index_);
        }
        if(!query){
            query_={};query_.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
            query_.rayQuery=VK_TRUE;
            prepend(query_);
        }
        info_.enabledExtensionCount=uint32_t(names_.size());
        info_.ppEnabledExtensionNames=names_.data();
        return nullptr;
    }
    const VkDeviceCreateInfo& info()const{return info_;}

private:
    // The bit this request needs in a structure, null when it needs none.
    static VkBool32* feature(VkBaseInStructure* s){
        switch(s->sType){
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR:
            return &reinterpret_cast<VkPhysicalDeviceAccelerationStructureFeaturesKHR*>(s)->accelerationStructure;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR:
            return &reinterpret_cast<VkPhysicalDeviceRayQueryFeaturesKHR*>(s)->rayQuery;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES:
            return &reinterpret_cast<VkPhysicalDeviceBufferDeviceAddressFeatures*>(s)->bufferDeviceAddress;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:
            return &reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(s)->bufferDeviceAddress;
        default:return nullptr;
        }
    }
    void enable(const char* name){
        if(std::none_of(names_.begin(),names_.end(),[&](const char* n){return !std::strcmp(n,name);}))names_.push_back(name);
    }
    template<class Feature> void prepend(Feature& node){node.pNext=const_cast<void*>(info_.pNext);info_.pNext=&node;}

    VkDeviceCreateInfo info_{};
    std::vector<const char*> names_;
    std::vector<std::unique_ptr<std::max_align_t[]>> copies_;
    VkPhysicalDeviceBufferDeviceAddressFeatures address_{};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR index_{};
    VkPhysicalDeviceRayQueryFeaturesKHR query_{};
};

struct RayQueryCreate {VkResult result;bool enabled;VkResult refused;};   // refused: why the first attempt was retried

// `create` is called as create(info,out). A null `optional` goes straight to the base request.
template<class Create>
inline RayQueryCreate createRayQueryDevice(const VkDeviceCreateInfo& base,const VkDeviceCreateInfo* optional,VkDevice* out,Create&& create){
    if(!optional)return {create(&base,out),false,VK_SUCCESS};
    // Each layer below moves the link on, and the loader passes its own device in through *out. A retry needs both back.
    std::vector<std::pair<VkLayerDeviceCreateInfo*,VkLayerDeviceLink*>> links;
    for(auto* s=static_cast<const VkBaseInStructure*>(base.pNext);s;s=s->pNext){
        if(s->sType!=VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO)continue;
        auto* node=reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<VkBaseInStructure*>(s));
        if(node->function==VK_LAYER_LINK_INFO)links.emplace_back(node,node->u.pLayerInfo);
    }
    const VkDevice entry=*out;
    const VkResult first=create(optional,out);
    if(first!=VK_ERROR_FEATURE_NOT_PRESENT&&first!=VK_ERROR_EXTENSION_NOT_PRESENT)return {first,first==VK_SUCCESS,VK_SUCCESS};
    for(const auto& [node,info]:links)node->u.pLayerInfo=info;
    *out=entry;
    return {create(&base,out),false,first};
}

#if defined(_M_X64)||defined(__x86_64__)
#define NL_STATIC_WORLD_FUNCS(X) X(CmdCopyBuffer) X(FlushMappedMemoryRanges)
#else
#define NL_STATIC_WORLD_FUNCS(X)
#endif
#define NL_RAY_QUERY_FUNCS(X) NL_STATIC_WORLD_FUNCS(X) X(CreateAccelerationStructureKHR) X(DestroyAccelerationStructureKHR) \
    X(GetAccelerationStructureBuildSizesKHR) X(GetAccelerationStructureDeviceAddressKHR) \
    X(CmdBuildAccelerationStructuresKHR) X(GetBufferDeviceAddress)

// Per device. Nothing may use the functions unless ready is set.
struct RayQueryDevice {
    bool ready=false;
    uint32_t queueFamily=UINT32_MAX;
    uint64_t maxPrimitives=0;
#if defined(_M_X64)||defined(__x86_64__)
    uint64_t maxGeometry=0,maxInstance=0;
    VkPhysicalDeviceLimits limits{};
    bool supportsProbeSolve()const{
        return ready&&probeSolveLimitsMet(limits);
    }
#endif
    uint32_t scratchAlignment=0;
#define NL_RAY_QUERY_MEMBER(name) PFN_vk##name name=nullptr;
    NL_RAY_QUERY_FUNCS(NL_RAY_QUERY_MEMBER)
#undef NL_RAY_QUERY_MEMBER

    // Null when every function resolved. A missing one leaves the device without ray queries.
    template<class Resolve> const char* load(const RayQuerySupport& support,Resolve&& resolve){
        const char* missing=nullptr;
#define NL_RAY_QUERY_LOAD(name) name=reinterpret_cast<PFN_vk##name>(resolve("vk" #name));if(!name&&!missing)missing="vk" #name;
        NL_RAY_QUERY_FUNCS(NL_RAY_QUERY_LOAD)
#undef NL_RAY_QUERY_LOAD
        if(missing){*this={};return missing;}
        queueFamily=support.queueFamily;
        maxPrimitives=support.maxPrimitive;
#if defined(_M_X64)||defined(__x86_64__)
        limits=support.limits;
        maxGeometry=support.maxGeometry;
        maxInstance=support.maxInstance;
#endif
        scratchAlignment=support.scratchAlignment;
        ready=true;
        return nullptr;
    }
};
}
