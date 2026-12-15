# WowClient64 PDB: answers for the Vulkan layer

15 December 2026. Source: `D:\Games\wow64\WowClient64.pdb`, next to the
`WowClient64.exe` of 13 December 2026.

## The PDB

- **It matches the exe.** Both carry GUID `{B55394E0-CD79-44D6-AC4F-5F306587F54D}`
  and age 312.
- **It is a full private PDB.** It has type records, global and public symbols and
  per-module debug info. It is not stripped.
- **No source.** The build paths point at
  `C:\Games\wow_optimize\wowdecomp\...` (`Engine\Source\Gx\CGxDeviceVulkan`,
  `WoW\Source\WorldClient`, ...). That tree is not on this machine.
- **What it can answer:** struct layouts, enum values, addresses of globals and
  functions. **What it cannot:** behaviour (order, conditions, why). Behaviour needs
  the disassembly read with these symbols, for example in Ghidra or IDA with the PDB
  loaded.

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

- `CGWorldFrame` (32,792 bytes): `m_viewProjection` at 0x528, `m_camera`
  (`CGCamera*`) at 0x8008.
- `CGCamera` (840 bytes) derives from `CCamera` (680 bytes). `CCamera` holds
  `m_position` 0x38, `m_target` 0x80, `m_distance` 0xC8, `m_zFar` 0x108,
  `m_zNear` 0x148, `m_fov` 0x1D0, all `TManaged<>` wrappers. `CGCamera` adds
  yaw, pitch, roll, `m_targetFov` and the view slots (`m_viewIndex`, `m_views`).
- `CGxDevice` (15,272 bytes): `m_projection` 0x1028, `m_projNative` 0x1068,
  `m_xforms` 0x10A8. `m_xforms` is an array of 11 `CGxMatrixStack`s of 280 bytes:
  `m_level` at 0, then 4 matrices at 8. The layer's hard-coded
  `viewSlot=0x1b98, viewStack=0x1ba0` belong to an older build.

**2.2 Transports.** `camTransportView`, `camTransportMtx` and `camTransportGUID`
exist. They are probably the camera on a transport and the transport's transform.
Which space the main `viewMatrix` is in while on a transport needs the disassembly
of `CWorldScene::Render` (RVA 0x009B8110).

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

## Still open (needs the disassembly)

| Question | Where to read |
| --- | --- |
| 2.2 Camera space on a transport | `CWorldScene::Render`, writers of `camTransportView` |
| 3.1 Pass order, 3.2 depth range | `CGWorldFrame::RenderWorld`, `gxvk::vk::frame::BeginSecondaryPass` |
| 3.4 Stencil use | render pass creation in `gxvk::vk::frame` |
| 4.1 `flags` bits | the code that fills `PerDrawData` |
| 4.3 Projection missing at `+19` | `PacketRegisterCache`, `ResolveLargeVertexConstantRows` |
| 4.5 Where the `GpuCullItem` array is | `GetGpuCullDispatchInfo` |
| 5.1 Program per name draw | `gxvk::vk::pipelines` pipeline creation |
| World render scale in use? | `BeginWorldScale`, `WorldScaleController` |
| 1, 7 Hooks and stability | the client's author |

## What this means for the layer

- **For this build,** every value in section 2 can be read from a fixed RVA, instead
  of searching for code patterns and RTTI names.
- **Players do not have the PDB.** Keep the pattern searches as the runtime path.
  Use the PDB during development to find and verify the values, and record them
  per build in `src/vklayer/northlight-client-builds.json`.
- **New sources:** zone and area IDs, weather blend targets and type changes, the
  interior building the camera is in, the outdoor and interior fog, and the
  per-model `CM2Lighting`.
- **Two things to check,** because both can be wrong without the layer noticing:
  whether the world is drawn at a reduced scale, and where the transport camera's
  view lives.
