# Profiling the DX9 proxy

For material instancing, the gameplay benchmark accepts `--profile-mrt-runs` with a `--profile-symbols` DLL and `--render-profile`. Its frame census records indexed draw order, compatibility breaks and replay time. The [Dalaran crowd study](investigations/dx9-mrt-runs-20261202.md) includes the command, both architectures and the GPU image oracle.

## Capture a player log

Enable `Diagnostics=1` and `RenderProfile=1` under `[Quality]` in the active profile. Keep `DiagReplayProbe=0` for the shader and update measurements below. Launch the matching x86 or x64 proxy with its paired `northlight-assets.bin`. These PowerShell variables apply to child processes started from that shell.

```powershell
$env:NORTHLIGHT_PROFILE_UPDATES = '1'
$env:NORTHLIGHT_PROFILE_SHADER_TOP = '16'
```

Record a repeatable scene and close the client normally to flush pending windows. Copy `northlight-renderer.log` before the next launch rotates it. Analyze a focused player session after the first 600 Presents with the following command. Add `--background` to select background windows.

```powershell
python scripts/analyze_scene_profile.py path/to/northlight-renderer.log --minimum-frame 600 > player-profile.json
```

The analyzer checks the 120 raw QPC deltas, window summaries, focus, effects state and device identity. It lists rejected windows and preserves absent observations as JSON null. A Present interval is keyed by its ending renderer frame. The retained slow-frame phase timer spans two completed Presents. Worker events have an independent timestamp. An `observed_interval` reports coincidence on the CPU clock. GPU completion and worker causality require their own evidence. A valid interval stream with a single logged device is required.

## Reproduce a fixture capture

The Northrend harness uses a prepared loopback stage. Supply a fresh output directory under the stage. Its accepted receipt records the binary, assets, configuration, scene and backend. Both profile switches below require the active diagnostics profile. A directory input to the analyzer selects the receipt's accepted windows and checks the renderer log digest.

```powershell
python scripts/run_northrend_baseline.py run --stage $stage --output "$stage/crowd-census" --target world --scene crowd --crowd-size 128 --windows 4 --background --live-dll $dll --live-assets $assets
python scripts/analyze_scene_profile.py "$stage/crowd-census" > crowd-census.json
```

Choose a VS/PS pair from `SCENE_SHADER` on warm renderer frames. Keep all 16 hexadecimal digits of each hash, including leading zeroes. The setting below selects a skinned/native pair seen in Dalaran. Run the same command with a fresh output path. The profiler samples every 127th frame and reserves 256 timestamp spans for the selected pair by default.

```powershell
$env:NORTHLIGHT_PROFILE_SHADER_PAIR = 'ff32338728131932:ac008ac06cd451a9'
```

For a frequent pair, set `NORTHLIGHT_PROFILE_SHADER_SPANS` (or `--shader-spans` in the gameplay benchmark) to a value from 1 to 8,192. For example, 2,048 spans cover a pair seen 1,713 times per sampled frame. Leave `NORTHLIGHT_PROFILE_GAME_SCENE` unset for this run. Check `gpuSpanLimit`, query CPU time and the pair's measured/attempted counts. The separate `GPU frame` timestamps still give elapsed GameScene and total GPU time. For a breakdown of the other draws and stages, make a separate recording with `NORTHLIGHT_PROFILE_GAME_SCENE=1`. Its 8,192 spans are shared across the scene.

The gameplay benchmark also accepts `--render-profile --profile-updates --shader-top 16`, an optional `--shader-pair VS:PS` and `--profile-game-scene` for the DXVK proxy cases. It records the selected options. For quiet foreground comparisons, use a fresh launch with `--present-intervals --desktop foreground`, the same runtime profile, and continuous foreground ownership throughout the add-on measurement. Keep the resolution, HDR mode, backend version, scene roster, camera and effects identical within a comparison.

To log material capture decisions for the selected pair, use a DLL from
`build_renderer.py --profile-symbols` and set
`NORTHLIGHT_PROFILE_SHADER_MATERIAL=1` in the same shell. The gameplay
benchmark accepts the equivalent `--shader-material` with
`--render-profile --shader-pair VS:PS`. The counters follow the existing
frame sampling and leave material output enabled.

`SCENE_SHADER_MATERIAL` records admission, range and normal-map refusals
and the capture route for each matching attempt. `plannedFused` counts plans
before the game draw is submitted. The `fusionDisabled`, `sharedDepth`,
`drawState` and `planFailed` fields identify the first fusion gate reached
by candidates that continued to another route. The `submit*` fields record
fallbacks after a plan was accepted. Use `SCENE_SHADER` for the submitted
route and `targetCalls` for the count of matching game draws.

## Calibrate x64 DXVK timestamps

For an x64 DXVK queue investigation, use a `--profile-symbols` DLL and add `--shader-clock` to a pair-only benchmark. The option samples the targeted pair every 31 frames and records `SCENE_SHADER_CLOCK` every 16 Presents when the Vulkan device offers calibrated GPU and QPC domains. The status row reports availability. Capture each resolution separately with the same fixture and runtime settings.

```powershell
python scripts/analyze_dx9_shader_clock.py path/to/northlight-renderer.log --present-range $firstPresent $lastPresent > shader-clock.json
```

Use the first and last Present IDs from the accepted fixture receipt. The analyzer maps complete physical draw intervals to QPC nanoseconds using two nearby GPU/QPC samples. It rejects inconsistent frequencies, unbracketed ticks and incomplete coverage. Use the reported projection budget when testing intersections with ETW event intervals. The budget describes the observed anchors. Packet intersections describe timing coincidence. Reserve shader or queue attribution for a capture with the draw, engine and workload independently identified.

