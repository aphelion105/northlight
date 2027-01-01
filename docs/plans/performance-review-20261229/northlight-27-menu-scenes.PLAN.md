# Character selection, backdrop lighting and weather

**2026-12-29 · Review plan 27 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Partial.** Menu views share the neutral lighting path. The earlier capture and shelter ownership rules remain in force.

**Open.** Measure idle work and verify shelter against real backdrops.

Login and character selection on recognized backdrops. Measure the path to the first interactive menu separately from in-world frame time. Enable tests only for features actually provided on each route.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove scene identity

1. [menu_backdrop.inl:137–219](../../../src/vklayer/menu_backdrop.inl#L137) combines camera, draw evidence, colour/depth identity and world state. [menu_backdrop.inl:223–236](../../../src/vklayer/menu_backdrop.inl#L223) re-arms detection after leaving the world. Run A→B→A character selection, enter world, lose world data for one frame and log out. Include a flipped viewport and a UI-only draw. Require at most one weather injection on a proven backdrop and no carry-over into the world.
2. [menu_geometry.inl:38–70](../../../src/vklayer/menu_geometry.inl#L38) admits completed BVHs by scene string and collects a new packet after the deadline. Delay A's build through B and a new A with changed pose. Compare roof visibility with a fresh build. If scene equality accepts stale geometry, include capture generation and vertex revision. Keep empty or rejected geometry conservative. Test a failed job and teardown during build.
3. [d3d11_menu_lighting.h:65–111](../../../src/d3d11/d3d11_menu_lighting.h#L65) validates attachments and replay. Inject a non-replayable depth overwrite between actor and lighting. Require safe rejection or correct erasure of the occluded contribution. Verify recent point identities clear on scene change at [d3d11_menu_point_shadow.h:42–82](../../../src/d3d11/d3d11_menu_point_shadow.h#L42). Include unsupported depth formats and high sample counts.

## Phase 2 — Expose cold costs and idle churn

Measure time from first recognized draw to stable sky, shadow, weather and shelter. Separate shader warm-up, asset decode, first font upload and BVH publication. The stock capture has a 16,384-triangle bound and a 250 ms cadence ([menu_geometry.inl:6–13](../../../src/vklayer/menu_geometry.inl#L6), [menu_geometry.inl:49–63](../../../src/vklayer/menu_geometry.inl#L49)). Count captured bytes, rejected draws, rebuilds with identical input, lock wait and age of active geometry. Reuse an immutable BVH only with proven matching scene, transform and source data. Keep animated parts updated independently.

## Phase 3 — Limit GPU work

Trace actual snow, roof and mask inputs and draws at [menu_weather.inl:51–157](../../../src/vklayer/menu_weather.inl#L51). Reuse static art across compatible frames after initialization. Keep scene detection and small shelter queries on CPU. The [stock precipitation draw](../../../src/vklayer/menu_weather.inl#L123) runs a single procedural shader with the roof map disabled, then an optional lens pass. Measure fragment coverage before comparing sparse GPU quads if fill dominates. Preserve UI ordering. On unsupported routes verify clean native fallback without importing in-world lighting work.

## Verification and release decision

Compare the first five seconds, a minute idle, repeated character switches and login/logout. Track p99 interaction delay, recurring worker starts, retained resources and world contamination. Reject any improvement that suppresses supported menu weather or lighting.

Start with [test_menu_backdrop](../../../tests/test_menu_backdrop.py), [test_menu_scene](../../../tests/test_menu_scene.py), [test_glue_lighting_selection](../../../tests/test_glue_lighting_selection.py), [test_glue_emitters](../../../tests/test_glue_emitters.py), [test_weather_state](../../../tests/test_weather_state.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
