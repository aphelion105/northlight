# Settings service, live preview and overlay

**2026-12-29 · Review plan 26 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Settings snapshots share field and page indices. The service builds regional columns directly and retires replaced snapshots off the render thread.

**Open.** Measure preview-to-pixel latency under concurrent recording.

In-game settings, profile changes, hotkeys, live comparison, emitter controls and monitoring. CPU publication and panel responsiveness matter even when the GPU is idle.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Test publication as a transaction

1. [settings_service.h:112–142](../../../src/settings/settings_service.h#L112) builds previews and guards commits against external edits. [settings_service.h:195–224](../../../src/settings/settings_service.h#L195) prioritizes commits and profile work. Queue a slow preview, save a newer value, change the display, cancel preview and shut down. Assert the final effective, acknowledged and persisted revisions, including the independent introduction acknowledgement. A stale preview must never override a completed save.
2. [layer_settings.inl:146–168](../../../src/vklayer/layer_settings.inl#L146) assigns quality and HDR before allocating a celestial table and acknowledges before updating water. Inject allocation failure and a failed dependent update. Check that the next world frame cannot observe mixed revisions. If reproduced, build a complete immutable next state, publish at one boundary and distinguish separately versioned water failure from success. Preserve restart-only settings and English messages.
3. [settings_overlay.inl:252–267](../../../src/vklayer/settings_overlay.inl#L252) waits on a reused image slot. Force timeout, failed submit, same-image reuse, resize and device loss. Verify that pending buffers stay alive and downstream wait semaphores are consumed exactly once. Keep recovery and teardown independent of normal frame timing.

## Phase 2 — Shorten preview latency

Measure key input → draft → coalesced worker job → file read and parse → publish → host acknowledgement → first frame using the revision. The worker already coalesces previews. `doPreview` calls `load(false)` and can reload fields. Profile rapid slider changes with many regions and presets. Test reusing parsed immutable documents keyed by validated file revision and active profile. Keep external edit detection, commit validation and writes on the worker. Measure lock hold, allocation bytes and discarded preview generations.

## Phase 3 — Reduce present-path overhead

At [layer_settings.inl:848–910](../../../src/vklayer/layer_settings.inl#L848) separate warm-up activity, monitor sampling, input, emitter list filtering and UI build. [settings_overlay.inl:528–577](../../../src/vklayer/settings_overlay.inl#L528) includes command recording and an additional submit. Compare closed, open idle, search, scroll and graphs. Test clipped row generation and cached labels keyed by revision. Avoid rebuilding immutable font data. The 2 s limit at [settings_overlay.inl:17](../../../src/vklayer/settings_overlay.inl#L17) is an exceptional timeout. Consider skipping an optional late overlay only when synchronization and input state remain valid. Keep settings work on CPU and rasterization on GPU.

## Verification and release decision

Compare preview-to-pixel p95 and close-to-idle time on proxy, ReShade and Vulkan hosts. Test failed save, held Compare where supported, master toggle, input focus and multiple windows. Preserve all prior settings on failed commit and quantify diagnostics overhead separately.

Start with [test_settings_service](../../../tests/test_settings_service.py), [test_live_settings](../../../tests/test_live_settings.py), [test_settings_overlay](../../../tests/test_settings_overlay.py), [test_settings_overlay_gpu](../../../tests/test_settings_overlay_gpu.py), [test_vklayer_settings_fields](../../../tests/test_vklayer_settings_fields.py), [test_vklayer_water_settings](../../../tests/test_vklayer_water_settings.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
