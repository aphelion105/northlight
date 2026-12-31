// What CreateDevice needs to know before it asks for ray queries. NORTHLIGHT_VKLAYER_GI_RAY_QUERY=1 opts in.

nlvk::RayQuerySupport rayQuerySupport(const Instance& inst,VkPhysicalDevice physical,const VkDeviceCreateInfo& info,PFN_vkGetInstanceProcAddr next){
    nlvk::RayQuerySupport s;
    const char* knob=getenv("NORTHLIGHT_VKLAYER_GI_RAY_QUERY");
    s.requested=knob&&!std::strcmp(knob,"1");
    if(!s.requested)return s;
    s.instanceApi=inst.apiVersion;
    VkPhysicalDeviceProperties basic{};
    inst.GetPhysicalDeviceProperties(physical,&basic);
    s.deviceApi=basic.apiVersion;
#if defined(_M_X64)||defined(__x86_64__)
    s.limits=basic.limits;
#endif
    if(s.instanceApi<VK_API_VERSION_1_2||s.deviceApi<VK_API_VERSION_1_2)return s;

    const auto enumerate=reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(next(inst.handle,"vkEnumerateDeviceExtensionProperties"));
    const auto features2=reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(next(inst.handle,"vkGetPhysicalDeviceFeatures2"));
    const auto formats=reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(next(inst.handle,"vkGetPhysicalDeviceFormatProperties"));
    if(!enumerate||!features2||!formats||!inst.GetPhysicalDeviceProperties2)return s;
    uint32_t count=0;
    if(enumerate(physical,nullptr,&count,nullptr)!=VK_SUCCESS)return s;
    std::vector<VkExtensionProperties> extensions(count);
    if(enumerate(physical,nullptr,&count,extensions.data())!=VK_SUCCESS)return s;
    extensions.resize(count);
    const auto has=[&](const char* name){
        return std::any_of(extensions.begin(),extensions.end(),[&](const VkExtensionProperties& e){return !std::strcmp(e.extensionName,name);});
    };
    s.deferredHostExtension=has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    s.accelerationExtension=has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
    s.rayQueryExtension=has(VK_KHR_RAY_QUERY_EXTENSION_NAME);

    VkPhysicalDeviceVulkan12Features v12{};v12.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR index{};index.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    VkPhysicalDeviceRayQueryFeaturesKHR query{};query.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    VkPhysicalDeviceFeatures2 features{};features.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext=&v12;
    if(s.accelerationExtension){index.pNext=features.pNext;features.pNext=&index;}
    if(s.rayQueryExtension){query.pNext=features.pNext;features.pNext=&query;}
    features2(physical,&features);
    s.bufferDeviceAddress=v12.bufferDeviceAddress==VK_TRUE;
    s.accelerationStructure=index.accelerationStructure==VK_TRUE;
    s.rayQuery=query.rayQuery==VK_TRUE;

    VkFormatProperties format{};
    formats(physical,VK_FORMAT_R32G32B32_SFLOAT,&format);
    s.vertexFormat=(format.bufferFeatures&VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR)!=0;
    if(s.accelerationExtension){
        VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{};
        limits.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 properties{};properties.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties.pNext=&limits;
        inst.GetPhysicalDeviceProperties2(physical,&properties);
        s.maxGeometry=limits.maxGeometryCount;s.maxInstance=limits.maxInstanceCount;s.maxPrimitive=limits.maxPrimitiveCount;
        s.stageIndexes=limits.maxPerStageDescriptorAccelerationStructures;
        s.setIndexes=limits.maxDescriptorSetAccelerationStructures;
        s.scratchAlignment=limits.minAccelerationStructureScratchOffsetAlignment;
    }
    uint32_t families=0;
    inst.GetPhysicalDeviceQueueFamilyProperties(physical,&families,nullptr);
    std::vector<VkQueueFamilyProperties> family(families);
    inst.GetPhysicalDeviceQueueFamilyProperties(physical,&families,family.data());
    s.queueFamily=nlvk::rayQueryQueueFamily(info.pQueueCreateInfos,info.queueCreateInfoCount,family.data(),families);
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(const char* fixture=getenv("NORTHLIGHT_TEST_RAY_QUERY");fixture&&!std::strcmp(fixture,"unsupported"))s.rayQuery=false;
#endif
    return s;
}
