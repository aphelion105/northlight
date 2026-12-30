#include "ModelDonor.h"
#include "SurfaceDonor.h"
#include "stock_wall_tesc.h"
#include "stock_wall_tese.h"
#include "stock_wmo_diffuseCavity_frag.h"
#include "stock_wmo_diffuseShadowedCavity_frag.h"
#include "stock_terrain_weatherRain_frag.h"
#include "stock_terrain_weatherSnow_frag.h"
#include "stock_terrain_weatherAuto_frag.h"
#include "stock_terrain_weatherRainNoShadow_frag.h"
#include "stock_terrain_weatherSnowNoShadow_frag.h"
#include "stock_terrain_weatherAutoNoShadow_frag.h"
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
#include "stock_wmo_diffuse_frag.h"
#include "stock_wmo_diffuseShadowed_frag.h"
#endif

std::atomic<bool> wmoCavityStartup{false};
std::once_flag stockSurfaceStartupOnce;

struct StockSurfaceProgram {
    const uint32_t* code;
    size_t size;
    const char* shader;
    const char* effect;
    mutable std::atomic<bool> logged{false};
};
const StockSurfaceProgram wmoDiffuse{
    stock_wmo_diffuseCavity_frag_spv,sizeof stock_wmo_diffuseCavity_frag_spv,"MapObjDiffuse:0","WMOCAVITY"};
const StockSurfaceProgram wmoDiffuseShadowed{
    stock_wmo_diffuseShadowedCavity_frag_spv,sizeof stock_wmo_diffuseShadowedCavity_frag_spv,"MapObjDiffuse:3","WMOCAVITY"};
const StockSurfaceProgram terrainRain{
    stock_terrain_weatherRain_frag_spv,sizeof stock_terrain_weatherRain_frag_spv,"Terrain3:18","TERRAINRAIN"};
const StockSurfaceProgram terrainSnow{
    stock_terrain_weatherSnow_frag_spv,sizeof stock_terrain_weatherSnow_frag_spv,"Terrain3:18","TERRAINSNOW"};
const StockSurfaceProgram terrainAuto{
    stock_terrain_weatherAuto_frag_spv,sizeof stock_terrain_weatherAuto_frag_spv,"Terrain3:18","TERRAINWEATHER_AUTO"};
const StockSurfaceProgram terrainRainNoShadow{
    stock_terrain_weatherRainNoShadow_frag_spv,sizeof stock_terrain_weatherRainNoShadow_frag_spv,"Terrain3:18","TERRAINRAIN_NOSHADOW"};
const StockSurfaceProgram terrainSnowNoShadow{
    stock_terrain_weatherSnowNoShadow_frag_spv,sizeof stock_terrain_weatherSnowNoShadow_frag_spv,"Terrain3:18","TERRAINSNOW_NOSHADOW"};
const StockSurfaceProgram terrainAutoNoShadow{
    stock_terrain_weatherAutoNoShadow_frag_spv,sizeof stock_terrain_weatherAutoNoShadow_frag_spv,"Terrain3:18","TERRAINWEATHER_AUTO_NOSHADOW"};

// Match the exact shipped stock programs, including their descriptor ABI.
const StockSurfaceProgram* stockWmoDiffuse(uint64_t hash){
    if(hash==UINT64_C(0x79967e5219581c1b))return &wmoDiffuse;
    if(hash==UINT64_C(0xebb790a845e916a6))return &wmoDiffuseShadowed;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(hash==fnv(stock_wmo_diffuse_frag_spv,sizeof stock_wmo_diffuse_frag_spv))return &wmoDiffuse;
    if(hash==fnv(stock_wmo_diffuseShadowed_frag_spv,sizeof stock_wmo_diffuseShadowed_frag_spv))return &wmoDiffuseShadowed;
#endif
    return nullptr;
}

std::atomic<const StockSurfaceProgram*> terrainWeatherStartup{nullptr};

enum class TerrainWeather { None, Rain, Snow, Auto };
struct TerrainWeatherOptions {TerrainWeather mode=TerrainWeather::None;bool trace=false;};
std::atomic<bool> terrainWeatherTrace{false};
std::atomic<bool> terrainWeatherAuto{false};

std::optional<TerrainWeather> parseTerrainWeather(std::string_view value){
    const auto end=value.find_last_not_of(" \t\r\n");
    if(end==std::string_view::npos)return std::nullopt;
    value=value.substr(0,end+1);
    if(value=="none")return TerrainWeather::None;
    if(value=="rain")return TerrainWeather::Rain;
    if(value=="snow")return TerrainWeather::Snow;
    if(value=="auto")return TerrainWeather::Auto;
    return std::nullopt;
}

