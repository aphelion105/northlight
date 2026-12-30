# In-game settings

Press **Ctrl+Shift+F11** to open Index in the D3D9 proxies, the Vulkan layer or the source-linked client. The source-linked client also opens it from the game's video options. In D3D11, open the **Northlight** tab in ReShade.

In the standalone panel, set `[Renderer] SettingsOverlay=0` in `northlight-renderer.ini` to disable the window at device creation. `SettingsOverlayKey` accepts F1 through F12 and an exact combination of Ctrl, Shift and Alt. Ctrl+Shift with F4, F7 through F10 or F12 is reserved.

See [Effect Parity](../../docs/effect-parity.md) for the effects, controls and preview options available on each renderer.

## Find a setting

Index opens on **Overview**. Select a destination directly in the sidebar. Narrow windows put the same destinations in a dropdown. Each page keeps its scroll position and expanded groups. Back and Forward also work with **Alt+Left** and **Alt+Right**.

- **Overview** groups presets, engine options, quick toggles and pinned settings. Choosing a different quality preset opens a confirmation dialog before replacing overrides. Pinning a regional control keeps that specific region for the session.
- **Light & shadows** covers indirect light, ambient occlusion, world and character shadows, terrain shadow range and local lights. Round ground shadows have an independent switch.
- **Sky & weather** groups sky style, foliage, weather, camera effects and fog. Choose **Default** or **Forever** under **Sky & foliage**. Enable **Enhanced sun, moon & sky** to see the selected style.
- **Surfaces & water** covers materials, surface detail and Tideglass.
- **Colour & effects** contains regional colour grading, spells and name protection.
- **System** contains **Display & engine**, **Performance** and **Diagnostics**.

On longer pages, click a group heading to fold its controls. Hover over a control to read its description and find its INI key. Turn on **Advanced** to reveal more settings and the **Performance** page for this session. The available controls depend on the renderer.

Press **Ctrl+K** and type a label or INI key. Search follows the current visibility settings, so turn on **Advanced** first to include advanced controls. Use Up and Down to select a result, Enter to open its setting and Escape to clear the query.

## Review and apply

An amber dot marks a page with unsaved edits. Open **Changes** to review them and **Undo** to remove one. **Revert** discards the draft. A hollow circle beside a control indicates an inherited value, a filled blue circle an explicit override and an amber circle an edit.

In the standalone panel, live settings preview without writing to disk. The panel and numeric value stay visible while you drag a slider. **Ctrl+click** an editable slider to type a value. Hold **Compare** to hide the panel and view the saved settings. Release it to return to the preview. Closing the window keeps the draft and preview. **Save** commits the changes. Settings marked **R** take effect after a restart.

ReShade offers **Save and apply** for D3D11. It recreates the effect resources at a frame boundary. Changing the HDR output mode requires a restart.

## Performance

Turn on **Advanced** and open **Performance**. Enable **Show compact HUD** to keep a small monitor visible while settings are closed for this session. Use **Reset samples** before a comparison to clear frame history, FPS lows and peak timings.

Under **Cost by family**, expand a row to see the CPU and GPU time of each measured pass. Repeated passes add up. Effects drawn in one pass share a measurement. On D3D11, look under **Other** for shared world shading. GPU readings can arrive several frames late. **Partial** means some passes are missing, and `n/a` means no measurement.

D3D9 reports **Effects GPU interval**, which can include gaps between passes. D3D11 and both Vulkan editions report **GPU pass time (sum)**. Passes can overlap on the GPU, so the sum can exceed the elapsed time.

## HDR output

Enable Windows HDR on the game's display. Open **Display & engine** and look for **Enable HDR**. In the standalone panel, these controls are in **HDR output**. Adjust **White point (nits)** for the world and **UI brightness (nits)** for menus and text.

