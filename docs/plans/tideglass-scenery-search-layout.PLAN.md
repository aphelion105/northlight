# Faster scenery search for Tideglass "World" reflections: data layout

Status: draft. **No code may be written until the user approves it.** Git writes, installing into the game folder and
replacing the user's DLL each need their own explicit go-ahead.

## Goal

Lower the GPU time of the Tideglass reflection ray pass in the x64 Vulkan layer when "Reflection source" is "World"
(`ReflectionProducer=3`), with the same picture. The change is the layout of the search data and the shader loop that
reads it. Hardware ray tracing, fewer rays and a shorter reach are out of scope.

## Evidence

Measured 2026-12-28 on the user's RTX 3080, 2560x1440, `ReflectionResolution=75`, one lake view in Azeroth, one run:

| Mean GPU ms | World | Host view (on-screen trace only) |
|---|---|---|
| Ray pass | 3.7 (`Tideglass actor reflection`) | 0.7 (`Tideglass screen reflection`) |
| All layer passes | 10.5 | 7.4 |

- The searches for scenery, ships and actors together cost about 3.0 ms. That is the ceiling for this plan. The split
  between them is not measured, so step 0 measures it.
- The search data there: 767,725 boxes, 116.6 MB. An earlier session logged 771,489 boxes and 1,265,843 triangles.
- The search buffer most likely sits in video memory already: the log lists memory type 5 as device-local and
  host-visible, and `uploadStaticMirror` asks for that kind first. Not confirmed for the buffer itself.
- Large isolated spikes (about 5.5 or 11 ms on any pass) also occurred with reflections off. They are not part of this work.

## Current code

- `src/vklayer/tideglass_static_mirror.hlsli`: `traceMirror` (search), `shadeMirror`, `traceAuthoredMirror`,
  `traceShips`. This is the only shader file that reads the box list.
- It is included by `tideglass_reflection.hlsl` (water and slime) and `tideglass_underwater_mirror.hlsl`. The second passes
  a direction that is **not normalized**, so distances are multiples of its length.
- `src/vklayer/tideglass_static_mirror.inl`: `packStaticMirror` writes header, boxes, triangles, vertices, materials and
  texels into one word array. `buildStaticMirror` calls it for scenery and `buildFixtureMirror` for the test scene.
  `buildShipModels` in `tideglass_ships.inl` calls it per ship and joins the results in one buffer, so every offset
  counts from the model's first word.
- `BVH::exportRayTree` (`src/gi/world_gi.cpp`) produces the box list. The D3D11 add-on uses it too
  (`src/d3d11/d3d11_water_mirror.h`): **do not change it or `RayNode`**.
- `packRasterCasters` (`static_sun_far.inl`) shares `MirrorArenaHeader` and `MirrorArenaMaterial`, but writes its own
  vertices and no boxes. Its layout must not change.

Why the current layout is expensive (from reading the code, not yet measured per cause):

1. A box is 36 bytes, so reads cross 16-byte boundaries.
2. The position of a second child is only known after reading the first child's `end`. The two reads depend on each other
   and are usually far apart in memory.
3. A visited box is read a second time for its triangle range and `end`.
4. Each triangle test reads its indices, three full 32-byte vertices (only 12 bytes of each are positions) and the whole
   44-byte material, even when the material has no cutout.

## Target layout

**A. Two boxes per node, 64 bytes.** Each node holds both children:

| Words | Content |
|---|---|
| 0-3 | child 0 low xyz, child 0 link |
| 4-7 | child 0 high xyz, child 0 triangle count |
| 8-11 | child 1 low xyz, child 1 link |
| 12-15 | child 1 high xyz, child 1 triangle count |

- Count 0: the link is a node index, except `~0u`, which marks an absent child. Otherwise it is the first triangle.
- Skip an absent child before the box test (`count == 0` and `link == ~0u`); `low > high` alone does not reject rays
  under `traceMirror`'s symmetric `min`/`max` slab test. A tree that is a single leaf becomes one node with one absent
  child.
- Start the node array on a multiple of 16 words, and each ship model too.
- About 384,000 nodes, 24.6 MB instead of 27.6 MB.

**B. Triangle data split by use, same total size.**
- Positions (12 bytes) and normal plus UV (20 bytes) go in separate arrays. The search reads only positions. Normal and UV
  are read for a cutout test and for shading.
- Keep `MirrorArenaHeader` (words 0-7) unchanged so `packRasterCasters` is unaffected. Store the normal-plus-UV array's
  word offset in word 8 (the first word of the 8-word alignment padding between the header and the 16-word-aligned node
  array).
