# Changelog

## 0.4.1 + Tideglass 0.2.0 (2026-11-29)

The [December 25 update](https://github.com/aphelion105/northlight/releases/tag/v0.4.1) brings rain puddles to both D3D9 clients, adds reflections of nearby scenery and improves water in storms and underwater. All seven downloads use the same [v0.4.1](https://github.com/aphelion105/northlight/tree/v0.4.1) source. See [packages.json](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) for the exact commit and file hashes.

[Choose your edition](release%20notes/release-0.4.1.md#choose-your-download) · [Compare with the lepola 0.3.218 beta](release%20notes/northlight-0.4.1-vs-lepola-0.3.218.md) · [Complete commit index](release%20notes/northlight-0.4.1-commit-index.md)

### Rain puddles and underwater lighting (2026-12-25)

* **Rain on the ground.** Rain darkens exposed terrain and collects in flat areas and hollows. Puddles fill and dry over time, including when there is no lake or river in view. D3D9 supports the effect on x86 and x64 with system D3D9, DXVK 3 and DXVK 2. In **Water surface**, adjust **Puddle strength** or set `Puddles=0` in `water.ini` to turn the pass off.
* **Scenery in puddles.** The shared Tideglass shader can reflect buildings, trees and other visible objects. It uses the sky where the reflected ray leaves the screen or misses the scene. The Vulkan layer keeps rain streaks in front of wet ground.
* **Drops and wakes.** D3D9 x64 and the Vulkan layer now use the game's drop positions for nearby rings. Procedural rings cover distant water and missing drop data. Characters and NPCs moving through water leave spreading ripples. The x64 D3D9 installer builds a local liquid archive for water levels, shoreline distances and contact detection.
* **Storms and underwater views.** In the Vulkan layer, storms and thick fog mute the sunlight on water. `OvercastWater` controls the change. Underwater lighting and visibility now account for the submerged camera, and the view from below can reflect cached scenery and ships. Water and slime follow their separate settings. The stock Vulkan layer still gates these [Tideglass features](x64-vulkan-layer.md). Native Vulkan is a separate build.
* **Renderer comparisons.** The gameplay benchmark stages water settings on Python 3.9 and newer, verifies the executable it launches and records which Vulkan effects were enabled. An isolated Tideglass comparison can stage matching settings and check run records for x64 DXVK, the Vulkan layer and Native Vulkan.

[PR #134](https://github.com/aphelion105/northlight/pull/134) · [PR #135](https://github.com/aphelion105/northlight/pull/135) · [All changes since December 24](https://github.com/aphelion105/northlight/compare/2e244af726e133f9d7c53efddc496904c4a47aa0...v0.4.1)

### Dalaran shadows and moving water (2026-12-24)

* **World shadows.** Large buildings load in smaller pieces. Nearby static geometry can keep casting shadows while the camera turns, and compatible shadow draws share work. The 32-bit client can load small models when there is too little free address space for a full region.
* **Detailed reflections.** Tideglass tracks moving ships and characters, refreshes scenery after changes to world settings and handles the waterline on moving surfaces. The 32-bit client can reuse compatible textures and building geometry for a smaller nearby reflection scene under memory pressure.
* **Transport cache.** The installer exports ship and zeppelin models for reflections. An otherwise current local cache only needs the new transport step. A prebuilt cache without that step needs an updated archive or a local rebuild.
* **Water in motion.** Contact ripples persist as objects move. Updates also cover crest ripples, open-water blur, reflection distance, scaled sampling and debug views.
* **Lighting near water.** More alpha-tested surfaces preserve the lighting mask when they cover an earlier effect. This addresses a source of brightness changes when turning near a stream.
* **Vulkan layer.** Water, slime and magma use separate coverage. The layer applies regional slime styles, supports water controls and lamp highlights, and smooths water edges with FXAA. Lava controls magma shading and glow independently of water. Glow only runs after successful magma shading.
* **Captures and diagnostics.** The D3D9 overlay remembers short presses of Ctrl+Alt+Shift+F12. The log reports rejected capture requests and unsupported mask states. Profiling breaks down local lights, far shadow updates, Present and command queue waits. On x86, MemMap tracks new heap segments and identifies the client runtime heap when it can verify the allocator.

[PR #132](https://github.com/aphelion105/northlight/pull/132) · [Changes since the earlier December 24 packages](https://github.com/aphelion105/northlight/compare/a16157555a3eae83ca61b420e93715c926bac257...2e244af726e133f9d7c53efddc496904c4a47aa0)

### Dalaran lighting, water and shadow updates (2026-12-24)

* **Cache update.** Run the installer again, including if you installed the December 22 packages. It refreshes scene and lighting data and rebuilds your selected dungeons and raids. Leave the old cache in place so the installer can reuse unchanged data.
* **Indoor lighting.** GI now reaches more walls and floors that already have lighting baked into their textures or vertex colors. In dark rooms, surfaces farther from an opening can stay darker. The default mix applies the full GI correction to recognized surfaces and retains 20% of the original room fill. Both controls remain adjustable.
* **Tideglass.** Indoor water uses local lighting and indirect light. Detailed reflections can include nearby architecture. Under memory pressure the 32-bit client can reuse resident reflection geometry, pause updates and resume them as space returns.
* **Lamp shadows.** D3D9 and D3D11 can reuse individual shadow faces when a change elsewhere leaves the light's casters intact. Vulkan refreshes the cube when a light gets a new set of casters, including when a light starts ignoring its own model. Distant sun and moon shadows share a small direction tolerance across the renderer paths.
* **Travel and loading.** The 32-bit client keeps GI material texels in a bounded window. Optional geometry requests recheck candidate free blocks before allocating. The D3D9 command stream can start work before a world snapshot finishes and submit the scene while the previous frame is still running, with the latency limit in place.
* **Vulkan layer.** Characters can cast shadows from lamps. The layer prepares nearby lights before they enter view, supports tuning individual emitters and reads the Water panel settings together with capture requirements. This update also includes fixes for sky flicker, clouds above fog, light from windows and missing lantern light.

[Changes since the December 22 packages](https://github.com/aphelion105/northlight/compare/f600f5d126502bc7c11e2d556734bb8798d3e810...v0.4.1)

### Ghosts and lighting (2026-12-22)

* **Ghosts near water.** Ghost sailors and other faded characters keep their original transparency with Tideglass active. You can see the deck through them again. D3D9, D3D11 and Vulkan now share the rules that keep opaque surface effects off these models.
* **Shadows.** Turning the camera no longer makes world shadows flicker when buildings or models use an earlier camera position. Nearby lamps keep steadier shadows when several lights compete for the last available slot.
* **32-bit map changes.** Lighting and shadows return sooner after a teleport or a loading screen. Northlight prepares lighting for the area around the camera first, then fills in distant shadows in the background.
* **Graphics presets.** Quality, Balanced and Performance now adjust indirect lighting, surface detail and supported water reflections together. Switching presets in the menu keeps your sky style, display and engine settings. The 32-bit client can keep indirect lighting and shadows active with less memory available.
* **Windows x64.** The Vulkan layer starts effects in views with little visible geometry, including parts of Stormwind. The D3D9 renderer checks the running client for the camera, sky, weather, native shadows and water data it needs.
* **Vulkan rendering.** The Windows x64 layer keeps textures and other GPU resources alive until the commands that use them have finished. It also picks compatible spell fog and lighting shaders. [Vulkan fixes and validation in PR #125](https://github.com/aphelion105/northlight/pull/125)
* **Source-linked D3D9Ex.** With `CommandStream=1`, character models and nameplates render correctly again. The renderer keeps the world, sky and liquid type in sync with each draw. Closing WoW now releases the unit outline shader before unloading D3D9, fixing a crash on exit.

We checked the ship scene on the original 32-bit Windows client with DXVK. The source-linked x64 checks covered SDR, HDR, direct rendering, command replay and shutdown with effects enabled and disabled.

[Graphics presets and lighting](https://github.com/aphelion105/northlight/pull/123) · [D3D9 x64 compatibility](https://github.com/aphelion105/northlight/pull/124) · [Ghosts and D3D9Ex](https://github.com/aphelion105/northlight/pull/126) · [All changes since December 21](https://github.com/aphelion105/northlight/compare/dddb6bfacf3e9cbb8090f78c0426c0a6c1ba330e...v0.4.1)

To update, close WoW and [download your edition](release%20notes/release-0.4.1.md#choose-your-download) again. Keep your settings and existing world cache. Rebuild source-linked clients with the updated Native Vulkan kit.

### Weather and Vulkan compatibility (2026-12-21)

[Weather changes in PR #122](https://github.com/aphelion105/northlight/pull/122) · [December 21 weather changes](https://github.com/aphelion105/northlight/compare/58d64aa1db01f1238dacc4ae1c9f21950d2ec68e...dddb6bfacf3e9cbb8090f78c0426c0a6c1ba330e)

* **Rain on the lens.** Drops spread on impact, join other beads and lose water as they slide. A moving drop shrinks while the wet trail narrows and fades. Small stationary beads stay round. Thin trails have smoother edges, and merging streams leave fewer seams.
* **Snow and frost.** Snow on the lens uses the same clumps as falling snow. Fine grains soften at small sizes, and melting snow leaves visible water. Frost builds up around the edges.
* **Storm lighting.** D3D9 and the Vulkan layer keep the measured cloud cover when a camera turn moves the sun out of view. D3D9 also corrects the fog contribution of foreground rain against dark terrain in HDR.
* **Vulkan on Windows x64.** The layer restores effects on clients that enable extended dynamic state. The updated client manifest recognizes an additional build, and the log identifies the matching entry and reports which checks passed.

The lens simulation and rain and snow shaders are shared across D3D9, D3D11, the Vulkan layer and source-linked Native Vulkan. In a one-second GPU test at full rain, the refracted width of an isolated drop went from 22 to 11 pixels on both x86 DXVK and x64 system D3D9. Other drops can replenish a stream during play.

For the weather fixes, [download your edition](release%20notes/release-0.4.1.md#choose-your-download) again even if you installed an earlier December 21 build. Close WoW and keep your settings and world cache. Native Vulkan developers should rebuild with the updated kit.

### First launch and settings (2026-12-21)

[First launch and settings changes](https://github.com/aphelion105/northlight/compare/a875ee08fd5edf077ad574ef319078c5b9823a11...ca5251c9365327af93e401d319abef6aa642495b)

* **First launch.** Preview a quality preset, then compare **Default** and **Forever** sky and lighting. **Back** keeps both choices. **Save and continue** writes them together and shows the shortcut for reopening settings. Closing setup discards the previews. **Skip** keeps an existing custom configuration and goes straight to the shortcut.
* **Settings.** Overview brings together presets, quick toggles and pinned controls. Search by label or INI key. **Advanced** applies across pages and reveals **Performance** and **Diagnostics** on supported renderers. On the original 32-bit Windows client, choose **Overview > Game engine > Client engine optimizations** to change mode. Save and restart WoW for the change to take effect.
* **Lighting and shadows.** Character contact shadows are sharper. The Forever sky style restores directional canopy lighting and backlighting through tree crowns. The stock Vulkan layer corrects torch glow and fog on cobwebs.
* **Vulkan.** Performance shows GPU timings by effect family, including maximum times. Timing values stay visible between samples. The layer also recognizes an additional x64 client build.

### Crowds and capture stability (2026-12-21)

[Changes since December 20](https://github.com/aphelion105/northlight/compare/034665c152e925a4b1ebf0068b16361e2c4e44fa...v0.4.1)

* **Crowded scenes.** On the verified 32-bit Windows client with packaged DXVK, `accelerated` reuses model inputs, combines compatible normal writes and checks shadow storage before copying geometry. It prepares eligible particle lists on workers, checks the results before use and falls back to the original path when necessary. It also narrows equipment light searches and combines writes to the driver and the CPU copy. The [startup settings](development.md#windows-x86-client-engine-modes) explain how to turn individual paths off. The default remains `standard`.
* **World loading and shadows.** Accelerated builds can use bounded scratch space to prepare geometry and shadow data in parallel. When many nearby characters consume the usual shadow allowance, a small reserve protects the character in front of the camera.
* **Capture and shutdown.** The 32-bit DXVK proxy checks the actual surface size and available address space before large readbacks after a device reset. It can release idle storage and retry the memory check once. Under persistent pressure a capture can still fail. The renderer releases cached aurora shaders before device teardown.
* **Stock Vulkan.** The layer protects translucent details such as cobwebs, uses world depth for fog on stock water when no Tideglass surface is verified, and moves probe packing to a worker. Frame pacing logs and profiling tools help diagnose slow frames. The layer uses the updated Vulkan file names and shared client build catalog.

Two separate 60-second checks in Dalaran with 512 NPCs measured **20.20 FPS** on the December 20 release and **23.16 FPS** on the accelerated candidate before integration. Both used build 12340, DXVK 3.2, 3840 x 2160, Quality, 40-yard actor shadows and all 18 effects. Frame time at the 95th percentile fell from 56.13 to 48.99 ms. The automatic normal cache settled at 192 and 96 MiB respectively. Results depend on scene and memory pressure. These measurements cover the 32-bit DXVK path only.

The candidate passed all 11 [stress route](stress-route.md#stormwind-keep) checkpoints. GI returned within 525 ms and shadows within 593 ms after readiness. One gameplay frame took 91 ms in Stormwind. The original reported capture crash has not been reproduced under a debugger.

### Client optimizations and Vulkan fog (2026-12-20)

[Changes since December 19](https://github.com/aphelion105/northlight/compare/6bdb5e0cb64f9719586a73ddc944e3f283a3ee49...v0.4.1)

* **Busy scenes on the original Windows client.** [PR #114](https://github.com/aphelion105/northlight/pull/114) adds an optional `accelerated` mode for build 12340. It reduces work on animated models, particles and shader constants. DXVK can also reuse compatible opaque model state. In **Overview > Game engine > Client engine optimizations**, choose a mode, save and restart the client. The default is `standard`. See the [three modes](development.md#windows-x86-client-engine-modes) for details.
* **Shared renderer work.** Geometry preparation can build large spatial trees in parallel. Shared [CPU helpers](cpu-simd.md) select supported instructions at runtime. The affected operations depend on the renderer. The x64 clients retain their own model and animation paths.
* **Lighting and capture.** D3D9, D3D11 and both Vulkan paths share lamp shadow ownership checks. D3D9 and the Vulkan layer check available memory before large readbacks. The [stress route](stress-route.md) now includes the empty Stormwind throne room between crowded stops and checks whether global illumination (GI) and directional shadows return after transitions.
* **Stock x64 client.** The [client catalog](https://github.com/aphelion105/northlight/commit/07a4d36d4eb5fa43b9e737bd03ae5da72f22ce22) adds support for build `v0.9.1-fd0cb299`. On stock Vulkan, spell effects use regional fog when there is no imported profile. Lamp fog follows the configured local light limit. With fog parity enabled, the layer uses the imported atmospheric profile and reuses fog samples across frames.
* **Terrain loading.** Tideglass now accepts terrain cells that set the shadow flag but have no shadow data. Incomplete shadow records still go through validation.

#### Dalaran with 128 equipped NPCs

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

Compare each row with its own control. Both x86 DXVK rows share the same control. System D3D9 used an offscreen device. The two linked clients used original enGB archives. The benchmark checked the camera, graphics and roster hashes for each pair. Each backend ran twice per build, with the order reversed for the second pair. Two extra x86 DXVK runs used standard mode on the new build. Small differences can fall within run-to-run variation.

All 34 runs passed the scene and settings checks. Both GI and directional shadows were active in all 3,847 sampled world frames on D3D11 and the two Vulkan paths. D3D9 reported both effects at all 70 checks taken from complete 120-frame windows. These periodic checks cannot rule out a brief gap between samples.

The biggest measured gain was on x86 DXVK with acceleration enabled. D3D11 remained near 11 FPS. The Vulkan layer averaged 28.87 FPS on both builds, with frames over 100 ms in each. Native Vulkan was slower in both pairs, by 0.35 ms per frame on average. Its median frame time rose by about 0.10 ms in each pair. The timings alone do not identify the cause.

#### Two-lap stress route

An earlier x86 DXVK 3.2 test compared two engine modes on the same development build before the x64 and Vulkan updates were integrated. The timed gameplay windows averaged 122.70 FPS in standard mode and 132.42 FPS in accelerated mode. The 95th percentile frame time fell from 15.70 to 13.45 ms. GI and directional shadows recovered at all 21 visits. These figures exclude loading and travel. The route has ten stops with 128 NPCs and one empty throne room per lap. It does not measure a stationary crowd of 512 NPCs.

**Known limitation.** On 32-bit system D3D9, one stress lap completed, but a second visit to Icecrown failed while allocating a texture. Water and lens effects can pause under memory pressure. The DXVK result applies only to that backend.

### Ambient occlusion, indoor lighting and soft shadows (2026-12-19)

* **Ambient occlusion.** SSAO groups depth reads by angle and skips samples outside the screen. HDAO, HBAO+, GTAO and ASSAO avoid repeated depth calculations and handle rejected samples consistently. You can keep your current AO method and preset. [SSAO](https://github.com/aphelion105/northlight/pull/110) · [Other AO methods](https://github.com/aphelion105/northlight/pull/111)
* **Rooms and fog.** Lights outside the view no longer expand the area shaded for nearby lamps and fog. The indoor lighting pass reuses filter samples and reads the scene and fog at the correct texel centers. [Light and fog bounds](https://github.com/aphelion105/northlight/pull/106) · [Indoor lighting](https://github.com/aphelion105/northlight/pull/108)
* **Lamp shadows.** The renderer shares filter weights across shadow samples, simplifies distance calculations and skips writing empty corrections. Soft shadows retain their sampling pattern and the same treatment of edges between shadow map faces. [Blocker distances](https://github.com/aphelion105/northlight/pull/107) · [Filter samples](https://github.com/aphelion105/northlight/pull/109) · [Point lighting](https://github.com/aphelion105/northlight/pull/113)
* **Sun and moon shadows.** The filter reuses weights along each row and skips work where the surface already receives no direct light. In the Stormwind throne room at 4K on D3D9 x86, median GPU time for this pass fell from 0.168 to 0.100 ms. That measurement covers the shadow filter alone. [Shadow filter measurements](https://github.com/aphelion105/northlight/pull/112)

[Changes since the previous 0.4.1 build](https://github.com/aphelion105/northlight/compare/39da75db993d87b9370bbd7b8f5226c37b85fd5e...6bdb5e0cb64f9719586a73ddc944e3f283a3ee49)

### Faster local shadows and a Vulkan camera fix (2026-12-19)

* **Rooms with many lights.** D3D9, D3D11, the Vulkan layer and Native Vulkan share faster checks for which objects can cast shadows into each face of a light’s shadow map. Soft shadows keep the same sample pattern, resolution and light limits. [Light and shadow reuse](https://github.com/aphelion105/northlight/pull/99) · [Filter samples and projection tests](https://github.com/aphelion105/northlight/pull/101) · [Soft shadows](https://github.com/aphelion105/northlight/pull/102)
* **CPU and GPU work.** Independent batches of shadow calculations can run on worker threads while draw calls stay in order. D3D9 and the Vulkan layer can reuse distances already calculated for the scene. D3D11 keeps cached shadows when lights change order. [Shadow preparation](https://github.com/aphelion105/northlight/pull/100) · [Light and pose checks](https://github.com/aphelion105/northlight/pull/103)
* **D3D9 on x86 and x64.** Northlight can reuse a finished shadow map face when the light, view, geometry and relevant bone transforms match. If an object moves or its pose cannot be verified, the renderer draws the face again. In the Stormwind throne room, this cut copies from 55 to 5 and shadow replay draws from 140 to 23 per frame. [Results and image checks](https://github.com/aphelion105/northlight/pull/104)
* **Stock x64 Vulkan.** The layer now matches the camera used to draw the world before it reconstructs positions from depth. This fixes dark flashes on Dalaran floors when panning and a black rectangle that could grow as you approached a wall torch. [Camera fix](https://github.com/aphelion105/northlight/commit/2aa6d65a1a61a56617103ced56c84f09ba335f9b)
* **Diagnostics.** The shared settings list identifies the optional x86 D3D9 scene recorder as unavailable on the Vulkan layer. [Recorder settings and previous release notes](https://github.com/aphelion105/northlight/pull/98)

[Changes since the December 18 build](https://github.com/aphelion105/northlight/compare/95b45033d639e6e463a226440f79939ac07cb8ee...39da75db993d87b9370bbd7b8f5226c37b85fd5e)

### Steady lamps, Vulkan effects and QA recording (2026-12-18)

- **Local light and shadows.** Turning the camera in Stormwind could make a stationary lamp cast a shadow across its own light. Small rounding differences in the glass position caused the renderer to lose track of which lamp owned it. D3D9, D3D11, the Vulkan layer and Native Vulkan now check all three vertices together. Nearby lamps and opaque housings still cast shadows. [Fix and regression tests](https://github.com/aphelion105/northlight/pull/97)
- **Stock x64 Vulkan.** The layer now applies world effects once per frame before the UI. Previously it could apply them up to three times and affect the interface. The layer also excludes the skybox from the water and effect masks. This fixes a missing moon above Dalaran. [Vulkan change](https://github.com/aphelion105/northlight/commit/95b45033d639e6e463a226440f79939ac07cb8ee)
- **Optional x86 D3D9 QA recording.** With the separate private helper and **Command stream** enabled, turn on **Record QA scene (15 seconds)** in **Diagnostics** and restart. Press **Ctrl+Alt+F12** once per launch to save the preceding 15 seconds and keep playing. A worker recycles expired frame data and keeps the resource state needed for replay. If the queue fills, recording stops to avoid blocking gameplay. Recording defaults to off. [Capture guide](northrend-baseline.md#qa-scene-capture)

### Clear skies, baked lighting and shadow stability (2026-12-18)

* Clouds and distant peaks are visible again in clear weather. The clear-air profile now limits how quickly fog thickens over distance. Local fog banks and storm profiles keep their original settings.
* Fixed a blue patch overhead at the Gates of Ironforge. Missing terrain heights now affect only layers that follow the ground.
* Fixed triangular changes in brightness across baked surfaces such as the snowy ramp at Ironforge. D3D9, D3D11 and both Vulkan paths now use the same shader functions for the lighting reference, ambient share and fog coverage. [Rendering changes](https://github.com/aphelion105/northlight/pull/95)
* With Forever skies enabled, the stock Vulkan layer keeps the original moon hidden across frames. [Moon fix](https://github.com/aphelion105/northlight/commit/1707fd02)
* D3D9 and the Vulkan layer can retain a lamp's shadow slot for up to three seconds after it leaves the screen. The layer also reuses caster data by lamp and keeps distant sun and moon shadows stable as the client rotates frame buffers. [Dalaran shadow fixes](https://github.com/aphelion105/northlight/commit/cfce42f7)

### Water tiles and distant fog (2026-12-18)

* Fixed rectangular patches of stock water that covered Tideglass waves, reflections and fog on D3D9. The renderer now recognises each water draw while its distance mask shader is active. It still restores translucent objects and effects in front of the water.
* Verified three views of Lordamere Lake and one of the sea at Southshore in the original x86 D3D9 client. The dark steps along the horizon are gone.

### Local lights and a full cache refresh (2026-12-18)

* **One full rebuild.** Run the new installer even if you already have 0.4.1. It regenerates terrain and models for all four continents, local lights, fog, sun and moon assets, then rebuilds and validates your selected dungeons and raids. It also regenerates the enabled art layer, including the emission catalogue. The installer keeps your settings, presets and choice of instance groups. You can leave WoW’s own cache alone.
* **Materials and water.** D3D9 generates fresh material maps as you play. Tideglass rebuilds reflection textures on demand and the Vulkan layer starts a fresh pipeline cache. A second install with identical inputs reuses the new data.
* **Lanterns, weapons and spells.** A swinging lantern’s glass could block its own light. Northlight now distinguishes overlapping glass from the frame, which still casts a shadow. Weapon and spell lights stay attached to their source when effects overlap. D3D9 also keeps the original particle data available for delayed draws. The animated glow on the Goldshire cart lantern can still flicker with Northlight disabled.
* **Hidden surfaces.** D3D9 can skip work on objects confirmed to be hidden from the camera. D3D11 and Vulkan can reject covered pixels earlier in supported passes. Objects outside the view can still cast visible shadows. Frame rate depends on the scene.
* **x64 upgrades.** D3D11 and Native Vulkan now include their own `Install.cmd`. Run the installer from your edition to update its files and rebuild the shared cache. D3D11 also regenerates materials, SpellFog, liquid geometry and water colours from your MPQs. Native Vulkan installs assets for your matching source-linked client. The stock Vulkan installer continues to refresh an existing managed cache.

[Changes since December 17](https://github.com/aphelion105/northlight/compare/cb84482fe67b36b383ec222569cce64cc8dba308...95b45033d639e6e463a226440f79939ac07cb8ee) · [Local lights and camera culling](https://github.com/aphelion105/northlight/pull/91)

### Windows HDR, native Direct3D 9 and Vulkan skies (2026-12-17)

* **DXVK 2.7.1 on NVIDIA.** Windowed HDR could turn the character and sky white even when the log reported active HDR. The Windows colour fix for DXVK 3 now also covers the bundled 2.7.1 backend. On a fresh `dxvk2` install or an existing client, set `DxvkEngineNameWorkaround=1` under `[Renderer]` in `northlight-renderer.ini` and restart WoW. An explicit `0` keeps it off. [How to check the fix](../renderer/docs/dxvk3-engine-name-test.md)
* **Particle lighting.** Native D3D9 can now use the portions of vertex and index buffers that the game has already uploaded. This restores lights that went missing when Northlight had only part of a buffer. It adds no GPU readback for particle lights.
* **Depth without RESZ.** On drivers that support INTZ but lack RESZ, Northlight can read depth directly at 1×. The release check now verifies that the renderer attached the depth texture before accepting this configuration. For native D3D9 on those drivers, use `SET gxMultisample "1"` in `WTF/Config.wtf`. Native MSAA still requires RESZ.
* **Stock x64 Vulkan.** Setting `Effects=0` now disables the **Forever** sky’s sun and moon effects too. The gameplay benchmark now includes the sky assets.

[Changes since the previous December 17 build](https://github.com/aphelion105/northlight/compare/6068d5b823e4541c862dea93d28d3d8674bf8188...cb84482fe67b36b383ec222569cce64cc8dba308)

### Sunlight, moving lights and water fog (2026-12-17)

[All 19 commits since the water update](https://github.com/aphelion105/northlight/compare/22329db4fe17fb3e9d0e61af304e643f2f3dfbba...6068d5b823e4541c862dea93d28d3d8674bf8188) · [Moving lights and fog](https://github.com/aphelion105/northlight/pull/89) · [Solar glare](https://github.com/aphelion105/northlight/pull/90)

* **Solar glare.** A tree trunk or roof now blocks the glare around the sun and the wash of light over nearby objects. D3D9, D3D11 and both Vulkan integrations check 16 points on the sun each frame. Partial cover dims both effects. Full cover removes them.
* **Moving lights.** Light from equipment and spell particles stays with its source through camera turns, brief gaps and overlapping effects. Short flashes still appear immediately.
* **Water in the distance.** With game fog enabled, Tideglass uses the zone’s fog curve at the visible water surface. The far end of a lake fades with its banks. Both Vulkan integrations also use the surface depth for haze and fog so objects in front of the water stay clear.

#### Experimental sky lighting on stock x64 Vulkan

* The **Forever** sky preserves the game’s foreground sky layers. Clouds can dim the sun and moon and cast moving shadows on terrain. Sunlight and moonlight can cast separate shadows at twilight.
* Lightning can briefly light the ground when local and equipment lights are enabled and the game folder contains `northlight-emission.bin`. Probe lighting can pick up moonlight and the colour of the aurora. The layer clears the aurora’s contribution when you change maps or the ribbons disappear.
* To try these features, set `NORTHLIGHT_VKLAYER_EVIDENCE=Sky,Lights,Gi` before launch. Set the game’s shadow quality to **0** for Northlight directional shadows. Add `,Tideglass` to the list to test water too. [Vulkan setup and feature requirements](x64-vulkan-layer.md)

### Water and reflections

[All 17 commits since the December 16 packages](https://github.com/aphelion105/northlight/compare/c323c68e0de9d7a73d9229199da7f6243a020418...22329db4fe17fb3e9d0e61af304e643f2f3dfbba) · [Rendering changes and stress tests](https://github.com/aphelion105/northlight/pull/88)

* Tideglass preserves spell shields, loot sparkles, fishing pool rings and translucent model details such as siren fins when water is behind them.
* Scenery reflections fade with the game’s fog. Fully obscured hills no longer leave a solid outline across the water. Clear views keep their long reflections.
* The Vulkan layer recognises `WowClient64-v0.9.0-dda4e629`. Tideglass on this layer still requires the [experimental switch](x64-vulkan-layer.md). The stress tests ran with all experimental families enabled.
* The renderers share the fog visibility calculation. D3D11 and the Vulkan layer also share screen-space reflection tracing, and D3D9 and the Vulkan layer use the same rules to recognise foreground blends.

### Package refresh (2026-12-16)

[All 66 commits since the December 14 packages](https://github.com/aphelion105/northlight/compare/4dd7c6cf165ea2087a65d5ad355151dcccc21f7c...c323c68e0de9d7a73d9229199da7f6243a020418) · [Dalaran measurements](investigations/dalaran-crowd128-20261214.md) · [Backend test matrix](https://github.com/aphelion105/northlight/pull/87)

#### A crowd under several lights

* **Direct3D 9.** Adjacent model sections can reuse lighting and stencil decisions. The original Windows client can skip unchanged sections of animation data and process up to 24 compatible commands together while preserving draw order. It starts shadow preparation early when the current pose is ready and falls back to the full calculation if the selection changes.
* **Direct3D 11.** The add-on groups character shadow work for up to 32 lights at a time. It keeps the full shader for unfamiliar materials and preserves shadow casters behind lava.
* **Vulkan.** The layer prepares each set of character draws once per shadow pass and reuses geometry already on the GPU. D3D11, the Vulkan layer and the source-linked Vulkan client use shared rules to skip scenery outside each face of a lamp’s shadow map. In a Dalaran frame, the source-linked client submitted 16,950,484 of 34,026,288 candidate scenery triangles across 216 lamp shadow faces. Characters outside the camera view can still cast visible shadows.

#### Street details and compatibility

* **Shop signs, notice boards and banners.** The world cache now includes static objects placed by the server. Their sun shadows can stay on the ground after the objects leave the screen. The four D3D9 installers include [AzerothCore placement data](../licenses/azerothcore-spawns.txt). Older scenes [rebuild once](../renderer/docs/cache-generator-versions.md) on the next cache build.
* **DXVK 3.2.** Reusing a shadow map could leave the previous lamp’s shadow in place. Northlight now clears the destination before restoring a cached face on this runtime. Image checks covered 1,704 visible and 6,816 restored faces on each of system D3D9, DXVK 2.7.1 and DXVK 3.2.
* **Stock x64 clients.** The D3D9 and Vulkan downloads include the updated client catalogue for shadow control. The Vulkan layer shares menu and weather texture recognition with D3D11, skips unrelated uploads before scanning their contents, and now enables the Screen weather family by default (rain-streak blending gated on `Weather`, rain mist suppression, character/menu backdrop precipitation and snow lens, and `RainDropSize`/`SnowFlakeSize`). [Vulkan settings and feature coverage](x64-vulkan-layer.md)

#### What we tested

All 20 offscreen runs passed at 3840 × 2160 with the Quality preset. Each of ten Windows configurations completed the [ten-stop route](stress-route.md) with 128 NPCs at every stop and a separate stationary Dalaran run with `gxFixLag=1`. The two scenarios have separate timings. The [paired Dalaran tests](investigations/dalaran-crowd128-20261214.md) show how individual optimizations affected frame time. Experimental camera occlusion queries remain confined to profiling builds.

### Package refresh (2026-12-14)

[All 27 commits since December 13](https://github.com/aphelion105/northlight/compare/822e2d6cf7fd2fdfd5346d92a45e370a1f013ed6...4dd7c6cf165ea2087a65d5ad355151dcccc21f7c) · [Latest 10 commits](https://github.com/aphelion105/northlight/compare/fb9851daadfd342ce0b785ef808c3a9e6021b6e9...4dd7c6cf165ea2087a65d5ad355151dcccc21f7c) · [4K results and effect coverage](investigations/native-d3d9-vulkan-gi-20261214.md)

#### City lights on x64 Vulkan

* **Moving characters.** With experimental probe lighting enabled, the Vulkan layer can now use nearby characters’ positions when calculating bounced light. This works even when character shadows are off. Local lights and GI remain [opt-in](x64-vulkan-layer.md).
* **Shadows from several lamps.** In Dalaran, workers building shadows for different lamps could remove the same geometry from the cache and crash the game. They now take turns updating the cache. A two-lamp GPU test checks that they draw the same frame as the serial reference.
* **Lighting checks.** The Vulkan benchmark reports GI activity once the grid has usable probes. D3D9 and Vulkan share the order in which they calculate the static grid. [See the Dalaran check](investigations/native-d3d9-vulkan-gi-20261214.md#stock-x64-vulkan-in-dalaran)

#### Dive beneath Ratchet Harbour

* **Water and foam.** Four standard Quality programs now fit the tested Direct3D 9 device’s 4,096-slot limit. Tideglass can shade the water surface, draw the underwater view and keep the original foam pattern. Entering the game underwater and resetting the device both initialise the noise texture when needed.
* **Reflections.** Converted buildings and duplicate placements with a full turn of rotation no longer block the entire scene. If a decorative prop references a missing texture, the streaming importer can skip that prop and keep the shoreline. Required terrain textures still have to load.
* **32-bit memory.** Changing continents retires stale terrain and model data earlier. On the way to Elwynn, the first memory trim queued 18.5–19.5 MiB in four pre-release tests, down from 174–178 MiB in two controls. The [previous packaged run](investigations/native-d3d9-effects-20261214.md) queued 49.2 MiB and retried one geometry upload. The existing guard can still pause Tideglass and weather on the lens.

#### Less work per frame on the original Windows client

* **Crowds and interface.** Consecutive characters can reuse the same shader bindings. Adjacent UI quads share uploads while keeping their draw order. A 64-draw test fell from 28.66 to 5.95 µs with identical pixels.
* **Lighting and rain.** The renderer reuses depth from the current frame and skips material samples that cannot affect the final colour. Temporal lighting keeps all 24 samples. Large showers took 2.25 ns of CPU time per splash record, down from 4.35 ns.
* **Geometry.** When a new buffer cannot fit in the available address space, Northlight avoids walking the entire process memory map. Casters can still use verified game buffers or an already uploaded mesh.

**4K Quality on native D3D9.** The December 14 Windows ZIP delivered **169.12 gameplay FPS** over 16,074 frames on our ten-stop route with 128 NPCs at each stop. Including travel and loading, the average was **143.26 FPS**. In this run, 32-bit memory protection paused Tideglass in Elwynn and kept it paused through the return to Ratchet. [Results by location](investigations/native-d3d9-vulkan-gi-20261214.md) · [Earlier water tests](investigations/native-d3d9-effects-20261214.md)

#### Other changes in this refresh

* **Characters and terrain.** The renderer can capture surface normals while drawing a model or terrain tile. Eligible cutouts keep the game’s alpha test. The fallback handles unsupported shaders.
* **Shadows.** A verified draw can reuse existing model buffers instead of uploading the same geometry again. Unchanged terrain tiles can share depth data. In Valgarde the median bulk upload fell from 15.17 to 0.58 MiB per sampled frame.
* **Rain and water.** Large showers take less CPU work to sort. Tideglass can use the same scene copy for sky reflections and anti-aliasing, refreshing it after underwater effects.
* **Memory and scheduling.** An active normal target can survive memory pressure when enough address space remains. On compatible Windows CPUs with unequal L3 caches, Northlight can prefer the larger cache. Set `NORTHLIGHT_CACHE_PLACEMENT=0` before launch to opt out.
* **Development.** The x64 build can recover from a corrupt Zig cache. CI checks test discovery on Windows and Linux. The [x64 client notes](wowclient64-client-notes.md) document client internals, and the test runner can compile fixtures in parallel, share the Zig cache and report elapsed time for long tests.

#### Steady shadows and fog on x64 Vulkan

Turning the camera in Stormwind’s Trade District could make outdoor fog and static sun shadows disappear together. The Vulkan layer now keeps those effects stable through the affected camera angles. [Investigation](investigations/shadow-fog-camera-dropout-20261213.md)

### Package refresh (2026-12-13)

This build includes [32 commits since December 12](https://github.com/aphelion105/northlight/compare/5cde0c57fa0f5424228ca32a9f88c881f7bb8ac2...822e2d6cf7fd2fdfd5346d92a45e370a1f013ed6), including eight merges.

#### Find your settings and see what changed

- **Index** groups settings by task across D3D9, D3D11 and both Vulkan integrations. Search with **Ctrl+K**, pin a regional setting or use Back and Forward to return to a previous page. The panel remembers which groups you opened and where you scrolled.
- **Overview** puts **Sky style** and supported Tideglass controls together. The standalone panel stays visible during slider edits. Hold **Compare** to check the saved view, then review individual edits in **Changes**. In ReShade, choose **Save and apply**. [Settings guide](../renderer/docs/settings-menu.md)

#### From dusk to the first light of dawn

- **Distant terrain.** With World Fog and the Forever sky active, the colour of the lower sky carries into distant ridges. A narrow band of light at the horizon leaves the stars above it intact.
- **Night lighting.** Sunlight and moonlight contribute to indirect lighting according to how much of each disc is visible. Their contribution fades separately from directional shadows. Ambient light and local lamps remain when both discs set. D3D9 waits for a live light source and both replacement shadow cascades before releasing the game's shadows.
- **Soft highlights.** Wide bloom now reconstructs the glow at screen resolution, smoothing diagonal edges. The stock Vulkan layer can use wide bloom in SDR. Supported renderers share exposure adaptation, horizon haze and colour conversion. HDR output options still depend on the renderer.
- **Weather in motion.** Camera turns and forward travel move loose drops, snow and sand. Frost and settled dust stay on the glass. Camera cuts reset motion history. Turn off **React to camera movement** to keep wind and natural settling.
- **Surfaces and water.** The renderers now share calculations for ambient occlusion, material relief, fog, cloud projections, celestial glow and underwater lighting. Cached material maps with the wrong dimensions are rejected.

#### Crowded scenes and renderer support

- **Lighting updates.** D3D9, D3D11 and the stock Vulkan layer update changed regions of the lighting grid when the previous upload matches. Native Vulkan reuses identical lighting textures. On the [128-NPC x86 DXVK route](investigations/draw-capture-20261213.md#integration-with-the-shared-effect-helpers), CPU time per lighting upload fell from 584.6 to 176.5 µs. The saving averaged 0.038 ms per frame in those windows.
- **Character rendering.** D3D9 reuses captured geometry, skips identical shader constant writes and recycles [replay storage](investigations/replay-pool-20261213.md). Optional [DXVK instancing](investigations/gamescene-instancing-20261213.md) reduced eligible GameScene calls from 9,278 to 1,907 in one comparison. Overall frame times did not improve consistently, so this mode remains off by default.
- **Stock Vulkan, experimental.** The layer now tracks light history, combines equipment and local lighting, schedules point shadows for static geometry and solves near and distant probe grids on a worker. Local lights and GI still require the [Vulkan evidence switches](x64-vulkan-layer.md). These additions do not enable particle lights or moving actor shadows from lamps.
- **x64 compatibility.** The shadow catalogue recognises another client executable. On the tested x64 D3D9 client, the default sky can still miss the Felwood dawn shadow check. [Compatibility test and settings](investigations/replay-pool-20261213.md#x64-validation)
- **Installation and testing.** The December 12 removal of Scene Warm-up is included. GPU tests can select a matching x86 or x64 DXVK runtime and reuse compiled fixtures. A demanding shadow benchmark that could hang the display driver now requires a manual run. CI also checks diagnostics and menu capture. The [GPU test plan](plans/gpu-suite-wall-time-20261213.md) and [long-path plan](plans/long-path-file-io-20261213.md) track follow-up work.

### Package refresh (2026-12-12)

All seven archives include [66 commits since December 8](https://github.com/aphelion105/northlight/compare/ec0e4338edb7fb274d62bdf7322950c0424c2270...5cde0c57fa0f5424228ca32a9f88c881f7bb8ac2), including 17 merges. Tideglass remains at 0.2.0.

- **Weather on x64.** D3D9, D3D11 and the stock Vulkan layer now read precipitation type and intensity from supported clients. Rain and snow can reach the lens even when the renderer misses a weather draw. Clear skies stop stale precipitation. Unknown client layouts fall back to draw detection.
- **Fog and sky.** D3D9 and D3D11 add a regional **Fog strength** slider. The default is 1, with a range of 0 to 4. Corrected fog colour on effects drawn late in the frame and fixed effects showing through dense fog. Sky, cloud and weather inputs now work independently of unrelated effect switches. Removed the separate celestial halo visibility passes.
- **D3D9 stability.** Fixed device resets and kept shadow maps and indirect lighting available under x86 memory pressure. The renderer reuses geometry uploads and shadow resources, skips empty terrain masks and reduces repeated material and lighting work.
- **Stock Vulkan shadows.** Directional shadows now work without the evidence switch on supported clients with in-game shadow quality set to 0. Rigid models and animated characters cast shadows. The layer filters duplicate terrain and blob shadows. Moon shadows remain unavailable, and the low-sun cutoff still applies.
- **Vulkan lighting in development.** Local lights and GI have separate experimental switches. The layer now tracks light sources, builds a lighting buffer and runs the WorldGI pass in test configurations. Both features remain off in normal play.
- **Compatibility and settings.** Added support for more x64 client builds and shadow layouts. The settings heading identifies the active renderer. Raised the Vulkan static mirror allocation limit from 64 to 192 MiB for complex scenes such as Dalaran.
- **Entering the world.** Removed the Scene Warm-up add-on, its black screen and automatic camera turn. Shader warm-up still runs in the renderer. The Windows D3D9 and stock Vulkan installers remove unmodified copies from the earlier December 12 build. If you installed the Native Vulkan kit manually, disable Northlight Scene Warm-up in the AddOns menu.
- **Rendering and diagnostics.** Shader warm-up and cache reuse reduce repeated setup. Profiling builds can measure selected x64 DXVK shaders. New diagnostics cover D3D9 material capture, Vulkan actor draws, D3D11 fog and MSAA colour copies. Updated GPU tests cover shadows, weather, fog controls and x64 clients.

### Package refresh (2026-12-08)

- Improved recovery on x86 D3D9 under memory pressure. A new [multi-map stress route](stress-route.md) checks repeated teleports and camera turns with 128 NPCs.

### Windows x64 Vulkan installer (2026-12-06)

- The player ZIP includes Install.cmd and its own Python runtime. The installer sets `gxDxgiPresent` to `0` in `WTF/Config.wtf` and preserves the other game settings. [Vulkan setup](x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client)

### Native D3D9 and Photo Mode on x86 and x64

- Combined model material and normal draws now restore the game shaders once. In the native x86 Ratchet test with 128 NPCs, the 95th-percentile frame interval improved on both turns. [December 8 measurements](investigations/ratchet-crowd-native-d3d9.md#x86-camera-pacing-on-8-december-2026)
- The Photo Mode profile and launcher are internal development tools.
- Restored HDR minimap terrain and markers on native D3D9 for x86 and x64.
  Single-texture markers use the original vertex inputs in one pass. Masked
  tiles preserve alpha testing and HDR UI brightness. The compatibility pass
  clears and composites within the game viewport.
- Verified that the x86 and x64 release DLLs select system D3D9, DXVK 3.2 and DXVK 2.7.1 and handle valid, missing and corrupt shader assets. Both settings parsers verified the full Photo Mode profile. The displayless Ratchet rerun produced no images or FPS measurements. [Windows release verification](investigations/ratchet-crowd-native-d3d9.md#windows-release-verification)
- Updated the HDR scene/UI, weather shadow and material capture tests to exercise the current renderer paths and device memory query.
- The Windows Photo Mode profile uses the full Quality preset on x86 and x64. Northlight directional, moving-caster and grass shadows and enhanced model materials remain enabled. The profile renders every frame.
- The optional launcher places the client on the larger L3 cache of supported Windows CPUs. In the 128-NPC Ratchet test on a Ryzen 9 9950X3D, full Quality on native D3D9 went from 38.8 / 48.2 to 44.3 / 53.2 FPS on x64 and from 43.5 / 45.9 to 51.1 / 52.6 FPS on x86 (left / right pans). These CPU-placement measurements used `StreamFrameSkip=1`. [Benchmark conditions](investigations/ratchet-crowd-native-d3d9.md#camera-results)

- Classic D3D9 can draw water color and the distance mask together on single-sample targets. The x86 and x64 renderers use a compact R32F mask when the device supports it. Multisampled native targets retain the separate mask pass.

- On x86 and x64, the command stream caches the mip hashes used to identify sky artwork and quest markers. Writes and texture replacement invalidate the corresponding hash. A known world viewport also lets the renderer skip sky and celestial target queries during world draws.

- On native Direct3D 9, Photo Mode prepares normal-map textures and uploads the final group of material meshes after presenting the frame. The renderer can also reuse a completed readback surface when saving another map of the same size.
- On x86 and x64, the normal-map cache can retain up to 256 MiB when both the process and GPU have headroom. The replay cache now budgets sparse vertex uploads at their allocated size, which avoids rereading recently uploaded geometry from the driver during camera turns.

### Stock x64 Vulkan layer

- The Vulkan layer uses the D3D9 AO methods, quality levels and bloom. It
  applies actor correction under the same conditions and protects world
  names with NameMask.
- The directional-shadow path uses D3D9 cascade placement and
  refresh timing, blends direction changes, and includes terrain, rigid
  models and animated characters. It can suppress stock terrain shadows and
  reads client-specific addresses from a JSON file beside the layer DLL.
  It also filters the client’s blob shadow decal.
  Set the client’s shadow quality to 0 to use Northlight shadows.
  [Vulkan parity tracker](x64-vulkan-parity.md)
- Updated world-pass detection for clients that draw the world inline. Contact AO and bloom no longer require the evidence switch.

### Photo Mode camera panning on Windows x64 (2026-12-05)

- The x64 D3D9 renderer spreads newly visible local-light shadow maps across frames on the Windows DXVK command stream. In a crowd with at least 256 geometry replays it prepares one new cube per frame. A newly visible lamp can gain its shadow a few frames later.
- In the 128-actor Ratchet pan at 2560 × 1440, Quality and HDR10 on an RTX 4090, switching the Photo Mode profile from native D3D9On12 to bundled DXVK 3.2 and enabling this scheduling raised left/right pan rates from 11.9/19.2 to 47.9/47.8 FPS. The 95th-percentile frame interval fell from 159.8/89.4 to 24.6/24.5 ms.

### Direct3D 9 output color (2026-12-05)

- **Renderer & HDR** selects HDR10 (Rec.2020 / PQ) or scRGB when HDR is enabled. Turn off **Enable HDR** for SDR (sRGB / Rec.709).
- On x64 system Direct3D 9, switching HDR off keeps the scene and settings visible. The renderer synchronizes D3D9On12 and DXGI before releasing textures during output changes.

### D3D9 and D3D11 rendering updates (2026-12-05)

- On x64 D3D9, the last two passes of volumetric fog integration reuse
  atlas rows already finished by earlier passes. GPU readback of the atlas
  matched the previous output byte for byte.
- D3D9 GPU diagnostics break out atlas injection, temporal reprojection,
  each of the six integration passes, and resolve on x86 and x64.
  [Profiling guide](dx9-profiling.md)
- The x64 D3D11 add-on removes two full-screen colour copies between contact
  occlusion, world composition, and grading when MSAA is active. The fog
  filter reads the temporal resolve directly and uses separate horizontal and
  vertical shaders with fixed directions. All 921,600 pixels in the 1440p
  fog-filter comparison matched byte for byte.
  [D3D11 setup and validation](x64-d3d11.md)
- The D3D11 add-on can skip detailed character shadow sampling in conservatively
  classified fog tiles. Set `NORTHLIGHT_D3D11_FOG_TILES=1` to try it. In Ratchet
  at 1440p with 4× MSAA on an RTX 4090, fog march GPU time improved, while the
  95th-percentile game frame interval increased.

### Vulkan layer uses the shared settings (2026-12-05)

- The stock-client Vulkan layer now reads `northlight-quality.ini`,
  `northlight-renderer.ini` and `water.ini` beside `WowClient64.exe`, the same
  files as the D3D9 renderer, and creates the first two on first start when they
  are missing. Press Ctrl+Shift+F11 in game for the settings panel, Ctrl+Shift+F10
  to switch all layer effects off and on, and Ctrl+Shift+F12 to cycle the debug
  views. `GpuBudgetMs` now lowers the layer's atmosphere march from 48 to 40
  steps when the layer is over budget.
- Old `northlight.debug.ini` effect settings no longer apply and are not migrated. `northlight.debug.ini`
  keeps only the diagnostic keys (`near`, `far`, `fov`, `depthmax`, `live`,
  `debug`, `masks`, `hide`, `equipmentfogtrace`, `tideglassmagmabracket`).
- These layer effects stay off, whatever the settings files say, until their
  family matches the D3D9 version: sky clouds, celestial effects, Aurora and
  regional appearance; regional fog and spell fog;
  catalogue lamps, catalogue-lamp fog, point shadows, equipment fog and probe
  GI; WMO cavity and terrain weather; and all Tideglass passes. Players who had
  turned any of them on, or who already had a `northlight-quality.ini` with
  Aurora, sky clouds or celestial effects on, lose them for now.
- On first start the layer applies the same settings-file upgrades as the D3D9
  renderer. A `northlight-renderer.ini` from before HDR pipeline version 2 gets
  fresh HDR values.
  [Stock Vulkan layer setup](x64-vulkan-layer.md)

### Windows x64 Vulkan and weather on the lens (2026-12-03)

- Native Vulkan runs in the source-linked `WowClientNorthlight64.exe -vulkan`.
  The Windows x64 Native Vulkan build kit supplies the Northlight static library,
  its matching renderer assets and the patch for the pinned wowdecomp revision.
  Build the client and generate its shaders from your original 3.3.5a archives.
  [Native Vulkan build and launch guide](native-vulkan.md)
- For the stock `WowClient64.exe -vulkan`, the separate Vulkan layer ZIP adds
  rain, snow, frost and sand on the lens. Droplets refract the scene and merge
  as they run. The layer checks overhead shelter and nearby fire for snowmelt
  when local world-cache data is available. Sand can cover the screen even
  when the layer cannot sample the scene colour. The layer also supports
  Horizon Haze, contact shadows and optional regional atmosphere.
  [Stock Vulkan layer setup](x64-vulkan-layer.md)
- On D3D9, rain and snow share the lens simulation. Hoarfrost, rime and
  windblown sand add distinct coatings. The optional **Held light shadows**
  setting lets equipment lights such as torches cast shadows. The x64 D3D11
  development add-on has its own build and setup. [D3D11 guide](x64-d3d11.md)
- Both Vulkan clients rendered Ratchet Harbour at 1280 × 720 in SDR on an
  NVIDIA GeForce RTX 4090 with Horizon Haze at 100. The stock layer completed
  a Vulkan Present. The source-linked client entered the world with original
  enGB archives.

### D3D9 model rendering and detailed shadows (2026-12-01)

- Model materials skip the normal-map lookup and encoding for fragments beyond
  the configured material distance. The native color and depth remain visible.
  The combined model draw reads its render targets, viewport and sampler state
  in groups when the D3D9 state mirror has a complete snapshot.
- Model-normal replay compares only the constant registers read by the shader.
  The sampled x86 pose audit used 0.189 ms per frame in the 128-character crowd
  test, down from 0.420 ms at the same check volume.
- Detailed character shadows retain small animated sections such as hands and
  weapons. Shadow admission skips distance bookkeeping when that cutoff is
  inactive. The scene profiler can attribute native draw and material costs
  separately and correlate a synchronous EVENT wait with render-thread work.

### x64 camera compatibility (2026-12-01)

- The standalone D3D9 proxy and stock-client Vulkan layer now discover the camera
  and view-stack fields at startup from the client's accessors. They identify
  the active camera and graphics device by runtime type. This restores camera
  discovery on the November 30 client and supports builds with different
  camera-field locations. Unrecognized sky lighting no longer disables the camera.
- Map discovery follows the client's WDT filename format string to the map name.
  Camera and view-stack signatures follow the movement of values through x64
  instructions. They support different registers, reordered basis loads, and
  scalar, vector or integer copies of the camera position. Conflicting layouts
  leave camera-dependent effects disabled.
- The resolver passed offline checks on three x64 executables. On the November 30
  client, D3D9 and native Vulkan both found the world camera during a Dalaran
  camera turn. With Vulkan WSI, the same scene showed distorted geometry with
  the layer enabled and disabled. D3D9 rendered it correctly.
- To check an x64 executable offline, run
  `python tests/test_vklayer_frame_state.py <path-to-WowClient64.exe>`.

### Validation and Vulkan layer fixes (2026-11-30)

- The Vulkan layer owns effect resources per device and releases them during
  device destruction. Contact AO preserves frames without depth input.
- Vulkan package publishing preserves unrelated files and restores the previous
  package when archive publication fails.
- Celestial regression tests follow the current disc appearance arguments,
  coherent lighting proof, and squared horizon-lobe calculation. The fog GPU
  fixture supplies both full and half-resolution depth-grid dimensions, restoring
  its shadow-contrast check. Haze validation checks current shader bytecode against
  its source-matched manifest instead of historical shader snapshots.

### Sun, moon, clouds, and shadows

- World rain stays visible over water and scenery while textures load on
  D3D9, D3D11, source-linked Vulkan and stock Vulkan. D3D9 limits the rain
  restore to pixels where the custom liquid pass replaced the scene. The
  stock Vulkan layer reuses the scene snapshot for lens weather.
- On x86 and x64 D3D9, sun and moon shafts use adjacent shadow texels and sample
  long fog intervals along the view ray. This reduces repeating dark blocks
  and preserves the shadow outlines from branches and other thin objects.
- Native rain streaks remain visible against fogged scenery and sky on x86
  and x64 D3D9. The atmospheric composite blends the captured streaks with the
  fogged background according to their coverage. Diffuse sky light fills
  imported fog under dense clouds, and storms soften shadows.
- Standalone AMD64 D3D9 uses the regional disc and glow controls for recognized
  sun and moon textures. The replacement masks light against world depth and
  captured cloud transmission, including around thin foliage.

- Standalone AMD64 Direct3D 9 clients estimate cloud transmission from the sky
  around the sun when celestial data comes from the world clock. The imported
  fog's solar lobe also has a lower peak to avoid white flashes.
- The Direct3D 9 proxy keeps fog and solar glare composited when the camera
  points into a sky-only frame, including on standalone AMD64 clients.
- Narrow gaps between branches use sky-depth fog samples when available.
  HDR legacy highlight expansion preserves the original brightness along
  bright silhouettes next to clear sky.
- The D3D9 proxy recognizes the solar disc in the Tirisfal HD skybox as
  part of the sun replacement, so the old disc no longer appears beside
  the sun in **Forever**. **Default** keeps the native orbit.
- On standalone x64 Direct3D 9, **Forever** uses the imported sun and moon
  trajectories and animated sizes on supported outdoor maps. **Default** uses
  the native orbit. **Disc size** previews a regional multiplier.
- Imported atmospheric fog uses regional density, height, glow strength, glow
  tint, and illumination controls. Thin foliage retains depth-guided fog
  coverage when a matching half-resolution sample is unavailable.
- On x86 and x64 D3D9, regional **Glow tint** and **Glow tint mix** apply
  to visible solar and lunar halos, including with Forever sky colors.
  Imported fog shades each light from the original layer colors when both
  the sun and moon illuminate the scene at twilight.
- The D3D9 volume atlas integrates coefficients and combines adjacent
  depth slices in one GPU pass, reducing the prefix scan from seven draws
  to six on both architectures.
- Procedural sky clouds are off by default. Enable **Show procedural sky
  clouds** in **Sun & moon** to add the procedural layer. Existing native
  skybox clouds still cast shadows.
- On supported AMD64 clients, the world clock drives atmospheric lighting
  when the native sky is visible. The HDR moon retains the texture detail of
  its disc and fades behind clouds.
- Procedural clouds cast moving shadows from both the sun and the moon. Dense
  cover suppresses the corresponding direct light and hard shadows while diffuse
  sky illumination remains. GI probes evaluate cloud transmission at their own
  world positions, so a passing cloud can shade one side of a road while the
  other still receives bounced light. [Celestial placement](celestial-placement.md)
- In the D3D9 renderer, compatible native skybox foreground layers attenuate
  sunlight and moonlight independently when they cover a disc. **Sky cloud cover
  (%)** controls the procedural layer for both sources. Existing profiles
  using `MoonCloudCoverage` continue to load. Opaque background artwork provides
  no cloud transmission data. [Celestial placement](celestial-placement.md)
- Bright flashes in compatible native skyboxes create short-lived point lights.
  The flashes illuminate nearby surfaces and participate in local shadowing.
- Distant terrain stays in the sun and moon shadow cascades. Visible ridges can
  block direct light beyond the near shadow range while leaving ambient GI in
  place. Lunar visibility also reaches the actor lighting shader.

### Global illumination and world lighting

- **GI influence** scales probe occlusion on indoor surfaces that accept probe
  darkening. The **Baked lighting blend** and **Preserve baked room light on
  static props** tooltips explain which effects each setting controls.

- Volumetric fog and its temporal filter use the same depth sampling grid at
  half resolution. GI probe interpolation smooths normals across compatible
  terrain slopes while respecting silhouettes.
- Outdoor moving characters and rigid props with scaled outdoor lighting stay
  in Northlight's GI and shadow passes. Posed models and multi-pass world
  structures preserve their authored lighting in genuine interiors.
- Sheltered rooms receive probe bounce and occlusion while retaining their
  baked lighting. **Preserve baked room light on static props** controls how
  rigid M2 scenery uses that lighting. [Room lighting](investigations/inn-rigid-m2-room-fill-20261127.md)
- Fixed scene-cache loading so the FGS2 v3 room diffuse block is read once.
- Cached rigid lamp posts stay eligible for local shadows outside the actor
  shadow radius. Updated scene caches support indoor probe lighting.
- Alpha-tested grass receives independent lighting where its blades cover M2
  scenery. Surviving blades clear the inherited lighting mask and contribute to
  the resolved scene depth.
- World light catalog updates align lanterns, braziers, and signposts with their
  visible flames, limit spill through nearby geometry, and correct misplaced
  lights and strong baked tints. Changes cover outdoor zones and interiors such
  as Scholomance, Nexus, Botanica, and Utgarde Pinnacle. [World light catalog](investigations/world-light-catalog.md)

### Tideglass and source-linked x64 client

- The Windows x86 and x64 D3D9 proxies integrate Tideglass 0.2.0. The update
  revises water, slime, and magma shading, underwater composition, and reflected
  scenery.
- Distant Tideglass reflections retain WMO interiors connected to the outdoors
  by large openings, including cave mouths. Narrow or enclosed interiors remain
  culled from that distant pass. [PR #50](https://github.com/aphelion105/northlight/pull/50)
- On the current `WowClient64.exe`, the D3D9 proxy finds its Tideglass liquid,
  material, and ship inputs from code signatures again. Transports, including
  server-moved ships such as the Valgarde ferry, appear in Tideglass reflections.
  [x64 transport reflections](investigations/x64-transport-reflections-20261129.md)
- Tideglass reflects nearby WMO transports on the x86 proxy and the source-linked
  D3D9, D3D9Ex, and native Vulkan client, including server-moved ships.
- Added a source-linked AMD64 client integration with native Vulkan rendering.
  It shares the Northlight settings panel and exposes the native HDR, regional
  atmosphere, directional shadows, and embedded Tideglass paths. The same client
  integration also supports D3D9 and D3D9Ex modes. [Runtime architecture](architecture.md)
- Native Vulkan liquid composition uses scene depth to place water, slime, and
  magma against solid surfaces. Ship movement drives wakes, and magma contact
  lighting responds to shore geometry and moving units. Regional terrain shadow
  coverage and fog near water and during storms were corrected.
- The Vulkan integration also includes contact AO, native weather and aurora,
  world debug views, and GPU timing. Tideglass reflections stream distant
  scenery and include animated waterfalls when nearby scenery is enabled.
  [Runtime architecture](architecture.md)
- The source-linked client lets players select the startup graphics backend in
  game. Vulkan also offers a buffered-frame setting.
  [Settings guide](../renderer/docs/settings-menu.md)

### Settings and installation

- Windows installers detect the D3D9 backend, retain a saved selection and
  recognise compatible DXVK files beside the client. Native and legacy
  installs reuse the available backend files. Use `--backend` to override
  detection.
- Clean Windows x86 and x64 installs enable the DXVK 3.2 colour workaround
  for a white game window on NVIDIA. It supports both SDR and HDR10.
  [Configuration](../renderer/docs/dxvk3-engine-name-test.md)
- **Draw distance (yards)** in Renderer settings lets you choose the game's own
  view distance or set 250 to 10,000 yards in steps of 250 on supported x86
  and x64 Direct3D 9 clients. Changes take effect during play. **Game default**
  is selected on new installations. Existing installations with the previous
  checkbox enabled keep 10,000 yards.
- The D3D9 overlay groups related settings and keeps its interface in English.
  Regional appearance can be edited and previewed in game.
- The Windows installer shows the selected game folder and options before
  applying changes. Updates preserve settings, edited appearance presets, and
  dungeon choices. The installer can omit Tideglass and leaves the game
  executable unchanged.

### Performance, stability, and diagnostics

- The optional AO GPU comparison builds its reference renderer from one
  revision and shares the screen fixtures with the automated GPU suite.
- Windows GPU tests resolve client-specific shader hashes into the test
  output and verify full shader variant identity. Parallel prerequisite
  checks read the complete machine configuration.
- Fixed duplicate crowd creation packets in the loopback benchmark.
  Rechecked camera panning with 128 characters on native D3D9 and DXVK 3.2
  at full Quality with frame skipping off.
  [Ratchet timings and image comparison](investigations/ratchet-crowd-native-d3d9.md#full-quality-with-an-active-display-on-6-december-2026)
- DXVK CommandStream selects GameScene instancing when **Material detail**
  is off and permits material MRT for compatible M2 draws when it is on.
  The selection follows live settings at the next frame boundary.
- Compatible GameScene batches bind the Effect Coverage shader and render
  targets once per batch. Render profiling records the selected mode and
  reports why queued draws are submitted individually.
- On compatible single-sample x86 and x64 DXVK CommandStream paths, a single
  M2 draw can write scene color, material data, and model normals. Draws with
  incompatible shaders or occupied render targets capture normals through
  replay. On x64, enable hybrid normal capture with
  `NORTHLIGHT_X64_M2_NORMAL_MRT=1`. [Development guide](development.md)
- The Windows renderer and source-linked x64 static library build as C++23
  with Zig 0.15.2. Diagnostic files accept UTF-8 paths on Windows.
- Geometry capture releases buffer locks and rolls back interrupted cache
  writes. Direct3D 9 effect targets release surfaces before textures.
- Settings preview, save, and restart use explicit application modes. Existing
  settings snapshots retain their format. Fog-cloud noise generation owns its
  worker state separately from the renderer.
- Model-normal capture reuses tracked geometry and vertex constants already
  prepared for the draw. Sampled GPU profiles report the main, unlit, and room
  intervals of world composition and retain the existing total.
- The installer scopes its running-process check to the selected WoW folder.
- New Windows and Linux packages use DXVK 3.2 by default. DXVK 2.7.1 remains
  available as `dxvk2`. Verified DXVK 3.2 paths can use expanded HDR material
  capture and skip temporal lighting samples with zero weight.
  [DXVK 3.2 migration](plans/dxvk-3.2-migration-plan-20261128.md)
- The x86 and x64 DXVK paths combine compatible M2 material capture with the
  original draw in SDR and HDR. Model-normal replay, point shadows, buffer
  capture, and stencil unmasking reuse more render state and scratch resources.
- Corrected timing and cache refusal handling for replay bounds and updated
  D3D9 regression checks for translucent depth and DXVK.
- The D3D9 command stream now retires failed queries and handles results larger
  than the polling buffer. It also reduces x86 DXVK query waits during camera
  turns and retains larger buffer copies on x64. Rain detaches its mask before
  the game changes render targets. Reset coverage verifies that the frame
  releases its world depth and render target references.
- World-cache generation builds maps in parallel and reuses shared models while
  building instances. [World-cache build changes](plans/world-cache-build-speed-20261127.md)
- Added live gameplay benchmarks with a rotating Valgarde scene, verification
  of the active renderer and settings, and opt-in render profiling. The harness
  supports effects-off comparisons and uses the renderer's clock for markers.
  [Gameplay benchmarks](investigations/gameplay-benchmarks.md)
- **Ctrl+Alt+F12** saves a QA scene capture. An opt-in model-normal sample grid
  is available for x64 DXVK diagnostics. [QA capture guide](northrend-baseline.md)
- The Windows build validates shader entries, stages renderer products before
  replacing the DLL, and reports missing build tools or Tideglass sources.
  Independent generators can run concurrently.

## 0.3.218 + Tideglass 0.2.0 beta (2026-11-27)

- The second public beta updated water, slime and magma with shoreline waves,
  shallow-water lighting, foam highlights, regional slime glow, and improved
  underwater lighting and distant reflections. Added Far reflections and an
  Ultra Water preset with nearby scenery and fine highlights.
- Integrated the liquid passes with HDR, multisampling, native precipitation,
  bloom and floating names. Tideglass survives multisample graphics resets.
- Added in-game regional fog, shadow contrast, slime strength and colour
  controls. Vibrant and Atmospheric looks support daylight, dusk and night
  grades, editable tone curves and shareable presets.
- The installer updates existing installations in place and remembers the
  choice to omit Tideglass. Fog, scenery repairs and model handling are still
  installed with that option. The renderer bakes colour tables as regions load.
  [Beta release notes](https://github.com/lepola/northlight/releases/tag/v0.3.218-tideglass-0.2.0)

## 0.3.218.17 (2026-11-26)

- Enabled Tideglass liquids and transport wakes in the AMD64 Direct3D 9 proxy
  and added a Windows installer for the combination.

## 0.3.218.16 (2026-11-26)

- Ported Northlight's Direct3D 9 renderer to AMD64 and packaged the Windows
  combination as a portable release.
- Composited SDR surface lighting in linear RGB, corrected duplicate animated
  torch lighting and retained shadow alpha targets across memory trims.
- Reduced capture work and replay synchronization for sparse buffer updates.
  Pinned the offline shader compiler to the Windows 11 SDK.

## 0.3.218.15 (2026-11-25)

- Integrated the November renderer refactor and Northrend validation tooling.
  Reduced D3D9 work in crowds, reused AutoBump meshes and indexed static
  casters for point-light shadows.
- Allocated water masks on demand, stored water distance as a 32-bit float
  across DXVK sample counts and limited resolves to the game's water draw
  bounds. Restored indoor lamp shadows.
- Added authored material light responses, independent canopy directional
  lighting and crown backlighting controls, and moonlit sand ripples in Tanaris.
- Added normals and SSAO debug views and restored the offline GI transport
  comparison tools. [Development guide](development.md)

## 0.3.217 + Tideglass 0.1.0 beta (2026-11-21)

- The first public beta packaged Tideglass water, slime, magma,
  reflections and underwater rendering with Northlight. Underwater effects
  also work when the camera sees no liquid surface.
- Added in-game water settings and scalable scenery reflections. The proxy
  uses the game's water when the Tideglass core is unavailable.
- Added reversible installation and a one-ZIP log report. The macOS package
  was an untested preview.
  [Beta release notes](https://github.com/lepola/northlight/releases/tag/v0.3.217-tideglass-0.1.0)

## 0.3.218.14 (2026-11-18)

- Published GI while shadow meshes stage and retained local GI through shadow
  allocation retries. Improved indoor probe occlusion, grazing-angle material
  relief and Dalaran sconce lighting.
- Reused native M2 section identities, poses and geometry across captures,
  rejected distant sections earlier and batched directional and point casters.
  Reduced fog history work and fixed queued proxy teardown lifetimes.

## 0.3.218.11–0.3.218.13 (2026-11-17)

- **0.3.218.13** reduced terrain, shadow replay and capture work in large
  scenes.
- **0.3.218.12** accelerated fog under memory pressure, local shadow
  preparation and geometry capture reuse. CPU GI skips indirect transport
  for rejected probes.
- Work prepared as **0.3.218.11** shipped in **0.3.218.12**. It reused
  captures across unrelated buffer writes and verified
  geometry aliases, retained displacement heights on the GPU, and fixed fog
  history leaking into the sky around trees.

## 0.3.218.7–0.3.218.10 (2026-11-16)

- **0.3.218.10** fixed streaming memory, capture recovery and material relief,
  and restored effects on the character selection screen.
- **0.3.218.9** deduplicated diagnostic capture data and shipped lossless
  archive tools. [Compact captures](compact-captures.md)
- **0.3.218.8** preserved room lighting across WMO and M2 passes and shadowed
  native lamps across the WMO layers.
- **0.3.218.7** smoothed local shadow texel transitions and contact hardening.
  The preceding **0.3.218.6-interior-color** prerelease fixed probe coverage,
  GI continuity and interior shadow lighting.

## 0.3.218.4–0.3.218.6 (2026-11-15)

- **0.3.218.6** reused material upload staging across map sizes.
- **0.3.218.5** retained sparse buffer ranges to reduce replay synchronization.
- **0.3.218.4** reduced material and grass capture overhead, combined world
  and actor shadow visibility, and skipped unused GI samples and HDR sky
  work. Fixed fog disappearing under city overhangs and precipitation leaking
  indoors, and gave the celestial and godray effects independent controls.
  Expanded HDR material capture fusion on verified DXVK 3.1.1 configurations.

## 0.3.218.1–0.3.218.3 (2026-11-13 to 2026-11-14)

- **0.3.218.3** kept the sky background continuous across changes in foreground
  sky context.
- **0.3.218.2** kept ambient lighting stable while geometry streams.
- **0.3.218.1** restored Python 3.9 compatibility in resource generation.

## 0.3.218 (2026-11-13)

- Added world-cache coverage for optional dungeon and raid groups, including
  maps built around a single WMO. The installer remembers the chosen groups,
  reuses compatible caches and supports Unicode game paths.
- Improved asset readers and validation for modified client packs.
  [Custom pack compatibility](../renderer/docs/custom-pack-compatibility-20261103.md)
- Added the in-game Northlight settings overlay with live effect controls,
  presets and resource diagnostics. The performance HUD calculates current
  FPS from recent frame intervals. Added UI atlas capture diagnostics and
  a pipeline bypass for disabling Northlight effects.
  [UI atlas diagnostics](../renderer/docs/ui-atlas-diagnostics.md)
- Added display-aware linear HDR with separate world and UI composition,
  selectable contact AO methods (SSAO, HDAO, HBAO+, GTAO and ASSAO), and
  generated normal maps, parallax and displacement for compatible materials.
  Generated material maps can be reused across sessions.
  [Material disk cache](../renderer/docs/material-disk-cache-20261031.md)
- Added shadowing from local light sources, grass and foliage shadow capture,
  and lighting from selected equipment, creatures, particles and world
  fixtures. Added optional contact-hardening filters and expanded shadow-range
  controls, including a toggle for native blob shadows. Placed and attached
  lights can remain active when their models are culled.
- Added Forever atmosphere assets, expansion fog data, lens rain and snow,
  and Northrend aurora illumination with adjustable GI. Preserved native
  sky layering, underwater receivers, indoor ambient and floating-name
  colours during world effects.
- Reduced capture, replay, fog and light batching costs. Shared geometry and
  material resources across passes, allocated world resources on demand and
  improved recovery from fragmented address space and device resets.
  Extended compatible capture batching to older DXVK versions.
  [DXVK compatibility](../renderer/docs/dxvk-compat-throughput-20261108.md) ·
  [Full commit range](https://github.com/aphelion105/northlight/compare/v0.3.216...v0.3.218)

## 0.3.216 (2026-10-17)

- Consolidated installer backups around the original game files so repeated
  updates use less disk space and preserve the uninstall restore path.
- Staged only changed world mesh pages, kept buffer shadows available through
  memory pressure and restored the UI-boundary fallback after loading screens.
- Dithered night haze and added a developer tool for live zone fog, celestial
  glow and terrain-shadow tuning.

## 0.3.215 (2026-10-16)

- Revised sun and moon placement, horizon glow and shadow handover. The sky
  uses the client's light and weather state, and the bodies fade underwater.
- Aligned cached shadow geometry with the client's WMO and doodad rules.
  Removed duplicate static casters and kept translucent actors from casting
  solid shadows.
- Captured the water mask during the native water draw and reduced redundant
  AO, lamp and celestial work. CPU and GPU budgets act on the work limiting
  the frame.

## 0.3.213–0.3.214 (2026-10-14)

- **0.3.214** fixed leaks in replay and staged images, released idle mesh
  pages and CPU upload data, and adjusted terrain-shadow reach to available
  address space. Added optional address-space diagnostics.
- **0.3.213** made crowded actor shadows steadier across the near and actor
  shadow maps, reduced rainy fog opacity and prevented repeated geometry
  rebuilds under low memory. These changes were tagged at `v0.3.213-pre`.

## 0.3.212 (2026-10-13)

- Added a deferred spell layer with optional Northlight fog for translucent
  effects. Water, weather and texture updates retain their draw order across
  the effects boundary.
- Preserved the game's floating-name colours with a stencil mask, including
  names rendered by compatible font mods. Reduced the world cache builder's
  in-build memory floor.

## 0.3.208–0.3.211 (through 2026-10-11)

- Replaced contact smoothing with colour-guided lighting upsampling to
  reduce outlines around actors and walls.
- Added a detailed, soft-edged shadow map for nearby characters. In crowds,
  capture prioritizes nearby actors and shares replay uploads.
- Skipped geometry builds on maps without a world cache.

## 0.3.206–0.3.207 (2026-10-10)

- Added a Night Brightness setting and stabilized sky light across brief
  weather rescaling. Read native fog from WMO shaders and held valid values
  across unreadable frames.
- Reduced replay stalls for overlapping dynamic buffer locks and allowed
  texture readback after the relevant commands finish. Added readback
  diagnostics.

## 0.3.196–0.3.205 (2026-10-07 to 2026-10-10)

- Added Forever-style rain and moving fog clouds in **0.3.200-pre1**, with
  pipelined replay, frame skipping, adaptive GPU budgeting and flicker fixes.
  The same prerelease consolidated earlier draw-hook caching and command
  stream bookkeeping improvements from the 0.3.196 development work.
- Denoised contact AO, protected native rain at the effects boundary, and
  restored effects with MSDF font mods. Capped clustered lamp glow
  consistently across fog batches.
- Added zero-copy uploads for compatible dynamic buffers, with a copy fallback
  under pressure. Reduced game-thread waits on device health checks.
- Added a Linux package for Wine and Proton and surfaced cache-build failures
  in the installer.

## 0.3.188–0.3.195 (2026-10-04 to 2026-10-07)

- Made DXVK 3.1.1 the Windows default with DXVK 2.7.1 available as a fallback
  option in the **0.3.189-pre1** cycle. The automatic startup fallback was
  later removed.
- Fixed depth behind stealthed and ghost characters, removed thin dark AO
  lines and added adjustable native blob shadows.
- Fixed uninstall across stacked installations in **0.3.191**, also tagged
  **0.3.192-pre**. World-cache generation accepts MPQ patches without a
  listfile.
- **0.3.192** moved recorded D3D9 calls to a replay thread off the game thread.

## 0.3.176–0.3.187 (2026-09-29 to 2026-10-03)

- Moved shadow selection preparation to a worker, bounded its watchdog
  recovery and reduced draw-hook and replay-state overhead.
- Smoothed the moon's horizon motion, retimed native light bands to the
  celestial cycle and removed dusk halos around actors and cliffs. Lamp
  shadows became opt-in.
- The installer reports tolerated WMO group files and preserves world caches
  whose inputs are unchanged.

## 0.3.167–0.3.175 (2026-09-27 to 2026-09-28)

- Retuned quality presets for shadow updates, actor range and GI distance.
  Improved near-shadow stability and reserved nearby capture capacity for
  the player and companions.
- Held streamed geometry until a replacement was ready and kept settled
  rigid props in shadow capture when the game culled them.
- Fixed the sun-glow rim and ground-normal sampling, folded AO and bloom into
  the world composite, and left DXVK async selection to the runtime.
- Removed legacy executable patch handling from packages and included the
  bundled Python library licences on macOS.

## 0.3.166 (2026-09-27)

- Initial public snapshot of the Direct3D 9 renderer for World of Warcraft
  3.3.5a, with lighting, shadows, fog, GI and sky effects. Included the
  installer, MPQ art-layer and world-cache builders, and validation tools.
  [Initial snapshot](https://github.com/aphelion105/northlight/commit/90bcd597)
