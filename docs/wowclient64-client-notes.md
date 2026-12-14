# WowClient64 notes for Northlight

What the upstream `WowClient64.exe` (decompiled and modernised 3.3.5a build 12340, x64) means for
Northlight. Source: the client's own *Features & FAQ*, checked against this repository's x64 docs.
Client claims that this repository has not verified are marked **(client claim)**.

## The client in one paragraph

`WowClient64.exe` replaces `Wow.exe`; it is not an addon or an MPQ patch. It runs from an existing
3.3.5a folder (`Data`, `Interface/AddOns`, `WTF`) with `VulkanShaders/`, `WardenWorker32.exe` and
`XvidDecoder.dll` beside it. Being 64-bit removes the 32-bit address-space limit, so HD patches and
large Northlight caches no longer push the process into out-of-memory crashes. Warden checks run
in the separate 32-bit `WardenWorker32.exe`; Northlight's plain memory reads (for example
`WeatherMemory=1`) happen in the x64 process.

## Renderer selection and Northlight routes

The client picks its backend with a launch flag or `SET gxApi "<api>"` in `WTF/Config.wtf`.

| Client backend | Flag | Northlight route | Guide |
| --- | --- | --- | --- |
| Direct3D 9 | `-d3d9` | x64 D3D9 proxy (`src/proxy/`): the reference for appearance and feature coverage. System D3D9 by default; `Backend=dxvk` with an AMD64 `dxvk_d3d9.dll` for DXVK. | [Development](development.md) |
| Direct3D 9Ex | `-d3d9ex` | Proxy: explicit D3D9Ex exports pass through to the backend (no effects). Source-linked client: full Northlight renderer. | [Development](development.md) |
| Direct3D 11 | `-d3d11` | ReShade add-on (development build, not in release packages). | [x64 D3D11](x64-d3d11.md) |
| Vulkan | `-vulkan` | Stock client: `VK_LAYER_NORTHLIGHT` via a `version.dll` stub. Source-linked client `WowClientNorthlight64.exe`: Native Vulkan. | [Vulkan layer](x64-vulkan-layer.md), [Native Vulkan](native-vulkan.md) |

The source-linked client (`WowClientNorthlight64.exe`) is the same engine (wowdecomp) with Northlight
linked in through `scripts/integrations/wowdecomp/northlight-x64.patch`. It defaults to D3D9; its
D3D9 and D3D9Ex modes both run Northlight and add a **Northlight** button to the video options.

## Settings Northlight depends on

| CVar | Client default | Northlight requirement |
| --- | --- | --- |
| `gxDxgiPresent` | `1` (Vulkan frames presented through D3D11/DXGI interop) | Must be `0` for the stock-client Vulkan layer, or its effects and overlay are not shown. `Install.cmd` sets it; manually: `SET gxDxgiPresent "0"` or `/console gxDxgiPresent 0`. |
| `gxApi` | per install | Must match the route installed (table above). |
| `farclip` | up to `2477` on Ultra | On the Vulkan layer the client's own `farclip` replaces Northlight's `NativeFarClipOverride`. The gameplay benchmark fixture pins `farclip 1277`. |
| `gxMultisample` | per install | D3D9 native HDR (`ExperimentalHDR=1`) needs 1x MSAA. D3D11 supports MSAA (alternating colour targets). |

## Client features that overlap Northlight

These can double up with, or change what Northlight sees in, the frame. When comparing or
debugging, consider turning the client feature off first.

- **Shadows.** The client caches static WMO shadows on Vulkan (`gxVkNearStaticShadow 1`) and
  deduplicates WMO/M2 shadow-pass state on all four backends. Northlight replaces the game's baked
  terrain shadows with its own cascades. In the source-linked D3D9/D3D9Ex client the engine hands
  its directional maps to Northlight once the cascades are ready (`NATIVE_SHADOW_PROVIDER`).
- **Fog and draw distance.** `gxExtendOutdoorFog 0` (default) caps vanilla fog at 1277 yards;
  `1` stretches it to the full `farclip`. Northlight draws its own horizon haze and regional fog
  on top of the game's fog colour, so changing this changes Northlight's far-landscape look.
- **Vulkan draw submission.** Multi-threaded secondary command buffers (`gxMtSecondaryRecord`),
  bindless textures with multi-draw indirect (`gxTranslatedBindlessMdi`), and GPU-driven culling
  (`gxWmoGpuCull`, `gxVkM2GpuCull`) all change the command stream the Vulkan layer parses. The
  layer already handles the worker-secondary world pass, skinned instances inside indirect
  batches, terrain drawn with `vkCmdDrawIndexedIndirectCount`, and the 65,536-entry bindless set.
  A client update that changes these paths is the most likely cause of a layer regression; see
  the layer guide's frame notes.
- **World render scale** (`gxWorldRenderScale`, `gxWorldTargetFps`, `gxWorldSharpen`, Vulkan
  only). The 3D world renders below native resolution while the UI stays native. Not documented
  as tested with the Vulkan layer; keep it at `100` when judging Northlight image quality.
- **MSDF fonts** (`MSDFMode 1`, default). Font mods that replace the game's UI shaders (the
  AwesomeWotLK MSDF fork, Lexara, TweakWoW2) make Northlight fall back to learning the UI
  boundary: effects start about 2 seconds after entering the world and the log shows
  `EFFECT boundary fallback active: UI shaders replaced by another module`. The client's built-in
  MSDF mode ships its own text shaders (`Msdf.vert`, `Msdf.frag`, an outline pass), but the D3D9
  proxy only arms the fallback when no stock UI vertex shader is drawn in a world frame
  (`uiFallbackEndFrame` in `src/proxy/renderer.cpp`); one stock UI draw disarms it. **Checked
  2026-12-14:** `WowClient64.exe -d3d9` with the x64 proxy and `MSDFMode` at its default, in
  Azeroth: no fallback line, and all 143 sampled effect boundaries were the stock
  `kind=orthographic-ui`. A second run with `MSDFMode 0` matched (no fallback, 14 sampled
  boundaries, all `orthographic-ui`). The built-in MSDF mode does not trigger the fallback; effects start at
  the normal UI boundary. (The stock path disarms silently, so a run that triggered it would log
  `EFFECT boundary fallback active`.)
- **Projected textures** (`projectedTextureMode 1`) and **raid decals** change how ground spell
  effects are drawn **(client claim)**. Northlight's fog on spell particles and models identifies
  draws by native shader variants, so new client shader variants may go unmatched.
- **UI batching** (`uiBatchMerge 1`) and the UI pixel fixes change how UI draws are submitted
  **(client claim)**. Northlight detects the world/UI boundary from the UI draws.

## Diagnostics worth knowing

- Client session logs carry `source=` IDs; Northlight's own handoff lines use the same style
  (`source=engine`).
- `PERF-XRAY` per-phase timings and `FRAMEPROFILE` p95/p99 help separate client cost from
  Northlight cost. Exclude Northlight capture frames from timings.
- On Vulkan, `VK_EXT_device_fault` and `VK_NV_device_diagnostic_checkpoints` report device losses,
  which is useful when the layer triggers a GPU fault.
- The gameplay benchmark (`scripts/benchmark_gameplay.py`) records the verified executable
  bitness, observed backend and Northlight effects in `client-runtime.log`.

## Not relevant to Northlight

LuaJIT and the Lua GC budget, addon update throttling, nameplates (`C_NamePlate`), ActionCam and
camera CVars, soft targeting, ground-target clamping, chat bubbles, TTS, HD portraits, mouse
polling, and the WXL gameplay modules. They affect CPU time and UI only, not the world frame
Northlight draws on.
