# Foliage, wet surfaces, snow and specular light

**2026-12-29 · Review plan 23 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The shared canopy matcher rejects incompatible mip layouts early and still verifies matching pixels. Vulkan reuses the upload identity.

**Open.** Check foliage and weather transitions on each supported draw path.

Canopy and crown lighting, grass, terrain rain sheen, snow and ice response, plus directional and lamp highlights on solid receivers. Keep supported player paths separate from stock Vulkan preview variants.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Validate receiver identity and state

1. [tree_canopy_textures.h:19–42](../../../src/water/tree_canopy_textures.h#L19) narrows texture candidates by fingerprint before full matching. Reuse an address after destruction, overwrite only a mip and submit partial rows with padding. Compare canopy membership and native fallback against a freshly loaded texture. Evict proof on mutation and include the actual source revision if any stale hit appears.
2. [native_canopy_lighting.h:157–177](../../../src/proxy/native_canopy_lighting.h#L157) saves constants, binds paired shaders, draws and restores. Inject failure at each bind and restore. Require either one original draw or one patched draw, no duplicate, and unchanged shader constants on the next unrelated draw. Include crown handling at [native_canopy_lighting.h:181–237](../../../src/proxy/native_canopy_lighting.h#L181). Test dual-source light changes, tree alpha and independent canopy/crown toggles.
3. [terrain_weather_auto.inl:230–257](../../../src/vklayer/terrain_weather_auto.inl#L230) and [terrain_weather_auto.inl:282–326](../../../src/vklayer/terrain_weather_auto.inl#L282) combine observations at bind, draw, world and submit. Delay one recording through a weather change. Reset and reuse its command buffer. Require matching weather tick, scene and generation before applying a lobe. Preserve the dry identity and original alpha, including when native terrain shadows are disabled.

## Phase 2 — Reduce CPU state traffic

Measure first shader patch, subsequent lookup, constant Get/Set pairs per tree, lock wait per terrain draw and age from weather observation to highlight. Test reusing validated mirrored constants only when the mirror covers the exact bank and observes state-block application, external writes and reset. Otherwise retain the current save path. Compare a recording-local snapshot of immutable observations with current lookups. Keep fresh submit validation. Count actual changes rather than polling every texture.

## Phase 3 — Check GPU response

[stock_terrain_weather.frag:137–190](../../../src/vklayer/stock_terrain_weather.frag#L137) already rejects dry, distant and invalid receivers. It also reproduces original shadow visibility. Preserve those baseline samples when suppressing optional work. Capture GPU time for stock, stock plus shadow replacement and wet/snow preview. Compare reusing geometric normal and light terms only where coordinate spaces, sample rate and derivative validity agree. Keep derivative operations defined across the quad. Compare [SurfaceWeather.glsl:1–19](../../../scripts/integrations/wowdecomp/shaders/SurfaceWeather.glsl#L1), [MaterialCanopy.glsl:2](../../../scripts/integrations/wowdecomp/shaders/MaterialCanopy.glsl#L2) and [d3d11_surface_specular.hlsl:3–38](../../../src/d3d11/d3d11_surface_specular.hlsl#L3). Keep per-pixel lobes on GPU and asset classification on CPU.

## Verification and release decision

Use trees at twilight, wet cobbles, snow in shade, ice highlights and a dry interior beside a lamp. Check temporal glint stability, unchanged dry pixels, no leakage through foliage and no extra work with effects disabled. Report p95 CPU state calls and GPU time at two resolutions.

Start with [test_regional_surface_shadow](../../../tests/test_regional_surface_shadow.py), [test_material_epoch_guard](../../../tests/test_material_epoch_guard.py), [test_material_early_alpha_gpu](../../../tests/test_material_early_alpha_gpu.py), [test_grass_shadow_gpu](../../../tests/test_grass_shadow_gpu.py), [test_wmo_vertex_color_gpu](../../../tests/test_wmo_vertex_color_gpu.py), [test_vklayer_gpu](../../../tests/test_vklayer_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
