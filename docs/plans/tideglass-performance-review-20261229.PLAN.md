# Tideglass Bug & Performance Review Plan

- **Date:** 2026-12-29
- **Scope:** `Northlight\tideglass` (core renderer, reflection/world GPU, world streaming/assets, host API/client hooks, HLSL shaders)
- **Goal:** Fix verified correctness bugs (deadlocks, crashes, data races, leaks) and eliminate high-impact CPU, GPU, and I/O performance losses.

> **Mandatory Bug-Fix Rule (TDD):** For every bug fix in this plan, **write the failing test first and confirm it fails** before implementing the fix. Do not modify production code for a bug until its reproducing test is in place and observed failing.

---

## Phase 1 — Critical Correctness & Concurrency Fixes

*Execution order per item: (1) Write failing test → (2) Run & confirm failure → (3) Apply fix → (4) Re-run & confirm pass.*

1. **Lost-wakeup deadlock in `GroundMap::Worker`**
   - **Files:** `src/client/ground.cpp:51-55`, `src/client/ground.cpp:161-166`
   - **Issue:** `Worker::Run()` calls `done.store(true, std::memory_order_release); wake.notify_all();` without locking `mutex`, while `FinishPreparation()` waits on `w.wake` under `w.mutex`. A notification fired between predicate evaluation and wait entry is lost, causing a permanent hang.
   - **Failing test first:** Stress test `GroundMap::Worker` submit + `FinishPreparation` loop with a bounded timeout (or deterministic hook/yield between predicate check and wait) and confirm it reproduces the hang/timeout before fixing.
   - **Fix:** Lock `std::lock_guard<std::mutex> lock(mutex)` around `done.store(true, std::memory_order_release)` before `wake.notify_all()`.

2. **ABI 6–8 null function pointer / OOB read crash in `WaterHostPasses`**
   - **Files:** `integrations/host_passes.h:42-55` (see `src/host_api.cpp:563, 610-615`)
   - **Issue:** `ObserveLiquid` (`observe_draw`) and `SceneBeforeLiquid` (`scene_before`) do not check `m_liquidAPI->abi` before calling functions absent/null on ABI 6–8 cores.
   - **Failing test first:** Unit test constructing ABI 6, 7, and 8 `WaterHostLiquidAPI` tables (with `scene_before`/`observe_draw` null) and calling `ObserveLiquid` / `SceneBeforeLiquid`; confirm crash/failure before fixing.
   - **Fix:** Gate `observe_draw` on `m_liquidAPI->abi >= 9` (falling back to `m_liquidAPI->observe`) and `scene_before` on `m_liquidAPI->abi >= 7`.

3. **Behind-camera / `view.z == 0` division-by-zero & sky-edge NaN in `contact_ps.hlsl`**
   - **Files:** `shaders/contact_ps.hlsl:66-85`
   - **Issue:** `ViewToPixel(WorldToView(water))` divides by `view.z` without checking `view.z > kMinRayViewZ`, producing `NaN`/`Inf` on the camera plane and inverted projection behind the camera. `Upright()` also reads unclamped neighbor pixels without checking `BeyondFarClip`/`IsTrueSky`.
   - **Failing test first:** Shader/GPU fixture test covering a water cell at `view.z <= 0` and a sky-edge cell; assert finite output and no inverted foreground sampling; confirm failure before fixing.
   - **Fix:** Check `view.z > kMinRayViewZ` before `ViewToPixel`; clamp and validate neighbor depths in `Upright()`; guard `Upright()` with `near > 0.0`.

4. **Dangling pointers & cross-thread data race in `OwnedReflection::m_diagnosticState`**
   - **Files:** `src/reflection/owned_reflection.cpp:224-225, 240, 326, 463`, `src/reflection/owned_reflection.h:40`
   - **Issue:** `m_diagnosticState` retains raw borrowed `scene` and `worldResult` pointers after `Retire()`, `Accept()`, or `Disable()` wake the worker to destroy `m_result` and overwrite `m_worldResult`.
   - **Failing test first:** Unit test asserting `DiagnosticState().scene == nullptr` and `DiagnosticState().worldResult == nullptr` immediately after `Retire()`, `Accept()`, and `Disable()`; confirm failure before fixing.
   - **Fix:** Null `m_diagnosticState.scene` and `m_diagnosticState.worldResult` on every `Retire()`, `Accept()`, and `Disable()` path (or copy value fields only).

