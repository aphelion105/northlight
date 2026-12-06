# Injecting Northlight into stock WowClient64.exe -vulkan, 29 November 2026

This is the dated record of the investigation. For the current state, build and
test instructions, code map and next steps, see
[the Vulkan layer guide](x64-vulkan-layer.md).

## Goal

Run Northlight in an unmodified, distributed `WowClient64.exe` started with
`-vulkan`. We do not build our own client. Today Native Vulkan works only in the
source-linked `WowClientNorthlight64.exe` (`docs/native-vulkan.md`). That build
applies a patch of about 21,000 lines to wowdecomp
(`scripts/integrations/wowdecomp/northlight-x64.patch`). The injected route
cannot use any of that patch's engine call points.

## What the stock client gives us

Facts below come from `D:\Games\wow64\WowClient64.exe`, the 26 November build
with SHA256 `d2d45cdac9820ec6...`.

- **Vulkan is loaded at run time.** `vulkan-1.dll` is not in the import table.
  The exe logs `loading vulkan-1.dll`, calls `LoadLibrary` and resolves
  `vkGetInstanceProcAddr`. The Khronos loader and its layer mechanism therefore
  apply in full.
- **Layers already work in this exe.** `ReShade.log` shows ReShade 6.8, as the
  global implicit layer from `C:\ProgramData\ReShade`, redirecting
  `vkCreateInstance` in `WowClient64.exe` and loading add-ons from the game
  folder. HSF and RenoDX use that path today.
- **Static imports that could serve as a proxy DLL:** `VERSION.dll`,
  `dbghelp.dll`, `dxgi.dll`, `d3d11.dll`, `DINPUT8.dll`, `WINMM.dll`,
  `HID.DLL` and others.
  - `version.dll` is the cleanest choice. It is not a KnownDLL, so a copy in
    the game folder wins, it has a small export surface, and nothing else in
    this folder uses it.
  - `dbghelp.dll` already has a copy in the folder.
  - `dxgi.dll` and `d3d11.dll` collide with ReShade, HSF and NVAPI.
- **The Vulkan backend translates the D3D9 shaders one to one.** In
  `VulkanShaders/manifest.txt`, every SPIR-V record is keyed by the MD5 of the
  original DX9 token stream. The uniform block mirrors the D3D9 constant
  registers: set 1, binding 0, std140, `{ vec4 p[16]; vec4 misc; vec4 v[N]; }`.
  The D3D9 proxy recognises draws by shader identity and reads constant
  registers. Both kinds of information survive in the Vulkan command stream.
  This is the main reason the injected route is feasible.
- **The shader package can be swapped.** The launcher sets `GX_VULKAN_SHADERS`,
  and `Launch-Vulkan-Reforged.cmd` already points it at a different package.
  Northlight could ship its own package, but it must keep the exe's binding
  layout.
- **The world-state reader already targets this exe.** `NorthlightX64World`
  (`src/world/world_context_x64.h`) resolves its layout by scanning `.text`
  (`resolveLayout`) rather than from fixed RVAs. The scene state does not depend
  on the backend, so the same reader serves D3D9 and Vulkan. The fixed-RVA
  parts are gated to the 24 November build (`legacyImageBase`): Tideglass and
  native shadow control. They fail on the installed 26 November build, as
  `docs/x64-client-build-mismatch-20261127.md` reports.

## Options

### A. Our own Vulkan layer, `VK_LAYER_NORTHLIGHT` (recommended)

This is a standard layer DLL with a JSON manifest. It intercepts instance,
device, swapchain, shader-module, pipeline, memory-map, descriptor-bind, draw,
submit and present calls.

Ways to load it:

1. **From the launcher, with no system changes.** `Launch-Northlight-Vulkan.cmd`
   sets `VK_ADD_LAYER_PATH=%~dp0northlight` and
   `VK_LOADER_LAYERS_ENABLE=VK_LAYER_NORTHLIGHT` (`VK_INSTANCE_LAYERS` for older
   loaders) before it starts `WowClient64.exe -vulkan`. Nothing in the game
   folder is replaced, and no registry key is written.
