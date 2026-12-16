# Vulkan parity tracker

The standalone Vulkan layer (`VK_LAYER_NORTHLIGHT`, `src/vklayer/`) runs in the stock `WowClient64.exe`. Its reference is the x64 D3D9 proxy (`src/proxy/`): the proxy defines which settings keys exist and how they behave, and the layer follows the same shared files (`northlight-quality.ini`, `northlight-renderer.ini`, `water.ini`, `celestial-profiles.ini`, `shadow-range-profiles.ini`). Native Vulkan (`WowClientNorthlight64.exe`) is a reference only for the four layer extras `Puddles`, `PuddleFillSeconds`, `PuddleDrySeconds` and `ShortReflectionDistance`. [Architecture](architecture.md) · [Layer guide](x64-vulkan-layer.md) · [Layer design](plans/x64-vulkan-layer-migration.md) · [Gameplay benchmark](investigations/gameplay-benchmarks.md)

`tests/test_vklayer_parity_inventory.py` keeps this file complete: one row per in-scope key and per keyless family, a known family and status on every row, the File / section and Layer today columns equal to the D3D9 schema and the layer's panel filter, the accepted-families list equal to `nlvk::familyAccepted` in `src/vklayer/vklayer_logic.h`, and Matched only for an accepted family with a row in Receipts. It also checks that every key the layer marks running is read somewhere in `src/vklayer`.

## Status and acceptance

- **Pending** means the family is not accepted: gated features stay off for players. **Matched** means a user-judged run against the row's reference (`x64-dxvk` unless the row's Notes name `x64-d3d11`) is recorded under Receipts. **Approximated** means the layer differs from D3D9 in a way the Notes column states. **Dropped (signed off)** needs a written reason and the user's sign-off.
- **Layer today**: `running` = the layer runs this feature by default, driven by the key; `gated` = the key drives a feature that is off unless its family is accepted or the evidence switch is on; `not built` = no layer feature reads the key (the panel shows it greyed).
- A family is accepted when its features match D3D9 in a recorded run and the user signs it off. Each family plan flips its own entry of `nlvk::familyAccepted`.

## Accepted families

- AO and bloom
- Directional shadows
- Local lights
- GI
- Screen weather

## Gate

Features the layer runs by default keep running, now driven by the shared keys. Features that were opt-in stay off for players whatever the files say, and are on only when their family is accepted or `NORTHLIGHT_VKLAYER_EVIDENCE=1` (environment only; there is no `debug.ini` key). With the switch on, the shared keys drive the gated features; `Effects=0` still turns everything off. `debug.ini` keeps only the diagnostic allow-list (`near`, `far`, `fov`, `depthmax`, `live`, `debug`, `masks`, `hide`, `equipmentfogtrace`, `tideglassmagmabracket`).

## Settings keys

One row per unique key name. Per-zone `celestial-profiles.ini` sections and per-region `terrain_radius` count once, and `RegionalSlime` counts once for all areas. Families are a planning assignment; each family plan may move a row.

