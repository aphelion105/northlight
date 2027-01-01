# Render targets, temporal history and GPU lifetime

**2026-12-29 · Review plan 03 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** A shared write policy defers unused light and fog history allocations on D3D11 and Vulkan. D3D9 retains both slots for direct reads and scratch use.

**Open.** Trace memory peaks and retirement with several frames in flight.

Stock Vulkan effect host and shared temporal consumers. Separate resource allocation, command recording, successful submission and execution. Compare D3D9 and D3D11 by output and reset semantics.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce history publication before execution

1. [light_history.inl:17–52](../../../src/vklayer/light_history.inl#L17) reuses sized slots after recording clears. [light_history.inl:159–164](../../../src/vklayer/light_history.inl#L159) advances history after recording. [fog_history.inl:51–74](../../../src/vklayer/fog_history.inl#L51) and [fog_history.inl:83–113](../../../src/vklayer/fog_history.inl#L83) make similar decisions. Record the first clear and write into A, reset A without submission, then execute B on the same size. Repeat with B submitted first, a failed submit and a resize. Poison prior images. Require defined layouts, a fresh first result and no read of A.
2. If reproduced, separate proposed and usable generations. Allow same-buffer dependencies with explicit barriers. Publish cross-buffer history only with proven ordering and valid initialization. Fall back to the current frame while uncertain. Exercise both submit APIs, pool reset, implicit re-record and device destruction. Keep per-frame camera, slot and previous-distance provenance together.
3. [fog_history.inl:26–46](../../../src/vklayer/fog_history.inl#L26) shares consecutive lighting distances. Toggle lighting off for one frame and vary half extents. Verify one distance producer when compatible, a safe reset on gaps and no replacement of a live image mid-frame.

## Phase 2 — Bound resource retention

Repeated resizing appends prior images to retirement lists. Instrument live and retired bytes per device, command-buffer pins, cached descriptor sets and oldest pending frame. Alternate small, 4K and odd sizes for 200 cycles. At 3840×2160, two half-resolution RGBA16F light slots and two R32F distance slots represent about 47.5 MiB before allocator padding. Count each fog bank separately. Track release through [effect_host.inl:1138](../../../src/vklayer/effect_host.inl#L1138). Try returning a retired allocation to a compatible pool only after GPU completion and all cached references are gone. Never free by elapsed frame count. Confirm memory reaches a plateau and allocation failure still passes the native image through.

## Phase 3 — Remove only proven redundant copies

[effect_host.inl:1109–1124](../../../src/vklayer/effect_host.inl#L1109) brackets a scene copy with layout changes. Build a capture table keyed by primary, source image/subresource, content revision, format, extent and alpha contract. List the last writer and next reader for pre-effects, pre-AO, shadowed, fog, bloom and grading copies. Start with two adjacent readers and no intervening write. Preserve exclusive scratch ownership. A single 3840×2160 RGBA16F copy reads and writes about 126.6 MiB of logical pixels before compression. Count actual calls, cache traffic and barriers. Keep pixels on GPU, invalidation on CPU.

## Verification and release decision

Run synchronization validation and compare raw versus accumulated light, depth and both fog histories through camera cuts. Reject a memory saving that waits idle or changes masks. Compare p99 resize cost separately from steady GPU copy cost.

Start with [test_vklayer_gpu_lighting](../../../tests/test_vklayer_gpu_lighting.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py), [test_vklayer_loader](../../../tests/test_vklayer_loader.py), [the Vulkan HDR fixture](../../../tests/vklayer_hdr_fixture.py) and, on the HDR working tree, `tests/test_vklayer_hdr_sky_gpu.py`. Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
