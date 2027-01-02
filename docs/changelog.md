# Northlight changelog

[Downloads](https://github.com/aphelion105/northlight/releases) · [0.4.2 pre-release](#northlight-plus-042-pre-release) · [0.4.1](#northlight-plus-041-tideglass-included) · [What changed since 0.3.218.17](#what-changed-since-0321817) · [0.3.218 series](#maintenance-releases)

`[A]` Added · `[F]` Fixed · `[C]` Changed · `[R]` Removed · `[P]` Performance · `[!]` Action needed

<!-- Put pending player-facing changes under Unreleased when there are any.
At release, summarize the net changes since the previous published version.
Check the first release notes and the full tag range before folding in later
updates. Verify defaults and renderer support against the final build.
Group updates to the same version by feature. Lead with player impact and
upgrade steps. Use one tag per change and omit empty sections.
Link separate release notes only for details that need more space.
Keep published anchors intact. The 0.4.1 commit history is a one-time snapshot. -->

<a name="unreleased"></a>

## Unreleased

- `[F]` Trees no longer flicker when you turn the camera near water. `Vulkan layer`

## Northlight Plus 0.4.2 pre-release

December 31, 2026 · [Downloads and upgrade steps](release%20notes/release-0.4.2.md) · [Renderer support](effect-parity.md) · [Compare with 0.4.1](https://github.com/aphelion105/northlight/compare/v0.4.1...v0.4.2)

### Lighting and performance

- `[C]` **Quality keeps equipment lights on.** All presets now leave **Held light shadows** off by default. Weapons and torches still illuminate nearby surfaces in Quality, but walls and characters no longer block those lights. Turn shadows back on under **Advanced → Light & shadows → Local light shadows**. Existing `AttachedLightShadows=1` overrides still work. Sun, moon and fixed lamp shadows keep their own settings. [#203](https://github.com/aphelion105/northlight/pull/203)
- `[F]` **City lighting stays steadier.** D3D9 keeps the last complete near shadow when a camera turn interrupts an update. Switching off equipment lights preserves confirmed world lamps. [#194](https://github.com/aphelion105/northlight/pull/194)
- `[P]` **Crowded scenes take fewer shadow draws.** D3D9 on x86 and x64 reuses poses, groups visible parts of character meshes and skips triangles outside each shadow face. This also helps when you turn held-light shadows back on. [#197](https://github.com/aphelion105/northlight/pull/197) · [#200](https://github.com/aphelion105/northlight/pull/200) · [#201](https://github.com/aphelion105/northlight/pull/201) · [#202](https://github.com/aphelion105/northlight/pull/202)
- `[P]` **Lower memory pressure.** Moving lights can draw directly into the final shadow map. The Vulkan layer waits until a shadow map is needed before allocating it. The renderers also reuse liquid data when neighbouring tiles overlap. [Measurements and test conditions](plans/performance-review-20261229/northlight-performance-review-20261229.md)
- `[F]` **Recovery after a failed update.** D3D11 retains the working shadow maps if a larger allocation fails. Vulkan keeps a failed submission from advancing the shadow update schedule and restores the correct scene state after copying depth for water. [#203](https://github.com/aphelion105/northlight/pull/203)

### Direct3D 11 and Vulkan

- `[A]` **Direct3D 11** adds held-light shadows, off-screen ship and zeppelin reflections, smoother Tideglass edges, preview and comparison controls, and HDR10 on compatible outputs. [#198](https://github.com/aphelion105/northlight/pull/198)
- `[A]` **Stock Vulkan** adds light from supported particles, grass and cutout shadows, character selection lighting, HDR10 and display calibration. The [Materials preview](effect-parity.md#stock-vulkan-preview) expands surface relief, displacement, foliage shading and grey quest-marker protection. [#198](https://github.com/aphelion105/northlight/pull/198)
- `[A]` **Optional hardware ray-traced GI.** On supported graphics cards the Vulkan layer can calculate bounced light from static scenery entirely on the GPU, with the CPU as fallback. Forests look brighter with it, because leaves no longer block bounced light and each surface uses its average colour. This is off by default. Turn on **Hardware ray-traced GI** in the settings panel and restart, or set `NORTHLIGHT_VKLAYER_GI_RAY_QUERY` to `1` or `0` to override the setting for one launch. [Setup](x64-vulkan-layer.md#ray-query-probe-gi) · [#170](https://github.com/aphelion105/northlight/pull/170)
- `[C]` **Native Vulkan Build Kit** updates night-time windows, carried lights, cloud shadows, quest markers, menu lighting and HDR10. Use the source revision in the kit's `BUILD-INFO.json` when rebuilding. [#198](https://github.com/aphelion105/northlight/pull/198)

### Build and test tools

- `[C]` The x64 Vulkan layer builds with C++23. GPU tests can run by backend, and five long tests now share or parallelise work. [#193](https://github.com/aphelion105/northlight/pull/193) · [#195](https://github.com/aphelion105/northlight/pull/195) · [#196](https://github.com/aphelion105/northlight/pull/196) · [#199](https://github.com/aphelion105/northlight/pull/199)

<a name="041--tideglass-020-2026-11-29"></a>
<a name="original-041-release"></a>

<a name="041--tideglass-020"></a>

## Northlight Plus 0.4.1 (Tideglass included)

Released November 29, 2026 · Updated December 30, 2026

### What changed since 0.3.218.17

This comparison covers [all 1,104 commits](https://github.com/aphelion105/northlight/compare/v0.3.218.17...v0.4.1) between [0.3.218.17](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.17), the previous stable release in this repository, and [0.4.1](https://github.com/aphelion105/northlight/releases/tag/v0.4.1). See the [release index](release%20notes/northlight-0.4.1-commit-index.md) for the full history.

### Highlights

| Area | In 0.3.218.17 | In 0.4.1 |
| --- | --- | --- |
| [Downloads](release%20notes/release-0.4.1.md#choose-your-download) | Windows D3D9 for x86 and x64 | Both D3D9 editions, [D3D11 and Vulkan for x64](#windows-x64-editions), a Native Vulkan build kit and Linux and macOS packages |
| [Water](#water-and-reflections) | Tideglass 0.1.0 with underwater views, slime, magma and ship wakes | Tideglass brings waves that run up beaches, wet sand, reflections of moving ships, ripples around swimmers and moving light on canal walls and bridges. Rain collects in reflective puddles. |
| [Light and shadow](#lighting-and-shadows) | Local shadows, indirect light and baked room lighting | Light reaches more indoor surfaces. Distant ridges block the sun and moon. Try contact shadows under boots and wheels and VBAO on any renderer. |
| [Weather](#sky-clouds-and-weather) | Regional fog, precipitation and lens effects | Clouds cast moving shadows, rain runs down the lens and heat shimmers over fires and lava. |
| [Appearance](#regional-appearance) | In-game presets and sky controls | Edit fog, colours and the sky by region, load a shared look or preview a colour profile during setup. |
| [Display](#display-and-compatibility) | D3D9 with optional scRGB HDR. DXVK 3.1.1 was the default. | D3D9 adds HDR10. HDR has controls for bright emitters and colour banding. DXVK 3.2 is the default and 2.7.1 remains available. |
| [Performance](#performance-and-travel) | The original Windows client uses the standard rendering path. | Try **Accelerated** in crowded areas on x86. Windows editions share lighting work across CPU cores. [Cost by family](#installation-and-diagnostics) shows which effects take the most time. |
| [Settings](#settings-and-first-launch) | In-game quality presets | Quality uses VBAO High and contact shadows, Balanced uses HBAO+ Medium and Performance uses SSAO Low. Preview, compare or undo individual changes before saving. |
| [Installation](#installation-and-diagnostics) | Local world cache and saved settings | The installer checks cached files, repairs incomplete builds and adds missing transport models. It keeps existing settings and dungeon choices. |

### Upgrading to 0.4.1

`[!]` **Updating from an earlier 0.4.1 build?** This refresh adds moving shorelines and the VBAO option. Close WoW, [download your edition again](release%20notes/release-0.4.1.md#choose-your-download) and rerun the installer. Keep your settings and world cache. Older liquid data omits Stormwind's canals. If the walls stay dark on x64 D3D9, D3D11 or stock Vulkan, [refresh the liquid data](effect-parity.md#water-and-reflections).

- `[!]` **Early Vulkan layer builds.** Reapply your effect settings from `ao.ini` and `debug.ini` in the shared settings panel after updating.
- `[!]` **Early Native Vulkan kits.** If you installed **Northlight Scene Warm-up** manually, disable it under **AddOns**. Shader preparation no longer requires a camera sweep.

> `[!]` **Upgrading from 0.3.218.17**
>
> Close WoW, [download the edition for your client](release%20notes/release-0.4.1.md#choose-your-download) and run its installer. For the original `Wow.exe`, choose **Windows x86** even on 64-bit Windows.
>
> Keep your settings and world cache. Allow **20–40 minutes** for a full outdoor rebuild, plus time for your selected dungeons and raids. If interrupted, run the installer again to resume.
>
> If your prebuilt cache lacks ship and zeppelin models, update the archive or rebuild locally to see their reflections.

[Water](#water-and-reflections) · [Settings](#settings-and-first-launch) · [Regional appearance](#regional-appearance) · [Sky and weather](#sky-clouds-and-weather) · [Lighting](#lighting-and-shadows) · [Windows x64](#windows-x64-editions) · [Performance](#performance-and-travel) · [Display](#display-and-compatibility) · [Installation](#installation-and-diagnostics) · [Other fixes](#minor-changes)

### Major changes

<a name="rain-puddles-and-underwater-lighting-2026-12-25"></a>
<a name="dalaran-shadows-and-moving-water-2026-12-24"></a>

<a name="major-changes-since-041"></a>

#### Water and reflections

- `[A]` **Moving shorelines.** Waves run up gently sloping beaches, retreat into shallow water and leave a band of wet sand that gradually dries. Set **Shore waves** to zero under **Surfaces & water** or use `ShoreWaves=0` in `water.ini`. The **Slime shore waves** slider works separately. Thanks to [chompDev](https://github.com/aphelion105/northlight/pull/169) for the Vulkan layer implementation. [All five renderers](https://github.com/aphelion105/northlight/pull/183) now support it.
- `[F]` Exposed sand keeps the scene fog as waves retreat. Foam fades at the boundary with regional slime and disappears over fully converted slime. `D3D11`
- `[C]` Both Windows D3D9 editions move from Tideglass 0.1.0 to 0.2.0. Water, slime and magma have new shading, with separate controls for underwater scenery, daylight and regional slime.
- `[A]` Sunlight ripples across the bottom and reflects onto nearby walls, docks and bridges. Passing clouds dim the light. Adjust **Caustics strength** from 0 (off) to 4. The default is 1. Light on nearby structures needs world shadows and water level data.
- `[F]` The water surface, the bottom and swimmers now receive separate shadows. Lava and slime no longer cast reflected sunlight.
- `[C]` Choosing a graphics preset also adjusts water reflections on supported renderers. **Quality** uses full resolution, **Balanced** uses 75%, and **Performance** keeps the sky reflection and drops scenery.
- `[A]` Choose the **Ultra** water preset for full-resolution reflections with extra scenery detail and fine highlights. **Far** extends reflection distance beyond **Standard** on supported renderers.
- `[C]` Look for the Valgarde ferry in the water. Reflections now follow moving ships, including those moved by the server, and show characters up to the moving waterline.
- `[C]` Distant reflections include rooms visible through wide cave mouths. Fog hides reflected hills at the same distance as the real ones. Nearby architecture and lamps appear in indoor water.
- `[A]` Rain collects in shallow dips on exposed ground, even far from lakes and rivers. Puddles reflect visible scenery and dry gradually. Adjust **Puddle strength** under **Water surface**. `D3D9 · Native and DXVK`
- `[A]` Characters and NPCs leave spreading ripples as they wade through water. Toggle **Contact ripples** without losing your strength setting. `D3D9 x64` `Vulkan layer`
- `[C]` Nearby rain rings follow individual drops when the game reports where they land. Distant water still uses simulated rings. `D3D9 x64` `Vulkan layer`
- `[F]` Restored surface waves, underwater scenery and foam on native D3D9 devices with lower shader limits, including when you enter the world underwater.
- `[F]` A missing texture on a decorative prop no longer makes the whole shoreline disappear from reflections. Changing world settings refreshes the reflected scenery.
- `[F]` Fixed rectangular patches of stock water hiding Tideglass waves and reflections. `D3D9`
- `[F]` Water stays visible at shallow viewing angles, terrain above water stops flickering and wading no longer produces two sets of rings. `Vulkan layer`
- `[P]` Tideglass checks nearby scenery first and skips reflection searches hidden by fog or nearer objects. After 30 frames with no liquid in view, it pauses. When you look back, the game's water may appear for a few frames. `Vulkan layer`
- `[F]` Fixed cases where a failed water capture could affect the next draw, including on devices with fewer render targets. `D3D9`
- `[F]` Ghost sailors stay translucent over water. Spell shields, fishing rings and loot sparkles remain visible against the surface.

<a name="first-launch-and-settings-2026-12-21"></a>
<a name="package-refresh-2026-12-13"></a>

<a name="minor-changes-since-041"></a>

#### Settings and first launch

- `[A]` Preview a quality preset and pair either **Default** or **Forever** skies with **Default**, **Vibrant** or **Atmospheric** colour correction during setup. Choose **Skip** to keep existing custom settings.
- `[A]` A progress indicator shows when Northlight is preparing shaders and when they are ready. `D3D9` `D3D11`
- `[C]` **Index** groups settings by task and remembers where you were on each page. Press **Ctrl+K** to search by name or INI key. Pin a control to **Overview**, including its selected region.
- `[A]` Hover over a setting or button to see what it does.
- `[F]` Saving your settings prevents an earlier preview from replacing them.
- `[A]` Hold **Compare** in the standalone panel to see your saved look. **Changes** lets you undo a single edit without losing the rest of the draft.
- `[A]` Adjust **Draw distance** during play, from 250 to 10,000 yards in 250-yard steps. New installs use **Game default**. The old extended-distance checkbox carries over as 10,000 yards. `D3D9`
- `[C]` Presets now adjust indirect lighting, surface detail and supported reflections together. Switching presets keeps your sky style, display and engine settings.
- `[C]` **Quality** selects VBAO High and enables contact shadows. **Balanced** selects HBAO+ Medium. **Performance** selects SSAO Low and turns off heat shimmer, cloud shadows, local light scatter in fog and weather on the lens.
- `[C]` Choosing Quality or Balanced in the menu enables shore waves, caustics and rain puddles. Performance turns them off. Quality also enables fine water highlights and shadows from held lights where supported.
- `[F]` The D3D11 setup screen now applies the selected AO and water settings even when an older profile set its own values. You can also adjust the AO method, quality and radius in **Advanced**.
- `[A]` **[Visibility bitmask ambient occlusion](https://github.com/aphelion105/northlight/pull/182).** Gaps under fences and railings can let light through. Select **VBAO** in the menu or set `AOMethod=5` on either D3D9 edition, D3D11, the Vulkan layer or Native Vulkan. Clear **Ambient occlusion** to turn it off independently of contact shadows.
- `[F]` **Settings.** The menu shows the correct ambient occlusion method when you save a numeric override or switch presets.
- `[A]` Under **Surfaces & water → Heat shimmer**, choose which heat sources distort the air. Campfires, forges and braziers need local lights. Burning scenery and Tideglass lava can shimmer with local lights off.
- `[C]` Under **Walls and floors**, displacement can change the shape of nearby stonework on supported surfaces. On stock Vulkan, it requires tessellation support and a restart. [Material settings](effect-parity.md#surfaces-and-foliage)

#### Regional appearance

- `[A]` Edit a region's sun, moon, fog and colour grading in game. Adjust the tone curve, vibrance and individual colours separately for **Day**, **Dusk** and **Night**.
- `[A]` Try **Vibrant** or **Atmospheric** across the whole world, or load a shared INI file from `appearance-presets/`.
- `[A]` Set **Fog strength** from 0 to 4 for each region. The default is 1. Fine-tune the height, density, lighting and tint of fog banks. `D3D9` `D3D11`
- `[C]` **Disc size**, **Glow tint** and **Glow tint mix** now affect the visible sun and moon on supported skies. At twilight, sunlight and moonlight give the fog separate colours. `D3D9`

#### Sky, clouds and weather

- `[F]` Fog and the lighting on trees and other outdoor objects no longer flicker as the weather changes.
- `[C]` Fog glows more brightly around torches, lanterns and lamp posts. Overlapping lights share a brightness limit.
- `[A]` Under **Sky & weather → Global fog and haze**, adjust **Point light scatter (%)** from 0% to 200%. The default is 100%. At 0%, surfaces stay lit and the glow disappears.
- `[C]` Clouds can dim the sun and moon independently. Their shadows move across the ground and change the light bouncing off it. Under heavy cover, diffuse skylight remains.
- `[R]` Removed the extra layer of procedural sky clouds. Older `SkyClouds=1` settings have no effect. Cloud shadows and low fog banks still work independently. `D3D9` `D3D11` `Vulkan layer`
- `[A]` Lightning in supported skyboxes briefly illuminates nearby surfaces and casts local shadows.
- `[F]` Lightning follows the brightest flash when several parts of the sky light up together. `D3D11`
- `[F]` The game keeps drawing its own sun and moon while replacement artwork loads. `Vulkan layer`
- `[C]` On supported outdoor maps, **Default** follows the game's orbit. **Forever** follows its own sun and moon paths and changes their apparent size through the day, even when only the world clock is available. `D3D9 x64`
- `[F]` Fixed a second sun in the Tirisfal HD skybox, white flashes as the sun entered view and missing fog when looking straight up. `D3D9`
- `[C]` Sun and moon shafts show finer branch shadows with fewer dark blocks. Fog fills the gaps in foliage, and the **Forever** horizon blends into distant terrain without hiding the stars.
- `[C]` Raindrops now refract the scene, merge and shrink as they leave drying trails. Snow melts into running water. Branching frost, granular ice and windblown sand leave distinct patterns on the lens.
- `[F]` Rain and snow follow the client's current weather even when a frame misses the falling particles. Clear skies stop stale precipitation. `D3D9 x64` `D3D11` `Vulkan layer`
- `[F]` Rain streaks remain visible against the sky and foggy scenery. `D3D9 x86 and x64`
- `[F]` Rain stays visible over water and fog while textures load. Turning away from the sun no longer clears storm shadows. `D3D9` `Vulkan layer`

<a name="dalaran-lighting-water-and-shadow-updates-2026-12-24"></a>
<a name="ghosts-and-lighting-2026-12-22"></a>

#### Lighting and shadows

- `[A]` **Contact Shadows** darken small gaps beneath boots, wheels and posts in sunlight or moonlight. This option requires Northlight world shadows. Quality enables it. Balanced and Performance leave it off. `D3D9 x86 and x64` `D3D11` `Vulkan layer` `Native Vulkan`
- `[C]` Indirect light reaches more walls, floors and props with baked lighting. Rooms darken away from openings. **GI influence** now controls indoor darkening, and **Baked lighting blend** sets how much of the correction reaches baked surfaces.
- `[F]` Furniture, players and NPCs that share a room’s baked lighting now darken with the walls. Lantern glass and other glowing details stay bright. `D3D9 x86 and x64` `D3D11` `Vulkan`
- `[A]` **Preserve baked room light on static props** preserves the original light on props lit separately from the room.
- `[A]` **Retained room light (%)** sets the minimum amount of original light left in a fully shaded room or underwater. It defaults to 20%.
- `[C]` Distant ridges block direct sunlight and moonlight. At dusk, each light fades with the visible part of its disc. Lamps and ambient light remain after both set.
- `[F]` Northlight keeps the game's shadows until a sun or moon is contributing light and both near and distant shadows are ready. `D3D9`
- `[F]` With automatic shadow replacement, the game's terrain shadows stay visible until Northlight can draw its own. If the extended shadow map is too large, the layer retries at the normal distance. `Vulkan layer`
- `[F]` The moving aurora no longer interrupts updates to indirect lighting. `D3D9`
- `[F]` Moving characters outdoors receive indirect light and shadows again. Detailed shadows retain hands and weapons. Grass in front of a model keeps its own lighting.
- `[F]` Close-ups show smoother lighting on characters. Detailed shadows follow camera zoom and have fewer gaps at elbows and knees. `Vulkan layer`
- `[C]` Light shines through tree crowns with either sky style on x64 D3D9 and D3D11 when **Enhanced sun, moon & sky** is on. On x86, choose **Forever**.
- `[A]` Shop signs, notice boards and banners placed by the server keep casting shadows after they leave the screen. `D3D9`
- `[C]` Lamp brightness and the light that bounces off nearby surfaces now match more closely across D3D9, D3D11 and the Vulkan layer. Nearby lamps can still contribute indirect light when you reach the local light limit. [#155](https://github.com/aphelion105/northlight/pull/155)
- `[F]` Lantern glass no longer casts a shadow from its own flame. Fixed patches of light falling on the wrong surfaces. `D3D11`
- `[F]` Groups of identical lamps keep their glow and cast shadows independently. Distant scenery fades into fog more smoothly.
- `[F]` Fog around a flickering lamp now follows the flame without exaggerating each pulse. `Vulkan layer`
- `[F]` Repositioned light sources inside lanterns, braziers and signposts across the world. The Wintergarde inn lantern shines from its flame, and Dalaran's fountain light stays inside the basin. [World light catalogue](investigations/world-light-catalog.md)
- `[F]` Street lamps built into Stormwind's Trade District now light the pavement. Lamps and signposts can cast local shadows beyond the character shadow range.
- `[A]` Glowing windows light nearby surfaces. The light fades in at dusk and out at dawn, even when the camera stays still. Street lamps keep priority. `D3D9 x86 and x64` `D3D11` `Vulkan layer`
- `[F]` Torches and lanterns follow walking NPCs without leaving light behind. Zooming out no longer hides the torchbearer’s own shadow. `Vulkan layer`
- `[A]` Enable **Held light shadows** to let torches and other equipment lights cast shadows. Adjust **Held light caster gap** to keep the wielder's hand from blocking the light. `D3D9`
- `[F]` Weapon and spell lights stay with their source when effects overlap. Native D3D9 restores missing particle lights.
- `[F]` Setting shadow softness to zero now works for both sunlight and moonlight on characters. `D3D11`
- `[F]` World shadows stay steady when you turn the camera.

<a name="weather-and-vulkan-compatibility-2026-12-21"></a>
<a name="experimental-sky-lighting-on-stock-x64-vulkan"></a>

#### Windows x64 editions

- `[A]` The [Vulkan layer](x64-vulkan-layer.md) brings bloom, regional skies, auroras, weather, local lights and indirect lighting to the stock client. It shares settings with D3D9. Set the game's shadow quality to **0** for Northlight directional shadows.
- `[A]` Under **Advanced**, use **Light emitters** to adjust the intensity and reach of one lamp or every lamp of that type. Find NPC torches and lanterns by colour under **By object type**. Carried lights with the same colour and falloff change together. `Vulkan layer`
- `[A]` [Tideglass](x64-vulkan-layer.md#settings) runs by default and follows `water.ini`. Water reflects drifting fog banks with screen reflections on. Regional slime, magma and contact ripples need [local liquid data](release%20notes/release-0.4.1.md#vulkan-on-the-stock-client). `Vulkan layer`
- `[A]` Choose **Host view** for visible scenery, **World** to include objects beyond the screen, or **Sky** for sky reflections alone. `Vulkan layer`
- `[A]` The [Direct3D 11 edition](x64-d3d11.md) adds terrain and character shadows, indirect light, regional fog, material relief, Tideglass and windowed scRGB HDR. Open **Northlight** in ReShade with full add-on support.
- `[A]` Supported character selection backgrounds show precipitation and snow on the lens on stock Vulkan. D3D11 also adds lighting, shadows, fog and bloom to supported backgrounds.
- `[F]` Switching characters no longer lets a roof in the previous backdrop block rain or snow in the new scene. `Vulkan layer`
- `[A]` The [Native Vulkan build kit](native-vulkan.md) integrates lighting, weather, HDR and Tideglass into a client you build yourself. Its settings also let you choose D3D9 or D3D9Ex at startup.
- `[C]` Northlight finds the camera and world data at launch without a separate catalogue of client builds. An unrecognised sky no longer disables camera tracking. `D3D9 x64` `D3D11` `Vulkan layer`
- `[F]` Northlight recognises the world camera again on recent 0.9.2 and 0.9.3 clients. `D3D9 x64`

<a name="crowds-and-capture-stability-2026-12-21"></a>
<a name="client-optimizations-and-vulkan-fog-2026-12-20"></a>
<a name="ambient-occlusion-indoor-lighting-and-soft-shadows-2026-12-19"></a>
<a name="faster-local-shadows-and-a-vulkan-camera-fix-2026-12-19"></a>

#### Performance and travel

- `[F]` Fixed flickering lamp shadows away from buildings. Small lamps now reuse unchanged shadows. `Vulkan layer`
- `[P]` The layer skips distant objects before loading their geometry for lamp shadows and spends less CPU time reading scene data. `Vulkan layer`
- `[P]` Northlight spreads indirect lighting work across available CPU cores on D3D9, D3D11 and both Vulkan editions. Existing [thread settings](development.md#cpu-workers-on-windows) take priority. `Windows`
- `[F]` Switching scenes discards pending character and particle captures, even when you quickly return to the same scene. `D3D11`
- `[P]` Small changes to indirect lighting can update nearby samples together without replacing the entire lighting texture. `D3D11`
- `[F]` Travelling to a new map clears the previous map's indirect lighting. `Vulkan layer`
- `[F]` If an indirect lighting update fails, Northlight retries even when you stand still. `D3D11` `Vulkan layer`
- `[P]` D3D9 and D3D11 prepare large groups of models and shadows in parallel. The Vulkan layer divides the work of finding which triangles cast shadows under each lamp. `Windows x86 and x64`
- `[P]` When updating lamp shadows, Northlight reads character positions together and skips characters beyond the reach of every lamp. `Vulkan layer`
- `[P]` **Accelerated** mode reduces work on characters and particles in crowds. In the original Windows client (WoW build 12340), open **Overview → Game engine → Client engine optimizations**, choose **Accelerated**, save and restart WoW. **Standard** remains the default. `x86`
- `[P]` After loading screens and teleports, lighting and shadows return around your character first. Large buildings load in smaller pieces, and reflections can use a smaller scene when memory runs low. `x86`
- `[P]` Northlight reuses unchanged lamp shadows in busy rooms. On x64 DXVK, turning towards a crowd spreads new lamp shadows over several frames.
- `[P]` The five existing ambient occlusion methods and the filters for soft shadows do less work at the same quality settings. Character contact shadows are sharper.
- `[P]` Compatible terrain and models can record surface detail during the original draw. Distant models skip normal-map work beyond the material range while keeping their colour and depth. `D3D9`
- `[P]` Northlight skips more work on objects hidden from the camera while keeping the shadows they cast into view.
- `[P]` On supported Windows CPUs with unequal L3 caches, the original client can favour the larger cache for game and rendering work. `D3D9 x86`
- `[P]` Large maps build in parallel. Dungeons and raids reuse models from the outdoor cache, reducing the work needed on first install.
- `[F]` The original Windows client recovers more reliably after a graphics device reset or repeated continent changes. [Memory limits and known issues](release%20notes/release-0.4.1.md#compatibility-and-known-issues)

### Minor changes

#### Visibility and effects

- `[F]` Fixed disappearing glass and flickering glows on objects such as the tubes in Draenei buildings. `Vulkan layer`
- `[F]` Turning off Northlight effects restores the game's round shadows under characters. `Vulkan layer`
- `[C]` Turning or riding forward moves loose drops, snow and sand across the lens. Frost and settled dust stay in place. In **Advanced**, turn off **React to camera movement** for wind and natural settling alone.
- `[F]` Trees and roofs block solar glare more reliably. Distant peaks remain visible in clear weather, and spells no longer shine through dense fog.
- `[F]` Drifting fog banks appear alongside regional atmosphere again. Clouds fade into dense fog, and torchlight and spells follow the surrounding fog. Fixed brief flashes of black or green fog. `Vulkan layer`
- `[F]` Zooming out no longer makes your character's shadow disappear under a street lamp. Fixed a crash when several lamps updated shadows together in Dalaran. `Vulkan layer`
- `[F]` Fixed false snowfall when unrelated textures resembled snowflakes. `D3D9`
- `[F]` Fixed a blue patch above the Gates of Ironforge and bright triangles on the snowy ramp. Corrected overly bright objects in the Nexus, the Botanica and Utgarde Pinnacle.
- `[C]` Wide bloom has smoother diagonal edges. The HDR moon keeps its surface detail as it fades behind clouds.
- `[F]` Bright skies and auroras keep more colour in HDR. Fixed a second layer of glow over fog and water.
- `[F]` Fixed dark flashes on Dalaran floors, black rectangles near torches and a duplicate moon with **Forever**. World effects no longer cover the interface. `Vulkan layer`

<a name="windows-hdr-native-direct3d-9-and-vulkan-skies-2026-12-17"></a>

#### Display and compatibility

- `[A]` Choose **HDR10** alongside **scRGB** under **Display & engine → HDR output**. Switching back to SDR keeps the scene and settings visible. `D3D9`
- `[A]` The [stock Vulkan layer](x64-vulkan-layer.md#experimental-hdr-presentation) offers experimental scRGB output on supported Windows HDR displays. Use `gxDxgiPresent=0`, enable Windows HDR, set `ExperimentalHDR=1` under `[Renderer]` in `northlight-renderer.ini` and restart the game.
- `[A]` In HDR, **Emitter lighting (EV)** adjusts how strongly flames, lamps and nearby effects light surfaces. It ranges from 0 to +2 EV and defaults to +1 EV. **Reduce color banding** smooths gradients in the world and is on by default.
- `[C]` Small bright lights and black borders have less influence on HDR auto exposure. Bright lamps keep their extra range with legacy highlight expansion on. After a pause of two seconds or more, exposure starts from the new scene.
- `[F]` Translucent interface artwork now uses the game's original blend curve in HDR. The stock Vulkan layer estimates coverage for coloured overlays.
- `[F]` Names keep their contrast and grey quest markers retain their shading in HDR. In SDR, extra light on already bright models preserves more colour detail. `D3D9`
- `[F]` Restored minimap terrain and markers in HDR. Drivers with INTZ but no RESZ can now supply scene depth at 1×. `Native D3D9`
- `[C]` The bundled DXVK default moved from 3.1.1 to 3.2. DXVK 2.7.1 remains available for older drivers.
- `[F]` Fixed a lamp sometimes inheriting another lamp's shadow. `DXVK 3.2`
- `[F]` Fresh Windows installs with DXVK 3.2 enable the NVIDIA white-window fix for SDR and HDR. Existing installs and DXVK 2.7.1 can [enable the same fix](../renderer/docs/dxvk3-engine-name-test.md) for white skies and characters in windowed HDR.
- `[F]` Restored effects in sparse views of Stormwind and on newer clients using extended dynamic state. `Vulkan layer`
- `[F]` Restored characters and nameplates with command replay enabled and fixed a crash on exit. `Source-linked D3D9Ex`

#### Installation and diagnostics

- `[C]` Review the selected game folder and options before installing. The Windows D3D9 installer only checks that folder for a running client and lets you leave Tideglass out.
- `[C]` The Windows installer detects your D3D9 backend and keeps your saved selection, regional presets and dungeon choices. With Tideglass enabled on x64 D3D9, it also builds shoreline data from your game files.
- `[A]` The cache now includes ship and zeppelin models. The installer adds them to an otherwise current cache without rebuilding the continents.
- `[F]` The installer checks for missing terrain, model and lighting files before reusing a world cache. Rerun it after an interrupted update to recover the affected maps.
- `[A]` Open **Performance → Cost by family** on D3D9, D3D11 or either Vulkan renderer. Expand a family to see current and peak CPU and GPU times for each pass. Effects drawn together share one row. Select **Reset** to clear the peaks.
- `[A]` D3D11 also shows the frame graph, FPS lows, hardware readings and a compact HUD.
- `[F]` GPU times no longer drop to zero at high frame rates. Adaptive quality now waits for a complete GPU reading before changing quality. `Vulkan layer`
- `[A]` The gameplay benchmark accepts `--spawn` for a position and facing direction and `--spawn-map` for a map, including Outland.
- `[F]` The overlay catches short presses of **Ctrl+Alt+Shift+F12** and logs why a diagnostic capture was declined. `D3D9`

<a name="earlier-041-updates"></a>

[0.4.1 release notes](release%20notes/release-0.4.1.md) · [Compatibility and known issues](release%20notes/release-0.4.1.md#compatibility-and-known-issues) · [Performance measurements](release%20notes/release-0.4.1.md#performance-measurements) · [Commit history by day](release%20notes/northlight-0.4.1-commit-history.md) · [Full comparison with 0.3.218.17](https://github.com/aphelion105/northlight/compare/v0.3.218.17...v0.4.1)

## Maintenance releases

### 0.3.218.17 and 0.3.218.16 · November 26, 2026

#### Major changes

- `[A]` **0.3.218.17** added underwater views, slime, magma, ship wakes and a Windows installer for the combined x64 edition. `D3D9 x64`
- `[A]` **0.3.218.16** brought D3D9 to 64-bit Windows as a portable package. Both Windows downloads offered Tideglass 0.1.0, with surface water only on x64.

#### Minor changes

- `[F]` **Lighting.** Fixed animated torches lighting a surface twice and corrected how surface lighting blends in SDR.
- `[P]` **Rendering.** Reduced waits when only small sections of character or scenery data change.

### 0.3.218.15 · November 25, 2026

#### Major changes

- `[A]` **Water.** The x86 renderer gained support for Tideglass 0.1.0 with HDR, multisampling and rain. The combined Windows downloads followed in 0.3.218.16. `D3D9 x86`
- `[A]` **Lighting.** Adjust light on tree canopies and backlighting through the crowns independently. Moonlight now reveals ripples in the sand in Tanaris.
- `[F]` **Interiors.** Restored shadows from indoor lamps.

#### Minor changes

- `[C]` **Materials.** Snow, ice, wet stone and leaves catch the light differently.
- `[A]` **Diagnostics.** Press **Ctrl+Shift+F12** to inspect world normals and ambient occlusion separately.
- `[P]` **Crowds.** Reused model surfaces and reduced the number of nearby objects checked for lamp shadows. `D3D9`

### 0.3.218.14 · November 18, 2026

#### Major changes

- `[F]` **Lighting.** Indirect light stays visible while shadows load. Improved lighting around Dalaran wall lamps and in partially enclosed rooms.

#### Minor changes

- `[F]` **Materials.** Corrected surface relief when you look along a wall or floor at a shallow angle.
- `[P]` **Characters.** Reused poses across rendering passes and skipped distant model parts earlier.

### 0.3.218.11–0.3.218.13 · November 17, 2026

#### Minor changes

- `[P]` **0.3.218.13** reduced the work needed to draw terrain and shadows in large scenes.
- `[F]` **0.3.218.12** stopped fog from bleeding into the sky around trees. The changes prepared for **0.3.218.11** shipped in **0.3.218.12**. There was no separate 0.3.218.11 download.
- `[P]` **0.3.218.12** reduced delays when drawing fog and preparing local shadows with little free memory.

### 0.3.218.7–0.3.218.10 · November 16, 2026

#### Major changes

- `[F]` **0.3.218.10** restored effects on character selection and fixed surface detail disappearing while scenery loaded.
- `[F]` **0.3.218.8** kept lighting consistent between buildings and the objects inside them. Indoor lamps now cast shadows across more surfaces.

#### Minor changes

- `[C]` **0.3.218.9** reduced the size of saved diagnostic captures without losing image data.
- `[C]` **0.3.218.7** smoothed the transition from sharp contact shadows to softer edges.

### 0.3.218.4–0.3.218.6 · November 15, 2026

#### Major changes

- `[F]` **0.3.218.4** kept precipitation outdoors and restored fog beneath city overhangs.
- `[A]` **0.3.218.4** added separate controls for the sun and moon effects and their shafts of light.

#### Minor changes

- `[P]` **0.3.218.5 and 0.3.218.6** reduced waits when updating models and reused memory for materials across maps.
- `[F]` **0.3.218.6-interior-color** fixed gaps in indirect lighting and shadows inside buildings. This was a prerelease.

### 0.3.218.1–0.3.218.3 · November 13–14, 2026

#### Minor changes

- `[F]` **0.3.218.3** kept the sky continuous as foreground layers changed.
- `[F]` **0.3.218.2** stabilized ambient light while scenery loaded.
- `[F]` **0.3.218.1** restored Python 3.9 compatibility when generating game resources.

## 0.3.218

**November 13, 2026**

### Highlights

Change the look of a zone while you play, choose which dungeons to prepare and see nearby light sources cast shadows. In Northrend, the aurora can light the landscape.

### Major changes

**Settings and installation**

- `[A]` Added an in-game panel with live previews, presets and a performance display.
- `[A]` Choose dungeon and raid groups in the installer. It remembers your choices, reuses compatible world data and supports Unicode game paths.

**Lighting and materials**

- `[A]` Added shadows from nearby lights, grass and foliage, with optional softer edges farther from the object casting the shadow.
- `[A]` Added HDR with separate controls for the world and interface, five ambient occlusion methods and extra depth on compatible surfaces.
- `[A]` Added the Forever atmosphere, regional fog, rain and snow on the lens, and adjustable aurora lighting.

### Minor changes

- `[F]` **Lighting.** Lights attached to objects can stay visible when the source leaves the screen. Floating names keep their original colors.
- `[P]` **Loading.** Northlight reuses generated material maps between sessions and loads more world data on demand.

[Back to the latest build](#northlight-changelog) · [Earlier releases and Tideglass betas](https://github.com/lepola/northlight/releases) · [0.4.1 commit history](release%20notes/northlight-0.4.1-commit-history.md)
