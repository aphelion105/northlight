## Windows release verification

The published x86 and x64 packages passed all 18 startup checks across native D3D9, DXVK 3.2 and DXVK 2.7.1. Both architectures loaded the intended backend and recognized valid, missing and damaged shader assets. Both production settings parsers verified all 138 effective Photo Mode settings against the full Quality preset with every frame rendered.

The 128-NPC Ratchet rerun on native D3D9 and DXVK 3.2 reached backend and resource loading on x86 and x64. Windows had no active display path. None of the four clients reached the camera sequence, so full effect and FPS parity remain unverified. [Test matrix and earlier camera measurements](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/investigations/ratchet-crowd-native-d3d9.md#windows-release-verification)

## Photo Mode on native D3D9 and DXVK, x86 and x64

The [Windows Photo Mode download](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-Photo-Mode.zip) includes the full Quality profile for native D3D9 and DXVK and both Windows launchers. It keeps Northlight directional, moving-caster and grass shadows and enhanced character materials, and renders every frame. The launcher can also be used with an existing custom setup.

If you used the earlier crowd profile, set `Preset=Quality` and `StreamFrameSkip=0` in `[Quality]`. Remove the old `ShadowProvider=0`, `ActorShadows=0` and `AutoBumpModels=0` overrides, then restart the client.

Previous Ratchet runs with 128 NPCs at 2560 × 1440 in HDR10 on a Ryzen 9 9950X3D and RTX 4090 measured the following left / right pan rates at full Quality. The larger-L3 run used the optional CPU placement. All of these measurements used the Quality default `StreamFrameSkip=1`. The updated Photo Mode profile uses `StreamFrameSkip=0`. The earlier 85–90 FPS native x64 figures used reduced shadows and materials.

| Client | Native D3D9, default placement | Native D3D9, larger L3 | DXVK, default placement | DXVK, larger L3 |
| --- | ---: | ---: | ---: | ---: |
| x64 | 38.8 / 48.2 FPS | 44.3 / 53.2 FPS | 62.4 / 61.5 FPS | 78.1 / 79.4 FPS |
| x86 | 43.5 / 45.9 FPS | 51.1 / 52.6 FPS | 59.5 / 57.3 FPS | 67.8 / 69.6 FPS |

The Tideglass installers retain the shared D3D9 water, material-cache and command-stream optimizations. [Benchmark conditions and frame times](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/investigations/ratchet-crowd-native-d3d9.md#camera-results)

The stock x64 Vulkan layer also recognizes clients that draw the world directly into the main pass. The D3D9 contact AO and bloom implementations are available for opt-in comparisons through the layer's evidence settings. [Vulkan layer guide](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/x64-vulkan-layer.md)

## Photo Mode camera panning on Windows x64, December 5

Use the **Windows-x64 Tideglass installer** for the x64 D3D9 client. If the Photo Mode profile uses native D3D9, set `Backend=dxvk` under `[Renderer]` in `northlight-renderer.ini` and restart the client. The bundled DXVK 3.2 backend supports HDR10.

The renderer now spreads the first shadow renders of newly visible lights across frames. In a 128-actor Ratchet pan at 1440p, Quality and HDR10 on an RTX 4090, left/right pan rates improved from 11.9/19.2 to 47.9/47.8 FPS compared with the previous native Photo Mode configuration. A newly visible light can gain its shadow a few frames later.

## Windows x64 Vulkan update, December 3

Choose the download that matches your executable.

| If you use | Download | How to start |
| --- | --- | --- |
| The stock 64-bit Vulkan client | `Northlight-0.4.1-Windows-x64-Vulkan.zip` | Extract beside `WowClient64.exe`, keep your `northlight/ao.ini` when updating, and launch `WowClient64.exe -vulkan`. |
| The source-linked Native Vulkan client | `Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip` | Use the supplied Northlight library, renderer assets and patch to build `WowClientNorthlight64.exe`. Generate the Vulkan shaders from your original 3.3.5a archives. |
| D3D9 on Windows, Linux or macOS | The Tideglass installer for your platform | Follow the platform instructions under **Install or update** below. |

On the stock Vulkan client, raindrops refract the scene and merge into trails. Snow responds to shelter and nearby fire when the local world cache is available. Frost and windblown sand build up on the lens. Sand also works on render targets that only allow drawing. The layer adds configurable Horizon Haze, contact shadows and optional regional atmosphere. For modified archives, generate a matching stock shader pack. [Stock Vulkan setup](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/x64-vulkan-layer.md)

Native Vulkan links Northlight directly into the x64 client. The build kit targets wowdecomp `dc9d0a5`. The guide lists the compiler, client data and shader steps. Both Vulkan backends rendered Ratchet Harbour at 1280 × 720 in SDR on an RTX 4090 with Horizon Haze at 100. [Native Vulkan guide](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/native-vulkan.md)

The refreshed D3D9 installers include the rain, snow, frost and sand lens effects and optional shadows from lights held by characters. The x64 D3D11 development add-on is available from source. [D3D11 guide](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/x64-d3d11.md)

## D3D9 model rendering and detailed shadows, December 1

Model materials beyond the configured distance now skip the normal-map lookup and normal encoding. The game still draws the model's color and depth. When the material and color are drawn together, Northlight reads the render targets, viewport and sampler settings in batches. All 16 GPU comparisons of the material output matched bit for bit across the two D3D9 architectures, two storage formats and four distance cases.

The model-normal pass compares only the shader constants each draw uses. In the 128-character x86 crowd test, checking animated bone poses took 0.189 ms per frame, down from 0.420 ms at the same check volume. Detailed character shadows now include small animated sections such as hands and weapons.

In four x64 background runs at 4K HDR, the median GPU time for GameScene went from 20.92 to 20.41 ms with material fusion active. On x86 with the bundled DXVK 3.2 backend, the same interval went from 23.11 to 23.65 ms in four runs with material fusion active. Sampled x86 frames contained 179 to 725 combined model draws. The 95th-percentile interval between presented frames went from 52.24 to 53.88 ms on x86 and from 31.43 to 33.85 ms on x64. The x86 DXVK 2.7.1 route used separate material draws and gave opposite timing changes in the two run orders. These runs measured the game in the background. Foreground FPS is unmeasured. [Renderer profile](https://github.com/aphelion105/northlight/blob/7e7fa6bbb42ac28a6b9a5c72c1ceb1ac60e1af8c/docs/performance-profile-20261201.md)

The Windows x86 package passed the character menu and Dalaran crowd route on both bundled DXVK versions. Native D3D9 on the test adapter reported no RESZ support. The four installer archives passed package verification, and the separate Windows x64 Vulkan archive passed the package layout and binary checks. The December 1 manifest listed SHA-256 checksums for those five archives.

## Windows x64 camera update, December 1

Northlight finds the camera and view stack at startup. It follows the client's map filename string and the values copied by its camera and graphics accessors. Three x64 executables passed the offline test, including builds with different camera-field locations. Camera-dependent effects turn off if the layout is ambiguous.

In a live Dalaran test on the November 30 client, D3D9 tracked a camera turn and rendered the scene correctly. The stock Vulkan layer also read the camera. The Vulkan scene showed distorted geometry on this installation, including a control run with the Northlight layer disabled.

For D3D9, use the Windows-x64 Tideglass installer and start `WowClient64.exe -d3d`. For the stock Vulkan layer, **Northlight-0.4.1-Windows-x64-Vulkan.zip** contains the loader and the `northlight` folder for `WowClient64.exe -vulkan`.

## What's new in 0.4.1

- **Northlight on Windows x64.** The supported 64-bit WoW 3.3.5a client now gets Northlight lighting and Tideglass 0.2.0 water, including reflections, boat wakes and shore foam. Classic 32-bit WoW keeps its own package. Tideglass reflections on supported clients include nearby moving transports such as the Valgarde ferry.
- **Materials with depth.** Bump mapping catches light on small ridges. Parallax occlusion mapping (POM) gives stone joints depth when viewed from an angle. Displacement raises the stones themselves. All three work from textures already in your client. On compatible single-sample x86 and x64 DXVK CommandStream M2 draws, Northlight captures scene color, material data, and model normals together. Other eligible draws use replay for normals. Normal capture reuses tracked geometry and vertex constants. Set `NORTHLIGHT_X64_M2_NORMAL_MRT=1` to enable hybrid normal capture on x64.
- **Automatic draw batching on DXVK.** On compatible CommandStream paths, turning **Material detail** off enables GameScene instancing. Turning it on allows material MRT on compatible M2 draws. The change takes effect at the next frame boundary. Compatible batches reuse the Effect Coverage shader and render targets, and profiling reports why draws were submitted individually.
- **Dynamic lanterns and spell lights.** The hanging lantern in the Wintergarde inn now casts light from its flame. Enchanted weapons and mounts can light the ground as they move. Supported spell particles and ribbons throw colour onto nearby walls and fog, and the light goes out with the effect.
- **An emission layer built from your client.** The installer reads models and textures from your MPQs in load order and generates `northlight-emission.bin`. That tells Northlight which effects in your installation can emit light, including eligible replacements in custom asset packs. A separate index keeps world lamps from lighting the same spot twice. [Equipment and spell lighting](https://github.com/aphelion105/northlight/blob/8623f36e/renderer/docs/equipment-lights.md)
- **Indoor lighting and contact shadows.** **GI influence** now scales probe occlusion on indoor surfaces that accept probe darkening. **Baked lighting blend** and **Preserve baked room light on static props** have clearer descriptions in the settings menu. Choose SSAO, HDAO, HBAO+, GTAO or ASSAO for contact shadows and tune quality, strength and radius live.
- **HDR on Windows.** Bright spells can flare above the white of the scene while your action bars stay easy to read. World and interface brightness have separate controls. The HDR moon keeps its surface detail and fades behind clouds. [HDR setup](https://github.com/aphelion105/northlight/blob/8623f36e/renderer/docs/experimental-hdr.md)
- **Draw distance slider.** On supported x86 and x64 D3D9 clients, open **Renderer → Draw distance (yards)**. Choose **Game default** or set the view from **250 to 10,000 yards** in 250-yard steps. Release the slider to preview the distance in game, then press **Save** to keep it. If you enabled the old checkbox, the slider starts at 10,000 yards.
- **Revamped settings menu.** Press **Ctrl+Shift+F11** to open the grouped menu. Search by name or INI key, preview lighting changes in game, and save a regional look to share. **Vibrant** and **Atmospheric** give you two starting points. The renderer handles preview, save, and restart changes separately. [Settings guide](https://github.com/aphelion105/northlight/blob/8623f36e/renderer/docs/settings-menu.md)
- **Faster shadows and first installs.** The renderer refactor cut GPU time from **0.310 to 0.099 ms** in a point-shadow test. Building the first world cache for all four continents took **8.9 minutes, down from 24**, on a machine with 16 logical processors. GPU diagnostics report the main, unlit, and room composition intervals alongside the existing total. The renderer builds as C++23 and includes fixes for capture locks and Direct3D resource cleanup. [Shadow test](https://github.com/aphelion105/northlight/blob/8623f36e/docs/release-0.3.218.14.md) · [Installer test](https://github.com/aphelion105/northlight/pull/39)
- **Optional procedural sky clouds.** In **Sun & moon**, enable **Show procedural sky clouds** to display the added cloud layer. It is off by default. Native skybox clouds and their shadows remain active.
- **Sky, weather and water.** Clouds cast moving shadows in sunlight and moonlight. Outland and Northrend gain layered fog, auroras colour the ground, and water reflects lit interiors through cave mouths. On supported AMD64 clients, the world clock drives atmospheric lighting with the native sky visible. On standalone x64 Direct3D 9 clients with only the world clock, **Default** follows the native sun and moon trajectories. **Forever** uses the imported trajectories and animated disc sizes, alongside regional sky colors. **Disc size** is a regional multiplier with live preview. Fog integration and temporal filtering share a half-resolution depth grid, and GI probes interpolate normals across compatible terrain slopes. D3D9 keeps fog and solar glare composited when the view contains only sky. Thin gaps between branches pick fog from nearby sky samples, and HDR preserves the original brightness along silhouettes against clear sky. On standalone x64 clients that only supply the world clock, cloud transmission is measured around the solar disc and the fog glow is kept below the old peak as the sun enters the view. Standalone x64 D3D9 applies regional disc tint, brightness and glow to recognized sun and moon billboards. The replacement uses world depth and cloud transmission. Imported atmospheric fog follows the regional density, height and glow controls. Thin foliage retains fog coverage even when the half-resolution grid misses individual branches. The D3D9 renderer also replaces the solar disc in the Tirisfal HD skybox, which could otherwise remain visible alongside the Forever sun. On x86 and x64 D3D9, **Glow tint** and **Glow tint mix** apply to visible halos, including with Forever sky colors. At twilight each source tints the fog from the original layer colors. Volumetric fog integrates and combines adjacent depth slices in one pass, reducing the atlas scan from seven draws to six. On x86 and x64 D3D9, adjacent shadow texels and coverage sampled along the view ray reduce repeating blocks in sun and moon shafts. Native rain streaks remain visible against fogged scenery and sky on x86 and x64 D3D9. The compositor blends the streaks with the fogged background according to their coverage. Diffuse sky light still fills the imported fog beneath dense clouds.

## Validation update (2026-11-30)

The five previously failing celestial regression tests now pass against main. The fixtures follow the current disc appearance arguments, coherent lighting proof, and horizon-lobe calculation. The GPU fog replay supplies both full and half-resolution depth-grid dimensions and again detects shadowed shafts. Haze checks current source-matched shader bytecode integrity. These failures came from outdated test fixtures and assertions.

The merged Vulkan layer also preserves unrelated package files, owns effect resources per device, and leaves frames without depth input intact when Contact AO is selected. The standard platform archives use the D3D9 renderer.

All four platform archives were rebuilt and passed package verification. GPU validation uses synthetic replay on RTX 4090. The November 30 verification covered synthetic replay. The December 1 gameplay checks are described above.

## Install or update

For a D3D9 installer, close WoW and extract the ZIP for your platform from **Assets**. Use **Windows** for classic 32-bit WoW, **Windows-x64** for the supported `WowClient64.exe`, **Linux** for Wine or Proton, or **macOS** for DXVK-patched WoWSilicon on Apple Silicon.

Run the installer from outside the game folder. Updates keep your settings and presets. On Windows x64, start the game with `WowClient64.exe -d3d`. Windows and Linux use **DXVK 3.2** by default. [Platform guides](https://github.com/aphelion105/northlight/tree/v0.4.1/renderer) · [All changes since 0.3.218.17](https://github.com/aphelion105/northlight/compare/v0.3.218.17...v0.4.1)

For the December 3 refresh, `packages.json` lists the SHA-256, byte size and source revision for the four installers, the stock Vulkan layer and the Native Vulkan build kit. [Full changelog](https://github.com/aphelion105/northlight/blob/v0.4.1/docs/changelog.md) · [Changes since the December 1 build](https://github.com/aphelion105/northlight/compare/7e7fa6bbb42ac28a6b9a5c72c1ceb1ac60e1af8c...v0.4.1)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for testing, faster cache builds and the Wintergarde lantern fix.
