# Vulkan Layer Point-Light Performance Plan (Duskwood)

## Problem Statement

An area of Duskwood with multiple point lights exhibits poor performance on the stock x64 Vulkan layer (`src/vklayer/`), dropping to ~30 fps at times.

## Runtime Evidence (`D:\Games\wow64\northlight\northlight.vulkan.log`)

Historical capture (reported 21:16:36.872–21:18:35.961, 6,443 lines). The live log has since been overwritten. The original samples and DLL match are unverified. Re-establish the baseline in P0.2.

- **Frametime & spikes (`PACING`)**: Steady-state `p50` is **16.7–19.5 ms** (~51–60 fps), with spikes of **48–104 ms** (e.g., `interval=100.6 ms ... elsewhere 99.5 ms`, `elsewhere 100.3 ms`).
- **GPU estimates**. Adding the reported `EFFECTS` stage means gives 3.42–3.52 ms. Each stage has its own sample count (`effect_host.inl:477`), so this sum cannot establish total GPU time per frame. `GPUBUDGET` reported 1.78–2.30 ms at level 3.
- **Point-light candidates** (~1.25 ms sum of reported stage means)
  - `point shadow lighting`: **0.589–0.612 ms** (largest single GPU pass in the layer)
  - `point shadow faces`: **0.411 ms**
  - `point shadow actors`: **0.153 ms**
  - `local lighting`: **0.068–0.071 ms** (36–41 lights, 3–5 batches — already cheap)
- **Refresh samples**. Eight of nine reported samples showed 54–90 faces for 9–15 lamps, e.g. `POINTSHADOW refresh map=Azeroth slots=15 faces=90 limit=64`. The layer logs the first refresh, mode changes and periodic snapshots (`point_shadow_cubes.inl:343–346`). These counts describe individual refreshes.
- **Other possible contributors**. Check these against individual spikes before ruling them out.
  - Catalogue/equipment fog scattering (`early spell fog curve 0.032 ms`).
  - `CATALOGUEPOINTSHADOW` worker builds (45 total, ~1 ms bursts off-thread).
  - Post-startup pipeline creation (0 after `21:17:05`).
  - `submit` (0.12–0.15 ms), `present prep` (0.005–0.026 ms), `acquire` (0.002 ms), `fence waits` (0.006–0.409 ms).
  - Background `LOCALPROBEGI` (ran off-thread; 111.7 ms upload fell inside a zero-spike window).
- **Measurement gap**. `FramePacing` reports selected world work such as GI but leaves world recording in `elsewhere` along with other client and layer time.

## Candidate costs in `src/vklayer/`

1. **Default scheduling makes every ready lamp due each frame** (`point_shadow_cubes.inl:243–278`). A cube stores shadow depths in six directions around the light.
   - `slot.schedule.due(now, light, generation, 0, false, config.refreshMs)` passes `replayCount = 0` and default `PointShadowRefreshMs = 0` (`src/core/quality_settings.h:21`). `RefreshSchedule::period(0, 0)` returns `0`, so `due()` is **always true**.
   - At the default six faces, each scheduled lamp records six passes and twelve buffer updates, even if nothing moved. A missing caster set or a hold can prevent work.
   - `duration::zero()` supplies no prior directional time. The 3 ms default deadline still advances during selection (`shadow_refresh_budget.h:11–18`). `holdDecision` can defer a compatible refresh. Area and replay inputs remain zero, and recording starts after selection.
   - Unlike D3D9 (`src/world/world_point_rendering.inl`), `vklayer` has no static-face cache (`point_shadow_cubes.inl:7`), so static casters are re-rasterized every frame.

2. **Lamp actors can add CPU work and up to 96 render passes** (`src/vklayer/lamp_actor_shadow.inl`).
   - The layer calls `drawLampActors` only for nonempty refresh work. Actor settings, device resources, frame inputs and coverage can still prevent any draws (`lamp_actor_shadow.inl:129–143`).
   - Sun and lamp selection both traverse `visitActorCommands`. Sun selection reads indirect commands for detail splitting (`actor_shadow_selection.inl:134–146`). Lamp discovery also reconstructs GPU-culled draws under `objectLock`, scanning up to 8,192 items per distinct argument/count buffer pair (`culled_draws.inl:11–16`).
   - `reach` checks each lamp against actor instances. `placed()` may scan the placed models for each root, rejecting distant origins before comparing orientation.
   - Each admitted face can need actor projection followed by a merge that keeps the nearest depth. The merge uses the host draw path, including cache lookups under `hostLock`.

