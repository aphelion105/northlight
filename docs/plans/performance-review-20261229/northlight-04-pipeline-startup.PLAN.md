# Shader warm-up, variants and first-use stalls

**2026-12-29 · Review plan 04 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The backends check the warm-up budget between driver calls. D3D9 also reuses immutable shaders created on demand.

**Open.** Measure cold driver specialisation, first visible use and cache writes. A single driver call can still exceed the budget.

Startup and first-use work on all renderers. Distinguish shader compilation at build time, runtime object creation, specialization against client state and first successful draw.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce cold failures

1. [pipeline_warmup_passes.inl:48–75](../../../src/vklayer/pipeline_warmup_passes.inl#L48) explicitly leaves multiple-render-target lighting and other incompatible recipes to first use. Capture a cold login followed by first probe lighting, first lamp, first rain and HDR transition. Record per-key misses, format, samples, attachment layout, driver create time and first visible draw. Repeat with warm cache and after driver/signature change. Progress completion does not cover deferred variants.
2. [dynamic_depth.inl:267–291](../../../src/vklayer/dynamic_depth.inl#L267) waits for a creator per key and unlocks during creation. Race two requests with pipeline retirement and injected creation failure. Assert wake-up, single successful registration, intact original draw and no leaked variants. Test unsupported dynamic stride or missing stencil state. Drain through [dynamic_depth.inl:319–357](../../../src/vklayer/dynamic_depth.inl#L319). Preserve loader dispatch, feature gates and application lifetime.
3. Test truncated, stale and unwritable cache files at [pipeline_warmup_cache.inl:1–11](../../../src/vklayer/pipeline_warmup_cache.inl#L1). Require clean rebuild and a usable device after save failure.

## Phase 2 — Shorten synchronous peaks

The Vulkan warm-up loop holds `hostLock`, checks a 3 ms deadline between jobs and saves at completion. One slow job can exceed the target. Separate lock acquisition, driver creation, cache serialization and file write. Compare scheduling the measured slow compatible recipes earlier versus the current order. Move disk writes to a bounded worker after obtaining an owned byte snapshot under required cache synchronization. Coalesce pending saves and preserve the final successful generation on shutdown. Keep unknown stock layouts deferred.

## Phase 3 — Check alternate hosts

Follow [startup ownership](../../architecture.md#shader-startup) for D3D9 asset objects, DXVK driver variants and D3D11 batches. [D3D9](../../../src/proxy/renderer.cpp#L5306) and [D3D11](../../../src/d3d11/d3d11_shader_warmup.cpp#L21) also check deadlines between creations. Compare first draw spikes with startup duration, resident shader bytes and warm repeat counts. For source-linked Vulkan check program generation and binding against [Pipelines/Build.cpp in northlight-x64.patch:6019–6202](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L6019). Keep shader compilation and cache validation on CPU. A GPU warm-up draw earns consideration only for demonstrated driver laziness with an isolated target and no user-visible state changes.

## Verification and release decision

Compare cold and warm time to interactive control, worst individual create, lock p95 and first-use hitch count. Exercise a format change during warm-up, cache rejection, concurrent replay and teardown. Reject a shorter startup that shifts a longer stall to the first world frame.

Start with [test_shader_pipeline_map](../../../tests/test_shader_pipeline_map.py), [test_vulkan_shader_package](../../../tests/test_vulkan_shader_package.py), [test_stock_vulkan_shaders](../../../tests/test_stock_vulkan_shaders.py), [test_vklayer_dynamic_depth](../../../tests/test_vklayer_dynamic_depth.py), [test_point_pipeline_init_gpu](../../../tests/test_point_pipeline_init_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
