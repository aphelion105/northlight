# Vulkan Layer Point-Light Performance Plan (Duskwood)

## Problem Statement

An area of Duskwood with multiple point lights exhibits poor performance on the stock x64 Vulkan layer (`src/vklayer/`), dropping to ~30 fps at times.

## Runtime Evidence (P0.2 captures, 2026-12-26)

Five launches of the x64 client at one parked view in the Duskwood test spot (`map=Azeroth`, 1920x1080, in-game shadow quality 0, `Preset=Quality`, `RenderProfile=0`, `Diagnostics=1`). Every world frame refreshed 14 lamps and 84 faces. Exact coordinates were not recorded. Logs, settings, DLLs and the toggle patch are in `out/point-light-baseline/` (gitignored, local only). The layer was built from `3f2a4ac1`. Reference DLL SHA-256 starts `89206cb8`, the DLL without lamp actors `9c44856a`.

The isolation runs use `GpuBudgetMs=0`, `ActorShadowCpuMs=0` and the fixed keys from P0.2. Each value is the median of seven complete 600-present windows after warm-up. GPU columns are ms per measured frame from `PACING gpu stages`.

| Run | p50 ms | p95 ms | World record CPU | Point shadows CPU | Lamp actors CPU | Actor faces merged per frame | GPU faces / actors / lighting | GPU all stages |
|---|---|---|---|---|---|---|---|---|
| Defaults (`1-defaults`) | 23.59 | 25.40 | 16.93 | 11.49 | 11.29 | 4.1 | 0.52 / 0.09 / 0.64 | 6.83 |
| On (`2-reference`) | 22.45 | 24.06 | 16.08 | 10.94 | 10.72 | 29.1 | 0.38 / 0.55 / 0.51 | 6.02 |
| On, repeat (`4-reference`) | 22.35 | 24.14 | 15.90 | 10.96 | 10.75 | 29.1 | 0.38 / 0.54 / 0.51 | 6.03 |
| Point shadows off (`2-reference`) | 10.95 | 12.31 | 4.37 | 0 | 0 | 0 | 0 / 0 / 0 | 4.45 |
| Off, repeat (`4-reference`) | 11.01 | 12.36 | 4.36 | 0 | 0 | 0 | 0 / 0 / 0 | 4.42 |
| No lamp actors (`3-no-lamp-actors`) | 11.26 | 12.58 | 4.65 | 0.21 | 0 | 0 | 0.39 / 0 / 0.49 | 5.36 |
| No lamp actors, repeat (`5-no-lamp-actors`) | 11.41 | 12.80 | 4.71 | 0.21 | 0 | 0 | 0.38 / 0 / 0.49 | 5.36 |

- **Lamp actors are the bottleneck.** Suppressing them cuts p50 by about 11 ms in both comparisons, close to their measured 10.7 ms of CPU time.
- **Everything else in point shadows is small.** Point shadows without lamp actors cost 0.3–0.4 ms of p50 over point shadows off, with 0.21 ms of CPU and about 0.9 ms of GPU time. This p50 difference is below the 1 ms noise limit.
- **The cost does not follow the number of merged faces.** Defaults merge 4.1 faces per frame and the isolation runs 29.1, yet lamp actor CPU time is about the same. This points at the work before drawing: finding the actors (`lampActorCasters`) and testing them against each lamp (`reach`). The step timings below confirm it.
- **Frames are CPU limited here.** Layer GPU time stays between 4.4 and 6.8 ms against 22–24 ms frames.
- **Spikes.** Steady windows with point shadows on have a max near 26 ms. Isolated 25–55 ms spikes occur in all three states, so point shadows do not explain them. Window p50 also drifts by 1–2 ms with world recording in every state.
- **Coverage.** `STATICSUN actors active` and `STATICSUN native owned=1` appear in the runs without lamp actors, so sun actors still rendered. `POINTSHADOW isolation lampactors=0` appears only there. No log reports `EFFECTS gpu timing is full`. The runs without lamp actors have some incompletely measured GPU frames (5–40 of 600 at the median).
- **Excluded.** The first window of each launch, the windows where the setting changed, and the end of `1-defaults` (a 1,178 ms stall, then p50 33.9 ms).

**Lamp actor steps (task 2.1, `6-lamp-actor-steps`).** One more launch with the isolation settings and the step timers, DLL SHA-256 `a3500353`. It again refreshed 14 lamps and merged 29.1 actor faces per frame. Values are medians of the seven windows ending at presents 2401–6001, in CPU ms per frame. p50 was 23.10 ms.

| Command visit | GPU-culled list | Root and axes reads | Lamp tests | Drawing and merges | Lamp actors total |
|---|---|---|---|---|---|
| 0.019 | 0.072 | **10.631** | 0.104 | 0.450 | 11.277 |

- **Root and axes reads are the slowest step**, at 94% of lamp actor CPU time. The steps add up to the total within 0.1%. P1A.2 therefore takes its batched read path (`NorthlightMappedRead::gather`).
- Each frame reads 1,386 draws, all with one instance, so one draw costs about 7.7 µs. The culled list has about 2,860 items per frame, and about 13,000 placed models are tested.
- The step time also includes building the draw list and lock waits. They are not timed separately.

**Decision: continue.** Point shadows show a repeatable frame-interval cost of about 11 ms, nearly all of it lamp actor CPU time. Phase 1A therefore runs before Phase 1, whose static face reuse can save only about 0.2 ms of CPU and 0.4 ms of GPU time in this view.

**Batched reads compared with the code before them (task 2.3, 2026-12-26).** Four launches with the isolation settings, alternating a build of `73d0d598` (before, DLL SHA-256 `9f459c1a`) and `08407550` (after, `0a1d6c03`). The two sources differ only by the P1A.2 change. Values are medians of the seven windows ending at presents 2401–6001, with the camera parked. CPU columns are ms per frame.

