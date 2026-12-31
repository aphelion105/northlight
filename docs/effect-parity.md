# Effect Parity

**Development source · December 30, 2026**

These tables cover the [0.4.2 pre-release](release%20notes/release-0.4.2.md). See the [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.2/packages.json) for exact revisions. For 0.4.1, see the [edition guide](release%20notes/release-0.4.1.md#choose-your-download) and [original comparison](https://github.com/aphelion105/northlight/blob/487542b7924dc25e142bbc6ef3a21ac8c1ca56a4/docs/effect-parity.md).

[Lighting](#lighting-and-shadows) · [Sky and weather](#sky-fog-and-weather) · [Surfaces](#surfaces-and-foliage) · [Water](#water-and-reflections) · [Display](#colour-display-and-menus) · [Settings](#controls-and-presets)

## Which column should I read?

| Column | What you run | Main differences |
| --- | --- | --- |
| **D3D9 x86** | Original `Wow.exe` on Windows | Optional Accelerated mode and up to eight native lights per object on build 12340. Memory pressure can temporarily pause water and lens effects. |
| **D3D9 x64** | `WowClient64.exe -d3d` | Broad effect coverage, live draw distance and a choice of HDR10 or scRGB on Windows. |
| **D3D11** | `WowClient64.exe -d3d11` | Use ReShade with full add-on support. Includes material displacement, Tideglass and windowed scRGB or HDR10. |
| **VK layer** | Stock `WowClient64.exe -vulkan` | Tideglass runs by default. Supports SDR and [experimental HDR on Windows](#colour-display-and-menus). Some material effects need [a launch option](#stock-vulkan-preview). |
| **Native VK** | Source-linked `WowClientNorthlight64.exe -vulkan` | Build the client yourself. Includes material relief, scRGB and HDR10. Embedded water needs matching shader inputs. |

**Using DXVK?** Read the D3D9 column for your game executable, even when DXVK sends the finished work to Vulkan. System D3D9, DXVK 3.2 and DXVK 2.7.1 share Northlight's D3D9 effects. The source-linked client's D3D9 and D3D9Ex modes also use the x64 D3D9 renderer. The last three columns all require a 64-bit client.

**How to read the tables**

| Mark | Meaning |
| --- | --- |
| **Yes** | Implemented and available in this edition with the relevant settings and data. Some effects start off or appear only in certain scenes. |
| **Limited** | Available with the restriction described below the table. |
| **Preview** | Implemented behind an experimental launch option on stock Vulkan. |
| **—** | This renderer has no dedicated Northlight implementation for the listed effect. The game may still draw its own effect. |

This compares what each renderer can do. Two **Yes** entries can still look different. For example, [D3D11 water colour differs from D3D9 in matched captures](x64-d3d11.md#coverage). The tables reflect code and integration documentation. They do not certify every combination in game.

## Lighting and shadows

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Contact darkening in corners and under objects (AO) | Yes | Yes | Yes | Yes | Yes |
| Screen-space colour bounce from AO | Limited | Limited | Limited | Limited | Limited |
| Indirect light from world probes (GI) | Yes | Yes | Yes | Yes | Yes |
| Moving characters contribute to indirect light | Yes | Yes | Yes | Yes | Yes |
| Preserve baked room lighting | Yes | Yes | Yes | Limited | Yes |
| Night brightness adjustment | Yes | Yes | Yes | Yes | Yes |
| Street lamps and indoor fixtures illuminate surfaces | Yes | Yes | Yes | Yes | Yes |
| Glowing windows light nearby surfaces at night | Yes | Yes | Yes | Yes | Yes |
| Weapons and equipment emit light | Yes | Yes | Yes | Limited | Yes |
| Spells and particles illuminate nearby surfaces | Yes | Yes | Yes | Limited | Yes |
| Lightning flashes illuminate the world | Yes | Yes | Yes | Yes | Yes |

**Screen-space colour bounce** samples nearby pixels. D3D9 uses it until world lighting is ready. D3D11 stops using it when GI probes become available. Stock Vulkan uses it only when the layer cannot verify the client's world data. Native VK samples it in SDR only.

**Dynamic GI probes** let moving characters affect indirect light. Quality enables them by default. Balanced and Performance keep world GI but turn dynamic probes off.

The renderers share lamp selection and attenuation rules. Nearby fixtures can contribute indirect light even when the direct light limit is full. On D3D11, a lantern’s glass lets its own light through while its frame can still cast a shadow.

**Light from windows** fades in at dusk and out at dawn, even when the camera stays still. It needs an up-to-date lights cache. Street lamps take priority when the local light budget fills up.

On **D3D9, D3D11 and Vulkan**, props and characters that share a room’s baked lighting darken with the walls. Self-lit materials keep their glow.

**Stock Vulkan** can apply this correction when the game supplies enough lighting data to identify the room. Carried torches and lanterns can light the ground and cast shadows while the game draws the nearby models with their light data. Both local lights and GI run without a preview switch.

To use **Equipment and effect lights**, turn on **Local light illumination** and set a nonzero light limit. On stock Vulkan the layer samples visible, catalogued particles from supported draws. A delayed GPU readback supplies the light positions. Lightning has a separate path. Both use `northlight-emission.bin`. On D3D11, particle lights also need `northlight-spell-fog-d3d11.bin`.

| Shadows | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Sun and moon shadows from terrain and buildings | Yes | Yes | Yes | Yes | Yes |
| Optional screen-space contact shadows from the sun and moon | Yes | Yes | Yes | Yes | Yes |
| Soft edges and fine detail near the player | Yes | Yes | Yes | Yes | Yes |
| Moving shadows from characters and mounts | Yes | Yes | Yes | Yes | Yes |
| Nearby grass casts shadows | Yes | Yes | Yes | Yes | Yes |
| Scenery and characters cast shadows under lamps | Yes | Yes | Yes | Limited | Yes |
| Shadows from held lights in the world | Yes | Yes | Yes | Limited | Yes |
| Hide the game's terrain shadow layer | Yes | Yes | Yes | Yes | Yes |
| Hide or lighten round shadows under characters | Yes | Yes | Yes | Yes | Yes |

- **Contact Shadows** are on in Quality and off in Balanced and Performance. With Northlight world shadows active, enable them under **Light & shadows → World shadows**. Only visible surfaces contribute.
- **Stock Vulkan** requires the game's **Shadow Quality** at **0** for Northlight directional shadows. Local shadows update animated casters on up to 48 cube faces per frame. Static cutouts use the same coverage data as directional shadows when the cache supplies it.
- **Local light shadows** require world shadows, local lights and positive light and shadow limits. They can run with directional strength at zero. Enable **Character shadows** for moving characters to cast shadows under lamps.
- **Quality** keeps light from weapons and equipment on. **Held light shadows** are off in every preset. Nearby walls and characters do not block these lights until you enable **Held light shadows** under **Advanced → Light & shadows → Local light shadows**. This can be costly in crowds. It requires **Equipment and effect lights** and **Local light shadows**. If a hand blocks a torch, increase **Held light caster gap (cyd)**. Each unit is a hundredth of a yard.
- **Grass shadows** require character shadows. Quality enables both by default. Stock Vulkan checks the blade texture and distance fade. Grass uses the remaining budget on already scheduled lamp faces.

## Sky, fog and weather

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Enhanced sun and moon, regional sky colours | Yes | Yes | Yes | Yes | Yes |
| Forever sky and atmosphere profiles | Yes | Yes | Yes | Yes | Yes |
| Aurora glow | Yes | Yes | Yes | Yes | Yes |
| Moving cloud shadows on the ground from `SkyCloudCoverage` | Yes | Yes | Yes | Yes | Yes |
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

**Cloud shadows.** Enable **Enhanced sun, moon & sky** under **Sky & weather → Sky & foliage**. Turn on **Advanced** and adjust **Sky cloud cover (%)** (`SkyCloudCoverage`) for moving shadows in sunlight and moonlight. At 0% this extra shading disappears. The game's own clouds remain visible and can still shade the landscape. The legacy `SkyClouds=1` setting no longer adds a visible cloud layer.

**Visible clouds on Native VK.** The source-linked client has its own `skyClouds` console variable. Set it to `1` for volumetric clouds or `0` for the original clouds. Northlight's independent `SkyCloudCoverage` drives shadows on the ground, probe lighting and underwater caustics.

**Low fog banks.** With **Advanced** on, open **Sky & weather → Global fog and haze**. Enable **Atmospheric fog** and use **Drifting fog banks** (`FogClouds`) to control the low banks independently of cloud cover.

**Heat shimmer** has seven switches under **Surfaces & water**. Model fires require local lights and a nonzero light limit. Fixed scenery works with local lights off. The lava switch affects visible Tideglass magma, including fel lava. Edit [northlight-heat-shimmer.json](../client-config/northlight-heat-shimmer.json) beside the executable to change model names, fixed positions or ranges in yards. Restart the client after editing. Missing or invalid JSON disables model and fixed sources while lava keeps its default range.

**Weather depends on the scene.** On stock Vulkan, reading the client's weather helps drive the lens. The layer can also recognise precipitation draws. Spell fog changes how a spell blends into the distance. It can work even where the spell emits no light.

## Surfaces and foliage

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Generated normal detail on terrain and buildings | Yes | Yes | Yes | Preview | Yes |
| Surface detail on grass and models | Yes | Yes | Yes | Preview | Yes |
| Parallax relief and texture self-shadowing | Yes | Yes | Yes | Preview | Yes |
| Geometry displacement on eligible surfaces | Yes | Yes | Yes | Limited | Yes |
| Darkening in cracks and recesses | Yes | Yes | Yes | Preview | Yes |
| Tree canopy lighting and light through crowns | Yes | Yes | Yes | Preview | Yes |
| Weather-dependent terrain sheen | Yes | Yes | Yes | Preview | Yes |
| Sun, moon and local lamp glints on solid surfaces | Yes | Yes | Yes | Preview | Yes |
| Wet stone, snow and ice highlights | Yes | Yes | Yes | Preview | Yes |

Use **Surfaces & water** for relief. Displacement can change a silhouette. Parallax changes the apparent depth within a texture. The material mode, distance and type of surface determine how much detail appears.

- **Stock Vulkan displacement** works on eligible opaque building surfaces with tessellation support. Set `Effects=1`, `AutoBump=1`, `AutoBumpWalls=3` and a positive `AutoDisplacementStrength`, then restart. The [Materials preview](#stock-vulkan-preview) extends relief and displacement to compatible terrain, walls, grass and models. Unsupported draws keep their original geometry. Native VK also needs matching tessellation shaders.
- **Tree lighting** needs **Enhanced sun, moon & sky**. Use **Forever** for the widest coverage. Stock Vulkan also needs the Materials preview and a recognised canopy texture.
- **Surface highlights** use the **Forever** profiles. D3D11 also needs **Material detail**, positive **Normal map strength (%)** and a matching `northlight-materials-d3d11.bin`. On D3D11, moonlight glints appear on terrain and one nearby lamp can add highlights. Tideglass has a separate switch for water highlights.

## Water and reflections

**Moving shorelines** affect shallow outdoor terrain. Deep water, steep banks, indoor pools, lava and slime keep their usual waterline. Keep `Surface`, `WaveStrength` and `ShoreWaves` above zero in the `[Water]` section of `water.ini`. If terrain or liquid data is missing, the usual water surface remains visible. Use a matching proxy and water core on D3D9.

These rows assume **Tideglass 0.2.0** is installed and enabled. A D3D9 install without Tideglass keeps the game's liquids. For Native VK, include [the matching Tideglass shader inputs](native-vulkan.md#2-build-the-renderer-and-x64-client) when building the client.

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Waves, refraction, shore and crest foam | Yes | Yes | Yes | Yes | Yes |
| Moving shoreline and drying sand ([0.4.1](changelog.md#water-and-reflections)) | Yes | Yes | Yes | Yes | Yes |
| Sky reflections | Yes | Yes | Yes | Yes | Yes |
| Reflections of terrain and buildings outside the view | Yes | Yes | Yes | Yes | Yes |
| Moving characters in reflections | Yes | Yes | Yes | Yes | Yes |
| Reflections of moving ships and zeppelins outside the view | Yes | Yes | Yes | Yes | Yes |
| Ship wakes | Yes | Yes | Yes | Yes | Yes |
| Contact ripples from swimmers and objects | Yes | Yes | Yes | Yes | Yes |
| Rain rings on water | Yes | Yes | Yes | Yes | Yes |
| Nearby rings follow individual rain impacts | Yes | Yes | Yes | Yes | Yes |
| Reflective puddles that fill and dry on land | Yes | Yes | Yes | Yes | Yes |
| Fine highlights from the sky and lamps | Yes | Yes | Yes | Yes | Yes |
| Moving caustics on the bottom, walls and the underside of bridges | Yes | Yes | Yes | Yes | Yes |
| Underwater scenery, visibility and daylight | Yes | Yes | Yes | Yes | Yes |
| Regional slime colour and strength | Yes | Yes | Yes | Yes | Yes |
| Magma surface and glow | Yes | Yes | Yes | Yes | Yes |
| Heat shimmer above fire and lava | Yes | Yes | Yes | Yes | Yes |
| Tideglass edge smoothing | Yes | Yes | Yes | Yes | Yes |

**Light reflected from water.** Set `Caustics` in `water.ini` from 0 to 4. With `CelestialEffects` enabled, `SkyCloudCoverage` can dim this light by up to 85% even when the cloud artwork is hidden. Shadows on the bottom require current shadow maps. Light reflected onto walls and bridges needs both maps and measured water levels. The underside of a bridge directly over water can catch light from sunlit water up to 10 yards to either side.

### When only the sky reflects

Enable **Reflect scenery** under **Surfaces & water → Reflections**. Check the following settings in the `[Water]` section of `water.ini` if you have carried over an older configuration.

- **D3D9** uses `ReflectionProducer=3` for cached scenery outside the view. Keep `ScreenReflections=1` and `ReflectionScenery=1`.
- **D3D11** exposes **Reflect scenery** in ReShade. Turning it on clears an old `ScreenReflections=0` override. Remove `ReflectionProducer=2` if it still forces sky only.
- **Stock Vulkan** also needs **Screen reflections**. With **Advanced** on, set **Reflection source** to **World** for cached scenery and moving characters. Enable **Underwater scenery** for cached scenery below the surface. **Host view** uses the visible scene. **Sky** skips scenery.
- **Native VK** needs both `ScreenReflections=1` and `ReflectionScenery=1`. Here too, `ReflectionProducer=2` forces sky only.

### Other water questions

- **Stormwind canal walls stay dark.** Rebuild `northlight-liquids-d3d11.bin` with `scripts/build_d3d11_liquids.py` for D3D9 x64, D3D11 and the VK layer. Older files omit outdoor building water. D3D9 x86 and Native VK query the client for water levels.
- **Fog banks are missing from reflections.** On the VK layer, enable **Screen reflections** and choose **Host view** or **World** with scenery enabled to see drifting fog banks reflected in water. Slime skips these reflections.
- **A ship leaves a wake but has no reflection.** Wakes need only a track of positions. Off-screen hull reflections require the ship's pose and its model in `world-cache/transports`. D3D11 and stock Vulkan share the transport model cache, placement and nearest-hit test. The wake remains visible while the mesh loads.
- **Some ripples are missing.** D3D11 uses visible depth crossings. D3D9 x64 and the layer compare moving actors with nearby liquid tiles. The x86 water core samples the client directly. Turn on **Contact ripples** to restore the saved strength.
- **Rain rings** have their own strength control. D3D9 x86 [reads individual splashes from the client](../tideglass/src/client/engine.cpp). D3D9 x64 [captures the game's rain draws](../src/water/tideglass_rain_packets.h). Distant rings can still be simulated.
- **A puddle loses a reflection when you turn.** Puddles trace the visible scene and fade towards the sky at the edge. A river can still reflect a building behind you.
- **Shorelines or liquid types are wrong.** The VK layer uses `northlight-liquids-d3d11.bin` beside the executable for shore distances, contact ripples, slime, magma and the water plane used by character reflections. The D3D11 installer and the x64 D3D9 installer with Tideglass can build this file from your game archives.

### Stock Vulkan preview

Use the [stock Vulkan installer](x64-vulkan-layer.md#build-and-install) and keep `gxDxgiPresent` at `0`. Tideglass follows `water.ini` without a launch option. To preview the full material path and grey quest-marker protection, open PowerShell in the game folder and launch the game from that window.

```powershell
$env:NORTHLIGHT_VKLAYER_EVIDENCE = 'Materials'
.\WowClient64.exe -vulkan
```

Keep `Effects=1` in `northlight-quality.ini`. Enable `AutoBump` and choose a mode for each surface family. Modes 1, 2 and 3 select normals, parallax and displacement respectively. Set `AutoCavity=1` for recesses, `Weather=1` for terrain sheen and `NameMask=1` for marker protection. Restart after changing geometry modes. To leave the preview, close the game and start it from a new shell without the variable.

## Colour, display and menus

| Effect | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Regional colour grading for day, dusk and night | Yes | Yes | Yes | Yes | Yes |
| Bloom in SDR | Yes | Yes | Yes | Yes | Yes |
| Preserve world names and nameplates | Yes | Yes | Yes | Yes | Yes |
| Special handling for grey quest markers | Yes | Yes | Yes | Preview | Yes |
| Weather on supported character selection backgrounds | Yes | Yes | Yes | Limited | Limited |
| Lighting and shadows on character selection backgrounds | Yes | Yes | Yes | Limited | Limited |
| scRGB HDR output on Windows | Yes | Yes | Limited | Limited | Yes |
| HDR10 output on Windows | Yes | Yes | Limited | Limited | Limited |
| HDR exposure adaptation and separate interface brightness | Yes | Yes | Yes | Limited | Yes |

**Grey quest markers** use a shared catalogue and colour treatment. Enable `NameMask=1`. D3D11 needs the matching marker data in `northlight-spell-fog-d3d11.bin`. The stock Vulkan preview checks the texture, blend and geometry before changing a draw. Ambiguous batches keep the native rendering. The source-linked client identifies the model and texture directly and draws protected markers before names.

**Character selection** depends on a recognised backdrop. D3D11 and both Vulkan paths support directional shadows, indirect light, fog, ambient occlusion and bloom independently of precipitation. D3D11 also shadows individual backdrop lamps. The stock layer places the captured mesh using the first bone, so animated parts can differ. The source-linked client uses a snapshot of the visible model sections.

**HDR on Windows.** Enable HDR in Windows for the display showing the game. Open **Display & engine** in Northlight. In the standalone panel, expand **HDR output**. **White point (nits)** adjusts the world and **UI brightness (nits)** adjusts the interface. Check the output mode after changing settings. Bloom can also appear in SDR.

- **D3D9** supports windowed or borderless output. With **Enable HDR** on, turn on **Advanced** to choose scRGB or HDR10 under **HDR color space**. With DXVK, x86 requires `CommandStream=1`. The [system D3D9 path](../src/proxy/hdr_presentation.h) requires a single-sample back buffer. See the [D3D9 HDR guide](../renderer/docs/experimental-hdr.md) for output checks and fallbacks.
- **D3D11** requires a windowed, single-sample swapchain and `Effects=1`. In ReShade's **Northlight** tab enable HDR, choose scRGB or HDR10, select **Save and apply** and restart. The HDR10 path requires a compatible 10-bit DXGI output.
- **Stock Vulkan** supports [experimental HDR](x64-vulkan-layer.md#experimental-hdr-presentation) on the native Vulkan presentation path. Keep `gxDxgiPresent` at `0`. Set `ExperimentalHDR=1` and `HDRColorSpace=0` for scRGB or `1` for HDR10 under `[Renderer]` in `northlight-renderer.ini` and restart. Check `WSI first present` for `scrgb=1` or `hdr10=1`. The layer estimates UI coverage, so translucent panels may differ from the selected UI brightness.
- **Native VK** also needs a compatible Vulkan surface. Save **Enable HDR** and [restart without the SDR override](native-vulkan.md#4-launch-vulkan). Both Vulkan paths prefer a matching HDR10 surface when requested, then try scRGB. If neither format works, the original output remains.

## Controls and presets

| Control | D3D9 x86 | D3D9 x64 | D3D11 | VK layer | Native VK |
| --- | --- | --- | --- | --- | --- |
| Settings | Ctrl+Shift+F11 | Ctrl+Shift+F11 | ReShade | Ctrl+Shift+F11 | Ctrl+Shift+F11 |
| Hold Compare to see saved settings | Yes | Yes | Yes | Yes | Yes |
| Change draw distance in game | Yes | Yes | — | — | Yes |
| Edit individual light emitters in the panel | — | — | — | Yes | — |
| Keep native lights active when their source leaves the view | Limited | — | — | — | Yes |
| Expand the client's light slots per model or terrain chunk | Limited | — | — | — | Limited |
| CPU and GPU timings by effect family | Yes | Yes | Yes | Yes | Yes |
| [Automatic CPU scaling for indirect lighting](development.md#cpu-workers-on-windows) | Yes | Yes | Yes | Yes | Yes |
| Accelerated client engine mode | Limited | — | — | — | — |

- **Index** opens on **Overview**. Search by label or INI key with **Ctrl+K**. **Advanced** reveals more controls. Use **Revert** to discard edits or **Save** to keep them. An **R** means restart. See the [settings guide](../renderer/docs/settings-menu.md).
- **Performance.** Turn on **Advanced**, open **Performance → Cost by family** and expand a family to inspect its passes. Effects drawn together share one measurement. GPU results can arrive several frames late. A partial result omits some passes and `n/a` means no measurement.
- **First launch.** In **Sky & lighting**, try **Default** or **Forever** with a **Colour correction** profile. **Vibrant** and **Atmospheric** appear when their preset files are installed and valid. **Save and continue** saves the quality preset, sky and profile together.
- **D3D11** offers **Preview** in the ReShade tab. Hold **Compare** to view the saved settings. Leaving the tab cancels the preview. **Save and apply** commits the changes, including water presets. HDR output mode changes need a restart.
- **D3D9** offers **Game default** or 250 to 10,000 yards in steps of 250. **Accelerated** is optional on the original Windows build 12340. Select it under **Overview → Game engine**, save and restart.
- **Stock Vulkan** offers **Advanced → Light & shadows → Light emitters** for individual fixtures with matching metadata. Adjust intensity and distance or exclude the emitter's own model. Torches and lanterns carried by NPCs are listed by colour and edited per type, not one by one.
- **D3D9 x86 and Native VK** offer **Keep off-screen lights** and **Expand native light slots** under **Advanced → Display & engine → Renderer & distance**. Restart after changing either switch. On x86 these features require a recognised build 12340 client with **Standard** or **Accelerated** engine mode. Native VK needs compatible shaders for extra slots.

On supported shaders, you can adjust the native limits in game from 4 to 8 lights per model or building and 3 to 8 per terrain chunk. These limits are separate from Northlight's total light and shadow budgets.

### What changes with a preset?

**VBAO** is the Quality preset's [ambient occlusion method](../renderer/docs/ao-methods.md) on all five renderers. Choose it in the settings panel or set `AOMethod=5`. High, Medium and Low use the same [32-sector visibility calculation](../shaders/ao_vbao.hlsl) across renderers.

These are the [shared graphics defaults](../src/core/quality_settings.h) and [water settings applied by the panel](../src/settings/settings_schema.h) where supported. Overrides and regional profiles can change the result. Setting `Preset` in `northlight-quality.ini` alone leaves `water.ini` unchanged. The stock Vulkan [Materials preview](#stock-vulkan-preview) still requires its launch option.

| Setting | Quality | Balanced | Performance |
| --- | --- | --- | --- |
| Ambient occlusion method and quality | VBAO High | HBAO+ Medium | SSAO Low |
| Contact shadows and equipment lights | On | Off | Off |
| Held light shadows | Off | Off | Off |
| Character shadow distance | 40 yd | 35 yd | 20 yd |
| Local light shadow distance | 48 yd | 36 yd | 24 yd |
| Soft shadow edges and fine character shadows | On | On | Off |
| Grass shadows and dynamic GI probes | On | Off | Off |
| Cloud shadow coverage | 32% | 32% | 0% |
| Local light scatter in fog | 100% | 75% | 0% |
| Indirect light distance | 76 yd | 52 yd | 36 yd |
| Maximum local lights | 64 | 40 | 24 |
| Maximum shadowed local lights | 64 | 40 | 16 |
| Drifting fog banks, spell fog and heat shimmer | On | On | Off |
| Rain, snow and sand on the lens | On | On | Off |
| Surface detail on eligible geometry | Displacement | Parallax | Off |
| Texture self-shadowing and light through tree crowns | On | Off | Off |
| Cavity shading and tree canopy lighting | On | On | Off |
| Water reflections | Full resolution | 75% resolution | Sky only |
| Fine water and slime highlights | On | Off | Off |
| Water and slime shore waves, caustics and puddles | On | On | Off |
| Contact ripples, rain ring strength and underwater daylight | On | On | Off |
| Tideglass edge smoothing where supported | On | On | Off |

**Water preset** under **Surfaces & water** changes water independently. Where available, **Ultra** adds finer scenery and extends reflection distance beyond Quality. On stock Vulkan, the GPU budget can reduce [reflection tracing resolution](../src/vklayer/tideglass_reflection.inl) to 75% or 50% while the final water image stays at full resolution.

### Platform and driver limits

- **System D3D9 on Windows.** The renderer needs readable scene depth. With INTZ but no RESZ, set `SET gxMultisample "1"` in `WTF/Config.wtf`. Native multisampled depth also requires RESZ.
- **[Linux with Wine or Proton](../README.md#install-on-linux-wine-or-proton).** The package uses the Windows D3D9 renderer through DXVK. The game must load the local `d3d9.dll`. In-game coverage on Linux is unverified.
- **[macOS with WoWSilicon](../README.md#install-on-macos-wowsilicon).** Use its DXVK patch and the preloaded D3D9 module. The Windows HDR and engine options above apply only to the listed Windows builds.

## How to verify a row

Start with the [release notes](release%20notes/release-0.4.1.md) for the install path and the [changelog](changelog.md) for changes since the last download. Check the renderer that actually draws the effect before changing a cell.

| Path | Implementation and evidence |
| --- | --- |
| D3D9 | [World effects](../src/world/world_renderer.h), [AO and colour bounce](../src/proxy/device_frame_effects.inl), [x86 light options](../src/proxy/renderer_backend_windows.h), [water handoff](../src/proxy/device_tideglass.inl) |
| D3D11 | [Coverage and image tests](x64-d3d11.md#coverage), [add-on](../src/d3d11/d3d11_addon.cpp), [water](../src/d3d11/d3d11_water.h), [puddles](../src/d3d11/d3d11_puddles.h) |
| Stock Vulkan | [Feature switches](../src/vklayer/vklayer_logic.h), [settings mapping](../src/vklayer/shared_quality.h), [water settings](../src/vklayer/water_frame_settings.h), [comparison tracker](x64-vulkan-parity.md), [individual keys](vulkan.parity.keys.md) |
| Native Vulkan | [Build guide](native-vulkan.md), [client integration patch](../scripts/integrations/wowdecomp/northlight-x64.patch), [rendering and water paths](architecture-tideglsss.md) |

When updating this guide, check the release revision, required assets and normal launch settings separately. Use **Preview** for features that require an experimental launch option on stock Vulkan. Use the Vulkan comparison tracker for visual differences and capture results.
