# D3D9 model capture on the stress route

For the current main comparison see [PR #78 integration](#integration-with-the-shared-effect-helpers).

## Changes

Material, normal and shadow passes can already share one immutable mesh within
a serialized draw. The consumer now checks the most recently touched live
cache entry before searching the identity table. It still validates the draw,
declaration and tracking domain. A cache miss or eviction uses the existing
lookup and capture rules.

On DXVK a shadow draw without that handoff can use the same validated
stream-zero bindings as the native D3D9 path. The device mirror must hold
the draw gate and know the shader, layout, buffers and unit frequency.
A hit also requires the buffer identities and covered revisions to match.
The regular and near byte budgets apply. GPU buffer promotion is unchanged.

For replay constants, the existing clock marks dirty blocks of 16 float4
registers. While holding the draw gate, compare the affected span in the
material bank or device mirror directly against the previous packet. Equal
bytes share the previous bank. Changed bytes go into owned storage with the
clean prefix and suffix. A missing loan uses the normal device read. Each
worker still sees a complete contiguous snapshot. The new path avoids
temporary writes on identical rewrites. The size of a distinct bank remains
4 KiB.

## Reproduction before PR #78

Use `aphelion105/northlight` main commit `8ac1fa23` with the replay pool and
GI atlas delta changes as the control (renderer source ID `d01bfeeea409`).
Apply the draw capture changes for the candidate (`2dbe6a19da26`).
Build both with `python scripts/build_renderer.py`. Use the same isolated
runtime for both, replacing only the proxy DLL. Run in A B A B order with
the following options, changing the output directory each time.

```text
python scripts/benchmark_gameplay.py --case x86-dxvk --scene stress-route --desktop interactive --resolution 1920x1080 --timeout 240 --locale enGB --runtime <runtime> --backend <dxvk-3.2/x32/d3d9.dll> --output <run> --stress-require-recovery --render-profile --profile-updates --shader-top 8
```

All four runs used Quality, SDR, one sample and 128 NPCs at each stop.
The ten roster hashes, graphics settings, asset package and all runtime
files except the proxy matched. All four passed recovery and recorded zero
foreground samples. A preliminary experiment compared old pooled bytes
before restoring clean rows. It rarely found a match and was removed.
The preliminary pair is excluded from the final comparison.

## Measurements

Use the latest STRESS_RENDER tick at or before each profile frame to select
samples between ready and departure. Sum the MODEL capture phases timers
over those samples and divide by the measured candidate count (stride 16).
These are phase costs per sampled candidate, including early exits.
Divide the WORLD CPU capture replay timer by all replay candidates in the
same profiles. The Present percentiles cover gameplay from the route report.

| Run | Profiles | Measured candidates | Snapshot ns | Constants ns | Replay capture ns | Present p50 ms | p95 ms | p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Control 1 | 78 | 3792 | 329.4 | 233.4 | 841.6 | 8.73 | 17.48 | 22.09 |
| Candidate 1 | 80 | 3862 | 213.1 | 229.4 | 715.5 | 8.29 | 16.90 | 21.87 |
| Control 2 | 79 | 3852 | 251.8 | 221.7 | 783.1 | 8.42 | 17.29 | 22.21 |
| Candidate 2 | 77 | 3635 | 299.6 | 231.6 | 859.9 | 8.77 | 17.56 | 22.68 |

Pooling the sampled candidates gives 290.3 to 255.0 ns for snapshots
(1.14×) and 227.5 to 230.5 ns for constants (0.99×).
The combined replay capture time per candidate changed from 812.1 to
785.5 ns (1.03×). The candidate profiles recorded 28,683 direct mesh
handoffs and 50,245 hits using known bindings. Out of 57,286 block tests,
8,221 skipped the writable bank, avoiding 599,878 float4
writes (9.15 MiB across the sampled frames). These are component
measurements. The runs do not establish a comparable frame rate gain.

## Repeat under a different desktop load

Before integrating PR #78, repeat the same x86 test in A B B A order.
No separate game client was running at the initial process check.
The desktop remained active. Before the four launches, the RTX 4090
reported 21%, 24%, 25% and 19% utilization at 510, 945, 855 and 780 MHz
respectively. These are spot checks. The first candidate run took longer
than the second one across several different stages. Both runs are included.

For the next tables, CPU capture and GPU GameScene are the means of the
ten checkpoint medians in the selected profiles. The Present columns
are percentiles of all gameplay intervals from each run. A denotes the
control and B denotes the candidate.

| Run | Profiles | Snapshot ns | Constants ns | Replay capture ns | CPU capture ms | GPU GameScene ms | p50 ms | p95 ms | p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1 | 86 | 278.3 | 214.8 | 764.2 | 3.119 | 6.263 | 7.495 | 16.217 | 21.012 |
| B1 | 69 | 304.6 | 282.9 | 928.1 | 3.876 | 8.121 | 9.928 | 19.663 | 25.753 |
| B2 | 85 | 225.3 | 220.9 | 738.9 | 3.356 | 6.796 | 7.774 | 17.230 | 21.588 |
| A2 | 87 | 256.0 | 204.6 | 762.5 | 3.001 | 6.269 | 7.303 | 15.912 | 20.310 |

Mean gameplay p95 rose from 16.06 to 18.45 ms in this series. The
direction of the change in replay capture cost differed between the two
pairs. The results do not isolate the cause of the slower frames.

## Isolated resident geometry test

`tests/gpu/test_range_capture_gpu.py` compares the regular D3D9 device query
with `readBoundIndexed` once the caller knows the current bindings.
The test uses the same device, draw order and resident snapshots in each
pair. It checks mesh identity and byte charges, alternates the order, drops
the warm-up and times eight pairs of 12,288 reads each. The timing excludes
the caller's mirror check, cache misses and all other render work.

Use `NORTHLIGHT_TEST_D3D9` to select the matching DXVK 3.2 backend and
set `NORTHLIGHT_TEST_X64=1` for AMD64. Before PR #78 the median x86 cost fell from 120.61
to 55.13 ns (2.19×). AMD64 fell from 105.29 to 41.92 ns (2.51×).
The four verification workloads compare 32 image pairs per architecture.
Sparse updates had 5,922 bound hits and immutable buffers had 6,048.
Dense writes and discard writes had zero hits. Each workload used 6,144
draws with three consumers.

## Integration with the shared effect helpers

Repeat the A B A B sequence on `aphelion105/northlight` commit `1bd7c260`
(PR #78). In this series A is the clean main renderer (`59db87579bf3`).
B includes all local renderer changes (`addec888d7dd`), combining the
replay pool, GI atlas delta and draw capture work. Both builds use the
same contact rows, AO strength and radius, light shaft gain and colour
transfer helpers from main. The benchmark driver, DXVK 3.2 and all
non-proxy runtime files match across runs. The four checks cover all ten
stops, including recovery. These measurements cover the combined changes.

| Run | Profiles | Snapshot ns | Constants ns | Replay capture ns | CPU capture ms | GPU GameScene ms | p50 ms | p95 ms | p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A1 | 86 | 284.5 | 221.8 | 804.8 | 3.253 | 6.777 | 7.390 | 16.332 | 21.060 |
| B1 | 88 | 203.7 | 201.3 | 689.9 | 3.021 | 6.332 | 7.187 | 16.038 | 21.104 |
| A2 | 87 | 250.4 | 210.7 | 722.5 | 2.962 | 6.090 | 7.333 | 16.067 | 21.113 |
| B2 | 92 | 253.7 | 195.1 | 712.2 | 2.961 | 6.208 | 7.214 | 15.751 | 20.399 |

Pooled snapshot time per measured candidate changed from 267.7 to
229.3 ns. This improvement came mainly from the first pair. Constant
capture changed from 216.3 to 198.1 ns and replay capture from 764.2 to
701.3 ns. In 180 candidate profiles, 50,000 draws reused tracked geometry
through the bound path and 9,456 rewrites skipped 741,932 float4 writes.

Using the [complete gameplay windows](probe-atlas-delta-20261213.md)
for atlas uploads, the render thread spent 584.6 µs per upload in the
control (1,806 uploads) and 176.5 µs in the candidate (1,877 uploads),
a 3.31× speedup. This saved about 0.038 ms per frame over these windows.
The two pairs changed p95 by −0.29 and −0.32 ms. Mean p95 moved from
16.20 to 15.89 ms. The two GameScene differences had opposite signs.
More evidence is needed to establish an improvement in gameplay FPS.

On the integrated code, the isolated resident lookup took 120.63 vs
55.36 ns on x86 (2.18×) and 113.64 vs 41.89 ns on AMD64 (2.71×).
All eight pairs improved on each architecture. The 32 image pairs
matched on each architecture, with the same hit counts as before PR #78.

## Isolated constant bank test

Run `python tests/test_model_replay_pool.py --zig --benchmark` for x86.
The DIRTY_SPAN cases alternate the order of copying first and comparing
first. Each measurement processes 71,680 packets with a 32-register dirty
span in a 256-register bank. The fixture checks the digest and the final
contents of every bank. These medians exclude the warm-up pair and use the
following eight pairs.

| Identical rewrites | Copy first ns | Compare first ns | Ratio |
| --- | ---: | ---: | ---: |
| All | 216.25 | 146.05 | 1.48× |
| One in seven | 127.76 | 114.21 | 1.12× |
| None | 108.02 | 108.46 | 1.00× |

## Validation scope

The replay tests exercise signed zero, NaN payloads, stale and incomplete
loans, copy ownership and repair. The geometry tests cover eviction, changes
to buffer contents and offsets, budget refusal and a retry using the near
reserve. Device tests compare raster output for controlled inputs. Separate
game launches have independent animation clocks, so route timings cannot
establish pixel identity.

The D3D9 proxies and source-linked renderer share the capture code. The
standalone Vulkan layer has a separate capture path.
