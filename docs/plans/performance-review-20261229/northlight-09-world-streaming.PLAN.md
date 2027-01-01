# World streaming, residency and publication

**2026-12-29 · Review plan 09 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Shared coverage checks cancel obsolete region loads without publishing partial geometry. Block reads, incremental memory accounting and texture indexing reduce assembly work.

**Open.** Measure the first usable geometry during fast travel, including cold storage and repeated boundary crossings.

Runtime world cache consumption. Trace a region from client position through worker planning and GPU publication. D3D9 provides the detailed budget example. Compare independent Vulkan and D3D11 consumers without coupling their resource owners.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prevent retry amplification

1. [world_mesh_publication.inl:215–240](../../../src/world/world_mesh_publication.inl#L215) and [world_mesh_publication.inl:260–288](../../../src/world/world_mesh_publication.inl#L260) prepare metadata before fallible retirement. Fill the retirement queue, delay consumption and attempt the same commit repeatedly. Count batch, range and point-tree copies and allocation attempts. Require the last complete generation to stay visible. If work repeats, reserve retirement capacity before expensive copies or retain one prepared result keyed by plan/build identity. Drop it immediately on invalidation. Test a map switch during denial.
2. [world_region_build.inl:28–38](../../../src/world/world_region_build.inl#L28) and [cpu_retirement.h:22–23](../../../src/core/cpu_retirement.h#L22) allow a worker wait under pressure. Log actual wait within the 250 ms allowance, separately from render-thread stalls. [world_streaming.h:21–25](../../../src/world/world_streaming.h#L21) specifies a 1 s retry for [failed mesh staging](../../../src/world/world_renderer.h#L1593) and [reset replay](../../../src/world/world_renderer.h#L1650). Separately fault-inject missing, corrupt and later restored tiles. Distinguish unsupported maps from transient load errors. Preserve suppression at [world_build_pipeline.inl:256–283](../../../src/world/world_build_pipeline.inl#L256).

## Phase 2 — Find the first drawable bottleneck

Trace request → admitted worker → decode → terrain → shadow plan → resident page reuse → seal ([world_region_build.inl:126–177](../../../src/world/world_region_build.inl#L126), [world_region_build.inl:314–443](../../../src/world/world_region_build.inl#L314)) → first upload → complete publication → first draw. At [world_renderer.h:5057–5094](../../../src/world/world_renderer.h#L5057) compare warm 2 MiB/1 ms, cold 4 MiB/2 ms and applicable native cold 6 MiB/3 ms allowances against actual submission. [world_mesh_publication.inl:293–327](../../../src/world/world_mesh_publication.inl#L293) adds nested page and material limits. Identify the first exhausted gate. Keep replay checkpoints distinct.

## Phase 3 — Reduce obsolete work

Prioritize still-visible pages by estimated remaining bytes, coalesce requests for identical immutable assets and cancel stale plans between tiles. Bound prefetch by x86 address space and live plus retired GPU bytes. Test one change at a time. CPU owns parsing, validation, dependency planning and I/O. Compare GPU expansion only for large packed vertex pages already consumed on GPU. Include dispatch, duplicate resident bytes and synchronization. Preserve the CPU mesh needed for probe tracing.

## Verification and release decision

Run a cold entry, repeated route, boundary oscillation, high-speed turn and A→B→A teleport with slow storage. Require lower request-to-first-draw p95, bounded retry copies and stable active geometry without a worse render p99. Feed file-format findings to [Installer, world cache and asset preparation](northlight-29-offline-cache.PLAN.md).

Start with [test_world_mesh_pages](../../../tests/test_world_mesh_pages.py), [test_mesh_buffer_store](../../../tests/test_mesh_buffer_store.py), [test_world_pressure_transition](../../../tests/test_world_pressure_transition.py), [test_uncached_map_skip_wiring](../../../tests/test_uncached_map_skip_wiring.py), [test_terrain_cache_capacity](../../../tests/test_terrain_cache_capacity.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
