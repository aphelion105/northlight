#pragma once

namespace nlvk {
// hostLock protects both recording ownership and the marker on the submitting queue.
struct SkyReadbackFence {
    enum class Phase { Idle, Unfenced, Pending, Retiring };
    VkFence fence{};
    VkCommandBuffer recordedCb{};
    VkQueue retryQueue{};
    Phase phase=Phase::Idle;

    bool pending() const { return phase!=Phase::Idle; }
};
}
