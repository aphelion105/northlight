# WowClient64 v0.9.2 (c5de6c80): Vulkan layer rollout

Updated 27 December 2026. **No source change is needed.** Since commit `f4fc849e` the
Vulkan, D3D9 and D3D11 x64 code works out client addresses from the loaded executable, and
all three find what they need in v0.9.2. What remains is to install the client update and
the current Vulkan layer, then check the effects in the game.

There is no build catalog, address list or catalog script any more. Do not recreate them
for this client or a later one.

| | Installed client | New client |
| --- | --- | --- |
| SHA-256 | `aa791f9818b4e93bbeebccaf02a4afe91e8ef19de88f4fbacb56fad94a372cbe` | `1e28f195ca9cb95cba04a3e8e822039558bbfb0d4fbe5334f78fcd2fd5ec8693` |
| PE image size | `0x2582000` | `0x1fd0000` |

Client folder: `D:\Games\wow64`. Update folder: `D:\Games\wow64\WowClient64-v0.9.2-c5de6c80-Update`.

## Scope

- **Vulkan only.** The installed `D:\Games\wow64\d3d9.dll` is a Northlight build from
  21 December, before `f4fc849e`. It relies on an address list that does not include v0.9.2.
  Start v0.9.2 only with `Launch-Vulkan.cmd`. `Launch-D3D9.cmd`, `Launch-D3D9Ex.cmd` and a
  plain start of `WowClient64.exe` (the saved `gxApi` is `D3D9Ex`) load that old build. To
  use them, install a newer Northlight x64 D3D9 build first.
- **No backup step.** This is the owner's decision. The update folder does not contain the
  old executable, so going back to `aa791f98…` needs another copy of that client.

## Steps

Steps 2 to 4 write to the game folder or start the game. Ask the owner before each one.
Login is manual.

### 1. Check the new executable offline

From the repository root:

```powershell
$env:NORTHLIGHT_X64_CLIENTS = 'D:\Games\wow64\WowClient64-v0.9.2-c5de6c80-Update\WowClient64.exe'
python scripts/run_tests.py --agent --strict --require client --suite x64-clients
Remove-Item Env:\NORTHLIGHT_X64_CLIENTS
```

Expect `PASS=3`. The tests read the executable as data and never run it. If one fails, stop
and read `.agents/docs/x64-client-identity.md`. The address lookup is in `src/world/x64_*.h`
and `src/world/world_context_x64_*.h`.

### 2. Install the client update

Close the game, then copy the update over the client folder:

```powershell
Copy-Item -Path 'D:\Games\wow64\WowClient64-v0.9.2-c5de6c80-Update\*' -Destination 'D:\Games\wow64' -Recurse -Force
```

```powershell
(Get-FileHash 'D:\Games\wow64\WowClient64.exe').Hash
```

The hash must be `1E28F195…D5EC8693`. The layer's log does not name the executable, and the
old client produces the same log lines, so a good layer log does not prove the update is in place.

### 3. Build and install the layer

```powershell
python scripts/package_vulkan_layer.py --install D:\Games\wow64
```

The build includes any uncommitted source edits in the checkout. The installer refuses to
run while the game is open.

### 4. Launch and read the log

Start `Launch-Vulkan.cmd`. In `D:\Games\wow64\Logs\wow_client.log`, the `reason=session-start`
line should show `source=c5de6c80c8af` (v0.9.1 shows `source=0e8926cd210c`).

Enter the world with the game's own shadows off, and check
`D:\Games\wow64\northlight\northlight.vulkan.log` for:

- `CLIENT dynamic image=1 shadow=1 frame=1 weather=1 precipitation=1 cloudBands=1`
- `STATICSUN native owned=1 readable=1`

A `0` in the first line names the lookup that failed. `image=0` means the layer found no
client data at all. `precipitation` also needs `frame`, `weather` and the game's update
counter. The counter has no field in this line; `python tests/test_vklayer_frame_state.py <exe>`
prints it as `tick=` (`1d52758` on v0.9.2).

