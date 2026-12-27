# In-game settings

Press **Ctrl+Shift+F11** to open Index in the D3D9 proxies, the Vulkan layer or the source-linked client. The source-linked client also opens it from the game's video options. In D3D11, open the **Northlight** tab in ReShade.

In the standalone panel, set `[Renderer] SettingsOverlay=0` in `northlight-renderer.ini` to disable the window at device creation. `SettingsOverlayKey` accepts F1 through F12 and an exact combination of Ctrl, Shift and Alt. Ctrl+Shift with F4, F7 through F10 or F12 is reserved.

See [Effect Parity](../../docs/effect-parity.md) for the effects, controls and preview options available on each renderer.

## Find a setting

Index opens on **Lighting & AO**. Select a destination directly in the sidebar. Narrow windows put the same destinations in a dropdown. Each page keeps its scroll position and expanded groups. Back and Forward also work with **Alt+Left** and **Alt+Right**.

- **Overview** puts **Sky style** first. Select **Default** or **Forever** in one click. **Sun & moon** shows the same selection. Enable **Enhanced sun, moon & sky** to see it in the scene.
- Quality, water and appearance presets follow the sky selector where available. Choosing a different quality preset opens a confirmation dialog before replacing overrides. Use a pin beside a control to keep it on **Pinned** for this session. Pinning a regional control keeps that specific region.
- **Effects** covers Lighting & AO, Shadows, Shadow range, Materials and Spells & names.
- **World** covers Weather, Sun & moon, Water, Fog & haze and Colour grading.
- **System** covers Renderer & HDR, Performance and Diagnostics.

On longer pages, click a group heading to fold its controls. **Collapse all** and **Expand all** change all groups on that page. Turn on **Advanced** to show extra settings alongside the basic controls. Each page remembers this choice for the session. Short pages show their settings directly.

- **Shadows** groups world shadows, characters and ground, and local light shadows. Round ground shadows have an independent switch.
- **Weather** keeps rain, snow and sand on the camera together.
- **Advanced** also shows numeric curve controls in Colour grading, display details in Renderer & HDR, and a memory breakdown in Performance.

Press **Ctrl+K** and type a label or INI key. Results fill the panel. Use Up and Down to select a result, Enter to open its setting and Escape to clear the query. Opening a result expands its group and turns on **Advanced** if needed. The available destinations and controls depend on the backend.

## Review and apply

An amber dot marks a page with unsaved edits. Open **Changes** to review them and **Undo** to remove one. **Revert** discards the draft. A hollow circle beside a control indicates an inherited value, a filled blue circle an explicit override and an amber circle an edit.

In the standalone panel, live settings preview without writing to disk. The panel and numeric value stay visible while you drag a slider. **Ctrl+click** an editable slider to type a value. Hold **Compare** to hide the panel and view the saved settings. Release it to return to the preview. Closing the window keeps the draft and preview. **Save** commits the changes. Settings marked **R** take effect after a restart.

ReShade offers **Save and apply** for D3D11. It recreates the effect resources at a frame boundary. Changing the HDR output mode requires a restart.

## Water

**Overview** repeats the supported **Use Tideglass**, **Reflect scenery** and **Underwater effects** switches from **Water**. Turning off scenery reflections keeps the sky reflection. Both pages edit the same settings.

On **Water**, the surface, reflection and underwater groups show the switches directly. **Contact ripples** switches swimmer and object ripples on or off without changing **Ripple strength** in **Advanced**. Underwater scenery, daylight, slime and magma each have their own switch where supported.

Press **Save** to apply water edits. A **Use Tideglass** switch marked **R** changes the renderer at the next game launch. In ReShade, use **Save and apply** to reload the embedded renderer.

## Regional appearance

The region picker stays above the scrolling controls. Its selection applies to **Sun & moon**, **Fog & haze**, **Colour grading**, **Shadow range** and regional slime in **Water**. Search by name, map or INI key. **Fog & haze** combines regional tint, brightness and shadow contrast with global fog, fog banks and horizon haze. **Weather** contains rain, snow, sand and wind controls. Fog and colour grading share the Daylight, Dusk and Night selection.

Drag the curve points and their handles, then adjust vibrance and individual colour ranges.
In **Overview**, select a world appearance preset or save your own.
**Save as preset** writes a shareable INI under `appearance-presets/` immediately, including
the current draft. Saving a look leaves the main settings draft open. The menu can replace or
delete custom looks. The packaged Default, Vibrant and Atmospheric names are reserved.

Shadow range shows the default reach and the selected zone's override when that zone supports one. Select the zone by name, map or AreaTable ID in the shared picker. Zones without an override follow the default, including while editing. Right-click a zone to restore inheritance. Values range from 928 to 4096 yards. Save and restart the game to apply them. The default is stored as `[default] terrain_radius` in `shadow-range-profiles.ini`. Older files without that entry use 928 yards.

In the source-linked client, **System → Renderer & HDR → Startup graphics backend** selects Vulkan, D3D9Ex, D3D9 or the game's `gxApi` setting. In Vulkan the page also shows the backend in use. Save and restart without a graphics API flag to apply the selection.

Saving is transactional. A worker thread preserves unknown INI lines, comments, UTF-8/UTF-16LE encoding and line endings, verifies the file revision before writing, serializes writers with an interprocess lock, and journals the multi-file commit so a crash is rolled back at the next start (before any INI is read). A read-only or externally edited file is reported by name and never overwritten. Saved and previewed live values reach the renderer at a frame boundary.

The in-process API is `NorthlightSettings::Service` (`src/settings/settings_service.h`): `requestSnapshot`/`snapshot`, `preview`/`clearPreview` (latest draft wins), `commit`, `status`. All calls are non-blocking; the worker does every file access.

The integrated build also exposes M2 material modes, terrain/object and model displacement controls, AO Quality, and the common cavity/self-shadow distance. Material mode lists include Displacement + normals where supported; grass retains its two supported modes. Equipment lights apply live at the frame boundary. HDR output is available in this build: enabling it needs a restart, while white levels, contrast and exposure preview live. The Renderer & HDR page reports the actual output status, and the overlay uses the configured UI white in scRGB output.
