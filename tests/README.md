# Tests

The Python entry points for `--suite gpu` live in [gpu/](gpu/). Keep their
native sources and shared helpers in this directory. Use bare filenames in
`suites.json`, `discovery.txt` and runner commands. For example, run
`python scripts/run_tests.py test_water_distance_gpu.py` from the repository root.

Start with [the validation harness](../docs/development.md#validation-harness).
Named `source`, `architecture`, `gpu` and `packaging` suites are defined in
[suites.json](suites.json). Use `--strict` for acceptance and `--list` to inspect
prerequisites without running tools. JSON results bind coverage to the input tree;
STALE and INCOMPLETE reports do not establish a passing gate.

The runner discovers `tests/test_*.py` and `tests/gpu/test_*.py`. Each is a plain script that exits non-zero on failure. Many build
a native C++ harness (`tests/test_<name>.cpp`, `tests/*.h` or an inline string) against the
production headers in `src/` and `shaders/`. Run the full regression suite for a release or to verify main.

The default selection excludes four unshipped prototypes. Use `--include-experiments`
to include all four, or select `--suite shadow-experiments`, `--suite weather-experiments`
or `--suite gpu-bvh-prototype`. Explicit names and patterns still work. Discovery
tracks every script. A default report lists omitted names in `excluded_experiments`.

## Run only what a change affects

```sh
python3 scripts/affected_tests.py                # list the tests covering your changes (git: working tree, index, commits since main, new files)
python3 scripts/affected_tests.py --why          # ... and how each one reaches a changed file
python3 scripts/affected_tests.py src/proxy/spell_layer.h shaders/effects.hlsl   # for named files
python3 scripts/affected_tests.py --run          # run affected regressions (add --include-experiments for prototypes)
python3 scripts/run_tests.py test_spell_layer    # one test by name
python3 scripts/run_tests.py 'test_replay_*'     # a name pattern
python3 tests/test_spell_layer.py                # one test directly (it prints its checks)
```

Which tests cover which file is derived from the tests themselves, not kept in a table:

- a test covers a file whose name appears in the test's `.py` (`fp.src('quality_settings.h')`,
  `'world_effects.hlsl'`, a `#include "x.h"` in a harness string) or in the native files it builds
  (`test_<name>.cpp`, `tests/*.h`);
- the `#include "..."` chain of what the test compiles is followed, so a change to `b.h` selects a
  test that compiles `a.h` when `a.h` includes `b.h`;
- a test that scans a tree (`fp.sources(...)`, or a `glob`/`rglob`/`iterdir`/`os.walk` over
  `fp.SRC_DIRS`, `src/<group>`, `fp.SHADERS`, ...) is selected by any file under it with a matching
  suffix; a walk written in a way the tool cannot place is missed, so name the directory plainly;
- a changed test selects itself;
- `northlight_paths.py`, `scripts/run_tests.py`, `scripts/check_layout.py` and `tests/support/**`
  are shared: the tool tells you to run the full suite;
- a changed file no test names is reported on stderr: nothing guards it.

The selection errs towards too many tests, never too few. The heuristic is documented at the top of
`scripts/affected_tests.py` and checked by `tests/test_affected_tests.py`.

## Automated regressions

Run the 64 standalone regressions through the same runner as the full suite.
Use a full Git checkout so the comparison builds can read their pinned revisions
locally. A missing Git object fails the comparison. The scripts never fetch code
or write a reference into the client.

```sh
python scripts/run_tests.py --agent --require client --suite automated-regressions
```

The selection has 54 Windows cases, nine POSIX cases and one portable camera
capture case. Run it on Windows and under WSL or another POSIX host. Check the
per-test results across both reports. A single platform cannot pass every case.
Windows needs Zig and D3D9. Set up the client, StormLib and world cache as for
the full suite. Generated fixtures and candidate DLLs stay in each test's
output directory. Explicit file and backend arguments are still supported.

- Paired builds take sources and headers from the same commit. Some tests
  compare a single production path with a deliberately disabled optimization.
  For example, the terrain capacity control changes only the cache length to
  512 entries. Pass the original archive with `--baseline` to reproduce that run.
