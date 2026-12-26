# Migrating Northlight's features to the Vulkan layer

This document is superseded by [plan](\vulkan-layer-d3d9-parity\vulkan-layer-d3d9-parity.PLAN.md)
and [requirements](\vulkan-layer-d3d9-parity\vulkan-layer-d3d9-parity.REQUIREMENTS.md)

This is the plan for bringing every Northlight effect and feature to the
stock `WowClient64.exe -vulkan` through the injected layer
(`VK_LAYER_NORTHLIGHT`, [the layer guide](../x64-vulkan-layer.md)). It expands
next step 1 of that guide.

## Goal

Northlight maintains two Vulkan backends. Native Vulkan is built into
`WowClientNorthlight64.exe` through the wowdecomp patch in
`scripts/integrations/wowdecomp/`. The standalone layer is loaded into the
stock `WowClient64.exe -vulkan` and is packaged separately.

The x64 D3D9 proxy is the reference for the layer: it defines which settings
exist and how they behave, and the [parity tracker](../x64-vulkan-parity.md)
records each key against it. Native Vulkan stays the source of shared code. Both
backends keep their own launch and acceptance checks. They share shader sources
and backend-neutral helpers where their inputs agree. Features that change the engine remain
available in Native Vulkan. Equivalent behavior in the layer needs a separate
implementation where the stock client exposes suitable inputs.

For each feature it says one of three things:

- it can be **ported**, and from which source;
- it can be ported **after shared groundwork** that the layer does not have
  yet;
- it **cannot migrate as it works today**, and how to modify or rewrite it.

Feature names are the `Quality` keys in `src/core/quality_settings.h`, the
HDR keys in `src/settings/hdr_settings_contract.h` and the `Renderer` keys
in `src/settings/settings_schema.h`.

The layer has a world camera and a device-owned effect host. The Horizon Haze
pass uses current projection and fog values, regional height where available,
and the native solar orbit on Azeroth, Kalimdor and Northrend. It protects
water and effect coverage. The experimental water capture now samples color
and depth before the first liquid draw and resumes the native render pass.

## Why features need different treatment

The D3D9 proxy and the source-linked Vulkan build reach Northlight's inputs
in ways the layer cannot:

- **Proxy.** The proxy sees every D3D9 call: constant registers, render
  targets, texture uploads and shaders. It can also replace shaders and
  re-issue draws.
- **Source-linked build.** It has call points inside the engine:
  - camera, liquids, lights and transports at the moment Gx uses them;
  - patched engine behaviour, such as more native lights, light stay and the
    far-clip override;
  - its own shader translator (`Tools/VulkanShaders/bls` in the wowdecomp
    patch), which writes Northlight's code into the world shaders.
- **Layer.** It sees only the Vulkan command stream of a client it cannot
  change, plus whatever it can read from memory.

A feature migrates easily when its inputs exist in that stream. It needs a
rewrite when it depended on changing what the engine does.

## What the layer can build on

These are the levers. Each feature below names the ones it uses.

| # | Lever | State |
| --- | --- | --- |
| L1 | **Fullscreen passes after the world pass**, on the world colour and depth (the contact AO pattern) | Working |
| L2 | **Draw replay with pipeline variants.** Secondaries are recorded once as ops, then replayed with substitute pipelines. The masks replay effect and water draws this way. The same mechanism can replay draws into other targets and from other views. | Working for masks |
| L3 | **Per-draw data.** The 160-byte records in `set 3, binding 0`, and the D3D9 register rows in `set 3, binding 1`: projection, fog, bones and model transforms | Read at submit |
| L4 | **Shader substitution.** The client ships GLSL beside every SPIR-V (`VulkanShaders/{vertex,pixel}/*.glsl`). The layer can compile modified copies offline and swap them in at `vkCreateShaderModule` or pipeline creation, keyed by the SPIR-V hash. | The masks swap the liquid pixel shader; general use not built |
| L5 | **Extra resources for client shaders.** Either append a descriptor set to the client's pipeline layouts and bind it after the client's own binds, or use spare indices in the client's 65,536-entry bindless array (`set 2`) | Not built |
| L6 | **Swapchain and present interception**: overlay drawing, HDR swapchain formats, frame timing | Present hook only counts frames |
| L7 | **Memory reads** shared with the x64 D3D9 proxy, found by code scan rather than fixed addresses: `NorthlightX64World` (`src/world/world_context_x64_image.h`: camera pose and transform, view stack, map name, sky direction, direct and ambient colours) and the Tideglass reader (`src/world/tideglass_x64_client.h`: liquid, transports) | Camera, view, map and sky attached. Underwater immersion uses the camera liquid state and an optional terrain and WMO liquid archive. |
| L8 | **The world cache** from the client archives supplies static terrain, WMO and doodad geometry, static casters, the light catalogue and regional fog tables. | Terrain heights and regional fog density are loaded by a worker. |
| L9 | **Existing Vulkan shaders and translators.** The source-linked build compiles a shared `Regs { vec4 c[256]; }` shader set. | The layer uses the shared AO kernels, fog sources and screen-weather logic. Shadow, probe, material, water and HDR programs still need their runtime inputs. |
| L10 | **Rewriting constant rows at submit.** The rows are host-written and mapped, so the layer could change values (fog, ambient) before the GPU reads them. | Not built; risky (see Risks) |

