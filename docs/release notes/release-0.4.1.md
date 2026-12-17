## Sunlight, moving lights and water fog

Walk behind a tower at sunset. The glare fades as the roof covers the sun. When the last sliver disappears, the walls lose their bright wash of light. Step back into the open and the glow returns.

**Northlight 0.4.1 + Tideglass 0.2.0** · December 17 update

**[Download for the original Windows client](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip)** · [All editions and installation](#choose-your-download)

* **Moving lights.** Turn the camera while carrying a torch. Its light stays with you, even when other effects overlap it. Spell lights also stay steadier, while brief flashes still appear immediately.
* **Fog over water.** Look across a lake in mist. With game fog enabled, distant water now fades at the same rate as the shore. Spell shields, fishing pool rings and loot sparkles remain visible in front of the water.
* **Stock x64 Vulkan, experimental.** The **Forever** sky can show cloud shadows on the ground and separate sun and moon shadows at twilight. Lightning can briefly illuminate terrain, and the aurora can tint nearby surfaces through indirect lighting. [See how to enable these effects](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#experimental-sky-lighting-on-stock-x64-vulkan)

### What changes in town

* **Crowds on Direct3D 9.** Northlight reuses matching model and lighting state. On the original Windows client, it can also start preparing character shadows while the game finishes drawing the scene. The renderer keeps the original draw order.
* **Shadows that stay in place.** Turn a corner in Stormwind and a shop sign can slip out of view while its shadow stays on the cobbles. The updated world cache also includes notice boards and banners.
* **Distinct pools of light.** On DXVK 3.2, reusing a shadow map could give one lamp another lamp’s shadow. Northlight now clears the old shadow first.
* **Direct3D 11 and Vulkan.** The D3D11 add-on groups character shadow work across lights. The Vulkan layer reuses character geometry across shadow draws. Both can skip scenery that cannot cast into a particular face of a lamp’s shadow map.

**Already on 0.4.1?** [Download your edition again](#choose-your-download). The D3D9 installers keep your settings and saved looks. When you next build the world cache, scenes created before the new sign data rebuild once.

### What we tested

**December 17.** In [GPU replays of Ironforge and Elwynn](https://github.com/aphelion105/northlight/pull/90), all eight views with the sun fully hidden showed no solar glare or veil. The open sky retained its glow. [Moving light and water tests](https://github.com/aphelion105/northlight/pull/89) covered overlapping lights and fog over water 317 yards away.

We tested the Windows x86 ZIP at 1920 × 1080 on DXVK 3.2 and 2.7.1. Both passed the character menu check and a Dalaran scene with 128 simulated players. The test adapter lacks RESZ, so the package check marked native D3D9 as `UNSUPPORTED`.

**Earlier 4K tests.** The [previous water build](https://github.com/aphelion105/northlight/pull/88) passed 20 runs at 3840 × 2160 on Quality. Each of ten Windows configurations ran a ten-stop route and a fixed-camera Dalaran scene with 128 NPCs. [Crowd test matrix](https://github.com/aphelion105/northlight/pull/87) · [Dalaran measurements](https://github.com/aphelion105/northlight/blob/main/docs/investigations/dalaran-crowd128-20261214.md)

## What to try first

### 1 · Catch the last light at Ratchet Harbour

Look down from the quay to see the shoreline reflected in Tideglass. Dive beneath the boats and look up through the foam. The original Windows client can render both views on native Direct3D 9 with the Quality preset.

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

**Building your own client?** Use the [Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) with the [source-linked build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md). For embedded water, point `NORTHLIGHT_TIDEGLASS_SHADER_DIR` at the [Tideglass directory for this build](https://github.com/aphelion105/northlight/tree/6068d5b823e4541c862dea93d28d3d8674bf8188/tideglass) so the reflection shaders match. The regular x64 Vulkan client uses the layer in the table.

## Under the hood

**Fewer copies per frame.** On native x86 D3D9, a model can cast a shadow using geometry the game already uploaded. The renderer first verifies the buffers and their contents are still current. Terrain and supported characters can also write surface normals while drawing their original colours. Tideglass reuses the finished scene for reflections and smoothing until another pass changes it.

**Less work in crowded scenes.** Northlight reuses captured model data and updates only the parts of the lighting grid that changed when a safe match is available. On the [128-NPC x86 DXVK route](https://github.com/aphelion105/northlight/blob/main/docs/investigations/draw-capture-20261213.md#integration-with-the-shared-effect-helpers), the render thread spent **176.5 µs per lighting upload**, down from **584.6 µs**. That is **3.31× faster for this operation**, saving about 0.038 ms per frame in the measured windows. Overall FPS varied between runs. Additional [DXVK instancing](https://github.com/aphelion105/northlight/blob/main/docs/investigations/gamescene-instancing-20261213.md) stays off by default.

<details>
<summary><strong>Compatibility and upgrade notes</strong></summary>

- **Coming from 0.3.218?** The Windows x64 D3D9 edition brings Tideglass to `WowClient64.exe`, including wakes, shore foam and moving ship reflections. D3D9 also offers separate world and interface brightness in HDR. [Compare editions and features](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md)
- **Original 32-bit client.** When address space runs low, memory protection can pause Tideglass. [See the December 14 route and effect coverage](https://github.com/aphelion105/northlight/blob/main/docs/investigations/native-d3d9-vulkan-gi-20261214.md#what-the-final-windows-zip-drew)
- **Stock Vulkan** supports wide bloom in SDR. For Northlight directional shadows on a supported build, set in-game shadow quality to **0**. To try experimental sky lighting, local lights, probe lighting and water together, set `NORTHLIGHT_VKLAYER_EVIDENCE=Sky,Lights,Gi,Tideglass` before launch. For water alone, use `NORTHLIGHT_VKLAYER_EVIDENCE=Tideglass`. [Feature coverage](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md)
- **x64 client builds** vary. The D3D9 and Vulkan packages now share an updated catalogue of supported client builds. At dawn in Felwood, the default sky missed a shadow recovery check on one x64 D3D9 build. [Test conditions](https://github.com/aphelion105/northlight/blob/main/docs/investigations/replay-pool-20261213.md#x64-validation)
- **Upgrading from an early December 12 build?** Entering the world no longer triggers a black screen and automatic camera turn. Windows D3D9 and stock Vulkan installers remove unmodified copies of Northlight Scene Warm-up. If you installed it manually with the Native Vulkan kit, disable it in the AddOns menu.

</details>

[Changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#041--tideglass-020-2026-11-29) · [All 19 commits since the water update](https://github.com/aphelion105/northlight/compare/22329db4fe17fb3e9d0e61af304e643f2f3dfbba...6068d5b823e4541c862dea93d28d3d8674bf8188) · [Full commit index](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md)

All seven archives come from [`6068d5b8`](https://github.com/aphelion105/northlight/commit/6068d5b823e4541c862dea93d28d3d8674bf8188). [Check file sizes and SHA-256 hashes](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for Vulkan lighting and weather, shop-sign shadows and x64 client support.
