#pragma once

#include <cstdint>
#include <cstring>
#include <vulkan/vulkan.h>

namespace nlvk {
// Stock CDiffuse_T1 and Combiners_Mod:0/4. These exact builds provide the same
// colour, texture coordinate, fog and flat draw-index inputs to the fragment.
constexpr uint64_t SpellAdditiveVertex = 0x320cdaac2ab7b205ull;
constexpr uint64_t SpellAdditiveFragment = 0xc9cc426dc6d7b5ebull;

inline bool spellFogAdditiveVertex(uint64_t hash){
    switch(hash){
    case SpellAdditiveVertex:       // CDiffuse_T1:1
    case 0x703673aee3f06971ull:     // CDiffuse_T1:0 (+11 aliases)
    case 0x2475f8f9dd981449ull:     // CDiffuse_T1:5
    case 0x717f4402fec52333ull:     // CDiffuse_T1:7
    case 0x387c90592db8ed81ull:     // CDiffuse_T1:9
        return true;
    }
    return false;
}

inline unsigned spellFogBlend(const VkGraphicsPipelineCreateInfo& pipeline,uint64_t vertex,uint64_t fragment) {
    if (!spellFogAdditiveVertex(vertex) || fragment != SpellAdditiveFragment ||
        pipeline.pNext || !pipeline.renderPass || pipeline.subpass != 0 ||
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
                state != VK_DYNAMIC_STATE_DEPTH_BIAS && state != VK_DYNAMIC_STATE_BLEND_CONSTANTS) return 0;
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
