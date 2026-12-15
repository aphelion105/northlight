# WowClient64 PDB: answers for the Vulkan layer

15 December 2026. Source: `WowClient64.pdb`, next to
`WowClient64.exe` of 13 December 2026.

## The PDB

- **It matches the exe.** Both carry GUID `{B55394E0-CD79-44D6-AC4F-5F306587F54D}`
  and age 312.
- **It is a full private PDB.** It has type records, global and public symbols and
  per-module debug info. It is not stripped.
- **No source.** Closed-source and unavailable.
- **What it can answer:** struct layouts, enum values, addresses of globals and
  functions. **What it cannot:** behaviour (order, conditions, why). Behaviour needs
  the disassembly read with these symbols, for example in Ghidra or IDA with the PDB
  loaded.

- **Some types have several conflicting layouts.** Translation units compiled with
  different header states each left their own record: `CGWorldFrame` has three
  (sizeof 0x8018, 0x8CE0, 0x8CE8) and `CM2Scene` eleven. `pdb_query.py struct`
  prints every distinct layout and warns. The source-verified layout is in the
  client author's reference (below).

**The client author answered the full question list** from the source:
[x64-client-renderer-reference.md](../x64-client-renderer-reference.md). Where it and
this note differ, the reference wins; the differences are listed at the end.

Query it with [`scripts/pdb_query.py`](../../scripts/pdb_query.py):

```
python scripts/pdb_query.py D:/Games/wow64/WowClient64.pdb struct Weather
python scripts/pdb_query.py D:/Games/wow64/WowClient64.pdb enum gxvk::vk::pipelines::FragmentProgram
python scripts/pdb_query.py D:/Games/wow64/WowClient64.pdb data "^CWorldScene::"
python scripts/pdb_query.py D:/Games/wow64/WowClient64.pdb func "^CWorldScene::Render"
```

All addresses below are RVAs: offsets from the exe's load address, valid for this
build only.

## Cross-check of what the layer already reads

The PDB confirms the layer's guessed offsets.

| Layer constant | Value | PDB field |
| --- | --- | --- |
| `StockStormIntensity` (`src/world/weather_x64.h`) | 0x08 | `Weather::m_intensity` |
| `StockRainPointer` | 0x140 | `Weather::m_rain` (then `m_snow` 0x148, `m_sand` 0x150) |
| `SkyLightReference` (`src/world/world_context_x64_layout.h`) | 0x24 | `DayNight::DNInfo::m_lightRefPos` |
| `SkyWeatherIntensity` | 0x4c | `DNInfo::m_weatherIntensity` |
| `SkyDirection` | 0x1c0 | `DNInfo::m_light1.m_dir` |
| `SkyDirect` | 0x1cc | `DNInfo::m_light1.m_diffuse` |
| `SkyAmbient` | 0x1d0 | `DNInfo::m_light1.m_ambient` |
| `SkyVisible` | 0x1f0 | `DNInfo::m_showSky` |
| Per-draw record (`docs/x64-vulkan-layer.md`) | stride 160 | `gxvk::vk::pipelines::detail::PerDrawData`, sizeof 160, same fields and offsets |

## 2. Camera and world state

**Globals that hold the state.** These replace the RTTI and instruction-pattern
searches in `world_context_x64_image.h` for this build.

| Global | RVA | Type |
| --- | --- | --- |
| `CWorldScene::viewMatrix` | 0x01FF2910 | `C44Matrix` (4×4 float) |
| `CWorldScene::projMatrix` | 0x01FF0770 | `C44Matrix` |
| `CWorldScene::s_viewProjMatrix` | 0x01FEC9D0 | `C44Matrix` |
| `CWorldScene::camTransportView` | 0x01FF2950 | `C44Matrix` |
| `CWorldScene::camTransportMtx` | 0x01FF29C0 | `C44Matrix` |
| `CWorldScene::camTransportGUID` | 0x01FEA778 | `WOWGUID` |
| `CWorldScene::camVec`, `camTarget` | 0x01FF32B8, 0x01FF4FF8 | `C3Vector` |
| `CWorldScene::s_frustumCorners` | 0x01FF3240 | `C3Vector[8]` |
| `CWorldScene::s_lodFarClip` | 0x01FEA7B4 | `float` |
| `CGWorldFrame::s_currentWorldFrame` | 0x01F68330 | `CGWorldFrame*` |
| `g_theGxDevicePtr` | 0x01338220 | `CGxDevice*` |
| `World::s_weather` | 0x01FEAF90 | `Weather*` |
| `DayNight::g_dnInfo` | 0x01FF3FF0 | `DayNight::DNInfo` (the object itself, not a pointer) |
| `CGGameUI::m_iCurrentMapID` | 0x01F4E154 | `int` |
| `CGGameUI::m_areaID` | 0x01F4E164 | `int` |
| `CGGameUI::m_subzoneID` | 0x01F4E18C | `int` |
| `CGWorldStateInfo::m_mapID`, `m_areaID`, `m_subAreaID` | 0x01FA6D58, 0x01FA6D5C, 0x01FA6D60 | `int` |
| `DayNight::s_mapId` | 0x01FF3F08 | `int` |

