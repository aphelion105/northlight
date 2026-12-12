The Valgarde ferry casts a reflection as it crosses the harbour. Torchlight picks out the stone in a dark hallway. In a storm, rain bends the scene as it runs down the lens. **Northlight 0.4.1 + Tideglass 0.2.0** brings that lighting, weather and water to World of Warcraft 3.3.5a, now with a dedicated Windows x64 edition.

Updating from [lepola's 0.3.218 beta](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0)? The D3D9 installers keep your existing settings and saved looks. Choose the download that matches the WoW executable you use.

## December 12 rebuild

All seven downloads use [the same source revision](https://github.com/aphelion105/northlight/commit/5cde0c57fa0f5424228ca32a9f88c881f7bb8ac2). Download the package for your client again to get these fixes.

- **Weather on 64-bit clients.** Rain and snow on the lens now follow actual precipitation on supported D3D9, D3D11 and stock Vulkan clients. Clear weather stops lingering precipitation.
- **Fog and sky.** Adjust **Fog strength** by region on D3D9 and D3D11. Effects behind dense fog now blend into the scene correctly.
- **Shadows on stock Vulkan.** Set the game’s shadow quality to 0 to use Northlight directional shadows on supported clients. Local lights and GI remain experimental.
- **Travel on 32-bit Windows.** D3D9 recovers more reliably after a device reset and keeps shadows and indirect lighting during zone changes under memory pressure.
- **Entering the world.** Removed the Scene Warm-up add-on, its black screen and automatic camera turn. Shader warm-up still runs in the renderer. The Windows D3D9 and stock Vulkan installers remove unmodified copies from the earlier December 12 build. If you installed the Native Vulkan kit manually, disable Northlight Scene Warm-up in the AddOns menu.
- **Compatibility.** More x64 client builds are recognised. The settings heading now shows which renderer is active.

## What's new since 0.3.218

- **Take Tideglass to the 64-bit client.** The new Windows x64 D3D9 package brings Tideglass 0.2.0 to `WowClient64.exe`, including wakes and shore foam. The updated x64 water renderer restores reflections from moving ships. The same 64-bit client also has separate downloads for its Vulkan and D3D11 modes.
- **See more detail in the world.** Material relief adds depth to stone and models as you move past them. In supported scenes, lamps and spell effects light nearby surfaces, and character shadows keep the shapes of hands and weapons. Cloud cover softens sunlight and moonlight, while fog still shows through gaps in foliage.
- **Rain, snow, frost and sand on the lens.** On D3D9, D3D11 and stock Vulkan, raindrops refract the scene and merge into trails. Snow builds up and can melt near a fire on supported Vulkan scenes. Frost and windblown sand leave their own traces on the lens.
- **Readable action bars in HDR.** On D3D9, give the world and interface separate brightness levels in HDR10 or scRGB. The native Windows D3D9 renderer restores the HDR minimap terrain and marker. On x86 and x64, the interface keeps its own HDR brightness with Spell Layer and Name Mask disabled. Open the searchable settings menu with **Ctrl+Shift+F11** to preview a new draw distance or adjust your look.

[See what changed on each backend](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md) · [Browse every commit in the comparison](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md)

## Download and install

| Client | Download | Start the game |
| --- | --- | --- |
| Windows x86 D3D9 | [Windows](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip) | `Wow.exe` |
| Windows x64 D3D9 | [Windows x64](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows-x64.zip) | `WowClient64.exe -d3d` |
| Windows x64 Vulkan | [Windows x64 Vulkan](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Vulkan.zip) | `WowClient64.exe -vulkan` |
| Windows x64 D3D11 | [D3D11 add-on](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-D3D11.zip) | `WowClient64.exe -d3d11` with [ReShade add-on support](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md) |
| Wine or Proton | [Linux](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Linux.zip) | WoW under Wine or Proton |
| WoWSilicon on Apple Silicon | [macOS](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-macOS.zip) | WoWSilicon with its DXVK patch |

**Windows D3D9 and Vulkan.** Close WoW, extract the ZIP outside the game folder, and run **Install.cmd**. Select the folder containing `Wow.exe` or `WowClient64.exe`, then start the game as shown above.

**Linux and macOS.** From the extracted folder, run `bash install.sh` on Linux or open **Install Northlight.command** on macOS.

**Vulkan on Windows x64.** The installer sets `gxDxgiPresent` to `0` in `WTF/Config.wtf` so Northlight effects and the overlay are visible on recent clients. The rest of the game settings are preserved. [Vulkan setup](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client)

<details>
<summary>Renderer and installer details</summary>

- **Camera and client layouts.** The x64 D3D9 and stock Vulkan routes discover the camera, view stack and map at runtime on supported executables. The x64 D3D9 renderer now recognizes both Epoch patches, restoring the world context used for shadows, indirect light and fog.
- **Model and terrain work.** Compatible DXVK model draws combine material and normal capture. Distant models keep their base draw while material relief takes a shorter path. Grass keeps its own lighting and depth coverage.
- **Ambient light and interiors.** Probe GI blends with authored room lighting. Improved lamp placement and point-shadow coverage reduce light spilling from fixtures into adjoining rooms.
- **Sun, clouds and fog.** Regional controls extend the sun and moon appearance. Cloud cover affects direct light and shadows, and depth-guided fog handles gaps in foliage.
- **Water and liquid integration.** The x64 proxy restores ship inputs on newer clients, and large cave openings keep distant scenery in the water mirror. The source-linked Vulkan build uses scene depth in water, slime and magma composition.
- **Settings and updates.** The D3D9 settings panel adds search and draw-distance preview. Windows checks the selected game folder before installing; Vulkan updates a single presentation variable in the game config.
- **Caches and diagnostics.** Shared geometry, render state and map builds reduce repeated work. Release records link source revisions and SHA-256 checksums for each downloadable build.

</details>

## Changelog, benchmarks and checksums

- [Detailed project changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#041--tideglass-020-2026-11-29) · [Ratchet frame times and image comparison](https://github.com/aphelion105/northlight/blob/main/docs/investigations/ratchet-crowd-native-d3d9.md) · [Package checksums and source revisions](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)
- [Source-linked Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) · [Build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for testing, faster cache builds and the Wintergarde lantern fix.