void configureTerrainWeatherStartup(TerrainWeatherOptions options){
    const TerrainWeather mode=options.mode;
    const auto* program=mode==TerrainWeather::Rain?&terrainRain:mode==TerrainWeather::Snow?&terrainSnow:nullptr;
    terrainWeatherStartup.store(program,std::memory_order_relaxed);
    terrainWeatherTrace.store(options.trace,std::memory_order_relaxed);
    terrainWeatherAuto.store(mode==TerrainWeather::Auto,std::memory_order_relaxed);
    logf("TERRAINWEATHER startup mode=%s",mode==TerrainWeather::Rain?"rain":mode==TerrainWeather::Snow?"snow":
         mode==TerrainWeather::Auto?"auto":"none");
}

unsigned wallSetIndex(const VkDescriptorSetLayoutCreateInfo& info){
    if(!info.pBindings||info.bindingCount<1||info.bindingCount>2)return 0;
    for(unsigned i=0;i<info.bindingCount;++i){
        const auto& b=info.pBindings[i];
        if(b.binding!=i||b.pImmutableSamplers||b.stageFlags!=(VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT))return 0;
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if(info.bindingCount==1&&!info.flags&&b.descriptorCount==8&&
           b.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&std::getenv("NORTHLIGHT_TEST_WMO_GEOMETRY"))return 2;
#endif
        if(info.bindingCount==1)
            return info.flags==VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT&&
                   b.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER&&b.descriptorCount==65536?2:0;
        if(info.flags||b.descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER||b.descriptorCount!=1)return 0;
    }
    return 3;
}

bool wallStages(uint64_t vertex,uint64_t pixel){
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
    if(std::getenv("NORTHLIGHT_TEST_WMO_GEOMETRY"))return stockWmoDiffuse(pixel)==&wmoDiffuse;
#endif
    // Position, colour 0, texcoord 0, fog and flat draw identity. The
    // shadowed program uses extra varyings and keeps its original path.
    return (vertex==UINT64_C(0xb15522129e523740)||vertex==UINT64_C(0x43cffdfddda48701)||
            vertex==UINT64_C(0x0ed62628137703b6)||vertex==UINT64_C(0xa8f2aa08c0fab025))&&
           (pixel==UINT64_C(0x79967e5219581c1b)||pixel==UINT64_C(0xc27fc7e963dbdcbb));
}

