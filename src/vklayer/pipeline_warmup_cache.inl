// Device-owned Vulkan pipeline cache. The byte stream belongs to the ICD.
constexpr size_t MaxPipelineCacheBytes=32*1024*1024;
void openNorthlightPipelineCache(Device* dev,const VkPhysicalDeviceProperties& properties){
    if(!dev->CreatePipelineCache||!dev->GetPipelineCacheData||!dev->DestroyPipelineCache)return;
    try{
        std::string uuid;
        const char hex[]="0123456789abcdef";
        for(uint8_t byte:properties.pipelineCacheUUID){uuid+=hex[byte>>4];uuid+=hex[byte&15];}
        const auto directory=settingsRoot()/L"shader-cache";
        std::error_code ec;
        std::filesystem::create_directories(directory,ec);
        dev->northlightPipelinePath=directory/("vulkan-"+std::string(PipelineCacheSignature)+"-"+uuid+"-"
            +std::to_string(properties.driverVersion)+".bin");
        std::vector<char> initial;
        std::ifstream file(dev->northlightPipelinePath,std::ios::binary|std::ios::ate);
        if(file){
            const auto size=file.tellg();
            if(size>=std::streamoff(sizeof(VkPipelineCacheHeaderVersionOne))&&size<=std::streamoff(MaxPipelineCacheBytes)){
                initial.resize(size_t(size));
                file.seekg(0);
                VkPipelineCacheHeaderVersionOne header{};
                if(file.read(initial.data(),std::streamsize(initial.size())))std::memcpy(&header,initial.data(),sizeof header);
                if(header.headerSize!=sizeof header||header.headerVersion!=VK_PIPELINE_CACHE_HEADER_VERSION_ONE||
                   header.vendorID!=properties.vendorID||header.deviceID!=properties.deviceID||
                   std::memcmp(header.pipelineCacheUUID,properties.pipelineCacheUUID,VK_UUID_SIZE))
                    initial.clear();
            }
        }
        VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        info.initialDataSize=initial.size();info.pInitialData=initial.data();
        VkResult hr=dev->CreatePipelineCache(dev->handle,&info,nullptr,&dev->northlightPipelineCache);
        if(hr!=VK_SUCCESS&&!initial.empty()){
            initial.clear();info.initialDataSize=0;info.pInitialData=nullptr;
            hr=dev->CreatePipelineCache(dev->handle,&info,nullptr,&dev->northlightPipelineCache);
        }
        if(hr!=VK_SUCCESS)dev->northlightPipelineCache=VK_NULL_HANDLE;
        logf("SHADER_WARMUP Vulkan cache signature=%.16s bytes=%zu status=%d",PipelineCacheSignature,initial.size(),int(hr));
    }catch(const std::exception& e){logf("SHADER_WARMUP Vulkan cache unavailable: %s",e.what());}
}

void saveNorthlightPipelineCache(Device* dev){
    if(!dev->northlightPipelineCache)return;
    const auto cache=dev->northlightPipelineCache;
    try{
        size_t bytes=0;
        if(!dev->northlightPipelinePath.empty()&&dev->GetPipelineCacheData(dev->handle,cache,&bytes,nullptr)==VK_SUCCESS&&
           bytes>sizeof(VkPipelineCacheHeaderVersionOne)&&bytes<=MaxPipelineCacheBytes){
            std::vector<char> data(bytes);
            if(dev->GetPipelineCacheData(dev->handle,cache,&bytes,data.data())==VK_SUCCESS){
                auto staging=dev->northlightPipelinePath;
                staging+=L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".tmp";
                std::ofstream file(staging,std::ios::binary|std::ios::trunc);
                file.write(data.data(),std::streamsize(bytes));file.close();
                if(file&&MoveFileExW(staging.c_str(),dev->northlightPipelinePath.c_str(),MOVEFILE_REPLACE_EXISTING))
                    logf("SHADER_WARMUP Vulkan cache saved bytes=%zu",bytes);
                else {std::error_code ec;std::filesystem::remove(staging,ec);}
            }
        }
    }catch(const std::exception& e){logf("SHADER_WARMUP Vulkan cache write failed: %s",e.what());}
}
void closeNorthlightPipelineCache(Device* dev){
    if(!dev->northlightPipelineCache)return;
    saveNorthlightPipelineCache(dev);
    dev->DestroyPipelineCache(dev->handle,dev->northlightPipelineCache,nullptr);
}
