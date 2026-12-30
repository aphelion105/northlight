# Architecture and ownership

Northlight runs as a D3D9 proxy on x86 and x64, a Direct3D 11 add-on on x64,
a Vulkan layer for the stock x64 client, and a source-linked x64 client. This map describes
the implemented boundaries. Historical investigations and release reports remain
in `renderer/docs/`; they do not replace the current contracts or prove current performance.

## Distant terrain and night lighting

With World Fog and the Forever sky active, the final atmosphere pass blends
native terrain fog into the distant WDL mesh. The normal viewport ends at
0.94. Only the WDL interval from 1022/1024 to 1023/1024 identifies a ridge.
A clear depth sample can receive a narrow glow at the world horizon. Stars
above it retain the original sky colour. The sky material catalogue keeps
standalone star textures in the foreground.

[Horizon constants](../src/sky/horizon_haze.h) combine the lower sky palette,
weather, camera height and visible sun and moon. D3D9 on x86 and x64,
including DXVK, and D3D11 share the HLSL response. Both Vulkan hosts use
`AtmosphereComposite.frag` after the volume filter. Its ridge parameters use
c8 through c12 and c29 through c30, leaving the engine shadow matrix intact.
The local medium attenuates the corrected background once. Invalid profiles
or depth ranges leave the existing haze path in control.

When both discs set, the native directional light can still cast surface
shadows. Keep this light separate from probe bounce and fog illumination.
Preserve ambient and local lamp contributions. D3D9 releases native shadows
only after a live source and both replacement cascades are ready. The x86
client reports skybox coverage directly. Clock-only clients use the validated
sky and world clock to detect the interval between sunset and moonrise.

## Screen weather

[Screen weather architecture](architecture-screen.weather.md)

## x64 Direct3D 11

[Direct3D 11 architecture](architecture-d3d11.md)

## Stock x64 Vulkan layer

The stock x64 Vulkan layer in `src/vklayer` has its own device-owned effect
host. It runs Contact AO and Horizon Haze after the recognized world pass and
before bloom and UI. Haze uses the source-linked client's shared GLSL and
CPU constants. Its projection and native fog rows must come from a recognized
opaque draw in the current world pass, alongside a validated camera and sky.
The scene copy is refreshed after AO. The water and effect masks protect
already-composited transparent surfaces, and the haze pass preserves world
alpha. Tideglass surface copies, intermediate images and uniform data belong
to the primary recording. Its static mirror and near sun cascade (gated until
their family is accepted) each pin
their own world-cache buffer through the recording's lifetime. A
separate worker publishes a bounded far caster buffer with compact cutout
alpha, leaving the mirror's region unchanged. The sun cascades write reversed
depth and use the source-linked opaque shadow resolve with stock water and
effect masks. Aurora repairs the local authored
mask when necessary and records its authenticated sky draw after the world
pass against the completed depth. The layer reads the same settings files as
the D3D9 proxy through the shared settings service, and draws the shared
settings panel in a present-time overlay on 8-bit swapchains. An effect family
that is not yet accepted in the parity tracker stays off unless the evidence
switch is set. The layer's current capabilities and migration work are tracked in
[the Vulkan layer guide](x64-vulkan-layer.md).

## Tideglass

[Tideglass architecture](architecture-tideglsss.md)

### Shared effect parameters

The host supplies the frame clock, camera, scene data, available textures
and pass flags. The following modules own common calculations for the
passes that use them.

| Effect | Shared code | Host-specific work |
| --- | --- | --- |
| Contact AO and indirect bounce | `src/core/effect_registers.h` | Probe availability, menu and debug policy |
| Actor draw classification | `src/core/actor_draw_policy.h` | Check depth writes, blending, the RGB write mask, shader family, targets and grass fade before treating a draw as opaque |
| Menu and weather texture identity | `src/core/texture_identity.h` | D3D11 stages the selected mip. The Vulkan layer reads submitted upload ranges and can reject unlikely menu textures from a single block. |
| Directional shadows | `src/core/directional_shadow_parameters.h` | Cascade selection, contact filtering and the fourth tuning component |
| Air, light shafts and lamp fog | `src/sky/atmosphere_parameters.h`, `src/sky/spell_fog_march.h` | Direct3D uses c22.w for forest extinction. Vulkan reserves c20–22 for shadows and uses c111.x. |
| Fog banks and projected clouds | `src/sky/regional_fog.h`, `src/sky/fog_clouds.h`, `src/sky/moon_cloud_field.h` | Field acquisition, clock history and native cloud visibility |
| Sun and moon glare | `src/sky/celestial_disc.h`, `src/sky/celestial_glow.h`, `shaders/celestial_glare_profile.hlsli` | D3D11 captures the native billboard. Fullscreen passes upload the disc basis. |
| Normal maps, parallax, cavity and displacement | `src/core/material_relief_parameters.h` | Material classification, mesh caches and feature support |
| Underwater lighting and remembered sky | `tideglass/src/render/underwater_lighting.h` | Camera medium, weather identity and capture lifetime |

