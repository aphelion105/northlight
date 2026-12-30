<a name="northlight-041--tideglass-020"></a>

# Northlight Plus 0.4.1 (Tideglass included)

[Quick summary](whats-new-0.4.1.md) · **[What changed since 0.3.218.17](#what-changed-since-0321817)** · Released November 29, 2026 · Updated December 30, 2026

**[Download for the original Windows client](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip)** · [All editions](#choose-your-download) · [Installation](#install-or-upgrade) · [Known issues](#compatibility-and-known-issues)

[Highlights](#highlights) · [Tagged changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#what-changed-since-0321817) · [Commit history](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-history.md)

`[A]` Added · `[F]` Fixed · `[C]` Changed · `[R]` Removed · `[P]` Performance · `[!]` Action needed

### December 30 update

`[!]` **Already on 0.4.1?** Close WoW, download a fresh ZIP for your edition and rerun its installer. The filenames are unchanged. Keep your settings and world cache. If you build your own client, download the updated [Native Vulkan kit](#building-your-own-client).

- `[A]` **[Moving shorelines](#water-and-reflections).** Waves run up a beach, retreat and leave a band of wet sand that gradually dries. Tideglass now does this on both D3D9 editions, D3D11 and both Vulkan renderers.
- `[A]` **[Visibility bitmask ambient occlusion](#settings-and-display).** Try **VBAO** on any renderer to let light through gaps under railings and fences. Quality now uses VBAO High. Balanced uses HBAO+ Medium and Performance uses SSAO.
- `[A]` **Water and fire.** Watch sunlight move across the bottom of a canal, the walls beside it and the underside of a bridge. Shadows and cloud cover dim the light. Under **Surfaces & water**, choose which fires, forges and lava pools produce **Heat shimmer**.
- `[F]` **Characters and lamps.** Close-up lighting and shadows follow moving characters more closely. Rows of identical lamps keep their individual glow and shadows. On the Vulkan layer, a moving torch no longer leaves a patch of light behind its owner.
- `[C]` **HDR.** Small bright lights and black borders have less effect on exposure. Bright skies and auroras keep more of their colour through fog and water. Translucent interface artwork blends more like the original game. The stock [Vulkan layer](#vulkan-on-the-stock-client) adds experimental scRGB output.
- `[P]` **Travel and loading.** The Vulkan layer drops stale indirect lighting on a map change and keeps the game's terrain shadows until replacement coverage is ready. D3D11 can update neighbouring light probes together. Tideglass skips searches for reflections hidden by fog or nearer scenery.
- `[C]` **Settings and performance.** Hover over controls for an explanation. Saving takes priority over queued previews. Expand **Performance → Cost by family** to compare CPU and GPU costs per pass. Missing GPU samples no longer count as cheap frames on the Vulkan layer.
- `[F]` **Installer.** The installer checks the files behind a saved world cache and repairs incomplete updates while reusing verified data. On x64, see [local liquid data](#vulkan-on-the-stock-client) if Stormwind's canal walls stay dark.

### December 28 update

- `[F]` **Indoor lighting.** In an inn, the light on your character, nearby NPCs and furniture now matches the walls and floor. Lantern glass keeps its glow. This works on D3D9, D3D11 and Vulkan.
- `[C]` **[Lamp lighting](https://github.com/aphelion105/northlight/pull/155).** Street lamps and indoor lanterns now cast more consistent light across D3D9, D3D11 and the Vulkan layer. On D3D11, lantern glass no longer casts a shadow from its own flame, and light falls on the correct surfaces.
- `[F]` **Weather and fog.** Changing weather no longer makes fog and outdoor lighting flicker. Use [Point light scatter](#sky-clouds-and-fog) to adjust the glow around lights in fog.
- `[A]` **[Contact Shadows](#lighting-and-shadows).** D3D9 on x86 and x64, D3D11 and both Vulkan editions can now draw short shadows beneath boots, wheels and posts. Quality enables this effect. Toggle it under **World shadows**.
- `[P]` **Stock Vulkan.** Lamp shadows flicker less, and Tideglass pauses when water is out of sight. The **Performance** panel shows GPU times more reliably at high frame rates.

### December 27 update

- `[P]` **Multicore rendering on Windows.** D3D9 on x86 and x64, D3D11 and both Vulkan editions now share the same CPU settings for indirect lighting. Large scenes can use more cores automatically. [How to control CPU use](#crowds-and-travel)
- `[C]` **Stock Vulkan.** Tideglass now runs by default. You can remove `NORTHLIGHT_VKLAYER_EVIDENCE=Tideglass` from your launch settings. Water stays visible as you turn, and fog banks appear in reflections.
- `[A]` **Night lighting.** Lit windows now cast light onto nearby walls and streets on D3D9 and D3D11 as well as stock Vulkan. On Vulkan, NPC torches and lanterns cast shadows again. You can adjust their brightness and reach in **Light emitters**.
- `[A]` **First launch.** Preview colour correction with either sky style. Save the look together with your quality preset or keep your existing settings.
- `[C]` **64-bit Windows.** D3D9, D3D11 and stock Vulkan now find the camera and world data at launch without a separate catalogue of client builds.

<a name="highlights"></a>

### Highlights

- `[C]` **Light and shadow.** Watch a cloud's shadow move across a road or a ridge cut off the last light in a valley. Indoors, light bounces into rooms while shaded corners stay dark. Torches can cast shadows as you move.
- `[A]` **Regional appearance.** Start with **Vibrant** or **Atmospheric** and edit the sky, fog and colours of a single region. Hold **Compare** to check it against your saved settings.
- `[C]` **Water and weather.** Ships appear in the water alongside their wakes, and swimmers leave spreading ripples. Raindrops merge into trails on the lens and puddles reflect the world around you.
- `[P]` **Original Windows client.** Try **Accelerated** mode in crowded cities. After a teleport, lighting and shadows return around your character first.
- `[A]` **64-bit Windows.** Alongside Direct3D 9, you can now run Northlight on the stock client through a Vulkan layer or a Direct3D 11 ReShade add-on.

> `[!]` **Allow time for a cache rebuild.** Keep your settings and existing world cache. A full outdoor build can take **20–40 minutes**, plus time for the dungeons and raids you select. If the build stops, rerun the same installer to resume.

[Water](#water-and-reflections) · [Lighting](#lighting-and-shadows) · [Sky and weather](#sky-clouds-and-fog) · [Regional appearance](#regional-appearance) · [Settings](#settings-and-display) · [Crowds and travel](#crowds-and-travel) · [Performance measurements](#performance-measurements) · [Build your own client](#building-your-own-client)

<a name="choose-your-download"></a>

## Choose your download

Match the edition to the **game executable and graphics mode**. If you launch `Wow.exe`, choose **Windows x86** even on 64-bit Windows.

| Your client | Download | Launch |
| --- | --- | --- |
| Original Windows client | **[Windows · x86](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip)** | `Wow.exe` |
| Windows x64 · Direct3D 9 | **[Windows · x64](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows-x64.zip)** | `WowClient64.exe -d3d` |
| Windows x64 · Vulkan | [Vulkan layer](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Vulkan.zip) | `WowClient64.exe -vulkan` |
| Windows x64 · Direct3D 11 | [ReShade add-on](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-D3D11.zip) | `WowClient64.exe -d3d11` |
| Linux · Wine or Proton | [Linux](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Linux.zip) | WoW under Wine or Proton |
| Apple Silicon · WoWSilicon | [macOS](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-macOS.zip) | WoWSilicon with its DXVK patch |

All seven downloads, including the [Native Vulkan build kit](#building-your-own-client), use the same [0.4.1 source](https://github.com/aphelion105/northlight/tree/v0.4.1). The [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) lists the exact revision, file sizes and SHA-256 hashes.

<a name="install-or-upgrade"></a>

## Install or upgrade

1. **Close WoW.** Download a fresh copy of your edition and extract the ZIP outside the game folder.
2. **Run the installer.** On Windows, run **Install.cmd** and select the folder containing the game executable. For D3D11, install [ReShade with full add-on support](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md) first. On Linux, run `bash install.sh`. On macOS, open **Install Northlight.command**.
3. **Keep your existing data.** The installer preserves saved settings, regional presets and dungeon choices. From 0.3.218.17, expect it to refresh terrain, models, lighting and selected instances. The first visit to an area can take longer while Northlight prepares materials and reflections.
4. **Open settings in game.** Press **Ctrl+Shift+F11** on D3D9 or Vulkan. On D3D11, open **Northlight** in ReShade. If setup offers **Skip**, choose it to keep your current configuration.

**Ship and zeppelin reflections** need transport models. The installer adds missing models to a current local cache. If your prebuilt cache lacks this data, use an updated archive or rebuild locally. With Tideglass enabled on x64 D3D9, the installer also builds water levels and shoreline data from your game files.

**Windows D3D9** now shows the target folder and options before installation. It checks for a running game in that folder, recognises compatible DXVK files and lets you keep the system renderer or omit Tideglass. Native and legacy installs skip adding bundled DXVK binaries. Use `--backend` to override detection. The game executable stays unchanged.

**Cache changes.** The installer builds maps in parallel and shares models between continents and instances. The refresh includes local lights, fog, sun and moon data, and the light sources identified in your game archives. Once the inputs match, subsequent installs reuse that work.

<details>
<summary>Already on an earlier 0.4.1 build?</summary>

If you last updated on December 22 or earlier, allow time for the full cache refresh. The installer reuses current data and adds any missing ship and zeppelin models.

If you installed **Northlight Scene Warm-up** manually with an early Native Vulkan kit, disable it in **AddOns**. The D3D9 and stock Vulkan installers remove unmodified copies. The automatic camera turn and black screen on entering the world are gone.

**Stock Vulkan.** Run the new installer to update the layer and its manifest together. Early `ao.ini` and `debug.ini` settings no longer control effects. Reapply them in the panel, which now shares `northlight-quality.ini`, `northlight-renderer.ini` and `water.ini` with D3D9. The layer uses `northlight/northlight.debug.ini` for diagnostics and writes `northlight/northlight.vulkan.log`. [Vulkan settings](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#settings)

</details>

<a name="what-changed-since-0321817"></a>

## What changed since 0.3.218.17

[0.3.218.17](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.17) shipped two Windows D3D9 packages with Tideglass 0.1.0. **0.4.1** keeps both, expands Tideglass and adds D3D11, a Vulkan layer, a Native Vulkan build kit and Linux and macOS downloads. Choose the [edition for your client](#choose-your-download).

The changes below cover the November 29 release and all updates through December 30. For a side-by-side summary, see the [upgrade comparison](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#what-changed-since-0321817). For a different starting point, see [lepola's 0.3.218 beta](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md).

<a name="water-and-reflections"></a>

### Water and reflections

**On a gently sloping beach**, watch the water climb the bank and retreat over the shallows. Wet sand darkens and then dries. Steep banks, deep water and indoor pools keep their usual surface. On D3D11, exposed sand keeps the scene fog and foam fades as water turns to regional slime.

Keep `Surface`, `WaveStrength` and `ShoreWaves` above zero under `[Water]` in `water.ini`. Under **Surfaces & water**, set **Shore waves** to zero to turn off the beach effect (`ShoreWaves=0`). **Advanced** has a separate **Slime shore waves** control (`SlimeShoreWaves=0`). Update the D3D9 proxy and Tideglass core together. Without matching terrain and liquid data, Tideglass keeps the usual water surface. See [local liquid data](#vulkan-on-the-stock-client) for the x64 client.

**Under a canal bridge**, look up at the moving light reflected from the water below. **Caustics strength** ranges from 0 to 4 and defaults to 1. Set it to 0 to turn the effect off. Sunlight on walls and bridges needs shadow maps and a known water level. Lava and slime no longer reflect sunlight onto nearby scenery.

**At Valgarde**, watch the ferry cross the harbour. The reflection follows the ship even when the server controls its movement. Both Windows D3D9 clients can reflect passing transports. On newer x64 clients, Northlight finds the ship, water and material data again.

**At a cave entrance**, look for the room beyond the opening in the reflection. Tideglass now keeps interiors behind wide openings in distant reflections and skips sealed rooms. Reflected hills fade with the zone's fog. A missing texture on a small prop no longer takes the entire shoreline with it.

**Under Surfaces & water**, try **Ultra** for full-resolution reflections, **Far** distance, detailed scenery and fine highlights where supported. Turning off **Reflect scenery** keeps the sky in the water. **Contact ripples** has its own switch, so you can turn it off without losing your strength setting. Slime has regional settings, and magma has its own shading and glow.

On **D3D9 x86 and x64**, puddles fill during rain and dry gradually afterward. They reflect buildings and trees visible on screen, with sky beyond the edge of the view. This works on system D3D9 and both bundled DXVK versions. Open **Surfaces & water → Water surface → Puddle strength** to adjust the effect. **Advanced** also lets you change how quickly puddles fill and dry.

Character reflections now meet the moving waterline. Ripples spread after a character or object has moved on. On x64 D3D9 and the Vulkan layer, nearby rings follow actual raindrop positions when the game supplies them. Distant water still uses simulated rings.

**Underwater**, the surface, scenery and foam render again on native D3D9 hardware with tighter shader limits, even if you log in underwater or reset the display. Indoor pools pick up light from lamps and nearby surfaces. You can adjust underwater scenery and daylight separately on supported renderers.

**At Ratchet Harbour**, watch a ship pass the quay, then dive under the boats and look up through the foam. On [stock Vulkan](#vulkan-on-the-stock-client), try turning the camera at the waterline. Waves stay visible at shallow angles, the terrain no longer flickers and wading leaves a single set of rings.

On the **Vulkan layer**, reflections check nearby scenery first. After 30 frames with no liquid visible, Tideglass pauses its water effects. When you turn back, you may see the game's water for a few frames while Tideglass resumes.

<a name="lighting-shadows-and-weather"></a>

<a name="lighting-and-shadows"></a>

### Lighting and shadows

**Contact Shadows** fill small gaps between an object and the ground. Try standing beside a fence post in sunlight or moonlight and compare the shadow at its base. Only surfaces visible on screen can cast these extra shadows.

Quality enables this effect. Balanced and Performance leave it off. With Northlight world shadows active, open **Light & shadows → World shadows** and toggle **Contact Shadows**, or set `ContactShadows=0` to turn it off under `[Quality]` in `northlight-quality.ini`. This works on both D3D9 clients, D3D11, the Vulkan layer and Native Vulkan. It leaves local lamp lighting unchanged.

**Near a fire**, open **Surfaces & water → Heat shimmer** to choose which sources distort the air. Model fires need local lights and a nonzero light limit. Fixed sources and visible Tideglass lava can work with local lights off.

**Inside an inn**, the walls and floor now receive more bounced light. As you walk in from the street, your character, the innkeeper and nearby barrels pick up the same indoor lighting. The far side of the room can stay darker than the doorway, even when the original textures contain painted light. By default, **Retained room light (%)** keeps at least 20% of the original light in fully shaded rooms. Lamps and reflected light still contribute separately.

- **GI influence** now affects how much indirect lighting darkens indoor surfaces.
- **Baked lighting blend** controls how much of that correction applies to surfaces with built-in lighting.
- **Preserve baked room light on static props** protects objects with their own distinct lighting. Characters and props that share the room’s lighting follow **Retained room light (%)**. Glowing details such as lantern glass stay bright. [Room lighting examples](https://github.com/aphelion105/northlight/blob/main/docs/investigations/inn-rigid-m2-room-fill-20261127.md)

**On a street with many lamps**, nearby lights can still brighten a wall indirectly even when the scene reaches your local light limit. Both D3D9 editions, D3D11 and the Vulkan layer now use the same rules for lamp brightness and bounced light. On the Vulkan layer, fog follows the flicker of the flame without amplifying it.

**Around town**, the hanging lantern in the Wintergarde inn now shines from its flame. Dalaran's fountain and portal lights spill less onto surrounding stone. Corrected misplaced lamps, floating lights and overly bright surfaces in places including Scholomance, the Nexus, the Botanica and Utgarde Pinnacle. [World light catalogue](https://github.com/aphelion105/northlight/blob/main/docs/investigations/world-light-catalog.md)

**In Stormwind's Trade District**, street lamps built into the buildings now light the pavement. Swinging lanterns light the ground while their posts cast shadows. The cache also restores lights on Oracle lamps in Sholazar Basin and removes floating lights from Dun Morogh caves and the Hyjal ruins.

**At dusk**, light from glowing windows spreads across nearby walls and paving on D3D9, D3D11 and the Vulkan layer. It fades with the in-game clock, even if you stand still. Street lamps keep priority when many windows are visible. This effect needs an up-to-date lights cache.

Shop signs, notice boards and banners placed by the server can cast shadows after they leave the screen. A lantern's frame still casts a shadow, but its own glass no longer blocks its light as you turn. On D3D9, turn on **Advanced** and enable **Held light shadows** under **Light & shadows** to let carried torches cast shadows.

**Held light caster gap** sets how close a shadow caster can be to a held light. The default gap of 0.4 yards helps keep a torchbearer's own hand from darkening the scene. Held lights share the shadow limit with street lamps.

**Outdoors**, moving characters and props stay in indirect light. Detailed shadows retain hands and weapons. Grass in front of a model keeps its own light. Distant ridges block direct sunlight and moonlight while leaving the valley's ambient light intact.

**Under trees**, light shines through the crowns with either **Default** or **Forever** on x64 D3D9 and D3D11. Keep **Enhanced sun, moon & sky** on. On x86, choose **Forever**.

**As the sun sets**, D3D9 keeps the game's shadows until a directional light and both its shadow maps are ready. The moving aurora no longer interrupts indirect lighting updates. Lamp posts outside the range set for character shadows can still cast local shadows.

<a name="sky-clouds-and-fog"></a>

### Sky, clouds and fog

**Watch a cloud pass over a road.** The shadow changes both direct light and the light bouncing off the road. Clouds can cover the sun and moon independently. At twilight, each contributes according to how much of its disc is visible. When both set, lamps and ambient light remain.

Lightning in supported skies briefly lights nearby surfaces and casts shadows. Cloud shadows and low fog banks have separate controls.

- `[R]` **Procedural clouds.** D3D9, D3D11 and the stock Vulkan layer no longer draw the extra cloud layer or use `SkyClouds=1`. Compatible skybox clouds still shade the landscape. Native Vulkan uses the client's `skyClouds` setting for volumetric clouds.

On supported x64 D3D9 maps, **Default** follows the game's sun and moon. **Forever** uses its own paths and changing disc sizes, even when the client supplies only the world clock. The Tirisfal HD sky no longer shows a second sun. The HDR moon keeps its surface detail behind thin clouds.

With **Forever** and **Atmospheric fog**, the lower sky blends into distant ridges while stars stay visible above the horizon. Gaps between branches show fog at the right distance. Sun and moon shafts retain finer shadows from branches with fewer dark blocks. Roofs and tree trunks cut off glare as they cover the sun.

Fog and the light on outdoor objects stay steady as the weather changes. Torches, lanterns and street lamps cast a brighter glow in fog. Where several lights overlap, their combined glow has a brightness limit.

Under **Sky & weather → Global fog and haze**, adjust **Point light scatter (%)**. Start at the default of 100%, raise it to 200% for a stronger glow or set it to 0% to remove the glow while keeping nearby surfaces lit.

### Rain, snow and sand

Rain now bends the view through each drop. Beads join, run down the lens and shrink as their trails dry. Falling snow and snow on the lens share the same clumps. Melting snow leaves water, while branching frost and granular ice build up at the edges. On the Vulkan layer, the local world cache lets shelter block snowfall and nearby fires melt snow. Sand remains visible even when the layer cannot read back the scene colour.

Turning or riding forward moves loose drops, snow and windblown sand. Frost and settled dust stay in place. Enable **Advanced**, then turn off **React to camera movement** under **Sky & weather → Weather and wind** for wind and natural settling alone.

On supported x64 D3D9, D3D11 and stock Vulkan clients, rain and snow follow the game's current precipitation type and intensity. The renderer can fall back to visible weather particles. Rain stays visible over water and fog as textures load. On D3D9 and the Vulkan layer, turning away from the sun no longer makes a storm brighten suddenly. On D3D9 x86 and x64, rain streaks stay visible against fog and the sky.

<a name="regional-appearance"></a>

### Regional appearance

1. In **Overview → Appearance preset**, try **Vibrant** or **Atmospheric**. To load a shared preset, place its INI file in `appearance-presets/` before starting the game.
2. Turn on **Advanced** and pick a region in **Sky & weather**. Preview **Disc size** and adjust **Glow tint** and **Glow tint mix** for the halos. Use **Regional fog and contrast** to change fog colour, brightness and shadow contrast. **Fog strength** on D3D9 and D3D11 ranges from 0 to 4, with 1 as the default.
3. In **Colour & effects**, drag points on the tone curve and adjust vibrance or individual colours. You can give **Day**, **Dusk** and **Night** different looks.
4. Hold **Compare** in the standalone panel to see the saved look. Release it to return to the preview. Choose **Save** to keep your changes.

<a name="settings-and-display"></a>

### Settings and display

1. Preview **Performance**, **Balanced** or **Quality**, then choose **Continue**.
2. On **Sky & lighting**, pair the **Default** or **Forever** sky with a **Colour correction** profile. **Default** uses your local regional settings. Try **Vibrant** or **Atmospheric** if installed, or **Saved** to see your existing custom profile.
3. Use **Back** to compare quality presets with the same look. **Save and continue** applies all three choices. Closing setup before saving discards the preview.

On renderers without a sky selector, **Continue** saves the quality preset directly. Changing presets later adjusts indirect lighting, surface detail and supported reflections while keeping your sky style, display and engine settings.

On D3D9 and D3D11, a progress indicator shows shader preparation. Northlight can reuse prepared shaders on later visits. Shader preparation no longer requires a camera sweep.

**VBAO** is the sixth ambient occlusion method on both D3D9 editions, D3D11, the Vulkan layer and Native Vulkan. Select **VBAO** in the settings panel or set `AOMethod=5`. All five renderers support High, Medium and Low. The menu recognises numeric overrides. To disable AO, clear **Ambient occlusion** or set `ContactAO=0`. This leaves contact shadows available.

The graphics presets now choose different ambient occlusion (AO) methods, lighting ranges and water reflections. The numbers below are preset defaults. You can override individual settings.

| Preset | AO | Indirect light range | Local lights / shadowed lights | Material detail | Water reflections |
| --- | --- | ---: | ---: | --- | --- |
| **Quality** | VBAO High | 76 yards | 64 / 64 | Displacement and normals | Full resolution, scenery |
| **Balanced** | HBAO+ Medium | 52 yards | 40 / 40 | Parallax occlusion mapping | 75% resolution, scenery |
| **Performance** | SSAO Low | 36 yards | 24 / 16 | Off | Half resolution, sky only |

**Quality** and **Balanced** enable shore waves, caustics, puddles, heat shimmer and cloud shadows. **Performance** turns these off. Quality also enables fine water highlights and shadows from held lights where supported. SSAO uses the same sampling pattern at all quality levels.

**Switching presets in the menu** also sets supported water effects when you save. Editing only `Preset` in the INI keeps explicit overrides and water settings. On D3D11, use the ReShade setup screen to change presets or **Advanced** to choose **AO method** and **AO quality** separately.

With **Quality**, nearby stones can change shape as well as catch the light. On surfaces without displacement support, the renderer can use parallax mapping to give joints depth when viewed at an angle. **Performance** also disables spell fog and weather on the lens. Water presets apply where supported. You can adjust them separately under **Surfaces & water**.

| Goal | How to do it |
| --- | --- |
| Find a setting or INI key | Open **Index**, press **Ctrl+K** and pin frequently used controls to **Overview**. |
| Check an edit before saving | Hold **Compare** in the standalone panel, then review **Changes**. In ReShade, use **Save and apply**. |
| See farther on D3D9 | Under **Display & engine**, set **Draw distance** from 250 to 10,000 yards in steps of 250, or choose **Game default**. |
| Choose HDR output on D3D9 | In **Display & engine → HDR output**, enable **Advanced** and select **HDR10** or **scRGB**. Disable HDR to return to SDR. |
| Check effect costs | Enable **Advanced** and open **Performance** where supported. On D3D9, D3D11 and both Vulkan editions, expand **Cost by family** to compare current and peak CPU and GPU times in milliseconds for effects such as fog, local lights and Tideglass. CPU time covers recording and submitting graphics commands. Select **Reset** beside **Cost by family** to clear both peaks. |

**Finding your way around.** The panel identifies the active renderer. Each page remembers its scroll position and expanded groups. **Alt+Left** and **Alt+Right** move between pages. Turn on **Advanced** before searching for advanced controls. **Undo** removes one change, while **Revert** discards the draft. The old draw-distance checkbox carries over as 10,000 yards if it was enabled.

**HDR on Windows.** D3D9 now offers HDR10 (Rec. 2020 / PQ) alongside scRGB. Adjust the world white point and interface brightness separately to keep action bars readable during bright spells. Wide bloom has smoother edges. Native D3D9 restores minimap tiles and markers, and switching back to SDR keeps the scene and panel visible.

**Bright lights and gradients.** In HDR, **Emitter lighting (EV)** adjusts how strongly lamps and flames light nearby surfaces. **Reduce color banding** smooths subtle gradients. After a pause of two seconds or more, auto exposure starts from the new scene.

[Explore the settings](https://github.com/aphelion105/northlight/blob/main/renderer/docs/settings-menu.md)

<a name="crowds-and-travel"></a>

### Crowds and travel

**Multicore rendering on Windows.** On x86 and x64, D3D9 splits large meshes and shadow updates across CPU cores. D3D11 prepares captured character models and lamp shadows in parallel. The Vulkan layer shares the work of checking which triangles can cast shadows around each lamp. Small batches stay on one thread.

**Indirect lighting** uses the same [CPU settings](https://github.com/aphelion105/northlight/blob/main/docs/development.md#cpu-workers-on-windows) across those renderers and Native Vulkan. With at least eight physical cores available to WoW, Northlight can use two to four threads by default. Existing overrides take priority. To limit the lighting solver to one thread, set `GIThreads=1` under `[Quality]` in `northlight-quality.ini` and restart.

On the original Windows client (WoW build 12340), open **Overview → Game engine → Client engine optimizations**. Choose **Accelerated**, save and restart WoW. This mode reduces repeated work on animated models and particles. **Standard** remains the default. Choose **Off** to disable engine changes. [How the three modes work](https://github.com/aphelion105/northlight/blob/main/docs/development.md#windows-x86-client-engine-modes)

Large buildings load in smaller pieces. On the 32-bit client, Northlight restores light and shadows near the camera first after a loading screen. When memory runs low, reflections can reuse a smaller scene. In rooms with many lamps, unchanged shadows can be reused without reducing their resolution. The five existing ambient occlusion methods do less work, so you can keep your preferred method.

On x64 DXVK, turning towards many lamps in a crowd spreads new shadows over several frames. A newly visible lamp can gain its shadow a few frames later. On x86, the renderer frees old terrain and models earlier when you change continents. It can keep nearby lighting and shadows active with less free memory.

Northlight skips more work on objects hidden from the camera while retaining their visible shadows. On supported Windows CPUs with different L3 cache sizes, the 32-bit client can favour the larger cache on native D3D9 and in **Accelerated** mode with bundled DXVK. Set `NORTHLIGHT_CACHE_PLACEMENT=0` before launch to opt out.

### Direct3D 11 on Windows x64

The [ReShade add-on](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md) brings contact shadows, indirect light, local lights, regional fog and colour grading to the D3D11 client. Terrain, grass and animated characters can cast shadows. Materials use the textures in your game archives for surface detail. Tideglass can reflect buildings and characters outside the current view.

**At character selection**, supported backdrops now receive indirect light, shadows, fog, bloom and snow on the lens. In the world, grey quest markers keep their shading and transparency in fog. Setting shadow softness to zero now works on characters in sunlight and moonlight.

**Changing scenes.** Switching scenes discards pending character and particle captures, even when you return to the same scene right away. If an indirect lighting update fails, D3D11 retries after five seconds even when you stand still. A new map can trigger a fresh update immediately.

The installer rebuilds materials, spell fog data, liquid geometry and water colours from your MPQs. Open **Northlight** in ReShade and choose **Save and apply** to reload effects. Windowed scRGB HDR has separate interface brightness. Changing HDR output requires a restart.

<a name="vulkan-on-the-stock-client"></a>

### Vulkan on the stock client

Use the **Vulkan layer** ZIP for `WowClient64.exe -vulkan`. Its installer refreshes an existing Northlight world cache and sets `gxDxgiPresent=0` so effects and the overlay appear. Set in-game shadow quality to **0** for Northlight directional shadows.

**Experimental HDR.** Enable Windows HDR on the game's monitor. Keep `gxDxgiPresent=0`, set `ExperimentalHDR=1` under `[Renderer]` in `northlight-renderer.ini` and restart the game. This path supports scRGB only. Unsupported surfaces keep their original output. Coverage for coloured interface overlays is estimated. [Check whether HDR is active](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#experimental-hdr-presentation).

**Building surfaces.** Set `Effects=1`, `AutoBump=1` and `AutoBumpWalls=3` and restart the game to enable displacement on compatible opaque walls. This requires tessellation support.

**Available in normal play.** The layer shares the D3D9 settings files and supports bloom, regional skies, weather and fog. At twilight, the sun and moon can cast separate shadows. The aurora can colour bounced light. Local lights and global illumination (GI) no longer need an experimental switch. Press **Ctrl+Shift+F10** to toggle effects for the session. Switching them off restores the game's round shadows under characters.

**On the character screen**, supported backgrounds show rain, snow and snow on the lens. In the world, the layer suppresses duplicate rain mist. Fog banks can drift through the regional atmosphere, clouds fade into fog, and spell effects take on the fog colour at their own distance.

**Lamp shadows** no longer flicker away from buildings. Small lamps can reuse unchanged shadows, and the layer skips distant objects before reading their geometry. With effects on, the layer also spends less CPU time reading scene data. GPU timings no longer drop to zero at high frame rates.

**Glass and glowing objects** stay visible as you move the camera. This fixes flickering and missing glows on the tubes in Draenei buildings.

**At night**, follow an NPC carrying a torch or lantern. Light and shadows now move with the flame. Zooming out no longer hides the torchbearer's own shadow or your shadow under a street lamp. When preparing lamp shadows, the layer reads character positions together and skips characters beyond the reach of every lamp.

**Light emitters.** Open **Advanced → Light & shadows → Light emitters** to adjust brightness and reach for one fixture or a whole type. Find NPC torches and lanterns by colour under **By object type**. Changes apply to all carried lights with the same colour and falloff. The layer saves changes in `northlight-light-overrides.json`. If fixed lights appear only as IDs, rebuild the lights cache to see their names and categories.

**Tideglass is on by default.** The layer follows your existing `water.ini` settings. Storms dim sunlight on water. From below the surface you can see reflected scenery and ships. Rain fills puddles on exposed ground where the local cache provides terrain heights. The layer can smooth water edges with FXAA, apply regional slime settings and control magma glow separately. [Setup and feature coverage](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md)

**Reflection source** controls how much of the world you see in the water. **Sky** reflects only the sky. **Host view** adds scenery visible on screen. **World** also loads scenery from the cache, including ships and zeppelins. With `ScreenReflections` on, drifting fog banks appear in water reflections. Slime keeps its own reflections. **Fine highlights** adds glints from up to four nearby lamps with local lights enabled. The GPU budget can limit reflection resolution to 75% or 50%.

**Crest shape** now affects smaller ripples as well as the swell. Low blur settings work again in open water. The `OvercastWater` setting in `water.ini` controls how strongly storms and thick fog mute the sunlight on water. It ranges from 0 to 1 and defaults to 0.75.

**Local liquid data.** Shore foam, shore waves, contact ripples, regional slime and magma need `northlight-liquids-d3d11.bin` beside `WowClient64.exe`. The x64 D3D9 installer with Tideglass and the D3D11 installer build this file from your game archives. If sunlight is missing from Stormwind's canal walls, refresh this file. The stock Vulkan installer can rebuild it when you use a managed world cache. Otherwise, use the x64 D3D9 installer with Tideglass or the D3D11 installer. Older files omitted some outdoor water levels. Without matching data, slime and magma keep their original appearance. Reflections of moving characters also need a matching water level and an up-to-date world cache.

## Other fixes

- `[F]` **Water and transparency.** Ghost sailors on the Wetlands wreck stay translucent. Spell shields, fishing rings and loot sparkles remain visible over water. Fixed rectangular patches of stock water hiding Tideglass waves and fog on D3D9.
- `[F]` **Weather detection.** D3D9 no longer mistakes unrelated single-level textures for snow. Turning unrelated effects off no longer disables sky and weather detection.
- `[F]` **Names and highlights.** D3D9 restores contrast to character names and shading to grey quest markers in HDR. In SDR, bright surfaces with baked lighting retain their colour when they receive additional light.
- `[F]` **Light and fog.** Equipment and spell lights stay with their source when effects overlap. Clear weather reveals distant peaks again. Fixed a blue patch above the Gates of Ironforge and dark triangles on the snowy ramp.
- `[C]` **Client updates.** On x64 D3D9, D3D11 and stock Vulkan, Northlight detects the camera and map at runtime. Unrecognised sky lighting no longer disables the camera. If two camera layouts conflict, effects that depend on the camera stay off.
- `[F]` **D3D9 x64.** Fixed world camera detection on recent 0.9.2 and 0.9.3 clients.
- `[F]` **Vulkan stability.** Fixed a crash when several lamps needed the same shadow geometry in Dalaran. Fog no longer flashes black or green. Fog and shadows stay visible when turning in Stormwind. Cobwebs keep their transparency. Effects work again on clients that enable extended dynamic state.
- `[F]` **Vulkan layer.** Fixed dark flashes on Dalaran floors, black rectangles near wall torches and a second moon with the Forever sky. World effects no longer cover the interface. Supported x64 builds include `v0.9.1-fd0cb299`.
- `[C]` **Windows D3D9.** The bundled DXVK default moves from 3.1.1 to 3.2. DXVK 2.7.1 remains available for older drivers. Fixed lamps inheriting another lamp’s shadow on DXVK 3.2. Native D3D9 restores particle lighting and HDR minimap details.
- `[F]` **Source-linked D3D9Ex.** Restored characters and nameplates with command replay enabled and fixed a crash on exit.

<a name="compatibility-and-known-issues"></a>

## Compatibility and known issues

- **Low memory on x86.** Tideglass and lens weather can pause. Large captures can still fail. In a stress test on system D3D9, the client failed to allocate a texture on the second visit to Icecrown. [Route and effect coverage](https://github.com/aphelion105/northlight/blob/main/docs/investigations/native-d3d9-vulkan-gi-20261214.md#what-the-final-windows-zip-drew)
- **White game window on NVIDIA.** Clean Windows installs with DXVK 3.2 enable the colour workaround for both SDR and HDR. Existing installs can use the same setting as DXVK 2.7.1 below.
- **White sky or character in windowed HDR on NVIDIA.** With DXVK 2.7.1, set `DxvkEngineNameWorkaround=1` under `[Renderer]` in `northlight-renderer.ini` and restart WoW, even after a fresh `dxvk2` install. [Check the setting](https://github.com/aphelion105/northlight/blob/main/renderer/docs/dxvk3-engine-name-test.md)
- **Native D3D9 depth.** If the driver supports INTZ but lacks RESZ, use `SET gxMultisample "1"` in `WTF/Config.wtf` for direct depth access at 1×. Native MSAA requires RESZ.
- **Dawn in Felwood.** One x64 D3D9 build missed a shadow recovery check with the default sky. [Test conditions](https://github.com/aphelion105/northlight/blob/main/docs/investigations/replay-pool-20261213.md#x64-validation)

<a name="what-changed-on-december-20"></a>

<a name="performance-measurements"></a>

## Performance measurements

These tests compare **development builds and individual settings within 0.4.1**. The results depend on the scene, hardware and renderer.

**CPU scheduling on x86 DXVK.** On a processor with unequal L3 caches, changing which cores handled draw commands improved average FPS by **11.88% in Westfall with 512 creatures** and **0.85% in Dalaran with 512 players**. The GPU-limited eight-character test showed no clear improvement. This comparison isolated thread placement. [Test setup, timings and limits](https://github.com/aphelion105/northlight/blob/main/docs/investigations/x86-d3d9-cpu-20261227.md#placement-on-a-processor-with-unequal-caches)

In Dalaran with 128 equipped NPCs at 4K Quality on an RTX 4090, the original Windows client with DXVK 3.2 averaged **47.58 FPS in Standard** and **56.81 FPS in Accelerated** on the same build. The Vulkan layer averaged **28.87 FPS** on both sides of the tested change. Results varied by renderer and scene.

<details>
<summary>Dalaran results by renderer and two-lap travel test</summary>

### Dalaran with 128 equipped NPCs

The test used a fixed camera and identical character rosters at 3840 × 2160 on an RTX 4090, with Quality selected, MSAA 1× and effects enabled. The test compares [previous main](https://github.com/aphelion105/northlight/commit/07a4d36d4eb5fa43b9e737bd03ae5da72f22ce22) with [the merge](https://github.com/aphelion105/northlight/commit/fe700570e65ccff3b15b57711c5af915a79aa296). Each sample covers ten seconds of CPU intervals between Present calls. FPS is the reciprocal of the average frame time across runs for that version. A negative change in milliseconds means shorter frames.

| Rendering path | Previous runs | New runs | Previous FPS | New FPS | FPS change | Frame time change (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| D3D9 x86 with DXVK 3.2 (accelerated) | 2 | 2 | 45.92 | 56.81 | +23.7% | -4.177 |
| D3D9 x86 with DXVK 3.2 (standard) | 2 | 2 | 45.92 | 47.58 | +3.6% | -0.760 |
| System D3D9 x86 (accelerated) | 2 | 2 | 67.25 | 69.70 | +3.6% | -0.523 |
| D3D9 x64 with DXVK 3.2 | 2 | 2 | 45.72 | 47.85 | +4.7% | -0.975 |
| System D3D9 x64 | 2 | 2 | 43.29 | 44.01 | +1.7% | -0.379 |
| D3D11 x64 | 2 | 2 | 11.07 | 11.04 | -0.3% | +0.273 |
| Vulkan layer x64 | 2 | 2 | 28.87 | 28.87 | 0.0% | +0.005 |
| Linked D3D9Ex | 2 | 2 | 40.66 | 41.16 | +1.2% | -0.299 |
| Native Vulkan | 2 | 2 | 56.97 | 55.84 | -2.0% | +0.353 |

Compare each row with its own control. Both x86 DXVK rows share the same control. System D3D9 used an offscreen device. The two source-linked clients used original enGB archives. The benchmark checked the camera, graphics and roster hashes for each pair. Each backend ran twice per build, with the order reversed for the second pair. Two extra x86 DXVK runs used standard mode on the new build. Small differences can fall within run-to-run variation.

All 34 runs passed the scene and settings checks. Both GI and directional shadows were active in all 3,847 sampled world frames on D3D11 and the two Vulkan paths. D3D9 reported both effects at all 70 checks taken from complete 120-frame windows. These periodic checks cannot rule out a brief gap between samples.

The largest measured gain was on x86 DXVK with acceleration enabled. D3D11 remained near 11 FPS. The Vulkan layer averaged 28.87 FPS on both builds, with frames over 100 ms in each. Native Vulkan was slower in both pairs, by 0.35 ms per frame on average. Its median frame time rose by about 0.10 ms in each pair. The timings alone do not identify the cause.

### Two-lap stress route

An earlier x86 DXVK 3.2 test compared two engine modes on the same development build before the x64 and Vulkan updates were integrated. The timed gameplay windows averaged 122.70 FPS in standard mode and 132.42 FPS in accelerated mode. The 95th percentile frame time fell from 15.70 to 13.45 ms. GI and directional shadows recovered at all 21 visits. These figures exclude loading and travel. The route has ten stops with 128 NPCs and one empty throne room per lap. The stationary 512-NPC test used a different scene.

</details>

<details>
<summary>Other measurements and validation</summary>

- **Ratchet Harbour with 128 characters.** During the first camera turn at 2560 × 1440, HDR10 and full Quality, system D3D9 reached 51.1 FPS on x86 and 41.5 FPS on x64. DXVK 3.2 reached 68.6 and 67.6 FPS respectively. These December 6 runs compare renderers with frame skipping off. [Camera pans and image comparisons](https://github.com/aphelion105/northlight/blob/main/docs/investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)
- **Dalaran with 512 NPCs.** Two one-minute runs averaged 20.20 FPS on the December 20 package and 23.16 FPS on a later candidate. Both used Accelerated, DXVK 3.2 and 4K Quality with all 18 effects enabled. The automatic normal cache differed between runs, so these results cannot isolate the effect of the code changes.
- **Stormwind throne room.** Two ten-second captures with a stationary camera at 4K compared x86 D3D9 builds immediately before and after the [local shadow change](https://github.com/aphelion105/northlight/pull/104). Average FPS rose from 307 to 344 and GPU time for local shadows fell from 0.393 to 0.050 ms. The slowest frame increased from 5.71 to 8.49 ms.
- **Sun and moon shadows.** In the same room, a separate [filter change](https://github.com/aphelion105/northlight/pull/112) cut GPU time for that filter by about 40%. The effect on total FPS was small.
- **Windows x86.** Character selection and a 128-character Dalaran scene ran at 1920 × 1080 on DXVK 3.2 and 2.7.1 in HDR and native D3D9 in SDR. The native run confirmed direct INTZ depth access without RESZ and visible particle lights.
- **Rendering checks.** All 44 D3D9 and DXVK lamp tests passed. In [eight views of Ironforge and Elwynn](https://github.com/aphelion105/northlight/pull/90), fully covering the sun removed the glare. [Moving light and water tests](https://github.com/aphelion105/northlight/pull/89) covered overlapping effects and fog at 317 yards.
- **Installer checks.** Four Azeroth tiles built with the December 17 package went through a full rebuild on upgrade. The next install reused the cache. Separate checks covered selected dungeons and raids and preservation of settings.

[4K test matrix](https://github.com/aphelion105/northlight/pull/87) · [Dalaran measurements](https://github.com/aphelion105/northlight/blob/main/docs/investigations/dalaran-crowd128-20261214.md)

</details>

<a name="building-your-own-client"></a>

## Building your own client

The source-linked client integrates Native Vulkan directly. In **Display & engine → Renderer & distance**, choose Vulkan, D3D9Ex, D3D9 or the game's own startup setting. Save and restart without an API flag. Vulkan also lets you choose how many frames to buffer.

Native Vulkan includes HDR, contact shadows, regional atmosphere, weather, auroras and GPU timings. Embedded Tideglass uses scene depth to place water, slime and magma against solid surfaces. Ships leave wakes, nearby waterfalls animate in reflections and magma lights the shore and moving units at points of contact.

Use the [Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) with the [source-linked build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md). Once you have built and staged the matching `WowClientNorthlight64.exe`, run **Install.cmd** from the kit. It installs the matching assets and rebuilds the Northlight cache automatically. The kit contains no game executable. For embedded water, point `NORTHLIGHT_TIDEGLASS_SHADER_DIR` at the [Tideglass directory for this build](https://github.com/aphelion105/northlight/tree/v0.4.1/tideglass) so the reflection shaders match. The regular x64 Vulkan client uses the layer in the table.

## Renderer and diagnostic tools

<details>
<summary>Rendering costs, profiling, captures and optional QA recording</summary>

**Materials and shadows.** Compatible DXVK model draws can capture colour, material data and normals together. Other draws can replay the model for normals. Beyond the material distance, D3D9 skips normal-map sampling while retaining the model's colour and depth. The renderer rejects cached maps with the wrong dimensions. D3D11 groups character shadow work for up to 32 lights at once. D3D9 and D3D11 can refresh only the changed faces of a lamp's shadow map.

**Fog and lighting.** D3D9 uses the same depth grid for half-resolution fog and its temporal filter. The fog integration now takes six draws instead of seven. D3D11 avoids two full-screen colour copies on supported multisampled targets. The Vulkan layer applies world effects once before the interface and protects names from bloom and ambient occlusion.

**Optional D3D9 settings.** In `northlight-quality.ini`, `ColdLampBounds=1` lets the renderer consider more shadow casters when a crowd of lamps first comes into view, within the same time budget. `ModelNormalSampleGrid=1` skips unused pixels in supported model-normal passes on native D3D9 and bundled DXVK. Both experimental settings are off by default.

**Tools and diagnostics.** The [gameplay benchmark](https://github.com/aphelion105/northlight/blob/main/docs/investigations/gameplay-benchmarks.md) includes a rotating Valgarde scene and a Goldshire inn location. Set a custom position and facing with `--spawn` and choose the map with `--spawn-map`. The benchmark checks the renderer and settings and can compare runs with effects off. [D3D9 profiling](https://github.com/aphelion105/northlight/blob/main/docs/dx9-profiling.md) separates fog, lighting, shadow updates and queue waits. The Windows renderer and source-linked library build as C++23 with Zig 0.15.2. The build checks shader entry points and stages the renderer before replacing the DLL.

**Testing the source.** The [test runner](https://github.com/aphelion105/northlight/blob/v0.4.1/tests/README.md) builds fixtures in parallel. With `--discard-passed`, eligible local checks can reuse verified results. Use `--no-result-cache` to run them again or `--include-experiments` to include unshipped prototypes.

**Captures and logs.** On D3D9 the overlay remembers short presses of **Ctrl+Alt+Shift+F12** for diagnostic captures. The log explains rejected requests, including insufficient address space. **Ctrl+Shift+F12** cycles debug views. The Vulkan layer now names each view and limits detailed logging to sessions with diagnostics enabled.

**Rendering and frame pacing.** D3D9 retires failed GPU queries and avoids waiting on oversized query results. The DXVK command stream reuses large uploads during camera turns. D3D11 and the Vulkan layer skip covered pixels earlier. The layer can reduce atmospheric sampling from 48 to 40 steps under its GPU budget setting. Moving characters can contribute to the Vulkan lighting grid even with character shadows disabled.

**Optional QA recording for x86 D3D9.** Recording defaults to off and requires a [separate private helper](https://github.com/aphelion105/northlight/blob/main/docs/northrend-baseline.md#qa-scene-capture) that is not included in the downloads. With the separate render thread enabled, set `QaSceneCapture=1` under `[Quality]` in `northlight-quality.ini` and restart. Press **Ctrl+Alt+F12** or choose **Save last 15 seconds** in **Diagnostics** once per launch to save the last 15 seconds without closing the game. A background worker reuses storage for expired frames and retains the resources needed to replay the scene.

**Fewer copies per frame.** On native x86 D3D9, a model can cast a shadow using geometry the game already uploaded. The renderer first verifies the buffers and their contents are still current. Terrain and supported characters can also write surface normals while drawing their original colours. Tideglass reuses the finished scene for reflections and smoothing until another pass changes it.

**Less work in crowded scenes.** Northlight reuses captured model data and updates only the parts of the lighting grid that changed when a safe match is available. On the [128-NPC x86 DXVK route](https://github.com/aphelion105/northlight/blob/main/docs/investigations/draw-capture-20261213.md#integration-with-the-shared-effect-helpers), the render thread spent **176.5 µs per lighting upload**, down from **584.6 µs**. That is **3.31× faster for this operation**, saving about 0.038 ms per frame in the measured windows. Overall FPS varied between runs. Additional [DXVK instancing](https://github.com/aphelion105/northlight/blob/main/docs/investigations/gamescene-instancing-20261213.md) stays off by default.

</details>

## Release references

[Player changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#what-changed-since-0321817) · [Compare 0.3.218.17 with 0.4.1](https://github.com/aphelion105/northlight/compare/v0.3.218.17...v0.4.1) · [Fork commits by day](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-history.md)

For the separate lepola 0.3.218 beta, see the [edition comparison](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md) and [release index](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md). The [original release notes](https://github.com/aphelion105/northlight/blob/22a33717d19c7a4f9e6aa6bff15960dab8c0dd3b/docs/changelog.md) cover 0.3.166 through the December 25 build.

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for the [original Vulkan shoreline](https://github.com/aphelion105/northlight/pull/169), [VBAO](https://github.com/aphelion105/northlight/pull/182), Vulkan lighting and weather, shop-sign shadows and x64 client support.
