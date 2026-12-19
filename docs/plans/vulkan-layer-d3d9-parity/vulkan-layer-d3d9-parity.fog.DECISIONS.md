# Decisions log: Fog family plan

- Baseline at `6bdb5e0c` (plan was verified at `2aa6d65a`; cited line numbers are found by symbol), recorded before any Task 1.1 edit, run 2026-12-19. Tree had the staged fog plan and untracked `CMakeLists.txt`/`CMakePresets.json`.
  - `vklayer`: PASS.
  - `source`: 44 pass, 1 fail: `test_project_harness.py` (errors=2).
  - `architecture`: 86 pass, 3 fail: `test_draw_gates.py` (zig compile error), `test_fog_volume_admission.py` (exit 3221226505), `test_replay_pool_windows.py`.
  - `gpu`: 51 pass, 6 fail, 3 skip. Fail: `test_relighting_color_edges_gpu.py`, `test_point_shadow_stutter_gpu.py` (3221226505), `test_captured_lamp_actor_gpu.py` (Stormwind placement missing from cache), `test_point_palette_gpu.py`, `test_prelit_receiver_gpu.py` (MemoryError), `test_rain_mrt_target_change_gpu.py`. Skip: `test_city_lamp_regression.py`, `test_d3d11_world_gpu.py`, `test_m2_lamp_self_shadow_gpu.py`.
  - These failures predate the task; no failure may be added.
- Task 1.3: the `consumers("NorthlightImportedFog::", ...)` line names `fog_state.h`, not `spell_fog_curve.inl`: the bank calls live in `fog_state.h` (`fogImportedBank`, `resolveFogFrame`, `scaledFogProfile`); `spell_fog_curve.inl` only wraps them in `fogVolumeBankMedium`, so it never spells the symbol.
- Task 1.3: `fogVolumeCamera` writes `rows[111][2]=1.f` for every caller (primary, spell curve, early curve); `drawWorldFog` overrides it with the medium's `fogStrength` under fogParity. The early spell-fog curve (`spell_fog_early.inl`) keeps the unscaled bank and strength 1 until Step 11 retires it, as it has no `SkyFrame`.
- Task 1.3: the per-frame dense-zone smoother is `fogCloudZone()` (in `fog_clouds.inl`); under fogParity `drawWorldEffects` calls it once per frame and passes the result to `drawFogClouds`, otherwise `drawFogClouds` calls it itself.
