## A night in Valgarde

Stand on the quay and watch the ferry’s reflection glide across the harbour. Turn towards the hills. The last light follows the ridgeline while the stars stay sharp above it. When a squall blows in, loose drops slide across the lens as you turn, leaving thin trails behind.

**Northlight 0.4.1 + Tideglass 0.2.0** brings new lighting, weather and water to World of Warcraft 3.3.5a. With the **December 13 refresh**, you can fine-tune the scene while you play.

**Already on 0.4.1?** [Download your edition again](#choose-your-download) to get the December 13 build. The D3D9 installers keep your settings and saved looks.

## What to try first

### 1 · Catch the last light

In **Overview**, choose **Forever** for **Sky style**. With **Enhanced sun, moon & sky** and **World Fog** enabled, distant mountains fade into the colour of the horizon. As the sun sets, the glow it lends to nearby surfaces fades with the visible disc. Lamps keep their warmth between sunset and moonrise. Try **Wide soft bloom** to soften the edges of bright highlights, especially along sloping roofs and railings.

### 2 · Turn into a storm

Pan across a rainy harbour or ride through falling snow. Running drops, loose crystals and windblown grit respond to your movement. Frost, dried trails and settled dust stay on the glass. For wind and natural settling alone, turn off **React to camera movement** under **Weather**.

### 3 · Make the view your own

Open **Index** with **Ctrl+Shift+F11** on D3D9 or Vulkan. On D3D11, open **Northlight** in ReShade. Press **Ctrl+K** to find a setting by name or INI key. Pin favourites, switch sky styles in **Overview** and review your edits in **Changes**.

In the standalone panel, hold **Compare** to see your saved look. Release it to return to the preview. On D3D11, use **Save and apply**. [Explore the controls](https://github.com/aphelion105/northlight/blob/main/renderer/docs/settings-menu.md)

## Choose your download

Match the package to the executable and graphics mode you launch. If you play on Windows with the original `Wow.exe`, choose the **first row**, even on 64-bit Windows.

| Your client | Download | Launch |
| --- | --- | --- |
| Original Windows client | **[Windows · x86](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip)** | `Wow.exe` |
| Windows x64 · Direct3D 9 | **[Windows · x64](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows-x64.zip)** | `WowClient64.exe -d3d` |
| Windows x64 · Vulkan | [Vulkan layer](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Vulkan.zip) | `WowClient64.exe -vulkan` |
| Windows x64 · Direct3D 11 | [ReShade add-on](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-D3D11.zip) | `WowClient64.exe -d3d11` |
| Linux · Wine or Proton | [Linux](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Linux.zip) | WoW under Wine or Proton |
| Apple Silicon · WoWSilicon | [macOS](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-macOS.zip) | WoWSilicon with its DXVK patch |

**Windows D3D9 and Vulkan** — Close WoW, extract the ZIP outside the game folder, run **Install.cmd** and select the folder containing the game executable. The Vulkan installer sets `gxDxgiPresent=0` so effects and the overlay appear on recent clients. [Vulkan setup](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client)

**D3D11** — Install ReShade with full add-on support and follow the [D3D11 guide](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md).

**Linux and macOS** — Run `bash install.sh` on Linux or open **Install Northlight.command** on macOS.

**Building your own client?** Use the [Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) with the [source-linked build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md). The regular x64 Vulkan client uses the layer in the table.

## Under the hood

**Less work in crowded scenes.** Northlight reuses captured model data and updates only the parts of the lighting grid that changed when a safe match is available. On the [128-NPC x86 DXVK route](https://github.com/aphelion105/northlight/blob/main/docs/investigations/draw-capture-20261213.md#integration-with-the-shared-effect-helpers), the render thread spent **176.5 µs per lighting upload**, down from **584.6 µs**. That is **3.31× faster for this operation**, saving about 0.038 ms per frame in the measured windows. Overall FPS varied between runs. Additional [DXVK instancing](https://github.com/aphelion105/northlight/blob/main/docs/investigations/gamescene-instancing-20261213.md) stays off by default.

<details>
<summary><strong>Compatibility and upgrade notes</strong></summary>

- **Coming from 0.3.218?** The Windows x64 D3D9 edition brings Tideglass to `WowClient64.exe`, including wakes, shore foam and moving ship reflections. D3D9 also offers separate world and interface brightness in HDR. [Compare editions and features](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md)
- **Stock Vulkan** supports wide bloom in SDR. For Northlight directional shadows on a supported build, set in-game shadow quality to **0**. Local lights, probe lighting and Tideglass remain experimental on this route. [Feature coverage](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md)
- **x64 client builds** vary. This refresh recognises another shadow layout. At dawn in Felwood, the default sky missed a shadow recovery check on one x64 D3D9 build. [Test conditions](https://github.com/aphelion105/northlight/blob/main/docs/investigations/replay-pool-20261213.md#x64-validation)
- **Upgrading from an early December 12 build?** Entering the world no longer triggers a black screen and automatic camera turn. Windows D3D9 and stock Vulkan installers remove unmodified copies of Northlight Scene Warm-up. If you installed it manually with the Native Vulkan kit, disable it in the AddOns menu.

</details>

[Changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#041--tideglass-020-2026-11-29) · [All 32 commits since December 12](https://github.com/aphelion105/northlight/compare/5cde0c57fa0f5424228ca32a9f88c881f7bb8ac2...822e2d6cf7fd2fdfd5346d92a45e370a1f013ed6) · [Full commit index](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md)

All seven archives come from [`822e2d6c`](https://github.com/aphelion105/northlight/commit/822e2d6cf7fd2fdfd5346d92a45e370a1f013ed6). [Check file sizes and SHA-256 hashes](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for testing, faster cache builds and the Wintergarde lantern fix.
