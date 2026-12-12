# Lights/GI plan: handoff for step 10 onwards

Read first: `vulkan-layer-d3d9-parity.lights-gi.PLAN.md` (the plan), then `...lights-gi.DECISIONS.md` (per-step deviations; append yours there). This file is the current state as of 2026-12-12. Nothing is committed; some files are staged (`git add`), none committed. Never commit unless the user asks.

## Status

| Step | State |
|---|---|
| 1-5 | Done (committed up to step 5 in `55759cd1`). |
| 6 light history | Done. `src/vklayer/light_history.inl`. |
| 7 local-lighting buffer | Done. `local_lights.inl`; interim single shadowed lamp stays in `catalogue_lamps.inl` until step 13. |
| 8 WorldComposite + post-composite copy | Done. `world_composite.inl`. |
| 9 Part A probe | Done (run twice on the stock client). `light_probe.inl`. |
| 9 Part B marks | Built and tested on the fixture, but **inert on the stock client** (see below). `receiver_marks.inl`, `receiver_marks_state.h`, `receiverKind` in `vklayer_logic.h`; pure mark functions moved into `src/world/receiver_light_bank.h`. |
| 10 equipment lights | **Next.** Not started. |
| 11 particle lights | **Skipped by the user's decision.** Probe showed particle textures are optimal-tiled (not CPU-readable); D3D9's estimate needs CPU texture samples. Note it on the `EquipmentLights` row at step 17. Do not build `particle_light_estimate.h`. `LocalFlash` batches stay wired but get no particle lights. |
| 12-16 | Not started. |
| 17, 18 | User acceptance reviews; user sign-off needed. |

## Step 9 outcome (decided)

- WMO bank layout in the draw record (set 3 block, same read as the actor bank): row 27 rgb = native, row 28 rgb = direct. Models have the reverse order (row 27 = direct, row 28 = ambient).
- User chose the **ambient-row-only** WMO override rule (row 27 differs from frame ambient by > .02; skip frames with ambient (0,0,0)). It is an Approximation: D3D9 also compares the direct row and requires a bytecode proof of authored lighting; stock draws with direct = (0,0,0,0.5) make D3D9's rule misfire.
- Stock client result (evidence log, Wintergarde Inn + `ratchet`): all 1062 receiver-class pipelines use a depth-stencil attachment with stencil load/store DONT_CARE. `twins=0`, 0 of 468859 WMO draws marked. So the plan's fallback applies: all receivers are composited as ordinary.
- Therefore, for the user's step 17 sign-off: `LocalLights` interiors note = Approximated; `GIPreserveRigidRoomLight` and `GIPrelitMix` = Dropped; reason "the layer cannot read receiver light banks or keep stencil marks; interiors are composited as ordinary receivers". Edit `docs/x64-vulkan-parity.md` only at step 17.
- Rigid-M2 marking is inactive (`RECEIVERMARK m2=unconfirmed`). The probe's bone-word test marks every model `skinned=1`, so no rigid M2 evidence exists; the M2 question is moot because stencil cannot persist. No unlit hash list exists, so unlit marking is none.
- The Part B code falls back safely; it can be removed later for a smaller diff, but only if the user asks.

## What the next agent should do

1. Read PLAN steps 10, 12-16 (steps 17-18 are the user's). Skip step 11. In step 10, `particleLights.publish` has no particle input; feed `additional`/`immediate` from equipment lights only.
2. Step 10 (equipment lights from light banks): actor replay ops flagged `equipmentBank` in `equipment_fog.inl` (BankRow=34, 44 floats). New `src/vklayer/equipment_lights.inl`, gate `settings.lights.equipment`.
3. Steps 12, 14, 15 edit shared D3D9 code (`src/world`, `src/lights`, `src/gi`, `src/proxy`, `src/core`, `src/shadows`): run the shared-code checks (below).
4. Step 16 must update `scripts/benchmark_gameplay.py` and `tests/test_gameplay_benchmark.py`: they still parse the removed `CATALOGUELAMPS` line (replaced by `LOCALLIGHTS`) and other lines that steps 13-14 reshape.

## Validation commands (repo root)

```
python scripts/build_vulkan_layer.py
python scripts/run_tests.py --suite vklayer --strict       # delete out/test-output/test_vklayer_gpu first
python scripts/run_tests.py --suite source --strict
python scripts/run_tests.py --suite architecture --strict
python scripts/package_vulkan_layer.py                      # out/vklayer-package/vklayer-package.zip
```

Shared-code steps also: `python scripts/shaders/compile_shaders.py` then `git diff --exit-code src/generated/compiled_shaders.h` (needs `d3dcompiler_47`; if missing, stop and ask), `python scripts/run_tests.py --suite gpu --strict`, `python scripts/build_renderer.py --native-static`.

Last known results: vklayer 9/9, source 39/39, architecture 82/82, package ok, `compiled_shaders.h` diff clean, native-static ok. The gpu suite is 10 pass / 44 fail / 3 skip, and the failing test names are a subset of the baseline's (D3D9/DXVK fixtures that abort loading `D:\Games\wow64\renderer-backends\dxvk*`; baseline log `out/gpu-baseline.log`). One earlier vklayer run hit a flaky `SETTINGS created northlight-quality.ini` failure that passed on rerun.

## Gotchas

- `scripts/build_vulkan_layer.py` fails with lld-link "could not open ...obj" when `tools/zig-cache` is corrupt. Workaround: set `ZIG_GLOBAL_CACHE_DIR` to a fresh directory, or delete `tools/zig-cache` (rebuilds; ask the user first).
- Preserve each file's line endings (per-file CRLF/LF). Check `git diff --stat` after bulk edits. `DECISIONS.md` is mixed CRLF/LF; append with LF.
- No `PROBE_*` or `RECEIVERMARK` per-pipeline output without `NORTHLIGHT_VKLAYER_EVIDENCE=Lights`. The token enumerators are `Lights` and `Gi`.
- Stale text: the DECISIONS line "Step 9 Part A and step 11 probes ... not yet run" predates the runs; the results are in this file.
- The step 7 deviation list is in DECISIONS: the point-shadow GPU case was rewritten, the fixture-only debug view is the env knob `NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW`, glint variants are wired but untested until Materials.
- Step 8 gates-off "byte-equal" is not a golden comparison; it relies on the unchanged code path. `HostTimer::Stages` was raised 16 to 32.
- One agent deleted an untracked 10 MB file named `nul` in the repo root (a Windows reserved-name artifact); nothing tracked was affected.
- Probes that need the user: none outstanding. The M2 probe session is no longer required.
- Acceptance review at step 17/18 needs the user: the Lights-on, no-lamps output differs from slice 3 by max 47 on one channel, mean 0.055 (logged for the review).
