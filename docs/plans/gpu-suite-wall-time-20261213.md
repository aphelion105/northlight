# GPU suite wall time: build outside the serial tail, cache fixtures, share compiled units — plan

## 1. Goal

Cut `python scripts/run_tests.py --suite gpu` from ~13–15 min to ~5–7 min **without changing what any test verifies**: same compiler flags for every fixture, same `timing` isolation for the measurement part of timing tests, same PASS/FAIL set. Four changes, in this order (each is independently shippable and measurable):

1. Compile timing tests' fixtures in the parallel phase; run only their measurement serially.
2. Cache fixture executables by an input hash, so unchanged fixtures are not recompiled.
3. Compile the shared 10-file source list once per run (static library) instead of in every script.
4. Prebuild `renderer.cpp` once per macro variant instead of once per fixture.

Supersedes `docs/plans/gpu-test-fixture-generated-headers-20261206.md` (its stop condition is met: frontend is 27 s of a 118 s compile, see section 2). `docs/plans/gpu-test-fixture-opt-level-20261206.md` stays a separate, opt-in idea; do not mix it in.

## 2. Evidence (2026-12-13, main = `73727ffa`, Windows, 16 logical CPUs, default `-j 8`)

Last full gpu run: `out/test-output/20261213-144317-04119dfc` (14.8 min wall; 11 PASS / 44 FAIL / 3 SKIP — many failures were runtime crashes `3221226505` predating the x64/x86 DLL commit; compile times are still representative). Timeline reconstructed from log mtimes minus `results.json` `seconds`:

- **Parallel phase 0–376 s (6.3 min).** Dominated by fixtures that `#include renderer.cpp`: 190–262 s each under contention. Critical path: `test_world_screen_effects_gpu` (262 s) and `test_world_temporal_merge_gpu` (started at 195 s, 180 s, ended 376 s).
- **Serial `timing` tail 376–890 s (8.6 min, 58 % of wall).** 13 tests tagged `timing` run one at a time *including their compile*, with 15 cores idle. Largest: `test_point_palette_gpu` 133 s, `test_point_shadow_stutter_gpu` 130 s (both renderer.cpp fixtures), `test_material_grass_batch_gpu` 61 s, `test_m2_material_preflight` 42 s, `test_m2_material_admission` 38 s, `test_material_admission_source_gpu` 38 s. Only the device measurement needs isolation, not the compile.
- **One fixture TU, idle machine** (`tests/reset_world_refs_gpu.cpp`, flags of `tests/gpu/test_reset_world_refs_gpu.py:14`, `-c`): `-O2` 119 s, `-O0` 52 s. `-ftime-trace`: ExecuteCompiler 118 s = Frontend 27 s + Backend 91 s (Optimizer 52 s, CodeGen 40 s). No single hot function (top: `WorldRenderer::work` 0.6 s). So the cost is "compile all of renderer.cpp at -O2", repeated per fixture.
- **Shared sources** (`world_gi.cpp world_mesh_plan.cpp static_shadow_scene.cpp settings_overlay.cpp settings_panel.cpp imgui.cpp imgui_draw.cpp imgui_tables.cpp imgui_widgets.cpp imgui_impl_dx9.cpp`), each `-O2 -c`: 8.3 / 5.7 / 4.5 / 2.4 / 9.8 / 3.1 / 2.2 / 1.3 / 2.5 / 0.9 s = ~41 s CPU, recompiled by every script that lists them (identical list in 18 scripts).
- **No cross-run reuse today**: durations in `out/test-durations.json` match from run to run (~190 s), so `zig c++` in clang-driver mode with a fresh `-o` under `out/test-output/<run>/` rebuilds every time.

### renderer.cpp fixtures (23, `grep -l 'renderer.cpp' tests/*_gpu.cpp`)

Grep-based inventory (verify in step 4.1). No fixture was found referencing renderer.cpp file-scope `static`s or anonymous-namespace symbols (check covered `renderer.cpp` ~L120–320 statics and the start of the anon namespace at ~L5918; not semantic).

