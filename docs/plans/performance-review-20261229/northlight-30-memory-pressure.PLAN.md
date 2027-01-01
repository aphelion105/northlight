# Address space, memory pressure and cache retirement

**2026-12-29 · Review plan 30 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Shared scene assembly counts appended storage once and verifies candidate texture matches byte for byte. D3D9 avoids a redundant pass over pressure-loaded textures.

**Open.** Measure x86 rebuild stalls and allocation peaks under sustained pressure.

D3D9 memory admission and especially the 32-bit client. Keep virtual address space, committed CPU storage, GPU allocation and active versus retired ownership separate. Vulkan image lifetime belongs to [Render targets, temporal history and GPU lifetime](northlight-03-resource-history.PLAN.md).

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove recovery and reject stale measurements

1. [memory_guard.h:13–29](../../../src/core/memory_guard.h#L13) defines entry below 160 MiB largest region or 400 MiB available and higher recovery thresholds. Feed a trace with adequate aggregate memory but severe fragmentation. Contrast it with one failed high-demand build on an otherwise healthy client. [memory_guard.h:76–108](../../../src/core/memory_guard.h#L76) distinguishes demand-only pressure from reduced caps and handles surface suspension separately. Require one bounded response, correct recovery and no cache-size oscillation.
2. Start a sampler walk before trim, complete it afterwards, then complete a genuinely newer walk. Verify only the fresh observation informs fragmentation recovery. Include tick wrap, shutdown during retirement and repeated map switches. Test return of water and lens rendering near the separate 192/30 and 256/40 MiB boundaries for available and largest regions.
3. [memory_admission_probe.h:109–149](../../../src/core/memory_admission_probe.h#L109) validates hints, limits optional retries and retains a full walk for mandatory requests. Force stale, malformed and occupied hints. Require no optimistic allocation based on remembered size and no rejection of smaller eligible work during the 100 ms delay.

## Phase 2 — Identify the stall and its consequences

Log decision, sample age, largest block, aggregate available, request size, bytes released and time until every suspended consumer returns. Normal sampling is 3 s, low-memory sampling 1 s, recovery hold 10 s and trim cooldown 20 s under the default policy. Separate policy delays from actual work. [world_memory_guard.inl:104–125](../../../src/world/world_memory_guard.inl#L104) already times preparation quiescence, terrain, snapshots, free pools, replay GPU cache, idle mesh pages and rigid data. Include subsequent cold rebuild frames and lost cache hits.

## Phase 3 — Test staged reclamation

Compare releasing unused CPU metadata in bounded retirement batches against synchronous destruction on noncritical transitions. Preserve immediate reclamation for critical pressure, actor preparation exclusion, active page pins and device-thread release rules. Order candidates by measured releasable bytes and rebuild cost. Test whether shrinking pooled storage simply moves allocations to the next frame. Keep address checks on CPU. GPU residency helps only if an unnecessary host mirror can be removed without forcing later readback, as in [Normal generation, parallax and displacement](northlight-22-material-relief.PLAN.md).

## Verification and release decision

Repeat a multi-zone route until memory plateaus. Report p99 trim and rebuild time, largest region after release, recovery delay, working set and missing effects. Reject faster trimming that causes repeated cold loads, stale references or failed mandatory allocations. Check x64 independently.

Start with [test_memory_guard](../../../tests/test_memory_guard.py), [test_memory_admission_probe](../../../tests/test_memory_admission_probe.py), [test_x86_memory_window](../../../tests/test_x86_memory_window.py), [test_world_pressure_transition](../../../tests/test_world_pressure_transition.py), [test_surface_memory_admission](../../../tests/test_surface_memory_admission.py), [test_snapshot_retirement](../../../tests/test_snapshot_retirement.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
