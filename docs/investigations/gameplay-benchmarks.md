# Live gameplay performance benchmarks

`scripts/benchmark_gameplay.py` runs the same WoW 3.3.5a scenes on the stock
client, Northlight through DXVK, and the source-linked x64 client. It uses the
[loopback fixture and spawn packets](../scripts/northrend_fixture_server.py)
from the Northrend harness. The working client, configuration, logs, and add-on
live under a new output directory. The runner copies the runtime and links the
client archives and prebuilt world cache from local inputs. The fixture uses
its own account and never connects to a realm outside localhost.

| Scene | Workload |
| --- | --- |
| `crowd8` | Fixed camera in Dalaran with eight equipped characters. |
| `crowd128` | Same Dalaran viewpoint with 128 characters in staggered rows. It exercises crowd rendering, enchanted weapons, particles, and equipment lights. |
| `crowd512` | Dense Dalaran M2 workload with 512 equipped characters in 16 rows. It stresses animation, model submission, and the renderer's world passes. |
| `ratchet` | Waterfront road with 32 characters around the player. Half carry enchanted weapons. The add-on rotates left for five seconds, then right for five seconds, bringing different geometry, water, and characters into view. |
| `valgarde` | Starts beside the Valgarde inn, facing the cliffs across Daggercap Bay in Howling Fjord. Two rings of 16 characters follow the terrain around the player. Half carry enchanted weapons. The camera follows the same five-second left and right sweeps as Ratchet. |

The [DX9 profiling guide](../dx9-profiling.md) covers shader-pair timing, mesh publication and GI update latency.

The [multi-map stress route](../stress-route.md) adds rapid transfers, independently equipped 128-NPC crowds, weather changes and per-checkpoint recovery evidence.

## Run on Windows

Use a 3.3.5a client of any locale with `Wow.exe`. The runner uses the locale
folder in Data that holds `locale-<locale>.MPQ`, and records it in each report.
If Data holds several, choose one with `--locale`. The x64 stock and DXVK cases use
`WowClient64.exe` and its companion files. Set `NORTHLIGHT_CLIENT` or pass
`--client` explicitly. For Northlight cases, the client directory must also
hold the appropriate `world-cache/Northrend` and `world-cache/Kalimdor` data.
Only the selected scene's cache is needed. To use clean MPQs with binaries
and caches from a modded installation, pass `--data <clean-client>/Data`.
Use the same archives across cases. The temporary client reuses the installed
profile's saved first-launch consent values when present. A client folder with
no `WTF/Config.wtf` stalls on the Terms of Service and EULA screens, the login
never completes, and the run fails with "did not finish timing within 180s"
(`since_login_ms=-1` in the client log). Before benchmarking a clean client,
create `<client>/WTF/Config.wtf` holding:

```
SET readTOS "1"
SET readEULA "1"
```

The [checked-in graphics preset](../scripts/fixtures/gameplay-benchmark/gameplay-4k.wtf)
uses the same scene settings in every case. Runs default to 3840×2160 and
1× MSAA, with sound, VSync, and FPS caps off. Use `--resolution 2560x1440`,
`1920x1080` or `1280x720` on a smaller display, or `--graphics` to provide another
preset. A resolution equal to the primary display runs maximized, a smaller one
runs windowed, and a larger one is refused.
The default `--desktop private` runs on an inactive Windows desktop. Use
`--desktop interactive` for a background window on the current desktop if the
driver cannot initialize on an inactive desktop. Use `--desktop foreground`
for a focused run when the client brings its window forward during the
Ratchet sweeps. If Windows leaves the game in the background, click the game
window during warm-up and leave it focused. For 3840×2160, the maximized game
window must have a 3840×2160 client area. If the report shows a smaller area,
select a supported resolution that fits your display. Keep the same focus and
desktop mode across repeats. The runner rejects any run that switches focus or
size during the sample and reports the observed values.

