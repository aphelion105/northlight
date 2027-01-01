# Geometry capture, model normals and crowds

**2026-12-29 · Review plan 06 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Measured.** A dense D3D9 sample captured 3,032 normals in the original draw and replayed six packets in five batches. This leaves little to gain from repacking that sample.

**Open.** Measure snapshot bandwidth and transform reuse across more poses and camera angles.

D3D9 capture and replay, x86 accelerated engine work, and shared geometry consumed by AO, GI, shadows and materials. Treat pose age and source lifetime as correctness constraints.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Fault and ownership tests

1. [world_shadow_experiment.inl:142–187](../../../src/world/world_shadow_experiment.inl#L142) dispatches preparation and handles pressure. Separate the [join from the remaining inline range](../../../src/world/world_shadow_experiment.inl#L209). [prepare_worker.h:157](../../../src/replay/prepare_worker.h#L157) and [prepare_worker.h:277–289](../../../src/replay/prepare_worker.h#L277) provide the worker deadline. Hold the worker past the watchdog and fail quarantine allocation. Measure whether the caller then spins until the worker settles. First reserve a safe retirement handle before dispatch or choose inline preparation under pressure. Never race fallback writes against an active worker.
2. [device_draw_submission.inl:2](../../../src/proxy/device_draw_submission.inl#L2) and [draw_capture_route.h:21–68](../../../src/proxy/draw_capture_route.h#L21) separate terrain bounds, material, normal, world and water consumers. Exercise all draw adapters, including short-lived user pointers, discard locks, index rebasing, identical addresses with changed content and palette-only changes. Require exact current camera and pose, safe rejection of unknown layouts and no leftover capture when the final consumer disappears.

## Phase 2 — Reduce bytes and replay work

For zero, one and several consumers count snapshot bytes, cache hits, allocations, distinct palettes, repeated binds and GPU upload bytes. [model_normal_replay.inl:87–185](../../../src/proxy/model_normal_replay.inl#L87) already reuses meshes and groups compatible draws. Isolate remaining misses by revision. Test compact index/count/material records over immutable shared spans with cold diagnostic data separate. Compare CPU cache misses, copy time, fallback counts and retained memory on x86. Keep adjacent ordering and native alpha.

## Phase 3 — Move only complete GPU workloads

[actor_scene_job.h:127–147](../../../src/replay/actor_scene_job.h#L127) and [actor_deformation.h:545–556](../../../src/replay/actor_deformation.h#L545) produce CPU-transformed data for several consumers. Trial vertex skinning from resident bind pose plus current palette for GPU-only replay. Preserve CPU data when building BVHs or bounds. Compare one transform reused by several passes against repeated vertex work. Check blend weights, rigid bones, cutouts and off-camera casters.

For the x86-only engine mode ([native_engine_mode.h:3–21](../../../src/core/native_engine_mode.h#L3)), measure frozen particle jobs reaching first-use deadlines at [particle_emitter_groups.h:268–316](../../../src/proxy/particle_emitter_groups.h#L268) and [particle_emitter_groups.h:361–378](../../../src/proxy/particle_emitter_groups.h#L361). Adjust batch width by work. Prototype instanced quad expansion only for compatible layouts. Preserve substep, callback and seed order at [particle_motion_groups.h:85–105](../../../src/proxy/particle_motion_groups.h#L85).

## Verification and release decision

Compare stationary and turning crowds. Use `crowd8` and `crowd128`, then the separate `crowd512` stress case. Isolate engine scheduling with [plan 31](northlight-31-engine-workers.PLAN.md). Record producer and replay p95, queue waits, late jobs and GPU time. [Earlier instancing comparisons](../../investigations/gamescene-instancing-20261213.md) show why draw count alone is insufficient. Reject any pose lag or p99 regression.

Start with [test_capture_handoff](../../../tests/test_capture_handoff.py), [test_model_normal_native_gpu](../../../tests/test_model_normal_native_gpu.py), [test_replay_gpu_cache](../../../tests/test_replay_gpu_cache.py), [test_prepare_worker](../../../tests/test_prepare_worker.py), [test_actor_scene_job](../../../tests/test_actor_scene_job.py), [test_particle_quads](../../../tests/test_particle_quads.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