3. **Per-light recording overhead** (`point_shadow_cubes.inl:350–394`).
   - Each prepared light with a usable cube, positive gain and nonempty screen rectangle records a separate lighting pass.
   - When the constant rows change, `hostRecordRows` orders the buffer update between earlier reads and later shader reads. Identical uploads can be reused (`effect_host.inl:831`).
   - Each pass loads and stores the half-resolution lighting target. The broad `ALL_COMMANDS` dependency constrains scheduling (`effect_host.inl:116`). Measure its impact before attributing GPU stalls to it.
   - Empty static geometry never reaches this path. `static_sun_far.inl:19–21` rejects zero triangles and `point_shadow_cubes.inl:257–259` requires a nonempty upload. A second empty-cube check would save no draws.

4. **`GpuBudgetMs` level 3 cannot relieve point-light cost** (`src/core/gpu_budget.h`, `src/vklayer/shared_quality.h`):
   - The reported level 3 reduces fog steps and disables fog volume history. The lamp shader still follows `settings.shadow.soft`. The controller lacks a GPU-bound check (`effect_host.inl:491`), so changing shadow quality could visibly degrade CPU-limited scenes.

---

## Implementation Plan

### Phase 0: Measure & Isolate `elsewhere` (Do First)

| Step | Change | Files | Goal |
|---|---|---|---|
| **P0.1** | Time `injectWorld` (merged flush and inline reinjection) as `WorldPassRecord`. Report `PointShadowCpu` inside it and `LampActorsCpu` inside point work. Include shared discovery separately once if moved. Append timings and residual to `PACING spike` and `PACING summary`. Subtract only the outer elapsed time once, clamp residuals at zero and flag overlap or scopes spanning presents. | `src/vklayer/{frame_pacing.h,vklayer_device_state.inl,vk_layer_northlight.cpp,point_shadow_cubes.inl,lamp_actor_shadow.inl,effect_host.inl}`, `tests/vklayer_logic.cpp`, `docs/x64-vulkan-layer.md` | Test nesting, summary reset, overlap and diagnostics off. Compare individual spikes and window means separately. The residual estimates unexplained wall time. Component means cannot partition p50. |
| **P0.2** | With `Diagnostics=1`, capture defaults separately. For matched isolation runs set `GpuBudgetMs=0`, `ActorShadowCpuMs=0`, enable the layer shadow provider (`ShadowProvider` nonzero with Shadows available), keep `ShadowStrength > 0`, set the stock client’s in-game shadow quality to `0` so `STATICSUN` owns shadows (`docs/x64-vulkan-layer.md:259`), set `ActorShadows=1` before launch (`docs/x64-vulkan-layer.md:64`) and verify active sun and lamp actor coverage in the reference. Keep `LocalLights`, `WorldShadows`, `ActorShadows` and a nonzero shadow limit fixed on. Compare point shadows on, off, then on with only lamp actor discovery and merges suppressed by a temporary local compile-time toggle in `lamp_actor_shadow.inl` (built into a separate isolation DLL before launch so it avoids `tests/test_vklayer_switches.py`’s allow-list and requires no `build_vulkan_layer.py` CLI flag). Log the toggle state and verify sun actors still render. | `lamp_actor_shadow.inl`, Duskwood live capture | Estimate frame interval and spike changes for all point shadows and for lamp actors separately. Repeat the control after refactoring and remove the temporary toggle before running final validation. |

