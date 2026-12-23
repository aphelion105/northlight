# D3D9 probe atlas updates on the stress route

## Rendering contract

The solver still computes every requested probe with the configured GI distance, ray count, motion correction and local visibility. On a normal asynchronous publication the worker compares the final immutable fine and distant banks to the last publication. It takes the prior reference under the publication mutex and scans outside the lock. The snapshot carries only the changed indices, the base serial and flags for key and visibility updates. No prior atlas is pinned by this list.

A slot can affect lighting through its occupancy, validity, grid key, four RGB spherical harmonic coefficients, six pairs of distance moments or a local visibility tile. Float comparisons use their exact representation. A new tile owner triggers the existing visibility comparison. A second comparison against managed texture storage excludes unchanged packed texels from the dirty rectangle. The render thread still computes activation and blend times from the display clock.

A patch requires a matching map and serial from the last successful upload. A skipped publication, a changed bank layout, more than one quarter of either bank changing, allocation failure, missing blend texture or reset uses the full packer. A failed patch invalidates the upload state before retry. Fixed publication mode continues to use the full packer.

## Reproduction

Build the x86 D3D9 proxy with `python scripts/build_renderer.py` from clean `aphelion105/northlight` at `8a360997319877218b7ef6ba2be99a465bff21f6`. The control renderer source ID starts with `0ab9af0a1a6b`. The candidate `a564c29e1b29` includes the [replay pool change](replay-pool-20261213.md) and the probe patch. Keep the two runtime directories separate. The same assets and graphics configuration were used on both sides. Only the proxy DLL differed among hashed x86 inputs. The graphics settings and per-checkpoint roster hashes matched.

Use the [stress route](../stress-route.md) with 128 NPCs, Quality, Tideglass, 1× MSAA, SDR, the Default sky and DXVK 3.2. The 76-unit GI setting produced a 22³ atlas per cascade. Run in ABBA order with the same diagnostic switches throughout.

```text
python scripts/benchmark_gameplay.py --case x86-dxvk --scene stress-route --desktop interactive --resolution 1920x1080 --locale enGB --runtime <runtime> --backend <dxvk-x32-d3d9.dll> --timeout 240 --output <fresh-directory> --stress-require-recovery --render-profile --profile-updates --shader-top 8
```

## Measurements

Use only successful runs with zero foreground samples and all ten recovery checks. For each run, sum `atlasCpuNs` over `WORLD_UPDATE event=window` records and divide by the sum of `uploads`. The route column includes loading and transfers. For gameplay, use only complete 120-frame windows covered by a single ready-to-depart interval. Bound the first frame by the preceding or coincident `STRESS_RENDER` tick and the last frame by the next one, within one eight-frame sampling period. Exclude windows with missing endpoints. The time covers the render thread. Worker comparison, GPU execution and other frame costs are outside this timer. Marked KiB measures enclosing dirty rectangles, not physical bus traffic.

The frame percentiles use the harness's gameplay Present intervals. They include stationary and turning phases. The profiling switches add overhead to both arms. A separate game client was running during all four launches. Its load was uncontrolled and may have influenced the frame times. No renderer builds or test suites ran alongside this timing series.

| Run | Route uploads | Route µs/upload | Gameplay uploads | Gameplay µs/upload | Gameplay KiB/upload | Gameplay ms/frame for uploads | Present p50 / p95 / p99 ms | Over 33.3 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1 | 1,271 | 698.0 | 944 | 635.9 | 2239.8 | 0.0695 | 8.84 / 18.25 / 23.17 | 15 |
| B1 | 1,331 | 279.4 | 924 | 191.2 | 1708.7 | 0.0213 | 8.91 / 18.54 / 23.75 | 13 |
| B2 | 1,297 | 280.1 | 983 | 230.6 | 1902.7 | 0.0252 | 8.63 / 17.68 / 22.49 | 15 |
| A2 | 1,288 | 709.3 | 941 | 640.3 | 2191.5 | 0.0697 | 8.41 / 18.89 / 24.89 | 18 |

All 5,187 uploads had a first lighting use. No update events were dropped. Giving each launch equal weight, gameplay upload time fell from 638.1 to 210.9 µs (3.03×) and marked bytes fell by 18.5%. Including transitions, the upload operation sped up 2.52×. The per-frame saving in complete gameplay windows was 0.046 ms on the render thread.

| Checkpoint | Control µs/upload | Candidate µs/upload | Ratio |
| --- | ---: | ---: | ---: |
| ratchet-sun | 578.5 | 226.4 | 2.56× |
| ratchet-rain | 555.9 | 174.2 | 3.19× |
| ratchet-dive | 545.0 | 167.1 | 3.26× |
| felwood-haze | 575.6 | 189.4 | 3.04× |
| elwynn-dawn | 732.3 | 288.5 | 2.54× |
| stormwind-night | 602.3 | 185.1 | 3.25× |
| searing-gorge-dust | 626.9 | 172.7 | 3.63× |
| valgarde-storm | 674.1 | 181.8 | 3.71× |
| icecrown-snow | 586.1 | 279.4 | 2.10× |
| ratchet-return | 784.2 | 237.2 | 3.31× |

The two paired changes in gameplay Present p95 were +0.29 ms and -1.21 ms. Average p95 was 18.57 ms for the control and 18.11 ms for the candidate. These runs do not establish a gameplay FPS improvement.

## Correctness

The GPU residency test exercises the full packer and patch paths separately. It reads all seven textures through a shader after each of 17 publications and compares 210,052 texels per path with freshly packed references. Cases include a replacement visibility tile, single-channel changes, re-blending, new keys, failed dirty notification, a skipped publication, a dense update, map and device changes, and removal of the distant bank. The worker fixture also checks the exact bit patterns of signed zero and NaN and rejects mismatched map and bank size.

The reference uses independent activation and blend histories with the same input timestamps. The image checks cover the sampled texture data. Live launches have independent animation clocks, so full gameplay frames are not compared bit for bit.

## Integration

After the measured runs, main advanced to `96d16d94` (PR #77, weather camera motion). No source files in `src/gi` or `src/world` changed in that merge. Use renderer source ID `d01bfeeea409` for the integrated builds. Keep the compatibility runs separate from the timing comparison.

For AMD64 use `python scripts/build_renderer.py --x64` and the matching 64-bit DXVK. The x64 D3D9 proxy shares the patch implementation with x86. Repeat `tests/gpu/test_gi_residency_gpu.py` with `--arch x64` and specify the matching backends explicitly. The source-linked library uses `--native-static`. The timings above predate the other backend integrations.

## Shared host integration

The wrapped D3D9, D3D11 and stock Vulkan atlases use one change detector, one slot packer and the same blend and activation rules. D3D11 limits sparse updates to 16 boxes per channel per layer. Vulkan waits for staging completion and preserves the existing image outside the dirty area. An abandoned recording invalidates the base. The source-linked Vulkan renderer has immutable four-plane images. It shares the coefficient packing and compares the CPU texels before replacing radiance. See [host ownership](../architecture.md#probe-uploads-and-draw-reuse).

`test_probe_texture_upload.cpp` compares the two-layer sparse path against an independent packer with padded row pitches. `d3d11_lighting_cases.inl` reads back all six D3D11 textures after each publication. The D3D9 residency test also covers local visibility. These checks do not measure performance on the other backends.