`src/core/color_transfer.h` converts CPU colour samples for lighting,
sky, aurora and particles. The caller chooses whether to clamp an input
to the artwork range. The shaders use `world_effects_transfer.hlsl` for
the corresponding HDR conversions. Both Vulkan paths use its
`NORTHLIGHT_GLSL` mode for atmosphere, direct and indirect lighting,
material relief and grading. Generated SM3 programs inline the same
source because they compile outside the normal shader include path.

Rebuild the celestial shader set with
`python scripts/shaders/compile_celestial_disc_shaders.py` after editing
the shared glare profile. Its manifest covers the include and entry file.

### HDR scene and output

`src/core/hdr_pipeline.h` maps the renderer settings to the shared exposure,
bloom and presentation constants. `shaders/world_effects_transfer.hlsl`
defines the conversion between game RGB and linear light. An encoded FP16
surface can hold game RGB above one while retaining the blending convention
used by game shaders. Convert it once at the lighting boundary. Keep opacity,
alpha tests, depth and UI coverage outside the RGB transfer.

| Path | How the scene retains highlights |
| --- | --- |
| D3D9, D3D9Ex and DXVK | Use a private blendable FP16 scene when the device, swap effect and sample count support it. Mirror reads to the logical game surface on demand. A legacy write, destination-alpha blend or hardware sRGB write can switch back to that surface. |
| D3D11 | Use the FP16 back buffer and restore a cached game target after a flip only if DXGI unbound it. The material cache pairs unclamped native vertex shaders with their receiver-normal variants. For additive replay, use the captured opacity sum to unassociate the source before applying the emission curve. Preserve native alpha separately. |
| Source-linked Vulkan | Translate the native lighting instruction with an HDR flag and preserve the original alpha. Keep a second FP16 colour attachment for linear emission during legacy translucency. Ordinary opacity attenuates that attachment and modulation tints it. Merge it with the original colour once. Use bounded colour and transmission when split emission is unavailable. |
| Stock Vulkan layer | Reconstruct visible native lighting in private depth-equal passes and check the reference against the final stock pixel. Keep uncertain pixels and unsupported shaders on the stock path. Carry the effects through FP16, then return an encoded copy to the client before UI. |

`shaders/hdr_emission.hlsli` defines the response of verified hot emitters.
The atmosphere, sky dome, celestial discs and aurora share their respective
transfer functions. `NorthlightLocalLightSelection::EmitterLighting` applies
the selected source gain to illumination and lamp fog without changing light
selection or shadow ownership. `HDRLightBoost` defaults to +1 EV and accepts
0 to 2 EV. It leaves ordinary diffuse textures and baked lights alone.
`HDRLegacyExpansion` is optional and defaults to zero. A clipped legacy
pixel cannot recover the original light intensity without source information.

`shaders/hdr_effects.hlsl` meters linear values, combines bloom and applies
the output shoulder once. `HDRDeband` defaults to 1. It reuses luminance
stored in the bloom target when available, otherwise it samples nearby
pixels. The correction is bounded near edges. The 10-bit PQ path also
dithers the final signal. UI white is independent of scene exposure. The
stock Vulkan UI path estimates coverage because the application does not
supply a separate transmission texture.

The native D3D9 CPU presenter can lock a supported render target directly.
With `D3DPRESENT_DONOTWAIT`, a busy lock or a transfer that would need
synchronous staging returns `DXGI_ERROR_WAS_STILL_DRAWING`. A blocking retry
transfers the then-current image. The D3D9On12 path retains its GPU copy.

### Probe uploads and draw reuse

All hosts use `src/gi/probe_texels.h` for the RGB spherical harmonic
planes. The wrapped grids also share `probe_atlas_delta.h` and
`probe_atlas_patch.h`. The worker compares immutable banks. A host may
apply the changed slots only to the matching map, dimensions and upload
serial. It computes blend and activation times on the display clock.

