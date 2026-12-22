#pragma once

#include <cstdint>
#include <cstring>
#include <vulkan/vulkan.h>

namespace nlvk {
// The blend (2 alpha, 3 additive, 4 modulate, 5 mod2x) of a pipeline the layer may fold spell fog into, or 0. This is
// the pipeline-state half of admission; the draw class (nlvk::spellFogClassBit) and the fragment module decide the rest.
inline unsigned spellFogBlendState(const VkGraphicsPipelineCreateInfo& pipeline) {
    if (pipeline.pNext || !pipeline.renderPass || pipeline.subpass != 0 ||
        pipeline.stageCount != 2 || !pipeline.pStages ||
        (pipeline.flags & (VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | VK_PIPELINE_CREATE_DERIVATIVE_BIT)) ||
        !pipeline.pMultisampleState || pipeline.pMultisampleState->rasterizationSamples != VK_SAMPLE_COUNT_1_BIT)
        return 0;
    for (unsigned i = 0; i < pipeline.stageCount; ++i) {
        const auto& stage = pipeline.pStages[i];
        if (stage.pNext || stage.pSpecializationInfo || !stage.pName || std::strcmp(stage.pName, "main")) return 0;
    }
    if (const auto* dynamic = pipeline.pDynamicState) {
        if (dynamic->dynamicStateCount && !dynamic->pDynamicStates) return 0;
        for (unsigned i = 0; i < dynamic->dynamicStateCount; ++i) {
            const auto state = dynamic->pDynamicStates[i];
            if (state != VK_DYNAMIC_STATE_VIEWPORT && state != VK_DYNAMIC_STATE_SCISSOR &&
                state != VK_DYNAMIC_STATE_DEPTH_BIAS && state != VK_DYNAMIC_STATE_BLEND_CONSTANTS &&
                state != VK_DYNAMIC_STATE_CULL_MODE && state != VK_DYNAMIC_STATE_FRONT_FACE &&
                state != VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY) return 0;
        }
    }
    const auto* depth = pipeline.pDepthStencilState;
    const auto* blend = pipeline.pColorBlendState;
    if (!depth || !depth->depthTestEnable || depth->depthWriteEnable || depth->stencilTestEnable ||
        depth->depthCompareOp != VK_COMPARE_OP_LESS_OR_EQUAL || !blend || blend->logicOpEnable ||
        blend->attachmentCount != 1 || !blend->pAttachments) return 0;
    const auto& channel = blend->pAttachments[0];
    if(!channel.blendEnable||channel.colorWriteMask!=0xf||channel.colorBlendOp!=VK_BLEND_OP_ADD||
       channel.alphaBlendOp!=VK_BLEND_OP_ADD||channel.srcAlphaBlendFactor!=channel.srcColorBlendFactor||
       channel.dstAlphaBlendFactor!=channel.dstColorBlendFactor)return 0;
    const auto src=channel.srcColorBlendFactor,dst=channel.dstColorBlendFactor;
    // The stock pipeline uses the same Gx blend values as Native SpellFog.glsl.
    if(src==VK_BLEND_FACTOR_SRC_ALPHA&&dst==VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)return 2;
    if(src==VK_BLEND_FACTOR_SRC_ALPHA&&dst==VK_BLEND_FACTOR_ONE)return 3;
    if(src==VK_BLEND_FACTOR_DST_COLOR&&dst==VK_BLEND_FACTOR_ZERO)return 4;
    if(src==VK_BLEND_FACTOR_DST_COLOR&&dst==VK_BLEND_FACTOR_SRC_COLOR)return 5;
    return 0;
}
} // namespace nlvk
