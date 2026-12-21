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

Stopgap in the working tree today (`src/vklayer/vk_layer_northlight.cpp`): the layer hides the
extension (`hiddenDeviceExtension`, `EnumerateDeviceExtensionProperties`,
`GetPhysicalDeviceFeatures2[KHR]` + `hideDeviceFeatures`) and `tests/vklayer_gpu.cpp` checks it is
hidden ("extended dynamic state hidden"). This plan replaces that stopgap.

## Approach: static clones bound in place of dynamic-depth pipelines

Do not teach the ~30 consumers about per-draw depth state. Make the game's dynamic-depth pipelines
look static to the rest of the layer:

- For a game pipeline `P` whose dynamic list contains any state in set D (below), keep a deep copy of
  its create info.
- At draw time, take the depth/stencil values the command buffer last set (the "depth key") and get
  or create a **clone** of `P` with those values baked into `pDepthStencilState` and D removed from
  its dynamic list. Create the clone through the layer's own `CreateGraphicsPipelines` hook so the
  existing per-pipeline fan-out (class, fog sources, mask/name/surface variants, actor shadow,
  aurora, receiver marks, sky, blob, spell fog, terrain, light probes) runs unchanged on it.
- Bind the clone to the driver instead of `P`, and run the layer's bind-time bookkeeping with the
  clone handle. Downstream code only ever sees static pipelines.

