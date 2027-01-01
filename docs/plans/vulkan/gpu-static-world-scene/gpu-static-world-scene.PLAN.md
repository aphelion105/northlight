# GPU static world scene and full GPU probe GI

## Summary

Build a device-owned Vulkan scene that stores each static model once and indexes its placements for the current world region. Move static global illumination (GI, light reflected by surfaces) to a compute shader that returns complete lighting samples called probes. Keep the CPU solver for fallback, local visibility, actors, detail, coarse lighting and captured login scenes. Beside the GPU solver it uses the GPU's simplified surfaces, everywhere else full textures.

## Conventions and overrides

### Conventions

Verified at `00214e24` on `vulkan-gi-perf`, equal to upstream/main. AGENTS.md was modified and the requirements directory was untracked. Preserve both. All citations below refer to this base, including files later removed.

- Only Probe GI requests the scene. Leave Tideglass, local and directional shadows, volumetric fog, ambient occlusion and weather shelter independent. No moving geometry, surface texture uploads, GPU texel tests or new cache file format. Keep the CPU world crop, with full textures except where the third override applies. No edits under src/proxy or other renderers. Use backend-neutral data in src/gi, optional trailing parameters with old defaults, and x64 guards for new paths. No changes to x86 behavior beyond the shared setting and its visibility filter.
- Use English for UI, logs, docs, evidence and screenshots. Follow docs/development.md:9-39, docs/architecture.md:40-64 and .agents/docs/vulkan-layer-rules.md:10-62. Preserve line endings, globally unique basenames, bare includes, RAII ownership, explicit zero initialization and checked sizes. Compare `git diff HEAD --stat` with `git diff HEAD --ignore-space-at-eol --stat` after bulk edits. Recover original endings from `git cat-file blob HEAD:<path>`. Self-review artifacts go under `.agents/plans/gpu-static-world-scene/`.
- Two levels of hardware search index are used. A bottom-level acceleration structure (BLAS) indexes a model's triangles. A top-level acceleration structure (TLAS) indexes transformed copies of those models. A fence signals that GPU commands have finished. A barrier makes writes visible to subsequent GPU operations. Never rely on elapsed time to free a resource.
- From the repo root follow .agents/docs/testing-rules.md. Run Windows builds, native/GPU tests and packaging outside the restricted sandbox through normal approval. Use `python scripts/run_tests.py --agent --discard-passed <selector>` for iteration. Run each new or failing GPU selector alone. Put artifacts in fp.output_dir(). Maintain tests/suites.json and run `python scripts/run_tests.py --agent --update-discovery` after test changes. Never edit during runs. For acceptance add `--strict` and require the relevant hardware and data. SKIP, missing subcases and stale reports are pending. For any bug discovered, see the smallest regression fail for the expected reason first, report it, fix and rerun. Stop that fix if unable to reproduce the failure.
- No open PRs found on aphelion105/northlight or chompDev/northlight. Branch references below use this overlap key for unmerged work active Dec 17–31, 2026. **GI branches** are claude/{quizzical-jones-27a128,nice-torvalds-dad394,confident-nightingale-b4503e,hopeful-hopper-3d5c93,upbeat-swanson-6c6c31,recursing-shannon-6fa5b6,vibrant-lamport-6de47a,xenodochial-babbage-7843dc,determined-blackwell-ac9428}. These include stages of the old implementation already represented on main. Preserve newer splits and fixes on main when rebasing. **Test split** is splt-vklayer-gpu-test. **Fog** is fix/spell-fog.

### Overrides

- `GIFastBVH=0` keeps all probe solving on the CPU even when `GIRayQuery` is on. The older median tree misses surfaces that the GPU finds (docs/plans/vulkan/vulkan-ray-query.DECISIONS.md:7), so GPU static probes could disagree with the CPU dynamic, detail and coarse layers. Requirement 10 states this fallback.
- When the GPU scene for the current geometry is not published yet, the eight nearest probes are solved on the CPU before the scene is prepared. Preparing took up to 94 ms in Dalaran and would delay the first lighting (docs/plans/vulkan/vulkan-ray-query.DECISIONS.md:14).
- While the GPU solver is usable for a crop, CPU solves on that crop skip cutouts and use mean reflectance, like the GPU. With full textures the actor corrections, the detail window around the camera and the nearest eight probes show as patches. Adding only the actor's own effect would fix the first alone. Requirement 9 states this.

The agreed choices are GIRayQuery, separate calibrated tolerances, skipping cutouts in GI and CPU local visibility.

## Steps

### 1. Expose full model inputs alongside the CPU crop

**What** — Give the Vulkan worker a reusable, deduplicated placement list.

**Where** — src/gi/world_gi.h and src/gi/world_gi.cpp, LocalSceneCache::build, selectInstances, new StaticPlacement and StaticSelection. src/vklayer/probe_gi.inl, Worker and loadGeometry. tests/test_world_material_texels.cpp and .py.

**How** — Add an optional x64 output to build. Copy the selected groups before the crop discards triangles, including for warm pieces and terrain. Reuse the same selection for both fast build paths, accelerated and legacy fallback. When fast is false (GIFastBVH=0), leave the output empty with that reason, because all probe solving then stays on the CPU (see Overrides). Store the model hash and path, source identity when known, category, UID, transform, translation and bounds per placement. Keep the first (category, UID) across overlapping tiles and group by full model hash (src/gi/world_gi.cpp:381-416, 1837-1847, 1885-1897). Keep only descriptors, never pointers into temporary scenes. A failed optional capture disables the GPU for that revision without losing usable CPU geometry. Publish the selection only with the successful crop and its map, exact low/high and revision. Retain it across moves under 32 yards, clear on backdrop or replacement (src/vklayer/probe_gi.inl:64-99). Do not infer full placements from clipped sourcePieces. Test duplicate tiles, partial terrain, warm and cold builds, absent models, fast=false and unchanged CPU output. The .py currently builds only x86, which would compile out the guarded cases: build and run both x86 and x86_64 as tests/test_probe_relight_cache.py:12-14 does, with the placement cases in the x86_64 run and the CPU output check in both. GI branches overlap the loader and worker. Keep the addition beside group selection and crop commit, leaving the CPU cache algorithm intact.

### 2. Pack shared model geometry and material means

**What** — Build a CPU-side model packer with a fixed shader layout.

**Where** — new src/vklayer/gpu_static_world_data.h, src/gi/world_gi.h and src/gi/world_gi.cpp for a neutral static material summary, tests/vklayer_logic.cpp.

**How** — On a cache miss use the existing full source provider and revision lookup, falling back to loadScene with the same admission policy (src/gi/world_gi.cpp:219-221, 1885-1897). Read one complete model at a time. Key by cache namespace, hash and proven source revision, keep placement-specific flags outside that key. A hash identifies immutable content when the provider has evicted its decoded copy. Reject conflicting or malformed inputs. Use the original local positions. Pack a 16-byte vertex (three floats and a signed octahedral normal in two 16-bit components with a zero-normal sentinel), three uint32 indices plus material ID per triangle, and two 16-byte material records for linear reflectance, roomDiffuse and flags. Octahedral encoding folds a unit direction onto a square. Use a 32-byte placement lookup with offsets, geometry ranges and category flags plus the Vulkan 64-byte instance descriptor. Read transforms through the query. Assert host sizes and offsets, use explicit 32-bit shader words.

Use WorldMaterial::texels() for owned and shared data. For each passing texel (alpha/255 >= cutoff), decode RGB through srgbTable before averaging, multiply by albedo and clamp. No passing texels means zero reflectance and cutout classification. An untextured material uses albedo. Missing required texture bytes fail packing. See renderer/world_scene_builder.py:357-380 and src/gi/world_gi.cpp:568-576, 1344-1384. Keep roomDiffuse separate. Partition triangles by alphaCutoff > 0 and !alphaNeverCut, keep both ranges with a stable primitive-to-material mapping. Preserve pointOnly as metadata and match CPU GI participation without introducing new exclusions. Test a black/white texture, tinted multiplier, fully rejected, all-passing, shared, untextured and degenerate inputs. GI branches overlap world_gi and logic tests. Add the helper beside existing colour decoding and isolate tests in new functions.

**Depends on** — 1.

### 3. Reserve and own the GPU scene

**What** — Implement bounded per-device storage and model reuse.

**Where** — new src/vklayer/gpu_static_world_scene.h and gpu_static_world_scene.inl, src/vklayer/ray_query_device.h and ray_query_device.inl, tests/vklayer_logic.cpp.