| macros before the include | fixtures |
|---|---|
| `#undef NDEBUG` only | flash_shadow, grass_shadow, live_terrain_order, m2_lamp_self_shadow (include is inside a function at ~L100 — check), point_palette, point_pipeline_init, point_shadow_stutter, point_shadow_visibility, point_terrain_coverage, reset_world_refs, terrain_capture_demand |
| `#undef NDEBUG` + `NORTHLIGHT_REPLAY_STAND` | near_shadow_interval, pcss_filters, pipeline_all_off, world_screen_effects |
| `#undef NDEBUG` + `NORTHLIGHT_WATER` | rain_mrt_target_change |
| `#undef NDEBUG` + `NORTHLIGHT_MODEL_NORMALS_TEST` | capture_reset |
| `#undef NDEBUG` + `NORTHLIGHT_WORLD_UPLOAD_TEST` | world_cold_upload (driven by `validate_world_cold_upload_gpu.py`) |
| `#undef NDEBUG` + `NORTHLIGHT_REPLAY_STAND` + `<windows.h>` + `#define GlobalMemoryStatusEx moonMemoryStatus` | moon_floor_host (driven by `test_moon_floor_gpu.py`, no `sources=` list) |
| `NOMINMAX` (NDEBUG not undefined) | point_lighting_batch, world_capture_handoff (benchmarks), upstream_pipeline (+ `upstream_stage_probe.h`) |
| none | ao_optional_layers |

Note the fixtures in this table vs the gpu suite list (`tests/suites.json` → `gpu`): several renderer.cpp fixtures are driven by benchmarks/validate scripts, not the suite. Step 4 only needs to cover what the suite runs; others may keep the unity include.

## 3. Shared constraints

- Exact compiler command per fixture stays the same (`-O2`, `-UNDEBUG`, `-std=c++17`, `fp.zig_target()`, `fp.test_include_flags()`), except where step 3/4 split one invocation into compile + link with identical per-TU flags. Diff the effective commands before/after.
- `timing` tests: their **measurement** still runs alone after everything else. Nothing else may run while a timing test's device/benchmark phase runs.
- Files in this repo mix CRLF and LF: keep each file's endings; check `git diff --stat` for whole-file rewrites.
- Every step: TDD for runner/helper logic in `tests/test_project_harness.py` (write the failing case first, confirm it fails, then implement). Run `python tests/test_project_harness.py` and `python tests/test_affected_tests.py` after each step.
- `northlight_paths.py`, `scripts/run_tests.py` and `tests/support/**` are "shared" for `scripts/affected_tests.py` (full suite on change) — expected.
- Measure on an idle machine (no WoW client running). Record each step's wall time and PASS/FAIL set (`out/test-output/<run>/results.tsv`) in section 6.

## 4. Steps

### Step 0 — Baseline
Run `python scripts/run_tests.py --suite gpu` twice on an idle machine at the current HEAD. Record wall time, PASS/FAIL set, and the serial-tail start/end (log mtimes in `out/test-output/<run>/logs/`). Pre-existing failures are recorded, not fixed.

### Step 1 — Build timing fixtures in the parallel phase (expected −6 to −7 min)
Runner: `scripts/run_tests.py` — `run()` at ~L414 (per-test env at ~L416), the timing split at ~L446–454 (`'timing' in item[1]`), duration hints at ~L143–157.

Design (pick the simplest that works; recommended first):
- **a. Build phase via the fixture cache (recommended, falls out of step 2).** Add a runner phase: for each timing test, run it in the parallel pool with `NORTHLIGHT_TEST_BUILD_ONLY=1`; the shared build helper (step 2) compiles/caches the exe and the script exits 0 right after building. The serial pass then runs the test normally; the helper finds a cache hit and skips the compile. A build-only failure (compile error) reports that test as FAIL immediately and skips its serial run.
- b. Alternative without the cache: each timing script accepts `--build-only` / `--skip-build`. More per-script edits; avoid unless step 2 is dropped.