| Case | Runtime arguments and expected backend |
| --- | --- |
| `stock-x86`, `stock-x64` | Stock system D3D9. No `--runtime` needed. |
| `stock-d3d11` | Runs the x64 client with its Direct3D 11 backend. |
| `x64-d3d11` | Loads the Northlight add-on from the staged ReShade runtime. See [the D3D11 guide](../x64-d3d11.md) for rain, reflection and capture fixtures. |
| `stock-vulkan` | The stock `WowClient64.exe` runs its Vulkan backend in SDR. The runner stages its supplied companion files and selects the matching `--vulkan-shaders` or the client's `VulkanShaders` directory. The loader disables Northlight for this control. |
| `x64-vklayer` | The same stock EXE and shader set run with the unpacked Vulkan player package supplied by `--runtime`. Its `version.dll` loads the layer from `northlight/`. The report records Contact AO, Horizon Haze, Contact Bloom, World Fog and the rain lens separately. The runner stages the optional `forever-atmosphere.bin` and installed regional tiles. The report records the terrain field and the authored noise when the layer uses them. |
| `x86-dxvk`, `x64-dxvk` | `--runtime` points to an unpacked proxy payload containing `d3d9.dll` and matching `northlight-assets.bin`. `--backend` points to the matching DXVK D3D9 DLL. The runner requires SDR effects and CommandStream with frame skipping off. |
| `native-d3d9ex` | `--runtime` points to the source-linked `WowClientNorthlight64.exe` and matching assets. The private desktop uses the D3D9Ex factory. The receipt records whether the effects device wrapped the backend or fell back to passthrough. |
| `native-d3d9ex-hdr` | Same source-linked runtime with Windows HDR enabled on the GPU display. The private desktop uses the D3D9On12Ex factory. The log must confirm scRGB presentation through D3D9On12 GPU transfer. |
| `native-vulkan` | Same source-linked runtime plus `--vulkan-shaders` pointing to the client-compatible shader directory with `manifest.txt`. Defaults to `VulkanShaders` under the runtime. The runner requires an SDR Vulkan swapchain, a successful Present, and CommandStream with frame skipping off. |
| `native-vulkan-hdr` | Same runtime and shader package with HDR requested. The runner requires an FP16 extended-sRGB-linear Vulkan swapchain, a successful Present, and CommandStream with frame skipping off. |

Keep the runtime profiles and optional Tideglass files beside their DLLs.
The runner loads them from `--runtime` when supplied. See the
[build instructions](development.md) for production x86 and experimental
x64 D3D9 builds. Provide the source-linked runtime for the native cases.
The stock Vulkan layer fixture can use `--private-adapter-probe PATH` on the inactive desktop. The runner stages the supplied x64 DXVK `d3d9.dll` inside the fixture only. It supports the client's legacy adapter query at startup. The run must still report the native Vulkan window, a successful Vulkan Present and a layer world snapshot. The receipt includes the temporary probe hash.

For a reproducible translucent test, `--spell-visual-kit ID` plays an installed `SpellVisualKit` on fixture actors during the timed route. The runner records whether the local server sent it. The stock `--stock-spell-fog 0` and `--stock-spell-fog 1` controls use the same scene and record additive draw admission and medium publication separately.

On the private Ex path, the renderer allocates formerly managed buffers in
the default pool and uses lockable default-pool textures. Compare performance
with another run in the same desktop and factory mode.
The source-linked Direct3D9Ex case uses the client's fixture login script with
the loopback test account when launched on the inactive desktop.

```powershell
$env:NORTHLIGHT_CLIENT = 'D:\Games\WoW-335a'
$out = '.local/out/gameplay-run-01'
python scripts/benchmark_gameplay.py --case stock-x86 --desktop interactive --output "$out/stock-x86"
python scripts/benchmark_gameplay.py --case stock-vulkan --scene crowd512 --desktop interactive --output "$out/stock-vulkan"
python scripts/benchmark_gameplay.py --case x64-vklayer --scene harbour --runtime <vklayer-package> --desktop interactive --output "$out/x64-vklayer"
python scripts/benchmark_gameplay.py --case x64-dxvk --runtime <x64-payload> --backend <DXVK-x64-d3d9.dll> --desktop interactive --output "$out/x64-dxvk"
python scripts/benchmark_gameplay.py --case native-vulkan --runtime <native-x64-runtime> --vulkan-shaders <vulkan-shaders> --desktop interactive --output "$out/native-vulkan"
```

Commands run all five scenes sequentially by default. Add `--scene crowd128 ratchet`
to narrow a run. Use `--dxvk-adapter` to select and verify a DXVK device and
`--keep-client` to retain the private copies for investigation. Give each
repeat a fresh output directory. Without Windows Developer Mode the runner
hard-links the client archives, so the output must be on the client's drive. Run one benchmark at a time on the GPU.

Add `--render-profile` to a Northlight D3D9 run (`x86-dxvk`, `x64-dxvk`,
`native-d3d9ex`, or `native-d3d9ex-hdr`) to collect per-pass timings for every
selected scene. The runner enables `Diagnostics` and `RenderProfile` in the
private quality file and disables the extra `DiagReplayProbe` replay. A profiled
run requires confirmation in `northlight-renderer.log`. Keep the flag consistent
across FPS comparisons because profiling adds measurement overhead. RenderProfile
is off by default and is unavailable in stock and Vulkan cases.

In a D3D9 profile, `POINT_PHASE candidatesMs` includes the lamp's caster
selection and self-shadow exclusion. The `POINT_SHELL` line breaks out time
spent verifying native and placed lamp enclosures and merging multi-part
geometry. Its hit counters show reuse when the placement or draw inputs still match.