| Key | File / section | Family | Layer today | Status | Notes |
| --- | --- | --- | --- | --- | --- |
| `AOMethod` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Drives a running layer feature through `applySharedQuality`. Runs D3D9's own entries compiled from `effects.hlsl`; accepted, always on with `Effects`. |
| `AOQuality` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Drives a running layer feature through `applySharedQuality`. Runs D3D9's own entries compiled from `effects.hlsl`; accepted, always on with `Effects`. |
| `AORadius` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Drives a running layer feature through `applySharedQuality`. Runs D3D9's own entries compiled from `effects.hlsl`; accepted, always on with `Effects`. |
| `AOStrength` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Drives a running layer feature through `applySharedQuality`. Runs D3D9's own entries compiled from `effects.hlsl`; accepted, always on with `Effects`. |
| `ActorShadowBudgetMiB` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Budget bytes = MiB x 1048576; candidates are ranked by triangle count x 64 bytes because the Vulkan stream carries no buffer sizes. 0 = no cap. Approximated: ranked in triangles x 64 bytes, not buffer bytes. |
| `ActorShadowCpuMs` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Each `drawWorldEffects` is timed and feeds the shared `NorthlightGpuBudget::Controller`, which lowers the actor radius as on D3D9. Approximated: D3D9 passes `cpuLimited` from its replay and GPU-bound signals; the layer has neither and always lightens, so with a known idle replay thread D3D9 lightens less. |
| `ActorShadowDetail` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | 1024 map covering 24 yards around the pivot, resolved by D3D9's compiled `ActorShadow` and `ActorTiles` entries. Containment is tested on the palette root minus 2 yards of body, not on bounds (Approximated difference). |
| `ActorShadowRadius` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Effective radius from the shared `NorthlightGpuBudget::actorShadowRadius` and D3D9's `actor_shadow_selection.h` choose logic; the self-position is null in the layer. Approximated: `selfAt` is null, so the self-body radius test never applies. |
| `ActorShadows` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Approximated: rigid models already baked into the static tiles are also replayed as casters; D3D9 skips them via `rigidStaticCovered`, and the layer has no placement index (same depth, so only the cost differs). One-bone rigid models are classified at pipeline creation and cast like skinned ones, exempt from `MinSkinnedTriangles`. |
| `AntiAliasing` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AttachedLightShadows` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: skinned and rigid actors cast no lamp shadows; static casters have no alpha test (cut-outs cast full rectangles); no static-face cache. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `AttachedShadowInner` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `AuroraStrength` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `AutoBump` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpDistance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpGrass` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpModelMinPixels` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpModels` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpStrength` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpTerrain` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoBumpWalls` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoCavity` | northlight-quality.ini [Quality] | Materials and surface weather | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `AutoCavityStrength` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoDisplacementDetail` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoDisplacementDistance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoDisplacementStrength` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoHeightBalance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoHeightDetails` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoHeightPolarity` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoMaterialOcclusionDistance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoModelDisplacementDetail` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoModelDisplacementDistance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoModelDisplacementStrength` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoNormalFilter` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxDepth` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxDistance` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxShadowSteps` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxShadowStrength` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxShadows` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `AutoParallaxSteps` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `BlobShadowStrength` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | The decal is recognised by decoding its BC1/BC2/BC3 blocks on the host and running the shared `NorthlightShadowBlobModel::matches`. 1..99 fades the decal with a fragment SPIR-V variant (colour lerp(1, colour, strength/100)) built at pipeline creation, so a strength change needs a restart. Approximated: the fade is built at pipeline creation, so a change needs a restart. |
| `BlobShadows` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | 0 hides the decal whatever the strength and whatever `ShadowProvider` says. The filter is also active when the previous frame applied the sun shadow and `ActorShadows` is on. |
| `CelestialEffects` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `CelestialStyle` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `Clarity` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `ColdLampBounds` | northlight-quality.ini [Quality] | Local lights | not built | Approximated | Approximated: not built on the layer (greyed on the panel); the plan expects Dropped with the user's explicit sign-off, which is pending. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `ContactAO` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Drives a running layer feature through `applySharedQuality`. Runs D3D9's own entries compiled from `effects.hlsl`; accepted, always on with `Effects`. With a ready world the AO apply uses `Composite`'s upsample instead of D3D9's fold, and the pre-AO copy sits after probe GI. |
| `Diagnostics` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Pending | Drives the layer per-frame diagnostic logs and the late `GPUBUDGET` lines. |
| `DisableOriginalTerrainShadows` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | The stock terrain fragment SPIR-V is rewritten at pipeline creation with D3D9's shape rule (fails closed, logs `TERRAINSHADOW`); a no-shadow twin pipeline is bound while the shared `showOriginalTerrainShadows` rule says hidden. Approximated: with the key at 0 the stock shadow stays (no coverage variant, so terrain inside the maps is darkened twice). |
| `Effects` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Pending | Master switch: 0 turns every layer feature off, gated ones included. Ctrl+Shift+F10 toggles it for the session. |
| `EquipmentLights` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: spell and particle lights are not built; sky flashes wait for Sky; equipment lights need the draw's client fog rows, so a draw with client fog off gives none; menus follow the world rule (no menu signal in the layer); bank coverage is limited as in the decisions log (step 10). No recorded matched-run receipt yet, so no row of this family is Matched. |
| `ExperimentalHDR` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `FarShadowInterval` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Cadence comes from the shared `directional_refresh.h`. Approximated: 1024 maps with a 64-texel reuse margin instead of D3D9's 1280/128, and no `local-content` reason. |
| `FineHighlights` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `FoamStrength` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `FogCloudDensity` | northlight-quality.ini [Quality] | Fog and atmosphere | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `FogClouds` | northlight-quality.ini [Quality] | Fog and atmosphere | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `GI` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: the solve's light request uses the sun at `probeDirectWeight` only, without D3D9's moon, aurora, native sky visibility gain or skybox fill; the geometry crop is centred on the camera, not D3D9's anchored centre, and sky radiance is the frame ambient. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIBounces` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIBrightness` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIChunkRadius` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIDistance` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIDynamicProbes` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: the moving-actor correction uses at most 128 actor roots as 1x1x2 yd boxes, walked every 200 ms, not D3D9's full actor set. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIFastBVH` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIPrelitMix` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: the layer cannot read receiver light banks or keep stencil marks (the stock client keeps no stencil across its world pass); interiors are composited as ordinary receivers. The plan expects Dropped with the user's sign-off, which is pending. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIPreserveRigidRoomLight` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: the layer cannot read receiver light banks or keep stencil marks (the stock client keeps no stencil across its world pass); interiors are composited as ordinary receivers. The plan expects Dropped with the user's sign-off, which is pending. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIProbeAhead` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: the layer decodes only a +1 projection handedness, which matches D3D9 on stock data; the -1 branch is unreachable live. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIProbeMoveStep` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIRays` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIStrength` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `GIThreads` | northlight-quality.ini [Quality] | GI | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `Godrays` | northlight-quality.ini [Quality] | Fog and atmosphere | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `GpuBudgetMs` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Approximated | Layer uses `NorthlightGpuBudget::Controller` on its own pass time; level 3 cuts fog march steps 48 to 40. No CPU-bound check, so only Approximated. |
| `GrassShadows` | northlight-quality.ini [Quality] | Directional shadows | not built | Matched | D3D9 reads no `GrassShadows`; the layer matches by also ignoring it. Shown greyed on the panel. |
| `HDRAutoMaxEV` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRAutoMinEV` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRBloomStrength` | northlight-renderer.ini [Renderer] | AO and bloom | running | Matched | Scales the stock SDR gain. Zero disables either bloom radius. |
| `HDRContrast` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRDarkAdaptation` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRExposure` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRExposureMode` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRLegacyExpansion` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRLightAdaptation` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRMaxNits` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRPaperWhite` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRPeakMode` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRUIWhite` | northlight-renderer.ini [Renderer] | HDR and presentation | not built | Pending | HDR family; the layer reads no HDR value in this slice. |
| `HDRWideBloom` | northlight-renderer.ini [Renderer] | AO and bloom | running | Matched | Selects the shared wide filter for SDR highlights. Compact contact bloom remains the default. |
| `HorizonHaze` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `HorizonHazeBand` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `HorizonHazeStart` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `HorizonHazeTerrain` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `Lava` | water.ini [Water] | Tideglass | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `LocalLightLimit` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `LocalLights` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: the layer cannot read receiver light banks or keep stencil marks (the stock client keeps no stencil across its world pass); interiors are composited as ordinary receivers. Attached emitters stay at their cache positions (no live positions). No recorded matched-run receipt yet, so no row of this family is Matched. |
| `MinSkinnedTriangles` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | Skips small skinned draws by triangle count; rigid models are exempt. |
| `ModelNormalSampleGrid` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `NameMask` | northlight-quality.ini [Quality] | AO and bloom | running | Matched | Always on with `Effects`. D3D9's `c3` clip check is replaced by the world-pass restriction (screen UI and name plates draw in later passes) plus a per-draw full-world viewport test. |
| `NameMaskDebug` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Pending | Shows the name mask (50 % magenta over protected pixels) on the matched path; runs with AO and bloom. |
| `NearReflection` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `NearShadowInterval` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Cadence comes from the shared `directional_refresh.h`. Approximated: 1024 maps with a 64-texel reuse margin instead of D3D9's 1280/128, and no `local-content` reason. |
| `NightBrightness` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `OpenWaterCrestFoam` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `Palette` | celestial-profiles.ini [Appearance] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `PointShadowAdaptiveRefresh` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `PointShadowDistance` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `PointShadowFacesPerFrame` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `PointShadowLimit` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `PointShadowRefreshMs` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `PointShadows` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: skinned and rigid actors cast no lamp shadows; static casters have no alpha test (cut-outs cast full rectangles); no static-face cache. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `Preset` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Pending | Selects the shared preset; the layer reads it at start and applies panel changes live. |
| `PuddleDrySeconds` | water.ini [Water] | Tideglass | not built | Pending | Layer extra (Native Vulkan is the reference). |
| `PuddleFillSeconds` | water.ini [Water] | Tideglass | not built | Pending | Layer extra (Native Vulkan is the reference). |
| `Puddles` | water.ini [Water] | Tideglass | not built | Pending | Layer extra (Native Vulkan is the reference); water.ini key from `WaterSettings::Embedded`. |
| `RainDropSize` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives menu rain precipitation size through `applySharedQuality` (changes nothing on any stock backdrop, the reference included, because every catalogued climate is snow; covered by the GPU fixture). Reference: `x64-d3d11`. |
| `RainFog` | northlight-quality.ini [Quality] | Fog and atmosphere | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `RainLens` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `RainLensSize` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `RainLensStrength` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `RainRivulets` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `Reflection` | water.ini [Water] | Tideglass | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `ReflectionDistance` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `ReflectionResolution` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `ReflectionScenery` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `ReflectionSceneryDetails` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `RegionalSlime` | water.ini [RegionalSlime] | Tideglass | not built | Pending | Counted once; the per-area `[RegionalSlime]` entries share one row. |
| `RenderProfile` | northlight-quality.ini [Quality] | Settings, overlay and diagnostics | running | Pending | Drives the layer `EFFECTS gpu ms per pass` sample log. |
| `RippleStrength` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `Ripples` | water.ini [Water] | Tideglass | not built | Pending | Contact ripples are unavailable on the Vulkan layer. |
| `SandLens` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SandLensSize` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SandLensStrength` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `ShadowContactRadius` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | Feeds D3D9's `ShadowTuning` register c115 for the compiled receiver. |
| `ShadowDirectionSteps` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Approximated: static sun occlusion crossfades over one second at a direction step as D3D9 does, but fog shafts snap at the step because D3D9's fade entry is its whole fog (Fog family). |
| `ShadowPivotCorrection` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Uses the shared `shadow_pivot.h` `correct`. Approximated: `selfAt` is null (the layer has no captured self position). |
| `ShadowProvider` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | 0 leaves the client's own shadows: no Northlight cascades, actor map, terrain-shadow rewrite or blob fade. |
| `ShadowRefreshCpuMs` | northlight-quality.ini [Quality] | Local lights | running | Approximated | Approximated: runs D3D9's range and default through `applySharedQuality`, with the family's gaps listed on its main row. No recorded matched-run receipt yet, so no row of this family is Matched. |
| `ShadowSoftness` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | Feeds D3D9's `ShadowTuning` register c115 for the compiled receiver. |
| `ShadowStrength` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Feeds `ShadowTuning` c115 and D3D9's strength curve. Approximated: sun only (moon shadows come with the Sky family), the sun-elevation cut-off (`lightDirection.z > .15`) is kept, and the zone-grading coupling and the rain and cloud terms are deferred to Sky. |
| `ShortReflectionDistance` | water.ini [Water] | Tideglass | not built | Pending | Layer extra (Native Vulkan is the reference); added by the embedded settings schema. |
| `SkyCloudCoverage` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `SkyClouds` | northlight-quality.ini [Quality] | Sky, haze, celestial and colour | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `Slime` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `SnowFlakeSize` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives menu snow precipitation size through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SnowFrost` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SnowFrostStrength` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SnowLens` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SnowLensSize` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SnowLensStrength` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `SoftShadows` | northlight-quality.ini [Quality] | Directional shadows | running | Matched | 1 runs D3D9's compiled `DirectionalShadow` receiver; 0 runs a wrapper that calls the same filter in hard mode. A direction fade always uses the soft/transition entry. |
| `SpellFog` | northlight-quality.ini [Quality] | Fog and atmosphere | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `SpellLayer` | northlight-quality.ini [Quality] | Fog and atmosphere | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `SpellLayerClasses` | northlight-quality.ini [Quality] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `SpellTrace` | northlight-quality.ini [Quality] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `StaticCacheSlices` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Approximated: a no-op in the layer, which redraws each sun map in one draw with no persistent static cache to spread. |
| `SurfaceBlur` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `TreeCanopy` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `TreeCrown` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `Underwater` | water.ini [Water] | Tideglass | gated | Pending | Drives a gated feature: on only with `NORTHLIGHT_VKLAYER_EVIDENCE=1` or once the family is accepted. |
| `UnderwaterDaylight` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `UnderwaterScenery` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `UnderwaterVisibility` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `WaveCrestShape` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `WaveCrestSharpness` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `WaveSpeed` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `WaveStrength` | water.ini [Water] | Tideglass | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `Weather` | northlight-quality.ini [Quality] | Materials and surface weather | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `WeatherCameraMotion` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `WeatherMemory` | northlight-quality.ini [Quality] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `WeatherWindDirection` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `WeatherWindStrength` | northlight-quality.ini [Quality] | Screen weather | running | Matched | Drives a running layer feature through `applySharedQuality`. Reference: `x64-d3d11`. |
| `WorldFog` | northlight-quality.ini [Quality] | Fog and atmosphere | running | Pending | Drives a running layer feature through `applySharedQuality`. |
| `WorldShadows` | northlight-quality.ini [Quality] | Directional shadows | running | Approximated | Approximated: sun only, with the elevation cut-off kept (moon shadows come with the Sky family). The layer only reads the client's own shadow quality and draws nothing unless it is 0; D3D9 sets it to 0 itself. |
| `day_blue_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_blue_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_cyan_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_cyan_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_cyan_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_fog_brightness` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_fog_tint` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_fog_tint_strength` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_green_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_magenta_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_magenta_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_magenta_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_orange_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_orange_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_orange_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_red_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_vibrance` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_yellow_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_yellow_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `day_yellow_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_blue_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_cyan_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_cyan_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_cyan_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_fog_brightness` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_fog_tint` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_fog_tint_strength` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_green_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_magenta_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_magenta_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_magenta_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_orange_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_orange_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_orange_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_red_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_vibrance` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_yellow_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_yellow_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `dusk_yellow_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `fog_strength` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `local_surface_specular` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_disc` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_disc_gain` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_disc_size` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_fog_density` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_fog_gain` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_fog_height_scale` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_foliage_transmission` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_glow` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_glow_mix` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_glow_strength` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_horizon_haze` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_light` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_light_mix` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_light_strength` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `moon_terrain_specular` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_blue_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_cyan_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_cyan_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_cyan_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_fog_brightness` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_fog_tint` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_fog_tint_strength` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_green_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_magenta_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_magenta_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_magenta_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_orange_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_orange_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_orange_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_curve` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_highlight_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_low_bend` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_low_input` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_midtone_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_red_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_shadow_level` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_vibrance` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_yellow_hue_shift` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_yellow_lightness` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `night_yellow_saturation` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `shadow_contrast` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_disc` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_disc_gain` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_disc_size` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_fog_density` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_fog_gain` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_fog_height_scale` | celestial-profiles.ini [per zone] | Fog and atmosphere | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_foliage_transmission` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_glow` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_glow_mix` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_glow_strength` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_horizon_haze` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_light` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_light_mix` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_light_strength` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_surface_specular` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_terrain_ice` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_terrain_snow` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `sun_wet_stone_specular` | celestial-profiles.ini [per zone] | Materials and surface weather | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |
| `terrain_radius` | shadow-range-profiles.ini [per zone] | Directional shadows | running | Approximated | Terrain casters load into their own arena (64 MiB budget) and are drawn into the far map; reach comes from `shadow-range-profiles.ini` through the shared range and reach headers. Approximated: a reach over the arena budget is refused and rebuilt at 1120, and there are no memory-headroom tiers. |
| `tone_curve_strength` | celestial-profiles.ini [per zone] | Sky, haze, celestial and colour | not built | Pending | Shown greyed on the panel (`Not active on the Vulkan layer yet.`). |

