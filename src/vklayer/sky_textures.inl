// Sky-band texture classification, stock billboard suppression, skyLayers capture,
// Forever sky dome replacement (CelestialSkyPS), and async nativeSkyVisibility readback
// (plan slice 5, step 6). Included after celestial_veil.inl, before drawWorldEffects.
#include "celestial_sky.h"

namespace {

// Lazily loads optional sun.fcm / moon.fcm and northlight-emission.bin once per device. Caller holds objectLock.
void skyEnsureAssetsLocked(Device* dev) {
    auto& st = dev->skyTextures;
    if (st.assetsLoaded) return;
    st.assetsLoaded = true;
    const auto gameRoot = std::filesystem::path(layerDir).parent_path();
    const auto celDir = gameRoot / "world-cache" / "celestial";
    NorthlightCelestialDisc::loadMatch(NorthlightFiles::pathUtf8(celDir / "sun.fcm"), st.sunMatch);
    NorthlightCelestialDisc::loadMatch(NorthlightFiles::pathUtf8(celDir / "moon.fcm"), st.moonMatch);
    if (!st.emissionCatalog.read(gameRoot / "northlight-emission.bin") &&
        !st.emissionMissingLogged.exchange(true, std::memory_order_relaxed)) {
        logf("SKYFLASH emission catalog missing");
    }
}

// Single-attachment R8G8B8A8_UNORM render pass for skyLayers replay (no depth attachment).
VkRenderPass skyLayersRenderPass(Device* dev) {
    {
        std::lock_guard<std::mutex> g(objectLock);
        if (dev->skyTextures.layersPass) return dev->skyTextures.layersPass;
    }
    VkAttachmentDescription color{};
    color.format = VK_FORMAT_R8G8B8A8_UNORM;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = 0;
    dep.dstSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dep.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = 1;
    ci.pAttachments = &color;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 1;
    ci.pDependencies = &dep;
    VkRenderPass rp = VK_NULL_HANDLE;
    if (dev->CreateRenderPass(dev->handle, &ci, nullptr, &rp) != VK_SUCCESS) return VK_NULL_HANDLE;
    std::lock_guard<std::mutex> g(objectLock);
    if (dev->skyTextures.layersPass) {
        dev->DestroyRenderPass(dev->handle, rp, nullptr);
        return dev->skyTextures.layersPass;
    }
    dev->skyTextures.layersPass = rp;
    return rp;
}

// Sky readbacks use host-coherent memory. A marker on the same queue proves
// completion of the copy. Never poll a fence that failed to enter the queue.
bool skyReadbackReady(Device* dev, nlvk::SkyReadbackFence& slot) {
    using Phase = nlvk::SkyReadbackFence::Phase;
    if (slot.phase != Phase::Pending && slot.phase != Phase::Retiring) return false;
    if (dev->WaitForFences(dev->handle, 1, &slot.fence, VK_TRUE, 0) != VK_SUCCESS) return false;
    if (dev->ResetFences(dev->handle, 1, &slot.fence) != VK_SUCCESS) return false;
    const bool deliver = slot.phase == Phase::Pending;
    slot.phase = Phase::Idle;
    return deliver;
}

void skyFreeReadbackFence(Device* dev, nlvk::SkyReadbackFence& slot) {
    if (slot.fence) dev->DestroyFence(dev->handle, slot.fence, nullptr);
}

bool skyCreateVisReadback(Device* dev, SkyVisReadback& slot) {
    if (slot.buffer) return true;
    const VkDevice device = dev->handle;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = 4;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (dev->CreateBuffer(device, &bi, nullptr, &slot.buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    dev->GetBufferMemoryRequirements(device, slot.buffer, &req);
    const uint32_t memType = deviceMemoryType(
        dev, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memType;
    const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (memType == ~0u ||
        dev->AllocateMemory(device, &ai, nullptr, &slot.memory) != VK_SUCCESS ||
        dev->BindBufferMemory(device, slot.buffer, slot.memory, 0) != VK_SUCCESS ||
        dev->MapMemory(device, slot.memory, 0, VK_WHOLE_SIZE, 0, &slot.mapped) != VK_SUCCESS ||
        dev->CreateFence(device, &fi, nullptr, &slot.fence) != VK_SUCCESS) {
        if (slot.mapped) dev->UnmapMemory(device, slot.memory);
        if (slot.buffer) dev->DestroyBuffer(device, slot.buffer, nullptr);
        if (slot.memory) dev->FreeMemory(device, slot.memory, nullptr);
        slot = {};
        return false;
    }
    return true;
}

void skyFreeVisReadback(Device* dev, SkyVisReadback& slot) {
    skyFreeReadbackFence(dev, slot);
    if (slot.mapped) dev->UnmapMemory(dev->handle, slot.memory);
    if (slot.buffer) dev->DestroyBuffer(dev->handle, slot.buffer, nullptr);
    if (slot.memory) dev->FreeMemory(dev->handle, slot.memory, nullptr);
    slot = {};
}

// Re-classifies a tracked SkyImage after either target mip uploads. The caller holds `objects` on objectLock; the match
// against the sun and moon art decodes the texture, so it runs without the lock.
void skyReclassify(Device* dev, VkImage image, std::unique_lock<std::mutex>& objects) {
    auto& images = dev->skyTextures.images;
    auto found = images.find(image);
    if (found == images.end()) return;
    skyEnsureAssetsLocked(dev);
    const SkyTrackedImage img = found->second;
    objects.unlock();
    const auto c = nlvk::skytex::classifyUpload(
        img.skyHash, img.skyFormat, img.skyWidth, img.skyHeight,
        img.skyBytes ? img.skyBytes->data() : nullptr, img.skyBytes ? img.skyBytes->size() : 0,
        &dev->skyTextures.sunMatch, &dev->skyTextures.moonMatch,
        &dev->skyTextures.emissionCatalog,
        img.emissionHash, img.emissionFormat, img.emissionWidth, img.emissionHeight, 0u);
    objects.lock();
    found = images.find(image);
    // An upload of the other mip can finish first; its own call then classifies both.
    if (found == images.end() || found->second.skyHash != img.skyHash || found->second.emissionHash != img.emissionHash) return;
    found->second.tag = c.tag;
    found->second.billboardIdx = c.billboardIndex;
}

} // namespace

// CreateImage hook: records both target mip levels (skyMip <= 128 and emissionMip <= 32).
void skyImageCreated(Device* dev, VkImage image, const VkImageCreateInfo& info) {
    if (!skyFamilyOn() && !lightsFamilyOn() && !stockMaterialsStartup) return;
    std::lock_guard<std::mutex> g(objectLock);
    auto& images = dev->skyTextures.images;
    if (images.erase(image)) dev->skyTextures.starSet = dev->skyTextures.canopySet = VK_NULL_HANDLE;
    unsigned code = 0;
    bool bgra = true;
    if (info.imageType != VK_IMAGE_TYPE_2D || info.arrayLayers != 1 || info.samples != VK_SAMPLE_COUNT_1_BIT ||
        !(info.usage & VK_IMAGE_USAGE_SAMPLED_BIT) || !nlvk::weathertex::formatCode(unsigned(info.format), code, bgra))
        return;
    const int skyMip = nlvk::skytex::pickSkyMip(info.extent.width, info.extent.height, info.mipLevels);
    const int emissionMip = nlvk::skytex::pickEmissionMip(info.extent.width, info.extent.height, info.mipLevels);
    if (skyMip < 0 && emissionMip < 0) return;
    SkyTrackedImage t;
    t.code = code;
    t.bgra = bgra;
    t.skyLevel = skyMip;
    t.emissionLevel = emissionMip;
    if (skyMip >= 0) {
        t.skyWidth = std::max(1u, info.extent.width >> skyMip);
        t.skyHeight = std::max(1u, info.extent.height >> skyMip);
    }
    if (emissionMip >= 0) {
        t.emissionWidth = std::max(1u, info.extent.width >> emissionMip);
        t.emissionHeight = std::max(1u, info.extent.height >> emissionMip);
    }
    images[image] = std::move(t);
}

void skyImageGone(Device* dev, VkImage image) {
    std::lock_guard<std::mutex> g(objectLock);
    if (dev->skyTextures.images.erase(image)) dev->skyTextures.starSet = dev->skyTextures.canopySet = VK_NULL_HANDLE;
}

// CmdCopyBufferToImage hook: hashes staged bytes for both skyMip (<= 128) and emissionMip (<= 32).
void skyUpload(Device* dev, VkBuffer source, VkImage image, uint32_t count, const VkBufferImageCopy* regions) {
    if (!skyFamilyOn() && !lightsFamilyOn() && !stockMaterialsStartup) return;
    std::unique_lock<std::mutex> objects(objectLock);
    auto& images = dev->skyTextures.images;
    bool updated = false;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& r = regions[i];
        // An unreadable or partial replacement revokes the previous emitter identity.
        auto prior=images.find(image);
        if (prior==images.end()) return;
        if (prior->second.canopy && (!r.imageSubresource.mipLevel || int(r.imageSubresource.mipLevel)==prior->second.skyLevel)) {
            prior->second.canopy=false;
            dev->skyTextures.canopySet=VK_NULL_HANDLE;
        }
        if (int(r.imageSubresource.mipLevel)==prior->second.emissionLevel) {
            prior->second.questArt=false;
            prior->second.emissionHash=0;
            prior->second.emissionFormat=0;
            updated=true;
        }
        if (r.imageSubresource.baseArrayLayer || r.imageOffset.x || r.imageOffset.y || r.imageOffset.z ||
            r.imageExtent.depth != 1)
            continue;
        auto found = images.find(image);
        if (found == images.end()) return;
        const auto& img = found->second;
        const int mip = int(r.imageSubresource.mipLevel);
        const uint32_t width = r.imageExtent.width, height = r.imageExtent.height;
        const bool sky = mip == img.skyLevel && width == img.skyWidth && height == img.skyHeight;
        const bool emission = mip == img.emissionLevel && width == img.emissionWidth && height == img.emissionHeight;
        if (!sky && !emission) continue;
        const unsigned code = img.code;
        const bool bgra = img.bgra;
        const size_t need = nlvk::weathertex::levelBytes(code, width, height, r.bufferRowLength);
        const size_t pitch = nlvk::weathertex::rowPitch(code, r.bufferRowLength);
        NorthlightTextureIdentity::Identity id;
        bool leaf=false;
        std::shared_ptr<const std::vector<uint8_t>> packed;
        const bool read = readUpload(objects, dev, source, r.bufferOffset, need, [&](const unsigned char* bytes) {
            id = NorthlightTextureIdentity::identify(bytes, need, code, width, height, bgra, pitch);
            if(stockMaterialsStartup&&sky&&id.format){
                const unsigned rows=code==NorthlightTextureIdentity::A8R8G8B8?height:(height+3)/4;
                leaf=NorthlightTreeCanopy::matches(id.format,width,height,bytes,rows,pitch?pitch:need/rows);
            }
            // Keep packed bytes only for small textures that could match .fcm sun/moon references.
            if (sky && id.format && need <= 128u * 128u * 4u && r.bufferRowLength == 0)
                packed = std::make_shared<const std::vector<uint8_t>>(bytes, bytes + need);
        });
        if (!read || !id.format) continue;
        found = images.find(image);
        if (found == images.end()) return;
        if (sky) {
            dev->skyTextures.starSet = VK_NULL_HANDLE;
            if(leaf){found->second.canopy=true;dev->skyTextures.canopySet=VK_NULL_HANDLE;}
            found->second.skyHash = id.hash;
            found->second.skyFormat = id.format;
            found->second.skyBytes = std::move(packed);
        }
        if (emission) {
            if(stockMaterialsStartup&&id.hash){
                for(const auto& proof:NorthlightQuestMarker::proofs)if(NorthlightQuestMarker::texture(proof,id)){
                    found->second.questArt=true;
                    dev->skyTextures.questArtSeen.store(true,std::memory_order_relaxed);
                    break;
                }
            }
            found->second.emissionHash = id.hash;
            found->second.emissionFormat = id.format;
        }
        updated = true;
    }
    if (updated) skyReclassify(dev, image, objects);
}

// CreateGraphicsPipelines hook: records blend/writeMask/topology and builds skyLayers replay variants
// for depth-write-disabled world-pass pipelines.
void skyPipeline(Device* dev, VkPipeline original, const VkGraphicsPipelineCreateInfo& info, nlvk::DrawClass cls) {
    if (!skyFamilyOn() && !lightsFamilyOn() && !stockMaterialsStartup) return;
    SkyPipelineInfo pi;
    if (info.pInputAssemblyState) pi.topology = info.pInputAssemblyState->topology;
    if (info.pDynamicState) {
        bool hasVp = false, hasSc = false;
        for (uint32_t i = 0; i < info.pDynamicState->dynamicStateCount; ++i) {
            const auto ds = info.pDynamicState->pDynamicStates[i];
            if (ds == VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY) pi.dynamicTopology = true;
            else if (ds == VK_DYNAMIC_STATE_VIEWPORT) hasVp = true;
            else if (ds == VK_DYNAMIC_STATE_SCISSOR) hasSc = true;
        }
        pi.dynamicViewportScissor = hasVp && hasSc;
    }
    if (info.pColorBlendState && info.pColorBlendState->attachmentCount && info.pColorBlendState->pAttachments) {
        const auto& a = info.pColorBlendState->pAttachments[0];
        pi.blendEnable = a.blendEnable != VK_FALSE;
        pi.colorBlendOp = a.colorBlendOp;
        pi.srcColor = a.srcColorBlendFactor;
        pi.dstColor = a.dstColorBlendFactor;
        pi.colorWriteMask = a.colorWriteMask;
    }

    const bool particle=lightsFamilyOn() && particleLightClass(cls);
    if (!particle && !skyFamilyOn()) return;
    bool canClone = false;
    if (info.renderPass && info.subpass == 0 && !(info.flags & VK_PIPELINE_CREATE_LIBRARY_BIT_KHR) &&
        info.pMultisampleState && info.pMultisampleState->rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        info.pColorBlendState && info.pColorBlendState->attachmentCount == 1 && info.pColorBlendState->pAttachments &&
        !info.pColorBlendState->logicOpEnable && (pi.colorWriteMask & 7u) != 0 &&
        !nlvk::dynamicDepthMask(info.pDynamicState) &&
        (!info.pDepthStencilState || !info.pDepthStencilState->depthWriteEnable)) {
        const VkBlendFactor src = pi.blendEnable ? pi.srcColor : VK_BLEND_FACTOR_ONE;
        const VkBlendFactor dst = pi.blendEnable ? pi.dstColor : VK_BLEND_FACTOR_ZERO;
        const VkBlendOp op = pi.blendEnable ? pi.colorBlendOp : VK_BLEND_OP_ADD;
        const bool blendOk = op == VK_BLEND_OP_ADD &&
            (src == VK_BLEND_FACTOR_ONE || src == VK_BLEND_FACTOR_SRC_ALPHA) &&
            (dst == VK_BLEND_FACTOR_ZERO || dst == VK_BLEND_FACTOR_ONE || dst == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
        bool dynOk = true;
        if (info.pDynamicState) {
            for (uint32_t i = 0; i < info.pDynamicState->dynamicStateCount; ++i)
                if (!replayableDynamic(info.pDynamicState->pDynamicStates[i])) dynOk = false;
        }
        if (blendOk && dynOk) {
            std::lock_guard<std::mutex> g(objectLock);
            const auto shape = dev->passShapes.find(info.renderPass);
            if (shape != dev->passShapes.end() && shape->second.simple &&
                shape->second.colors.size() == 1 && shape->second.depth >= 0) {
                canClone = true;
            }
        }
    }

    if (canClone) {
        if (const VkRenderPass rp = skyLayersRenderPass(dev)) {
            const VkBlendFactor src = pi.blendEnable ? pi.srcColor : VK_BLEND_FACTOR_ONE;
            const VkBlendFactor dst = pi.blendEnable ? pi.dstColor : VK_BLEND_FACTOR_ZERO;
            const bool opaque = !pi.blendEnable || (src == VK_BLEND_FACTOR_ONE && dst == VK_BLEND_FACTOR_ZERO);
            auto makeVariant = [&](const VkPipelineColorBlendAttachmentState& att,
                                   const VkPipelineShaderStageCreateInfo* stages=nullptr) -> VkPipeline {
                VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
                blend.attachmentCount = 1;
                blend.pAttachments = &att;
                VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
                depth.depthTestEnable = VK_FALSE;
                depth.depthWriteEnable = VK_FALSE;
                depth.stencilTestEnable = VK_FALSE;
                VkGraphicsPipelineCreateInfo v = info;
                v.pNext = nullptr;
                v.flags &= ~VkPipelineCreateFlags(VK_PIPELINE_CREATE_DERIVATIVE_BIT);
                v.basePipelineHandle = VK_NULL_HANDLE;
                v.basePipelineIndex = -1;
                v.pDepthStencilState = &depth;
                v.pColorBlendState = &blend;
                if(stages)v.pStages=stages;
                v.renderPass = rp;
                v.subpass = 0;
                VkPipeline out = VK_NULL_HANDLE;
                if (dev->createNorthlightPipeline(v, &out) != VK_SUCCESS) return VK_NULL_HANDLE;
                return out;
            };
            // SkyBackground blend: preserve captured RGB and transmission 1 in alpha (for opaque bg before any fg, keep dst.a).
            VkPipelineColorBlendAttachmentState bgAtt{};
            bgAtt.blendEnable = VK_TRUE;
            bgAtt.colorBlendOp = VK_BLEND_OP_ADD;
            bgAtt.srcColorBlendFactor = src;
            bgAtt.dstColorBlendFactor = dst;
            bgAtt.alphaBlendOp = VK_BLEND_OP_ADD;
            bgAtt.srcAlphaBlendFactor = opaque ? VK_BLEND_FACTOR_ZERO
                                               : (dst != VK_BLEND_FACTOR_ONE ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO);
            bgAtt.dstAlphaBlendFactor = opaque ? VK_BLEND_FACTOR_ONE : dst;
            bgAtt.colorWriteMask = 0xf;
            if (particle && pi.dynamicViewportScissor && info.stageCount==2 && !opaque &&
                info.pDepthStencilState && info.pDepthStencilState->depthTestEnable &&
                !info.pDepthStencilState->stencilTestEnable && (pi.colorWriteMask&7u)==7u) {
                VkPipelineShaderStageCreateInfo stages[]={info.pStages[0],info.pStages[1]};
                auto& fragment=stages[stages[0].stage==VK_SHADER_STAGE_FRAGMENT_BIT?0:1];
                if (auto shader=particleLightShader(dev,fragment,src,pi.emissionSlots,pi.atlasSlots)) {
                    VkPipelineColorBlendAttachmentState write{};
                    write.colorWriteMask=0xf;
                    fragment.module=shader;
                    pi.particlePipeline=makeVariant(write,stages);
                    dev->DestroyShaderModule(dev->handle,shader,nullptr);
                }
            }
            if (skyFamilyOn()) pi.bgPipeline = makeVariant(bgAtt);
            // SkyForeground blend (non-additive): multiply both RGB and alpha by dst (1 - src.a or 0).
            if (skyFamilyOn() && dst != VK_BLEND_FACTOR_ONE) {
                pi.fgPipeline = makeVariant(skyTransmissionBlend(dst));
            }
            pi.replayable = (pi.bgPipeline != VK_NULL_HANDLE);
        }
    }

    std::lock_guard<std::mutex> g(objectLock);
    dev->skyTextures.pipelines[original] = pi;
}

void skyPipelineGone(Device* dev, VkPipeline pipeline) {
    VkPipeline bg = VK_NULL_HANDLE, fg = VK_NULL_HANDLE, particle = VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto it = dev->skyTextures.pipelines.find(pipeline);
        if (it == dev->skyTextures.pipelines.end()) return;
        bg = it->second.bgPipeline;
        fg = it->second.fgPipeline;
        particle = it->second.particlePipeline;
        dev->skyTextures.pipelines.erase(it);
    }
    if (bg) dev->DestroyPipeline(dev->handle, bg, nullptr);
    if (fg) dev->DestroyPipeline(dev->handle, fg, nullptr);
    if (particle) dev->DestroyPipeline(dev->handle, particle, nullptr);
}

void skyTexturesFree(Device* dev) {
    std::vector<VkPipeline> toDestroy;
    VkRenderPass rp = VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(objectLock);
        auto& st = dev->skyTextures;
        for (auto& kv : st.pipelines) {
            if (kv.second.bgPipeline) toDestroy.push_back(kv.second.bgPipeline);
            if (kv.second.fgPipeline) toDestroy.push_back(kv.second.fgPipeline);
            if (kv.second.particlePipeline) toDestroy.push_back(kv.second.particlePipeline);
        }
        st.pipelines.clear();
        st.starSet = VK_NULL_HANDLE;
        st.images.clear();
        rp = st.layersPass;
        st.layersPass = VK_NULL_HANDLE;
    }
    skyFlashFree(dev);
    for (VkPipeline p : toDestroy) dev->DestroyPipeline(dev->handle, p, nullptr);
    if (rp) dev->DestroyRenderPass(dev->handle, rp, nullptr);
    for (auto& slot : dev->skyTextures.visReadback) skyFreeVisReadback(dev, slot);
}

void skyQueryBegin(VkCommandBuffer cb) {
    if (ReplayList* l = replayListOf(cb)) ++l->activeQueries;
}

void skyQueryEnd(VkCommandBuffer cb) {
    if (ReplayList* l = replayListOf(cb)) {
        if (l->activeQueries > 0) --l->activeQueries;
    }
}

void skyTopology(VkCommandBuffer cb, VkPrimitiveTopology topology) {
    if (ReplayList* l = replayListOf(cb)) l->dynamicTopology = topology;
}

enum class SkyDrawAction : uint8_t { None, Suppress, RecordBackground, RecordOpaqueBackground, RecordForeground, RecordFlash };

// Only direct draws (CmdDraw, CmdDrawIndexed) reach this. Skybox models drawn indirect (Dalaran's clouds and stars, most
// of a skybox) are never classified here: they go through replayDraw as models, stay out of the sky-layer capture, and
// are kept out of the effect mask only by nlvk::maskDraw's sky-band rule.
// Classifies a sky-band direct draw: returns Suppress for stock billboards after 1-frame warm-up,
// Record* for skyLayers capture, or None for non-sky / occlusion-query / additive-foreground draws.
SkyDrawAction skyDrawAction(Device* dev, VkCommandBuffer cb, VkPipeline effect, bool indexed, uint32_t count,
                            uint32_t instanceCount, uint32_t firstInstance) {
    if (!skyFamilyOn() || !count || !instanceCount) return SkyDrawAction::None;
    ReplayList* l = replayOf(cb);
    if (!l || !nlvk::aurora::skyViewport(l->aurora.viewport) || l->activeQueries > 0) return SkyDrawAction::None;
    const auto& b = blobshadow::bind(dev,cb);
    if (b.cb != cb || !b.pipeline) return SkyDrawAction::None;

    bool celestialOn = false;
    {
        std::lock_guard<std::mutex> g(aoLock);
        celestialOn = aoSettings.skyParity && aoSettings.celestialEffects;
    }

    std::lock_guard<std::mutex> g(objectLock);
    auto& st = dev->skyTextures;
    const auto pipeIt = st.pipelines.find(b.pipeline);
    if (pipeIt == st.pipelines.end()) return SkyDrawAction::None;
    const auto effectIt = st.pipelines.find(effect);
    if (effectIt == st.pipelines.end()) return SkyDrawAction::None;
    const auto& pipe = effectIt->second;
    // Exclude depth-only / occlusion-query draws (e.g. DNGlare::GetQueryOcclusion).
    if ((pipe.colorWriteMask & 7u) == 0) return SkyDrawAction::None;

    const VkPrimitiveTopology topo =
        (pipe.dynamicTopology && l->dynamicTopology != VK_PRIMITIVE_TOPOLOGY_MAX_ENUM)
            ? l->dynamicTopology
            : pipe.topology;
    const unsigned prims = nlvk::skytex::triangleCount(count, unsigned(topo));

    const SkyTrackedImage* hitImg = nullptr;
    int billboardIdx = -1;
    NorthlightSkyComposition::Role catalogRole = NorthlightSkyComposition::Role::Unknown;

    // Every image is offered: sets left bound by earlier sky draws can hold star or cloud textures, and the stock
    // billboard the draw samples may sit later in its sets or only in its per-draw record.
    nlvk::skytex::SkyImagePick pick;
    const auto inspect = [&](VkImage image) -> bool {
        const auto it = st.images.find(image);
        if (it == st.images.end()) return false;
        const auto& img = it->second;
        auto role = NorthlightSkyComposition::Role::Unknown;
        if (img.billboardIdx < 0 && img.skyHash && img.skyFormat && prims > 0)
            role = NorthlightSkyComposition::materialRole(img.skyHash, img.skyFormat, img.skyWidth, img.skyHeight, prims);
        const bool tagged = role != NorthlightSkyComposition::Role::Unknown || img.tag != nlvk::skytex::Tag::None;
        if (pick.offer(img.billboardIdx >= 0, tagged)) {
            billboardIdx = img.billboardIdx;
            catalogRole = role;
            hitImg = &img;
        }
        return pick.billboard();
    };

    auto& placed = dev->blobShadow.placed;
    unsigned setIndex = 0;
    if (!boundSetHit(placed, b.sets, b.pushed, inspect, setIndex))
        recordHit(dev, placed, b.sets, firstInstance, inspect);

    const uint64_t currentFrame = st.worldPasses.load(std::memory_order_relaxed) + 1;
    const bool canSuppress = st.celestialWarmup.suppress(billboardIdx, currentFrame, celestialOn);

    // 1. Stock sun/moon billboard & glare suppression (with 1-frame warm-up).
    if (count <= 6 && billboardIdx >= 0) {
        // The dome subtracts its captured background. Keep native discs out of that capture.
        if (!canSuppress || l->skyPreserveNative) return SkyDrawAction::None;
        if (billboardIdx <= 2) l->skySuppressedMask |= (billboardIdx == 0 ? 1u : 2u);
        const uint32_t bit = 1u << unsigned(billboardIdx);
        if ((st.billboardLogged.fetch_or(bit, std::memory_order_relaxed) & bit) == 0)
            logf("SKYLAYERS clock artwork replaced index=%d", billboardIdx);
        return SkyDrawAction::Suppress;
    }

    // 1b. Sky-band additive lightning flash capture (capped at 4 draws/frame).
    if (hitImg && hitImg->tag == nlvk::skytex::Tag::SkyLightning &&
        pipe.blendEnable && pipe.colorBlendOp == VK_BLEND_OP_ADD &&
        pipe.dstColor == VK_BLEND_FACTOR_ONE && pipe.replayable && pipe.dynamicViewportScissor) {
        return l->skyFlashDraws < 4u ? SkyDrawAction::RecordFlash : SkyDrawAction::None;
    }

    // 2. Determine skyLayers role.
    using Role = NorthlightSkyComposition::Role;
    Role role = catalogRole;
    if (role == Role::Unknown && hitImg) {
        if (hitImg->tag == nlvk::skytex::Tag::SkyNative) role = Role::Native;
        else if (hitImg->tag == nlvk::skytex::Tag::SkyBackground) role = Role::Background;
        else if (hitImg->tag == nlvk::skytex::Tag::SkyForeground) role = Role::Foreground;
        else if (hitImg->tag == nlvk::skytex::Tag::ClockGlare) role = Role::Celestial;
    }
    if (role == Role::Native) {
        l->skyPreserveNative = true;
        role = Role::Background;
    } else if (role == Role::Celestial) {
        if (canSuppress && !l->skyPreserveNative) return SkyDrawAction::Suppress;
        return SkyDrawAction::None;
    }
    if (role == Role::Unknown) {
        if (nlvk::skytex::isSkyDomeDraw(indexed, count, instanceCount, unsigned(topo))) {
            l->skyDomeSeen = true;
            role = Role::Background;
        } else {
            role = pipe.blendEnable ? Role::Foreground : Role::Background;
        }
    }

    if (!pipe.replayable) return SkyDrawAction::None;
    // Additive foreground changes neither captured background nor transmission.
    if (role == Role::Foreground && pipe.blendEnable && pipe.dstColor == VK_BLEND_FACTOR_ONE)
        return SkyDrawAction::None;

    if (role == Role::Background) {
        const bool opaque = !pipe.blendEnable ||
            (pipe.srcColor == VK_BLEND_FACTOR_ONE && pipe.dstColor == VK_BLEND_FACTOR_ZERO);
        return opaque ? SkyDrawAction::RecordOpaqueBackground : SkyDrawAction::RecordBackground;
    }
    return pipe.fgPipeline ? SkyDrawAction::RecordForeground : SkyDrawAction::None;
}

template <class F>
void skyRecordLayerDraw(VkCommandBuffer cb, VkPipeline effect, SkyDrawAction action, F&& draw) {
    if (action == SkyDrawAction::None || action == SkyDrawAction::Suppress) return;
    ReplayList* l = replayOf(cb);
    if (!l || l->broken) return;
    if (action == SkyDrawAction::RecordFlash) {
        if (l->skyFlashDraws >= 4u) return;
        l->ops.push_back({ReplayOp::SceneDraw, effect, std::forward<F>(draw)});
        l->ops.back().usesDrawPipeline = true;
        l->ops.back().skyFlashDraw = true;
        ++l->skyFlashDraws;
        return;
    }
    const uint8_t role = (action == SkyDrawAction::RecordForeground) ? 2u : 1u;
    const bool opaqueBg = (action == SkyDrawAction::RecordOpaqueBackground);
    if (role == 2u) {
        l->skyForegroundSeen = true;
    } else if (opaqueBg && l->skyForegroundSeen) {
        // Opaque SkyBackground after SkyForeground could overwrite alpha with shader's fragOut.a; fail closed.
        l->skyPreserveNative = true;
    }
    nlvk::aurora::Draw filter;
    if (role == 2u) replaySkyIllumination(cb, l, draw, true, &filter);
    if (filter.screen) {
        // This call may contain stars, ordinary clouds, or both. Preserve
        // coverage only for the clouds, using the GPU's actual per-draw slot.
        const auto transmit = [filter, draw](Device* device, VkCommandBuffer command) {
            emitSkyLight(device, command, filter, draw);
            device->CmdPushConstants(command, filter.styledLayout, nlvk::aurora::stages,
                                     0, uint32_t(filter.previous.size()), filter.previous.data());
        };
        l->ops.push_back({ReplayOp::SceneDraw, effect, transmit});
        l->ops.back().skyLayerRole = 3u;
    } else {
        l->ops.push_back({ReplayOp::SceneDraw, effect, std::forward<F>(draw)});
        l->ops.back().usesDrawPipeline = true;
        l->ops.back().skyLayerRole = role;
    }
    l->ops.back().skyOpaqueBg = opaqueBg;
    ++l->skyLayerDraws;
}

// Polls async nativeSkyVisibility readbacks and advances per-body smoothers into SkyFrame.
void pollSkyVisibility(Device* dev, nlvk::SkyFrame& sky, double nowSec, float storm) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    std::lock_guard<std::mutex> g(hostLock);
    auto& st = dev->skyTextures;
    for (unsigned body = 0; body < 2; ++body) {
        auto& slot = st.visReadback[body];
        bool sampled = false;
        float sampleValue = 1.f;
        if (skyReadbackReady(dev, slot)) {
            if (slot.mapped) {
                const uint8_t byte = static_cast<const uint8_t*>(slot.mapped)[0];
                sampleValue = float(byte) * (1.f / 255.f);
                st.visSmoother[body].observeSample(sampleValue, nowSec);
                sampled = true;
            }
        }
        sky.nativeSkyVisibility[body] = st.visSmoother[body].advance(nowSec, storm);
        if (sampled && !st.visLogged[body].exchange(true))
            logf("SKYLAYERS vis body=%u sample=%.3f smooth=%.3f", body, sampleValue, sky.nativeSkyVisibility[body]);
    }
}