const StockSurfaceProgram* stockSurfaceFragment(Device* dev,const VkGraphicsPipelineCreateInfo& info,
                                               bool cavity,const StockSurfaceProgram* weather,unsigned& fragment,bool* wall=nullptr,
                                               ModuleClass* material=nullptr){
    const auto* blend=info.pColorBlendState;
    const auto* depth=info.pDepthStencilState;
    // Values the client sets while recording are unknown here; the shaders and blend identify the draw without them.
    const auto dynamicDepth=nlvk::dynamicDepthMask(info.pDynamicState);
    const bool blades=material&&grassFadePipeline(info);
    if(info.flags||info.pNext||!info.renderPass||info.subpass||info.stageCount!=2||!info.pStages||
       !depth||(!(dynamicDepth&nlvk::DepthTest)&&!depth->depthTestEnable)||(!blades&&!(dynamicDepth&nlvk::DepthWrite)&&!depth->depthWriteEnable)||
       (!(dynamicDepth&nlvk::StencilTest)&&depth->stencilTestEnable)||
       !blend||blend->logicOpEnable||blend->attachmentCount!=1||!blend->pAttachments||(!blades&&blend->pAttachments[0].blendEnable)||
       !info.pMultisampleState||info.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT||
       info.pMultisampleState->alphaToCoverageEnable||info.pMultisampleState->alphaToOneEnable)return nullptr;
    if(info.pDynamicState)
        for(uint32_t i=0;i<info.pDynamicState->dynamicStateCount;++i)
            switch(info.pDynamicState->pDynamicStates[i]){
                case VK_DYNAMIC_STATE_VIEWPORT:case VK_DYNAMIC_STATE_SCISSOR:
                case VK_DYNAMIC_STATE_CULL_MODE:case VK_DYNAMIC_STATE_FRONT_FACE:
                case VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY:
                case VK_DYNAMIC_STATE_DEPTH_BIAS:case VK_DYNAMIC_STATE_BLEND_CONSTANTS:break;
                default:if(!nlvk::dynamicDepthBit(info.pDynamicState->pDynamicStates[i]))return nullptr;
            }

    std::lock_guard<std::mutex> guard(objectLock);
    const auto pass=dev->passShapes.find(info.renderPass);
    if(pass==dev->passShapes.end()||!pass->second.simple||pass->second.colors.size()!=1||pass->second.depth<0)return nullptr;
    const auto attachment=pass->second.colors.front().attachment;
    if(attachment>=pass->second.attachments.size())return nullptr;
    const auto format=pass->second.attachments[attachment].format;
    if(format!=VK_FORMAT_B8G8R8A8_UNORM&&(!material||format!=VK_FORMAT_R8G8B8A8_UNORM))return nullptr;
    uint64_t vertex=0,pixel=0;
    const ModuleClass* vs=nullptr;
    const ModuleClass* ps=nullptr;
    nlvk::DrawClass vertexClass=nlvk::DrawClass::Unknown,pixelClass=nlvk::DrawClass::Unknown;
    for(unsigned i=0;i<2;++i){
        const auto& stage=info.pStages[i];
        if(stage.flags||stage.pNext||stage.pSpecializationInfo||!stage.pName||std::strcmp(stage.pName,"main"))return nullptr;
        const auto module=dev->moduleClasses.find(stage.module);
        if(module==dev->moduleClasses.end()||!module->second.listed)return nullptr;
        if(stage.stage==VK_SHADER_STAGE_VERTEX_BIT){
            vertex=module->second.hash;
            vertexClass=module->second.value;vs=&module->second;
        }
        if(stage.stage==VK_SHADER_STAGE_FRAGMENT_BIT){
            pixel=module->second.hash;
            pixelClass=module->second.value;ps=&module->second;
            fragment=i;
        }
    }
    if(material&&vs&&ps&&ps->material&&ps->words&&!dynamicDepth&&!depth->depthBoundsTestEnable&&
       (depth->depthCompareOp==VK_COMPARE_OP_LESS_OR_EQUAL||depth->depthCompareOp==VK_COMPARE_OP_LESS)&&
       (blend->pAttachments[0].colorWriteMask&7u)==7u&&info.pRasterizationState&&
       !info.pRasterizationState->rasterizerDiscardEnable&&!info.pRasterizationState->depthBiasEnable){
        using Kind=nlvk::stock_material::Kind;
        using Class=nlvk::DrawClass;
        const auto kind=ps->material.kind;
        if(blades&&kind!=Kind::Grass)return nullptr;
        if((kind==Kind::Wall&&vertexClass==Class::Wmo)||(kind==Kind::Terrain&&vertexClass==Class::Terrain)||
           (kind==Kind::Grass&&vertexClass==Class::Detail)||
           (kind==Kind::Model&&vertexClass==Class::Model&&vs->modelLighting==nlvk::ModelLighting::Lit)){
            *material=*ps;
            material->varyings=dev->wallTessellation&&dev->wallLayouts.count(info.layout)?vs->varyings:0;
            if(kind==Kind::Model)material->material.mask&=vs->diffuseMask;
        }
    }
    if(blades||format!=VK_FORMAT_B8G8R8A8_UNORM)return nullptr;
    if(vertexClass==nlvk::DrawClass::Wmo&&pixelClass==vertexClass){
        const auto* assembly=info.pInputAssemblyState;
        bool dynamicTopology=false;
        if(info.pDynamicState)for(unsigned i=0;i<info.pDynamicState->dynamicStateCount;++i)
            dynamicTopology|=info.pDynamicState->pDynamicStates[i]==VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY;
        if(wall&&wallStartup.strength>0&&dev->wallTessellation&&dev->wallLayouts.count(info.layout)&&
           wallStages(vertex,pixel)&&
           !dynamicTopology&&assembly&&!assembly->pNext&&!assembly->primitiveRestartEnable&&
           assembly->topology==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST&&!info.pTessellationState&&
           !dynamicDepth&&depth->depthCompareOp==VK_COMPARE_OP_LESS_OR_EQUAL)*wall=true;
        if(cavity)return stockWmoDiffuse(pixel);
    }
    if(weather&&vertexClass==nlvk::DrawClass::Terrain&&pixelClass==vertexClass&&
       vertex==UINT64_C(0x7bdaffca14a47772)&&pixel==UINT64_C(0x94336e37840e27e4))return weather;
    return nullptr;
}

