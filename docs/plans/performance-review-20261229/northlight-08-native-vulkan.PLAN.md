# Source-linked Vulkan frame and submission ownership

**2026-12-29 · Review plan 08 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Partial.** The linked Vulkan integration uses the shared wide bloom and compact lens data. Its submission policy is unchanged.

**Open.** Trace worker submission, presentation and frame ownership in the linked client.

Source-linked x64 Vulkan client. References point into the tracked integration patch, including added lines. Keep this route independent of the loader layer. Use linked D3D9Ex only to check shared client scheduling.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Verify deferred submission

1. [RecordSubmission and CollectSubmissions in northlight-x64.patch:4212–4259](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L4212) and [Enqueue and direct submission in northlight-x64.patch:4339–4354](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L4339) separate submission and collection. [WaitSerial in northlight-x64.patch:4543–4570](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L4543) selects the earliest slot that covers a requested serial, collects submissions and waits for its fence. Queue A/B/C, stall B, request a resource last used by A, then fail C. Assert retirement waits only for the required submitted serial, reports failure and never reuses live attachments. Repeat under slot wrap, resize and shutdown. Test direct and worker modes.
2. [Execute in northlight-x64.patch:13782–13825](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L13782) and [Enqueue and Take in northlight-x64.patch:13891–13919](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L13891) govern worker handoff. Instrument producer blocked time, queue residence, submission duration, collection pump and GPU fence wait by serial. Require no lost wake-up on teardown and no driver wait while holding a producer lock needed for forward progress. If failure reproduces, publish completion or terminal error before releasing waiters.
3. [LatestEffectsTiming in northlight-x64.patch:18878–18899](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L18878) consumes a new timing serial when gameplay adaptation is active. Feed delayed samples across inspection mode, disabled effects and a profile change. Require one controller step per valid generation, with no stale step after reset.

## Phase 2 — Measure work exposed at the lighting join

[DrawOpaqueLighting and effectPrepJobs.wait in northlight-x64.patch:19683–19721](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L19683) overlaps emitter preparation with opaque lighting, waits before point lighting and continues to AO. Capture owner-thread data extraction, worker start, ranking, exposed join, submission and actual GPU pass times. Vary lamp count independently of opaque cost. If the join is long, first pre-size immutable input spans and move pure filtering earlier after the last required snapshot. Keep client API access on the owner thread. Preserve canonical emitter order and current transforms.

## Phase 3 — Compare GPU options

Only test GPU light-list generation with resident depth and emitter records, no CPU readback and a defined overflow path. Keep small work on CPU. Compare with the separate arrangements in [Catalogue, equipment, windows and particle lights](northlight-13-local-lights.PLAN.md). Match AO variants in [DrawActorAO in northlight-x64.patch:19313–19411](../../../scripts/integrations/wowdecomp/northlight-x64.patch#L19313) and verify the result before UI. Do not copy stock hooks into this client.

## Verification and release decision

Apply the patch to its supported checkout using the [native guide](../../native-vulkan.md). Build and run native-vulkan with both stream modes, plus native-d3d9ex if shared scheduling changes. Report queue p95, outstanding serial high-water mark, input age and rejected work. Reject extra latency from deeper buffering.

Start with [test_linked_stream](../../../tests/test_linked_stream.py), [test_vulkan_shader_package](../../../tests/test_vulkan_shader_package.py), [test_shared_effect_helpers](../../../tests/test_shared_effect_helpers.py), [test_gameplay_benchmark](../../../tests/test_gameplay_benchmark.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
