# Probe GI, acceleration structures and atlas updates

**2026-12-29 · Review plan 10 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Shared sparse comparisons, bounded row uploads and geometry tree splits reduce work. Dense changes and missed publications retain full comparisons.

**Open.** Measure time to first light after travel and the crossover for GPU ray tracing.

Global illumination across all hosts. First protect map and publication identity. Then optimize time from a changed world or light to usable irradiance, including overlap with gameplay.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove that the sampled atlas belongs to this world

1. [probe_gi.inl:290–295](../../../src/vklayer/probe_gi.inl#L290) filters CPU snapshots by map. [probe_gi.inl:493–531](../../../src/vklayer/probe_gi.inl#L493) can return previous readiness while transfer or packing is pending. [probe_gi.inl:605–616](../../../src/vklayer/probe_gi.inl#L605) then exposes views. Seed A with red irradiance and B with green at the same coordinates. Delay the first B pack, abandon a transfer and switch A→B→A. Exercise the real asynchronous branch because the fixture at lines 516–523 packs inline. Require neutral fallback or the correct generation of the requested world. Never let a retired event alone authorize a delta.
2. On failure separate the render-owned usable map, base serial, atlas layout and completion record from worker staging metadata at [probe_gi.inl:356–370](../../../src/vklayer/probe_gi.inl#L356) and [probe_gi.inl:546–570](../../../src/vklayer/probe_gi.inl#L546). Preserve same-buffer reads using ordered barriers. Test the 200 ms actor-root reuse at [actor_probe_roots.inl:30–41](../../../src/vklayer/actor_probe_roots.inl#L30) across map and enable changes. Fault a D3D11 solve and switch maps inside its 5 s retry window ([d3d11_probes.h:227–252](../../../src/d3d11/d3d11_probes.h#L227)). Scope retry suppression to the failing input.
3. For the linked client, fail launch and upload once with an unchanged request at [Probe solve and upload in northlight-x64.patch:26535–26596](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L26535). Verify a later request can complete without camera movement.

## Phase 2 — Separate latency from intentional blending

Trace requested cells, unique dirty probes, BVH build, cache hits, worker queue, solve, publish, pack, GPU copy, first sample and full weight. [probe_gi.inl:125–191](../../../src/vklayer/probe_gi.inl#L125) includes fallback copying under lock and partial publication. Pin immutable data under lock, copy outside, then validate generation. Measure the 250 ms publication gate, interruptible 3 s missing-geometry retry at [probe_gi.inl:217–224](../../../src/vklayer/probe_gi.inl#L217) and 450 ms first fade separately. Keep the 300 ms same-key republish blend and distinct valid versus visible support in [world_effects_lighting.hlsl:48–178](../../../shaders/world_effects_lighting.hlsl#L48).

Compare D3D9 [existing delta updates](../../investigations/probe-atlas-delta-20261213.md) to D3D11 [d3d11_probe_atlas.h:63–96](../../../src/d3d11/d3d11_probe_atlas.h#L63). Three changed six-texel slots exceed the 16-box threshold. Test adjacent run coalescing versus full-layer upload with 2, 3, 16 and dense changes. Verify every channel and previous history after skipped publications.

## Phase 3 — Decide when GPU tracing wins

[world_gi.cpp:2094–2305](../../../src/gi/world_gi.cpp#L2094) is the CPU reference. Separate cheap cached relighting from new transport. The [earlier GPU prototype](../../investigations/hardware-ray-tracing-20261228.md) measured about 25 versus 5 ms at 512 probes, but about 0.3 versus several ms at eight. It used D3D11 software traversal on one GPU. Production prefetch already handles small batches.

Prototype 8/32/64/128/256/512 dirty probes on x64 Vulkan. Compare CPU, GPU software traversal and optional ray queries. Keep static geometry resident, compact changed instances, trace identical directions, reduce spherical harmonics and visibility on GPU and consume them there. Include index preparation, queue contention, staging, transfer and any necessary CPU return. Preserve alpha cutouts, backfaces, moving occluders, bounce count and seed. Derive a hardware-specific crossover with hysteresis. At 64 rays per probe, eight probes give 512 primary rays and 512 probes give 32,768 before secondary bounces or cache hits. Record executed rays and unique dirty probes alongside requested counts. Keep CPU for small or unsupported work. Never wait to fill a batch past its usefulness.

## Verification and release decision

Measure cold entry, revisit, dense crowd, twilight relight and moving doors on multiple GPU classes. Gate on request-to-visible p95 and frame p99 together. Compare coefficients, visibility, cutout pixels, memory peak and stale-map count. Reject faster kernels with worse end-to-end availability.

Start with [test_probe_texture_upload](../../../tests/test_probe_texture_upload.py), [test_probe_relight_cache](../../../tests/test_probe_relight_cache.py), [test_probe_local_visibility](../../../tests/test_probe_local_visibility.py), [test_probe_pool_dispatch](../../../tests/test_probe_pool_dispatch.py), [test_vklayer_gpu_lighting](../../../tests/test_vklayer_gpu_lighting.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
