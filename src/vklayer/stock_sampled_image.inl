#include "stock_texture_record.h"

// Resolve only a texture stage the stock shader reads. Set 2 holds the
// entire client atlas. A matching image elsewhere in the table proves nothing.
// The caller holds objectLock. A missing record revokes the draw's identity.
VkImage stockSampledImage(Device* dev,const blobshadow::Bind& bound,uint32_t instance,unsigned stage,bool translated){
    if(stage>=4)return VK_NULL_HANDLE;
    const auto& placed=dev->blobShadow.placed;
    const auto image=[&](unsigned set,uint64_t key)->VkImage{
        const auto* slots=&bound.pushed[set];
        if(bound.sets[set]){
            const auto it=placed.find(bound.sets[set]);
            if(it==placed.end())return VK_NULL_HANDLE;
            slots=&it->second;
        }
        const auto entry=slots->find(key);
        return entry==slots->end()||!entry->second?VK_NULL_HANDLE:*entry->second;
    };
    if(instance&&translated){
        const auto set=dev->sets.find(bound.sets[3]);
        if(set==dev->sets.end())return VK_NULL_HANDLE;
        const auto row=std::find_if(set->second.begin(),set->second.end(),[](const auto& b){
            return b.binding==0&&b.type==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        });
        if(row==set->second.end())return VK_NULL_HANDLE;
        const VkDeviceSize at=VkDeviceSize(instance)*160+128;
        if(at>row->range||20>row->range-at||row->offset>UINT64_MAX-at)return VK_NULL_HANDLE;
        const auto buffer=dev->buffers.find(row->buffer);
        if(buffer==dev->buffers.end())return VK_NULL_HANDLE;
        const auto memory=dev->memories.find(buffer->second.memory);
        if(memory==dev->memories.end()||!(memory->second.flags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))return VK_NULL_HANDLE;
        const auto* bytes=bufferBytes(dev,row->buffer,row->offset+at,20);
        if(!bytes)return VK_NULL_HANDLE;
        uint32_t record[5];std::memcpy(record,bytes,sizeof record);
        const uint32_t slot=nlStockTextureIndex(record[stage],record[4],stage);
        if(slot)return image(2,placedKey(0,slot));
    }
    return image(0,placedKey(stage,0));
}

bool particleLightClass(nlvk::DrawClass cls){
    using C=nlvk::DrawClass;
    return cls==C::Particle||cls==C::ParticleUnlit||cls==C::Projected;
}

VkShaderModule particleLightShader(Device* dev,const VkPipelineShaderStageCreateInfo& stage,VkBlendFactor src,unsigned& slots,unsigned& atlasSlots){
    using namespace nlvk::actor_spirv;
    if(stage.stage!=VK_SHADER_STAGE_FRAGMENT_BIT||stage.pNext||stage.pSpecializationInfo)return VK_NULL_HANDLE;
    std::shared_ptr<const std::vector<uint32_t>> words;
    {
        std::lock_guard<std::mutex> g(objectLock);
        const auto cls=dev->moduleClasses.find(stage.module);
        if(cls==dev->moduleClasses.end()||!cls->second.listed)return VK_NULL_HANDLE;
        words=cls->second.words;
        const auto live=dev->dynamicDepth.shaders.find(stage.module);
        if(!words&&live!=dev->dynamicDepth.shaders.end())words=live->second;
    }
    if(!words)return VK_NULL_HANDLE;
    const Module module(words->data(),words->size());
    const auto routes=nlvk::stock_texture_spirv::analyze(module);
    if(routes.direct&routes.translated)return VK_NULL_HANDLE;
    slots=routes.mask()&3u;
    atlasSlots=routes.translated;
    if(!slots)return VK_NULL_HANDLE;
    using Capture=nlvk::model_normal_spirv::Capture;
    const auto code=nlvk::model_normal_spirv::fragment(module,src==VK_BLEND_FACTOR_SRC_ALPHA?
        Capture::EmissionAlpha:Capture::Emission,NorthlightParticleLights::MaxDistance,NorthlightParticleLights::MinEnergy);
    if(code.empty())return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.pCode=code.data();info.codeSize=code.size()*sizeof(uint32_t);
    VkShaderModule shader=VK_NULL_HANDLE;
    return dev->CreateShaderModule(dev->handle,&info,nullptr,&shader)==VK_SUCCESS?shader:VK_NULL_HANDLE;
}

bool particleLightDraw(Device* dev,VkCommandBuffer cb,VkPipeline pipeline,uint32_t instance){
    if(!dev)return false;
    const auto& bound=blobshadow::bind(dev,cb);
    if(bound.cb!=cb||!bound.pipeline)return false;
    std::lock_guard<std::mutex> lock(objectLock);
    const auto& textures=dev->skyTextures;
    const auto pipe=textures.pipelines.find(pipeline);
    if(pipe==textures.pipelines.end()||!pipe->second.particlePipeline)return false;
    for(unsigned stage=0;stage<2;++stage)if(pipe->second.emissionSlots&(1u<<stage)){
        const auto found=textures.images.find(stockSampledImage(dev,bound,instance,stage,(pipe->second.atlasSlots&(1u<<stage))!=0));
        if(found==textures.images.end())continue;
        const auto& img=found->second;
        if(img.emissionHash&&NorthlightEmission::worldGlow(textures.emissionCatalog.identify(
            img.emissionHash,img.emissionWidth,img.emissionHeight,img.emissionFormat)))return true;
    }
    return false;
}
