# Catalogue, equipment, windows and particle lights

**2026-12-29 · Review plan 13 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Unchanged.** Quality keeps equipment lighting with optional shadows. This pass leaves LocalLightLimit and emitter ranking to the separate selection work.

**Open.** Measure overlapping lights, off-screen influence, missing emitters and window transitions.

Static catalogue emitters, windows at night, held and equipment lights, particles, local glints and shared fog inputs. Track identity before ranking, batching or shadow selection.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce missing or late lights

1. [catalogue_lamps.inl:16–78](../../../src/vklayer/catalogue_lamps.inl#L16) schedules a region refresh at 48 yards and tests usability at 64. A missing file can still yield a region. Inspect `covers` at [catalogue_lamps_state.h:55–70](../../../src/vklayer/catalogue_lamps_state.h#L55). Start without a valid catalogue, publish it while stationary, then change metadata only. Require recovery without movement where transient failures are supported. Add a bounded retry for transient failures keyed by map and revision. Preserve a cheap negative cache for known absent maps. Test late completion after teleport and dusk quantization.
2. Hold an equipment lamp while changing pose and crossing an indoor boundary. Distinguish native emission from inferred particle colour. Verify owner exclusion, stable IDs, arrivals, removal and fog response. Check expanded banks only where supported at [native_more_light_renderer.h:25–38](../../../src/lights/native_more_light_renderer.h#L25). Do not infer emitter availability from an additive draw.
3. [d3d11_particle_lights.h:198–231](../../../src/d3d11/d3d11_particle_lights.h#L198) copies used point bytes and the colour atlas, then accepts recent packets aged one or two frames. Delay query completion through three frames and switch maps. Reject stale colour, measure missed flashes and test copying occupied rows only.

## Phase 2 — Shorten critical sections

[catalogue_lamps.inl:58–117](../../../src/vklayer/catalogue_lamps.inl#L58) holds host state around publication, override access and selection. Separate initial file load at [catalogue_lamps_state.h:119–143](../../../src/vklayer/catalogue_lamps_state.h#L119) from lock wait and pure ranking. Try immutable region and override snapshots, with validation on publication. Preserve one shared selection for direct and fog at [vk_layer_northlight.cpp:4661–4672](../../../src/vklayer/vk_layer_northlight.cpp#L4661). [local_light_selection.h:206–241](../../../src/lights/local_light_selection.h#L206) already rejects cheaply and uses a heap. Benchmark candidate scans, accepted lamps and projected overlap before changing layout.

## Phase 3 — Compare GPU binning with existing scissors

[local_lights.inl:61–119](../../../src/vklayer/local_lights.inl#L61) uses scissored batches. [world_effects_local_lighting.hlsl:68–118](../../../shaders/world_effects_local_lighting.hlsl#L68) repeats receiver work in overlaps. Sweep sparse and dense arrangements at equal counts. Compare current batches with stable per-tile GPU lists, one depth/normal reconstruction per receiver, per-light weights and separate shadow correction. Keep deterministic overflow fallback and the original fog/scattering order. CPU keeps catalogue loading, overrides and small selections. The [x86 microbenchmarks](../../investigations/x86-d3d9-effects-20261226.md) already show inexpensive small CPU lists.

## Verification and release decision

Use a street with windows through dusk, a moving torch, overlapping spells and empty countryside. Measure request-to-first-light, pose age, lock p95, tiles touched, shaded fragments and GPU cost. Require unchanged cutoff, intensity, native subtraction and lamp identity across preset changes.

Start with [test_local_light_selection](../../../tests/test_local_light_selection.py), [test_lamp_arrivals](../../../tests/test_lamp_arrivals.py), [test_equipment_lights](../../../tests/test_equipment_lights.py), [test_light_emitter_overrides](../../../tests/test_light_emitter_overrides.py), [test_light_scissor_pairs](../../../tests/test_light_scissor_pairs.py), [test_local_light_batches](../../../tests/test_local_light_batches.py), [test_particle_lighting_gpu](../../../tests/test_particle_lighting_gpu.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
