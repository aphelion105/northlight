# Northlight Vulkan layer for the stock x64 client

This is working guide for Vulkan layer that injects Northlight into unmodified `WowClient64.exe -vulkan`. Written for whoever continues the project, human or agent. It covers the current state, how to build, run and
test, how code is organised, what is known about the client's frame, and
what to do next. For reasoning behind approach and dated history of
each iteration, see
[the injection investigation](investigations/x64-vulkan-injection-investigation-20261129.md).

Do not confuse it with other x64 Vulkan work:

| Route | What it is | Where |
| --- | --- | --- |
| **Vulkan layer (this document)** | A DLL loaded into the stock client by the Vulkan loader. The exe is not changed; players add a `version.dll` loader stub and a `northlight` folder beside it. | `src/vklayer/`, branch `feat/vulkan-layer-spike` |
| Source-linked Native Vulkan | Northlight compiled into our own client build, `WowClientNorthlight64.exe`, through a patch to wowdecomp | `scripts/integrations/wowdecomp/`, [Native Vulkan guide](native-vulkan.md) |
| x64 D3D9 proxy | The D3D9 renderer DLL used by the x64 client's D3D9 mode | `src/proxy/`, `docs/development.md` |

Both the stock-client layer and the source-linked client are supported development
routes. They have separate runtime capabilities and verification requirements.

## DXGI presentation on the stock x64 client

Recent `WowClient64.exe` builds can present Vulkan frames through
D3D11 and DXGI interop. Disable that presentation path to see the Northlight
Vulkan effects and overlay.

Extract the Windows x64 Vulkan ZIP outside the game folder, close the game,
and run Install.cmd. The installer sets this value automatically.

For manual setup, close the game and set this line in `WTF/Config.wtf`, then start
`WowClient64.exe -vulkan`.

```text
SET gxDxgiPresent "0"
```

If the game is open, enter `/console gxDxgiPresent 0` in the game
console.

## Experimental HDR presentation

Enable Windows HDR on the monitor that contains the game window. Set
`ExperimentalHDR=1` under `[Renderer]` in `northlight-renderer.ini` and use
the native Vulkan presentation path described above. Restart after changing
the output mode. HDR does not require the evidence switch. Under the same
section set `HDRColorSpace=0` for scRGB or `1` for HDR10. Check the layer
log for `HDR WSI scRGB active` or `HDR WSI HDR10 active`, a successful
`WSI first present` with `scrgb=1` or `hdr10=1`, and `HDR stock world`
with `storage=fp16`. An advertised format alone cannot confirm HDR output.

The layer keeps the app's single-layer UNORM image format and gives it one
proxy per swapchain image. HDR10 needs a packed 10-bit ST 2084 surface.
The layer tries FP16 extended linear sRGB when HDR10 is unavailable.
Unsupported surfaces retain the original output. Multiple
graphics queues require one graphics family and timeline semaphore support.
For a batch, the current swapchain's presentation result controls exposure.
A retired swapchain cannot invalidate a successful current presentation.
If a conversion aborts the batch, discard the participating current capture.
Only the aggregate result goes back as the return value.
Calibration patches use absolute luminance after composition of the interface.
The final shader applies the display transfer once, including Rec. 2020
conversion and PQ encoding for HDR10.

