# Ratchet Photo Mode on classic Direct3D 9

The scene contains 128 actors and 16 outfits. Each process verified the roster and 128 character-name responses. The camera held for four seconds, turned left for 4.5 seconds and reversed for 4.5 seconds. The usual warmup was 20 seconds. The test used a GeForce RTX 4090, Ryzen 9 9950X3D, Windows, 2560 × 1440 at one sample, unlimited background FPS and `gxFixLag=0`. Northlight used HDR10 except in the two Fast SDR rows. The reference client used the same game assets with the renderer DLL removed and system D3D9 in SDR.

## x86 camera pacing on 8 December 2026

The three baseline runs used the published Windows x86 0.4.1 assets from
commit `8a097737`. The two candidate runs used the same game executable, assets
and 128-NPC roster on system D3D9. The final baseline followed the candidate
runs. All five used 2560 × 1440, HDR10, one sample,
full Quality, `StreamFrameSkip=0`, a visible background window with unlimited
FPS and the 96 MiB L3 CPU group on the Ryzen 9 9950X3D. A 20-second warmup
preceded the four-second hold and two opposite 4.5-second turns. The RTX 4090
used classic D3D9 and the HDR10 CPU transfer. Profiling ran separately.

| Metric | Baseline left | Updated left | Baseline right | Updated right |
| --- | ---: | ---: | ---: | ---: |
| Mean FPS, median across runs | 49.4 | 50.8 | 51.6 | 52.1 |
| p95 frame interval, median across runs, ms | 25.6 | 24.4 | 23.4 | 21.8 |
| Longest frame across runs, ms | 68.9 | 65.1 | 78.3 | 42.5 |
| Frames above 33.3 ms, mean count per run | 3.7 | 3.0 | 3.0 | 3.0 |

In the baseline profile, scene submission occupied 51–53 ms on the two
slowest turning frames and the combined material and normal path wrote roughly 1,000
model draws per frame. The enclosing material draw now restores the game
vertex and pixel shaders directly after successful nested normal submission.
A partial bind still restores the material pair before retrying the draw.

One separate SDR control loaded only system D3D9. PresentMon and the Windows
D3D9 Present trace agreed on an 83.6 ms frame at the start of the first turn.
The Northlight build still showed a first-turn hitch. Two left-turn frames per
run exceeded 50 ms on both builds.

## Full Quality with an active display on 6 December 2026

All four clients entered Ratchet with 128 distinct characters and requested all 128 names. The loopback server now sends the roster once on entering the world. The effective Quality settings and shader bundle matched on both architectures. Moving caster shadows, model materials, GI and fog were enabled. The native runs used classic system D3D9 with HDR10. DXVK 3.2 used the current fresh-install window colour setting.

The runs used 2560 × 1440 at one sample on a GeForce RTX 4090 and Ryzen 9 9950X3D. The four timed runs used the renderer in commit a7a1840a, including main through 9ade1d90. The subsequent map-marker change was checked in separate image runs. Each client used the 96 MiB L3 CPU group, a visible background window with unlimited FPS, and StreamFrameSkip=0. Following a 20-second warmup and a four-second idle interval, the camera turned left for 4.5 seconds and right for 4.5 seconds. The table uses one clean run per row. The renderer Present intervals and the game frame counter agreed within 6% on each turn. The image and profiling runs were separate.

| Renderer | Left FPS | Left mean (ms) | Left p95 (ms) | Right FPS | Right mean (ms) | Right p95 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Native D3D9 x86 | 51.1 | 19.6 | 26.2 | 53.1 | 18.8 | 21.8 |
| DXVK 3.2 x86 | 68.6 | 14.6 | 18.2 | 68.3 | 14.6 | 18.5 |
| Native D3D9 x64 | 41.5 | 24.1 | 38.7 | 52.6 | 19.0 | 22.6 |
| DXVK 3.2 x64 | 67.6 | 14.8 | 17.6 | 69.3 | 14.4 | 16.6 |

Before the fix, the native HDR path left the background visible through the minimap on x86 and x64. Four fixed-function draws used the terrain texture and a second texture for the alpha mask. Each returned success on native D3D9 while leaving the inspected map pixels unchanged. The compatibility pass restores the original texturing, alpha test and HDR transfer, and limits clear and composite work to the game viewport. On the release-based corrected builds, the mean absolute difference from DXVK over 21,600 minimap pixels fell from 98.71 to 0.28 on x86 and from 104.41 to 0.28 on x64 in a common 8-bit preview. The same terrain correction was captured during camera motion. Actor animation and the precise camera angle vary between launches.

