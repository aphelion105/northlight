# Northlight 0.4.1 compared with lepola's 0.3.218 beta

**Upgrading from this fork's 0.3.218.17?** See [what changed in 0.4.1](../changelog.md#what-changed-since-0321817) and the [December 30 release notes](release-0.4.1.md). This page compares a different release, the **lepola beta**, with the December 25 build of this fork.

**December 30 update.** [The release index](northlight-0.4.1-commit-index.md) covers the 236 later commits in 0.4.1, including moving shorelines on all five renderers and optional VBAO on D3D11 and the stock Vulkan layer. Cloud shadows and low fog have separate controls. The old procedural cloud switch described below no longer applies to D3D9, D3D11 or the stock Vulkan layer. See [current renderer support](../effect-parity.md).

**December 25, 2026 snapshot.** This comparison covers all seven 0.4.1 archives built from [`22a33717`](https://github.com/aphelion105/northlight/commit/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b). The baseline is [lepola's Northlight 0.3.218 + Tideglass 0.2.0 beta](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0), published on November 27, 2026. See the [0.4.1 release notes](release-0.4.1.md) for later updates under the same tag.

The December 25 packages add [rain puddles, shoreline ripples and underwater lighting](../changelog.md#rain-puddles-and-underwater-lighting-2026-12-25). The December 24 packages include [Dalaran shadows, moving water and x86 memory changes](../changelog.md#dalaran-shadows-and-moving-water-2026-12-24). The earlier December 24 update covers [Dalaran lighting, water and lamp shadows](../changelog.md#dalaran-lighting-water-and-shadow-updates-2026-12-24). The December 22 packages include [ghost, shadow and x64 fixes](../changelog.md#ghosts-and-lighting-2026-12-22). Earlier updates cover [weather and Vulkan compatibility](../changelog.md#weather-and-vulkan-compatibility-2026-12-21), [first launch and settings](../changelog.md#first-launch-and-settings-2026-12-21), [crowds and capture stability](../changelog.md#crowds-and-capture-stability-2026-12-21) and [client optimizations and Vulkan fog](../changelog.md#client-optimizations-and-vulkan-fog-2026-12-20).

## December 20 highlights

* On the original 32-bit Windows client, [PR #114](https://github.com/aphelion105/northlight/pull/114) adds optional model and particle acceleration. The default remains `standard`. In Dalaran with 128 equipped NPCs and DXVK 3.2 at 4K Quality, the test PC averaged 47.58 FPS in standard mode and 56.81 FPS in accelerated mode.
* The stock x64 client catalog includes `v0.9.1-fd0cb299`. On stock Vulkan, spell effects use regional fog when there is no imported profile. Lamp fog follows the configured local light limit. With fog parity enabled, the layer uses the imported atmospheric profile and reuses fog samples across frames.
* Tideglass now accepts terrain cells that set the shadow flag but have no shadow data. Incomplete shadow records still go through validation.

## December 19 highlights

* **Ambient occlusion and indoor lighting.** The five AO methods avoid redundant depth work. Lamps outside the view cost less to process, and the renderer reuses samples when combining indoor lighting with fog. Directional shadows keep the same filter radius and resolution. [Lighting and shadow changes](../changelog.md#ambient-occlusion-indoor-lighting-and-soft-shadows-2026-12-19)
* **Local shadows.** All four rendering paths share faster shadow filtering and visibility tests. Both D3D9 clients can skip copying and drawing unchanged parts of a lamp’s shadow map. D3D11 keeps shadows when lamps change order. [Shadow performance](../changelog.md#faster-local-shadows-and-a-vulkan-camera-fix-2026-12-19)
* **Stock Vulkan.** Matching the camera that drew the scene prevents dark flashes on floors and black patches near wall torches during movement. [Camera fix](https://github.com/aphelion105/northlight/commit/2aa6d65a1a61a56617103ced56c84f09ba335f9b)

## December 18 highlights

* **Street lamps.** Moving the camera no longer makes a static street lamp block its own light in Stormwind. The four rendering paths share the glass check. A separate x86 D3D9 QA helper can save the last 15 seconds of a scene for replay while the game stays open. [Lamp fix and optional recording](https://github.com/aphelion105/northlight/pull/97)
* **Stock Vulkan effects.** The layer applies world effects once per frame before the interface. Skybox clouds stay out of water and effect masks, keeping the moon visible over Dalaran. [Vulkan change](https://github.com/aphelion105/northlight/commit/95b45033d639e6e463a226440f79939ac07cb8ee)
* **Clear skies and snow.** Clouds stay visible above the mountain haze. Gaps in terrain data no longer punch holes in the sky over Ironforge. The lighting on the snow ramp no longer changes abruptly at triangle boundaries. [Shared shader functions](https://github.com/aphelion105/northlight/pull/95)
* **Moon and shadow stability.** The stock Vulkan layer suppresses a second moon with Forever skies and reuses lamp and distant shadow data in Dalaran. D3D9 also retains recently visible lamp shadows during short camera turns.

* **Local lighting and shadows.** The new build keeps lantern frames casting shadows while reducing self-shadowing through glass. It also stabilizes moving weapon and spell lights and skips some work hidden by scenery. [Rendering changes](https://github.com/aphelion105/northlight/pull/91)
* **Cache upgrade.** Run the new installer for a one-time rebuild, including your selected dungeons and raids. D3D11 and Native Vulkan each include an installer that refreshes the cache as part of the update. [Upgrade instructions](release-0.4.1.md#choose-your-download)

## December 17 highlights

* **Windows Direct3D 9.** The NVIDIA window colour workaround now covers DXVK 2.7.1 as well as DXVK 3. Native D3D9 restores particle lighting when only part of a buffer is available. The release check also covers direct INTZ depth at 1× on drivers without RESZ. [Display and compatibility](../changelog.md#windows-hdr-native-direct3d-9-and-vulkan-skies-2026-12-17)
* **Sunlight and moving lights.** Solid objects block solar glare across D3D9, D3D11 and both Vulkan integrations. Equipment and particle lights stay steadier as you turn the camera. [Solar glare tests](https://github.com/aphelion105/northlight/pull/90)
* **Water fog.** Tideglass applies the same distance fog as the surrounding terrain when game fog is enabled. [Moving lights and water tests](https://github.com/aphelion105/northlight/pull/89)
* **Stock x64 Vulkan.** The experimental sky adds cloud shadows, separate sun and moon shadows at twilight, lightning on terrain and aurora colour in indirect light. [Settings and requirements](../changelog.md#experimental-sky-lighting-on-stock-x64-vulkan)

## Water update

* **Rain puddles.** Wet ground now reflects visible scenery on both D3D9 clients. The x64 proxy shares liquid data and contact tracking with the other x64 renderers. The Vulkan layer adds storm shading and underwater reflections of scenery and ships behind the Tideglass feature gate.

* **Water tiles.** The December 18 D3D9 fix keeps the original liquid surface out of foreground restoration. Tideglass now covers adjacent tiles consistently, including distant water in fog.

* **Shoreline effects.** Spell shields, loot sparkles, fishing pool rings and translucent fins remain visible over water. Distant scenery fades out of reflections with the game’s fog. [Rendering changes and test coverage](https://github.com/aphelion105/northlight/pull/88)

## December 16 highlights

* **Crowd rendering.** Direct3D 9 reuses matching model state, Direct3D 11 groups character shadows across lights and Vulkan reuses shadow geometry. The [Dalaran comparison](../investigations/dalaran-crowd128-20261214.md) measures individual changes on the original Windows client.
* **City shadows.** Shop signs and other fixed objects placed by the server can keep casting sun shadows outside the camera view. The DXVK 3.2 update prevents a reused shadow map from showing the previous lamp’s shadow.
* **Compatibility.** The x64 D3D9 and Vulkan downloads include an updated client catalogue. [Ten Windows configurations](https://github.com/aphelion105/northlight/pull/87) completed both the ten-stop route and the separate Dalaran test with 128 NPCs at 4K Quality.

## December 14 highlights

* **Original Windows client.** The harbour surface, the underwater view and scenery reflections now render on the tested 4,096-slot D3D9 device. Northlight also cuts repeated shader changes, batches interface uploads and processes four rain positions at once.
* **4K Quality.** The [December 14 Windows package](../investigations/native-d3d9-vulkan-gi-20261214.md) delivered 169.12 gameplay FPS in a ten-stop native x86 D3D9 run. In this run, 32-bit memory protection paused Tideglass in Elwynn and kept it paused through the return to Ratchet. We did not benchmark the lepola beta in this comparison.
* **Stock x64 Vulkan.** Turning the camera in Stormwind no longer causes outdoor fog and static sun shadows to disappear together. The experimental lighting path now takes nearby actors into account for bounced light and fixes a crash when several lamps build shadows at once.

## December 13 highlights

| What to try | Where to find it |
| --- | --- |
| Search, pin and compare settings | Open **Index** with **Ctrl+Shift+F11** on D3D9 and Vulkan, or the **Northlight** tab in ReShade for D3D11. The standalone panel supports live comparison. [Settings guide](../../renderer/docs/settings-menu.md) |
| Mountains at twilight | Enable the **Forever** sky and **World Fog** on a supported renderer. The lower sky colours reach the distant terrain while the stars retain their original colour. |
| Weather in motion | Running drops, loose crystals and windblown sand follow camera movement. Turn off **React to camera movement** under **Weather** to keep wind and natural settling. |
| Softer highlights | **Wide soft bloom** smooths bright edges on diagonal surfaces. Stock Vulkan also offers wide bloom in SDR. |

[Settings and first launch](../changelog.md#package-refresh-2026-12-13) · [Download guide](release-0.4.1.md#choose-your-download)

## What is in the downloads

| Route | lepola 0.3.218 beta | aphelion105 0.4.1 |
| --- | --- | --- |
| Windows x86 D3D9 | The single Windows download installs a 32-bit D3D9 proxy | Separate x86 ZIP with the refreshed renderer and backend detection |
| Windows x64 D3D9 | The Windows download ships the x86 game proxy | Separate AMD64 proxy, matching Tideglass core, backends and installer for `WowClient64.exe -d3d` |
| Linux and macOS | D3D9 proxy packages for Wine or Proton and WoWSilicon | Updated packages for the same routes. Linux bundles DXVK 3.2 and 2.7.1. WoWSilicon supplies the macOS DXVK runtime |
| Stock Windows x64 Vulkan | — | Standalone Vulkan layer and loader stub, plus `Install.cmd` with embedded Python |
| Stock Windows x64 D3D11 | — | ReShade add-on for `WowClient64.exe -d3d11` |
| Source-linked x64 Vulkan | — | Build kit for `WowClientNorthlight64.exe` with the Northlight static library, resource bundle and patches for wowdecomp `dc9d0a5` |

Compared here are three ZIPs in the lepola beta and seven ZIPs in 0.4.1. The Windows, Linux and macOS D3D9 downloads include Tideglass. The stock Vulkan layer, D3D11 add-on and source-linked build kit have their own capabilities and setup. See the [D3D11](../x64-d3d11.md), [stock Vulkan](../x64-vulkan-layer.md) and [source-linked Vulkan](../native-vulkan.md) guides.

## D3D9 compatibility, HDR and presentation

- **AMD64 support.** The Windows x64 proxy supports the 64-bit client's D3D9 renderer with matching binaries for Tideglass, DXVK 3.2 and DXVK 2.7.1. It discovers the camera, view stack and map through code signatures, including client builds with reordered camera fields. Ambiguous layouts leave camera-dependent effects off. [Camera and runtime details](../architecture.md)
- **D3D9 backends.** Windows and Linux packages move from bundled DXVK 3.1.1 to 3.2 and retain 2.7.1 as the alternative. The refreshed Windows installers also support classic native D3D9. NVIDIA window colour handling for DXVK 3.2 is enabled on fresh Windows installs. [DXVK 3.2 migration](../plans/dxvk-3.2-migration-plan-20261128.md) · [NVIDIA setup](../../renderer/docs/dxvk3-engine-name-test.md)
- **Display colour.** The D3D9 HDR path uses a linear scene, separate interface brightness and HDR10 or scRGB output. Identify SDR and HDR modes under **Display & engine**. The x64 native path synchronizes D3D9On12 and DXGI resources during HDR-to-SDR changes. [HDR guide](../../renderer/docs/experimental-hdr.md)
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
- **Fog and sun shafts.** A regional **Fog strength** slider scales density on D3D9 and D3D11. Besides regional density, height, colour and illumination controls, depth-guided filtering keeps thin foliage and sky silhouettes visible. D3D9 reduces repeating blocks in sun and moon shafts and keeps native rain visible against fog. Volumetric fog integrations reuse completed atlas work. [D3D9 profiling](../dx9-profiling.md)
- **Lens weather on x64.** D3D9, D3D11 and stock Vulkan read live precipitation from supported clients and use draw detection as a fallback. The source-linked client gets weather from the engine.
- **World rain.** Rain stays visible over water and scenery while textures load on D3D9, D3D11, source-linked Vulkan and stock Vulkan. D3D9 restores rain only where the liquid composite replaces the scene. The stock layer reuses the scene snapshot for lens weather. ([`8a097737`](https://github.com/aphelion105/northlight/commit/8a097737a604d81654047c9bbdc59f5fd3110110))
- **Weather on the lens.** D3D9 and the stock Vulkan release add refracting rain droplets and trails, snow buildup and snowmelt near supported heat sources, plus frost and windblown sand. The Vulkan layer considers overhead shelter and nearby fire when the local world cache is present. [Stock Vulkan weather and settings](../x64-vulkan-layer.md)

## Tideglass and additional x64 renderers

- **Tideglass 0.2.0 is shared by both releases.** The lepola beta already advertised Ultra water, underwater shading, shore foam, slime, magma and moving-ship reflections. This release's changes include x64 D3D9 integration, discovery of water and transport inputs in newer clients, and preserved distant reflections through large cave mouths. The current x64 proxy has verified Valgarde ferry reflections. The D3D9 package metadata records the same Tideglass vendor revision, f3632529, in both releases and different water-core binary checksums. [Upstream water changes](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) · [x64 transport test](../investigations/x64-transport-reflections-20261129.md)
- **Stock Vulkan.** The published layer has its own effect coverage, including D3D9-matched contact AO and bloom with world-name protection, Horizon Haze and weather. It reads shared quality and renderer settings. Directional shadows cover terrain, rigid models and animated characters when the game’s shadow quality is 0. The layer filters the client’s blob shadow decal. The December 25 build supports equipment lights, local shadows and near and distant GI probes without the evidence switch. Tideglass still requires `NORTHLIGHT_VKLAYER_EVIDENCE=Tideglass`. The Vulkan installer sets `gxDxgiPresent=0` on newer stock clients so the layer and overlay are visible. [Vulkan setup and feature gates](../x64-vulkan-layer.md)
- **Source-linked Vulkan.** The build kit provides embedded Tideglass, native Vulkan atmosphere and weather, probe and directional lighting work, diagnostics and the shared settings panel. Vulkan liquid composition uses scene depth for water, slime and magma, and supports ship wakes and near transport reflections through its own rendering path. Generate shaders from your original client archives before running the built client. [Native Vulkan build and launch](../native-vulkan.md)
- **D3D11.** The separate ReShade add-on includes contact AO and bloom, world lighting and fog, actor and terrain shadow work, surface and liquid data, and its own HDR and material controls. It uses separate client-derived material and liquid data. With supported MSAA settings it can chain composition passes using fewer full-screen copies. Use the coverage table for supported effects and the live tests for scene and hardware limits. [D3D11 coverage and setup](../x64-d3d11.md)

## Settings, packaging and updates

- New D3D9 **Draw distance (yards)** controls preview the game default or 250 to 10,000 yards. The updated searchable settings panel groups related options and distinguishes preview, save and restart settings. Regional appearance and the two optional whole-world looks carry forward from the upstream beta. [Settings guide](../../renderer/docs/settings-menu.md)
- The Windows D3D9 installer selects a backend using the requested override, saved Northlight settings and matching files beside the game. It can reuse a compatible existing DXVK as `legacy` or recognise an installed DXVK 2 slot. Native or legacy installs skip adding bundled DXVK binaries. Process checks apply to the selected game folder.
- World-cache generation reuses shared models and builds maps in parallel. Updates retain edited looks and outdoor and instance cache choices. Source-aware emission and lighting data follow the currently installed archives. [World-cache build changes](../plans/world-cache-build-speed-20261127.md)
- Renderer DLLs and their matching external shader and resource bundles are verified together. New packages include publishing and rollback checks. The stand-alone Vulkan ZIP ships its installer and Python, updates the game CVar atomically and preserves the other `Config.wtf` settings.

## Performance, reliability and testing

- **D3D9 recovery.** On x86, geometry and shadow resources survive memory pressure and device resets more reliably during repeated zone changes. [Multi-map stress route](../stress-route.md)
- D3D9 reuses material textures, replay state, shadow targets, stencil resources and texture identity checks. Smaller cached water and distance resources, post-Present material preparation and query retirement reduce work on eligible paths. Settings and capture changes preserve resource ownership across device reset.
- The x64 DXVK command stream spreads newly visible local-light shadow cubes over multiple frames in eligible crowded scenes. Zero-weight temporal samples and repeated work in the fog atlas can be skipped. Native driver and shader capability determine which paths can be used.
- Live checks cover Ratchet with 128 NPCs, HDR10 at 2560 × 1440, full Quality and `StreamFrameSkip=0` on both Windows architectures and backends. On the first turn, native D3D9 reached 51.1 FPS on x86 and 41.5 FPS on x64. DXVK 3.2 reached 68.6 and 67.6 FPS respectively. The native x64 p95 frame time was 38.7 ms and the matching DXVK result was 17.6 ms. These are measurements of the fork's renderer on the same host, with separate image captures. [Ratchet run and conditions](../investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)
- The [December 13 comparison](../investigations/draw-capture-20261213.md#integration-with-the-shared-effect-helpers) measured 584.6 µs per lighting upload for the control and 176.5 µs for the candidate in x86 DXVK gameplay windows. D3D9, D3D11 and stock Vulkan share the incremental upload logic. Native Vulkan reuses identical radiance images. The separate [optional instancing experiment](../investigations/gamescene-instancing-20261213.md) did not establish a consistent FPS gain.
- The source tree adds hardware and synthetic tests, GPU profiling stages, a rotating gameplay benchmark, and safer replay capture and shader validation. Windows test setup resolves client-specific shader identities into the test output. The manual AO test compiles a coherent reference revision and compares captures on both native D3D9 and DXVK.

## Release sources and commit counts

The two release trees share a common ancestor, [`e19ffee6`](https://github.com/aphelion105/northlight/commit/e19ffee601acbad2b991917109bcb6d8b2f7d5ca). The December 25 build of 0.4.1 includes 1,715 commits absent from the lepola beta, and the beta includes 133 commits absent from that build. Across all releases published through December 25 the counts are 1,715 and 140, including the seven commits exclusive to lepola's 0.3.189 prerelease. These counts use Git commit IDs and include merged work.

| Published downloads | Northlight revision |
| --- | --- |
| aphelion105 0.4.1, all seven December 25 archives including the Vulkan installer | [`22a33717`](https://github.com/aphelion105/northlight/tree/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b) |
| lepola 0.3.218 + Tideglass 0.2.0 beta, Windows, Linux and macOS | [`6d69aef5`](https://github.com/lepola/northlight/commit/6d69aef57f87516dca806f4459b865f21861e611), the [published release tag](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0) |

Photo Mode and the benchmark server are internal development tools.

- [Complete commit index in both directions](northlight-0.4.1-commit-index.md)
- [Changes since the fork’s 0.3.218.17 release](../changelog.md#041--tideglass-020-2026-11-29)
- [Latest 0.4.1 archive checksums and source revisions](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)