2. **From a `version.dll` stub, for users who start the exe directly.** The
   stub forwards the real `version.dll` exports. In `DllMain` it sets the same
   two environment variables. The exe loads `vulkan-1.dll` later, so the loader
   sees them. The stub does no hooking itself.
3. **As an implicit layer under HKCU, gated by `enable_environment`.** This
   works, but it is a global install, and options 1 and 2 cover the same cases.

Pros:

- It gives full access to Vulkan: insert passes after the opaque world, add
  render-pass attachments, create our own pipelines and queries, and read
  mapped uniform memory.
- It needs no ReShade dependency, and there is no code patching in the exe for
  rendering.
- It can reuse the Vulkan effect implementations that already exist in the
  wowdecomp patch (`VulkanEffects.cpp` and the files around it).

Cons:

- We write and maintain the interception layer ourselves.
- Layer order against ReShade and HSF has to be checked: Northlight must be
  below them, so that their frame generation and post effects see our final
  image.

### B. ReShade add-on (`northlight.addon64`)

Pros:

- ReShade is already installed and loading add-ons in this exe.
- It has built-in coexistence with HSF and RenoDX.
- Hooking is free: `create_pipeline` can replace shader code, draw and bind
  events are available, and `get_native()` returns the raw Vulkan handles.

Cons:

- It needs the full-add-on ReShade build, which ReShade itself says is not
  for online games.
- The abstraction does not expose writes into persistently mapped uniform
  memory, which is where the D3D9-style constants live.
- Changing render passes or attachments goes against its model.
- Northlight would be tied to ReShade's release cadence and overlay.

In practice we would fall back to raw Vulkan through `get_native()` for most of
the work. That gives option A's complexity plus a dependency.

Verdict: not the primary route. A thin ReShade front over the same core stays
possible later.

### C. A `vulkan-1.dll` proxy in the game folder

This could work, because the exe loads the loader by name. However, we would
reimplement or forward the whole loader API, and ReShade's implicit layer
would still sit behind the real loader. Option A gets the same result
legitimately. Rejected.

### D. A generic DLL plus inline hooks on the exe's Gx functions

This is closest to what the source-linked build does. It is the most brittle
choice: code patches per build, and the highest anti-cheat profile. It is
needed only for data that neither the Vulkan stream nor memory reads can
provide.

## What the injected build can and cannot get

| Input in the source-linked build | Injected source |
| --- | --- |
| Shader and draw classification | SPIR-V module, mapped to its DX9 MD5 through the manifest |
| Camera and transform constants | The `p`/`v` registers in the bound uniform slice, read through the mapped pointer and dynamic offset |
| Map, camera pose and lighting globals | `NorthlightX64World`, which is scan-based and shared with x64 D3D9 |
| Depth, scene colour, swapchain | The images and render passes the exe creates |
| Liquid, M2 bones, `ShadowQuery`, `WorldFrame` hooks | Memory reads, or the feature is lost. Each feature needs a decision. |
| Settings panel | The proxy's ImGui panel, drawn in our present hook |

## Risks

- **Client rebuilds.** The distributor rebuilt the exe between 24 and 26
  November. Anything gated on a fixed build breaks on every update. The
  scan-based layout only reduces this risk.
- **Frame structure is unknown until it is dumped.** This covers render pass
  or dynamic rendering, whether uniforms are persistently mapped, and the
  submission thread. wowdecomp is public, so we can read the backend source,
  but the installed exe may be newer than any revision we have.
- **Warden.** `WardenWorker32.exe` runs beside the client. Memory reads and
  code patches carry the same exposure as the D3D9 proxy has today. A layer
  that patches no code is the lowest-profile option.

## Proposed spike

1. Build a pass-through layer. Load it from a launcher script. Log the
   instance, device, queues, swapchain, every shader module with its manifest
   MD5, and the render passes recorded each frame. Confirm the order relative
   to ReShade.
2. Dump one in-world frame and identify:
   - the end of the opaque world pass,
   - the depth and scene colour images,
   - where the UI starts,
   - where the uniform ring lives.
3. Draw one trivial pass after the opaque world, for example a depth
   visualisation, and present it correctly through ReShade and HSF.
4. Attach `NorthlightX64World`. Port the draw classification, then bring
   effects over one at a time from the patch's Vulkan code.

