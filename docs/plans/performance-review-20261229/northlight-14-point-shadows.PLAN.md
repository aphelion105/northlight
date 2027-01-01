# Lamp shadow cubes, held lights and moving casters

**2026-12-29 · Review plan 14 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Measured.** A Dalaran lamppost replay under load had no valid model bounds for two cube updates. The third update could check which triangles belonged to the lamp itself. Depth changed on five faces at the same light position and radius. The preset test now uses a fixed amount of work for native lamp bounds, requires valid bounds on every pass and compares all six faces exactly. The live renderer keeps its time budget.

**Open.** Measure time to the first correct cube during camera turns and check whether late model bounds cause visible self-shadowing in live play.

Point and held-light shadow caches. Separate static scenery, dynamic actor merges and receiver subtraction from ordinary local lighting. Count freshness per cube face.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Remove map-change stalls and stale face risk

1. [catalogue_point_shadow.inl:75](../../../src/vklayer/catalogue_point_shadow.inl#L75) launches work with `std::launch::async`. [point_shadow_cubes.inl:178–184](../../../src/vklayer/point_shadow_cubes.inl#L178) avoids dropping busy work during lookahead, but [point_shadow_cubes.inl:241–247](../../../src/vklayer/point_shadow_cubes.inl#L241) clears active and lookahead futures on map change. The last future can wait for completion. Block the A loader on a test latch, switch to B, measure return before releasing the latch from the harness. Avoid fixture-only synchronous waiting at [catalogue_point_shadow.inl:157](../../../src/vklayer/catalogue_point_shadow.inl#L157). If blocked, cancel cooperatively and retire jobs in a bounded device queue away from recording. Test repeated teleports, byte caps and final drain. [The lookahead delay control](../../../src/vklayer/catalogue_point_shadow.inl#L19) can inject a 50 ms delay in the fixture. Count stale imports and time [upload under the host lock](../../../src/vklayer/catalogue_point_shadow.inl#L24) separately. A moved held-light job can reach upload before its key is compared. Test skipping that upload when it cannot enter the library.
2. `schedule.commit` at [point_shadow_cubes.inl:309](../../../src/vklayer/point_shadow_cubes.inl#L309) is separate from execution confirmation at [point_shadow_cubes.inl:234–237](../../../src/vklayer/point_shadow_cubes.inl#L234). Discard a fresh cube recording and set a long refresh interval. Delay more than the eight records in [lamp_kept_faces.h:8–34](../../../src/vklayer/lamp_kept_faces.h#L8). Assert no uninitialized face is sampled, no stale actor remains and the next required update stays eligible. Track planned, submitted and reusable generations separately on failure.

## Phase 2 — Explain visible update lag

Log selection → caster cache → upload → scheduled faces → executed faces → first fully correct receiver. Distinguish the 3 s failure retry, refresh interval, adaptive hold, CPU budget and actor merge limit. Sweep 1/2/3/6 faces per frame. Only an unchanged, usable cube with matching cache cycles through `ceil(6 / facesPerFrame)` eligible groups. [Other cases schedule all six](../../../src/lights/point_shadow_schedule.h#L38). The stock layer has no cold cube count limit. Count actual age under camera turns. Capture time under object tracking in [lamp_actor_shadow.inl:32–141](../../../src/vklayer/lamp_actor_shadow.inl#L32) and invalidation at [lamp_actor_shadow.inl:314–347](../../../src/vklayer/lamp_actor_shadow.inl#L314).

**Cycle timestamp discrepancy.** [FaceCycle](../../../src/lights/point_light_shadow.h#L127) defines the first refresh time. [D3D9](../../../src/world/world_point_rendering.inl#L815) commits `startedAt`, while [stock Vulkan](../../../src/vklayer/point_shadow_cubes.inl#L308) commits the final group time. Simulate six groups 16 ms apart and a 100 ms period with no holds. The two origins differ by 80 ms. Test actual next eligibility, age of the oldest face and changed mesh generations before deciding whether to align them.

## Phase 3 — Reduce duplicated work

[catalogue_point_shadow.inl:115–148](../../../src/vklayer/catalogue_point_shadow.inl#L115) parallelizes classification before an ordered merge. Compare CPU compact runs with GPU face-mask generation and prefix compaction only for already-resident geometry. Preserve 16,384/32,768 face limits, conservative held crops and whole-cube rejection on overflow. Avoid CPU mask readback. Test static placement instancing grouped by model and batch at [d3d11_shadows.h:221–253](../../../src/d3d11/d3d11_shadows.h#L221). Preserve emitter exclusion, face digests and the [D3D11 changed-cube limit](../../../src/d3d11/d3d11_shadows.h#L321). Profile the existing narrow/wide PCF switch at [point_shadow_filter.hlsli:79–123](../../../shaders/point_shadow_filter.hlsli#L79) and per-lamp subtraction at [point_shadow_cubes.inl:395–438](../../../src/vklayer/point_shadow_cubes.inl#L395).

Only after [Probe GI, acceleration structures and atlas updates](northlight-10-probe-gi.PLAN.md) establishes a resident acceleration structure, compare static ray queries with cached static faces while retaining actor shadows. Include GPU contention and alpha tests.

## Verification and release decision

Repeat the [Duskwood baseline](../vulkan/vulkan-point-lights-performance.PLAN.md) with lamp counts, identities and face coverage fixed. Check seams, held-light self-shadow, cold misses and recovery p99. Reject a gain from lighting a scene with fewer valid shadows.

Start with [test_point_shadow_schedule](../../../tests/test_point_shadow_schedule.py), [test_lamp_actor_casters](../../../tests/test_lamp_actor_casters.py), [test_m2_lamp_self_shadow](../../../tests/test_m2_lamp_self_shadow.py), [test_point_shadow_visibility_gpu](../../../tests/test_point_shadow_visibility_gpu.py), [test_vklayer_gpu_lighting](../../../tests/test_vklayer_gpu_lighting.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
