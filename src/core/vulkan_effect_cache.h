#pragma once
#include <windows.h>
#include <vulkan/vulkan.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace NorthlightVulkanCache {
// Device-owned Vulkan pipeline cache. The byte stream belongs to the ICD.
constexpr size_t MaxPipelineCacheBytes=32*1024*1024;
template<class Api,class Log>
void open(const Api& api,VkDevice device,VkPipelineCache& cache,std::filesystem::path& path,
          const VkPhysicalDeviceProperties& properties,const std::filesystem::path& root,
          const char* signature,Log logf){
    if(!api.CreatePipelineCache||!api.GetPipelineCacheData||!api.DestroyPipelineCache)return;
    try{
        std::string uuid;
        const char hex[]="0123456789abcdef";
        for(uint8_t byte:properties.pipelineCacheUUID){uuid+=hex[byte>>4];uuid+=hex[byte&15];}
        const auto directory=root/L"shader-cache";
        std::error_code ec;
        std::filesystem::create_directories(directory,ec);
        path=directory/("vulkan-"+std::string(signature)+"-"+uuid+"-"
            +std::to_string(properties.driverVersion)+".bin");
        std::vector<char> initial;
        std::ifstream file(path,std::ios::binary|std::ios::ate);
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
        VkResult hr=api.CreatePipelineCache(device,&info,nullptr,&cache);
        if(hr!=VK_SUCCESS&&!initial.empty()){
            initial.clear();info.initialDataSize=0;info.pInitialData=nullptr;
            hr=api.CreatePipelineCache(device,&info,nullptr,&cache);
        }
        if(hr!=VK_SUCCESS)cache=VK_NULL_HANDLE;
        logf("SHADER_WARMUP Vulkan cache signature=%.16s bytes=%zu status=%d",signature,initial.size(),int(hr));
    }catch(const std::exception& e){logf("SHADER_WARMUP Vulkan cache unavailable: %s",e.what());}
}

template<class Api,class Log>
void save(const Api& api,VkDevice device,VkPipelineCache cache,const std::filesystem::path& path,Log logf){
    if(!cache)return;
    try{
        size_t bytes=0;
        if(!path.empty()&&api.GetPipelineCacheData(device,cache,&bytes,nullptr)==VK_SUCCESS&&
           bytes>sizeof(VkPipelineCacheHeaderVersionOne)&&bytes<=MaxPipelineCacheBytes){
            std::vector<char> data(bytes);
            if(api.GetPipelineCacheData(device,cache,&bytes,data.data())==VK_SUCCESS){
                auto staging=path;
                staging+=L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L".tmp";
                std::ofstream file(staging,std::ios::binary|std::ios::trunc);
                file.write(data.data(),std::streamsize(bytes));file.close();
                if(file&&MoveFileExW(staging.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))
                    logf("SHADER_WARMUP Vulkan cache saved bytes=%zu",bytes);
                else {std::error_code ec;std::filesystem::remove(staging,ec);}
            }
        }
    }catch(const std::exception& e){logf("SHADER_WARMUP Vulkan cache write failed: %s",e.what());}
}
}