**How** — Use GpuStaticWorldScene<Device> with prepare(request), record(commandBuffer), complete(ticket, result), acquire(), acquire(generation), acquire(map, bounds) and drain(). A request carries map, bounds, the requester's geometry revision, selection, whether that selection is complete, and source access for synchronous packing only. Return either a ticket or a reason. The scene assigns each ticket a generation number that is unique for the device, because revision counters of different requesters can collide. acquire() returns the latest published shared immutable lease (or empty when none is published), acquire(generation) requires an exact match, and acquire(map, bounds) returns the latest lease only when it is for that map, covers those bounds and is complete. A scene whose requester left placements out, as Tideglass does with small details (src/vklayer/tideglass_static_mirror.inl:52), is available only through its generation or acquire(). GI always requests a complete scene. All three are safe from any thread: they copy the published shared pointer under a short lock that is never held during packing, allocation or Vulkan calls. Keep one active scene. Each lease contains TLAS, placement and geometry buffer ranges, map, bounds, the complete flag, generation and the requester's revision. A ticket also exposes a pending view with the same fields, valid only for commands recorded after record() in the same command buffer. Keep ownership on Device and release retired objects on the worker or during teardown. No GI types, enable switch or fixed radius in the scene API. Test arbitrary extents including 672 yards, equal revisions from two requesters, and acquire(map, bounds) with a wrong map, uncovered bounds or an incomplete scene.

A read-only count of Northrend tiles 30–31 by 20–21 around (5804,624,648), ±288 horizontally and ±320 vertically, yielded 4,473 placements, 817 models, 744,154 unique vertices, 883,555 triangles and 1,468 materials. Step 2's payload costs 25.29 MiB versus 45.05 MiB per-placement duplication. This excludes driver allocations. The previous cropped Dalaran input and index alone cost 132 MiB (docs/plans/vulkan/vulkan-ray-query.DECISIONS.md:13-14). Choose one BLAS per full model including terrain. Before enabling it verify actual peak bytes on that crop in step 5.

Use min(256 MiB, largest device-local heap / 8) across active, staging, retired and in-flight allocations, including solve buffers, scratch, alignment and allocator slack. Check arithmetic and actual memory requirements before allocation. Query build sizes per unique geometry and TLAS. Reserve device-local suballocated pages for model data and BLAS storage, reusable aligned scratch, bounded mapped staging and generation-specific placement/TLAS space. Use indexed triangles with a 16-byte vertex stride and tightly packed uint32 triples for build input (separate the material word into a parallel array). Use fixed-offset arenas with free lists and stable offsets while pinned. Avoid per-model Vulkan allocations. Check memory type, allocation count, device addresses, storage range, descriptor counts, compute limits, maxPrimitive, maxGeometry and maxInstance (src/vklayer/ray_query_device.h:29-54, old src/vklayer/probe_index.h:16-46). Evict least recently used inactive unpinned entries first. Never evict retained active models. On refusal unwind only unpublished reservations and return a precise CPU reason. Test exact cap, overflow, fragmentation, changed source and delayed retirement. GI branches overlap device checks and logic tests. Extend the existing dispatch table and refusal functions locally.

**Depends on** — 2.

### 4. Record incremental builds and publish safely

**What** — Build missing models and replace only the placement index on movement.

**Where** — src/vklayer/gpu_static_world_scene.inl, gpu_static_world_data.h, tests/vklayer_logic.cpp.

**How** — Diff selected model keys against completed and pending entries. Coalesce identical pending builds. Pin the union needed by previous readers and the new ticket. Use opaque geometry for solid triangles and nonopaque geometry for cutouts in one BLAS. Carry each range's base for geometry/primitive lookup, including one empty partition. Emit one instance per selected (category, UID) placement with the source matrix converted to Vulkan row-major 3×4 and a checked 24-bit lookup index. Follow src/gi/world_gi.cpp:265-274, 317-362 for coordinate conventions. Rebuild a fast-build TLAS on changed membership, transforms or revision, reuse unchanged BLASes even for partial placements. No triangle inflation. Reuse an unchanged scene and avoid building for cache-only passes.

Record staged copies, transfer writes to build and shader reads, BLAS writes to TLAS build reads, TLAS writes to compute reads. Barrier scratch reuse between builds or use disjoint slices. Flush noncoherent writes at atom-aligned ranges. Use the same registered compute-capable queue and family for all operations. Publish a complete generation only on successful fence completion. Until then only the ticket's pending view can use it, in the command buffer that builds it, after the TLAS-to-compute barrier. When that submission fails, discard both the generation and everything computed through its pending view. Keep old leases valid through cancellation. A superseded completed build may warm the model cache but cannot publish stale bounds. Test duplicate instances, transformed repeated models, partial terrain and eviction with a held lease. GI branches overlap logic tests. Keep these fixtures independent of the old index mocks.

**Depends on** — 3.

### 5. Prove scene cost and reuse on hardware

**What** — Exercise the production builder independently before integrating the solver.

**Where** — new tests/test_vklayer_static_scene_gpu.py and .cpp, tests/suites.json, tests/discovery.txt, tests/README.md.

**How** — Follow tests/test_vklayer_probe_first_hit_gpu.py:21-76 for the x64 fixture build, fp.world_cache and validation capture. Tag requires=windows-exe,zig,vulkan,ray-query timing prebuild slow. Use scripts/vk_validation.py:36-101 with VKLAYER_GPU_VALIDATION set to a fresh absolute folder under out for every validation run. Require actual sync validation and zero warnings/errors. Run test_vklayer_static_scene_gpu alone. Rebuild across a tile edge with duplicate entries, a retained clipped building and terrain, a new model, a returning model, and an out-of-crop shadow caster. Assert exact per-key build counts, one placement per identity, correct TLAS mappings and bounded allocations while a fence is held. Force eviction with a smaller cap that still fits the active set. Check retirement after completion and successful continued GPU use. On Dalaran record allocation high-water including overlap, then repeat with solver storage in step 7. If it exceeds the cap, reduce staging and page slack, serialize scratch reuse, and retest. A CPU fallback proves safety only. No raising the cap or reporting fallback as a successful GPU workload. GI branches and Test split overlap registrations. Add selectors to the current GPU and layer suites beside tests/suites.json:339,502, regenerate discovery after rebase.

**Depends on** — 4.

### 6. Implement the complete static lighting shader

**What** — Trace and reduce whole probe responses on the GPU.

**Where** — new src/vklayer/gpu_probe_solve.comp and gpu_probe_layout.h, scripts/build_vulkan_layer.py, src/vklayer/ray_query_device.h.

**How** — Add compile_gpu_probe_solve beside the existing compiler at scripts/build_vulkan_layer.py:196,1108-1114, using Vulkan 1.2, SPIR-V validation and gpu_probe_solve_comp_spv in gpu_probe_solve_comp.h. Keep the previous shader building until switchover. GI branches overlap this list and device limits. Keep the new compiler independent. Use one 64-lane workgroup per probe with inactive lanes contributing zero and participating in every barrier. Define matching std430 records and offset assertions for scene tables, packed lighting, positions, seeds, ray count, distance, bias, bounce limit, sun, directional and point arrays, aurora mode and result offsets. Bind TLAS plus fixed storage buffers with checked descriptor/range limits. No descriptor indexing or float atomics required.

- Reproduce the seeded Fibonacci sphere and per-ray RNG from src/gi/world_gi.cpp:2243-2274 (orientation XOR 0xa511e9b3, ray XOR (i+1)*0x9e3779b9). Use GL_EXT_ray_query once per segment with exact triangles. Let opaque hits commit automatically, ignore nonopaque candidates without confirmation, terminate early only for shadows. No CPU hit correction. Map committed instance custom index, geometry and primitive to attributes. Transform triangle positions before taking the cross product. Transform each normal by inverse transpose, normalize, interpolate with intersection weights, and match backface, silhouette and front-only room lighting rules in src/gi/world_gi.cpp:1424-1446. Test reflection and nonuniform scale. Reject singular transforms during preparation.
- Port src/gi/world_gi.cpp:2125-2185, 2316-2380. Trace bounce 0 through maxBounces inclusive, minimum distance .0005. Record first distance or maxDistance and backface. Upward escape contributes sky, record aurora sector and throughput when enabled. Add throughput × reflectance × front roomDiffuse even at the final hit. Otherwise bias along geometric normal, reject light below either normal and negligible irradiance. Trace sun, secondary and point shadows. Use the CPU attenuation interval and max(.0006, distance − bias) for lamps. Store lamp light in fixed and unit directional responses separately, preserving cloud and radiance scaling for relight. Multiply throughput by reflectance, stop below 1e-6 and reject cosine samples through the surface.
- L1 spherical harmonics (SH) encode light as a constant plus three directional coefficients per colour. Reduce per-ray contributions using the CPU basis, axis order and 4π/rays. Accumulate first and second distance moments for six signed axes with absolute component to the eighth power. Match empty weights, sample count, closest and backFaceSamples. Valid iff backFaceSamples <= rays/4 and closest >= .02. Zero invalid lighting while retaining geometry statistics. Use shared per-ray terms, reduce in deterministic order with lanes assigned output coefficients and sectors. Tile shared storage if required by device limits. Output fixed Probe fields, sources[3][4] and optional SectorCount × 4 RGB coefficients (src/gi/world_gi.h:623-633). No raw C++ struct casts.

