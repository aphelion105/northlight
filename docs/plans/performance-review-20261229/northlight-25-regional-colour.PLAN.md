# Regional grading, tone curves and LUT residency

**2026-12-29 · Review plan 25 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The shared grading policy reuses published curves by full key and retries failed requests. Vulkan verifies upload completion and ownership.

**Open.** Measure upload traffic and the first corrected frame at zone boundaries.

Day, dusk and night grading, appearance presets, packed colour volumes and per-frame application. Keep artistic grading separate from display transfer and exposure in [HDR composition, exposure, UI and presentation](northlight-24-hdr-output.PLAN.md).

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce slow or stuck key changes

1. [regional_appearance.inl:23–38](../../../src/vklayer/regional_appearance.inl#L23) holds the previous request until it is ready or failed. The worker at [grade_lut_worker.h:178–201](../../../src/sky/grade_lut_worker.h#L178) already supports replacement and serial rejection. Block A, request B and C, then return to A. Assert that only the wanted key is used and measure how long C waits behind obsolete work. Compare immediate latest-key submission with the current gate. Test key churn and starvation. Record coalesced requests, completed-but-unused bakes and the duration of ungraded output. The sleep loop at lines 39–48 is fixture-only.
2. Force one transient failure with an unchanged key. The host compares `requested` before issuing another request. Verify recovery after a failed thread launch, failed bake or restored pack. Separate retryable resource pressure from permanent bad data. Preserve bounded backoff and identity output while unavailable.
3. [regional_appearance.inl:112–147](../../../src/vklayer/regional_appearance.inl#L112) caps active primary uploads at eight. Rotate more primaries, resize and reset their pool. Ensure allocations are released on retirement, the cap recovers and stale grade data never leaks into ineligible scenes.

## Phase 2 — Remove repeated GPU uploads

[world_tone_curves.h:456](../../../src/sky/world_tone_curves.h#L456) defines a 32³ cube. Each RGBA16 cube uses 256 KiB. [regional_appearance.inl:80–109](../../../src/vklayer/regional_appearance.inl#L80) avoids the CPU memcpy for a staged key but still emits two barriers and a copy for each positive weight. A single always-active volume at 60 Hz accounts for 15 MiB/s of logical upload traffic. Measure actual command, barrier and bandwidth costs.

Start with immutable GPU volumes keyed by bake input, format and device generation. Reuse across recordings only after confirmed initialization. Pin every referenced image, bound bytes and retain per-primary staging as fallback. Test reset-before-submit and delayed execution. Compare the linked client's reuse strategy at [DrawAppearance in northlight-x64.patch:21600–21668](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L21600) and [ConfigureWorldAppearance in northlight-x64.patch:21813–21828](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L21813).

## Phase 3 — Optimize the right latency

Log lookup, pack index, decode, CPU bake, queue time, first usable frame, scene copy and shader cost. [grade_lut_worker.h:17–20](../../../src/sky/grade_lut_worker.h#L17) bounds CPU cache entries and [grade_lut_worker.h:149–161](../../../src/sky/grade_lut_worker.h#L149) rejects superseded publication. Keep the CPU pack path for common hits. Test GPU generation only for repeated cold procedural bakes with resident output and matched interpolation. Time colour changes separately from the day-cycle weights at [world_tone_curves.h:47](../../../src/sky/world_tone_curves.h#L47).

## Verification and release decision

Add a focused volume-identity and command-count fixture. Compare neutral ramps, saturated colours, clock wrap, zone changes, preview cancellation and HDR. Require zero redundant uploads on confirmed stable hits and no colour pop, unbounded residency or increased first-visible delay.

Start with [test_live_settings](../../../tests/test_live_settings.py), [test_settings_service](../../../tests/test_settings_service.py), [test_colour_tent_2d](../../../tests/test_colour_tent_2d.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py), [the Vulkan HDR fixture](../../../tests/vklayer_hdr_fixture.py) and, on the HDR working tree, `tests/test_vklayer_hdr_sky_gpu.py`. Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
