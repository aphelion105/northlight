# Sun, moon, actor, contact and blob shadows

**2026-12-29 · Review plan 12 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Static sun and moon casters now use conservative bounds. D3D9 and D3D11 join compatible contiguous runs. Vulkan skips invisible pages within one draw.

**Open.** Compare coverage and long frames while changing reach and moving the camera.

Directional cascades, terrain, grass, dynamic character detail, screen contact and native round shadows. Validate each producer independently, then measure their interactions as the active source changes.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Correctness and recovery

1. **Extended terrain refusal.** [terrain_shadow_casters.inl:36–49](../../../src/vklayer/terrain_shadow_casters.inl#L36) returns a default arena carrying only the rejection flag on an early load failure. The later pack path records reach. [terrain_shadow_casters.inl:94–105](../../../src/vklayer/terrain_shadow_casters.inl#L94) passes the returned reach to [terrain_reach_fallback.h:88–95](../../../src/world/terrain_reach_fallback.h#L88), which rejects a non-extended value. [static_sun_far.inl:123–134](../../../src/vklayer/static_sun_far.inl#L123) schedules a 3 s retry for empty results. Force `RegionGeometryLimit` during loading and an independent [arena byte limit refusal](../../../src/vklayer/static_sun_far.inl#L23) during packing. Require the same immediate base-reach retry on an extended memory refusal and ordinary backoff on missing tiles or base failure. Retain requested map, cell, generation and reach on failure. Ignore late A refusals after B becomes active.
2. **Detail hysteresis.** [actor_shadow_draw.inl:238–271](../../../src/vklayer/actor_shadow_draw.inl#L238) selects for each source. [actor_shadow_selection.inl:263–312](../../../src/vklayer/actor_shadow_selection.inl#L263) swaps a shared membership set. Reverse sun/moon order with roots across their different stay margins. Require identical masks per source. Split history by source if order matters. Share only immutable decoded records. Preserve current bones, off-camera casters, fine alpha, far coverage and mount grouping.
3. **Blob isolation.** [blob_shadow.inl:54–72](../../../src/vklayer/blob_shadow.inl#L54) uses process-level handle maps and thread-local binding state. Test two devices with equal raw handles, interleaved command buffers, pool resets and image replacement against [blob_shadow.inl:246–265](../../../src/vklayer/blob_shadow.inl#L246) and [blob_shadow.inl:329–356](../../../src/vklayer/blob_shadow.inl#L329). Require independent fade and native fallback. Scope identity to device and recording generation if cross-talk appears.
4. Discard a newly recorded cascade and invalidate one source during a blend ([static_sun.inl:159–231](../../../src/vklayer/static_sun.inl#L159)). Preserve native shadows until valid replacements cover the receiver. Exercise grass on supported paths and terrain-shadow suppression independently. Include the [D3D11 daylight regression](../../investigations/d3d11-actor-shadow-detail-daytime-20261228.md) as a control.

## Phase 2 — Expose scheduling delays

Time near/far requests, worker completion, arena upload, first usable map, reuse age and fade. [actor_shadow_selection.inl:32–54](../../../src/vklayer/actor_shadow_selection.inl#L32) feeds a broad world interval to actor selection. Inject unrelated fog cost with identical actor workload. Compare radius, exclusions and frame time with actor-only attribution. Record D3D9 terrain joins at [world_directional_pass.inl:335](../../../src/world/world_directional_pass.inl#L335). Avoid accounting for worker time twice.

## Phase 3 — Reduce caster and filter work

[static_sun.inl:76–86](../../../src/vklayer/static_sun.inl#L76) draws an arena by face count. Compare conservative CPU page ranges against GPU light-space compaction and indirect drawing for resident static geometry. Preserve off-screen blockers, reversed depth and cutouts. Reuse converted maps at [static_sun_receiver.inl:30–36](../../../src/vklayer/static_sun_receiver.inl#L30) only while the source and actor revisions match.

Profile blocker search and widened PCSS separately at [world_effects_shadow_sampling.hlsl:79–139](../../../shaders/world_effects_shadow_sampling.hlsl#L79). Preserve blocker statistics even at zero tent weight. Keep the existing lit-tile exit at [world_effects_actor_shadows.hlsl:67–105](../../../shaders/world_effects_actor_shadows.hlsl#L67). For [contact_shadows.hlsli:22–61](../../../shaders/contact_shadows.hlsli#L22) try reusing identical depth texels while recomputing each projected gap and edge test.

## Verification and release decision

Fly over a reach boundary, turn through foliage and follow a mounted actor at sunrise. Compare caster counts, map age, near/far seams, contact detachment and p99. Require identical fallback decisions and no repeated refusal loop. Report filter wins independently of any changes to caster admission.

Start with [test_terrain_reach_fallback](../../../tests/test_terrain_reach_fallback.py), [test_static_sun_rejection](../../../tests/test_static_sun_rejection.py), [test_actor_shadow_selection](../../../tests/test_actor_shadow_selection.py), [test_shadow_crowd](../../../tests/test_shadow_crowd.py), [test_grass_shadow_gpu](../../../tests/test_grass_shadow_gpu.py), [test_blob_shadow_toggle](../../../tests/test_blob_shadow_toggle.py), [test_vklayer_gpu_lighting](../../../tests/test_vklayer_gpu_lighting.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
