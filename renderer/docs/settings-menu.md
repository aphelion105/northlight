# In-game settings

The proxy DLL and the source-linked client use the same in-game settings window. Open it with Ctrl+Shift+F11. The source-linked client also opens it from the game's video options. `[Renderer] SettingsOverlay=0` in `northlight-renderer.ini` disables the window at device creation. `[Renderer] SettingsOverlayKey` accepts F1 through F12 and an exact combination of Ctrl, Shift and Alt. F4, F7 through F10 and F12 are reserved when held with Ctrl+Shift. Closing the window keeps the draft and its live preview until you save or revert.

Edits are a draft. A live ("F") setting previews immediately and writes nothing; Save commits, Revert discards the draft and returns the renderer to the saved configuration. Settings marked "R" (restart required) are saved but only read at start-up: the command stream, worker and GI solver settings, NameMask, SpellLayer, backend and regional shadow range. Everything the menu shows comes from the same schema the renderer loads; unavailable controls are greyed out.

The sidebar groups the menu into Overview, Light and shadows, Materials, World and weather,
Water, Spells and names, and System. Type a label or INI key in the search bar to search every
section. Results fill the window below the bar. Use Up and Down to select a result, Enter to open
its setting, and Escape to clear the query.

In **World and weather**, the region picker appears above the editor settings. One region selection
also applies to the shadow range and regional slime controls. The picker accepts a name, map, or
INI key. Fog and contrast edits regional fog tint, brightness, and shadow contrast and offers a
whole-world look. Fog and colour grading share the Daylight, Dusk and Night selection.
Drag the curve points and their handles, then adjust vibrance and individual colour ranges.
**Save as preset** writes a shareable INI under `appearance-presets/` immediately, including
the current draft. Saving a look leaves the main settings draft open. The menu can replace or
delete custom looks. The packaged Default, Vibrant and Atmospheric names are reserved.

Shadow range shows the default reach and the selected zone's override when that zone supports one. Select the zone by name, map or AreaTable ID in the shared picker. Zones without an override follow the default, including while editing. Right-click a zone to restore inheritance. Values range from 928 to 4096 yards. Save and restart the game to apply them. The default is stored as `[default] terrain_radius` in `shadow-range-profiles.ini`. Older files without that entry use 928 yards.

In the source-linked client, **System → Renderer & HDR → Startup graphics backend** selects Vulkan, D3D9Ex, D3D9 or the game's `gxApi` setting. In Vulkan the page also shows the backend in use. Save and restart without a graphics API flag to apply the selection.

Saving is transactional. A worker thread preserves unknown INI lines, comments, UTF-8/UTF-16LE encoding and line endings, verifies the file revision before writing, serializes writers with an interprocess lock, and journals the multi-file commit so a crash is rolled back at the next start (before any INI is read). A read-only or externally edited file is reported by name and never overwritten. Saved and previewed live values reach the renderer at a frame boundary.

The in-process API is `NorthlightSettings::Service` (`src/settings/settings_service.h`): `requestSnapshot`/`snapshot`, `preview`/`clearPreview` (latest draft wins), `commit`, `status`. All calls are non-blocking; the worker does every file access.

The integrated build also exposes M2 material modes, terrain/object and model displacement controls, AO Quality, and the common cavity/self-shadow distance. Material mode lists include Displacement + normals where supported; grass retains its two supported modes. Equipment lights apply live at the frame boundary. HDR output is available in this build: enabling it needs a restart, while white levels, contrast and exposure preview live. The Renderer & HDR page reports the actual output status, and the overlay uses the configured UI white in scRGB output.