## Read the evidence

| Question | Measurement |
| --- | --- |
| Which logical draws dominate? | Group `SCENE_SHADER` by original VS, PS, class and route. The top list is bounded to 1–64 output keys and 256 tracked keys per sampled frame. `eligible`, `submitted`, `otherCalls` and `overflowCalls` describe the denominator. The scope is the world material/native draw hook. |
| How much GPU time did one pair use? | Sum the pair's route/class bins for one frame. `SCENE_SHADER_GPU_COVERAGE` records attempted, measured, status and completeness. `material_instrumentation` gives query CPU ms and new query count. Ordinary targeted mode measures the selected native draw scopes. Deferred replay, scene residual and separately timed GPU stages have different scopes. |
| Did new world geometry reach the device? | Follow `MESH_UPDATE` from worker start/ready to begin, stage and commit by build ID and epoch. Retain the committed generation. Stage rows report pages touched/completed/reused, page and material bytes, and device-thread elapsed CPU ns. |
| How long until new GI was consumed? | `gi_first_uses` joins each first-use in a selected window to request, partial/complete worker publication, activation and upload by epoch/request/serial. A request can produce several serials. First-use means the first successful eligible celestial lighting submission, measured on the device thread. |
| What changed during a long frame? | `slow_frames` joins the longest Present intervals and retained slow records to their frame plus two predecessors. `WORLD_UPDATE` reports point-face refresh reasons, changes to fog keys, atlas bytes, update CPU ns, dropped records and skipped world calls. Counters can overlap. A 120-frame update window intersecting a Present selection can include frames outside it. |

For volumetric fog, the sampled `GPU profile` line splits `FogMarch` into
`FogAtlasInject`, `FogAtlasTemporal`, `FogAtlasPrefix1` through `FogAtlasPrefix6`,
and `FogAtlasResolve`. A reused atlas emits only the boundary intervals. A
temporal interval can contain only setup when the history weight is zero.
The timestamps include any GPU waits between boundaries.

For a cold entry and two warm mesh publications, run the private solo fixture with `--target world --scene solo --mesh-travel --windows 0` and the candidate DLL/assets. The camera moves 96 yards from the settled spawn and returns. Each leg requires a fixture acknowledgement, a camera near the expected stop and a new worker-start/commit pair since the move. The receipt contains both stops. A `--camera-turn` smoke checks a heading change. The `--scene interior` fixture checks multiple point-shadow publications.

Use `python scripts/analyze_scene_profile.py "$stage/mesh-travel" --mesh-updates` to report whole-log builds, stage totals, per-frame costs, drops and both stop receipts. This mode also accepts raw player logs and preserves builds that ended before publication.

To check texture reuse independently of camera movement, run the GPU readback with a D3D9 backend of the indicated architecture. The stand publishes 900 material slots, changes one alpha texel in the next generation, verifies GPU texture identity and reads back the pixels before and after a device Reset. It exercises resident and file-backed staging. The x86 stand also constrains available virtual address space to 512–528 MiB.

```powershell
python tests/validate_world_cold_upload_gpu.py --arch x86 --storage texture-aliases --backend $dxvk32
python tests/validate_world_cold_upload_gpu.py --arch x64 --storage texture-aliases --backend $dxvk64
```

## Measure changes to GI atlas channels

Set both `NORTHLIGHT_PROFILE_UPDATES=1` and `NORTHLIGHT_PROFILE_GI_CHANNELS=1` before launching a diagnostic session. The analyzer returns `gi_atlas_channels` for the selected Present windows and `gi_atlas_channel_totals` for complete and partial publications. Join a channel row to its successful `GI_UPDATE event=upload` by device, epoch, request ID and serial. The seven resources are current red, green and blue SH, moments/validity/blend start, grid keys/activation time, previous SH, and local visibility.

`writtenBytes` counts the marked area of each managed texture in bytes. `fineChangedTexelBytes` and `coarseChangedTexelBytes` count whole texels whose packed contents differ from the previous observed publication. The analyzer reports null for a first observation or failed read. A comparable zero means every texel in that cascade matched. An equal replacement visibility tile can therefore have zero changed bytes even when its source allocation changed. The profile reads managed resources after upload and holds a copy of their logical rows. Disable `NORTHLIGHT_PROFILE_GI_CHANNELS` for device-thread and first-use timings. Driver transfer volume is a separate measurement.

Run `python tests/gpu/test_gi_residency_gpu.py --arch x64` or `--arch x86` for the device sampling comparison. `--backend-root` selects the directory with the matching dxvk and dxvk2 binaries. Each run also checks the native D3D9 runtime.

Remove the profiling environment variables when returning to ordinary play. Use separate processes for foreground performance comparisons and diagnostic captures.

## Dalaran crowd128 material and submission measurements

The x64 DXVK proxy can retain the M2 pixel constant bank and changed stage-14 sampler settings between compatible draws. Enable the experiment with `--m2-material-runs` in the gameplay benchmark. A profiling build on stock x86 samples normal-map rejection cost and records whether the draw has a geometry or pose handoff. The x86 probe leaves draw admission unchanged.

- [Material state ownership, release timings and GPU readback](dx9-crowd128-material-ownership-20261202.md)
- [Viewport and material submission experiments](dx9-crowd128-material-experiments-20261202.md)
- [Physical draw timing and engine phases](investigations/dx9-crowd-phases-20261202.md)
- [Draw-order census and shader pairs](investigations/dx9-mrt-runs-20261202.md)
- [Idle-host comparison checklist](dx9-crowd128-idle-checklist.md)
- [Measurement data](investigations/evidence/dx9-crowd128-20261202)
