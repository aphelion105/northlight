# Contact, wide and HDR bloom

**2026-12-29 · Review plan 16 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The shared vertical wide bloom filter pairs neighbouring taps. The phase, constant-input and radius checks cover the sampled HDR cases.

**Open.** Check moving subpixel highlights and frame cost across resolutions and drivers.

Compact and wide bloom, SDR contact composition and linear HDR. Preserve highlight extraction, temporal stability, local luminance and independent interface brightness.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Test ownership and fallback

1. [vk_layer_northlight.cpp:4966–4967](../../../src/vklayer/vk_layer_northlight.cpp#L4966) selects pre-AO or relit input before fog. [vk_layer_northlight.cpp:5058–5067](../../../src/vklayer/vk_layer_northlight.cpp#L5058) applies the sampled glow later. [ao_bloom_matched.inl:82–111](../../../src/vklayer/ao_bloom_matched.inl#L82) allows separate bloom without AO. Alternate directional lighting, fog, AO, HDR and bloom-only. Move one bright pixel behind a fog bank and a protected name. Verify the correct source, exactly one glow owner and unchanged alpha.
2. Fail each horizontal, vertical and resolve allocation in turn at [ao_bloom_matched.inl:22–58](../../../src/vklayer/ao_bloom_matched.inl#L22) and [stock_hdr_world.inl:67–85](../../../src/vklayer/stock_hdr_world.inl#L67). Require a consistent compact texture and layout or disabled glow. Never carry a partially built wide layout into the fallback. Include widths 1, 15, 16, 17 and a non-divisible display size.
3. Establish reference curves for below-threshold, threshold, high radiance and saturated SDR impulses. Measure integrated energy, halo radius, centroid and peak-to-peak change over a slow one-pixel pan.

## Phase 2 — Pair vertical taps on the GPU

[wide_bloom.hlsl:6–31](../../../shaders/wide_bloom.hlsl#L6) evaluates two 33-position tents. Horizontal extraction applies a nonlinear highlight function to each input. Keep it before averaging. In the vertical pass combine consecutive nonnegative weights `a,b` using a linear sample at `i + b/(a+b)` weighted by `a+b`. Skip a zero sum safely and retain the final unpaired tap. This targets at most 17 explicit samples at the source level. Bind a supported linear clamp sampler for this step, including [ao_bloom_matched.inl:40–44](../../../src/vklayer/ao_bloom_matched.inl#L40). Verify mip zero, horizontal texel centres and edge precision on each host. Check compiled texture instructions, register pressure and measured time.

## Phase 3 — Measure bandwidth and timing

[wide_bloom_layout.h:18–19](../../../src/core/wide_bloom_layout.h#L18) rounds up by 16 per axis. The first target retains full height. Keep the nine-sample resolve, centre luminance and four-fetch cubic reconstruction at [wide_bloom.hlsl:32–59](../../../shaders/wide_bloom.hlsl#L32) as controls. Compare copy, extract, vertical, resolve and final composite separately. CPU keeps layout and fallback policy. Avoid a CPU brightness scan. Share a source snapshot only with matching colour revision and extent.

## Verification and release decision

Sweep small and bright emitters, sunset, menu highlights and dark interiors. Reject halo pumping, changed threshold or new UI glow. Require a repeatable reduction in GPU time at unchanged intensity and radius, including the cost of any extra variant.

Start with [test_ao_optional_layers_gpu](../../../tests/test_ao_optional_layers_gpu.py), [test_ao_pipeline_gpu](../../../tests/test_ao_pipeline_gpu.py), [test_vklayer_gpu](../../../tests/test_vklayer_gpu.py), [the Vulkan HDR fixture](../../../tests/vklayer_hdr_fixture.py) and, on the HDR working tree, `tests/test_vklayer_hdr_sky_gpu.py`, [test_hdr_boundary](../../../tests/test_hdr_boundary.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