Steps 1–3 decide feasibility. If the uniform data or the opaque-pass boundary
cannot be recovered cheaply, option D becomes necessary for those pieces.

## Spike results, 30 November 2026

The spike layer is `src/vklayer/vk_layer_northlight.cpp`. Build it with
`scripts/build_vulkan_layer.py` and start it with
`scripts/launch_vulkan_layer_spike.ps1`. The launcher enables the layer for one
process through `VK_ADD_LAYER_PATH` and `VK_LOADER_LAYERS_ENABLE`. It changes
nothing in the client folder and writes nothing to the registry. Ctrl+Shift+F9
records two frames. The layer reads each draw's constants when the command
buffer is submitted.

Tested on the 26 November `WowClient64.exe` (`d2d45cda...`), RTX 3080,
2560×1440. The 29 November build crashes at start-up at
`WowClient64.exe+0x2745`. It does so with and without the layer, and with
ReShade disabled, so it was rolled back.

**Loading**

- The loader inserts the layer. The client runs normally with it, from login
  through an in-world frame, alongside the ReShade implicit layer.
- Vulkan 1.2 instance. 1.4 device with dynamic rendering, `push_descriptor`,
  `draw_indirect_count`, `maintenance5`, `host_image_copy` and external memory.
  One graphics queue is used for frames.

**Shader identity works.**

- All 1,580 SPIR-V files in `VulkanShaders` match by content.
- Every pipeline is named by its D3D9 shader, for example
  `Terrain:13 | Terrain3:40`, `MapObjDiffuse_T1:61 | MapObjDiffuse:3` and
  `ShadowMap:20 | ShadowMapSL:8`.
- A few runtime-built programs (the UI and the fullscreen effect vertex shader)
  do not match. They are recognisable by hash.

**Frame structure (in world)**

| Order | Pass | Recorded on |
| --- | --- | --- |
| 1 | Main 2560×1440 render pass, cleared (B8G8R8A8 colour + D32S8 depth) | main thread |
| 2 | Shadow maps, 2048×2048 (R32F + D32S8, ~30 draws) | main thread |
| 3 | World render pass on the main target: `vkCmdExecuteCommands` of 30 secondary command buffers, recorded on worker threads (~1,900 draws) | worker threads |
| 4 | Blit, then bloom at 640×360 (`FFXBox4`, `FFXGauss4`, `FFXGlow`) | main thread |
| 5 | UI with dynamic rendering | main thread |

The world is one render pass with known colour and depth images, so a
Northlight pass fits between steps 3 and 4.

**Constants are not D3D9 registers.** This backend is newer than any public
wowdecomp revision. The SPIR-V shows a per-draw design:

- `set 3, binding 0` is `PerDrawBuffer { PerDrawData draws[] }`, with a stride
  of 160 bytes. Each record holds:
  - `xform` (mat4) at 0
  - `params` at 64
  - `tex[3]` at 80
  - `texIndices` at 128 (bindless indices into set 2)
  - `flags` at 144
  - `boneBaseOffset` at 148
  - `shadowBaseOffset` at 152
- The vertex shader indexes the array with `gl_InstanceIndex`, which is the
  draw's `firstInstance`, and passes `vDrawIndex` to the pixel shader.
- `set 3, binding 1` is the bone palette in the vertex stage and the shadow
  registers in the pixel stage.
- `set 2` is a bindless array of 65,536 combined image samplers.
- The `set 1` `Regs { p[16], misc, v[] }` block is still declared, but every
  slice the world binds reads as zero. The real data lives in the per-draw
  records.

So the proxy's constant-register reads do not port directly. Their equivalent
is the per-draw record: its transform, texture identities and flags, and the
bone rows for skinned models.

**Gaps found**

- Terrain secondaries bind pipelines and constants but record no draw that the
  layer intercepts. They probably use `vkCmdDrawIndexedIndirectCount` or a
  multi-draw call.
- The layer does not yet log `firstInstance`, or track the `set 3` buffer
  writes needed to read the per-draw records.

**Next steps**

1. Intercept the indirect-count and multi-draw calls.
2. Log `firstInstance`, track the `set 3` buffers, and decode `PerDrawData` for
   each draw at submit.