The original client displays a second marker near the upper-right edge of the map on both backends. On native D3D9, a single-texture draw for this marker produced no visible colour with the generic HDR shader. A single-pass PS 2.0 transfer restores its diffuse colour, UVs and alpha mask. On x64, the mean absolute RGB difference from DXVK over the 32 × 32 marker region fell from 23.82 to 0.13 on the same 8-bit scale. These marker captures were separate from the timed runs.

In a separate release profile, active scene submission accounted for a median 69% of seven logged slow frames on the first x64 turn and 74% of nine on x86. Native HDR also incurred a GPU readback and upload to the presentation surface. Direct command submission, increasing the command queue to three frames and changing material capture reuse did not consistently improve the two turns. These timing comparisons retain the full Quality preset.

## Windows release verification

The Windows x86 and x64 installer DLLs match the binaries staged for the Ratchet fixture. Both verify the same shader and resource bundle (SHA-256 `9186236f9b31d98ad277db88ebe6f8324f2fa1289998ff8b92e4ea3541b24dbb`). Each architecture's production settings parser compared all 138 effective Photo Mode settings against Quality with `StreamFrameSkip=0`. Both accepted the released profile and rejected the earlier profile with reduced effects.

| Installed backend | x86 factory and assets | x64 factory and assets | Displayless release run |
| --- | --- | --- | --- |
| System D3D9 | Passed | Passed | No camera markers on either architecture |
| Packaged DXVK 3.2 | Passed | Passed | No camera markers on either architecture |
| Packaged DXVK 2.7.1 | Passed | Passed | Factory check only |

Each factory check verified the loaded DLL path and backend rule with zero fallback. The proxy loaded a valid resource bundle and identified both a missing file and a corrupt file. The device test also attempted to create a hardware device on system D3D9 and DXVK 3.2. Windows reported zero active display paths. The x64 device returned `0x8876086c` and the x86 proxy reported missing depth, shader and render-target capabilities. All four game clients loaded the resources, but none reached player spawn. These runs yielded no Present-buffer images or frame times.

The CPU fixtures also exercised HDR scene/UI ownership, the weather shadow constants and material capture targets. The material device mock covered 72 combinations of write masks, viewport, draw submission and injected failures at each of two compiler optimization levels.

Earlier 128-NPC runs recorded GI, shadows and fog enabled, fused model-material draws and HDR10 on native D3D9 and DXVK 3.2 on both architectures. Those runs used `StreamFrameSkip=1`. The active-display results above cover the every-frame profile, including the remaining native frame-time gap. The historical results below used the indicated settings.

## Camera results

Values are left / right. FPS uses the reciprocal of the mean interval. The 95th percentile uses the raw intervals. Northlight collects intervals at Present on the renderer thread. The stock reference uses PresentMon, checked against independently collected successful Windows D3D9 Present calls on the same swap chain. The game can update its UI less often than it presents frames. These are application submission rates. The full Quality CPU-placement rows used `StreamFrameSkip=1` on both backends and architectures. The internal Photo Mode profile uses `StreamFrameSkip=0`.

| Setting | x64 FPS | x64 p95, ms | x86 FPS | x86 p95, ms |
|---|---:|---:|---:|---:|
| Fast HDR10, native | 105.9 / 109.3 | 11.4 / 10.6 | 84.7 / 88.8 | 15.6 / 13.9 |
| Fast HDR10, matched DXVK 3.2 | 125.8 / 127.3 | 9.2 / 9.1 | 83.5 / 84.6 | 13.2 / 13.9 |
| Fast SDR, native | 137.1 / 142.5 | 8.9 / 8.0 | 86.9 / 87.8 | 14.0 / 13.9 |
| Fast SDR, matched DXVK 3.2 | 142.1 / 141.9 | 8.2 / 8.3 | 86.6 / 85.0 | 12.5 / 13.9 |
| Quality, native with large-cache launcher | 44.3 / 53.2 | 40.2 / 22.7 | 51.1 / 52.6 | 24.4 / 22.1 |
| Quality, DXVK 3.2 on the larger L3 | 78.1 / 79.4 | 15.6 / 14.6 | 67.8 / 69.6 | 19.5 / 17.5 |
| System D3D9, no renderer | 156.8 / 152.9 | 7.4 / 7.6 | 81.3 / 83.4 | 14.4 / 13.6 |
| Quality, native | 38.8 / 48.2 | 40.9 / 26.0 | 43.5 / 45.9 | 30.9 / 27.3 |
| Quality, DXVK 3.2 | 62.4 / 61.5 | 18.9 / 19.4 | 59.5 / 57.3 | 21.4 / 22.8 |
| Performance with static shadows, native | 75.6 / 90.5 | 25.0 / 13.5 | 69.4 / 81.9 | 30.0 / 16.7 |
| Performance with static shadows, DXVK 3.2 | 129.6 / 128.3 | 10.1 / 9.9 | 81.0 / 86.4 | 16.2 / 14.2 |
| Installed Fast HDR10 validation, native | 106.6 / 112.3 | 11.7 / 10.6 | 84.7 / 89.7 | 15.6 / 13.6 |