### Phase 1: Reduce redundant face rebuilds and actor scans

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P1.1** | **Reuse unchanged static faces.** Split lamp discovery from drawing first. Compute actor coverage for all selected ready lamps before testing `work.empty()`. For each face touched now or previously, redraw the static base before merging current actors. Restore departed, disabled or excluded actors even when no new merges occur. Retain the 48-face merge limit and priority. | `point_shadow_cubes_state.h`, `point_shadow_cubes.inl`, `lamp_actor_shadow.inl`, `vklayer_device_state.inl`, `vk_layer_northlight.cpp`, `effect_host.inl`, `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py`, dedicated GPU lifecycle test / `tests/vklayer_gpu.cpp` | After warm-up, an unchanged static lamp at default settings records zero face passes. Test arrival, movement, departure, actor disable, admission overflow and partial refresh. |
| **P1.2** | **Share common actor inputs.** Scope a lazily collected immutable command cache to one world pass in `drawWorldEffects` (`actor_shadow_draw.inl:54–56`, since `ActorCommand` holds per-pass `const ReplayOp*` pointers) and share it between `drawSunActors` and `drawLampActors` when both use the same journal and variants. Keep independent sun selection, lamp replay and lamp-specific `readCulledDraws` grouping. Preserve direct and indirect draw order, lifetime and fallback paths. Skip discovery only when no eligible lamps exist or actor drawing is disabled. Always restore dirty faces. | `vk_layer_northlight.cpp`, `static_sun.inl`, `point_shadow_cubes.inl`, `lamp_actor_shadow.inl`, `actor_shadow_draw.inl`, `actor_shadow_selection.inl`, `culled_draws.inl`, `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Compare visits and scans per buffer group. Test sun-only, lamp-only, both and neither, including unreadable inputs. |
| **P1.3** | **Account for refresh cost.** Time directional shadow map recording (`drawStaticSun` in `vk_layer_northlight.cpp`) and pass that duration into `drawPointShadows` to charge it once at budget start. Estimate pending costs from the previous completed pass’s CPU time per recorded face, separately for static and actor work, and apply the accumulated estimate only for eligible `holdDecision` checks—either via a backend-neutral shift/debit helper on `NorthlightShadowRefreshBudget` (`src/shadows/shadow_refresh_budget.h`, keeping D3D9/x86 unchanged) or by constructing a shifted `NorthlightShadowRefreshBudget` from `directional + elapsedSelection + pendingEstimate` without double-counting selection time. Count eligible lamp actor draws once per world pass after radius filtering and before lamp expansion. Use that count and projected/target areas only for optional `HoldInput` decisions. Keep `due()` replay count zero to avoid introducing the 33 ms period at 256 draws (`point_light_shadow.h:55`). | `point_shadow_cubes.inl`, `point_shadow_cubes_state.h`, `vk_layer_northlight.cpp`, `static_sun.inl`, `src/shadows/shadow_refresh_budget.h` (if extended), `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Test disabled and exhausted budgets, first sample without estimates, bounded holds and a moving actor crossing faces at 255 and 256 draws. Compare estimates against measured costs. |

Track confirmed static and actor content per face, separate from scheduling. Invalidate on map, slot/source, light pose or range, `attachedInner`, caster generation or resource changes. A schedule commit at recording time cannot prove GPU execution. Use completion signals tied to the write generation and prevent older submissions from overwriting reused content. Before enabling reuse, trace submission, reset and teardown paths. Reserve exclusive write access per physical cube version. Pin its image and views for every recording that can still execute and until all submitted uses finish, wiring every lifecycle path in `vk_layer_northlight.cpp`, `vklayer_device_state.inl` and `effect_host.inl`: `BeginCommandBuffer` (implicit primary CB reset), `ResetCommandBuffer`, `ResetCommandPool`, `FreeCommandBuffers`, `DestroyCommandPool`, `QueueSubmit`, `submit2` (`QueueSubmit2`/`QueueSubmit2KHR`) and `DestroyDevice` (do not imitate `hostResetStaticMirrorPins`, which omits `ResetCommandBuffer` and `ResetCommandPool`; mirror `hostResetMagmaBake` plus `FreeCommandBuffers`/`DestroyCommandPool`). Because `HostFrame::sets` and `HostFrame::framebuffers` (`effect_host.inl:354–424`) cache raw `VkImageView` handles until `hostFreeFrame`, keep a bounded pool of reusable physical versions (preserving descriptor-pool headroom under `NORTHLIGHT_TEST_HOST_POOL_SETS=32` in `tests/vklayer_lamp_shadow_gpu.py:99`) and defer destroying any retired version’s image and views until device teardown or after all referencing `HostFrame` entries are freed (`.agents/docs/vulkan-layer-rules.md:54–55`). Write a separate version if a conflicting reference remains, rebuilding all six faces or copying valid untouched faces with proper ordering. Keep the original uncached path isolated from pinned versions when ownership or capacity is uncertain. Record write A, complete newer write B, record a cached read of B, then submit A before that read. Verify the resulting pixels still match B. Test failed preparation, abandoned and reordered recordings, reassignment and device recreation (because `tests/vklayer_gpu.cpp` uses one fixed `320×180` target, one device and one sequential primary CB, cover multi-CB, reordered, abandoned, resize and device-recreation cases via a dedicated GPU test binary or targeted harness extension). Never sample incomplete faces.