| Run | p50 ms | p95 ms | World record CPU | Point shadows CPU | Lamp actors CPU | Root and axes reads | Lamp tests | Drawing and merges | GPU faces / actors / lighting |
|---|---|---|---|---|---|---|---|---|---|
| Before (`7-before`) | 23.17 | 25.02 | 16.70 | 11.45 | 11.24 | 10.61 | 0.10 | 0.44 | 0.45 / 0.62 / 0.57 |
| After (`8-after`) | 13.18 | 14.68 | 6.59 | 2.08 | 1.88 | 1.31 | 0.09 | 0.39 | 0.38 / 0.53 / 0.48 |
| Before, repeat (`9-before`) | 18.95 | 20.08 | 13.07 | 8.37 | 8.17 | 7.60 | 0.10 | 0.40 | 0.35 / 0.52 / 0.46 |
| After, repeat (`10-after`) | 11.91 | 12.99 | 5.60 | 1.74 | 1.55 | 1.04 | 0.09 | 0.35 | 0.36 / 0.53 / 0.47 |

- **The saving repeats.** p50 falls by 10.0 and 7.0 ms, p95 by 10.3 and 7.1 ms. Root and axes reads fall by 88% and 86%, to about 1 µs per draw.
- **The pairs show different scenes.** The first has 14 lamps and 1,386 draws per frame, the second 13 lamps and 1,051 draws. Compare runs only within a pair. Actor faces merged per frame are about 29 in all four.
- **Visual checks.** The tester saw correct lamp shadows in the still scene of `7-before` and `8-after`. Moving actor, camera rotation and newly visible lamps looked correct in `8-after`, but were not repeated in `7-before`, so they have no side-by-side comparison.
- **GPU timing while moving.** In the windows of `8-after` with movement (presents 16201–21001), 195–600 of 600 GPU frames are incompletely measured. The cause is unknown. The parked windows used above have none.

**Decision: keep the batched reads. Skip Groups 3 to 5 and continue with tasks 6.1–6.4.** Lamp actors still cost 1.6–1.9 ms of CPU per frame. All other point shadow CPU time is about 0.2 ms, so static face reuse and one lighting pass can save little in this CPU-limited view. For 6.1, root and axes reads are still the largest step. Placement scans do not dominate, so placement origins need no index. For 6.2, drawing with merges costs 0.35–0.39 ms.

**Phase 3 changes compared (task 6.3, 2026-12-26).** Six launches with the isolation settings, in the order shown, with the camera parked. Three builds share the source of `79208c09`: without either Phase 3 change (DLL SHA-256 `310c5b67`), with the range check of 6.1 only (`dc452987`), and with 6.1 and the merge pipeline of 6.2 (`b7808980`, source of `aaa72ba7`). Values are medians of the seven windows ending at presents 2401–6001. CPU columns are ms per frame.

| Run | p50 ms | p95 ms | World record CPU | Point shadows CPU | Lamp actors CPU | Root and axes reads | Lamp tests | Drawing and merges | GPU faces / actors / lighting | Draws read per frame |
|---|---|---|---|---|---|---|---|---|---|---|
| Neither (`11-without-phase3`) | 11.90 | 13.36 | 5.70 | 1.80 | 1.61 | 1.05 | 0.094 | 0.381 | 0.36 / 0.58 / 0.51 | 1,051 |
| 6.1 (`12-range-only`) | 11.99 | 13.32 | 5.51 | 1.70 | 1.50 | 0.97 | 0.095 | 0.356 | 0.36 / 0.54 / 0.50 | 943 |
| 6.1 and 6.2 (`13-range-and-merge`) | 11.78 | 13.08 | 5.46 | 1.65 | 1.45 | 0.96 | 0.094 | 0.326 | 0.36 / 0.48 / 0.50 | 943 |
| Neither, repeat (`14-without-phase3`) | 11.90 | 13.39 | 5.54 | 1.70 | 1.49 | 0.94 | 0.094 | 0.366 | 0.35 / 0.54 / 0.51 | 943 |
| 6.1, repeat (`15-range-only`) | 11.95 | 13.32 | 5.45 | 1.66 | 1.46 | 0.93 | 0.096 | 0.357 | 0.36 / 0.54 / 0.50 | 943 |
| 6.1 and 6.2, repeat (`16-range-and-merge`) | 11.79 | 13.21 | 5.42 | 1.64 | 1.44 | 0.94 | 0.095 | 0.331 | 0.36 / 0.48 / 0.51 | 943 |

- **Matched view.** Every window has 13 lamps, 78 faces and about 29 merged actor faces per frame. Run 11 read 108 more draws per frame. That count is taken before the 6.1 check, so the scene differed. Do not compare run 11 with the others for 6.1.
- **6.1 shows no saving here.** Lamp tests stay at 0.094–0.096 ms. Among the three matched runs without 6.2, lamp actor CPU time is 1.49 ms without 6.1 and 1.50 and 1.46 ms with it, inside the spread between windows.
- **6.2 saves a little, twice.** Against 6.1 alone, drawing with merges falls by 0.030 and 0.026 ms of CPU, and GPU actor time by 0.068 and 0.059 ms (about 12%). The window ranges do not overlap. p50 falls by 0.21 and 0.16 ms, below the 1 ms noise limit, so no frame-time gain is claimed.
- **No regression.** p50, p95 and all-stage GPU time do not rise with 6.2. At most 5 of 600 GPU frames in any window used are incompletely measured, and no log reports `EFFECTS gpu timing is full`.
- **Visual checks.** The tester compared `11-without-phase3` with `13-range-and-merge` and saw the same lamp shadows. Both were launched again for this (`11-without-phase3-203743`, `13-range-and-merge-203859`). The checks asked for were still scene, moving character, camera turn and newly visible lamps. Lamp and actor face counts change between windows in both logs, so the view did change.
- **GPU timing while moving.** Those two launches have up to 546 of 600 GPU frames incompletely measured, with and without the Phase 3 changes, as in `8-after`.