## Keyless families

D3D9 features with no settings key. Each is covered by the plan of its family.

| Feature | Family | Status | Notes |
| --- | --- | --- | --- |
| Screen-space colour bounce | AO and bloom | Matched | D3D9 adds .12 bounce only without a ready world; the layer mirrors the rule with its world read, fused into the AO kernel. Probe GI bounce exists separately behind `GI`. |
| SDR bloom | AO and bloom | Matched | With `Effects` on, the layer uses contact or wide bloom. `NORTHLIGHT_VKLAYER_NO_BLOOM` disables both for diagnostics. |
| Quest markers | Materials and surface weather | Pending | Not built on the layer. |
| Sky lightning | Sky, haze, celestial and colour | Pending | Not built on the layer. |
| Character/menu backdrop composite | Screen weather | Approximated | Reference: `x64-d3d11`. Approximated: builds only the weather parts — patch-free backdrop recognition (D3D11 shared identity/catalogue), bind-pose actor shelter BVH (skinned poses are not stream-captured), D3D9 `surface_effects.hlsl` menu precipitation, and the backdrop snow lens (kept lens GLSL over shared HLSLI maths). Backdrop fog goes to the Fog and atmosphere family and backdrop HDR to the HDR and presentation family. Contact AO, menu lighting and shadows are recorded gaps (families already accepted). No rain mask. |
| Surface glints | Materials and surface weather | Pending | Not built on the layer. |
| World rain streaks with mist suppression | Screen weather | Matched | Reference: `x64-d3d11`. Rewrites rain-streak pipelines to source-alpha blending on `Weather` alone (with `Effects`) and skips rain mist draws using D3D11's shared mist predicate. No rain mask. |