(The view matrix turns world positions into camera space; the projection matrix
then turns camera space into screen space.)

**2.1 Camera.**

- `CGWorldFrame`: the PDB has three layouts. The source-verified one (the
  reference, 0x8CE8 bytes) has `m_viewProjection` at 0x530 and `m_camera`
  (`CGCamera*`) at 0x8CD8. The author rates these tail offsets as unstable across
  builds.
- `CGCamera` (840 bytes) derives from `CCamera` (680 bytes). `CCamera` holds
  `m_position` 0x38, `m_target` 0x80, `m_distance` 0xC8, `m_zFar` 0x108,
  `m_zNear` 0x148, `m_fov` 0x1D0, all `TManaged<>` wrappers. `CGCamera` adds
  yaw, pitch, roll, `m_targetFov` and the view slots (`m_viewIndex`, `m_views`).
- `CGxDevice` (15,272 bytes): `m_projection` 0x1028, `m_projNative` 0x1068,
  `m_xforms` 0x10A8. `m_xforms` is an array of 11 `CGxMatrixStack`s of 280 bytes:
  `m_level` at 0, then 4 matrices at 8. The layer's hard-coded
  `viewSlot=0x1b98, viewStack=0x1ba0` belong to an older build.

**2.2 Transports** (answered by the reference). The camera position
(`CSimpleCamera::m_position`, +0x10) is always in world space. The basis
`m_facing` (+0x1C) is transport-local while `CGCamera::m_relativeTo` (+0xB8) is
non-zero. `CWorldScene::viewMatrix` and the device view stack are always
world-oriented. `camTransportView` and `camTransportMtx` only serve ray hit tests.

**2.3 Weather.** `World::s_weather` → `Weather` (456 bytes):

| Offset | Field | Note |
| --- | --- | --- |
| 0x00 / 0x04 / 0x08 | `m_targetIntensity`, `m_startIntensity`, `m_intensity` | intensity blends from start to target |
| 0x0C / 0x10 / 0x14 | `m_targetFogIntensity`, `m_startFogIntensity`, `m_fogIntensity` | weather fog |
| 0x18, 0x1C | `m_intensityStartTime`, `m_fogStartTime` | blend start times |
| 0x20 | `m_pendingType` | the type being changed to |
| 0x28–0x30 | `m_densityBlend` (+ start, target) | |
| 0x34 | `m_color` | `CImVector` (BGRA bytes) |
| 0x38 | `m_precipTexture` | char[260] path |
| 0x140 / 0x148 / 0x150 | `m_rain`, `m_snow`, `m_sand` | pointers, one set at a time |
| 0x158 | `m_grid` | `WeatherGrid*` |
| 0x190–0x1A4 | player and transport velocity | floats |
| 0x1A8–0x1B0 | `m_positionX/Y/Z` | |
| 0x1B4 | `m_onTaxi` | byte |

