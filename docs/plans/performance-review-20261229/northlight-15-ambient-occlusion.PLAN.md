# Contact AO, actor correction and colour bounce

**2026-12-29 · Review plan 15 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Eligible neutral views skip contact calculations or allocations. Active filters retain their original taps after mixed timing results.

**Open.** Evaluate invalid neighbours and extra depth fetches on active views.

Contact AO, actor-assisted sampling and screen-space colour bounce. Keep AO-only and RGB-carrying variants distinct across the shared HLSL, stock Vulkan, D3D11 and linked client.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Guard invalid neighbours

1. [effects.hlsl:529–551](../../../shaders/effects.hlsl#L529) reconstructs a neighbour and tangent, divides by squared tangent length, then sets the weight to zero for sky or water. Create a constant/degenerate projection, clamped border, tiny odd target and discontinuous sky/water edge. Inspect finite intermediates as well as final pixels. A NaN multiplied by zero can contaminate a sum. If reproduced, reject invalid neighbours before reconstruction, guard degenerate tangents and keep the raw fallback when no support remains.
2. [ao_bloom_matched.inl:117–192](../../../src/vklayer/ao_bloom_matched.inl#L117) substitutes the actor kernel only after successful preparation. Fail each target and pipeline separately. Test one-pixel limbs, grass, name masks and translucent particles. Require exactly one effective kernel, ordinary fallback on failed preparation, correct bounce colour, raw/debug views and unchanged scene alpha.
3. At [vk_layer_northlight.cpp:4898–4917](../../../src/vklayer/vk_layer_northlight.cpp#L4898) and [vk_layer_northlight.cpp:4948–4981](../../../src/vklayer/vk_layer_northlight.cpp#L4948) capture the original and relit scene separately. Verify sampling for bounce and the input to final composition through deferred shadow resolve. Include a light-only frame before AO is enabled.

## Phase 2 — Reduce texture and arithmetic work

Profile SSAO, HDAO, HBAO+, GTAO and ASSAO at each supported quality. Inspect the compiled paths for [effects.hlsl:328–419](../../../shaders/effects.hlsl#L328) and [effects.hlsl:701–809](../../../shaders/effects.hlsl#L701). Count valid taps, duplicate projected offsets, neutral exits and the 25-tap filter. Preserve the existing neutral-region shortcut. Test skipping invalid taps before the second depth fetch and ambient fetch. Compare branch divergence at dense edges against savings on open terrain. Profile actor preparation and its angular loops separately at [ao_actor.hlsl:78–94](../../../shaders/ao_actor.hlsl#L78).

## Phase 3 — Test narrower intermediates

The current half-size raw and filtered images are RGBA16F. Where no RGB contribution, debug reader or actor consumer needs it, try a scalar format with explicit alpha-to-red remapping throughout. Test format and filter support. For two half-size targets at 3840×2160 this changes the logical footprint from about 31.6 MiB to 7.9 MiB. Driver padding and compression can change the observed reduction. Keep the wide path available. CPU owns demand and variant selection. All neighbourhood work remains on GPU. Compare the linked sequence at [DrawActorAO in northlight-x64.patch:19313–19411](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L19313).

## Verification and release decision

Use a flat far plane, moving crowd, fast orbit and shoreline at 1080p and 4K. Require finite values, no new stripes or silhouette detachment and equal bounce. Report GPU time per method and per filter. Do not extrapolate the [previous far-plane result](../../investigations/x86-d3d9-effects-20261226.md) to gameplay.

Start with [test_ao_blur](../../../tests/test_ao_blur.py), [test_ao_actor_gpu](../../../tests/test_ao_actor_gpu.py), [test_ao_methods](../../../tests/test_ao_methods.py), [test_gtao_grazing](../../../tests/test_gtao_grazing.py), [test_ao_rotation_stripes](../../../tests/test_ao_rotation_stripes.py), [test_ao_pipeline_gpu](../../../tests/test_ao_pipeline_gpu.py), [test_vklayer_gpu](../../../tests/test_vklayer_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