## Shared groundwork

Do these before the feature work, in this order. Most features depend on
one or more of them.

### G1. Camera and world state

**Done**, 30 November 2026. See "World state" in [the layer guide](../x64-vulkan-layer.md).
The layer reads the camera, view, map, sun direction, sky colours and day
fraction once per world pass, through the same readers the proxy uses, split
out so neither backend includes the other's code. The view comes from the
`CGxDeviceVulkan` view stack. In game, the world grid (mode 4) stayed fixed to
the ground while the camera turned and moved. Not read: the weather and the
zone. The M2-row cross-check was not needed, since the grid checks the view
directly.

**Need.** Most effects need the view matrix and camera position, not only
the projection. Fog, haze, shadows, celestial objects and weather also need
the sun direction, the sky colours, the time of day, the map and the zone.

**Plan.**
- Attach `NorthlightX64World` (L7) to the layer. It already works on this
  exe for D3D9.
- Read the view from the view stack. Cross-check it against the per-draw M2
  transform rows: the guide's data-gaps step suspects those rows combine the
  model and view transforms.
- Publish one `FrameState` per present: view, projection, camera, sun, sky
  colours, map, fog (already read live) and weather.

**Done when** a debug view that draws world-space grid lines from the depth
stays fixed to the ground while the camera turns.

### G2. Effect host

**Done**, 30 November 2026. See "Effect host" in [the layer guide](../x64-vulkan-layer.md).
Contact AO, the depth inset and the world grid run through
`src/vklayer/effect_host.inl`. Contact AO reads its constants from the `Regs`
block and gives the same frame, byte for byte, as before; the GPU test still
passes and also checks the scene copy, the freeing and the pass timings. The
screen camera rows moved to `src/core/effect_registers.h`, which the D3D9
proxy and the source-linked build now call too. The translated shaders (L9)
are not built for the layer yet: the host has their ABI, and the translator's
backend-neutral core is split out when the first one is ported (phase 2).

**Need.** Every pass after this one would otherwise repeat contact AO's
hand-written setup.

**Plan.** Generalise `contactAoPass` into a host that owns:
- scene copies, half-resolution targets and the depth view;
- a uniform block in the translated shaders' `Regs { vec4 c[256]; }` layout,
  so the shaders from L9 run without edits;
- freeing with the client's views, as contact AO already does;
- GPU timestamps for each pass.

**Done when** contact AO runs through the host and the GPU test still
passes.

### G3. Splitting the world pass

**Problem.** The layer runs after the whole world render pass, which
includes the transparent draws. That is why contact AO needs masks, and it
is the main obstacle for fog, haze, water and spell fog, which in the proxy
run between the opaque and transparent draws.

**What to find out.** Do the client's secondaries keep opaque and
transparent draws apart? The draw classes and the capture can answer this:
log the classes in each secondary, in execution order.

**If they do:**
1. Execute the opaque secondaries.
2. End the render pass.
3. Run Northlight's passes.
4. Begin a compatible render pass with LOAD operations and execute the rest.

The secondaries remain valid, because load operations do not affect render
pass compatibility.

**If they do not**, the mask replay (L2) stays the general answer. Each pass
that must sit under transparent draws then replays those draws on top of its
output, instead of masking them out.

**Water.** `NORTHLIGHT_VKLAYER_WATER_SNAPSHOT=1` enables the pre-liquid
snapshot on supported legacy world passes. If the first liquid draw shares a
secondary with earlier draws, the layer records that secondary's two halves
inline around the snapshot. It restores the state established by the first
half before drawing the second. Other secondaries keep their native execution.
Both snapshot images belong to the primary command buffer. The original pass
continues when a compatible LOAD pass or the required replay state is missing.
This boundary can include transparent geometry. Spell fog still needs a
separate solution for transparent draw order.

### G4. Settings, overlay and input

**Plan.**
- Reuse the settings service, schema and store (`src/settings/`). The
  layer's `debug.ini` becomes a reader for the same files the proxy uses.
- Draw the ImGui panel (`src/overlay/`) in a present hook (L6).
  - `src/imgui` vendors only the D3D9 backend. Add Dear ImGui's Vulkan
    backend, or reuse the source-linked build's recorder, which uploads the
    font atlas and records the draw lists before Present.
  - Subclass the window procedure for hotkeys and mouse input.
- Run the performance monitor on the present timestamps.

