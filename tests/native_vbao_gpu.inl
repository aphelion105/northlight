// The linked client writes visibility to alpha after the colour bounce pass.
template<class MakeImage>
int nativeVbao(VkDevice device, VkQueue queue, unsigned family, MakeImage image,
               const char* shaders, const char* fragment, const char* output) {
    using Fixture = StockHdrFixture;
    if (!shaders || GetModuleHandleA("northlight.vulkan.dll")) FAIL("Native VBAO needs the system loader");
    const float rows[256][4] = {
        {1.f / W, 1.f / H, 1.f, 100.f}, {1.1f, 1.96f, 1.f, 0.f},
        {0.f, 2.f, 0.f, 0.f}, {0.f, 1.f, 1.f, 0.f}
    };
    Fixture render;
    render.device = device;
    VkPipelineColorBlendAttachmentState alpha{};
    alpha.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    if (render.renderPass(render.fp16, VK_FORMAT_R16G16B16A16_SFLOAT) ||
        render.createTarget(Fixture::Linear, image) || render.createTarget(Fixture::Present, image) ||
        render.createBindings(2, 1) || render.pipeline(Fixture::Copy, shaders, fragment, false, render.fp16, alpha) ||
        render.buffer(render.uniforms[0], sizeof rows, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, rows) ||
        render.buffer(render.readback, W * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return 1;
    const VkImageView views[]{render.targets[Fixture::Linear].view, render.targets[Fixture::Linear].view};
    render.bindInputs(0, views);
    struct Pool {
        VkDevice device;
        VkCommandPool handle{};
        ~Pool() { vkDestroyCommandPool(device, handle, nullptr); }
    } pool{device};
    const VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
    VKCHECK(vkCreateCommandPool(device, &info, nullptr, &pool.handle));
    const VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr,
                                            pool.handle, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer cb;
    VKCHECK(vkAllocateCommandBuffers(device, &alloc, &cb));
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VKCHECK(vkBeginCommandBuffer(cb, &begin));
    VkClearAttachment clear{};
    clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    const VkClearRect full{{{0, 0}, {W, H}}, 0, 1};
    const VkClearRect groove{{{W / 2 - 6, H / 4}, {12, H / 2}}, 0, 1};
    render.begin(cb, Fixture::Linear);
    clear.clearValue.color.float32[0] = .875f;
    vkCmdClearAttachments(cb, 1, &clear, 1, &full);
    clear.clearValue.color.float32[0] = .890625f;
    vkCmdClearAttachments(cb, 1, &clear, 1, &groove);
    vkCmdEndRenderPass(cb);
    render.begin(cb, Fixture::Present);
    clear.clearValue.color = {{.25f, .5f, .75f, 0.f}};
    vkCmdClearAttachments(cb, 1, &clear, 1, &full);
    render.fullscreen(cb, Fixture::Copy, 0);
    vkCmdEndRenderPass(cb);
    render.copyToReadback(cb);
    VKCHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cb;
    VKCHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    VKCHECK(vkQueueWaitIdle(queue));
    return render.save(output);
}
