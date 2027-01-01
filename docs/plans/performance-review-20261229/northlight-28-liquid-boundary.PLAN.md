# Native liquids, effect masks and heat shimmer

**2026-12-29 · Review plan 28 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Partial.** The D3D9 mask and distance checks reuse known sampler bindings. Unknown stages and invalidated bindings retain device queries.

**Open.** Verify liquid transitions and shimmer costs independently of Tideglass shoreline changes.

Northlight-owned liquid detection, coverage, captured scene boundaries, heat over fire and lava, and interaction with the optional water renderer. The linked Tideglass plan owns water shading, reflections and its internal streaming.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Verify masks without the extension

1. [water_renderer.h:221–253](../../../src/water/water_renderer.h#L221) invalidates the sampler scan by epoch and restores previous bindings. Bind a previous mask on multiple stages, apply a state block, fail one GetTexture and redraw from a user pointer. Check every texture, target and write mask after success and failure. Require no read/write alias and no overwritten native colour.
2. [water_renderer.h:286–345](../../../src/water/water_renderer.h#L286) chooses MRT or a second draw. Mix both in one frame, change viewport depth range, resize and use non-maskable MSAA. Preserve the classic D3D9 multisample restriction. Compare resolved distance and fractional coverage at [water_renderer.h:355–395](../../../src/water/water_renderer.h#L355) with a direct reference. Verify ordinary liquids with Tideglass absent. Keep the removed legacy reflection path absent.
3. On Vulkan test `NoPrefix`, mixed secondary and unclassified cases from [water_capture_plan.h:26–46](../../../src/vklayer/water_capture_plan.h#L26). Check before/after magma attachments at [water_scene_copy.inl:20–71](../../../src/vklayer/water_scene_copy.inl#L20). [hidden_water_query.inl:3–16](../../../src/vklayer/hidden_water_query.inl#L3) requires executed reset and available results. Discard a recording and exhaust slots. Never treat a missing query as zero coverage or cull unrelated native effects.

## Phase 2 — Reduce CPU state traffic

A restored sampler hit keeps the 16-stage fallback scan active. Count stage reads per tile, actual conflicts, mask scans per epoch, MRT run length, redraw and degradation reasons. Trial a precise dirty-stage bitset only while all binding writes are observable. Invalidate on raw scopes, Apply, Reset and failed reads. Benchmark the cost of tracking against the full scan. Keep classification and state restoration on CPU. Keep coverage resolve and depth comparison on GPU.

## Phase 3 — Reduce heat shimmer cost

[heat_shimmer.inl:16–43](../../../src/vklayer/heat_shimmer.inl#L16) collects catalogue fires using lamp metadata and the weather worker. [heat_shimmer.inl:46–74](../../../src/vklayer/heat_shimmer.inl#L46) checks active sources before copying the scene. Test campfires, forges, bonfires, braziers, burning scenery, volcanic sources and lava separately. Measure record-to-visible delay, source age, scene-copy bandwidth and full-screen shading. For non-lava sources compare a conservative union scissor expanded by maximum displacement. A scissor alone leaves the scene copy intact. Retain the full path for unresolved bounds and magma. Respect protected names, effect masks and other liquids.

## Verification and release decision

Compare dry views, fire behind a wall, canal stairs, mixed slime and lava, underwater transitions and rain over a heat source. Require unchanged protected pixels, stable distance and no additional readback. Separate heat attributed to Lights versus Tideglass and count it once.

Start with [test_water_feature_removal](../../../tests/test_water_feature_removal.py), [test_water_mask_state](../../../tests/test_water_mask_state.py), [test_water_mrt_wiring](../../../tests/test_water_mrt_wiring.py), [test_water_scene_copy](../../../tests/test_water_scene_copy.py), [test_ui_water_boundary](../../../tests/test_ui_water_boundary.py), [test_vklayer_gpu_water](../../../tests/test_vklayer_gpu_water.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
