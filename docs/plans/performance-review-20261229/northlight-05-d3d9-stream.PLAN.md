# D3D9 command stream, queries and frame latency

**2026-12-29 · Review plan 05 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Measured.** The x86 trace separates the wait for replay to drain from the wake-up and replay costs. Queue depth and query ordering stayed unchanged.

**Open.** Measure input age and tail latency across queue depths.

D3D9 x86 and x64, native drivers and DXVK. Locate latency between the game producer and actual GPU completion. Keep command order, message dispatch and query semantics observable.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove completion semantics

1. [stream_query_proxy.inl:105–136](../../../src/stream/stream_query_proxy.inl#L105) branches pending EVENT/FLUSH to `pumped` and returns for a completed event before another FLUSH branch. Instrument branch hits under issue, immediate poll, reissue before completion, reset, invalid flags, null output and device loss. If the second branch is unreachable, remove it only after proving the path at [stream_query_proxy.inl:149–225](../../../src/stream/stream_query_proxy.inl#L149) handles all supported combinations. This cleanup has no assigned speedup.
2. Stall producer and replay separately. Send a window message during a pumped wait. Require the exact event generation and real native result before success. Keep occlusion counts separate from EVENT readiness. Never synthesize completion to improve wait statistics.

## Phase 2 — Attribute the tail

[command_queue.h:190–205](../../../src/stream/command_queue.h#L190) and [command_queue.h:544–562](../../../src/stream/command_queue.h#L544) separate backpressure, synchronization and Present. Record bytes and frames ahead, post, first dequeue, replay reaching the event, first native issue, last pending poll, completion and return. [query_poll.h:164–195](../../../src/stream/query_poll.h#L164) has a 16 ms EVENT/FLUSH window and microsecond polling intervals. The initial spin and pumped timeout are bounds. Measure realized wait, wake jitter and CPU use separately.

A [historical Dalaran run](../../investigations/dalaran-crowd128-20261214.md) spent 11.57 of 14.37 ms of event wait before replay reached the event. Reproduce the split before changing polling. If backlog dominates, test earlier publication of complete batches at synchronization boundaries. If native completion dominates, time the GPU work ahead of it. If wake delay dominates, compare event notification with the existing cadence.

## Phase 3 — Tune queue depth independently

Sweep `CommandStream` and supported `StreamFramesAhead` values with frame skipping separately controlled. Keep input sample → first draw using that input → submit → presented serial. Record dropped presents and queue occupancy. Keep validation, snapshots and polling on the CPU. Move draw preparation to GPU only through [Geometry capture, model normals and crowds](northlight-06-geometry-replay.PLAN.md) where no ordered return is required.

## Verification and release decision

Compare uncapped, VSync and message-heavy resize runs on both architectures. Reject higher p99 input age, increased busy polling, reset hangs, wrong query data or dropped-frame bias even if mean throughput rises.

Start with [test_event_budget](../../../tests/test_event_budget.py), [test_event_query_express](../../../tests/test_event_query_express.py), [test_event_terminal_reuse](../../../tests/test_event_terminal_reuse.py), [test_stream_idle_attribution](../../../tests/test_stream_idle_attribution.py), [test_query_poll_latency](../../../tests/test_query_poll_latency.py), [test_command_stream](../../../tests/test_command_stream.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
