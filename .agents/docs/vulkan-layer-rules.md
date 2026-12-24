# Vulkan layer rules

Vulkan, loader, SPIR-V, and D3D9 parity rules for `src/vklayer/`.

## D3D9 parity

- **Outcome, not implementation**: match or improve the picture, each setting's effect, and fallbacks. In reviews, flag a different technique only if it makes the outcome worse or is itself a defect.
- **Improvements**: Vulkan has fewer technical limitations than D3D9, don't let it be held back. Propose visible or technical improvements and wait for approval.

## Loader and dispatch

- **Dispatchable objects**: initialize layer-allocated `VkCommandBuffer`/`VkQueue` handles via `VK_LOADER_DATA_CALLBACK` (`pfnSetDeviceLoaderData` from `CreateDevice`); copy `*(void**)device` only if absent.
- **`CreateInstance` / `CreateDevice`**: return `VK_ERROR_INITIALIZATION_FAILED` if `info`, `out`, `VK_LAYER_LINK_INFO`, `pLayerInfo`, or next `vkCreate*` is null.
- **`VK_NULL_HANDLE`**: make `DestroyInstance`, `DestroyDevice`, and all `Destroy*`/`Free*` hooks no-ops on null handles; guard `key()` against null.
- **`vkGetDeviceProcAddr`**: return `NULL` if `device`, `pName`, or the next layer's result is null.
- **`vkGetInstanceProcAddr`**: for `instance == NULL`, return only global commands (`vkGetInstanceProcAddr`, `vkCreateInstance`) and `vkCreateDevice` (older-loader compat); require a valid instance for `vkDestroyInstance`, `vkGetDeviceProcAddr`, and all other commands.
- **`vkNegotiateLoaderLayerInterfaceVersion`**: fail with `VK_ERROR_INITIALIZATION_FAILED` below version 2, clamp `> 2` to `2`, and guard one-time init with `std::call_once`.
- **Loader env (`version_stub.cpp`)**: match `VK_INSTANCE_LAYERS` case-sensitively (`VK_LOADER_LAYERS_ENABLE`, `VK_ADD_LAYER_PATH` case-insensitively). Never set `VK_LAYER_PATH` — it overrides standard discovery and disables `VK_ADD_LAYER_PATH`.

## Features, formats, and limits

- **`VK_NO_PROTOTYPES`**: resolve physical-device functions via `nextI`.
- **Enabling features**: with `VkPhysicalDeviceFeatures2` in `pNext`, `pEnabledFeatures` must be `NULL` (`VUID-VkDeviceCreateInfo-pNext-00373`). Never mutate caller `const` structs or shallow-copy unknown `pNext` nodes; clone the `pNext` prefix only when every preceding node has a known type (e.g. `VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO`).
- **`independentBlend`**: when off, all `pAttachments` entries must match (`VUID-VkPipelineColorBlendStateCreateInfo-pAttachments-00605`). Enable `independentBlend` in `CreateDevice` when supported and gate differing MRT blends/write masks on it (or skip a slot with `VK_ATTACHMENT_UNUSED`).
- **Formats**: check `vkGetPhysicalDeviceFormatProperties` for non-mandatory formats/usages (`VK_FORMAT_D32_SFLOAT`, `VK_FORMAT_R32_SFLOAT` blend, `VK_FORMAT_BC3_UNORM_BLOCK`); require `textureCompressionBC` enabled on the device for BC formats.
- **Extents**: clamp derived image/framebuffer sizes (e.g. `w / 2`, `h / 2`) to `>= 1` (`VUID-VkImageCreateInfo-extent-00944 / 00945`).

## Pipelines and dynamic state

- **Cloning pipelines**: clear `VK_PIPELINE_CREATE_DERIVATIVE_BIT`, set `basePipelineHandle = VK_NULL_HANDLE` and `basePipelineIndex = -1` before single-variant creation (`VUID-VkGraphicsPipelineCreateInfo-flags-07985 / 07986`).
- **Dynamic state**: ignore static `pVertexInputState`/`stride` under `VK_DYNAMIC_STATE_VERTEX_INPUT_EXT` or `VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE`, and static `topology` under `VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY`. Require `inputRate == VK_VERTEX_INPUT_RATE_VERTEX` and `offset <= INT32_MAX` before indexing vertices.

- **Fixed-depth effect copies**. Resolve applicable depth/stencil per draw, with independent stencil faces. Skip an effect if it needs undefined state. Copy consumed data only, reject unsupported `pNext` and dynamic state, retain shader code and classification, and keep the original layout and render pass live during creation.
- **Inline copies**. Keep application tracking separate. Restore the actual game pipeline and re-emit valid dynamic values invalidated by the effect bind. Skip the effect if restoration is impossible.
- **Copy lifetime**. Serialize creation per key. Release the registry lock before Vulkan calls, variant registration, or teardown waits. Publish only a successful non-null copy after registration. Free copies and variants via pipeline cleanup after replay is idle. Drain copies before effect resources and the pipeline cache.

## Synchronization, layouts, and queues

