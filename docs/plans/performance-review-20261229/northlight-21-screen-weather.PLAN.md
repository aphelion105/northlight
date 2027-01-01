# Precipitation, shelter and lens simulation

**2026-12-29 · Review plan 21 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Shared lens simulation skips idle motion and preserves contact order. Smaller batches use indexed, instanced or packed geometry on each backend.

**Open.** Measure shelter transitions and lens overdraw in motion.

Rain, snow, sand, droplets, rivulets, frost, wind and camera motion. Separate weather detection and roof exposure from simulation and display. Menu-specific scene ownership is covered in [Character selection, backdrop lighting and weather](northlight-27-menu-scenes.PLAN.md).

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Verify environmental freshness

1. [lens_weather_world.h:135–150](../../../src/vklayer/lens_weather_world.h#L135) refreshes on tile, demand, range, movement beyond 0.5 yard or 250 ms. Same-tile full results can survive under 1 s within two yards. Exposure-only fallback can survive under 100 ms within 40 yards. Cross a roof edge slowly, sprint across it, teleport to a matching coordinate on another map and toggle exposure during a heat-only request. Require correct map and capability. Never promote a partial result into a complete one. Log checking, unavailable, sheltered and exposed independently.
2. [lens_weather.inl:35–79](../../../src/vklayer/lens_weather.inl#L35) skips checking and sheltered states. Test weather-kind changes, long pauses, a backward clock, device reset and re-entry. The [lens clock](../../../src/sky/weather_lens_clock.h#L11) caps a simulation increment at 0.1 s. Test 99, 101 and 500 ms gaps against a fixed-seed trace. Require predictable bead decay, no jump across the screen, stable frost and correct orientation with camera motion disabled. Compare direct height probes in the linked client at [LensExposed in northlight-x64.patch:21103–21125](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L21103) including restoration of client query state.
3. Verify rain rings and roof occlusion still align with visible precipitation. Keep independently disabled lens and native weather controls. Test sparse roof uploads at [surface_renderer.h:84–107](../../../src/water/surface_renderer.h#L84).

## Phase 2 — Measure CPU simulation and contention

[weather_lens.h:16–17](../../../src/sky/weather_lens.h#L16) caps beads at 192, giving at most 18,336 unordered pairs before rejection. [weather_lens.h:305–357](../../../src/sky/weather_lens.h#L305) already rejects groups. Log actual checks, contacts, merges, removals and swept distances. Preserve swap-removal and seed order. Compare a deterministic spatial bin only at high occupancy against the [optimized CPU reference](../../investigations/x86-d3d9-effects-20261226.md). Include the cost of rebuilding bins.

The Vulkan weather lock spans environment, simulation and GPU recording. Try copying a compact immutable batch under the lock and releasing it before scene copy or draw. Pin all dependencies and preserve update order. Compare lock wait, construction and recording independently.

## Phase 3 — Optimize rendering

[lens_weather.inl:91–137](../../../src/vklayer/lens_weather.inl#L91) already avoids scene sampling for sand and draws frost last. Compare existing row batches and D3D11 discard uploads at [d3d11_weather.h:305–320](../../../src/d3d11/d3d11_weather.h#L305) with GPU instanced quad expansion. Measure overdraw on the lens, not just draw count. Keep small collision and motion state on CPU unless an entirely GPU-resident simulation beats it without readback or altered merge order.

## Verification and release decision

Replay a seeded storm at several frame rates, maximum strength and dry transition. Report shelter-to-last-new-drop time, oldest environment, simulation p99, upload bytes and GPU lens cost. Compare particle state and final pixels including grit, frost, names and glass distortion.

Start with [test_weather_detect](../../../tests/test_weather_detect.py), [test_weather_lens](../../../tests/test_weather_lens.py), [test_weather_lens_clock](../../../tests/test_weather_lens_clock.py), [test_weather_shelter](../../../tests/test_weather_shelter.py), [test_weather_sparse_roof_gpu](../../../tests/test_weather_sparse_roof_gpu.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
