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

inline PositionInput positionInput(const VkPipelineVertexInputStateCreateInfo* vi){
    PositionInput out;
    if(!vi||!vi->vertexAttributeDescriptionCount||!vi->pVertexAttributeDescriptions)return out;
    out.oneBinding=vi->vertexAttributeDescriptionCount>=3;
    const uint32_t firstBinding=vi->pVertexAttributeDescriptions[0].binding;
    uint32_t posBinding=firstBinding;
    for(uint32_t i=0;i<vi->vertexAttributeDescriptionCount;++i){
        const auto& at=vi->pVertexAttributeDescriptions[i];
        if(at.binding!=firstBinding||at.binding>=4)out.oneBinding=false;
        if(at.location==0&&(at.format==VK_FORMAT_R32G32B32_SFLOAT||at.format==VK_FORMAT_R32G32B32A32_SFLOAT)){
            out.offset=int32_t(at.offset);
            out.format=at.format;
            posBinding=at.binding;
        }
    }
    out.binding=posBinding;
    for(uint32_t i=0;vi->pVertexBindingDescriptions&&i<vi->vertexBindingDescriptionCount;++i){
        if(vi->pVertexBindingDescriptions[i].binding==out.binding){
            out.stride=vi->pVertexBindingDescriptions[i].stride;
            break;
        }
    }
    return out;
}
}
