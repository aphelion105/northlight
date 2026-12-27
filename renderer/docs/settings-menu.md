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

On longer pages, click a group heading to fold its controls. Turn on **Advanced** to reveal extra controls across all pages for this session, including regional fog, HDR colour space and the memory breakdown in **Performance**.

Press **Ctrl+K** and type a label or INI key. Results fill the panel. Use Up and Down to select a result, Enter to open its setting and Escape to clear the query. Opening a result expands its group and turns on **Advanced** if needed. The available destinations and controls depend on the backend.

## Review and apply

An amber dot marks a page with unsaved edits. Open **Changes** to review them and **Undo** to remove one. **Revert** discards the draft. A hollow circle beside a control indicates an inherited value, a filled blue circle an explicit override and an amber circle an edit.

In the standalone panel, live settings preview without writing to disk. The panel and numeric value stay visible while you drag a slider. **Ctrl+click** an editable slider to type a value. Hold **Compare** to hide the panel and view the saved settings. Release it to return to the preview. Closing the window keeps the draft and preview. **Save** commits the changes. Settings marked **R** take effect after a restart.

ReShade offers **Save and apply** for D3D11. It recreates the effect resources at a frame boundary. Changing the HDR output mode requires a restart.

## Water

Select **Surfaces & water** or use **Water preset...** on **Overview** where available. Turning off **Reflect scenery** keeps the sky reflection.

Under **Water surface**, **Contact ripples** switches swimmer and object ripples on or off without changing **Ripple strength** in **Advanced**. Underwater scenery, daylight, slime and magma each have their own switch where supported.

Press **Save** to apply water edits. A **Use Tideglass** switch marked **R** changes the renderer at the next game launch. In ReShade, use **Save and apply** to reload the embedded renderer.

## Regional appearance

In **Overview**, select an **Appearance preset**. To use a shared look, place its INI file in `appearance-presets/` before starting the game. The packaged names **Default**, **Vibrant** and **Atmospheric** are reserved.

Enable **Advanced** and choose a region in **Sky & weather**. Under **Regional fog and contrast**, adjust fog strength, tint, brightness and shadow contrast. In **Colour & effects**, drag the curve points and their handles, then adjust vibrance and individual colour ranges. Fog and colour grading share the **Day**, **Dusk** and **Night** selection. **Save** applies your edits to your settings.

Shadow range shows the default reach and the selected zone's override when that zone supports one. Select the zone by name, map or AreaTable ID in the shared picker. Zones without an override follow the default, including while editing. Right-click a zone to restore inheritance. Values range from 928 to 4096 yards. Save and restart the game to apply them. The default is stored as `[default] terrain_radius` in `shadow-range-profiles.ini`. Older files without that entry use 928 yards.

In the source-linked client, **Display & engine → Renderer & distance → Startup graphics backend** selects Vulkan, D3D9Ex, D3D9 or the game's `gxApi` setting. In Vulkan the page also shows the backend in use. Save and restart without a graphics API flag to apply the selection.

Saving is transactional. A worker thread preserves unknown INI lines, comments, UTF-8/UTF-16LE encoding and line endings, verifies the file revision before writing, serializes writers with an interprocess lock, and journals the multi-file commit so a crash is rolled back at the next start (before any INI is read). A read-only or externally edited file is reported by name and never overwritten. Saved and previewed live values reach the renderer at a frame boundary.

The in-process API is `NorthlightSettings::Service` (`src/settings/settings_service.h`): `requestSnapshot`/`snapshot`, `preview`/`clearPreview` (latest draft wins), `commit`, `status`. All calls are non-blocking; the worker does every file access.

The integrated build also exposes M2 material modes, terrain/object and model displacement controls, AO Quality, and the common cavity/self-shadow distance. Material mode lists include Displacement + normals where supported; grass retains its two supported modes. Equipment lights apply live at the frame boundary. HDR output is available in this build: enabling it needs a restart, while white levels, contrast and exposure preview live. The **Display & engine** page reports the actual output status, and the overlay uses the configured UI white in scRGB output.
