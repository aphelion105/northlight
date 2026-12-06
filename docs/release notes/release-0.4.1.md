Northlight brings dynamic lighting, shadows, HDR and Tideglass water to WoW 3.3.5a on Windows x86 and x64. This release adds Windows x64 packages for the stock Vulkan and D3D11 clients.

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

## Highlights

- **Tideglass 0.2.0 on Windows x86 and x64.** Water reflects nearby scenery and supported moving transports. Boats leave wakes and shorelines show foam.
- **Model materials and character shadows.** Bump, parallax and displacement add surface depth. Detailed shadows follow animated hands and weapons. The renderer reuses geometry and shader state where eligible draws share it.
- **Lighting and weather.** Supported lanterns, equipment, mounts and spell effects light the scene. The D3D9 and stock Vulkan releases include rain, snow, frost and sand lens effects.
- **HDR and settings on D3D9.** Separate scene and interface brightness controls keep action bars readable. Press **Ctrl+Shift+F11** to open the searchable menu, adjust draw distance or choose an appearance preset. The native HDR path restores the minimap terrain and marker on both Windows architectures.
- **D3D9 backend detection.** Windows installers retain an existing Northlight backend choice, recognise compatible DXVK beside the executable and allow an explicit `--backend` override.

## Details

- [Full changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md) · [Ratchet frame times and image comparison](https://github.com/aphelion105/northlight/blob/main/docs/investigations/ratchet-crowd-native-d3d9.md) · [Package checksums and source revisions](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)
- [Source-linked Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) · [Build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for testing, faster cache builds and the Wintergarde lantern fix.