5. **Data race on `g_lavaDrawn` / `g_lavaDrawnAt`**
   - **Files:** `src/client/engine.cpp:945-946, 1091-1095, 1111-1112, 1159`, `src/host_api.cpp:337`
   - **Issue:** Non-atomic globals written on the render thread (`NoteLavaDrawn`) and read concurrently on the game thread.
   - **Failing test first:** Add concurrent writer/reader test (and/or static assertion / sanitizer check on the atomic timestamp helper) verifying monotonic/atomic visibility without torn state; confirm failure before fixing.
   - **Fix:** Replace both with a single `std::atomic<uint64_t> g_lavaDrawnAt{0}` using `GetTickCount64()` with release/acquire ordering.

6. **Unbounded COM texture ref leak in `LiquidClassifier::m_kinds`**
   - **Files:** `src/client/liquid.cpp:150-185`
   - **Issue:** Textures classified by color are `AddRef()`'d into `m_kinds` with no eviction until `Lost()`/`Destroy()`, leaking COM references and VRAM across zone transitions.
   - **Failing test first:** Unit test with mock `IDirect3DTexture9` objects exceeding cache capacity / lifetime and asserting stale textures have their refcount released; confirm leak failure before fixing.
   - **Fix:** Add bounded LRU or periodic stale-entry eviction that calls `Release()`.

7. **Other correctness bugs (write & confirm failing test first for each)**
   - **Unchecked `draws.front()`** (`src/reflection/owned_world_gpu.cpp:881` vs `220`):
     - *Failing test first:* Pass a `StaticModel` with empty `mesh.draws` through `Initialize()`/`Draw()` and assert clean handling without UB/crash.
     - *Fix:* Reject empty `mesh.draws` in `Initialize()` or early-return in `drawInstance()`.
   - **`CascadeClock` water-cropped visibility check** (`src/reflection/owned_world_gpu.cpp:736-747, 949-952`):
     - *Failing test first:* Unit test with waterfall bounds inside the camera frustum but above the water's screen rect; assert `nativeVisible == true`.
     - *Fix:* Test `nativeBounds` against uncropped `ClipVolume(frame.cameraPosition, clip, {-1, -1, 1, 1})`.
   - **`CaptureBurst::Queue` DSV hazard** (`src/reflection/reflection_capture.cpp:234-252`):
     - *Failing test first:* Mock/D3D9 test asserting `SetDepthStencilSurface(nullptr)` is called during `CaptureBurst::Queue`.
     - *Fix:* Call `dev->SetDepthStencilSurface(nullptr)` after clearing RT1..3 (matching `SaveTexture:301`).
   - **Unclamped `in.moverCount` stack buffer overflow** (`src/render/renderer_slime_lava.cpp:407-416`, `src/render/renderer_surface.cpp:228`, `src/render/ripple_grid.h:141-147`):
     - *Failing test first:* Unit test passing `moverCount = kMaxMovers + 4` and `moverCount = -1` into `StepRows` / mover packing; confirm failure/assertion before fixing.
     - *Fix:* Clamp `std::clamp(in.moverCount, 0, kMaxMovers)`.
   - **Premature `surface.thisFrame = true` & empty-rect union corruption** (`src/render/renderer_slime_lava.cpp:101-121`):
     - *Failing test first:* Unit test feeding an empty rect `{0,0,0,0}` followed by `{100,100,200,200}` (and a failing capture draw); assert `area` stays `{100,100,200,200}` and `thisFrame` stays `false` on failure.
     - *Fix:* Reject empty `area` upfront, use `UnionRect`, set `thisFrame = true` only after capture draw succeeds.
   - **`Builder::Textures()` swallows `MaxSources` exhaustion** (`src/world/world_scene.cpp:125-131, 887-893`):
     - *Failing test first:* Scene build test hitting `MaxSources` with an open `TextureCache`; assert `SceneError::Budget` is returned rather than silently succeeding with dropped provenance.
     - *Fix:* Retry `Source(entry)` after `cache.Close()` instead of only calling `Fits()`.
   - **`NorthlightWaterBridge` missing destructor** (`integrations/northlight/water_bridge.h:46-65, 255-269`):
     - *Failing test first:* Destroy `NorthlightWaterBridge` without calling `Shutdown()` and assert COM refs are released and `northlightTracePasses == nullptr`.
     - *Fix:* Add `~NorthlightWaterBridge() { Shutdown(); }`.