The **Experimental lamp-shadow warm-up** checkbox under **Rendering**
increases the vertex limit for cold caster bounds in crowded lamp views
within the existing time budget. It defaults to off. Record its value when
comparing runs.

Use `--effects 0` with a Northlight D3D9 case to bypass scene effects while
keeping the renderer loaded. Use `--effects 1` to enable the scene effects
configured in the quality profile. Both values require a wrapped D3D9 device
and confirmation in `northlight-renderer.log` before the run can pass. Omit
the flag to use the supplied quality profile's effects setting.

For a matched `x64-vklayer` comparison, `--effects 0` disables Contact AO, Contact Bloom, World Fog,
Horizon Haze, regional fog, moving ground fog banks, NightBrightness and lens weather. The runner requires the layer’s disabled message and
checks the log for unexpected effect passes. With `--effects 1`, it sets AO to
100 percent and haze to 50 percent, enables the rain lens, and requires a recorded
AO pass. The report records when the scene supplied the inputs for haze or rain. Both overrides apply
to the staged copy of `northlight/debug.ini`.

Use `--horizon-haze 0` and `--horizon-haze 100` in separate runs to isolate
Horizon Haze on either `native-vulkan` or `x64-vklayer`. Keep the scene,
world minute, resolution and runtime fixed within each pair. The runner
records the reported pass state in `backend.horizon_haze`. Native Vulkan
uses the scene fixture's in-game status and omits the imported atmosphere
file in both runs so the standalone haze pass is eligible. The layer checks
its effective settings, pass marker and completed world snapshot. It stages
an explicit `northlight-quality.ini` from the layer runtime if present and
applies the haze override there. Layer runtimes with only `northlight/debug.ini`
receive the override in that file. Use `--capture-frame` to save a game
screenshot on either backend.

Run the offline verifier with the four result files in off, on order per
backend. It checks the requested strengths, reported effect states, runtime
hashes and captured images. Its result covers Horizon Haze activation.

```powershell
python scripts/compare_vulkan_haze.py "$nativeOff" "$nativeOn" "$layerOff" "$layerOn"
```

Use `--weather snow` or `--weather sand` to run a heavy precipitation fixture.
The stock Vulkan report records the selected AO method and quality, actor correction,
Horizon Haze's regional and solar contributions, rain fog, ground fog banks,
Regional Fog, NightBrightness and the lens effects.

On `x64-vklayer`, `--water-snapshot` also requires a completed pre-liquid color
and depth capture. The report lists each observed split type.
`--require-water-surface` requires a recorded Tideglass surface composite.
`--require-water-reflections` on this backend captures its diagnostic hit view
and requires visible scenery hit pixels. The ordinary screenshot uses the
normal reflected color when this option is omitted.
`--require-static-mirror` selects the offscreen-only hit count and requires
the loaded world-cache geometry and at least one reflected scenery pixel.
Run `--scene aurora --world-minute 1260 --require-aurora` on `x64-vklayer` to
require a proven draw and exact texture identities in the stationary Icecrown
scene. Stage the local `northlight/aurora-mask.blp` in the runtime when the
stock client rejects that authored mask.
For `underwater`, check the `backend.tideglass_underwater` entries for the
active medium, immersion depth and data source. The runner stages and hashes
the optional `northlight-liquids-d3d11.bin` when the runtime or client supplies it.

Add `--render-profile` to a Northlight run to collect per-pass timings for every
selected scene. The runner enables `Diagnostics` and `RenderProfile` in the
private quality file and disables the extra `DiagReplayProbe` replay. A profiled
run requires confirmation in `northlight-renderer.log`. Native Vulkan reports
effect samples whose GPU results were observed during the timing window. The
effect averages include zero for sampled frames where the pass did not run.
Keep the flag consistent across FPS comparisons because profiling adds
measurement overhead. RenderProfile is off by default and unavailable in stock cases.
`x64-vklayer` skips the quality-file settings: the runner sets
`NORTHLIGHT_VKLAYER_EFFECT_TIMING_PERIOD=30` and reads the layer's
`EFFECTS gpu ms per pass` lines logged inside the timing window.

`--validation` (`x64-vklayer` only) adds the Khronos validation layer with synchronization
validation (needs the Vulkan SDK) and keeps `vulkan-validation.log` in the run folder. The run
fails unless the log shows the layer loaded; the report's `vulkan_validation` counts sync hazards by type.

## Explore a scene

Add `--explore` to walk around one scene yourself instead of measuring it:

```powershell
python scripts/benchmark_gameplay.py --explore --case x64-vklayer --scene crowd128 --runtime <vklayer-package> --resolution 1920x1080 --output .local/out/explore-01
```