On D3D9, turn on **Advanced** to choose scRGB or HDR10 under **HDR color space**. See the [D3D9 HDR guide](experimental-hdr.md) for calibration and fallback behaviour. D3D11 and both Vulkan editions support scRGB only. Save and restart after changing **Enable HDR** on these editions. On stock Vulkan, use the [layer log](../../docs/x64-vulkan-layer.md#experimental-hdr-presentation) to verify HDR output.

## Cloud shadows and fog

On D3D9, D3D11 and stock Vulkan, select **Sky & weather → Sky & foliage** and enable **Enhanced sun, moon & sky**. Turn on **Advanced** to adjust **Sky cloud cover (%)**. This changes moving shadows on the ground. Setting it to 0% removes that extra shading and keeps the game's own clouds. The source-linked Vulkan client has its own [cloud setting](../../docs/effect-parity.md#sky-fog-and-weather).

For low fog, keep **Advanced** on and open **Sky & weather → Global fog and haze**. Enable **Atmospheric fog** and adjust **Drifting fog banks** separately from cloud cover.

## Water

**Quality** uses VBAO High and enables contact shadows. **Balanced** uses HBAO+ Medium and **Performance** uses SSAO Low. Under **Light & shadows**, use **Ambient occlusion** and **Contact Shadows** independently. Enable **Advanced** to select the AO method, quality and radius.

Changing presets through the menu applies supported water effects on save. Quality and Balanced enable shore waves, slime shore waves, caustics, ripples, rain rings, puddles, underwater daylight and edge smoothing where available. Performance turns these off. Quality also enables fine highlights. The separate Ultra water tier adds extra scenery detail and longer reflections.

Set **Shore waves** to zero to stop waves washing up the beach. **Slime shore waves**, **Caustics strength** and **Puddle strength** each have their own zero setting. These controls leave open-water wave strength and regional colours intact.

Select **Surfaces & water** or use **Water preset...** on **Overview** where available. On stock Vulkan, enable **Screen reflections** and **Reflect scenery** under **Reflections**. With **Advanced** on, set **Reflection source** to **World** for scenery outside the camera view, **Host view** for the visible scene or **Sky** for the sky alone.

Under **Water surface**, **Contact ripples** switches swimmer and object ripples on or off without changing the saved strength. In the standalone panel, turn on **Advanced** to adjust **Ripple strength**. Underwater scenery, daylight, slime and magma each have their own switch where supported.

Press **Save** to apply water edits. A **Use Tideglass** switch marked **R** changes the renderer at the next game launch. In ReShade, use **Save and apply** to reload the embedded renderer.

## Regional appearance

In **Overview**, select an **Appearance preset**. To use a shared look, place its INI file in `appearance-presets/` before starting the game. The packaged names **Default**, **Vibrant** and **Atmospheric** are reserved.

Enable **Advanced** and choose a region in **Sky & weather**. Under **Regional fog and contrast**, adjust fog strength, tint, brightness and shadow contrast. In **Colour & effects**, drag the curve points and their handles, then adjust vibrance and individual colour ranges. Fog and colour grading share the **Day**, **Dusk** and **Night** selection. **Save** applies your edits to your settings.

Shadow range shows the default reach and the selected zone's override when that zone supports one. Select the zone by name, map or AreaTable ID in the shared picker. Zones without an override follow the default, including while editing. Right-click a zone to restore inheritance. Values range from 928 to 4096 yards. Save and restart the game to apply them. The default is stored as `[default] terrain_radius` in `shadow-range-profiles.ini`. Older files without that entry use 928 yards.

In the source-linked client, **Display & engine → Renderer & distance → Startup graphics backend** selects Vulkan, D3D9Ex, D3D9 or the game's `gxApi` setting. In Vulkan the page also shows the backend in use. Save and restart without a graphics API flag to apply the selection.

Saving is transactional. A worker thread preserves unknown INI lines, comments, UTF-8/UTF-16LE encoding and line endings, verifies the file revision before writing, serializes writers with an interprocess lock, and journals the multi-file commit so a crash is rolled back at the next start (before any INI is read). A read-only or externally edited file is reported by name and never overwritten. Saved and previewed live values reach the renderer at a frame boundary.

The in-process API is `NorthlightSettings::Service` (`src/settings/settings_service.h`): `requestSnapshot`/`snapshot`, `preview`/`clearPreview` (latest draft wins), `commit`, `status`. All calls are non-blocking; the worker does every file access.

The integrated build also exposes M2 material modes, terrain/object and model displacement controls, AO Quality, and the common cavity/self-shadow distance. Material mode lists include Displacement + normals where supported; grass retains its two supported modes. Equipment lights apply live at the frame boundary. HDR output is available in this build: enabling it needs a restart, while white levels, contrast and exposure preview live. The **Display & engine** page reports the actual output status, and the overlay uses the configured UI white in scRGB output.
