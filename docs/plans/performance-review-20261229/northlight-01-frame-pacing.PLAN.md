# Frame pacing, profiler attribution and adaptive quality

**2026-12-29 · Review plan 01 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Measured.** Matched Dalaran Present intervals to physical draw counts in separate diagnostic runs. Shader totals reconciled with the device counters.

**Open.** Attribute long frames during travel and camera turns. Measure profiler overhead on each host.

All five paths. Establish which processor or queue delays a completed frame before allocating work to an effect. Track the age of the image and of asynchronously produced data independently.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Correct the timing boundaries

1. **Present attribution.** [vk_layer_northlight.cpp:6712–6753](../../../src/vklayer/vk_layer_northlight.cpp#L6712) ends `PresentPrep` before `overlayPresent`. The scope called `PresentCall` wraps the overlay, HDR conversion and the final driver call ([settings_overlay.inl:528–577](../../../src/vklayer/settings_overlay.inl#L528), [hdr_wsi.inl:338–411](../../../src/vklayer/hdr_wsi.inl#L338)). The [pacing guide](../../x64-vulkan-layer.md#frame-pacing-lines) describes the last part as driver time. First inject independent delays in panel drawing, conversion and a fake downstream present. Require each to move only its own subcounter and their inclusive parent. Keep the existing aggregate for log readers. Separate queue ordering, fence waits, recording, submit and driver present. Update the guide alongside the parser.
2. **Partial sample bias.** [effect_host.inl:462–480](../../../src/vklayer/effect_host.inl#L462) sums available timestamps even on overflow. [effect_host.inl:527–571](../../../src/vklayer/effect_host.inl#L527) advances the controller on a nonnegative total without checking `partial`. Replay equal-cost serials with one expensive timestamp missing, a full ring and out-of-order results. Require that incomplete samples cannot earn a quality increase. Use a synthetic 4 ms budget at level 1. Submit 2.5 seconds of partial 1 ms reports with a missing 4 ms stage. Compare with complete 1 ms reports and complete 5 ms reports. Only the complete low-cost series should qualify for recovery. Expose coverage and age. Evaluate holding the level until a complete eligible sample arrives. Verify recovery after timing resumes and no indefinite freeze on repeated overflow.
3. **Blind spots.** Compare D3D9 capture and depth resolve before [device_frame_effects.inl:25–113](../../../src/proxy/device_frame_effects.inl#L25) with the timed deferred work. Keep Vulkan WSI outside the current effect budget. Label start/end boundaries in each backend and show unmeasured stages explicitly.

## Phase 2 — Follow one delayed frame

Join client snapshot, producer enqueue, replay dequeue, world recording, driver submit, GPU begin/end, acquire and present by serial. For GPU time use nonblocking query results mapped to the original recording. Treat an absent reading differently from a zero-duration interval. [frame_pacing.h:72–134](../../../src/vklayer/frame_pacing.h#L72) flags concurrent and spanning samples over 600 presents. Keep those frames in tail statistics and exclude them from residual attribution. World recording contains GI and point shadows, which contain actor work. Count nested spans once.

## Phase 3 — Test the controller under load

[gpu_budget.h:10–21](../../../src/core/gpu_budget.h#L10) sets 0.3 s smoothing, 0.5 s down pressure, 0.25 s settling and 2–32 s recovery. Play identical CPU-limited, GPU-limited and capped traces. Compare fixed quality first. Then test a GPU-pressure condition on stock Vulkan, where the controller currently assumes pressure. Separate delayed measurements from intentional hold times. CPU retains feedback policy. GPU supplies timestamps without a synchronous drain.

## Verification and release decision

Measure diagnostics off/on and overlay closed/open. Publish p50/p95/p99, invalid and partial counts, level dwell time and missed frame budgets. Reject a faster run bought by reduced effective quality or missing samples. Validate raw timestamps against one known injected-delay trace.

Start with [test_gpu_budget](../../../tests/test_gpu_budget.py), [test_gpu_budget_wiring](../../../tests/test_gpu_budget_wiring.py), [test_performance_monitor](../../../tests/test_performance_monitor.py), [test_gameplay_benchmark](../../../tests/test_gameplay_benchmark.py), [test_five_path_perf](../../../tests/test_five_path_perf.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