struct SkyLayersFrameResult {
    const HostTarget* layers = nullptr;
    bool emitters = false;
    bool preserveNative = false;
    bool foreverReplaced = false;
    uint32_t suppressedMask = 0;
};

// Capture transmission before the HDR resolve. The optional dome is
// composed in the FP16 resolve or in its own pass on the legacy route.
SkyLayersFrameResult captureSkyLayers(Device* dev, VkCommandBuffer cb, HostFrame& f, const OpenPass& pass,
                                     const nlvk::AoSettings& s, const nlvk::SkyFrame& sky, bool fullSdr) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    SkyLayersFrameResult res;
    if (!fullSdr || s.debug || ((!s.skyParity || !sky.valid) && layerHdrPeak(dev)<=0)) return res;

    bool hasDraws = false;
    bool preserveNative = false;
    uint32_t suppressed = 0;
    {
        std::lock_guard<std::mutex> g(replayLock);
        for (VkCommandBuffer sc : pass.secondaries) {
            const auto it = dev->replayLists.find(sc);
            if (it == dev->replayLists.end() || !it->second->active || it->second->broken) continue;
            if (it->second->skyPreserveNative) preserveNative = true;
            if (it->second->skyLayerDraws > 0) hasDraws = true;
            if (it->second->skyEmitterDraws > 0) res.emitters = true;
            suppressed |= it->second->skySuppressedMask;
        }
    }
    res.preserveNative = preserveNative;
    res.suppressedMask = suppressed;
    if (!hasDraws || preserveNative) return res;

    const VkRenderPass rp = skyLayersRenderPass(dev);
    if (!rp) return res;
    const uint32_t w = f.world.key.w, h = f.world.key.h;
    const HostTarget* layers = nullptr;
    VkFramebuffer fb = VK_NULL_HANDLE;
    {
        std::lock_guard<std::mutex> g(hostLock);
        layers = hostTarget(dev, f, "sky layers", w, h, VK_FORMAT_R8G8B8A8_UNORM);
        if (!layers) return res;
        fb = hostFramebuffer(dev, f, rp, {layers->view}, w, h);
        if (!fb) return res;
    }

    {
        HostStage timing(dev, cb, "sky layers",nlvk::Family::Sky);
        VkClearValue clear{};
        clear.color = {{0.f, 0.f, 0.f, 1.f}};
        VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        bi.renderPass = rp;
        bi.framebuffer = fb;
        bi.renderArea = {{0, 0}, {w, h}};
        bi.clearValueCount = 1;
        bi.pClearValues = &clear;
        dev->CmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        replayMasks(dev, cb, pass.secondaries, ReplayMask::SkyLayers, w, h);
        dev->CmdEndRenderPass(cb);
    }
    res.layers = layers;
    return res;
}