- The top bit of the triangle's material word marks a cutout (`lit && material.alphaCutoff > 0`, matching the packed
  `cutoff > 0` so unlit fixtures with `lit = false` are not marked). Only marked triangles read their material during
  the search. Mask the bit off everywhere else.

**C. Only if A and B fall short:** 48-byte triangle records with one corner, two edges and the material. This adds about
61 MB for the scene above, which gets close to the 192 MB `ArenaBudget`. Going over makes `buildStaticMirror` retry with a
shorter reach, which changes the picture. Do not start C without asking the user.

## Rules that keep the picture the same

- Keep the triangle order from `exportRayTree`. Of two triangles at equal distance, the lower index wins.
- Keep the box and triangle arithmetic, the `.02` minimum distance and the cutout filtering unchanged.
- Visit the nearer child first. Put only the farther one on the stack, with its entry distance, and skip it when a closer
  hit was found. Because leaves live inline as `(link, count)` instead of as nodes, widen the stack to
  `uint2 waiting[MirrorStack]` (`count == 0` for an internal node, `count > 0` for a leaf range).
- Keep the give-up rule: 2,048 box tests is now 1,024 pair-node visits (count only 64-byte node reads, not popped
  waiting leaves, in both the CPU test tracer and the shader). Running out must still return `complete=false` and
  restore `best`. Rays near the limit may differ, because the two layouts count slightly differently.
- `MirrorStack` stays 32. The CPU tree can be up to 80 levels deep. The new loop stores at most one waiting child per
  level, so compute the worst case on the CPU and log it when it is above 32.

## Steps

Follow `AGENTS.md`, `.agents/docs/vulkan-layer-rules.md` and `.agents/docs/testing-rules.md`. Write each test first and
see it fail. Keep every file's line endings (`scripts/build_vulkan_layer.py` has mixed ones, so do not use `sed -i`).

**0. Baseline and cost split.**
- The working tree may hold uncommitted earlier water changes (fog limit for rays, hit pass only in
  debug views). They are the baseline. Do not revert them.
- Build a Vulkan layer package and run `scripts/benchmark_gameplay.py --case x64-vklayer --scene harbour
  --resolution 2560x1440 --render-profile`, as described in `docs/investigations/gameplay-benchmarks.md`. Read
  `vklayer_pass_gpu` in the report.
- Confirm in the run's `northlight.vulkan.log` that `source=world` reflections and the static mirror are active, with
  `ReflectionProducer=3` and `ReflectionResolution=75` in the staged `water.ini`. If the scene cannot show them, use a
  fixed lake view run by the user.