## Out of scope, revisit later

Engine and backend internals of the source-linked or D3D9 client. The layer hides these keys on the panel.

| Key | File / section | Alternative |
| --- | --- | --- |
| `Backend` | northlight-renderer.ini [Renderer] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `CaptureBudgetMiB` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `CommandStream` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `DepthFuncAware` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `DiagReplayProbe` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `Enable` | water-host.ini [WaterIntegration] | Tideglass is built into the layer instead of `water-host.ini Enable`. |
| `FrameDrawGates` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `MemMap` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `HDRColorSpace` | northlight-renderer.ini [Renderer] | None needed: the output colour space follows the client's own swapchain, not a layer setting. |
| `NativeFarClipOverride` | northlight-renderer.ini [Renderer] | The client's own `farclip` setting. |
| `NativeLightStay` | northlight-renderer.ini [Renderer] | Northlight catalogue lights; the layer cannot change the engine light lifetime. |
| `NativeModelLightLimit` | northlight-renderer.ini [Renderer] | Northlight catalogue lights instead of a larger native model-light limit. |
| `NativeMoreLights` | northlight-renderer.ini [Renderer] | Northlight catalogue lights (`LocalLights`, `LocalLightLimit`) instead of more native lights. |
| `NativeTerrainLightLimit` | northlight-renderer.ini [Renderer] | Northlight catalogue lights instead of a larger native terrain-light limit. |
| `ReplayJobs` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `ShadowFateDiagnostics` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `StreamFrameSkip` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `StreamFramesAhead` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |
| `StreamOcclusionLocal` | northlight-quality.ini [Quality] | None needed: backend or stream internals of the source-linked client. Client code patching is now allowed for these if revisited. |

## Client code patches

Patches to the stock client are allowed only when they bring a measured benefit, are found by code signature, are recorded here and are skipped when the signature is missing. None in this slice.

| Purpose | Measured benefit | Signature | Verified client build |
| --- | --- | --- | --- |

## Receipts

One row per accepted family receipt. A family is Matched only when this table has a row for it.