---

## Phase 2 — High-Impact GPU Shader Optimizations

1. **`water_ps.hlsl:124-142` (`BlurredBottom`) — 16 wasted texture fetches/pixel**
   - Hoist `float surfaceZ = ViewZ(surfaceDepth);` before the 8-tap loop.
   - Split into `[branch] if (UnderwaterSceneDrawn()) { ... } else { ... }` so only one branch samples textures.

2. **`water_ps.hlsl:946-1017` (`AddFilteredSwellEnvironment` & `FilteredSwellSun`) — 12 wasted fetches + 18 `sqrt`s + 6 divs/pixel**
   - Hoist `sSurfaceDetail`/`sSurfaceSlopes` fetches and the 3 Cholesky scalars (`root`, `cross`, `sqrt(max(yy - cross * cross, 0.0))`) before each 4-tap loop.
   - Guard `sigma` / `UnresolvedSwellVariance` with `#ifndef WATER_WAVE_MOMENT_MATERIAL`.

3. **`water_ps.hlsl:253-260, 906-912, 1279` — dead/debug fetches on normal water pixels**
   - Move `bentDepth`/`beyond` inside `[branch] if (!filled && InsideViewport(bent))`.
   - Guard `ReflectionDebugColour` and `DebugColour` with `[branch]` on their debug uniform flags.

4. **`underwater_ps.hlsl:253-277` (`MirroredUnderwater`) — 16–18 wasted fetches on scenery hit**
   - Evaluate `UNDERWATER_SCENERY` first; call `SeabedInMirror` only on miss (`[branch] if (!hitScenery)`).

5. **`underwater_ps.hlsl:488-496` (`main`) — unconditional `WithCaustics` + `sSceneBefore` when `join == 1.0`**
   - Compute `join` before `sceneSeen` and guard `sceneSeen` with `[branch] if (join < 1.0)`.

6. **Fullscreen effect shader bottlenecks**
   - **`puddle_ps.hlsl:68-89, 126-149`**: Compute `flat` before the 16-tap `sSeabed` + 5 `ValueNoise` block and wrap in `[branch] if (flat > 0.0 && known > 0.5)`; hoist linear view-space ray stepping (`viewStart`, `viewDir`) before the `PuddleReflection` loop.
   - **`ao_ps.hlsl:83-94`**: Compute `sincos(spin, s, c)` once before the 12-tap loop and rotate constant unit vectors; replace `continue` inside `[unroll]` with `if (!NoSurface(tapDepth))`.
   - **`lava_glow_ps.hlsl:163-167, 189-193`**: Wrap `sLavaScene` + `Lit()` (up to 8 fetches) in `[branch] if (keep >= 0.0)`; compute `standing` from already-fetched `ground`/`known` instead of calling `StandsOnGround`.
   - **`caustic_bounce.hlsli:40-147`**: Wrap post-`discard` stages in explicit `[branch]` blocks (SM3 `texkill` does not skip later instructions in partially-discarded quads).
   - **`reflection_scenery.hlsli:55-87`**: Early-return if `!plane`; guard `sReflection` with `valid`; add `[branch]` to dry-land depth fetches.
   - **`ripple_ps.hlsl:78-90`**: Add `[branch]` on the mover check and clamp `max(radius * radius, 1.0e-6)` to prevent `0/0` NaN and 32 wasted `exp()` calls.
   - **`water_common.hlsli:1699, 1785-1796, 1859, 1882-1887`**: Replace `pow(x, 2.0)` with `x * x`; rewrite `Churn` using 2 `NoiseSlope` calls instead of 6 `ValueNoise` calls; add `[branch]` to `ShipWake` checks.
   - **`underwater_scene_ps.hlsl:31-49`**: Guard `shore` lookup with `[branch] if (!water)`.