- Repeat with `ReflectionProducer=0`. The difference is scenery, ships and actors together. Pick a view without ships.
  No player setting turns off only the actors: `NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR=0` does, but only in the fixture
  build (`NORTHLIGHT_VKLAYER_GPU_FIXTURE`). `scripts/build_vulkan_layer.py` has no CLI flag for extra defines, so build
  that DLL via Python with `build_vulkan_layer.build(..., cxx_flags=('-DNORTHLIGHT_VKLAYER_GPU_FIXTURE', '-I', 'tests'))`
  at `-O2` (do not reuse `tests/vklayer_gpu_build.py`'s `-O0` DLL) for this one measurement. Because
  `scripts/benchmark_gameplay.py` strips all `NORTHLIGHT_*` environment variables before launching `WowClient64.exe`, run
  that actors-off measurement by launching the client directly on the fixed lake view with
  `NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR=0` and `NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD` set (do not rely on passing it
  through `benchmark_gameplay.py`). Confirm in the log that the pass name changes from `Tideglass actor reflection` to
  `Tideglass static mirror`.
- Three runs per setting. Record mean and spread.
- **Stop and report if the scenery search costs less than 1 ms.**

**1. Node conversion on the CPU.**
- New header `src/vklayer/static_mirror_pair_tree.h`: a pure function from the `RayNode` list to the 64-byte nodes, plus
  the depth. Handle all shapes `BVH::exportRayTree` emits: a 2-root forest when both shared region pieces (`regionOrder_`)
  and fallback triangles (`order_`) are present, 1-child internal region wrappers, and up to 7 children under one region
  box (join multi-child lists and multiple top-level roots with extra nodes in a balanced way).
- Tests in `tests/vklayer_logic.cpp`: one leaf, two leaves, a 1-child wrapper, a 2-root forest, seven children, and a
  deep tree. Also trace a few thousand fixed random rays through both layouts on the CPU and require the same triangle,
  distance and `complete`.

**2. Layout A in packer and shader.**
- Change `packStaticMirror`, `buildShipModels` (alignment) and `traceMirror`. Raise the arena version to 2 in
  `packStaticMirror` and in the shader check. `packRasterCasters` keeps its own version.
- Include the 8-word (32-byte) alignment padding between `MirrorArenaHeader` and the node array in `packStaticMirror`'s
  `fixed` byte count so the budget check does not undercount by 32 bytes. In `buildShipModels`, compute
  `aligned = (words.size() + 15) & ~size_t(15)`, check `aligned * 4 < limit` before passing `limit - aligned * 4` (to
  avoid unsigned underflow), and resize `words` to `aligned` only when `!model.words.empty()`.
- Compare images and measure (see below).

**3. Layout B in packer and shader.** Bump the arena version to 3 in `packStaticMirror` and in the shader check. Same
checks. Keep it only if it helps on top of A.

**4. Finish.** Update `docs/x64-vulkan-layer.md` if it describes the layout. Report results and ask whether to install.

## Checks

- **Images:** render every case of the `check_tideglass_*` functions for reflection scenery, sources, sampling, fog
  clouds, slime, actors, ships, underwater and budget (`tests/vklayer_tideglass_gpu.py`) before and after, and compare
  every pixel. `out/reflection-compare/compare_reflections.py` does this for all but underwater. If it is gone, wrap
  `run_parallel` from `tests/vklayer_gpu_harness.py` and hash each image. Explain every differing case.
- **Tests:** `test_vklayer_logic`, `test_shared_scene*` (they run `test_local_scene_cache.cpp`) and `scripts/check_layout.py`, which can run side by side. Then
  `python scripts/run_tests.py --agent --discard-passed --suite vklayer` (which already includes all five
  `test_vklayer_*` GPU tests). Offer `--suite gpu_vulkan` (adds `test_vulkan_native_water_gpu.py`), do not start it.
- **Speed:** the step 0 benchmark, same scene and settings, three runs, with no other GPU work running. Alternate old and
  new builds.
- **Memory and load:** compare `nodes`, `bytes` and `reach` in the `TIDEGLASS static mirror ready` log line, and the build
  time. The bytes must not grow and the reach must stay the same.

## Keep or drop

- Keep a layout if the ray pass mean falls by at least 0.3 ms and by more than the spread between runs, with the same picture.
- If A and B together save less than 0.3 ms, revert them and report. The next option is then hardware ray tracing, as a
  separate plan. `docs/plans/vulkan/vulkan-ray-query.PLAN.md` covers it for other effects and defers reflections until there
  is separate evidence.

## Risks

- The saving is unknown. If most time goes to neighbouring rays doing different work, rather than to memory reads, a new
  layout helps little.
- The pipeline cache or a stale shader could hide a mismatch between packer and shader. The version check covers this:
  a mismatch shows no scenery reflections.
- Other GPUs are untested. The layout uses no vendor feature.

## Tasks

### Group 1 — Two-boxes-per-node search data (layout A)

- *Depends on* nothing
- *Try it* a lake view in game with "Reflection source" set to "World": same picture, less ray pass GPU time (after 1.3)
- *Merge* only if layout A alone meets "Keep or drop"; otherwise hold the PR until 2.1 has measured A and B together

- [x] **1.1 Measure the baseline and cost split** — step 0, plus the "before" images from Checks
  - *Done when* three runs per setting are recorded with mean and spread in a short new file in `docs/investigations/`,
    and the "before" images are saved. Stop and report if the scenery search costs less than 1 ms
  - *Commit* `Record the Tideglass scenery search baseline and cost split`
- [ ] **1.2 Convert the box list to 64-byte nodes on the CPU** — step 1
  - *Needs* the earlier uncommitted water changes committed by the user first, so they stay out of the task commits
  - *Done when* the new `test_vklayer_logic` cases failed first and now pass, including the random-ray comparison of both
    layouts
  - *Commit* `Convert the static mirror tree to two-box nodes and check it against the original`
- [ ] **1.3 Use layout A in the packer and shader** — step 2, plus the stack-depth log from "Rules that keep the picture
  the same", and the step 4 docs update and report for layout A
  - *Done when* the image, test, speed, and memory and load checks are done and the result is judged by "Keep or drop"
  - *Commit* `Search Tideglass scenery reflections through two-box nodes`

### Group 2 — Split triangle data (layout B)

- *Depends on* Group 1 (its code; the PR may still be unmerged)

- [ ] **2.1 Split positions from normals and UVs, then finish** — step 3, plus the rest of step 4
  - *Done when* the same checks are done, B is kept only if it helps on top of A, both layouts are reverted if together
    they save less than 0.3 ms, the results are reported and the user is asked whether to install
  - *Commit* `Read only triangle positions while searching Tideglass scenery reflections`
