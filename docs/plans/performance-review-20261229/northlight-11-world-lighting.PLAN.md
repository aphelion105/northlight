# Receiver lighting, temporal resolve and native light removal

**2026-12-29 · Review plan 11 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** D3D9 and Vulkan share neutral lighting values. Vulkan reuses confirmed clears on the same owner and retries incomplete work.

**Open.** Compare baked receiver lighting and repeated resolve costs on each host.

World-space receiver reconstruction, room lighting, native contribution removal and temporal accumulation. The GI solver belongs to [Probe GI, acceleration structures and atlas updates](northlight-10-probe-gi.PLAN.md). This plan starts when the lighting inputs reach the screen.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Lock down the energy balance

1. [world_lighting.inl:71–89](../../../src/vklayer/world_lighting.inl#L71) allocates half-size raw, baseline and prelit targets. [world_lighting.inl:144–222](../../../src/vklayer/world_lighting.inl#L144) accumulates directional sources, leaves the baseline attachment unused on the second source and adds GI separately. Render no source, moon only, both sources, zero-weight transition, unshadowed native fallback and underwater bottom. Read all targets. Require one baseline, no second direct term on an already lit bed and continued GI and lamp response.
2. [receiver_marks.inl:1–49](../../../src/vklayer/receiver_marks.inl#L1) falls back if client stencil ownership is unsafe. [world_composite.inl:68–101](../../../src/vklayer/world_composite.inl#L68) separates marked room levels and unlit surfaces. Force a client stencil writer, missing variant, no stencil aspect and dynamic mask change. Verify native baked room retention, emissive excess and alpha. If special passes partially fail, avoid applying both ordinary and special removal to one receiver.
3. [light_history.inl:69–89](../../../src/vklayer/light_history.inl#L69) selects distance production and smoothing. Toggle shadows, camera cuts, fog and contact settings. Compare the first valid frame with history disabled. Route discarded recordings through [Render targets, temporal history and GPU lifetime](northlight-03-resource-history.PLAN.md).

## Phase 2 — Count work by receiver

Measure half-resolution normal reconstruction, each source, additive GI, removal smooth, temporal accumulation and full-resolution stencil composites independently. Count neutral texel draws at [world_lighting.inl:23–35](../../../src/vklayer/world_lighting.inl#L23), normal replays, distance-only passes and actual shaded pixels by room level. First reuse immutable zero/white resources only with confirmed initialization. Use the existing unmarked exit at [world_composite.inl:83–85](../../../src/vklayer/world_composite.inl#L83) as a control. Measure special-pass fragment rejection and stencil bandwidth against actual room coverage.

## Phase 3 — GPU experiment

Test sharing depth and normal reconstruction across two directional sources in a single shader when both are active. Preserve baseline once, independent visibility channels, prelit correction and the separate GI fallback. Compare attachment traffic, wave occupancy, register pressure and time against two passes at dawn and midday. Keep classification and constant assembly on CPU. Reject a wider shader if single-source frames get slower. Check D3D9 equivalent ownership against [frame_requirements.h:14–24](../../../src/core/frame_requirements.h#L14).

## Verification and release decision

Capture a lit interior opening onto daylight, an unlit sign and bright particles behind an actor. Check per-channel differences before tone mapping, ghost duration and removal stability over 120 moving frames. Record p95 per stage alongside the whole frame.

Start with [test_unlit_receiver](../../../tests/test_unlit_receiver.py), [test_world_unshadowed_lighting_gpu](../../../tests/test_world_unshadowed_lighting_gpu.py), [test_gi_receiver_fallback_gpu](../../../tests/test_gi_receiver_fallback_gpu.py), [test_shadow_removal_smoothing](../../../tests/test_shadow_removal_smoothing.py), [test_vklayer_composite_coverage](../../../tests/test_vklayer_composite_coverage.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