**Status.** The layer reads the shared files through the settings service and
draws the panel in a present-time overlay with its hotkeys (done; see
[the layer guide](../x64-vulkan-layer.md#settings)). The performance monitor
is fed from the present path (`layer_settings.inl`).

**Done when** the panel opens in game and changes the AO strength live.

### G5. Rendering the scene from other views

**Need.** Shadows, point shadows and water reflections need the visible
geometry drawn again from a light or a mirror.

**Plan.** Extend L2:
- **Variant.** Make a depth-only (or mirror) variant of each replayed
  pipeline.
- **Vertex shader.** Its vertex shader is a copy of the client's (L4) that
  takes a view-projection from a push constant instead of the projection
  rows (rows +19..+22).
- **Static scenery** comes from the world cache (L8). Replay is needed only
  for models and characters.

**Done when** a debug cascade, built from replayed M2 draws, shows the
characters' silhouettes from the sun's direction.

### G6. Normals and receivers

**Default.** Use normals reconstructed from depth; contact AO already does.

**For later.** Capture normals by adding a colour attachment to the world
render pass and its framebuffers, plus an output to opaque-pipeline variants
(L4). That gives model and material normals, as the proxy's MRT option does.
The proxy's MRT cost about 4.7 ms per frame. Measure the Vulkan cost before
making it a default.

**Receiver classes.** Skinned versus rigid comes from the draw classes and
`boneBaseOffset`; no stencil marking is needed.

## Feature by feature

Columns:
- **Route**: Port, Port after groundwork, or Rewrite.
- **Uses**: the levers and groundwork the feature needs.

### Ambient occlusion

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Contact AO | `ContactAO`, `AOStrength`, `AORadius` | **Done** | L1, L2 |
| AO methods and quality | `aomethod`, `aoquality` | Contact plus HDAO, HBAO+, GTAO and ASSAO. Alternate kernels have High, Medium and Low variants. | L9, G2 |
| Actor silhouette correction | `aoactor` (HBAO+ and GTAO at High) | Shared actor kernels and a depth-equal mask for direct and compatible indirect skinned models | L2, L9, G2 |
| Colour bounce | (none) | Belongs to GI, below | |

**AO methods.** `build_vulkan_effects.py` already emits HDAO, HBAO+, GTAO
and ASSAO at three qualities. Compile them into the layer and pick one
through the host.

**Actor correction.** Replay depth-writing skinned models into an R8 mask.
Depth equality ties the mask to the final surface and the native fragment
shader retains material coverage. With compatible stock shader pairs the
mask reads each instance's bone offset on the GPU, including in an indirect
batch. The layer keeps the original indirect buffer, count and stride.
Direct draws can also use a mapped set-3 record when a shader pair lacks the
GPU inputs. The shared `AOActorPrepare` and `HBAOActorOnly` or `GTAOActorOnly`
kernels then run before AO filtering.

### Sky, haze, celestial objects and colour

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Horizon haze | `haze`, `hazestart`, `hazeband`, `hazeterrain`, `hazeedge`, `hazesolar` | Masked pass with configurable shape, cached horizon height, solar lift and weather scaling | L1, L9, G1, G2; G3 needed for transparent-surface parity |
| Sun and moon discs, glare, solar veil | `CelestialEffects`, `CelestialStyle` | Port after groundwork | L1, L9, G1 |
| Aurora | `aurora` | Shared emission transfer on verified stock sky draws. Icecrown can load the original local BC3 mask when the stock decoder rejects it. | L4, G1 |
| Sky clouds | `skyclouds`, `skycloudcoverage`, `celestialstyle` | Shared moving cloud artwork on clear sky. Cloud shadows require an outdoor directional-light pass. | L1, G1, G2 |
| Night brightness | `nightbrightness` | Shared ambient policy with native orbit, depth-derived normals and conservative water/effect masks | L1, G1, G6 |
| Appearance palettes and per-zone profiles | `NORTHLIGHT_VKLAYER_REGIONAL_APPEARANCE=1`, `Appearance/Palette` in `celestial-profiles.ini` | Opt-in Native SDR grade on verified outdoor world passes. The GPU fixture covers map defaults, cached ADT profiles, game time weights, and alpha. Stock gameplay comparison remains open. | G1, G2, L8 |
| Godrays | `Godrays` | Port after groundwork | G1, the directional shadows below |
| Contact bloom | `bloom` | SDR pass implemented on the completed world colour before stock bloom and UI | L1, L9, G2 |

The layer and source-linked client compile the shared
`scripts/integrations/wowdecomp/shaders/HorizonHaze.frag`. The layer supplies
the live view basis in c3..c5 and native fog colour and range. Its shader
variant skips water and effect coverage. The solar lobe uses the shared native
disc visibility policy and default warm hue. G3 would allow fogging transparent surfaces while
preserving their original blend order.

**Celestial objects.** Sun and moon positions come from the sky direction
(G1), or from the Forever tables in `src/generated/forever_celestial_tables.h`
with the game time. Draw them after the world pass where depth is 1 (sky
only). `HdrCelestial.frag` and `Aurora.frag` exist in the source-linked
patch, and `celestial_disc_effects.hlsl` in `shaders/`.

**Sky draws.** Sky draws are not a draw class yet. Add one: the sky dome
carries a flat fog ramp, which is how fog reading tells it apart.

**Regional appearance.** The opt-in loads `celestial-profiles.ini` beside
the game executable and applies the selected preset from `appearance-presets`.
It starts with the current map default and samples the cached ADT profiles
when they cover the camera. The shared `NorthlightGradeLut::Worker` bakes the
current profile's 32³ RGBA16 tables. Native's `RegionalAppearance.frag` applies
the day, dusk and night stops to a copy of the completed SDR world colour
before the stock UI stage. The apply pass preserves source alpha.

A current one-time primary owns the staging buffer and textures. Unsupported
attachments, unverified frame ownership, missing profiles and unavailable
current tables preserve the stock result. Interior/subzone discovery, the
in-world name mask and HDR grading remain open.

### Fog and atmosphere

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| World fog (atmosphere volume) | `worldfog`, `fogterrain`, `fognoise` | Imported SDR volume, terrain field, animated 3D noise and depth-aware composite implemented for covered outdoor regions | L8, L9, G1, G2. G3 for transparent-surface parity |
| Regional fog | `regionalfog` | Cached unshadowed density and depth-aware SDR composite. The imported profile takes priority. | L8, G1, G2 |
| Rain fog | `rainfog` | Validated rain and snow draws drive a smoothed weather factor for haze and regional air extinction | L1, G1, G2 |
| Moving ground fog banks | `fogclouds`, `fogclouddensity` | Shared terrain-relative noise and wind. Uses unshadowed lighting when the imported profile is inactive. | L8, L9, G1, G2 |
| Lamp fog | (follows local lights) | Port after groundwork | local lights |
| Spell fog | `NORTHLIGHT_VKLAYER_SPELL_FOG=1` | Opt-in for the verified stock additive class in covered imported atmosphere profiles. The matched stock Ratchet runs confirmed exact additive draw leases and publication of the current Native curve before execution. The offscreen fixture verified the resulting pixels and the original fallback. | L4, L5 |

The additive path uses the inspected stock `CDiffuse_T1:0/1/5/7/9` and
`Combiners_Mod:0/4` SPIR-V identities, read-only `LessOrEqual` depth and
`SrcAlpha + One` blending. It compiles the Native SpellFog shader equations
and preserves the combiner's alpha test. The layer retains all four stock
material sets and appends a storage-buffer descriptor. Each eligible one-time
secondary starts with its own zero-filled curve. The owning primary copies
the Native curve before executing the original mixed world batch. Missing
inputs leave the zero-filled curve intact and preserve the original shader
output. Secondaries with simultaneous-use permission keep the original
pipeline. The GPU fixture uses the installed stock fragment and verifies
the additive RGB change, earlier opaque depth, later opaque colour, alpha,
and byte-identical fallback on a reused recording.

`NORTHLIGHT_VKLAYER_SPELL_FOG_CURVE=1` records Native's 64-sample logarithmic
curve after the world pass, with the current atmosphere's shadow inputs.
Mode `3` records it before the first matching world secondary batch. It
requires the same verified open stock frame for the primary and its
secondaries, current opaque register evidence, and a compatible LOAD pass.
This curve samples the center ray without reading the opaque depth image.
It requires the configured terrain and noise and skips profiles that may
use the later static sun maps. The fixture verifies that a later opaque
draw in the same secondary still covers an early sample of the curve and
that the diagnostic producer alone leaves the world image byte-identical.
Other `SpellLayerClasses`, non-imported profiles, and profiles that depend on
the later static sun maps remain open.

**Shaders.** The atmosphere shaders exist as Vulkan GLSL:
`AtmosphereVolume.frag`, `AtmosphereFroxelHistory.comp`,
`AtmosphereFroxelResolve.frag`, `AtmosphereComposite.frag` and
`AtmosphereShadows.glsl`. So do `RegionalFog*` and `LocalFog*`. The data
comes from the world cache (L8). Shadowed shafts need the directional
shadow maps; until those exist, run the volume unshadowed.

The layer compiles the imported-profile ray march and composite from the
source-linked shader sources. It samples the local atmosphere table by map,
camera, day fraction and native weather. It samples the same regional height
field as the source-linked renderer when the local cache covers the camera.
The client's light reference height supplies the fallback when the field is
unavailable. The imported profile supplies the two world-space scales and
wind velocities for the shared, repeating 3D noise volume. The volume uses
direct and ambient scattering. The froxel history remains part of the full
implementation.

**Native fog.** The client applies its own fog inside every shader. The
proxy replaces it. In the layer there are two choices:
- composite Northlight's fog over the native fog, which is acceptable for
  light settings;
- remove the native fog, either by rewriting the fog ramp rows to a flat
  ramp at submit (L10), or by fog-free shader variants (L4).

**Spell fog and the spell layer.** The proxy defers transparent draws so
that its fog and AO land under them, and fogs spells consistently. The
layer's equivalent:
- G3, the pass split, gives the ordering;
- spell fog itself becomes pipeline variants for the transparent classes
  (particles, projected, fixed-function), built from the client's GLSL with
  `SpellFog.glsl` from the source-linked patch (L4).

### Shadows

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Directional world shadows (static) | `WorldShadows`, `ShadowProvider`, `SoftShadows`, `ShadowStrength`, `ShadowSoftness`, `ShadowContactRadius`, `ShadowDirectionSteps`, `StaticCacheSlices`, `FarShadowInterval`, `NearShadowInterval`, `ShadowPivotCorrection` | Port after groundwork | L8, L9, G1, G2 |
| Actor and model shadows | `ActorShadows`, `ActorShadowDetail`, `ActorShadowRadius`, `ActorShadowBudgetMiB`, `ActorShadowCpuMs`, `MinSkinnedTriangles`, `ShadowRefreshCpuMs` | Rewrite | G5, L3 |
| Grass and tree shadows | `GrassShadows`, `TreeCanopy`, `TreeCrown` | Rewrite | G5, L8, `MaterialCanopy.glsl` |
| Blob shadows | `BlobShadows`, `BlobShadowStrength` | Rewrite | L3, L1 |
| Turning off the baked terrain shadows | `DisableOriginalTerrainShadows` | Rewrite | L4 |

**Static sun shadows.** `VulkanStaticSun.cpp` in the source-linked patch
already does this in Vulkan:
- it loads terrain and WMO casters from the world cache on worker threads;
- it renders reversed-depth R32F near and far cascades;
- it merges and composites them (`StaticSunMap.vert`/`.frag`,
  `StaticSunMerge.frag`, `StaticSunComposite.frag`).

Its inputs are the cache (L8) and the sun direction (G1), so it can move
into the layer almost as it is. `DirectionalVisibility.frag` and
`DirectionalCascade.glsl` resolve the visibility on the screen.

**Applying shadows to a lit image.** The world colour already holds the
client's sun lighting, so the composite must remove only the sun's share:

`scene × (ambient + direct·max(N·L,0)·visibility) / (ambient + direct·max(N·L,0))`

It uses the sky's direct and ambient colours (G1) and reconstructed normals
(G6). This is the proxy's approach (`LocalGain` and the sun energy in
`local_light_effects.hlsl`).

**Actors and models.** The proxy captures characters from their D3D9 draws.
The layer has no such capture, so these shadows are rewritten:
- replay the frame's M2 draws into the cascades with depth-only variants
  (G5);
- bones and transforms are already in the rows (L3);
- the budget keys select which draws to replay: by distance, from the model
  transform's translation, and by triangle count.

**The client's own shadow maps.** The client renders its own 2048×2048
shadow maps (`ShadowMap:20`, about 30 draws per frame). Check whether
re-sampling them is cheaper than replaying for near characters.

**Blob shadows.** Draw decals at character positions taken from the M2
transform rows (L3).

**Baked terrain shadows.** They are sampled inside the terrain pixel
shaders. Substitute those shaders (L4): `Terrain*` records, with the shadow
term removed from the client's GLSL.

### Local lights and global illumination

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Local lights (static lamps) | `LocalLights`, `LocalLightLimit`, `ColdLampBounds` | Port after groundwork | L8, L9, G1, G2, G6 |
| Point shadows | `PointShadows`, `PointShadowLimit`, `PointShadowDistance`, `PointShadowRefreshMs`, `PointShadowAdaptiveRefresh`, `PointShadowFacesPerFrame` | Rewrite | G5, L8 |
| Equipment and spell lights | `EquipmentLights` | Rewrite | L3, L2 |
| GI and colour bounce | `GI`, `GIStrength`, `GIBrightness`, `GIRays`, `GIBounces`, `GIDistance`, `GIChunkRadius`, `GIPrelitMix`, `GIPreserveRigidRoomLight`, `GIProbeMoveStep`, `GIProbeAhead`, `GIThreads`, `GIFastBVH` | Done: accepted as the GI family, Approximated (see the parity tracker) | L8, G1, G2, G6 |
| Dynamic GI probes | `GIDynamicProbes` | Done: the moving-actor correction runs from actor roots (Approximated) | G5 |

**Static lamps.** These come from the light catalogue
(`docs/world-light-catalog.tsv`, built into the world cache) and are drawn
in screen space. The proxy does it the same way: `local_light_effects.hlsl`
lights the baseline scene with reconstructed normals. `PointLighting.frag`
and `PointTransmission.frag` are the Vulkan versions.

**Point shadows.** The GPU fixture renders the pinned static cache into six
128-pixel tiles using the Native face transforms and reverse-depth sampler.
It binds one atlas bank to an authored light from the same ordered selection
as the receiver. The stock opt-in prepares a separate caster snapshot
cropped to that lamp's range. It requires all intersecting tiles and bounds
the snapshot to 16,384 triangles and 8 MiB. The immutable snapshot survives
across recordings while each primary owns its completed six-face atlas.
Stock client validation and replayed characters (G5) remain open.

**Equipment and spell lights.** The source-linked build reads particle
emitters inside the engine (`VulkanParticleLights.cpp`); the layer cannot.
Rewrite them as lights inferred from the frame's particle draws:
- the draw class gives particle, unlit particle or projected;
- the rows give the emitter's transform and colour;
- cluster those draws into a light per emitter.

This is an approximation. Use M2 attachment lights from memory instead
(L7) if their x64 layout is found.

**GI.** The probe solver (`src/gi/`) runs on the CPU and does not depend on
the backend. Its static scene is the world cache (L8). Upload its atlas to a
Vulkan image and composite it with `ProbeComposite.frag`,
`ProbeIrradiance.frag` and `ProbeLightingCoefficients.glsl`. Colour bounce
belongs here, per the decision recorded in the layer guide.

**Interiors.** Indoor room fill and the rigid-room-light option need to know
the camera's WMO group. Find it from the camera position in the world
cache's portal data, or read it from memory.

**Dynamic probes.** They need character geometry on the CPU. In Vulkan that
means reading back replayed, skinned vertices. Either rewrite them to
capture coarse proxies (capsules from the bone rows), or drop them; the
Balanced and Performance presets already turn them off.

### Materials and surface weather

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Generated normals and bump | `AutoBump`, `AutoBumpStrength`, `AutoBumpDistance`, `AutoBumpTerrain`, `AutoBumpWalls`, `AutoBumpGrass`, `AutoBumpModels`, `AutoBumpModelMinPixels`, `AutoNormalFilter`, `ModelNormalSampleGrid` | Rewrite | L4, L5 |
| Parallax and its self-shadowing | `AutoParallaxDepth`, `AutoParallaxDistance`, `AutoParallaxSteps`, `AutoParallaxShadows`, `AutoParallaxShadowStrength`, `AutoParallaxShadowSteps` | Rewrite | L4, L5 |
| Displacement | `AutoDisplacementStrength`, `AutoDisplacementDistance`, `AutoDisplacementDetail`, `AutoModelDisplacement*` | Rewrite | L4, L5 |
| Height and cavity | `AutoHeightPolarity`, `AutoHeightDetails`, `AutoHeightBalance`, `AutoCavity`, `AutoCavityStrength`, `AutoMaterialOcclusionDistance` | Rewrite | L4, L5 |
| Wet, snowy and sandy surfaces | `Weather`, `WeatherMemory` | Rewrite | L4, L5, G1 |

**Why these are rewrites.** These features change the surface the client
lights, so a post-process cannot add them. Both other builds change the
world shaders: the proxy replaces D3D9 pixel shaders, and the source-linked
build has its translator write `MaterialNormals.glsl`, `MaterialRelief.glsl`,
`MaterialDisplacement*.glsl` and `SurfaceWeather.glsl` into the world
shaders.

**The layer's version:**
1. **Shader package.** At build time, take the client's GLSL for the
   `Terrain*`, `MapObj*` and `Diffuse_*`/`Combiners_*` records, add the
   material includes, and compile a Northlight variant per record. At run
   time, swap the module by SPIR-V hash (L4). Records without a variant
   keep the client's shader.
2. **Generated maps.**
   - When the client uploads a texture, a compute pass builds its height
     and normal map: the generation logic of `auto_normal_generate.hlsl`
     and `auto_material_height.hlsl`, ported to GLSL. Watch the copy and
     host-image-copy commands to see the uploads.
   - The result goes into a spare bindless index (L5).
   - A lookup buffer maps each client texture index to its generated index.
     It lives in the appended descriptor set or in a storage buffer.
3. **Parameters.** Strength, distance and the weather state go in that set's
   uniform block.

**Check first.** Before step 1, check the hardware limits:
- `maxBoundDescriptorSets` must exceed the client's 4 sets for the
  appended-set option; NVIDIA reports 32, AMD and Intel need checking;
- whether the client's bindless set is created with update-after-bind, which
  the spare-index option needs.

**Displacement.** If it used tessellation, the client's pipelines have no
tessellation stages to add it to, and the layer would have to add them to
pipeline variants. Treat it as the last and optional part.

### Weather on the screen

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| Rain on the lens | `rainlens`, `rainlensstrength`, `rainlenssize`, `rainrivulets` | Shared droplet simulation and optics, driven by rain draws in the world pass | L1, L9, G1, G2 |
| Snow and sand on the lens | `snowlens`, `sandlens`, `snowlensstrength`, `sandlensstrength` | Shared simulation, snow refraction and sand coating, with camera shelter from cached geometry | L1, L8, L9, G1, G2 |
| Frost | `snowfrost`, `snowfroststrength` | Shared buildup and frost art. Visible catalogue fires melt snow and frost. | L1, L8, G1 |
| Wind and camera motion | `WeatherWindDirection`, `WeatherWindStrength`, `WeatherCameraMotion` | Port after groundwork | G1 |
| Rain mask | (internal) | Port | L2 |

**Inputs.** These are post-processes: `WeatherLens.vert` plus the lens
effects. They need:
- the weather state: from memory (G1), or estimated from the weather draws
  the classifier already finds (`rain`, `snow`, `sand`, `patter`);
- the camera motion, from the view matrix (G1).

**Rain mask.** Replay the weather draws into a mask, as the effect mask
does.

### Water (Tideglass)

Done: accepted as the Tideglass family. The [parity tracker](../x64-vulkan-parity.md) has the result per key; the rest of this section is the original design.

| Feature | Settings | Route | Uses |
| --- | --- | --- | --- |
| Water surface shading | `tideglasssurface`, `water.ini` | Deferred shared composite for verified ordinary water with pre-liquid color and depth and an exact-depth native coverage pass | L2, L4, L7, G1, G3 |
| Reflections | `tideglassreflections`, `staticmirror`, `tideglassactormirror`, `water.ini` | Screen-space scenery, static world-cache traversal, and opt-in direct skinned M2 replay on a verified flat water plane | G5, L7, L8 |
| Underwater water and slime | `tideglassunderwater` | Shared optics with the verified camera-liquid plane or the local liquid archive | L1, L7, L9 |
| Magma surface | `tideglassmagma`, `tideglassmagmashade` | Verified opaque magma shader pair and shared quarter-resolution halo. The shaded mode uses Native Tideglass patterns with mipmaps and measured screen shorelines. World shore data, temporal stirring, and scene glow remain pending. | L2, L4, G3 |
| Rain rings | `RainRingStrength` in `water.ini` | Shared analytic rain rings driven by validated weather draws | L1, L7, L9 |
| Seabed and wakes | `water.ini` | Port after groundwork | L1, L7, L9 |

**What exists.** The Vulkan shaders are in the source-linked patch
(`Tideglass*.vert`/`.frag`), and `build_vulkan_effects.py` translates the
liquid effects (`LiquidEmitter`). The layer already finds every liquid
pipeline (class `liquid`) and makes a variant of it for the water mask.

**Surface.** Replay verified liquid pipelines with their native shader and an
exact-depth coverage target. The deferred Tideglass passes use:
- a copy of the opaque scene for refraction, which needs G3, or at least a
  split at the first liquid draw;
- the depth;
- ordinary water inferred from the verified stock shader pair, and camera
  immersion from the Tideglass reader (L7).

`capture.request` reports `NORTHLIGHT_WATER_CAPTURE_PLAN` for a recognized
legacy world pass. A ready plan gives the number of whole secondary command
buffers to execute before the first liquid draw. `mixed-secondary` identifies
a liquid draw preceded by other drawing in the same secondary. The `resume`
field gives a matching stock LOAD/LOAD pass when one is available. The scene
prefix can already include blended world draws, as observed in Ratchet.

With snapshots enabled, `WATERSCENE captured` confirms that the layer
captured both attachments and resumed native drawing. The split path checks
the command history, render pass compatibility and stencil state before using
the snapshot.

**Reflections, in stages:**
1. Screen-space reflections from the scene copy.
2. Static geometry traversal from the local world cache (L8).
3. Supported direct skinned M2 draws replay into reflected color and depth. The layer admits pixels that match the archive plane and accepts the actor only where its depth is nearer than the screen and cached scenery hits. Indirect and transported reflection casters remain pending.

**Seabed and wakes** are screen or projected passes
that port once the surface works.

### HDR output

| Feature | Keys | Route | Uses |
| --- | --- | --- | --- |
| HDR10 or scRGB output | `ExperimentalHDR`, `HDRPaperWhite`, `HDRUIWhite`, `HDRMaxNits`, `HDRContrast`, `HDRExposure` and the other `HDR*` keys | Rewrite | L6, L9, G2 |

The offscreen Vulkan GPU fixture takes the stock `B8G8R8A8_UNORM` world
attachment and a separate BGRA interface capture with transmission in alpha.
It runs the Native `HdrDecodeWorld`, `HdrWorldLinearOnly`, and
`HdrInterfaceComposite` shader code. An actual Vulkan geometry draw adds
linear emission to the FP16 world before grading. The readback checks
unclipped headroom, independent scene and UI white, and 50% interface
coverage. Linear scRGB uses 80 nits per 1.0. This verifies the transform and
the tested blend mode offscreen. Stock client HDR presentation remains open.

1. Capture the stock world before interface rendering and preserve any
   world/UI render-pass restarts and intervening copies. Route HDR-capable
   world draws to FP16 before their highlights clamp to 8 bits. Keep stock
   intermediate copies in their expected format and select compatible
   pipeline variants where attachment formats change.
2. Locate the stock interface rendering scope and its blend variants. Keep
   the original encoded world input and a separate encoded after-interface
   capture. Preserve transmission per draw, including stock source-over,
   additive, and destination-dependent blend modes, and verify that no
   intervening draw or clear reuses its alpha channel.
3. Use a reported surface-format/color-space pair. For scRGB the candidate
   is `R16G16B16A16_SFLOAT` with `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`.
   HDR10 requires its own PQ/BT.2020 output and supported WSI pair. Composite
   with the required acquire, render, and present synchronization. Retire
   per-image resources after GPU completion and recreate them on resize or
   surface change.
4. On an HDR display, verify the live world and interface boundaries and
   inspect a presented frame with measured scene headroom and independent
   UI white. Verify SDR output on unsupported surfaces.

### Overlay, diagnostics and the proxy's plumbing

| Feature | Keys | Route |
| --- | --- | --- |
| Settings panel, presets | `Quality/Preset` and all keys | G4 |
| Performance monitor, GPU budget | `GpuBudgetMs`, `RenderProfile`, `Diagnostics` | Port: present timestamps and the layer's own queries (G2) |
| Name mask | `NameMask`, `NameMaskDebug` | Done in effect: plain names are in the effect mask, and name plates are drawn after the effects |
| Proxy plumbing | `CommandStream`, `StreamFramesAhead`, `StreamFrameSkip`, `ReplayJobs`, `FrameDrawGates`, `DepthFuncAware`, `StreamOcclusionLocal`, `CaptureBudgetMiB`, `MemMap`, `DiagReplayProbe`, `ShadowFateDiagnostics` | Not needed. These exist to make a D3D9 device fast or observable; the Vulkan client already records on worker threads. Keep only the diagnostics that still apply. |
| Login-screen snow | (glue backdrops) | Low priority. The world-pass detection must stay off on the login screen; check this before porting anything there. |

### Engine behaviour that cannot migrate

These change the client's CPU logic, not its rendering, so no Vulkan call
carries them.

| Feature | Key | Why it cannot migrate | Alternative |
| --- | --- | --- | --- |
| More native lights | `NativeMoreLights`, `NativeModelLightLimit`, `NativeTerrainLightLimit` | The engine's per-object light selection limits the lights | Northlight's own local lights (above) light every surface, with no per-object limit. Keep the native ones as they are. |
| Light stay | `NativeLightStay` | The engine decides when lights drop out | Northlight's lights come from the catalogue and do not drop out |
| Far-clip override | `NativeFarClipOverride` | The engine clamps the far clip | Use the client's own `farclip` setting up to its limit. Beyond it only a code patch would work: option D in the investigation, which is brittle across builds and carries Warden risk. Not recommended. |

## Order of work

Each phase ends with a GPU test in `tests/vklayer_gpu.cpp`'s scene and an
in-game A/B pair through `shot.request`, as contact AO did.

1. **Groundwork.**
   - G1: camera and world state (done).
   - G2: effect host (done).
   - G3: answer the split question first; it decides how much masking the
     later phases need.
   - G4: settings panel (done).
2. **Screen effects.** The other AO methods and the actor correction,
   horizon haze, celestial discs and aurora, lens weather and frost, night
   brightness as a grade.
3. **Shadows.** Static sun shadows from the world cache, the composite that
   removes the sun's share, character shadows by replay (G5), blob shadows,
   and the terrain shader without baked shadows.
4. **Fog.** The atmosphere volume with shadowed shafts, regional fog, rain
   fog, and spell fog after G3.
5. **Light.** Catalogue lamps and their point shadows, GI with colour
   bounce, and equipment and spell lights inferred from particles.
6. **Materials.** The shader package (L4), extra resources (L5), generated
   maps, and surface weather.
7. **Water.** Tideglass surface variants, screen-space reflections, the
   mirror pass, the seabed and wakes.
8. **HDR.** Swapchain interception and UI separation.
9. **Maintain both Vulkan backends.** Check new shared rendering changes
   through the source-linked executable and the standalone layer. Keep
   engine hooks and stock-client capture code in their respective adapters.

Phases 2 to 4 need nothing from the client beyond what the layer reads
today plus G1. Phases 6 and 7 depend on shader substitution, the largest new
mechanism.

## Risks

- **Client updates.** Shader substitution (L4) is keyed by SPIR-V hash, so
  a client update that changes a shader turns that variant off rather than
  breaking it. Build the package from the installed `VulkanShaders` and log
  missing records.
- **Rewriting rows at submit (L10).**
  - The layer must finish its writes before the client's submit reads the
    rows.
  - It must not touch a ring slot the GPU still reads.
  - It must not change rows the client reads back on the CPU.

  Prefer shader variants where they reach the same result.
- **Warden.** Memory reads (L7) carry the same exposure as the x64 D3D9
  proxy. The layer may patch client code when a patch brings a measured
  benefit. Each patch is found by a code signature, recorded in the parity
  tracker's patch table, and skipped when its signature is missing. Patches add
  Warden exposure, so keep them few. Engine-behaviour features stay unmigrated
  unless such a patch is justified.
- **Cost.** Replaying draws (G5) re-submits geometry. Budget it as the
  proxy budgets actor shadows: by distance, triangle count and CPU time,
  with the GPU budget controller (`GpuBudgetMs`).
- **Descriptor limits.** The appended-set option (L5) depends on
  `maxBoundDescriptorSets`. Keep the bindless-index option ready for devices
  that report 4.
