# Vulkan layer: D3D9 parity — plan, slice 5 ("Local lights and GI" family)

> **Status (2026-12-14):** steps 1–10 and 12–14 are implemented and committed (step 14 in `8a360997`; its probe upload was reworked into the shared incremental upload in `0eae1ca0`); steps 15–16 are implemented and validated but uncommitted (see the decisions log: "Step 15 (layer side)", "Step 16 part A/B"); step 11 is skipped by user decision (spell/particle lights not built, Overrides); step 9's probe found the WMO bank rows and Part B was built, but its stencil marks are inert on the stock client (interiors Approximated). Resume at step 17 (user acceptance review). Outcomes and gotchas: `vulkan-layer-d3d9-parity.lights-gi.HANDOFF.md` (its status table and "uncommitted" notes predate the step-14 commit); per-step deviations: `...lights-gi.DECISIONS.md`.

## 1. Summary

Bring the stock-client Vulkan layer's (`VK_LAYER_NORTHLIGHT`, `src/vklayer/`) local lights, point shadows, equipment/spell lights, probe GI, interiors and rigid-room light to parity with the x64 D3D9 proxy, and accept them. The family is split into two gates, `Family::Lights` and `Family::Gi`, accepted separately. Its 27 keys (after `TreeCanopy`/`TreeCrown` move to Materials) are, for **Lights**: `LocalLights`, `LocalLightLimit`, `ColdLampBounds`, `EquipmentLights`, `AttachedLightShadows`, `AttachedShadowInner`, `PointShadows`, `PointShadowLimit`, `PointShadowDistance`, `PointShadowRefreshMs`, `PointShadowFacesPerFrame`, `PointShadowAdaptiveRefresh`, `ShadowRefreshCpuMs`; for **GI**: `GI`, `GIStrength`, `GIRays`, `GIBounces`, `GIFastBVH`, `GIBrightness`, `GIChunkRadius`, `GIDistance`, `GIDynamicProbes`, `GIPrelitMix`, `GIPreserveRigidRoomLight`, `GIProbeAhead`, `GIProbeMoveStep`, `GIThreads`.

The layer adopts D3D9's screen-lighting frame, every pass compiled from D3D9's HLSL:
- a half-resolution **lighting buffer**: `WorldLighting*`, plus a separate additive `WorldGI` pass;
- D3D9's **light history**: `RemovalSmooth` and `TemporalLight`;
- a half-resolution **local-lighting buffer**: batched `LocalDirect*`/`LocalFlash`, minus one `LocalLighting*` pass per shadowed light, whose cubes are drawn with D3D9's `LocalShadowVS/PS`;
- D3D9's **`WorldComposite`**, with its room, prelit and unlit variants selected by stencil marks. The layer writes those marks per draw through stencil-writing pipeline twins from the receivers' light banks in the client's per-draw data. The stock client keeps no stencil across its world pass (step 9), so the marks never survive there and interiors are Approximated, with the user's sign-off.

