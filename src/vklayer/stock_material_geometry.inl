// Only forward typed, matched varyings. The generated pair uses the same
// control and evaluation bodies as the source-linked Vulkan client.
struct StockPatchPrograms {
    unsigned kind,mask;
    const uint32_t* control;
    size_t controlBytes;
    const uint32_t* evaluation;
    size_t evaluationBytes;
};
#include "stock_patch_programs.h"

struct StockPatchPlan {
    const StockPatchPrograms* program=nullptr;
    nlvk::stock_material::Geometry geometry;
    bool dynamicTopology=false;
};

StockPatchPlan stockPatchPlan(Device* dev,const ModuleClass& pixel,const VkGraphicsPipelineCreateInfo& info){
    const auto kind=pixel.material.kind;
    if(!pixel.varyings||!(stockGeometryKinds&(1u<<kind))||!info.pInputAssemblyState||info.pInputAssemblyState->pNext||
       info.pInputAssemblyState->primitiveRestartEnable||info.pTessellationState)return {};
    bool dynamic=false;
    if(const auto* d=info.pDynamicState){
        if(d->pNext||d->dynamicStateCount>16)return {};
        for(unsigned i=0;i<d->dynamicStateCount;++i)dynamic|=d->pDynamicStates[i]==VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY;
    }
    if(dynamic?!dev->CmdSetPrimitiveTopology&&!dev->CmdSetPrimitiveTopologyEXT:
       info.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)return {};
    const nlvk::actor_spirv::Module stock(pixel.words->data(),pixel.words->size());
    const unsigned inputs=nlvk::stock_material::varyings(stock,nlvk::actor_spirv::Input);
    if(!inputs||(inputs&pixel.varyings)!=inputs)return {};
    const auto geometry=nlvk::stock_material::geometry(nlvk::stock_texture_spirv::analyze(stock),pixel.material,inputs);
    if(!geometry)return {};
    for(const auto& program:stockPatches)
        if(program.kind==kind&&program.mask==inputs)return {&program,geometry,dynamic};
    return {};
}

VkPipeline stockPatchPipeline(Device* dev,const StockPatchPlan& plan,const VkGraphicsPipelineCreateInfo& original){
    using Geometry=nlvk::stock_material::Geometry;
    constexpr VkSpecializationMapEntry entries[]={
        {0,offsetof(Geometry,mask),4},{1,offsetof(Geometry,layers),4},{2,offsetof(Geometry,blendBank),4},
        {3,offsetof(Geometry,uvRoutes),4},{4,offsetof(Geometry,terrain),4}};
    const VkSpecializationInfo constants={5,entries,sizeof(Geometry),&plan.geometry};
    auto info=original;
    VkPipelineShaderStageCreateInfo stages[4]={original.pStages[0],original.pStages[1]};
    VkPipelineTessellationStateCreateInfo tess{VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO};
    tess.patchControlPoints=3;
    auto assembly=*info.pInputAssemblyState;
    assembly.topology=VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    info.pInputAssemblyState=&assembly;info.pTessellationState=&tess;
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkDynamicState states[16];
    if(plan.dynamicTopology){
        for(unsigned i=0;i<original.pDynamicState->dynamicStateCount;++i){
            const auto s=original.pDynamicState->pDynamicStates[i];
            if(s!=VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY)states[dynamic.dynamicStateCount++]=s;
        }
        dynamic.pDynamicStates=states;
        info.pDynamicState=dynamic.dynamicStateCount?&dynamic:nullptr;
    }
    const auto add=[&](unsigned index,VkShaderStageFlagBits stage,const uint32_t* words,size_t size){
        auto& s=stages[index];s.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.stage=stage;s.pName="main";
        if(index==3)s.pSpecializationInfo=&constants;
        VkShaderModuleCreateInfo module{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module.pCode=words;module.codeSize=size;
        return dev->CreateShaderModule(dev->handle,&module,nullptr,&s.module)==VK_SUCCESS;
    };
    VkPipeline pipeline=VK_NULL_HANDLE;
    const auto& p=*plan.program;
    if(add(2,VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,p.control,p.controlBytes)){
        if(add(3,VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,p.evaluation,p.evaluationBytes)){
            info.stageCount=4;info.pStages=stages;
            if(dev->createNorthlightPipeline(info,&pipeline)!=VK_SUCCESS&&pipeline){
                dev->DestroyPipeline(dev->handle,pipeline,nullptr);pipeline=VK_NULL_HANDLE;
            }
            dev->DestroyShaderModule(dev->handle,stages[3].module,nullptr);
        }
        dev->DestroyShaderModule(dev->handle,stages[2].module,nullptr);
    }
    return pipeline;
}
