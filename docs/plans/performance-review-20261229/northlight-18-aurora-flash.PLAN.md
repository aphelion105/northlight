# Aurora radiance and lightning

**2026-12-29 · Review plan 18 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Unchanged.** The earlier grid, readback and flash tests still apply. The same-frame dependency remains on paths that select lights on the CPU.

**Open.** Resolve competing lamps, shadows and fog before replacing the synchronous lightning readback.

Aurora art, angular radiance for indirect light and transient lightning. These signals have different latency tolerances. Preserve the authored mask, direction, colour and emitter identity.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce stale and unsafe readback

1. [aurora_radiance.inl:184–193](../../../src/vklayer/aurora_radiance.inl#L184) and [sky_flash.inl:133–147](../../../src/vklayer/sky_flash.inl#L133) clear the recording handle on the path to a separate fence submit. Let the original submission succeed and the fence submission fail. Assert no mapped data is consumed or reused until completion is proven. Retire affected slots safely, report lost samples and recover without a per-frame device drain.
2. [aurora_radiance.inl:224–251](../../../src/vklayer/aurora_radiance.inl#L224) sets the sample time on successful polling and expires it after 1,500 ms. [aurora_radiance.inl:316–331](../../../src/vklayer/aurora_radiance.inl#L316) spaces captures by 250 ms. Delay a result beyond expiry while retaining the same map, then swap sky selection. Record capture age and publication age separately. Define stale rejection from source time if delayed work revives unseen light. Keep the corresponding linked selection checks at [FinishAuroraFrame in northlight-x64.patch:14721–14740](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L14721).
3. [sky_flash.inl:149–174](../../../src/vklayer/sky_flash.inl#L149) accepts a recent 80×45 ping-pong readback within two frames. Test equal maxima, one-frame bolts, duplicate samples, partial clouds and camera cuts. Require a consistent peak, centroid, projection and no late illumination on another map.

4. **Peak selection above the clamp.** [The accumulator](../../../src/sky/aurora_angular_integrate.h#L76) compares the raw peak against a stored value capped at 16. Feed two valid upper-hemisphere pixels with peaks 24 and 18 in both orders. The later 18 can replace the earlier 24 because the stored maximum is 16. Define whether the strongest raw source or a stable saturated tie should win. Keep comparison and storage in the same domain and clamp the emitted result separately. Verify whether live captures reach that range.
5. Test [authored mask upload](../../../src/vklayer/aurora_mask.inl#L98) on missing art, a discarded first upload and a second device. Compare [fallback slot selection](../../../src/vklayer/aurora_draw.inl#L397) with the HDR working tree, where one push word is reserved for gain and fallback identities. Exercise 27 and 28 slots with bindless and [set-zero fallback sampling](../../../src/vklayer/aurora_bindings.glsl#L40). Check repaired emission, fallback selection and angular light separately.

## Phase 2 — Remove the most expensive synchronization first

[d3d11_angular_sky.h:64–86](../../../src/d3d11/d3d11_angular_sky.h#L64) and [d3d11_angular_sky.h:141–159](../../../src/d3d11/d3d11_angular_sky.h#L141) defer Aurora but immediately read six faces for lightning. Measure CopyResource, each blocking Map and downstream CPU use. As a CPU control, specialize the flash-only walk. It currently computes sector indices, double-precision weights and sums, then returns before sector finalization. Retain the upper-hemisphere and finite checks while selecting a peak. Compare this cheaper baseline with GPU reduction. Prototype GPU face reduction and direct GPU lighting for same-frame flashes. If CPU selection still needs a synchronous result, count that stall and compare with the current path. A smaller mapped buffer still has to wait for its producer.

## Phase 3 — Compare reduction strategies

For Vulkan Aurora, six 32×32 RGBA16F faces occupy 48 KiB. [aurora_angular_integrate.h:45–94](../../../src/sky/aurora_angular_integrate.h#L45) computes direction, sector and solid-angle weights per texel. First precompute those invariant tables and integrate a fenced snapshot outside the host lock. Compare GPU per-sector reduction with compact asynchronous readback for CPU GI. [32 RGB sectors](../../../src/sky/aurora_source.h#L9) occupy 384 bytes at float precision before validity data. Preserve normalization, empty sectors and the double-precision reference. For flashes compare CPU scanning with deterministic GPU peak and local-lobe reduction at [native_sky_flash_sample.h:12–66](../../../src/sky/native_sky_flash_sample.h#L12). Keep CPU when the small workload wins.

## Verification and release decision

Use a stationary Northrend display, rapid sky changes, thunderstorm and no-emission frames. Report lock p95, bytes, missed flashes, sector error, bolt-to-light delay and capture-to-probe delay. Check SDR and linear HDR emission independently of indirect lighting.

Start with [test_aurora_source](../../../tests/test_aurora_source.py), [test_aurora_transport](../../../tests/test_aurora_transport.py), [test_aurora_native_capture_gpu](../../../tests/test_aurora_native_capture_gpu.py), [test_sky_lightning_coverage](../../../tests/test_sky_lightning_coverage.py), [test_flash_lighting_gpu](../../../tests/test_flash_lighting_gpu.py), [the Vulkan HDR fixture](../../../tests/vklayer_hdr_fixture.py) and, on the HDR working tree, `tests/test_vklayer_hdr_sky_gpu.py`. Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
