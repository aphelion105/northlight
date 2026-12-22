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

const StockSurfaceProgram* stockSurfaceFragment(Device* dev,const VkGraphicsPipelineCreateInfo& info,
                                               bool cavity,const StockSurfaceProgram* weather,unsigned& fragment){
    const auto* blend=info.pColorBlendState;
    const auto* depth=info.pDepthStencilState;
    // Values the client sets while recording are unknown here; the shaders and blend identify the draw without them.
    const auto dynamicDepth=nlvk::dynamicDepthMask(info.pDynamicState);
    if(info.flags||info.pNext||!info.renderPass||info.subpass||info.stageCount!=2||!info.pStages||
       !depth||(!(dynamicDepth&nlvk::DepthTest)&&!depth->depthTestEnable)||(!(dynamicDepth&nlvk::DepthWrite)&&!depth->depthWriteEnable)||
       (!(dynamicDepth&nlvk::StencilTest)&&depth->stencilTestEnable)||
       !blend||blend->logicOpEnable||blend->attachmentCount!=1||!blend->pAttachments||blend->pAttachments[0].blendEnable||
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
    if(pass->second.attachments[attachment].format!=VK_FORMAT_B8G8R8A8_UNORM)return nullptr;
    uint64_t vertex=0,pixel=0;
    nlvk::DrawClass vertexClass=nlvk::DrawClass::Unknown,pixelClass=nlvk::DrawClass::Unknown;
    for(unsigned i=0;i<2;++i){
        const auto& stage=info.pStages[i];
        if(stage.flags||stage.pNext||stage.pSpecializationInfo||!stage.pName||std::strcmp(stage.pName,"main"))return nullptr;
        const auto module=dev->moduleClasses.find(stage.module);
        if(module==dev->moduleClasses.end()||!module->second.listed)return nullptr;
        if(stage.stage==VK_SHADER_STAGE_VERTEX_BIT){
            vertex=module->second.hash;
            vertexClass=module->second.value;
        }
        if(stage.stage==VK_SHADER_STAGE_FRAGMENT_BIT){
            pixel=module->second.hash;
            pixelClass=module->second.value;
            fragment=i;
        }
    }
    if(cavity&&vertexClass==nlvk::DrawClass::Wmo&&pixelClass==vertexClass)return stockWmoDiffuse(pixel);
    if(weather&&vertexClass==nlvk::DrawClass::Terrain&&pixelClass==vertexClass&&
       vertex==UINT64_C(0x7bdaffca14a47772)&&pixel==UINT64_C(0x94336e37840e27e4))return weather;
    return nullptr;
}

bool createStockSurfaceReplacement(Device* dev,VkPipelineCache cache,const VkGraphicsPipelineCreateInfo& original,
                                   const VkAllocationCallbacks* alloc,VkPipeline* out){
    unsigned fragment=0;
    const bool cavity=wmoCavityStartup.load(std::memory_order_relaxed);
    const auto* weather=terrainWeatherStartup.load(std::memory_order_relaxed);
    const auto* program=cavity||weather?stockSurfaceFragment(dev,original,cavity,weather,fragment):nullptr;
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
            const VkResult result=dev->CreateGraphicsPipelines(dev->handle,cache,1,&info,alloc,&replacement);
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
    return false;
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
