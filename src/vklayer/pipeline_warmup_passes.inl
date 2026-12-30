// Recipes for standalone full-screen passes with a known layout and formats.
// Variants derived from a stock pipeline use the device cache when that
// pipeline becomes available, including any client-specific specialization.
const NorthlightOverlay::ShaderWarmupProgress* advanceVulkanWarmup(Device* dev,VkFormat format){
    auto& jobs=dev->startupPipelines;
    constexpr auto fp16=VK_FORMAT_R16G16B16A16_SFLOAT;
    constexpr auto rgba=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
    constexpr auto rgb=rgba&~VK_COLOR_COMPONENT_A_BIT;
    const auto now=GetTickCount64();
    if(jobs.empty()&&format!=VK_FORMAT_UNDEFINED){
        const auto add=[&](const char* name,nlvk::MatchedShader shader,VkFormat target,VkColorComponentFlags mask=0xf){
            if(!shader.code)return;
            for(const auto& j:jobs)if(j.pass.code==shader.code&&j.format==target&&j.pass.blend.colorWriteMask==mask)return;
            auto& j=jobs.emplace_back();
            j.format=target;j.pass.name=name;j.pass.code=shader.code;j.pass.bytes=shader.bytes;j.pass.blend.colorWriteMask=mask;
        };
        for(unsigned method=0;method<5;++method){
            for(unsigned quality=0;quality<3;++quality){
                add("ambient occlusion",nlvk::matchedAoKernel(method,quality),fp16);
                add("AO color bounce",nlvk::matchedAoBounceKernel(method,quality),fp16);
            }
            add("actor AO",nlvk::matchedActorKernel(method),fp16);
            add("actor AO color bounce",nlvk::matchedActorBounceKernel(method),fp16);
        }
        add("AO actor prepare",{actor_AOActorPrepare_spv,sizeof actor_AOActorPrepare_spv},fp16);
        add("AO color bounce",nlvk::matchedAo(),fp16);
        add("AO filter",nlvk::matchedAoBlur(),fp16);
        add("AO filter without water",nlvk::matchedAoBlurNoWater(),fp16);
        add("AO composite",nlvk::matchedComposite(),format,rgb);
        add("AO shore composite",nlvk::matchedShoreComposite(),format,rgb);
        add("AO debug",nlvk::matchedDebugView(),format,rgb);
        add("contact bloom",nlvk::matchedContactBloom(),fp16);
        add("wide bloom horizontal",nlvk::matchedHdrBloomWideHorizontal(),fp16);
        add("wide bloom vertical",nlvk::matchedHdrBloomWideVertical(),fp16);
        add("wide bloom resolve",nlvk::matchedHdrBloomWideResolve(),fp16);
        add("wide bloom composite",nlvk::matchedWideBloomComposite(),format,rgb);
        add("bloom composite",{BloomComposite_frag_spv,sizeof BloomComposite_frag_spv},format,rgb);
        add("horizon haze",{HorizonHaze_frag_spv,sizeof HorizonHaze_frag_spv},format,rgb);
        add("atmosphere volume",{AtmosphereVolume_frag_spv,sizeof AtmosphereVolume_frag_spv},fp16);
        add("atmosphere terrain",{AtmosphereVolumeTerrain_frag_spv,sizeof AtmosphereVolumeTerrain_frag_spv},fp16);
        add("atmosphere noise",{AtmosphereVolumeNoise_frag_spv,sizeof AtmosphereVolumeNoise_frag_spv},fp16);
        add("atmosphere terrain noise",{AtmosphereVolumeTerrainNoise_frag_spv,sizeof AtmosphereVolumeTerrainNoise_frag_spv},fp16);
        add("atmosphere clouds",{AtmosphereVolumeClouds_frag_spv,sizeof AtmosphereVolumeClouds_frag_spv},fp16);
        add("atmosphere filter",{AtmosphereCompositeDepthBlur_frag_spv,sizeof AtmosphereCompositeDepthBlur_frag_spv},fp16);
        add("atmosphere composite",{AtmosphereComposite_frag_spv,sizeof AtmosphereComposite_frag_spv},format,rgb);
        add("regional fog",{RegionalFog_frag_spv,sizeof RegionalFog_frag_spv},fp16);
        add("regional fog composite",{RegionalFogComposite_frag_spv,sizeof RegionalFogComposite_frag_spv},format,rgb);
        add("world normals",{world_normals_frag_spv,sizeof world_normals_frag_spv},fp16);
        // World lighting (steps 5-9, 13, 14): the single-target passes. The lighting, WorldGI and MRT temporal entries draw to several
        // targets (or load one), whose render passes this one-format recipe cannot reproduce, so they still build on first use.
        const auto lighting=[](nlvk::WorldLightingShader shader){return nlvk::MatchedShader{shader.code,shader.bytes};};
        add("world distance",lighting(nlvk::worldDistance()),VK_FORMAT_R32_SFLOAT);
        add("removal smooth",lighting(nlvk::removalSmooth()),fp16);
        add("temporal light",lighting(nlvk::temporalLightOnly()),fp16);
        add("fog temporal",lighting(nlvk::fogTemporal()),fp16);
        add("fog temporal keep alpha",lighting(nlvk::fogTemporalKeepAlpha()),fp16);
        add("world composite",lighting(nlvk::worldComposite()),format,rgb);
    }else if(dev->startupCompleted<jobs.size()){
        std::lock_guard<std::mutex> guard(hostLock);
        const bool ready=hostInit(dev);
        const auto deadline=GetTickCount64()+3;
        do{
            const auto& job=jobs[dev->startupCompleted++];
            const auto pass=ready?hostRenderPass(dev,job.format,VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL):VK_NULL_HANDLE;
            if(!pass||!hostPipeline(dev,job.pass,pass,job.format))++dev->startupFailed;
        }while(dev->startupCompleted<jobs.size()&&GetTickCount64()<deadline);
        if(dev->startupCompleted==jobs.size()){
            saveNorthlightPipelineCache(dev);
            dev->startupFinished=GetTickCount64();
            logf("SHADER_WARMUP Vulkan pipelines=%u/%zu failed=%u",dev->startupCompleted-dev->startupFailed,jobs.size(),dev->startupFailed);
        }
    }
    if(jobs.empty()||(dev->startupFinished&&now>=dev->startupFinished&&now-dev->startupFinished>=650))return nullptr;
    auto& progress=dev->startupProgress;
    progress={dev->startupCompleted,unsigned(jobs.size()),dev->startupFailed};
    return &progress;
}
