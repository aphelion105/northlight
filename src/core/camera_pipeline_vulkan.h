#pragma once
#include "camera_fragment_spirv.h"

// Included after the host's Vulkan declarations. The application and
// shadow pipelines always retain access to the unmodified shader module.
namespace NorthlightActorDraw {
template<class Create> VkShaderModule cameraModule(const VkShaderModuleCreateInfo& original,Create create){
    if(!cameraCulling()||original.pNext||original.flags||original.codeSize%4)return VK_NULL_HANDLE;
    const auto code=earlyFragment(original.pCode,original.codeSize/4);
    if(code.empty())return VK_NULL_HANDLE;
    auto info=original;
    info.pCode=code.data();info.codeSize=code.size()*4;
    VkShaderModule out=VK_NULL_HANDLE;
    return create(&info,&out)==VK_SUCCESS?out:VK_NULL_HANDLE;
}

template<class Lookup> bool cameraStages(const VkGraphicsPipelineCreateInfo& c,
        VkPipelineShaderStageCreateInfo (&stages)[2],Lookup lookup){
    if(!cameraCulling()||c.pNext||c.flags||c.stageCount!=2||!c.pStages||!c.renderPass||
       !c.pDepthStencilState||!c.pMultisampleState||c.pMultisampleState->alphaToCoverageEnable||
       c.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT)return false;
    const auto& d=*c.pDepthStencilState;
    const CameraDepth depth{d.depthTestEnable&&d.depthCompareOp!=VK_COMPARE_OP_ALWAYS,
                            d.depthWriteEnable!=0,d.stencilTestEnable!=0,false};
    if(d.pNext||!depth.early(true))return false;
    if(c.pDynamicState){
        for(uint32_t i=0;i<c.pDynamicState->dynamicStateCount;++i)
            switch(c.pDynamicState->pDynamicStates[i]){
            case VK_DYNAMIC_STATE_VIEWPORT:case VK_DYNAMIC_STATE_SCISSOR:
            case VK_DYNAMIC_STATE_DEPTH_BIAS:case VK_DYNAMIC_STATE_BLEND_CONSTANTS:break;
            default:return false;
            }
    }
    const unsigned f=c.pStages[0].stage==VK_SHADER_STAGE_FRAGMENT_BIT?0:1;
    if(c.pStages[f].stage!=VK_SHADER_STAGE_FRAGMENT_BIT||c.pStages[f].pNext||
       c.pStages[1-f].stage!=VK_SHADER_STAGE_VERTEX_BIT)return false;
    const auto module=lookup(c.pStages[f].module);
    if(!module)return false;
    stages[0]=c.pStages[0];stages[1]=c.pStages[1];
    stages[f].module=module;
    return true;
}
}
