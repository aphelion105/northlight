# Sky, celestial bodies, clouds and horizon

**2026-12-29 · Review plan 17 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** D3D11 and Vulkan compare celestial disc mip data in place. Vulkan retains classification results. D3D9 keeps native handle identity.

**Open.** Check first visible discs and visibility lag under streaming.

Default and Forever sky, regional palette, discs, planets and stars, glare, veil, procedural and native clouds, their shadows and distant WDL terrain. Keep source direction, artistic sky and receiver lighting separately observable.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Protect first use and transitions

1. [celestial_veil.inl:5–36](../../../src/vklayer/celestial_veil.inl#L5) sets `tried` before loading artwork, applying the lunar rim and generating mips under `hostLock`. Simulate delayed disk reads, missing art, corrupted levels and failed image creation. Verify native sky availability and no permanent suppression after a transient fault. Split permanent asset rejection from retryable allocation failure, key results by body and device, and cap retries.
2. [sky_clouds.inl:9–49](../../../src/vklayer/sky_clouds.inl#L9) polls two asynchronous noise jobs. Fail the second allocation after consuming the first future. Require an intact fallback at [sky_clouds.inl:138–141](../../../src/vklayer/sky_clouds.inl#L138) and a defined retry on the next eligible generation. Test unsupported HDR format separately from cold preparation. The fixture-only wait must stay outside performance measurements.
3. At noon, twilight and the moonless gap capture the dome, original stars, planet foreground, discs, glare and final veil separately. Check a partly occluded sun and off-screen moon. Missing visibility must clear stale glow ([celestial_glow.h:199–228](../../../src/sky/celestial_glow.h#L199)). Verify the [native terrain and WDL intervals](../../architecture.md#distant-terrain-and-night-lighting) with a sky-only pixel above the ridge. Require one horizon correction whether the volume pass succeeds or falls back.

## Phase 2 — Measure response delay

Trace profile lookup → world clock and projection → artwork ready → visibility result → displayed halo. Separate 60/140 ms edge fade constants, the reset after a gap above 250 ms and the 1 s smoothing for a shortening haze range at [horizon_haze.h:19–52](../../../src/sky/horizon_haze.h#L19) from queue time. Test 30/60/120 Hz and camera cuts. Decode and generate artwork mips on a bounded CPU worker, publishing complete immutable levels. Only create GPU resources on the appropriate device owner.

## Phase 3 — Reduce sky fill cost

[sky_cloud_volume.hlsl:42–98](../../../src/vklayer/sky_cloud_volume.hlsl#L42) uses [16 steps](../../../src/vklayer/sky_cloud_volume.hlsl#L23), already masks depth, water and effects, rejects below the horizon and stops at low transmittance. Inspect compiled LOD calculations for loop invariants. Compare full-size marching with lower-resolution integration and full-size coverage-aware reconstruction near rooftops, leaves and discs. Preserve the separate cloud-light transmission used by ground and water. Keep small orbit and colour calculations on CPU. Compare with the native client's own cloud strategy without requiring identical passes.

## Verification and release decision

Measure cold first-visible time and steady GPU cost at low and high sky coverage. Track halo response in milliseconds, horizon edge error, displaced stars and cloud-shadow phase through a pan. Reject a faster pass with leaking light or a visible moving boundary.

Start with [test_celestial_phase_recovery](../../../tests/test_celestial_phase_recovery.py), [test_celestial_veil](../../../tests/test_celestial_veil.py), [test_celestial_native_suppress](../../../tests/test_celestial_native_suppress.py), [test_sky_planets](../../../tests/test_sky_planets.py), [test_sky_background_order](../../../tests/test_sky_background_order.py), [test_cloud_noise_worker](../../../tests/test_cloud_noise_worker.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
