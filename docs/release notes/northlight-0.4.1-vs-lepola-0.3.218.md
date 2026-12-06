# Northlight 0.4.1 compared with lepola's 0.3.218 beta

The baseline is **Northlight 0.3.218 + Tideglass 0.2.0**, published by lepola on November 27, 2026. It is the most recently published release in lepola's repository and is labelled a prerelease. This comparison uses the ZIPs currently published under 0.4.1, including the later Windows installer updates. [lepola's 0.3.218 beta](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) · [0.4.1 release](https://github.com/aphelion105/northlight/releases/tag/v0.4.1)

## What is in the downloads

| Route | lepola 0.3.218 beta | aphelion105 0.4.1 |
| --- | --- | --- |
| Windows x86 D3D9 | The single Windows download installs a 32-bit D3D9 proxy | Separate x86 ZIP with the refreshed renderer and backend detection |
| Windows x64 D3D9 | The Windows download ships the x86 game proxy | Separate AMD64 proxy, matching Tideglass core, backends and installer for `WowClient64.exe -d3d` |
| Linux and macOS | D3D9 proxy packages for Wine or Proton and WoWSilicon | Updated packages for the same routes. Linux bundles DXVK 3.2 and 2.7.1. WoWSilicon supplies the macOS DXVK runtime |
| Stock Windows x64 Vulkan | — | Standalone Vulkan layer and loader stub, plus `Install.cmd` with embedded Python |
| Stock Windows x64 D3D11 | — | ReShade add-on for `WowClient64.exe -d3d11` |
| Source-linked x64 Vulkan | — | Build kit for `WowClientNorthlight64.exe` with the Northlight static library, resource bundle and patches for wowdecomp `dc9d0a5` |

Compared here are three ZIPs in the lepola beta and seven ZIPs in 0.4.1. The Windows, Linux and macOS D3D9 downloads include Tideglass. The stock Vulkan layer, D3D11 add-on and source-linked build kit have their own capabilities and setup. See the [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) and the [D3D11](../x64-d3d11.md), [stock Vulkan](../x64-vulkan-layer.md) and [source-linked Vulkan](../native-vulkan.md) guides.

## D3D9 compatibility, HDR and presentation

- **AMD64 support.** The Windows x64 proxy supports the 64-bit client's D3D9 renderer with matching binaries for Tideglass, DXVK 3.2 and DXVK 2.7.1. It discovers the camera, view stack and map through code signatures, including client builds with reordered camera fields. Ambiguous layouts leave camera-dependent effects off. [Camera and runtime details](../architecture.md)
- **D3D9 backends.** Windows and Linux packages move from bundled DXVK 3.1.1 to 3.2 and retain 2.7.1 as the alternative. The refreshed Windows installers also support classic native D3D9. NVIDIA window colour handling for DXVK 3.2 is enabled on fresh Windows installs. [DXVK 3.2 migration](../plans/dxvk-3.2-migration-plan-20261128.md) · [NVIDIA setup](../../renderer/docs/dxvk3-engine-name-test.md)
- **Display colour.** The D3D9 HDR path uses a linear scene, separate interface brightness and HDR10 or scRGB output. Identify SDR and HDR modes under **Renderer & HDR**. The x64 native path synchronizes D3D9On12 and DXGI resources during HDR-to-SDR changes. [HDR guide](../../renderer/docs/experimental-hdr.md)
- **Native HDR UI.** The Windows refresh restores the two-texture, alpha-tested minimap tiles and the single-texture marker on both x86 and x64. The terrain fallback uses the minimap viewport, and the marker draws in one pass. [Minimap image and frame-time comparison](../investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)

## Model materials, terrain and shadows

- Model relief includes inferred normal maps, cavity, POM and displacement from the client's existing materials. Subdivision and material shading use range limits. Eligible model draws bypass material normal encoding beyond the cutoff and still draw the original colour and depth.
- On compatible single-sample DXVK command streams, eligible M2 draws write scene colour, materials and normals together. Other draws use replay. The x64 hybrid model-normal path has an opt-in switch. **Material detail** selects the compatible batching or material-capture path, and the profiler records why individual draws fall back. [Development guide](../development.md)
- Detailed directional shadows preserve small animated casters such as hands and weapons. The caster path reuses known vertex constants and tracked geometry. Terrain and grass hold their own depth and lighting coverage at model boundaries. Distant ridges participate in sun and moon shadow cascades.
- Supported local lamps cast point shadows. The held-light option adds shadows to supported equipment lights such as torches. Catalogued emitters follow visible fixtures and the world cache can retain rigid light casters outside the moving-character radius. [World-light catalog](../investigations/world-light-catalog.md) · [Equipment and spell lights](../../renderer/docs/equipment-lights.md)

## Lighting, skies and weather

- **GI and interiors.** Probe occlusion and bounce respect compatible terrain normals and indoor boundaries. Sheltered rooms retain baked light. The **GI influence**, **Baked lighting blend** and **Preserve baked room light on static props** settings control probe darkening and authored light. Grass and rigid scenery retain their own coverage. [Room lighting](../investigations/inn-rigid-m2-room-fill-20261127.md)
- **Local emission.** The installer generates an emission catalog from the client's archive order. Supported lanterns, equipment, mounts, spells, particles and ribbons can emit light. Placement updates match lamps to visible flames and limit spill across nearby geometry.
- **Sun, moon and sky.** The D3D9 paths add independent cloud transmission for both bodies, shifting cloud shadows, regional disc size and glow controls, and a **Forever** orbit option alongside the native **Default** orbit on supported x64 clients. Compatible skybox flashes can illuminate nearby geometry. Procedural sky clouds remain optional. [Celestial placement](../celestial-placement.md)
- **Fog and sun shafts.** Besides regional density, height, colour and illumination controls, depth-guided filtering keeps thin foliage and sky silhouettes visible. D3D9 reduces repeating blocks in sun and moon shafts and keeps native rain visible against fog. Volumetric fog integrations reuse completed atlas work. [D3D9 profiling](../dx9-profiling.md)
- **Weather on the lens.** D3D9 and the stock Vulkan release add refracting rain droplets and trails, snow buildup and snowmelt near supported heat sources, plus frost and windblown sand. The Vulkan layer considers overhead shelter and nearby fire when the local world cache is present. [Stock Vulkan weather and settings](../x64-vulkan-layer.md)

## Tideglass and additional x64 renderers

- **Tideglass 0.2.0 is shared by both releases.** The lepola beta already advertised Ultra water, underwater shading, shore foam, slime, magma and moving-ship reflections. This release's changes include x64 D3D9 integration, discovery of water and transport inputs in newer clients, and preserved distant reflections through large cave mouths. The current x64 proxy has verified Valgarde ferry reflections. The D3D9 package metadata records the same Tideglass vendor revision, f3632529, in both releases and different water-core binary checksums. [Upstream water changes](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) · [x64 transport test](../investigations/x64-transport-reflections-20261129.md)
- **Stock Vulkan.** The published layer has its own effect coverage, including screen-space contact AO, bloom, Horizon Haze and weather. It reads shared quality and renderer settings. Additional effect families are gated for evidence runs. The Vulkan installer sets `gxDxgiPresent=0` on newer stock clients so the layer and overlay are visible. [Vulkan setup and feature gates](../x64-vulkan-layer.md)
- **Source-linked Vulkan.** The build kit provides embedded Tideglass, native Vulkan atmosphere and weather, probe and directional lighting work, diagnostics and the shared settings panel. Vulkan liquid composition uses scene depth for water, slime and magma, and supports ship wakes and near transport reflections through its own rendering path. Generate shaders from your original client archives before running the built client. [Native Vulkan build and launch](../native-vulkan.md)
- **D3D11.** The separate ReShade add-on includes contact AO and bloom, world lighting and fog, actor and terrain shadow work, surface and liquid data, and its own HDR and material controls. It uses separate client-derived material and liquid data. With supported MSAA settings it can chain composition passes using fewer full-screen copies. Use the coverage table for supported effects and the live tests for scene and hardware limits. [D3D11 coverage and setup](../x64-d3d11.md)

## Settings, packaging and updates

- New D3D9 **Draw distance (yards)** controls preview the game default or 250 to 10,000 yards. The updated searchable settings panel groups related options and distinguishes preview, save and restart settings. Regional appearance and the two optional whole-world looks carry forward from the upstream beta. [Settings guide](../../renderer/docs/settings-menu.md)
- The Windows D3D9 installer selects a backend using the requested override, saved Northlight settings and matching files beside the game. It can reuse a compatible existing DXVK as `legacy` or recognise an installed DXVK 2 slot. Native or legacy installs skip adding bundled DXVK binaries. Process checks apply to the selected game folder.
- World-cache generation reuses shared models and builds maps in parallel. Updates retain edited looks and outdoor and instance cache choices. Source-aware emission and lighting data follow the currently installed archives. [World-cache build changes](../plans/world-cache-build-speed-20261127.md)
- Renderer DLLs and their matching external shader and resource bundles are verified together. New packages include publishing and rollback checks. The stand-alone Vulkan ZIP ships its installer and Python, updates the game CVar atomically and preserves the other `Config.wtf` settings.

## Performance, reliability and testing

- D3D9 reuses material textures, replay state, shadow targets, stencil resources and texture identity checks. Smaller cached water and distance resources, post-Present material preparation and query retirement reduce work on eligible paths. Settings and capture changes preserve resource ownership across device reset.
- The x64 DXVK command stream spreads newly visible local-light shadow cubes over multiple frames in eligible crowded scenes. Zero-weight temporal samples and repeated work in the fog atlas can be skipped. Native driver and shader capability determine which paths can be used.
- Live checks cover Ratchet with 128 NPCs, HDR10 at 2560 × 1440, full Quality and `StreamFrameSkip=0` on both Windows architectures and backends. On the first turn, native D3D9 reached 51.1 FPS on x86 and 41.5 FPS on x64. DXVK 3.2 reached 68.6 and 67.6 FPS respectively. The native x64 p95 frame time was 38.7 ms and the matching DXVK result was 17.6 ms. These are measurements of the fork's renderer on the same host, with separate image captures. [Ratchet run and conditions](../investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)
- The source tree adds hardware and synthetic tests, GPU profiling stages, a rotating gameplay benchmark, and safer replay capture and shader validation. Windows test setup resolves client-specific shader identities into the test output. The manual AO test compiles a coherent reference revision and compares captures on both native D3D9 and DXVK.

## Release sources and later work

The tags are on divergent histories. The common ancestor is `e19ffee6`. The released Windows D3D9 build has 1,244 commits reachable from its source that are absent from lepola's release history. The upstream release has 133 commits absent from that build's history. These counts describe Git history, including merged work and equivalent changes that may have distinct commit IDs.

| Download | Source recorded in packages.json |
| --- | --- |
| Windows D3D9 x86 and x64 | [59e91882](https://github.com/aphelion105/northlight/commit/59e918826ec91ca496651537de24e326cb0b6f4d) |
| Linux and macOS D3D9 | [c31d13ca](https://github.com/aphelion105/northlight/commit/c31d13ca523726bcd366b065adc48363d2b49b8d) |
| Stock Vulkan layer, D3D11 add-on and source-linked Vulkan build kit | [8c9a6047](https://github.com/aphelion105/northlight/commit/8c9a604712c24704544f1fbc3c88a2288201724d) |
| Stock Vulkan installer and archive layout | [59b7668f](https://github.com/aphelion105/northlight/commit/59b7668fb21c2b33145d60f023475f5573dcc998) |

The stock Vulkan layer's later world-name mask is on `main` at `dcde8ff9`. That change postdates the published layer DLL. The current installer refresh uses the earlier layer DLL. Photo Mode and the benchmark server are part of the project's internal test workflow.

- [Complete commit index in both directions](northlight-0.4.1-commit-index.md)
- [Detailed project changelog and dated updates](../changelog.md#041--tideglass-020-2026-11-29)
- [Archive checksums and source revisions](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)
