#pragma once
#include <cstdint>
#include <vulkan/vulkan.h>

namespace nlvk {
// Position attribute layout parsed from a pipeline's vertex input state, shared by light_probe.inl and menu_geometry.inl.
struct PositionInput {
    int32_t offset=-1;
    uint32_t stride=0,binding=0;
    VkFormat format=VK_FORMAT_UNDEFINED;
    bool oneBinding=false;
};

inline bool hasDynamicState(const VkPipelineDynamicStateCreateInfo* dyn,VkDynamicState state){
    if(!dyn||!dyn->pDynamicStates)return false;
    for(uint32_t i=0;i<dyn->dynamicStateCount;++i)if(dyn->pDynamicStates[i]==state)return true;
    return false;
}

inline PositionInput positionInput(const VkPipelineVertexInputStateCreateInfo* vi,const VkPipelineDynamicStateCreateInfo* dyn=nullptr){
    PositionInput out;
    if(hasDynamicState(dyn,VK_DYNAMIC_STATE_VERTEX_INPUT_EXT)||hasDynamicState(dyn,VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE))return out;
    if(!vi||!vi->vertexAttributeDescriptionCount||!vi->pVertexAttributeDescriptions)return out;
    out.oneBinding=vi->vertexAttributeDescriptionCount>=3;
    const uint32_t firstBinding=vi->pVertexAttributeDescriptions[0].binding;
    uint32_t posBinding=firstBinding;
    for(uint32_t i=0;i<vi->vertexAttributeDescriptionCount;++i){
        const auto& at=vi->pVertexAttributeDescriptions[i];
        if(at.binding!=firstBinding||at.binding>=4)out.oneBinding=false;
        if(at.location==0&&at.offset<=uint32_t(INT32_MAX)&&(at.format==VK_FORMAT_R32G32B32_SFLOAT||at.format==VK_FORMAT_R32G32B32A32_SFLOAT)){
            out.offset=int32_t(at.offset);
            out.format=at.format;
            posBinding=at.binding;
        }
    }
    out.binding=posBinding;
    for(uint32_t i=0;vi->pVertexBindingDescriptions&&i<vi->vertexBindingDescriptionCount;++i){
        const auto& b=vi->pVertexBindingDescriptions[i];
        if(b.binding==out.binding){
            if(b.inputRate==VK_VERTEX_INPUT_RATE_VERTEX)out.stride=b.stride;
            break;
        }
    }
    return out;
}
}