Build all six faces immediately for every newly ready or invalidated lamp. A cold-cube cap would leave first-frame shadows missing (`tests/vklayer_lamp_shadow_gpu.py:53`). Limit static skipping to default six-face, zero-interval mode. Preserve explicit `PointShadowRefreshMs` and `PointShadowFacesPerFrame` scheduling, including the six-then-one sequence (`tests/test_vklayer_gpu.py:2543`). In these modes apply actor updates to scheduled faces and keep other faces’ prior state until their turn. Test changes of mode. At default settings update all current and previously touched actor faces each frame, except when a bounded `holdDecision` hold defers an active moving-actor refresh for one due frame on a complete compatible cube (`shadow_refresh_budget.h:5–6`). In explicit modes require the same updates on each face’s scheduled turn. Clear prior actor content immediately on disable or invalidation and restore departed actors without holding. Holds require compatible complete content and six-face mode, and cannot postpone invalidation, disable, departed-actor restoration or static-base rebuilds.

### Phase 2: Batch point shadow lighting into one render pass

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P2.1** | **Batch the subtract draws.** Prepare all eligible lights before beginning one pass. Upload 14 rows (224 bytes) per light to a dynamic uniform buffer, which lets each draw select its constants by an aligned byte offset. Align stride to the device limit. Persist `minUniformBufferOffsetAlignment`, `maxUniformBufferRange` and `maxDescriptorSetUniformBuffersDynamic` on `Device` in `CreateDevice` (`vk_layer_northlight.cpp:993–997`). Because `hostAddPool` (`effect_host.inl:45–46`) provisions no `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` descriptors and binding 1 (`LocalCube`) varies per light (`point_shadow_cubes.inl:376`), allocate per-`(HostFrame, cubeView)` dynamic-UBO descriptor sets from a dedicated `PointShadowCubes` pool (or extend `hostAddPool` with `UNIFORM_BUFFER_DYNAMIC`), respecting P1.1’s bounded version pool and `NORTHLIGHT_TEST_HOST_POOL_SETS=32`. Preserve light order, all six statically bound `LocalLighting` samplers (`LocalDepth` 0, `LocalCube` 1, `LocalWater` 2, `LocalNormals` 3, `LocalBaseline` 4, `BumpMaterial` 5, keeping `LocalWater` and `BumpMaterial` bound to `lighting.zero->view` per `point_shadow_cubes.inl:374` and `scripts/build_vulkan_layer.py:779–780`), soft/hard selection, per-light screen rectangles, target load/store and additive RGB-only blending. Skip an empty batch. | `point_shadow_cubes.inl`, `point_shadow_cubes_state.h`, `vklayer_device_state.inl`, `effect_host.inl`, `vk_layer_northlight.cpp`, `tests/vklayer_lamp_shadow_gpu.py`, dedicated GPU lifecycle test / `tests/vklayer_gpu.cpp` | For N eligible lights, verify one pass instead of N and count actual uploads, barriers and locks. Compare measured lighting time against the exploratory <0.25 ms target. |