void drawForeverDome(Device* dev, VkCommandBuffer cb, HostFrame& f, const nlvk::FrameState& state,
                     const nlvk::AoSettings& s, nlvk::SkyFrame& sky, uint64_t skyPassIndex, SkyLayersFrameResult& res) {
    if (!res.layers || !s.skyParity || !sky.valid) return;
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    const auto* layers = res.layers;
    const uint32_t suppressed = res.suppressedMask;
    const uint32_t w = f.world.key.w, h = f.world.key.h;
    // Forever sky dome replacement (CelestialSkyPS): post-world-pass over skyLayers, before preAo.
    if (!res.foreverReplaced && s.foreverCelestial && sky.foreverSkyActive && sky.environment.skyValid) {
        if (const HostTarget* sceneCopy = hostSceneCopy(dev, cb, f, nlvk::Family::Sky, "sky scene", "sky scene copy")) {
            float rows[57][4]{};
            rows[0][0] = 1.f / float(w);
            rows[0][1] = 1.f / float(h);
            rows[0][3] = 1.f / s.depthMax;
            rows[1][0] = state.projection.px;
            rows[1][1] = state.projection.py;
            rows[1][2] = 1.f;
            std::memcpy(&rows[2], state.inverseView, sizeof state.inverseView);
            rows[10][3] = 1.f; // DiscPolicy.w = 1: sky-depth guard (rawDepth >= 1 - 1/16777216)
            const auto ribbon = NorthlightAurora::style(state.map, s.aurora, state.sky, state.dayFraction, s.foreverCelestial);
            rows[49][0] = ribbon.gain > 0.f ? 1.f : 0.f;
            for (unsigned i = 0; i < 6; ++i) {
                rows[51 + i][0] = sky.environment.sky.color[i][0];
                rows[51 + i][1] = sky.environment.sky.color[i][1];
                rows[51 + i][2] = sky.environment.sky.color[i][2];
                rows[51 + i][3] = 1.f;
            }
            HostPass p;
            p.name = "forever sky dome";
            p.code = celestial_sky_bg_spv;
            p.bytes = sizeof celestial_sky_bg_spv;
            p.rows = rows;
            p.rowCount = 57;
            p.textures[0] = {f.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            p.textures[1] = {sceneCopy->view, false};
            p.textures[6] = {layers->view, false};
            p.blend = {VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
                       VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
            if (hostDraw(dev, cb, f, p,nlvk::Family::Sky)) {
                res.foreverReplaced = true;
                if (!dev->skyTextures.foreverDomeLogged.exchange(true))
                    logf("SKYDOME forever active map=%s", state.map);
            }
        }
    }

    // Async 1x1 nativeSkyVisibility readback (MoonSkyboxTransmissionPS) for active sun/moon discs. It averages taps over
    // the body in the sky-layer target only: a value of 1 does not mean the glare shader drew anything (the effect and
    // water masks and the depth gate decide that per pixel; see drawCelestialBodies).
    const uint64_t frameNow = skyPassIndex;
    const float projection[] = {state.projection.px, state.projection.py, 1.f, 0.f};
    for (unsigned body = 0; body < 2; ++body) {
        auto& slot = dev->skyTextures.visReadback[body];
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        const uint64_t minInterval = 1;
#else
        const uint64_t minInterval = 3;
#endif
        const auto& celBody = body == 0 ? sky.orbit.sun : sky.orbit.moon;
        if (celBody.alpha <= 0.f || celBody.direction[2] <= -std::sin(celBody.angularRadius)) continue;
        NorthlightCelestialDisc::Disc disc;
        if (!NorthlightCelestialDisc::prepare(celBody.direction, celBody.tint, celBody.alpha, celBody.angularRadius, disc))
            continue;
        const bool outsideBillboard = (suppressed & (1u << body)) == 0;
        const float minVisible = outsideBillboard ? 0.25f : 0.75f;
        float taps[45][4]{};
        if (NorthlightCelestialGlow::sourceTaps(disc, state.inverseView, projection, w, h, 1.f, outsideBillboard, taps) < minVisible)
            continue;
        const HostTarget* visTarget = nullptr;
        {
            std::lock_guard<std::mutex> g(hostLock);
            if (slot.pending() || slot.recordedCb ||
                (slot.submittedFrame && frameNow - slot.submittedFrame < minInterval)) continue;
            visTarget = hostTarget(dev, f, body == 0 ? "sky vis 0" : "sky vis 1", 1, 1,
                                   VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
            if (!visTarget || !skyCreateVisReadback(dev, slot)) continue;
            slot.recordedCb = cb;
        }
        HostPass vp;
        vp.name = body == 0 ? "sky vis sun" : "sky vis moon";
        vp.code = moon_skybox_transmission_spv;
        vp.bytes = sizeof moon_skybox_transmission_spv;
        vp.target = visTarget;
        vp.rows = taps;
        vp.rowCount = 45;
        vp.textures[6] = {layers->view, true};
        if (!hostDraw(dev, cb, f, vp,nlvk::Family::Sky)) {
            std::lock_guard<std::mutex> g(hostLock);
            slot.recordedCb = VK_NULL_HANDLE;
            continue;
        }

        VkImageMemoryBarrier toSrc{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toSrc.srcQueueFamilyIndex = toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSrc.image = visTarget->image;
        toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        toSrc.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        dev->CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                0, 0, nullptr, 0, nullptr, 1, &toSrc);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {1, 1, 1};
        dev->CmdCopyImageToBuffer(cb, visTarget->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot.buffer, 1, &copy);
        VkImageMemoryBarrier toRead = toSrc;
        toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toRead.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dev->CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                0, 0, nullptr, 0, nullptr, 1, &toRead);
        VkMemoryBarrier hostReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        hostReady.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        hostReady.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        dev->CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                0, 1, &hostReady, 0, nullptr, 0, nullptr);
        std::lock_guard<std::mutex> g(hostLock);
        slot.submittedFrame = frameNow;
    }

    return;
}
