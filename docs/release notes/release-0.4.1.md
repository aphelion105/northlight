# Rain puddles, shoreline ripples and underwater lighting

**Northlight 0.4.1 + Tideglass 0.2.0** · December 25 refresh

**[Download for the original Windows client](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-tideglass-0.2.0-Windows.zip)** · [All editions and installation](#choose-your-download)

**Already using 0.4.1?** Close WoW and download your edition again, even if you installed the December 24 build. Keep your settings and leave the existing cache in place. If you build your own client, use the updated Native Vulkan kit. The [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) lists the exact revision, file sizes and SHA-256 hashes.

**Cache update.** Run the installer again. With Tideglass enabled on D3D9 x64, it builds the water and shoreline data from your game files. For ship and zeppelin reflections, keep your world cache. If your locally generated cache is current, the installer adds just the missing transport models. If you use a prebuilt cache without transport data, get an updated archive or rebuild it locally. If you are upgrading from December 22 or earlier, allow time to refresh the scenes, lights and selected instances. A full outdoor build can take **20–40 minutes**, plus time for instances. Run the same installer again to resume an interrupted rebuild.

### New in this refresh

* **Puddles after rain.** On open ground, watch water gather in shallow dips, then slowly dry after the rain stops. Buildings and trees can appear in the reflection while they are visible on screen. The sky fills in beyond the edge of the view.
* **Ripples where drops land.** Nearby rings follow the game's raindrops when impact data is available. Walk into shallow water alongside an NPC to see waves spread from each moving character.
* **D3D9 on x86 and x64.** Puddles work with system D3D9 and both bundled DXVK versions. Open **Water surface** to set **Puddle strength**. Advanced settings let you change how quickly puddles fill and dry.
* **Vulkan layer preview.** Storms soften the sun on the water. From below the surface you can see reflected scenery and ships. Water and slime have separate controls. These Tideglass effects still require the [Vulkan layer's opt-in settings](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md).

[December 25 changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#rain-puddles-and-underwater-lighting-2026-12-25) · [D3D9 puddles](https://github.com/aphelion105/northlight/pull/134) · [Shared water effects](https://github.com/aphelion105/northlight/pull/135)

### Dalaran shadows and moving water on December 24

* **Shadows in Dalaran.** Large buildings load in smaller pieces. The 32-bit client can continue loading small shadow casters when a full scene would exceed its memory budget.
* **Reflections and ripples.** Ships and characters reflect on moving water. Contact ripples persist as objects move. Tideglass updates scenery when you change world settings and can reuse nearby geometry under memory pressure on x86.
* **Lighting near streams.** The D3D9 renderer preserves the lighting mask on more surfaces when turning the camera near water.
* **Vulkan water.** Water, slime and magma have separate coverage. The Vulkan layer supports regional slime colors, lamp highlights, improved sampling and smoother water edges. The Lava setting controls both magma shading and its glow.
* **Diagnostics.** Quick presses of Ctrl+Alt+Shift+F12 are easier to capture. With diagnostics enabled, the logs give more detail about slow frames, heap growth and capture requests.

[December 24 changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#dalaran-shadows-and-moving-water-2026-12-24) · [PR #132](https://github.com/aphelion105/northlight/pull/132)

### Earlier on December 24

* **Dark rooms and passageways.** Indirect lighting now affects more surfaces with built-in lighting. The default settings apply the full GI correction and retain 20% of the original room light.
* **Water underground.** Tideglass uses indirect light and nearby lamps when shading indoor water. Detailed reflections can show the surrounding room. Under memory pressure, the 32-bit client can temporarily reuse or pause reflection updates.
* **Shadows while moving.** The renderer can keep unchanged lamp shadows when distant geometry loads. Far sun and moon shadows tolerate small changes in light direction while keeping the projection that matches the shadow map.
* **32-bit memory and frame pacing.** GI uses a smaller window into material data. Loading optional geometry requires fewer full memory scans. The D3D9 command stream can hand off work earlier while keeping the frame latency limit.
* **Windows x64 Vulkan.** Lamps cast shadows from nearby characters. The overlay supports light tuning and updates water settings as capture needs change. Fixes also cover sky flicker, fog over clouds and light from windows.

[Full December 24 changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#dalaran-lighting-water-and-shadow-updates-2026-12-24)

### What changed on December 22

* **Ghost sailors stay translucent.** With Tideglass active, the sailors on the Wetlands wreck used to look like polished metal. You can now see the deck and water through them. This fix covers D3D9, D3D11 and Vulkan.
* **Shadows flicker less.** Fixes cover camera turns near buildings and models, and scenes where several lamps compete to cast shadows.
* **Lighting after travel.** On the 32-bit Windows client, indirect lighting and shadows return sooner after a teleport or a map change.
* **Presets scale more effects.** Changing the preset in the menu adjusts indirect lighting, surface detail and supported water reflections together. It keeps your sky style, display and engine settings.
* **Windows x64.** The Vulkan layer starts effects even when little geometry is visible. It also fixes how fog and lighting passes share GPU resources. D3D9 detects the running client's camera, lighting and water data more reliably.
* **Source-linked D3D9Ex.** The command stream once again draws characters and their names correctly. This build also fixes a crash when closing the client.

[Full December 22 changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#ghosts-and-lighting-2026-12-22) · [Compare with the December 21 build](https://github.com/aphelion105/northlight/compare/dddb6bfacf3e9cbb8090f78c0426c0a6c1ba330e...v0.4.1)

### Weather and Vulkan compatibility

* **Rain on the lens.** Drops spread on impact and merge as they move. Each drop leaves water on the glass, so it gets smaller as it slides. The remaining trail narrows and fades. Thin streams look steadier in motion.
* **Snow and frost.** Snow on the lens uses the same clumps as outdoor snowfall. Small flakes look softer and melt into droplets. Frost gathers around the rim.
* **Light during storms.** On D3D9 and the Vulkan layer, storm lighting stays steady when you turn away from the sun and brightens as the storm clears. In D3D9 HDR, foreground rain stays visible against dark terrain.
* **Vulkan compatibility.** The Windows x64 layer restores effects on recent clients that use extended dynamic state. The log shows which client build matched and how many checks passed.

The lens changes apply to D3D9, D3D11, the Vulkan layer and source-linked Native Vulkan. [Weather changes and test results](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#weather-and-vulkan-compatibility-2026-12-21) · [PR #122](https://github.com/aphelion105/northlight/pull/122)

### What changed on December 21

**First launch.** Open settings with **Ctrl+Shift+F11** on D3D9 or Vulkan, or select **Northlight** in ReShade on D3D11.

1. Try **Performance**, **Balanced** and **Quality** in the scene. **Continue** takes you to the next step. If you have custom settings, **Skip** keeps them and opens the shortcut screen.
2. Compare **Default** and **Forever** sky and lighting. **Back** lets you try another preset without losing your style. **Save and continue** saves both choices together. Closing setup before saving discards the preview.
3. The last screen shows your current keyboard shortcut. All three screens stay centred on the same spot.

**Settings.** Use **Overview** for quick changes and pinned controls. **Advanced** reveals extra controls across the menu, including **Performance** and **Diagnostics** where supported.

**Lighting and Vulkan.** This update sharpens character contact shadows and restores canopy lighting and crown backlighting in Forever. The Vulkan layer corrects torch glow and fog on cobwebs, supports another x64 client build and reports stable per-effect GPU timings with maximum values.

The original 32-bit Windows client can prepare more particle work in parallel, reuse model materials and reduce geometry copies with packaged DXVK. Choose **Overview > Game engine > Client engine optimizations > Accelerated**, save and restart WoW. **Standard** remains the default. Choose **Off** to disable engine patches. [Settings and fallback behavior](https://github.com/aphelion105/northlight/blob/main/docs/development.md#windows-x86-client-engine-modes)

In two one-minute Dalaran runs with 512 NPCs, the December 20 release averaged **20.20 FPS** and the pre-integration candidate averaged **23.16 FPS**. Both used Accelerated, DXVK 3.2 and 4K Quality with all 18 effects enabled. The automatic normal cache differed between runs. [Test conditions and limitations](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#crowds-and-capture-stability-2026-12-21)

The renderer protects the player's shadow in crowded views and checks memory before large DXVK screenshots after a device reset. A capture can still fail if the 32-bit client runs out of address space. Cached aurora shaders are released at shutdown.

Stock Vulkan improves fog on water and translucent effects, moves probe packing off the main path and adds frame pacing diagnostics.

### What changed on December 20

The original 32-bit Windows client starts in **standard** mode. To try the faster model and particle paths on build 12340, open **Overview > Game engine > Client engine optimizations**, choose **accelerated**, save and restart WoW. You can select **off** to disable engine changes. [How the three modes work](https://github.com/aphelion105/northlight/blob/main/docs/development.md#windows-x86-client-engine-modes)

[PR #114](https://github.com/aphelion105/northlight/pull/114) reduces repeated work on models, particles and shader constants. The renderers share [CPU helpers](https://github.com/aphelion105/northlight/blob/main/docs/cpu-simd.md) and checks for which lamps cast shadows. D3D9 and the Vulkan layer check available memory before large captures. The [stress route](https://github.com/aphelion105/northlight/blob/main/docs/stress-route.md#stormwind-keep) now includes the empty Stormwind throne room.

Stock x64 support includes build `v0.9.1-fd0cb299`. On stock Vulkan, spell effects use regional fog when there is no imported profile. Lamp fog follows the configured local light limit. With fog parity enabled, the layer uses the imported atmospheric profile and reuses fog samples across frames.

Tideglass now accepts terrain cells that set the shadow flag but have no shadow data. Incomplete shadow records still go through validation.

In Dalaran with 128 equipped NPCs at 4K Quality, the original client with DXVK 3.2 averaged **45.92 FPS** on [the build before PR #114](https://github.com/aphelion105/northlight/commit/07a4d36d4eb5fa43b9e737bd03ae5da72f22ce22). [The merged build](https://github.com/aphelion105/northlight/commit/fe700570e65ccff3b15b57711c5af915a79aa296) averaged **47.58 FPS** in standard mode and **56.81 FPS** in accelerated mode. On x64 D3D9 with DXVK, the average changed from **45.72 to 47.85 FPS**. Each result uses two ten-second samples on one RTX 4090. The Vulkan layer was unchanged. D3D11 averaged 0.3% lower and Native Vulkan averaged 2.0% lower.

**Known issue.** The 32-bit client on system D3D9 still failed to allocate a texture on its second visit to Icecrown. [Measurements and limitations](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#client-optimizations-and-vulkan-fog-2026-12-20)

### What changed on December 19

* **Ambient occlusion.** All five methods do less work when sampling depth. Keep your preferred SSAO, HDAO, HBAO+, GTAO or ASSAO settings.
* **Indoor lighting and fog.** Lamps outside the view cost less to process. Rooms with overlapping lights reuse more of the work that combines light, shadows and fog.
* **Sun and moon shadows.** The filter skips calculations on surfaces that already receive no direct light. In the Stormwind throne room at 4K on D3D9 x86, the [shadow filter](https://github.com/aphelion105/northlight/pull/112) took about 40% less GPU time. The effect on total FPS was small.
* **Faster shadows around lamps.** Northlight spends less time finding objects that cast shadows and filtering soft edges. The update keeps the same shadow resolution, light limits and quality settings. It applies to D3D9, D3D11, the Vulkan layer and Native Vulkan.
* **Original and x64 D3D9 clients.** When the view, light and objects stay the same, Northlight can reuse more of the finished shadow map. Moving a character or changing its pose still updates its shadow. D3D11 also keeps shadows when lamps change order.
* **Stock x64 Vulkan.** Turning the camera in Dalaran at night could make dark patches flash across the floor. Approaching a wall torch could show a growing black rectangle. Effects that use depth now follow the camera that actually drew the scene. [Camera fix](https://github.com/aphelion105/northlight/commit/2aa6d65a1a61a56617103ced56c84f09ba335f9b)

### What changed on December 18

* **Lamp light while moving.** In Stormwind, a street lamp could suddenly dim when you turned the camera. The renderer now recognizes the lamp’s own glass across viewing angles. The frame and nearby objects still cast shadows. D3D9, D3D11, the Vulkan layer and Native Vulkan share this fix.
* **Stock x64 Vulkan.** World effects now run once per frame before the interface. This prevents effects from stacking on the scene or covering the UI. Skybox clouds no longer enter the water and effect masks or incorrectly hide the moon above Dalaran.

* **Clouds and distant scenery.** In clear weather, you can see cloud bands and distant peaks through the haze again. Local fog banks and storms keep their own profiles. The blue patch above the Gates of Ironforge is gone.
* **Lighting on snow.** The dark triangles on the Ironforge ramp came from the way Northlight estimated light already baked into the surface. The shared calculation now keeps that estimate stable across triangle edges.
* **Moon and shadows.** The stock Vulkan layer now shows a single moon with Forever skies. Lamp and moon shadows stay steadier in Dalaran. On D3D9 and the Vulkan layer, a lamp can keep its shadow for up to three seconds while it is out of view, so a quick camera turn no longer forces an immediate rebuild.

* **Water tiles and distant fog.** D3D9 could draw the original water back over Tideglass in rectangular patches. Waves and reflections now continue across tile boundaries, and distant water fades into the mist. We checked three views of Lordamere Lake and the horizon at Southshore in the original x86 D3D9 client.
* **Full cache rebuild, once.** D3D9, D3D11 and Native Vulkan installers rebuild all four continents, models, lights, fog, sun and moon data, your selected dungeons and raids, and the enabled art layer. Settings and saved looks stay in place. With unchanged game files, the next install reuses the new data.
* **Steadier light around lanterns.** The swinging glass no longer blocks its own light as it passes through the centre. The frame still casts shadows. Weapon and spell lights also stay steadier when several effects overlap. The original game’s animated halo can still flicker independently of the light on nearby surfaces.
* **Less work behind scenery.** Northlight can skip hidden objects or covered pixels while retaining shadows that reach visible surfaces. The benefit varies by scene.
* **First launch.** Northlight rebuilds cached material maps, reflection textures and Vulkan pipelines as needed. This can take extra time the first time you enter an area.

### Windows D3D9 fixes

* **DXVK 2.7.1 on NVIDIA.** If the character and sky looked blown out in windowed HDR, install the refreshed package. The colour fix for DXVK 3 now works with the bundled 2.7.1 backend too. **Enable it even on a fresh `dxvk2` install.** Set `DxvkEngineNameWorkaround=1` under `[Renderer]` in `northlight-renderer.ini` and restart WoW. [Check the setting and log](https://github.com/aphelion105/northlight/blob/main/renderer/docs/dxvk3-engine-name-test.md)
* **Native D3D9.** Lights from particle effects can illuminate nearby surfaces again. If your driver supports INTZ but lacks RESZ, use `SET gxMultisample "1"` in `WTF/Config.wtf` to let Northlight read depth directly at 1×. Native MSAA still requires RESZ.

### Sunlight, moving lights and water fog

* **Solar glare.** Walk behind a tower at sunset. The glare fades as the roof covers the sun. When the last sliver disappears, the walls lose their bright wash of light.
* **Moving lights.** Turn the camera while carrying a torch. Its light stays with you, even when other effects overlap it. Spell lights also stay steadier, while brief flashes still appear immediately.
* **Fog over water.** Look across a lake in mist. With game fog enabled, distant water now fades at the same rate as the shore. Spell shields, fishing pool rings and loot sparkles remain visible in front of the water.
* **Stock x64 Vulkan, experimental.** The **Forever** sky now respects `Effects=0` for the sun and moon. With effects enabled, it can show cloud shadows on the ground and separate sun and moon shadows at twilight. Lightning can briefly illuminate terrain, and the aurora can tint nearby surfaces through indirect lighting. [See how to enable these effects](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#experimental-sky-lighting-on-stock-x64-vulkan)

### What changes in town

* **Crowds on Direct3D 9.** Northlight reuses matching model and lighting state. On the original Windows client, it can also start preparing character shadows while the game finishes drawing the scene. The renderer keeps the original draw order.
* **Shadows that stay in place.** Turn a corner in Stormwind and a shop sign can slip out of view while its shadow stays on the cobbles. The updated world cache also includes notice boards and banners.
* **Distinct pools of light.** On DXVK 3.2, reusing a shadow map could give one lamp another lamp’s shadow. Northlight now clears the old shadow first.
* **Direct3D 11 and Vulkan.** The D3D11 add-on groups character shadow work across lights. The Vulkan layer reuses character geometry across shadow draws. Both can skip scenery that cannot cast into a particular face of a lamp’s shadow map.

### What we tested

**Stormwind throne room, 4K.** In two ten-second captures with a stationary camera, the last D3D9 optimization raised the original 32-bit client from **307 to 344 FPS** on our test PC. GPU time for local shadows fell from 0.393 to 0.050 ms. These figures compare the builds immediately before and after [the final shadow change](https://github.com/aphelion105/northlight/pull/104). They cover one scene. The slowest frame increased from 5.71 to 8.49 ms. Tests on native D3D9 and DXVK matched every depth value on all six faces against a fresh render.

**Stormwind.** The player who reported the flicker confirmed the fix in the original x86 D3D9 client. All 44 D3D9 and DXVK lamp tests passed. The regression tests cover camera movement and all six shadow map faces.

**Skies and lighting.** We compared clear-weather views at 10:00 in the original x86 D3D9 client at the Gates of Ironforge, on the snowy ramp, in Goldshire and on Fenris Isle. A first-person view confirmed the fix overhead. GPU tests covered D3D9, DXVK, D3D11 and the Vulkan layer.

**December 18.** We built four Azeroth tiles with the December 17 package and upgraded them with the new Windows installer tools. All world cache stages ran again. The next run and the Vulkan tools reused the rebuilt files. Separate tests covered rebuilding selected dungeons and raids and preserving settings.

**December 17.** In [GPU replays of Ironforge and Elwynn](https://github.com/aphelion105/northlight/pull/90), all eight views with the sun fully hidden showed no solar glare or veil. The open sky retained its glow. [Moving light and water tests](https://github.com/aphelion105/northlight/pull/89) covered overlapping lights and fog over water 317 yards away.

**Windows x86 on an RTX 4090.** At 1920 × 1080, the refreshed ZIP passed character selection and a Dalaran scene with 128 simulated players in all three configurations. We tested DXVK 3.2 and 2.7.1 in HDR and native D3D9 in SDR. The native test confirmed that Northlight used INTZ without RESZ and that particle lights reached the scene.

Before the Vulkan update, we also checked the character selection screen visually in windowed HDR on DXVK 2.7.1 with the colour fix enabled and on classic D3D9 with `NativeHDROn12=0`. Both showed normal colours.

**Earlier 4K tests.** The [previous water build](https://github.com/aphelion105/northlight/pull/88) passed 20 runs at 3840 × 2160 on Quality. Each of ten Windows configurations ran a ten-stop route and a fixed-camera Dalaran scene with 128 NPCs. [Crowd test matrix](https://github.com/aphelion105/northlight/pull/87) · [Dalaran measurements](https://github.com/aphelion105/northlight/blob/main/docs/investigations/dalaran-crowd128-20261214.md)

## What to try first

### 1 · Catch the last light at Ratchet Harbour

Look down from the quay to see the shoreline reflected in Tideglass. Dive beneath the boats and look up through the foam. The original Windows client can render both views on native Direct3D 9 with the Quality preset.

In **Overview**, choose **Forever** for **Sky style**. With **Enhanced sun, moon & sky** and **World Fog** enabled, distant mountains fade into the colour of the horizon. As the sun sets, the glow it lends to nearby surfaces fades with the visible disc. Lamps keep their warmth between sunset and moonrise. Try **Wide soft bloom** to soften the edges of bright highlights, especially along sloping roofs and railings.

### 2 · Turn into a storm

Pan across a rainy harbour or ride through falling snow. Running drops, loose crystals and windblown grit respond to your movement. Frost, dried trails and settled dust stay on the glass. For wind and natural settling alone, turn off **React to camera movement** under **Weather**.

### 3 · Make the view your own

Open **Index** with **Ctrl+Shift+F11** on D3D9 or Vulkan. On D3D11, open **Northlight** in ReShade. Press **Ctrl+K** to find a setting by name or INI key. Pin favourites, switch sky styles in **Sky & weather** and review your edits in **Changes**.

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

**Windows D3D9 and Vulkan** — Close WoW, extract the ZIP outside the game folder, run **Install.cmd** and select the folder containing the game executable. The stock Vulkan installer refreshes an existing Northlight world cache and sets `gxDxgiPresent=0` so effects and the overlay appear on recent clients. [Vulkan setup](https://github.com/aphelion105/northlight/blob/main/docs/x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client)

**D3D11** — Install ReShade with full add-on support. Extract the D3D11 ZIP outside the game folder, run its **Install.cmd** and select the folder with `WowClient64.exe`. The installer updates the add-on and builds the world cache, materials, SpellFog shaders, liquid geometry and water colours from your game files. It includes the tools for these steps. [D3D11 guide](https://github.com/aphelion105/northlight/blob/main/docs/x64-d3d11.md)

**Linux and macOS** — Run `bash install.sh` on Linux or open **Install Northlight.command** on macOS.

**Building your own client?** Use the [Native Vulkan build kit](https://github.com/aphelion105/northlight/releases/download/v0.4.1/Northlight-0.4.1-Windows-x64-Native-Vulkan-Build-Kit.zip) with the [source-linked build guide](https://github.com/aphelion105/northlight/blob/main/docs/native-vulkan.md). Once you have built and staged the matching `WowClientNorthlight64.exe`, run **Install.cmd** from the kit. It installs the matching assets and rebuilds the Northlight cache automatically. The kit contains no game executable. For embedded water, point `NORTHLIGHT_TIDEGLASS_SHADER_DIR` at the [Tideglass directory for this build](https://github.com/aphelion105/northlight/tree/v0.4.1/tideglass) so the reflection shaders match. The regular x64 Vulkan client uses the layer in the table.

## Under the hood

**Optional QA recording for x86 D3D9.** Recording defaults to off and requires a [separate private helper](https://github.com/aphelion105/northlight/blob/main/docs/northrend-baseline.md#qa-scene-capture) that is not included in the downloads. With **Command stream** enabled, select **Record QA scene (15 seconds)** in **Diagnostics** and restart. Press **Ctrl+Alt+F12** once per launch to save the last 15 seconds without closing the game. A background worker reuses storage for expired frames and retains the resources needed to replay the scene.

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

[Changelog](https://github.com/aphelion105/northlight/blob/main/docs/changelog.md#041--tideglass-020-2026-11-29) · [Changes since the previous 0.4.1 build](https://github.com/aphelion105/northlight/compare/2e244af726e133f9d7c53efddc496904c4a47aa0...v0.4.1) · [Full commit index](https://github.com/aphelion105/northlight/blob/main/docs/release%20notes/northlight-0.4.1-commit-index.md)

All seven archives use the same [v0.4.1](https://github.com/aphelion105/northlight/tree/v0.4.1) source. [Check file sizes and SHA-256 hashes](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json)

Thanks to **lepola** for Northlight, **Steven** for Tideglass and the regional appearance editor, and **Chomp** for Vulkan lighting and weather, shop-sign shadows and x64 client support.