**Depends on** — 4.

### 7. Dispatch, read back and calibrate

**What** — Exercise the shader directly with CPU reference probes and freeze error limits.

**Where** — new src/vklayer/gpu_probe_dispatch.h, tests/test_vklayer_probe_solve_gpu.cpp and .py, tests/probe_gi_tolerances.json, tests/suites.json, tests/discovery.txt, tests/README.md.

**How** — Implement GpuProbeDispatch<Device> for prepare, record, decode and drain using a leased scene or a ticket's pending view. Cap at 512 probes and 32,768 rays, reduce for angular data, storage range and free budget. Support tails down to one probe. Cache pipelines on the worker. Handle checked resource setup, compute write → transfer read → host read, fence and noncoherent invalidation (src/vklayer/probe_tracer.h:18-28,88-138,201-249). Decode only complete matching finite records, validate sizes, sample counts, sector ranges and flags before exposing any response. Record invalid probes as results. Keep all Vulkan objects alive through completion.

Use the same tags and validation harness as step 5. Port recorded positions and timings from tests/test_vklayer_probe_first_hit_gpu.py:21-38,62-76 and geometric edge, empty, invalid, rejected and multi-bounce cases from its .cpp:369-402,562-597. Add isolated sky/sun/moon, point falloff and blockers, indoor front/back lighting, aurora, bounce zero and multiple bounces, buried probes, tile movement and out-of-crop shadow comparisons before and after. Include black/white regions and cutouts. Scope test counters around GPU work only at CPU trace and occlusion entry points, away from reference runs and tracePlane. Require zero CPU transport calls and positive GPU completions. Repeat Dalaran peak measurement with all buffers. Until the limits below are frozen, run the reserved acceptance scenes (including orgrimmar-cold, dalaran-cold and synthetic fixtures) only for memory, validation, timing and exact checks such as keys, counts and unambiguous validity. Do not compute, print or save their CPU/GPU lighting or moment errors before then. GI branches and Test split overlap test lists. Add the replacement alongside old tests first and regenerate discovery.

Use disjoint calibration and acceptance inputs. Calibrate on recorded Stormwind (including an indoor Stormwind Keep crop for roomDiffuse and lamps), Goldshire and Darkshire crops with an opaque untextured variant, original textured materials and isolated cutout regions, plus a synthetic high-contrast class covering both balanced and skewed large black and white regions. Give that class its own limits and use different geometry, region sizes and lighting from the held-out high-contrast fixture, because one mean colour differs far more from the colour at each hit there than in ordinary textures. Its limits may be looser, but the moving-actor image check in step 12 must still show no visible patch. Reserve Dalaran, Orgrimmar, Ratchet, a separate forest location and synthetic fixtures for acceptance. Record exact positions, model identities, seeds, lighting, build, driver and hardware. For each class report validity mismatch fraction across all keys, and for jointly valid pairs per-channel Euclidean error across four coefficients for fixed, each source, relit irradiance and each aurora sector. Report absolute errors per moment normalized by reach or squared reach, including invalid probes. Report p95 and maximum per scene, plus worst keys. Require exact key, count and deterministic unambiguous validity cases. Include near-black channels with absolute errors. Compare aligned image crops in linear RGB using per-pixel absolute error, p95 and maximum, with separate actor and transition regions.

Review calibration outliers against the CPU image, reject algorithm defects, and derive numerical ceilings by metric and class from the worst acceptable calibration cases multiplied by a fixed pre-specified class headroom factor, floored by the measured repeatability error and rounded up to two significant figures: `1.0×` for `opaque_untextured` (exact transport, no approximation headroom), `1.5×` for `textured` (scene-to-scene mean-reflectance variance), `2.0×` for `cutout` lighting and moment metrics with `1.5×` (capped below `1.0`) for `validity_mismatch_fraction` (biome cutout-density variance), and `2.0×` for `high_contrast` (albedo-contrast and geometry variance). Freeze and document raw calibration maxima, headroom factors, resulting ceilings, units and dataset IDs in the JSON **before** evaluating held-out cases, meaning before computing any CPU/GPU lighting, moment or image error on them. Fail on missing classes, empty comparisons, nonfinite values, excessive errors or visible seams. Never fit limits to failed acceptance results. A revised calibration needs a recorded reason and fresh held-out inputs. Missing world data leaves acceptance pending.

**Depends on** — 5, 6.

### 8. Admit completed GPU results to the existing caches

**What** — Add a backend-neutral route for ready static responses.

**Where** — src/gi/world_probe_cache.h, gi_solve_pool.h, new src/gi/probe_solve_measure.h, tests/test_probe_relight_cache.cpp, tests/vklayer_logic.cpp.

**How** — Factor the locked hit check and generation-checked insertion in ProbeRelightCache::solve (src/gi/world_probe_cache.h:289-345) into shared operations. Add a read-only miss query, capture both epochs before launch and accept an immutable CompletedProbe containing key, position, seed, rays, reach, epochs, ProbeResponse and optional AngularSkyResponse. Reject stale generation, trimmed storage or missing required angular data. Preserve exact key comparisons, invalid geometry reuse, hit/miss counts and collision replacement. Return relightProbe with current prepared lighting. Keep ordinary CPU semantics for disabled caching.

Give StaticProbeSolve an optional immutable batch lookup for misses shared by serial and pool paths. Consume accepted responses in the existing solveProbePass order, including the same ProbeCache insertion, key validity and visit calls (src/gi/gi_solve_pool.h:113-165,203-244). Never run CPU transport to populate a GPU result. Keep CPU tracing for uncovered work. Preserve the existing measure clock and CPU timed/control statistics while adding GPU completed counts and elapsed batch time once per batch. Keep CPU and GPU timing distinct. Test relight without new dispatch for colour/intensity, sky zero, clouds and aurora radiance. Require new traces for direction, source activation, lamp layout/colour, geometry and ray changes. Test trim during flight, repeated keys, collisions, angular mismatch and pool sizes 1 and 4. GI branches overlap these headers and fixtures. Keep the additions optional until cutover.

**Depends on** — 7.

### 9. Switch the worker and device to whole-probe batches

**What** — Connect the scene, dispatch and cache without blocking game submissions.

**Where** — new src/vklayer/gpu_probe_queue.h, src/vklayer/vk_layer_northlight.cpp, probe_gi.inl, probe_gi_state.h, probe_gi_upload.inl, effect_host.inl, tests/test_vklayer_probe_worker.py, tests/vklayer_probe_worker.cpp, tests/vklayer_ray_query_gpu.py and tests/test_vklayer_gpu_lighting.py.

**How** — Replace Device's mailbox and tracer with GpuStaticWorldScene<Device> and GpuProbeQueue<Device> before probeGi. Register queues from both getters. Use one outstanding ticket per device containing device generation, map, geometry revision, scene generation, request serial, pass, cache epochs, exact inputs, command resources and the scene lease or pending view. Worker owns preparation, recording, polling, decode and destruction. Submit hooks after successful game submits only try to claim a ready ticket and append its prepared command buffer via next dispatch on the matching unprotected queue. No waiting, compilation, allocations, large copies or blocking locks there. Use private command pool and loader data callback. See src/vklayer/vk_layer_northlight.cpp:634-635,1441-1448,8180-8185,8222-8228 and src/vklayer/probe_tracer.h:28-80,201-208.

Use the existing eight-probe boundary and partial publish cadence (src/vklayer/probe_gi.inl:208-249,268-321). When no published scene matches the current geometry revision, solve the nearest group of eight on the CPU first and only then prepare the scene, as src/vklayer/probe_gi.inl:277-280 does today, so preparation does not delay the first lighting. When it is already published, the nearest group goes to the GPU too. Gather the remaining true misses in ordered windows, including tails. Skip dispatch for reuse-only windows and captured backdrops. Record a build and the first solve in one command buffer through the ticket's pending view, as src/vklayer/probe_tracer.h:120-131 does today. Later batches use the published lease. Worker waits interruptibly for submission and fence with short timed wakeups, checks supersession and shutdown, publishes eligible partial results at 250 ms intervals and falls back for active unresolved work after 1 s without progress. Never run a CPU race against a healthy GPU batch. Retain CPU ProbeVisibilityCache::get for its 81 fixed plane rays (src/gi/probe_local_visibility.h:110-141). Preserve DynamicProbeLayer, DetailProbeLayer, CoarseProbeLayer, upload and publication order. Carry one consumed probe's pass, position and ray count through TracedProbe and upload confirmation to GIRAYLIT, rename hits/gpuHits to gpuRays in code and test parsing (probe_gi_state.h:33-45, probe_gi_upload.inl:201,322, probe_gi.inl:553-557).