**Verdicts by the plan's rule.** 6.1: inconclusive, code left in place. 6.2: keep.

## Candidate costs in `src/vklayer/`

1. **Default scheduling makes every ready lamp due each frame** (`point_shadow_cubes.inl:243–287`). A cube stores shadow depths in six directions around the light.
   - `slot.schedule.due(now, light, generation, 0, false, config.refreshMs)` passes `replayCount = 0` and default `PointShadowRefreshMs = 0` (`src/core/quality_settings.h:21`). `RefreshSchedule::period(0, 0)` returns `0`, so `due()` is **always true**.
   - At the default six faces, each scheduled lamp records six passes and twelve buffer updates, even if nothing moved. A missing caster set or a hold can prevent work.
   - `duration::zero()` supplies no prior directional time. The 3 ms default deadline still advances during selection (`shadow_refresh_budget.h:11–18`). `holdDecision` can defer a compatible refresh. Area and replay inputs remain zero, and recording starts after selection.
   - Unlike D3D9 (`src/world/world_point_rendering.inl`), `vklayer` has no static-face cache (`point_shadow_cubes.inl:7`), so static casters are re-rasterized every frame.

2. **Lamp actors can add CPU work and up to 96 render passes** (`src/vklayer/lamp_actor_shadow.inl`).
   - The layer calls `drawLampActors` only for nonempty refresh work. Actor settings, device resources, frame inputs and coverage can still prevent any draws (`lamp_actor_shadow.inl:129–143`).
   - Sun and lamp selection both traverse `visitActorCommands`. Sun selection reads indirect commands for detail splitting (`actor_shadow_selection.inl:134–146`). Lamp discovery also reconstructs GPU-culled draws under `objectLock`, scanning up to 8,192 items per distinct argument/count buffer pair (`culled_draws.inl:11–16`).
   - `reach` checks each lamp against actor instances. `placed()` may scan the placed models for each root, rejecting distant origins before comparing orientation.
   - `addDirect` (`lamp_actor_shadow.inl:28–47`) reads each instance's bone index and then its 48-byte palette twice (`paletteRoot`, `paletteAxes`), straight from the client's mapped buffers. The comment above `noteDraw` in `vk_layer_northlight.cpp` calls these device-local, host-visible rows slow to read from the CPU. The first Duskwood refresh had 738 GPU-culled draws. This is the main suspect, not a measured result. `culled_draws.inl` and `receiver_marks.inl` already avoid such reads with `NorthlightMappedRead::copy` and `gather` (`src/core/replay_mapped_read.h`).
   - Each admitted face can need actor projection followed by a merge that keeps the nearest depth. The merge uses the host draw path, including cache lookups under `hostLock`.

3. **Per-light recording overhead** (`point_shadow_cubes.inl:358–402`).
   - Each prepared light with a usable cube, positive gain and nonempty screen rectangle records a separate lighting pass.
   - When the constant rows change, `hostRecordRows` orders the buffer update between earlier reads and later shader reads. Identical uploads can be reused (`hostRecordRows`).
   - Each pass loads and stores the half-resolution lighting target. The broad `ALL_COMMANDS` dependency constrains scheduling (`effect_host.inl:116`). Measure its impact before attributing GPU stalls to it.
   - Empty static geometry never reaches this path. `static_sun_far.inl:19–21` rejects zero triangles and `point_shadow_cubes.inl:257–259` requires a nonempty upload. A second empty-cube check would save no draws.

4. **`GpuBudgetMs` level 3 cannot relieve point-light cost** (`src/core/gpu_budget.h`, `src/vklayer/shared_quality.h`):
   - The reported level 3 reduces fog steps and disables fog volume history. The lamp shader still follows `settings.shadow.soft`. The controller lacks a GPU-bound check (`gpuBudgetFrame` in `effect_host.inl`), so changing shadow quality could visibly degrade CPU-limited scenes.

---

## Implementation Plan

### Phase 0: Measure & Isolate `elsewhere` (Do First)

| Step | Change | Files | Goal |
|---|---|---|---|
| **P0.1** | Time `injectWorld` (merged flush and inline reinjection) as `WorldPassRecord`. Report `PointShadowCpu` inside it and `LampActorsCpu` inside point work. Include shared discovery separately once if moved. Append timings and residual to `PACING spike` and `PACING summary`. Subtract only the outer elapsed time once, clamp residuals at zero and flag overlap or scopes spanning presents. | `src/vklayer/{frame_pacing.h,vklayer_device_state.inl,vk_layer_northlight.cpp,point_shadow_cubes.inl,lamp_actor_shadow.inl,effect_host.inl}`, `tests/vklayer_logic.cpp`, `docs/x64-vulkan-layer.md` | Test nesting, summary reset, overlap and diagnostics off. Compare individual spikes and window means separately. The residual estimates unexplained wall time. Component means cannot partition p50. |
| **P0.2** | With `Diagnostics=1`, capture defaults separately. For matched isolation runs set `GpuBudgetMs=0`, `ActorShadowCpuMs=0`, enable the layer shadow provider (`ShadowProvider` nonzero with Shadows available), keep `ShadowStrength > 0`, set the stock client’s in-game shadow quality to `0` so `STATICSUN` owns shadows (`docs/x64-vulkan-layer.md:261–262`), set `ActorShadows=1` before launch (`docs/x64-vulkan-layer.md:64`) and verify active sun and lamp actor coverage in the reference. Keep `LocalLights`, `WorldShadows`, `ActorShadows` and a nonzero shadow limit fixed on. Compare point shadows on, off, then on with only lamp actor discovery and merges suppressed by a temporary local compile-time toggle in `lamp_actor_shadow.inl` (built into a separate isolation DLL before launch so it avoids `tests/test_vklayer_switches.py`’s allow-list and requires no `build_vulkan_layer.py` CLI flag). Log the toggle state and verify sun actors still render. | `lamp_actor_shadow.inl`, Duskwood live capture | Estimate frame interval and spike changes for all point shadows and for lamp actors separately. Remove the toggle after the captures. Reapply it for one repeat of the three-way comparison after Phase 2, which decides whether Phase 3 runs, then remove it again before any further validation. |

