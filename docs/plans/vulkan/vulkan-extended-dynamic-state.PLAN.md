# Vulkan layer: support extended dynamic state (depth/stencil)

## Problem

`WowClient64.exe` (build of 2026-12-21, `D:\Games\wow64`) enables `VK_EXT_extended_dynamic_state`
(client log: `vulkan: pipelines: extended dynamic state: ENABLED`). Its pipelines now declare
`dyn=0,1,3,4,1000267000,1000267006,1000267007,1000267008,1000267002`: viewport, scissor, depth bias,
blend constants, cull mode, **depth test enable, depth write enable, depth compare op**, primitive
topology. Their static `pDepthStencilState` is all zero (`depth=0/0/op7` in the layer's `PIPELINE` log).

The layer decides almost everything per pipeline at creation time from static depth state, so with
the new client every such decision is wrong or refused. Visible symptom: `MASKS no variant ...
dynamic state not replayed`, `variants=0`, no actors in `debug=6`.

Before this change, a stopgap in `src/vklayer/vk_layer_northlight.cpp` hid the extension from the
client (`hiddenDeviceExtension`, `EnumerateDeviceExtensionProperties`,
`GetPhysicalDeviceFeatures2[KHR]` + `hideDeviceFeatures`) and `tests/vklayer_gpu.cpp` checked that
it was hidden ("extended dynamic state hidden"). This plan replaced that stopgap (step 8).

## Approach: keep dynamic game pipelines and use fixed-depth copies for effects

Keep the application's graphics pipeline binds and depth/stencil commands in their original order.
Use the effective depth state of each draw when Northlight captures or replays that draw for an
effect:

- For a game pipeline `P` whose dynamic list contains any state in set D (below), keep a deep copy of
  its create info.
- Before capturing a draw that needs a depth-dependent effect, combine the command buffer's dynamic
  values with the original pipeline's static fields. Use those values (the "depth key") to look up or
  create a **clone** of `P` with the effective values baked into `pDepthStencilState` and D removed
  from its dynamic list. Use the clone and its variants for Northlight effect recording and replay.
- Keep the original pipeline handle for depth-independent pipeline classification and preserve the
  game's bind order, including Northlight's existing live replacements. Pass the effect pipeline
  handle separately to depth-dependent consumers. If an effect variant is
  unavailable, skip that effect for the draw and continue rendering the game. Handle existing
  game-draw changes, such as the rain blend adjustment, explicitly. A replacement for such a draw
  must keep the original dynamic state declarations.

D = `DEPTH_TEST_ENABLE`, `DEPTH_WRITE_ENABLE`, `DEPTH_COMPARE_OP`, `DEPTH_BOUNDS_TEST_ENABLE`,
`STENCIL_TEST_ENABLE`, `STENCIL_OP` (all EDS1 depth/stencil states; the client uses the first three,
the rest are read by the same consumers so they belong in the key). Cull mode, front face, topology
and binding stride are already replayable (`replayableDynamic`) and stay dynamic in clones.
`VIEWPORT_WITH_COUNT` / `SCISSOR_WITH_COUNT` stay unsupported (today's behaviour: no variants);
log once if seen.

Trade-off (state it in the PR): the layer can compile a fixed-depth pipeline per (pipeline, depth
key) needed by Northlight effects. The first use of a key can compile on the recording thread.
Mitigation: create clones with the layer's pipeline cache
(`dev->northlightPipelineCache`, `pipeline_warmup_cache.inl`) so later sessions hit the driver cache,
and log compile time so hitches are measurable. The key space is small in practice
(test on/off × write on/off × a few compare ops).

Rejected approaches:

- Keep hiding EDS. This depends on the client continuing to provide a static pipeline fallback.
- Bind fixed-depth copies for game draws. This requires tracking application and driver state
  separately. A copy's static bind invalidates the driver's corresponding dynamic values, and
  forwarding a setter after that bind can make the next draw invalid.
- Teach every consumer to interpret dynamic state itself. Resolve the effective depth state once
  per captured draw so the consumers can continue to use fixed-depth effect variants.

## Vulkan rules that apply

- Forward the game's depth/stencil setters unchanged. A static pipeline bind invalidates the
  corresponding dynamic values. A setter after a static bind makes a subsequent draw with that
  binding invalid (VUID-vkCmdDraw-None-08608). Bind fixed-depth variants only in Northlight effect
  command streams. An inline effect shares the game's command buffer. Use its existing restore
  path to rebind the pipeline that was actually bound to the driver and re-emit the saved, valid
  dynamic values invalidated by the effect bind. Keep application tracking separate from these
  internal binds and setters. If the required state cannot be restored, skip the inline effect.
- Keep compatible pipeline layouts and preserve the non-D dynamic state used by effect replay.
- Clone creation: clear `VK_PIPELINE_CREATE_DERIVATIVE_BIT`, `basePipelineHandle=VK_NULL_HANDLE`,
  `basePipelineIndex=-1` (`.agents/docs/vulkan-layer-rules.md`, "Cloning pipelines").
- Deep copy only known structures. If the create info has an unknown `pNext` (on the create info or
  any state struct), is a pipeline library (`VK_PIPELINE_CREATE_LIBRARY_BIT_KHR`) or uses
  `VkPipelineLibraryCreateInfoKHR`, skip fixed-depth variants for that pipeline and log
  `DYNDEPTH unsupported pipeline=<P> why=...` once per pipeline.
- Track application state per command buffer. Clear it after a successful begin or reset, and
  invalidate the primary's state when it executes secondaries. An intervening game bind with static
  depth/stencil fields invalidates the corresponding tracked dynamic values. A bind whose pipeline
  omits or ignores that state leaves the tracked values intact. If an effect needs a value that
  is undefined at draw time, skip that effect for the draw.
- For an application graphics-pipeline batch, track each non-null output. Vulkan can return valid
  handles alongside an overall error. Publish a layer-created single copy only on `VK_SUCCESS`
  with a non-null handle. Release fixed-depth copies and their variants through the same internal
  cleanup used by `DestroyPipeline`. Use the existing replay lifetime rules to
  ensure effect command buffers are idle before freeing a copy they reference. Drain the registry
  before the device's pipeline cache and effect resources are torn down.

## Implementation steps

Put the code in a new backend-local include `src/vklayer/dynamic_depth.inl` and a pure helper header
`src/vklayer/dynamic_depth_key.h` (basenames must be unique repo-wide, `scripts/check_layout.py`; new
files use LF; keep EOLs of edited files).

1. **Key helper (`dynamic_depth_key.h`)**, no GPU needed:
   - Track the last set values and their validity for test, write, compare, bounds test, stencil
     test, and stencil operations. Give front and back stencil operations separate validity
     bits. A stencil operation includes the comparison and the fail, pass, and depth-fail
     operations. Update only the faces selected by `vkCmdSetStencilOp`'s `faceMask`.
   - `uint32_t dynamicDepthMask(const VkPipelineDynamicStateCreateInfo*)`: which D states are declared.
   - Resolve an optional `DepthKey` from the pipeline's static fields, its dynamic mask, and the
     recorded values. Use Vulkan's Dynamic State Table to decide which values can affect the
     draw. For example, when depth testing is disabled, depth write and compare values need not
     be set. When stencil testing is disabled, neither face's stencil operations need to be
     set. Require each applicable face separately when stencil testing is enabled. Keep
     recorded values intact so a later draw that enables a test can use them.
   - Normalize unused dynamic values to valid defaults in the resolved key so equality and
     hashing reuse a clone across draws that differ only in unused values. Bake the resolved
     key into `VkPipelineDepthStencilStateCreateInfo` and preserve static fields, including
     stencil compare masks, write masks, and reference values outside D. Keep
     `withoutDepth(const VkPipelineDynamicStateCreateInfo*)` to remove D from the dynamic list.
2. **Own the data needed to create an effect pipeline** (`dynamic_depth.inl`): deep-copy stages
   (including entry names and specialization map/data), vertex input, input assembly, tessellation,
   viewport, rasterization, multisample (including sample mask), depth stencil, colour blend
   (including attachments), and dynamic state. Return null on any unknown `pNext`.
   Copy only data the original pipeline consumes. Dynamic viewport and scissor may have nonzero
   counts and null array pointers. Preserve the counts and leave the ignored arrays unused.
   Detect absent or ignored depth/stencil state before dereferencing its pointer. Explicitly
   check whether the effect copy needs depth/stencil state, including rasterizer discard and
   depth-bounds feature requirements. Create valid fixed state from the resolved values where
   Vulkan permits it. Skip a copy before creation when its shape cannot be reproduced safely.
   At successful shader-module creation, retain the shader code while the application module is
   live. When registering a dynamic-depth pipeline, retain its stages' code and classification
   in the pipeline record. Vulkan lets the game destroy shader modules while pipelines that use
   them are still in use.
   Before lazy creation, recreate any needed shader modules from the retained code and supply the
   saved classification to effect registration. Retain or rebuild the derived shader code and
   metadata used by that effect, including actor mask and shadow shaders. Reuse the shader
   registration logic so recreated handles have the same effect eligibility and derived shader
   lookups as the original stages. Release temporary modules and their metadata once all
   consumers finish pipeline creation. If a required derived shader cannot be produced, report
   the dependent effect as unavailable.
   Require a live, compatible pipeline layout and render pass. Track their identity across
   destruction and handle reuse, and keep each selected object valid for the duration of creation.
   When the required code, layout, or render pass is unavailable, log the reason once and skip
   the dependent effect for that draw.
3. **Per-device registry** (`Device` member, own mutex):
   `P -> {deep info, mask, unordered_map<DepthKey, VkPipeline clone>}`. Fill it in
   `CreateGraphicsPipelines` (`vk_layer_northlight.cpp`, ~line 1260) for each non-null output
   whose corresponding create info has a non-zero mask. Preserve the driver's overall result
   and output array. Keep shader-based classification on `P`. Audit each consumer
   of the static depth fields and document which registration stays on `P`, which uses the
   resolved effect handle, and how the consumer behaves without an effect variant. Cover
   `fogSources`, water replay, effect/name/surface masks, shadows, receiver marks, sky, aurora,
   blob, spell fog, terrain, light probes, and the rain-blend adjustment. Keep the `PIPELINE` log
   line and add `dyndepth=<mask>`.
4. **Clone creation** `VkPipeline dynamicDepthClone(Device*, VkPipeline P, const DepthKey&)`: look
   up the key under the registry lock. On the first miss, reserve a pending entry and retain
   the creation data, then release the lock before baking, calling Vulkan with
   `dev->northlightPipelineCache`, or running the effect registration paths from step 3.
   Concurrent requests for the same key wait for that entry's result with the registry lock
   released. Publish success only after registration completes. On failure publish a failed
   entry, wake any waiters, and leave the draw on the game pipeline. If teardown has retired
   the entry before publication, dispose of the new handles through the same cleanup path
   and wake any waiters without publishing a copy.
   Log `DYNDEPTH clone P=<P> key=<test/write/op/...> clone=<C> ms=<t>` (rate-limited) and keep counters
   for a periodic `DYNDEPTH stats pipelines=<n> clones=<n> failed=<n> worstMs=<t>` line.
5. **Per-command-buffer state**: game pipeline `P` and tracked `DepthKey`. Use an existing
   per-command-buffer record if one fits, or add a map with its own lock. Update state on the
   command-buffer lifecycle and secondary execution boundaries above. Drop entries on command
   buffer free and pool reset or destruction. Resolve the key as of each draw, even when consecutive
   draws share the same original pipeline handle.
6. **Hooks** (`vk_layer_northlight.cpp`):
   - Add track-and-forward hooks for `vkCmdSetDepthTestEnable[EXT]`, `vkCmdSetDepthWriteEnable[EXT]`,
     `vkCmdSetDepthCompareOp[EXT]`, `vkCmdSetDepthBoundsTestEnable[EXT]`,
     `vkCmdSetStencilTestEnable[EXT]`, `vkCmdSetStencilOp[EXT]`: update the key and forward the call.
     Register them in the device function list (`X(...)` near line 333) and `deviceIntercept`.
   - At a graphics `CmdBindPipeline`, update the original pipeline and invalidate any tracked
     fields specified statically by that pipeline. Forward the bind immediately through the
     existing live selection, including `terrainShadowBound`. Keep D dynamic wherever the
     original does on game-draw replacements, including terrain shadows and material relief.
   - Audit the inline binds in `aurora_draw.inl`, `receiver_marks.inl`,
     `terrain_weather_auto.inl`, and `spell_fog_consumer.inl`. Preserve each effect's existing
     draw and restore behavior. For any path that binds fixed depth in the game's command
     buffer, restore both the driver-facing game pipeline and its valid dynamic state before
     the next game draw. Include existing non-D state in the restoration check.
   - Resolve the effect pipeline before the first depth-dependent operation in each draw hook.
     Audit draw preflight, including `blobIndirect` calls before `NL_DRAW_GATE`, and cover the
     direct, indirect, indirect-count, KHR and multi-draw entry points that Northlight captures.
   - Update `replayPipeline` and draw capture so each eligible draw records the resolved effect
     pipeline or variant even when the original handle stays bound while the depth key changes.
     Keep game draw classification on the game pipeline and use the effect handle for mask and
     caster eligibility. If a variant is unavailable, keep depth-independent capture and omit
     the dependent effect work.
   - In `splitWaterScene` (`water_scene_split.inl`), replay of a command buffer with both world
     and liquid draws replaces the original game commands. Keep a journal entry for every game
     draw in that buffer. Before changing render passes or emitting any split commands, verify
     that all required pipeline copies and replay state are available and compatible. If any
     are missing, abandon the split and let `CmdExecuteCommands` forward the original command
     buffers in order. Preserve pipeline and dynamic state when resuming replay after a snapshot.
   - Record `PIPELINE <clone> (dyndepth of <P> key=...)` as part of effect capture.
7. **Pipeline and device teardown**: extract an internal cleanup helper that takes `Device*`
   and releases pipeline metadata, variants and driver handles. Call it from the public
   `DestroyPipeline` hook and from `DestroyDevice`, where dispatch lookup can no longer find the
   device. Detach entries from the registry under its lock, then release the lock before waiting
   for pending creation, running cleanup, or calling Vulkan. Destroy copies with the allocator
   used to create them. Free the registry's remaining entries before tearing down the effect
   owners or the pipeline cache.
8. **Remove the stopgap** in the isolated GPU test build before implementing the effect handling
   in steps 1–7. This lets step 11 enable extended dynamic state and fail for missing effects.
   Ship the removal with the effect handling only after step 11 passes. Remove `hiddenDeviceExtension`,
   `EnumerateDeviceExtensionProperties`, `GetPhysicalDeviceFeatures2[KHR]`, `hideDeviceFeatures`, their
   `Instance` members and `vkGetInstanceProcAddr` entries; in `tests/vklayer_gpu.cpp` the
   "extended dynamic state hidden" block and the added `X(EnumerateDeviceExtensionProperties)`.
9. **Docs**: an "Extended dynamic state" section in `docs/x64-vulkan-layer.md` (what is cloned,
   `DYNDEPTH` log lines, unsupported cases). In `.agents/docs/vulkan-layer-rules.md`, document the
   fixed-depth copy rules and clarify that valid outputs of a graphics-pipeline batch are tracked
   individually even when the batch reports an error (run `/compact-docs-writer` first).

## Tests (write first and confirm they fail before implementing)

10. **Unit** (`tests/vklayer_logic.cpp` via `tests/test_vklayer_logic.py`): test dynamic mask
    extraction, key resolution, baking, dynamic-list filtering, and key equality/hash. Cover
    mixed static and dynamic fields, depth testing disabled with unset write and compare,
    stencil testing disabled with unset operations, and independent front/back updates and
    validity when stencil testing is enabled. Verify that ignored values do not change the
    key and that enabling a test makes its applicable values required again.
    Exercise mixed-result batch registration with a controlled driver result. Verify that the
    error and handle array reach the application unchanged, each valid EDS output is registered,
    and null outputs are ignored.
11. **GPU** (`tests/vklayer_gpu.cpp`, `tests/test_vklayer_gpu.py`): env knob
    `NORTHLIGHT_TEST_DYNAMIC_DEPTH=1` makes the fixture enable `extendedDynamicState` on its device
    after the removal in step 8. Create world pipelines with the reported client combination:
    dynamic viewport, scissor, depth bias, blend constants, cull mode, primitive topology,
    depth test enable, depth write enable, and depth compare op. Use nonzero viewport and scissor
    counts with null arrays and zeroed static depth state. Set the applicable values before
    drawing, using the EXT entry points for the extended dynamic state. First verify the fixture
    enables the feature and draws the ordinary scene, then confirm the new effect assertions
    fail before implementing the fix.
    Re-run with the knob the existing cases that prove masks and must match the static run pixel for
    pixel:
    - quad/liquid masks: `debug=6` red left, blue right, black sky; AO ring kept off the quads with
      `masks=1`, darkened with `masks=0`;
    - the actor scene (`run(..., actor_scene=...)`) actor mask and actor shadow assertions.
    Compare the ordinary scene render against the static reference with effect output disabled.
    Set `VKLAYER_GPU_VALIDATION` to a directory for validation logs. Confirm the validation layer
    loaded and check for validation errors in the new cases. Record repeated identical setters
    between draws, a key change while the same game pipeline remains bound, and transitions
    between static and dynamic pipelines. Cover primary command buffers executing secondaries,
    command buffer reuse, and unavailable effect copies. Verify game rendering and, where a
    copy is available, effect replay.
    Exercise the live terrain-shadow substitution and an inline effect followed by a game
    draw that reuses previously set depth values. Verify the correct live pipeline and depth
    behavior are restored with no validation errors.
    Destroy the game's shader modules immediately after pipeline creation, before any draw
    requests a new depth key. Verify the first effect copy still creates successfully, retains
    its expected classification, and produces the same effect pixels. Use an actor with
    transparent texels to verify the filtered mask path and the actor shadow output survive
    module destruction. Include a path-specific assertion so a generic mask cannot pass by
    matching opaque pixels alone.
    Record separate command buffers on two threads that request the same original pipeline and
    depth key. Verify one copy is published. Exercise both normal pipeline destruction and the
    device's registry drain, checking through Vulkan validation that all layer-owned copies and
    variants are released.
    Use the mixed world/liquid command-buffer case to check split replay with dynamic cull mode
    and topology. Make a required copy unavailable and verify the log reports the fallback,
    the original command buffer executes once, and the game render retains all world and liquid
    geometry.
    Also assert the log has `DYNDEPTH clone` and no `dynamic state not replayed`.
- Run the new cases independently of the `volume_water` world fog assertion in
  `tests/test_vklayer_gpu.py`. If that assertion fails in the full run, reproduce it against the
  unchanged baseline with the same fixture and environment before reporting it as pre-existing.
- Run `python scripts/run_tests.py --suite source --strict` and
  `python scripts/run_tests.py --strict test_vklayer_logic.py test_vklayer_gpu.py`. Run the
  architecture suite if capture ownership changes. Zig and GPU builds run outside any agent
  sandbox (AGENTS.md, "Windows builds").

## Acceptance

- Identify both test executables by PE timestamp and capture the client and layer logs from
  the same session for each build. The archived client logs confirm EDS was enabled, but the
  matching pre-workaround layer capture is unavailable. Use the reported dynamic-state list
  for the GPU fixture. Verify the deployed client's exact list and effect behavior in the
  paired live capture. Confirm the older baseline's EDS setting from its own client log.
- In game with the 2026-12-21 client and the stopgap removed (follow
  `.agents/docs/live-client-testing.md`): client log still says `extended dynamic state: ENABLED`;
  layer log `MASKS frame` lines show `variants>0`, no `dynamic state not replayed` for
  model/liquid/fixedfunction pipelines, `DYNDEPTH stats` present; `debug=6` shows actors in red as
  with the older client.
- Report total clones and worst clone `ms` for a session covering a city and open world.
- `WowClient64-northlight-baseline.exe` (no EDS): registry stays empty, no `DYNDEPTH` lines, same
  behaviour as before.
- Change confined to `src/vklayer/` (+ tests, docs); x86 and x64 D3D9 proxies unchanged.

## Tasks

Acceptance criteria below are numbered in the order listed under [Acceptance](#acceptance).

### Group 1 — Support extended dynamic depth and stencil in the x64 Vulkan layer

- *Depends on* nothing.
- *Try it* Run the 2026-12-21 x64 Vulkan client following [live client testing](../../../.agents/docs/live-client-testing.md). Open `debug=6` and check for red actor masks. In the paired logs, check that the client enables extended dynamic state, the layer reports mask variants and `DYNDEPTH stats`, and the model, liquid, and fixed-function pipelines replay successfully.
- *Test first* Before implementing Task 1, prepare the isolated GPU fixture from Task 2 with the extension-hiding workaround removed. Confirm that it enables the feature and renders the ordinary scene, then capture the failing effect assertions. Keep the production removal with Task 2.

- [x] **1.1 Resolve depth state and manage effect pipeline copies** — steps 1–4, 7, and 10.
  - *Done when* The logic tests fail first and then pass for mixed static and dynamic values, disabled tests, independent stencil faces, key normalization and hashing, state baking and filtering, and mixed-result batch registration. Pipeline records retain the data needed for lazy creation. The registry publishes one result per key, reports compile timing, and releases copies through pipeline and device teardown. Document the depth-state consumer audit from step 3.
  - *Satisfies* AC-3 (clone and compile-time instrumentation), AC-5.
  - *Commit* `Resolve Vulkan depth state and manage effect pipeline copies`

- [ ] **1.2 Record dynamic depth per draw and enable client support** — steps 5, 6, 8, and 11. Depends on 1.1.
  - *Done when* The GPU fixture matches the static reference for ordinary rendering, masks, and actor shadows. Exercise state changes and invalidation, inline restoration, live replacements, shader-module lifetime with a filtered actor mask assertion, concurrent requests for one key, teardown, and split replay fallback. Verify validation loaded and check its logs for errors. Run the source and Vulkan suites listed in the plan, the dynamic cases independently of the volume-water fog assertion, and the architecture suite if capture ownership changes. Use the repository's Windows build procedure.
  - *Done when* Paired client and layer logs identify each executable by PE timestamp and establish its EDS setting. Verify the newer client's exact dynamic-state list and mask behavior, record clone totals and worst compile time across a city and open world, and confirm the older baseline retains its behavior with an empty registry and no `DYNDEPTH` lines. Review the diff for Vulkan-layer, test, and documentation scope.
  - *Open* The paired live client captures, clone totals and older-baseline check above are not recorded yet.
  - *Satisfies* AC-1, AC-2, AC-3, AC-4, AC-5.
  - *Commit* `Support extended dynamic depth in Vulkan effect replay`

- [x] **1.3 Document extended dynamic state support** — step 9. Depends on 1.2.
  - *Done when* After running `/compact-docs-writer`, the Vulkan guide explains when copies are created, which cases are unsupported, and how to read the diagnostics. The layer rules cover fixed-depth copies and tracking valid pipeline outputs from batches that report errors. Describe the first-use compile cost and pipeline-cache mitigation in the PR.
  - *Satisfies* AC-5.
  - *Commit* `Document Vulkan extended dynamic state support`
