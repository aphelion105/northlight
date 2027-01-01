# Spells, translucent fog and foreground protection

**2026-12-29 · Review plan 20 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Partial.** D3D9 reuses known sampler identities during spell feedback checks. Unobserved stages still query the device.

**Open.** Measure split cost and fallback duration with overlapping spells.

Transparent spell and particle rendering, fog evaluation, names, nameplates and quest markers. Preserve ordering, additive versus alpha blending and the world-to-interface boundary.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Make ordering errors reproducible

1. [spell_layer.h:82–142](../../../src/proxy/spell_layer.h#L82) classifies depth writers, deferred draws and ordering hazards. Capture an additive spell, an intervening no-Z colour draw, a texture overwrite, a failed replay and a frame ending before the normal boundary. Require native order, one draw per effect, safe snapshot lifetime and restoration after every drain. Check translucent cobwebs separately from additive fire using the [existing investigation](../../investigations/cobweb-unfogged-spell-fog-20261219.md).
2. [spell_fog_early.inl:131–160](../../../src/vklayer/spell_fog_early.inl#L131) validates secondary stamps. [spell_fog_consumer.inl:328–417](../../../src/vklayer/spell_fog_consumer.inl#L328) leases and publishes a curve to eligible recordings. Feed a stale secondary, mismatched framebuffer, reused descriptor set, exhausted slot and inline resume. Require safe native fallback with no cross-frame curve or double attenuation. Validate SPIR-V entry-point interfaces and version-specific rewrites on each accepted shader.
3. [vk_layer_northlight.cpp:5067–5081](../../../src/vklayer/vk_layer_northlight.cpp#L5067) restores names from the original image before lens effects. Test thin glyphs crossing both water and a spell, translucent shadows under names, MSAA quest markers and HDR text. Keep D3D11 original-sample handling in [D3D11 draw interception, copies and readback](northlight-07-d3d11-host.PLAN.md). Never substitute the later bloom image for the original.

## Phase 2 — Measure deferral and recovery

Count classified, deferred, replayed and rejected draws, state deltas, bytes materialized at conflicts, early render-pass splits and load/store traffic. Record time from capture to replay separately from frames spent bypassing the layer. [spell_layer.h:42–43](../../../src/proxy/spell_layer.h#L42) and [spell_layer.h:159–192](../../../src/proxy/spell_layer.h#L159) use 30 cooldown frames, rising to 120 for capacity failures, paused under pressure. Test 30 versus 120 Hz and repeated pressure. Solve the capacity cause before shortening a protective interval.

## Phase 3 — Choose where to evaluate fog

[spell_fog.h:18–19](../../../src/sky/spell_fog.h#L18) uses six reference distances. [spell_fog_march.h:15](../../../src/sky/spell_fog_march.h#L15) defines 24 regional or 48 imported steps. Keep small CPU fits where admission uses the results, as in [d3d11_spell_fog.h:93–115](../../../src/d3d11/d3d11_spell_fog.h#L93). Cache only identical medium, camera, time and bank inputs. For large batches compare GPU evaluation from the existing 64-wide curve at [spell_fog_curve.inl:102–130](../../../src/vklayer/spell_fog_curve.inl#L102) with direct per-fragment integration. Keep consumer data on GPU. Compare near and far interpolation error and divergence.

## Verification and release decision

Run overlapping spell, dense raid, marker and empty scenes. Preserve hue, alpha and occlusion in pre-UI and final images. Report split count, replay p95, GPU curve cost and time to resume after one forced overflow. Reject reduced coverage or repeated draw fallback.

Start with [test_spell_layer](../../../tests/test_spell_layer.py), [test_spell_fog_fit](../../../tests/test_spell_fog_fit.py), [test_d3d11_spell_phase](../../../tests/test_d3d11_spell_phase.py), [test_name_mask](../../../tests/test_name_mask.py), [test_vklayer_gpu_atmosphere](../../../tests/test_vklayer_gpu_atmosphere.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