### Phase 1A: Cut the CPU cost of finding lamp actors (Before Phase 1)

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P1A.1** | **Time the steps inside `LampActorsCpu`.** Report separately: the command visit (`visitActorCommands`), the GPU-culled list read (`culledOnGpu`, `readCulledDraws`), root and axes reads (`addDirect`, `readIndirect`), the lamp tests (`limitRadius`, `reach`, `admit`) and drawing with merges. Count draws, instances, culled items read and placed models tested per window. Put them on a new `PACING lamp actors` line and leave existing lines unchanged. Accumulate root reads per call to `lampActorCasters` so the timers do not add a clock read per draw. | `src/vklayer/{frame_pacing.h,lamp_actor_shadow.inl}`, `tests/vklayer_logic.cpp`, `docs/x64-vulkan-layer.md` | The steps add up to `LampActorsCpu` within 5% in a Duskwood capture, which names the slowest step. |
| **P1A.2** | **Fix the slowest measured step.** If root reads dominate, collect the bone indices of all draws, copy them with `NorthlightMappedRead::gather`, then gather each palette once and compute root and axes from the cached copy. Keep the bounds checks of `actorBinding`, the skip of draws with unreadable roots, the order of draws and the `objectLock` rules. If the culled list dominates, cut the number of items read without missing a wanted draw. If the lamp tests dominate, bring P3.1 forward. If another step dominates, stop and re-plan. | `lamp_actor_shadow.inl`, `actor_selection.h`, `actor_shadow_selection.inl` or `culled_draws.inl` as measured, `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Identical casters, face masks and images. Measure how much of the 10.7 ms remains. |

After P1A.2, repeat the Duskwood comparison. Then decide whether Phases 1 to 3 are still worth their complexity, using the remaining lamp actor, static face and lighting costs.

### Phase 1: Reduce redundant face rebuilds and actor scans

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P1.1** | **Reuse unchanged static faces.** Split lamp discovery from drawing first. Compute actor coverage for all selected ready lamps before testing `work.empty()`. For each face touched now or previously, redraw the static base before merging current actors. Restore departed, disabled or excluded actors even when no new merges occur. Retain the 48-face merge limit and priority. | `point_shadow_cubes_state.h`, `point_shadow_cubes.inl`, `lamp_actor_shadow.inl`, `vklayer_device_state.inl`, `vk_layer_northlight.cpp`, `effect_host.inl`, `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py`, `tests/vklayer_gpu.cpp` | After warm-up on a single queue with no conflicting recordings, an unchanged static lamp records zero face passes with the point-shadow settings of all three presets, and a lamp with a moving actor records only the faces the actor touches now or touched before. Test arrival, movement, departure, actor disable, admission overflow and partial refresh. |
| **P1.2** | **Share common actor inputs.** Scope a lazily collected immutable command cache to one world pass in `drawWorldEffects` (`actor_shadow_draw.inl`, since `ActorCommand` holds per-pass `const ReplayOp*` pointers) and share it between `drawSunActors` and `drawLampActors` when both use the same journal and variants. Keep independent sun selection, lamp replay and lamp-specific `readCulledDraws` grouping. Preserve direct and indirect draw order, lifetime and fallback paths. Skip discovery only when no eligible lamps exist or actor drawing is disabled. Always restore dirty faces. | `vk_layer_northlight.cpp`, `static_sun.inl`, `point_shadow_cubes.inl`, `lamp_actor_shadow.inl`, `actor_shadow_draw.inl`, `actor_shadow_selection.inl`, `culled_draws.inl`, `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Compare visits and scans per buffer group. Test sun-only, lamp-only, both and neither, including unreadable inputs. |
| **P1.3** | **Account for refresh cost.** Time directional shadow map recording (`drawStaticSun` in `vk_layer_northlight.cpp`) and pass that duration into `drawPointShadows` to charge it once at budget start. Estimate pending costs from the previous completed pass’s CPU time per recorded face, separately for static and actor work, and apply the accumulated estimate only for eligible `holdDecision` checks—either via a backend-neutral shift/debit helper on `NorthlightShadowRefreshBudget` (`src/shadows/shadow_refresh_budget.h`, keeping D3D9/x86 unchanged) or by constructing a shifted `NorthlightShadowRefreshBudget` from `directional + elapsedSelection + pendingEstimate` without double-counting selection time. Count eligible lamp actor draws once per world pass after radius filtering and before lamp expansion. Use that count and projected/target areas only for optional `HoldInput` decisions. Keep `due()` replay count zero to avoid introducing the 33 ms period at 256 draws (`RefreshSchedule::period` in `point_light_shadow.h`). | `point_shadow_cubes.inl`, `point_shadow_cubes_state.h`, `vk_layer_northlight.cpp`, `static_sun.inl`, `src/shadows/shadow_refresh_budget.h` (if extended), `tests/vklayer_logic.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Test disabled and exhausted budgets, first sample without estimates, bounded holds and a moving actor crossing faces at 255 and 256 draws. Compare estimates against measured costs. |

Prefer the existing cube image when it is safe to overwrite. Track content by physical cube and generation. Track confirmed static and actor content per face, separate from scheduling. Invalidate on map, slot/source, light pose or range, `attachedInner`, caster generation or resource changes. `NorthlightPointShadow::matchingFaces` already derives the reusable face mask. A schedule commit at recording time cannot prove GPU execution, so confirm content at submit using the ripple submission hooks (`recording`, `generation` and `tideglassRipplesOnSubmit` in `tideglass_ripples.inl`):

- Recorded faces become current only once the command buffer that wrote them was submitted successfully. Call the confirmation beside `tideglassRipplesOnSubmit`, for `QueueSubmit` and `submit2` (`QueueSubmit2`/`QueueSubmit2KHR`). If another write to the same cube was submitted after this one was recorded, or the submit failed, mark the cube invalid. Keep each recording’s write list until reset or release, including after a successful submit. Process every occurrence in submission order across batches. The `hasCommand` predicate alone loses order and repeats (`vk_layer_northlight.cpp:6024–6027`). Invalidate uncertain results before further reuse.
- Reserve reads and writes under the same lock before recording. If another recording can still write the cube or a rewrite would overwrite a reserved read, use a separate cube and build all six faces there. Bind that version throughout the recording, including the lighting descriptors in P2.1. A later pass in the same recording may use its earlier writes. Count forced redraws and peak storage in P0.1 diagnostics.
- Prove before recording that only one queue can execute the world work (check the queues created for the command pool’s family). `WorldQueueWatch::shared()` only describes submissions seen so far. `hostObserveWorldQueue` learns of a second queue at submit (`effect_host.inl:1121–1131`). If multiple queues are possible, use isolated storage per recording and redraw all faces unless explicit synchronization orders every conflicting read and write across queues. Include shared depth and upload resources. A full redraw alone provides no ordering.
- Drop a command buffer’s read and write reservations when it is begun again, reset, freed or its pool is reset or destroyed. Wire this beside `hostResetStaticMirrorPins` in `BeginCommandBuffer`, `ResetCommandBuffer` and `ResetCommandPool`, and in `releaseWaterCommands` for `FreeCommandBuffers` and `DestroyCommandPool`. `ResetCommandPool` visits its command buffers only when one of three feature flags is set, so add a flag for these reservations to that condition. Clear the state in `hostDeviceGone`.

Keep a reader’s version intact until it can no longer execute. For single-use recordings on one queue, release the reservation after successful submission only when the face pass dependencies in `pointCubesCreate` order the next rewrite after sampling. For repeatable writers, use private storage and rebuild all faces on every execution so replay cannot overwrite another recording’s inputs. Keep repeatable readers pinned through reset or release. In all cases retain resources until GPU use ends.

`HostFrame::sets` and `HostFrame::framebuffers` cache raw `VkImageView` handles until `hostFreeFrame`. If the cube image is ever recreated on a live device, retire the old image and views until device teardown (“Defer in-use frees” in `.agents/docs/vulkan-layer-rules.md`).

Extend the existing GPU tests: add reordered lamp frames, several command buffers and a changed target size to `tests/vklayer_gpu.cpp` (its target is a fixed `320×180`), and the lamp cases to `tests/vklayer_lamp_shadow_gpu.py`, which `tests/test_vklayer_gpu_lighting.py` runs. Device recreation (`NORTHLIGHT_TEST_RECREATE_DEVICE`) and recorded but dropped frames (`!` in `NORTHLIGHT_TEST_ACTOR_PATH`) already have modes. Add a separate test program only if this proves unworkable. Record writes A and B, submit B and then A, and verify that the next recorded frame matches an uncached run. Test failed preparation, abandoned recordings, reassignment, a second queue and device recreation, also with `NORTHLIGHT_TEST_HOST_POOL_SETS=32`. Never sample incomplete faces. Submit A, B, then A again without re-recording A, and verify the next B against an uncached run. Cover multiple writers in one submission. Record two readers of A, reassign the slot to B and submit B first. Compare both delayed readers with the original A image. Test the first handoff to a second queue while the first still has pending work, with synchronization validation enabled.

Build all six faces immediately for every newly ready or invalidated lamp. A cold-cube cap would leave first-frame shadows missing (the `burst_first` case in `tests/vklayer_lamp_shadow_gpu.py`). Apply static skipping whenever `PointShadowFacesPerFrame` is 6, at every `PointShadowRefreshMs`: the Quality preset uses 0 ms, Balanced 33 ms and Performance 66 ms (`src/core/quality_settings.h`). At a nonzero interval, a lamp whose turn has come records no faces if its static content is valid and no actor touches it now or touched it before. Commit its schedule as usual. Preserve both settings’ scheduling, including the six-then-one sequence (the `cycle_log` assertion in `tests/test_vklayer_gpu_lighting.py`). At a nonzero interval or fewer than six faces per frame, apply actor updates to scheduled faces and keep other faces’ prior state until their turn. Test changes of mode. At default settings update all current and previously touched actor faces each frame, except when a bounded `holdDecision` hold defers an active moving-actor refresh for one due frame on a complete compatible cube (`shadow_refresh_budget.h:5–6`). At a nonzero interval or fewer than six faces per frame, require the same updates on each face’s scheduled turn. Clear prior actor content immediately on disable or invalidation and restore departed actors without holding. Holds require compatible complete content and six-face mode, and cannot postpone invalidation, disable, departed-actor restoration or static-base rebuilds.

### Phase 2: Batch point shadow lighting into one render pass

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P2.1** | **Batch the subtract draws.** Prepare all eligible lights before beginning one pass. Upload 14 rows (224 bytes) per light to a dynamic uniform buffer, which lets each draw select its constants by an aligned byte offset. Align stride to the device limit. Persist `minUniformBufferOffsetAlignment`, `maxUniformBufferRange` and `maxDescriptorSetUniformBuffersDynamic` on `Device` in `CreateDevice` (`vk_layer_northlight.cpp`, beside `terrainAlign`). Because `hostAddPool` (`effect_host.inl:45–46`) provisions no `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` descriptors and binding 1 (`LocalCube`) varies per light (`point_shadow_cubes.inl:385`), allocate per-`(HostFrame, cubeView)` dynamic-UBO descriptor sets from a dedicated `PointShadowCubes` pool (or extend `hostAddPool` with `UNIFORM_BUFFER_DYNAMIC`), one per live cube view and `HostFrame`, and keep `NORTHLIGHT_TEST_HOST_POOL_SETS=32` passing. Preserve light order, all six statically bound `LocalLighting` samplers (`LocalDepth` 0, `LocalCube` 1, `LocalWater` 2, `LocalNormals` 3, `LocalBaseline` 4, `BumpMaterial` 5, keeping `LocalWater` and `BumpMaterial` bound to `lighting.zero->view` per `point_shadow_cubes.inl:383` and `scripts/build_vulkan_layer.py:779–780`), soft/hard selection, per-light screen rectangles, target load/store and additive RGB-only blending. Skip an empty batch. | `point_shadow_cubes.inl`, `point_shadow_cubes_state.h`, `vklayer_device_state.inl`, `effect_host.inl`, `vk_layer_northlight.cpp`, `tests/vklayer_lamp_shadow_gpu.py`, `tests/vklayer_gpu.cpp` | For N eligible lights, verify one pass instead of N and count actual uploads, barriers and locks. Compare measured lighting time against the exploratory <0.25 ms target. |


For both lighting and actor merges, keep pipelines and layouts with the device’s point cubes. Keep descriptors, buffer slices and target framebuffers valid for each recording through GPU completion. Retire them safely on target replacement and device teardown. Check device limits, pool capacity and upload size before recording. On failure use the existing path for the whole batch. Order previous reads before buffer writes, transfers before shader reads, face writes before sampling, and lighting writes before composite or debug reads. Preserve the lighting target’s previous contents. Verify shader bindings against the compiled variants before changing layouts. Test overlapping lamps, hard and soft shadows, exhausted pools, resize and reordered recordings against the original images with synchronization validation enabled.

Keep configured shadow softness, distance and lamp count at every budget level. Defer adaptive quality reduction to a separate experiment with its own visual acceptance criteria.

### Phase 3: Tighten Remaining Lamp-Actor Overhead (Only If Still Measurable After Phases 1–2)

| Step | Change | Files | Expected Impact |
|---|---|---|---|
| **P3.1** | **Filter whole bodies.** Reject a draw only if every instance’s expanded body misses all relevant lamp bounds (including `FaceContentSphereMargin = 1.01f` from `src/lights/point_light_shadow.h` so boundary casters match `staticCasterFaces`). Preserve unlimited radius and all line-of-sight centres. If placement scans dominate, index placement origins and retain the exact distance and axes tests. | `lamp_actor_casters.h`, `lamp_actor_shadow.inl`, `tideglass_static_mirror_state.h` and `catalogue_point_shadow.inl` (if indexing `placedModels`), `tests/test_lamp_actor_casters.cpp`, `tests/vklayer_lamp_shadow_gpu.py` | Require identical face masks and placement exclusions for boundary, multi-instance and zoomed-out watched actors. Measure CPU savings. |
| **P3.2** | **Specialize actor merges if profiling warrants it.** Prepare a dedicated pipeline and aligned dynamic uniform buffer in `PointShadowCubes`. Narrow `lamp_actor_merge.frag`’s `Regs` block from `vec4 c[256]` to `vec4 c[1]` (remaining compatible with the 4,096-byte host fallback UBO) or bind a 4,096-byte descriptor range with trailing buffer padding so `dynamicOffset + range <= bufferSize` passes validation. Preserve per-face projection, depth reuse ordering and minimum-depth blending. Destroy all new Vulkan objects in `hostDeviceGone` (`effect_host.inl`) and apply Phase 2 resource and fallback rules. | `lamp_actor_shadow.inl`, `lamp_actor_merge.frag`, `point_shadow_cubes_state.h`, `vklayer_device_state.inl`, `effect_host.inl` | Compare merged faces and images, preparation time, locks and GPU time against the host path. |

---

## Verification & Guardrails

- **Build and test** the x64 Vulkan layer per `docs/development.md` and `docs/x64-vulkan-layer.md` outside the Windows sandbox. Follow `.agents/docs/testing-rules.md`. For bug fixes confirm the regression test fails first. Run targeted cases first, each new or previously failing GPU test alone. Extending an existing GPU script needs no registration. Register any new test file in `tests/suites.json` (a new Vulkan GPU test in both `vklayer` and `gpu_vulkan`) and refresh discovery with `python scripts/run_tests.py --agent --update-discovery`. Then run the affected suites. Run the full suite once, after the last phase that is built, as its own final validation step.
  - `python scripts/run_tests.py --agent --suite source --strict`
  - `python scripts/run_tests.py --agent --suite vklayer --strict`
  - Set `VKLAYER_GPU_VALIDATION=<folder>` for affected GPU runs. Require clean validation and synchronization logs and evidence the changed paths ran. Use `--require client` for client-dependent tests. Skipped or stale results cannot establish acceptance.
- **Line endings**: Check `git diff HEAD --stat` vs `git diff HEAD --ignore-space-at-eol --stat` after every edit.
- **Duskwood A/B**. Follow `.agents/docs/live-client-testing.md`. Before launch enable `Diagnostics=1`. Record the build hash, settings including `RenderProfile`, resolution, location, camera and visible lamp count. Archive each log before relaunch. Alternate baseline and candidate at the same stationary view after warm-up for equal numbers of complete 600-present windows. Repeat any single comparison below about 1 ms. Use renderer intervals, not Lua FPS. Inspect capped log extracts after each phase.
  - `PACING` `p50`, `p95`, `p99`, `max`, spike count, `WorldPassRecord`, `PointShadowCpu`, `LampActorsCpu`, and `elsewhere`.
  - In P0.1, add separate diagnostics for actual recorded faces, slots, actor merges and skipped work over each window. Preserve the `POINTSHADOW refresh` and `EFFECTS gpu ms per pass` lines verbatim. `scripts/benchmark_gameplay.py`, `tests/test_gameplay_benchmark.py`, `tests/test_vklayer_gpu.py`, `tests/test_vklayer_gpu_lighting.py` and `tests/vklayer_tideglass_gpu.py` parse them. Keep `HostTimer::Stages` (`vklayer_device_state.inl`) at `128`. The query pool and harvest buffer size themselves from it, and `EFFECTS gpu timing is full` must stay out of the Duskwood log. Emit the new per-window GPU stage diagnostics on a separate log line: for faces, actors, lighting and all timed layer stages, report the duration of the union of timestamp intervals for each metric divided by all completely measured frames in the same window, counting skipped stages as zero, reporting invocation counts and flagging missing or incomplete frames separately. Tag each `HostTimer` query slot (`vklayer_device_state.inl`) with its recording generation and originating frame/window. Attribute results there during `hostHarvest` (`effect_host.inl`) even when read later across `hostBeginFrame`/`hostStageBegin` (`effect_host.inl`). Close a window only after outstanding results resolve or are explicitly marked incomplete. Test intermittent stages, overlapping intervals, delayed reads across 600 presents, overflow, abandoned recordings and missing samples. Keep these diagnostics independent of live budget inputs.
  - Separately check moving actors, camera rotation, newly visible lamps and static scenes against the baseline. Require identical shadow coverage and softness with no stale or missing shadows. Update `docs/x64-vulkan-layer.md` as timing and rendering behavior change.

After Phase 0 proceed only on costs that recur in matched captures. If neither recording nor GPU time shows a repeatable point-shadow cost affecting frame intervals, stop and report the remaining spikes. After each phase keep changes only with verified visual parity, a repeatable improvement in the targeted metric and no repeatable frame-time regression. Report inconclusive results separately. Run Phase 3 only if the repeated lamp-actor comparison after Phase 2 (P0.2) still shows a repeatable actor cost.

## Tasks

### Group 1 — Measure point-light cost

- *Depends on* nothing
- *Try it* launch the x64 client with `Diagnostics=1`, stand near the Duskwood lamps and read the new `PACING` and per-window lines in `northlight.vulkan.log`

- [x] **1.1 Time world recording, point shadows and lamp actors on the CPU** — P0.1 (`WorldPassRecord`, `PointShadowCpu`, `LampActorsCpu`, residual in `PACING spike` and `PACING summary`)
  - *Done when* `tests/vklayer_logic.cpp` covers nesting, summary reset, overlap, scopes spanning presents and diagnostics off, the `vklayer` suite passes, and `docs/x64-vulkan-layer.md` describes the new fields
  - *Commit* `Report world recording and point shadow CPU time in Vulkan layer pacing logs`
- [x] **1.2 Count recorded and skipped point shadow work per window** — Verification & Guardrails, Duskwood A/B, P0.1 diagnostics (faces, slots, actor merges, skipped work)
  - *Done when* the log shows the counts for each 600-present window, `POINTSHADOW refresh` and `EFFECTS gpu ms per pass` are unchanged, and the tests that parse them pass
  - *Commit* `Log recorded and skipped point shadow work per pacing window`
- [x] **1.3 Report per-window GPU stage time on its own log line** — Verification & Guardrails, Duskwood A/B, P0.1 diagnostics (union of timestamp intervals, query slots tagged by recording and window)
  - *Done when* tests cover intermittent stages, overlapping intervals, delayed reads across 600 presents, overflow, abandoned recordings and missing samples, `HostTimer::Stages` is still `128`, and live budget inputs are unaffected
  - *Commit* `Log per-window GPU time for point shadow stages in the Vulkan layer`
- [x] **1.4 Capture the Duskwood baseline and isolation runs** — P0.2 first capture, plus the gate in the last paragraph of Verification & Guardrails
  - *Done when* the defaults capture and the matched three-way comparison (point shadows on, off, on without lamp actors) are archived, their results replace the unverified samples in Runtime Evidence, the temporary toggle is gone from `lamp_actor_shadow.inl`, and the go or stop decision is recorded. Stop the plan here if no point-shadow cost repeats
  - *Commit* `Record the Duskwood point light performance baseline`

### Group 2 — Cut the CPU cost of finding lamp actors

- *Depends on* Group 1
- *Try it* stand at the Duskwood test spot with `Diagnostics=1` and compare `lamp actors` in `PACING summary` with the 10.7 ms baseline

- [x] **2.1 Time the steps inside lamp actor work** — P1A.1
  - *Done when* `tests/vklayer_logic.cpp` covers the new timers and counts, including diagnostics off, the `vklayer` suite passes, `docs/x64-vulkan-layer.md` describes the new line, and a Duskwood capture recorded in Runtime Evidence names the slowest step
  - *Commit* `Log the steps of lamp actor shadow work in the Vulkan layer`
- [x] **2.2 Fix the slowest step of finding lamp actors** — P1A.2
  - *Done when* the lamp cases in `tests/vklayer_lamp_shadow_gpu.py` give the same images and face counts as before, unreadable and multi-instance draws are covered, and the affected suites pass
  - *Commit* name the step that was fixed, for example `Read lamp actor positions in one batch in the Vulkan layer`
- [x] **2.3 Compare with the baseline in Duskwood and decide what follows** — Verification & Guardrails, Duskwood A/B, and the last paragraph of Phase 1A
  - *Done when* matched captures and the visual checks are recorded, the change is kept or reverted by the plan's rule, and the decision to run, shrink or stop Groups 3 to 6 is written down
  - *Commit* `Record the lamp actor CPU savings in Duskwood`

### Group 3 — Stop redrawing unchanged shadow faces

- *Depends on* Group 2, and its decision to continue

- [ ] **3.1 Separate lamp actor discovery from drawing** — P1.1, first part (coverage for all selected ready lamps computed before testing `work.empty()`)
  - *Done when* the lamp cases in `tests/vklayer_lamp_shadow_gpu.py` give the same images and face counts as before
  - *Commit* `Separate lamp actor discovery from drawing in the Vulkan layer`
- [ ] **3.2 Track confirmed face content through submission** — P1.1, content tracking and the submit, repeat-submit and reservation-release rules below the Phase 1 table. Faces are still redrawn as today
  - *Done when* `tests/vklayer_logic.cpp` covers failed submits, B submitted before A, A submitted again without re-recording, several writers in one submission, and begin, reset, free, pool and device teardown
  - *Commit* `Track submitted point shadow faces in the Vulkan layer`
- [ ] **3.3 Give conflicting recordings their own cube** — P1.1, read and write reservations, multi-queue isolation, reader lifetime and image retirement below the Phase 1 table
  - *Done when* the reordered, delayed-reader, abandoned-recording, failed-preparation, reassignment, second-queue and device-recreation GPU cases match uncached runs, also with `NORTHLIGHT_TEST_HOST_POOL_SETS=32` and with clean synchronization validation, and diagnostics report forced redraws and peak storage
  - *Commit* `Isolate point shadow cubes between conflicting Vulkan recordings`
- [ ] **3.4 Skip unchanged faces and restore the ones actors leave** — P1.1, static reuse, actor restoration, hold limits and refresh-mode rules
  - *Done when* after warm-up an unchanged static lamp records zero face passes with the point-shadow settings of all three presets, a moving actor records only the faces it touches or touched before, and the arrival, movement, departure, disable, admission overflow, partial refresh and mode change cases pass along with `burst_first` and `cycle_log`
  - *Commit* `Reuse unchanged point shadow faces in the Vulkan layer`

### Group 4 — Cut CPU work for lamp actors

- *Depends on* Group 3

- [ ] **4.1 Share one actor command cache between sun and lamp shadows** — P1.2
  - *Done when* sun-only, lamp-only, both, neither and unreadable-input cases pass, dirty faces are always restored, and visits and scans per buffer group are compared before and after
  - *Commit* `Share actor commands between sun and lamp shadows in the Vulkan layer`
- [ ] **4.2 Charge directional time and estimated pending work to the refresh budget** — P1.3, directional duration and per-face cost estimates
  - *Done when* disabled budget, exhausted budget and first-sample cases pass, directional and selection time are each counted once, estimates are compared with measured costs, and D3D9 and x86 behavior is unchanged
  - *Commit* `Charge sun shadow and pending face costs to the point shadow budget`
- [ ] **4.3 Use lamp actor draw counts and areas in hold decisions** — P1.3, optional `HoldInput` values
  - *Done when* bounded holds and a moving actor crossing faces at 255 and 256 draws pass, and `due()` still receives a replay count of zero
  - *Commit* `Use lamp actor counts and screen areas in point shadow holds`
- [ ] **4.4 Compare Phase 1 with the baseline in Duskwood** — Verification & Guardrails, Duskwood A/B after Phase 1
  - *Done when* matched captures and the moving actor, camera rotation, newly visible lamp and static scene checks are recorded, and each Phase 1 change is kept, reverted or marked inconclusive by the plan's rule
  - *Commit* `Record Phase 1 point light results in Duskwood`

### Group 5 — Draw all lamp lighting in one pass

- *Depends on* Groups 3 and 4

- [ ] **5.1 Batch point shadow lighting into one render pass** — P2.1 and the resource, ordering and fallback rules below the Phase 2 table
  - *Done when* N eligible lights record one lighting pass instead of N, and overlapping lamps, hard and soft shadows, exhausted pools, resize and reordered recordings match the original images with clean synchronization validation and with `NORTHLIGHT_TEST_HOST_POOL_SETS=32`
  - *Commit* `Batch point shadow lighting into one Vulkan render pass`
- [ ] **5.2 Compare Phase 2 in Duskwood and decide on Phase 3** — Verification & Guardrails, Duskwood A/B after Phase 2, plus the P0.2 repeat of the three-way comparison
  - *Done when* lighting time is compared with the <0.25 ms target, visual checks are recorded, the temporary toggle is removed again, and the decision to run or skip 6.1–6.3 is written down
  - *Commit* `Record Phase 2 point light results and the Phase 3 decision`

### Group 6 — Reduce remaining lamp actor cost and validate

- *Depends on* Group 5. Its decision in 5.2 controls 6.1–6.3. Task 6.4 always runs

- [x] **6.1 Skip actors that no lamp can reach** — P3.1, only if 5.2 still shows a repeatable actor cost. Index placement origins only if placement scans dominate
  - *Done when* face masks and placement exclusions are identical for boundary, multi-instance and zoomed-out watched actors, and the CPU saving is measured
  - *Commit* `Skip actors outside every lamp's range in the Vulkan layer`
- [x] **6.2 Give lamp actor merges a dedicated pipeline** — P3.2, only if profiling supports it, with the Phase 2 resource and fallback rules
  - *Done when* merged faces and images match the host path, preparation time, locks and GPU time are compared with it, validation is clean, and `hostDeviceGone` destroys the new objects
  - *Commit* `Use a dedicated pipeline for lamp actor shadow merges`
- [x] **6.3 Compare Phase 3 in Duskwood** — Verification & Guardrails, Duskwood A/B after Phase 3, only if 6.1 or 6.2 ran
  - *Done when* matched captures and visual checks are recorded, and each Phase 3 change is kept, reverted or marked inconclusive by the plan's rule
  - *Commit* `Record Phase 3 point light results in Duskwood`
- [x] **6.4 Run the full suite once as final validation** — Verification & Guardrails, Build and test. Ask the user before starting the long `gpu` suite
  - *Done when* the `source` and `vklayer` suites pass with `--strict`, and the full suite passes or the user's decision to skip it is recorded
  - *Commit* none, unless a failure needs a fix