## Photo Mode configuration

The [internal profile](../../renderer/windows-package/profiles/ratchet-quality-environment/northlight-quality.ini) uses the full Quality preset and renders every frame on x86 and x64. To keep custom graphics settings, the optional CPU launcher can also run the existing profile unchanged.

### Reduced-quality benchmark controls

The historical Fast rows used the following settings to isolate the cost of shadows and materials.

```ini
[Quality]
Preset=Performance
ActorShadows=0
StreamFrameSkip=0
ShadowProvider=0
```

This configuration uses the game’s directional shadows and keeps contact AO, weather, local lighting and GI. The Performance preset uses fewer GI rays and bounces and disables automatic bump and parallax, dynamic GI probes, grass shadows, equipment lighting, volumetric fog clouds and soft shadows. Turning actor shadows off also removes renderer shadows from moving objects such as ships.

For classic D3D9, set `Backend=native` and `NativeHDROn12=0` in the `[Renderer]` section of `northlight-renderer.ini`. The HDR10 profile uses `ExperimentalHDR=1` and `HDRColorSpace=1`. The SDR profile uses `ExperimentalHDR=0`. Both historical Fast runs used the Performance settings above.

## First-turn stalls

On x64, after nine extra seconds stationary, the first turn delivered 38.7 FPS with a 42.7 ms p95. Spending the same nine seconds looking left and right first gave 48.0 FPS with a 24.3 ms p95. At 1280 × 720, the first turn delivered 42.8 FPS and a 39.2 ms p95.

On x86, after nine extra seconds stationary, the first turn delivered 41.8 FPS with a 33.4 ms p95. Spending the same nine seconds looking left and right first gave 46.8 FPS with a 28.6 ms p95. At 1280 × 720, the first turn delivered 46.2 FPS and a 26.4 ms p95.

An earlier instrumented x64 run counted 764 driver buffer creations taking 184 ms in the first sweep and 256 taking 5.5 ms on the reverse sweep. Current single-feature tests implicated moving-caster replay and per-model material capture. The experimental shader-binding optimization passed image and state tests on both backends and architectures, then regressed frame times in the live comparison. The measured DLLs use renderer source ID `3ab013c188f08e87b7d6aaec042e598cc4020f825b794b71c133935e0428bd7b`.

## First camera movement in Fast SDR

The x64 profile ran at 3.21× / 2.77× native Quality SDR FPS on the left / right turns. The x86 profile ran at 1.85× / 1.68×. Full Quality and Fast used the same output format, resolution and actor roster. The Fast result includes its selected CPU placement.

On a fresh world entry the installed SDR profiles each recorded one frame over 50 ms on the first turn and none on the return. Windows PresentMon measured 69 ms on x64 and 95 ms on x86 at the start of camera motion. The SDR client without Northlight recorded 41 ms on x64 and 67 ms on x86 with the same CPU placement.

Four additional client runs compared nine extra seconds of idle time with a nine-second sweep of the same view. The camera then stayed still for four seconds before the scored left turn. Each condition ran once per architecture.

| Architecture | Earlier activity | Left FPS | Left p95, ms | Left maximum, ms | Right FPS | Right maximum, ms |
|---|---|---:|---:|---:|---:|---:|
| x64 | Stationary | 135.3 | 9.7 | 29.6 | 136.4 | 13.9 |
| x64 | Previous camera sweep | 132.7 | 9.2 | 27.5 | 135.3 | 32.1 |
| x86 | Stationary | 79.8 | 15.5 | 104.7 | 89.2 | 22.6 |
| x86 | Previous camera sweep | 86.1 | 13.2 | 16.2 | 89.9 | 15.2 |

Windows recorded a 93 ms x64 frame and a 103 ms x86 frame during the earlier sweep. Prewarming moved that work into the rehearsal. The installed launchers leave control of the camera to the player.

## CPU placement on Windows