---

## Phase 3 — Core Renderer & D3D9 Pipeline Efficiency

1. **Stop destroying `D3DSBT_ALL` state block every frame** (`src/render/renderer.h:119-126`)
   - Remove `if (m_state) m_state->Release(); m_state = nullptr;` from `Renderer::EndFrame()`.

2. **Eliminate redundant `BoatPathTexture` `LockRect` stalls** (`src/render/renderer_surface.cpp:58-84`)
   - Return `nullptr` immediately when `in.boatCount <= 0`.
   - Upload at most once per frame (`m_boatPathsFrame == m_worldFrame`) or switch to `D3DUSAGE_DYNAMIC` + `D3DLOCK_DISCARD`.

3. **Skip disabled/empty render passes**
   - **`CompositeWater`** (`src/render/renderer.cpp:323, 414-423`): Early-return before `BeginPass` when `!drawSurface && !seenFromBelow` to avoid 1024×1024 ripple/contact passes.
   - **`DrawRainRings`** (`src/render/renderer_ground_effects.cpp:150-185`): Return `false` before `BeginPass` when `vertices.empty()` to avoid clearing/binding a 2048×2048 RT (16 MB).
   - **`CaptureAndUndoSurface`** (`src/render/renderer_slime_lava.cpp:94-142`): Early-out on empty `area`; pass `area` to `StretchRect`; merge `surface.depth` + `surface.stock` into 1 MRT pass.
   - **`CompositeDeferredLava`** (`src/render/renderer_slime_lava.cpp:483-531`): Scissor lava shading with `DrawScreenArea` on `m_lava.surface.area`; gate `DrawLavaHalo`/`DrawLavaGlow` on `!m_lava.hidden`.
   - **`Renderer::Render` / `RememberSky`** (`src/render/renderer.cpp:824-863`, `src/render/renderer_sky.cpp:41-52, 89-103`): Skip backbuffer copy and `RememberSky` when `m_environment` supersedes `m_sky` (no slime/lava consumer) and `m_observedAir` 200 ms interval is not due.

4. **Reflection GPU state & culling optimizations**
   - **Double RT bind + double clear** (`src/reflection/owned_scene_renderer.cpp:210-243`): Run `m_receiverMask` pass first, then bind/clear `m_colourSurface` once.
   - **Uncached per-batch state** (`src/reflection/owned_world_gpu.cpp:841-857`): Cache last-bound texture, `D3DRS_CULLMODE`, and material/emission constants across model batches.
   - **Underwater `instanceGroups` culling** (`src/reflection/owned_world_gpu.cpp:906-913`): Use `data.instanceGroups` with mirrored bounds when `below` is true.
   - **Spatial grid lookup in `OwnedWaterReceivers::HeightAt`** (`src/reflection/owned_water_receivers.h:137-149`): Search local `m_buckets` neighborhood before full scan.
   - **Precompute `viewProj` in `ReceiverScreenArea`** (`src/reflection/owned_receiver_visibility.h:64-85, 109-118, 180-209`): Compute combined 4×4 matrix once per `ReceiverViewScreenArea` / `ObservedReceiverScreenArea` call.
   - **Skip redundant `Joined()` edge checks** (`src/reflection/owned_water_receivers.h:85-94`): Check `root(i) != root(p->surface)` before calling `Joined()`.

---

