# Effect Parity

**Northlight 0.4.1 · Tideglass 0.2.0 · December 30, 2026**

The tables cover the [0.4.1 editions](release%20notes/release-0.4.1.md#choose-your-download). Check the [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) for the exact build.

[Lighting](#lighting-and-shadows) · [Sky and weather](#sky-fog-and-weather) · [Surfaces](#surfaces-and-foliage) · [Water](#water-and-reflections) · [Display](#colour-display-and-menus) · [Settings](#controls-and-presets)

## Which column should I read?

| Column | What you run | Main differences |
| --- | --- | --- |
| **D3D9 x86** | Original `Wow.exe` on Windows | The original renderer, including optional Accelerated mode on build 12340. Memory pressure can temporarily pause water and lens effects. |
| **D3D9 x64** | `WowClient64.exe -d3d` | Broad effect coverage, live draw distance and a choice of HDR10 or scRGB on Windows. |
| **D3D11** | `WowClient64.exe -d3d11` | Use ReShade with full add-on support. Includes material displacement, Tideglass and windowed scRGB. |
| **VK layer** | Stock `WowClient64.exe -vulkan` | Tideglass runs by default. Supports SDR and [experimental scRGB on Windows](#colour-display-and-menus). Some material effects need [a launch option](#stock-vulkan-preview). |
| **Native VK** | Source-linked `WowClientNorthlight64.exe -vulkan` | Build the client yourself. Includes material relief and scRGB support. Embedded water needs matching shader inputs. |

**Using DXVK?** Read the D3D9 column for your game executable, even when DXVK sends the finished work to Vulkan. System D3D9, DXVK 3.2 and DXVK 2.7.1 share Northlight's D3D9 effects. The source-linked client's D3D9 and D3D9Ex modes also use the x64 D3D9 renderer. The last three columns all require a 64-bit client.

**How to read the tables**

| Mark | Meaning |
| --- | --- |
| **Yes** | Implemented and available in this edition with the relevant settings and data. Some effects start off or appear only in certain scenes. |
| **Limited** | Available with the restriction described below the table. |
| **Preview** | Implemented behind an experimental launch option on stock Vulkan. |
| **—** | No Northlight implementation available for this path in this build. The game may still draw its own effect. |
| **?** | Support could not be established for this specific path. |

This compares what each renderer can do. Two **Yes** entries can still look different. For example, [D3D11 water colour differs from D3D9 in matched captures](x64-d3d11.md#coverage). The tables reflect code and integration documentation. They do not certify every combination in game.

## Lighting and shadows

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Contact darkening in corners and under objects (AO) | Yes | Yes | Yes | Yes | Yes |
| Screen-space colour bounce | Yes | Yes | Yes | Yes | Yes |
| Indirect light from world probes (GI) | Yes | Yes | Yes | Yes | Yes |
| Moving characters contribute to indirect light | Yes | Yes | Yes | Yes | Yes |
| Preserve baked room lighting | Yes | Yes | Yes | Limited | Yes |
| Night brightness adjustment | Yes | Yes | Yes | Yes | Yes |
| Street lamps and indoor fixtures illuminate surfaces | Yes | Yes | Yes | Yes | Yes |
| Glowing windows light nearby surfaces at night | Yes | Yes | Yes | Yes | — |
| Weapons and equipment emit light | Yes | Yes | Yes | Limited | Yes |
| Spells and particles illuminate nearby surfaces | Yes | Yes | Yes | — | Yes |
| Lightning flashes illuminate the world | Yes | Yes | Yes | Yes | Yes |

Both D3D9 editions, D3D11 and the Vulkan layer share the same lamp brightness and bounce calculations. Nearby fixtures can contribute indirect light even when the direct light limit is full. On D3D11, a lantern’s glass lets its own light through while its frame can still cast a shadow.

**Light from windows** fades in at dusk and out at dawn, even when the camera stays still. It needs an up-to-date lights cache. Street lamps take priority when the local light budget fills up.

On **D3D9, D3D11 and Vulkan**, props and characters that share a room’s baked lighting darken with the walls. Self-lit materials keep their glow.

**Stock Vulkan** can apply this correction when the game supplies enough lighting data to identify the room. Torches and lanterns carried by NPCs can light the ground and cast shadows as the carrier walks. The layer still needs the game to draw nearby models with the light data. Both local lights and GI run without a preview switch.

| Shadows | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Sun and moon shadows from terrain and buildings | Yes | Yes | Yes | Yes | Yes |
| Optional screen-space contact shadows from the sun and moon | Yes | Yes | Yes | Yes | Yes |
| Soft edges and fine detail near the player | Yes | Yes | Yes | Yes | Yes |
| Moving shadows from characters and mounts | Yes | Yes | Yes | Yes | Yes |
| Nearby grass casts shadows | Yes | Yes | Yes | — | Yes |
| Scenery and characters cast shadows under lamps | Yes | Yes | Yes | Limited | Yes |
| Optional shadows from held lights in the world | Yes | Yes | — | Limited | ? |
| Hide the game's terrain shadow layer | Yes | Yes | Yes | Yes | Yes |
| Hide or lighten round shadows under characters | Yes | Yes | Yes | Yes | Yes |

- **Contact Shadows** are on in Quality and off in Balanced and Performance. With Northlight world shadows active, enable them under **Light & shadows → World shadows**. Only visible surfaces contribute.
- **Stock Vulkan** requires the game's **Shadow Quality** at **0** for Northlight directional shadows. Local shadows update animated casters on up to 48 cube faces per frame. Cut-out scenery can cast solid rectangles.
- **Held light shadows** are off by default. Where supported, turn on **Advanced** and open **Light & shadows → Local light shadows**. Enable **Held light shadows** and increase **Held light caster gap (cyd)** if the hand blocks the torch. Each unit is a hundredth of a yard.
- **Grass shadows** require character shadows. On D3D9 the extra grass capture also needs the command stream.

## Sky, fog and weather

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Enhanced sun and moon, regional sky colours | Yes | Yes | Yes | Yes | Yes |
| Forever sky and atmosphere profiles | Yes | Yes | Yes | Yes | Yes |
| Aurora glow | Yes | Yes | Yes | Yes | Yes |
| Moving cloud shadows on the ground | Yes | Yes | Yes | Yes | ? |
| Extra procedural clouds in the sky | — | — | — | — | Yes |
| Regional fog and horizon haze | Yes | Yes | Yes | Yes | Yes |
| Low drifting fog banks | Yes | Yes | Yes | Yes | Yes |
| Sun and moon shafts through fog | Yes | Yes | Yes | Yes | Yes |
| Light from lamps scatters in fog | Yes | Yes | Yes | Yes | Yes |
| Fog on spells and translucent effects | Yes | Yes | Yes | Yes | Yes |
| Rain, snow and sand respond to local weather | Yes | Yes | Yes | Yes | Yes |
| Drops and running water on the lens | Yes | Yes | Yes | Yes | Yes |
| Snow, frost and blowing sand on the lens | Yes | Yes | Yes | Yes | Yes |
| Wind and camera movement affect lens weather | Yes | Yes | Yes | Yes | Yes |

**Cloud shadows.** On D3D9, D3D11 and stock Vulkan, enable **Enhanced sun, moon & sky** under **Sky & weather → Sky & foliage**. Turn on **Advanced** and adjust **Sky cloud cover (%)** (`SkyCloudCoverage`) for moving shadows in sunlight and moonlight. At 0% this extra shading disappears. The game's own clouds remain visible and can still shade the landscape. The legacy `SkyClouds=1` setting no longer adds a visible cloud layer.

**Visible clouds on Native VK.** The source-linked client has its own `skyClouds` console variable. Set it to `1` for volumetric clouds or `0` for the original clouds. Ground shadows from the volumetric clouds remain unconfirmed.

**Low fog banks.** With **Advanced** on, open **Sky & weather → Global fog and haze**. Enable **Atmospheric fog** and use **Drifting fog banks** (`FogClouds`) to control the low banks independently of cloud cover.

**Heat shimmer** has seven switches under **Surfaces & water**. Model fires require local lights and a nonzero light limit. Fixed scenery works with local lights off. The lava switch affects visible Tideglass magma, including fel lava. Edit [northlight-heat-shimmer.json](../client-config/northlight-heat-shimmer.json) beside the executable to change model names, fixed positions or ranges in yards. Restart the client after editing. Missing or invalid JSON disables model and fixed sources while lava keeps its default range.

**Weather depends on the scene.** On stock Vulkan, reading the client's weather helps drive the lens. The layer can also recognise precipitation draws. Spell fog changes how a spell blends into the distance. It can work even where the spell emits no light.

## Surfaces and foliage

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Generated normal detail on terrain and buildings | Yes | Yes | Yes | — | Yes |
| Surface detail on grass and models | Yes | Yes | Yes | — | Yes |
| Parallax relief and texture self-shadowing | Yes | Yes | Yes | — | Yes |
| Geometry displacement on eligible surfaces | Yes | Yes | Yes | Limited | Yes |
| Darkening in cracks and recesses | Yes | Yes | Yes | Preview | Yes |
| Tree canopy lighting and light through crowns | Yes | Yes | Yes | — | Yes |
| Weather-dependent terrain sheen | Yes | Yes | Yes | Preview | Yes |
| Sun, moon and local lamp glints on solid surfaces | Yes | Yes | Yes | — | Yes |
| Wet stone, snow and ice highlights | Yes | Yes | Yes | — | Yes |

Use **Surfaces & water** for relief. The active material mode, distance and type of surface determine how much detail appears. Displacement can change a silhouette. Parallax changes the apparent depth within a texture. Stock Vulkan can displace supported opaque building surfaces when the device and pipeline support tessellation. Set `AutoBumpWalls = 3` and restart the game. Native VK needs compatible tessellation shaders for displacement.

On x64 D3D9 and D3D11, tree lighting follows the active sun and moon with either **Default** or **Forever**. Keep **Enhanced sun, moon & sky** enabled. On x86, tree lighting still requires **Forever**. The **Forever** profiles supply surface highlights. D3D11 also needs matching material data. On the VK layer, the **Materials** preview covers building cavities and terrain sheen. Water highlights have their own switch under Tideglass.

## Water and reflections

**In the December 30 refresh of 0.4.1**, the waterline can move across shallow outdoor terrain. It leaves deep water, steep banks, indoor pools, lava and slime alone. Keep `Surface`, `WaveStrength` and `ShoreWaves` above zero in the `[Water]` section of `water.ini`. If terrain or liquid data is missing, the usual water surface remains visible. Use a matching proxy and water core on D3D9.

These rows assume **Tideglass 0.2.0** is installed and enabled. A D3D9 install without Tideglass keeps the game's liquids. For Native VK, include [the matching Tideglass shader inputs](native-vulkan.md#2-build-the-renderer-and-x64-client) when building the client.

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Waves, refraction, shore and crest foam | Yes | Yes | Yes | Yes | Yes |
| Moving shoreline and drying sand ([0.4.1](changelog.md#water-and-reflections)) | Yes | Yes | Yes | Yes | Yes |
| Sky reflections | Yes | Yes | Yes | Yes | Yes |
| Reflections of terrain and buildings outside the view | Yes | Yes | Yes | Yes | Yes |
| Moving characters in reflections | Yes | Yes | Yes | Yes | Yes |
| Moving ships and zeppelins in reflections | Yes | Yes | ? | Yes | Yes |
| Ship wakes | Yes | Yes | Yes | Yes | Yes |
| Contact ripples from swimmers and objects | Yes | Yes | Yes | Yes | Yes |
| Rain rings on water | Yes | Yes | Yes | Yes | Yes |
| Nearby rings follow individual rain impacts | ? | Yes | Yes | Yes | Yes |
| Reflective puddles that fill and dry on land | Yes | Yes | Yes | Yes | Yes |
| Fine highlights from the sky and lamps | Yes | Yes | Yes | Yes | Yes |
| Moving caustics on the bottom, walls and the underside of bridges | Yes | Yes | Yes | Yes | Yes |
| Underwater scenery, visibility and daylight | Yes | Yes | Yes | Yes | Yes |
| Regional slime colour and strength | Yes | Yes | Yes | Yes | Yes |
| Magma surface and glow | Yes | Yes | Yes | Yes | Yes |
| Heat shimmer above fire and lava | Yes | Yes | Yes | Yes | Yes |
| Tideglass edge smoothing | Yes | Yes | — | Yes | Yes |

**Light reflected from water.** Set `Caustics` in `water.ini` from 0 to 4. With `CelestialEffects` enabled, `SkyCloudCoverage` can dim this light by up to 85% even when the cloud artwork is hidden. Shadows on the bottom require current shadow maps. Light reflected onto walls and bridges needs both maps and measured water levels. The underside of a bridge directly over water can catch light from sunlit water up to 10 yards to either side.

**When water looks different**

- **Stormwind canal walls stay dark.** Rebuild `northlight-liquids-d3d11.bin` with `scripts/build_d3d11_liquids.py` for D3D9 x64, D3D11 and the VK layer. Older files omit outdoor building water. D3D9 x86 and Native VK query the client for water levels.

- **Only the sky reflects.** Check **Reflect scenery** under **Surfaces & water → Reflections**. On the VK layer, enable **Screen reflections** too. Turn on **Advanced** and set **Reflection source** to **World** for cached scenery outside the camera view. **Host view** uses the current scene. **Sky** skips scenery. Ships need models in `world-cache/transports`.
- **Fog banks are missing from reflections.** On the VK layer, enable **Screen reflections** and choose **Host view** or **World** with scenery enabled to see drifting fog banks reflected in water. Slime skips these reflections.
- **A ship leaves a wake but has no reflection.** Wakes use a track of positions. Reflecting the hull requires its model and pose. D3D11 has the wake path. A separate transport mirror could not be confirmed.
- **Some ripples are missing.** D3D11 uses visible depth crossings. D3D9 x64 and the layer compare moving actors with nearby liquid tiles. The x86 water core samples the client directly. Turn on **Contact ripples** to restore the saved strength. Distant rain rings can still be simulated.
- **A puddle loses a reflection when you turn.** Puddles trace the visible scene and fade towards the sky at the edge. A river can still reflect a building behind you.
- **Shorelines or liquid types are wrong.** The VK layer uses `northlight-liquids-d3d11.bin` beside the executable for shore distances, contact ripples, slime, magma and the water plane used by character reflections. The D3D11 installer and the x64 D3D9 installer with Tideglass can build this file from your game archives.

### Stock Vulkan preview

Use the [stock Vulkan installer](x64-vulkan-layer.md#build-and-install) and keep `gxDxgiPresent` at `0`. Tideglass follows `water.ini` without a launch option. To preview building cavities and terrain sheen, open PowerShell in the game folder and launch the game from that window.

```powershell
$env:NORTHLIGHT_VKLAYER_EVIDENCE = 'Materials'
.\WowClient64.exe -vulkan
```

Keep `Effects=1` and the individual effects enabled. To return to the regular path, close the game and start it from a new shell without the variable.

## Colour, display and menus

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Regional colour grading for day, dusk and night | Yes | Yes | Yes | Yes | Yes |
| Bloom in SDR | Yes | Yes | Yes | Yes | Yes |
| Preserve world names and nameplates | Yes | Yes | Yes | Yes | Yes |
| Special handling for grey quest markers | Yes | Yes | Yes | ? | ? |
| Weather on supported character selection backgrounds | Yes | Yes | Yes | Limited | Limited |
| Lighting and shadows on character selection backgrounds | Yes | Yes | Yes | — | ? |
| scRGB HDR output on Windows | Yes | Yes | Limited | Limited | Yes |
| HDR10 output on Windows | Yes | Yes | — | — | — |
| HDR exposure adaptation and separate interface brightness | Yes | Yes | Yes | Limited | Yes |

**Character selection** depends on a recognised backdrop. Stock Vulkan adds precipitation and snow on the lens there. Native VK has a dedicated snow path. D3D11 can also light a supported backdrop, including indirect light, shadows, fog and bloom. In-world support alone does not establish menu support.

**HDR on Windows.** Enable HDR in Windows for the display showing the game. Open **Display & engine** in Northlight. In the standalone panel, expand **HDR output**. **White point (nits)** adjusts the world and **UI brightness (nits)** adjusts the interface. Check the output mode after changing settings. Bloom can also appear in SDR.

- **D3D9** supports windowed or borderless output. With **Enable HDR** on, turn on **Advanced** to choose scRGB or HDR10 under **HDR color space**. See the [D3D9 HDR guide](../renderer/docs/experimental-hdr.md) for backend requirements and fallbacks.
- **D3D11** supports windowed scRGB. In ReShade's **Northlight** tab, select **Enable HDR (restart required)**, choose **Save and apply**, then restart the game.
- **Stock Vulkan** supports [experimental scRGB](x64-vulkan-layer.md#experimental-hdr-presentation) on the native Vulkan presentation path. The installer sets `gxDxgiPresent` to `0`. Save **Enable HDR** or set `ExperimentalHDR=1` under `[Renderer]` in `northlight-renderer.ini` and restart. No experimental launch option is needed. Check the layer log for `HDR WSI scRGB active` and `scrgb=1` on the first successful present. If the surface lacks the required format, the game keeps its original output. The layer estimates how much of the scene the game UI covers, so translucent coloured panels can differ from the selected UI brightness.
- **Native VK** needs an scRGB swapchain. Save **Enable HDR** and [restart without the SDR override](native-vulkan.md#4-launch-vulkan).

## Controls and presets

| Control | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Settings | Ctrl+Shift+F11 | Ctrl+Shift+F11 | ReShade | Ctrl+Shift+F11 | Ctrl+Shift+F11 |
| Hold Compare to see saved settings | Yes | Yes | — | Yes | Yes |
| Change draw distance in game | Yes | Yes | — | — | Yes |
| Edit individual light emitters in the panel | — | — | — | Yes | — |
| Expand the client's light slots per model or terrain chunk | — | — | — | — | Limited |
| CPU and GPU timings by effect family | Yes | Yes | Yes | Yes | Yes |
| [Automatic CPU scaling for indirect lighting](development.md#cpu-workers-on-windows) | Yes | Yes | Yes | Yes | Yes |
| Accelerated client engine mode | Limited | — | — | — | — |

- **Index** opens on **Overview**. Search by label or INI key with **Ctrl+K**. **Advanced** reveals more controls. Use **Revert** to discard edits or **Save** to keep them. An **R** means restart. See the [settings guide](../renderer/docs/settings-menu.md).
- **Performance.** Turn on **Advanced**, open **Performance → Cost by family** and expand a family to inspect its passes. Effects drawn together share one measurement. GPU results can arrive several frames late. A partial result omits some passes and `n/a` means no measurement.
- **First launch.** In **Sky & lighting**, try **Default** or **Forever** with a **Colour correction** profile. **Vibrant** and **Atmospheric** appear when their preset files are installed and valid. **Save and continue** saves the quality preset, sky and profile together.
- **D3D11** previews setup choices in ReShade. Leaving the **Northlight** tab cancels the preview. For later edits, use **Northlight → Save and apply**. Restart after changing HDR output.
- **D3D9** offers **Game default** or 250 to 10,000 yards in steps of 250. **Accelerated** is optional on the original Windows build 12340. Select it under **Overview → Game engine**, save and restart.
- **Stock Vulkan** offers **Advanced → Light & shadows → Light emitters** for individual fixtures with matching metadata. Adjust intensity and distance or exclude the emitter's own model. Torches and lanterns carried by NPCs are listed by colour and edited per type, not one by one.
- **Native VK** offers **Expand native light slots** for models, buildings and terrain where the installed shader package supports them. **Keep off-screen lights** lets a source keep lighting the scene after it leaves the view.

### What changes with a preset?

**VBAO** is the Quality preset's [ambient occlusion method](../renderer/docs/ao-methods.md) on all five renderers. Choose it in the settings panel or set `AOMethod=5`. High, Medium and Low use the same [32-sector visibility calculation](../shaders/ao_vbao.hlsl) across renderers.

These are [shared quality defaults](../src/core/quality_settings.h) where the renderer implements the setting. Overrides and regional profiles can change the result. A preset cannot turn on a gated Vulkan family.

| Setting | Quality | Balanced | Performance |
| --- | --- | --- | --- |
| Ambient occlusion method and quality | VBAO High | HBAO+ Medium | SSAO Low |
| Contact shadows, held light shadows and fine water highlights where available | On | Off | Off |
| Shore waves, slime shore waves, caustics, puddles, heat shimmer | On | On | Off |
| Cloud shadow coverage | 32% | 32% | 0% |
| Local light scatter in fog | 100% | 75% | 0% |
| Indirect light distance | 76 yd | 52 yd | 36 yd |
| Maximum local lights | 64 | 40 | 24 |
| Maximum shadowed local lights | 64 | 40 | 16 |
| Equipment lights and grass shadows | On | Off | Off |
| Fine character shadows, drifting fog banks and spell fog | On | On | Off |
| Rain, snow and sand on the lens | On | On | Off |
| Surface detail on eligible geometry | Displacement | Parallax | Off |
| Water reflections when applying a supported preset | Full resolution | 75% resolution | Sky only |

### Platform and driver limits

- **System D3D9 on Windows.** The renderer needs readable scene depth. With INTZ but no RESZ, set `SET gxMultisample "1"` in `WTF/Config.wtf`. Native multisampled depth also requires RESZ.
- **[Linux with Wine or Proton](../README.md#install-on-linux-wine-or-proton).** The package uses the Windows D3D9 renderer through DXVK. The game must load the local `d3d9.dll`. In-game coverage on Linux is unverified.
- **[macOS with WoWSilicon](../README.md#install-on-macos-wowsilicon).** Use its DXVK patch and the preloaded D3D9 module. The Windows HDR and engine options above apply only to the listed Windows builds.

## How to verify a row

Start with the [release notes](release%20notes/release-0.4.1.md) for the install path and the [changelog](changelog.md) for changes since the last download. Check the renderer that actually draws the effect before changing a cell.

| Path | Implementation and evidence |
| --- | --- |
| D3D9 | [Renderer integration](development.md#renderer-integration-paths), [world effects](../src/world/world_renderer.h), [water handoff](../src/proxy/device_tideglass.inl) |
| D3D11 | [Coverage and image tests](x64-d3d11.md#coverage), [add-on](../src/d3d11/d3d11_addon.cpp), [water](../src/d3d11/d3d11_water.h), [puddles](../src/d3d11/d3d11_puddles.h) |
| Stock Vulkan | [Feature switches](../src/vklayer/vklayer_logic.h), [settings mapping](../src/vklayer/shared_quality.h), [comparison tracker](x64-vulkan-parity.md), [individual keys](vulkan.parity.keys.md) |
| Native Vulkan | [Build guide](native-vulkan.md), [client integration patch](../scripts/integrations/wowdecomp/northlight-x64.patch), [rendering and water paths](architecture-tideglsss.md) |

When updating this guide, check the release revision, required assets and normal launch settings separately. Use **Preview** for features that require an experimental launch option on stock Vulkan. Use the Vulkan comparison tracker for visual differences and capture results.