On the tested 9950X3D, Windows reported two L3 caches of 96 MiB and 32 MiB, each shared by 16 logical processors. Restricting this client to the larger cache improved the full Quality camera test. Limiting the client to the 32 MiB cache produced little benefit. The x64 game reset an affinity applied before its normal startup. The opt-in launcher starts the child in a Windows job with an affinity limit, which remains in effect after the launcher exits. This also applies to the client’s child processes.

Build the optional helper with `python scripts/build_photo_cache_launcher.py`. Copy the executable for the selected architecture from the `photo-cache-launcher` output folder next to the game. Start the existing Photo Mode server, then run `northlight-photo-launch.exe WowClient64.exe` or `northlight-photo-launch.exe Wow.exe`. A zero cache mask in its output means Windows retained the inherited placement. The helper leaves restricted processes, symmetric layouts and multi-group machines under their existing scheduler settings.

## Matched-backend criterion

The working threshold is an absolute difference of at most 10% in both FPS and p95 on both turns. Each reference used the same graphics settings and processor placement as the selected native profile.

| Output | Arch | CPU placement | Largest FPS difference | Largest p95 difference | Within threshold |
|---|---|---|---:|---:|---|
| HDR10 | x64 | Windows default | 15.9% | 23.7% | No |
| HDR10 | x86 | 96 MiB L3 | 5.0% | 18.0% | No |
| SDR | x64 | 96 MiB L3 | 3.5% | 8.5% | Yes |
| SDR | x86 | 96 MiB L3 | 3.2% | 11.9% | No |

On x86, both color modes also support default Windows CPU placement. In one native/DXVK pair per mode, the default placement met the 10% criterion on both turns. Selecting the larger L3 produced higher absolute native FPS in this scene.

On x64, the SDR client without Northlight delivered 156.8 / 152.9 FPS with Windows default placement and 207.1 / 210.6 FPS on the larger L3.

On x86, the SDR client without Northlight delivered 81.3 / 83.4 FPS with Windows default placement and 96.2 / 98.2 FPS on the larger L3.

## HDR10 transfer on the tested driver

Classic D3D9 logged a direct CPU lock of the final 10-bit surface before its D3D11 upload. A device probe tried sharing HDR10, FP16 and BGRA textures with D3D11. The classic device returned D3DERR_INVALIDCALL for shared texture creation in all three formats on x64 and x86. D3D9Ex shared all three successfully, but rejected the managed texture allocation used by the classic game. Switching the factory alone would break that resource contract.

## Quality environment profile in the 128-character crowd

This historical experiment changed the rendered effects to measure their cost. The released Photo Mode configuration uses full Quality.

| Setting | x64 FPS | x64 p95, ms | x86 FPS | x86 p95, ms |
|---|---:|---:|---:|---:|
| Quality, native HDR10 | 42.0 / 53.8 | 42.2 / 22.7 | 51.7 / 50.6 | 24.6 / 22.7 |
| Quality with game directional shadows and moving casters disabled, native HDR10 | 64.8 / 69.4 | 21.4 / 17.8 | 52.3 / 55.5 | 23.9 / 20.4 |
| Same settings, DXVK HDR10 | 93.4 / 94.7 | 12.8 / 12.2 | 72.6 / 73.9 | 17.4 / 17.6 |
| Quality environment with game character materials and shadows, native HDR10 | 85.3 / 89.7 | 15.3 / 13.2 | 72.5 / 76.6 | 17.1 / 15.7 |
| Same environment settings, DXVK HDR10 | 123.5 / 123.9 | 9.7 / 9.7 | 82.3 / 81.9 | 14.0 / 14.7 |

Values are left / right at 2560 × 1440 and HDR10. All five configurations used the large-cache launcher. Each new native configuration pools two timed runs per architecture. The full Quality controls and DXVK comparisons each used one run per architecture. Both architectures retain Quality GI, contact AO, terrain materials, fog and local lighting.

The environment profile selects `Preset=Quality`, `ShadowProvider=0`, `ActorShadows=0`, `StreamFrameSkip=0` and `AutoBumpModels=0`. The game supplies directional shadows and character materials. Northlight moving-caster shadows, including the dependent grass shadows, are disabled. Leaving `AutoBumpModels=1` keeps the enhanced character materials and gives the second row. Compared with full Quality under the same launcher, the environment profile ran at 2.03× / 1.67× the frame rate on x64 and 1.40× / 1.51× on x86.

In both native runs, the start of camera motion produced a visible hitch. PresentMon recorded a 72–79 ms interval on x64 and a 98–123 ms interval on x86 within the first 147 ms of the camera command.
