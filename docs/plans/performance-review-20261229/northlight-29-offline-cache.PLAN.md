# Installer, world cache and asset preparation

**2026-12-29 · Review plan 29 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** The Windows installer wakes when a cache worker closes its output. The POSIX scheduler retains its existing process accounting.

**Open.** Measure complete archive throughput and the slowest jobs under memory limits.

Offline installer and data generation. Time from selected client archives to usable, verified runtime inputs. Keep these wall-clock measurements separate from shader compilation and in-game streaming.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Protect incremental builds

1. Follow [northlight_install.py:896–929](../../../renderer/northlight_install.py#L896) into [install_world_cache.py:344–374](../../../scripts/install_world_cache.py#L344) and [install_world_cache.py:575–596](../../../scripts/install_world_cache.py#L575). Create fixtures for an unchanged rerun, changed archive priority, single modified tile, missing model, corrupted output and interrupted build. Compare the selected inputs, regenerated dependencies and completed manifests with a clean build. Preserve existing digest reuse and public installer entry points.
2. [world_scene_builder.py:843–864](../../../renderer/world_scene_builder.py#L843) distinguishes ordinary tile maps and global WMOs. Delete one previously reported output in a temporary fixture, change one referenced asset and test map selection again. Require no false success, stale derived lights or transmission data. Keep failed partial artifacts outside published data. Test worker cancellation and replacement while the previous complete cache exists.
3. Inject a child failure and a memory limit below one task's estimate. Verify deterministic exit reporting, no duplicate work and progress under low memory. Preserve existing admission and resume semantics.

## Phase 2 — Reduce scheduling gaps

[install_world_cache.py:683–715](../../../scripts/install_world_cache.py#L683) prioritizes large jobs with memory admission. Where `wait4` is unavailable, the no-completion branch sleeps for 0.5 s. A short job can finish during that interval. Timestamp actual child exit, observation and next launch. Compare a completion queue or bounded waiter per active child against current polling. Drain simultaneous exits, preserve log ownership and cancellation, and avoid additional busy polling. Keep the existing path on platforms where it already waits efficiently.

[world_scene_builder.py:852–856](../../../renderer/world_scene_builder.py#L852) splits contiguous bands by tile count. Compare deterministic weighted bands using prior decode time or model count. Keep neighbouring tiles together and retain [largest-first job scheduling](../../../renderer/world_scene_builder.py#L907) with coordinate traversal within bands. Measure duplicate model decodes, peak summed resident memory, last-worker tail and utilization.

## Phase 3 — Decide whether to share decoded data

Trace archive bytes and decompression across [world_lights_builder.py:408–454](../../../renderer/world_lights_builder.py#L408) and [point_transmission_builder.py:247](../../../renderer/point_transmission_builder.py#L247). Test bounded, revision-keyed reuse only when reads target identical inputs. CPU owns parsing, validation, compression and scheduling. Consider optional GPU bulk rasterization only if isolated geometry processing dominates including transfer back to published files. Preserve deterministic CPU output and a headless installation path.

## Verification and release decision

Run cold, warm, one-change and interrupted builds on temporary destinations with low and normal memory budgets. Compare payload bytes or documented semantic equivalence, file counts, wall time, process CPU, I/O and peak memory. Verify actual packages for any installer change. Do not trade correctness or runtime load time for faster generation.

Start with [test_install_world_cache](../../../tests/test_install_world_cache.py), [test_world_cache_diff](../../../tests/test_world_cache_diff.py), [test_cache_variant](../../../tests/test_cache_variant.py), [test_client_archive_order](../../../tests/test_client_archive_order.py), [test_northlight_install](../../../tests/test_northlight_install.py), [test_point_transmission_install](../../../tests/test_point_transmission_install.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
