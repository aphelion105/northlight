# Normal generation, parallax and displacement

**2026-12-29 · Review plan 22 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Both D3D9 targets skip exhausted displacement searches when no local skin is valid and avoid redundant scissor writes during material capture.

**Open.** Quantify successful synchronous transfers and the reuse crossover.

Terrain, WMO walls, grass and M2 relief. Separate texture identity and map generation from geometry subdivision, material capture and shader sampling. Stock Vulkan preview coverage differs from the other routes.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove mixed-use cache behaviour

1. [auto_displacement_renderer.h:538–559](../../../src/water/auto_displacement_renderer.h#L538) restores a GPU-only height to CPU through `GetRenderTargetData` and `LockRect`. Use the same texture first on a GPU-eligible single layer, then on a CPU-required mixed draw. Repeat with overwrite, failed staging allocation and device reset. Check source revision, height polarity, binding restoration and the first visible geometry. Track every synchronous restore and classify by consumer.
2. [auto_displacement_renderer.h:1327–1392](../../../src/water/auto_displacement_renderer.h#L1327) limits builds per frame and can reuse previous geometry. Switch material, pose and distance at the limit. Require no incompatible fallback and a bounded delay before an eligible redraw. Record request-to-first-displaced frame and persistent starvation under many visible models.
3. [material_map_persistence.h:118–160](../../../src/water/material_map_persistence.h#L118) tracks busy work and events. Fail cache read, write and reset while a map is pending. Compare warm versus regenerated normals and mips. Never let optional persistence create a render-thread wait or publish a stale height.

## Phase 2 — Remove the CPU round trip selectively

Use the existing memory counters at [auto_displacement_renderer.h:762–764](../../../src/water/auto_displacement_renderer.h#L762). Compare a bounded CPU height copy for demonstrated mixed use with regeneration from owned source bytes. Include additional MiB and x86 pressure. Preserve pure GPU residency for GPU-only textures. [auto_normal_cache.h:365–387](../../../src/water/auto_normal_cache.h#L365) and [d3d11_materials.h:173–181](../../../src/d3d11/d3d11_materials.h#L173) already have GPU generation. Avoid porting those stages twice.

## Phase 3 — Limit geometry and pixel amplification

Measure source versus emitted vertices, indexed reuse and screen coverage. Keep UV/topology validation on CPU. On capable paths retain GPU tessellation and move only invariant per-patch work out of repeated evaluation. [stock_wall.tesc:17–40](../../../src/vklayer/stock_wall.tesc#L17) intentionally uses 960×540 reference factors. Compare with [d3d11_displacement.hlsl:28–59](../../../src/d3d11/d3d11_displacement.hlsl#L28) at several resolutions without silently changing detail. Check adjacent edge equality, off-screen bounds and height sampling at [stock_wall.tese:37–78](../../../src/vklayer/stock_wall.tese#L37).

Profile primary parallax and self-shadow steps separately at [auto_parallax.hlsl:33–59](../../../shaders/auto_parallax.hlsl#L33) and [MaterialRelief.glsl:57–79](../../../scripts/integrations/wowdecomp/shaders/MaterialRelief.glsl#L57). Test skipping secondary rays when their contribution is provably zero. Preserve cavity and final gradients. Inspect compiled loops and sampler pressure on SM3.

## Verification and release decision

Use a close wall, sloped terrain, skinned model and fast material changes. Compare silhouettes, UV direction, seam pixels and shadow alignment. Reject lower CPU time with greater tail latency, unbounded CPU retention or a lower effective tessellation setting.

Start with [test_displacement_subdivision](../../../tests/test_displacement_subdivision.py), [test_displacement_sampler_reuse](../../../tests/test_displacement_sampler_reuse.py), [test_material_wall_bounds](../../../tests/test_material_wall_bounds.py), [test_material_disk_gpu](../../../tests/test_material_disk_gpu.py), [test_auto_normal_reuse_gpu](../../../tests/test_auto_normal_reuse_gpu.py), [test_material_pose_handoff_gpu](../../../tests/test_material_pose_handoff_gpu.py), [test_vklayer_gpu](../../../tests/test_vklayer_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
