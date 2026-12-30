// Native water visibility and swash, without the injected layer. Python supplies
// a clear value per descriptor binding and the native register buffer for each draw.
#include <algorithm>
#include <fstream>

namespace NativeWaterTest {
struct Frame {
    uint32_t shore;
    float target[4], texels[16][4], rows[256][4];
};
static_assert(sizeof(Frame) == (1 + 4 + 16 * 4 + 256 * 4) * sizeof(float));

struct Inputs {
    static constexpr unsigned Count = 16;
    VkDevice device;
    StockHdrFixture::Image images[Count]{};
    VkCommandPool pool{};

    void clear(VkCommandBuffer cb, unsigned slot, const float (&rgba)[4]) const {
        const auto image = images[slot].image;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkImageMemoryBarrier write{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, range};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &write);
        VkClearColorValue value{};
        if (slot == 10) value.uint32[0] = uint32_t(rgba[0]); // stencil receiver byte
        else std::copy_n(rgba, 4, value.float32);
        vkCmdClearColorImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
        const VkImageMemoryBarrier read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, range};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &read);
    }

    ~Inputs() {
        vkDestroyCommandPool(device, pool, nullptr);
        for (auto& image : images) {
            vkDestroyImageView(device, image.view, nullptr);
            vkDestroyImage(device, image.image, nullptr);
            vkFreeMemory(device, image.memory, nullptr);
        }
    }
};
}

template<class MakeImage>
int nativeWaterVisibility(VkDevice device, VkQueue queue, unsigned family, MakeImage image,
                          const char* shaders, const char* cases, const char* output) {
    using NativeWaterTest::Inputs;
    using Fixture = StockHdrFixture;
    if (GetModuleHandleA("northlight.vulkan.dll")) FAIL("Native water requires the system loader without Northlight");
    std::ifstream input(cases, std::ios::binary);
    if (!input || !shaders) FAIL("Missing native water fixture inputs");
    NativeWaterTest::Frame frame;
    Fixture render;
    render.device = device;
    VkPipelineColorBlendAttachmentState replace{};
    replace.colorWriteMask = 0xf;
    const auto shoreDir = std::string(shaders) + "\\shore";
    const VkPipelineColorBlendAttachmentState over{VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, 0x7};
    if (render.renderPass(render.fp16, VK_FORMAT_R16G16B16A16_SFLOAT) ||
        render.createTarget(Fixture::Present, image) || render.createBindings(16, 1) ||
        render.pipeline(Fixture::Copy, shaders, "native_water.frag.spv", false, render.fp16, replace) ||
        render.pipeline(Fixture::Composite, shoreDir.c_str(), "native_shore.frag.spv", false, render.fp16, over) ||
        render.buffer(render.uniforms[0], sizeof frame.rows, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) ||
        render.buffer(render.readback, W * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return 1;

    Inputs inputs{device};
    constexpr auto r = VK_FORMAT_R32_SFLOAT, rg = VK_FORMAT_R32G32_SFLOAT, rgba = VK_FORMAT_R32G32B32A32_SFLOAT;
    constexpr VkFormat formats[Inputs::Count] = {rg, rg, rgba, rgba, r, r, r, rg, rgba, r, VK_FORMAT_R8_UINT, r, r, r, rgba, rgba};
    for (unsigned i = 0; i < Inputs::Count; ++i) {
        auto& target = inputs.images[i];
        if (!image(formats[i], VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                   target.image, target.view, target.memory)) FAIL("Native water input %u", i);
    }
    const VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
    VKCHECK(vkCreateCommandPool(device, &pool, nullptr, &inputs.pool));
    VkCommandBuffer cb;
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                            inputs.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VKCHECK(vkAllocateCommandBuffers(device, &alloc, &cb));
    unsigned number = 0;
    while (input.read(reinterpret_cast<char*>(&frame), sizeof frame)) {
        VKCHECK(vkResetCommandPool(device, inputs.pool, 0));
        void* mapped;
        VKCHECK(vkMapMemory(device, render.uniforms[0].memory, 0, sizeof frame.rows, 0, &mapped));
        std::memcpy(mapped, frame.rows, sizeof frame.rows);
        vkUnmapMemory(device, render.uniforms[0].memory);
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VKCHECK(vkBeginCommandBuffer(cb, &begin));
        VkImageView views[Inputs::Count];
        std::fill_n(views, Inputs::Count, inputs.images[0].view);
        auto bind = [&](unsigned slot) {
            views[slot] = inputs.images[slot].view;
            inputs.clear(cb, slot, frame.texels[slot]);
        };
        if (frame.shore) {
            for (auto slot : {0, 1, 2, 3, 5, 7, 8, 10, 11, 14, 15}) bind(slot);
        } else {
            for (auto slot : {0, 1, 5, 6, 9, 12}) bind(slot);
            if (frame.rows[109][0] > .5f) views[1] = views[0]; // opaque depth while swimming
        }
        render.bindInputs(0, views);
        render.begin(cb, Fixture::Present);
        if (frame.shore) {
            VkClearAttachment background{};
            background.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            std::copy_n(frame.target, 4, background.clearValue.color.float32);
            const VkClearRect full{{{0, 0}, {W, H}}, 0, 1};
            vkCmdClearAttachments(cb, 1, &background, 1, &full);
        }
        render.fullscreen(cb, frame.shore ? Fixture::Composite : Fixture::Copy, 0);
        vkCmdEndRenderPass(cb);
        render.copyToReadback(cb);
        VKCHECK(vkEndCommandBuffer(cb));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cb;
        VKCHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        VKCHECK(vkQueueWaitIdle(queue));
        if (render.save((std::string(output) + std::to_string(number++)).c_str())) return 1;
    }
    if (!number || !input.eof() || input.gcount()) FAIL("Invalid native water test data");
    return 0;
}
