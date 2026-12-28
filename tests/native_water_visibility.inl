// Native WATER_SURFACE_VISIBILITY, without the injected layer. The Python test
// supplies the texture clear values and the register buffer for each draw.
#include <algorithm>
#include <fstream>

namespace NativeWaterTest {
struct Frame {
    float bed, surface, material, world, actor, otherWorld, otherActor;
    float rows[256][4];
};
static_assert(sizeof(Frame) == (7 + 256 * 4) * sizeof(float));

struct Inputs {
    enum Slot { Bed, Liquid, World, Actor, OtherWorld, OtherActor, Count };
    VkDevice device;
    StockHdrFixture::Image images[Count]{};
    VkCommandPool pool{};

    void clear(VkCommandBuffer cb, Slot slot, float x, float y = 0) const {
        const auto image = images[slot].image;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkImageMemoryBarrier write{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, range};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &write);
        const VkClearColorValue value{{x, y, 0, 0}};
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
    if (render.renderPass(render.fp16, VK_FORMAT_R16G16B16A16_SFLOAT) ||
        render.createTarget(Fixture::Present, image) || render.createBindings(16, 1) ||
        render.pipeline(Fixture::Copy, shaders, "native_water.frag.spv", false, render.fp16, replace) ||
        render.buffer(render.uniforms[0], sizeof frame.rows, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) ||
        render.buffer(render.readback, W * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return 1;

    Inputs inputs{device};
    for (unsigned i = 0; i < Inputs::Count; ++i) {
        auto& target = inputs.images[i];
        const auto format = i == Inputs::Liquid ? VK_FORMAT_R32G32_SFLOAT : VK_FORMAT_R32_SFLOAT;
        if (!image(format, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                   target.image, target.view, target.memory)) FAIL("Native water input %u", i);
    }
    const VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
    VKCHECK(vkCreateCommandPool(device, &pool, nullptr, &inputs.pool));
    VkCommandBuffer cb;
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                            inputs.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VKCHECK(vkAllocateCommandBuffers(device, &alloc, &cb));
    VkImageView views[16];
    std::fill_n(views, 16, inputs.images[Inputs::Bed].view);
    views[5] = inputs.images[Inputs::World].view;
    views[6] = inputs.images[Inputs::Actor].view;
    views[9] = inputs.images[Inputs::OtherWorld].view;
    views[12] = inputs.images[Inputs::OtherActor].view;

    unsigned number = 0;
    while (input.read(reinterpret_cast<char*>(&frame), sizeof frame)) {
        VKCHECK(vkResetCommandPool(device, inputs.pool, 0));
        frame.rows[0][0] = 1.f / W;
        frame.rows[0][1] = 1.f / H;
        void* mapped;
        VKCHECK(vkMapMemory(device, render.uniforms[0].memory, 0, sizeof frame.rows, 0, &mapped));
        std::memcpy(mapped, frame.rows, sizeof frame.rows);
        vkUnmapMemory(device, render.uniforms[0].memory);
        // While swimming both bindings sample the opaque depth.
        views[1] = frame.rows[109][0] > .5f ? views[0] : inputs.images[Inputs::Liquid].view;
        render.bindInputs(0, views);
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VKCHECK(vkBeginCommandBuffer(cb, &begin));
        inputs.clear(cb, Inputs::Bed, frame.bed);
        inputs.clear(cb, Inputs::Liquid, frame.surface, frame.material);
        inputs.clear(cb, Inputs::World, frame.world);
        inputs.clear(cb, Inputs::Actor, frame.actor);
        inputs.clear(cb, Inputs::OtherWorld, frame.otherWorld);
        inputs.clear(cb, Inputs::OtherActor, frame.otherActor);
        render.begin(cb, Fixture::Present);
        render.fullscreen(cb, Fixture::Copy, 0);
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