| Family | Client SHA-256 | Layer DLL hash | Shader manifest hash | GPU/driver | Scene | Resolution | Settings | Receipt file |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| AO and bloom | `8124fe84302ce2ca0c6ab883f5446f1e0792af3167ba62fd8aabdfa1e8f56b09` | `dba31a4b30318595ea8efe2068514384bbff242d226af3ff4f5787aec959f27f` | `b77b20d1b8c7ee5971f215221cef4d9035dee7e782913878a7e319c48ceae259` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | ratchet | 2560x1440 | Quality preset with the keys of unaccepted families off, `northlight-quality.ini` SHA-256 `29344f0ab4961fe38466477196f6e82d9b2bd4c32a8b6f30638554d781c1c104`; evidence switch `AoBloom`; FPS median x64-dxvk 72.4, x64-vklayer 101.1, ratio 1.40 | `.local/vulkan-parity/ao-bloom-ratchet.json` |
| AO and bloom | `8124fe84302ce2ca0c6ab883f5446f1e0792af3167ba62fd8aabdfa1e8f56b09` | `dba31a4b30318595ea8efe2068514384bbff242d226af3ff4f5787aec959f27f` | `b77b20d1b8c7ee5971f215221cef4d9035dee7e782913878a7e319c48ceae259` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | crowd8 | 2560x1440 | Quality preset with the keys of unaccepted families off, `northlight-quality.ini` SHA-256 `29344f0ab4961fe38466477196f6e82d9b2bd4c32a8b6f30638554d781c1c104`; evidence switch `AoBloom`; FPS median x64-dxvk 68.5, x64-vklayer 102.3, ratio 1.49 | `.local/vulkan-parity/ao-bloom-crowd8.json` |
| Directional shadows | `f45a6bc3950b3bb05704f61326201337b8c0c8dab45f44e06e78b610652aafb3` | `85691593e782c18f0e749034aa2040ebed458e9501e288933f8ca79620002bc0` | `b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | ratchet | 2560x1440 | Quality preset, Shadows keys at Quality values, `northlight-quality.ini` SHA-256 `c903486f5fc86e2bbd67a81f85e9010dceb4ac02eb32dfa1dc1da0b33d5f62d4`; evidence switch `Shadows` with `--effects 1`; client shadow quality 0; FPS median x64-dxvk 88.4, x64-vklayer 95.9, ratio 1.08 | `.local/vulkan-parity/shadows-ratchet.json` |
| Directional shadows | `f45a6bc3950b3bb05704f61326201337b8c0c8dab45f44e06e78b610652aafb3` | `670a829e94b55a15ae9139e545a5c8424179f07a77e730f2cde52c63eaefef22` | `b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | crowd8 | 2560x1440 | Quality preset, Shadows keys at Quality values, `northlight-quality.ini` SHA-256 `c903486f5fc86e2bbd67a81f85e9010dceb4ac02eb32dfa1dc1da0b33d5f62d4`; evidence switch `Shadows` with `--effects 1`; client shadow quality 0; FPS median x64-dxvk 73.0, x64-vklayer 87.2, ratio 1.20 | `.local/vulkan-parity/shadows-crowd8.json` |
| Screen weather | `6a7660ad93bf5da8ca85e53d32a31ce736bc92c470e41eb3e85055b7b7f50347` | `a2a7414565bbc042cca3d0e31a5ffa10658dd8a4a2f11249e41dfe2c80c29e81` | `b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | ratchet --weather rain | 2560x1440 | Quality preset, `northlight-quality.ini` SHA-256 `c903486f5fc86e2bbd67a81f85e9010dceb4ac02eb32dfa1dc1da0b33d5f62d4`; evidence switch `ScreenWeather` with `--effects 1`; reference `x64-dxvk` (`x64-d3d11` and `--menu-weather` skipped by user); FPS median x64-dxvk 92.96, x64-vklayer 91.94, ratio 0.99 | `.local/vulkan-parity/screen-weather-ratchet-rain.json` |
| Screen weather | `6a7660ad93bf5da8ca85e53d32a31ce736bc92c470e41eb3e85055b7b7f50347` | `a2a7414565bbc042cca3d0e31a5ffa10658dd8a4a2f11249e41dfe2c80c29e81` | `b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | ratchet --weather snow | 2560x1440 | Quality preset, `northlight-quality.ini` SHA-256 `c903486f5fc86e2bbd67a81f85e9010dceb4ac02eb32dfa1dc1da0b33d5f62d4`; evidence switch `ScreenWeather` with `--effects 1`; reference `x64-dxvk` (`x64-d3d11` and `--menu-weather` skipped by user); FPS median x64-dxvk 91.54, x64-vklayer 89.86, ratio 0.98 | `.local/vulkan-parity/screen-weather-ratchet-snow.json` |
| Screen weather | `6a7660ad93bf5da8ca85e53d32a31ce736bc92c470e41eb3e85055b7b7f50347` | `a2a7414565bbc042cca3d0e31a5ffa10658dd8a4a2f11249e41dfe2c80c29e81` | `b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67` | NVIDIA GeForce RTX 3080, driver 621.1.0.0 | ratchet --weather sand | 2560x1440 | Quality preset, `northlight-quality.ini` SHA-256 `c903486f5fc86e2bbd67a81f85e9010dceb4ac02eb32dfa1dc1da0b33d5f62d4`; evidence switch `ScreenWeather` with `--effects 1`; reference `x64-dxvk` (`x64-d3d11` and `--menu-weather` skipped by user); FPS median x64-dxvk 90.57, x64-vklayer 86.96, ratio 0.96 | `.local/vulkan-parity/screen-weather-ratchet-sand.json` |

Settings lists the shared files and whether the evidence switch was on. Receipt files are stored under `.local/vulkan-parity` (gitignored), so the row carries the hashes and the file name. Receipts for AO and bloom were recorded at 2560x1440 (the user chose it over the 3840x2160 default); the layer ran ahead of D3D9 on FPS.

## Delivery order

1. Screen-space families (AO and bloom).
2. Directional shadows.
3. Fog and atmosphere, then sky, haze, celestial and colour.
4. Local lights, then GI.
5. Tideglass.
6. Materials and surface weather, then screen weather.
7. HDR last. Its plan reviews `upstream/codex/vulkan-stock-hdr-lab`.

Each family gets its own plan: it matches D3D9 against `x64-dxvk` in a user-judged run, records the receipt above, and then flips its `nlvk::familyAccepted` entry.

## Prior layer evidence

These rows predate the D3D9 reference. They record the earlier Native Vulkan comparison and stay as history of what the layer already does; each family plan rechecks its rows against D3D9.

