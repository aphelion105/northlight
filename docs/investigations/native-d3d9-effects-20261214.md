# Which effects actually ran at 4K?

The x86 stress route confirmed Tideglass surface shading at Ratchet and Felwood, scenery draws for reflections and an underwater view during the dive. It also exposed a limit. Once the 32-bit client ran low on address space in Elwynn, Northlight suspended Tideglass. The add-on’s water effects stayed suspended through the return to Ratchet.

The [earlier measurements](native-d3d9-4k-20261214.md) describe the December 14 build at `7f4a5d5e`. Rechecking that build with the water log exposed four unavailable shader programs in a run that averaged 182.64 gameplay FPS. Its last periodic summary reported 396 slime composites, zero water composites and zero underwater views. The original **179.91 FPS** average also came from runs with those shader failures. It cannot establish the speed of the corrected water path.

## Test conditions

The client ran at 3840 × 2160, Quality, SDR, 1× sampling on a Ryzen 9 9950X3D and a GeForce RTX 4090. The uncapped x86 client used system D3D9, INTZ, two frames ahead and no frame skipping. Scored runs used the background window, 128 NPCs per stop and no RenderProfile. The [stress route](../stress-route.md) records renderer Present intervals within the ten gameplay windows. It divides their frame count by their combined elapsed time. The route including transfers uses a separate interval.

```powershell
python scripts/benchmark_gameplay.py --case x86-native --scene stress-route --desktop interactive --resolution 3840x2160 --timeout 265 --client "<enGB-client>" --runtime "<x86-payload>" --output "<new-output>" --stress-require-recovery
```

Graphics and crowd roster SHA-256 prefixes were `bfad74700766` and `86e6f0af8056`. The client reported a far plane near 800 yards on this route. The existing 32-bit memory policy and its recovery thresholds stayed in place.

## How fast was the corrected route?

The first three runs averaged **166.80 gameplay FPS** over 47,560 frames. Including the manifest rebuild, the four runs averaged **164.34 FPS** over 62,480 frames. No scored run reached 240 FPS. The Tideglass logs showed no unavailable shaders or failed reflection scenes in these runs.

| Run | Gameplay frames | Gameplay FPS | FPS with transfers | p95 | p99 | Over 33 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 16,070 | 169.07 | 141.28 | 12.11 ms | 20.16 ms | 46 |
| 2 | 16,542 | 174.03 | 145.55 | 11.64 ms | 18.60 ms | 38 |
| 3 | 14,948 | 157.30 | 132.28 | 12.83 ms | 20.92 ms | 42 |
| 4 | 14,920 | 156.96 | 131.38 | 13.28 ms | 21.31 ms | 51 |

The first three runs used native x86 renderer `eed98a14dd76` and Tideglass `807a4ed95b12` (DLL SHA-256 prefixes). The asset bundle was `82016bed96cf`. We excluded runs with RenderProfile or foreground focus. The 4K measurements include cold arrivals. Individual scenes in those runs varied from 71 to 370 FPS. Run 4 used the updated Tideglass manifest and renderer `3917fcf12bc1`. Both renderers have identical x86 code sections (SHA-256 prefix `cb01bbddc234`).

## Windows download

