# Atmosphere, volumetric fog, shafts and banks

**2026-12-29 · Review plan 19 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Vulkan reuses a completed terrain field on the same owner. Fog-only history can allocate independently of light history.

**Open.** Measure volume integration and temporal stability in motion.

Imported and regional atmosphere, terrain fields, volumetric scattering, sun and moon shafts, low banks, lamp fog and haze handoff. Preserve optical depth, transparent coverage and underwater boundaries.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove resource dependencies

1. **Compute sampling audit.** [vk_layer_northlight.cpp:3885–3918](../../../src/vklayer/vk_layer_northlight.cpp#L3885) transitions terrain for fragment sampling. [effect_host.inl:743–756](../../../src/vklayer/effect_host.inl#L743) also prepares immutable noise. [vk_layer_northlight.cpp:4171–4204](../../../src/vklayer/vk_layer_northlight.cpp#L4171) binds slots 13/14. [fog_froxels.inl:48–135](../../../src/vklayer/fog_froxels.inl#L48) copies texture inputs into compute work. The barrier at [effect_host.inl:1073–1085](../../../src/vklayer/effect_host.inl#L1073) addresses its output. Check the actual compiled input reads and all intervening dependencies. With synchronization validation, exercise terrain-only, noise-only, both, repeated upload in one primary, reset and reordered submission. If a dependency is missing, include compute in the relevant transfer-to-reader and reader-to-overwrite scopes. Avoid global serialization. Revalidate graphics-only fallback.
2. **Stationary failure.** [atmosphere_terrain.h:34–62](../../../src/vklayer/atmosphere_terrain.h#L34) stores the requested position before launch. Fail worker creation once, return an empty field once and restore data without moving. Require retry for transient failures with capped backoff. Preserve negative caching for genuinely empty zones. Never reuse fields from a different map.
3. Switch imported → regional → no fog with a moving camera. Verify atlas history, ordinary temporal fallback and distance ownership at [fog_history.inl:83–113](../../../src/vklayer/fog_history.inl#L83). Test a failed prefix pass after successful injection. Require a defined current volume and exactly one ridge correction at [vk_layer_northlight.cpp:5010–5033](../../../src/vklayer/vk_layer_northlight.cpp#L5010).

## Phase 2 — Eliminate repeated work

Count bytes, barriers and CPU recording for terrain uploads in atmosphere, regional, [fog_clouds.inl:61–86](../../../src/vklayer/fog_clouds.inl#L61) and [spell_fog_early.inl:102](../../../src/vklayer/spell_fog_early.inl#L102). Deduplicate inside one recording only for the same immutable field version and unchanged destination. Measure full-resolution source copy, volume, depth-guided horizontal/vertical filter, resolve, haze, bank and lamp scattering separately. [vk_layer_northlight.cpp:3982–4006](../../../src/vklayer/vk_layer_northlight.cpp#L3982) and [vk_layer_northlight.cpp:4278–4294](../../../src/vklayer/vk_layer_northlight.cpp#L4278) use different chains. Do not charge a filter to the regional path without observing it. [Shaft selection](../../../src/vklayer/vk_layer_northlight.cpp#L4074) allows two sources for the main atmosphere but only a primary for fog clouds. Test moon-only, overlap and `Godrays=0`. Preserve ambient and lamp scatter when disabling direct shafts.

## Phase 3 — Improve GPU integration

The [stock grid](../../../src/sky/atmosphere_froxels.h#L12) uses 16×16 pixel columns and 64 slices. [AtmosphereVolume.frag:257–296](../../../scripts/integrations/wowdecomp/shaders/AtmosphereVolume.frag#L257) evaluates two coefficient samples in noisy intervals. At 1920×1080 this gives 120×68×64 = 522,240 cells. At 3840×2160 the grid has 240×135×64 = 2,073,600 cells. Treat these as workload bounds. Count occupied slices, skipped empty intervals, alternate-source shadow samples and accepted history. Try conservative per-column support bounds before changing step count. Retain the exact integrated transmission for skipped intervals. Profile cloud noise separately from direct light.

[d3d11_froxel.h:120–163](../../../src/d3d11/d3d11_froxel.h#L120) has a second noisy injection and six prefix draws on rebuild. Test per-column compute accumulation against this implementation, including UAV support, updated constants, dispatch and transitions. Preserve lower-feature fallback and the [D3D9 atlas](../../fog-volume.md). CPU keeps field decoding and profile selection.

## Verification and release decision

Measure clear air, forest floor, dense storm, shafts behind trees, indoor doorway and mixed water. Compare optical depth and scattering along rays, trailing frames after a cut and light leakage. Reject reduced fog extent or density masquerading as better performance.

Start with [test_fog_volume_admission](../../../tests/test_fog_volume_admission.py), [test_fog_motion](../../../tests/test_fog_motion.py), [test_fog_empty_intervals](../../../tests/test_fog_empty_intervals.py), [test_fog_global_support_gpu](../../../tests/test_fog_global_support_gpu.py), [test_local_fog_batching](../../../tests/test_local_fog_batching.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
