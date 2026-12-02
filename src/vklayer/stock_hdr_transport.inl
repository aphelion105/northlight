// Experimental presentation transport for the verified stock executable.
constexpr uint64_t StockPresentVertexHash=UINT64_C(0x40d5b5fba32db104);
constexpr uint64_t StockPresentFragmentHash=UINT64_C(0x808d6cada5389117);

bool stockHdrTransportImage(){
    static const bool verified=[] {
        const auto& image=NorthlightX64World::verifiedImage();
        if(!image.vulkanDeviceVtable)return false;
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if(!NorthlightX64World::read(image.world.base,dos)||
           !NorthlightX64World::read(image.world.base+dos.e_lfanew,nt)||
           nt.FileHeader.TimeDateStamp!=0x6b0dd6ba||nt.OptionalHeader.SizeOfImage!=0x21a7000)return false;
        constexpr uintptr_t vertexRva=0xdf1f70,fragmentRva=0xdf2400;
        unsigned char vertex[1164],fragment[2068];
        return image.readOnly.contains(vertexRva,sizeof vertex)&&image.readOnly.contains(fragmentRva,sizeof fragment)&&
            NorthlightX64World::read(image.world.base+vertexRva,vertex,sizeof vertex)&&
            NorthlightX64World::read(image.world.base+fragmentRva,fragment,sizeof fragment)&&
            fnv(vertex,sizeof vertex)==StockPresentVertexHash&&fnv(fragment,sizeof fragment)==StockPresentFragmentHash;
    }();
    return verified;
}

bool stockScrgbRequested(){
    static const bool enabled=[] {
        const char* setting=getenv("NORTHLIGHT_VKLAYER_EXPERIMENTAL_SCRGB");
        return setting&&strcmp(setting,"1")==0&&stockHdrTransportImage();
    }();
    return enabled;
}

bool stockScrgbApp(const VkApplicationInfo* app){
    return stockScrgbRequested()&&app&&app->pApplicationName&&app->pEngineName&&
        strcmp(app->pApplicationName,"World of Warcraft 3.3.5a (12340)")==0&&
        strcmp(app->pEngineName,"wowdecomp / CGxDeviceVulkan")==0;
}

int stockUiStudyMode(){
    static const int mode=[] {
        const char* setting=getenv("NORTHLIGHT_VKLAYER_EXPERIMENTAL_PRE_UI");
        if(!setting||!stockHdrTransportImage())return 0;
        return strcmp(setting,"visible")==0?1:strcmp(setting,"hidden")==0?2:0;
    }();
    return mode;
}

bool stockColorSpaceAvailable(PFN_vkGetInstanceProcAddr next){
    const auto enumerate=reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        next(VK_NULL_HANDLE,"vkEnumerateInstanceExtensionProperties"));
    if(!enumerate)return false;
    uint32_t count=0;
    if(enumerate(nullptr,&count,nullptr)!=VK_SUCCESS||!count||count>1024)return false;
    std::vector<VkExtensionProperties> extensions(count);
    if(enumerate(nullptr,&count,extensions.data())!=VK_SUCCESS)return false;
    return std::any_of(extensions.begin(),extensions.begin()+count,[](const VkExtensionProperties& entry){
        return strcmp(entry.extensionName,VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)==0;
    });
}

bool useStockScrgb(Device* dev,const VkSwapchainCreateInfoKHR& info){
    if(!dev->stockScrgb||!dev->swapchainColorSpace||!dev->getSurfaceFormats||!dev->getSwapchainImages||
       info.pNext||info.flags||info.imageFormat!=VK_FORMAT_B8G8R8A8_UNORM||
       info.imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR||info.imageArrayLayers!=1||
       info.imageUsage!=(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT)||
       info.imageSharingMode!=VK_SHARING_MODE_EXCLUSIVE)return false;
    uint32_t count=0;
    if(dev->getSurfaceFormats(dev->physical,info.surface,&count,nullptr)!=VK_SUCCESS||!count||count>256)return false;
    std::vector<VkSurfaceFormatKHR> formats(count);
    if(dev->getSurfaceFormats(dev->physical,info.surface,&count,formats.data())!=VK_SUCCESS)return false;
    return std::any_of(formats.begin(),formats.begin()+count,[](const VkSurfaceFormatKHR& format){
        return format.format==VK_FORMAT_R16G16B16A16_SFLOAT&&format.colorSpace==VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT;
    });
}

bool stockPresentPass(const VkRenderPassCreateInfo& info){
    if(info.pNext||info.flags||info.attachmentCount!=1||info.subpassCount!=1)return false;
    const auto& colour=info.pAttachments[0];
    const auto& subpass=info.pSubpasses[0];
    return !colour.flags&&colour.format==VK_FORMAT_B8G8R8A8_UNORM&&colour.samples==VK_SAMPLE_COUNT_1_BIT&&
        colour.loadOp==VK_ATTACHMENT_LOAD_OP_DONT_CARE&&colour.storeOp==VK_ATTACHMENT_STORE_OP_STORE&&
        colour.initialLayout==VK_IMAGE_LAYOUT_UNDEFINED&&colour.finalLayout==VK_IMAGE_LAYOUT_PRESENT_SRC_KHR&&
        !subpass.flags&&subpass.pipelineBindPoint==VK_PIPELINE_BIND_POINT_GRAPHICS&&subpass.colorAttachmentCount==1&&
        subpass.pColorAttachments[0].attachment==0&&subpass.pColorAttachments[0].layout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL&&
        !subpass.pDepthStencilAttachment&&!subpass.pResolveAttachments&&!subpass.inputAttachmentCount&&!subpass.preserveAttachmentCount;
}

int stockPresentFragment(Device* dev,const VkGraphicsPipelineCreateInfo& info){
    if(info.pNext||info.flags||info.subpass||info.stageCount!=2||info.pDepthStencilState||
       !info.pColorBlendState||info.pColorBlendState->attachmentCount!=1||info.pColorBlendState->pAttachments[0].blendEnable||
       !info.pInputAssemblyState||info.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)return -1;
    std::lock_guard<std::mutex> guard(objectLock);
    if(!dev->stockScrgbPasses.count(info.renderPass))return -1;
    int fragment=-1;
    for(unsigned i=0;i<2;++i){
        const auto& stage=info.pStages[i];
        const auto module=dev->moduleClasses.find(stage.module);
        if(stage.flags||stage.pNext||stage.pSpecializationInfo||!stage.pName||strcmp(stage.pName,"main")||
           module==dev->moduleClasses.end())return -1;
        if(stage.stage==VK_SHADER_STAGE_VERTEX_BIT&&module->second.hash==StockPresentVertexHash)continue;
        if(stage.stage==VK_SHADER_STAGE_FRAGMENT_BIT&&module->second.hash==StockPresentFragmentHash){
            fragment=int(i);
            continue;
        }
        return -1;
    }
    return fragment;
}