D = `DEPTH_TEST_ENABLE`, `DEPTH_WRITE_ENABLE`, `DEPTH_COMPARE_OP`, `DEPTH_BOUNDS_TEST_ENABLE`,
`STENCIL_TEST_ENABLE`, `STENCIL_OP` (all EDS1 depth/stencil states; the client uses the first three,
the rest are read by the same consumers so they belong in the key). Cull mode, front face, topology
and binding stride are already replayable (`replayableDynamic`) and stay dynamic in clones.
`VIEWPORT_WITH_COUNT` / `SCISSOR_WITH_COUNT` stay unsupported (today's behaviour: no variants);
log once if seen.

Trade-off (state it in the PR): the layer compiles one static pipeline per (pipeline, depth key) the
game actually uses, giving back part of the compile savings EDS gave the client, and the first use
of a key compiles on the recording thread. Mitigation: create clones with the layer's pipeline cache
(`dev->northlightPipelineCache`, `pipeline_warmup_cache.inl`) so later sessions hit the driver cache,
and log compile time so hitches are measurable. The key space is small in practice
(test on/off × write on/off × a few compare ops).

Rejected: keeping the stopgap (works only while the client keeps a static fallback); per-draw depth
state in every consumer (large, risky refactor of ~30 sites listed by
`grep -n "depthWriteEnable\|depthTestEnable\|depthCompareOp" src/vklayer/*`).

## Vulkan rules that apply

- Setting dynamic state while a pipeline with that state **static** is bound is legal and has no
  effect. The layer never binds `P` itself for a draw, so the driver never needs the dynamic depth
  values. Still forward every `vkCmdSetDepth*`/`vkCmdSetStencil*` call to the driver unchanged.
- Rebinding a pipeline with the same `VkPipelineLayout` keeps descriptor sets and push constants;
  non-D dynamic state persists because clones keep it dynamic.
- Clone creation: clear `VK_PIPELINE_CREATE_DERIVATIVE_BIT`, `basePipelineHandle=VK_NULL_HANDLE`,
  `basePipelineIndex=-1` (`.agents/docs/vulkan-layer-rules.md`, "Cloning pipelines").
- Deep copy only known structures. If the create info has an unknown `pNext` (on the create info or
  any state struct), is a pipeline library (`VK_PIPELINE_CREATE_LIBRARY_BIT_KHR`) or uses
  `pLibraryInfo`, do not clone: bind `P` as today and log `DYNDEPTH unsupported pipeline=<P> why=...`
  once per pipeline.
- Dynamic state is per command buffer and is not inherited by secondaries: reset the tracked key in
  `BeginCommandBuffer`. A draw with an unset D field (invalid for the app anyway) binds `P` unchanged.
- Track objects only on `VK_SUCCESS`. Destroy clones in `DestroyPipeline(P)` through the layer's own
  `DestroyPipeline` path so their variants are released (clones are only used where `P` was, so `P`
  being destroyable implies its clones are idle). Destroy leftovers before forwarding `DestroyDevice`.

## Implementation steps

Put the code in a new backend-local include `src/vklayer/dynamic_depth.inl` and a pure helper header
`src/vklayer/dynamic_depth_key.h` (basenames must be unique repo-wide, `scripts/check_layout.py`; new
files use LF; keep EOLs of edited files).

1. **Key helper (`dynamic_depth_key.h`)**, no GPU needed:
   - `struct DepthKey`: test/write/compare/boundsTest/stencilTest/stencil front+back ops, a "set"
     bitmask; equality + hash.
   - `uint32_t dynamicDepthMask(const VkPipelineDynamicStateCreateInfo*)`: which D states are declared.
   - `bool complete(const DepthKey&, uint32_t mask)`.
   - `void bake(VkPipelineDepthStencilStateCreateInfo&, const DepthKey&, uint32_t mask)` and
     `std::vector<VkDynamicState> withoutDepth(const VkPipelineDynamicStateCreateInfo*)`.
2. **Deep copy of a graphics create info** (`dynamic_depth.inl`): stages (+ entry-name strings,
   specialization map/data), vertex input, input assembly, tessellation, viewport, rasterization,
   multisample (+ sample mask), depth stencil, colour blend (+ attachments), dynamic state. Return
   null on any unknown `pNext`.
3. **Per-device registry** (`Device` member, own mutex):
   `P -> {deep info, mask, unordered_map<DepthKey, VkPipeline clone>}`. Fill it in
   `CreateGraphicsPipelines` (`vk_layer_northlight.cpp`, ~line 1260) for each successfully created
   pipeline with a non-zero mask. For such `P`, skip the depth-dependent fan-out (rain-blend patch,
   `fogSources`, `waterReplayPipelines`, `createMaskVariant`, `createNameMaskVariant`,
   `receivermarks::pipeline`, `auroraPipeline`, `actorShadowPipeline`, `skyPipeline`,
   `spellConsumer*`, surface mask variant): the clones get it. Keep the `PIPELINE` log line and add
   `dyndepth=<mask>`.
4. **Clone creation** `VkPipeline dynamicDepthClone(Device*, VkPipeline P, const DepthKey&)`: look up,
   else bake the key into a copy of the deep info and call the layer's own `CreateGraphicsPipelines`
   with `dev->northlightPipelineCache`. On failure remember the key as failed (bind `P`, no retry).
   Log `DYNDEPTH clone P=<P> key=<test/write/op/...> clone=<C> ms=<t>` (rate-limited) and keep counters
   for a periodic `DYNDEPTH stats pipelines=<n> clones=<n> failed=<n> worstMs=<t>` line.
5. **Per-command-buffer state**: game pipeline `P`, tracked `DepthKey`, pipeline bound to the driver,
   dirty flag. Use an existing per-cb record if one fits; otherwise a `cb -> state` map with its own
   lock (the `boundCb` thread_locals assume one recording thread per cb and must not be relied on
   for correctness). Reset in `BeginCommandBuffer` (~line 4746); drop on command buffer free/pool
   reset/destroy.
6. **Hooks** (`vk_layer_northlight.cpp`):
   - Add track-and-forward hooks for `vkCmdSetDepthTestEnable[EXT]`, `vkCmdSetDepthWriteEnable[EXT]`,
     `vkCmdSetDepthCompareOp[EXT]`, `vkCmdSetDepthBoundsTestEnable[EXT]`,
     `vkCmdSetStencilTestEnable[EXT]`, `vkCmdSetStencilOp[EXT]`: update the key, mark dirty, forward.
     Register them in the device function list (`X(...)` near line 333) and `deviceIntercept`. They
     need no `replayState`: replayed draws use clones with static depth.
   - Move the graphics branch of `CmdBindPipeline` (~line 4840) into `bindGraphics(dev, cb, pipeline)`
     (terrain-weather capture, `terrainAutoBind`, `spellConsumerBind`, aurora pipeline, `bindClass`,
     `replayPipeline`, `blobBindPipeline`, `terrainShadowBound`, driver bind).
   - `CmdBindPipeline(P)` for a registered `P`: store `P`, mark dirty, defer the bind. Any other
     pipeline: clear the cb's `P` and call `bindGraphics` as today.
   - In `drawAllowed` (shared by every draw hook through `NL_DRAW_GATE`, ~line 4967), before the class
     lookup: if the cb has a registered `P` and is dirty, resolve `clone` (or `P` if the key is
     incomplete or cloning failed/unsupported) and call `bindGraphics(dev, cb, clone)` if it differs
     from the driver-bound pipeline. Verify every `CmdDraw*` hook (incl. indirect-count, `*KHR`,
     `MultiEXT`) goes through `drawAllowed`.
   - Capture `record` line for the deferred bind: `PIPELINE <clone> (dyndepth of <P> key=...)`.
7. **`DestroyPipeline`**: for a registered `P`, destroy its clones via the layer's `DestroyPipeline`
   and drop the entry.
8. **Remove the stopgap** once step 10's GPU cases pass: `hiddenDeviceExtension`,
   `EnumerateDeviceExtensionProperties`, `GetPhysicalDeviceFeatures2[KHR]`, `hideDeviceFeatures`, their
   `Instance` members and `vkGetInstanceProcAddr` entries; in `tests/vklayer_gpu.cpp` the
   "extended dynamic state hidden" block and the added `X(EnumerateDeviceExtensionProperties)`.
9. **Docs**: an "Extended dynamic state" section in `docs/x64-vulkan-layer.md` (what is cloned,
   `DYNDEPTH` log lines, unsupported cases) and one line under "Pipelines and dynamic state" in
   `.agents/docs/vulkan-layer-rules.md` (governing doc: run `/compact-docs-writer` first).

## Tests (write first and confirm they fail before implementing)

10. **Unit** (`tests/vklayer_logic.cpp` via `tests/test_vklayer_logic.py`): `dynamicDepthMask`,
    `complete`, `bake`, `withoutDepth`, key equality/hash.
11. **GPU** (`tests/vklayer_gpu.cpp`, `tests/test_vklayer_gpu.py`): env knob
    `NORTHLIGHT_TEST_DYNAMIC_DEPTH=1` makes the fixture enable `extendedDynamicState` on its device
    (requires the stopgap removed or bypassed for the test, so do step 8 together with making these
    pass), create its world pipelines with dynamic depth test/write/compare and zeroed static depth
    state like the client, and set the real values with `vkCmdSetDepth*EXT` before each draw.
    Re-run with the knob the existing cases that prove masks and must match the static run pixel for
    pixel:
    - quad/liquid masks: `debug=6` red left, blue right, black sky; AO ring kept off the quads with
      `masks=1`, darkened with `masks=0`;
    - the actor scene (`run(..., actor_scene=...)`) actor mask and actor shadow assertions.
    Also assert the log has `DYNDEPTH clone` and no `dynamic state not replayed`.
- Known unrelated failure: `test_vklayer_gpu.py` line ~770 (`volume_water` worldfog assertion) fails
  on the current tree with or without the stopgap. Not a regression; run the new cases before it or
  report it separately.
- `python scripts/run_tests.py --suite source --strict`. Zig and GPU builds run outside any agent
  sandbox (AGENTS.md, "Windows builds").

## Acceptance

- In game with the 2026-12-21 client and the stopgap removed (follow
  `.agents/docs/live-client-testing.md`): client log still says `extended dynamic state: ENABLED`;
  layer log `MASKS frame` lines show `variants>0`, no `dynamic state not replayed` for
  model/liquid/fixedfunction pipelines, `DYNDEPTH stats` present; `debug=6` shows actors in red as
  with the older client.
- Report total clones and worst clone `ms` for a session covering a city and open world.
- `WowClient64-northlight-baseline.exe` (no EDS): registry stays empty, no `DYNDEPTH` lines, same
  behaviour as before.
- Change confined to `src/vklayer/` (+ tests, docs); x86 and x64 D3D9 proxies unchanged.
