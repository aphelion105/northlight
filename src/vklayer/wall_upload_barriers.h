#pragma once
#include <vulkan/vulkan_core.h>
#include <vector>

namespace nlvk {
// Only uploads and resource reuse acquire an extra reader. A render-pass
// self-dependency can have framebuffer stages on both sides and must retain
// exactly the application's scopes.
template<class Flags>
constexpr Flags wallReaderStages(Flags stages, Flags opposite) {
    constexpr VkPipelineStageFlags2 uploads = VK_PIPELINE_STAGE_2_HOST_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT |
        VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT |
        VK_PIPELINE_STAGE_2_RESOLVE_BIT;
    constexpr VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    return (opposite & uploads) && (stages & readers) ?
        stages | VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT : stages;
}

template<class Barrier>
inline const Barrier* wallUploadBarriers(const Barrier* input, uint32_t count, std::vector<Barrier>& storage) {
    for (uint32_t i = 0; i < count; ++i) {
        const auto src = input[i].srcStageMask, dst = input[i].dstStageMask;
        const auto before = wallReaderStages(src, dst), after = wallReaderStages(dst, src);
        if (before == src && after == dst) continue;
        if (storage.empty()) storage.assign(input, input + count);
        storage[i].srcStageMask = before;
        storage[i].dstStageMask = after;
    }
    return storage.empty() ? input : storage.data();
}

template<class Dispatch>
inline void wallUploadDependency(const VkDependencyInfo& original, Dispatch dispatch) {
    VkDependencyInfo info = original;
    std::vector<VkMemoryBarrier2> memory;
    std::vector<VkBufferMemoryBarrier2> buffers;
    std::vector<VkImageMemoryBarrier2> images;
    info.pMemoryBarriers = wallUploadBarriers(info.pMemoryBarriers, info.memoryBarrierCount, memory);
    info.pBufferMemoryBarriers = wallUploadBarriers(info.pBufferMemoryBarriers, info.bufferMemoryBarrierCount, buffers);
    info.pImageMemoryBarriers = wallUploadBarriers(info.pImageMemoryBarriers, info.imageMemoryBarrierCount, images);
    dispatch(memory.empty() && buffers.empty() && images.empty() ? &original : &info);
}
}
