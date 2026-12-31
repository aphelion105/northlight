# Northlight Plus 0.4.2 pre-release

**Quality keeps weapons and armour lit, with held-light shadows off by default.** This saves work in crowds. If you prefer nearby objects to block light from a torch or weapon, turn on **Held light shadows** in **Advanced → Light & shadows → Local light shadows**. An existing `AttachedLightShadows=1` override stays in effect.

[Changelog](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/changelog.md#northlight-plus-042-pre-release) · [Renderer support](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/effect-parity.md) · [Compare with 0.4.1](https://github.com/aphelion105/northlight/compare/v0.4.1...v0.4.2) · [Stable 0.4.1](https://github.com/aphelion105/northlight/releases/tag/v0.4.1)

## Choose your download

Match the package to the executable and graphics mode you use. For the original `Wow.exe`, choose **Windows x86** even on 64-bit Windows.

| Client | Download | How to start |
| --- | --- | --- |
| Original Windows client | [Windows x86](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-tideglass-0.2.0-Windows.zip) | `Wow.exe` |
| Windows x64, Direct3D 9 | [Windows x64](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-tideglass-0.2.0-Windows-x64.zip) | `WowClient64.exe -d3d` |
| Windows x64, Direct3D 11 | [ReShade add-on](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-Windows-x64-D3D11.zip) | `WowClient64.exe -d3d11` |
| Windows x64, stock Vulkan | [Vulkan layer](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-Windows-x64-Vulkan.zip) | `WowClient64.exe -vulkan` |
| Linux, Wine or Proton | [Linux](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-tideglass-0.2.0-Linux.zip) | Run WoW through Wine or Proton |
| Apple Silicon | [macOS](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-tideglass-0.2.0-macOS.zip) | Use WoWSilicon with its DXVK patch |
| Windows x64, source builds | [Native Vulkan Build Kit](https://github.com/aphelion105/northlight/releases/download/v0.4.2/Northlight-0.4.2-Windows-x64-Native-Vulkan-Build-Kit.zip) | Follow the [build guide](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/native-vulkan.md#build-from-source) |

The [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.2/packages.json) lists the source commit, sizes and SHA-256 checksums. The Build Kit supplies the library, matching assets and patch for developers who build their own client.

## Install or upgrade

1. Close the game and extract the matching ZIP into a fresh folder outside the game directory.
2. On Windows, run **Install.cmd**. For D3D11, first install [ReShade with full add-on support](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/x64-d3d11.md). On Linux, run `bash install.sh`. On macOS, open **Install Northlight.command**.
3. Select your game folder. Keep your saved settings and world cache. On Wine or Proton, make sure `WINEDLLOVERRIDES="d3d9=n,b"` is set for the game.
4. Open settings with **Ctrl+Shift+F11** on D3D9 or Vulkan. On D3D11, open the **Northlight** tab in ReShade.

## What changed since 0.4.1

- **Crowded cities.** D3D9 on x86 and x64 reuses character poses, groups shadow draws and skips geometry outside each shadow face. Camera turns and preset changes are less likely to interrupt shadows or make city lamps disappear.
- **Direct3D 11.** Held-light shadows, reflections of ships and zeppelins outside the camera view, smoother Tideglass edges, preview controls and HDR10 are available on supported configurations.
- **Stock Vulkan.** Supported particles light nearby surfaces. Grass and cutout shadows follow the visible texture. Character selection gains lighting, and the layer restores the correct scene state after copying depth for water. HDR10 and calibration are available on compatible displays.
- **Native Vulkan Build Kit.** The updated patch covers lighting in windows at night, held lights, cloud shadows, quest markers, character selection and HDR10.
- **Memory and loading.** Moving lights need fewer temporary shadow surfaces. Renderers reuse overlapping liquid tiles and avoid repeating failed allocation attempts on every draw.

## Optional features and limits

- **Held lights.** With shadows off, a wall or character can no longer block a carried light. Sun, moon and fixed lamp shadows have separate controls. Enabling shadows on many carried lights can still be expensive.
- **Stock Vulkan.** Set the game's **Shadow Quality** to **0** for Northlight directional shadows. The [Materials preview](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/effect-parity.md#stock-vulkan-preview) is opt-in. The layer updates animated casters on up to 48 local shadow faces per frame.
- **Optional ray queries.** With GI on, set `NORTHLIGHT_VKLAYER_GI_RAY_QUERY=1` before starting the Vulkan client to let a supported GPU trace the first hit for static lighting probes. The CPU handles the remaining work and any late or uncertain results. [Setup and verification](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/x64-vulkan-layer.md#ray-query-probe-gi)
- **Display support.** HDR10 needs a compatible display and presentation format. D3D11 requires a windowed, single-sample swapchain. See [display requirements](https://github.com/aphelion105/northlight/blob/v0.4.2/docs/effect-parity.md#colour-display-and-menus).