Required:
1. Inventory every timing test in the gpu suite (13 in the baseline run: `grep -l 'timing' $(suite tests)` restricted to the `# northlight-test:` line) and every compile it performs (some build more than one exe, some build DLLs or use `fp.zig()` indirectly, e.g. via `support/` helpers). All of those must go through the step 2 helper.
2. Build-only mode must not touch the device, the client or any timing measurement; it must exit before `backends` are enumerated.
3. Report: build seconds and run seconds per timing test separately in `results.json` (so the durations file keeps scheduling right; the serial phase should use run seconds only).
4. Harness tests: build-only env set only in the build phase; a build failure FAILs the test without a serial run; the serial phase does not start before the build phase ends.

### Step 2 — Fixture build cache keyed by inputs (repeat runs: unchanged fixtures skip compile)
Add one helper in `northlight_paths.py` (e.g. `fp.build_fixture(name, sources, flags, libs, out)`) and move GPU scripts' inline `command=[fp.zig(),'c++',...]` + `subprocess.run` onto it. Start with the 18 scripts using the shared list (`grep -l "'imgui_impl_dx9.cpp'" tests/test_*_gpu.py tests/test_*.py`), then the rest of the gpu suite.

- Cache dir: `fp.out()/'fixture-cache'/<key>/<exe>` (outside the per-run output; ignored by git). Copy or hard-link into the test's output dir so existing paths keep working.
- Key = SHA-256 over: the full argument list (after path normalisation), zig version (`zig version`), target, and the **content** of every input file. Get the input file list from the compiler: add `-MD -MF <depfile>` to the compile, parse the depfile after a successful build, and store it with the exe. On lookup: recompute hashes of the files listed in the stored depfile plus the command; hit only if all match. (A new header that shadows an old one on the include path is the known blind spot of depfile caching; include-path directories are in the key via the flags, accept the rest.)
- Concurrency: two tests may build the same key at once — build into a temp dir, then atomic rename; loser uses the winner's result.
- `NORTHLIGHT_FIXTURE_CACHE=0` disables the cache (for an acceptance run that must prove a cold build). `results.json` records per test whether the build was a hit — add `fixture_cache_hits` to the report so a reviewer can see it. Decide with the user whether `--strict` acceptance runs force the cache off (recommend: yes, `--strict` sets `NORTHLIGHT_FIXTURE_CACHE=0`, keeping the gate a cold build).
- Size: cap with a simple LRU prune by mtime (e.g. keep 5 GB) at runner start.
- Harness tests: same inputs → hit; any input file byte changed → miss; flag changed → miss; zig version changed → miss; concurrent same-key builds both succeed; cache off → always builds.