Also `s_weatherDensity` (0x0126226C, the `weatherDensity` CVar's value).
Functions: `Weather::Update` 0x008C4730, `SetType` 0x008C41F0,
`SetStormIntensity` 0x008C3F70, `Render` 0x008C3E10.

**2.4 Zone.** See the table: map, area and subzone IDs are plain `int` globals.

**2.5 Sky lighting.** `DayNight::g_dnInfo` (592 bytes):

- `m_timeOfDay` 0x00, `m_dayProgression` 0x04, `m_cameraPos` 0x18,
  `m_cameraDir` 0x30, `m_farClip` 0x40, `m_weatherIntensity` 0x4C,
  `m_stormBlend` 0xA0.
- `m_light0` 0x194 and `m_light1` 0x1C0, each a `DNLightState` (44 bytes):
  `m_dir`, `m_diffuse`, `m_ambient`, `m_mid0`, `m_mid1` (`CImVector`, 8-bit BGRA), then
  `m_desatR/G/B/A`. The layer reads `m_light1`; what `m_light0` is (probably the
  moon or the other blend side) needs `DayNight` code.
- `m_shadowColor` 0x1EC, `m_showSky` 0x1F0, `m_cloudSun` 0x1F4.
- Interiors: `m_interiorMapObjDef` 0xD8 (`CMapObjDef*`, the building the camera is
  in) and `m_interiorGroups` 0xE0 (`TSGrowableArray<unsigned>`, its group IDs).
  This answers **6.4 for the camera**.
- Nearby lights: `m_nearLightCount` 0x208, `m_nearLight` 0x210 (`LightRec*[5]`),
  `m_nearLightBlend` 0x238 (`float[5]`).

**2.6 Fog.**

- `DNInfo::m_fog` 0xA4 (outdoor), `m_fogInterior` 0xB8, `m_fogGroup` 0xC8, and
  `m_interiorFogBlend` 0xB4. Each is a `DNFogInfo` (16 bytes): `m_color`
  (`CImVector`), `m_start`, `m_end`, `m_density`.
- Per model: `CM2Lighting` (232 bytes) has `m_fogStart` 0xBC, `m_fogEnd` 0xC0,
  `m_fogScale`, `m_fogDensity`, `m_fogColor`. So fog can differ per object; that
  is why additive models carried black fog.
- Volumetric fog: `g_forcedFogParams` (0x02284EA0, `FogParams`, 612 bytes) and the
  `FogData` classes (`Layer`, `ZoneLight`, `GradingCurve`, ...).
- Shader fog constants: `CShaderEffect::s_fogParams` (0x01DA4748) and
  `s_fogColorAlphaRef` (0x01DA4738), both `C4Vector`.

## 3. Frame structure

Answered by type, not by order:

- `gxvk::vk::frame::detail::s` (0x012CE3F0) is the frame state (709,168 bytes):
  swapchain `images`, `format`, `extent`, the scene target `scene` (0xABCC0),
  `depthFormat`, render passes, framebuffers, and flags `passOpen`,
  `secondaryPassOpen`, `sceneTouched`.
- **There is a dynamic world render scale.** `frame::WorldScaleConfig`
  (`maximum`, `minimum`, `targetFps`) and the functions `BeginWorldScale`,
  `EndWorldScale`, `IsScaledWorldTarget`, `ScaleCapturedWorldDraw`. The world may
  be drawn smaller than the window, which matters for any pass that assumes the
  world target has the window's size. Not yet checked in the layer.
- Functions to read in order: `CGWorldFrame::OnWorldRender` 0x006F5310 →
  `CGWorldFrame::RenderWorld` 0x006F7010 → `CWorldScene::Render` 0x009B8110, which
  calls `RenderChunks`, `RenderMapObjDefGroups`, `RenderEntitys`,
  `RenderLiquidPass`, `RenderDetailDoodads`, `RenderParticulate`,
  `RenderWeather`, `RenderHorizon`.
- **3.2 depth range, 3.4 stencil and 3.5 queues** are not visible in types.

## 4. Per-draw GPU data

**4.1 Per-draw record.** Confirmed exactly: `xform` `float[16]`, `params`
`float[4]`, `tex` `float[12]`, `texIndices` `unsigned[4]`, `flags`,
`boneBaseOffset`, `shadowBaseOffset`, `pad`. The PDB has no enum for `flags`. The
CPU-side source of each record is `gxvk::vk::pipelines::Draw` (1,088 bytes), which
also names the draw state: `blend`, `depthTest`, `depthWrite`, `depthFunc`,
`colourMask`, `isShadow`, `vertex` and `fragment` program, `m2Skinned`, and
`vertexRegs`/`vertexRows`/`pixelRegs`. The meaning of `flags` needs the code that
fills `PerDrawData`.

**4.2–4.3 Register ring.** The relevant types are `ThreadRegsSlab`
(`set`, `base`, `cursor`, `end`), `PacketRegisterCache` and `BonePaletteRingBuffer`
(`lastShadowBase`, `lastShadowRows`). Functions are `ResolveLargeVertexConstantRows`
and `BeginPacketRegisterCache`. The packet register cache reuses register blocks
between draws. That could explain why the projection is not at `+19` for every
draw, but this is not proven.

**4.5 Terrain and other indirect draws.** These come from **GPU culling**: the
client builds a list of `GpuCullItem`s (64 bytes) on the CPU, and a compute shader
writes the visible ones as indirect draw commands. (In an indirect draw the GPU reads
the draw's parameters from a buffer, so the CPU never records them.) Each item holds:

| Offset | Field |
| --- | --- |
| 0x00 / 0x10 | `bmin`, `bmax` (bounding box, `float[4]` each) |
| 0x20 | `indexCount` |
| 0x24 | `instanceCount` |
| 0x28 | `firstIndex` |
| 0x2C | `vertexOffset` |
| 0x30 | `firstInstance` (the per-draw record index) |
| 0x34 | `outCmdBase` |
| 0x38 | `countSlot` |

Fields 0x20–0x30 are the 20-byte `VkDrawIndexedIndirectCommand`, which is the
stride the layer sees. So a CPU-side copy exists. Where the item array lives needs
`GetGpuCullDispatchInfo`. The `GpuCullFlag` values are `kCullHiZ` 1,
`kCullFrustum` 2 and `kCullStationaryHiZ` 4. `CanGpuCullWmo` and `CanBatchTerrain`
show that WMOs and terrain can both go this way. `Bound::IndirectBatch`
(`startCmdIdx`, `drawCount`) tracks a batch while it is recorded.

**4.4 WMO vertex-register base** and **4.6 set 1** (`regsLayout`, `Bound::set1`,
`offset1`) are not settled by the types.

## 5. Draw identification

**5.1 Built-in programs.** Every pipeline has a program kind from these enums:

- `FragmentProgram`: FixedFunction 0, Ui 1, Desaturate 2, FixedFunctionTranslated 3,
  Translated 4, Msdf 5, DepthOnly 6, ShadowR32f 7.
- `VertexProgram`: FixedFunction 0, Ui 1, FixedFunctionSemantic 2, Translated 3,
  Msdf 4.

**Msdf** (multi-channel signed distance field, a technique for sharp text at any
size) is very likely the name text program. Ui, DepthOnly and ShadowR32f account for
other programs that are missing from the manifest. Telling them apart by
`Draw::vertex` and `Draw::fragment` would replace the SPIR-V hashes in
`nlvk::stockNameProgram`. Confirming that needs the pipeline creation code.

**5.3 Culling.** CPU culling is done by `CWorldScene::CullChunks`, `CullSortTable`,
`CullDoodads`, `CullLiquid` and `CullThroughPortal`; GPU culling is `GpuCullFlag`.
Hi-Z (a depth pyramid used to skip objects hidden behind others) is one of the GPU
flags. `CWorldScene::s_occlusionNearDepth` and `s_occlusionFarDepth` are globals.

**5.4** Draws whose `Draw::colourMask` is 0 and whose `depthWrite` is false are the
inert ones. No separate marker type was found.

**Diagnostic flags.** `gxvk::FrameDrawAnomalyFlags` is the client's own draw
diagnostics: missing mips, missing sampler, solid or fallback texture, additive
blend, depth off or no write, projected or texgen, skipped draw, high primitive or
instance count, bright solid white texture.

## 6. Lighting

- **6.1, 6.2 Lights per model.** `CM2Lighting` (232 bytes): the sun (`m_sunDir`,
  `m_sunDiffuse`, `m_sunAmbient`, `m_sunSpecular`), `m_lights` (`CM2Light*[4]`) with
  `m_lightDist` and `m_lightCount`, and the per-model fog. So a model receives at
  most 4 local lights. Where each model keeps its `CM2Lighting`, and how `CM2Light`
  gets a live position, needs `CM2Model` and `CM2Light`.
- Lights for the device: `CGxLight` (64 bytes: flags, dir, ambient, diffuse and
  specular colours, attenuation); `CLightList` and `CGxuLightLink`, `CGxuLightQueue`.
- Area lights: `DayNight::g_areaLights` (0x01FF3F18), `DayNight::s_lightFlags`.
- **6.3 Native limits** are not visible in types.

## Answered by the reference, and corrections to this note

Every question that this note left open is answered in
[x64-client-renderer-reference.md](../x64-client-renderer-reference.md). Each item below
was checked against this PDB where the PDB can show it.

- **`PerDrawData::pad` (156) is live.** It is `shadowHighBaseOffset`, the row base
  for cascade shadow registers c224..c255. `texIndices` packs eight 16-bit
  bindless indices. `flags` bits: 1 use-transform, 2 shadow pass, 4 translated
  bindless, bits 8..15 the D3D9 blend mode (so 0x205 = translated, alpha blend).
- **Vertex registers c31 and up** come from `boneBaseOffset + N - 31` only when
  `boneBaseOffset != 0`; otherwise from `shadowBaseOffset + 17 + N`. Blocks are
  17, 48, 81, 241 or 273 rows, not always 273. The layer reads only c30 and below
  (the fog ramp at +47), so it is unaffected.
- **Projection at `+19`** holds for M2, WMO, particles and shadow casters. Terrain
  and detail doodads keep it non-transposed in c4..c7 (`+21`), liquids in c0..c3
  (`+17`). That accounts for the other ~25 %.
- **Depth is `D24_UNORM_S8_UINT`** (VkFormat 129), never `D32_SFLOAT_S8_UINT`.
  Stencil is never used: loads and stores are `DONT_CARE` and no pipeline tests it.
- **No dynamic rendering.** The client uses `VkRenderPass` for every pass,
  including UI and present. Dynamic-rendering calls the layer sees come from
  something else, most likely ReShade, which sits above the layer.
- **World render scale** (`gxWorldRenderScale < 100` or `gxWorldTargetFps > 0`):
  the world pass draws into a smaller `worldScene` target, which is then upscaled
  into the scene before bloom. Off with MSAA or `gxHiZCulling=1`.
- **Plain names** use the built-in `Msdf` programs, depth test and depth write on,
  inside the world pass. Name plates use `Ui` and `Msdf` in the UI pass after bloom.
- **The only occlusion query** is the sun glare, bracketed by
  `vkCmdBeginQuery`/`vkCmdEndQuery` on the primary command buffer.
- **Point lights:** `World::s_m2Scene` (RVA 0x01FEAF88) → `m_lightGrid` (+0x38) →
  `M2PointLightGrid<CM2Light>` (confirmed here: `m_heads[4096]`, `m_rows[64]` at
  0x8000, `m_columns` at 0x8200). Each `CM2Light` (0x78 bytes) has a live world
  position at +0x10 and colour at +0x40, including lights on moving models.
- **Per-draw interior signal:** with shadows on, an interior draw's pixel register
  c3 holds `CShadowCache::s_cutoffPlane` instead of `(0, 0, 0, -10000)`.
- **Supported plugin interface:** the client loads 64-bit DLLs from
  `<exe>\WXL\Modules` and offers a `"wxl.water.v1"` service with camera, matrices,
  far clip, map ID, lighting and fog. It has no per-frame callback yet, and it
  races the render thread if called from it.
- **New globals:** `CGGameUI::m_wmoGroupID` 0x01F4E1A0, `World::s_farClip`
  0x01FEAF98, `CMap::s_mapLight` 0x01FBA0C0, `DayNight::g_planets` 0x01FF4D60,
  `CShadowCache::s_sunDir` 0x01DA4B30 (all RVAs in this build). Note that
  `CGGameUI::m_areaID` is the zone and `m_subzoneID` the subzone.

## What this means for the layer

- **For this build,** every value in section 2 can be read from a fixed RVA, instead
  of searching for code patterns and RTTI names.
- **Players do not have the PDB.** Keep the pattern searches as the runtime path.
  Use the PDB during development to find and verify the values, and record them
  per build in `src/vklayer/northlight-client-builds.json`.
- **New sources:** zone and area IDs, weather blend targets and type changes, the
  interior building the camera is in, the outdoor and interior fog, and the
  per-model `CM2Lighting`.
- **Things to act on** (see the corrections section): the layer refuses the camera
  on transports, which the reference shows is unnecessary; the world render scale
  changes the world target's size; live point lights and the per-draw interior
  signal could remove two of the parity table's Approximated gaps.
