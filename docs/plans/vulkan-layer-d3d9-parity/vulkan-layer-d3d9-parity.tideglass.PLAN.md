# Stock Vulkan layer · Tideglass parity

## 1. Summary

Complete the stock x64 Vulkan layer's water, slime, magma, reflections, underwater effects and ground puddles. Wire 33 water settings through the existing service and panel, prove the results against the corresponding clients, then release only Tideglass.

## 2. Conventions and overrides

### Conventions

Verified at main `372d12c5` on 2026-12-23, descendant of `8876163c` (includes PR #124 `6c40bf3c`). Preserve any untracked local files. Citations refer to that tree. All paths relative to repository root. In Steps, `layer/` means `src/vklayer/` and `TG/` means `tideglass/`. Keep unique basenames, original line endings, English UI, logs, docs and captures. Compare ordinary and ignore-space-at-eol diff stats. No commits.

- Extend `VK_LAYER_NORTHLIGHT` loaded by `version.dll` in the installed `WowClient64.exe -vulkan`. D3D9 via `x64-dxvk` with external water-core.dll enabled is the reference. No new backend, dependency on the D3D9 adapter, x86 behavior change or client patch planned. Keep the other families' acceptance and settings intact. HDR and non-puddle surface weather belong elsewhere.
- Use the existing game-root settings service. Keep existing files and shared migrations, factory defaults for missing files, and `northlight.debug.ini` for diagnostics only. No conversion of old debug features. Use `NORTHLIGHT_VKLAYER_EVIDENCE=Tideglass` for isolated evidence. `Effects=0` wins. Before acceptance no player preset or file may enable Tideglass. Preserve other families' defaults and shared water masks required by fog. Never use test overrides as player controls.
- A pass draws one stage of an image. A mask marks the pixels it may change. Depth stores distance information for the visible surface. A shader is a GPU program, and registers here are numbered groups of four values it reads. Use the existing shared shader sources and compile wrappers, never duplicate renderer logic or generated shader bytes. Extract common calculations into backend-neutral helpers used by both callers. Respect `docs/development.md:9-30`, `docs/architecture.md:45-67`, `docs/architecture-tideglsss.md:1-38` and `.agents/docs/vulkan-layer-rules.md`.
- Schedule once per world frame through `flushWorld`, with the draw-matched camera, never on menus or UI. Record through `hostDraw` and `hostSceneCopy` with `nlvk::Family::Tideglass` for timing and budget. Use device-owned resources with automatic lifetime management and frame-held references. Read history through `hostExistingTarget`. Confirm execution before publishing history or assuming a layout transition happened. Defer frees until safe, including abandoned recordings, resize, timeout and teardown. Never stall for GPU readback. Missing inputs, unknown builds or shaders, budget refusal and device limits must preserve stock pixels for the affected effect and log a bounded reason. Finish intermediate work offscreen before committing to scene color.
- For each bug, first see the regression assertion fail on the original behavior, report one line and stop before fixing if it cannot be reproduced. Re-run to green. For new behavior add focused checks with each increment. Use existing runners and output directories. From repository root use the Windows escalation mechanism for Zig, builds, native/GPU tests and packaging. Run the affected checks first. After each shared change and at handoff run `python scripts/run_tests.py --suite vklayer --strict` and separately substitute `source`, `architecture` and `gpu`, plus the affected backends' own tests. Use `--require client` for client-dependent checks. Filter to failures and summaries, inspect only the failed test report. No stale results, skips or component timings as acceptance evidence.

### Overrides

- The original umbrella plan covers settings. Preserve it. This separate family plan follows the user's selected order. Native Vulkan is the visual reference only for `ShortReflectionDistance` and the three puddle keys. The user assigned puddles to Tideglass here, consistent with the current key table. Materials must consume the same ground wetness where needed without drawing puddles twice.
- The proxy panel omits four parsed keys. The user requested layer panel controls and tracker coverage for all four. `ReflectionProducer=1` remains supported in files but is absent from selectable options. No new D3D9 panel rows.
- The old migration guide discouraged all client patches. The umbrella permits a signature-verified patch only for demonstrated benefit unavailable from commands or verified reads. None is part of these steps. If one becomes necessary, record purpose, signature, verified build, measured comparison and unpatched fallback in the tracker before acceptance. An absent signature leaves the client unmodified.
- The tracker now links to `docs/vulkan.parity.keys.md`. “Not built” describes panel availability, not proof that rendering is absent. Preserve existing work and require fresh evidence. Approximations need the same key and user review. Dropping any behavior requires written rationale and explicit user sign-off.

## 3. Steps

### 1. Verify the tracker check

**What** — Verify the split-table tracker check before extending it.

**Where** — `tests/test_vklayer_parity_inventory.py`, `tests/vklayer_parity_inventory.cpp:81-106,182-220`, `docs/x64-vulkan-parity.md:27-29` and `docs/vulkan.parity.keys.md:3-4`.

**How** — Run `python scripts/run_tests.py test_vklayer_parity_inventory.py --strict` to confirm the `readTracker` linked-table reader merged in PR #124 (`6c40bf3c`) reads `docs/vulkan.parity.keys.md`, passes on the current inventory, and still fails on missing/malformed tables or a removed key. Only repair it if a regression has reappeared; do not import unrelated proxy changes or silence other failures.

### 2. Model the complete settings contract

**What** — Extend the service's field generation for the standalone layer only.

**Where** — `src/settings/settings_service.h:55,218-219`, `src/settings/settings_schema.h:182,321-410,454-460`, `layer/layer_settings.inl:111-125`, `tests/test_settings_service.cpp`, `tests/vklayer_parity_inventory.cpp:30-57` and `docs/vulkan.parity.keys.md`.

**How** — Add a trailing default-false `bool extendedWaterControls` to Service and schema, pass through field construction and opt in only from the layer. Keep embedded water and puddles enabled. Avoid tying this to all embedded renderers. Keep edits local to the water block and trailing parameters to coexist with `upstream/codex/quality-tiers-light-residency`. Derive existing controls from the live schema, including inherited vs packaged values and water tiers. Use the following complete assignment. All keys are `water.ini [Water]` except the area rows in `[RegionalSlime]`.

| Consumer | Keys |
|---|---|
| Surface | WaveStrength, WaveSpeed, WaveCrestShape, WaveCrestSharpness, FineHighlights, FoamStrength, OpenWaterCrestFoam, Clarity, SurfaceBlur, AntiAliasing |
| Movement and rain | Ripples, RippleStrength, RainRingStrength |
| Reflections | Reflection, NearReflection, ReflectionResolution, ReflectionDistance, ShortReflectionDistance, ReflectionScenery, ReflectionSceneryDetails, ScreenReflections, ReflectionProducer |
| Immersion | Underwater, UnderwaterVisibility, UnderwaterScenery, UnderwaterDaylight |
| Other liquids | Slime, RegionalSlime, RegionalSlimeStrength, Lava |
| Ground | Puddles, PuddleFillSeconds, PuddleDrySeconds |

Use `addWater` with OnSave and `TG/src/settings/config.h:78-151,187-210`, `TG/src/settings/config.cpp:98-122,158,209-240`. Add ScreenReflections checkbox default on, ReflectionProducer enum values `0,2,3` (parser fallback 0, packaged 3 per `src/settings/settings_defaults.h:351`), RainRingStrength 0–10 step 0.05 default 1 and RegionalSlimeStrength 0–1 step 0.01 default 1. Preserve file value 1 for the producer on load, unrelated save and reload. Reject a new panel request for 1. Test both schemas, reset, invalid inputs and factory precedence. Add the four rows Pending and initially unavailable. Compare external D3D9 plus four Native extras plus four explicit extensions to the opted-in schema. Count area IDs once. Keep the PR #124 reader separate from inventory changes.

**Depends on** — 1.

### 3. Connect panel, saving and runtime demand

**What** — Give all consumers the same effective water configuration and gate each working group as it lands.

**Where** — `src/overlay/settings_index_catalog.h:13-20,111-117`, `src/overlay/settings_panel.cpp:810,1536-1618,2364-2371`, `layer/layer_settings_fields.h:44,76-90`, `layer/shared_quality.h:13-14,160-170`, `layer/layer_settings.inl:27-35,158-172`, `layer/tideglass_surface.inl:20-32`, `layer/vk_layer_northlight.cpp:3066-3067`, `tests/vklayer_logic.cpp:810-850`.

**How** — Add the missing WaterGroups entries and English labels “Screen reflections”, “Reflection source” (Host view, Sky, World), “Regional slime strength”. Reuse “Rain ring strength”. For file mode 1 show a neutral file override indication without creating a selectable test option. Keep `WaterHostFile Enable` hidden. Use section-aware availability for numeric regional keys. Track each group as gated only once functional, updating its Layer today column in the same increment. Test no evidence, wrong family, Tideglass, all, Effects off, and preset changes.

Use `ConfigFile` once per startup or successful reload. Publish an immutable config snapshot with its derived `SharedWater` through the existing settings lock and retain it for the whole frame. Remove unsynchronized mutable store reads after migrating surface and underwater callers. Derive surface, magma, slime, underwater, reflection, ripple, wake and ground work independently. Refresh capture demand on save, including actor mirror and water snapshot startup decisions without losing SpellFog demand. Allocate lazily or prepare gated capabilities at device setup so turning a control back on works. Failed saves retain the old snapshot. Preserve canonical distance precedence on file load. An explicit short toggle updates the canonical distance to Short or Standard, canonical edits clear the alias, and presets write canonical values only. Preserve the existing scenery migration for old files, applying explicit ScreenReflections edits last so off wins. Test contradictory files and save order. On the layer, preserve explicit ReflectionScenery independently of ScreenReflections when loading and saving (matching TG/src/settings/config.cpp:232 rather than the legacyOff override in src/settings/settings_schema.h:348,367-370). With producer 3, scenery 1 and screen 0, verify the panel, saved file and reload retain both values while the renderer matches D3D9 (TG/src/reflection/owned_reflection.cpp:102-103, TG/src/render/render_session.cpp:54-60) by disabling owned reflections and falling back to sky when ScreenReflections is 0. Test missing scenery separately against the reference default.

**Depends on** — 2.

### 4. Extend the offscreen harness

**What** — Exercise the real file and family switch separately from forced rendering paths.

**Where** — `tests/test_vklayer_gpu.py:1129-1169`, `tests/vklayer_gpu.cpp`, `tests/vklayer_gpu_fixture.h`, new `tests/vklayer_tideglass_gpu.py` imported by the existing runner, `scripts/build_vulkan_layer.py:1106-1116,1199-1249`.

**How** — Reuse fixture-local settings roots, deterministic cameras, time, weather and reflection pools. Add optional fixture inputs for medium, area, movers, geometry, per-frame sequence and refused resources. Use paired images plus independently marked expected regions, assert changes inside and unchanged controls outside, and check the intended pass ran. Include nonzero viewport origin, overlapping depths, opaque foreground, blended actors, spells, names and UI. Add shader variants via `compile_tideglass` from shared sources with register and binding checks. Keep additions in the imported helper and small fixture dispatch blocks to preserve dirty lamp tests and overlap with `origin/fix/torch-fog` and `origin/fix/spell-fog`. No new discovered runner or suite edits needed. Run these cases with `python scripts/run_tests.py test_vklayer_gpu.py --strict` after the new cases exist.

**Depends on** — 3.

### 5. Separate liquid coverage

**What** — Distinguish ordinary water, slime and magma without repainting foreground objects.

**Where** — `layer/vklayer_logic.h` (`LiquidSurface`), `layer/vk_layer_northlight.cpp:3997-4021,4174-4190`, `layer/water_capture_plan.h:26-46`, `layer/water_scene_split.inl`, `layer/mask_water.frag:1-9`, `layer/tideglass_liquid_archive.inl:3-12`, `tests/vklayer_logic.cpp` and the Tideglass GPU helper.

**How** — The current non-magma branch calls everything water. First demonstrate the wrong classification with a mixed-liquid regression. Retain the verified shader pair and final depth test. Resolve ambiguous draws per visible pixel using reconstructed surface position, map, height and unique liquid archive coverage. Use verified material identity where available, never compare D3D texture addresses with Vulkan handles. Preserve proven ordinary water when unrelated optional data is absent. Reject conflicting or unknown evidence. Keep the common water coverage channel for fog, split private coverage by medium, and keep the original pre-liquid scene for refraction (the displaced view through water). Respect NoPrefix, MixedSecondary and Unclassified refusals. Test all three in one frame, offscreen and hidden fragments, missing archive and unknown shader. Limit edits to liquid classification and world dispatch to avoid `origin/fix/spell-fog` and `upstream/codex/ironforge-weather-review` world changes and dirty lamp integration.

**Depends on** — 4.

### 6. Complete water shading and edge smoothing

**What** — Make every surface control observable.

**Where** — `layer/tideglass_surface.inl:35-151`, `layer/tideglass_surface_depth.frag`, `scripts/build_vulkan_layer.py:1199-1242`, `TG/shaders/fxaa_ps.hlsl`, `tests/vklayer_tideglass_gpu.py`.

**How** — Keep `ConfigFile::WaterStyle` and the existing detail, slope and composite stages. Compare effective values at minimum, factory and maximum with the D3D9 style and shared shader inputs. Connect missing wave speed, crest shape and sharpness, highlights, foam, depth blur and clarity paths through their actual shared constants or shader variants. Test shallow seabed visibility versus deep water, shore and open crests, valid submerged geometry, sky and dry neighbors. Use the captured scene depth and color, rejecting refraction taps across foreground edges. Compile shared FXAA (smoothing high-contrast edges using nearby pixels) into a separate target, blend only on qualified liquid pixels after liquid shading, preserve scene alpha and bypass at zero. Check individual control effects with fixed lighting and time. Preserve `fogSurface` for the later fog pass.

**Depends on** — 5.

### 7. Add contact ripples and retain wake and rain behavior

**What** — Give moving contacts persistent waves distinct from ship trails and rain rings.

**Where** — `layer/tideglass_wakes.inl:1-28`, `layer/tideglass_surface.inl:99-118,151`, new `layer/tideglass_ripples.inl`, `layer/effect_host.inl`, `src/water/tideglass_x64_inputs.h:45-65,75-153`, `TG/src/render/renderer_surface.cpp:26-51,195-215`, `TG/shaders/ripple_ps.hlsl`.

**How** — Keep `bindTideglassWakes` and its bounded register window. Use verified ship positions and draw-matched actor poses crossing the identified surface for swimmer contacts. Reject airborne, stale and cross-map samples. Share the D3D9 grid parameters, damping, contact foam and time-step calculation via a neutral helper under `TG/src/render/` if currently private. Alternate two textures per medium so one supplies prior wave heights while the other receives the next state. Track center, map, time and execution completion per device. Reset on discontinuity or re-enable, never advance twice per frame. Feed the resulting grid into detail, scaling only its response with RippleStrength. Keep validated rain and RainRingStrength independent from Ripples and analytic ship wakes. Test movement, stop and decay, toggles, rain without movers, dropped frames and resize. Isolate new host state in one owned member beside water resources, preserving lamp work and the ironforge weather branch's host edits.

**Depends on** — 6.

### 8. Route reflection sources and distances

**What** — Match D3D9 reflection selection and scale.

**Where** — `TG/src/render/render_session.cpp:32-60`, `TG/src/reflection/owned_reflection.cpp:97-104`, `layer/tideglass_reflection.inl:21-100`, `layer/tideglass_reflection.hlsl`, `layer/tideglass_surface.inl:126-140`, `layer/tideglass_receiver_plane.inl:52-68`, `layer/shared_quality.h:161-166`.

**How** — Extract the pure producer decision from ConfigureReflection into a neutral header in `TG/src/reflection/` consumed by both paths. Preserve host availability, file-only fixed scene, sky and streamed world choices, including producer 3 scenery inheritance, explicit scenery off and missing-source fallback. Use the fixed fixture geometry through the same mirror upload when mode 1 is selected. Keep the view of visible screen pixels separate from additional scenery beyond the screen. Return effective screen and scenery flags with the producer. For explicit sky, producer 3 with scenery off, ScreenReflections=0, and failed owned reflection acquisition, assert both flags are off even when the other flag is 1. Verify that neither visible geometry nor extra scenery appears in the sky reflection (TG/src/render/render_session.cpp:25-63, TG/src/reflection/owned_reflection.cpp:102-103). In other modes honor ScreenReflections, zero intensity, near intensity and fog along the complete reflected path. Preserve current rounded-up 50/75/100 percent sizes and row 56 reach selection. Use full-resolution receiver depth to identify the reflecting surface, convert scaled sample centers back to full coordinates, then resolve color and valid hits separately. Reject discontinuities, wrong pools and edge leaks. Check three distance modes, legacy short fallback, each producer and every resolution including odd sizes and screen misses.

**Depends on** — 6.

### 9. Complete reflected scenery, actors and transports

**What** — Supply offscreen scenery with stable moving geometry.

**Where** — `layer/tideglass_static_mirror.inl:18-37,118-167`, `layer/tideglass_static_mirror_state.h:18,23-46`, `layer/tideglass_static_mirror.hlsli`, `layer/tideglass_actor_mirror.inl:20-35`, `layer/tideglass_actor_mirror_matrix.h`, `layer/tideglass_reflection.inl:59-100`, `layer/tideglass_reflection.hlsl:15-68`, `src/water/tideglass_x64_inputs.h:45-65,153`.

**How** — Retain the existing background scene builder, bounded geometry arena, range hysteresis and frame pins. Key scene requests by map, cell, effective reach, producer and details, and lift the 160 yd cap (`CoverageRadius` in `layer/tideglass_static_mirror_state.h:18` and `sceneReach = min(cReflectionTuning.w, 160.0)` in `layer/tideglass_reflection.hlsl:64`) so Short, Standard and Far reach their effective distances. Ignore completed jobs for superseded settings. Preserve the local lamp edits in both mirror files. Include nearby detail geometry only with ReflectionSceneryDetails. Separate reusable x64 transport pose data from the native-only type guard without importing the native renderer. Select verified display assets and same-map ship poses, transform reflected rays into object space and compare nearest visible hits with static and animated actors. Reuse geometry per display and update transforms per frame. Keep the verified water plane. In `tideglass_surface.inl`, `tideglass_reflection.inl` and `tideglass_reflection.hlsl` (`actorMirrorHit`, lines 19–31), remove the flat-surface gate so actor reflections work with normal wave-perturbed rays and use the scaled receiver mapping. In `tideglass_actor_mirror.inl:20-30`, recreate `"Tideglass reflected actor depth"` with deferred free when `ReflectionResolution` changes live instead of returning empty on a size mismatch. Test visible reflected actors at 50, 75 and 100 percent (including live switches between them) with `ReflectionSurfaceFlat` omitted. Reject unverified planes. Test docking, movement, occlusion, missing assets, distance boundaries, map changes and a stale build finishing after disable. Log optional losses and retain valid sky or screen hits.

**Depends on** — 7, 8.

### 10. Finish slime and magma

**What** — Render per-area slime and isolate lava controls.

**Where** — new `layer/tideglass_slime.inl`, `layer/tideglass_magma_receiver.inl:75-145`, `layer/tideglass_magma_patterns.inl`, `layer/vk_layer_northlight.cpp:4174-4190`, `TG/src/settings/config.h:140-151`, `TG/src/render/renderer_slime_lava.cpp` and `TG/shaders/slime_deferred_ps.hlsl`, `slime_deferred_fine_ps.hlsl`, `slime_reflection_ps.hlsl` in the same directory.

**How** — Apply the shared regional resolver to the verified area and parent with default and zone 1497 fallback. Preserve continuous regional transitions, slime style, slower ripple response and optional highlights. Use the common scene prefix and depth, separate slime history and reflection inputs. Restrict Slime to its surface semantics. Keep magma shading, glow and halo under Lava, including fel magma, with no dependency on diagnostic bracketing. Test explicit area, inherited, default and missing area data, adjacent pools, protected foreground, independent toggles and complete stock fallback.

**Depends on** — 7, 9.

### 11. Complete underwater composition

**What** — Match water and slime below the surface.

**Where** — `layer/tideglass_underwater.inl:15-113`, `layer/vk_layer_northlight.cpp:3997-4021,4357`, `TG/src/render/renderer_underwater.cpp:10-21,55-79,115-117` and `scripts/build_vulkan_layer.py` (`compile_tideglass`).

**How** — Retain the verified camera medium and depth reader with archive fallback. Match the D3D9 foam and scenery shader choices using UnderwaterScenery and ScreenReflections. Replace neutral optional textures only with valid same-view air color, depth, foam and reflected scenery. Validate projection and origin, preserve the basic underwater path when optional scenery fails. Apply visibility and daylight through shared lighting and medium-specific style. Keep physical immersion available to fog even when Underwater is off. Test entering, leaving, submerged sky, seabed, underwater slime, stale projection and disabled daylight. Verify no double fog or color tint on the interface.

**Depends on** — 9, 10.

### 12. Draw rain puddles on eligible ground

**What** — Match Native Vulkan wetness and reflections even without visible water.

**Where** — `scripts/integrations/wowdecomp/northlight-x64.patch:17612-17659,19363` (reference), `src/d3d11/d3d11_puddles.h:6-25,54`, `src/d3d11/d3d11_water_ground.h:7` (`WaterGround` / `GroundMap`), `TG/shaders/puddle_ps.hlsl`, `scripts/build_vulkan_layer.py:1140-1145` (`compile_tideglass`), new `layer/tideglass_puddles.inl`, `layer/vk_layer_northlight.cpp:3997-4021,4174-4190,4632` and `layer/effect_host.inl`.

**How** — Share the wetness update with GroundPuddles in a neutral `src/water/tideglass_ground_wetness.h`. Match Native elapsed-time handling, clamp wetness to 0–1, accumulate elapsed × rain / fill seconds or subtract elapsed / dry seconds. Use Puddles 0–2 default 1, fill and dry 1–3600 seconds default 90 and 240. Track per device and map once per frame. Require valid outdoor ground, camera and depth. Exclude submerged views, liquid, actors, sky and protected effects. Request frame data independently of liquid capture. Share the terrain-and-liquid height field calculation with `WaterGround` (`src/d3d11/d3d11_water_ground.h:7`) via a backend-neutral helper so the layer produces the `sSeabed` texture (`groundHeight, groundKnown, liquidHeight, liquidKnown`) required by `puddle_ps.hlsl:77-81`. Compile `TG/shaders/puddle_ps.hlsl` through `compile_tideglass` in `scripts/build_vulkan_layer.py`, injecting the layer's actor, liquid and protected-effect mask exclusions (following the `standaloneEffectCoverage` wrapper pattern used for `underwater_ps.hlsl` at `scripts/build_vulkan_layer.py:1140-1145`) so puddles cannot bleed onto actors, liquid or transparent effects. Run the shared puddle shader with rows 42–43, `sSeabed`, mask bindings, scene copy and valid reflection inputs before atmospheric composition, masking out alpha writes (`VK_COLOR_COMPONENT_A_BIT`) so `puddle_ps.hlsl:135` preserves scene alpha. Keep the host insertion adjacent to water, separate from ironforge weather changes. Test dry, filling, saturated, drying, no visible liquid, indoors, map reset and budget refusal against a deterministic clock.

**Depends on** — 5, 8.

### 13. Produce reproducible comparison runs

**What** — Stage equivalent water settings, verify activation and record receipts.

**Where** — `scripts/benchmark_gameplay.py:78,1385-1457,1784-1795,3081-3097,3284-3303,3418-3425,3448-3456`, `tests/test_gameplay_benchmark.py`, `docs/x64-vulkan-parity.md` under Receipts.

**How** — Verify that PR #124's already-merged `test_x64_effects_reject_a_renderer_disabled_after_wrapping` (`tests/test_gameplay_benchmark.py:502`) and `backend_evidence` late-disable check pass before extending benchmark verification. Reject x64 D3D9 runs with effects on if the log reports `DISABLED:` or `WORLD DISABLED:` after startup. For each backend verify the launched client's SHA-256 against the corresponding installed executable. Add an isolated helper for water inputs and receipt fields. Stage identical shared files in private run directories. Require the x64 proxy adapter and core plus a positive water witness for D3D9. Require actual layer pass activity, not just a loaded DLL. Keep `--effects 0` as a separate all-off control. For family-only comparisons with `--effects 1` use `--evidence-family Tideglass` versus `--evidence-family AoBloom` (already accepted, leaves Tideglass closed) before release. Verify effective settings and zero Tideglass draws in the latter. Never use global evidence 1 for the control. Update `layer_shadows_requested` (`scripts/benchmark_gameplay.py:3076-3081`, tested in `tests/test_gameplay_benchmark.py`) so every `x64-vklayer` run with `Effects=1` stages `SET extShadowQuality "0"` now that Directional shadows are accepted (`nlvk::familyAccepted[3]` is `true`), preventing `--evidence-family Tideglass`, `AoBloom` and `none` runs from falling back to stock client shadows (`extShadowQuality "5"`) against `x64-dxvk`. Add an explicit no-evidence mode (`--evidence-family none`) to `scripts/benchmark_gameplay.py` (tested in `tests/test_gameplay_benchmark.py`) so `--effects 1 --evidence-family none` keeps shared settings staging, `northlight.debug.ini` sanitization and `backend_evidence` verification active while omitting `NORTHLIGHT_VKLAYER_EVIDENCE` from the launched environment and recording `evidence_family: null` in the receipt (and ensure `report['evidence_family']` is `null` whenever `NORTHLIGHT_VKLAYER_EVIDENCE` is not injected). Test staging, missing witnesses, hash mismatch, failed runs and unchanged original files.

Run `python scripts/benchmark_gameplay.py --case x64-vklayer --scene harbour --resolution 1920x1080 --effects 1 --evidence-family Tideglass --require-water-surface --output out/tg-review/layer-1` from root with installed client and staged runtime. For Native distance comparisons identify the installed configuration path (`scripts/integrations/wowdecomp/northlight-x64.patch:17174,18022-18025`). Run matched Short and Standard pairs. For the legacy reader stage ShortReflectionDistance=1 then 0 with ReflectionDistance absent on both clients. For the newer reader set the canonical distance explicitly on both. Record the resolved distance on each side and reject unknown or mismatched values. Use unique new output paths for every run. For `x64-dxvk` omit both layer-only flags. Capture matched harbour rain, wakes, dry-to-wet ground and reflections, ratchet shore and seabed, underwater immersion, sewers slime and magma scene lava. Use `native-vulkan` without layer flags or `--effects` for short distance and puddles. Match pose, time, weather, English locale, resolution, machine, preset, RenderProfile and effective values. Alternate three measured runs per backend per performance comparison. Compare median average FPS, layer ≥ 0.98 × D3D9. Reject incomplete trios, retain failed attempts and repeat after fixes. Verify reduced layer work below measured GpuBudgetMs. Copy logs before relaunch, stop only a launched test PID if needed, and report it. Interrupted attempts stay incomplete and use new directories on retry.

Each receipt carries installed client SHA-256, layer DLL and shader manifest hashes, GPU and driver, scene, resolution, preset, settings files and effective overrides, run identifiers, timings and images. Compare family on/off at the same pose for intended changes and protected pixels. Present matched pairs to the user for visual judgment without a numeric similarity threshold. Keep the gate closed until sign-off.

**Depends on** — 10, 11, 12.

### 14. Record the verdict and release Tideglass

**What** — Promote only reviewed behavior and verify the player package.

**Where** — `docs/x64-vulkan-parity.md` Accepted families and Receipts, `docs/vulkan.parity.keys.md`, `docs/x64-vulkan-layer.md:76-81,330-363`, `docs/plans/x64-vulkan-layer-migration.md:529-543`, `layer/vklayer_logic.h:283-299`, `tests/vklayer_logic.cpp:810-850`, `tests/vklayer_parity_inventory.cpp:204-270`.

**How** — Record results per key, including the four additions, each approximation's limits and signed exceptions. Preserve concurrent lamp notes. Until complete keep pending rows and evidence-only operation. On approval explicitly set the Tideglass entry at index 8 true, leaving Materials, Hdr and Settings unchanged. Update tests, accepted list, running rows and guide atomically. Keep negative tests via a simulated closed gate. Run the strict checks above and `python scripts/package_vulkan_layer.py`. Verify stub-only startup in a private stock installation, no evidence environment, expected settings on fresh and existing files, and Effects off. Retain Step 13's isolated on/off pair. Once accepted, Tideglass stays enabled with `--evidence-family AoBloom`. Repeat the matched visual, performance and budget checks with the final package and its own hashes, without evidence overrides. For these final layer runs pass `--effects 1 --evidence-family none` with `--stock-spell-fog` unset so `benchmark_gameplay.py` still stages `Effects=1`, sanitizes `northlight.debug.ini` and runs `backend_evidence` while omitting `NORTHLIGHT_VKLAYER_EVIDENCE` from the launched environment and recording `evidence_family: null` in the receipt. Assert `NORTHLIGHT_VKLAYER_EVIDENCE` is absent from the launched environment and verify actual Tideglass activity. Test that `--effects 1` without `--evidence-family none` still injects global evidence (`scripts/benchmark_gameplay.py:2605-2607`). Compare its output to the approved Tideglass-on run at the same pose. Keep `Effects=0` as the all-off control. If materially changed or regressed, restore the closed gate and Pending status for affected work before distribution. Never publish or install over the user's game as part of these steps.

**Depends on** — 13.

## 4. Acceptance criteria

These are the umbrella checks applied to this family. Prior accepted families remain unchanged. Manual items stay unticked and are reported pending.

- [ ] AC-1 → steps 3–14. No new backend module exists. The package retains version.dll, northlight/northlight.vulkan.dll and northlight/northlight.vulkan.manifest.json and loads through the stub with no launcher. (manual — leave unticked, report as pending)
- [ ] AC-2 → steps 1–3, 14. Every one of the 33 named controls has one Tideglass row with correct file, section, availability and final Matched, Approximated or Dropped (signed off) status. RegionalSlime counts once.
- [ ] AC-3 → steps 13–14. Every Dropped entry carries a written reason and the user's sign-off. (manual — leave unticked, report as pending)
- [x] AC-4 → steps 1–3. Preserve out-of-scope entries and alternatives including water-host.ini [WaterIntegration] Enable.
- [ ] AC-5 → steps 2–12. Each accepted setting from file and panel matches reference range, default, preset and effect. Producer 1 survives file load and unrelated saves and is absent from selectable options.
- [ ] AC-6 → steps 2–4, 13. Feature control remains in shared settings. No new diagnostic or environment feature switches. Old debug feature entries cannot override defaults.
- [ ] AC-7 → steps 2–4, 14. Existing files survive startup migrations and absent shared files retain the foundation's factory behavior.
- [ ] AC-8 → steps 3–4, 14. Before acceptance only evidence can enable the family. Afterward shared defaults apply. Effects off always wins.
- [ ] AC-9 → step 13. Benchmark on/off staging, isolated family control and activation witnesses pass.
- [ ] AC-10 → steps 2–3, 14. Verify English Water panel edits, preset, reset, save, reload, monitor and diagnostics in game. (manual — leave unticked, report as pending)
- [ ] AC-11 → steps 4–14. All pass variants have offscreen coverage. Same-pose A/B and matched user review cover D3D9 and the four Native exceptions. (manual — leave unticked, report as pending)
- [ ] AC-12 → step 13. Each matched performance comparison meets the three-run 98 percent median FPS floor.
- [ ] AC-13 → steps 4–13. A budget below measured pass cost reduces the layer's GPU work.
- [ ] AC-14 → steps 5–12. Unverified client, shader, missing cache and unsupported device paths skip and log affected work while rendering continues.
- [ ] AC-15 → steps 5–12, 14. No client patch introduced. Any approved deviation has build, purpose, signature, benefit and missing-signature fallback evidence.
- [ ] AC-16 → steps 13–14. All receipts contain client, layer and manifest hashes, GPU/driver, scene, resolution and settings.
- [ ] AC-17 → steps 1–14. Strict vklayer, source, architecture and gpu suites pass, including after every shared change.
- [ ] AC-18 → steps 5–12. Reused shader source and logic remain shared across callers. Review the diff for duplication. (manual — leave unticked, report as pending)
- [ ] AC-19 → step 14. Tracker and guides retain D3D9 as the reference with only the stated Native exceptions for this family.

## 5. Decisions log

When a settled decision deviates from or extends this plan, append one line — the decision and its why — to `vulkan-layer-d3d9-parity.tideglass.DECISIONS.md` beside this plan, the moment it's settled.

## Tasks

Keep each task's tests and generated changes with its implementation. Follow §2 for regression reproduction, strict suites and working-tree preservation. Commit subjects are suggestions only. Do not commit. Leave manual criteria unticked and report them as pending.

### Group 1 — Settings, panel, and runtime demand

- *Depends on* nothing
- *Try it* Launch the installed x64 Vulkan client with `NORTHLIGHT_VKLAYER_EVIDENCE=Tideglass`. Open the Water tab in the English settings panel, change an available setting, save, reload, and confirm it persists. Test preset and reset behavior, and confirm unfinished controls stay unavailable.

- [x] **1.1 Verify the tracker check and model all 33 water settings** — steps 1–2
  - *Done when* Run `python scripts/run_tests.py test_vklayer_parity_inventory.py --strict` to confirm PR #124's `readTracker` passes on `docs/vulkan.parity.keys.md` and fails on malformed tables or a removed key (repair only if a regression reappeared). Both schemas pass range, default, invalid input, and reset checks, only the layer opts in to `extendedWaterControls`, the inventory counts `[RegionalSlime]` area IDs once and lists the four new Pending rows, and `ReflectionProducer=1` survives unrelated saves while being rejected by panel selection.
  - *Satisfies* AC-2, AC-4, AC-5, AC-6, AC-7, AC-10, AC-17
  - *Commit* `Extend the Vulkan layer water settings schema`

- [x] **1.2 Connect Water panel controls, persistence, and migrations** — step 3, panel and file handling
  - *Done when* Check English labels (`Screen reflections`, `Reflection source` with Host view / Sky / World, `Regional slime strength`, `Rain ring strength`), neutral file-override display for producer `1`, hidden `WaterHostFile Enable`, and section-aware regional availability. Test canonical `ReflectionDistance` vs. `ShortReflectionDistance` edit orders, presets, and missing scenery. With producer `3`, `ReflectionScenery=1`, and `ScreenReflections=0`, confirm the panel, saved file, and reload retain both values while the renderer disables owned reflections and falls back to sky.
  - *Satisfies* AC-2, AC-4, AC-5, AC-6, AC-7, AC-10, AC-17
  - *Commit* `Connect the Water panel to shared settings`

- [x] **1.3 Publish immutable frame settings and refresh capture demand** — step 3, runtime and gating
  - *Done when* Verify `ConfigFile` loads once per startup or reload, one immutable config + `SharedWater` snapshot is published per frame with no unsynchronized store reads, failed saves retain the previous snapshot, and independent capture demand refreshes on save (preserving `SpellFog`). Test absent, wrong, `Tideglass`, and `all` evidence, presets, and `Effects=0`. Update group availability as each functional increment lands.
  - *Satisfies* AC-1, AC-2, AC-4, AC-5, AC-6, AC-7, AC-8, AC-10, AC-17
  - *Commit* `Refresh Tideglass frame settings and capture demand together`

### Group 2 — Liquid detection

- *Depends on* Group 1

- [x] **2.1 Extend the offscreen GPU harness and separate visible liquid types** — steps 4–5
  - *Done when* Reproduce mixed-liquid misclassification first. Run `python scripts/run_tests.py test_vklayer_gpu.py --strict` covering real settings and forced cases separately via `tests/vklayer_tideglass_gpu.py`. Verify paired images, pass activity, protected foreground/actor/UI regions, separate water/slime/magma coverage, shared fog coverage, original pre-liquid scene color, and safe refusals for ambiguous or missing inputs.
  - *Satisfies* AC-1, AC-5, AC-6, AC-7, AC-8, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Separate visible water, slime and magma coverage`

### Group 3 — Water appearance

- *Depends on* Group 2

- [x] **3.1 Complete wave, foam, clarity, blur, and refraction controls** — step 6, surface shading
  - *Done when* Compare minimum, factory, and maximum values against D3D9 at fixed lighting and time. Check wave speed, crest shape and sharpness, fine highlights, shore and open foam, shallow vs. deep blur and clarity, and refraction rejection across foreground edges. Preserve `fogSurface`.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Match Tideglass surface controls to D3D9`

- [x] **3.2 Add liquid-only edge smoothing** — step 6, anti-aliasing
  - *Done when* Compile shared `fxaa_ps.hlsl` into a separate target and verify it blends only on qualified liquid pixels after shading. Zero bypasses it, and dry pixels and scene alpha stay unchanged.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Smooth liquid edges with shared FXAA`

### Group 4 — Movement and reflections

- *Depends on* Group 3

- [x] **4.1 Add persistent contact ripples while preserving wakes and rain** — step 7
  - *Done when* Share the D3D9 grid helper in `TG/src/render/`. Test valid swimmer contacts, rejected airborne/stale/cross-map samples, stop and decay, independent ship wakes and rain rings, and resets on resize or discontinuity. Confirm wave history advances once per executed frame per medium.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Add persistent Tideglass contact ripples`

- [x] **4.2 Share reflection source selection and sky-only fallback** — step 8, producer and flags
  - *Done when* Extract the pure producer decision into `TG/src/reflection/` consumed by both D3D9 and the layer, and exercise every producer including file-only mode `1` geometry. For explicit sky, producer `3` with scenery off, `ScreenReflections=0`, and failed owned reflection acquisition, assert both screen and scenery flags are off even when the other flag is `1` and verify neither visible geometry nor extra scenery appears in sky reflections.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Share Tideglass reflection source selection`

- [x] **4.3 Complete reflection distances, resolution scaling, and hit validation** — step 8, reach and sampling
  - *Done when* Check Short/Standard/Far distances, legacy short fallback, rounded-up 50/75/100% sizes including odd sizes, near and zero intensity, fog along the reflected path, and screen misses. Verify scaled samples map back to full-resolution receiver depth without leaking across discontinuities or pools.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Match reflection reach and scaled sampling`

### Group 5 — Reflected world

- *Depends on* Group 4

- [x] **5.1 Complete static scenery selection, reach, and detail controls** — step 9, background scenery
  - *Done when* Key scene requests by map, cell, reach, producer, and details; lift the 160 yd cap (`CoverageRadius` and `sceneReach`); ignore completed jobs for superseded settings; gate nearby detail geometry on `ReflectionSceneryDetails`; and verify distance boundaries, disable during a build, safe retention of in-use geometry, and preserved lamp edits.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Refresh reflected scenery when world settings change`

- [x] **5.2 Restore actor reflections on normal waves at every resolution** — step 9, actors
  - *Done when* Reproduce missing actor reflections first. Remove the flat-surface gate (`actorMirrorHit`), recreate `"Tideglass reflected actor depth"` with deferred free on live `ReflectionResolution` changes, and verify visible reflected actors at 50/75/100% (including live switches) with `ReflectionSurfaceFlat` omitted, correct occlusion, and rejection of unverified water planes.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Fix actor reflections on moving water`

- [x] **5.3 Add moving ship reflections and occlusion** — step 9, transports
  - *Done when* Separate reusable x64 transport pose data from the native-only guard without importing the native renderer. Test docking, motion, map changes, and missing assets, verifying reused geometry follows current poses, nearest visible hits win against scenery and actors, and valid sky or screen fallbacks remain.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Reflect moving ships alongside actors and scenery`

### Group 6 — Other liquids and immersion

- *Depends on* Group 5

- [x] **6.1 Implement regional slime rendering** — step 10, slime
  - *Done when* Apply the shared regional resolver for explicit, parent, default, zone 1497, and missing areas. Verify smooth transitions, separate slime history and reflections, optional highlights, independent `Slime` toggle, and protected adjacent pools and foreground.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Apply regional slime styles in the Vulkan layer`

- [x] **6.2 Isolate magma shading and glow under Lava** — step 10, magma
  - *Done when* Verify `Lava` alone controls ordinary and fel magma shading, glow, and halo with no diagnostic bracketing dependency, independent toggles, and clean stock fallback.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Isolate magma shading and glow under Lava`

- [x] **6.3 Complete underwater composition** — step 11
  - *Done when* Match D3D9 foam and scenery shader selection (`UnderwaterScenery`, `ScreenReflections`), validate same-view optional air color/depth/foam/scenery with fallback to the basic underwater path, test entering/leaving water and slime, sky, seabed, visibility, and daylight, keep physical immersion available to fog when `Underwater` is off, and verify no double fog or UI tint.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Complete underwater lighting and scenery composition`

### Group 7 — Rain puddles

- *Depends on* Groups 2 and 4

- [x] **7.1 Share ground wetness updates and seabed height helper** — step 12, wetness and height data
  - *Done when* Share Native wetness fill/dry math in `src/water/tideglass_ground_wetness.h` and share the terrain-and-liquid height field calculation with `WaterGround` for `sSeabed`. Use a deterministic clock to verify fill/dry rates, 0–1 limits, saturation, map resets, and once-per-frame per-device updates without visible liquid.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Share rain puddle wetness updates across renderers`

- [ ] **7.2 Render rain puddles and reflections on eligible ground** — step 12, ground rendering
  - *Done when* Compile `TG/shaders/puddle_ps.hlsl` via `compile_tideglass` with actor, liquid, and protected-effect mask exclusions, bind rows 42–43 and `sSeabed`, mask out alpha writes (`VK_COLOR_COMPONENT_A_BIT`), and render before atmosphere. Test outdoor ground with no visible water, indoor and submerged exclusions, protected pixels, consistent wetness for Materials, and budget refusal.
  - *Satisfies* AC-1, AC-5, AC-11, AC-13, AC-14, AC-15, AC-17, AC-18
  - *Commit* `Render rain puddles on eligible outdoor ground`

### Group 8 — Comparison and acceptance

- *Depends on* Groups 6 and 7

- [ ] **8.1 Extend benchmark verification, shadow staging, and no-evidence mode** — step 13, backend checks and flags
  - *Done when* Confirm PR #124's `test_x64_effects_reject_a_renderer_disabled_after_wrapping` passes. Enforce `DISABLED:` / `WORLD DISABLED:` rejection, client SHA-256 verification, adapter/core/water witnesses, and active layer pass checks. Update `layer_shadows_requested` to stage `SET extShadowQuality "0"` for every `x64-vklayer` run with `Effects=1`, and add `--evidence-family none` (omitting `NORTHLIGHT_VKLAYER_EVIDENCE` while keeping staging, sanitization, and `backend_evidence` active and recording `evidence_family: null`).
  - *Satisfies* AC-1, AC-9, AC-11, AC-16, AC-17
  - *Commit* `Verify gameplay benchmark clients and evidence modes`

- [ ] **8.2 Stage equivalent settings, isolated controls, and reproducible receipts** — step 13, staging and recording
  - *Done when* Test private settings staging, unchanged originals, failed attempts, and unique outputs. Verify matched Native legacy `ShortReflectionDistance` vs. canonical `ReflectionDistance` pairs, `Tideglass` vs. `AoBloom` control with zero Tideglass draws, separate `Effects=0` control, and complete receipt hashes, hardware, settings, timings, and images.
  - *Satisfies* AC-1, AC-6, AC-9, AC-11, AC-16, AC-17
  - *Commit* `Stage isolated Tideglass comparisons and record run evidence`

- [ ] **8.3 Run matched comparisons and collect visual, performance, and budget approval** — step 13, measured runs and review
  - *Done when* Run harbour, ratchet, underwater, sewers slime, magma, and Native short-distance/puddle comparisons with matched controls. Retain failed attempts, require three alternating runs per backend, median average FPS at least 98% of D3D9, and reduced layer work under `GpuBudgetMs`. Present matched images to the user and record approval and any signed exceptions before opening the gate.
  - *Satisfies* AC-1, AC-3, AC-6, AC-9, AC-11, AC-12, AC-13, AC-16, AC-17
  - *Commit* `Record reviewed Tideglass comparison results`

### Group 9 — Release

- *Depends on* Group 8 and explicit user approval

- [ ] **9.1 Record verdicts and enable Tideglass atomically** — step 14, promotion
  - *Done when* Reconcile all 33 rows, approximations, signed exceptions, receipts, guides, and tests together, enabling only `familyAccepted[8]` (Tideglass). Verify simulated closed-gate tests, accepted behavior with `AoBloom` evidence, `Effects=0`, and preserved other families and lamp notes.
  - *Satisfies* AC-1, AC-2, AC-3, AC-7, AC-8, AC-11, AC-15, AC-16, AC-17, AC-19
  - *Commit* `Enable reviewed Tideglass behavior in the Vulkan layer`

- [ ] **9.2 Verify the final player package without evidence overrides** — step 14, package verification
  - *Done when* Run all strict suites and `python scripts/package_vulkan_layer.py`. Verify private stub startup, fresh and existing settings, English panel, and diagnostics. Repeat matched visuals, performance, and budget checks with `--effects 1 --evidence-family none` (asserting `NORTHLIGHT_VKLAYER_EVIDENCE` is absent while Tideglass runs, and separately verifying default `--effects 1` still injects global evidence) plus an `Effects=0` control. Retain the approved pair; restore the closed gate and affected Pending rows on any material change or regression. Never publish or overwrite the user installation.
  - *Satisfies* AC-1, AC-2, AC-3, AC-7, AC-8, AC-10, AC-11, AC-12, AC-13, AC-15, AC-16, AC-17, AC-19
  - *Commit* `Record final Tideglass package verification`