- Native model and light cases read the client's model and shader assets.
  The normal test constructs a camera orbit, an occluder and an independent
  geometric reference from the stock HumanFemale mesh. It measures the frontal
  part of the head, keeps the full mesh for rasterization and checks that
  disabling shadows fails the image comparison. Supply `--fixture` for the
  original captured scene and its exact sample count.
- The unshadowed lighting case renders the same SDR and HDR inputs with the
  specialized shader and with the ordinary fallback. It verifies successful
  draws and compares color, raw lighting and distance. Pass `--capture` to
  replace the authored inputs with a complete scene, depth and camera bank.
- The optional AO case compares all 26 frames against `82cba0af` using
  `--correctness-only` and `--compare-pixels`. For timing, pass an explicit
  `--reference` and keep the GPU free. Repeat `--backend` to compare native
  D3D9 and DXVK. The fog clipping case measures timings only with `--benchmark`.

### External recordings and private stage

The following data cannot be regenerated from a stock client. A missing
prerequisite produces a named skip. The last two tests are outside the 64-case
selection.

| Test | Required data |
|---|---|
| `test_camera_upstream_capture.py` | Set `NORTHLIGHT_DUSKWOOD_CAPTURE` to the 0.3.94 Duskwood session, or put it under `$NORTHLIGHT_ARCHIVE/renderer/runtime-diagnostics-0.3.94`. The loader accepts the directory itself or one complete child directory. For frames 3 and 4 and cascades 0 and 1 supply all 12 `capture-{frame}-s0-c{cascade}-{frame.json,static.fgr,live.fgr}` files from the same session. Use the override to disambiguate multiple sessions. |
| `test_contact_normal_endpoints.py` | Under `$NORTHLIGHT_ARCHIVE/renderer/runtime-diagnostics-0.3.69` supply the original F12 wall and ground recording. It needs `capture-1-constants.f32` (272 floats, 1088 bytes) and `capture-1-{distance,normals,light}.fgr`. A later register bank is incompatible with the fitted geometry. |
| `test_release_live_gate.py` | On Windows set `NORTHLIGHT_RELEASE_PACKAGE` to a matching x86 release ZIP and `NORTHLIGHT_LIVE_STAGE` to its private verified client stage, including `baseline.json`. Use `--output` under the stage, outside its client. This gate launches the isolated client. Keep these variables unset during ordinary offline runs. |

## The full suite

```sh
python3 scripts/run_tests.py                     # default regressions, in parallel (max(4, cpus/2) jobs; -j N to change), nice 15
python3 scripts/run_tests.py --require client    # a missing client FAILs instead of SKIPping
python3 scripts/run_tests.py --agent             # compact output for AI agents (non-passing tests and summary)
python3 scripts/run_tests.py --agent --heartbeat # progress on stderr once a minute, compact summary on stdout
python3 scripts/run_tests.py --record 0.3.158    # unique runs under renderer/records/validation-0.3.158/
python3 scripts/run_tests.py --cleanup           # delete transient test artifacts, keeping results, logs, and reusable caches
```

Reports go to `out/test-output/<run>/<test>/` (logs in `out/test-output/<run>/logs/`).
The runner keeps the eight most recent completed automatic runs for this checkout.
It skips unfinished runs, older reports without ownership metadata and direct script output.
Use `--cleanup` (standalone; exits without running tests) to remove per-run fixture and scratch
directories, incomplete automatic runs without `results.json`/`results.tsv`, orphaned
`.tmp-*`/`.link-*` scratch dirs in `out/fixture-cache/`, and direct `out/` test-artifact folders
while preserving `results.json`, `results.tsv`, `logs/`, `--record` archives, and reusable caches.
Use `--output <new-directory>` or `--record <version>` to retain evidence indefinitely.
For routine checks, `--discard-passed` removes passing tests' fixture directories after execution
and keeps logs, reports and failure artifacts. It also works with `--output` and is
incompatible with `--record`. Each run saves per-test durations to
`out/test-durations.json`; the next run starts the longest tests first. A timed-out test is killed
with everything it started, and an unexpected runner error fails only that test. `validate_*.py` and `verify_*.py` run only when
named; `verify_packages.py` checks the zips `renderer/build_packages.py` wrote.