Use states idle → ready → submitting → pending → completed → consumed or discarded. Atomic claim prevents timeout racing submission. A cancelled ready ticket can be reclaimed only before claim. After claim, detach stale results but retain resources until completion. Never publish, retry on CPU or log completion for superseded requests. For active disabled, GIFastBVH=0, unsupported, over-cap, setup, submission, timeout, fence or decode failures log cause and revision, discard suspect output and solve remaining keys on CPU. Refusal is scoped to the revision, permanent device faults disable further GPU attempts for that device. Only a proven unsubmitted ticket can free immediately. Quarantine uncertain work until fence or safe teardown. On shutdown close admission, wake and stop solver, synchronize submit ownership, wait outstanding fences indefinitely outside locks, use device idle on indeterminate fence errors and the device-loss teardown path on loss. Destroy dispatch resources, TLAS, BLAS and buffers before device destruction (effect_host.inl:1585-1602). Fresh device means fresh state. No stale completion on restart.

Adapt worker extraction and fakes at tests/test_vklayer_probe_worker.py:16-34. Update tests/vklayer_ray_query_gpu.py:8-21,45-89 and tests/test_vklayer_gpu_lighting.py:1148-1229 for new provenance and frozen GPU bounds. Guard the pre-submit fixture sleep in src/vklayer/probe_gi.inl:530-538 so it does not block the render thread while ray-query GPU solving is active (which would prevent vkQueueSubmit from claiming the batch and trigger the 1 s CPU fallback), and drive the ray-query runs of local-probe-gi and static-sun-actor in tests/test_vklayer_gpu_lighting.py across submitted frames with NORTHLIGHT_TEST_WAIT_LOG (matching tests/vklayer_ray_query_gpu.py) so actual GPU solves complete. Keep exact CPU fallback checks. GI branches overlap worker, hooks, tests and upload state. Fog overlaps vk_layer_northlight.cpp. Change only queue registration, members, includes and existing post-submit calls, preserve unrelated submit order and separate upload file.

**Depends on** — 8.

### 10. Remove the previous path and its test-only hooks

**What** — Retire all supplied-hit code while preserving CPU preflight and measurement.

**Where** — src/vklayer/{probe_first_hit.comp,probe_first_hit.h,probe_index.h,probe_batch.h,probe_tracer.h,probe_gi.inl,ray_query_device.h,vk_layer_northlight.cpp,effect_host.inl}, scripts/build_vulkan_layer.py, src/gi/{world_gi.cpp,world_gi.h,world_probe_cache.h,gi_solve_pool.h,probe_first_hit_measure.h,probe_solve_measure.h}, tests/{probe_first_hit_count_hook.h,probe_first_hit_replay_hook.h,test_probe_first_hit_replay.cpp,test_probe_first_hit_replay.py,test_vklayer_probe_first_hit_gpu.cpp,test_vklayer_probe_first_hit_gpu.py,test_probe_preflight.cpp,test_probe_preflight.py,test_probe_relight_cache.cpp,test_vklayer_probe_worker.py,vklayer_probe_worker.cpp,vklayer_logic.cpp,test_vklayer_probe_solve_gpu.cpp,test_vklayer_probe_solve_gpu.py,README.md,suites.json,discovery.txt}, docs/x64-vulkan-layer.md. Historical references remain in docs/plans/vulkan/vulkan-ray-query.PLAN.md and vulkan-ray-query.DECISIONS.md.

**How** — Delete the five old layer files, old compiler and generated include references, extension comments about needles, supplied-hit overloads and conditional arguments, direction exporter, traceable/opaqueMaterials adapters and BVH::surfaceHit (src/gi/world_gi.cpp:1527-1558,2277-2354). Preserve CPU-local firstHits arrays, rejection and transport reuse. Replace old measurement header with step 8's general counters and retain probeMeasureNs. Drop the obsolete first-hit timer and hit-stream-only stats. Keep LOCALPROBEGI arrival and measure with traced, pass, timed/control counts and solve averages parseable by scripts/compare_gi_ray_query.py:38-53. Count GPU solves once in traced and report their elapsed time separately. Retain GIRAYQUERY, GIRAYINDEX, GIRAYBATCH supplied in probes and GIRAYTRACE ended builds/submitted/answered. Count actual submissions and drained answers, track discarded results separately. Never count unsubmitted work or label a cancellation complete.

Remove replay and old GPU pairs and both injection headers after transferring recorded workload, atlas/validity, cache reuse, rejection, edge and timing checks to test_vklayer_probe_solve_gpu. Drop only bit-identical GPU hits, hit-stream replay, needle/rival and supplied-hit mismatch expectations. Retain CPU bitwise comparison and validity boundaries (tests/test_probe_preflight.py:11-36 and .cpp:90-153), also exercise x64 without injection. Update relight stubs and worker fakes. Replace old logic cases with new allocation, cancellation, accounting and scheduling cases (tests/vklayer_logic.cpp:3450-3464,4682-4961,5115-5148). Update tests/README.md:406 onward and remove old benchmark instructions from current docs. Run AC-5 searches, layout and discovery. GI branches overlap these old paths and Test split overlaps docs and registrations. Delete only superseded blocks, keep other suite entries and regenerate the manifest last.

**Depends on** — 9.

### 11. Expose the x64 startup setting

**What** — Add an English restart-only opt-in with a launch override.

**Where** — src/core/quality_settings.h, src/settings/{settings_schema.h,settings_service.h}, src/overlay/settings_index_catalog.h, src/vklayer/{layer_settings_fields.h,layer_settings.inl,ray_query_device.inl,vk_layer_northlight.cpp}, renderer/windows-package/{northlight-quality.ini,README.txt}, docs/vulkan.parity.keys.md, tests/{test_quality_settings.cpp,test_quality_docs.py,test_settings_service.cpp,test_live_settings.py,vklayer_settings_fields.cpp,vklayer_logic.cpp,test_vklayer_gpu_lighting.py}.

**How** — Add Settings::giRayQuery=0, grow Settings::origin[] from 150 to 151 slots, and add GIRayQuery with range 0–1 and {0,0,0} in [Quality] beside GIFastBVH (src/core/quality_settings.h:38,181,203-208,425). Document GIRayQuery (0 / 0 / 0, x64 Vulkan layer only) in renderer/windows-package/northlight-quality.ini (commented `;GIRayQuery=0`) and renderer/windows-package/README.txt. Add to restart (src/settings/settings_schema.h:25), GI catalogue labels, grouping and help (src/overlay/settings_index_catalog.h:57,75,315), Family::Gi (src/vklayer/layer_settings_fields.h:47) and parity row beside docs/vulkan.parity.keys.md:76-78 with the GI family's Approximated status and explicit layer-only reason. Label “Hardware ray-traced GI”. Tooltip “Use Vulkan hardware ray tracing to calculate indirect lighting for static scenery. Requires a restart.”

Exclude GIRayQuery in the ordinary acquire callback while preserving the far-clip check (src/settings/settings_service.h:311-318). Leave it out of src/overlay/vulkan_settings_fields.h:61-75, the native host allowlist. Exercise both paths used by src/proxy/renderer.cpp:4963,7944. Snapshot startup quality after recovery (src/vklayer/layer_settings.inl:59-102, vk_layer_northlight.cpp:8482). Resolve exact env 1/0 over that snapshot once per launch, unset or malformed uses saved value. Never persist the override or apply a panel change live. Pass the resolved flag to ray_query_device.inl:3-7 and preserve existing feature negotiation, unknown-chain handling, base requests and refusal retry at vk_layer_northlight.cpp:1248-1300. OFF adds no features or extensions. GI branches and Fog overlap device code. Limit edits to the opt-in argument and startup value.

Test all presets, INI roundtrip, panel availability, restart pending/active state, override combinations, invalid env, OFF with unrelated requested features and both successful and refused creation. Run test_quality_settings, test_quality_docs, test_settings_service, test_live_settings, test_vklayer_settings_fields, test_vklayer_logic and `python scripts/run_tests.py --agent --discard-passed test_vklayer_parity_inventory`.

**Depends on** — 10.

### 12. Exercise failure recovery and downstream lighting

**What** — Prove safe cancellation, fallback, mixed lighting and real GPU consumption.

**Where** — src/vklayer/{gpu_probe_queue.h,gpu_probe_dispatch.h,probe_gi.inl} fixture guards, src/vklayer/{gpu_probe_solve.comp,probe_gi.inl}, src/gi/{world_gi.h,world_gi.cpp}, tests/{vklayer_logic.cpp,vklayer_probe_worker.cpp,test_vklayer_probe_worker.py,vklayer_ray_query_gpu.py,test_vklayer_gpu_lighting.py,test_vklayer_probe_solve_gpu.cpp,test_vklayer_probe_solve_gpu.py,test_world_material_texels.cpp,probe_gi_tolerances.json}.

