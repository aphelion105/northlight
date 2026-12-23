# GPU test fixtures: take generated data headers out of the `renderer.cpp` unity compile — plan

## 1. Goal

Reduce the compile time of every GPU fixture that `#include`s `src/proxy/renderer.cpp` (and of the shipped renderer build) by compiling the large generated data headers once, in their own translation units, instead of once per fixture. The data and behaviour stay byte-for-byte the same; only where it is compiled changes. **Measure first**: steps 1–2 decide whether the refactor is worth doing at all.

## 2. Context (measured 2026-12-06, main = `174594dd`, Windows, 16 cores)

- The GPU suite is compile-bound: each renderer.cpp fixture takes ~110 s to compile and <2 s to run. An uncommitted (check `git log`/`git status`) change already runs the suite in parallel (~36 min → ~10.5 min). Shorter fixture compiles now cut wall time directly, because the slowest compiles form the critical path.
- 22 fixtures include renderer.cpp: `grep -l 'renderer.cpp' tests/*_gpu.cpp`. Example compile command: `tests/gpu/test_reset_world_refs_gpu.py:14`. The fixture TU preprocesses to ~334k lines / 20 MB. Largest contributors (preprocessed lines, from `zig c++ -E tests/reset_world_refs_gpu.cpp` with the test's flags):

  | lines | file |
  |---|---|
  | 36,198 | `src/generated/weather_texture_data.h` |
  | 15,222 | `src/generated/world_compiled_shaders.h` |
  | 9,823 | `src/gamedata/world_shader_signatures.h` |
  | 7,523 | `src/generated/sky_material_catalog.h` |
  | 7,518 | `src/generated/aurora_asset_data.h` |
  | 6,792 | `src/generated/compiled_shaders.h` |
  | 5,148 | `src/gamedata/m2_shader_families.h` |
  | 4,997 | `src/generated/shadow_transition_compiled_shaders.h` |
  | 4,478 | `src/generated/auto_bump_compiled_shaders.h` |
  | 4,277 | `src/world/world_renderer.h` |
  | 5,281 | `src/proxy/renderer.cpp` itself |

  Line counts are not compile cost: a 36k-line byte array may be cheap, and template-heavy headers expensive. Hence step 1.
- Same TU at `-O0` took 73 s vs 137 s at `-O2` (contended measurement), so optimisation passes are about half the cost. Optimiser time on big constant initialisers is a plausible suspect; confirm it.

## 3. Steps

1. **Profile.** Compile one fixture (e.g. `tests/reset_world_refs_gpu.cpp`, with the exact flags of `tests/gpu/test_reset_world_refs_gpu.py`, `-c` only) with `-ftime-trace` (clang via `zig c++`; check the `.json` lands next to the `-o` object). Also take one `-O0` trace. Summarise the top 15 entries by total time for: frontend per header (`Source`), template instantiation, and backend/optimizer (`OptModule`, `CodeGen`). Record them in section 5. Run on an idle machine.
2. **Decide scope.** Classify each top-cost item:
   - *Data header* (arrays of bytes/structs, shader blobs, catalog tables) → candidate for its own TU.
   - *Code header* (`world_renderer.h`, `world_shader_signatures.h`, ...) → out of scope here; note it.
   If the data headers together are under ~20% of the fixture's compile time, stop: write the numbers in section 5, report to the user, and do not refactor.
3. **Read how each candidate is consumed.** For each data header: how it is generated (search `scripts/` for its file name; generators must change, never hand-edit `src/generated/`), whether symbols are `static`/`inline`/`constexpr`, and whether any consumer needs them at compile time (`constexpr` use, `sizeof` of the array, `static_assert`, template arguments). Data used only at run time can move behind `extern` declarations; compile-time uses must keep a header-visible size/constant.
4. **Split, one header at a time**, starting with the most expensive:
   - Generator emits a small header (`extern const` declarations, sizes as `constexpr` if needed) and a `.cpp` with the definitions.
   - Add the new `.cpp` to every build that links renderer code: the shipped builds (`scripts/build_renderer.py`, and the D3D11 / native Vulkan / Vulkan-layer builds if they include the header — grep for it), and each GPU test script whose fixture includes renderer.cpp (their `sources=[...]` lists, e.g. `tests/gpu/test_reset_world_refs_gpu.py:13`). Prefer one shared list in `northlight_paths.py` (e.g. `fp.renderer_data_sources()`) over editing 22 lists by hand.
   - Keep internal linkage problems in mind: a unity build may rely on `static` data being visible; moving it behind `extern` changes the name's linkage — check for ODR clashes with other TUs (e.g. `world_gi.cpp`, `settings_panel.cpp`) that also include the header.
5. **Compile the data TUs once per run.** Fixtures should not each recompile the new `.cpp` files. Either rely on zig's cache if it caches these objects (check: compile the same `.cpp` twice and time it), or build them once into a content-addressed object/lib under `out/` with the same stamp + temp + `os.replace` pattern now used in `scripts/shaders/shader_compiler.py` (safe under parallel tests). Key the cache on the full preprocessed input plus flags plus zig path, so a stale object can never be linked.
6. **Measure again** with `-ftime-trace` and the full suite, both on an idle machine.

## 4. Acceptance

- Generated data is byte-identical: regenerate, then run the existing determinism/source checks (`python scripts/run_tests.py --suite source --strict`, `--suite architecture --strict`).
- `python scripts/run_tests.py --suite gpu` gives the same PASS/FAIL set as the baseline from before the change (record it first; at planning time 7 fixtures failed to compile on the unrelated `renderer.cpp:4344` `NorthlightSceneDepth::Intz` error).
- Shipped builds still build: `python scripts/build_renderer.py` (and `--native-static`), `python scripts/build_vulkan_layer.py`, `python scripts/build_d3d11.py` where they include a changed header.
- Per-fixture compile time and suite wall time before/after recorded in section 5.
- No whole-file line-ending rewrites in `git diff --stat` (the repo mixes CRLF and LF per file).

## 5. Decisions log

(fill in: time-trace summary, scope decision, per-header findings, before/after numbers)
