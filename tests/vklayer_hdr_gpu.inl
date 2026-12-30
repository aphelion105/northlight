// Offscreen HDR boundary proof. Native water also uses its fullscreen pipeline, bindings and FP16 readback.
struct StockHdrFixture {
    enum Target { Linear, Graded, Interface, Present, Additive, TargetCount };
    enum Draw { Decode, Emission, Grade, Copy, Transmission, Ui, Panel, Composite, AddLight, OverLight, TintLight, DrawCount };
    struct Image {
        VkImage image{};
        VkImageView view{};
        VkDeviceMemory memory{};
        VkFramebuffer framebuffer{};
    } targets[TargetCount];
    struct Buffer { VkBuffer buffer{}; VkDeviceMemory memory{}; };

    VkDevice device{};
    VkRenderPass fp16{}, bgra{}, dual{}, hdr10{};
    VkFramebuffer dualFrame{};
    bool split = false;
    VkRenderPass targetPass(unsigned target) const {
        if (target == Present && hdr10) return hdr10;
        return target == Interface && mode != LegacyLayer ? bgra : fp16;
    }
    VkSampler sampler{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[4]{};
    VkPipelineLayout layout{};
    VkPipeline pipelines[DrawCount]{};
    Buffer uniforms[4]{}, readback;
    struct Quad { float rect[4], colour[4], depth; };
    enum Mode { NativeUi, LegacyLayer, StockResolve, StockWorld, StockMenu } mode = NativeUi;

    int buffer(Buffer& out, VkDeviceSize size, VkBufferUsageFlags usage, const void* data = nullptr) const {
        const VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, size, usage};
        VKCHECK(vkCreateBuffer(device, &info, nullptr, &out.buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device, out.buffer, &req);
        const auto type = memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == ~0u) FAIL("HDR fixture needs mapped buffer memory");
        const VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, req.size, type};
        VKCHECK(vkAllocateMemory(device, &alloc, nullptr, &out.memory));
        VKCHECK(vkBindBufferMemory(device, out.buffer, out.memory, 0));
        if (data) {
            void* mapped;
            VKCHECK(vkMapMemory(device, out.memory, 0, size, 0, &mapped));
            std::memcpy(mapped, data, size_t(size));
            vkUnmapMemory(device, out.memory);
        }
        return 0;
    }

    int renderPass(VkRenderPass& pass, VkFormat format, bool pair = false) const {
        const VkAttachmentDescription colour{0, format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkAttachmentDescription attachments[] = {colour, colour};
        if (pair) attachments[0].loadOp = attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        const VkAttachmentReference refs[] = {{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                              {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = pair ? 2 : 1;
        sub.pColorAttachments = refs;
        const VkSubpassDependency visible{0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0};
        const VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, sub.colorAttachmentCount, attachments,
                                          1, &sub, 1, &visible};
        VKCHECK(vkCreateRenderPass(device, &info, nullptr, &pass));
        return 0;
    }

    int shader(const char* directory, const char* name, VkShaderModule& out) const {
        const auto path = std::string(directory) + "\\" + name;
        FILE* file = std::fopen(path.c_str(), "rb");
        if (!file) FAIL("missing HDR fixture shader %s", name);
        std::vector<uint32_t> words;
        for (uint32_t word; std::fread(&word, sizeof word, 1, file) == 1;) words.push_back(word);
        std::fclose(file);
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = words.size() * sizeof(uint32_t);
        info.pCode = words.data();
        VKCHECK(vkCreateShaderModule(device, &info, nullptr, &out));
        return 0;
    }

    int pipeline(Draw draw, const char* directory, const char* fragment, bool geometry,
                 VkRenderPass pass, VkPipelineColorBlendAttachmentState blend) {
        VkShaderModule vertex = VK_NULL_HANDLE, pixel = VK_NULL_HANDLE;
        if (shader(directory, geometry ? "quad.vert.spv" : "hdr_fullscreen.vert.spv", vertex)) return 1;
        if (shader(directory, fragment, pixel)) {
            vkDestroyShaderModule(device, vertex, nullptr);
            return 1;
        }
        const VkPipelineShaderStageCreateInfo stages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "main"},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, pixel, "main"},
        };
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        const VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            nullptr, 0, geometry ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        const VkViewport viewport{0, 0, float(W), float(H), 0, 1};
        const VkRect2D area{{0, 0}, {W, H}};
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        vp.pViewports = &viewport;
        vp.pScissors = &area;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        const VkPipelineColorBlendAttachmentState blends[] = {blend, blend};
        cb.attachmentCount = pass == dual ? 2 : 1;
        cb.pAttachments = blends;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount = 2; info.pStages = stages; info.pVertexInputState = &vi; info.pInputAssemblyState = &ia;
        info.pViewportState = &vp; info.pRasterizationState = &rs; info.pMultisampleState = &ms;
        info.pColorBlendState = &cb; info.layout = layout; info.renderPass = pass;
        const auto result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines[draw]);
        vkDestroyShaderModule(device, pixel, nullptr);
        vkDestroyShaderModule(device, vertex, nullptr);
        VKCHECK(result);
        return 0;
    }

    template<class MakeImage>
    int createTarget(unsigned i, MakeImage image) {
        auto& target = targets[i];
        const auto format = i == Present && hdr10 ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 :
                            i == Interface && mode != LegacyLayer ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R16G16B16A16_SFLOAT;
        if (!image(format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                   target.image, target.view, target.memory)) FAIL("fullscreen fixture image");
        const VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
            targetPass(i), 1, &target.view, W, H, 1};
        VKCHECK(vkCreateFramebuffer(device, &info, nullptr, &target.framebuffer));
        return 0;
    }

    // Both clients use sampled images starting at zero and the same register buffer at binding 16.
    int createBindings(unsigned sampled, unsigned count) {
        if (sampled > 16 || count > std::size(sets)) FAIL("invalid fullscreen fixture bindings");
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VKCHECK(vkCreateSampler(device, &si, nullptr, &sampler));

        VkDescriptorSetLayoutBinding entries[17]{};
        for (unsigned i = 0; i < sampled; ++i)
            entries[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        entries[sampled] = {16, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        const VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, sampled + 1, entries};
        VKCHECK(vkCreateDescriptorSetLayout(device, &li, nullptr, &bindings));
        const VkDescriptorPoolSize counts[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampled * count},
                                               {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
        const VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, count, 2, counts};
        VKCHECK(vkCreateDescriptorPool(device, &pi, nullptr, &pool));
        const VkDescriptorSetLayout layouts[] = {bindings, bindings, bindings, bindings};
        const VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, count, layouts};
        VKCHECK(vkAllocateDescriptorSets(device, &ai, sets));
        constexpr auto both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        const VkPushConstantRange range{both, 0, sizeof(Quad)};
        const VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0,
                                            1, &bindings, 1, &range};
        VKCHECK(vkCreatePipelineLayout(device, &pl, nullptr, &layout));
        return 0;
    }

    template<size_t N>
    void bindInputs(unsigned i, const VkImageView (&views)[N]) const {
        static_assert(N <= 16);
        const VkDescriptorBufferInfo uniform{uniforms[i].buffer, 0, 256 * 4 * sizeof(float)};
        VkDescriptorImageInfo textures[N];
        VkWriteDescriptorSet writes[N + 1];
        for (unsigned j = 0; j < N; ++j) {
            textures[j] = {sampler, views[j], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[j] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], j, 0, 1,
                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &textures[j], nullptr, nullptr};
        }
        writes[N] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets[i], 16, 0, 1,
                     VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniform, nullptr};
        vkUpdateDescriptorSets(device, N + 1, writes, 0, nullptr);
    }

    template<class MakeImage>
    int create(VkDevice vk, const char* directory, VkImageView stock, MakeImage image, const char* reference) {
        device = vk;
        if (renderPass(fp16, VK_FORMAT_R16G16B16A16_SFLOAT) || renderPass(bgra, VK_FORMAT_B8G8R8A8_UNORM)) return 1;
        if (std::strstr(reference, "-pq") && renderPass(hdr10, VK_FORMAT_A2B10G10R10_UNORM_PACK32)) return 1;
        split = !std::strcmp(reference, "legacy-emission");
        if (split || !std::strcmp(reference, "legacy")) mode = LegacyLayer;
        for (unsigned i = 0; i < TargetCount; ++i)
            if (createTarget(i, image)) return 1;
        // Stock resolve declares sky emission, sky layers and scene depth
        // even in profiles that do not sample those inputs at runtime.
        constexpr unsigned sampled = 8;
        if (createBindings(sampled, 4)) return 1;

        if (!std::strcmp(reference, "stock-resolve")) mode = StockResolve;
        if (!std::strcmp(reference, "stock-world") || !std::strcmp(reference, "stock-world-pq")) mode = StockWorld;
        if (!std::strcmp(reference, "stock-menu") || !std::strcmp(reference, "stock-menu-pq")) mode = StockMenu;
        VkImageView views[4][sampled];
        for (auto& row : views) std::fill_n(row, sampled, stock);
        views[1][0] = targets[Linear].view;
        views[3][0] = targets[Graded].view;
        views[3][2] = targets[Interface].view;
        if (mode == StockResolve) {
            views[2][1] = targets[Linear].view;
            views[3][3] = targets[Additive].view;
        }
        if (mode == LegacyLayer) {
            views[2][0] = targets[Linear].view;
            views[3][0] = targets[Linear].view;
            views[3][1] = targets[Interface].view;
        } else if (mode != NativeUi) {
            views[3][0] = targets[Interface].view;
            views[3][1] = mode == StockResolve ? targets[Linear].view : stock;
            views[3][2] = targets[Graded].view;
        }
        if (split) {
            views[3][0] = targets[Interface].view;
            views[3][1] = targets[Additive].view;
            if (renderPass(dual, VK_FORMAT_R16G16B16A16_SFLOAT, true)) return 1;
            const VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0,
                                               dual, 2, views[3], W, H, 1};
            VKCHECK(vkCreateFramebuffer(device, &info, nullptr, &dualFrame));
        }
        for (unsigned i = 0; i < 4; ++i) {
            float rows[256][4]{};
            if (i == 1) {
                const float worldWhite = !std::strcmp(reference, "world") ? 3.f : 2.f;
                NorthlightHdrPipeline::presentation({}, {1000.f, worldWhite * NorthlightHdrPipeline::ScRgbWhite, 80.f, false},
                                                    false, false, {}, W, H, rows);
            }
            if (i == 3) {
                if (mode == NativeUi) rows[0][0] = !std::strcmp(reference, "ui") ? 2.f : 1.f;
                else if (mode == StockResolve) rows[0][0] = rows[0][1] = rows[0][2] = 1.f; // Restore HDR behind a name mask.
                else if (mode != LegacyLayer) {
                    rows[0][0] = 2.5f;
                    rows[0][1] = mode == StockWorld ? 1.f : 0.f;
                    rows[0][2] = hdr10 ? 1.f : 0.f;
                    if (hdr10) {
                        rows[0][3] = 2.f;
                        rows[1][2] = 16.f; rows[1][3] = 8.f;
                        std::fill_n(rows[2], 3, 1.f); // 80 nits
                        rows[3][0] = 8.f; rows[3][2] = 16.f; rows[3][3] = 8.f;
                        std::fill_n(rows[4], 3, 12.5f); // 1000 nits over the first patch
                    }
                }
            }
            if (buffer(uniforms[i], sizeof rows, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, rows)) return 1;
            // Match stockhdr::Passes::resolve when the optional sky is absent.
            std::fill(views[i] + 5, views[i] + sampled, views[i][0]);
            bindInputs(i, views[i]);
        }
        const VkPipelineColorBlendAttachmentState replace{VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO,
            VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xf};
        const VkPipelineColorBlendAttachmentState emission{VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE,
            VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
        auto transmission = replace;
        transmission.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
        const VkPipelineColorBlendAttachmentState ui{VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_OP_ADD, 0xf};
        if (split) {
            auto add = emission, tint = emission, over = ui;
            add.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            tint.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            tint.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            over.colorWriteMask = 7;
            return pipeline(AddLight, directory, "hdr_layer.frag.spv", true, dual, add) ||
                   pipeline(OverLight, directory, "hdr_layer.frag.spv", true, dual, over) ||
                   pipeline(TintLight, directory, "hdr_layer.frag.spv", true, dual, tint) ||
                   pipeline(Composite, directory, "hdr_legacy_emission.frag.spv", false, fp16, replace) ||
                   buffer(readback, W * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        }
        const auto layerPass = mode == LegacyLayer ? fp16 : bgra;
        const char* proxy = mode == LegacyLayer ? "hdr_legacy_prepare.frag.spv" :
                            mode == StockResolve ? "stock_hdr_resolve.frag.spv" : "hdr_copy.frag.spv";
        const char* output = mode == NativeUi ? "hdr_composite.frag.spv" :
                             mode == LegacyLayer ? "hdr_legacy.frag.spv" :
                             mode == StockResolve ? "stock_hdr_resolve.frag.spv" : "stock_hdr_output.frag.spv";
        return pipeline(Decode, directory, "hdr_decode.frag.spv", false, fp16, replace) ||
               pipeline(Emission, directory, "quad.frag.spv", true, fp16, emission) ||
               pipeline(Grade, directory, "hdr_grade.frag.spv", false, fp16, replace) ||
               pipeline(Copy, directory, proxy, false, layerPass, replace) ||
               (mode == NativeUi && pipeline(Transmission, directory, "hdr_transmission.frag.spv", false, bgra, transmission)) ||
               pipeline(Ui, directory, "quad.frag.spv", true, bgra, mode == NativeUi ? ui : replace) ||
               pipeline(Panel, directory, "quad.frag.spv", true, layerPass, ui) ||
               pipeline(Composite, directory, output, false, targetPass(Present), replace) ||
               buffer(readback, W * H * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    }

    void begin(VkCommandBuffer cb, Target target) const {
        const VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
            targetPass(target), targets[target].framebuffer, {{0, 0}, {W, H}}, 0, nullptr};
        vkCmdBeginRenderPass(cb, &pass, VK_SUBPASS_CONTENTS_INLINE);
    }

    void fullscreen(VkCommandBuffer cb, Draw draw, unsigned set) const {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[draw]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[set], 0, nullptr);
        vkCmdDraw(cb, 3, 1, 0, 0);
    }

    void geometry(VkCommandBuffer cb, Draw draw, const Quad& quad) const {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[draw]);
        vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof quad, &quad);
        vkCmdDraw(cb, 4, 1, 0, 0);
    }

    void recordLegacyEmission(VkCommandBuffer cb) const {
        VkClearValue clears[2]{};
        clears[0].color = {{3.f, 1.f, .25f, .375f}};
        const VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr,
            dual, dualFrame, {{0, 0}, {W, H}}, 2, clears};
        vkCmdBeginRenderPass(cb, &pass, VK_SUBPASS_CONTENTS_INLINE);
        // From left to right: direct, two half-strength draws, alpha over,
        // black modulation before a dim spark, and an untouched control.
        geometry(cb, AddLight, {{-1, -1, -.6f, 1}, {1, 1, 1, 1}, .5f});
        for (int i = 0; i < 2; ++i)
            geometry(cb, AddLight, {{-.6f, -1, -.2f, 1}, {1, 1, 1, .5f}, .5f});
        geometry(cb, AddLight, {{-.2f, -1, .6f, 1}, {1, 1, 1, 1}, .5f});
        geometry(cb, OverLight, {{-.2f, -1, .2f, 1}, {0, 0, 0, .5f}, .1f});
        geometry(cb, TintLight, {{.2f, -1, .6f, 1}, {0, 0, 0, 1}, .9f});
        geometry(cb, AddLight, {{.2f, -1, .6f, 1}, {.5f, .5f, .5f, 1}, .5f});
        vkCmdEndRenderPass(cb);
    }

    void recordWorld(VkCommandBuffer cb) const {
        const VkMemoryBarrier stock{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                    VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 1, &stock, 0, nullptr, 0, nullptr);
        begin(cb, Linear);
        fullscreen(cb, Decode, 0);
        geometry(cb, Emission, {{-.4f, -.6f, .4f, .65f}, {1.8f, .55f, .22f, 0.f}, 0.f});
        vkCmdEndRenderPass(cb);
        begin(cb, Graded);
        if (mode == StockResolve) {
            // Reuse the otherwise idle graded target for the inverse glyph alpha.
            auto mask = [&](uint32_t x, uint32_t width, float keep) {
                VkClearAttachment value{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
                value.clearValue.color.float32[0] = keep;
                const VkClearRect region{{{int32_t(x), 0}, {width, H}}, 0, 1};
                vkCmdClearAttachments(cb, 1, &value, 1, &region);
            };
            mask(0, W, 1.f);
            mask(W*3/10, W/10, 0.f);
            mask(W*6/10, W/10, .5f);
            vkCmdEndRenderPass(cb);
            begin(cb, Additive);
            mask(0, W, 0.f);
            mask(W/10, W/10, 1.f); // One red additive particle.
            mask(W/5, W/12, 2.f); // Two coincident particles.
            mask(W*3/10, W/10, 1.f); // The same contribution under opaque text.
            mask(W*6/10, W/10, 1.f); // And a half-covered stroke.
        } else fullscreen(cb, Grade, 1);
        vkCmdEndRenderPass(cb);
        begin(cb, Interface);
        fullscreen(cb, Copy, 2);
        if (mode == NativeUi) {
            fullscreen(cb, Transmission, 2);
            geometry(cb, Ui, {{-.88f, -.5f, -.55f, .5f}, {1.f, 1.f, 1.f, 1.f}, 0.f});
            geometry(cb, Ui, {{-.2f, -.25f, .20f, .25f}, {1.f, 1.f, 1.f, .5f}, 0.f});
            // Multiplication changes RGB only, even when transmission is 1.
            VkClearAttachment multiply{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
            multiply.clearValue.color.float32[3] = 1.f;
            const VkClearRect stripe{{{int32_t(W*5/8),0},{W/32,H}},0,1};
            vkCmdClearAttachments(cb,1,&multiply,1,&stripe);
            multiply.clearValue.color.float32[1] = 1.f;
            const VkClearRect tint{{{int32_t(W*11/16),0},{W/32,H}},0,1};
            vkCmdClearAttachments(cb,1,&multiply,1,&tint);
        } else if (mode == LegacyLayer) {
            // A translucent material crosses both ordinary and superwhite pixels.
            geometry(cb, Panel, {{-1.f, -1.f, 1.f, 1.f}, {0.f, 0.f, 0.f, .5f}, 0.f});
            // A black modulation and a bright 2x modulation do not write
            // transmission. Neither can be classified as an emitter by RGB.
            VkClearAttachment black{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
            black.clearValue.color.float32[3] = 1.f;
            const VkClearRect stripe{{{int32_t(W/3),0},{W/15,H}},0,1};
            vkCmdClearAttachments(cb,1,&black,1,&stripe);
            VkClearAttachment mod=black;
            mod.clearValue.color.float32[0]=2.f;
            mod.clearValue.color.float32[1]=mod.clearValue.color.float32[2]=1.f;
            const VkClearRect bright{{{int32_t(W/8),0},{W/15,H}},0,1};
            vkCmdClearAttachments(cb,1,&mod,1,&bright);
            // Test an additive core independently of the translucent panel.
            geometry(cb, Emission, {{.5f, -.25f, .8f, .25f}, {1.5f, .5f, .1f, 0.f}, 0.f});
        } else if (mode == StockResolve) {
            // Late SDR attenuation over only the centre of the much larger FP16 emitter.
            geometry(cb, Ui, {{-.2f, -.25f, .20f, .25f}, {.4f, .4f, .4f, .6f}, 0.f});
            // Identical white pixels carry different transmission, independent of destination alpha.
            geometry(cb, Ui, {{-.4f, -.25f, -.2f, .25f}, {1.f, 1.f, 1.f, .6f}, 0.f});
            geometry(cb, Ui, {{.2f, -.25f, .4f, .25f}, {1.f, 1.f, 1.f, .6f}, 0.f});
        } else {
            // The final stock proxy already contains the blended UI. Preserve its own alpha.
            geometry(cb, Ui, {{-.2f, -.25f, .20f, .25f}, {1.f, .2f, .6f, .6f}, 0.f});
        }
        if (mode == NativeUi || mode == StockWorld || mode == StockMenu)
            geometry(cb, Panel, {{-.38f, -.25f, -.22f, .25f}, {0.f, 0.f, 0.f, .5f}, 0.f});
        vkCmdEndRenderPass(cb);
    }

    void record(VkCommandBuffer cb) const {
        if (split) recordLegacyEmission(cb);
        else recordWorld(cb);
        begin(cb, Present);
        fullscreen(cb, Composite, 3);
        vkCmdEndRenderPass(cb);
        copyToReadback(cb);
    }

    void copyToReadback(VkCommandBuffer cb) const {
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkImageMemoryBarrier copy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, targets[Present].image, range};
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &copy);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {W, H, 1};
        vkCmdCopyImageToBuffer(cb, targets[Present].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buffer, 1, &region);
    }

    int save(const char* output) const {
        const std::string path = std::string(output) + (hdr10 ? ".pq10" : ".fp16");
        const size_t bytes = W * H * (hdr10 ? 4 : 8);
        void* mapped;
        VKCHECK(vkMapMemory(device, readback.memory, 0, W * H * 8, 0, &mapped));
        FILE* file = std::fopen(path.c_str(), "wb");
        const size_t written = file ? std::fwrite(mapped, 1, bytes, file) : 0;
        if (file) std::fclose(file);
        vkUnmapMemory(device, readback.memory);
        if (written != bytes) FAIL("cannot write %s", path.c_str());
        return 0;
    }

    ~StockHdrFixture() {
        if (!device) return;
        vkDestroyFramebuffer(device, dualFrame, nullptr);
        vkDestroyRenderPass(device, dual, nullptr);
        for (auto pipeline : pipelines) vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorPool(device, pool, nullptr);
        vkDestroyDescriptorSetLayout(device, bindings, nullptr);
        vkDestroySampler(device, sampler, nullptr);
        for (auto& target : targets) {
            vkDestroyFramebuffer(device, target.framebuffer, nullptr);
            vkDestroyImageView(device, target.view, nullptr);
            vkDestroyImage(device, target.image, nullptr);
            vkFreeMemory(device, target.memory, nullptr);
        }
        vkDestroyRenderPass(device, hdr10, nullptr);
        vkDestroyRenderPass(device, bgra, nullptr);
        vkDestroyRenderPass(device, fp16, nullptr);
        for (auto& uniform : uniforms) {
            vkDestroyBuffer(device, uniform.buffer, nullptr);
            vkFreeMemory(device, uniform.memory, nullptr);
        }
        vkDestroyBuffer(device, readback.buffer, nullptr);
        vkFreeMemory(device, readback.memory, nullptr);
    }
};