For both lighting and actor merges, keep pipelines and layouts with the device’s point cubes. Keep descriptors, buffer slices and target framebuffers valid for each recording through GPU completion. Retire them safely on target replacement and device teardown. Check device limits, pool capacity and upload size before recording. On failure use the existing path for the whole batch. Order previous reads before buffer writes, transfers before shader reads, face writes before sampling, and lighting writes before composite or debug reads. Preserve the lighting target’s previous contents. Verify shader bindings against the compiled variants before changing layouts. Test overlapping lamps, hard and soft shadows, exhausted pools, resize and reordered recordings against the original images with synchronization validation enabled.

Keep configured shadow softness, distance and lamp count at every budget level. Defer adaptive quality reduction to a separate experiment with its own visual acceptance criteria.

### Phase 3: Tighten Remaining Lamp-Actor Overhead (Only If Still Measurable After Phases 1–2)

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P3.1** | **Filter whole bodies.** Reject a draw only if every instance’s expanded body misses all relevant lamp bounds (including `FaceContentSphereMargin = 1.01f` from `src/lights/point_light_shadow.h:142,153–157` so boundary casters match `staticCasterFaces`). Preserve unlimited radius and all line-of-sight centres. If placement scans dominate, index placement origins and retain the exact distance and axes tests. | `lamp_actor_casters.h`, `lamp_actor_shadow.inl`, `tideglass_static_mirror_state.h` and `catalogue_point_shadow.inl` (if indexing `placedModels`), `tests/test_lamp_actor_casters.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Require identical face masks and placement exclusions for boundary, multi-instance and zoomed-out watched actors. Measure CPU savings. |
| **P3.2** | **Specialize actor merges if profiling warrants it.** Prepare a dedicated pipeline and aligned dynamic uniform buffer in `PointShadowCubes`. Narrow `lamp_actor_merge.frag`’s `Regs` block from `vec4 c[256]` to `vec4 c[1]` (remaining compatible with the 4,096-byte host fallback UBO) or bind a 4,096-byte descriptor range with trailing buffer padding so `dynamicOffset + range <= bufferSize` passes validation. Preserve per-face projection, depth reuse ordering and minimum-depth blending. Destroy all new Vulkan objects in `hostDeviceGone` (`effect_host.inl`) and apply Phase 2 resource and fallback rules. | `lamp_actor_shadow.inl`, `lamp_actor_merge.frag`, `point_shadow_cubes_state.h`, `vklayer_device_state.inl`, `effect_host.inl` | Compare merged faces and images, preparation time, locks and GPU time against the host path. |

---

## Verification & Guardrails

- **Build and test** the x64 Vulkan layer per `docs/development.md` and `docs/x64-vulkan-layer.md` outside the Windows sandbox. Follow `.agents/docs/testing-rules.md`. For bug fixes confirm the regression test fails first. Run targeted cases first, each new or previously failing GPU test alone. Register new tests in `tests/suites.json` (adding any new Vulkan GPU test to both `vklayer` and `gpu_vulkan`) and refresh discovery with `python scripts/run_tests.py --agent --update-discovery`. Then run the affected suites and the full suite once at the end.
  - `python scripts/run_tests.py --agent --suite source --strict`
  - `python scripts/run_tests.py --agent --suite vklayer --strict`
  - Set `VKLAYER_GPU_VALIDATION=<folder>` for affected GPU runs. Require clean validation and synchronization logs and evidence the changed paths ran. Use `--require client` for client-dependent tests. Skipped or stale results cannot establish acceptance.
- **Line endings**: Check `git diff HEAD --stat` vs `git diff HEAD --ignore-space-at-eol --stat` after every edit.
- **Duskwood A/B**. Follow `.agents/docs/live-client-testing.md`. Before launch enable `Diagnostics=1`. Record the build hash, settings including `RenderProfile`, resolution, location, camera and visible lamp count. Archive each log before relaunch. Alternate baseline and candidate at the same stationary view after warm-up for equal numbers of complete 600-present windows. Repeat any single comparison below about 1 ms. Use renderer intervals, not Lua FPS. Inspect capped log extracts after each phase.
  - `PACING` `p50`, `p95`, `p99`, `max`, spike count, `WorldPassRecord`, `PointShadowCpu`, `LampActorsCpu`, and `elsewhere`.
  - In P0.1, add separate diagnostics for actual recorded faces, slots, actor merges and skipped work over each window. Preserve `POINTSHADOW refresh` verbatim for `scripts/benchmark_gameplay.py:2033` and preserve `EFFECTS gpu ms per pass` verbatim for `scripts/benchmark_gameplay.py:1688–1696`, `tests/test_gameplay_benchmark.py:1209–1219` and `tests/test_vklayer_gpu.py:714–718`. Raise `HostTimer::Stages` (`vklayer_device_state.inl:286`, currently `32`, which overflows on full Duskwood frames and marks every frame partial) along with its query-pool size and harvest buffer (`effect_host.inl:93,443`) to at least `64` (or `128`). Emit the new per-window GPU stage diagnostics on a separate log line: for faces, actors, lighting and all timed layer stages, report the duration of the union of timestamp intervals for each metric divided by all completely measured frames in the same window, counting skipped stages as zero, reporting invocation counts and flagging missing or incomplete frames separately. Tag each `HostTimer` query slot (`vklayer_device_state.inl:285–299`) with its recording generation and originating frame/window. Attribute results there during `hostHarvest` (`effect_host.inl:433–457`) even when read later across `hostBeginFrame`/`hostStageBegin` (`effect_host.inl:561–593`). Close a window only after outstanding results resolve or are explicitly marked incomplete. Test intermittent stages, overlapping intervals, delayed reads across 600 presents, overflow, abandoned recordings and missing samples. Keep these diagnostics independent of live budget inputs.
  - Separately check moving actors, camera rotation, newly visible lamps and static scenes against the baseline. Require identical shadow coverage and softness with no stale or missing shadows. Update `docs/x64-vulkan-layer.md` as timing and rendering behavior change.

After Phase 0 proceed only on costs that recur in matched captures. If neither recording nor GPU time shows a repeatable point-shadow cost affecting frame intervals, stop and report the remaining spikes. After each phase keep changes only with verified visual parity, a repeatable improvement in the targeted metric and no repeatable frame-time regression. Report inconclusive results separately. Run Phase 3 only for remaining measured actor costs.

---

## Tasks

### Group 1 — Measure and isolate point-shadow costs (Phase 0)

- *Depends on* nothing
- *Try it* Build the x64 Vulkan layer, launch WoW in Duskwood with `Diagnostics=1`, and inspect `northlight.vulkan.log` for the new `PACING` CPU fields (`WorldPassRecord`, `PointShadowCpu`, `LampActorsCpu`, residual), per-window point-shadow work counters, and the per-window GPU stage timing line.

- [ ] **1.1 Add world-pass CPU pacing timers and point-shadow work counters** — step P0.1 (CPU pacing + work counters)
  - *Done when* `tests/vklayer_logic.cpp` covers nesting, summary reset, overlap/present-spanning flags, diagnostics-off, and per-window recorded faces/slots/actor merges/skipped work; `POINTSHADOW refresh` output stays verbatim for `scripts/benchmark_gameplay.py:2033`; `python scripts/run_tests.py --agent --suite source --strict` and `python scripts/run_tests.py --agent --suite vklayer --strict` pass; `docs/x64-vulkan-layer.md` documents the new fields.
  - *Commit* `Add Vulkan world-pass CPU pacing and point-shadow work counters`

- [ ] **1.2 Expand GPU timer slots and add per-window GPU stage diagnostics** — step P0.1 (GPU timestamp diagnostics)
  - *Done when* `HostTimer::Stages` (with query pool and harvest buffer) is raised to at least 64, query slots tag recording generation and originating frame/window across delayed `hostHarvest` reads, the new per-window union-of-intervals log line emits without altering `EFFECTS gpu ms per pass` or live budget inputs, `tests/vklayer_logic.cpp` covers intermittent/overlapping/delayed/overflow/abandoned/missing samples, `source` and `vklayer` strict suites pass, and `docs/x64-vulkan-layer.md` is updated.
  - *Commit* `Add per-window Vulkan GPU stage timing diagnostics`

- [ ] **1.3 Run Duskwood baseline and lamp-actor isolation captures** — step P0.2
  - *Done when* Archived `Diagnostics=1` Duskwood captures compare defaults and matched point-shadows on, off, and on with lamp-actor discovery/merges suppressed via a temporary local compile-time toggle in `lamp_actor_shadow.inl` (built into a separate isolation DLL, toggle state logged, sun actors verified), the temporary toggle is discarded, and a repeatable point-shadow cost is confirmed before starting Group 2 (otherwise stop here and report the remaining spikes).
  - *Commit* none (live capture gate; discard the temporary local toggle)

### Group 2 — Reuse unchanged static faces, share actor discovery, and account for refresh cost (Phase 1)

- *Depends on* Group 1 (and a repeatable point-shadow cost confirmed in task 1.3)

- [ ] **2.1 Split lamp-actor discovery from drawing and add a lifecycle-pinned cube version pool** — step P1.1 (version pool, lifecycle pinning, split discovery)
  - *Done when* Lamp-actor discovery runs separately from drawing; `PointShadowCubes` manages a bounded pool of physical cube versions with exclusive write reservation, generation completion signals, per-face invalidation state, deferred destruction past `HostFrame` caches, and pins wired across all 8 Vulkan lifecycle paths (`BeginCommandBuffer`, `ResetCommandBuffer`, `ResetCommandPool`, `FreeCommandBuffers`, `DestroyCommandPool`, `QueueSubmit`, `QueueSubmit2`/`QueueSubmit2KHR`, `DestroyDevice`); a dedicated multi-CB/reset/abandoned/resize/device-recreation GPU lifecycle test binary is registered in `tests/suites.json` (`vklayer` and `gpu_vulkan`), discovery is refreshed with `python scripts/run_tests.py --agent --update-discovery`, and `vklayer` strict + `VKLAYER_GPU_VALIDATION` runs pass cleanly (including under `NORTHLIGHT_TEST_HOST_POOL_SETS=32`).
  - *Commit* `Add versioned Vulkan point-shadow cube pool with command-buffer pinning`

- [ ] **2.2 Reuse unchanged static faces and restore actor-touched faces** — step P1.1 (static-face reuse, actor restoration, mode preservation)
  - *Done when* Unchanged static lamps in default 6-face 0-ms mode record zero face passes after warm-up; newly ready/invalidated lamps build all 6 faces immediately; faces touched now or previously redraw the static base before merging actors and restore departed/disabled/excluded actors (retaining the 48-face merge limit and priority); explicit `PointShadowRefreshMs` and `PointShadowFacesPerFrame` (including 6-then-1) keep existing behavior; `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py`, and the dedicated GPU lifecycle test verify arrival/movement/departure/disable/overflow/partial-refresh plus reordered write-A-before-cached-read-of-B pixel parity under `VKLAYER_GPU_VALIDATION`; `docs/x64-vulkan-layer.md` is updated.
  - *Commit* `Reuse unchanged static Vulkan point-shadow faces across frames`

- [ ] **2.3 Share per-pass actor command discovery between sun and lamp shadows** — step P1.2
  - *Done when* `drawWorldEffects` builds one lazy immutable actor-command cache shared between `drawSunActors` and `drawLampActors` when journal and variants match (preserving independent sun selection, lamp replay, `readCulledDraws` grouping, draw order, fallback paths, dirty-face restoration, and separate `FramePacing` timing for moved shared discovery); `tests/vklayer_logic.cpp` and `tests/vklayer_lamp_shadow_gpu.py` cover sun-only, lamp-only, both, neither, and unreadable inputs with clean `VKLAYER_GPU_VALIDATION`.
  - *Commit* `Share per-pass Vulkan actor command discovery between sun and lamp shadows`

- [ ] **2.4 Charge directional shadow time and pending face estimates to the refresh budget** — step P1.3
  - *Done when* `drawStaticSun` CPU time is passed into `drawPointShadows` once at budget start; previous-pass static/actor per-face estimates debit only eligible `holdDecision` checks (keeping D3D9/x86 unchanged if `NorthlightShadowRefreshBudget` is extended); radius-filtered lamp actor draw counts feed only `HoldInput` while `due()` keeps replay count 0; holds only defer one due moving-actor refresh on a complete compatible 6-face cube and never postpone invalidation/disable/departure/static rebuilds; `tests/vklayer_logic.cpp` and `tests/vklayer_lamp_shadow_gpu.py` cover disabled/exhausted budgets, first sample without estimates, bounded holds, and 255 vs 256 draws; Phase 1 Duskwood A/B confirms visual parity, a repeatable improvement, and no frame-time regression.
  - *Commit* `Account for directional and pending face costs in Vulkan point-shadow budget`

### Group 3 — Batch point-shadow lighting into one render pass (Phase 2)

- *Depends on* Group 2

- [ ] **3.1 Batch point-shadow lighting draws into one dynamic-UBO render pass** — step P2.1
  - *Done when* `Device` stores `minUniformBufferOffsetAlignment`, `maxUniformBufferRange`, and `maxDescriptorSetUniformBuffersDynamic`; all eligible lights upload aligned 14-row slices to a dynamic UBO and draw in one render pass using per-`(HostFrame, cubeView)` dynamic-UBO descriptor sets while preserving light order, all 6 `LocalLighting` samplers (`LocalDepth` 0, `LocalCube` 1, `LocalWater` 2, `LocalNormals` 3, `LocalBaseline` 4, `BumpMaterial` 5), soft/hard variants, per-light screen rectangles, additive RGB-only blending, prior target contents, and full-batch fallback on limit/pool/upload failure; GPU tests verify 1 pass instead of N, overlapping/hard/soft lamps, exhausted pools (`NORTHLIGHT_TEST_HOST_POOL_SETS=32`), resize, and reordered recordings with clean `VKLAYER_GPU_VALIDATION` sync logs; `docs/x64-vulkan-layer.md` is updated; Phase 2 Duskwood A/B confirms visual parity, lighting improvement, and no regression.
  - *Commit* `Batch Vulkan point-shadow lighting into a single render pass`

### Group 4 — Tighten remaining lamp-actor overhead, if still measurable (Phase 3, conditional)

- *Depends on* Group 2 and Group 3 (only start if Duskwood captures after Phase 2 still show measurable lamp-actor cost)

- [ ] **4.1 Reject whole actor bodies outside all relevant lamp bounds** — step P3.1
  - *Done when* Draws are skipped only when every instance's expanded body misses every relevant lamp bound including `FaceContentSphereMargin = 1.01f`, preserving unlimited radius, all line-of-sight centres, and exact `placedModels` distance/axes tests (indexing `placedModels` origins only if profiling shows placement scans dominate); `tests/test_lamp_actor_casters.cpp` and `tests/vklayer_lamp_shadow_gpu.py` confirm identical face masks and exclusions for boundary, multi-instance, and zoomed-out watched actors; Phase 3 Duskwood A/B confirms measurable CPU savings with no regression.
  - *Commit* `Reject whole actor bodies outside Vulkan point-shadow lamp bounds`

- [ ] **4.2 Specialize lamp-actor face merges with a dedicated pipeline and dynamic UBO** — step P3.2 *(only if profiling after task 4.1 warrants it)*
  - *Done when* `PointShadowCubes` owns a dedicated merge pipeline and aligned dynamic UBO with `lamp_actor_merge.frag`'s `Regs` narrowed to `vec4 c[1]` (or validated 4,096-byte descriptor range with trailing buffer padding), preserving per-face projection, depth reuse ordering, min-depth blending, full fallback, and cleanup in `hostDeviceGone`; GPU tests with `VKLAYER_GPU_VALIDATION` verify pixel parity and reduced host locks; Phase 3 Duskwood A/B confirms improvement with no regression.
  - *Commit* `Add dedicated Vulkan pipeline and dynamic UBO for lamp-actor merges`