| Field | Effects that depend on it |
| --- | --- |
| `shadow` | Northlight sun shadows (`StaticShadows`) |
| `frame` | Early spell fog, equipment fog and equipment lights |
| `precipitation`, `cloudBands` | Volumetric clouds |
| `weather` | Volumetric clouds, through `precipitation`. Rain, snow and sand on the lens keep working, but use weather guessed from the draws |

### 5. Check the effects in the game

Check sun shadows, volumetric clouds, spell fog, equipment fog and lights, Tideglass water,
and rain or snow on the lens. Then go through the table below.

## Client changes to watch

These come from the client's v0.9.2 changelog, which is not in the update folder. If the
client behaves differently from a description here, trust the client. No code change is
proposed. The risks come from reading code, not from a failure.

| Client change | Possible effect on the layer | What to check |
| --- | --- | --- |
| Extended dynamic state (depth settings changed while recording) is now off by default on AMD | AMD players use the layer's older fixed-state path. `test_vklayer_dynamic_depth.py` compares both paths in several scenes | One session with `gxVkExtendedDynamicState 0`; compare masks and actor shadows |
| `gxVkBindless 0` replaces the 65,536-texture table with one slot | Aurora finds its textures only through that table, so it may stop working. Blob shadows and weather textures can also find theirs in the small texture sets bound per draw. The default is automatic | Treat as a diagnostic setting; ask for its value in bug reports |
| Parallel capture for terrain, lower thresholds for buildings | The number of command buffers in the world pass may change. The layer uses it to recognise that pass, with fallbacks for low counts | Look at open ground, a city and an interior. Effects must appear once per frame |
| Fewer copies of shadow and bone data | More draws may share one data block. The layer already expects sharing | Shadows of several moving characters |
| Shadow draws re-sorted, far shadow culling | Only matters while the game's own shadows are on | One pass with the game's Very High shadows |
| New settings panel exposes render scale, sharpening and Hi-Z culling (skipping hidden objects on the GPU) | More players will use a scaled world image or GPU-written terrain draws | Render scale 75 and each Hi-Z mode |
| MSAA layout tracking fix | None expected. The layer's effects already skip multisampled passes | Start once with MSAA on, confirm no crash |
| Device loss at startup switches the next launch to D3D9Ex | A crash caused by the layer could look like "Northlight stopped loading" on a start without a backend switch, which then uses `d3d9.dll`. `Launch-Vulkan.cmd` passes `-vulkan`, which overrides the saved `gxApi` in v0.9.1 | Check the client log for `early startup device loss` and for `requested_backend=` |

The remaining items (audio, saved variables, bug reporter, creature overrides, CPU culling,
library upgrades, cloud texture upload timing) touch nothing the layer was found to use.

## Evidence

Checked offline on 27 December 2026. v0.9.2 has not been run in the game.

- **Addresses.** The `x64-clients` suite passes on both executables. On v0.9.2 it finds
  weather `1d57cd0`, sky `1d60d50`, frame `103b57c` and `103b598`, and shadow quality
  `1b0aba4`. A separate manual analysis of the executable gave the same addresses.
- **Update files.** All 1,588 files listed in the update's `SHA256SUMS.txt` match their hashes.
- **Camera.** Camera and view offsets are the same in both clients.
- **Shaders.** The 1,581 files the update ships in `VulkanShaders` match the installed ones
  byte for byte. All 18 SPIR-V modules (compiled GPU programs) inside the executable are
  identical too. Shader recognition and the per-draw data those shaders read therefore still apply.
- **Vulkan calls.** Both executables contain the same Vulkan function and extension names,
  so there is no sign of a call the layer has not seen.
- **Loading.** The client still imports `VERSION.dll`, which is how the layer gets in. The new
  overlay detection list does not contain Northlight.