The runner stages the same client files, characters, weather, clock and graphics as a benchmark,
opens a focused window and logs in. Leave the keyboard alone until the character enters the world.
The game is then yours until you close it or press Ctrl+C in the terminal.
`--timeout` limits only the login. The staged client is deleted afterwards unless you pass `--keep-client`.

In Say chat, `.photo help` lists the [Photo Mode](../northrend-baseline.md#photo-mode) commands for travel,
weather, time and flight. The scene's characters stay on the scene's own map and return when you travel back to it.

The run ends with the status `EXPLORED` and records no timings. The benchmark add-on is not installed,
so the camera does not move by itself. Options that measure or capture are refused,
as are the stress route and more than one scene.

## Read the results

The add-on waits 20 seconds after entering the world. The fixture arms it
once the client has requested the entire roster. The add-on measures its
`OnUpdate` intervals with `debugprofilestop` through the first frame to reach
ten seconds. The full final interval counts toward the result even if a stall
extends the window. The camera reverses on the first frame to reach five seconds.
The add-on sends its timing batches after the window closes. The runner checks the exact
roster packet hash, phase order, frame count, elapsed time, window focus
samples, client size, and backend evidence before marking the run `PASS`.

- `summary.json` lists each scene and its verdict. A failed scene makes the command exit nonzero.
- `<case>/<scene>/result.json` gives the roster hash, runtime and graphics hashes, observed backend, focus mode, camera route and FPS results. Ratchet and Valgarde report each sweep separately.
- `client-runtime.log` records the verified client executable bitness, observed D3D9, D3D9Ex or Vulkan path, DXVK version, D3D9On12 status, output mode, and Northlight effects. The same data appears under `runtime` in the JSON reports.
- `frame-times.csv` contains the raw add-on update intervals in milliseconds. The client can call the add-on less often than it renders.
- For SDR Vulkan, `game-screenshot.png` shows the game’s own screenshot with the HUD. The staged add-on requests it after timing, and the runner uses Pillow to convert the completed, full-resolution TGA to PNG. The `x64-vklayer` case captures it by default. Pass `--capture-frame` to capture it on `stock-vulkan` or `native-vulkan`.
- The `x64-vklayer` case also requires `world.bmp`, the layer’s world target before bloom and UI. It verifies the completed readback against `northlight.vulkan.log` even with `--no-capture-frame`, which skips the game screenshot. The JSON records each image’s dimensions, hash and central terrain luminance. Those measurements establish that the terrain band contains visible detail. Inspect the images for correct geometry, materials, and HUD placement.
- `vulkan_effect_profile` contains the number of sampled frames and the mean and maximum CPU submission and GPU time for each profiled Northlight pass. Its totals cover these effect scopes.
- `vklayer_pass_gpu` (`x64-vklayer` only) holds the mean GPU ms per injected pass, weighted by world passes, plus the line count and world passes.
- `present-frame-times.csv` and `present_timing` measure complete CPU Present intervals inside the same ten-second span when D3D9 diagnostics report QPC anchors. This evidence is required once the runner observes an anchor, with or without `--render-profile`. Use these results to assess renderer FPS.
- `avg_fps` is the frame or callback count divided by elapsed seconds. `low_0_1_fps` is 1000 divided by the mean duration of the slowest `ceil(frames / 1000)` intervals. `worst_ms` records the longest measured interval.
- `server.log`, the launch profile, and available renderer and driver logs are retained for failed runs too.

The DXVK console result reports `northlight` and `dxvk` even when timing fails.
`northlight=effects-enabled` confirms that Northlight wrapped the D3D9 device
with effects enabled. The benchmark disables the Northlight settings overlay,
so the settings panel shortcut is unavailable in the staged client.

The D3D9 report uses the renderer's quality log, applied settings, and effect
toggles. It reports which effects are enabled for the scene. The Vulkan report
uses in-game pass status after the measurement for contact AO, bloom, haze,
shadow maps, probe GI, weather lens, atmosphere and Tideglass underwater.
The engine log is a fallback for contact AO, haze and bloom. A client that
lacks those controls reports `unavailable`.
`d3d9on12=active` requires a logged GPU transfer through D3D9On12. `loaded`
means the process had the system DLL loaded when sampled after timing.
`unknown` means the runtime evidence was unavailable.

`PASS` qualifies the measurement. Compare repeated measurements on the same
hardware, with the same archives, camera, resolution, graphics and focus mode.
Record differences in HDR and active effects when comparing backends. The
[Northrend baseline and replay harness](northrend-baseline.md) also supports
GPU pass timings, color/depth parity and verification of the sweep angle
and recovery hitches in Ratchet.

Run the fixture and report checks without a client through the source suite.

```powershell
python scripts/run_tests.py --suite source --strict
```
