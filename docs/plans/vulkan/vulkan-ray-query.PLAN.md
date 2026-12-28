# Optional hardware ray tracing for Vulkan GI

## Summary

Accelerate the first surface search for large batches of static global
illumination (GI) probes on x64 Vulkan. A probe samples incoming light at a
world position. Keep the existing CPU solver authoritative and use GPU
results only when supported, correct, ready and demonstrably faster.

## Conventions and overrides

Reviewed at `a4f14611` with local changes, including Vulkan shaders, build
scripts, tests and documentation. Preserve those edits and file endings.
Follow [layer rules](../../../.agents/docs/vulkan-layer-rules.md),
[testing rules](../../../.agents/docs/testing-rules.md) and
[live testing guidance](../../../.agents/docs/live-client-testing.md).
Use English diagnostics and evidence. No overrides.

### Why this scope

The [investigation](../../investigations/hardware-ray-tracing-20261228.md)
found one direct match for dedicated ray tracing (RT) hardware that can
reuse the existing lighting calculations. A Vulkan ray query lets a GPU
program find the nearest triangle along a ray. Both static GI solvers
already accept the first intersection internally when calculating bounced
light. Replacing just that search preserves material evaluation, subsequent
rays, light caching and display.

The [previous experiment](../../investigations/gpu-bvh-prototype-20261117.md#L54)
measured roughly 25 ms CPU versus 5 ms GPU for 512 probes, but 0.3 ms CPU
versus several ms GPU for eight. It used software tracing on the GPU and
timed a broader solve. Neither number predicts the gain here. Production
prefetch groups contain at most eight positions, including potential cache
hits. Measure the opportunity before changing device creation.

| Priority | Change | Reason |
| --- | --- | --- |
| 1 | Measure and replay static first hits | Cheapest way to bound the possible gain and detect accuracy issues. |
| 2 | Add one optional Vulkan compute program and reuse static geometry | One reusable index and one result stream. No changes to the drawing pipeline. |
| 3 | Enable profitable batches automatically | Only after measuring the complete path during gameplay. |
| Deferred | Moving geometry, secondary rays, lamp and sun shadows, reflections | Each adds new update, shading or rendering work. Reconsider only with separate evidence. |

Keep x86, D3D9, D3D11, presets, menus and image quality unchanged. Retain
the CPU spatial tree for fallback and subsequent rays. No second Vulkan
device, new queue, full RT pipeline, general tracing framework or disk cache.

## Steps

### 1. Bound the benefit before integrating RT

**Depends on** none.

In `src/vklayer/probe_gi.inl:140–190` and the preflight loops in
`src/gi/world_gi.cpp:2247–2277`, add opt-in measurement for static lighting
requests. Preflight checks whether a probe is usable before calculating
lighting. Count actual uncached probes after relighting reuse, eligible
rays, cancellations and geometry replacements. Measure first-hit time
separately from total solve time. Use sampled groups and an uninstrumented
control to expose measurement overhead.

Record time to first visible lighting and completed lighting for a cold
region, a revisit and a stationary scene. Replay identical requests with
previously computed first hits available immediately to estimate the best
possible saving. Keep this replay in the test harness. **Stop before device
changes** if even ideal reuse fails to improve completion beyond repeated
CPU run variation, or representative workloads lack eligible batches.
Report that result and leave the CPU default intact.

### 2. Establish an exact CPU fallback boundary

**Depends on** 1 showing a measurable opportunity.

Extend `tests/test_probe_preflight.cpp` first. Compare ordinary CPU tracing
with supplied hits, misses, partial data and rejected results. Cover both
`solveProbePrepared` and `solveProbeResponse`, including cached lighting
responses, invalid probes, reversed faces, transparent cutouts, triangle
edges, distance limits and more than 64 rays.

In `src/gi/world_gi.cpp:2247–2277` and `src/gi/world_gi.h`, allow an
optional read-only set of first hits for a single probe. Default to the
current code. Use the existing direction generator, seed, minimum distance
0.0005 and lighting maximum distance. Keep rejection checks and random
sequence unchanged. Only the existing static preflight with at most 64
rays qualifies. Call `bvh.trace` for each unavailable or uncertain ray.

Pass the optional data through `StaticProbeSolve` and the cache miss paths
in `src/gi/gi_solve_pool.h:112–207` and `src/gi/world_probe_cache.h:308–322`.
Keep Vulkan handles and scheduling out of shared code. Bind results by
request, geometry revision, position, seed, ray count and distance range.
Never treat a missing result as a ray that escaped into the sky.

### 3. Prove one GPU query against CPU reference data

**Depends on** 2 defining the result format.

Build a small Vulkan fixture using `tests/vklayer_gpu_harness.py` and the
compute comparison pattern in `tests/vklayer_fog_gpu.py:256`. Add a single
`src/vklayer/probe_first_hit.comp` shader using `GL_EXT_ray_query`. Compile
it through `scripts/build_vulkan_layer.py` with a Vulkan 1.2 target scoped
to this shader. Keep all other shader targets unchanged.

Build one bottom-level acceleration structure (a searchable index of
static triangles) and one top-level structure containing a single identity
instance. Use the exact CPU scene with a stable source triangle mapping.
Trace both faces to the closest intersection. Return hit status, triangle
ID, distance and position within the triangle. Reconstruct the CPU hit
using existing surface logic. Include cutout geometry in the search and
retrace on CPU when the closest candidate requires transparency testing,
has ambiguous edges or cannot be reconstructed safely. Never skip a
potential blocker. Reject unsupported scene formats as a whole.

Compare hit classification, surface orientation, probe validity and final
lighting against the CPU fixture. Require exact discrete decisions and
the existing GI test tolerances for numeric results. Compare 8, 32, 128
and 512 uncached probes plus recorded workloads. Include input packing,
index build, submission, transfer back and CPU reconstruction. Stop before
layer integration if no realistic batch wins with a reused index.

### 4. Negotiate optional support without breaking startup

**Depends on** 3 passing correctness and timing checks.

Test a pure capability decision in `tests/vklayer_logic.cpp` before wiring
`src/vklayer/vk_layer_northlight.cpp:983–1083` (`CreateDevice`). Start
with a diagnostic opt-in. For this first version require effective Vulkan
1.2 or newer, a usable requested compute-capable queue, compatible geometry
formats and limits, buffer device addresses, acceleration structures and
ray queries. Check advertised extensions and feature bits independently.
Require `VK_KHR_deferred_host_operations`, `VK_KHR_acceleration_structure`
and `VK_KHR_ray_query`. Resolve required device functions after creation.
See the Khronos [ray query](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_ray_query.html)
and [acceleration structure](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_acceleration_structure.html)
dependencies.

Preserve the normal Northlight device request and loader link state.
Deduplicate extension names and respect existing feature structures,
including Vulkan 1.2 aggregate features. Use owned copies for changes.
If the chain cannot safely be extended, submit the normal request.
If optional creation fails for a feature or extension reason, retry the
baseline once with valid downstream loader state. Preserve genuine device
errors. Missing functions after creation disable RT for that device.

Test missing bits individually, already-enabled features, duplicate
structures, incompatible queues, opt-out and baseline retry. Unsupported
devices must load with GI active, no RT allocations and no RT commands.
Log one selection reason per device when diagnostics are enabled.

### 5. Feed the solver asynchronously with one batch in flight

**Depends on** 2–4.

- **Geometry.** In `src/vklayer/probe_gi.inl:62–67,115–124`, advance a
  geometry revision only after replacing `w.geometry`. Use its immutable
  scene to prepare a bounded upload. Reuse the index when only lighting
  changes. Account for input, scratch, index and readback memory before
  allocation. On budget denial or an oversized scene, continue on CPU.
- **Scheduling.** In `src/vklayer/probe_gi_state.h` and
  `src/vklayer/probe_gi.inl:161–190`, collect one bounded window of future
  uncached static probes in solve order. Skip cached and relightable work.
  Leave the nearest group on CPU so lighting can appear immediately.
  Keep the existing eight-position CPU groups and ordered cache writes.
  If the GPU slot is busy or results arrive late, trace on CPU immediately.
  Discard stale results without writing them into a newer solve.
- **Submission.** Keep Vulkan resources per device. The worker exchanges
  immutable input and completed output through a bounded mailbox. Only the
  existing queue owner submits on a compatible unprotected queue through
  the downstream dispatch table. Use one layer-owned command buffer and
  fence outside game render passes. Cover both submit paths in
  `src/vklayer/vk_layer_northlight.cpp:6388–6465`. Match pool and queue
  families, initialize loader data and synchronize uploads, index builds,
  queries and host reads. Poll the fence without blocking, following
  `src/vklayer/aurora_radiance.inl:184–193,224`. Invalidate noncoherent
  readback memory before reading. Never wait for RT on the frame path.
- **Lifetime.** Preserve cancellation, partial publication every 250 ms,
  moving corrections, coarse probes and existing atlas uploads. On map
  change or shutdown, stop accepting obsolete work and retain submitted
  resources until completion. Drain safely at `DestroyDevice` before
  freeing device resources. Disable RT after persistent setup or dispatch
  failures. Propagate device loss through normal Vulkan handling.

### 6. Enable only the measured winning range

**Depends on** 5.

Compare forced CPU and opt-in RT on identical routes and quality settings,
including region entry, a busy town, a warm revisit and a lighting-only
change. Alternate repeated runs on supported NVIDIA and AMD devices.
Exercise a real unsupported adapter when available and simulated missing
features in all builds. Run Vulkan validation through cancellation,
allocation failure, queue changes, shutdown and device recreation.

Record first and complete visible lighting, CPU time, GPU memory, index
builds, batches submitted, hits consumed, late discards and frame times
at the median, 95th and 99th percentiles. Require actual GPU results to
reach displayed probes. Compare frames and probe data at equal quality.

Select the smallest measured uncached batch size that consistently
improves complete lighting beyond run variation without regressing first
lighting or slow frames. Include cold build cost in the decision. Route
smaller jobs to CPU and avoid building an index for ineligible work.
If no stable threshold works across tested devices, keep RT opt-in and
report the limitation. Otherwise default to automatic selection with a
diagnostic CPU override. Document the measured range, fallback reasons
and override in `docs/x64-vulkan-layer.md`.

## Acceptance criteria

- [ ] AC-1 — Steps 1–3 quantify the opportunity and verify equivalent first hits and lighting before changing game device creation.
- [ ] AC-2 — Steps 2, 4–5 preserve CPU GI on unsupported GPUs, small batches, cache hits, unavailable results and recoverable RT failures.
- [ ] AC-3 — Steps 2–5 leave other renderers, moving corrections, publication order and visual settings unchanged.
- [ ] AC-4 — Steps 4–6 demonstrate successful startup, safe resource retirement and clean Vulkan validation through recreation and cancellation.
- [ ] AC-5 — Steps 5–6 prove index reuse and actual consumption of GPU results without render-thread waits.
- [ ] AC-6 — Step 6 records matched gameplay measurements and justifies automatic selection or continued opt-in (manual — leave unticked, report as pending).

## Decisions log

When a settled decision deviates from or extends this plan, append one
line with the decision and its reason to `vulkan-ray-query.DECISIONS.md`
beside this plan when settled.
