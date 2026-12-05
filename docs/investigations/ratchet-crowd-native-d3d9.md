# Ratchet Photo Mode on classic Direct3D 9

The scene contains 128 actors and 16 outfits. Each process verified the roster and 128 character-name responses. The camera held for four seconds, turned left for 4.5 seconds and reversed for 4.5 seconds. The usual warmup was 20 seconds. The test used a GeForce RTX 4090, Ryzen 9 9950X3D, Windows, 2560 × 1440 at one sample, unlimited background FPS and `gxFixLag=0`. Northlight used HDR10 except in the two Fast SDR rows. The reference client used the same game assets with the renderer DLL removed and system D3D9 in SDR.

## Camera results

Values are left / right. FPS uses the reciprocal of the mean interval. The 95th percentile uses the raw intervals. Northlight collects intervals at Present on the renderer thread. The stock reference uses PresentMon, checked against independently collected successful Windows D3D9 Present calls on the same swap chain. The game can update its UI less often than it presents frames. These are application submission rates.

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

## Crowd configuration

Set these values in `[Quality]` in `northlight-quality.ini`, then restart the client. The x86 and x64 renderers accept the same settings.

```ini
[Quality]
Preset=Performance
ActorShadows=0
StreamFrameSkip=0
ShadowProvider=0
```

This configuration uses the game’s directional shadows and keeps contact AO, weather, local lighting and GI. The Performance preset uses fewer GI rays and bounces and disables automatic bump and parallax, dynamic GI probes, grass shadows, equipment lighting, volumetric fog clouds and soft shadows. Turning actor shadows off also removes renderer shadows from moving objects such as ships.

For classic D3D9, set `Backend=native` and `NativeHDROn12=0` in the `[Renderer]` section of `northlight-renderer.ini`. The HDR10 profile uses `ExperimentalHDR=1` and `HDRColorSpace=1`. The SDR profile uses `ExperimentalHDR=0`. Both installed profiles use the same Performance settings above.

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