Within one run, the native-light comparisons share 18 control scenes across
native D3D9, DXVK and DXVK2. Both candidate modes compare their own readbacks
against the controls. The height checks share both CPU optimization levels
and use the optimized executable for GPU pixels. The all-off and draw-route
tests share one current Device executable. Cold draws and warmed comparisons
against the historical renderer still run separately. Each helper writes into
the current run directory. Direct test scripts prepare their own inputs.

## Reusing test results

For routine checks use `python3 scripts/run_tests.py --agent --discard-passed`.
Tests listed in [result-cache.json](result-cache.json) can reuse their last
successful result from `out/test-result-cache/`. The first run populates the cache.
Use `--no-result-cache` to execute every selected test again. Fixture object
caching is independent.

A hit is reported as `CACHED` with no command or log. A selection containing
only passes and cache hits exits successfully, with overall status `CACHED`.
It cannot serve as fresh evidence for `--verify-report`. Strict runs, explicit
output directories, records and runs retaining fixtures always execute the tests.
The runner probes prerequisites before lookup. Failures and timeouts invalidate
old successes. Stale runs cannot publish entries.

Each group lists explicit test names and the repository inputs they share.
The `requires` set must match the driver's current tags. The `external` list
identifies additional data such as Git control revisions, client files or
directories, archive views, installed Python packages and optional captures.
The runner always includes the individual driver and harness. It computes
each group's source digest and each tool digest once per input snapshot.
A trailing slash selects a directory tree. Wildcards match one path component.
The special pattern `**` covers the entire repository snapshot. Use a narrower
group when the complete dependency list is known. A `disk:` entry also
checks ignored files used by tests that scan directories directly. Include transitive inputs when adding or changing a test.
Leave tests with unknown dependencies, GPU work, timing or shared builds out
of the manifest. An unavailable input or unsupported rule forces execution.

The key includes the Python environment, platform and local configuration.
Zig drivers on Windows include the compiler and selected architecture.
Linux host C++ tests include the compiler, linker, runtime libraries and
header search directories. Unsupported platforms and compiler overrides
force execution. The DXVK engine name test uses simulated Vulkan calls
and still requires the live prerequisite probe.
Synthetic archive tests hash StormLib. Client archive tests include patch-Z,
locale and legacy file membership. Archive contents are shared across
lookups within a snapshot. A hit reflects inputs at lookup time.
Tests with conditional unittest skips do not publish results.
The art test hashes both ordered MPQ views, StormLib, fog tiles, emitter data
and the creature cache. Checking
this key reads the archive bytes even when file sizes and timestamps match.
The runner checks external inputs again after execution and requires complete
archive lists for all three builds before saving an art result.

## Fixture build cache

Each build checks the content of its inputs, even when a generator preserves the
file sizes and timestamps. Compiles within one build share header digests.
Child scripts use the initial inventory for source lookup within this checkout.
The final check lists files and hashes their contents again. Any change to the
inventory, file contents or commit marks the run stale.

Most Zig GPU test fixtures compile through `fp.build_fixture(command, env=, log=, timeout=)`
(`northlight_paths.py`). It compiles each source to an object (`-c -MD`) and links with the original
flags. Objects are cached in `out/fixture-cache/<key>/`, keyed by the zig version, the compile flags
(test output folder normalised) and the content hash of every file the compiler read (the depfile;
system headers under the zig install are excluded). Unchanged sources, including the 10 shared
sources (`world_gi.cpp` ... `imgui_impl_dx9.cpp`) every fixture lists, are compiled once and reused
across scripts and runs. Generated sources with the same relative name use separate content keys.
A link keeps the objects it validated even if another fixture regenerates a header. Concurrent builds
of one key wait for one builder. Entries are pruned by least recent use above 5 GB at runner start.

The Python MPQ reader opens archives without StormLib's eager listfile index. Named lookups
use the archive hash table. Tests that enumerate names still read the listfile explicitly, and
archive creation and the order used to select client assets are unchanged.

Tests waiting for a shared build or the same named mutex leave workers free
for independent tests. The runner divides the logical CPU count among parallel
scripts for multi-source fixture builds, allowing at least two concurrent
compiles when there are two or more sources. Standalone builds and serial timing
runs retain their normal compiler concurrency. Timing measurements still run
alone. The Vulkan GPU suite builds both layer variants in parallel, generates shaders once, and
shares the immutable layer DLL by hard link when the filesystem supports it. Each scene keeps its
own writable files. On D3D11 the GPU build uses up to eight parallel jobs with Ninja when available
and falls back to NMake. Existing CMake trees retain their generator.