bool createWallPipeline(Device* dev,VkPipelineCache cache,const VkGraphicsPipelineCreateInfo& original,
                        const VkAllocationCallbacks* alloc,VkPipeline* out){
    VkPipelineShaderStageCreateInfo stages[4]={original.pStages[0],original.pStages[1]};
    constexpr VkSpecializationMapEntry entries[]={
        {0,offsetof(WallStartup,reach),4},{1,offsetof(WallStartup,detail),4},
        {2,offsetof(WallStartup,strength),4},{3,offsetof(WallStartup,polarity),4},
        {4,offsetof(WallStartup,details),4},{5,offsetof(WallStartup,balance),4}};
    const VkSpecializationInfo constants={6,entries,sizeof(wallStartup),&wallStartup};
    const auto add=[&](unsigned index,VkShaderStageFlagBits stage,const uint32_t* words,size_t size){
        auto& s=stages[index];
        s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.stage=stage;s.pName="main";s.pSpecializationInfo=&constants;
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.pCode=words;module.codeSize=size;
        return dev->CreateShaderModule(dev->handle,&module,nullptr,&s.module)==VK_SUCCESS;
    };
    if(!add(2,VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,stock_wall_tesc_spv,sizeof stock_wall_tesc_spv))return false;
    bool success=false;
    if(add(3,VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,stock_wall_tese_spv,sizeof stock_wall_tese_spv)){
        auto assembly=*original.pInputAssemblyState;
        assembly.topology=VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
        VkPipelineTessellationStateCreateInfo tess{VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO};
        tess.patchControlPoints=3;
        auto info=original;
        info.pInputAssemblyState=&assembly;info.pTessellationState=&tess;
        info.stageCount=4;info.pStages=stages;
        VkPipeline pipeline=VK_NULL_HANDLE;
        const auto result=dev->CreateGraphicsPipelines(dev->handle,cache,1,&info,alloc,&pipeline);
        success=result==VK_SUCCESS&&pipeline;
        if(success){
            *out=pipeline;
            logf("WMO displacement pipeline=%llx",hid(pipeline));
        }else if(pipeline)dev->DestroyPipeline(dev->handle,pipeline,alloc);
        dev->DestroyShaderModule(dev->handle,stages[3].module,nullptr);
    }
    dev->DestroyShaderModule(dev->handle,stages[2].module,nullptr);
    return success;
}

bool createStockSurfaceReplacement(Device* dev,VkPipelineCache cache,const VkGraphicsPipelineCreateInfo& original,
                                   const VkAllocationCallbacks* alloc,VkPipeline* out){
    unsigned fragment=0;
    const bool cavity=wmoCavityStartup.load(std::memory_order_relaxed);
    const auto* weather=terrainWeatherStartup.load(std::memory_order_relaxed);
    bool wall=false;
    const auto* program=cavity||weather||dev->wallTessellation?
        stockSurfaceFragment(dev,original,cavity,weather,fragment,&wall):nullptr;
    if(program){
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.codeSize=program->size;
        module.pCode=program->code;
        VkShaderModule shader=VK_NULL_HANDLE;
        if(dev->CreateShaderModule(dev->handle,&module,nullptr,&shader)==VK_SUCCESS){
            VkPipelineShaderStageCreateInfo stages[2]={original.pStages[0],original.pStages[1]};
            stages[fragment].module=shader;
            VkGraphicsPipelineCreateInfo info=original;
            info.pStages=stages;
            VkPipeline replacement=VK_NULL_HANDLE;
            // Compose the two effects on the same draw. If the device rejects
            // the patch stages, keep the supported fragment replacement.
            const VkResult result=wall&&createWallPipeline(dev,cache,info,alloc,&replacement)
                ?VK_SUCCESS:dev->CreateGraphicsPipelines(dev->handle,cache,1,&info,alloc,&replacement);
            dev->DestroyShaderModule(dev->handle,shader,nullptr);
            if(result==VK_SUCCESS&&replacement){
                *out=replacement;
                if(!program->logged.exchange(true))logf("%s active shader=%s",program->effect,program->shader);
                logf("%s pipeline=%llx shader=%s",program->effect,hid(replacement),program->shader);
                return true;
            }
            if(replacement)dev->DestroyPipeline(dev->handle,replacement,alloc);
            static std::atomic<bool> loggedFailure{false};
            if(!loggedFailure.exchange(true))logf("%s pipeline fallback result=%d",program->effect,int(result));
        }
    }
    return wall&&createWallPipeline(dev,cache,original,alloc,out);
}

VkResult createStockSurfacePipeline(Device* dev,VkPipelineCache cache,uint32_t count,const VkGraphicsPipelineCreateInfo* infos,
                                    const VkAllocationCallbacks* alloc,VkPipeline* out){
    if(count==1&&createStockSurfaceReplacement(dev,cache,*infos,alloc,out))return VK_SUCCESS;
    // The client creates one pipeline per key. Keep original modules in
    // the layer's classification, shadow and mask replay paths.
    VkPipelineShaderStageCreateInfo stages[2];
    if(count==1&&!nlvk::dynamicDepthMask(infos->pDynamicState)&&NorthlightActorDraw::cameraStages(*infos,stages,[&](VkShaderModule ps){
        std::lock_guard<std::mutex> guard(objectLock);
        const auto it=dev->cameraFragments.find(ps);
        return it==dev->cameraFragments.end()?VkShaderModule{}:it->second;
    })){
        auto camera=*infos;camera.pStages=stages;
        if(dev->CreateGraphicsPipelines(dev->handle,cache,1,&camera,alloc,out)==VK_SUCCESS)return VK_SUCCESS;
        if(*out)dev->DestroyPipeline(dev->handle,*out,alloc);
    }
    return dev->CreateGraphicsPipelines(dev->handle,cache,count,infos,alloc,out);
}
