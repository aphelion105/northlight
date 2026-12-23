# GPU test fixtures: optional faster compile (`-O0`/`-O1`) — plan

## 1. Goal

Cut the compile time of the GPU suite's D3D9 fixtures by building them at a lower optimisation level, **without** changing what the default suite verifies. The result is an opt-in fast mode (for example `python scripts/run_tests.py --suite gpu --fast-compile`). The default stays `-O2` unless the user explicitly decides otherwise after seeing the evidence this plan collects.

## 2. Context (measured 2026-12-06, main = `174594dd`, Windows, 16 cores, 31 GB RAM)

- `python scripts/run_tests.py --suite gpu` ran 60 tests serially in ~36 min. An uncommitted change (`scripts/run_tests.py`, `scripts/shaders/shader_compiler.py`, `tests/README.md`, `tests/test_project_harness.py`) now runs device tests in parallel (default `max(4, cpus/2)` jobs; `timing` tests still alone) and takes it to ~10.5 min. Check `git log` / `git status` for whether it has been committed; build on it either way.
- The suite is **compile-bound**. For `test_reset_world_refs_gpu.py` and `test_rain_mrt_target_change_gpu.py` the compile took ~111–114 s and the device run under 2 s (artifact timestamps in `out/test-output/<run>/<test>/`).
- 22 fixtures in `tests/*_gpu.cpp` `#include "../src/proxy/renderer.cpp"` (unity build). Find them with `grep -l 'renderer.cpp' tests/*_gpu.cpp`. That TU preprocesses to ~334k lines / 20 MB.
- Single-TU timings of `tests/reset_world_refs_gpu.cpp`, measured while 13 compiles ran at once (so absolute numbers are inflated, ratios are what matter): `-O2` 137 s, `-O1` 137 s, `-O0` 73 s. So `-O1` gives nothing; only `-O0` roughly halves it. Re-measure on an idle machine before deciding.
- Each GPU test script builds its own command. Typical shape (`tests/gpu/test_reset_world_refs_gpu.py:14`):
  `[fp.zig(), 'c++', '-target', 'x86-windows-gnu', '-O2', '-UNDEBUG', '-std=c++17', ..., *fp.test_include_flags(), fixture.cpp, *shared_sources, '-luser32', '-luuid', '-o', exe]`
  The `-O2` is a literal in each script; there is no shared helper yet. Helpers live in `northlight_paths.py` (repo root; `fp.zig()`, `fp.zig_env()`, `fp.test_include_flags()`).

## 3. Risks to settle before anything is made default

- **Behaviour under test differs from the shipped DLL.** Check the optimisation level the real renderer is built with (`scripts/build_renderer.py`). Uninitialised reads, UB, float contraction / precision, and timing-dependent code can behave differently at `-O0`. Several fixtures compare pixels against tolerances.
- **Timing / cost tests.** Some tests measure CPU submit costs (e.g. `test_draw_orchestration_gpu.py` mentions "frozen/current x86 submit costs"). Any test tagged `timing` in its `# northlight-test:` line, or that asserts on durations, must always stay at `-O2`.
- **Timeouts.** `-O0` executables run slower; check per-test `timeout=` values in the scripts still hold.

## 4. Steps

1. **Baseline.** On an idle machine with a clean tree, run `python scripts/run_tests.py --suite gpu` twice. Record wall time and the PASS/FAIL set (`out/test-output/<run>/results.tsv`). Pre-existing failures are recorded, not fixed here. (At planning time 7 fixtures failed to compile on `renderer.cpp:4344` `no member named 'Intz' in namespace 'NorthlightSceneDepth'`; that is a separate bug.)
2. **Inventory.** List every GPU-suite test (`tests/suites.json` → `gpu`) and, per script, the zig commands it runs, their `-O` flag, and whether it is `timing`-tagged or asserts on durations. Put the table in this plan's decisions log (section 6).
3. **Shared helper.** Add to `northlight_paths.py` a function, e.g. `fixture_opt()`, returning `'-O0'` when the environment variable `NORTHLIGHT_TEST_FAST_COMPILE=1` is set, else `'-O2'`. Replace the literal `'-O2'` with `fp.fixture_opt()` only in non-timing GPU fixture compiles from step 2. Leave timing tests, the shader compiler (`scripts/shaders/shader_compiler.py`) and the shipped-build scripts alone.
4. **Runner flag.** Add `--fast-compile` to `scripts/run_tests.py`; it sets `NORTHLIGHT_TEST_FAST_COMPILE=1` in each test's environment (see the `env = dict(os.environ, ...)` in `run()`), and records `fast_compile: true` in `results.json` so a fast run can never be mistaken for a full verification. Make `verify_report` reject reports produced with `fast_compile: true`, or the user must explicitly decide otherwise.
5. **Docs and harness tests.** Document the flag in `tests/README.md`; add `tests/test_project_harness.py` cases: env set only with the flag; report carries the marker; `verify_report` rejects it.
6. **Evidence.** Run the gpu suite with and without `--fast-compile` on an idle machine. Report: wall time each, per-test compile time for the renderer.cpp fixtures, and any test whose result differs between the two modes (investigate each difference: real UB found at `-O0` is a bug worth reporting; a tolerance miss is a reason to keep that test at `-O2`).
7. **Ask the user** whether fast mode stays opt-in (recommended) or becomes the default for local runs. Do not change the default without that answer.

## 5. Acceptance

- Default `python scripts/run_tests.py --suite gpu` builds exactly as before (`-O2` everywhere) — confirm by diffing a `compile.log`/command line, or by grepping the scripts.
- `--fast-compile` run: same PASS/FAIL set as the default run, or every difference explained in section 6.
- `python tests/test_project_harness.py` passes.
- `git diff --stat` shows no whole-file rewrites (files in this repo mix CRLF and LF; keep each file's endings).

## 6. Decisions log

(fill in: baseline numbers, inventory table, measured gains, differences found, user decision)