3. Insert one trivial pass after the world render pass (step 3) and verify it
   through ReShade and HSF. This is the first visible injected output.

### Second iteration (30 November 2026)

- **First injected output.** Launched with `-Marker`, the layer detects the
  world pass: the primary render pass that executes 30 worker secondaries.
  After it ends, the layer begins its own render pass on the same framebuffer
  and clears a 160×160 magenta rectangle at (48, 48). That pass is a copy of the
  app's pass with LOAD/STORE ops and the same layouts. It then ends the pass,
  and bloom and the UI follow. The marker pass was created once and injected
  every frame, with no validation or device errors in the log.
- **Terrain draws** with `vkCmdDrawIndexedIndirectCount`, about 420 calls per
  frame, with a stride of 20 and small maximum counts. Its per-draw data comes
  from the indirect records, so decoding terrain needs a GPU buffer readback.
  The CPU-written records do not cover it.
- **Per-draw records decode** for every non-indirect world draw (about 980 per
  frame). They read `set 3, binding 0` at `firstInstance × 160` at submit time:
  - Texture indices are bindless IDs, either small (2583, 2704) or packed.
  - Flags take values such as `0x5`, `0x205`, `0x305`, `0x705`, `0x905`.
  - `boneBaseOffset` is non-zero for skinned models.
  - `shadowBaseOffset` is always set.
- `xform` is zero for the translated (`vs_3_0`) shaders. Only the
  fixed-function programs use it. The register rows sit in `set 3, binding 1`,
  as vec4 rows indexed by the record's offsets. A capture with a row read for
  all ~1,980 draws shows:
  - At `shadowBaseOffset`: rows like the pixel registers. Every draw carries
    the same fog colour, `(0.2275 0.3059 0.3373)`.
  - At `boneBaseOffset` (non-zero for M2 models): a 4×4 matrix with
    world-scale translations, for example
    `[0.43 0.61 0.01 -190.8 | -0.32 0.21 0.65 447.2 | -0.52 0.38 -0.38 1059 | ...]`.
    This is the vertex-register transform.
  - WMO and many static draws have `boneBaseOffset` = 0. Where their vertex
    rows come from is not settled yet: row 0, or another field.
- The visual check: a solid magenta square appears in the world image, and the
  UI draws over it. Bloom adds no glow, which is expected because the colour
  is below the bloom threshold.
- **The order against ReShade is verified.** With a ReShade effect enabled, the
  effect changed the colour of the magenta square. ReShade's post-processing
  runs on the image after the layer's injected pass, which is the order
  Northlight needs. HSF works through ReShade, so it should see the same image,
  though HSF was not tested.

**Next steps**

1. Settle the vertex-register base for static (WMO) draws. Map the matrix
   rows against the camera position from `NorthlightX64World` to name them
   (world, view, projection).
2. Replace the clear with a real fullscreen pass that samples the world depth,
   for example a depth visualisation. This needs SPIR-V compilation: glslang,
   or SPIR-V built offline.
3. Read the indirect draw records back from the GPU for terrain.

### Third iteration: a real shader pass (30 November 2026)

Launched with `-DepthView`, the layer runs a pass of its own after the world
pass and samples the world depth:

- The SPIR-V is compiled from `src/vklayer/depth_view.vert` and
  `depth_view.frag` by glslang 16.6.0 during the layer build.
- The pass has a single colour attachment: the app's B8G8R8A8 world image,
  LOAD/STORE, kept in its layout 5.
- The layer creates one framebuffer over the app's colour view, plus a
  depth-aspect view of the app's D32S8 depth image.
- The depth image goes to `DEPTH_STENCIL_READ_ONLY_OPTIMAL` for the pass and
  returns to its original layout afterwards.
- A fullscreen triangle is clipped to a quarter-size inset at (48, 48).

The log shows every object created with `VK_SUCCESS`, and the pass injected
after the world pass in every frame (`executes=30`). The client kept running
afterwards.