**How** — Extend NORTHLIGHT_VKLAYER_GPU_FIXTURE fault injection. Fail at wrapper boundaries without issuing invalid Vulkan calls (docs/plans/vulkan/vulkan-ray-query.DECISIONS.md:26-32). Cover GIFastBVH=0, unsupported, missing functions, refused creation, budget, allocation, setup, submit, stalled submission, pending fence, fence error, failed invalidation and corrupt output. Verify CPU reference output and reason, no wait calls or blocking locks on submit hooks, cancellation before/after claim and after fence, no late cache writes, both submit APIs, two devices, replacement, eviction and stop with outstanding commands. Verify ordering with mock dispatch and real validation. Keep the empty-scene negative control and uploaded/drawn proof from tests/vklayer_ray_query_gpu.py:45-89. GI branches overlap the worker and fixtures. Add cases to the existing harness functions.

Then make the lighting layered on top match, in this order.

*a. Failing checks first.* Build on the uncommitted edits to tests/test_vklayer_probe_solve_gpu.cpp and .py, which run an actor, the detail and coarse layers and a mixed CPU/GPU grid (`checkDownstream`, modes `downstream-synthetic` and `downstream-world`) and print `DOWNSTREAM_RESULT`. Correct four things in them. `checkDownstream` relights its starting probes without the aurora response although the world scenes have an aurora and every CPU layer includes it, so pass each answer's angular response to relightProbe. The 12-yard filter for `relative_patch` measures from the actor's first position in every step, so measure from that step's position. Move the walls, floor and ceiling of the new halls slightly off round coordinates: the probe at (32,32,0) in `down-opaque` has a ray on a geometric edge, where shifting the probe by 1e-5 to 3e-5 yards changes the CPU's own fixed light by at least the 0.0089 failure. Lowering only the floor by one yard does not help. Confirm with CPU solves of `down-opaque` at ±1e-5 and ±3e-5 yards per axis that no probe changes by more than the `opaque_untextured` fixed_sh maximum, keep every probe in the comparison. Assert that the 5th percentile, median and 95th percentile of `relative_patch` each stay within ±0.01, where the CPU side is the same layer, on the same CPU surfaces, over probes solved by that CPU solver. Medians on the code before this step, with the aurora included: Ratchet -5%, Dalaran -8%, foliage hall -16%, Felwood -25% (held there by the layer's 25% darkening limit). See those fail before changing src.

Add the image check to tests/test_vklayer_gpu_lighting.py. Render a hall with two layers of cutout foliage above the actor, with GIDynamicProbes 0 and 1 and ray-query GI off and on, 64 rays, 3 bounces, haze_scene static-sun-actor-indirect-indexed, NORTHLIGHT_TEST_EQUIPMENT_FOG_BANK=indirect, actor roots (0,0,22) and (-8,3,24), and NORTHLIGHT_TEST_WAIT_LOG='complete lighting after'. `.agents/plans/gpu-static-world-scene/actor-patch-4.3.py` holds the scene geometry and settings if present. For each root subtract the picture without corrections from the one with them, and require the GPU and CPU differences to agree within 2 of 255 levels averaged over the colour channels in every pixel. Before this step 22,304 of 57,600 pixels change by more than that on the GPU and none on the CPU. Require GPU solves in the log. These two limits are frozen here. If the finished change misses one, stop and ask the user, never raise it.

*b. Precise ray directions.* In src/vklayer/gpu_probe_solve.comp replace the built-in sin and cos for the ray angle, the probe's azimuth and the bounce samples with one function that reduces the angle by multiples of π/2 in two parts and evaluates short polynomials. The built-in precision causes the `down-high-contrast` moment failures (1.26e-5 against 1.1e-5, and 1.36e-5 against 1.3e-5). Replacing it for the first two cut both below 5e-7 on an RTX 3080. Leave tests/probe_gi_tolerances.json limits as they are and rerun every GPU probe test.

*c. The GPU's surfaces for CPU solves.* Add an optional x64-only flag, default off, to LocalSceneCache::build. When set, convert each material with one new x64 function in src/gi/world_gi.h, built on summarizeStaticMaterial (src/gi/world_gi.cpp:1443), where materials enter the shared bank and the region (about lines 1969-1990 and 2040-2052), on the fast and the fallback path: a cutout becomes a material that rejects every hit, any other drops its texels and takes the mean reflectance as albedo. Keep roomDiffuse, flags and triangles. Convert only when a bank or region material is created, and keep the result per source model so that a model cut by the crop edge does not average its textures again on every move. If the summary refuses a material, keep that material unchanged, the GPU packer then refuses the scene. Make the flag part of the reset condition beside impl_->accelerated, so converted and textured pieces never mix. The placement list and the GPU packer keep reading the original models. In loadGeometry (src/vklayer/probe_gi.inl) set the flag when the device has a static scene and supportsProbeSolve(), its probe queue is neither closed nor faulted, and request.fast is set. Decide once per loaded crop: a GPU refusal or fault keeps the current crop's surfaces, and the next loaded crop decides again. A card that refuses every scene therefore stays on simplified surfaces. That is accepted, step 14 documents it. Captured backdrops never pass through this loader. DynamicProbeLayer, DetailProbeLayer, CoarseProbeLayer and ProbeVisibilityCache need no change because they trace that crop. In `checkDownstream`, world scenes use the loader's flag. The synthetic halls do not go through the loader, so convert their materials with the same function. Test in tests/test_world_material_texels.cpp: flag off leaves the output identical on x86 and x86_64, flag on for textured, cutout, all-passing and untextured materials, warm and cold builds, and switching the flag both ways. Run the D3D9 and D3D11 tests that use src/gi and require unchanged output.

Also add a near-exact check to test_vklayer_probe_solve_gpu: solve the CPU reference on simplified surfaces (the loader's flag for world scenes, the conversion function for synthetic ones) and compare with the GPU for textured, cutout and high_contrast. The full-texture limits for textured and cutout cannot detect broken lighting (moment errors cannot exceed 1.0, their limits are 1.5 and 2.0). For each probe valid in both, divide the largest per-channel L2 difference of the relit coefficients (aurora included) by the CPU probe's summed constant coefficients, at least 1e-3. Count a probe as different above 0.01, or when a first moment differs by more than 0.001 of reach. Per scene require at most 5% different probes, a median ratio of at most 0.001 and a validity mismatch on at most 0.5% of all probes. Percentiles and maxima are printed, not limited, because a ray on a triangle edge can take another path in each solver. On Stormwind, Stormwind Keep, Goldshire and Darkshire with mean colours and the precise directions of b, 0.19% to 1.62% of probes differed, the largest median was 4.6e-5 and validity never differed. Store these limits under a new key in tests/probe_gi_tolerances.json without touching existing values. Run the calibration scenes first, then acceptance positions that appear nowhere in the test yet, since the current Dalaran, Ratchet and Felwood positions were already used to choose this approach. On a miss stop and ask the user, never raise a limit.

*d. Scene identity.* In dispatchGpuBatch (src/vklayer/probe_gi.inl:147-151) keep the generation of the ticket GI last prepared for the current geometry revision and take the scene with acquire(generation), so a later second user of the scene with an equal revision number cannot be mistaken for GI's. Clear it with the crop. An empty result means not published. Cover two requesters with equal revisions in tests/vklayer_probe_worker.cpp.

*e. Full checks.* Check static, dynamic, detail and coarse output separately. On opaque, high-contrast black/white, textured and cutout scenes compare identical CPU/GPU probe positions before and after a moving actor enters. Require a valid nonzero correction, full weight through 12 yards and fade to zero at 24, maximum 25% reduction when the three constant coefficients sum above 1e-6, unchanged static moments and validity. Exercise a boundary with CPU fallback and a GPU neighbour. Check the frozen numerical limits and the two limits in a, and inspect matched actor crops for patches, seams and light leaks. Use .agents/docs/agent-setup.md:41-45 for reduced evidence. In tests/vklayer_probe_worker.cpp solve a request with a captured login backdrop on a device whose GPU solver is usable, and require no scene preparation, no GPU batch and full-texture CPU output. Run test_world_material_texels, test_vklayer_probe_worker, test_probe_preflight, test_probe_relight_cache, test_probe_local_visibility and test_vklayer_probe_upload. Run each GPU test separately under step 5 validation, including test_vklayer_gpu_lighting. Require actual GPU solves, zero validation warnings/errors and no skipped evidence.

Last, follow .agents/docs/live-client-testing.md and capture matching views in Ratchet and a forest with ray-query GI off and on, standing and walking, in the open and under cover. Look for patches that follow the character or the camera. Show the pairs to the user and wait: forests are expected to look brighter, because full-cutout CPU probes in Felwood were 36% darker than GPU probes (median). The step stays open until the user accepts them. If they are rejected, stop before step 13 and ask how GI should treat cutouts.

**Depends on** — 11.

### 13. Automate matched comparisons

**What** — Compare saved old and new GPU runs and measure two-minute walks.

**Where** — scripts/compare_gi_ray_query.py, tests/test_compare_gi_ray_query.py, scripts/benchmark_gameplay.py, tests/test_gameplay_benchmark.py, scripts/northrend_fixture_server.py, tests/test_northrend_fixture.py, new scripts/fixtures/gameplay-benchmark/gi-walk-route.json, src/vklayer/{probe_gi.inl,gpu_static_world_scene.inl,gpu_probe_queue.h} and src/gi/{world_gi.h,world_gi.cpp}.

**How** — Preserve existing CLI and CPU-vs-GPU verdicts (scripts/compare_gi_ray_query.py:33-94,115-160,194-216). Add --baseline <old-folder> to --compare-only for comparison with the candidate folder. Validate each set independently, pair corresponding GPU runs across versions, require matching inputs, checkpoints, driver, hardware, resolution, settings, duration and route. Permit only recorded build identity differences: runtime_sha256 and the digest of northlight-quality.ini in settings.files, which always differs because the candidate's packaged file has the new GIRayQuery line (scripts/tideglass_receipt.py:121-122). Across builds compare the parsed settings sections and overrides instead, treating a missing GIRayQuery as 0. Apply the same rule to --walk-compare. Keep today's exact comparison within one build. Test a pair whose digests differ and whose values match, and a pair with one different value. Require positive supplied, balanced submitted/answered, complete arrivals, traced counts and no fallback hiding a failed workload. Parse both legacy timing and new GPU timing without double counting. Report first lighting p50/p90 separately. Use verdict(candidate, baseline) on per-run medians for complete lighting and per-run frame p50/p95/p99. Require faster complete and no slower frame percentile under the 2% and nonoverlap rule. Keep supports_automatic separate.

Add --walk-compare for paired folders containing saved logs and route manifests. Match scene, start map and position, facing, speed, timed movement inputs, checkpoints, duration and settings. Drive both runtimes with the candidate's scripts/benchmark_gameplay.py in its foreground --explore single-scene mode (lines 3611-3613, 3799-3809), using --case x64-vklayer --effects 1 --gi-ray-query on. Explore rejects --gi-ray-query today and the script strips inherited NORTHLIGHT_ variables (lines 2700-2701), so add gi_ray_query to EXPLORE_OPTIONS (lines 80-84). layer_environment (lines 3355-3360) then sets the override and the option already turns on Diagnostics=1 (line 1595).

Add --walk-route <json>, valid only with --explore. gi-walk-route.json holds the scene name, map, spawn position and facing, warmup seconds, and a list of timed forward and turn key-down/key-up events that covers 120 seconds on a clear path. Before launch the route file sets the server's --spawn-map and --spawn values (lines 2661-2664), so reject --walk-route together with either option. Reject a scene other than the route's, and choose one that does not add --flying (lines 2678-2680). After PLAYER_SPAWN and the warmup, explore_client (lines 2626-2650) sends these keys only to the client window it started, stops and marks the run interrupted if that window loses focus, then closes that client. It saves walk-manifest.json beside the run's logs with the route hash, planned and actual event times, walk start and end timestamps in the log's clock, positions at start, checkpoints and end, build ID, driver, hardware, resolution, settings and status. Take positions from the fixture server's log, because the renderer log does not write the position regularly and the baseline build cannot change. Make northrend_fixture_server.py parse the client's movement packets, which its opcode chain (lines 768-882) ignores today, and log time, map, position and facing at a bounded rate. Copy the client logs into the same folder. --walk-compare reads these manifests and rejects interrupted runs and pairs whose positions diverge at a checkpoint. Use only GIRAYINDEX lines inside the walk window, excluding warmup. Compare successful GIRAYINDEX prepared ms per geometry update with src/vklayer/probe_gi.inl:102-116. Include all incremental CPU selection overhead, packing, allocations, staging copies and build-command preparation outside shared CPU crop work, sum split preparation intervals per revision, exclude queue/fence waits and GPU execution. Include retained-only TLAS updates. Today's timer covers only scene.prepare (src/vklayer/probe_gi.inl:217-219). Also time the placement capture inside LocalSceneCache::build (src/gi/world_gi.cpp:1875-1882, 1941-1951), the material conversion of step 12c in the same build and the build-command recording in src/vklayer/gpu_probe_queue.h:268, and log them per revision once recording ends. The baseline's log leaves out its own command recording and cannot change, so state with the results that the comparison slightly favours the baseline. Report counts, distribution and median per matched walk. Reject empty logs, unmatched routes, missing revisions and fallback. GI branches overlap the old timing site. Keep its log prefix and extend fields locally. Test parsers, missing measurements, swapped identities, ties, threshold edges, first-only regression, frame regression and successful verdicts with test_compare_gi_ray_query. Test --gi-ray-query and --walk-route with --explore, rejection of --walk-route without it or with --spawn or --spawn-map, the spawn passed to the server, the environment passed to the client, key timing, focus loss and the manifest with test_gameplay_benchmark, and movement packet parsing, including malformed packets, with test_northrend_fixture.

**Depends on** — 9, 10.

### 14. Record evidence and update the layer guide

**What** — Verify the delivered build and publish measured outcomes.

**Where** — docs/x64-vulkan-layer.md:78-105,166-172,727-788,818 onward, docs/changelog.md (Unreleased), docs/vulkan.parity.keys.md, tests/README.md and ignored out/ evidence directories.

**How** — Run `python scripts/check_layout.py`, the targeted tests above including test_world_material_texels, then `python scripts/run_tests.py --agent --discard-passed --strict --suite vklayer` after individual GPU passes. Build with `python scripts/package_vulkan_layer.py` in separate clean baseline (00214e24) and candidate trees. Keep packages, settings and results separate. Follow .agents/docs/live-client-testing.md. Verify Ctrl+Shift+F11 in English, saved restart behavior and hidden proxy controls. Archive logs before relaunch, close only the specific test client PID started by this run and report it. On timeout or crash preserve incomplete evidence, restore the test launch environment and rerun a matched pair in fresh output folders. Never overwrite saved runs or change the user's installation.

Run `python scripts/compare_gi_ray_query.py <new-folder> --runtime <unpacked-runtime> --pairs 3` for each build with the same client and hardware, folders on the client drive. Compare via `python scripts/compare_gi_ray_query.py <candidate> --compare-only --baseline <baseline>`. Do one trial walk first and check in its manifest and server log that the client starts at the route's position and follows the clear path. Then alternate baseline and candidate for at least three matched walk pairs, each started from the candidate tree with `python scripts/benchmark_gameplay.py --explore --case x64-vklayer --effects 1 --gi-ray-query on --scene <the route's scene> --walk-route scripts/fixtures/gameplay-benchmark/gi-walk-route.json --runtime <unpacked-runtime> --output <new-folder>`, then run `python scripts/compare_gi_ray_query.py <candidate-walks> --walk-compare --baseline <baseline-walks>`. Require lower median preparation across matched update samples. Publish per-build CPU comparisons, old GPU vs new GPU, walk results, first and complete p50/p90, frame percentiles, verdicts, sample counts, build IDs, settings, validation and memory peaks. Do not substitute the historical 106/146 ms figures. Document the toggle, env precedence (1 and 0 override, any other value uses the saved setting, which lines 168-169 of the guide contradict), model sharing, that CPU solves beside the GPU use its simplified surfaces, that a card whose log reports a refusal for every area should have the setting turned off, approximation limits, calibrated thresholds, CPU visibility, failure diagnostics and pending manual evidence. GI branches and Test split overlap the guide and README. Update the changelog's ray-query entry, which still describes first-hit tracing and the environment variable alone: whole probes solved on the GPU, the new setting, and the changed look of forests. Replace only the ray-query subsection and related settings/test references. Leave unrelated results and historical plans intact. Failures remain unticked with exact evidence.

**Depends on** — 12, 13.

## Acceptance criteria

- [ ] AC-1 → steps 1–5, 9, 14 — **Shared module boundary:** The GPU static world scene lives in its own header/implementation module under `src/vklayer/` (globally unique file basenames verified by `python scripts/check_layout.py`), exposes a read-only GPU scene handle (active TLAS + triangle/material buffers) independent of `probe_gi.inl`, and is consumed only by Probe GI in this change.
- [ ] AC-2 → steps 1–5, 7, 12 — **BLAS caching & incremental TLAS:** A unit/GPU test simulating walking across tile boundaries proves that previously built BLASes are reused (zero BLAS rebuilds for geometry still in the active crop, terrain and placements cut by the crop edge included), only newly entered geometry triggers BLAS builds, TLAS rebuilds complete without rebuilding retained BLASes, and an instance listed in several tiles appears once. Include a placement whose out-of-crop triangles can cast a shadow. Compare GPU lighting with the CPU reference before and after the move and require both differences to stay within tolerance.
- [ ] AC-3 → steps 6–9, 12 — **Full GPU multi-bounce GI parity (within tolerance):** A Vulkan GPU test (`tests/` with `ray-query` requirement) solves static probes on the GPU across multi-bounce scenes (sun, sky, secondary/moon, local point lights, and `roomDiffuse`) and asserts that `ProbeResponse`, `moments`, `valid`, and optional `AngularSkyResponse` match the CPU solver within defined numerical tolerances. It also verifies that GPU-solved probes use no CPU ray tracing for light transport or shadows (`BVH::trace`, `BVH::surfaceHit` or `BVH::occluded`). This check excludes the CPU reference solve and separate `ProbeLocalVisibility` queries (`BVH::tracePlane`).
- [ ] AC-4 → steps 7–9, 12 (manual — leave unticked, report as pending) — **Fast relighting & downstream layers preserved:** Automated test verifies that GPU-solved probes populate `ProbeRelightCache` and relight on sun, sky and moon colour or intensity changes and cloud changes without re-tracing, that a changed sun direction still re-traces, and that `DynamicProbeLayer`, `DetailProbeLayer`, and `CoarseProbeLayer` produce valid output on top of GPU-solved static probes. Include a high-contrast material with large black and white regions so a single mean colour differs from the colour at individual hits. In that scene and other textured and cutout scenes with an actor present, verify that a valid moving-actor correction is applied, that the difference between CPU-solved and GPU-solved probes at the same position stays within the defined tolerance, and that a captured image shows no patch around the actor. Within 12 yards of the actor, what the correction adds to GPU-solved probes differs from what it adds to CPU-solved probes by at most 1% of the GPU probe's light at the 5th percentile, median and 95th percentile. In the foliage image, the actor's effect with GPU probes differs from its effect with CPU probes by at most 2 of 255 levels averaged over the colour channels, in every pixel. When CPU and GPU solve the same simplified surfaces, in each scene at most 5% of probes differ by more than 1%, the median difference is at most 0.1%, and at most 0.5% of probes differ in validity. Matching live Ratchet and forest views with the setting off and on are accepted by the user.
- [ ] AC-5 → steps 9–10, 14 — **Legacy PR #170 first-hit-only path removed:** The five files named in requirement 7 no longer exist, and `git grep -n -w -E "probe_first_hit|ProbeHitMargin|ProbeHitNeedleError|prepareProbeHitScene|packProbeHitRays|readProbeHit|readProbeHits|ProbeFirstHits|ProbeFirstHitBatch|NORTHLIGHT_PROBE_FIRST_HITS|BVH::surfaceHit" -- . ':!docs' ':!.agents'` returns zero hits (currently matches `scripts/build_vulkan_layer.py`, `src/gi/`, `src/vklayer/` and tests).
- [ ] AC-6 → steps 11, 14 (manual — leave unticked, report as pending) — **UI setting, default OFF, restart flag, and env override:**
  - Setting defaults to `0` (OFF) in `northlight-quality.ini`, appears in English under GI in the x64 Vulkan layer's settings panel with the restart-required indicator, does not appear in the D3D9 panel or the D3D9 proxy's native Vulkan host panel, and, when OFF without an override, adds no ray-query extensions or features to `vkCreateDevice` while preserving the layer's other device requests.
  - Enabling the setting in `northlight-quality.ini` (and restarting) or launching with `NORTHLIGHT_VKLAYER_GI_RAY_QUERY=1` enables GPU static world scene + GPU GI; `NORTHLIGHT_VKLAYER_GI_RAY_QUERY=0` forces CPU fallback even when the INI setting is `1`. `GIFastBVH=0` keeps probe solving on the CPU in every case.
  - `python scripts/run_tests.py --agent --discard-passed test_vklayer_parity_inventory` passes with the new key recorded in `docs/vulkan.parity.keys.md`.
- [x] AC-7 → steps 3–5, 7, 9, 12 — **Fallback & Vulkan validation safety:** For active requests, `GIFastBVH=0` and simulated unsupported-device, over-budget, setup, submit, fence and readback failures switch to CPU solving with a logged reason and no render-thread stall. A superseded pass cancels without restarting on the CPU or reporting completion. Device teardown stops the solver and drains in-flight GPU work before freeing resources. A BLAS-eviction test keeps the GPU path working and frees nothing that in-flight GPU work still uses. All of them pass with Vulkan validation + synchronization checks enabled (zero errors/warnings).
- [ ] AC-8 → steps 13–14 (manual — leave unticked, report as pending) — **Walking & teleport benchmark evidence:** Compare the new GPU solver with the PR #170 path at `00214e24` on the same hardware, settings and routes. On matched two-minute walks, require lower median solver-thread preparation time per geometry update, excluding GPU execution in both runs. On the teleport route, require faster median complete lighting and no slower frame-time metric (p50, p95, p99) under the comparison script's verdict rules. Report median and 90th-percentile first lighting for comparison only. Record separate runs of both GPU versions because `scripts/compare_gi_ray_query.py` compares GPU with CPU within one version. Retain the new solver's CPU comparison and publish all three sets of results and the walking measurements in `docs/x64-vulkan-layer.md`.

### AC-5 removal audit

Run the exact AC-5 command above and the additional case-insensitive whole-word sweep below from the repository root. Check the five paths in step 10 are absent on disk and in the final patch. For the base counts below insert `00214e24` before `--`. The exact search has no allowed hits outside its exclusions. The additional search allows only the unrelated local variable probeIndex in scripts/gpu_bvh_prototype.hlsl:238-244. Historical docs and private plans are excluded. Also check untracked new code before handoff.

```powershell
git grep -n -i -w -E "probe[ _-]?first[ _-]?hits?([ _-]?(batch|measure|scope|timer|totals|sample|directions|comp|(count|replay)[ _-]?hook))?|probe[ _-]?hit[ _-]?(margin|needle[ _-]?error)|prepare[ _-]?probe[ _-]?hit[ _-]?scene|pack[ _-]?probe[ _-]?hit[ _-]?rays|read[ _-]?probe[ _-]?hits?|northlight[ _-]?probe[ _-]?first[ _-]?hits|bvh::surface[ _-]?hit|probe[ _-]?(index|batch|tracer)|test[ _-]?(vklayer[ _-]?)?probe[ _-]?first[ _-]?hit[ _-]?(gpu|replay)|compile[ _-]?probe[ _-]?first[ _-]?hit|probe[ _-]?first[ _-]?hit[ _-]?comp[ _-]?(spv|h)" -- . ':!docs' ':!.agents'
```

Base matching lines by file, exact then additional. The exact command matched 89 lines.

```text
scripts/build_vulkan_layer.py 2 5
scripts/gpu_bvh_prototype.hlsl 0 4
src/gi/gi_solve_pool.h 3 7
src/gi/probe_first_hit_measure.h 0 12
src/gi/world_gi.cpp 12 18
src/gi/world_gi.h 10 11
src/gi/world_probe_cache.h 5 5
src/vklayer/probe_batch.h 4 8
src/vklayer/probe_first_hit.comp 1 1
src/vklayer/probe_first_hit.h 16 18
src/vklayer/probe_gi.inl 0 10
src/vklayer/probe_index.h 1 10
src/vklayer/probe_tracer.h 1 5
src/vklayer/ray_query_device.h 1 1
src/vklayer/vk_layer_northlight.cpp 0 5
tests/README.md 0 1
tests/discovery.txt 0 2
tests/probe_first_hit_count_hook.h 0 1
tests/suites.json 0 2
tests/test_probe_first_hit_replay.cpp 0 1
tests/test_probe_first_hit_replay.py 0 2
tests/test_probe_preflight.cpp 8 9
tests/test_probe_preflight.py 0 1
tests/test_probe_relight_cache.cpp 4 4
tests/test_vklayer_probe_first_hit_gpu.cpp 17 24
tests/test_vklayer_probe_first_hit_gpu.py 2 5
tests/test_vklayer_probe_worker.py 0 1
tests/vklayer_logic.cpp 2 19
tests/vklayer_probe_worker.cpp 0 4
```

## Decisions log

When a settled decision deviates from or extends this plan, append one line — the decision and its why — to `gpu-static-world-scene.DECISIONS.md` beside this plan, the moment it's settled.

## Tasks

### Group 1 — GPU copy of the static world, not yet used by the game

- *Depends on* nothing

- [x] **1.1 List full model placements beside the CPU crop** — step 1
  - *Done when* `test_world_material_texels` passes and CPU output is unchanged
  - *Satisfies* AC-1, AC-2 (part)
  - *Commit* `Expose full static model placements to the Vulkan GI worker`
- [x] **1.2 Pack shared models and average material colours** — step 2
  - *Done when* `test_vklayer_logic` passes with the new packing cases
  - *Satisfies* AC-1, AC-2 (part)
  - *Commit* `Pack shared static models for the Vulkan GPU scene`
- [x] **1.3 Reserve GPU memory within the cap** — step 3
  - *Done when* `test_vklayer_logic` passes the cap, overflow, fragmentation and delayed-release cases
  - *Satisfies* AC-1, AC-2, AC-7 (part)
  - *Commit* `Add bounded GPU storage for the Vulkan static world scene`
- [x] **1.4 Build models incrementally and prove it on the GPU** — steps 4–5
  - *Done when* `test_vklayer_static_scene_gpu` passes alone with zero validation messages and Dalaran peak memory is under the cap
  - *Satisfies* AC-1, AC-2, AC-7 (part)
  - *Commit* `Build the Vulkan static world scene incrementally`

### Group 2 — Probe lighting solved on the GPU

- *Depends on* Group 1
- *Try it* start the x64 client with `NORTHLIGHT_VKLAYER_GI_RAY_QUERY=1`

- [x] **2.1 Add the lighting shader and the code that runs it** — step 6, step 7 (dispatch, direct tests and Dalaran peak memory)
  - *Done when* `test_vklayer_probe_solve_gpu` passes its exact checks with zero CPU transport calls and zero validation messages, and Dalaran peak memory with solver buffers is under the cap
  - *Satisfies* AC-3, AC-7 (part)
  - *Commit* `Solve complete static GI probes in a Vulkan compute shader`
- [x] **2.2 Freeze error limits, then test the reserved scenes** — step 7 (calibration and acceptance)
  - *Done when* `tests/probe_gi_tolerances.json` is frozen before any held-out run and the held-out scenes then pass `test_vklayer_probe_solve_gpu`
  - *Satisfies* AC-2, AC-3 (part)
  - *Commit* `Freeze GPU probe GI tolerances and check held-out scenes`
- [x] **2.3 Accept GPU results into the existing caches** — step 8
  - *Done when* `test_probe_relight_cache` and `test_vklayer_logic` pass
  - *Satisfies* AC-3, AC-4 (part)
  - *Commit* `Admit GPU-solved probes to the relight cache`
- [x] **2.4 Switch the worker and device to GPU batches** — step 9
  - *Done when* `test_vklayer_probe_worker` and `test_vklayer_gpu_lighting` pass and real GPU solves are logged
  - *Satisfies* AC-1, AC-3, AC-4, AC-5, AC-7 (part)
  - *Commit* `Switch Vulkan probe GI to whole-probe GPU batches`

### Group 3 — Old first-hit path removed

- *Depends on* Group 2

- [x] **3.1 Delete the old path and move its useful tests** — step 10
  - *Done when* both AC-5 searches are clean, `python scripts/check_layout.py` passes, discovery is regenerated and the updated tests pass
  - *Satisfies* AC-5
  - *Commit* `Remove the Vulkan first-hit probe path`

### Group 4 — Setting for players, with proven fallback

- *Depends on* Group 3

- [x] **4.1 Add the `GIRayQuery` setting** — step 11
  - *Done when* the seven test selectors listed in step 11 pass
  - *Satisfies* AC-6 (automated part)
  - *Commit* `Add hardware ray-traced GI setting for the Vulkan layer`
- [x] **4.2 Test every failure and cancellation case** — step 12 (first paragraph)
  - *Done when* each injected failure falls back to the CPU with a logged reason, cancellation and teardown cases pass and validation is clean
  - *Satisfies* AC-7
  - *Commit* `Verify Vulkan GPU GI fallback and cancellation`
- [x] **4.3 Make the GPU's ray directions precise** — step 12a (aurora, `relative_patch` distance and hall position corrections), step 12b, step 12e (static, actor, detail and coarse checks, mixed CPU/GPU boundary)
  - *Done when* `test_vklayer_probe_solve_gpu` first fails on the `down-high-contrast` moments, then passes with unchanged limits, and CPU solves of `down-opaque` at ±1e-5 and ±3e-5 yards per axis stay within the `opaque_untextured` `fixed_sh` maximum
  - *Satisfies* AC-3, AC-4 (part)
  - *Commit* `Use precise ray directions in the Vulkan GI shader`
- [ ] **4.4 Add simplified surfaces for CPU solves, off by default** — step 12a (`relative_patch` limit), step 12c (`LocalSceneCache::build` flag, conversion function, near-exact check)
  - *Done when* the ±0.01 `relative_patch` check fails before the change and passes after it, and `test_world_material_texels`, the near-exact check and the D3D9 and D3D11 tests that use `src/gi` pass
  - *Satisfies* AC-3, AC-4 (part)
  - *Commit* `Add simplified GI surfaces that match the GPU solver`
- [ ] **4.5 Use simplified surfaces beside the GPU solver** — step 12a (foliage image check), step 12c (`loadGeometry`), step 12e (captured login backdrop)
  - *Done when* the image check in `test_vklayer_gpu_lighting` fails before the change and stays within 2 of 255 levels after it, and `test_vklayer_probe_worker` passes with the login backdrop case
  - *Satisfies* AC-4 (part)
  - *Commit* `Match CPU GI surfaces to the Vulkan GPU solver`
- [ ] **4.6 Look up the GPU scene by its generation** — step 12d
  - *Done when* `test_vklayer_probe_worker` passes with two requesters that have equal revisions
  - *Satisfies* AC-1, AC-3 (part)
  - *Commit* `Select the Vulkan GI scene by generation`
- [ ] **4.7 Run the full lighting checks and get the user's approval in game** — step 12e (remaining checks and full test runs), step 12 (last paragraph, live captures)
  - *Done when* every test listed in step 12e passes with real GPU solves and zero validation messages, and the user accepts the Ratchet and forest picture pairs; if the user rejects them, stop before Group 5
  - *Satisfies* AC-2, AC-3, AC-4
  - *Commit* `Verify actor and detail lighting over GPU-solved probes`

### Group 5 — Tools to compare builds and walks

- *Depends on* Group 4

- [ ] **5.1 Compare saved runs of two builds** — step 13 (`--baseline`)
  - *Done when* `test_compare_gi_ray_query` passes with the cross-build cases
  - *Satisfies* AC-8 (tooling)
  - *Commit* `Compare Vulkan GI runs across builds`
- [ ] **5.2 Log the full preparation time per geometry update** — step 13 (timers in `src/vklayer` and `src/gi`)
  - *Done when* `test_vklayer_probe_worker` and `test_vklayer_logic` pass and a GPU run logs placement capture, material conversion and command recording per revision
  - *Satisfies* AC-8 (tooling)
  - *Commit* `Log complete GPU scene preparation time`
- [ ] **5.3 Log player positions in the fixture server** — step 13 (movement packets)
  - *Done when* `test_northrend_fixture` passes, including malformed packets
  - *Satisfies* AC-8 (tooling)
  - *Commit* `Log player movement in the Northrend fixture server`
- [ ] **5.4 Automate the two-minute walk** — step 13 (`--gi-ray-query` with `--explore`, `--walk-route`, route file, manifest), after 5.3
  - *Done when* `test_gameplay_benchmark` passes
  - *Satisfies* AC-8 (tooling)
  - *Commit* `Add a timed walk route to the gameplay benchmark`
- [ ] **5.5 Compare matched walks** — step 13 (`--walk-compare`), after 5.2 and 5.4
  - *Done when* `test_compare_gi_ray_query` passes with the walk cases
  - *Satisfies* AC-8 (tooling)
  - *Commit* `Compare preparation time on matched GI walks`

### Group 6 — Documentation and measured results

- *Depends on* Groups 4 and 5

- [ ] **6.1 Update the guide and changelog** — step 14 (all text that needs no measurements)
  - *Done when* the guide, changelog, parity page and `tests/README.md` describe the delivered behaviour and `test_quality_docs` and `test_vklayer_parity_inventory` pass
  - *Satisfies* AC-6 (documentation)
  - *Commit* `Document hardware ray-traced GI`
- [ ] **6.2 Run the final checks and the teleport benchmark** — step 14 (layout, targeted tests, strict suite, both packages, settings panel, teleport runs and their results)
  - *Done when* `python scripts/check_layout.py`, both AC-5 searches and the strict `vklayer` suite pass and `docs/x64-vulkan-layer.md` has all three teleport comparisons
  - *Satisfies* AC-1, AC-5, AC-6, AC-8 (teleport part)
  - *Commit* `Record Vulkan GPU GI teleport results`
- [ ] **6.3 Run the walk benchmark** — step 14 (trial walk, at least three matched pairs and their results)
  - *Done when* `docs/x64-vulkan-layer.md` has the walk results; manual criteria stay unticked and are reported as pending
  - *Satisfies* AC-8 (walking part)
  - *Commit* `Record Vulkan GPU GI walking results`
