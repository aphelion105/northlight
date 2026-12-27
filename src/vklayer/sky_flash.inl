// Sky-band lightning capture into ping-pong 80x45 RGBA8 offscreen targets with async
// readback into NorthlightParticleLights::Sample (plan slice 5, step 8).
// Included right after sky_textures.inl.
#include "../sky/native_sky_flash_sample.h"

namespace {

void skyFreeFlashSlot(Device* dev, SkyFlashSlot& slot) {
    const VkDevice d = dev->handle;
    skyFreeReadbackFence(dev, slot);
    if (slot.mapped) dev->UnmapMemory(d, slot.stagingMemory);
    if (slot.staging) dev->DestroyBuffer(d, slot.staging, nullptr);
    if (slot.stagingMemory) dev->FreeMemory(d, slot.stagingMemory, nullptr);
    if (slot.framebuffer) dev->DestroyFramebuffer(d, slot.framebuffer, nullptr);
    if (slot.view) dev->DestroyImageView(d, slot.view, nullptr);
    if (slot.image) dev->DestroyImage(d, slot.image, nullptr);
    if (slot.imageMemory) dev->FreeMemory(d, slot.imageMemory, nullptr);
    slot = {};
}

bool skyCreateFlashSlot(Device* dev, SkyFlashSlot& slot, VkRenderPass rp) {
    if (slot.framebuffer) return true;
    constexpr uint32_t W = NorthlightNativeSkyFlashSample::Width;
    constexpr uint32_t H = NorthlightNativeSkyFlashSample::Height;
    const VkDevice d = dev->handle;

    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {W, H, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (dev->CreateImage(d, &ii, nullptr, &slot.image) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }
    VkMemoryRequirements ireq{};
    dev->GetImageMemoryRequirements(d, slot.image, &ireq);
    const uint32_t imem = deviceMemoryType(dev, ireq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo iai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    iai.allocationSize = ireq.size;
    iai.memoryTypeIndex = imem;
    if (imem == ~0u ||
        dev->AllocateMemory(d, &iai, nullptr, &slot.imageMemory) != VK_SUCCESS ||
        dev->BindImageMemory(d, slot.image, slot.imageMemory, 0) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = slot.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (dev->CreateImageView(d, &vi, nullptr, &slot.view) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = rp;
    fi.attachmentCount = 1;
    fi.pAttachments = &slot.view;
    fi.width = W;
    fi.height = H;
    fi.layers = 1;
    if (dev->CreateFramebuffer(d, &fi, nullptr, &slot.framebuffer) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }

    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = VkDeviceSize(W) * VkDeviceSize(H) * 4u;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (dev->CreateBuffer(d, &bi, nullptr, &slot.staging) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }
    VkMemoryRequirements breq{};
    dev->GetBufferMemoryRequirements(d, slot.staging, &breq);
    const uint32_t bmem = deviceMemoryType(
        dev, breq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo bai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bai.allocationSize = breq.size;
    bai.memoryTypeIndex = bmem;
    const VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (bmem == ~0u ||
        dev->AllocateMemory(d, &bai, nullptr, &slot.stagingMemory) != VK_SUCCESS ||
        dev->BindBufferMemory(d, slot.staging, slot.stagingMemory, 0) != VK_SUCCESS ||
        dev->MapMemory(d, slot.stagingMemory, 0, VK_WHOLE_SIZE, 0, &slot.mapped) != VK_SUCCESS ||
        dev->CreateFence(d, &fci, nullptr, &slot.fence) != VK_SUCCESS) {
        skyFreeFlashSlot(dev, slot);
        return false;
    }
    return true;
}

} // namespace

void skyFlashFree(Device* dev) {
    for (auto& slot : dev->skyTextures.flashSlots) skyFreeFlashSlot(dev, slot);
}

// Command buffers can be discarded without a submission. Release the
// recording only. Pending copies still belong to their submission fence.
void hostForgetReadbacks(Device* dev, VkCommandPool pool, uint32_t count, const VkCommandBuffer* list) {
    std::vector<VkCommandBuffer> owned;
    if (pool) {
        std::lock_guard<std::mutex> g(replayLock);
        for (const auto& [cb, owner] : dev->waterCommandPools) if (owner == pool) owned.push_back(cb);
        list = owned.data();
        count = uint32_t(owned.size());
    }
    if (!count) return;
    std::lock_guard<std::mutex> g(hostLock);
    const auto forget = [&](VkCommandBuffer& cb) {
        if (cb && std::find(list, list + count, cb) != list + count) cb = VK_NULL_HANDLE;
    };
    for (auto& owner : dev->host.timer.owner) forget(owner);
    for (auto& slot : dev->host.hiddenWater.slots) forget(slot.owner);
    for (auto& slot : dev->skyTextures.flashSlots) forget(slot.recordedCb);
    for (auto& slot : dev->skyTextures.visReadback) forget(slot.recordedCb);
    forget(dev->host.tideglassSky.recording.cb);
    for (auto& grid : dev->host.tideglassRipples.grids) {
        forget(grid.recording.cb);
        for (auto& cb : grid.superseded) forget(cb);
        grid.superseded.erase(std::remove(grid.superseded.begin(), grid.superseded.end(), VkCommandBuffer(VK_NULL_HANDLE)), grid.superseded.end());
    }
}

template <typename HasCommand>
void skyReadbacksOnSubmit(Device* dev, VkQueue queue, const HasCommand& hasCommand, VkResult submitResult) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if (submitResult != VK_SUCCESS) return;
    std::lock_guard<std::mutex> g(hostLock);
    const auto submit = [&](SkyReadback& slot) {
        if (slot.pending || !slot.recordedCb || !slot.fence || !hasCommand(slot.recordedCb)) return;
        slot.recordedCb = VK_NULL_HANDLE;
        if (dev->QueueSubmit(queue, 0, nullptr, slot.fence) == VK_SUCCESS) {
            slot.pending = true;
        }
    };
    for (auto& slot : dev->skyTextures.flashSlots) submit(slot);
    for (auto& slot : dev->skyTextures.visReadback) submit(slot);
}

// Polls both ping-pong 80x45 readback slots without stalling and extracts the peak flash lobe.
// Called at the start of drawWorldEffects before catalogueLamps (does not touch dev->catalogueLamps).
std::optional<NorthlightParticleLights::Sample> pollSkyFlash(Device* dev, uint64_t frameNow) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    std::lock_guard<std::mutex> g(hostLock);
    SkyFlashSlot* latest = nullptr;
    for (auto& slot : dev->skyTextures.flashSlots) {
        if (!skyReadbackReady(dev, slot)) continue;
        if (frameNow >= slot.submittedFrame && frameNow - slot.submittedFrame <= 2 &&
            (!latest || slot.submittedFrame > latest->submittedFrame)) {
            latest = &slot;
        }
    }
    if (!latest || !latest->mapped) return std::nullopt;
    NorthlightParticleLights::Sample sample{};
    if (!NorthlightNativeSkyFlashSample::extract(
            static_cast<const std::uint8_t*>(latest->mapped),
            NorthlightNativeSkyFlashSample::Width,
            NorthlightNativeSkyFlashSample::Height,
            NorthlightNativeSkyFlashSample::Width * 4u,
            false,
            latest->projection,
            sample)) {
        return std::nullopt;
    }
    const unsigned present = unsigned(presents.load(std::memory_order_relaxed));
    if (!dev->skyTextures.flashLogged.exchange(true, std::memory_order_relaxed) ||
        (present && present % 600 == 0 && NorthlightDiagnostics::enabled())) {
        logf("SKYFLASH active frame=%llu rgb=%.3f,%.3f,%.3f",
             (unsigned long long)latest->submittedFrame, sample.rgb[0], sample.rgb[1], sample.rgb[2]);
    }
    return sample;
}

// Replays recorded ReplayMask::SkyFlash draws into an available 80x45 ping-pong slot and
// schedules an async transfer-to-host readback synchronized by a submit-time VkFence.
bool recordSkyFlash(Device* dev, VkCommandBuffer cb, const OpenPass& pass,
                    const nlvk::FrameState& state, uint64_t frameNow) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    bool hasFlash = false;
    {
        std::lock_guard<std::mutex> g(replayLock);
        for (VkCommandBuffer sc : pass.secondaries) {
            const auto it = dev->replayLists.find(sc);
            if (it != dev->replayLists.end() && it->second->active && !it->second->broken &&
                it->second->skyFlashDraws > 0) {
                hasFlash = true;
                break;
            }
        }
    }
    if (!hasFlash) return false;
    const VkRenderPass rp = skyLayersRenderPass(dev);
    if (!rp) return false;

    SkyFlashSlot* slot = nullptr;
    {
        std::lock_guard<std::mutex> g(hostLock);
        for (auto& candidate : dev->skyTextures.flashSlots) {
            if (!candidate.pending && candidate.recordedCb == VK_NULL_HANDLE) {
                slot = &candidate;
                break;
            }
        }
        if (!slot || !skyCreateFlashSlot(dev, *slot, rp)) return false;
        slot->recordedCb = cb;
    }

    constexpr uint32_t W = NorthlightNativeSkyFlashSample::Width;
    constexpr uint32_t H = NorthlightNativeSkyFlashSample::Height;
    {
        HostStage timing(dev, cb, "sky flash",nlvk::Family::Sky);
        VkClearValue clear{};
        clear.color = {{0.f, 0.f, 0.f, 0.f}};
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = rp;
        bi.framebuffer = slot->framebuffer;
        bi.renderArea = {{0, 0}, {W, H}};
        bi.clearValueCount = 1;
        bi.pClearValues = &clear;
        dev->CmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        replayMasks(dev, cb, pass.secondaries, ReplayMask::SkyFlash, W, H);
        dev->CmdEndRenderPass(cb);

        VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toSrc.srcQueueFamilyIndex = toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSrc.image = slot->image;
        toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        toSrc.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        dev->CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                0, 0, nullptr, 0, nullptr, 1, &toSrc);

        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {W, H, 1};
        dev->CmdCopyImageToBuffer(cb, slot->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot->staging, 1, &copy);

        VkMemoryBarrier hostReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        hostReady.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        hostReady.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        dev->CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                0, 1, &hostReady, 0, nullptr, 0, nullptr);
    }

    {
        std::lock_guard<std::mutex> g(hostLock);
        slot->submittedFrame = frameNow;
        slot->projection[0] = state.projection.px;
        slot->projection[1] = state.projection.py;
        slot->projection[2] = 1.f;
    }
    return true;
}