**Visual result.** The inset shows the scene, and the distance appears yellow:
red and green high, blue zero. Depth is therefore near 1 far away, so the
client uses **standard D3D-style depth (0 near, 1 far), not reversed depth**.
The world draws in the captures set their viewports to a depth range of
`0.00..0.94`. Most likely the range above 0.94 is kept for the sky and far
background, as in the D3D9 client. Northlight's depth-based passes can use the
proxy's existing depth conventions, but the 0.94 range split must be applied
when depth is linearised.

**Next steps**

1. Replace the inset with a first real Northlight effect. A good candidate is
   the horizon haze or contact AO. Either one needs only the depth, the colour
   and the camera projection.
2. Recover the camera and projection for that effect from `NorthlightX64World`
   (the memory reader shared with x64 D3D9) or from the per-draw register rows.
3. Find the static (WMO) vertex-register base, and read the terrain
   indirect records back from the GPU.

### Fourth iteration: contact AO (30 November 2026)

Mode 3 (`launch_vulkan_layer_spike.ps1 -ContactAO`) runs Northlight's default contact AO after the world
pass. `contact_ao*.frag` port `AOImpl` (8 taps, no colour bounce), `aoBlur` and `Composite`'s 5-tap upsample
from `shaders/effects.hlsl`. Raw AO and the filter render at half resolution into two `R16_SFLOAT` targets. A
full-resolution pass then multiplies the world colour (blend `dst * src`). The water mask, the effect-coverage
mask, fog-colour preservation and colour bounce are left out.

**Projection.** A capture with `NORTHLIGHT_VKLAYER_SCAN_PROJECTION=1` found the camera projection in a mapped
allocation, row-major D3D style: `x 1.10397, y 1.96261, z 1.00008 / -0.200016`. That gives **near 0.2,
far 2500**, and at 16:9 a vertical field of view of 54.0 degrees (92.2 degrees diagonal). These are the layer's
defaults. The matrix is not yet read live: its location changes from run to run, and the scan is too slow to
run every frame (an unbounded first version read past `VK_WHOLE_SIZE` mappings and crashed the client).

**Live tuning and snapshots.** `debug.ini` beside the DLL (`near far fov depthmax radius strength debug`) is re-read
about twice a second. `debug` selects a view: 1 AO, 2 depth and sky, 3 normals, 4 filtered AO, 5 raw AO.
Creating `shot.request` writes the world target after the AO pass to `shot.bmp`. Desktop screen capture of the
client returned stale frames.

**Result.** Depth, normals and the sky mask are correct. With the real projection, the AO darkens creases,
step edges and the ground under characters and props. As in the D3D9 path, at 2 yards and normal strength
(0.6) the effect is subtle. An earlier all-white result came from the debug view of a too-large reconstructed
scale. The guessed far plane of 1000 compounded it.

**Next steps**

1. Read the projection live, either from the per-frame block that holds it or by watching the allocation once it is found.
2. Add the fog-colour preservation and the water mask.
3. Free the AO targets when the world framebuffer is recreated (they currently leak on resize).

### Fifth iteration: live camera projection (30 November 2026)

- **Watching one address fails.** The first live attempt scanned all mapped
  allocations once, then re-checked the offsets it had found. The scan took
  16.7 s, because the client's host-visible memory is also device-local and CPU
  reads from it are very slow. The matrix also moved on every frame, inside an
  8 MiB storage buffer.
- **That buffer is `set 3, binding 1`**, the register-row ring. A capture logged
  every row that starts a projection: 1,040 per frame, one per 273-row block.
  It also logged each draw's distance to the nearest one. For 740 of the
  roughly 1,000 decoded draws, the matrix is at row `shadowBaseOffset + 19`.
- **The live read.**
  - The draw hooks remember the last `set 3` bound and the last 16
    `firstInstance` values.
  - Each injected pass reads those records' `shadowBaseOffset`, then the 64
    bytes at row 19, and takes the first one `projectionAt` accepts.
  - In game: 3,590 of the first 3,600 frames hit, then every frame after that.
    On a miss the last value read is kept.
  - Values read: `px 1.10397, py 1.96261`, near 0.2, far 2478.4.
- **Check.** AO snapshots with `fov=50` in `debug.ini` matched the reference to
  within noise while the live read was on (mean difference 0.02 of 255). With
  `live=0`, the same setting changed the image 36 times as much (0.74).
