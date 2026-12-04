# Decisions log

- 1.1: `settingsRoot()` is a plain function in the layer's namespace, not `nlvk::settingsRoot()` (it needs `layerDir` and Win32; `vklayer_logic.h` stays pure).
- 1.1: the Service is created in `CreateInstance` and reset when the last instance is destroyed (instance counter), not per-instance, because the process shares one settings root.
- 1.1: `tests/test_vklayer_gpu.py` `run()` defaults the test settings root to the layer dir's parent (the old `water.ini`/`northlight-quality.ini` location), not a per-case dir, so existing cases keep finding their files; per-case roots come in step 3. The fixture DLL is now built before the shared-quality case (it needs the `NORTHLIGHT_TEST_SETTINGS_ROOT` knob); the lens cases pin `WeatherWindDirection=0` in their own root because D3D9's default 360 follows game wind, which the fixture lacks.
- 1.1: baseline run of the four suites on an idle machine was not done before step 1; after the change `--suite vklayer` (7/7) and `--suite source` (39/39) pass here. `--suite architecture` and `--suite gpu` were not run in this task.
- 1.1: `layer_settings_fields.h` lists keys by name in three sets (running, gated, hidden); unknown keys are unavailable. Hidden keys return `false` until `Field::hidden` exists (step 7).