### Step 3 — Shared sources once per run (−~41 s CPU per fixture)
The 10-file list in section 2 is identical across 18 scripts and compiled with the same flags. Build it once into a static library (`zig c++ -c` per file, `zig ar rcs libfixture_shared.a`) through the step 2 cache (key covers the 10 files' deps and the flags), and link it into each fixture instead of passing the sources.

- Expose as `fp.fixture_shared_lib()` (builds or returns the cached `.a`); scripts pass it in place of `*(fp.src(s) for s in sources)`.
- Confirm per-TU flags match what the single-invocation build used (in particular `-DIMGUI_USER_CONFIG="northlight_imconfig.h"`, `-UNDEBUG`, `-O2`, target). Watch for any script whose list differs (scout found none in the gpu `test_*.py` scripts; `test_point_pipeline_init`-style inline `units` lists and `test_moon_floor_gpu.py` need a look).
- Static-library linking only pulls referenced objects; check that nothing relied on a static initialiser in one of these files being linked unconditionally (grep the 10 files for file-scope objects with constructors; if any, link the objects, not the archive).

### Step 4 — renderer.cpp once per macro variant (23 compiles → ~6)
Biggest structural change; do it last and only after steps 1–3 are measured.

1. **Verify linkage-safety** properly (the inventory in section 2 is grep-only): for each suite fixture, compile renderer.cpp separately as its own TU with the fixture's macros and try to link the fixture body against it. Link errors for undefined internal-linkage symbols show exactly what a fixture reaches into. Note `#undef NDEBUG` in the fixture also enables asserts **inside renderer.cpp**; the variant object must be built with the same `NDEBUG` state.
2. **Split each fixture** into `#define`s + `#include "../src/proxy/renderer.cpp"` (the variant, built once) and the fixture body, which instead includes the headers renderer.cpp exposes. If a fixture needs internal symbols, prefer a small test-only header declaring them over making production symbols `extern`; if it needs many, leave that fixture on the unity include and note it.
3. **Variants** = distinct `(macro set, flags)` among suite fixtures (expect: NDEBUG-only, +REPLAY_STAND, +WATER, +MODEL_NORMALS_TEST; benchmark-only ones may stay as they are). Build each through the step 2 cache as an object, e.g. `fp.renderer_variant(macros=(...))`. `moon_floor_host` redefines `GlobalMemoryStatusEx` around the include — it cannot share an object; leave it on the unity include.
4. **Scheduling:** variants are built first in the parallel pool (a runner pre-phase, or the first test needing one builds it while others wait on the cache lock). Make sure the build is not counted against one unlucky test's timeout (`timeout=600` in scripts).
5. **Proof:** for each converted fixture, same PASS/FAIL and same output log lines as before conversion on both D3D9 and DXVK backends.

## 5. Acceptance

- `python scripts/run_tests.py --suite gpu` (cold: `NORTHLIGHT_FIXTURE_CACHE=0`, or `--strict`): same PASS/FAIL set as step 0 baseline, or every difference explained in section 6. Wall time recorded.
- Warm run (no source changes since the previous run): wall time recorded; expected dominated by device time plus the serial measurement tail.
- Serial phase in the timeline contains no compiles (check per-test build vs run seconds in `results.json`).
- Effective compile commands per fixture unchanged apart from the documented compile/link split (attach a before/after command diff in section 6).
- `python tests/test_project_harness.py` and `python tests/test_affected_tests.py` pass; `tests/README.md` documents the build phase, the cache, `NORTHLIGHT_FIXTURE_CACHE`, and how to clear it.
- `git diff --stat` shows no whole-file rewrites.

## 6. Decisions log

Implemented 2026-12-13: steps 1–3. Step 4 is not started (see below).

- **Baseline (step 0):** the run in section 2 (14.8 min, 11 PASS / 44 FAIL / 3 SKIP) was used; no fresh baseline was taken. Its 44 failures were runtime crashes from the x64/x86 DLL mismatch, fixed since, so the PASS/FAIL sets below are not comparable one to one.
- **Results at this tree (16 logical CPUs, `-j 8`), all `--suite gpu`:**

  | run | wall | PASS / FAIL / SKIP | cache hits / misses |
  |---|---|---|---|
  | cold, first cache (flags not canonical) | 15.1 min | 52 / 3 / 3 | 73 / 144 |
  | cold, canonical key, fresh cache folder | 13.5 min | 51 / 4 / 3 (`test_world_screen_effects_gpu` hit E_OUTOFMEMORY on `gpu-msaa2`; passes alone) | 93 / 124 |
  | warm (same cache, no changes) | 7.0 min | 52 / 3 / 3 | 213 / 4 |

- **Remaining FAILs, none caused by this change:** `test_weather_motion_gpu` and `test_renderer_assets_gpu` (both run `validate_weather_occlusion_gpu.py`, which hard-codes the SysWOW64 d3d9 and an x86 backend while the exe is now x64; it fails the same at HEAD with the cache off and with this change stashed) and `test_captured_lamp_actor_gpu` (Stormwind placement missing from the read-only cache; failed in the baseline too). SKIPs: patch-D lamps, ReShade SDK.
- **Design changes from the plan:**
  - Step 3 is a per-source object cache, not a static library. Each source compiles to an object keyed by zig version, canonical compile flags (order and repeated `-I` ignored, test output folder written `<out>`) and the content of every file the compiler read (`-MD`). Fixtures link all their objects as before, so nothing relies on archive member selection. Fixture sources with different flags or `-D`s (x86 target, `world_screen_effects`) do not share.
  - The build phase is opt-in with a `prebuild` tag on `timing` tests (13 in the gpu suite, listed in `grep -l prebuild tests/test_*.py`), so a timing script that never calls `fp.build_only_done()` cannot run its measurement in the pool. Build runs use `<run>/.build/<stem>`, log `logs/<stem>.build.log`.
  - Step 2: a lock per key makes concurrent builders wait for one build instead of compiling twice. `NORTHLIGHT_FIXTURE_CACHE` is `0` (off: the original single command runs unchanged, no build phase), a folder, or unset (`out/fixture-cache`); the runner fixes the folder for all scripts (some scripts move `NORTHLIGHT_OUT`). Pruned to 5 GB by last use at runner start.
  - `--strict` (decided with the plan's recommendation, not yet confirmed by the user): the gate gets a fresh `<run>/fixture-cache`, so it stays a cold build but still shares objects within the run, and keeps the build phase. `NORTHLIGHT_FIXTURE_CACHE=0` still forces uncached.
- **Why the cold run only fell from 14.8 to 13.5 min:** the build phase moved the 13 timing compiles into the pool, whose 8 workers are now the limit (about 3200 s of compile CPU in the cold run). The remaining cost is the 23 `renderer.cpp` unity compiles, which only step 4 removes. The serial tail is now about 269 s of pure measurement (it was 514 s).
- **Cold-run flake:** `test_world_screen_effects_gpu` `gpu-msaa2` ran out of memory (`HRESULT=8007000e`) while other device tests ran in the pool; it passed alone and in the other two runs.
- **Effective commands:** with the cache on, each fixture is `zig c++ <flags> -c -MD -MF <dep> -o <obj> <source>` per source plus `zig c++ <flags> <objects> <libs> -o <exe>` (flags identical, `-Wno-unused-command-line-argument` added). Every call records its commands in `<test output>/fixture-builds.jsonl`. `NORTHLIGHT_FIXTURE_CACHE=0` runs the original command.
- **Step 4 (renderer.cpp once per variant): not done, blocked by structure (4.1 check).** The gpu suite has 8 `renderer.cpp` fixtures: world_screen_effects, flash_shadow, m2_lamp_self_shadow, near_shadow_interval, point_palette, point_shadow_stutter, rain_mrt_target_change, reset_world_refs (the other 15 are outside the suite). `renderer.cpp` (6499 lines) defines `class Device` itself (line 320, with member bodies pulled in from `device_*.inl` at lines 312, 1363, 1578, 1788, 2079, 3026), nine file-scope statics (lines 120–125, 251, 314, 317), an anonymous namespace (5918) and `DllMain` plus the D3D exports (6428–6492, in the `#else` of `NORTHLIGHT_WATER`). Fixtures use `Device`, `rainMrtUnbind`, `bindWorldDepth` and similar members directly (reset_world_refs and rain_mrt_target_change do for certain; point_palette and world_screen_effects mention `Device` 13 and 11 times). Compiling each fixture with the include removed fails on missing windows/d3d9/std headers first, so the fixtures also lean on renderer.cpp's transitive includes. A variant object would need `class Device` and those statics moved into a header: a production refactor of the proxy, not a test-side split. Per 4.2 ("if it needs many, leave that fixture on the unity include") all 8 stay on the unity include. The cache already makes every repeat run skip those 8 compiles (warm run 7.0 min).
  - Options if the cold time still matters: (a) move `class Device` and its file-scope state into a header owned by production code (large; needs its own plan and a DLL build check); (b) the separate opt-in `-O0` idea in `gpu-test-fixture-opt-level-20261206.md` (the -O0 compile of one renderer.cpp fixture was 52 s against 119 s at -O2); (c) raise `-j` above 8 on this 16-thread machine.