The **Windows ZIP** delivered **155.63 gameplay FPS** in a separate run, or **129.58 FPS** including travel and loading. The package came from [`fb9851da`](https://github.com/aphelion105/northlight/commit/fb9851daadfd342ce0b785ef808c3a9e6021b6e9). Its renderer (`9dd5eb38caaa`) has the same code section as runs 1–4. The other seven runtime inputs, including the water DLL and the shaders in the asset bundle, matched run 4 byte for byte.

We measured 14,793 gameplay frames, with a 95th percentile of 13.15 ms and a 99th percentile of 24.43 ms. Of 1,849 sampled world composites, 381 confirmed surface shading, 195 confirmed an underwater draw and 540 reported reflection geometry. These counts can overlap. Combining all five runs, including the download, gives 162.60 gameplay FPS over 77,273 frames.

In Elwynn, Tideglass shaded the first 21 of 82 samples before the guard suspended it. The largest free range was 80 MiB when the guard entered. This trim queued 49.2 MiB. A geometry upload retried once and the first positive directional shadow sample came 2.81 seconds after the ready signal. The water log listed no unavailable programs or failed reflection scenes. The game used system D3D9 throughout. The per-stop totals use the benchmark’s clock alignment at the start and end of each gameplay window.

### Windows ZIP by stop

The counts below refer to the packaged run. **Point** counts local shadow data, **Forever** counts volumetric fog and **Guard** counts samples with reduced memory limits. The rain lens drew in all 161 rainy Ratchet samples. The test did not confirm snow, sand or frost on the lens.

| Stop | FPS | Samples | GI | Sun or moon | Actors | Point | Forever | Water | Underwater | Reflection | Guard |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ratchet-sun | 80.7 | 96 | 96 | 96 | 96 | 96 | 96 | 86 | 0 | 86 | 0 |
| ratchet-rain | 136.3 | 161 | 161 | 161 | 161 | 106 | 161 | 161 | 0 | 161 | 0 |
| ratchet-dive | 164.0 | 195 | 195 | 195 | 195 | 0 | 195 | 0 | 195 | 195 | 0 |
| felwood-haze | 155.6 | 185 | 185 | 185 | 185 | 0 | 185 | 113 | 0 | 98 | 0 |
| elwynn-dawn | 68.8 | 82 | 66 | 57 | 57 | 57 | 82 | 21 | 0 | 0 | 61 |
| stormwind-night | 156.3 | 186 | 161 | 157 | 157 | 158 | 186 | 0 | 0 | 0 | 186 |
| searing-gorge-dust | 255.9 | 304 | 304 | 304 | 304 | 0 | 304 | 0 | 0 | 0 | 304 |
| valgarde-storm | 110.2 | 131 | 126 | 124 | 124 | 124 | 131 | 0 | 0 | 0 | 131 |
| icecrown-snow | 336.5 | 399 | 399 | 399 | 399 | 0 | 0 | 0 | 0 | 0 | 399 |
| ratchet-return | 92.2 | 110 | 106 | 103 | 103 | 103 | 110 | 0 | 0 | 0 | 110 |

## Pre-release run 1 by stop

These are the observations for the first pre-release run. Each effect column counts positive observations among 2,012 sampled world composites. The stress logger checks every eighth frame from each stop's ready signal until departure. It checks which inputs the world composite used and which liquid passes reported a draw. It cannot certify every pixel or every intervening frame.

| Stop | FPS | Samples | GI | Sun or moon | Actors | Point | Forever | Water | Underwater | Reflection | Guard |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ratchet-sun | 88.7 | 105 | 105 | 105 | 105 | 105 | 105 | 94 | 0 | 94 | 0 |
| ratchet-rain | 161.8 | 192 | 192 | 192 | 192 | 127 | 192 | 192 | 0 | 192 | 0 |
| ratchet-dive | 199.5 | 238 | 238 | 238 | 238 | 0 | 238 | 0 | 238 | 238 | 0 |
| felwood-haze | 167.4 | 199 | 199 | 199 | 199 | 0 | 199 | 122 | 0 | 109 | 0 |
| elwynn-dawn | 77.7 | 93 | 87 | 85 | 85 | 85 | 93 | 0 | 0 | 0 | 93 |
| stormwind-night | 170.6 | 203 | 189 | 186 | 186 | 186 | 203 | 0 | 0 | 0 | 203 |
| searing-gorge-dust | 259.8 | 309 | 309 | 309 | 309 | 0 | 309 | 0 | 0 | 0 | 309 |
| valgarde-storm | 111.4 | 133 | 133 | 130 | 130 | 131 | 133 | 0 | 0 | 0 | 133 |
| icecrown-snow | 354.7 | 421 | 421 | 421 | 421 | 0 | 0 | 0 | 0 | 0 | 421 |
| ratchet-return | 99.5 | 119 | 119 | 119 | 119 | 119 | 119 | 0 | 0 | 0 | 119 |

* Ambient occlusion and materials were active in all 2,012 samples. Probe lighting (GI), directional shadows and actor shadows appeared at all ten stops. They needed time to recover after transfers. The first directional shadow observation came 0.93 seconds after arrival at the Elwynn measurement position.
* **Point** counts frames with local shadow data. **Forever** counts the volumetric fog path. They appeared at 6 and 9 stops respectively. The rain lens drew in all 192 rainy Ratchet samples. There was no positive lens draw for snow, frost or sand. The game can still draw precipitation.
* **Water** counts shaded surfaces. **Reflection** means scenery geometry reached a reflection pass. It can run during a dive. The **Guard** column tracks reduced memory limits. The game still supplied a liquid mask in later scenes, but there was no active Tideglass surface there. Geometry counters recorded no dropped replay packets or denied growth between the first and last samples of each stop.

## What happened on the way to Elwynn in the pre-release runs?

On a continent change the native x86 renderer can retire the old terrain and replay caches at the frame boundary. It retains reusable render targets. This brings work forward before the memory guard has to respond. It does not change the thresholds.

Two control runs kept the old cache lifetime with the same water DLL, assets and graphics configuration. They averaged 160.95 and 157.18 gameplay FPS. Runs 1 and 2 preceded the controls, and run 3 followed them. The first four stops slowed down across the series, before the first continent change. In one control, water stayed active for the first 17 Elwynn samples before the guard stepped in. Those differences prevent attributing the full FPS gap to cache retirement.

| Elwynn transition | Committed memory peak¹ | Queued by first guard trim² | First directional shadow sample |
| --- | ---: | ---: | ---: |
| Control 1 | 3,065 MiB | 174.2 MiB | 1.16 s |
| Control 2 | 3,162 MiB | 178.3 MiB | 3.52 s |
| Run 1 | 2,995 MiB | 19.5 MiB | 0.93 s |
| Run 2 | 3,007 MiB | 18.5 MiB | 0.97 s |
| Run 3 | 2,958 MiB | 19.0 MiB | 1.17 s |
| Run 4 | 2,968 MiB | 18.9 MiB | 1.21 s |

¹ Sampled private commit from transfer until one second after the ready signal. The second control briefly had only 39 MiB in its largest free address range and retried geometry uploads.

² Bytes scheduled for retirement during the trim. Some caches have already been released or queued earlier in the candidate. These counts describe the backlog the guard encountered. Total memory savings can differ.

When a geometry allocation cannot fit in aggregate free space, the renderer also avoids an expensive walk of every virtual memory region. Growth still requires a fresh contiguous region check. Draws backed by live game buffers or an uploaded mesh can survive a rejected upload without allocating more space.

## What got faster

The figures below measure individual operations on system D3D9. CPU work overlaps GPU execution. Adding these savings together would overstate the change to a full frame.

| Operation | Reference | Candidate | Image or work check |
| --- | ---: | ---: | --- |
| 64 alpha-blended interface draws | 28.66 µs | 5.95 µs | Identical RGBA. The median sample saved 102 lock and unlock pairs at nine stops and 98 at Icecrown. |
| Large rain packets | 4.35 ns per record | 2.25 ns per record | Identical ordering and lifetime decisions in randomized x86 comparisons. |
| Material composition, 4K SDR | 0.195 ms | 0.130 ms | 588 comparisons across four variants, including odd dimensions and 4K, found no changed bytes. |
| World composition with fog, 4K SDR | 0.317 ms | 0.296 ms | 132 comparisons of the two depth reuse variants matched the original images. |
| Temporal lighting, mixed 4K fixture | 0.423 ms | 0.340 ms | All 13 shader sequences and 249 native renderer images matched. Uniform lighting showed little change. |

Adjacent model draws can also keep an identical private shader pair bound. In the profiled sunny Ratchet scene, a median of 627 such matches per sampled frame avoided four setter calls per match. A change of shader or a call that needs the game bindings restores the original pair.

## What the tests can rule out

* A water mask alone can be present without surface shading. The final Tideglass draw can be anti-aliasing alone. The table uses separate draw observations for the surface, the underwater view and reflection geometry.
* The four standard water programs now use 2,427–3,688 SM3 slots on the tested device, which has a 4,096-slot limit. Optional configurations using the standalone underwater fallback or surface detail moments still exceed that limit. The underwater path samples the existing full-precision noise lattice and keeps the original foam calculation. The D3D11 test measured 491 foam pixels and zero changed foreground pixels in both water and slime.
* With a missing decorative texture in the local Elwynn archive chain, the standalone x86 importer retained 42 terrain tiles, 374 models and 880 textures. It recorded the unavailable material and omitted the affected optional object. A forced missing terrain texture rejected the entire import.
* Forcing the shadow transition test to use system D3D9 produced 48 failures in its production ULP envelope. Its scalar reference reported a maximum error of 0.00000012 and the production FP16 endpoints matched. A clean checkout of `7320ff5c` produced an identical failure log. The default DXVK control passed. The limits and production transition shaders remain unchanged.
