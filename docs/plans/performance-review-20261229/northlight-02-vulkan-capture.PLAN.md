# Stock Vulkan world recognition, masks and draw replay

**2026-12-29 · Review plan 02 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The stock Vulkan layer now stores common vertex bindings, viewports and scissors inside each replay command. Larger payloads retain the owned fallback.

**Open.** Check overlapping worlds, camera cuts and the cost of the remaining state replay.

Stock x64 Vulkan. Preserve one complete world injection across inline and secondary rendering, including sparse views, UI-only tails and the early spell split.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove frame identity before pruning

1. [vklayer_logic.h:575–601](../../../src/vklayer/vklayer_logic.h#L575) ranks surface, secondary and strong proofs. [vk_layer_northlight.cpp:5262–5400](../../../src/vklayer/vk_layer_northlight.cpp#L5262) and [vk_layer_northlight.cpp:5450–5534](../../../src/vklayer/vk_layer_northlight.cpp#L5450) hold and flush work. Replay a clear with inline terrain, two world passes, an image transition and an overlay-only pass. Repeat with zero, one, three and four secondaries, then reuse a destroyed framebuffer handle. Assert one injection, before the first consumer, no injection over UI and no stale learned pair. Include command-buffer end without another begin.
2. **Stale projection risk.** [vklayer_logic.h:521–545](../../../src/vklayer/vklayer_logic.h#L521) permits 1,800 frames of missing opaque rows and longer inside 40 yards when map and world remain valid. At 60 Hz that first window spans 30 s. Test zoom, viewport and aspect changes while looking at empty sky, then reintroduce a model. Compare projected depth against the draw-matched camera at [vk_layer_northlight.cpp:2321](../../../src/vklayer/vk_layer_northlight.cpp#L2321). If old rows leak into reconstruction, invalidate incompatible projection data independently of a still-valid sky. Preserve the stationary sky case. [DrawCameraHold](../../../src/vklayer/frame_state.h#L191) can prefer a previous read on a rotation tie or solve a placement from a building. Track which was selected during a pure translation. A one-frame lead at 12 yards/s and 60 Hz yields a 0.2-yard positional mismatch before projection. Do not trade that error for a newer memory sample.
3. Capture a sky-band particle, actor, liquid and name at intersecting depths. Verify each mask with readback, including missing variants. Keep membership in [vklayer_logic.h:200](../../../src/vklayer/vklayer_logic.h#L200). A recorded pass marker alone cannot prove membership.

## Phase 2 — Avoid repeated journal work

[vk_layer_northlight.cpp:3346–3380](../../../src/vklayer/vk_layer_northlight.cpp#L3346) already skips some irrelevant secondaries. Within an admitted list it still walks operations and replays state before testing individual draw relevance. Measure lists, operations, state calls, variant lookups and selected draws for coverage, exact-depth, name, model-normal and HDR consumers ([vk_layer_northlight.cpp:4782–4801](../../../src/vklayer/vk_layer_northlight.cpp#L4782), [vk_layer_northlight.cpp:4915](../../../src/vklayer/vk_layer_northlight.cpp#L4915)). First extend whole-list rejection where counts prove absence. Next test an ordered span index with complete inherited pipeline, descriptor, push and dynamic state. Use the original walk for incomplete proof. Never move a draw across a state mutation.

## Phase 3 — Split CPU and GPU responsibilities

Keep command interpretation on CPU. Compare CPU recording saved against storage and index construction cost. Test a shared raster pass only for identical coverage, compatible depth tests and supported attachment blends. Preserve independent channels and the native pipeline restoration. Count submitted mask primitives, attachment bytes and GPU time at two resolutions. Stop if bandwidth offsets the recording gain.

## Verification and release decision

Use a busy city, sky-only turn, mixed liquid shoreline and character selection. Compare final pixels and each mask. Include reset, abandoned secondary and missing-variant cases. Require unchanged draw order and lower p95 recording time before enabling an index.

Start with [test_vklayer_logic](../../../tests/test_vklayer_logic.py), [test_vklayer_frame_state](../../../tests/test_vklayer_frame_state.py), [test_vklayer_dynamic_depth](../../../tests/test_vklayer_dynamic_depth.py), [test_vklayer_composite_coverage](../../../tests/test_vklayer_composite_coverage.py), [test_vklayer_gpu](../../../tests/test_vklayer_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
