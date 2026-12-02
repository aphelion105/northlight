using TerrainWeatherRead = NorthlightX64World::StockPrecipitationStatus;

const char* terrainWeatherReadName(TerrainWeatherRead status){
    switch(status){
        case TerrainWeatherRead::Ready:return "ready";
        case TerrainWeatherRead::Image:return "image-unverified";
        case TerrainWeatherRead::Frame:return "frame-closed-or-changed";
        case TerrainWeatherRead::Tick:return "tick-unavailable";
        case TerrainWeatherRead::TickChanged:return "tick-changed";
        case TerrainWeatherRead::World:return "world-unavailable-or-changed";
        case TerrainWeatherRead::Weather:return "weather-unavailable-or-changed";
    }
    return "unknown";
}

TerrainWeatherRead sampleTerrainWeather(NorthlightX64World::StockPrecipitationSample& sample){
    return nlvk::readStockWeather(sample);
}

void trackTerrainWeatherPipeline(Device* dev,VkPipeline pipeline,const VkGraphicsPipelineCreateInfo& info){
    if(!terrainWeatherTrace.load(std::memory_order_relaxed))return;
    unsigned fragment=0;
    // Reuse the production pair's opaque state and exact original shader admission.
    if(stockSurfaceFragment(dev,info,false,&terrainRain,fragment)!=&terrainRain)return;
    std::lock_guard<std::mutex> guard(objectLock);
    dev->terrainWeatherPipelines.insert(pipeline);
}

void recordTerrainWeatherBind(Device* dev,VkCommandBuffer cb,VkPipeline pipeline){
    if(!terrainWeatherTrace.load(std::memory_order_relaxed))return;
    {
        std::lock_guard<std::mutex> guard(objectLock);
        if(!dev->terrainWeatherPipelines.count(pipeline))return;
    }
    NorthlightX64World::StockPrecipitationSample sample;
    const auto status=sampleTerrainWeather(sample);
    std::lock_guard<std::mutex> guard(captureLock);
    const auto found=dev->recordings.find(cb);
    if(found==dev->recordings.end()||!found->second.terrainGeneration)return;
    auto& recording=found->second;
    recording.lines.push_back(fmt("TERRAINWEATHER_BIND generation=%llu pipeline=%llx status=%s serial=%llu tick=%u kind=%s intensity=%.4f raw=%.4f",
        (unsigned long long)recording.terrainGeneration,hid(pipeline),terrainWeatherReadName(status),
        (unsigned long long)sample.frameSerial,sample.updateTick,NorthlightWeather::kindName(sample.kind),sample.intensity,sample.rawIntensity));
    if(status==TerrainWeatherRead::Ready)recording.terrainWeatherBinds.push_back({pipeline,sample});
}

void recordTerrainWeatherWorld(Device* dev,VkCommandBuffer primary,const OpenPass& pass){
    if(!terrainWeatherTrace.load(std::memory_order_relaxed)||!capturing.load(std::memory_order_relaxed)||!pass.legacySecondary)return;
    NorthlightX64World::StockPrecipitationSample current;
    const auto status=sampleTerrainWeather(current);
    std::lock_guard<std::mutex> guard(captureLock);
    const auto target=dev->recordings.find(primary);
    if(target==dev->recordings.end())return;
    for(VkCommandBuffer cb:pass.secondaries){
        const auto found=dev->recordings.find(cb);
        if(found==dev->recordings.end()||found->second.terrainPass!=pass.rp)continue;
        const auto& recording=found->second;
        for(const auto& binding:recording.terrainWeatherBinds){
            const auto& early=binding.sample;
            const char* result=terrainWeatherReadName(status);
            if(status==TerrainWeatherRead::Ready){
                if(early.frameSerial!=current.frameSerial)result="frame-changed";
                else if(early.updateTick!=current.updateTick)result="tick-changed";
                else if(!NorthlightX64World::admitStockPrecipitation(early,current,current.frameSerial))result="sample-changed";
            }
            target->second.lines.push_back(fmt("TERRAINWEATHER_WORLD secondary=%llx generation=%llu pipeline=%llx status=%s serial=%llu tick=%u kind=%s intensity=%.4f",
                hid(cb),(unsigned long long)recording.terrainGeneration,hid(binding.pipeline),result,
                (unsigned long long)early.frameSerial,early.updateTick,NorthlightWeather::kindName(early.kind),early.intensity));
        }
    }
}
