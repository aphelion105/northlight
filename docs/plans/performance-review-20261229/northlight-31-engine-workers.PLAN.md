# x86 engine mode and animation scheduling

**2026-12-29 · Review plan 31 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Unchanged.** The accelerated x86 path is the Dalaran test configuration. The native worker schedule was held fixed.

**Open.** Measure native callback imbalance independently of renderer replay.

Original x86 Windows client, supported accelerated mode only. Separate client animation and model work from D3D9 command replay. Preserve the standard path and explicit diagnostic overrides.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove activation and current pose

1. [native_engine_mode.h:3–21](../../../src/core/native_engine_mode.h#L3) and [accelerated_crowd.h:8–19](../../../src/core/accelerated_crowd.h#L8) govern mode and packaged defaults. Check standard, accelerated, unsupported identity and explicit comparison controls at [renderer_backend_windows.h:188–225](../../../src/proxy/renderer_backend_windows.h#L188). Confirm the effective mode in each trace. Require native fallback with no partial activation and no changed x64 behaviour.
2. [native_m2_workers.h:69–117](../../../src/proxy/native_m2_workers.h#L69) collects roots, claims two at a time, lets the caller participate and joins running callbacks. Feed 127/128/129 and 8,192/8,193 synthetic roots plus attachments, invalid scene ownership and thread-pool allocation failure. Assert each eligible root is animated once, every child follows its owner, precision and thread context are restored, and no callback touches a recycled scene. Use alternating audit frames at [native_m2_workers.h:128–150](../../../src/proxy/native_m2_workers.h#L128). Never animate a live tree twice.
3. At [native_model_group.h:52–103](../../../src/proxy/native_model_group.h#L52) compare vertex ranges, packed bone rows and shader state against ordinary submission. Change one material or palette within a group. Require conservative fallback without stale equipment or visibility.

## Phase 2 — Quantify queue imbalance

Split enumeration, thread-pool creation, callback start delay, caller work, last-root tail and join. Compare 1/2/4/8 eligible lanes with simple scenery, equipped actors and mixed work. Count claims, late callbacks, per-thread CPU and cache misses. The cursor already has cache-line alignment. Compare the current two-root claims with larger early chunks and a small tail. Only reuse work objects if creation cost is material and shutdown drains every callback. Run with GI and replay workers simultaneously to expose oversubscription.

## Phase 3 — Limit GPU migration to downstream work

[renderer.cpp:4892–4906](../../../src/proxy/renderer.cpp#L4892) configures model and particle work. Keep client callbacks, pose selection and authoritative attachments on CPU. Share immutable pose data with compatible GPU skinning and particle expansion experiments in [Geometry capture, model normals and crowds](northlight-06-geometry-replay.PLAN.md). Include synchronization and any parallel CPU geometry still required for queries. Reject a design that reads the pose back each frame or increases queue age at [D3D9 command stream, queries and frame latency](northlight-05-d3d9-stream.PLAN.md).

## Verification and release decision

Compare standard and accelerated x86 on native and packaged DXVK using crowd8, crowd128 and crowd512 where supported. Match overrides and visible workload. Check stale-root counters, animation continuity, attached lights, producer p95, frame p99 and input age. Use [prior scaling evidence](../../investigations/x86-d3d9-cpu-20261227.md) only to choose cases.

Start with [test_native_model_install](../../../tests/test_native_model_install.py), [test_m2_visibility](../../../tests/test_m2_visibility.py), [test_m2_light_geometry](../../../tests/test_m2_light_geometry.py), [test_actor_pose_kernels](../../../tests/test_actor_pose_kernels.py), [test_job_system](../../../tests/test_job_system.py), [test_particle_quads](../../../tests/test_particle_quads.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
