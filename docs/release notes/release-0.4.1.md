Northlight 0.4.1 follows [lepola’s 0.3.218 + Tideglass 0.2.0 beta](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0). The Windows release adds three x64 player routes and a source-linked Vulkan build kit. Tideglass is version 0.2.0 in both releases.

[Full comparison by feature](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md) · [Complete commit index](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md)

## Download and install

| Client | Download | Start the game |
| --- | --- | --- |
| Windows x86 D3D9 | [Windows](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip) | `Wow.exe` |
| Windows x64 D3D9 | [Windows x64](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows-x64.zip) | `WowClient64.exe -d3d` |
| Windows x64 Vulkan | [Windows x64 Vulkan](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Vulkan.zip) | `WowClient64.exe -vulkan` |
| Windows x64 D3D11 | [D3D11 add-on](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-D3D11.zip) | `WowClient64.exe -d3d11` with [ReShade add-on support](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md) |
| Wine or Proton | [Linux](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Linux.zip) | WoW under Wine or Proton |
| WoWSilicon on Apple Silicon | [macOS](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-macOS.zip) | WoWSilicon with its DXVK patch |

1. Close WoW and unpack the ZIP outside the game folder.
2. On Windows D3D9 or Vulkan, run **Install.cmd** and select the folder containing the game executable.
3. Start the game as shown above.

On Linux, run `bash install.sh`. On macOS, open `Install Northlight.command`.

**Vulkan on Windows x64.** The installer sets `gxDxgiPresent` to `0` in `WTF/Config.wtf` so Northlight effects and the overlay are visible on recent clients. The rest of the game settings are preserved. [Vulkan setup](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client)

## Changes since lepola 0.3.218

- **Windows x64.** New D3D9, stock Vulkan and D3D11 downloads for `WowClient64.exe`. The x64 D3D9 package includes Tideglass. The source-linked Vulkan build kit targets a pinned wowdecomp revision.
- **D3D9 rendering and HDR.** Model bump, parallax and displacement add depth. Detailed character shadows retain hands and weapons. HDR separates scene and interface brightness and offers HDR10 and scRGB. The Windows native HDR path restores the minimap.
- **Lighting and weather.** Updated interior GI, terrain and grass coverage, lanterns and spell lights. Sun and moon gain independent cloud transmission, regional glow and better fog coverage around foliage. D3D9 and stock Vulkan add weather on the lens.
- **Tideglass integration.** The x64 D3D9 path recognizes current liquid and ship inputs. Valgarde ferry reflections and distant scenery through cave mouths have dedicated fixes.
- **Installation and settings.** Windows and Linux bundle DXVK 3.2 alongside 2.7.1. Windows detects a compatible existing D3D9 backend. The Vulkan ZIP configures DXGI presentation automatically. The D3D9 settings panel adds searchable controls and a live draw-distance slider.
- **Performance and stability.** Compatible draws share model capture, replay state and GPU resources. The Ratchet tests show the remaining native D3D9 frame-time gap to DXVK. [Benchmark details](https://github.com/aphelion105/northlight/blob/main/docs/investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)

<details>
<summary>More changes by subsystem</summary>

- **Camera and client layouts.** The x64 D3D9 and stock Vulkan routes discover the camera, view stack and map at runtime on supported executables.
- **Model and terrain work.** Compatible DXVK model draws combine material and normal capture. Distant models keep their base draw while material relief takes a shorter path. Grass keeps its own lighting and depth coverage.
- **Ambient light and interiors.** Probe GI blends with authored room lighting. Improved lamp placement and point-shadow coverage reduce light spilling from fixtures into adjoining rooms.
- **Sun, clouds and fog.** Regional controls extend the sun and moon appearance. Cloud cover affects direct light and shadows, and depth-guided fog handles gaps in foliage.
- **Water and liquid integration.** The x64 proxy restores ship inputs on newer clients, and large cave openings keep distant scenery in the water mirror. The source-linked Vulkan build uses scene depth in water, slime and magma composition.
- **Settings and updates.** The D3D9 settings panel adds search and draw-distance preview. Windows checks the selected game folder before installing; Vulkan updates a single presentation variable in the game config.
- **Caches and diagnostics.** Shared geometry, render state and map builds reduce repeated work. Release records link source revisions and SHA-256 checksums for each downloadable build.

</details>

## Details

- [Detailed project changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#041--tideglass-020-2026-11-29) · [Ratchet frame times and image comparison](https://github.com/aphelion105/northlight/blob/main/docs/investigations/ratchet-crowd-native-d3d9.md) · [Package checksums and source revisions](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)
- [Source-linked Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) · [Build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for testing, faster cache builds and the Wintergarde lantern fix.