| Feature | Earlier Native Vulkan comparison | Standalone DLL status | Remaining work and acceptance |
| --- | --- | --- | --- |
| Contact AO and coverage | Contact AO, depth-aware resolve, preserved native fog and receiver coverage | Matched stock and Native Ratchet runs with shared `ContactAO` off and on. Water and effect coverage replay protects composited pixels. | Match near contacts, sky, fog, liquid, effects and name plates. Check alpha, resize and world exit. |
| HDAO, HBAO+, GTAO, ASSAO and actor correction | Algorithm and quality choices. Separate actor silhouette correction for High HBAO+ and GTAO. | Implemented. Matched Ratchet runs recorded active High HBAO+ and GTAO actor correction on both backends, with 56 captured actor draws per method in the layer. | Compare the correction's visible silhouettes and exercise the remaining algorithms and quality tiers. |
| Horizon Haze | Depth-aware horizon band with regional height, native or authored solar terms and weather scaling | Matched strength 0 and 100 in Ratchet on the rebuilt Native client and the combined stock layer. Both pairs isolate haze with imported atmosphere disabled. | Match elevated terrain and weather. Confirm the world-aligned band across camera motion and resolve how haze reaches translucent receivers. |
| Bloom, sky clouds, night lighting and regional appearance | World and HDR bloom, animated clouds and the Native volumetric sky option, night ambience, palette and per-zone transitions | Partial. Stock Ratchet verified the authored Native SDR grade in Kalimdor zone 17. The optional stock volumetric pass shares Native density shading, both Perlin/Worley volumes, authored color bands and the weather coverage calculation. Its GPU fixtures verified motion, weather, receiver masks and the exact atlas fallback. | Verify regional grades across indoor boundaries and apply the full Native cloud panorama and atmospheric lighting. Match HDR bloom and cloud input to reflections. |
| Celestial discs, glare and Aurora | Sun and moon discs, glare and solar veil, Aurora ribbons and contribution to scene lighting | Partial. Ratchet layer A/B captures confirm solar glare, solar veil and lunar halo using the Native shading. Icecrown Aurora has a layer on/off run with 18 executed ribbons. | Match disc appearance, occlusion and exposure. Couple Aurora to shared sky radiance and GI and check scene lighting separately from the visible ribbons. |
| World fog, regional fog and weather | Imported atmosphere with temporal froxel history, terrain and 3D noise. Regional, rain, ground and local lamp fog. Shadowed shafts and spell fog. | Partial. Ratchet confirms static sun shading and authored catalogue scattering in imported fog. The stock additive SpellFog controls verified a current 64-texel curve published to four secondary recordings. GPU checks verified changes to the additive, alpha, modulate and double-modulate stock draws, and byte-identical fallback when the lease is neutral. | Verify the new blend families in gameplay and extend the set of supported transparent shaders. Match history and invalidation, animated shadowing and native and moving lamp scattering. Test weather and camera cuts. |
| Receiver data and render boundaries | Engine identifies opaque, liquid, translucent and UI passes plus material and actor receivers | Partial. Device-owned effect host, live camera data, depth-derived normals and mask replay. Pre-liquid capture works with a secondary boundary and with a mixed secondary. Captures in Ratchet and Icecrown show transparent draws before later opaque draws inside those mixed secondaries. | Preserve individual draw order and state when adding receiver-specific effects. Carry classification and material flags through compatible graphics variants. Compare original pixels when each effect is disabled. |
| Directional shadows | Static terrain and WMO cascades, sun and moon visibility, weather and cloud occlusion, animated casters, vegetation and cutout details | Partial. Ratchet A/B verified both static cascades and direct skinned M2 casters. A combined stock run recorded 58 indirect caster replay batches. Both indirect draw forms passed an offscreen pixel check. | Compare the indirect caster silhouette and cascade transitions in matched gameplay. Cover vegetation, regional maps, Native blob controls, and baked-terrain policy. |
| Local lights and point shadows | Catalogue and native receiver lighting, point shadows, equipment and spell lights and local fog response | Partial. Shared catalogue lighting admitted 14 authored lights in Ratchet. The bounded one-light path reused the Native six-face atlas sampler and recorded all six faces for an installed torch in Searing Gorge. The equipment-fog path (the former `debug.ini` opt-in, now `EquipmentLights` behind the evidence switch) passed the offscreen check for one stock opaque M2 light bank and reused Native lamp scattering. | Verify a decoded stock light in gameplay and compare the six-face result with Native. Extend shadow banks and cover native lights, spell lights and fog for moving sources. Accepted 2026-12-14: the Local lights and GI keys are Approximated in the tracker above. |
| Probe GI and colour bounce | Static and coarse cascades, animated model contributions, visible receiver classes and source materials | Partial. The local grid reuses the Native CPU solver and basis. A combined Ratchet run published all 27 probes with 14 authored point sources. An offscreen lamp bounced light onto 4,224 receiver pixels through the shared solver. | Match probe density, atlas and coarse cascades, indoor and outdoor receiver materials, and dynamic contributions. Compare the bounced lighting in a matched Native run. Accepted 2026-12-14: the Local lights and GI keys are Approximated in the tracker above. |
| Material variants and surface weather | Material and model normals, parallax, self-shadowing, displacement, canopy and wet, snowy or sandy surfaces | Partial. The Native cavity variant handled all 14 captured opaque `MapObjDiffuse:3` draws, with stock pipelines bound for 108 blended draws. Stock `Terrain:25 / Terrain3:18` supports forced rain and snow and the former `debug.ini` terrain-weather opt-in (retired; terrain weather now follows `Weather` once the Materials and surface weather family is accepted or the evidence switch is on). The matched Ratchet runs logged rain and snow activation at intensity 0.8. The detailed trace deliberately fell back when the frame changed before submission. An offscreen check verified successful queue submission and pixels from current inputs. | Check sustained precipitation and transitions in additional scenes. Cover other terrain and WMO variants, skinned materials, parallax and directional lighting. |
| Lens and menu weather | Rain optics and rivulets, snow and frost, shelter and heat sources, backdrop weather | Partial. Rain, snow, frost and sand shader paths use precipitation draws and shared simulation. Cached geometry provides shelter and nearby fire tests where available. | Match each overlapping weather mode and the transition at shelter, water and heat sources. Check weather history and the native menu-backdrop contract separately. |
| Tideglass surface and underwater | Native liquid material inputs, pre-liquid captures, water and other liquids, underwater optics and seabed | Partial. Ratchet ordinary water uses pre-liquid colour and depth. Underwater optics support water and slime. Moving-ship wakes passed the GPU fixture. In stock Searing Gorge, five magma draws recorded typed receiver depth and the shared Native halo ran at quarter resolution. The stock two-queue device recorded the final magma shader and reused its baked textures. The offscreen check isolated 19,078 changed typed receiver pixels. The stock same-frame diagnostic has yet to confirm changed pixels on the lava receivers. | Verify stock mask ownership and visible shading across lava types. Add terrain shore maps, temporal stirring and glow on nearby geometry. Verify wakes from a live moving transport and cover authored waterlines, multisampling and seabed inputs. |
| Tideglass reflections and ripples | Screen-space and offscreen reflected scenery, animated scenery and transports, rain and wake interactions | Partial. Ratchet confirms screen-space and static world-cache reflections plus analytic rain rings. The flat-water actor opt-in passed a GPU occlusion test and classified two direct actor reflection pixels in a matched stock Harbour diagnostic run. | Verify visibly substantial reflections, wave-distorted receivers, indirect actors and transports. Test moving objects outside the main view and at reflection edges. |
| HDR and presentation | Linear FP16 scRGB output, HDR scene headroom, tone and exposure, separately composed UI and calibration | Partial. Ratchet confirms Native HDR and a stock experiment presenting the existing SDR composition through an FP16 scRGB swapchain. Both output modes also ran on the inactive desktop. A second stock experiment captured colour immediately before the verified Ratchet HUD. The offscreen fixture uses shared Native shaders for an FP16 additive scene and independent UI transfer. | Prove HUD ownership across menus, nameplates and gameplay. Produce scene radiance above SDR white at the world boundary, couple the separate inputs to stock scRGB presentation and verify both brightness controls in game. |
| Settings, presets and diagnostics | Shared quality settings, ImGui, performance monitoring, GPU budget and capture tools | Partial. Both backends read the same Contact AO keys in `northlight-quality.ini`. Ratchet pairs confirmed that `ContactAO` toggles the pass. A separate stock session observed a saved shared-profile edit and restored local sun shadows after the shared file was removed. The layer also reads common haze, fog, sky and lens keys. | Verify the remaining settings in game. The in-game settings panel and `GpuBudgetMs` are done (see [the layer guide](x64-vulkan-layer.md#settings)). Check presets, package migration and clean launch. |
| Engine-level controls | Native light limits and persistence and extended far clip use engine decisions | Open for the unmodified stock-client contract. Raster passes do not expose the engine's object selection and scene lifetime decisions. | Confirm each externally visible behavior. Look for an equivalent supported input and define concrete acceptance before closing the row. Preserve Native Vulkan behavior. |

## Contact AO, camera and Horizon Haze

- D3D9's `Composite` entry (compiled from `effects.hlsl`) reconstructs the stock fog contribution from the current draw's fog colour and depth ramp. It blends the fog contribution back into the occluded world colour and uses water and effect coverage from the same world pass. The coverage and fog-share diagnostics in `debug.ini` expose each input independently.
- `frame_state.h` reads the verified `NorthlightX64World` camera and map. It validates the Gx view stack against the camera pose, or reconstructs the inverse view from the camera basis when the stack belongs to another pass. Horizon Haze also requires the projection and fog rows of a verified opaque draw from the current world pass.
- The [gameplay runner](investigations/gameplay-benchmarks.md) isolated Horizon Haze at 0 and 100 on Native Vulkan and on the layer (earlier evidence; the Sky, haze, celestial and colour plan repeats it as `x64-dxvk` vs `x64-vklayer`). `compare_vulkan_haze.py` verifies both pairs against matching scene, clock, camera route, profile and output hashes and checks that enabling the effect changes the captured RGB image.

## Evidence to retain

Store test output in the configured output directory. Record source-tree identity, client executable and layer hashes, shader manifest and profile hashes, device and driver, route, time of day and render target format. A matched receipt compares `x64-dxvk` with `x64-vklayer` using the same scene, camera route, clock, render options and settings, with only the target effect changed within each pair. The runs listed below predate the D3D9 reference and compare Native Vulkan with the layer; they stay as history. Save the in-game frame and any relevant pre-UI snapshot or pass exposure log. Review pixels outside the target effect as well as the intended change. A component test or pass marker alone establishes only the contract it covers.

Available local evidence under `.local/out` includes the following runs.

| Scope | Recorded evidence |
| --- | --- |
| Both Vulkan backends, Horizon Haze | `vk-haze-pair-20261202-173441-{native-vulkan,x64-vklayer}-{0,100}/<case>/harbour/result.json`. All four passed. Native executable SHA-256 begins `b4009cd37515`, stock executable begins `da1acf00a296`, and the tested DLL begins `c245be01805b`. |
| Native reference, Ratchet | `vk-dec02-native-installed-final/native-vulkan/harbour/result.json`. Reports directional casters, local lighting, animated and coarse probes, local fog and froxel history. |
| Layer AO, sky, volume and underwater | `vk-dec02-parity-final-harbour/x64-vklayer/harbour/result.json` and `vk-dec02-parity-final-underwater{,-off}/x64-vklayer/underwater/result.json` use the earlier DLL `ea86a674f937…`. The resident fog noise witness in `vk-dec02-fognoise-proof/x64-vklayer/harbour/result.json` uses `a3c93b57f519…`. |
| Layer Tideglass and Aurora | `vk-dec02-tideglass-and-aurora-final-ratchet/x64-vklayer/harbour/result.json`, `vk-dec02-final-rain-{on,off}/x64-vklayer/harbour/result.json` and `vk-dec02-aurora-native-{on,off}08/x64-vklayer/aurora/result.json`. All identify the DLL `c245be01805b…`. The Aurora directory names retain their original labels and the reported runtime case is `x64-vklayer`. |
| Standalone integration tests | `vk-dec02-tideglass-and-aurora-final-{source,architecture,vklayer}/results.json` recorded 39, 78 and 6 passes respectively, with zero skipped. Repeat for the current source tree. |

These receipts are earlier Native-vs-layer evidence, kept beside the new ones (see Receipts for where). Each gameplay receipt identifies its staged runtime.

| Scope | Recorded evidence |
| --- | --- |
| Shared Contact AO profile | `shared-ao-live-{0,1}/x64-vklayer/harbour/result.json` and `shared-ao-native-live-{0,1}/native-vulkan/harbour/result.json` |
| Both Vulkan backends, High HBAO+ and GTAO actor correction | `actor-ao-matched-receipt.json` |
| Rebuilt Native and current stock Horizon Haze | `haze-acceptance-06-receipt.json` |
| Near sun cascade and solar effects | `first-combined-{static-sun,solar-glare}-live-{0,1}/x64-vklayer/harbour/result.json` |
| Lunar halo, catalogue lamps and volume fog shadow | `acceptance-01-{lunar,lamps,fog-shadows}-live-{0,1}/x64-vklayer/harbour/result.json` |
| Catalogue scattering in imported fog | `catalogue-fog/live-pair-receipt.json` |
| Direct M2 shadows and local probe GI | `actor-shadow-tests.log`, `source/out/test-output/local-probe-gi-focused/result.json` and `acceptance-02-live-{base,actors,gi}/x64-vklayer/harbour/result.json` |
| Far shadow cascade and live quality reload | `far-coverage-live-{0,1}/x64-vklayer/harbour/result.json` and `profile-reload-live/quality-reload.json` |
| WMO cavity and moving reflection prototype | `source/out/test-output/stock-wmo-cavity-focused-final/result.json`, `source/out/test-output/stock-wmo-shadowed-cavity-live/live-receipt.json`, `actor-mirror-regression.log`, `tideglass-receiver-gpu.log` and `tideglass-occlusion-gpu.log` |
| Flat Tideglass actor reflection in stock Harbour | `tideglass-actor-harbour/diagnostic-ownership.json` |
| Terrain rain and snow receiver and magma draw ownership | `source/out/test-output/stock-terrain-weather-ratchet/result.json`, `source/out/test-output/stock-terrain-weather-live/live-receipt.json`, `magma-receiver-receipt.json` and `magma-typed-gpu.log` |
| Stock dry, rain and snow before terrain binds | `source/out/test-output/stock-terrain-weather-trace/live-receipt.json` |
| Opt-in stock terrain precipitation and private offscreen test | `source/out/test-output/stock-terrain-weather-auto-live/normal-and-capture-receipt.json` and `source/out/test-output/stock-terrain-weather-auto-submit-live/private-windowless-receipt.json` |
| Stock dry, rain and snow on an inactive desktop | `source/out/test-output/private-stock-d3d9-probe/private-stock-weather-receipt.json`. There were zero dry substitutions and eight successful downstream submissions each for rain and snow at intensity 0.8. The fixture-only DXVK DLL supplied the legacy adapter probe. Native Vulkan owned the world and presentation. |
| Bounded authored point shadows | `catalogue-point-shadow/admission-verified/result.json` and `catalogue-point-shadow/live-pair-receipt.json` |
| Exact stock equipment light bank and lamp scattering | `equipment-fog-gpu.log` passed offscreen. `equipment-fog-private-pair/receipt.json` records that the stock route had no qualifying current-world direct M2 draw. |
| Combined stock magma receivers, halo and point shadow | `acceptance-06-live-magma/x64-vklayer/magma/result.json` and its layer log |
| Native magma shading and interrupted bake recovery | `magma-shade-gpu.log` and the package under `magma-shade-release` |
| Magma shader recording and receiver coverage on stock Vulkan | `magma-multi-queue-live-ab/magma-witness-receipt.json` records zero exact-depth receiver pixels on the tested route. `magma-witness-classified-gpu.log` verifies the Native adjacent glow when typed coverage exists. An independent native-color control found zero RGB changes from the five original magma draws at that camera. |
| Indirect M2 shadows, Native fog filter and catalogue GI bounce | `actor-indirect-stock-shape.log` and `combined-fog-bounce-gpu/test-output/20261202-190508-c031d06a/results.json` |
| Mixed draw order and atmospheric SpellFog | `vulkan-draw-order.json`, `spell-fog-targeted/result.json`, `spell-fog-curve-targeted/result.json`, `early-spell-fog/owned-verified/result.json`, `early-spell-fog/stock-early-curve-receipt.json`, `spell-fog-consumer/targeted/result.json` and `spell-fog-opt-in/hardened/result.json` |
| Stock additive SpellFog A/B on an inactive desktop | `spell-fog-private-pair-receipt.json` and `spell-fog-stock-interface-provenance.json` |
| Shared Native regional appearance | `regional-appearance/dec02-gpu-final/result.json` |
| Authored Native regional appearance on the stock client | `regional-appearance/private-stock-comparison/receipt.json` |
| Native cloud density and volume reuse | `source/out/test-output/shared-cloud-volume/native-source-equivalence.json` and `source/out/test-output/shared-cloud-volume/gpu-result.json` |
| Exact stock cloud color inputs and Native weather memory | `source/out/test-output/stock-cloud-authored/gpu-result.json` and its `stock-reader.log` |
| Alpha and modulation SpellFog GPU controls | `spell-fog-blends-source/out/test-output/20261202-210818-a1dc6c26/results.json` |
| Stock HUD hidden and visible command order and colour | `hdr-ui-provenance-receipt.json` and `hdr-pre-ui-same-frame-pair-3.json`. The inactive-desktop test read both colour inputs from the same submitted primary. The hidden images match exactly and the visible world control is unchanged. |
| Experimental stock SDR and scRGB transport | `hdr-transport-pair-3.json` verifies the same package and inactive desktop for both controls. The experimental source is isolated under `hdr-transport-lab`. |
| Authenticated stock world and UI timestamps | In Ratchet, the stock renderer emitted queries `10, 3, 13, 11` in order. Glue emitted `10, 11`. The layer verified the deferred command opcode, native frame slot and query pool. This establishes ordering for the HDR experiment. |
| SDR and HDR presentation | `acceptance-01-linked-native-vulkan/native-vulkan/harbour/result.json`, `acceptance-01-hdr-background-retry/native-vulkan-hdr/harbour/result.json`, `wsi-stock-sdr-verified-shaders/x64-vklayer/harbour/result.json`, `hdr-gpu/result.json` and `stock-present-boundary.json` |
| Combined stock checkpoint | `acceptance-04-live-{720,1290}/x64-vklayer/harbour/result.json` and their layer logs. Both verified Tideglass surface and imported fog with catalogue scattering. Noon also logged 58 indirect directional caster batches. |

## Local packages

- `acceptance-06-package.zip` contains the stock DLL layer and its loader stub. The package passed 39 source, 6 Vulkan layer and 78 architecture checks from the same source snapshot. It also ran the two stock Horizon Haze controls and the stock Searing Gorge combined fixture. The input file hashes are recorded in `acceptance-06-inputs.json`.
- `acceptance-10-package.zip` contains the stock layer and loader with automatic terrain weather, regional color, the authenticated additive SpellFog shader set and the multi-queue magma submission path. `acceptance-10-package-verification.json` ties the package to all 123 strict checks. The gameplay and offscreen feature receipts identify their own builds.
- `native-vulkan-acceptance-10.zip` contains the rebuilt source-linked executable and its supporting Northlight files. `native-vulkan-acceptance-10.json` ties the package to the private Ratchet SDR and HDR scRGB runs with Native volumetric clouds active in both. These packages require the compatible local game archives and their client's matching shader manifest.
