void openNorthlightPipelineCache(Device* dev,const VkPhysicalDeviceProperties& properties){
    NorthlightVulkanCache::open(*dev,dev->handle,dev->northlightPipelineCache,dev->northlightPipelinePath,
                                properties,settingsRoot(),PipelineCacheSignature,[](const char* format,auto... args){logf(format,args...);});
}
void saveNorthlightPipelineCache(Device* dev){
    NorthlightVulkanCache::save(*dev,dev->handle,dev->northlightPipelineCache,dev->northlightPipelinePath,[](const char* format,auto... args){logf(format,args...);});
}
void closeNorthlightPipelineCache(Device* dev){
    if(!dev->northlightPipelineCache)return;
    saveNorthlightPipelineCache(dev);
    dev->DestroyPipelineCache(dev->handle,dev->northlightPipelineCache,nullptr);
}