## Phase 4 — Host/Client Hook & World Streaming CPU/I/O Optimizations

1. **Eliminate per-pass/per-draw `FrameInputs` deep copies** (`src/host_api.cpp:259-274, 364-386, 477`)
   - Store `NativeLiquidFrame` via `std::shared_ptr<const NativeLiquidFrame>` and move `LiquidInputs(context)` past early-outs.

2. **Batch DBC memory reads & cache static lookups in `CaptureLiquidIdentity`** (`src/client/native_liquid.h:144-175, 178-319`, `integrations/northlight/water_bridge.h:39-42`)
   - Read `Text` and compressed `MeanBand` buffers in single `ReadMemory` calls instead of byte-by-byte.
   - Cache static `LiquidType` / `LightIntBand` lookups across frames; reuse scratch vectors; use `readInput` in `CaptureNorthlightWater` when non-null.

3. **Eliminate per-draw `LiquidClassifier` & `NativeLiquidFrame` lookup overhead**
   - Cache `D3DPOOL_DEFAULT` verdicts briefly (with eviction) in `src/client/liquid.cpp:150-185`.
   - Sort/deduplicate `NativeLiquidFrame::textures` once on capture and use a single `std::lower_bound` in `src/client/liquid.h:31-32`.

4. **Throttle config polling & eliminate `ReadMovers` hot-path churn**
   - Throttle `ConfigFile::ReloadIfChanged` (`src/host_api.cpp:240, 542`, `src/settings/config.cpp:32-36`) to 250–500 ms.
   - Reuse scratch vectors and negative-cache failed `ReadUnitModelSize` display IDs in `src/client/engine.cpp:859-875, 950-965`.

5. **Eliminate world-streaming I/O thrashing & O(N²) scene building**
   - **Directory `TextureCache` bucket thrashing** (`src/world/world_scene.cpp:860-867`, `src/world/world_texture_cache.cpp:91-99`): Iterate `Builder::Textures()` in bucket-sorted index order; add a 64-bit `missingBuckets` bitmask.
   - **O(N²) `Builder::Fits()`** (`src/world/world_scene.cpp:95-110, 495-496`): Track `retainedBytes` incrementally.
   - **O(N·M) linear scans & 3× `PlacementMatrix()`** (`src/world/world_scene.cpp:32-36, 427-451, 513-526, 554-567, 1027-1043`): Add transient `name -> index` hash maps and precompute placement matrices once after `Tiles()`.
   - **WMO material duplication & 5× chunk rescan** (`src/world/world_wmo.cpp:324-325`, `src/world/world_scene.cpp:667-705`): Compact `candidate.textures` to referenced draws; parse group chunks once per group.
   - **Linear `TexturePackReader::Find()` & `ArchiveReader::FindEntry()`** (`src/world/world_texture_pack.cpp:234-237`, `src/world/world_archive.cpp:222-241`): Add O(1)/O(log N) index in `TexturePackReader::Open()`; use single bounded/evictable `canonical -> slotIndex` map in `ArchiveReader`.
   - **O(T·S) source lookup in texture bake setup** (`src/reflection/owned_scene_preparation.cpp:331-339`): Build temporary `std::unordered_map<std::string_view, unsigned>` once before the loop.

---

## Verification Plan

- **Strict TDD gate for every bug fix (Phase 1 & any bug uncovered later):**
  1. Write the reproducing test for the specific bug.
  2. Run the test and confirm it **fails** on the unpatched code.
  3. Implement the minimal fix.
  4. Re-run the test and confirm it **passes**, then run the full suite (`python scripts/run_tests.py --agent --discard-passed`).
- **Shader compilation & parity:** Rebuild shaders (`tools/shader_build.py`), confirm SM3 instruction/register counts drop with zero warnings, and run `python scripts/run_tests.py --agent --discard-passed`.
- **Performance validation:** Compare GPU timer breakdown (`WaterSurface`, `LavaHalo`, `Underwater`, `Reflections`) and frame-time/streaming-load timings before and after Phases 2–4.