For a recognised world pass the layer renders visible native surfaces again
with the stock depth test set to equal. It keeps both the reference colour
and the unclamped lighting result for supported materials. It accepts a
replacement only where the reference reproduces the visible stock pixel.
The scene stays in FP16 through local lighting, GI, shadows and atmosphere.
The layer also collects verified stellar and aurora emission before tone
mapping. It writes the stock image once for later client draws. Bloom and
automatic exposure use the linear scene. See the [shared HDR pipeline](architecture.md#hdr-scene-and-output).

The panel and game UI use independent UI white. The
stock renderer supplies no reliable UI transmission texture, so the final
pass estimates coverage from colour changes. Coloured translucent overlays,
unchanged foreground colours and game gamma adjustments can be ambiguous.
Menus without a world capture use the UI transfer throughout.

## Settings

The layer takes its feature settings from the same files as the x64 D3D9
proxy, through the same settings service, and no longer from `northlight.debug.ini` or
`NORTHLIGHT_VKLAYER_*` variables. Only `GIRayQuery` has a
[launch override](#ray-query-probe-gi).

- **Shared files.** `northlight-quality.ini`, `northlight-renderer.ini`,
  `water.ini` and the other shared files are read from the folder of the host
  executable (`WowClient64.exe`), as the D3D9 proxy does. Key names, ranges,
  defaults and presets are the D3D9 ones. The feature sections below name the
  D3D9 key for each effect.
- **First start.** If `northlight-quality.ini` or `northlight-renderer.ini` is
  missing, the layer creates it and logs `SETTINGS created <file>`. A missing
  `northlight-quality.ini` gets the D3D9 factory content; a missing
  `northlight-renderer.ini` gets the HDR defaults from the HDR upgrade below
  (not the factory `Backend` line). An existing file is kept (`SETTINGS kept existing
  <file>`) and its values are used. The layer then runs the same startup
  upgrades as the D3D9 proxy: an old `northlight-quality.ini` gets the
  light-limit upgrade, and a `northlight-renderer.ini` from before HDR pipeline
  version 2 gets fresh HDR values. A settings-file failure is logged and the
  layer continues with built-in defaults.
- **When changes apply.** The layer reads the files once at start. Changes made
  in the in-game panel apply live, except the keys the schema lists as
  restart-only (`liveQuality` in `src/settings/settings_schema.h`, for example
  `GIRays`, `GIRayQuery`, `GIThreads` and `SpellLayer`), and the keys the layer reads once at
  startup (for example `AutoCavity`, `ActorShadows` and the terrain-weather part
  of `Weather`, see their feature bullets); these apply at the next start. Edits to the ini files while the game runs apply at
  the next start.
- **Gate.** Effects the layer already ran by default (contact AO and its
  methods, bloom, Horizon Haze, World Fog, fog banks, god rays, night
  brightness, rain, snow and sand on the lens, weather wind) keep running and
  follow the shared keys. The accepted families run without the evidence switch too:
  AO and bloom, Sky, haze, celestial and colour (cloud shadows,
  celestial effects, Forever sky dome, Aurora, regional appearance and sky lightning),
  Fog and atmosphere (World Fog, regional fog, fog clouds,
  god rays, lamp and equipment fog, spell fog), Directional shadows (only while the
  game’s shadow quality is 0), Local lights, GI, Screen weather and Tideglass. The
  remaining gated effects include full material relief, foliage, surface highlights,
  terrain weather and quest-marker protection.
  A gated effect stays off whatever the files say until its family is accepted
  in the [parity tracker](x64-vulkan-parity.md). To test one before then, set
  `NORTHLIGHT_VKLAYER_EVIDENCE=1` for every family, or a comma-separated list
  of family names (`AoBloom`, `Sky`, `Fog`, `Shadows`, `Lights`, `Gi`, `Materials`,
  `ScreenWeather`, `Tideglass`, `Hdr`, `Settings`; case-insensitive; unknown
  names are logged once and ignored) for only those (environment only; the
  launcher's `-Evidence` sets `1`, `-Evidence AoBloom` a list; the benchmark's
  `--evidence-family` does the same, and its `none` leaves the variable unset, so
  only accepted families run). The log line
  `GATE evidence=<0|tokens> accepted=<families or none>` shows the state.
  `Effects = 0` turns every layer effect off, gated or not.
- **In-game panel.** Ctrl+Shift+F11 opens the shared settings panel (the
  `[Renderer] SettingsOverlayKey` key, default on with `SettingsOverlay = 1`).
  A fixed set of keys that make no sense for the stock client (`hidden()` in
  `layer_settings_fields.h`, for example `Backend` and the `Native*` keys) is
  hidden. Every other key the layer does not run
  yet is greyed with the tooltip `Not active on the Vulkan layer yet.`; this
  includes the HDR keys and gated keys while the evidence switch is off. The
  Diagnostics page has a "Vulkan layer" section with the debug view, `masks`
  and `hide` classes, the evidence switch state, accepted families and the
  layer's GPU time. Ctrl+Shift+F10 switches live effects off and on for
  the session (`NORTHLIGHT Vulkan layer effects ON|OFF` in the log).
  Ctrl+Shift+F12 cycles the layer debug view. Ctrl+Shift+F9 still requests a
  capture. The panel is drawn just before present, on 8-bit UNORM and sRGB
  swapchains (`B8G8R8A8` or `R8G8B8A8` with `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`);
  the HDR path draws the panel on its 8-bit proxy before the final display conversion.
- **`GpuBudgetMs`.** The layer bounds its own passes with the D3D9 budget
  controller. Tideglass reflections trace at 75% resolution or less at level 2,
  and 50% or less at level 3. Level 3 also marches the atmosphere volume in 40
  steps instead of 48. Level changes are logged as `GPUBUDGET`. The controller
  holds its level while samples are incomplete. Partial measurements remain
  visible on the Performance page and are excluded from budget averages.
  The layer cannot tell a CPU-bound frame from a GPU-bound one and has no
  lamp-reflection cut, so the tracker lists this key as Approximated.
- **`Diagnostics`.** At 0 (default) the log keeps startup, settings, error and
  first-use lines. Per-object traces (`PIPELINE`, `IMAGE`, …), repeated and
  periodic lines, and `PACING` need 1 (**Diagnostic logging** in the panel).
  It applies live, but `PIPELINE` lines are logged at creation: before a
  `capture.request`, set it before launch.
- **Debug file.** `northlight/northlight.debug.ini` keeps only `near`, `far`, `fov`,
  `depthmax`, `live`, `debug`, `masks`, `hide`, `equipmentfogtrace` and
  `tideglassmagmabracket`. Any other key is logged once as `northlight.debug.ini: ignored (not
  a diagnostic setting): <key>`; old effect values are not migrated. The
  old keys `fogterrain`, `fognoise`, `hazeedge`, `hazesolar`, `aoactor` and
  `staticshadowfar` no longer exist as player settings: they are constants or
  test-only switches now. The
  environment variables the layer still reads are `NORTHLIGHT_VKLAYER_` plus
  `MARKER`, `CAPTURE_AT`, `NEAR`, `FAR`, `FOV`, `DEPTH_MAX`, `AO_DEBUG`, `MASKS`,
  `HIDE`, `LIVE_PROJECTION`, `SCAN_PROJECTION`, `AURORA_CAPTURE`,
  `EQUIPMENT_FOG_TRACE`, `SPELL_FOG_TRACE`, `TIDEGLASS_REFLECTION_VIEW`,
  `TIDEGLASS_MAGMA_BRACKET`, `WATER_SNAPSHOT`, `NO_BLOOM`, `EFFECT_TIMING_PERIOD`, `GI_MEASURE` (`1` = log static GI solve cost and how
  long requested probes take to reach a frame; with `Diagnostics=1`, `LOCALPROBEGI measure` also appends GPU sub-timers `reclaim`, `submitWait`, `gpuWait`, `decode` and `vis`), `GI_RAY_QUERY` (`1` = solve static probes on the
  graphics card when it supports ray queries, `0` = CPU only, other values use the saved setting, see [ray-query probe GI](#ray-query-probe-gi); one `GIRAYQUERY` log line per device says whether it's
  available or why not, and one `GIRAYINDEX` line per prepared area gives the models built and reused, the placements, the GPU scene's memory
  and the preparation times, or why the area stays on the CPU. Each static pass that offered probes to the graphics card logs one `GIRAYBATCH` line with how many it
  offered and how many answers it used. `GIRAYLIT` marks the first frame lit by a probe that used such an answer, and
  `GIRAYTRACE` says why tracing stopped, or at shutdown how many batches were traced) and `EVIDENCE`.
  `NORTHLIGHT_VKLAYER_GPU_FIXTURE` and `NORTHLIGHT_VKLAYER_POINT_ATLAS` are
  build-time macros, not environment variables. `MAGMA_RECEIVER_VIEW` and
  `SKYCLOUD_VOLUME_UNAVAILABLE` are read only in GPU-fixture builds, as are the
  `NORTHLIGHT_TEST_*` switches, for example `NORTHLIGHT_TEST_WORLD_READY`
  (`1` = verified world, so no colour bounce; `0` = none, bounce 0.12; unset =
  the fixture's real result, no verified world) and `NORTHLIGHT_TEST_NAME_MASK`.

## Status (1 December 2026)

Working:

- **Rain on the lens.** The layer reads precipitation from the verified x64 weather object for rain, snow and sand. If the read fails or `WeatherMemory=0` is set, native draws drive the lens. Cached roofs shelter all three effects. The layer samples the current scene through the water before the HUD. In `northlight-quality.ini`, `RainLens` enables the effect, `RainLensStrength` sets its opacity (0–100), `RainLensSize` scales the drops (25–300 percent), and `RainRivulets` enables flowing trails.
- **Snow on the lens.** Snow deposits crystals of different sizes. They melt into individual beads and refracting channels near classified fire fixtures. For proximity heat the layer reads the installed Northlight light catalog at `world-cache/lights/<map>.fgl` on a worker. Without the catalog, flakes stay cold. The layer checks nearby world geometry for shelter and line of sight to the flame. Use `SnowLens`, `SnowLensStrength` and `SnowLensSize` to tune the layer. Edge frost has separate `SnowFrost` and `SnowFrostStrength` controls and can grow with the individual flakes hidden.
- **Sand on the lens.** Sandstorms leave a wind-blown veil, angular grains and fixed dust deposits. Set `SandLens`, `SandLensStrength` and `SandLensSize` in `northlight-quality.ini`. Projected wind and camera motion move the veil while adhered dust stays on the glass. Set `WeatherCameraMotion=0` to disable the camera response for rain, snow and sand. The layer keeps its GLSL lens glue (`lens_rain.frag`, `lens_grit.frag`, `lens_deposit.frag`, `lens_material.glsl`) over the shared `rain_lens.hlsli`, `snow_lens.hlsli` and `lens_coatings.hlsli` maths; `x64-d3d11` is the parity reference for all Screen weather keys and keyless features, and there is no rain mask MRT.
- **Screen weather.** With `Weather = 1` (and `Effects = 1`), world rain streaks run with D3D11's source-alpha blend (`RAINBLEND`), and uploaded textures are tagged with the D3D11-shared `NorthlightTextureIdentity` and `NorthlightStockWeather` rules so native rain mist draws are hidden while it rains (`MISTSKIP`). On character/menu glue frames, the layer recognises catalogued backdrops without a client patch (`MENUBACKDROP`), builds a bind-pose actor BVH for shelter checks, runs D3D9's compiled `surface_effects.hlsl` precipitation entries sized by `RainDropSize`/`SnowFlakeSize` (`MENUWEATHER`), and draws the snow lens on the backdrop. Contact AO, fog, lighting, shadows and HDR on the backdrop are out of scope for this family.

- **Loading.** The loader inserts the layer for one process, alongside the
  ReShade 6.8 implicit layer. The client runs from login to in-world.
- **Inspection.** Every shader module is named by its D3D9 shader. A frame
  capture dumps the command stream, including the worker-thread secondaries,
  and decodes each draw's per-draw record.
- **Injection point.** The layer's own passes run after the world render pass,
  before bloom, the UI and ReShade.
- **Contact AO.** D3D9's contact AO renders correctly (mode 3). It darkens
  creases, step edges and the ground under characters and props.
- **AO methods.** In `northlight-quality.ini`, use `AOMethod = 0` for Contact, `1` for HDAO,
  `2` for HBAO+, `3` for GTAO, `4` for ASSAO or `5` for VBAO. All kernels use the
  same masks, depth-aware filter and composite. `AOQuality` selects
  High (0), Medium (1) or Low (2). High HBAO+ and GTAO can correct silhouettes
  for skinned models with matching scene depth. Compatible stock shaders
  also identify skinned instances inside indirect draw batches. Actor
  correction runs only where D3D9 applies it; `debug = 9` in `northlight.debug.ini` inspects it.
- **Matched AO.** AO and bloom match D3D9 and are always on (the family is
  accepted; `Effects` still gates them). On a full SDR frame with a sampleable
  world colour, the layer's kernels, blur (AOBlur) and Composite are compiled from
  `shaders/effects.hlsl` and `ao_actor.hlsl` (generated header
  `ao_bloom_matched.h`, code in `src/vklayer/ao_bloom_matched.inl`). It takes a
  full-resolution `pre-ao scene` copy for the kernels. The final pass replaces
  RGB using a new copy if sunlight or the world composite changed the scene.
  A failed second copy leaves the current lighting intact and skips ordinary AO.
  Colour bounce is 0.12 only when there is
  no verified world, else 0. Without the pre-AO copy (non-SDR or unsampleable
  colour) no AO runs. Debug views 1 and 2 come from Composite (`Options.z`),
  3-7 from the `DebugView` entry, appended to the adapted `effects.hlsl`
  source by `scripts/build_vulkan_layer.py` (`shaders/effects.hlsl` is not
  edited). The log lines are
  `CONTACTAO path=matched method=%u quality=%u bounce=%.2f` and
  `AOACTOR active path=matched ...`.
- **Matched bloom.** The default contact filter works at half resolution.
  Direct sun uses the pre-AO copy. Relighting requires the later world
  composite copy and skips bloom if that input is unavailable.
  With `HDRWideBloom=1`, the layer uses the same reduction,
  Gaussian resolve and per-pixel cubic reconstruction as the HDR backends.
  It extracts highlights using the SDR threshold from `effects.hlsl`. Both
  paths preserve world alpha and composite after fog, sky and celestial,
  before the lens. With no other effect, one scene copy serves both passes.
  `CONTACTBLOOM active path=matched wide=1` identifies the wide path.
  `NORTHLIGHT_VKLAYER_NO_BLOOM=1` disables the layer's bloom for diagnostics.
- **Name mask.** `NameMask` (default on) protects
  world names from AO, bloom, fog and the other layer effects, as D3D9's stencil
  does. Draws of the stock name program (fixed-function, SRC_ALPHA blend that
  passes `NorthlightNameBlend::name`, depth test, full-world viewport; pinned by
  `nlvk::stockNameProgram`) are replayed into an R8 `name mask` target that ends
  as `1 - glyph alpha`. A `pre-effects scene` copy is taken after the mask replay;
  `name_restore.frag` draws it back over the names after bloom and before the
  weather lens. `NameMaskDebug = 1` tints the protected pixels 50 % magenta
  (`name_restore_debug.frag`). `MASKS frame` reports `name=<n>` and the log
  shows `NAMEMASK path=matched`. Unlike D3D9, which checks the `c3` clip row to
  tell world names from screen UI, the layer relies on the world-pass
  restriction (name plates and screen UI draw in later passes) plus the
  per-draw viewport test; the `c3` probe was not run.
- **Live camera projection.** The layer reads the client's projection every frame
  from the per-draw constant rows (see "Camera projection" below). Reads succeed
  on more than 99.7 % of frames in the original capture. A held projection
  requires the same map, render offset and extent.
- **Draw classes.** Every draw is classified from its pipeline's shader names:
  terrain, WMO, model, particle, liquid, fixed-function, and others (see
  "Draw classes" below). Each class can be hidden live to check the result
  on screen.
- **Masks.** Contact AO skips water and keeps effects (particles, decals,
  weather) on top of the AO, as the D3D9 proxy does. The masks
  come from replaying the world pass's mask-class draws (see "Masks" below).
  They pass the GPU test and were checked in game.
- **World state.** Once per frame's world effects the layer reads the camera, view,
  map, sun direction, sky colours and day fraction from client memory (see
  "World state" below). In game the world grid (mode 4) stays fixed to the
  ground while the camera turns and moves.
- **Fog preservation.** The layer reads the game's fog every frame from
  the M2 constant rows (see "Fog" below). The AO composite then leaves
  the fogged share of each pixel unoccluded, as the proxy does.
- **Effect host.** Every injected pass (contact AO, the depth inset, the
  world grid) runs through one host: targets, the sampled depth, a scene
  copy, a `Regs { vec4 c[256]; }` uniform block in the translated effects'
  layout, and GPU timestamps per pass (see "Effect host" below). Contact AO
  through the host gives the same frame, byte for byte, as before it.
  A marked world composite prepares the ordinary, unlit and room draws
  before any colour write. If preparation fails, the separate sun resolve
  still receives the original scene. All room levels share one prepared
  draw state and supply their own stencil reference and lighting constants.
- **Horizon Haze.** The layer uses the source-linked client's GLSL and the
  shared horizon constants driven by `SkyFrame` (resolved sun/moon orbit, per-zone
  `sun_horizon_haze`/`moon_horizon_haze`, sun lift hue, and appearance offset). It
  refreshes the scene copy after Contact AO and applies haze using the current world
  camera, projection and native fog. Water and transparent effect coverage retain
  their captured colour. Hardware tests cover distant geometry, the near box, world
  elevation, camera roll, alpha preservation and unavailable frame inputs.
- **Bloom.** With `Effects` enabled, `HDRBloomStrength` scales the SDR gain
  for both radii. Zero disables the effect. The default strength is 1.
  `HDRWideBloom` defaults to 0. Both keys live in the `[Renderer]` section of
  `northlight-renderer.ini` and apply without HDR presentation.
- **Presentation diagnostics.** The log records the formats exposed to the
  stock Vulkan instance and each swapchain's first successful Present. The
  `scrgb` field requires both an FP16 image format and extended linear sRGB
  colour space. The log reports the physical swapchain after HDR negotiation.
- **Materials preview.** Set `NORTHLIGHT_VKLAYER_EVIDENCE=Materials` before
  launching the game. Terrain, WMO, DetailDoodad and M2 use the same relief
  and canopy shaders as the source-linked client. The layer verifies the
  sampled texture, draw record, UVs and render target before replacing a draw.
  Enable `AutoBump` and choose normals, parallax or displacement per family.
  Restart after changing geometry modes. Missing tessellation support leaves
  the original geometry in place. The same preview protects recognised
  quest markers with `NameMask=1`. A matching glow texture alone is insufficient.
- **Wall displacement.** Ctrl+Shift+F10 leaves startup-created wall pipelines active.
  Set `Effects = 1`, `AutoBump = 1` and `AutoBumpWalls = 3`
  and restart the game. The layer subdivides compatible opaque WMO surfaces
  near the camera and offsets the new vertices using the diffuse texture.
  The original edges stay fixed. Strength, distance and detail follow
  `AutoDisplacementStrength`, `AutoDisplacementDistance` and `AutoDisplacementDetail`.
  The layer keeps the original geometry on devices without tessellation
  and for unsupported shaders or descriptor layouts.
- **WMO texture cavity.** Set `AutoCavity = 1` (with `Effects` on) and restart for verified opaque
  `MapObjDiffuse:0` and `MapObjDiffuse:3` pipelines. This effect is gated (Materials), so it needs
  `NORTHLIGHT_VKLAYER_EVIDENCE=1`. The setting is
  read when the layer creates the game's graphics pipelines.
- **Static sun shadows.** Set `WorldShadows = 1` in `northlight-quality.ini` (strength from `ShadowStrength`,
  softness from `ShadowSoftness`, contact radius from `ShadowContactRadius`) to enable
  the near and far cascades in supported daytime SDR scenes. The layer loads
  world-cache casters and cutouts asynchronously. The cascade layout follows D3D9: a near
  radius of 48 yards and a far radius of 288 (flight coverage can grow it), both as 1024 maps
  with a 64-texel reuse margin. The sun direction is quantised (`ShadowDirectionSteps`) with a
  one-second crossfade, the pivot is corrected, and refresh cadence comes from the shared
  `directional_refresh.h`. `StaticCacheSlices` is a no-op because each map is redrawn in one draw.
  The near and far projections snap to their texel grids. Opaque receivers fade out
  from 240 to 288 yards. Water, effects and sky keep their captured colour.
  The receiver is D3D9's HLSL compiled to SPIR-V by `build_vulkan_layer.py` (`DirectionalShadow`, a
  hard-filter wrapper at `SoftShadows=0`, the transition entries, and `ActorShadow`/`ActorTiles`). It
  writes a half-resolution visibility target that the `StaticSunCompositeExternal` variant applies.
  The apply runs after the pre-AO copy (`pre-ao copy`, then `static sun copy`), and AO composites from a
  second post-shadow copy. A SPIR-V variant can suppress the stock terrain
  shadow (`TERRAINSHADOW`). Automatic replacement affects later draws only
  after a successful submission of a resolved replacement for all active
  sources. A new world supersedes older pending decisions. Direct user
  choices apply immediately. Terrain and decal policy belongs to each device.
  The blob decal filter (`BlobShadows`, `BlobShadowStrength`) decodes BC1/2/3
  blocks from mapped transfer data at submission. It follows writes in
  execution order, including secondary command buffers. Rewriting the staging
  bytes before submission changes the result. A discarded recording cannot
  classify an image, and an unverified overwrite leaves the native decal.
  Regional reach comes from `terrain_radius` in
  `shadow-range-profiles.ini`. Terrain has its own raster arena, capped at 192 MiB
  and subject to the device storage-buffer limit. The terrain and far-model
  regions grow in flight. If a larger region exceeds the geometry or arena
  limit, the layer retries at the base reach.
  Both sun and moon cast directional shadows via dual-source `WorldLighting` (with
  `shadow_contrast`, rain/underwater shadow softening, and 2D `NorthlightMoonClouds`
  cloud shadows from the accepted Sky family). The layer draws only while the client's own shadow quality is 0 on a verified,
  readable build. Otherwise the layer logs `STATICSUN native owned=0`. Set `WorldShadows = 0` to disable both.
- **Contact Shadows** (on in Quality, off in Balanced and Performance). Set `ContactShadows = 1` in
  `northlight-quality.ini` or use World shadows in the overlay. With Northlight
  world shadows active, the shared trace spans up to 0.35 yards or 12 pixels
  toward each contributing light. The fallback uses only the dominant light.
  The darker visibility wins before shadow strength is applied. Lamp attenuation
  keeps its original sunlight estimate. Changing the switch resets lighting history.
  No additional draw or texture is needed. Only visible depth can block light,
  so hidden, off-screen and subpixel casters still rely on shadow maps. Thin
  objects between samples can be missed. The effect fades near view and map edges
  and avoids the water boundary where half-size lighting blends onto water.

  The trace samples five points at intervals of one sixth of its length.
  The endpoint has zero weight, so all backends skip that depth read.
  The measurements below include the original endpoint read.

  GPU time in milliseconds, median / 95th percentile, on a GeForce RTX 3080
  in a fixed outdoor city view with crates and a lamp post. These are total
  times for the affected lighting passes, including both draws for two sources.
  The timing build varied the loop count at runtime, forced a second light
  opposite the first horizontally for the two-source case, and disabled local
  lights and GI for fallback. Each block skipped 60 warm-up recordings, then
  measured 120. Each count ran twice in reverse order with interleaved off
  blocks. Some high percentiles varied substantially between blocks.

  | Resolution and path | Off | 6 | 8 | 12 |
  | --- | --- | --- | --- | --- |
  | 1080p primary, one | .031 / .032 | .050 / .052 | .055 / .293 | .065 / .307 |
  | 1080p primary, two | .056 / .355 | .095 / .358 | .104 / .407 | .121 / .124 |
  | 1080p fallback | .067 / .068 | .152 / .152 | .169 / .172 | .204 / .208 |
  | 1440p primary, one | .048 / .049 | .082 / .083 | .090 / .091 | .107 / .108 |
  | 1440p primary, two | .085 / .087 | .153 / .158 | .169 / .175 | .199 / .206 |
  | 1440p fallback | .114 / .198 | .247 / .527 | .502 / .549 | .638 / .647 |

  Six samples had the lowest enabled median in every case. In the 1440p
  post crop, 315, 319 and 318 pixels respectively darkened by more than three
  RGB levels on average at 6, 8 and 12 samples, counting only pixels stable
  to within one level across two off captures. Idle animation made a similar
  comparison at the boots unreliable. The six-sample movement review passed.
- **Animated caster shadows.** Set `ActorShadows = 1` before launch and enable
  `WorldShadows`. Compatible direct and indirect M2 draws keep their stock
  skinning and alpha tests. The layer checks the projection against the current
  world view before reprojecting into the near caster depth map. The indirect
  vertex shader checks each instance using its live draw record. Mismatched
  projections and unverified layouts skip the caster map. One-bone rigid models (bone
  indices, no blend weights) cast like skinned ones and are exempt from
  `MinSkinnedTriangles`.
  Sun, moon and lamp selection histories stay separate. The CPU budget
  measures their actor work once per world, excluding intervening passes.
  If the detail target is unavailable, the near pass includes its casters.
  The static cascade centre, projection and fade follow the accepted
  submission and its frame resources. Two overlapping recordings can require
  separate near and far depth maps for each active source.
  Unlike D3D9 they are not skipped when a static placement already covers them (the static tiles carry no
  placement index), so such a model is drawn into the map twice at the same depth.
  Depth-only actor shadow passes bind the unculled pipeline variant (`VK_CULL_MODE_NONE`) so open character
  seams and joints do not leave holes in the detail shadow map, and apply dynamic slope-scaled depth bias
  (`6.0` on the fine detail map, `2.5` on near/far cascades) to suppress low-poly self-shadowing while keeping
  feet grounded.
- **Posed model normals (`ModelNormals`).** Compatible lit M2 draws (`model_normal_spirv.h`) export their
  skinned view-space vertex normal at `Location 12` into an `R16G16B16A16_SFLOAT` target (`xyz` normal, `w`
  linear depth) with `VK_COMPARE_OP_EQUAL` against the world depth buffer. `world_normals.frag` reads this
  stream at binding 13 (`c[79].x > 0.5`) before falling back to depth-derived normals, preventing faceted
  close-up shading on characters and NPCs.
- **World Fog.** The layer loads the optional local `forever-atmosphere.bin` from
  beside the game executable. In covered outdoor regions, the source-linked
  atmosphere shader integrates the authored layers against world depth at
  half resolution. The depth-aware composite preserves water, transparent
  effect coverage and target alpha. With local `world-cache` geometry and
  fog tiles, a CPU worker builds the source-linked client's height field and
  the volume samples it along each ray. The native light reference height
  works as the fallback while the field loads or when tiles are unavailable.
  The layer uses that fallback on its own when the field is missing. Authored noisy
  layers advect the source-linked renderer's repeating 3D volume in world
  space. The fog stays smooth while the volume is built on a worker and
  when the selected profile has no noise. Set `WorldFog = 0` in `northlight-quality.ini` to disable the pass.
  - **Medium.** The profile medium (density, height scale, `fog_strength` on air and ground, per-source gain and glow
    tint, sky visibility, dense-zone damp) comes from the shared `NorthlightImportedFog` helper, as in D3D9.
  - **Shafts.** `Godrays` shadows sun and moon light in imported fog, regional fog and fog clouds with the static
    shadow maps. Shafts snap at a `ShadowDirectionSteps` step. Cloud shadows on fog light use one camera estimate
    from the Sky slice's cloud transmission, not a per-point sample.
  - **Froxel atlas.** The imported atmosphere uses a grid of 16 by 16 pixel columns with
    64 depth slices. The compute passes use up to three RGBA16F images per live extent.
    The grid rounds up, so a one-pixel resize can change its shape even at the same
    half resolution. If the prefix pass fails, the layer tries a single current build.
    If compute or the resolve cannot produce a volume, the layer raymarches it.
    Image allocation failures and transient compute creation errors retry with a delay.
    Noise uploads can retry using the original voxels and their matching quantiles.
  - **Fog temporal.** Regional fog and the raymarch fallback use D3D9's `FogTemporal`.
    The first pass seeds the history with zero weight on prior fog. Reuse requires
    consecutive frames with compatible half-resolution distance. Lighting supplies
    this distance when possible. A fog-only pass can supply it without lighting.
    Fog clouds have no temporal pass.
  - **History ownership.** A one-time primary can propose new light, distance, fog and
    froxel slots. Successful queue submission publishes the slots with their camera.
    A failed submit allows a retry. Reset, re-recording and failed command buffer
    completion discard the proposal. Destroying a source view, image, framebuffer
    or render pass also discards a pending proposal and its provisional readbacks.
    Each recording tracks its own sources, even when a handle is reused. If a
    fence signals before the driver call returns, the submitting primary retains
    ownership through publication. Cached framebuffers and descriptor sets
    keep the images alive. After their last release the device can retain one
    idle set for the most recent successfully submitted history. This allows
    the client to recreate its views and command pools between frames.
    A successful change of history extent retires the old idle set. Device
    teardown releases all sets.
    A single graphics queue uses the recorded pass dependencies. With multiple
    graphics queues in one family, reuse requires a completed private timeline
    point, or at least eight temporal submits that all went to one queue.
    Changing queues also acquires that point for memory visibility.
    A busy slot, a reusable primary or unsupported ordering uses current results.
- **Rain on the lens.** The current rain intensity feeds the shared droplet
  simulation. Beads coalesce and moving drops leave winding rivulets. Both
  refract and internally reflect the scene after AO and haze. `RainLens` enables the effect and `RainRivulets` enables the trails.
  `RainLensStrength` and `RainLensSize` take the D3D9 defaults.
  Roof and fire lookups retry independently. A valid empty catalogue is cached.
  A heat lookup checks that the worker covered its whole search radius.
- **Regional Fog.** Regional fog follows `WorldFog`. It uses the cached density field
  where the imported atmosphere is inactive, draws its own shadowed shafts and follows D3D9's horizon haze
  order (no conventional haze under a valid imported profile).
- **Spell fog.** `SpellLayer`, `SpellFog` and `SpellLayerClasses` fold fog into translucent draws at draw time, with
  no deferral. A SPIR-V rewriter edits each admitted stock fragment shader (particle, projected and blended model
  draws of the four admitted blend pairs) to call a donor module compiled from the shared `SpellFog.glsl`. A
  rewrite that fails validation keeps the stock pipeline and logs once. Class 8 ("other") is never folded.
  Without an imported profile the regional fog curve drives the fold. The layer's copy of the donor squares the
  curve's transmission (and scales the in-scatter to match) because the distance-only curve lacks the world fog's
  height, rolling and cloud terms; the exponent is in `compile_spell_fog`. Alpha effects are protected from the
  lighting composite by the effect mask (see below). `SpellTrace` logs fold decisions (`SPELLTRACE`).
  An inline draw can fold fog only after publishing the current curve to
  valid storage. A failed publication leaves the native draw in place.
  The early curve admits only a published terrain field and never starts its build, so `SPELLFOG early curve skipped: current terrain field unavailable` logs once per device, on the first frames after a map load, teleport or move beyond twice the refresh distance, until the worker finishes (about 60 ms in a Kalimdor load). Each skip reason logs once.
- **Backdrop lighting.** A verified character selection scene can use fog, sky,
  directional shadows, probe GI, AO and bloom with precipitation off. The
  captured bind pose uses the first bone for placement. It can miss animated
  geometry and does not provide per-lamp shadow correction.
- **NightBrightness.** The selected native or Forever solar orbit ramps in the
  shared ambient lift (`renderAmbient`) at dusk. Half-resolution world normals come
  from the captured depth. `NightBrightness` sets the strength; the pass treats sky,
  water and transparent coverage as protected.
- **Sky clouds.** The layer ignores legacy `SkyClouds=1` requests for both
  visible cloud passes. `SkyCloudCoverage` still sets projected cloud coverage
  in `WorldLighting` and probe GI. `CelestialStyle = 1` selects the Forever orbit and sky dome.
- **Celestial discs, glare, Forever sky and regional appearance.** Set
  `CelestialEffects = 1` to replace stock sun and moon billboards with mipmapped
  `world-cache/celestial/{sun,moon}.fct` discs, profile-tuned glare occluded by the
  captured `skyLayers` cloud mask, and a haze-coupled fallback solar veil. Set
  `CelestialStyle = 1` to replace the sky dome gradient with `CelestialSkyPS` from
  `forever-atmosphere.bin` / `ExpansionAtmosphere`. Live per-zone
  `celestial-profiles.ini` keys and `[Appearance] Palette` drive the 3D grading LUT
  on every world frame before `name restore`, plus `shadow_contrast` and horizon
  haze. Sky-band lightning draws (from `northlight-emission.bin` or Zul'Drak's DXT1
  hashes) are captured into an 80x45 target and feed `LocalFlash` when
  `EquipmentLights` is on.
  The layer uses the projection and camera orientation recorded with the
  flash. A result can contribute once within two consecutive world passes.
  Changing maps or skipping flash detection invalidates older captures.
  Each disc loads and builds its mip levels on a background worker. Pending or
  missing artwork leaves the native billboard visible. Only a successful disc
  draw in the previous world pass enables suppression for that body. A failed
  image upload retries from the finished levels. Missing or invalid artwork
  stays unavailable for the life of that device.
  Grading follows the latest requested region. If the worker cannot start
  or bake a table, the layer retries after 250 ms and doubles the delay up
  to four seconds. A new grading key bypasses the delay.
- **Tideglass underwater.** With `Underwater` (water) or `Slime` (slime) on in `water.ini`, the layer applies the shared
  absorption and underside optics. The layer uses the
  verified camera immersion depth to place the water plane and keeps world
  alpha and effect coverage. When the client cannot classify the liquid, the
  layer can read the optional `northlight-liquids-d3d11.bin` from the directory
  containing `WowClient64.exe`. The player package omits this game data. With
  neither source available, the layer skips the effect.
- **Tideglass surface.** With `Surface` on in `water.ini`, the layer paints ordinary water.
  The shared water shader uses the color and depth captured before the first
  liquid draw. It applies to verified ordinary-water draws seen from above
  and preserves later effects, dry pixels, and destination alpha.
  After 30 frames without a visible liquid pixel its passes stop, until one is visible or more
  liquid is drawn. Stock water can show for a few frames then.
  The wave, foam, clarity and blur keys act through the shared shader. Shore foam, shore
  waves and slime folds need `northlight-liquids-d3d11.bin`. World-cache terrain fills in
  ground heights it lacks, up to 320 yards above or below the camera as on D3D9: the ground
  under floating Dalaran is not the bed of its canals. `FineHighlights = 1`
  selects the finer sun highlights and adds glints from up to four nearby lamps, which
  also needs `LocalLights`. The view into the water never takes color from something in front of it.
  Storms, and fog that ends within 800 yards, make the water duller. `OvercastWater` sets how much,
  from 0 (off) to 1, and the default is 0.75.
  `Caustics` sets how strong the moving lines of sunlight on submerged ground, objects and characters are,
  from 0 (off) to 4, and the default is 1. They follow the sun or moon. A projected cloud (`CelestialEffects`, `SkyCloudCoverage`)
  between it and the camera takes up to 85% of them. Storms hide them, and so do
  world shadows (`ShadowStrength` above 0), also while swimming. The surface is painted before
  the shadow maps are drawn, so a later pass, `Tideglass caustics`, adds this light. Without
  shadow maps the caustics are unshadowed. The other Tideglass renderers use the same `Caustics` setting.
  The same setting scales the light the waves reflect upward. Look for a faint moving pattern on canal walls and hulls that face
  the sun, and under docks and bridges. The pass `Tideglass caustic bounce` follows the mirrored sunlight from each surface down to
  the water it came from, and tests the shadow maps there. The foot of every wall, up to 4 yards above the water, also gets light
  from sunlit water within 4 yards, whichever way the wall faces. An underside right above water also gets
  light from sunlit water up to 10 yards beside it. The light fades out 14 yards above the water and 110 yards
  from the camera. It needs `Surface`, the shadow maps and the water heights in `northlight-liquids-d3d11.bin`. Without any of
  them it is not drawn, because nothing would keep it off water indoors.
  `AntiAliasing = 1` smooths the edges of the painted water with the shared FXAA shader. Slime, magma,
  dry ground and anything drawn over the water stay as they were.
  When `northlight-liquids-d3d11.bin` is present, pixels it identifies as slime
  or magma, or where liquids conflict, are not painted as water. `ReflectionProducer`
  in `water.ini` picks what the water reflects.
  `3` (World) reflects visible scenery and static scenery from the installed
  world cache, prepared in the background. Dense places may reach less far than
  `ReflectionDistance`; the log gives the reach. `ReflectionSceneryDetails = 1`
  adds the props in buildings within 224 yards.
  With that scenery loaded, moving ships and zeppelins reflect too. Their models come from
  `world-cache/transports`. If the log says one is missing, rerun the installer.
  `0` (Host view) reflects visible scenery only, and `2` (Sky) reflects the sky.
  `1`, a file-only test scene, adds two fixed boxes over a river in Elwynn Forest.
  The water also reflects only the sky with `ScreenReflections = 0`, with
  `ReflectionScenery = 0` under World, and while World or the test scene has no geometry to show.
  Reflected sky, also on slime, keeps the colors last seen on screen, by height and side of the sun.
  Before any were seen, or when world passes run on several queues, it takes the fog color.
  Fog clouds reflect too, on water but not slime, while `ScreenReflections` is on. They are drawn before the
  shadow maps, so the sun lights them unshadowed.
  `Reflection` and `NearReflection` set the strength when looking down. At a glancing angle the
  water stays a mirror, even at 0. `ReflectionDistance` lets scenery reflect up to 528 yards
  away (`0`, Standard), 480 (`1`, Short) or 816 (`2`, Far). `ReflectionResolution` traces the
  reflections at 50, 75 or 100 percent of the screen size, and each water pixel uses only the
  results that belong to its own surface.
  The optional `water.ini` beside `WowClient64.exe` supplies Tideglass settings.
  With the family open at startup, the layer prepares water capture and the actor
  mirror even when their settings are off, so saving them on needs no restart.
  The experimental actor mirror, enabled with the other reflection passes, also replays supported
  moving skinned M2 draws, on waves and at every `ReflectionResolution`. A matching water plane from
  `northlight-liquids-d3d11.bin` and the current static world cache are required.
  The actor pass contributes only where its reflected depth is nearer than
  the screen-space and static hits.
- **Tideglass slime.** With `Slime` on in `water.ini`, the layer paints the slime that
  `northlight-liquids-d3d11.bin` identifies, seen from above; without that file slime keeps
  its native look. The color follows the player's area: its own `[RegionalSlime]` value, else
  its zone's, else `Default`, else `RegionalSlimeStrength` in Undercity (1497). A new area
  blends in over 2 seconds. Slime has its own ripples and reflections, without the
  off-screen actor mirror. The client draws actors after building slime, so the layer redraws the
  opaque ones into the scene before the liquid. Shore folds need the ground height map.
- **Tideglass magma.** With `Lava` on in `water.ini`, the layer shades the
  verified magma receiver with the Native patterns and screen-space
  shorelines. Fel magma turns green, told apart by its stock texture; unknown art keeps
  the ordinary colors. Magma and slime share the same stock shaders, so this needs
  `northlight-liquids-d3d11.bin`. Without it, or where it has no matching liquid,
  magma keeps its native look. Patterns bake once and are reused across frames on devices with
  one graphics queue family. Multiple graphics queues share the patterns when
  timeline semaphores are enabled. The magma shader preserves water, transparent
  coverage and destination alpha. The layer also uses the Native screen-space glow on nearby opaque surfaces with a mipmapped
  quarter-resolution halo, but only if the shading succeeded. The `tideglassmagmabracket = 1` startup option in `northlight.debug.ini` tests
  ownership using depth captured immediately before and after the stock magma
  draws, and does nothing with `Lava` off. It is limited to a contiguous verified magma block in a compatible
  mixed secondary command buffer. Banks follow the ground heights near the
  camera, glow out to about 290 yards. Temporal stirring remains pending.
- **Tideglass ship wakes.** With `Surface` or `Underwater` on, the layer uses verified ship motion and the shared analytic wake shader. The stock
  layer retains recent paths per device and clears them when the map changes.
  Validated rain draws drive the shared surface rain rings, with their strength
  controlled by `RainRingStrength` in `[Water]`. On water seen from below, which has no rings
  on D3D9 and D3D11, the client's own weather value drives them.
- **Tideglass contact ripples.** Bodies moving through the water surface leave
  waves that spread and fade. `Ripples` in `[Water]` turns them on and
  `RippleStrength` scales them. With the Tideglass surface on, the client's own
  wading rings (`ripples`) are hidden either way. Contacts come from model draws, so every body has
  the same size, and need `northlight-liquids-d3d11.bin`. They are off when the
  device lacks filtered 32-bit float targets,
  has more than one graphics queue family or runs world passes on several queues.
  The log then gives the reason after `TIDEGLASS contact ripples unavailable`.
- **Tideglass puddles.** With `Puddles` above 0 in `water.ini`, rain fills puddles on flat or
  hollow open terrain within 70 yards. They fill over `PuddleFillSeconds` and dry over
  `PuddleDrySeconds`. They reflect visible scenery, with sky color where the screen trace misses. The ground shape comes
  from `northlight-liquids-d3d11.bin` and `world-cache`; where neither knows it, the ground
  stays stock.
- **Aurora.** `AuroraStrength` drives the shared ribbons (100 is native strength)
  and 6-face cubemap angular radiance capture into Probe GI (when `geometryShader`
  is supported).
  The layer drops angular samples 1,500 ms after capture and invalidates
  them when the map, strength, activation or Forever setting changes.
  After the fence signals, the layer copies 48 KiB under the host mutex.
  Integration uses the private copy and a fixed 32x32 sector and weight table
  outside the mutex. Publication checks selection, revision, capture time
  and age again so a delayed result cannot replace a newer capture.
  Flash, visibility and aurora readbacks share fence handling. If a copy
  reaches a queue but its fence submission fails, the slot stays busy. A
  later submission on the same queue fences the discarded sample. Teardown
  waits for the device if a copy still has no fence.
  The layer identifies the authored stock sky draws. The local mask path
  blends the ribbons after the world pass, against the final depth and
  with destination alpha preserved.
  Some client builds reject the incomplete Icecrown mip chain. The installer
  reads the mask from the highest-priority local game archive, verifies its
  file and mip identities and stages it next to the layer DLL if missing.
  A custom or unavailable mask leaves the game texture path in place. The
  Aurora benchmark can do the same in its private client. The ZIP contains
  no game artwork. For a manual installation, run the following command.

  ```powershell
  python scripts/build_aurora_catalog.py --client D:\Games\wow64 --stock-mask-out D:\Games\wow64\northlight\aurora-mask.blp
  ```
- **Snow, frost and sand on the lens.** Recognized precipitation draws drive
  the shared snow and sand simulation and the original weather artwork.
  `SnowLens`, `SnowFrost` and `SandLens` can be switched independently.
  The strength keys end in `Strength` and accept 0 to 100 percent.
  With the world cache installed, the layer checks static shelters above the
  camera and tests line of sight to nearby catalogue fires. An exposed fire
  converts snow on the lens to water and reduces frost. If geometry is absent
  for the current region, the weather draw still drives the lens effect.
- **Local light visibility.** Vulkan checks which fixed lamps can illuminate surfaces visible from
  the camera in every direction. Confirmed hidden lamps are excluded before applying
  `LocalLightLimit` (default 128, maximum 256). A lamp's own fixture does not block its light.
  During transitions, a temporary visibility check preserves nearby lamps and lamps visible
  through openings. If visibility information is unavailable, lamps remain eligible. Carried
  lights share the existing limit.
- **Catalogue lamps in fog.** With `LocalLights` and `WorldFog` on, the layer scatters light from authored catalogue
  emitters (needs both Local lights and Fog, both accepted; `catalogueFog` and `equipmentFog` in `shared_quality.h`). It uses the current exterior imported or regional atmosphere and
  its terrain field. `LocalLightLimit` bounds both the surface and volume (equipment fog keeps a cap of 64)
  paths. The half-resolution pass clips light at opaque depth. The composite
  preserves protected water, transparent effects and the destination alpha.
- **Particle lights.** With `LocalLights` and `EquipmentLights` on, the
  layer recognises world emitters in `northlight-emission.bin`. It replays
  supported draws with native coverage and polls the resulting 160 × 90
  image asynchronously. Sky flashes use a separate path. A light outside
  the sampled frame has no new observation.
- **Stock M2 point lights in fog.** Set `EquipmentLights = 1` (with `LocalLights` and `WorldFog`) to
  scatter one point light from the current opaque world draw in the same
  atmosphere as the catalogue lamps. The stock layer reads every point light of
  the Diffuse M2 vertex shaders: a permutation number ending in 3, 5, 7 or 9 has
  1, 2, 3 or 4, any other has none. Authored catalogue
  lights keep their existing slots, and a matching authored light takes
  precedence over the captured point light. The game's direct lighting is
  left intact.
- **Catalogue point shadows.** With `LocalLights` and `WorldShadows` enabled, set
  `PointShadows = 1` (`PointShadowLimit`, `PointShadowDistance`, `PointShadowRefreshMs`,
  `PointShadowFacesPerFrame` and `ShadowRefreshCpuMs` bound it). The layer schedules
  D3D9's shared point-shadow refresh and draws 256x256 cube faces (R32F plus depth, 6 per
  light) with D3D9's `LocalShadowVS/PS`. A worker builds six lists over one
  vertex table using the same guarded sphere and face planes as the D3D9
  static shadow cache. Each face can draw up to 16,384 triangles. The full
  cube shares an 8 MiB geometry budget. Empty faces still clear to full
  visibility. Each shadowed light gets its own `LocalLighting*` pass in the
  half-resolution local-lighting buffer.
  A newly visible lamp with ready casters draws all six faces on its first
  eligible frame. A cycle ages from the time of its first group. Changing
  the effective `AttachedShadowInner` radius refreshes all six faces at once.
  A one-time primary can reuse earlier draws in the same recording. Other
  frames can reuse them only after a successful queue submission. Discarding
  a recording makes affected slots eligible again and keeps untouched scenery.
  A reusable primary on a single graphics queue draws a self-contained cube.
  Unsupported queue configurations and competing recordings keep direct lighting.
  The effect host and the cubes release incomplete allocations immediately.
  Memory failures retry after 1, 2, 4 and then 8 seconds while the effect is
  requested. Unsupported colour or depth formats disable cube creation.
  Map changes cancel active and lookahead loads. Two device-owned slots hold
  cancelled tasks, with up to 32 MiB of additional packed geometry. Further
  cancelled loads keep their original slots until they finish. Only device
  teardown waits for all outstanding tasks.
  With `ActorShadows`, compatible M2 draws also cast from lamps, in up to 48 cube
  faces per frame. Models placed in the static crop are left out, so a lantern
  cannot block its own lamp. Static cutouts share the directional coverage
  atlas. Eligible grass uses the native texture and distance fade, with
  priority given to models on already scheduled lamp faces.
  Opaque M2 batches are GPU-culled by default: at record time their count is zero
  and their commands are unwritten. `readCulledDraws` reads the client's
  `GpuCullItem` list instead; an item with `indexCount` 0 is free, its other
  fields stale.
- **Local probe GI.** Set `GI = 1` to enable D3D9's probe GI: the layer solves the
  same probe window, cascades and atlas (sized by `GIDistance`) and draws `WorldGI`. The solve always includes the cache's authored lights, whatever `LocalLights` is, as D3D9 does, plus sun and moon irradiance with native sky visibility, 2D cloud shadows and 6-face Aurora angular radiance from Sky.
  With `GIDynamicProbes` the final publish adds a moving-actor correction from up to 128 actor roots (1x1x2 yd boxes).
  The 200 ms actor cache belongs to one device and map. Disabling GI or
  dynamic probes clears it. A failed walk can retry on the next request.
  A geometry or ray-count change invalidates both solve grids. The worker
  pins the previous publication under the request mutex, copies its fine
  layer outside the lock and uses that layer only for display continuity.
  A pending request from another map prevents publication of the old solve.
- **Freeing.** Destroying a source view retires its dependent framebuffers
  and unsubmitted work. Accepted history survives source destruction.
  Descriptors tracked for client images and buffers retire on successful
  free, pool reset or pool destruction. Reusing an image handle does not
  revive the previous image's classification.
- **Player install.** The layer is `VK_LAYER_NORTHLIGHT` and runs contact
  AO by default. A `version.dll` loader stub enables it when the client is
  started in any way, with no launcher (see "Player package" below). It
  passes the loader test and the GPU test. In game, installed with
  `--install` and the client started normally, the layer loaded through the
  stub, read the fog and ran contact AO from the first world frame.

The [Vulkan parity tracker](x64-vulkan-parity.md) records remaining effects
and gameplay coverage. Players set effects in `northlight-quality.ini`, `northlight-renderer.ini` and
`water.ini`, or in game with Ctrl+Shift+F11. `northlight\northlight.debug.ini` holds
diagnostics only (see "Settings").

## Ray-query probe GI

**Hardware ray-traced GI** (`GIRayQuery` in `northlight-quality.ini`, off by default) lets
the graphics card solve static GI probes with Vulkan ray queries. A compute shader calculates
the whole probe: direct light, shadows and every bounce. Turn the setting on in the settings
panel (Ctrl+Shift+F11) or the file, then restart the game.

`NORTHLIGHT_VKLAYER_GI_RAY_QUERY` overrides the saved setting for one launch: `1` turns
ray queries on and `0` keeps every probe on the CPU. With any other value, or none, the layer
uses the saved setting. It reads the variable when it loads, so set it before launch, in the
game folder:

```powershell
$env:NORTHLIGHT_VKLAYER_GI_RAY_QUERY='1'
.\WowClient64.exe -vulkan
```

With GI on, `northlight.vulkan.log` shows `GIRAYQUERY available` when the card supports it
and `GIRAYLIT` once its answers light a frame. The message `off: not requested`
means the saved setting and launch override resolved to CPU mode.

The GPU scene stores each model once, however many times the area places it. When the player
moves, the layer builds only the models it has not stored yet and reuses the rest.

The first static batch uses up to 512 probes or 32,768 rays. Follow-up batches
can use up to 1,024 probes or 65,536 rays, subject to device and memory limits.
With a matching scene, the GPU can also solve batches of at least 256 fine
detail probes. These use the same simplified surfaces as static GPU probes.
During long refinements the layer can show corrected base lighting after
16 ms while keeping the unfinished detail window private.

The CPU still solves:

- the first eight probes of an area whose GPU scene is not ready
- the dynamic and coarse layers, small detail batches and captured login scenes
- the visibility checks between probes and nearby surfaces
- every probe the graphics card cannot solve, and all probes with `GIFastBVH=0`

### Simplified surfaces

The GPU solver gives each material one average colour and ignores cutout surfaces such as
leaves, so they cast no shadow in GI. Forests therefore look brighter than with the setting
off. When GPU solving is available as an area loads, the CPU uses the same simplified surfaces
there, so lighting stays consistent where their results meet. Captured login scenes keep full
textures, as do areas loaded with `GIFastBVH=0` or without a registered compute queue.

The CPU also keeps the simplified surfaces when the graphics card then refuses the area, for
example because the scene exceeds the memory limit. If the log shows `GIRAYINDEX ... on the CPU`
for every area, turn the setting off: it costs texture detail and leaf shadows and gains
nothing. Unsupported materials, such as some that combine multiple textures, can also cause
a refusal and keep their original shading.

To restore full texture detail and leaf shadows, turn off **Hardware ray-traced GI**,
remove any launch override that enables it, and restart the game.

### Accuracy limits

`tests/probe_gi_tolerances.json` holds the largest accepted differences between GPU and CPU
probes. They were measured on an RTX 3080 and frozen before the final test scenes ran.

- Against a CPU solve with full textures, each kind of scene has its own limits. Those for
  textured and cutout scenes are wide, because the GPU simplifies those surfaces.
- Against a CPU solve with the same simplified surfaces, at most 5% of a scene's probes may
  differ by more than 1%. The median difference may be at most 0.1%, and at most 0.5% of
  probes may be valid in only one solver.

### Measurements

`scripts/compare_gi_ray_query.py` plays an automated route in alternating ray-query and
CPU runs. It rejects runs that don't match, and counts a gap only from 2% up and when the
two modes' ranges don't overlap. It can also compare two builds from saved runs:

- `--compare-only --baseline <folder>` compares the automated route.
- `--walk-compare --baseline <folder>` compares how long the solver thread prepares each
  geometry update on timed walks. Record each walk with:

  ```powershell
  python scripts/benchmark_gameplay.py --explore --case x64-vklayer --effects 1 --gi-ray-query on --scene ratchet --walk-route scripts/fixtures/gameplay-benchmark/gi-walk-route.json --runtime <unpacked-runtime> --output <new-folder>
  ```

#### GPU detail and larger follow-up batches

The table shows median run statistics in milliseconds from three matched
runs per mode at 1920x1080 with far water reflections and diagnostics enabled.
The baseline is `17acfe19`. The GPU detail build has layer DLL SHA-256 prefix
`c491f1097522`. Pairs with different actor shadow or solar glare settings were
replaced before comparison.

| Metric | Baseline GPU | GPU detail | CPU on the same build |
| --- | ---: | ---: | ---: |
| First lighting, median | 60.85 | 53.60 | 63.85 |
| First lighting, 90th percentile | 178.7 | 111.9 | 246.7 |
| Complete lighting, median | 64.90 | 58.90 | 64.20 |
| Complete lighting, 90th percentile | 283.7 | 151.6 | 268.4 |
| Solve per probe | 0.019 | 0.014 | 0.121 |
| Static pass per probe | 0.021 | 0.016 | 0.056 |
| Frame time, median | 4.019 | 4.034 | 3.922 |
| Frame time, 95th percentile | 12.354 | 12.435 | 12.431 |
| Frame time, 99th percentile | 17.585 | 17.306 | 17.323 |

Across the three GPU runs, 1,528 of 2,093 first arrivals reached complete
lighting (73.0%), up from 1,303 of 2,030 (64.2%). The build comparison
passed on median complete lighting and found no clear frame time change.
The 90th percentile lighting times are descriptive. The changes were
measured together, so these runs cannot separate their contributions.

Ray queries remain opt-in. Median frame time was 0.112 ms slower than CPU
mode. AMD hardware still needs evaluation.

#### Timed walks

Time the solver thread spends preparing each geometry update, without GPU execution, on three
matched two-minute walks per build from Ratchet. "Previous" is the first-hit implementation
(`00214e24`), "current" is `ae51d3cf`. Every walk had 25 updates. Times are in ms:

| Walk | Previous, median | Previous, 90th percentile | Current, median | Current, 90th percentile |
| --- | ---: | ---: | ---: | ---: |
| 1 | 16.90 | 19.90 | 11.23 | 16.91 |
| 2 | 17.70 | 21.40 | 10.72 | 16.38 |
| 3 | 17.90 | 20.70 | 10.59 | 16.10 |
| All | 17.50 | 21.40 | 10.74 | 17.15 |

The current build passes: its median preparation time is 39% lower. Its slowest update took
32.2 ms against 31.2 ms. The previous build does not log the time it takes to record its build
commands, so the comparison slightly favours it. No walk fell back to the CPU.

Setup: RTX 3080, driver 621.01, 1920x1080, no MSAA, `Effects=1`, `Diagnostics=1`, ray queries
forced on, visible desktop, builds alternating. Validation was off for timing. Layer DLL SHA-256
prefixes: previous `4b016e8966fd`, current `34b59009138c`. These walks measure preparation time
only. They do not compare image quality or frame times.

#### Historical first-hit comparison

Medians of three runs per mode and build, with the range across runs in brackets. "Previous" is
the first-hit implementation (`00214e24`), "current" is `7c2dd8db`, which also contains
unrelated renderer changes, so frame times do not isolate GI. Times are in ms:

| | Previous, ray query | Previous, CPU | Current, ray query | Current, CPU |
| --- | --- | --- | --- | --- |
| First lighting, median | 75.3 (74.6-75.3) | 76.7 (75.6-77.4) | 91.4 (91.2-95.3) | 73.4 (72.9-77.0) |
| First lighting, 90th percentile | 254 (253-257) | 256 (255-256) | 258 (248-261) | 253 (252-254) |
| Complete lighting, median | 110.5 (101.4-111.6) | 100.2 (96.3-111.9) | 122.6 (121.5-124.0) | 95.5 (86.8-104.1) |
| Complete lighting, 90th percentile | 380 (369-409) | 345 (333-374) | 348 (295-354) | 347 (320-354) |
| Solve per probe, without the CPU work around each batch | 0.124 | 0.138 | 0.030 | 0.138 |
| Elapsed pass time per probe, with that work, several solver threads | 0.069 | 0.068 | 0.071 | 0.068 |
| Frame time, median | 5.22 (5.19-5.26) | 5.09 (5.06-5.22) | 4.92 (4.70-5.00) | 4.77 (4.63-4.88) |
| Frame time, 95th percentile | 10.9 (10.9-11.1) | 10.7 (10.6-10.8) | 10.4 (10.2-10.6) | 10.4 (10.1-10.4) |
| Frame time, 99th percentile | 13.4 (13.0-13.7) | 12.7 (12.6-13.0) | 12.4 (11.9-15.8) | 12.2 (11.7-12.2) |
| Peak committed memory, highest run | 6.75 GB | 6.64 GB | 6.75 GB | 6.47 GB |

Script verdicts:

- **Previous, ray query against CPU:** solves each probe faster; 95th and 99th percentile frame
  times are slower; no clear difference elsewhere.
- **Current, ray query against CPU:** solves each probe faster; median first and complete lighting
  are slower; no clear difference elsewhere.
- **Current against previous, both with ray queries:** fails. Median complete lighting is slower.
  Median and 95th percentile frame times are faster, with no clear difference at the 99th.

Each run measured 598 to 649 first and 223 to 295 complete arrivals. Setup: RTX 3080, driver
621.01, 1920x1080, no MSAA, `Diagnostics=1`, `GIRayQuery` forced per run, inactive desktop with
DXVK 2.7.1 for the client's adapter probe only. Validation was off for timing. The GPU tests of
the current build pass with synchronization validation and no messages.

### Reading probe timings

With `Diagnostics=1` and `NORTHLIGHT_VKLAYER_GI_MEASURE=1`, join these lines
by `pass` within one worker. `GICACHE` links that pass to request and arrival IDs.

- `GICACHE` counts CPU traces in the initial group before a scene is available
  and in deliberately small tails. `initialGroup` is elapsed time for the
  nearest group. `lostHits` counts probes that hit the relight cache during
  GPU batch collection but needed CPU tracing inside the accepted range.
  `lostCpu` sums their solve times across threads, which can overlap.
- `GIPREP` breaks down successful CPU scene preparation. `reserve` includes
  staging buffer allocation and `copy` fills those buffers. `blas` prepares
  per-model ray indexes and `tlas` prepares the index over model instances
  and reserves scratch space. GPU execution happens later. The earlier
  geometry conversion is separate.
- `GIACTOR` reports nearby probes before and after the candidate limit,
  selection time, correction reuse and the number of paths recorded,
  replayed or retraced. An interrupted correction has `applied=0`.
- `GIDETAIL` reports ceiling checks, reused cells, finished solves and work
  left in the private window. `gpu` counts returned detail answers, including
  any unused when interrupted. `begin` includes coverage checks, neighbour
  selection and reuse. Resuming a window skips that setup.

### CPU fallback

The CPU takes over, with the reason in the log, when:

- `GIRAYQUERY off`: Vulkan 1.2, an extension, a feature, a limit or a compute queue
  is missing, or the driver refused the extended device.
- `GIRAYINDEX ... on the CPU`: `GIFastBVH=0`, static geometry is unavailable, the
  scene exceeds the 256 MiB / one-eighth video memory cap or fails to allocate,
  readback/decode fails, or a batch times out or waits on an in-flight solve. The CPU
  handles that geometry revision and retries on the next one.
- `GIRAYTRACE off`: command setup, recording, a queue submit or a fence wait failed,
  or the device was lost. This lasts until the device is recreated.

## Crowds and texture uploads

Direct and indirect actor replay share the current pass's validated
records. A failed view or descriptor check cannot reuse another draw's
pose. The layer retains the game's skinning, alpha tests and shadow ranges.

Directional shadows use their own geometry because reflections can omit
indoor props and small models. A worker builds an indexed position and UV
buffer with one coverage bit per
texel for alpha-tested materials. Near, far and terrain use the same
projection. The point pass requests just the cropped geometry and keeps
its own triangle, byte and complete-tile limits. Reflection rays still use
the full tree, normals and colour textures. The depth buffers never supply
a reflection. Watch for `STATICSUN near cache ready`, `far cache ready` and
`CATALOGUEPOINTSHADOW caster cache` in the layer log.

Outside menus, an eight-byte sample of an uploaded mip can rule out a
backdrop. A positive sample still requires the complete canonical hash,
format, dimensions and an unambiguous scene. Menu diagnostics and mist
recognition retain full identification. D3D11 shares the row layout and
hash code. Rebuild the sample filter with the menu catalog generator.

Menu weather checks shelter against a mesh from the current backdrop.
Leaving the scene or losing identification invalidates the mesh. The layer
compares captured vertices every 250 ms and keeps a single build in flight.
A changed pose needs a new shelter result. If a confirmed actor exceeds
the capture limit or its geometry cannot be read, precipitation stays off
until the layer obtains a complete capture.

## Tests

```powershell
python scripts/run_tests.py --suite vklayer --strict
```

These tests need no game and no user, so run them after every layer change
before you relaunch the client.

- `test_vklayer_logic.py` builds `tests/vklayer_logic.cpp` against
  `vklayer_logic.h`. It checks that the projection test accepts the client's
  matrix and rejects other matrices: column-major, OpenGL-style, reversed Z
  and skewed. It also checks the fallback projection against the client's
  values at 16:9, mapped sizes for `VK_WHOLE_SIZE`, every diagnostic `northlight.debug.ini` key and
  clamp, and contact AO's `Regs` rows.
- The [Vulkan GPU test guide](../tests/README.md#adding-a-vulkan-layer-gpu-case) lists
  where to add each kind of device check. The scripts share one build of the layer and
  `tests/vklayer_gpu.cpp` per runner invocation. Each uses its own working files.
- `test_vklayer_gpu.py` covers the loader and core effects. It makes a Vulkan device through the system loader
  with only this layer enabled; `VK_LOADER_LAYERS_DISABLE=~implicit~` keeps
  ReShade out. It records one pass shaped like the client's world pass, with
  five secondaries, and reads the colour back. The scene has a background
  plane, a nearer box and a sky band. The test checks modes 0 to 4:
  - Mode 0 leaves the frame unchanged.
  - Mode 1 draws the magenta square.
  - Mode 2 draws the depth inset (raw depth .9 in red) and mode 4 draws
    nothing, since the test has no client camera.
  - Mode 3 darkens a ring round the box: 239 at the default strength and
    223 at 200%, on an RTX 3080. It leaves flat surfaces and the sky white,
    stays grey, and does nothing at strength 0.
  - Through the `version.dll` stub: the exe is copied beside the stub and a
    `northlight` folder with the layer. The stub receives no layer or Northlight
    settings. It retains driver selection filters so both runs use the same GPU.
    The test checks the adapter and driver IDs. The layer defaults to mode 3 and gives
    the same ring as the run above. The test exe imports `VERSION.dll`, as
    the client does.
  - With `vklayer_quad.vert`/`.frag` and `vklayer_liquid.frag` compiled
    and a manifest naming the liquid shader `psLiquidWater`, two secondaries
    draw a white quad each: a fixed-function one on the left and a liquid
    one on the right. Together they cover the ring. The masks keep AO off
    it (255 at 200 %), `masks=0` darkens it again, and `debug=6` shows red
    on the left, blue on the right and black sky.
  - The effect host frees its frame with the world views, logs each pass's
    GPU time when the device is destroyed (`ao masks`, `ao`, `ao filter`,
    `ao composite`), and its scene copy holds the scene: `debug=8` puts the
    copy taken before AO back over the frame, which comes out white.

  Mode 3 uses the fallback projection, because the test has no per-draw
  data. Only the game tests the live projection read.
  `VKLAYER_GPU_VALIDATION=<folder>` runs every GPU-test device with Khronos validation and
  synchronization checks, one log per run in that folder.

- `test_vklayer_frame_state.py` builds `tests/vklayer_frame_state.cpp`
  against `frame_state.h` and the backend-neutral readers in `src/world`. It
  finds the Vulkan Gx device's constructor in synthetic client code (and
  refuses the D3D one, a duplicate or a vtable outside `.rdata`). Over a fake
  client memory it reads the camera, view, map and sky: through the Vulkan
  device's view stack, through the camera's basis when another device or
  matrix is on top, and not at all while loading, on a transport or without
  the device. It checks that the view and its inverse map a world point both
  ways, and the grid's `Regs` rows.
- `test_effect_registers.py` builds `tests/effect_registers.cpp` against
  `src/core/effect_registers.h`, the screen camera rows that the D3D9 proxy,
  the source-linked build and the layer share. It checks them against each
  backend's code from before the move, row for row and bit for bit.
- `test_vklayer_loader.py` builds the stub and `tests/version_stub_check.cpp`,
  which imports `VERSION.dll` and compares the stub's answers with the system
  DLL's. It checks that the stub exports every system export, sets the loader
  settings only when `northlight\northlight.vulkan.manifest.json` is beside it, extends
  existing settings without repeating them, and does nothing with
  `NORTHLIGHT_DISABLE=1`. It also installs into and removes from a stand-in
  client folder: a foreign `version.dll` is never replaced or removed, and an
  update keeps the player's `northlight.debug.ini`.
- `test_vklayer_settings_fields.py` builds `tests/vklayer_settings_fields.cpp`
  against `layer_settings_fields.h` and checks which keys the panel hides,
  greys or enables.
- `test_vklayer_water_settings.py` builds `tests/vklayer_water_settings.cpp`
  against `water_frame_settings.h` and checks the `water.ini` snapshot each
  frame holds, and which captures each setting and evidence value asks for.
- `test_vklayer_parity_inventory.py` builds `tests/vklayer_parity_inventory.cpp`
  and checks that `docs/x64-vulkan-parity.md` has a row, with a known family and
  status, for every D3D9 settings key the layer follows, each layer extra and
  each keyless family.
- `test_vklayer_switches.py` checks that the `northlight.debug.ini` keys and
  `NORTHLIGHT_VKLAYER_*` names in the layer's sources stay inside the
  diagnostic allow-list.

Move new pure logic into `vklayer_logic.h` and test it there. Check a new
injected pass in `vklayer_gpu.cpp`'s scene.

| Switch | Effect |
| --- | --- |
| *(none)* | Pass-through logging only (the launcher sets mode 0; without it the layer defaults to mode 3) |
| `-Marker` | Mode 1: a magenta 160×160 square after the world pass |
| `-DepthView` | Mode 2: the world depth in a quarter-size inset |
| `-ContactAO` | Mode 3: contact AO |
| `-WorldGrid` | Mode 4: world-space grid lines from the depth and the camera read from memory (the G1 check) |
| `-AoDebug`, `-Fov`, `-Near` | Starting diagnostic settings (`northlight.debug.ini` overrides them live) |
| `-Evidence` | Set `NORTHLIGHT_VKLAYER_EVIDENCE=1` so gated effect families run |
| `-Hide <classes>` | Drop these draw classes, for example `liquid,particle` (`northlight.debug.ini` `hide =` changes it live) |
| `-CaptureAt <n>` | Capture at present number *n* |
| `-LoaderDebug` | Write the Vulkan loader's log to `out/vklayer/loader.log` |
| `-Shaders <dir>` | Set `GX_VULKAN_SHADERS` |

Environment variables read by the layer are the diagnostic ones listed under
"Settings", for example `NORTHLIGHT_VKLAYER_MARKER` (mode),
`NORTHLIGHT_VKLAYER_CAPTURE_AT`, `NORTHLIGHT_VKLAYER_NEAR`, `_FAR`, `_FOV`,
`_DEPTH_MAX`, `_AO_DEBUG`, `_MASKS`,
`NORTHLIGHT_VKLAYER_LIVE_PROJECTION` (0 turns the live read off) and
`NORTHLIGHT_VKLAYER_SCAN_PROJECTION` and `NORTHLIGHT_VKLAYER_HIDE` (draw classes
to drop). The near, far and field-of-view values
apply only until the first live read succeeds, or when the live read is off.

Horizon Haze follows `WorldFog` and `HorizonHaze` in `northlight-quality.ini`.
Contact AO follows `ContactAO` and `AOStrength`. The layer reads the profile
once at start and applies panel changes live.
`HorizonHaze` has a range of 0 to 100, with 0 disabling the pass. `AOStrength = 0`
disables Contact AO independently. Haze requires live current-pass projection
and fog rows together with a validated world camera and sky. `HorizonHazeStart`
sets the start as 50–95 percent of native fog distance, and `HorizonHazeBand` sets the
band to 2–15 degrees. `HorizonHazeTerrain` includes distant geometry. The edge lift uses
cached ground height to lower the apparent horizon where supported. The solar lift
uses the native solar orbit to lift haze colour on Azeroth, Kalimdor and Northrend.
Debug views and `masks = 0` suspend haze. Haze requires mask evidence to protect
already-composited water, particles and world text.

`RainFog` controls the rain and snow contribution to haze and regional fog
from 0 to 2. `FogClouds` enables moving ground fog banks, over the imported
atmosphere too (D3D9 draws them only without it). The banks use the local
terrain field, shared wind and 3D noise. Each point along the line of sight
uses the outdoor ground beneath it. If the camera moves over a cell with no
outdoor tag, the banks keep drifting over visible outdoor terrain.
`FogCloudDensity` sets coverage from 0 to 200 percent.

The 1 December harbour fixtures exercised the 26 November `WowClient64.exe`
(`d2d45cda…`) with its matching shader distribution, and the installed
30 November client (`da1acf00…`) with its own shaders. Both rendered the
harbour, water, actors and English HUD using clean enGB archives. The log
confirmed Contact AO and Horizon Haze.

The installed `patch-E.mpq` adds vertex programs absent from the stock shader
distribution. Those missing translations produced distorted geometry on the
newer client, including the layer-disabled control. Prepare a compatible local
package from the effective client archives and select it for the process.

```powershell
python scripts/prepare_stock_vulkan_shaders.py --client <installed-client> --engine <wowdecomp-source> --glslang <glslang.exe> --output <new-VulkanShaders-directory>
```

This producer targets the distributed November 30 storage-buffer ABI and
preserves the stock manifest records. It translates the authored vertex
programs and requires the pinned `dc9d0a5` upstream translator sources. Its
MoreLight policy recognizes the existing augmentation before disabling the
extra light bank that the stock Vulkan client does not populate. Native light,
bone transforms and the remaining authored instructions stay active. The
extended MoreLight bank requires its own Vulkan producer for parity.

Use the gameplay runner to exercise the actual player package and preserve
both the world target and the game's completed SDR screenshot with HUD.

```powershell
python scripts/benchmark_gameplay.py --case x64-vklayer --scene harbour --client <stock-client> --data <Data> --runtime <vklayer-package> --vulkan-shaders <matching-VulkanShaders> --resolution 1280x720 --desktop interactive --output <new-directory>
```

`--water-snapshot` verifies that the layer recorded a color and depth capture
before the first liquid draw. It reports whether that boundary fell between
secondaries or inside one. The game still uses its native liquid surface shading.

The runner checks image completeness, size and visible detail. Inspect the
saved images to confirm correct geometry and the intended visual change.
`--effects 0` provides an all-effects-disabled control. The paired
`stock-vulkan --capture-frame` case verifies the client without the player
layer. The older clean `dc9d0a5` backend records inline commands, while this
layer currently recognizes the later worker-secondary world pass.

The launcher sets `NORTHLIGHT_DISABLE=1`, so an installed `version.dll` stub
stays out and only the build in `out/vklayer` loads.

## Build and install

```powershell
python scripts/package_vulkan_layer.py
python scripts/package_vulkan_layer.py --install D:\Games\wow64
python scripts/package_vulkan_layer.py --install D:\Games\wow64 --package D:\Downloads\Northlight-Vulkan\payload
python scripts/package_vulkan_layer.py --uninstall D:\Games\wow64
```

The build writes to the output folder. Use `--install DIR` to build and install,
or `--uninstall DIR` to remove the layer. The player ZIP includes `Install.cmd`
and Python. Extract it outside the game folder, close the game and use
`Install.cmd` to select the directory containing `WowClient64.exe`. Install sets
`gxDxgiPresent` to 0 in `WTF/Config.wtf` and preserves the other settings.

When using the repository script with an extracted player ZIP, point
`--package` at its `payload` directory. The runtime `payload` contains these files.

| File | Role |
| --- | --- |
| `version.dll` | Loader stub, `src/vklayer/version_stub.cpp` |
| `northlight/northlight.vulkan.dll`, `northlight.vulkan.manifest.json` | The layer and its loader manifest |
| `northlight/northlight.debug.ini` | Diagnostic settings only, with comments; the layer re-reads them while the game runs. Effects are set in the shared ini files |
| `northlight/miniz-license.txt` | License for the bundled liquid archive decompressor |
| `vklayer-package.zip` | Player ZIP with Install.cmd, the runtime payload and embedded Python |

The client imports `VERSION.dll` statically, and `version.dll` is not a
KnownDLL, so the copy in the client folder loads before the client's code
runs. In `DllMain` the stub appends `<its folder>\northlight` to
`VK_ADD_LAYER_PATH` and `VK_LAYER_NORTHLIGHT` to `VK_LOADER_LAYERS_ENABLE`
(Vulkan Loader 1.3.234+) and `VK_INSTANCE_LAYERS` (older loaders). The client
loads `vulkan-1.dll` later, so the loader sees them. Note that the Vulkan loader
ignores `VK_ADD_LAYER_PATH` when the application runs with elevated
(administrator) privileges. The stub hooks nothing, and does nothing when the
layer's manifest is missing or `NORTHLIGHT_DISABLE=1` is set.

Each of the 17 system `version.dll` exports is an assembly trampoline. The
first call loads the system DLL by its full path (not in `DllMain`, which runs
under the loader lock), and every call jumps to the real function, so any
signature passes through. `NorthlightLoaderVersion` marks the stub: install
and uninstall refuse to replace or remove a `version.dll` without it. Install
keeps an existing `northlight\northlight.debug.ini`; uninstall keeps it too, along with the
`northlight` folder. The package does not ship the shared ini files; the layer
creates them on first start (see "Settings").

Without `NORTHLIGHT_VKLAYER_MARKER` the layer runs contact AO (mode 3). Players
change effects through `northlight-quality.ini` or the in-game panel; turning
all effects off requires restarting with `Effects = 0`,
removing `version.dll`, or `NORTHLIGHT_DISABLE=1`.

Child processes inherit the environment the stub sets. That is harmless unless
a child creates a Vulkan device with a pass the layer takes for the world (see
step 2 below): one with four or more secondaries, or, before any is learned, one
that covers a whole SDR colour + sampled depth framebuffer with fewer
secondaries or with inline WMO or terrain draws.
## Test loop without the user

Logging in needs the user. After a rebuild, relaunch the client and ask the
user to say when they are in world. Everything after that can be driven from
files beside the DLL, in `out/vklayer/`:

| File | Effect |
| --- | --- |
| `northlight.vulkan.log` | The layer's log, rewritten at each start |
| `northlight.debug.ini` | AO settings, re-read about twice a second when its time stamp changes: `near`, `far`, `fov` (diagonal degrees), `depthmax`, `debug`, `live` (1 reads the projection live), `masks` (0 turns the water and effect masks off), `hide` (class names, comma-separated; `none` shows everything), `equipmentfogtrace` and `tideglassmagmabracket`. It is read in every mode; lines starting with `#` are comments, other ignored lines are logged |
| `shot.request` | Create it: the world image after the layer's pass, before the UI, is written to `shot.bmp` two presents later (mode 3 only). The same target is also written between the layer's passes: `shot-pre.bmp` (before any layer pass, so only what the client's own draws wrote), `shot-composite.bmp` (after the lighting composite), `shot-aonight.bmp` (after contact AO and night brightness), `shot-sky.bmp` (after sky clouds), `shot-worldfog.bmp` (after world fog), `shot-fogs.bmp` (after haze, regional fog, fog clouds and lamp fog), `shot-veil.bmp`, `shot-bloom.bmp`, `shot-appear.bmp` and `shot-names.bmp` (after solar veil, contact bloom, stock regional appearance and name restore). All come from one frame. A stage the frame did not reach has its file deleted. Compare neighbours to find the pass that changed a pixel |
| `capture.request` | Create it: the next two frames' command streams are dumped into the log, including the pre-water secondary boundary when available. Ctrl+Shift+F9 in game does the same. |

### Frame pacing lines

`PACING spike` is logged for a present-to-present interval of at least 12 ms and
2.5 times the running average (first 1000 per run), with the presents and
milliseconds since the previous spike, which exposes a periodic stall. It splits
the interval into the layer's submit hooks (with the driver's share), the present
hook (preparation, then the inclusive panel, HDR and presentation call),
`acquire` (the app's `vkAcquireNextImage*` time), `app fence waits` (the app's
`vkWaitForFences` time; the layer's own waits are excluded) and `elsewhere`, the
rest of the interval, i.e. client time and the layer's recording outside those
calls. The `gi` figures are the probe GI's render-thread time and its wait for the
solver's lock, and `layer gpu` is the last layer GPU pass time.

The `present stages` suffix splits the existing `call` total into CPU times in
milliseconds. `panel` covers panel preparation and drawing. `order` covers access
to the panel frame, the HDR turn and cross-queue dependencies. `fences` covers
panel and HDR image reuse waits and font uploads. `HDR record` covers conversion
recording, `submit` includes panel, font and conversion submissions and failed
conversion cleanup. `driver` measures only the downstream `vkQueuePresentKHR`.
`other` includes remaining bookkeeping. The stages are exclusive and publish
together when the call returns. Their sum is already included in `call`.

`world record` is the CPU time spent recording the layer's effects over the world
(`injectWorld`). It includes `gi` and `point shadows` (`drawPointShadows`), which
includes `lamp actors` (`drawLampActors`), so never add them up. `unexplained` is
`elsewhere` minus `world record`, not below 0. Two flags mark unreliable residuals:

- `[overlap]`: two timed parts ran at once on different threads, so shared time is
  subtracted twice.
- `[spans present]`: a part was still running at a present. Its whole time counts in
  the interval where it ends.

`PACING summary` follows every 600 presents with interval percentiles, the mean
per-frame cost of each part and the number of flagged frames (`overlap frames`,
`spanning frames`). Interval percentiles include flagged frames. The summary
averages `elsewhere` and `unexplained` over `residual frames` with neither flag.
Both fields report `n/a` if no eligible frames remain. Means do not add up to `p50`.

`PACING point shadows` follows each summary with totals (not per-frame means) for
the same 600 presents. They count work recorded into command buffers, whether or
not it was submitted:

- `passes`: world passes that selected shadowed lamps. A slot is one lamp's cube.
- `recorded slots`, `faces`: cubes refreshed and their static face passes.
  A face is redrawn only after an actor was merged into it or its scenery changed.
- `skipped slots`: `no casters` (still loading, or nothing in range), `not due`
  (`PointShadowRefreshMs`) and `held` (deferred by `ShadowRefreshCpuMs` or
  `PointShadowAdaptiveRefresh`).
- `faces not scheduled`: faces a refreshed cube left for later
  (`PointShadowFacesPerFrame` below 6).
- `lamp actor faces`: refreshed faces an actor `reached`, those `merged`, and those
  `over limit` (the per-pass merge limit). The rest had nothing to draw or could not
  be prepared.

`PACING lamp actors` splits `lamp actors` into steps for the same window. `per
frame` lists mean CPU milliseconds, lock waits included. The steps add up to the
time after `of`:

- `visit`: walking the recorded actor commands.
- `culled list`: finding this frame's draws in the client's GPU culling input.
- `roots`: leaving out culled draws whose box is far from the camera or every lamp, then
  reading the other actors' positions and axes from the client's buffers.
- `lamp tests`: the radius and lamp range limits, each lamp's reach and the merge limit.
- `draw`: actor depth passes and merges. Merges use their own pipeline
  and the face constants already uploaded, or the effect host if it is unavailable
  (`merge=dedicated` or `merge=host` on the `POINTSHADOW actors active` line).

Its counts are window totals: `draws` and `instances` with positions read,
`culled items` read from the culling input, and `placed models tested` against
actors a lamp reaches.

`PACING gpu stages` reports GPU time for the same window, up to one window later
because results arrive late (`present` matches the summary's). Each figure is the
time at least one of its stages was running, divided by `measured` frames, with
the number of stages in parentheses. `all stages` covers every timed layer stage.
Overlap counts once, so figures do not add up, nor match `EFFECTS gpu ms per pass`.

- `measured`: frames with every result. A stage that did not run counts as zero.
- `incomplete`: frames with a result missing or a stage never timed. Left out.
- `missing`: frames with no timed recording that ran. Left out.
- `dropped recordings`: recorded but never submitted.
- `untimed stages`: stages or whole recordings that got no timestamps, except those
  past the 128 per recording (`EFFECTS gpu timing is full`).

The unfinished window is logged with `(device destroyed)` when the device goes.

Time stamps share the host's `wow_client.log` clock: match a spike to its
`FRAME-HISTORY interval_ms` row, whose `slot_wait` says the render thread waited
for the GPU. `LOCALPROBEGI solve` lines (logged with `Diagnostics=1`) give each
probe GI solve's duration along with `dyn` (moving-actor correction) and `detail`
(detail-probe refinement) sub-timers.
`LOCALPROBEGI upload patch|full repack` lines give the atlas pack time (logged
for full repacks and patches of 1 ms or more) with the reason for a full repack:
no atlas yet, map changed, or serial gap. Packing runs on a worker thread, so the
render thread only records the copies. An upload is visible in the command
buffer that recorded it. Later recordings need its completion event before
sampling or patching it. After 300 presents without confirmation, the layer
can switch to a spare atlas and repack the full grid. If both sets are still
in flight, GI stays neutral until a set becomes available. Resetting or
freeing the owning command buffer releases an unsubmitted copy. A previous
completion signal survives the reset. A discarded pack never seeds the
next blend, even on an immediate return to the same map.

The optional detail volume gets an image when its first data arrives. If
allocation fails, the base atlas remains usable. After 30 presents the
layer can retry the same detail volume without a new solve or a full upload.

`debug` views: 0 AO on the scene, 1 the AO term after the masks, 2 depth (red:
log view distance, green: sky, blue: raw depth above 0.94), 3 normals, 4
filtered AO texels, 5 raw AO texels, 6 the masks (red: effect coverage, green:
additive light, blue: water), 7 the fog share `1 - T` (black: no fog, white:
fully fogged).

`northlight.debug.ini` keeps values that a later write omits, so write every key you depend
on. For example, after `debug=3`, write `debug=0` again. Writing the
file at the moment the layer reads it can fail with "stream was not readable";
retry the write.

**Do not use desktop screen capture.** `CopyFromScreen` and `PrintWindow` of
the client returned the same stale frame for minutes. Use `shot.request`. To
view a snapshot, convert `shot.bmp` to PNG with System.Drawing: a
half-size PNG is enough. A script that writes `northlight.debug.ini`, requests a shot and
converts it is about 15 lines of PowerShell.

## Code map

`src/vklayer/vk_layer_northlight.cpp`, by section banner:

| Section | Contents |
| --- | --- |
| logging | `logf`, `fmt`, the log beside the DLL |
| dispatch | `Instance`, `Device` (including `VK_LOADER_DATA_CALLBACK` for layer-owned command buffers); `NL_DEVICE_FUNCS` (intercepted) and `NL_DEVICE_EXTRA` (called but not intercepted) X-macros; `instanceOf`/`deviceOf` by dispatch key |
| tracked objects | Shader labels from `VulkanShaders/manifest.txt`, memories, buffers, descriptor-set bindings, render-pass shapes (`PassShape`), image views (`ViewInfo`), framebuffers |
| capture | `PendingRead`, `Recording`, deferred reads at submit, per-draw record decoding |
| instance, device | Creation hooks; memory properties for allocation |
| shaders, pipelines, passes | Module labelling, pipeline naming, render-pass and framebuffer tracking |
| memory and descriptors | Allocate, free, map and unmap (including `*2`/`KHR` aliases); buffer creation, destruction and binding (`BindBufferMemory*`); descriptor writes and update templates |
| marker pass | Mode 1, plus `OpenPass` and the per-command-buffer open-pass table |
| depth view pass | Mode 2, and mode 4 (the world grid, `world_grid.frag`) |
| frame state | `updateFrameState`, once per frame's world effects: `frameState` (camera, view, sun, sky colours, map, projection and fog), `FRAMESTATE` log lines. The memory reads and `DrawCameraHold` (the drawn camera) are in `frame_state.h` |
| live camera projection | `noteDraw`, `lastSet3`, `updateLiveProjection`; `Projection` and `projectionAt` live in `vklayer_logic.h`. Then the fog: `fogSources`, `noteFogDraw`, `updateLiveFog`; `Fog`, `fogFromRows` and `fogVisibility` live in `vklayer_logic.h` |
| draw classes | `bindClass`, `drawAllowed`, per-frame counts (`DRAWCLASS` log lines); the class rules live in `vklayer_logic.h` |
| mask replay | Mode 3: `ReplayList` per secondary (state, pipeline and mask-class draw ops), `createMaskVariant` at pipeline creation, `replayMasks`; class sets, `effectBlend` and `effectSurface` live in `vklayer_logic.h` |
| effect host | `effect_host.inl`, included after the marker pass: `hostOpen`, `hostTarget`, `hostDraw`, `hostSceneCopy`, `hostDepthBarrier`, the timer and `hostForget` (see "Effect host") |
| freeing per-target objects | `DestroyImageView` and `DestroyImage` (which call `hostForget`) and `DestroyFramebuffer` (which drops tracked framebuffers and learned world-pass pairs) |
| contact AO | Mode 3: settings (`northlight.debug.ini` lines, the fallback projection and `aoRows` are in `vklayer_logic.h`), `contactAoPass`, `recordShot` and `dumpShot` |
| command recording | Cmd hooks; `passBegun` and `passEnded` choose and inject the mode's pass |
| submit and present | Capture dumps, `scanUniformRings`, `scanProjections` (opt-in), present counting, capture triggers |
| proc lookup | `CreateWin32SurfaceKHR`, `DestroySurfaceKHR`, `vkGet*ProcAddr`, `vkNegotiateLoaderLayerInterfaceVersion` |

`src/vklayer/version_stub.cpp` is the loader stub (see "Player package").
`src/vklayer/frame_state.h` holds `FrameState` and `readWorld` (see "World
state" below).

Settings and overlay files in `src/vklayer/`:

| File | Contents |
| --- | --- |
| `shared_quality.h` | `applySharedQuality`: maps the shared quality settings to the layer's feature fields; `gatedExtras` |
| `vklayer_logic.h` | `Family`, `familyAccepted` (the gate) and the diagnostic `applyAoLine` |
| `ao_bloom_matched.inl` | The matched AO and bloom path: kernels, AOBlur, Composite, bloom sample and composite, the `pre-ao scene` copy and the name restore (kernels from the generated `ao_bloom_matched.h`) |
| `layer_settings.inl` | Startup file creation and upgrades, the settings service, live changes, hotkeys, the panel session |
| `layer_settings_fields.h` | `availableLayerSetting`: which keys the panel hides, greys or enables |
| `settings_overlay.inl` | Present-time overlay renderer: font texture, draw lists and the submit before present |
| `settings_ui.vert`, `settings_ui.frag` | The overlay's shaders |

Shaders:

| File | Pass |
| --- | --- |
| `effect.vert` | The host's fullscreen triangle from `gl_VertexIndex`, with `effectUV` at location 0; used by every pass |
| `effect_copy.frag` | The host's scene copy, texel for texel |
| `depth_view.frag` | Mode 2 inset |
| `world_grid.frag` | Mode 4: world-space grid lines (every 4 yards on x in red, y in green, height in blue; map chunk borders in yellow) |
| `name_restore.frag`, `name_restore_debug.frag` | Matched path: draws the `pre-effects scene` copy back over world names where the name mask is below 1 (alpha `1 - mask`); the debug variant mixes 50 % magenta |
| `mask_water.frag` | Replaces a liquid draw's pixel shader in its mask variant: writes 1 to the water target |
| `settings_ui.vert`, `settings_ui.frag` | The settings overlay: ImGui vertices with alpha blending, drawn just before present |

### How an injected pass works

1. `CmdBeginRenderPass*` calls `passBegun`, which records the render pass,
   framebuffer and area for that command buffer. `CmdExecuteCommands` counts
   executes into it.
2. `CmdEndRenderPass*` forwards the call, then `passEnded` runs. A pass with 4 or
   more executes is the world pass; on the stock client it has 24 to 30. Its
   render pass + framebuffer pair is learned for the device. The updated client
   runs the world pass with 0 to 3 secondaries when little is visible, so a later
   pass on a learned pair also counts, but only once per frame on that pair (a
   second one is the name plate / HUD overlay). While the device has learned no
   pair, a pass with 1 to 3 secondaries is learned when it covers its whole
   framebuffer with an SDR colour (B8G8R8A8 or R8G8B8A8) and sampled depth. Such
   a pass drawn inline is learned too when it drew WMOs or terrain (in Stormwind
   the client can draw everything inline from login on); its effects start with
   the next frame. A better proof drops the weaker guesses
   (`nlvk::WorldProof`: inline surfaces, 1 to 3 secondaries, 4 or more).
   A pass with 1 to 3 secondaries on the world framebuffer that is not a learned
   pair is still world when it drew terrain, WMOs or water, or follows a world
   pass of its frame (`nlvk::scenePassInjects`).
   Menu scenes draw only models and are never learned this way. Destroying the framebuffer or render
   pass forgets the pair. The layer provisionally records plausible inline
   passes, including state bound before the pass. Only current world evidence
   allows the journal to contribute to effects.
   `FrameWorldPasses` merges world work on one primary command buffer.
   A verified UI draw lets the layer end the physical pass, run effects
   once, resume with LOAD to keep the existing pixels, restore client state
   and forward the UI draw. A verified glow downsample blit can also trigger
   effects before it copies the scene into a smaller image. An ordinary
   transfer, a different framebuffer or command buffer end cannot authorize
   effects. If the boundary or restart is unsafe, the frame skips effects
   and records the reason without retrying over the UI.
3. The mode's pass looks up the pass shape and framebuffer views. That yields the
   colour view and image (B8G8R8A8, final layout 5 =
   `SHADER_READ_ONLY_OPTIMAL`) and the depth view and image (D24S8, final layout
   3 = `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`).
4. It moves depth to `DEPTH_STENCIL_READ_ONLY_OPTIMAL` and records its own
   render passes through the effect host. A pass into the world colour uses
   LOAD/STORE and keeps the app's layout. It then moves depth back.
5. All objects are created through the next layer's entry points (`dev->…`),
   never through our own hooks. They are created lazily on first use and cached
   per colour/depth view and size.

Contact AO's passes bind 0 depth (nearest), 1 AO (nearest), 2 AO (linear),
3 water mask and 4 effect mask. Their `Regs` rows are those of
`shaders/effects.hlsl`: c0 `ImageAndClip` (1/w, 1/h, near, far), c1
`Lighting` (projection x/y, strength), c2 `Options` (radius in y, debug in
z), c3 `DepthRange` (min, 1/(max-min), max), c4 `WaterInfo`, c5 `LegacyFog`
and c6 `LegacyFogColor`. `aoRows` fills them. The apply pass outputs `(effect.rgb * (1 - keep), keep)` with
`keep = ao + (1 - ao) * effect.a` and blends ONE / SRC_ALPHA, so the scene
becomes `c * keep + e * (1 - keep)`, as the proxy's
`lerp(lit, original, weight)`. Debug views replace the colour.

## Effect host

Groundwork G2 of [the migration plan](plans/x64-vulkan-layer-migration.md).
`src/vklayer/effect_host.inl` runs every pass the layer injects. Its pass
description (`HostPass`: target, viewport, textures, constant rows, blend)
follows `GxEffects::Pass` in the source-linked build, but shares no code with
it.

- **ABI.** One descriptor layout for every pass, the one
  `scripts/integrations/wowdecomp/build_vulkan_effects.py` translates the
  proxy's effects to: sampler `sN` at binding N (0 to 15), `Regs { vec4
  c[256]; }` at binding 16, and `effectUV` (0 to 1 across the viewport) at
  location 0 from `effect.vert`. Translated effects can run without edits.
- **Rows.** `src/core/effect_registers.h` fills the screen camera rows:
  `contactRows` (c0 to c3) and `cameraRows` (c0, c1, c2.x, the inverse view
  in c3 to c6, the target size in c33). The D3D9 proxy's `setScreenCamera`
  and the source-linked build's `Projection` and `WorldCamera` call the same
  functions. Each pass's rows are written into the command buffer with
  `vkCmdUpdateBuffer`, between barriers, so no frame in flight sees another
  frame's rows.
- **Per world framebuffer** (`HostFrame`, keyed by the colour view, depth
  view, depth image, size and owning command buffer): the sampled depth view,
  named targets (`hostTarget`: `ao raw`, `ao filtered`, the masks, `scene`),
  framebuffers and descriptor sets. `hostForget` frees them when the client
  destroys the view or image, or resets/frees that owning command buffer or its
  pool. Graphics and compute passes reserve cache space before allocating a set.
  A full or fragmented pool allows the search to continue. One request can
  grow the pool list by one. If the new pool cannot supply the set, the host
  destroys it immediately. Memory and device errors stop the search.
  The first upload of a ground, liquid, menu weather or sky atlas texture
  can retry after allocation failure. Each texture has its own delay of 1, 2,
  4 and then 8 seconds, cleared on success or teardown.
- **Scene copy.** `hostSceneCopy` draws the world colour into the frame's
  `scene` target, for passes that read the scene while they write the world
  colour. `debug=8` checks it: AO runs, then the copy taken before it is put
  back, so the frame shows no AO when the copy works.
- **Timing.** Two timestamps per pass (and per `HostStage`, used for the mask
  replay), in 16 slots read back without waiting. The averages are logged
  every 3600 timed recordings (up to three per frame; the log says world passes; `NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD` sets a shorter count) with
  `Diagnostics=1` or that variable set, and
  when the device is destroyed:
  `EFFECTS gpu ms per pass (periodic, 3600 world passes): ao masks 0.007, ao 0.011, …`.
  Timing is off when a queue family the client uses has no timestamps.

## Extended dynamic state

A graphics pipeline defines how Vulkan draws. Extended dynamic state lets the
game change depth and stencil settings while recording drawing commands. Depth
testing compares a fragment's depth against the depth buffer. Stencil testing
uses per-pixel values to control where a draw can write.

When an effect captures a draw with dynamic depth or stencil, Northlight
combines the pipeline's fixed settings with the applicable recorded values.
On first use of that combination (the depth key), it creates a fixed-depth
pipeline copy for effects such as masks and shadows. The copy fixes the
declared dynamic depth test, write, comparison and bounds-test enable, plus
stencil test and front/back operations. Values ignored by a disabled test
share a copy. Replayable state such as cull mode and primitive topology stays
dynamic. Game draws retain their dynamic settings on live replacements too.
The camera-culling shader stays off for pipelines with dynamic depth or
stencil: its safety depends on values unknown at pipeline creation.

The first use of a depth key can compile a pipeline on the command-recording
thread and cause a frame hitch. Northlight's persistent Vulkan pipeline cache
lets the driver reuse compilation work in later sessions.

A failed copy releases its temporary modules and pipeline and wakes any
threads waiting for that depth key. Retiring a pipeline during creation
prevents the late result from entering the cache.

Copies require a live compatible pipeline layout and render pass, plus retained
shader code and classification. Retained code supports recreation after the
game destroys its shader modules. Unsupported cases include pipeline libraries,
unsupported creation extensions (`pNext`), dynamic viewport or scissor counts,
and other dynamic state that replay cannot restore. The layer also skips copies
when rasterizer discard, a subpass without depth/stencil, or missing fixed
settings prevent it from reproducing depth/stencil state.

If a required dynamic value is undefined or a copy or variant is unavailable,
Northlight skips the affected effect and the game still draws. If a mixed
world/water split cannot replay every draw, the layer executes the original
command buffers in order.

Read the diagnostics in `northlight.vulkan.log` and effect captures.

- `PIPELINE … dyndepth=<mask>` gives the declared dynamic depth/stencil bits
  in hexadecimal. `PIPELINE <copy> (dyndepth of <original> key=…)` links a
  captured effect draw to its original pipeline.
- `DYNDEPTH clone P=… key=… clone=… ms=…` reports the first 64 successful
  copies per device and their creation times, including shader preparation
  and effect registration.
- `DYNDEPTH stats pipelines=… clones=… failed=… worstMs=…` reports current
  registry size, cumulative successes and failures, and the longest creation
  attempt in milliseconds. Use the teardown line for totals.
- `DYNDEPTH unsupported pipeline=… why=…` gives the reason a copy or dependent
  effect is unavailable. `DYNDEPTH undefined pipeline=… mask=… valid=…`
  shows declared dynamic fields and valid recorded fields when resolution fails.

## Masks

The proxy's masks are rebuilt by replay, not stencil, because a stencil bit
would give hard-edged quads for soft particles.

- **Recording.** In mode 3 every secondary begun with
  `RENDER_PASS_CONTINUE` records a list of ops: state calls (descriptor sets,
  push constants and push descriptors, vertex and index buffers, dynamic
  state), pipeline binds and the draws whose class is in a mask set. Water:
  `liquid`, `ripples`. Effects: `particle`, `particleunlit`, `projected`,
  `weather`, `fixedfunction`, and models drawn as overlays. Draws in the sky
  band (viewport depth 1..1) are left out (`nlvk::maskDraw`): the skybox
  models' clouds and stars lie behind the whole world, and their marks hid the
  moon wherever a skybox cloud crossed it (Dalaran at night; most of those
  draws are indirect, so the sky-layer capture never sees them).
- **Variants.** When a mask-class pipeline is created for a single-sample
  pass with one colour attachment and depth, the layer also creates a
  variant for its own mask pass. It has attachment 0 effect (RGBA8), 1 water
  (R8) and 2 the world depth, read only. Depth writes and the stencil test are
  off, and LESS and GREATER become LEQUAL and GEQUAL so a draw passes against
  its own depth. Effect blending comes from `nlvk::effectBlend`: opaque and
  alpha draws write coverage to alpha (a draw that writes depth counts as a
  surface and clears it, except blended `fixedfunction` draws: see
  `effectSurface`), additive and modulate draws keep their
  own colour factors. Liquid variants swap the pixel shader for
  `mask_water.frag`. A pipeline whose dynamic state the replay cannot
  restore gets no variant (`MASKS no variant` in the log).
- **Pass.** After the world pass, `contactAoPass` clears the masks and
  replays the secondaries in execute order, then runs the AO passes. A
  `MASKS frame …` line every 3,600 frames gives the replayed counts.

The AO shader returns 1 on water, the blur gives water taps no weight, and
the apply pass skips the AO on water and restores effects by coverage.

Checked in game on 30 November 2026 at a lakeside camp, with `debug=6`:

- The water mask covers the lake exactly. It stops at the dock, tents and
  shore in front of the water, so depth testing against the world depth
  works.
- The campfire and glowing plants show as additive light (green).
- With `debug=1`, the darkest AO on the lake went from 243 with `masks=0`
  to 251 with the masks.
- `MASKS frame` lines: every secondary replayed (20 to 30 a frame, none left
  out), 27 to 190 water draws and 38 to 83 effect draws a frame. 145
  variants made, none missing for world-pass pipelines. The 2 skipped are
  startup pipelines outside the world pass.
- NPCs carry two kinds of names: name plates (name plus health bar) and
  plain names (name text only, with any `<title>`). Players choose which
  they see, so both must work.
- Several name plates were on screen, but none were in the world image that
  `shot.request` copies right after the layer's pass. So name plates are
  drawn after the world pass, and AO never reaches them; they need no mask.
  A capture confirms it: after the world pass and the 640×360 bloom passes,
  the client opens one more pass on the main target. It draws the bloom
  composite (`postfx`) and then about 30 `fixedfunction` draws, the name
  plates among them. Hiding `fixedfunction` hides them there, which is what
  the earlier note under "Draw classes" saw.
- At a second spot, with a spell running, alpha-blended smoke over two
  braziers showed as soft red coverage, and the spell's yellow ground decal
  (`projected`, additive) showed as green over the floor it lights.
- Plain names (name text without a health bar) are drawn inside the world
  pass, unlike name plates. It uses the built-in program
  `ed0784ce…/2504 + 80733a69…/4524`, alpha blended with depth test LEQUAL
  and depth write on. `effectBlend` treats an alpha draw that writes depth
  as a surface, as the proxy's `classify` does (`Clear`). That gave the
  text no coverage, and the AO term showed faint glyph outlines.
  `nlvk::effectSurface` now makes an exception: a `fixedfunction` pipeline
  that blends is an overlay even when it writes depth. After that change
  every plain name showed as red coverage in `debug=6`. Only faint specks
  remain along the text in the AO term: 244 at the darkest, against 241
  with `masks=0`, from glyph edges and the depth the text writes.

## World state

Groundwork G1 of [the migration plan](plans/x64-vulkan-layer-migration.md).
`updateFrameState` fills `frameState` once per frame's world effects; the passes after
it read their camera, projection and fog from there.

- **Readers.** `src/world/world_context_x64_image.h` holds the client checks
  and the reads that do not depend on the backend: the image, its code-scan
  layout, and the scene, view and sky reads, each over a read function.
  The D3D9 proxy binds them to its frame snapshot in `world_context_x64.h`;
  the layer calls them with plain `ReadProcessMemory` reads.
  `world_camera_decode.h` (the camera maths) and `sky_lighting_decode.h` (the
  sky block's light) are shared the same way.
- **Device and camera.** At first use the shared x64 reader identifies the
  world frame, camera and graphics devices by their MSVC runtime type names.
  Camera accessors supply the object-field displacements. The Gx matrix copy
  supplies the device pointer, stack index field and matrix array. Each frame
  checks the active object's type and rereads the camera pointer and view slot.
  The sky getter and lighting writes must identify the same sky block.
  The layer resolves frame state, precipitation and clouds separately and
  reports each result in the `CLIENT dynamic` log entry. A change to the client
  can invalidate one of these checks. Run the
  [offline x64 client checks](development.md#offline-x64-client-checks)
  to test a new EXE without launching it.
- **View.** `decode` builds the view from the stack and the camera position,
  the same as the proxy. When the stack's top is not the world view the layer
  builds it from the camera's basis instead (`camera basis` in the log).
  Row vectors: `p_view = (p_world, 1) * view`, D3D view space (x right, y up,
  z forward), the space contact AO reconstructs.
- **Draw camera.** A read during recording is normally one frame ahead of the
  camera the client drew the world with. Every effect that turns depth back into
  world positions (shadows, lamp shadows, fog, AO) then works on surfaces that
  sit slightly behind themselves, and they shadow themselves. Panning at night
  gave one-frame dark patches over whole floors; walking past a wall torch gave
  a black rectangle around it that grew as the camera came closer.
  `nlvk::DrawCameraHold` (`frame_state.h`) fixes this by keeping the last two raw
  reads and matching them to recent world draws (see "Per-draw data").

  Building (WMO) draws decide first, GPU-culled ones included. Their `c31` to
  `c33` hold world x view and a placed building never moves, so the read that
  gives back a known placement is the drawn one, even the read before the
  previous one (`older`). Placements are learned only after several equal reads
  or when a known building picked the read: in a steady turn a wrong camera
  looks consistent too.

  Without one, placed models (M2) decide (`nlvk::SceneryCamera`): bone 0 of their
  draws against the placements in the shadowed lamps' casters. At least three must
  agree, because a character can stand at a placed model. This needs `PointShadows`
  and `ActorShadows`. A camera one frame off made lamps cast their own lantern as an
  actor, so lamp shadows flickered while the camera pitched.

  Otherwise vertex `c0` and `c1` decide. They hold only the camera's rotation, so:
  - the previous read wins when it matches, including a tie while the camera
    moves without turning (its position is the drawn one);
  - otherwise the current read is used when it matches;
  - when neither matches (`unmatched`), or no world draw was read (`none`), the
    previous read is used if it is from the last frame and the same map. WMO and
    M2 shaders never read `c0` and `c1`, so those rows can hold an older draw's
    camera (in Stormwind, every frame was `unmatched`).

  A `c0`/`c1` match allows 0.002 per rotation term and never tries `older`: it
  never matched over thousands of frames. The tie rule is why strafing
  works: the rotation cannot tell the reads apart, and the logs showed the draws
  matching the previous read in 1,338 of 1,349 turning frames. Shadows were the
  visible symptom; shadow settings, cascades and lamp cube refreshes were all
  ruled out first.
- **Sky.** Direction towards the light, direct and ambient colours and the
  day fraction, from `decodeSkyLighting`.
- **Not read.** The weather, the zone, and the camera on a transport
  (`camera attached to a transport`).
- **Log.** `FRAMESTATE map=...` when the read first works and when the map
  changes; `FRAMESTATE not read: <reason>` when it stops; `FRAMESTATE view
  diagnostics` (the device, the stack and the pose) when the view is rejected;
  and stats every 3600 passes. The stats count the reads by source and the draw
  camera results: `drawCamera current=... previous=... older=... held=...
  solved=... unmatched=... none=... buildings=... scenery=...`. `held` is the last
  camera that building or model draws picked. `solved` is a camera worked out from
  them because no read fitted. `buildings` is how many of the first four were picked
  by building draws, `scenery` how many of the first five by placed models.
- **Check.** `-WorldGrid` (mode 4) draws world-space lines from the depth and
  `frameState`. Wrong views make them swim.

## Fog

The proxy's `Composite` keeps the fog the game mixed in out of the AO:
`lit = (c - F) ao + F` with `F = min((1 - T) fogColor, c)`. The layer does the
same with the game's own constants:

- **Where they are.** The M2 vertex shaders compute the fog factor as
  `T = min(pow(max(z x + y, 0), p), 1)` at view depth `z`, from vertex `c30`
  = `(x, y, p)`. The M2 pixel shaders mix `lerp(c2, lit, T)`. Both are read
  from the shared register rows (see "Per-draw data" below), at rows +47 and
  +2 from `shadowBaseOffset`.
- **Which draws.** Only depth-writing model pipelines (`fogSources`); the
  layer prefers a reading with fog on among the 16 most recent such draws.
  `nlvk::fogFromRows` rejects rising ramps, powers outside (0, 64] and
  colours outside [0, 1]. A flat ramp (`x = 0`, `y >= 1`) means fog off.
- **Composite.** The apply pass adds `F (1 - keep)` to its output colour, so
  the frame becomes `c keep + (e + F)(1 - keep)`. The proxy's `min(F, c)`
  is left out because the blend cannot read `c`. A fogged surface has
  `c = T X + (1 - T) fogColor >= F` anyway.
- **Log.** With `Diagnostics=1`, a `FOG` line on each change gives the ramp, the colour and the
  distances where the fog starts and is complete. A `FOG stats` line comes
  every 3,600 frames.

Checked in game on 30 November 2026, flying high over hazy forest:

- The log read `ramp=(-0.000577 1.4286 1.5) colour=(0.53 0.57 0.59)`: clear
  to 743 yards, complete at 2,477, the far clip.
- 3,343 of the first 3,600 frames had a reading.
- `debug=7` matched the haze in the scene: black near the player, rising to
  white at the far ridges.
- At 200 % strength, AO darkened the distant fogged trees by 0.8 levels
  with `fog=0` and 0.2 with `fog=1`, against `strength=0`. The ground
  near the player was the same either way.

## What is known about the client's frame

Measured on the 26 November build, RTX 3080, 2560×1440.

**Instance and device.** Vulkan is loaded at run time via
`LoadLibraryExA("vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)`, so a
drop-in `vulkan-1.dll` beside the executable is ignored. The client creates a
Vulkan 1.2 instance (the RTX 3080 physical device reports API 1.4) and uses
classic `VkRenderPass` with `draw_indirect_count` and external memory; extra
extensions seen in early captures (such as `dynamic_rendering`, `maintenance5`
or `host_image_copy`) came from implicit layers such as ReShade rather than the
client itself. One graphics queue carries the render passes; the client may also
create separate present, dedicated transfer (`gxVkTransferQueue`) and compute
(`gxHiZCulling`) queues ([client reference](x64-client-renderer-reference.md)
3.5).

**Frame order (in world).**

1. Main render pass, cleared: B8G8R8A8 colour (format 44) and D24S8 depth
   (format 129, `D24_UNORM_S8_UINT`; the client never uses its stencil).
2. Shadow maps at 2048×2048 (R32F colour and D24S8 depth; 1024×1024 at the
   low shadow settings).
3. World render pass on the main target: `vkCmdExecuteCommands` over the
   worker-thread secondaries. The updated client often splits the world over
   two to four passes on the world framebuffer (inline or with secondaries),
   draws part of it inline in the cleared pass, and ends with an inline pass on
   the same framebuffer that holds only overlays (name plates, the glow
   composite, UI). World and UI draws can also share a pass. Effects run
   once at a verified UI or glow boundary (see "How an injected pass works").
4. Blit, then bloom at 640×360.
5. UI in a classic render pass. The client never uses dynamic rendering
   ([client reference](x64-client-renderer-reference.md) 3.1); the dynamic
   rendering seen here earlier most likely came from ReShade.
6. ReShade, as an implicit layer above ours, post-processes the presented
   image. A ReShade effect changed the marker's colour, so ReShade sees our
   output.

Name plates (name plus health bar) are not in the world target when step 3
ends. They are drawn after step 4, in another pass on the main target that
starts with the bloom composite. Plain names (text only) are drawn inside
the world pass (see "Masks").

**Depth.**

- Standard depth: 0 near, 1 far, not reversed.
- World draws use a viewport depth range of 0..0.94; the sky lies above 0.94.
  Normalise with `(raw - 0) / 0.94` before linearising, and treat
  normalised depth at or above 0.99999 as sky.

**Camera projection.** Row-major, D3D style:

```
[1.10397 0 0 0 | 0 1.96261 0 0 | 0 0 1.00008 -0.200016 | 0 0 1 0]
```

That gives near 0.2 (`-B / A`), far 2478 (`B / (1 - A)`), a vertical field of
view of 54.0 degrees and, at 16:9, 92.2 degrees diagonal.

The client writes this matrix into the register rows of `set 3, binding 1`. That
8 MiB buffer is a ring rewritten every frame, in blocks of 273 rows, and one copy
of the projection sits in each block, about 1,040 per frame. For about three
quarters of world draws it is at row `shadowBaseOffset + 19`, where
`shadowBaseOffset` comes from that draw's per-draw record. Its absolute address
changes every frame.

How the layer reads it (`updateLiveProjection`):

1. `CmdBindDescriptorSets` remembers the last `set 3` bound. `CmdDrawIndexed`
   records the last 16 `firstInstance` values in a lock-free ring.
2. During the injected pass, each candidate's record gives `shadowBaseOffset`
   (4 bytes at `firstInstance × 160 + 152`). One read of 96 bytes from row
   `shadowBaseOffset + 17` takes vertex `c0` to `c5`. The projection (`c2..c5`,
   rows `+19..+22`) is tested with `projectionAt`, and the first candidate that
   passes gives it.
   `c0` and `c1` go to the draw camera (see "World state"), but only from a
   world draw: `nlvk::drawRowsHoldCamera` rejects identity rows (UI and portrait
   models) and rows that are no rotation (other register layouts). Those make
   the scan go on to older candidates.
3. The result is at most 16 reads of 100 bytes per frame. A miss can keep the
   last projection across empty sky. On a map, render offset or extent change
   the layer drops earlier ring candidates. A current opaque draw can provide
   its rows immediately. Fresh matched optics take precedence over a held fog
   sample with different projection coefficients. A change to zoom alone is
   observable only once new rows arrive.

Do not scan for it. The ring sits in device-local, host-visible memory, where
CPU reads are very slow. A full scan of the 59 mapped allocations (up to 16 MiB
each) took 16.7 s and stalled the client. `scanProjections` remains as an opt-in
capture diagnostic. A capture also logs `PROJROWS` (every row that starts a
projection) and `proj@shadow+N` for each draw, so the row offset can be checked
again on a new client build.

**Per-draw data.** The SPIR-V is translated from the D3D9 shaders, but the
constants are not D3D9 registers:

- `set 3, binding 0`: `PerDrawBuffer { PerDrawData draws[] }`, stride 160,
  indexed by `gl_InstanceIndex` (= the draw's `firstInstance`). Fields:
  `xform` mat4 at 0, `params` at 64, `tex[3]` at 80, `texIndices` at 128
  (bindless indices into set 2), `flags` at 144, `boneBaseOffset` at 148,
  `shadowBaseOffset` at 152.
- `set 3, binding 1`: vec4 rows.
  - The translated shaders say how they read it. The client ships each
    module's GLSL next to its SPIR-V in `VulkanShaders/vertex` and `pixel`,
    with the D3D9 disassembly in a comment; read those before guessing.
  - Pixel register `cN` is row `shadowBaseOffset + N` (`ReadShadowReg`).
  - Vertex register `cN` is row `shadowBaseOffset + 17 + N` for N < 31, and
    the bone palette `boneBaseOffset + N - 31` above that (`ReadVertexReg`).
    So the projection `c2..c5` is rows `+19..+22`, and the M2 fog ramp `c30`
    is row `+47`.
  - Vertex `c0` and `c1` (rows `+17`, `+18`) of a world draw are the world x and
    y rows of view × projection: `(v[0]*px, v[1]*py, v[2]*A, v[2])` and the
    same from `v[4..6]`, with `px`, `py` and `A` from the projection. They carry
    the rotation the draw was made with, but no translation.
  - The block at `shadowBaseOffset` is shared by many draws in a frame.
- `set 2`: a bindless array of 65,536 combined image samplers.
- `set 1` `Regs { p[16], misc, v[] }` is declared but reads zero in the world.
- `xform` is zero for the translated `vs_3_0` shaders.
- Terrain uses `vkCmdDrawIndexedIndirectCount`, about 420 calls per frame with
  stride 20. Its records need a GPU readback.

**Shader identity.** All 1,580 SPIR-V modules in `VulkanShaders` match the
manifest by an FNV hash of their content. The manifest keys them by the MD5 of
the DX9 bytecode, so pipelines are named like `Terrain:13 | Terrain3:40`.

**Memory mapping.** The client maps with `VK_WHOLE_SIZE`. Per the Vulkan
specification, `VK_WHOLE_SIZE` covers `allocationSize - mapOffset` (computed by
`nlvk::mappedBytes`), not the literal sentinel value. Readers must also clear
mappings on `UnmapMemory`/`UnmapMemory2(KHR)`, drop them on `FreeMemory`, and
track `MapMemory2(KHR)`.

## Draw classes

The class of a draw is the class of its bound graphics pipeline, decided once
at pipeline creation from the manifest names of its shaders
(`nlvk::pipelineClass`). The vertex shader decides first, because the M2
families are vertex shaders, then the pixel shader. The M2 rules match the
D3D9 proxy's table in `src/gamedata/m2_shader_families.h`.

| Class | Shader names |
| --- | --- |
| `terrain` | `Terrain*` (vertex `Terrain`, pixel `Terrain0..3`, `_pcf`, `_env`, `TerrainSM`) |
| `wmo` | `MapObj*` |
| `model` | `Diffuse_*` vertex shaders other than the two below, `Combiners_*` pixel shaders |
| `particle` / `particleunlit` | `CDiffuse_T1` / `Color_T1`. The three records the two share count as `particle`, as in the proxy |
| `projected` | `Diffuse_Proj_Proj`, `Color_Proj_Proj` |
| `liquid` / `ripples` | `vsLiquid*`, `psLiquid*` / `WaterRipples` |
| `detail` | `DetailDoodad` (ground clutter) |
| `weather` | `rain`, `sand`, `snowpoint`, `patter` (and their `@ff` forms) |
| `shadow` | `ShadowMap`, `ShadowMapSL` (the 2048² shadow pass) |
| `postfx` | `FFX*`, `Desaturate` |
| `ui` | `UI` |
| `fixedfunction` | Pipelines whose shaders are all missing from the manifest: the client's built-in programs |
| `unknown` | Anything else. None was seen in game |

What was checked in game on 30 November 2026, Argent Stand in Zul'Drak, by
hiding one class at a time with `shot.request`:

- `terrain`: the tiled ground went, showing WMO floors and empty space below.
- `wmo`: the buildings, ruins and steps went.
- `model`: trees, tents, characters and the sky dome went. The sky dome is an
  M2. Their shadows went with them, because shadow-pass draws are classified
  by the hidden pipelines too.
- `particle`: the glow on the player's weapon went.
- `fixedfunction`: every name went. A later check (see "Masks") found two
  kinds: plain names are drawn in the world pass, and name plates (with
  health bars) in a later pass on the main target, after bloom. The same
  built-in pipelines draw both.
- `liquid` and `ripples`, checked at a lakeside camp: the lake surface went,
  leaving the lake bed. The rest of the frame did not change.
- `detail`, checked on grassy ground: the grass tufts went, leaving the bare
  terrain texture.
- `projected`, checked with a spell's yellow ground decal: the decal never
  showed in 4 snapshots with `projected` hidden. It showed in 2 of 4 with
  `projected` shown; in the other 2 the spell had already ended. The decal
  fades with the spell, so check this again with a decal that lasts longer.
  The frame counts showed one `projected` draw call while the decal was up.

One frame there had 1,000 to 1,100 draw calls: model 579, wmo 193,
particle 94, fixedfunction 82, shadow 64, terrain 42, liquid 14, postfx 4,
ripples 1, detail 1, unknown 0. A capture shows four built-in program pairs.
The ones by SPIR-V content hash and size are:

- `9f9ffca6…/5048 + 74f1647e…/10088`: in the world secondaries.
- `ed0784ce…/2504 + 80733a69…/4524`: orthographic push constants, so screen
  space.
- `c1ce60ed…`.
- `40d5b5fb…`: the UI pass.

They are tied to this client build. A finer split of `fixedfunction`, such as
name plates against ribbons, needs draw state, for example blend and depth
write, which the pipeline creation log already records.

The per-draw `flags` field (5, 105, 205, 305, 705, 905, 7, 0, 1, 201) is not
used. The shader names are enough. Liquid draws carry 205, model draws 5 to
305, and WMO draws 5 to 905.

`tests/test_vklayer_manifest.py` fails if a client update adds a shader
family that gets no class.

## Pitfalls already hit

- **Tideglass appeared only during harbour startup.** A secondary water split
  rejected the client's discarded stencil mask. Tracking unused stencil on
  each inherited recording restored the first snapshots, then terrain shadow
  replacement invalidated the proof. The replacement changes the shader and
  keeps stencil state. Check for `Tideglass surface` in the measured GPU
  samples after `TERRAINSHADOW hidden=1`. A startup activation alone can pass
  the harbour check. A stencil clear, unknown draw state or enabled stencil
  test still prevents a discard restart.

- **All world effects, point lights and shadow debug views vanished with the camera inside a building.**
  With no terrain chunks visible, the client opens an empty
  `VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS` render pass on the world framebuffer
  (`executes == 0`) between two inline world passes. `passEnded` treated `!pass.executes` as an
  inline pass and rejected the frame with `WORLD_SKIP reason=unverified-inline-pass` (silent after
  the first 16 logs). Found with a `Ctrl+Shift+F9` command capture; fixed by tracking
  `OpenPass::secondaryContents` and exempting empty secondary passes in
  `nlvk::suppressUnverifiedInlinePass`.
- **No caustics on Stormwind's canal walls.** `build_d3d11_liquids.py` kept only the water of
  indoor WMO groups, so `northlight-liquids-d3d11.bin` knew no canal and `Tideglass caustic
  bounce` found no water nearby. Outdoor groups are included now. An archive built before
  that has the same header and has to be rebuilt.
- **No caustics below Stormwind's bridges.** The bounce only followed the mirrored sunlight, and a
  bridge shades the water that would light it, except near its edges. Undersides now gather light
  from sunlit water around them as well.
- **Effects cost 11 ms of CPU a frame, half of it single reads.** The client keeps draw
  records, palettes and shader rows in video memory, where one CPU read takes about a
  microsecond. Group such reads with `readMappedBlocks` (`mapped_blocks.h`) or
  `NorthlightMappedRead::copy`, never per draw or instance, and least of all in a draw
  hook: it holds `objectLock` while the recording threads wait.
- **GI and temporal history flickered at high frame rates only.** The GPU was two or three frames
  behind, and each frame dropped data whose GPU work was still pending. On one queue, a later
  frame may read it as soon as that work is submitted. Wait for completion only before the CPU
  rewrites it.
- **Trees flickered while the camera turned near a shore.** Each time water entered or left
  the view, light history restarted for the whole screen and characters lost their model
  normals. Keep both: the shaders already reject them per pixel where depth disagrees. Many
  `LIGHTHISTORY reset` lines in the log point to this kind of flicker.
- **GPU pass times fell to 0 at high frame rates.** A frame has up to three timed
  recordings and the GPU can be three frames behind, so `TimerSlots` must cover more
  than four frames. `GpuBudgetMs` reads the same times.
- **Translucent effects vanished, or flashed for a frame (Draenei tubes).** Stock pixel
  shaders write their colour one component at a time. `foldSpellFog` sent those writes to
  the whole vector, and the driver accepted the invalid SPIR-V without an error. After
  changing a rewriter, run `spirv-val` on its output for the client's own shaders
  (`VulkanShaders/pixel/*.spv`); a fixture can miss their shape.
- **Some world passes are drawn straight into the primary command buffer** (Dalaran
  sewers). `splitWaterScene` sees only secondaries, so `captureDirectWater` ends such
  a pass before its first liquid, copies the scene and resumes.
- **River water lost Tideglass at some camera angles.** The client splits the world
  into passes differently per view. A small pass left out of the world keeps stock
  water, even though its scene copy succeeded. Look for passes that drew water but
  got no effects. Two water passes in one frame share the first copy: a second one
  already holds the first water and hides it.
- **Fog, haze, shadows or Tideglass vanished at some camera angles.** Two causes:
  - Where no model is drawn singly, `readHazeCandidate` found no fog or projection
    rows. It must fall back to model batches, GPU-culled ones included.
  - Where the client draws the world into the primary, the terrain shadow variant
    voided the unused-stencil proof, so the water copy was refused as
    `stencil-store`. The proof must accept that variant in every command buffer.
- **Torches carried by NPCs lit the ground only now and then.** The layer finds them only
  in the constants of nearby model draws, so skipping a kind of draw loses the light.
  Read inline and secondary world passes, direct and indirect (GPU-culled) draws, and
  every light slot.
- **Carried lights cast no shadow.** Static casters keyed by the exact light position
  never finish loading for a light that moves every frame. `held_light_crop.h` loads a
  wider area and keeps it while the carrier walks.
- **The client reports an outdoor sky in the Dalaran sewers.** Take "under water" from
  the camera's depth, not from the sky state.
- **Reading mapped GPU memory one value at a time costs milliseconds.** Group the
  reads with `NorthlightMappedRead::gather` or `copy`.
- **An actor radius counted from the camera drops the player.** `ActorShadowCpuMs`
  can lower the radius to 12 yards, less than the camera's usual distance, and takes
  2 to 32 seconds per step to raise it. Lamp shadows therefore also count it from
  whoever is in the camera's line of sight (`limitRadius`). NPCs with torches lost
  their own shadow the same way, so a light's carrier is exempt (`carriesLamp`).
- **A lamp whose housing has no owner tag lights nothing.** Its static shadow cube
  sees the housing on every side, so the lamp works only with `PointShadows = 0`.
  The world cache builder sets the tag (`renderer/m2_light_geometry.py`), so a fix
  there needs a higher scene revision in `CACHE_VERSIONS` and a cache rebuild.
- **Some lamp posts are part of the building, not separate models.** The Trade
  District posts in Stormwind are in group 257 of `stormwind.wmo`. The builder
  (`renderer/wmo_lamp_emission.py`) once skipped groups from 128 up, so those posts
  had no light at all, while `LOCALLIGHTS active` still counted other lamps. Check
  the lamp's own position in the `.fgl` file, not the light count.
- **A glowing window is only a texture until the cache lights it.** The client
  brightens WMO window materials (flag 0x10) at night.
  `renderer/wmo_window_emission.py` adds one light per group of panes, flagged
  `NightOnly` in the `.fgl` file. Only the layer's lamp selection loads these. A DLL
  without that flag rejects the whole file, so every lamp goes out: update the DLL
  before the cache.
- **In-game light emitter tuning needs the `.fgm` metadata sidecar.**
  `renderer/world_lights_builder.py` writes `<map>.fgm` (`FGM1`) next to `<map>.fgl`
  so the **Light & shadows -> Light emitters** section in the Vulkan overlay (shown
  when **Advanced** is checked) can show object names and categories. Edits adjust
  absolute intensity, distance, and own-model self-shadow exclusion (for M2 models)
  live (per object type or per instance) and persist to
  `northlight-light-overrides.json` in the game folder. Without `<map>.fgm`,
  lights can still be tuned by hex ID until the lights cache is rebuilt.
  While light selection is active, a worker checks both files on region
  changes and every five seconds while stationary. It compares file size
  and modification time. A missing catalogue retries after one second,
  doubling the delay up to eight seconds. Changing maps clears that delay.
  Lights in the draw banks (NPC torches and lanterns, but also any other uncached
  model light) have no name or lasting ID: `src/lights/carried_light_types.h` types
  them by colour and falloff, and only the type can be edited.
- **Reading past a mapping crashes the client.** The first projection scan
  treated `VK_WHOLE_SIZE` as a length.
- **Scanning mapped memory freezes the client.** The client's host-visible
  memory is also device-local, and CPU reads from it run at a small fraction of
  normal speed. A full scan took 16.7 s. Read known addresses only. The capture
  scan is opt-in, runs once per capture and reads the first 4 MiB of each
  mapping.
- **A wrong projection scale makes AO vanish.** It is not a shader bug.
  Positions that are too large put every occluder outside the radius. Check
  `debug=2` and `debug=3` first; they show depth and normals directly.
- **Contact AO is subtle at defaults.** At 2 yards and strength 100 % (0.6),
  the darkening is small, as in the D3D9 proxy. Compare with `strength=0`, not by
  eye.
- **Escaping in scripted edits.** Bash heredocs that contain Python with `\\`,
  or `\n` inside the X-macro lists, corrupted the source more than once. Write
  patch scripts with a file-writing tool, or edit directly.
- **Python `write_text` adds CRLF on Windows.** The repository's files are
  LF. Patch scripts must read and write bytes, or the whole file shows as
  changed.
- **Drifting fog banks near the Goldshire inn.** Turning the camera across
  the edge of an untagged eight-yard terrain cell used to hide all banks.
  Keep the last vegetation value across gaps. Use 1.0 on the first frame,
  after a map change or after a gap longer than two seconds.
  The `rain-clouds-edge` GPU test checks that banks remain visible with an
  untagged cell under the camera. Turning left and right at the inn also
  confirmed the fix in game.
- **Not every model draw carries the world's fog.** Additive models carry a
  black fog colour, some blended models grey, and the sky dome a flat
  (switched-off) ramp. Reading the fog from any model draw made it flicker
  between on and off. Depth-writing models carry the real fog, but a few
  recent draws still hold a camera position or a direction in the ramp's row.
  `nlvk::fogFromRows` rejects a ramp that spans or ends within a yard, and
  `nlvk::blackModelFog` a black colour on the ramp already held.
- **The AO snapshot buffer** is a diagnostic-only host-visible staging buffer
  freed via `freeShot` when the world size changes (after the previous shot has
  retired) and on device destruction.
- **Vulkan rules D3D9/D3D11 hides** (see
  [Vulkan layer rules](../.agents/docs/vulkan-layer-rules.md) for the full
  checklist):
  - `VK_NO_PROTOTYPES`: load physical-device calls via `nextI`. Enabling a
    feature in `CreateDevice` when `pNext` includes `VkPhysicalDeviceFeatures2`
    must clone that node (and any preceding `VkLayerDeviceCreateInfo` nodes)
    with `pEnabledFeatures = NULL` (`VUID-VkDeviceCreateInfo-pNext-00373`).
  - `CreateDevice` enables `independentBlend` when the physical device supports
    it (`dev->independentBlend`). When `independentBlend` is off or unsupported,
    all `pAttachments` must be identical
    (`VUID-VkPipelineColorBlendStateCreateInfo-pAttachments-00605`): skip an MRT
    slot via `VK_ATTACHMENT_UNUSED` in the subpass (keeping identical
    `pAttachments`), not a differing `colorWriteMask = 0`.
    `HostPass::colorOutputs` covers the shader locations, including optional
    trailing outputs. Omitted views take no framebuffer or clear-value slot.
    A stencil-only receiver pass also keeps its unused location explicit.
  - `HostPass` uses `vkCmdUpdateBuffer` (illegal inside a render pass,
    `VUID-vkCmdUpdateBuffer-renderpass`, and limited to 4-byte-aligned ranges up
    to 65,536 bytes), and `updateFrameState` runs in `passEnded` after
    secondaries finish — inject passes post-world-pass, never inline in a client
    draw.
  - Spec-compliant GPU-to-host readbacks require a `TRANSFER_WRITE -> HOST_READ`
    barrier (`TRANSFER_BIT -> HOST_BIT`) followed by a `VkFence` signaled on
    `vkQueueSubmit` and waited/polled via `vkWaitForFences`/`vkGetFenceStatus`
    (plus `vkInvalidateMappedMemoryRanges` if the memory lacks
    `VK_MEMORY_PROPERTY_HOST_COHERENT_BIT`). `vkCmdSetEvent` forbids
    `VK_PIPELINE_STAGE_HOST_BIT` (`VUID-vkCmdSetEvent-stageMask-01149`), and
    `vkGetEventStatus` does not establish a host execution or memory dependency;
    `aurora_capture.inl`'s opt-in event poll is a non-strict diagnostic
    exception, not a pattern to reuse.
- **A sun or moon that is drawn but not seen.** `CELESTIAL ... outcome=drawn`,
  `LUNARGLARE recorded` and a successful `hostDraw` say only that the glare
  pass was recorded. The glare shader (`applyLayerCelestial` around
  `CelestialDiscPS`) still outputs nothing at a pixel that is outside its halo
  bounds, that the effect mask marks in any channel or the water mask in red
  (`protectedCelestialPixel`, discard), whose raw depth is below 1 - 2^-24
  (strict sky depth, returns 0), or, over sky layers, whose layer alpha
  (transmission) is 0. Dead ends that cost a day in December 2026:
  - `masks=0` in `northlight.debug.ini` does not isolate the masks: it turns every outdoor
    sky effect off, the celestial bodies included.
  - The `SKYLAYERS vis` readback averages taps in the sky-layer target only. It
    read 1.0 while the moon drew nothing.
  - Turning the depth gate off drew the moon over towers, not over the sky:
    the gate was right, and a mask was not.
  - A moon seen only in captures from before December 2026 came from a second
    injection after the UI pass, whose mask replay held no sky draws.

  What found it in one run: read the pixel back. At the body's centre pixel,
  after each stage of `drawWorldEffects`, copy the world colour (and the
  effect mask, water mask and sky-layer target) into an RGBA8 host target
  with `TRANSFER_SRC` (`effect_copy`), copy that one pixel to a host-visible
  buffer and poll it like `visReadback` in `sky_textures.inl` (an event poll:
  fine for a temporary diagnostic, not spec-strict, never shipped). The stage where
  the colour stops changing, or the mask channel that is set, names the cause.
  Here it was the effect mask: Dalaran's skybox models (alpha and additive,
  viewport depth 1..1, mostly `vkCmdDrawIndexedIndirectCount`) were replayed
  into it as model overlays. `nlvk::maskDraw` now leaves sky-band draws out.
  Skybox draws that are indirect never reach `skyDrawAction`, so they are not
  in the sky-layer capture either.
- **Effects per pass, not per frame.** Injecting at every world pass's end ran
  the effects two to three times a frame, once over the UI (it changed
  brightness with the camera angle), and made the world-state hold, which
  counted passes, expire early. The effects now run once per frame
  (`nlvk::FrameWorldPasses`); a pass on the world framebuffer that draws only
  overlays must not get them. To see which passes a frame draws on the world
  framebuffer, log one token per pass in `passEnded` (render pass, primary,
  inline or secondaries, executes, the world decision, scene and sky draws)
  and one per `flushWorld`, and count the shapes per second: the client mixes
  several layouts from one camera angle to the next. Check `WORLD_SKIP`
  for suppressed frames. Compare the first frame and repeats with the same
  commands, including after a different layout.
- **Layer host and hook boundaries:**
  - Passes that feed `sampleContactBloom` or must survive `drawContactAo` run
    before the `preAo` copy (`vk_layer_northlight.cpp`); AO composites from
    `aoShadowed`/`preAo` and overwrites later draws.
  - `dev->host.linear` clamps to mip 0 (`maxLod = 0`); mipmapped textures need
    an explicit mipmapped sampler on `HostImmutableTexture`.
  - `blob_shadow.inl`'s `boundSetHit`/`recordHit` only see images whose family
    arms `blobshadow::tracking` (`blobImageCreated`, `blobModule`) and
    registers in `blobTracked`.
  - Check `world_composite.inl`'s neutral stubs (`WaterMask`,
    `EffectCoverage`) before folding a pass into `WorldComposite`; stubbed
    inputs skip masking and attenuation. `LegacyFog` carries the game's own fog,
    so that only the surface behind it is relit. The composite is given the effect mask
    (`EffectCoverageInfo.x`) and reads coverage from `.a`: the layer's mask keeps
    alpha coverage in `.a` and additive light in rgb, unlike D3D9's `.r`, and
    `build_vulkan_layer.py` rewrites the read for the layer only. Without it a
    translucent model (cobweb) is relit as terrain and comes out black.
  - Size world targets and bounds from `frame.world.key.w`/`h`, never swapchain
    extent (`gxWorldRenderScale < 100` shrinks the world target).
  - Sky-viewport hooks (`[1023/1024, 1.0]`) see `GetQueryOcclusion()`
    (`vkCmdBeginQuery`/`vkCmdEndQuery`, `colorWriteMask == 0`) — exclude
    query-bracketed and zero-mask draws.
  - **Actor shadow depth bias & winding (`actor_shadow_device.inl` / `actor_shadow_draw.inl`).**
    Because `replayableDynamic` allows `VK_DYNAMIC_STATE_DEPTH_BIAS` and `NL_REPLAY_SET(CmdSetDepthBias)`
    replays the client's zero bias, static `raster.depthBiasSlopeFactor` is ignored unless `CmdSetDepthBias`
    is issued per draw batch (`Detail = 6.0`, `Near`/`Far = 2.5`; `Detail` texels are 4x finer than `Near`,
    so they need a larger slope factor for equivalent world-space clearance). Because `actorMapMatrix` does not
    negate `Y` (`det = -1` relative to the camera's `det = +1`), keeping `VK_CULL_MODE_BACK_BIT` would cull
    front faces and leave holes at open character seams/joints; depth-only actor shadow passes (`!colour`)
    therefore bind the unculled pipeline variant (`command.unculled`, `VK_CULL_MODE_NONE`), matching D3D9/D3D11
    and lamp actor shadows.

## Next steps

In rough priority order:

1. **Migrate Northlight's features.** [The migration plan](plans/x64-vulkan-layer-migration.md)
   goes through every effect and setting: which port directly (mostly from the
   GLSL in `scripts/integrations/wowdecomp/shaders` and the translator in
   `build_vulkan_effects.py`), which need shared groundwork first (camera and
   world state, an effect host, splitting the world pass, replaying draws from
   other views), and how the ones that cannot migrate as they are (materials,
   character shadows, water, HDR, engine patches) can be rewritten. Groundwork
   G1 (camera and world state), G2 (the effect host) and G4 (the settings panel)
   are done; G3, splitting the world pass, is next.
2. **Solve the data gaps.** The view and camera now come from memory (see
   "World state"). Left: read terrain indirect records back from the GPU, and
   find the static (WMO) vertex-register base.
3. **Finish productising.** The rename, the `version.dll` loader stub (option
   A2 in the investigation), its tests and the package are done. The in-game settings panel (the proxy's ImGui panel at present time) is done.
   Left: a quieter log for players. Keep the debug views (modes 1, 2 and 4, the
   AO `debug` views and the `FRAMESTATE` diagnostics): the panel's Diagnostics
   page offers them.
4. **Complete GI coverage.** Extend the current local static probe grid with
   coarse and dynamic contributions, and validate both interiors and outdoor
   routes against the x64 D3D9 proxy.

Before committing changes, run `python scripts/run_tests.py --suite source --strict`
as `AGENTS.md` requires, and `--suite vklayer --strict` for layer changes. In-game
verification goes through `shot.request` and the log.