D3D11 collects angular sky data on two schedules. Aurora may use an earlier
completed capture of the same authored batches for less than 1,500 ms.
Lightning must reach CPU lamp selection and shadow assignment in the same
frame. The [D3D11 sky path](x64-d3d11.md#angular-sky-and-lightning) skips
unusable flashes, copies the remaining groups together and searches only the
five relevant faces. A compact, synchronous GPU reduction is opt-in.

| Host | How the host publishes changes | Draw capture and replay |
| --- | --- | --- |
| x86 and x64 D3D9 proxies, source-linked D3D9 | Update retained managed textures and mark changed rectangles. | Share mesh lookups, captured constant banks and the replay pool. The Windows DXVK command stream can opt into additional instancing. |
| x64 D3D11 | Commit geometry with the uploaded bank. Combine consecutive slots within a row and repack dense layers. A stale nonzero base requires new textures. | The host consumes the client's D3D11 commands directly. |
| Stock x64 Vulkan layer | Update persistent staging after the prior upload event completes. Preserve the existing image outside each copy. | The client owns the Vulkan draw buffers. |
| Source-linked x64 Vulkan | Pack three colour planes and a validity plane. Reuse an immutable radiance image when the CPU texels match. Keep the two cascade origins and transition bindings. | The engine owns the draw lists and image lifetime. |

The stock Vulkan GI worker takes a shared reference to the immutable
publication under the request mutex, then copies the fine display fallback
after releasing the mutex. It discards a publication if another map is pending.
Ray-count changes invalidate both cascades. The linked Vulkan host retries a
failed solve or immutable upload for an unchanged request. A completed bank
can retry its upload without repeating the solve. Detail and device recovery
have separate retry deadlines.

D3D9 uses `draw_snapshot.h`, `replay_capture_constants.h` and the
`WorldRenderer` pool for shared capture. The material and normal passes
use `model_normal_palette.h` to select an ordered prefix. GameScene uses
the same register capacity calculation. The optional Windows DXVK mode
requires a compatible stream and `NORTHLIGHT_DXVK_INSTANCING=1`.
D3D11 and Vulkan have no D3D9 packet pool, register bank or stream gate.

### CPU work across renderers

The Windows renderers share the core and thread limits in
`replay_worker_budget.h`. D3D9 accounts for its command stream. D3D11
and both Vulkan hosts use the process layout directly. Explicit
`GIThreads` values take precedence. Only a geometry worker may raise
the parallel tree build limit within a `GeometrySahScope`.

The GI solver shares one pool between successive phases of a solve.
Helpers trace independent probes. The owner applies results in grid order
and publishes the atlas. D3D11 and the Vulkan layer also share
`point_shadow_masks.h`. Workers classify immutable inputs into disjoint
mask ranges. The owner consumes masks in source order and keeps the
original draw limits. Vulkan caster builds share one pool per device.
GPU work and resource lifetime stay with the host renderer.

### Crowd submission and static depth

The D3D9 proxies, linked renderer, D3D11 add-on and Vulkan layer classify
known depth writes and blending with `NorthlightActorDraw::surface`. This
is one input to each host's draw checks. A blended model can still emit
light. An actor outside the camera view can still cast a visible shadow.
Camera visibility never decides whether to remove a light or a caster.

| Host | Work shared across passes |
| --- | --- |
| D3D9 | The current pose and immutable mesh feed the bounds worker. Streamed submissions group already published commands until a synchronization, query or resource boundary. Linked D3D9Ex keeps direct draws on the owner of the current frame. |
| D3D11 | An original draw supplies one state check. Verified depth programs emit only the alpha information they use. The full shader path handles unknown programs. |
| Vulkan layer | Actor replay resolves the captured direct and indirect records once per pass. The layer builds separate depth and reflection data. Near, far and terrain projections use `loadDepthCasters` and `caster_coverage.h`. The point pass shares the position and UV layout. |
| Linked Vulkan | The engine owns its draw lists. `caster_texture_layout.h` checks the padded position and reference images against the upload budget, including the alpha atlas. |

Depth-only projections keep the original geometry, texture coordinates
and test thresholds. A nearest-sampled mask stores one bit per texel
while the source model is resident. Filtered materials, reflection rays
and probe transport keep their original texture data.

### Bloom

[Bloom architecture](architecture-bloom.md)

## Shader startup

The renderer build compiles authored shader sources into bytecode. The
startup overlay reports device preparation, with a count of the entries
processed and any creation failures. Settings input can remain disabled.

- D3D9 creates the shader objects in the current renderer asset catalog and
  retains them for the extension's renderers. The native runtime and DXVK
  follow the same catalog.
- D3D11 creates the FXC catalog in device-owned batches during startup.
  The catalog is generated from the same CMake declarations that compile the
  shipping shader entry points. The overlay uses the ReShade frame callback.
- The standalone Vulkan layer creates the declared full-screen pipelines on
  startup. Layer-owned graphics pipeline creation uses a driver cache keyed
  by the compiled shader and layer signature, pipeline cache UUID, and driver
  version. Pipelines derived from a stock pipeline use the cache when the
  client provides the compatible layout and state.

Shader object creation does not guarantee that a Direct3D driver has
compiled every state specialization. GPU rendering and asset streaming
continue during gameplay. Driver-specific and client-derived first-use
work must be measured independently of the startup progress indicator.

## Shader and resource navigation

[Shader and resource navigation](architecture-shader.resoruce.navigation.md)

## Repository map

| Path | Responsibility |
|---|---|
| `src/proxy/` | D3D9 adapters, mirrored state, native draw admission and capture orchestration |
| `src/stream/` | Ordered command transport, replay thread and real completion/query semantics |
| `src/core/`, `src/settings/` | Frame requirements, budgets, profiling and settings policy |
| `src/replay/` | Immutable source snapshots, geometry identity, residency and lifetime |
| `src/world/` | World context, consumer planning, resource ownership and owned pass execution |
| `src/shadows/`, `src/lights/` | Directional/local shadow selection, maps, light identity and scheduling |
| `src/gi/` | CPU acceleration, probe work and immutable publication |
| `src/sky/`, `src/water/` | Sky, weather, fog and water producers/consumers |
| `src/overlay/` | Shared Index navigation (`settings_index.h`), labels, groups and search (`settings_index_catalog.h`), and public ImGui widgets (`settings_index_ui.h`). The proxies, Vulkan layer and source-linked client use `settings_panel.cpp` for preview and commit. The ReShade adapter in `src/d3d11/d3d11_settings.h` selects supported controls and owns D3D11 reloads. |
| `src/generated/`, `src/gamedata/` | Generated headers and derived tables; retain their producer/freshness checks |
| `src/imgui/` | Vendored UI dependency |
| `shaders/` | Shader sources/manifests; bytecode and assembly in `compiled/` |
| `scripts/` | Development commands; shader tools in `shaders/`, tuning tools in `dev_tuning/` |
| `renderer/` | Installer, client-data pipeline, package payloads and release packaging |
| `tests/` | Python drivers and native fixtures; shared shims in `support/`, frozen inputs in `fixtures/` |
| `docs/` | Current architecture, plans, investigation outcomes and development instructions |
| `.github/workflows/` | Automated source-contract checks |
| configured output root | Private build/test artifacts, separated by run; never source inputs |

Root Python modules are existing installer entry points/imports and
`northlight_paths.py`. New development commands belong in `scripts/`.
`check_layout.py` rejects stray root source files, including ignored copies.
Source basenames form the existing include namespace and must stay unique.

## Runtime contracts

[Runtime contracts](architecture-runtime.contracts.md)

## Evidence for a change

World shader admission is shared between command recording and renderer
registration (`shader_tags.h`, `world_shader_contract.h`). An exact known
identity or a complete rigid WMO coordinate proof grants the world camera and
geometry path. The proof follows position input through c31..33 model-view and
c2..5 projection to the final clip output, rejecting later position rewrites,
relative addressing and control flow. Material instruction changes alone must
not remove world admission. Fog, native point-bank layout, RGB-only ownership,
pixel alpha and the current main-target/projection checks remain independent.
Dynamic coordinate admission does not grant c10..12 lighting fallback or a
material replacement. Unknown capabilities retain native rendering.

The producer must run the same proof before the first draw snapshot; accepting
a program only on the replay thread is too late to record its current camera
and native light scene. Admission is computed at shader creation, not per draw.

| Boundary changed | Required checks |
|---|---|
| Frame demand/resource ownership | `architecture` suite; isolated AO/fog/GI/shadow/material combinations |
| Draw/capture orchestration | Four-adapter oracle, draw gates, capture handoff and terrain bounds |
| Shader/pass/state behavior | `gpu_d3d9` or `gpt_d3d11` or `gpu_vulkan` suite plus the affected shader-specific oracle and freshness gate |
| Installer/public Python paths | `packaging` suite and verification of the actual produced archives |
| Harness, layout or selection | `source` suite, including intentional failure controls |

Run the affected tests as well as the named contracts. Named suites are focused
gates, not the full test inventory. Commands and report semantics are in
[development.md](development.md#validation-harness).

A passing report belongs to its recorded source tree. Changed inputs or HEAD
invalidate it. An INCOMPLETE run does not establish missing coverage. Use
`--strict` for acceptance and keep the generated JSON with the reviewed change.

## Remaining architectural work

[Remaining work](architecture-remaining.work.md)


