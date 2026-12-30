# Tideglass moving shorelines

## Cross-renderer integration, December 30, 2026

[The original Vulkan layer change](https://github.com/aphelion105/northlight/pull/169) supplied the wet edge, the dry sheet and the fixed-time GPU scenes. [PR #183](https://github.com/aphelion105/northlight/pull/183) extends the effect to all five renderer configurations in the December 30 refresh of [0.4.1](https://github.com/aphelion105/northlight/releases/tag/v0.4.1).

| Renderer | Implementation | Regression coverage |
| --- | --- | --- |
| D3D9 x86 and x64 | Cooperative core, bounded field and RGB blend after liquid lighting. Optional frame data keeps older host layouts valid. | `test_tideglass_puddles_gpu.py` runs the built core on D3D9, DXVK and DXVK 2, including startup and ABI checks. |
| D3D11 | Replay opaque terrain into a private depth target only near a valid shore. Compare final depth per sample before blending. | `d3d11_contact_gpu --shoreline` checks the field and the 1× and 4× MSAA paths. |
| Vulkan layer | Match terrain, actor and effect masks to the current viewport. Prepare both passes before drawing. Use the same time for water, contact shadows, dry sand and puddles. | `test_vklayer_gpu_water.py` covers the crest, ebb, drain, wet/dry join, blocked terrain, feet, low docks, fog, rain, indoor pools and setup failure. |
| Native Vulkan | Build the field on the GPU. Use the terrain stencil and matching depth for the two liquid routes. | `test_linked_frame_contract.py` checks recording, fallback, wrapped receivers and the once-per-frame dry pass. `test_vulkan_native_water_gpu.py` exercises the production shader in 19 shoreline scenes. The linked client was built against engine `dc9d0a52`. |

The [shared shader](../../src/water/tideglass_shore_swash.hlsli) and [field builder](../../src/water/tideglass_shore_field.h) now live outside the Vulkan layer. The D3D9 shader has its own generated binary and dependency hashes. `ShoreWaves=0` or `WaveStrength=0` disables the new effect. The historical Vulkan-only constraint and original checklist below describe the first implementation. The cross-renderer checks above replace the requirement to leave the D3D binaries byte-identical.

The integration checks use isolated scenes on a GeForce RTX 4090. A live tour of beaches, canals and wading characters is still a separate visual check. The original checklist records the contributor's status.

## Original Vulkan goal
Replace the static water-to-beach intersection line in the Vulkan Tideglass pipeline (`src/vklayer/`) with a continuously animated shoreline that:
1. **Ebbs inward** past WoW's static waterline during wave troughs (Part 1 — wet side, inside `water_ps.hlsl`).
2. **Surges onto dry beach terrain** during wave crests and leaves a **dark, glossy wet-sand band** that slowly drains (Part 2 — dry side, new Vulkan screen-space pass).

Both halves share a single wave-runup/retreat function driven by the existing `ShoreWaves` phase so the waterline moves seamlessly across `world.z == waterHeight`.

---

## Constraints & Repository Rules
- **Vulkan-first / zero D3D9 regression**. Guard shared shader edits with `NORTHLIGHT_VKLAYER_SHORE_EDGE` in the Vulkan build only. Enable it for the participating surface, swash and puddle variants in `scripts/build_vulkan_layer.py::compile_tideglass`. Verify the D3D9/x86 and D3D11 builds against their baselines. Check which hashes cover source versus compiled output before editing. A preprocessor guard still changes source bytes. Identify the applicable D3D9 and D3D11 hash checks and record their baseline results for this checkout. Preserve existing hash checks.
- **Unique basenames**: Every new file must have a globally unique basename (`scripts/check_layout.py`).
- **Vulkan layer rules** (`.agents/docs/vulkan-layer-rules.md`):
  - Rebuild world positions from depth using `frameState`'s camera only.
  - Guard all masks (`actorMask`, `water`, `effect`) and skip cleanly if any target/ground map is unavailable.
  - Respect `independentBlend` / color write masks and do not write unchanged pixels over MSAA edges (`discard` early).
- **No coding in this step** — this document is the implementation plan.

---

## Architecture Overview

### Shared Wave-Edge Model (`tideglass/shaders/water_common.hlsli`)
Add a small `#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE` helper block right after `ShoreFoam` (around line 1288) so both `water_ps.hlsl` and the new dry-beach shader compute the exact same shoreline motion:

- **Inputs** are terrain XY, signed `heightAbove = terrainZ - waterHeight`, and the same frame time (`Seconds()`), wave settings and edge softness on both sides.
- Sample the same fine `sShore.ba` distance and source height at terrain XY for the wet composite, dry swash and puddle exclusion. Keep each source height with its own stretch of shore. Where a slope or conflicting sources prevent a common local plane, invalidate that stretch on both sides before propagating distances. Keep the original water fade there and skip dry swash.
- **Coverage** is `smoothstep(0.0, edgeSoftness, swashHeight - heightAbove)` with positive softness. Use this value for both `shown` and `sheet` on eligible terrain. Blend from the same wet-sand base to the same shallow-water appearance at the join and evaluate the foam lip once per pixel.
- **Phase**: Reuse the existing `along` warp from `ReadShoreWaves`:
  - `along = ValueNoise(p * 0.07 + float2(t * 0.01, 0.0)) * 2.0 + ValueNoise(p * 0.19) * 0.8`
  - `arriving = WavePhase(0.0, along)`
  - `sinceBreak = frac(arriving)`
  - `size = WaveSize(arriving - 1.0, along)`
- **Outputs**:
  - `swashHeight` is a signed offset in yards. Use `waveStrength * lerp(-0.08, 0.16 * size, wash)` as a starting point. Set `wash` to zero at both ends of the cycle and one at the crest. Scale the fine wobble by `wash` too. This keeps a common trough when `WaveSize` selects the next cycle. Compare coverage and wetness immediately before and after the phase wraps.
    - Fast rise (`smoothstep(0.0, kWashRise, sinceBreak)`) to positive crest run-up, then asymmetric exponential drain back to a slight negative trough.
    - Add fine shoreline micro-wobble (`ValueNoise(p * 1.4 + ...)` + `ValueNoise(p * 3.5 - ...)`) so the leading edge has natural scalloped tongues rather than a smooth contour.
  - `swashFoamLip`: narrow band concentrated near the moving leading edge (`abs(heightAboveWater - swashHeight) < lipWidth`), stronger during surge than drain, broken up by `FoamGrain` / noise.
  - `wetMemory`: slow-decaying envelope (`[0, 1]`) peaking at high-water mark (`maxRunup`) and drying slowly between waves so sand stays dark & glossy after the swash recedes.

---

## Part 1: Wet-Side Animated Edge Retreat & Foam Lip (`water_ps.hlsl`)

### Files
- `tideglass/shaders/water_common.hlsli` (shared `ShoreSwashState` helper under `#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE`)
- `tideglass/shaders/water_ps.hlsl` (`LiquidShown` + composite foam lip under `#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE`)
- `scripts/build_vulkan_layer.py` (pass `-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1` in `compile_tideglass` for surface detail / composite shaders)

### Changes
1. **Dynamic `LiquidShown` (`water_ps.hlsl:664`)**:
   - Keep the existing `standing` check for raised geometry. It misses a boot only 0.1 yd above the sand because `kOnGround` is 0.3 yd. Acquire actor coverage before `drawTideglassSurface` and pass it into the water composite using a free Vulkan texture binding. Preserve normal water over actors. Verify coverage against the opaque depth used for `met`, including submerged feet. If final-depth replay misses those pixels, replay against the captured opaque depth for this check. Keep existing ambient occlusion and puddle depth semantics.
   - In the ordinary water branch only, reconstruct the opaque terrain point `met` from valid depth. Use `met.xy` and `met.z - waterHeight` for the shared calculation. Keep `drawnHeight` for the original surface shading. Preserve the original fade if terrain coverage, ground, wave activity, slope or the local water source fails the shoreline checks.
     - At the static line a trough exposes sand. Positive run-up increases water coverage smoothly until the offset reaches `edgeSoftness`.
     - Add a wet-sand base for exposed terrain before blending the surface and diffuse outputs. Use the same darkening and gloss as Part 2. At zero coverage show the undistorted sand without underwater light patterns (caustics).
     - In `scripts/build_vulkan_layer.py:1341–1367`, compute shoreline coverage before distributing the gathered light. Fade the contribution once in both the direct `refracted += gathered` path and the separate `causticWater` output. Preserve its distance channel and existing behavior outside the active shore. Update the exact shader substitutions together with their source and keep the match-count checks. Test both paths with shadows on and off.
2. **Moving Foam Lip**:
   - Add a delicate, broken foam rim where `effectiveDepth` crosses `0` (using the same `FoamLight` + `cFoamColor`), modulated by `FoamStrength()` and suppressed on steep banks / cliffs.
3. **Surface Detail Pass Alignment**:
   - Verify `WATER_SURFACE_MATERIAL` / `SURFACE_DETAIL_PASS` does not double-apply or clip foam; keep the wet-side edge fade in `ShadeLiquid` (`water_ps.hlsl`) where `thickness`, `refracted`, and `LiquidShown` are evaluated.

---

## Part 2: Dry-Beach Swash & Wet-Sand Pass (New Vulkan Pass)

### Files
- `src/vklayer/tideglass_shore_swash.hlsl` (new HLSL fragment shader, unique basename; includes `water_common.hlsli`)
- `src/vklayer/tideglass_shore_swash.inl` (new Vulkan host pass helper, modeled directly on `src/vklayer/tideglass_puddles.inl`)
- `scripts/build_vulkan_layer.py` (compile `tideglass_shore_swash.hlsl` → `tideglass_shore_swash.h` / `tideglass_shore_swash_spv` in `compile_tideglass`)
- `src/vklayer/vk_layer_northlight.cpp` (wire `drawTideglassShoreSwash` into `drawWorldEffects`, include `shoreSwash` in `actorMask` requirement)
- In `drawWorldEffects`, use one per-frame eligibility check for both halves. Require enabled Tideglass water and waves, an above-water view, ordinary water draws, resolved liquid identity, fine ground data, complete masks and ready shoreline resources. Prepare both halves before changing the wet edge. Otherwise preserve the existing surface and skip swash.
- Track successful recording of `drawTideglassSurface` explicitly for this frame. Only run the dry pass after that success. A rejected or skipped draw must leave stock shores alone (`vk_layer_northlight.cpp:4737–4742`).
- With puddles, ripples and all other actor replay consumers off, verify that an empty beach still gets waves and that shallow feet stay protected. Repeat with capture unavailable and require both halves to skip. Test underwater views, failed surface setup, missing replay and shallow feet on both sides against the disabled control.

### Pass Placement in `vk_layer_northlight.cpp`
- Run after `drawTideglassCausticBounce` and before `drawTideglassPuddles`. Give shoreline shading priority. In the Vulkan puddle variant, reuse the same terrain, distance, wetness and sheet tests with the same inputs from `tideglass_puddles.inl`. Only when swash recorded successfully, discard puddle pixels where the shoreline contributes and prevent displaced samples from pulling foam into adjacent puddles. Leave other puddles unchanged.
- With fixed time and rain, toggle puddles alone. The overlapping wet sand and foam should match the puddles-off image while an inland puddle still changes.
  - **Why here**:
    - The dry pass follows world lighting, contact ambient occlusion (AO, the shadowing near objects), night brightness and caustic bounce. The wet composite runs earlier. AO currently skips water (docs/x64-vulkan-layer.md, lines 1163–1164).
    - Give AO a separate view of shoreline coverage. Use opaque terrain depth for exposed sand on both sides. Exclude covered water from AO sampling and blur, then weight the applied shadow by the exposed fraction once. Keep the original water mask for other consumers. Prepare the coverage input before enabling either half when AO is active.
    - Place a contact shadow across the static line at trough. Toggle AO at fixed time and compare the brightness change on adjacent exposed sand pixels. The shadow must continue across the line and leave fully covered water unchanged.
    - Runs **before** sky clouds, world fog, horizon haze, regional fog, and bloom → fog naturally blends over both the swash and wet sand.
    - Before recording world draws, include potential shoreline use in `actorReplayWanted` (`vk_layer_northlight.cpp:2611,3454`). Request terrain capture at the same stage. Track whether capture was active for this frame. Skip both halves if recording was unavailable, even if the replay list is empty.
    - Request `actorMask` for `aoActors || puddles || shoreSwash`. Pass `puddles || shoreSwash` as `emptyAllowed` to `drawExactDepthMask` so an empty beach works in clear weather. Keep the broken and missing replay checks (`vk_layer_northlight.cpp:4379,4775`). Skip swash if actor, water or effect coverage is unavailable. Reuse the frame's ground, sky and storm data.

### Shader Logic (`tideglass_shore_swash.hlsl`)
1. **Fast Reject / Guards** (same pattern as `puddle_ps.hlsl` in `build_vulkan_layer.py:1188-1197`):
   - Discard if `actorCoverage < 0.5` (characters/mobs), `liquidCoverage > 0` (already painted by `drawTideglassSurface`), `effectCoverage >= 1` (opaque spells/particles), or `IsTrueSky(rawDepth)` / `BeyondFarClip(rawDepth)`.
   - Reconstruct `world` from `frame.depth` via `ViewPosition` / `WorldPosition` (using `frameState` camera).
   - Distance fade: discard past `kSwashFadeEnd` (~60–75 yd, matching `kFadeEnd` in `puddle_ps.hlsl` and `kContactFoamFarthest`).
2. **Terrain & Shoreline Band Test**:
   - Read terrain height and validity from `sSeabed.rg`. Its blue channel may contain a fallback height. Read distance and source height from the fine `sShore.ba` pair below.
   - Require known terrain and a valid nearby liquid source within the dry-side reach defined below. Use that source's height for `waterHeight`. A dry cell can have zero trust even beside water.
   - Confirm terrain on both sides. Before the wet composite, replay terrain draws against the matching opaque depth to mark pixels where terrain is visible. Use matching visible depth on the dry side. Reject unconfirmed pixels in both halves and in the puddle exclusion. Use `onGround = 1.0 - smoothstep(kOnGroundNear, kOnGroundFar, abs(world.z - ground.r))` only as a proximity fade. A low dock can sit inside the full-strength range.
   - Compute `heightAbove = world.z - waterHeight`. Discard if `heightAbove < -0.02 || heightAbove > kMaxWetHeight` (e.g. `~0.35` yd).
   - **Slope guard**: Estimate local terrain slope from `sSeabed` neighbours (or `ddx/ddy` of `world`) and fade out on steep cliffs (`slope > ~0.45`) so waves don't climb vertical walls.
3. **Wet-Sand Layer** (`0 <= heightAbove <= kMaxWetHeight`):
   - `wetBand = (1.0 - smoothstep(highWaterMark * 0.7, highWaterMark, heightAbove)) * wetMemory`
   - Darken beach albedo (`scene * lerp(1.0, 1.0 - kWetSandDarken, wetBand)`, e.g. `kWetSandDarken ~ 0.30–0.40`, stronger than rain dampness since beach sand is saturated).
   - Add subtle wet specular/Fresnel sky reflection (`SkyColor(reflect(-toCamera, terrainNormal))` + soft sun glint) weighted by `wetBand * fresnel`.
4. **Advancing Swash Sheet** (`0 <= heightAbove <= swashHeight` when `swashHeight > 0`):
   - Use the shared coverage for `sheet`. At zero height and zero offset both sides return zero. Match the wet-side distance and slope fades.
   - Blend thin tinted water + sky/sun Fresnel reflection (matching `water_ps.hlsl` shallow tint & sky palette) over the wet sand.
   - Overlay the animated **leading foam lip** (`swashFoamLip`, lit with `FoamLight`) right at `heightAbove ≈ swashHeight`, tapering out softly behind it into lacy trailing bubbles.
5. **Output**:
   - Blend with `uncovered` (from `effectCoverage`, same as puddles) and `discard` if final color is unchanged (preserves MSAA edges).

### Required dry-side distance limit

- Build a bounded distance and matching source height in the fine Vulkan ground field before enabling the dry pass. In `ground.cpp:555,625–629`, trust measures how far a sample lies inside a liquid patch. The packed height may be a fallback. Neither proves that water can reach a dry pixel.
- Set `copyLiquid` for the fine Vulkan field in `tideglass_ground.inl:68` to obtain `rawLiquid` and classification (`src/water/tideglass_ground_field.h:30–31,51–71`). Seed only known submerged ordinary water. Exclude non-water sources, unknown heights and mixed or ambiguous boundaries.
- For the fine Vulkan field, flag conflicting layers at the same XY before `Window::sample` selects the closest liquid (`src/world/water_liquid_tiles.h:155–165`). The selected kind alone loses this information. Keep the default lookup unchanged for other callers. Reject flagged cells as sources and propagation paths. Test lava and slime beside water and overlapping water in both layer orders, including a tie. Confirm that no swash crosses the overlap.
- Carry the nearest source height and horizontal distance across known beach cells, stopping at unknown terrain or barriers above the run-up limit. Start with a 3 yd cap and fade over the last cell. Treat the cap as a tuning value.
- Upload distance and height together in the two unused components of the fine Vulkan shore texture (`tideglass_ground.inl:73–78`). Reserve a negative distance for invalid cells. Reject invalid samples before interpolation. Preserve existing shore and lava distances, coarse fields and other backends.
- Test a crest reaching across multiple dry cells with zero trust and a flat shelf of the same elevation beyond the cap. Only the near cells should change.
- Move the camera along a sloping river at fixed wave time. Verify continuous coverage across the join where the shared height is valid and compare both sides against the disabled control where it is invalid.

---

## Testing & Verification Plan
Per `.agents/docs/testing-rules.md` and `AGENTS.md`:
1. **Layout & Build**:
   - `rtk python scripts/check_layout.py` (verify unique basenames).
   - `rtk python scripts/build_vulkan_layer.py` (outside sandbox on Windows per `AGENTS.md`) — verify clean SPIR-V compilation + validation (`--spirv-val`).
2. **Automated / Unit & GPU Tests**:
   - In `tests/test_vklayer_gpu_water.py` use a fixed camera, a sloping beach and fixed `AnimationSeconds` values. Compare named pixels against a disabled control. At crest the sheet must reach dry sand. At trough the submerged strip must expose sand and the former crest must remain darker than dry sand, then lighten as it drains. Sample both sides just before, at and after zero offset for a continuous join.
   - Place a low dock 0.1 yd above flat sand across the static line. Check that dock pixels match the disabled control while adjacent sand changes.
   - Check both caustic paths, an empty beach with rain off, protected actors, non-water liquids, flat inland terrain and invalid masks or ground. Require unchanged protected pixels and no swash draw on missing required inputs. Record `NORTHLIGHT_TIDEGLASS_SHORE_SWASH_PASS` after successful recording as diagnostic evidence only.
   - Run `python scripts/run_tests.py --agent --discard-passed test_vklayer_gpu_water.py` alone first, then affected ground and shader checks. Run `python scripts/run_tests.py --agent --discard-passed` once at the end. Use approved Windows execution outside the sandbox for builds and native/GPU tests. Verify D3D builds and hashes separately where the suite lacks coverage.
3. **Live Client Visual Verification** (`.agents/docs/live-client-testing.md`):
   - Test on gentle sandy beaches (e.g., Westfall, Stranglethorn, Tanaris, Darkshore):
     - Confirm waterline visibly advances onto dry sand and retreats inward across consecutive frames.
     - Confirm wet-sand band darkens & gleams when swash pulls back.
     - Confirm no seam/pop at `world.z == waterHeight`.
   - Test edge cases:
     - **Steep cliffs / rocky shores**: verify no vertical climbing artifacts.
     - **Characters wading / docks / posts / rocks**: verify actor and terrain coverage prevent swash from painting over feet or props.
     - **Indoor pools / Stormwind canals**: verify no swash on stone canal walls (`onGround` + `slope` guard).
     - **Rain + puddles active**: verify wet sand and rain puddles compose cleanly without double-darkening flicker.
     - **Distant view & fog**: verify swash fades smoothly before `kSwashFadeEnd` and receives world fog identically to the water surface.
   - Confirm Vulkan validation layers report zero new errors/warnings.

---

## Execution Order
1. Define the fixed-time fixture and ground cases first. Prepare actor and terrain capture, the fine ground data and shared guarded math before enabling either half.
2. Implement the wet-side composite, actor protection and lighting changes behind the Vulkan guard. Keep the runtime gate off until both halves are wired.
3. Compile the dry shader, bind its inputs and integrate the pass, shared eligibility and puddle exclusions. Enable both halves together.
4. Build, run automated test suite, and verify visually in-game across beaches, cliffs, canals, and wading actors; tune constants (`maxRunup`, `retreat`, `kWetSandDarken`, `slope` cutoff) if needed.

---

## Tasks

### Group 1 — Shore distance data, capture masks, and wet-side edge (dormant behind runtime gate)

- *Depends on* nothing

- [x] **1.1 Record D3D hash baselines and build the fine Vulkan shore distance/height field** — Execution Order step 1; Constraints & Repository Rules; Required dry-side distance limit
  - *Done when* D3D9/D3D11 source vs compiled hash baselines are recorded, `water_liquid_tiles.h` flags conflicting layers without changing the default lookup, `tideglass_ground.inl` uploads bounded 3 yd distance and source height to `sShore.ba`, and `scripts/build_vulkan_layer.py`, ground unit tests (lava/slime, overlapping water both orders + tie, zero-trust dry cells vs beyond-cap flat shelf, sloping river invalid stretches), and D3D baseline checks pass.
  - *Commit* `Build bounded fine Vulkan shore distance and height field`

- [x] **1.2 Add the guarded shared wave-edge helper in `water_common.hlsli`** — Execution Order step 1; Architecture Overview
  - *Done when* `ShoreSwashState` is added after `ShoreFoam` under `#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE` (shared `sShore.ba` sampling with invalid-sample rejection, `ReadShoreWaves` phase warp, symmetric `wash` across phase wrap, micro-wobble, `coverage`, `swashFoamLip`, `wetMemory`), `scripts/build_vulkan_layer.py` (`--spirv-val`) passes, and D3D9/D3D11 builds/hashes match baseline.
  - *Commit* `Add guarded shared shoreline swash helper to water_common`

- [x] **1.3 Capture terrain and actor visibility masks and wire per-frame shoreline eligibility** — Execution Order step 1; Part 1 (item 1); Part 2 (Files & Pass Placement)
  - *Done when* terrain capture and `actorReplayWanted` are requested before world draws, terrain replay against opaque depth and actor coverage acquisition (including submerged feet) run before `drawTideglassSurface`, `actorMask` / `emptyAllowed` include `shoreSwash`, the single per-frame eligibility check is wired with the runtime gate off, and `scripts/build_vulkan_layer.py` plus existing Vulkan water tests pass with unchanged output.
  - *Commit* `Capture terrain and actor masks for Vulkan shoreline eligibility`

- [x] **1.4 Implement wet-side edge retreat, wet-sand base, caustic fade, and foam lip** — Execution Order step 2; Part 1
  - *Done when* `water_ps.hlsl` applies actor coverage, dynamic `LiquidShown` from opaque terrain depth `met`, wet-sand base, and moving foam lip under `NORTHLIGHT_VKLAYER_SHORE_EDGE`, `SURFACE_DETAIL_PASS` alignment is verified, `scripts/build_vulkan_layer.py` enables `-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1` and fades gathered caustic light once in both `refracted += gathered` and `causticWater` paths (keeping match-count checks) with the runtime gate still off, and Vulkan SPIR-V (`--spirv-val`), existing Vulkan water tests, and D3D hash/build checks pass.
  - *Commit* `Add guarded wet-side shoreline retreat and foam lip in Vulkan water`

### Group 2 — Dry-beach swash pass, AO/puddle integration, and activation

- *Depends on* Group 1
- *Try it* Run `python scripts/run_tests.py --agent --discard-passed test_vklayer_gpu_water.py`, or launch the x64 Vulkan client on a sandy beach (Westfall, Stranglethorn, Tanaris, or Darkshore) to watch waves advance onto dry sand and leave a dark, glossy wet-sand band as they drain.

- [x] **2.1 Add the dry-beach swash shader and Vulkan host pass** — Execution Order step 3; Part 2 (Files, Pass Placement, Shader Logic)
  - *Done when* `src/vklayer/tideglass_shore_swash.hlsl` and `src/vklayer/tideglass_shore_swash.inl` are added and compiled in `scripts/build_vulkan_layer.py` with `-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1`, `drawTideglassShoreSwash` is wired in `vk_layer_northlight.cpp` after `drawTideglassCausticBounce` and before `drawTideglassPuddles` gated on `drawTideglassSurface` success with `NORTHLIGHT_TIDEGLASS_SHORE_SWASH_PASS` recorded, and `scripts/check_layout.py` and `scripts/build_vulkan_layer.py` (`--spirv-val`) pass.
  - *Commit* `Add Vulkan dry-beach swash shader and host pass`

- [x] **2.2 Add contact AO shoreline coverage and Vulkan puddle exclusion** — Execution Order step 3; Part 2 (Pass Placement)
  - *Done when* contact AO uses a separate shoreline coverage view (opaque terrain depth for exposed sand, covered water excluded from sampling/blur, applied shadow weighted once, original water mask preserved), the Vulkan puddle variant discards shoreline-covered pixels when swash recorded successfully without pulling foam into adjacent puddles, and `scripts/build_vulkan_layer.py` (`--spirv-val`) plus existing Vulkan puddle/AO tests pass.
  - *Commit* `Integrate Vulkan shoreline coverage with contact AO and rain puddles`

- [x] **2.3 Enable the shoreline runtime gate and add fixed-time GPU tests** — Execution Order steps 1 & 3; Testing & Verification Plan (item 2)
  - *Done when* the shared per-frame shoreline gate enables both halves together and `python scripts/run_tests.py --agent --discard-passed test_vklayer_gpu_water.py` passes all fixed-time shoreline cases (crest/trough/drain/join continuity, 0.1 yd low dock, both caustic paths with shadows on/off, empty beach with rain off, protected actors/shallow feet, non-water liquids, flat inland terrain, invalid masks/ground, underwater view, failed surface setup, missing replay, AO contact shadow across the static line, rain+puddles toggle, and sloping river).
  - *Commit* `Enable Vulkan realistic shoreline and add GPU regression tests`

- [x] **2.4 Run full test suite, D3D verification, and live-client visual checks/tuning** (original contributor checklist) — Execution Order step 4; Testing & Verification Plan (items 1–3)
  - *Done when* `python scripts/run_tests.py --agent --discard-passed`, D3D9/D3D11 builds and hash checks, and live-client visual checks (gentle beaches, steep cliffs, wading actors/docks/rocks, indoor pools/canals, rain+puddles, distant fog, zero new Vulkan validation errors) pass with any needed constant tuning (`maxRunup`, `retreat`, `kWetSandDarken`, `slope` cutoff) applied.
  - *Commit* `Tune Vulkan shoreline constants and verify live client beaches`