`NORTHLIGHT_FIXTURE_CACHE`: unset uses `out/fixture-cache`; `0` disables it and the compile command
runs exactly as written (a single invocation); a folder path uses that folder.
`run_tests.py --strict` shares a fresh `<run>/fixture-cache` within the run and removes it
on exit. On ordinary runs, the D3D11 test reuses a locked CMake tree only
for the same checkout, runner input digest and build environment. CMake configures and builds the
target on every invocation. All hardware checks run again, including on a cache hit. To clear the
cache, delete `out/fixture-cache`.

`results.json` records wall time for the worker pool and the isolated timing
phase in `phase_seconds.parallel` and `phase_seconds.serial`. Overall `seconds`
also includes setup and the final input checks.

Each test records `build_seconds` (compile time of this test's fixtures, both phases),
`fixture_cache_hits` and `fixture_cache_misses`. For a prebuilt `timing` test `seconds` is the serial
run only; `out/test-durations.json` keeps `<test>#build` for the build phase. Each call also appends
to `<test output folder>/fixture-builds.jsonl` (commands run, hits, misses, seconds).

## Tags

A test declares what it needs on one line within its first 30 lines:

```python
# northlight-test: requires=cxx,client timing
```

| Tag | Meaning |
|---|---|
| `requires=cxx` | POSIX host `clang++`/`c++` (use WSL on Windows) |
| `requires=d3dcompiler` | Microsoft D3DCompiler DLL in the shader tool directory |
| `requires=client` | a WoW client (see `NORTHLIGHT_CLIENT`) |
| `requires=zig`, `wine`, `stormlib` | toolchain pieces (see the Machine configuration section of the top README.md) |
| `requires=stormlib-src` | the pinned StormLib source tree in `tools/StormLib-master` (`scripts/build_stormlib.py`) |
| `requires=world-cache` | the client's world cache, `<client>/world-cache` (`scripts/install_world_cache.py`) |
| `requires=world-cache-northrend`, `requires=world-cache-kalimdor` | the named map in the world cache. With `--require world-cache`, a selected test fails if any map it requires is missing. |
| `requires=reshade-sdk` | ReShade SDK headers (`RESHADE_INCLUDE`, default `.local/reshade-sdk-6.8.0/include`) |
| `requires=patch-d-lamps` | a client whose lamp models carry native M2 lights (patch-D.mpq; stock lacks them): point `NORTHLIGHT_CLIENT` at one |
| `requires=dll` | a built `renderer/frd9.dll` (build first) |
| `requires=vulkan` | Windows with the Vulkan loader, a Vulkan device, and the headers and glslang that `scripts/build_vulkan_layer.py` finds; shares the job pool like any other test |
| `requires=ray-query` | a Vulkan device with `VK_KHR_ray_query` (hardware ray tracing) |
| `requires=backups`, `archive` | old renderer tarballs / the external archive, for differential tests |
| `requires=duskwood` | One complete offline Duskwood session, as described above |
| `requires=base` | `BASE=<pristine older renderer tree>` for a release gate |
| `timing` | CPU-time budgets: the test runs alone after the others, whatever `-j` says |
| `shared-build=<script.py>` | Run a helper from `tests/` once in the job pool. Consumers get its completed output directory in `NORTHLIGHT_TEST_SHARED_BUILD` and must copy any mutable files into their own `fp.output_dir()`. A failed build fails all its consumers. |
| `prebuild` | only with `timing`: the runner builds the test's fixtures earlier, in the parallel pool, by running the script with `NORTHLIGHT_TEST_BUILD_ONLY=1`. The script builds through `fp.build_fixture(...)` and calls `fp.build_only_done()` after its last build, before touching any device, client or timer; the measurement then runs alone and finds every object cached. A build failure FAILs the test without its serial run. With `NORTHLIGHT_FIXTURE_CACHE=0` there is no build phase |
| `mutex=<name>` | Queue tests that need the same exclusive resource one at a time within this run. Keep each script's own system mutex for protection across separate invocations. |
| `slow` | Start early on a cold run. A new prebuild uses the previous whole-test time until it has a measured build duration. |
| `experiment` | Included by name, pattern, suite or `--include-experiments`. The same flag applies to `affected_tests.py --run`. |
| `manual` | needs arguments; runs only when named (`affected_tests.py --run` leaves it out) |
| `known-fail=<reason>` | last on the line; fails at the current version for a known reason (listed in [KNOWN_FAILURES.md](KNOWN_FAILURES.md)): still runs, reported XFAIL (XPASS if it passes, then remove the tag), does not fail the run |

GPU tests (`windows-gpu`, `vulkan`) overlap with the other tests at the default job count; pass `-j 1` to run everything serially.
Timing tests always run alone, after the others.

For Vulkan layer device checks, see [Adding a Vulkan layer GPU case](#adding-a-vulkan-layer-gpu-case).

A test whose requirement is missing is reported SKIP with the reason; `--require <name>` turns that
into a FAIL.

The StormLib source is reproducible from `renderer/package-pins.json`: download its
`source_archive_url`, verify `source_archive_sha256`, and extract `source_archive_root` as
`<NORTHLIGHT_TOOLS>/StormLib-master` (default: `tools/StormLib-master`). The tree hash uses
case-sensitive path-component ordering on every host. The build test retains the original
Windows, macOS and Linux binary hashes, ABI checks and empty-cache rebuild comparisons.
Run the complete build test on a POSIX host with Zig 0.15.2; on WSL, use a short native
`NORTHLIGHT_OUT` path for its cold compiler caches. This requires no client settings changes.

## MPQ-backed camera rotation reproduction

Prepare a private fixture from the active client archives and a recorded camera interval:

```sh
python scripts/prepare_rotation_fixture.py --log /path/to/northlight-renderer.log --start-tick 128064984 --end-tick 128068265 --terrain-radius 1277 --output out/rotation-fixture
python tests/validate_mpq_rotation.py --fixture out/rotation-fixture --output out/rotation-comparison --rounds 3
python scripts/run_tests.py test_terrain_pressure_policy.py
```

The ticks above select the investigated 23 October orbit; choose the bounds of the recorded
`WORLD camera` samples in another log. The radius is the client farclip for that run, not a
changed render distance. Output must be new or empty. The generator opens the MPQs read-only,
uses the existing archive-priority resolver and static-world builder, and writes original ADTs,
exact terrain heights/holes, an independent FGS3 corpus, camera samples and hashed provenance.
Neither preparation nor replay starts the game or writes installed settings/world-cache files.
Comparisons reject missing/unsupported inputs and unreadable archives; an unreadable override
must not silently substitute a lower-priority asset. Every generated output is hash-checked.

The Windows replay compiles both the frozen delivered cache/world-cap setter and current code.
It reproduces the logged demand-only trim and separately tests genuine low-address-space
pressure. It covers stable revisions, rewritten vertices, rewritten vertices plus indices, and
a separately labelled synthetic two-layout buffer ring. All emitted triangle positions must
match the current MPQ inputs exactly. Fixed-layout warm demand-only misses, evictions and
rebuilds must disappear; the synthetic ring may create new cache identities. Rewrites still
require exact content validation and reads, which are reported separately. Changed XYZ and
cyclic index mutations must rebuild; deliberately stale revision tokens must fail specifically
at the independent triangle oracle. Genuine-low-memory behavior must remain unchanged.
Alternating runs report CPU capture time and deterministic work counts, without a game-FPS claim.

This is a CPU reproduction using fake D3D buffers and an explicit 110-degree candidate cone.
The original D3D draw stream, game occlusion/LOD and driver waits are unavailable. Recorded
camera motion and actual MPQ geometry are used; this does not certify live visual performance.
Keep the generated game assets and raw logs outside Git. The automatic pressure-policy test
also executes production wiring, admission rules and negative controls without private data.

The same full fixture can exercise worker preparation under real x86 address-space pressure:

```sh
python tests/validate_scene_entry_reclaim.py --baseline-ref de0d60f881ceae554ab319ce84275063c844f6df --fixture out/rotation-fixture --camera-log /path/to/northlight-renderer.log --output out/entry-comparison --rounds 3
python scripts/run_tests.py test_scene_entry_reclaim.py test_scene_entry_reclaim_inputs.py --require windows-exe,zig --jobs 1
```

Use a full fixture containing the selected cameras' static models and tiles, rather than a
terrain-only extraction. The stand holds reserve-only ballast during builds, uses the actual
production admission sampler and keeps the previous BVH pinned. It checks exact scene,
material, shadow-plan, page, ray and probe results; retained immutable allocations stay charged.
Run `--no-pressure` in a separate output folder for the warm control. `--check-inputs-only`
verifies the complete hashed corpus without compiling. Invalid inputs, source drift and reused
nonempty output folders fail. Per-translation-unit compiler dependencies, commands, executable
hashes, reclaim-inclusive timings, setup and process wall time are recorded separately.

Shader experiments have a separate hidden-device differential stand:

```sh
python tests/validate_regional_fog_cache_gpu.py --baseline-ref de0d60f881ceae554ab319ce84275063c844f6df --mpq out/rotation-fixture --fog-metadata /path/to/world-cache/fog --output out/fog-comparison --phase compile
```

Repeat with `--phase fixture`, then `--phase check --backend C:/Windows/SysWOW64/d3d9.dll`
and `--phase benchmark --backend C:/Windows/SysWOW64/d3d9.dll`. Additional `--backend` paths
can select a standalone DXVK DLL without changing the game. The fixture uses production-built
regional fields and MPQ BVH depth, recorded cameras plus explicitly labelled terrain-relative
controls. It requires non-neutral grounded coverage and exact FP16/FP32 output equality.
Synthetic boundary, mask and format controls complement the static MPQ scenes. Projection,
lighting, animation and resampling limits are recorded; this is not a live-game image capture.
Run compiler, GPU and timing jobs serially to avoid contention corrupting comparisons.
Use `--source /path/to/candidate/world_effects.hlsl` with its companion
`auto_bump_normal.hlsl` to replay a saved experiment without editing production shaders.
Bytecode-identical entries are explicitly skipped. Benchmarking a changed entry requires the
complete quality check on the same backend. Resume rejects changed arguments, sources,
executables, shader inputs and fixture inventories; legacy reports require a fresh compile.
The source hash set is a conservative project superset, not per-TU dependency discovery.

## Point shadows in a selected location

The existing point-shadow GPU stand accepts a map and world-space camera position:

```sh
python tests/test_point_shadow_visibility_gpu.py --map ArgentTournamentDungeon --center 745.164 615.629 411.246 --backend <d3d9-dll> --output out/argent-point-shadows --benchmark
```

Repeat `--backend` to check another local backend. The default remains Telredor. This checks actual cached geometry,
visible cube faces, recovery after trimming and optional component timings; it does not replay
the native animated draw stream or measure game FPS. The selected map needs scene and light caches.

## Adding a test

For a new Vulkan layer GPU case, [choose an existing script](#adding-a-vulkan-layer-gpu-case) first.

1. Create `tests/gpu/test_<name>.py` for the GPU suite or `tests/test_<name>.py` otherwise, with `#!/usr/bin/env python3`, a `# northlight-test:` line, a
   docstring saying what it protects, then
   `import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root`
   and `import northlight_paths as fp`. Find sources with `fp.src('name.h')`, native harness flags
   with `fp.test_include_flags()`, report files with `fp.output_dir()`.
2. Run `python3 scripts/run_tests.py --update-discovery` so `tests/discovery.txt` (the list of tests
   the runner must find; a deleted or unlisted test stops the run) includes it.
3. Name the source files the test protects in the test (that is how `affected_tests.py` finds it).
   Basenames of sources, shaders, scripts and tests are unique (`scripts/check_layout.py`).
   Compile fixtures with `fp.build_fixture`, not `subprocess.run`, and tag long `timing` tests `prebuild`.

About 50 `tests/test_*.cpp` files have no Python runner: they are built by hand as their docs
describe (for example [support/gpu_profile/README.md](support/gpu_profile/README.md)).

### Adding a Vulkan layer GPU case

Choose the script by the behaviour the assertion protects. For example, a water mask that prevents
ambient occlusion (contact darkening) belongs in the core test. A reflection on that water belongs
in the water test.

| Script in `tests/` | Add checks for |
|---|---|
| [test_vklayer_gpu.py](test_vklayer_gpu.py) | Loader and stub, settings, overlay, world pass detection, HDR, ambient occlusion, masks and bloom |
| [test_vklayer_gpu_atmosphere.py](test_vklayer_gpu_atmosphere.py) | Haze, world and spell fog, regional appearance, sky, clouds, sun, moon and night brightness |
| [test_vklayer_gpu_lighting.py](test_vklayer_gpu_lighting.py) | Terrain and building materials, weather textures and lens effects, decals, shadows, lamps, receiver marks and indirect lighting |
| [test_vklayer_gpu_water.py](test_vklayer_gpu_water.py) | Water surfaces, magma, underwater effects, wakes, rain rings and reflections, including reflected actors |
| [test_vklayer_dynamic_depth.py](test_vklayer_dynamic_depth.py) | Comparing depth settings changed during drawing with fixed settings, including restoration after a draw |

Add the case beside related checks or in the feature helper they call. Keep it before the script's
final `vk_validation.check_logs(validation_logs)`. Extending a script needs no discovery or suite changes.

The runner builds the layer and test scene once per invocation through [vklayer_gpu_build.py](vklayer_gpu_build.py).
[vklayer_gpu_harness.py](vklayer_gpu_harness.py) provides shared rendering helpers and a private working
directory per script. Create settings, shader manifests, world data and frames under that script's `out`.
If two scripts need the same scene, share a setup function and call it in each script. For example,
atmosphere and lighting each call `write_probe_reflector()` and `write_probe_lamp()`.

Run the changed script alone first. After it passes, check that the groups still work together.

```sh
python scripts/run_tests.py --agent test_vklayer_gpu_water.py
python scripts/run_tests.py --agent "test_vklayer_gpu*" test_vklayer_dynamic_depth.py
```

[test_vklayer_probe_solve_gpu.py](test_vklayer_probe_solve_gpu.py) solves whole probes on a standalone
Vulkan device. It requires the world cache and synchronization validation. It checks exact probe keys,
counts, unambiguous validity, CPU transport counters and peak scene plus solver allocations.
It also enforces frozen lighting and moment tolerances from `tests/probe_gi_tolerances.json` across held-out scenes.
Never raise these limits to make a run pass.
Its near-exact check gives the CPU solver the GPU's simplified surfaces, and an actor's effect on GPU-solved probes
must stay within 1% of its effect on CPU-solved ones.

[test_vklayer_static_scene_gpu.py](test_vklayer_static_scene_gpu.py) exercises `GpuStaticWorldScene` on a standalone
ray-query device: incremental BLAS caching across tile edges, eviction under a tight cap, and Dalaran peak memory.

[test_vklayer_probe_worker.py](test_vklayer_probe_worker.py) checks when the solver thread uses the GPU and when it
falls back to the CPU, on a mock device. The foliage case in [test_vklayer_gpu_lighting.py](test_vklayer_gpu_lighting.py)
compares an actor's effect on rendered frames between GPU and CPU probes, within 2 of 255 levels per pixel.

If a separate script is warranted, use the same `shared-build=vklayer_gpu_build.py` tag and requirements
as its siblings, update discovery and register it in both `gpu_vulkan` and `vklayer` in `tests/suites.json`.

## What a test may pin

- A text pin (a grep of source) checks an identifier or the order of calls, not prose or
  formatting, and carries a one-line comment saying what it protects, so a failure tells the
  developer what to keep or where to update the pin.
- Tests do not read the repository `README.md`. Player-facing setting documentation is checked only
  in `renderer/windows-package/northlight-quality.ini` and `README.txt` by
  `tests/test_quality_docs.py`.
- A known failure is tagged `known-fail=` and listed in [KNOWN_FAILURES.md](KNOWN_FAILURES.md), not
  left red.

CPU fixtures that execute Windows binaries declare `windows-exe`; offscreen D3D9 tests declare `windows-gpu`. Binary inspection tests declare `lldb` and `objdump`.

The replay-budget fairness fixture requires LLVM libc++ (`libcxx`) to match the renderer runtime; its seeded distributions differ with libstdc++. On Linux install `libc++-dev` and `libc++abi-dev`. Historical Apple Clang byte hashes run on macOS; the portable plan/worker equality checks run on every supported host.

`test_world_local_lights.py` always checks synthetic cache formats and transforms. Pass `--cache /path/to/lights` to additionally validate a cache generated by the branch under test; an installed cache may belong to a different schema.
