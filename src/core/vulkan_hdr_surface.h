#pragma once
#include <vulkan/vulkan_core.h>

// Shared by both Vulkan presenters. Capability applies to an exact advertised
// (format, color space) pair. A packed SDR surface must never receive PQ.
namespace NorthlightVulkanHdr {
inline bool packed(VkFormat format){
    return format==VK_FORMAT_A2B10G10R10_UNORM_PACK32||format==VK_FORMAT_A2R10G10B10_UNORM_PACK32;
}
inline bool hdr10(VkSurfaceFormatKHR surface){
    return packed(surface.format)&&surface.colorSpace==VK_COLOR_SPACE_HDR10_ST2084_EXT;
}
inline bool scRgb(VkSurfaceFormatKHR surface){
    return surface.format==VK_FORMAT_R16G16B16A16_SFLOAT&&surface.colorSpace==VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT;
}
template<class Supported>
inline VkSurfaceFormatKHR select(const VkSurfaceFormatKHR* formats,unsigned count,bool preferHdr10,Supported supported){
    if(preferHdr10){
        for(unsigned i=0;i<count;++i)
            if(hdr10(formats[i])&&supported(formats[i].format))return formats[i];
    }
    for(unsigned i=0;i<count;++i)
        if(scRgb(formats[i])&&supported(formats[i].format))return formats[i];
    return {};
}
}