The composite replaces the Directional shadows apply whenever Lights or GI is on. Its AO, bloom, fog/haze, NightBrightness and dither inputs are neutral. The accepted AO/bloom pass runs after it, on a post-composite scene copy. The CPU side reuses shared code:
- `src/lights` selection, equipment lights and particle lights (D3D9's particle-light estimate is extracted into a shared header);
- D3D9's point-shadow scheduling, extracted into a shared header;
- the `src/gi` probe layout, centre (extracted), solver and atlas upload.

The existing layer paths are replaced in place: 64 authored lamps through Native's `PointLightingCatalogue`, one shadowed lamp, a 27-probe `Regs` grid, and one equipment lamp for fog. Lamp fog stays a Fog-family feature. The last two steps flip `familyAccepted[Lights]` and `[Gi]`, each after its own review.

Areas touched: `src/vklayer/`, `src/lights/`, `src/gi/`, `src/world/` (extractions only), `scripts/build_vulkan_layer.py`, `scripts/benchmark_gameplay.py`, layer tests, `docs/x64-vulkan-parity.md`, `docs/x64-vulkan-layer.md`, `docs/plans/x64-vulkan-layer-migration.md`, `docs/changelog.md`.

## 2. Conventions and overrides

### Conventions

- **Verified at** `main` = `e843d3a7`. Dirty tree: untracked `CMakeLists.txt`, `CMakePresets.json`; neither affects this plan. All `path:line` citations are at that commit. Steps 10 and 12–18 and the acceptance criteria were re-checked at `main` = `5b6befcc`; lines have moved since `e843d3a7` (steps 1–9 and later commits), so locate each cited code location by its symbol.
  - Slices 1–3 are in place: `vulkan-layer-d3d9-parity.PLAN.md` (shared settings, `NORTHLIGHT_VKLAYER_EVIDENCE` gate, panel, `GpuBudgetMs`, tracker + `tests/test_vklayer_parity_inventory.py`), `.ao-bloom.PLAN.md` (accepted) and `.shadows.PLAN.md` (accepted).
  - `nlvk::Family` (`src/vklayer/vklayer_logic.h:211`) is `{AoBloom,Sky,Fog,Shadows,LightsGi,Materials,ScreenWeather,Tideglass,Hdr,Settings,Count}`, and `familyAccepted` (`:212`) is `{true,false,false,true}`.
  - `familyOn(f,evidence)` is at `:225`. Evidence tokens are the enumerator names, case-insensitive (`familyToken` `:228`).
- **Reference**: the x64 D3D9 proxy (`src/proxy/`, driving `src/world`, `src/lights`, `src/gi`, `src/shadows`) defines which features exist and how they look. Native Vulkan is not the reference.
  - The requirements ask for feature parity, not implementation parity. For this family the user chose to adopt D3D9's screen-lighting frame (Overrides), because only that frame makes lamps, GI, interiors and shadow interact as on D3D9.
  - Where Direct3D and Vulkan conventions differ (depth range, descriptors, render passes, MRT, cube views, stencil), the layer follows Vulkan's.
  - Check a key's behaviour on the D3D9 path, never on `src/d3d11/`. The reference is the **x64** proxy: code stubbed on `_WIN64` is not part of it (native scene lights, below).
- **Approach** (user decision): change the existing layer paths in place; no second path.
  - This is safe for requirement 4a because every feature of this family is gated today (`src/vklayer/shared_quality.h:106-118`).
  - Every change stays behind `on(Lights)` / `on(Gi)` until its acceptance step.
  - Never change what runs for players while both gates are off. In particular, the accepted Directional shadows apply and AO/bloom order stay exactly as they are unless Lights or GI is on (step 8).
- **D3D9 frame this family reproduces** (half resolution = `w/2 × h/2` unless noted), in order:
  1. **Lighting buffer** (`src/world/world_screen_lighting.h:166-275`): `raw` and `baseline`, both RGBA16F, half-res (`:121-123`, viewport `:220-222`); optional MRT2 `prelit` daylight (`:216-218`).
     - Shader pick (`:200-201`): `unshadowed` when directional shadows are off (`:174`), else `resolvedLighting` when `softResolved`, else `MoonCloud`/`WorldLighting`.
     - `resolvedLighting` is `WorldLightingSoft`, or `WorldLightingShared` when the shared resolve is used (`src/world/world_directional_visibility.h:43-44,60,73`). It reads `DirectionalVisibility` s15 (point filter, `:202-209`).
     - `WorldLighting` itself samples `ShadowNear`/`ShadowFar` through `directionalShadowFiltered` (`shaders/world_effects_shadow_sampling.hlsl:41`), not `DirectionalVisibility`.
     - The layer always resolves visibility (slice 3, `static_sun_receiver.inl`), so it uses `WorldLightingSoft`/`Shared` on frames where that visibility was resolved and `WorldLightingUnshadowed` otherwise (step 5). It never uses `WorldLighting`/`MoonCloud`: the moon-cloud atlas is Sky-family (Overrides).
     - The pass loops over up to two celestial sources (sun, moon) with blend on after the first (`:224-240`), and binds the material s9 (point) and constants c73–c77 (`:211-214`).
  2. **GI** (`:256-269`): when GI is requested and not merged, a separate `WorldGI` pass (`shaders/world_effects_local_lighting.hlsl:6-33`, MRT: COLOR0 correction RGB, COLOR1 prelit).
     - Blend ONE/ONE unless `probeLamps`, `COLORWRITEENABLE=7`, s8 = previous probes.
     - **Merged GI** (`WorldLightingUnshadowedGI`, `world_effects_lighting.hlsl:230`) is used only when `unshadowedLighting && giRequested && gridActive<.5 && !probeLamps && !lunar` (`world_screen_lighting.h:178`).
     - `WorldLightingGI` is only a profiler label (`:247`), not an entry.
  3. **Light history** (`src/world/world_light_history.h:74-122`, called at `src/world/world_renderer.h:4661-4669`): `RemovalSmooth` (only with directional shadows, `:43-45,84-94`) into a smooth target, then `TemporalLight` into the pending slot of a 2-slot ping-pong. Each slot holds `light` RGBA16F and `distance` R32F (`:47-55`).
     - History is reused only when `accepts`: same map, camera moved ≤ 40 yards, no debug view (`:34-40`).
     - Linear history sampler for light, point for distance, clamp (`:150-157`).
     - The merged/zero-weight variants (`:167-182`) are DXVK instruction-slot optimisations, not looks; the layer uses the unmerged path.
  4. **Local-lighting buffer** (`src/world/world_local_lighting.h:190-230`), half-res (`:208,222`; `CurrentLocalLighting` RGBA16F, `world_renderer.h:2210-2211`):
     - Batches of 8 use `LocalDirect`, `LocalDirect1` for one light, or `LocalFlash` when `flashBatch=flashes(first,first+N)` (`:196,215-217`). Their rows are c36–43 pos, c44–51 colour and c52 info (count, strength, sunlit cut, glint gain).
     - Wide pairs use `LocalDirect16`, rows c84–99 / c100–115 (`:200-210`).
     - Glint variants come from `batchReflection`. Every pass is scissored (`scissor_.apply`).
     - `LocalDirect` reads `BaselineLighting` s12 (from pass 1) and `WaterMask` s11 (`waterDistance`, `shaders/world_effects_geometry.hlsl:21,166`), so pass 1 must come first.
     - Then one `LocalLighting*` pass per shadowed light (`shaders/local_light_effects.hlsl:186-240`) subtracts its occluded part.
  5. **Composite** (`src/world/world_composite.h:191-260`): `WorldComposite`, plus `WorldUnlitComposite`/`WorldPrelitComposite` room passes. These are chosen by stencil test on the bits that receiver draws wrote (`Bit 0x40` unlit, `PrelitBit 0x20`, `AuthoredBit 0x10`, `RoomRef[]`, `roomStencilMask`; `src/proxy/unlit_receiver.h:8-10,15-16,29-33`, passes `world_composite.h:226-258`), with `WorldProbeLamps` for the probe-lamp case.
     - The composite also applies AO (`shaders/world_effects_composite.hlsl:154,162,169`), fog/haze (`:10-32,120-132`), NightBrightness (`:244`), bloom (`:274-275`) and dither (`:269-277`). The layer feeds these neutral inputs (Overrides).
- **Sampler sets per entry** were measured while planning with glslang reflection: `tools/glslang-16.7.0/bin/glslang.exe -D -V -S frag -e <entry> --hlsl-dx9-compatible --target-env vulkan1.2 -Ishaders -q -o <scratch>.spv shaders/<file>`. Entries in the `world_effects_*.hlsl` parts compile through `shaders/world_effects.hlsl`, which includes them in order (a part alone fails on symbols such as `GridInfo`). Register = D3D9 sampler slot; aliases share a slot, so each pass needs its own table.
  - `WorldLighting*` / `WorldLightingUnshadowedGI` (16): Depth s1, BumpMaterial s9, WaterMask s11, NormalBuffer s14, ShadowNear s2, ShadowFar s3, LocalVisibility s13, ProbeMetadata s10, ProbeVisibility s7, ProbeR/G/B s4–6, ProbePrevious s8, DirectionalVisibility s15, ActorVisibility s12, SurfaceMoonCloudAtlas s0.
  - `WorldGI` (9): Depth, WaterMask, LocalVisibility, ProbeMetadata, ProbeVisibility, ProbeR/G/B, ProbePrevious, NormalBuffer.
  - `LocalDirect`/`LocalDirect16`/`LocalFlash` (5): Depth s1, BumpMaterial s9, WaterMask s11, NormalBuffer s14, BaselineLighting s12. `LocalDirect16` also takes `uniform float4 LampPos[16]:register(c84)`, `LampColor[16]:register(c100)` (`world_effects_local_lighting.hlsl:116`).
  - `LocalLighting*` (6): LocalDepth s0, LocalCube/LocalResolved s1 (`samplerCUBE`), LocalWater s2, LocalNormals s3, LocalBaseline s4, BumpMaterial s5. Own constants c0–c13 (`local_light_effects.hlsl:3-22`).
  - `LocalShadowPS` (1): LocalAlpha s0. MRT output `native` + `depth`; `LocalMaterial` c0, `LocalSphere` c1 (outer², half-texel skew of the face matrix, inner², `:26-28,31,51-72`). The inner radius for `Attached` lights is `attachedShadowInner·.01` (`src/world/world_point_rendering.inl:845-847`).
  - Vertex entries: `LocalShadowVS` (`:34`, rigid) and the palette-skinned caster VS (`:41-48`; `PaletteProjection` c0–3, `CasterPalette[248]` c4, `CasterPaletteInfo` c252). The layer uses only `LocalShadowVS` (step 13).
  - `WorldComposite` (and its variants) (13): Depth, WaterMask, EffectCoverage s7, Scene s0, CurrentDistance s15, LightingBuffer s8, BaselineLighting s12, AmbientOcclusion s10, PrelitDaylight s14, CurrentLocalLighting s3, HdrLinearBase s2, DitherNoise s2, FogBuffer s9.
  - `TemporalLight` (11): Depth, WaterMask, LightingBuffer s8, BaselineLighting s12, Scene s0, AmbientOcclusion s10, NormalBuffer s14, CurrentDistance s15, SmoothedLighting s9, DepthHistory s15, LightHistory s14.
  - `RemovalSmooth` (7): Depth, BaselineLighting, Scene, AmbientOcclusion, NormalBuffer, LightingBuffer, CurrentDistance.
  - The layer's host descriptor set has 16 sampler bindings (0–15), Regs UBO at 16, SSBO at 17, and nothing at 32+ (`src/vklayer/vklayer_device_state.inl:89`, `effect_host.inl:48-52`). Every pass above fits in 16 with its own table. A table may never use `PARKED_SAMPLER_BINDING=32` (`scripts/build_vulkan_layer.py:450`) for a sampler the entry reads.
- **Reuse split** (requirement 5a):
  - **GPU math** comes from D3D9's HLSL, compiled to SPIR-V by `scripts/build_vulkan_layer.py`. D3D9's HLSL files are not edited, and these functions are never hand-ported to GLSL.
    - Prior art: `compile_hlsl_fragment` `:148-157` (single `float4` output, `uv` input only) and `directional_shadow_source` `:453-485` (regex `^sampler2D (\w+)` at `:484`; it does not match `samplerCUBE`). Also `DIRECTIONAL_SHADOW_BINDINGS` `:446`, and `replace_once`-checked source edits as `compile_matched_ao_bloom` `:314-332`.
    - Constants live in `[[vk::binding(16,0)]] cbuffer Regs` at D3D9 row numbers.
    - D3D9's own build of `local_light_effects.hlsl` is `scripts/shaders/compile_local_light_shaders.py` (manifest checked in `scripts/build_renderer.py:235`). It is not edited.
  - **CPU logic** comes from D3D9-free shared headers:
    - `src/lights/world_local_lights.h`: `Light` `:19`; kinds 1 WMO / 2 M2 / 3 authored; flags `NativeSceneEmitter=128`, `Attached=512`; `Cache::loadLights`.
    - `src/lights/local_light_selection.h`: `Tracker::update` `:164`, `Capacity=128`, `Slots=136`, `DirectBatchSize=8`, `FadeSeconds=.4`.
    - `src/lights/local_light_batches.h`: `arrange` `:87`, `wide`, `unite`.
    - `src/lights/equipment_lights.h`: `light` `:110`, `Tracker` `:114` with `attachedShadows` `:116`, `observe`, `publish`, `decodeBank`, flags `:287` (`publish`; `:250-255` is the native-scene loop, empty on x64).
    - `src/lights/particle_lights.h`: `Draw` `:69`, `publish` `:168`.
    - `src/lights/point_light_shadow.h`: `RefreshSchedule` `:34`, `MaxLights=128` `:172`, eligibility `:174`, `selectMany` `:185`, `SelectionTracker::update` `:235`.
    - `src/lights/point_shadow_clip.h`: `faceMatrix` `:64`.
    - `src/shadows/shadow_refresh_budget.h`: `NorthlightShadowRefreshBudget` `:7`.
    - `src/gi/*`:
      - `world_probe_cache.h` `ProbeLayout`/`probeLayoutFor`/`configureProbeLayout` `:28-47`;
      - `probe_cascade.h`;
      - `world_gi.h`/`.cpp` `BVH::build(fast)`, `solveProbePrepared` `:1651`, `solveProbeMoving` `:1709`;
      - `gi_solve_pool.h` `:65`;
      - `world_dynamic_probes.h` `:88-109`;
      - `probe_texture_upload.h` `NorthlightProbeUpload::write` `:127-130`, `LocalVisibilityMirror::write` `:40`.
    - `src/core/quality_settings.h`: `localShadowLimit` `:331`, `giSolverThreads` `:342-343`, probe grid `:352`, `giChunkSide`/`giGeometryRadius` `:354-355`, `giIntensity` `:357`.
    - Receiver classification: `src/proxy/unlit_receiver.h` (`modelRoomProbeOcclusion` `:23`, `receiverMaskKind` `:26`, `roomStencilMask` `:29`, `roomAmbientLevel` `:34`, `receiverMark` `:174`, `RoomRef`) and `src/world/receiver_light_bank.h` (`lightingOverride` `:9`). `unlit_receiver.h` is not includable: `actor_deformation.h` (`src/replay/`) includes `draw_snapshot.h`, which includes `<d3d9.h>` (`src/world/draw_snapshot.h:2`). Its pure functions (`modelRoomProbeOcclusion`, `receiverMaskKind`, `roomStencilMask`, `roomAmbientLevel`, `RoomRef` and the mark bits) move into `src/world/receiver_light_bank.h`, which `unlit_receiver.h` then includes (step 9). Native Vulkan already reuses the bank rule (`src/proxy/renderer.cpp:5831` `vulkanModelRoomLevel`).
    - Not includable: `src/proxy/particle_draw_state.h` includes `<d3d9.h>` (`:3`), and `src/proxy/particle_light_capture.h` is D3D9-typed (`:31-70,224-257`). Its light estimate (`prepare` `:118`, sampling/known-energy filter `:325-397`, radius clamp `:401-402`, `flashRadius=1200` `:379`, `submit` `:407`) is extracted into a shared header (step 11).
    - Logic that lives only inside a D3D9-typed file (`world_point_rendering.inl`, `world_renderer.h`, `world_probe_atlas.h`, `particle_light_capture.h`) is extracted into a shared header (steps 4, 9, 11, 12, 14, 15), never copied.
  - **The layer keeps its own Vulkan resource code**: images, views, descriptor sets, render passes, the static caster mirror (`tideglass_static_mirror.inl`; `catalogue_point_shadow.inl` `cataloguePointCasters` `:5-66`), skinned/rigid actor replay (`actor_shadow_draw.inl`, `actor_shadow_device.inl`, `actor_selection.h`), the `.fg3` geometry loader (`local_probe_gi.inl:10-25`), and pipeline twins swapped at `CmdBindPipeline` (prior art: the terrain no-shadow twin, `.shadows.DECISIONS.md` task 6.1; the blob fade twin, task 7.1).
- **Shared-code rule**: edits to `src/world/`, `src/lights/`, `src/gi/`, `src/shadows/`, `src/core/`, `src/proxy/` must leave D3D9 output unchanged. Steps that edit shared code: 4, 9 (Part B only), 11, 12, 14, 15. Check:
  - `src/generated/compiled_shaders.h` byte-identical: `python scripts/shaders/compile_shaders.py` then `git diff --exit-code src/generated/compiled_shaders.h`. This needs the `d3dcompiler_47` DLL located by `scripts/shaders/shader_compiler.py`; if it is missing, stop and ask the user.
  - `python scripts/run_tests.py --suite gpu --strict` with no failure beyond the baseline.
  - Each touched header's unit tests, e.g. `tests/test_local_light_trace.cpp`, `tests/test_equipment_lights.cpp`, `tests/test_particle_lights.cpp`.
- **D3D9 behaviour this family must match** (`src/core/quality_settings.h`, presets {Quality,Balanced,Performance}):
  - **`LocalLights`** 0..1 {1,1,1} `:304`; **`LocalLightLimit`** 0..128 {64,64,64} `:188`.
    - Per-frame list (`src/world/world_atmosphere_frame.inl:65-81`): `equipmentLights.attachedShadows=…` `:65`, `observeScene` `:66` (empty on x64), `publish` `:68`, `localLightTracker.forgetSorted` `:71`, `particleLights.publish(…)` `:74`, `localLightTracker.update(*currentLights,cam,quality.localLightLimit,dt,continuous,&localScissorView,particleLights.output,immediate)` `:80`, `NorthlightLocalLightBatches::arrange` `:81`.
    - `currentLights` = every kind (1, 2, 3) from the world-cache FGL1 file (`world_build_pipeline.inl:90`, reader `world_local_lights.h:86,116`). The layer today admits only kind 3 (`catalogue_lamps.inl:22-24`) and caps at 64 (`catalogue_lamps_state.h:10`, `shared_quality.h:109`).
    - D3D9 has no underwater, indoor or sky condition on local lights: the local-lighting buffer exists when `debug==0&&(localDirectCount||pointReady)` (`world_renderer.h:4699`).
  - **`EquipmentLights`** 0..1 {1,0,0} `:241`: `equipmentLightsOn()` = `localLights && (menuDomain || equipmentLights) && localLightLimit` (`world_renderer.h:2476`).
    - x64 sources: model shaders' light bank (`decodeBank`, `world_renderer.h:2498-2531`); particle/spell lights inferred from particle draw vertices (`particle_light_capture.h`: shader family `families_.at(vs)!=3` `:137`, position/colour/texcoord in stream < 4, method DEFAULT `:241-250`, 16/32-bit indices `:275`); sky flashes (`projectSky`, `world_atmosphere_frame.inl:67`).
    - **Native scene lights are not part of the x64 reference**: `readSelfLive` is a stub returning false on `_WIN64` (`src/world/world_context.h:80-86`), and `native_scene_lights.h` proves 32-bit client bytes (`:19`, `:276-282`).
  - **`AttachedLightShadows`** 0..1 {0} `:295`: `attachedShadows = pointShadows && attachedLightShadows && !menuDomain` (`world_atmosphere_frame.inl:65`). Draw-bank emitters without a scene identity then get `CastShadow|Attached` in `publish` (`equipment_lights.h:287`). **`AttachedShadowInner`** 0..200 {40} `:296` (inner radius above).
  - **Point shadows**:
    - `PointShadows` 0..1 {1} `:189` is drawn only when `effects.shadows` (`world_renderer.h:4488`), which requires `WorldShadows` (`:1802`).
    - `PointShadowLimit` 1..128 {64} `:246`: slots = `localShadowLimit` = min(LocalLightLimit, PointShadowLimit).
    - `PointShadowDistance` 8..192 {48} `:293`.
    - `PointShadowRefreshMs` 0..100 {0,33,33} `:190` (`RefreshSchedule::period`).
    - `PointShadowFacesPerFrame` 1..6 {6} `:205`.
    - `PointShadowAdaptiveRefresh` 0..1 {0} `:294`.
    - `ShadowRefreshCpuMs` 0..20 {3,3,2} `:318` (`world_point_rendering.inl:320-460,723-780`).
    - Cubes: 256² R32F colour + depth per light, 6 faces (`src/shadows/point_cube_cache.h:10`, `src/world/world_point_targets.h:28-49`). Caster shaders are `kLocalShadowVSShader`/`kLocalShadowPSShader` (`world_point_targets.h:28,34`).
    - Casters: static cache/terrain/live geometry (`world_point_rendering.inl:80-84,397-413,563`) plus replayed skinned and rigid actors (`:499-503,537-547`, `submitPointReplayFace` `:359,636`).
  - **`ColdLampBounds`** 0..1 {0} `:319`: replay bounds-build time on the first lamp-shadow frame. Layer: not built, Approximated (Overrides).
  - **GI**:
    - `GI` 0..1 {1} `:192`: probes when `gi && giStrength`.
    - `GIStrength` 0..240 {120} `:199`: `GridInfo.y`.
    - `GIRays` 16..64 {64,48,32} `:193`.
    - `GIBounces` 1..3 {3,3,2} `:194`.
    - `GIFastBVH` 0..1 {1} `:198`.
    - `GIDistance` 36..156 {76,52,52} `:207`: grid n, fixed per process.
    - `GIChunkRadius` 1..3 {1} `:309`: geometry radius 288·r yards, ±320 z, `world_region_build.inl:78-98`.
    - `GIProbeMoveStep` 8..16 {8,8,16} `:195`.
    - `GIProbeAhead` 0..48 {0} `:208` (`world_renderer.h:3197-3250`).
    - `GIThreads` 1..4 {1} `:197`: `SolvePool(threads-1)` below normal priority.
    - `GIBrightness` −100..200 {0} `:307`: `c66.y`.
    - `GIPrelitMix` 0..100 {100} `:310`: `c66.x`.
    - `GIDynamicProbes` 0..1 {1,0,0} `:196`: actor scene captured every 200 ms.
    - `GIPreserveRigidRoomLight` 0..1 {1} `:311`: rigid M2 room receivers get probe occlusion when `modelRoomProbeOcclusion(menu,family,skinned,preserve)` is true (`unlit_receiver.h:23-25`: `!menu&&family==3&&!skinned&&!preserve`; `family` is the receiver's shader family number, 3 = M2).
    - D3D9 has no outdoor or underwater condition on GI. The layer's `probeGiEnabled=…&&outdoorFog&&…&&!underwater` (`vk_layer_northlight.cpp:3017`) goes.
    - Solver flow (`world_build_pipeline.inl`): `probeSolveOrder` `:554`, moving solve when paths && actors `:587`, else `solveProbePrepared` `:588`; `relightCache.solve` `:497`; `coarseProbes.run` `:610`.
    - Atlas (`src/world/world_probe_atlas.h`, D3D9-typed): `Channels=5`, `Layers=2`; channel `n·n × channelHeight(n,i)` RGBA32F `:83-90`; local visibility RGBA16F `:92-95`; previous-blend RGBA32F, optional `:98-103`.
  - **`GpuBudgetMs`**: on this family D3D9 changes only one thing. Level ≥ 2 zeroes the reflection-glint score of every non-Moonwell light (`src/world/world_local_lighting.inl:45`). The layer matches exactly that, via `gpuBudgetLevel.load(std::memory_order_relaxed)` (`src/vklayer/effect_host.inl:321`).
- **Layer frame order with Lights or GI on**: scene copy (pre-AO) → lighting buffer → GI → light history → local direct → shadowed local lights → `WorldComposite` (+ room/prelit/unlit passes) over the scene → **post-composite copy** (`ao shadowed scene`; prior art: the slice-3 fix, `.shadows.DECISIONS.md:47`) → accepted AO/bloom composite reading that copy. The post-composite copy is always taken when the composite ran, whether or not AO/bloom are on. With both gates off, the slice-3 order is untouched.
- **Layer facts** (`e843d3a7`):
  - Settings mapping `shared_quality.h:106-118`; `AoSettings` `vklayer_logic.h:274-282`; panel gating `layer_settings_fields.h:34-36`; draw classes `vklayer_logic.h:71-78` (`MapObj`→`DrawClass::Wmo`).
  - `drawWorldEffects` in `vk_layer_northlight.cpp`: `directCatalogue` `:3016`, `probeGiEnabled` `:3017`, `catalogueLamps(...)` `:3025`, `localProbeGi(...)` `:3027`, `ownedFrame` `:3065`, `drawCatalogueLamps` `:3129`, `drawLocalProbeGi` `:3131`, `localFog` `:3163`, `appendEquipmentFog` `:3192`, `drawCatalogueFog` `:3193`.
  - Directional shadows apply: `static_sun.inl` (Native `StaticSunComposite.frag`; receiver/visibility from the compiled D3D9 entries in `static_sun_receiver.inl`; generated `directional_shadow.h`).
  - Files: `catalogue_lamps.inl` (selection `:4-40`, draw `:42-109`), `catalogue_point_shadow.inl` (casters `:5-66`, atlas `:68-133`), `equipment_fog.inl` (`appendEquipmentFog` `:20-88`), `local_probe_gi.inl` (`localProbeGi` `:77-123`, solver `:33-75`, draw `:125-176`), `local_probe_gi_state.h:12-13`, warm-up `pipeline_warmup_passes.inl:44`.
  - `PointLightingCatalogue*_frag.h` come from the build script's generic GLSL loop over Native sources (those sources stay; only the layer's uses go). `local_probe_gi.frag` is special-cased at `build_vulkan_layer.py:114`.
  - Actor roots per skinned draw: `actor_selection.h:96-98`.
  - Hooked device functions include `CreateShaderModule`, `CreateGraphicsPipelines`, `CmdBindPipeline`, `MapMemory`, `UpdateDescriptorSets`, `CmdBindDescriptorSets`, `CmdDraw*`.
- **Log lines**:
  - `scripts/benchmark_gameplay.py:742-751` parses `CATALOGUELAMPS active … count=`, `CATALOGUEPOINTSHADOW active … faces=6`, `LOCALPROBEGI active … probes=… spacing=8`, `LOCALPROBEGI catalogue bounce` and `STATICSUN active`. Any of these that this plan removes or reshapes is updated there in step 16.
  - New prefixes: `LOCALLIGHTS` (selection counts by kind), `POINTSHADOW` (slots, faces drawn, budget holds), `PARTICLELIGHTS`, `WORLDLIGHTING` (entry, merged GI), `LIGHTHISTORY` (accepted/reset), `RECEIVERMARK` (marks per kind, stencil fallback), `WORLDCOMPOSITE`, `LOCALPROBEGI` (n, cascades, solve ms, threads).
  - A per-frame decision is logged at most every 600 presents.
- **Tests**:
  - Pure logic: `tests/vklayer_logic.cpp` (driver `tests/test_vklayer_logic.py`). Panel filter: `tests/vklayer_settings_fields.cpp`. Tracker: `tests/vklayer_parity_inventory.cpp`.
  - Device tests: `tests/test_vklayer_gpu.py` + `tests/vklayer_gpu.cpp`.
    - Fixture build `NORTHLIGHT_VKLAYER_GPU_FIXTURE`; `write_quality_ini` under `NORTHLIGHT_TEST_SETTINGS_ROOT`.
    - `GATED_TEST_FLAGS` `:113`; `KWARG_FAMILIES` `:121-130`; `shared_settings` `:136-140`.
    - Family cases: lamps `:1796-1811`, catalogue fog `:1813-1835`, equipment fog `:1838-1857`, point shadow `:1861-1893`, probe GI `:1898-1925`.
  - Fixture-only knobs are `NORTHLIGHT_TEST_*`, read only under `#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE`.
  - New shared-header tests follow `tests/test_cascade_anchor.cpp` + `.py` (`# northlight-test: requires=zig`) in the `architecture` suite. New test files go in `tests/suites.json` and `tests/discovery.txt`.
  - Delete `out/test-output/test_vklayer_gpu` before a GPU run.
  - Validation, from the repo root:
    - `python scripts/run_tests.py --suite vklayer --strict`
    - `python scripts/run_tests.py --suite source --strict`
    - `python scripts/run_tests.py --suite architecture --strict`
    - `python scripts/run_tests.py --suite gpu --strict` after steps 4, 9, 12, 14, 15. Its baseline is recorded in the decisions log (taken at `02b9caf0`, after step 4; none was recorded before step 1). The failing test names live only in the ignored `out/gpu-baseline.log`; copy them into the decisions log at the next gpu run, so the comparison survives a fresh clone. A step passes when nothing fails beyond that baseline.
    - `python scripts/build_vulkan_layer.py` and `python scripts/package_vulkan_layer.py`. Also `python scripts/build_renderer.py --native-static` after steps 4, 9, 11, 12, 14, 15.
- **Branch overlap**: `gh pr list --state open` listed none when planned; re-run it before step 1. `upstream/codex/vulkan-stock-hdr-lab` (2 commits, not in `main`) changes `src/vklayer/vk_layer_northlight.cpp` (+217) and `vklayer_device_state.inl`. Keep edits to `vk_layer_northlight.cpp` to the `drawWorldEffects` branch points and hook bodies, and put new code in new `.inl`/`.h` files, so a later rebase stays small.
- **Evidence scene** (user decision): `ratchet`, 3 runs per case, 2560x1440, Quality preset with the accepted families' and this gate's keys at Quality values (unaccepted families stay off, so lamp fog stays off). Evidence switch `Lights` (step 17) or `Gi` (step 18; Lights is accepted by then, so it is on without its token), with `--effects 1`. Step 16 makes `layer_shadows_requested` (`scripts/benchmark_gameplay.py`) true for these switches too, so the client's shadow quality is staged to 0 and the layer owns sun and point shadows in these captures. For interiors, add one interior pose in the in-game A/B (step 17).

### Overrides

- **Approach: in place, D3D9 frame.** The requirements now say feature parity, not implementation parity. For this family the user still chose D3D9's screen-lighting frame (lighting buffer, `WorldGI`, light history, local-lighting buffer, room composite). Why: user decision; only that frame makes lamps, GI, interiors and shadow interact as on D3D9.
- **Two gates in one plan.** Requirement 10 lists "Local lights and GI" as one family. Actual: `Family::Lights` ("Local lights") and `Family::Gi` ("GI"), each accepted on its own. Why: user decision.
- **D3D9 composite replaces the shadows apply when Lights or GI is on.** With both off, slice 3's apply is unchanged. Directional shadows is re-reviewed on `ratchet` at the first acceptance (step 17). Why: user decision.
- **Neutral composite inputs.** D3D9's `WorldComposite` also applies AO, bloom, fog/haze, NightBrightness and dither. Actual:
  - The layer binds a 1×1 (0,0,0,1) `AmbientOcclusion` texel (AO in `.a`, bloom in `.rgb`; D3D9's neutral, `shaders/world_effects_geometry.hlsl:36`), fog/haze off (`CompositeWork` c80.x = 1 so the fog buffer is never read, `world_effects_composite.hlsl:121-122`; zero coverage, fog constants off), NightBrightness off (c19.rgb = 0, `world_effects_geometry.hlsl:45`; the layer's own NightBrightness pass keeps that look), and no dither (constant or a zero `DitherNoise`). `CompositeWork` c80.z stays 0: since `668f1800` it is D3D9's WDL ridge tint (`applyRidgeAtmosphere`), whose `Ridge*` rows c84–c87 and `WorldRidge*Composite*` entries belong to the Fog and Sky families; the layer already applies the ridge in its own world fog pass (`drawWorldFog`).
  - The accepted AO/bloom pass runs after the composite on a post-composite copy.
  - Fog, haze and NightBrightness wait for their families. Why: user decision; it keeps the accepted families' output and the requirement-4a gate.
- **Moon source and celestial weights wait for Sky.** D3D9's lighting buffer adds a second, moon source (`world_screen_lighting.h:225-228`). Since `668f1800` it also weights the sun's surface pass with `surfaceWeight(0)`: the celestial source weight plus a skybox fill between sunset and moonrise (`resolveSkyboxFill`, `world_renderer.h`), which also feeds c27.y, `RemovalInfo` c30 and c15.w. Both rest on Sky-family celestial state: the layer resolves moon direction and weights (`NorthlightCelestial::Context orbit` in `drawWorldEffects`) only under `foreverCelestial && celestialEffects`. So the layer draws the sun source only, at weight 1; the Sky plan adds the moon and the celestial weights. Why: user decision.
- **Probe GI sun follows the celestial weight.** Since `51476757` the layer's probe solve scales the sun term by `NorthlightCelestial::probeDirectWeight(orbit)` and drops it at 0 (`localProbeGi`), so a painted skybox key does not light probes between sunset and moonrise. D3D9 does not call `probeDirectWeight`; it keeps its GI request at the actual source weights. Step 14 keeps this rule, and the `GI` row is Approximated until the Sky family supplies D3D9's request. Why: user decision.
- **No moon-cloud lighting.** `WorldLightingMoonCloud` and `SurfaceMoonCloudAtlas` belong to the Sky family. The layer binds a neutral atlas and never picks `MoonCloud`. The Sky plan adds it.
- **Water mask neutral.** D3D9's `WaterMask` s11 comes from the D3D9 water adapter's mask pass (`WaterRenderer::maskTextureForDepth`, `src/water/water_renderer.h:113`, bound via `src/proxy/device_frame_effects.inl:104`), not from stock liquid draws. The layer binds a cleared image (no water) until the Tideglass plan wires its own mask. Lamps and GI may therefore light stock water surfaces; this is reviewed at step 17 and noted on the `LocalLights` row if visible. Why: user decision.
- **Interiors: probe, then build or approximate.** D3D9 proves unlit/prelit receivers from D3D9 bytecode (`unlit_receiver.h:64,150`) and the draw's light bank. The layer reads no light bank for static WMO or rigid M2 draws today: the only bank read is the actor replay rows at `BankRow=34` (`equipment_fog.h:11-12`, `equipment_fog.inl:55-70`).
  - Step 9 first runs a bounded evidence-client probe for the WMO/M2 per-draw light constants.
  - Found → the layer classifies by shader family (`DrawClass::Wmo`/model) and that bank through the shared `lightingOverride`/`roomAmbientLevel`/`receiverMaskKind`, with "prelit" = a WMO-family draw whose bank shows the override. Marks are written by stencil-writing pipeline twins.
  - Not found → the step stops after the probe. The interiors note on `LocalLights` becomes Approximated (lamps still light interiors, as ordinary receivers), and `GIPreserveRigidRoomLight` and `GIPrelitMix` (it reaches only prelit-marked receivers, `world_effects_lighting.hlsl:162`) become Dropped, since they then change nothing (requirement 4), all with the reason "the layer cannot read receiver light banks; interiors are composited as ordinary receivers", for the user's sign-off.
  - Outcome: the probe found the WMO bank rows (decisions log) and Part B was built, but every stock receiver pipeline keeps stencil load/store DONT_CARE, so no mark survives. The fallback applies, with the reason "the layer cannot read receiver light banks or keep stencil marks; interiors are composited as ordinary receivers".
  - Why: user decision.
- **RemovalSmooth with a layer distance target.** Beside the layer's world-normals pre-pass (`world_normals.frag`, RGBA16F half-res; a GLSL port that also feeds the accepted shadows apply, `static_sun.inl:264`, so it is not edited), a separate half-res pass compiled from D3D9's `WorldDistance` entry (`world_effects_temporal.hlsl:140`) writes an R32F distance target, so D3D9's `normalsProduceDistance` condition (`world_renderer.h:4632-4637`) selects RemovalSmooth + TemporalLight exactly as on D3D9. Why: user decision.
- **Light history: unmerged path.** D3D9 prefers `TemporalLightMerged`/`ZeroWeight` when instruction slots allow (DXVK optimisations). The layer runs `RemovalSmooth` + `TemporalLight`. Why: user decision; same look.
- **`TreeCanopy`, `TreeCrown` move to Materials and surface weather.** That plan builds the texture-keyed shader rewrite they need. Why: user decision.
- **`ShadowRefreshCpuMs` is a Lights key**, because D3D9 applies it only to point/local shadow refresh (`world_point_rendering.inl:723,780`).
- **Lamp fog stays Fog-family.** `catalogueFog`/`equipmentFog` also require `on(Family::Fog)` (step 2), so accepting Lights does not ship lamp fog early (requirement 4a).
- **Native scene lights not built**, because the x64 D3D9 proxy reads none (above).
- **`GIDynamicProbes` approximated.** D3D9 traces each actor's CPU-skinned triangles; the layer feeds one 1×1×2-yard box per skinned draw root into the shared `DynamicProbeLayer`. Row Approximated, reason "actor root boxes instead of skinned triangles". Why: user decision.
- **`ColdLampBounds` dropped, not built.** The key would change nothing on the layer, so under requirement 4 the row is Dropped (not Approximated), on the user's sign-off at step 17, reason "the layer's point-shadow cubes draw no actor casters and its GPU actor replay has no bounds build to lend time to". Why: user decision.
- **`GIPreserveRigidRoomLight` built when the step-9 probe succeeds.** With interiors classified, the key drives `modelRoomProbeOcclusion` as on D3D9 (sole caller `src/proxy/device_draw_preparation.inl:91-95`: the result feeds the authored receiver's room level into `authoredReceiverLighting`, which picks the mark). The marks are inert on the stock client (step 9), so it is Dropped with the interiors reason and the user's sign-off.
- **Particle lights not built.** Step 11's probe found the particle textures optimal-tiled (not CPU-readable), and D3D9's estimate needs CPU texture samples, so step 11 is skipped. `LocalFlash` batches stay wired but get no particle lights. `EquipmentLights` is Approximated with the note "spell/particle lights not built (particle textures are not CPU-readable)", on the user's explicit sign-off at step 17. Why: user decision.
- **Sky-flash lights wait for the Sky family.** The `EquipmentLights` row notes it.
- **Evidence scene**: `ratchet`. Why: user decision.

## 3. Steps

### Step 1 — Split the family gate, move tracker rows, gate the panel

- **What**: Replace `Family::LightsGi` with `Lights` and `Gi`, reassign the tree rows, and gate every remaining key.
- **Where**:
  - `src/vklayer/vklayer_logic.h` (`Family` `:211`, `familyAccepted` `:212`, `familyName` `:213-216`, `familyToken`), `src/vklayer/layer_settings_fields.h` (`gated()` `:34-36`), `src/vklayer/shared_quality.h:106-118`.
  - `tests/test_vklayer_gpu.py` (`KWARG_FAMILIES` `:121-130`), `scripts/benchmark_gameplay.py` (1 hit), `tests/vklayer_settings_fields.cpp`, `tests/vklayer_parity_inventory.cpp` (known family names), `tests/vklayer_logic.cpp`.
  - `docs/x64-vulkan-parity.md` (30 hits), `docs/x64-vulkan-layer.md` (3 hits).
  - Every form, found by `rg -n "LightsGi|Local lights and GI|lightsgi" --glob '!out/**' --glob '!docs/plans/vulkan-layer-d3d9-parity/*' .`. Plan files under `docs/plans/vulkan-layer-d3d9-parity/` keep the old name as history.
- **How**:
  - Enum: `{AoBloom,Sky,Fog,Shadows,Lights,Gi,Materials,ScreenWeather,Tideglass,Hdr,Settings,Count}`, with names "Local lights" and "GI". `familyAccepted` is edited by enumerator, never as a positional list: `Lights` and `Gi` start false and every other family keeps its current value (today `AoBloom` and `Shadows` true; a sibling slice such as Screen weather may have flipped its own entry first). `NORTHLIGHT_VKLAYER_EVIDENCE=LightsGi` becomes an unknown token (ignored and logged).
  - Gating: the Lights family is the 13 Lights keys, Gi the 14 GI keys.
    - Add to `gated()`: `AttachedLightShadows`, `AttachedShadowInner`, `PointShadowRefreshMs`, `PointShadowFacesPerFrame`, `PointShadowAdaptiveRefresh`, `ShadowRefreshCpuMs` (Lights) and `GIBrightness`, `GIChunkRadius`, `GIDistance`, `GIDynamicProbes`, `GIPrelitMix`, `GIPreserveRigidRoomLight`, `GIProbeAhead`, `GIProbeMoveStep`, `GIThreads` (Gi).
    - Move the existing eleven to their new family.
    - Do not gate `ColdLampBounds`: it stays `not built` with its current status until step 17 makes it Dropped (Overrides).
  - Tracker: Family column per key; `TreeCanopy`/`TreeCrown` → "Materials and surface weather"; "Layer today" of newly gated rows → `gated`.
  - `shared_quality.h` only renames the gate here (`on(Family::Lights)` for lamps/equipment/point shadows, `on(Family::Gi)` for `probeGi`); step 2 restructures it.
  - `KWARG_FAMILIES`: `catalogue_lamps`/`catalogue_lamp_limit`→`Lights`, `probe_gi`/`probe_gi_strength`→`Gi`, `catalogue_point_shadows`→`Lights,Shadows`.
  - Tests:
    - settings-fields: with `Evidence{}` all keys unavailable; with `Lights` only Lights keys; with `Gi` only GI keys; `ColdLampBounds` never.
    - logic: `familyToken`/parse round-trip for `Lights` and `Gi`; every family other than `Lights`/`Gi` has the same `familyAccepted` value before and after the split.
- **Depends on**: —

### Step 2 — Map every key into gated `LightSettings` and `GiSettings`

- **What**: Carry all in-scope keys into two structs in `AoSettings`, each behind its gate, with lamp fog also behind Fog.
- **Where**: `src/vklayer/vklayer_logic.h` (`AoSettings` `:274-282`), `src/vklayer/shared_quality.h:106-118`, readers in `src/vklayer/*.inl` and `vk_layer_northlight.cpp` (`rg -n "catalogueLamp|cataloguePointShadow|probeGi|equipmentFog" src/vklayer tests`), `tests/vklayer_logic.cpp`, `tests/test_vklayer_gpu.py` (`KWARG_FAMILIES`).
- **How**:
  - `struct LightSettings` (field `lights`):
    - `on` = `on(Lights) && localLights && localLightLimit`;
    - `limit` = `localLightLimit` (no 64 cap);
    - `equipment` = `on && equipmentLights`. D3D9 also enables equipment lights in menus (`localLights && (menuDomain || equipmentLights)`, `world_renderer.h:2476`) and disables attached shadows there (`!menuDomain`, `world_atmosphere_frame.inl:65`). First look for a menu/glue-screen signal the layer can read (frame state, client memory); if one is found, apply D3D9's rule. If not, menus follow the world rule, step 9 passes `menu=false`, and the `EquipmentLights` row notes it at step 17;
    - `attachedShadows`, `attachedInner`;
    - `pointShadows` = `on && worldShadows && pointShadows`;
    - `shadowLimit` = `NorthlightQuality::localShadowLimit(q)`;
    - `shadowDistance`, `refreshMs`, `facesPerFrame`, `adaptiveRefresh`, `refreshCpuMs`.
  - `struct GiSettings` (field `gi`):
    - `on` = `on(Gi) && gi && giStrength`;
    - `strength`, `rays`, `bounces`, `fastBvh`, `distance`, `chunkRadius`, `moveStep`, `ahead`;
    - `threads` = `NorthlightQuality::giSolverThreads(q, NorthlightStream::cores())`;
    - `brightness`, `prelitMix`, `dynamicProbes`, `preserveRigidRoomLight`.
  - Assign tuning fields only when the struct's gate is on; off → every field at its disabling value. This fixes the ungated `catalogueLampLimit` `:109`, `cataloguePointShadowDistance` `:113` and `probeGi*` tuning `:115-118`. Replace the old fields and update their readers.
  - Lamp fog: `catalogueFog = lights.on && worldFog && on(Family::Fog)`, `equipmentFog = lights.equipment && worldFog && on(Family::Fog)`. `KWARG_FAMILIES` `catalogue_fog`/`equipment_fog` → `Fog,Lights`.
  - Logic tests:
    - both gates off → every field disabled;
    - evidence `Lights` + Quality → Lights fields at D3D9 Quality values and `gi.on==false`;
    - evidence `Gi` → the reverse (rays 64, bounces 3, distance 76);
    - `LocalLightLimit=128` → 128;
    - `Lights` without `Fog` → `catalogueFog==false`;
    - `ColdLampBounds` changes nothing.
- **Depends on**: 1

### Step 3 — Compile D3D9's lighting, history, local-light, caster and composite HLSL to SPIR-V

- **What**: Generate every layer shader of this family from D3D9's source, one binding table per pass.
- **Where**: `scripts/build_vulkan_layer.py` (new `compile_world_lighting`, called from `compile_shaders` `:122-128`; per-pass binding tables), generated `world_lighting.h` with one accessor per entry (shape: the `directional_shadow.h` writer `:523-531`).
- **How**: Generalise `directional_shadow_source(transition, bindings)` (`:453-485`) into `rebind_source(source, table)`:
  - It rewrites every `sampler2D` **and `samplerCUBE`** declaration named in the table to `[[vk::binding(n,0)]]`.
  - It fails the build when an entry reads a sampler the table does not name. Use glslang `-q` reflection, as in Conventions ("Sampler sets per entry"), instead of parking it at 32.
  - It moves `register(cN)` globals into the `Regs` cbuffer at row N. The vertex entry `LocalShadowVS` gets its own `cbuffer` at a new vertex-stage uniform-buffer binding instead, also at D3D9 rows: its c0–c3 (`LocalFaceMatrix`) would otherwise overwrite the pixel shader's `LocalMaterial` c0 and `LocalSphere` c1, since `Regs` is one buffer visible to both stages (`effect_host.inl:50`). The caster passes use a descriptor-set layout with that extra binding.
  - `compile_directional_shadow`'s generated headers must stay byte-identical (diff them before and after).
  - Add a wrapper generator for entries that are not `float4 f(float2 uv)`:
    - MRT structs (`SV_Target0..n`) for `WorldLighting*`, `WorldGI` and `TemporalLight` (light + distance), and for `LocalShadowPS` (native + depth);
    - `SV_Position.xy` for `VPOS` inputs (composites);
    - `LocalDirect16`, whose wrapper declares `float4 LampPos16[16]`/`LampColor16[16]` in `Regs` at rows 84/100 and passes them as the uniform arguments;
    - vertex stage for `LocalShadowVS` (`local_light_effects.hlsl:34`). `LocalShadowPS` also reads `COLOR0` (`diffuse`, `:51`, used by the `LocalMaterial.x` 1–3 alpha modes), which `LocalShadowVS` does not write (`:33`); the wrapper adds a `COLOR0` output of opaque white, and every caster VS (also step 13's actor twin) pins its output locations to the ones `LocalShadowPS` reads.
  - Compile, with one table each (contents = the reflected set in Conventions, mapped to bindings 0..15):
    - `WorldLightingSoft`, `WorldLightingShared`, `WorldLightingUnshadowed`, `WorldLightingUnshadowedGI`, `WorldGI`;
    - `RemovalSmooth`, `TemporalLight`, `WorldDistance`;
    - `LocalDirect`, `LocalDirect1`, `LocalDirectGlint`, `LocalDirect1Glint`, `LocalDirect16`, `LocalDirect16Glint`, `LocalFlash`;
    - `LocalLighting`, `LocalLightingSoft`, `LocalLightingPcss`, `LocalLightingGlint`, `LocalLightingGlintPcss`;
    - `LocalShadowVS`, `LocalShadowPS`;
    - `WorldComposite`, `WorldPrelitComposite`, `WorldUnlitComposite`, `WorldProbeLamps`. The `*Hdr` entries belong to the HDR family.
  - Local passes (`local_light_effects.hlsl`) use rows c0–c13 of their own `Regs` upload, not the world rows.
  - Verify: `python scripts/build_vulkan_layer.py` builds; `compiled_shaders.h` is unchanged; a deliberately unlisted sampler fails the build (test the check once, then revert).
- **Depends on**: —

### Step 4 — Full light list from the cache and the shared tracker

- **What**: Admit every cache kind, select with D3D9's `Tracker` up to 128 lights, and arrange D3D9's batches.
- **Where**: `src/vklayer/catalogue_lamps.inl` (`catalogueLamps()` `:4-40`), `catalogue_lamps_state.h` (`Capacity` `:10`), new `src/vklayer/local_lights.inl` (+ state header), `src/world/world_local_lighting.inl:45` and a new function in `src/lights/local_light_selection.h`, `tests/vklayer_logic.cpp`, `tests/test_local_light_trace.cpp`.
- **How**:
  - Drop the `kind==3` filter (`:22-24`), but drop `RequiresNative` lights: D3D9 passes the list through `lightAttachments.apply` (`world_atmosphere_frame.inl:55`), which keeps them only with a native binding (`model_light_attachments.h:131-133`), and x64 has none. Keep the async `cache->loadLights` and region reuse.
  - `apply` also moves attached emitters to live positions from skinned-replay bone constants (`lightAttachments.observe`, `world_renderer.h:2801`). Before writing the selection, check whether the actor replay's bone rows (`actor_shadow_draw.inl:6-7`) can feed `observe`; build it if so, else attached emitters stay at their cache positions and the `LocalLights` row notes it at step 17. `model_light_attachments.h` reaches `<d3d9.h>` through `rigid_geometry.h`, so either path extracts the pure parts first, as step 9 does for `unlit_receiver.h`.
  - Per frame, call `NorthlightLocalLightSelection::Tracker::update(lights, camera, settings.lights.limit, dt, continuous, &scissorView, additional, additionalCount, immediate, immediateCount, sourceTime)` (`local_light_selection.h:164`), then `NorthlightLocalLightBatches::arrange`. `additional`/`immediate` are null/0 until steps 10–11.
  - Extract the glint rule of `world_local_lighting.inl:45` (level ≥ 2 → glint score 0 for non-Moonwell) into a pure function in `local_light_selection.h`. Both D3D9 and the layer call it; the layer passes `gpuBudgetLevel.load(...)` as the level. Update the `GpuBudgetMs` tracker row in `docs/x64-vulkan-parity.md`: it stays Approximated, but its reason drops "no level-2 reflection-source cut" and keeps "no CPU-bound check".
  - Tests: synthetic kinds 1/2/3 all admitted, a `RequiresNative` record dropped, limit honoured, batches equal `arrange` on the same input, glint function at levels 0–3.
  - Update the GPU lamps case (`tests/test_vklayer_gpu.py:1796-1811`): its second record is kind 2, which is now admitted as on D3D9, so it expects `CATALOGUELAMPS active map=Kalimdor count=2`, and its comment no longer says the stock emitter "must stay untouched".
- **Depends on**: 2

### Step 5 — Lighting buffer and `WorldGI` pass

- **What**: Draw D3D9's half-res lighting buffer (raw, baseline, optional prelit) with D3D9's entry choice.
- **Where**: new `src/vklayer/world_lighting.inl` (+ state header), `static_sun.inl` (`drawStaticSunApply` resolve split), `catalogue_lamps.inl` (normals pass moved out), `vk_layer_northlight.cpp` (`drawWorldEffects` branch point), `tests/test_vklayer_gpu.py`, `tests/vklayer_gpu.cpp`.
- **How**:
  - Images: `raw` and `baseline` RGBA16F at `w/2×h/2`, plus `prelit` RGBA16F when D3D9 draws prelit daylight (`world_screen_lighting.h:216`).
  - Inputs pre-pass, every frame the gate below holds, before the lighting buffer:
    - World normals: the existing `world_normals.frag` pass, unchanged, moved out of `drawCatalogueLamps` (`catalogue_lamps.inl:65-77`) into `world_lighting.inl`. When slice 3's static-sun path already drew them this frame (`static_sun.inl:264`), reuse that target instead of drawing twice.
    - Directional visibility: when the runtime `staticSun` condition holds (`vk_layer_northlight.cpp:3014`: `staticShadows`, outdoor, sun z > .15, not underwater, native-owned), slice 3's visibility resolve runs before this pass. Split it out of `drawStaticSunApply` so it can run without the `StaticSunComposite` draw that step 8 replaces; with both gates off, slice 3 keeps calling it exactly as today.
  - Entry choice, by what this frame produced (D3D9 also decides at runtime, `world_renderer.h:4213,4437`), never by `settings.staticShadows` alone:
    - visibility resolved this frame: `WorldLightingSoft` (or `Shared` when slice 3 uses the shared resolve), reading slice 3's resolved directional visibility image at the table's `DirectionalVisibility` slot (point/clamp) and `ActorVisibility`;
    - otherwise (shadows off, indoors, low sun, underwater): `WorldLightingUnshadowed`;
    - `WorldLightingUnshadowedGI` replaces it only under `world_screen_lighting.h:178`'s rule.
  - Source: the sun only, one pass with weight 1 and `firstSource` 0 (the `:224-240` loop with `sourceWeights[1]=0`). Its direction, direct and ambient colour come from the frame state every frame (`state.lightDirection`, `state.direct`, `state.ambient`, the values slice 3 copies to rows 16–18, `static_sun.inl:243-244`), not only on frames where the static-sun apply runs. The moon source waits for the Sky family (Overrides).
  - Constants c18–c27, c66, c73–c77, c82, c83 at D3D9 rows (`world_frame_constants.inl:105-117`, `world_screen_lighting.h:192-196,211-212`).
  - Neutral bindings: moon-cloud atlas; `WaterMask` cleared; `BumpMaterial` a 1×1 neutral image with material detail off (c73.x = 0, as D3D9 sets it without material detail, `src/world/world_screen_lighting.inl:22`; the Materials family wires the real material); probe slots a 1×1 zero image with `GridInfo.w=0` until step 14.
  - `WorldGI` pass, when `settings.gi.on` and not merged: blend ONE/ONE (off when `probeLamps`), RGB write only, MRT1 = prelit target.
  - Gate: runs only when `settings.lights.on || settings.gi.on`. Allocation failure skips the whole composite path for the frame (requirement 5) and falls back to slice 3's apply, logged.
  - Expose the buffer through a fixture debug view until step 8 consumes it.
  - GPU tests: the shadowed fixture's `raw` matches D3D9's expectation in lit vs shadowed halves; directional shadows off → `Unshadowed`; `StaticShadows=1` with the sun below z .15 → `Unshadowed`, and normals are still produced; both gates off → no images, output byte-equal to before.
- **Depends on**: 2, 3

### Step 6 — Light history (`RemovalSmooth`, `TemporalLight`)

- **What**: Smooth and accumulate the lighting buffer as D3D9 does.
- **Where**: new `src/vklayer/light_history.inl`, `tests/vklayer_logic.cpp`, `tests/test_vklayer_gpu.py`.
- **How**:
  - Two slots of {`light` RGBA16F, `distance` R32F} at half-res, with `pending`/`produced` ping-pong and `publish` exactly as `world_light_history.h:27-33,159-166`.
  - Put the accept rule (same map, camera delta ≤ 40 yards, no debug view, `lighting_` flag) in a pure `nlvk::lightHistoryAccepts` with a logic test. When it is false, invalidate and start fresh.
  - Distance: when D3D9's `normalsProduceDistance = lightingNeeded && applyDirectionalShadows && c[30].y>0` (`world_renderer.h:4632`) holds, a half-res pass compiled from D3D9's `WorldDistance` entry (`world_effects_temporal.hlsl:140`) writes the distance into `pending().distance` (R32F). `world_normals.frag` is not edited (Overrides). Then draw `RemovalSmooth` into a smooth RGBA16F target, followed by `TemporalLight` with its distance MRT left unbound, as `world_light_history.h:82-97` does.
  - When the condition does not hold: no RemovalSmooth, and `TemporalLight` writes the distance through its second target.
  - Sampler filters as `:99-114`. `AmbientOcclusion` is the neutral (0,0,0,1) texel (Overrides).
  - Constants as `world_frame_constants.inl` writes them: `PreviousView` c53–c56 and `TemporalInfo` c57.x = .75 when history is accepted, else 0 (`:26`; at 0 `TemporalLight` returns before accumulating, `world_effects_temporal.hlsl:158-159`); `RemovalInfo` c30.y = 1, .z = 1/summed source weight, .w = disc radius, when a lit source was drawn (`:160`). Logic test: accepted history gives c57.x = .75, a reset gives 0.
  - Steps 7 and 8 read the produced light.
  - Log `LIGHTHISTORY accepted|reset`.
  - GPU test: a static scene over 4 frames converges; a 50-yard camera jump resets.
  - Where: also `scripts/build_vulkan_layer.py` (`RemovalSmooth`, `TemporalLight` and `WorldDistance` tables; add `WorldDistance` to step 3's compile list).
  - GPU test addition: shadows on with c30.y>0 → RemovalSmooth runs (log); shadows off → TemporalLight writes distance.
- **Depends on**: 3, 5

### Step 7 — Local-lighting buffer: D3D9 direct batches

- **What**: Replace the Native `PointLightingCatalogue` draw with D3D9's `LocalDirect*`/`LocalFlash` batches into a half-res local-lighting buffer.
- **Where**: `src/vklayer/local_lights.inl`, `catalogue_lamps.inl` (`drawCatalogueLamps` `:42-109`, removed at the end of this step), `vk_layer_northlight.cpp` (`directCatalogue` `:3016`, draw `:3129`), `tests/test_vklayer_gpu.py` (lamps case `:1796-1811`), `tests/vklayer_gpu.cpp`.
- **How**:
  - Image: `CurrentLocalLighting` RGBA16F at `w/2×h/2`, cleared each frame it is used.
  - Per batch from step 4, follow `world_local_lighting.h:190-230`:
    - wide pairs → `LocalDirect16` (rows 84/100 + c52);
    - else `LocalFlash` when `flashes(first,first+N)`, `LocalDirect1` for one light, or `LocalDirect`;
    - glint variants when `batchReflection` picks one (with step 4's budget rule).
  - Blend additive, viewport half-res, scissor from `local_light_scissor.h` per batch.
  - Inputs: depth, `NormalBuffer` (step 5's inputs pre-pass), the neutral `BumpMaterial` with material detail off (step 5), `BaselineLighting` = step 5's baseline, cleared `WaterMask`.
  - Gate: `settings.lights.on`, with no outdoor/underwater condition. Only the indoor test (`state.outdoorFog`, `state.hazeInputs`) and `!underwater` go. The input guards of `outdoorSky` stay (`vk_layer_northlight.cpp:3010`: `s.masks`, `!s.debug`, `s.live`, `state.camera`, `state.sky`, `state.projectionLive`, `fullSdr`), so the passes never run without a live camera, projection or SDR target (requirement 5).
  - Remove the layer's uses of `PointLightingCatalogue_frag.h` (`catalogue_lamps.inl:1,78`).
  - Interim point-shadow branch, until step 13: while `settings.lights.pointShadows` is on, keep `drawCataloguePointShadow` + `PointLightingCatalogueShadow` (`catalogue_lamps.inl:83-95`, with its `CATALOGUEPOINTSHADOW active` log) as a small function of its own, but draw only the one shadowed lamp through it, and leave that lamp out of the `LocalDirect*` batches, so no lamp is lit twice. The point-shadow GPU case (`:1856-1888`) keeps passing. The rest of `drawCatalogueLamps` is removed.
  - The existing lamps case's final-image pixel check moves to the debug view until step 8 composites the buffer (step 8 restores it); its log check follows the new log line.
  - GPU test (`PointShadows=0`), read through the debug view: local light inside each lamp radius and none outside; `LocalLightLimit=1` → one lamp; gates off → no buffer.
- **Depends on**: 4, 5, 6

### Step 8 — D3D9 `WorldComposite` with neutral inputs, and the post-composite copy

- **What**: When Lights or GI is on, apply shadow, GI and local light with D3D9's composite, then hand a post-composite copy to the accepted AO/bloom pass.
- **Where**: new `src/vklayer/world_composite.inl`, `static_sun.inl` (apply branch), `ao_bloom_matched.inl` (input copy selection), `vk_layer_northlight.cpp` (`drawWorldEffects` apply point), `tests/test_vklayer_gpu.py`, `tests/vklayer_gpu.cpp`.
- **How**:
  - `useWorldComposite = settings.lights.on || settings.gi.on`, and only when steps 5–6 produced their images this frame. Step 7's local-lighting buffer is optional, as on D3D9 (`world_renderer.h:4699`): without it (Lights off, no lamps, GI alone) bind a 1×1 zero texel at `CurrentLocalLighting` and set c80.y = 1 (`world_composite.h:204-209`); otherwise slice 3's `StaticSunComposite` path runs unchanged.
  - Draw `WorldComposite` full-res over the scene with these inputs:
    - `Scene` = the pre-AO scene copy, **always taken** when the composite runs (also with AO and bloom off);
    - `LightingBuffer` = step 6's produced light; `BaselineLighting` = step 5's baseline; `PrelitDaylight` = step 5's prelit; `CurrentLocalLighting` = step 7's buffer;
    - `CurrentDistance` = step 6's distance; Depth.
  - Neutral inputs (Overrides): a (0,0,0,1) `AmbientOcclusion` texel (no occlusion in `.a`, zero bloom in `.rgb`; white would add full bloom at `:274-275`); `CompositeWork` c80 = (1, local buffer ? 0 : 1, 0, 0) as `world_composite.h:206` sets it (x = 1 keeps the fog buffer unread; a zero `FogBuffer` read with x = 0 would give `fog.a = 0` and a black image, `:263`); zero `EffectCoverage`; fog/haze constants off; c19.rgb = 0 (NightBrightness off; c19.w = probe spacing); a 1×1 zero `DitherNoise` (the composite adds its texel at `shaders/world_effects_composite.hlsl:277` and has no disable constant, so a zero texel makes the dither neutral); `HdrLinearBase` unbound-safe (the SDR path, not the `hdrMode` early return at `:264`); cleared `WaterMask`.
  - Then take the post-composite copy (`ao shadowed scene`, the slice-3 fix, `.shadows.DECISIONS.md:47`) and point the AO/bloom composite at it instead of the pre-AO copy.
  - The `STATICSUN active` log is not emitted on this path; log `WORLDCOMPOSITE active` instead.
  - GPU tests:
    - both gates off → output byte-equal to before this step on the shadows fixture;
    - Lights on with no lamps → shadowed fixture within tolerance of slice 3's output (log the difference for the step-18 review);
    - one lamp → lit;
    - AO on + one lamp → lamp light survives the AO pass (the regression this copy prevents);
    - AO and bloom off → composite still has a scene copy;
    - Lights off, Gi on (no local buffer) → the composite runs with the zero local texel and c80.y = 1, and the image is not black;
    - the existing lamps case (`:1796-1811`) gets back its final-image pixel check (step 7 moved it to the debug view).
- **Depends on**: 5, 6, 7

### Step 9 — Receiver classification and room/prelit/unlit composites

- **What**: Probe for WMO/M2 receiver light banks. If found, mark unlit, prelit and room receivers in stencil per draw and run D3D9's room composites by stencil test; if not, stop and record the approximation.
- **Where**: new `src/vklayer/receiver_marks.inl` (+ state header), `CreateGraphicsPipelines`/`CmdBindPipeline`/`CmdDraw*` call-outs in `vk_layer_northlight.cpp`, `world_composite.inl`, `vklayer_logic.h` (pure classifier), `src/world/receiver_light_bank.h` and `src/proxy/unlit_receiver.h` (extraction, Part B), `tests/vklayer_logic.cpp`, `tests/test_vklayer_gpu.py`, `docs/x64-vulkan-parity.md` (rows, if the probe fails).
- **How**:
  - **Part A — probe (bounded; evidence client, user-run).**
    - Under `NORTHLIGHT_VKLAYER_EVIDENCE=Lights`, log once per pipeline the per-draw record rows of `DrawClass::Wmo` and `DrawClass::Model` draws (non-skinned).
    - Method: the one that located the actor bank (`BankRow=34`, 44 floats, `equipment_fog.h:11-12`; reads in `equipment_fog.inl:55-70`).
    - Look for rows matching D3D9's bank layout. Native colour, ambient and direct each have RGB, as `lightingOverride(native, ambient, direct, model)` reads them (`src/world/receiver_light_bank.h:9`; it compares RGB, with a .02 threshold, `:19`). The reference ambient/direct are the frame's sky values that the layer already imports for the shadow apply. These are D3D9's `context.ambient/direct`, `world_renderer.h:2448`.
    - Accept the probe when, in a known interior (user-chosen pose) and outdoors on `ratchet`, the found rows give `lightingOverride==true` indoors and `false` outdoors on the same WMO family.
    - Record the rows, the client build and the evidence in the decisions log.
    - Not found within one evidence session → stop this step. Mark the interiors note on the `LocalLights` row Approximated and `GIPreserveRigidRoomLight`, `GIPrelitMix` Dropped (Overrides), reason "the layer cannot read receiver light banks; interiors are composited as ordinary receivers". Leave Part B unbuilt and ask the user for sign-off at step 17.
  - **Part B — classification and marks (only if Part A succeeded).**
    - Pure classifier `nlvk::receiverKind(class, bank, ambient, direct, menu, skinned, preserve)`:
      - `unlit` = the draw's shader-hash pair is classified unlit through the layer's manifest classification (the shape step 11 uses), standing in for D3D9's bytecode tag `kUnlitTag` (`src/proxy/renderer.cpp:5155`);
      - `authored = !unlit && lightingOverride(...)` (D3D9 never treats a tagged receiver as authored, `device_draw_preparation.inl:93`);
      - `prelit = class==Wmo && authored` (user decision);
      - no mark unless `unlit || prelit || authored`, as D3D9 marks only tagged or authored receivers (`device_draw_preparation.inl:100,105`): `receiverMaskKind(false, false, 0)` is the unlit mark (`unlit_receiver.h:27,175`), so an ordinary receiver must never reach it;
      - `kind = NorthlightUnlitReceiver::receiverMaskKind(prelit, authored, roomLevel)`. `roomLevel = roomAmbientLevel(bank)` only for rigid model draws for which `modelRoomProbeOcclusion(menu, family, skinned, preserve)` holds (pass the family number, `DrawClass::Model` → 3, as `device_draw_preparation.inl:91-92` passes `receiver.family`; never a `family==3` bool), else 0, as D3D9 passes it to `authoredReceiverLighting` (`src/proxy/device_draw_preparation.inl:91-95`, `world_renderer.h:2451`).
      - First move the pure functions of `src/proxy/unlit_receiver.h` into `src/world/receiver_light_bank.h` and have `unlit_receiver.h` include that (Conventions; `unlit_receiver.h` reaches `<d3d9.h>` through `actor_deformation.h` → `draw_snapshot.h`). D3D9 keeps calling them unchanged (shared-code rule); the layer includes only `receiver_light_bank.h`.
    - Marks are written by stencil-writing pipeline twins.
      - Build them at pipeline creation for receiver-class pipelines whose render pass's depth attachment has a stencil aspect (`effect_host.inl:527`: `D32_SFLOAT_S8`, `D24_UNORM_S8`, `D16_UNORM_S8`) and whose stencil `storeOp` is STORE. The host already requires depth `storeOp==STORE`, `effect_host.inl:178`.
      - Twin state: compare ALWAYS, pass REPLACE, write mask `Bit|PrelitBit|AuthoredBit` (`0x70`; never the name bit `0x80`). The reference is dynamic (`VK_DYNAMIC_STATE_STENCIL_REFERENCE`) when the pipeline allows it, else one twin per kind used.
      - Swap the twin in at draw time when `settings.lights.on || settings.gi.on`, as the terrain no-shadow twin does. Record the room levels marked this frame.
    - Clearing: D3D9 adds the stencil flag to the game's own depth clear while the frame has no marks, drops later stencil clears once marks exist, and disables marks when the game clears with those bits (`src/proxy/renderer.cpp:5089`). The client often records the world pass as secondary command buffers (`vk_layer_northlight.cpp:3348`), where the layer's primary cannot draw, so the layer resets bits `0x70` to 0 at the end of its own read-only room pass below, after the room composites, with a full-screen stencil-only draw (compare ALWAYS, pass REPLACE, write mask `0x70`, reference 0); the next frame then starts clean. On the first frame after marks turn on, the same draw runs once in a layer pass before the world pass. `vkCmdClearAttachments` is not used: it ignores stencil write masks and would also clear the client's own stencil bits.
    - Main composite: when marks exist this frame, `WorldComposite` itself runs in the read-only depth-stencil pass below with stencil test `(stencil & 0x70) == 0`, so marked receivers are left to the room passes, as D3D9 draws it under `NameMaskCompositeBind(maskBits)` (`world_composite.h:226-230`). In the fallback (no stencil) it runs unmasked as in step 8.
    - Reading: the room passes run after `WorldComposite` in a layer render pass that binds the client's depth-stencil image as a read-only depth-stencil attachment (`loadOp=LOAD`, `storeOp=STORE`, layout `DEPTH_STENCIL_READ_ONLY_OPTIMAL`). It draws `WorldUnlitComposite` and `WorldPrelitComposite` with stencil compare EQUAL on `roomStencilMask(levels)` and the unlit/prelit bits, as `world_composite.h:226-258` does (daylight info c81).
    - Fallback, all receivers ordinary, each logged once as `RECEIVERMARK fallback=<reason>`: no stencil aspect, stencil `storeOp` not STORE, twin creation failure, the depth-stencil image cannot be bound at the composite point (layout or usage), a client pipeline whose stencil write mask touches `0x70`, or a stencil clear (`loadOp=CLEAR` or `vkCmdClearAttachments` with the stencil aspect) between the first mark and the composite.
  - Tests (Part B):
    - logic: banks with and without override give D3D9's kinds (cases from `tests/prelit_receiver_gpu.cpp`), an ordinary bank on an unclassified shader gives no mark, and an unlit-classified shader gives kind 3; `GIPreserveRigidRoomLight` 0/1 changes the rigid M2 kind;
    - GPU: a fixture WMO draw with an override bank is marked and keeps its baked colour under a lamp, while an ordinary receiver is lit; the marks of frame N are gone in frame N+1 when the draw is absent; a no-stencil fixture, a `storeOp=DONT_CARE` fixture and a fixture pipeline writing stencil `0x10` → fallback logged, image as ordinary.
- **Depends on**: 8

### Step 10 — Equipment lights from light banks

- **What**: Feed D3D9's equipment `Tracker` from the layer's light-bank reads.
- **Where**: `src/vklayer/equipment_fog.inl` (`appendEquipmentFog` `:20-88`) → new `src/vklayer/equipment_lights.inl`, `tests/vklayer_logic.cpp`, `tests/test_vklayer_gpu.py` (equipment case `:1838-1857`).
- **How**:
  - Bank source: the actor replay ops flagged `equipmentBank` (`equipment_fog.inl:55`). The flag comes from `dev->fogSources` (`vk_layer_northlight.cpp:1015`), which holds Model-class pipelines with depth test+write, a single opaque attachment and `stockEquipmentBank(vertex.hash)` (`:951`, `nlvk::equipment_fog::singlePointShader`). The bank is 44 floats at `BankRow=34` (`equipment_fog.h:11-12`). Indirect ops are not read (`:57`).
  - Capture: bank capture, actor replay and the early spell stamp follow `equipmentFogWanted` today (`vk_layer_northlight.cpp`: the `equipment=boundEquipmentBank&&equipmentFogWanted` bind test, `earlySpellStamp` and the frame stamp), which is stored from `s.equipmentFog` and so needs `on(Family::Fog)`. Drive them from `settings.lights.equipment || equipmentFog`, so banks are captured while Fog is unaccepted.
  - Read point: `appendEquipmentFog` runs only in the lamp-fog branch after the lamp passes, stops at `!state.hazeInputs` and at `lights.count>=min(limit,64u)`, and keeps only the nearest of `ReadLimit=16` banks. The equipment read runs before `catalogueLamps` (whose `Tracker::update` call in `catalogue_lamps.inl` takes the equipment output as `additional`/`immediate` in place of today's `nullptr,0,nullptr,0`), without the 64-lamp cap, and passes every bank it reads on.
  - Projection evidence: `state.hazeInputs` (`frame_state.h`: projection and fog from one opaque draw) is not only an indoor test. It also gates the frame stamp (`spellFogOpenFrame`) and supplies `state.projectionRows`, which the bank read compares. First check whether a projection source that does not depend on fog (`state.projection` while `state.projectionLive`) can stand in for it; if so, drop the `hazeInputs` condition (D3D9 has none). If not, keep it and record in the decisions log that equipment lights need the frame's fog inputs.
  - `appendEquipmentFog` stays for lamp fog behind its Fog gate. Its `matchesAuthored` dedupe must not reject the equipment lights now in the selection.
  - Decode each bank the layer reads with `NorthlightEquipmentLights::decodeBank` and `observe(...)`, as `world_renderer.h:2526-2530` does.
  - `publish` with `attachedShadows = settings.lights.pointShadows && settings.lights.attachedShadows`; no `observeScene` input.
  - Then, as `world_atmosphere_frame.inl:69-74`: `forgetSorted`, `replaceFadingDuplicates`, `particleLights.publish(equipment output, …)`. Its `output`/`immediate` feed step 4's `additional`/`immediate`.
  - Lamp fog uses the selected list behind its Fog gate.
  - Gate: `settings.lights.equipment`.
  - Bank coverage is narrower than D3D9's, which admits any model shader its bytecode proof accepts (`NorthlightEquipmentLightProof::analyze`, `world_renderer.h:2490,2517`). The `EquipmentLights` row is therefore Approximated at step 17, reason "banks read only from the proven stock shader (Diffuse_T1:13); indirect draws skipped". Why: user decision.
  - Tests:
    - logic: a decoded bank yields `equipment_lights.h:110`'s light; `AttachedLightShadows=1` sets `CastShadow|Attached` on emitters without a native id, through `publish` (`equipment_lights.h:287`);
    - GPU: the equipment fixture lights the receiver through the direct pass, with Fog off.
    - The existing equipment-fog case (`STOCKM2FOGLIGHT` lines, "already-authored ignored" asserts) stays for lamp fog; where it asserts `'LOCALLIGHTS' not in log` or `dark == clear` for a duplicate bank, it follows D3D9's `replaceFadingDuplicates` instead.
- **Depends on**: 4, 7

### Step 11 — Particle lights through a shared estimate

- **What**: Infer spell and particle lights from particle draws as D3D9 does.
- **Where**:
  - New `src/lights/particle_light_estimate.h`, extracted from `src/proxy/particle_light_capture.h` (`:118`, `:325-407`). D3D9 calls it.
  - New `tests/test_particle_light_estimate.cpp` + `.py` (`architecture`), `tests/suites.json`, `tests/discovery.txt`.
  - New `src/vklayer/particle_lights.inl`; `CreateGraphicsPipelines`, `CmdDraw`/`CmdDrawIndexed` and `MapMemory` call-outs in `vk_layer_northlight.cpp`; `tests/test_vklayer_gpu.py`.
- **How**:
  - **Probe first** (bounded; evidence client, user-run, as step 9 Part A). D3D9's estimate needs world position and colour from the draw's vertex shader (`evaluateFast`, `src/proxy/particle_light_capture.h:319`), CPU samples of the particle texture and the pixel-shader proof (`:389-397`); without them a light is unknown and skipped. Under `NORTHLIGHT_VKLAYER_EVIDENCE=Lights`, log for classified particle pipelines whether vertex positions can be brought to world space from the draw's data and whether the bound particle textures are host-readable. Record the result in the decisions log. Not found within one evidence session → stop this step: particle lights are not built, the `EquipmentLights` row notes it at step 17, for the user's sign-off. Found → build the rest of this step, with those inputs feeding the shared estimate.
  - Extraction: move the vertex sampling, known-energy filter, cluster→light estimate, radius clamp `clamp(4*sqrt(extent2),128,1200)` and `flashRadius=1200` into pure functions over plain vertex arrays (position, colour, texcoord) and a draw descriptor. `particle_light_capture.h` keeps its D3D9 buffer reads and calls them.
  - Layer, at pipeline creation: record per pipeline the Vulkan equivalents of D3D9's predicates (`:137,241-250,275`):
    - position, colour and texcoord attributes in one binding < 4 (`VkPipelineVertexInputStateCreateInfo`);
    - a non-model shader family (the pipeline's shader-hash pair through the layer's manifest classification, `material_relief.inl:71,113` shape);
    - an additive or alpha blend.
  - Layer, at draw time for classified pipelines: read vertices and 16/32-bit indices from host-mapped memory tracked by `MapMemory`, within D3D9's per-draw limits. Run the shared estimate, submit `NorthlightParticleLights::Draw`, and `publish` as `world_atmosphere_frame.inl:74`. Flash-classified lights become flash batches, which step 7 draws with `LocalFlash`.
  - Non-host-visible buffers and unclassified pipelines are skipped and counted (`PARTICLELIGHTS skipped=n`, every 600 presents). Sky flashes are skipped (Overrides).
  - Gate: `settings.lights.equipment`.
  - Tests:
    - shared: synthetic additive triangles → one light per cluster, flash radius, clamp;
    - GPU (only when the probe succeeded): a fixture particle draw (new `NORTHLIGHT_TEST_PARTICLE_LIGHT` knob) adds light; a device-local buffer is skipped and logged.
- **Depends on**: 4, 7, 10

### Step 12 — Extract D3D9's point-shadow scheduling into a shared header

- **What**: Move the per-light refresh decision out of `world_point_rendering.inl` into a pure function.
- **Where**: new `src/lights/point_shadow_schedule.h`, caller `src/world/world_point_rendering.inl:320-460,723-780,845-847`; the existing `tests/test_point_shadow_schedule.cpp` + `.py` (`architecture`, already in `tests/suites.json` and `tests/discovery.txt`) are extended, not replaced.
- **How**:
  - Inputs: light record, `RefreshSchedule` state, now, mesh generation, replay count, invalidation, `pointShadowRefreshMs`, `pointShadowFacesPerFrame`, `pointShadowAdaptiveRefresh`, the adaptive hold's motion inputs, `NorthlightShadowRefreshBudget&`, the `Attached` flag and `attachedShadowInner`, and the frame's cold-cube count.
  - Outputs: the faces mask to draw, commit/hold, defer, and the inner radius (`pointAttachedInner`).
  - It calls `RefreshSchedule::due/commit/period`, `NorthlightPointShadow::FaceCycle` and `partitionFaces` (`point_light_shadow.h`; the faces mask comes from these) and `NorthlightShadowRefreshBudget::mayHold`; nothing is re-implemented. It includes D3D9's cold-cube cap (`coldCubeLimit` = 1 with ≥ 256 replays, else 2; a cold cube over the cap is deferred through `pointSelection.defer`).
  - `tests/test_point_shadow_schedule.py`, `tests/test_capture_skip_wiring.py` and `tests/test_render_thread_probe.py` assert `world_point_rendering.inl` source text in this region (`cycling=…`, `faceCycle.reset()`, the `faceCycle.advance()`/`schedule.commit` order). Update them to the new call shape, keeping what each asserts. D3D9 keeps computing its inputs and calls the function, with identical behaviour.
  - Tests: period with replayCount ≥ 256, face cycling 1..6, adaptive hold, budget hold, cold-cube cap 1/2, attached inner radius.
- **Depends on**: —

### Step 13 — Point-shadow cubes, D3D9 caster shader, shadowed light passes

- **What**: Replace the one-light atlas with D3D9's per-light 256² cubes, selection, scheduling, caster shader and `LocalLighting*` passes.
- **Where**: `src/vklayer/catalogue_point_shadow.inl` (`:68-133`) and its state header, `vk_layer_northlight.cpp` (`ownedFrame` `:3065`), `tests/test_vklayer_gpu.py` (point shadow case `:1861-1893`).
- **How**:
  - Caster constants: per face, the vertex buffer (step 3) holds the face matrix, and `Regs` holds `LocalMaterial` c0 and `LocalSphere` c1.
  - Images: one R32F image with `6·shadowLimit` layers at 256² (`CUBE_COMPATIBLE`; D3D9's cube is R32F, `world_point_targets.h:20,49`), and a 256² depth image. `LocalShadowPS` writes `native = depth.xxxx` to COLOR0 and `depth` to COLOR1 (`local_light_effects.hlsl:50-52`). Bind the cube face at COLOR0, whose `.r` is the depth `LocalCube` samples (`:123,157`). D3D9 binds a second target at COLOR1 only for its static-cache pair (`beginStatic` in `src/shadows/point_shadow_face_pass.h`, `COLORWRITEENABLE1`; `copyCachedBase` in `world_point_rendering.inl`); without that cache, leave COLOR1 unbound (write mask 0). Allocate on first use and release when point shadows turn off. Allocation failure disables point shadows and logs (requirement 5).
  - `src/shadows` was not re-read while planning beyond `NorthlightShadowRefreshBudget::mayHold(heldLastTime, ageMs, refreshPeriodMs)` (`shadow_refresh_budget.h:15`) and `CubeResolution=256` (`point_cube_cache.h:10`); check any other `src/shadows` helper before relying on it.
  - Before writing the passes, read D3D9's static-face cache (`point_cube_cache.h`, the `beginStatic` pair, `copyCachedBase`). Reuse it if the layer can keep a static base per face; otherwise record in the decisions log that each refresh redraws the static casters (an AC-12 cost risk).
  - Actor casters come from the actor replay, which runs only while `actorReplayWanted` (`vk_layer_northlight.cpp`, ActorShadows) is set. Check it first: drive it also from `settings.lights.pointShadows`, or record that actors cast lamp shadows only with ActorShadows on.
  - Per frame: `NorthlightPointShadow::selectMany(lights, count, camera, settings.lights.shadowLimit, previous, settings.lights.shadowDistance, false, view)` and `SelectionTracker::update`. Per slot, step 12's function picks the faces, and its cold-cube deferrals go to `SelectionTracker::defer`; each face is drawn with `faceMatrix` (`point_shadow_clip.h:64`). `NorthlightShadowRefreshBudget(targetMs, directional)` takes `ShadowRefreshCpuMs` and the frame's directional-shadow CPU time: pass the layer's measured CPU time of its directional shadow work if it has one, else 0, and record which in the decisions log.
  - Casters are drawn with D3D9's caster shaders from step 3, `LocalShadowPS` with `LocalSphere` c1 = (outer², half-texel skew, inner²) and `LocalMaterial` c0 as `submitPointReplayFace` sets them:
    - static mirror and terrain (existing `cataloguePointCasters`; keep its 16,384-face / 8 MiB snapshot budget and log when it is exceeded) with `LocalShadowVS`;
    - skinned actors through a cube-face twin of the directional actor replay's vertex rewrite (`nlvk::actor_shadow_spirv::vertex`, `actor_shadow_device.inl:71`), which projects with the face matrix and also writes the clip position to `TEXCOORD7` and a `COLOR0` (step 3), at the locations `LocalShadowPS` reads. D3D9's `LocalPaletteShadowVS` is not used: it needs a CPU bone palette and an instance stream (`src/shadows/shadow_palette_pass.h:80-83`), while the layer's replay reads bones from the client's buffers (`actor_shadow_draw.inl:6-7`);
    - rigid actors with `LocalShadowVS`, the draw's model matrix folded into the face matrix, since it multiplies raw `POSITION0` (`local_light_effects.hlsl:34-36`).
  - Then, per shadowed selected light: bind that slot's `VK_IMAGE_VIEW_TYPE_CUBE` view at `LocalCube`, constants c0–c13 as `world_point_rendering.inl` `renderPointLighting` sets them, and draw `LocalLighting` or `LocalLightingPcss` (D3D9's soft path creates `kLocalLightingPcssShader`, `src/world/world_point_lighting.h:40`; `LocalLightingSoft` is used only by capture replay; glint variants as D3D9 picks; filter per `SoftShadows`) into step 7's buffer with D3D9's subtractive blend, half-res.
  - Remove step 7's interim branch (`drawCatalogueShadowedLamp`) and the `PointLightingCatalogueShadow_frag.h` uses (`catalogue_point_shadow.inl:1`, `catalogue_lamps.inl`, its comment included). In `ownedFrame` (`vk_layer_northlight.cpp`), replace the `directCatalogue&&s.lights.pointShadows` term with this pass's own condition (`settings.lights.pointShadows` with at least one shadow slot selected).
  - GPU tests:
    - two shadowed lamps both cast; `PointShadowLimit=1` → one; `PointShadowFacesPerFrame=1` → one face per frame;
    - `AttachedLightShadows=1` gives an attached equipment light a cube whose inner sphere excludes the holder;
    - budget and missing-caster fixtures still pass.
- **Depends on**: 7, 8, 10, 12

### Step 14 — D3D9's probe layout, centre, solver and atlas; old GI path removed

- **What**: Replace the 27-probe grid with D3D9's `ProbeLayout`, centring, cascades and solve flow, upload the probes in D3D9's atlas layout, enable `WorldGI`/merged GI, and delete the old GI path. It is one step because the old draw (`drawLocalProbeGi`, `local_probe_gi.inl:125-176`) reads exactly 27 probes from `Regs` rows (`static_assert` `:129`), so it cannot outlive the new layout.
- **Where**: `src/vklayer/local_probe_gi.inl` (`:33-123`), `local_probe_gi_state.h`, `vk_layer_northlight.cpp:3017` (`probeGiEnabled`), new `src/gi/probe_centre.h` extracted from `src/world/world_renderer.h:3197-3250` (D3D9 calls it), new `tests/test_probe_centre.cpp` + `.py` (`architecture`), `tests/vklayer_logic.cpp`; new `src/vklayer/probe_atlas.inl`; new `src/gi/probe_atlas_layout.h` extracted from `src/world/world_probe_atlas.h` (`channelHeight` `:160`, sizes `:83-99`; D3D9 calls it); `local_probe_gi.inl` (`drawLocalProbeGi` `:125-176`), `local_probe_gi.frag`, `scripts/build_vulkan_layer.py:114`, `pipeline_warmup_passes.inl:44`; `tests/test_vklayer_gpu.py` (probe GI case `:1898-1925`).
- **How**:
  - Layout: `probeLayoutFor`/`configureProbeLayout`, with the grid from `GIDistance`. It is fixed at the first world frame; a later change needs a restart, which is logged.
  - Geometry: the `.fg3` loader with radius `giGeometryRadius` (288·`GIChunkRadius`, ±320 z); BVH with `fast = settings.gi.fastBvh`.
  - Centre: the extracted function (`GIProbeAhead`, `GIProbeMoveStep`).
  - Solve: `solveProbePrepared` (static) or `solveProbeMoving` (step 15), in D3D9's order, with the coarse cascade via `probe_cascade.h` and `settings.gi` bounces/rays. It runs on a `gi_solve_pool` of `threads-1` below normal priority, off the render thread. Point sources are, as on D3D9, every cache light within 520 yards of the probe centre without `RequiresNative`, with diffuse ×π (`world_region_build.inl:366-367`, fed as `sceneLights` at `world_build_pipeline.inl:474`). They come from their own async `cache->loadLights(map, eye, 520, …)`, as D3D9 loads them, not from step 4's load (which covers only `VisibilityEnd+MaxDistance` = 288 yards, `catalogue_lamps.inl:20`) nor from the `Tracker` selection, and do not depend on the Lights gate or `LocalLightLimit`.
  - Sun term: keep scaling it by `probeDirectWeight(orbit)` and dropping it at 0, as `localProbeGi` does today (Overrides). The night GPU case at the end of the probe GI block (`dark == clear`, `LOCALPROBEGI catalogue bounce map=Kalimdor points=1`) keeps passing; step 16 updates its log line if this step reshapes it.
  - In `probeGiEnabled`, remove the indoor test (`state.outdoorFog`, `state.hazeInputs`), `!underwater` and the `(state.lightDirection[2]>0.f||directCatalogue)` term (D3D9 has none). Keep the `outdoorSky` input guards as step 7 does. Then delete `directCatalogue` (after step 13 only probe GI reads it) and lift the `CatalogueLamps::Capacity` cap that `drawWorldEffects` still applies to `selectedLamps` for the fog and probe paths.
  - Images: 5 channels RGBA32F `n·n × channelHeight(n,i)`, local visibility RGBA16F, and previous-blend RGBA32F (optional: allocation failure → instant switch, logged once).
  - The extracted upload keeps D3D9's coarse-bank reuse: `upload(map, fine, coarseBank, …)` skips the coarse rewrite when the same immutable bank was uploaded last (`sameCoarse`, `world_probe_atlas.h:109-116`).
  - Fill host-visible staging with `NorthlightProbeUpload::write` and `LocalVisibilityMirror::write`, copy to the images, and bind them at each pass table's `ProbeR/G/B`, `ProbeVisibility`, `ProbePrevious`, `ProbeMetadata` and `LocalVisibility` slots.
  - Constants: `GridOrigin` c19 and `GridInfo` c20 (x n, y `giIntensity`, z shadow strength as `world_frame_constants.inl:111` writes it, w ready), `PassInfo` c24, `GIResponse` c66 (x `prelitMix·.01`, y `brightness·.01`), c82, c83, `AmbientLight` c18. c19.w is the probe spacing as D3D9 writes it; c19.rgb stays 0 (NightBrightness, Overrides), so night light is not added twice.
  - Step 5 then draws `WorldGI` (or merged `WorldLightingUnshadowedGI`) when `settings.gi.on`.
  - Delete the `Regs`-row probe path (rows 64–252), `local_probe_gi.frag`, its special case at `build_vulkan_layer.py:114` and the warm-up entry `pipeline_warmup_passes.inl:44`. Add warm-up entries for every pipeline of steps 5–9, 13 and this step.
  - Then run `rg -n "local_probe_gi_frag|RowsPerProbe|FirstRow|local_probe_gi\.frag" src scripts tests docs` and remove each orphan (in docs, update the sentence).
  - Logic tests: `GIDistance` 36/76/156 give D3D9's n; centre/move-step/ahead equal on fixed inputs; solve with 1 and 4 threads.
  - GPU tests: a lamp bounces light onto the fixture wall (the existing `catalogue bounce` assert); `GIStrength=0` removes GI; `GIBrightness=200` brightens. No `GIPrelitMix` case: the key is Dropped, since step 9's marks are inert on the stock client (Overrides).
- **Depends on**: 3, 4, 5, 9

### Step 15 — Dynamic probes from actor roots

- **What**: Extract D3D9's probe solve pass into a shared header, and feed its `DynamicProbeLayer` one box per actor root.
- **Where**: `src/vklayer/probe_gi.inl` (solver `probegi::solve`, `Worker`, request `probeGiRequest`), `probe_gi_state.h` (`Request`, `sameSolve`), `src/vklayer/actor_shadow_selection.inl` (`selectActorCasters`, the `paletteRoot` read), `actor_shadow_device.inl`, `vk_layer_northlight.cpp` (`actorReplayWanted`, `dev->actorSun.enabled`), `src/world/world_build_pipeline.inl` (D3D9 worker, about `:365-625`), new shared header under `src/gi/`, `tests/vklayer_logic.cpp`.
- **How**:
  - Extract first: `probe_gi.inl`'s static solve loop (the `solveStatic` / `probeSolveOrder` / `prefetchProbeGroup` / `touchValidity`+`putMissing` loop) re-implements D3D9's (`world_build_pipeline.inl`, the `order` loop before `dynamicProbes.apply`). Move that pass, with the dynamic `applyCached` on partial publishes and `apply` after the static loop, into one shared `src/gi` routine that D3D9's worker and the layer's solver both call. The two loops differ where the routine must take a parameter or callback: an invalid grid key throws on D3D9 and is skipped on the layer, they stop differently (D3D9's `obsolete`/`replaced` vs the layer's `superseded()`), and they publish on different cadences. D3D9 output must stay unchanged (shared-code rule; this is a gpu-suite step). `tests/test_progressive_gi_worker.py` slices D3D9's worker by exact source strings (from `r.light.points=sceneLights;…` to `if(!publishObsolete)solveRetries=0;`) and rewrites strings inside that slice; update it to the extracted routine and keep it passing, since it is the working proof that D3D9's worker is unchanged (the D3D9 GI GPU cases fail in the baseline).
  - Roots: the only root read today is in `selectActorCasters`, which runs only from `drawSunActors` under `settings.actorShadows` on the outdoor, sun-up path, and only for pipelines that have a sun-shadow variant (`dev->actorSun.enabled`, fixed at device creation from startup settings). So factor the root read (`paletteRoot` on each skinned draw with a bone, before the shadow budget's `select()`) out of `selectActorCasters` into a GI-owned walk of the actor replay that runs every frame while `settings.gi.dynamicProbes` is on, independent of ActorShadows, sun, indoors or underwater. It needs no sun-shadow variant (`skinnedActor` reads the draw record alone). It also reads roots of indirect (instanced) actor draws, per sub-draw through `readIndirect`, whatever the detail map; `selectActorCasters` drops those ops (recorded with count 0) and reads them only under the detail map.
  - Capture: actor replay capture depends only on `actorReplayWanted` (`replayActorDraw`). Add `gi.dynamicProbes` to it at all three store sites in `vk_layer_northlight.cpp` (the settings-change sites use `s.actorShadows`; the startup site uses `actorSunStartup`), so the key takes effect live, as D3D9 reads `GIDynamicProbes` live (`giActorWorkEnabled`). `dev->actorSun.enabled` gates only the shadow variants and needs no change.
  - Scene: every 200 ms build axis-aligned 1×1×2-yard boxes standing on each root, deduplicated by root, into a `NorthlightGI::BVH` with `fast = settings.gi.fastBvh`. Use `reset` on a geometry or lighting change and `observe` on an actor change, and solve moved probes with `solveProbeMoving`, as D3D9 does.
  - Request: carry the actor scene (or its hash and a shared pointer) on the solve request. `probeGiRequest` returns early when `sameSolve` holds and the geometry moved < `GeometryReuse`; an actor change must still re-pend the request, or a standing camera never sees actors move.
  - `GIProbeAhead` handedness: the layer passes a fixed `1.f` to `probeCentre` where D3D9 passes `projection[2]`'s sign (`world_renderer.h`, the `probeCentre` call). Check on the layer that with `GIProbeAhead > 0` the window leads the view direction: a logic test with a fixed camera and view direction, comparing the layer's `probeCentre` inputs with D3D9's for the same view and projection, passes when both centres are equal. Fix the sign source if not, and record the result in the decisions log.
  - Logic tests: two roots → two boxes; key off → no actor scene; an actor change with a still camera re-pends the request.
- **Depends on**: 14

### Step 16 — Evidence wiring and GPU coverage

- **What**: Make every key reachable in the GPU harness and the gameplay benchmark.
- **Where**: `tests/test_vklayer_gpu.py` (kwarg→key map, `KWARG_FAMILIES`), `scripts/benchmark_gameplay.py` (`x64-vklayer` evidence/`--effects`; layer log parser around `catalogue_lamps`/`catalogue_point_shadow`, the Effects=0 "no injected world effects" check, report names `CatalogueLamps`/`CataloguePointShadow`), `tests/test_gameplay_benchmark.py`, `src/vklayer/catalogue_lamps.inl` and `probe_gi.inl` (missing-cache logs).
- **How**:
  - Add kwargs for the new keys under `Lights` / `Gi`.
  - Add one GPU case per pass: lighting, history, direct, flash, shadowed, receiver marks, equipment, composite on/off, GI, dynamic probes (no particle case: step 11 is skipped). Add an all-off case (both gates off) that compares pixels against the pre-slice output, Directional shadows and AO/bloom as accepted, captured from the commit before step 1 (AC-6; step 8's check relied on the unchanged code path, not a golden image). Also cover what the decisions log records as untested: `PointShadowFacesPerFrame=1`, the attached-light inner sphere (`AttachedShadowInner`), a pixel check of the lighting buffer's lit vs shadowed result (step 5), and light-history convergence (step 6).
  - `--effects 1` with evidence `Lights` or `Gi` writes that gate's keys at Quality values (with `Gi`, the accepted Lights keys too), and `layer_shadows_requested` (and the matching staging check) is true when the evidence includes `Lights` or `Gi`, so these captures stage the client's shadow quality to 0. `tests/test_gameplay_benchmark.py` covers it.
  - Update the log parser and report names: the parser still matches the removed `CATALOGUELAMPS active` and `CATALOGUEPOINTSHADOW active … faces=6` lines, so the Effects=0 "no injected world effects" check passes whatever the layer draws. Parse `LOCALLIGHTS active`, `POINTSHADOW refresh`, `WORLDCOMPOSITE` and the GI line (`LOCALPROBEGI active … valid=N`, as step 14 left it) instead, and include them in that Effects=0 check. Add a directional-shadow check that accepts `WORLDCOMPOSITE` where the composite replaces `STATICSUN active`. Update `tests/test_gameplay_benchmark.py` to match.
  - AC-9's missing world cache: today the lamp load (`catalogue_lamps.inl`, `cache->loadLights`) and probe GI (`probe_gi.inl`, "Geometry unavailable … retry in 3 s") skip silently. Log once per map, e.g. `LOCALLIGHTS cache missing map=…` and `LOCALPROBEGI geometry missing map=…`, and assert both in a GPU case with no world cache.
  - No `debug.ini` key or `NORTHLIGHT_VKLAYER_*` variable outside the allow-list (`tests/test_vklayer_switches.py`).
  - Split: the Lights part needs only steps 5–10 and 13, so step 17 can run before GI lands. The GI part follows steps 14 and 15.
- **Depends on**: Lights part 5–10, 13; GI part 14, 15

### Step 17 — Accept Local lights (and re-review Directional shadows)

- **What**: Record Lights evidence and flip `familyAccepted[Lights]`.
- **Where**: `docs/x64-vulkan-parity.md` (rows, Receipts, Accepted families, Prior layer evidence "Local lights and point shadows"), `src/vklayer/vklayer_logic.h:212`, `docs/x64-vulkan-layer.md`, `docs/changelog.md`.
- **How**:
  - Run `scripts/benchmark_gameplay.py` on `ratchet`: 3 runs each of `x64-dxvk` and `x64-vklayer` at 2560x1440, evidence `Lights`.
  - Receipt: client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution, settings, FPS medians, ratio ≥ 0.98.
  - In-game A/B: Lights on vs off, same pose, outdoors and at one interior pose.
  - Ask the user to judge the side-by-side for Local lights, for interiors, and for Directional shadows under the new composite.
  - Only on sign-off: make the `Family::Lights` entry of `familyAccepted` true (it is an `inline constexpr` initialiser list, `{true,false,false,true}` today: extend it through the `Lights` position, keeping every other family's value). Rows become Matched, Dropped (tracker status literal "Dropped (signed off)"; `ColdLampBounds`, with its Overrides reason and the user's explicit sign-off), or Approximated with the Overrides reasons and every gap the decisions log records:
    - `EquipmentLights`: step 10's bank-coverage reason; spell/particle lights not built (step 11, Overrides); sky flashes wait for Sky; equipment lights need the draw's client fog rows (`readHazeInputs`), so a draw with client fog off gives none; menus follow the world rule (no menu signal in the layer, decisions log step 2).
    - `LocalLights`: the water mask if the review saw it; the interiors reason (step 9's marks are inert on the stock client); attached emitters stay at their cache positions (step 4 built no live positions: nothing in `src/vklayer` uses `lightAttachments`).
    - `PointShadows` / `AttachedLightShadows`: skinned and rigid actors cast no lamp shadows; static casters have no alpha test (cut-outs cast full rectangles); no static-face cache (decisions log step 13).
    - The `EquipmentLights` note and the interiors approximation each need the user's explicit sign-off.
  - Reword the leftover "Local lights and GI keys" comment in `src/vklayer/vklayer_logic.h` (AC-4). In the decisions log, add the client SHA-256 to the step-9 probe entry and copy there, verbatim, the bank-row layout recorded in the handoff ("row 27 rgb = native, row 28 rgb = direct. Models have the reverse order (row 27 = direct, row 28 = ambient).") (AC-9a). Add a Directional shadows receipt row for the re-review.
  - Lamp fog stays gated by Fog.
  - Update the layer guide (`docs/x64-vulkan-layer.md`): rewrite the "Catalogue point shadows" item ("resolves one authored lamp … draws the lamp unshadowed") for point-shadow cubes, and the "authored catalogue emitters (gated, Local lights)" wording of the "Catalogue lamps in fog" item: lamp fog and equipment fog need both Local lights and Fog (`shared_quality.h`, `catalogueFog`/`equipmentFog`), so say so there and in the gated-families list, which files them under Local lights only. Keep "`LocalLightLimit` (capped at 64 in the layer)" while it still holds for lamp fog.
- **Depends on**: 1–10, 12, 13, 16 (Lights part)

### Step 18 — Accept GI

- **What**: Record GI evidence and flip `familyAccepted[Gi]`.
- **Where**: as step 17, plus `docs/plans/x64-vulkan-layer-migration.md` (GI and dynamic-probe routes).
- **How**:
  - Run as step 17 with evidence `Gi` (Lights is already accepted) on `ratchet`, plus an in-game A/B with GI on vs off, outdoors and at the interior pose.
  - On the user's sign-off: make the `Family::Gi` entry of `familyAccepted` true, as step 17 does for `Lights`. Rows become Matched, Approximated (`GIDynamicProbes`; `GI`: the solve's light request uses the sun at `probeDirectWeight` only, without D3D9's moon `additionalDirections`, aurora, native sky visibility gain or skybox fill, Overrides; the geometry crop is centred on the camera, not D3D9's anchored centre, and sky radiance is the frame ambient (decisions log step 14); `GIProbeAhead` only if step 15's handedness check did not confirm it), or Dropped (`GIPreserveRigidRoomLight` and `GIPrelitMix`, since step 9's marks are inert on the stock client, with the interiors reason and the user's explicit sign-off).
  - Layer guide: "27 probes" is already gone (step 14). Remove "Enable `LocalLights` to include authored local lights in the probe solve" from the probe-GI item (GI loads cache lights whatever `LocalLights` is, as D3D9 does), and describe dynamic probes from step 15.
- **Depends on**: 14–17

## 4. Acceptance criteria

- [ ] AC-1 No new backend module exists. Code changes outside tools, tests and docs are in `src/vklayer/` and shared modules. `python scripts/package_vulkan_layer.py` still produces `version.dll` and `northlight/VkLayer_northlight.dll|.json`, and the package loads through the stub. → steps 3–15
- [ ] AC-2 Every key of this family has a tracker row naming its family ("Local lights" or "GI") and a status: Matched, Approximated with its reason (`GIDynamicProbes`, `EquipmentLights`, any other gap), or Dropped as AC-3 allows. `TreeCanopy`/`TreeCrown` are under Materials and surface weather. → steps 1, 17, 18 (`tests/test_vklayer_parity_inventory.py`)
- [ ] AC-3 The only Dropped entries in this family are `ColdLampBounds`, `GIPreserveRigidRoomLight` and `GIPrelitMix` (the last two because step 9's marks are inert on the stock client), each with its written reason and the user's explicit sign-off (requirement 4). → steps 17, 18 *(sign-off manual — leave unticked, report as pending)*
- [ ] AC-4 No `LightsGi` / "Local lights and GI" name is left outside the plan history: `rg -n "LightsGi|Local lights and GI|lightsgi" --glob '!out/**' --glob '!docs/plans/vulkan-layer-d3d9-parity/*' --glob '!docs/release notes/**' --glob '!docs/changelog.md' --glob '!tests/vklayer_logic.cpp' .` returns nothing. The excluded paths are release history and step 1's test that `LightsGi` is now an unknown token. At `5b6befcc` it finds 1 hit, the comment "Local lights and GI keys" in `src/vklayer/vklayer_logic.h`. → step 1; the comment is reworded at step 17
- [ ] AC-5 Changing any in-scope key in `northlight-quality.ini` or the panel changes the layer's output the way it changes D3D9's, with D3D9's range and default. → steps 2, 4–15 (logic and GPU tests); in-game *(manual — leave unticked, report as pending)*
- [ ] AC-6 Before its acceptance, every feature of a gate stays off for players in every preset. `NORTHLIGHT_VKLAYER_EVIDENCE=Lights` / `Gi` turns on only that gate's features. With both gates off, the Directional shadows output and the AO/bloom order are unchanged. Lamp fog stays off until Fog is accepted. → steps 1, 2, 5, 8, 9, 16
- [ ] AC-7 No `debug.ini` key or `NORTHLIGHT_VKLAYER_*` variable outside the allow-list drives this family. → step 16 (`tests/test_vklayer_switches.py`)
- [ ] AC-8 With `GpuBudgetMs` below the measured cost, the layer zeroes non-Moonwell glint at level ≥ 2 and changes nothing else of this family, as D3D9 does. → step 4 (logic test). Glint is not observable in game until the Materials family supplies `reflectionGain` (decisions log, step 7); the in-game check waits for it *(manual — leave unticked, report as pending)*
- [ ] AC-9 In each of these cases the client renders, and the affected part is skipped and logged: missing world cache, a depth attachment without stencil or with stencil `storeOp` not STORE, or a client that writes or clears the mark bits (receiver marks), or failed image allocation. → steps 5, 9, 13, 14, 16
- [ ] AC-9a Interiors: the step-9 probe result (WMO bank rows, client build) is in the decisions log, and because the stock client keeps no stencil marks, interiors are Approximated and `GIPreserveRigidRoomLight` and `GIPrelitMix` Dropped, with the reason "the layer cannot read receiver light banks or keep stencil marks; interiors are composited as ordinary receivers" and the user's sign-off. → steps 9, 17, 18 *(probe and sign-off manual — leave unticked, report as pending)*
- [ ] AC-10 Contact AO never erases lamps, GI or shadow: with Lights or GI on, the AO/bloom composite reads the post-composite copy. → step 8 (GPU test)
- [ ] AC-11 Each gate has a passing `vklayer` GPU test per pass, an in-game on/off A/B pair (outdoors and interior), and a user-judged matched `x64-dxvk` vs `x64-vklayer` run on `ratchet` recorded in Receipts. Directional shadows is re-judged under the composite. → steps 16, 17, 18 *(A/B and judgement manual — leave unticked, report as pending)*
- [ ] AC-12 For each gate's matched run, the median `x64-vklayer` average FPS of 3 runs is ≥ 98 % of the `x64-dxvk` median at the same preset, resolution and machine. → steps 17, 18 *(manual — leave unticked, report as pending)*
- [ ] AC-13 Every acceptance receipt records client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution and settings. → steps 17, 18
- [ ] AC-14 These suites pass: `python scripts/run_tests.py --suite vklayer --strict`, `--suite source --strict` and `--suite architecture --strict`. `--suite gpu --strict` fails nothing beyond the recorded baseline after steps 4, 9, 12, 14, 15. `compiled_shaders.h` is byte-identical, and `python scripts/build_renderer.py --native-static` builds. → every step
- [ ] AC-15 No layer file copies logic or shader source from a shared module or another backend:
  - selection, equipment lights, point-shadow scheduling, receiver classification, and probe layout/centre/solve pass/upload come from `src/lights`, `src/shadows`, `src/gi`, `src/world` (receiver classification from `src/world/receiver_light_bank.h`);
  - lighting, history, local-light, caster, GI and composite shaders are generated from D3D9's HLSL.
  - Check: `rg -n "PointLightingCatalogue|local_probe_gi_frag" src/vklayer scripts/build_vulkan_layer.py` returns nothing. At `5b6befcc` it finds 6 hits: `catalogue_lamps.inl` (a comment and the interim pass, step 13), `catalogue_point_shadow.inl:1` (step 13), `local_probe_gi.inl` (2) and `pipeline_warmup_passes.inl` (step 14). → steps 3, 7, 13, 14, 15
- [ ] AC-16 No generated layer shader reads a sampler outside its pass table, and no pass uses more than 16 sampler bindings: the build fails otherwise. → step 3
- [ ] AC-17 After acceptance, `familyAccepted[Lights]` and `familyAccepted[Gi]` are true, and the keys follow D3D9 defaults and presets for players. → steps 17, 18 *(only after the user's sign-off)*

## 5. Decisions log

When a settled decision deviates from or extends this plan, append one line — the decision and its why — to `vulkan-layer-d3d9-parity.lights-gi.DECISIONS.md` beside this plan, the moment it's settled.