- **One-time transitions**: never gate on a recording-time `bool` — abandoned/reordered recordings leave the image `UNDEFINED` (`VUID-vkCmdDraw-None-08114`). Keep emitting the barrier until a GPU-signaled `VkEvent` (`vkGetEventStatus == VK_EVENT_SET`) confirms execution.
- **History targets**: never call `hostTarget` on a read path (allocates an `UNDEFINED` image); use `hostExistingTarget` across primary command buffers' `HostFrame`s.
- **`vkCmdUpdateBuffer`**: outside render passes only (`VUID-vkCmdUpdateBuffer-renderpass`); emit a WAR barrier (`VERTEX|FRAGMENT_SHADER` `UNIFORM_READ` -> `TRANSFER` `TRANSFER_WRITE`) before updating shared uniform buffers.
- **Restore barriers**: match `dstStageMask` and `dstAccessMask` to the restored `finalLayout` (include `FRAGMENT_SHADER_BIT` / `SHADER_READ_BIT` for `SHADER_READ_ONLY_OPTIMAL` or `GENERAL`).
- **Queue families**: verify queue family matches the pool on every `vkQueueSubmit` (including every `QueuePresentKHR`; `VUID-vkQueueSubmit-pCommandBuffers-00074`). Require `graphicsFamilies == 1` (or ownership transfers) for `EXCLUSIVE` shared images.
- **Fence timeouts**: never destroy in-flight resources after a finite `vkWaitForFences` returns `VK_TIMEOUT`; wait with `UINT64_MAX` first.
- **Host readbacks**: synchronize via a `VkFence` on `vkQueueSubmit` (plus `vkInvalidateMappedMemoryRanges` unless `HOST_COHERENT`). `vkCmdSetEvent` forbids `VK_PIPELINE_STAGE_HOST_BIT` (`VUID-vkCmdSetEvent-stageMask-01149`) and gives no host memory dependency.

## Masks and effect injection

- **Mask membership**: decide it in `nlvk::maskDraw` only. A draw in the effect or water mask silently hides the sun and moon at its pixels (the celestial passes discard there) and keeps fog and haze off them; sky-band draws (viewport depth 1..1) stay out.
- **Once per frame**: world effects go in once per frame through `nlvk::FrameWorldPasses` and `flushWorld`, never at a pass's end; a pass that draws only overlays (UI, glow composite, name plates) must not get them.
- **Camera for depth**: rebuild world positions from depth only with `frameState`'s camera (matched to the draws by `nlvk::DrawCameraHold`), never with a fresh memory read; a read is a frame ahead and makes surfaces shadow themselves while the camera moves (docs/x64-vulkan-layer.md, "World state").
- **Drawn but not seen**: "drawn" logs mean recorded. Read the pixel back per stage before changing gates (docs/x64-vulkan-layer.md, "A sun or moon that is drawn but not seen"); `masks=0` turns celestial off and isolates nothing.

## Object tracking and teardown

- **Track on success**. Insert created/bound handles only on `VK_SUCCESS`. For application graphics-pipeline batches, track every non-null output even on an overall error. Preserve the result and output array.
- **Paired hooks**: intercept destroy/unmap/KHR counterparts (`DestroyBuffer`, `DestroySurfaceKHR`, `UnmapMemory2`/`KHR`, `BindBufferMemory2KHR`) so handle reuse never aliases stale state or dangling pointers.
- **Per-device maps**: scope handles per `Device*` (or check `entry.dev == dev` before destroying derived objects; `VUID-vkDestroyPipeline-pipeline-00766`).
- **Defer in-use frees**: retire forgotten `VkPipelineLayout`s, resized/versioned images, and timed-out `VkEvent`s to device-owned lists freed on `DestroyDevice` (or once signaled), never while CBs or `HostFrame::sets`/`framebuffers` (cached across CB resets until `hostFreeFrame`) may reference them.
- **Per-CB pins**: wire pin tracking/release across `BeginCommandBuffer` (implicit primary reset), `ResetCommandBuffer`, `ResetCommandPool`, `FreeCommandBuffers`, `DestroyCommandPool`, `QueueSubmit`, `submit2` (`QueueSubmit2`/`KHR`), and `DestroyDevice`.
- **Dynamic UBO pools**: `hostAddPool` has no `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC`; dynamic-UBO passes need a dedicated pool or an extended `hostAddPool` (honouring `NORTHLIGHT_TEST_HOST_POOL_SETS`).
- **Complete teardown**: destroy every layer-created child object before forwarding `vkDestroyDevice` (`VUID-vkDestroyDevice-device-05137`).

## SPIR-V rewriters

- **`OpEntryPoint`**: append newly accessed global `OpVariable` IDs after the null-terminated name, deduplicated — `Input`/`Output` always, all storage classes on SPIR-V 1.4+ (`code[1] >= 0x00010400`, `VUID-StandaloneSpirv-OpEntryPoint-06674`).
- **Types and operands**: validate bit widths (e.g. 32-bit `OpTypeInt` for `OpAccessChain` struct indices) and rewrite only ID operands — never literals (`OpStore` word 2 is `Object`; words `>= 3` are Memory Access/Alignment).
- **SSA definitions**: match both Result Type (`in[1]`) and Result ID (`in[2]`) so non-result ops (`OpLine`, merges, branches) never match.
