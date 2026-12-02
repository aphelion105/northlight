# DX9 material reuse on x86 and x64, 2 December 2026

On the Dalaran 96-yard round trip, each warm publication previously wrote 24–28 MiB of shadow material masks. After reusing resident textures, all four outbound runs with the new DLL (two per architecture) wrote one byte each. Three return trips wrote zero bytes and one x86 return wrote 128 KiB.

## Live route

Each architecture ran the profiling baseline (`d1da988d`), the candidate twice, then the baseline again. Each of the eight independent 4K HDR launches completed cold entry, outbound movement and return on DXVK 3.2 and the RTX 4090. Each server movement was acknowledged, the camera reached the stop and a new mesh generation committed. The source log hashes matched the receipts and all update queues reported zero dropped records. Within each architecture the backend, assets and renderer settings matched. The client and realm configuration hashes were reproduced with each run's assigned loopback port.

| Architecture and leg | Baseline material writes | Candidate material writes | Frames spent staging, baseline → candidate | Device stage CPU total, baseline → candidate |
| --- | ---: | ---: | ---: | ---: |
| x64 outbound | 28.42 MiB | 1 B | 26–27 → 12–13 | 9.19–10.05 → 5.39–7.09 ms |
| x64 return | 24.42 MiB | 0 B | 14 → 2 | 5.67–6.30 → 2.75–3.27 ms |
| x86 outbound | 28.29–28.42 MiB | 1 B | 55–70 → 14–15 | 25.86–36.51 → 5.76–8.38 ms |
| x86 return | 24.42 MiB | 0–128 KiB | 39–41 → 4–5 | 21.66–23.50 → 3.53–4.47 ms |

Cold entry wrote 29,798,657 material bytes in 143 uploads in all eight launches. Cold device-stage time on x64 was 39.78–41.35 ms for the baseline and 41.30–43.71 ms for the candidate. On x86 it was 63.44–78.15 ms and 71.65–93.45 ms, respectively. Timings sum the instrumented CPU sections across the publication. Geometry work and elapsed times varied with the sampled camera position and host workload. The repeatable savings are in warm material writes. Steady-state FPS and cold-entry throughput require separate measurements.

After integration at `1461ebae`, one additional launch per architecture repeated the route. Cold entry wrote 29,798,657 bytes and the outbound trip wrote one byte on both architectures. The x64 return wrote 128 KiB and the x86 return wrote zero bytes. Both completed all three publications with zero dropped update records. The GPU readback passed for resident and file-backed staging on both integrated builds.

## Texture identity

The worker records a weak reference to the immutable RGBA source of a canonical cutout. At publication, the renderer can reuse the previous GPU texture when the source owner and texel address, dimensions, encoding, content identity, GPU format and pool match. This also covers file-backed uploads and masks larger than the packed-pixel cache. The existing byte comparison covers resident packed data when source identity is unavailable. The extra references keep no scene texels alive. The cap for retained packed pixels remains 4 MiB.

The [capture and readback commands](../dx9-profiling.md) exercise this path on both architectures. The GPU stand checks an identical source across two generations alongside a changed alpha texel, 900 material slots, allocation failure and Reset. Its two storage modes cover A8 and four-byte output.

## Remaining worker cost

The [16 MiB BVH cache comparison](dx9-bvh-cache-20261202.md) tests which geometry to retain and measures the resulting rebuild times on the same x64 and x86 route.

In the first baseline x64 return, local geometry took 984 ms, including 548 ms building the BVH. Terrain loading took 386 ms, shadow-plan preparation 555 ms and page preparation 194 ms. In one candidate x86 return the corresponding times were 1,675 ms for local geometry (857 ms BVH), 631 ms for terrain, 927 ms for the shadow plan and 394 ms for pages. These are elapsed worker phases.

A separate CPU experiment folded the root bounds pass into centroid generation in the SAH builder. On a 273,596-triangle Dalaran crop the median of six builds per arm was 132.08 → 128.40 ms on x86 and 108.51 → 109.65 ms on x64. On a 350,873-triangle synthetic scene it was 180.34 → 175.69 ms and 153.94 → 143.96 ms, respectively. The full tree and 12,000 ray/occlusion results matched for each case, including scratch-allocation refusal. The live rendering workload overlapped parts of this experiment. The production renderer keeps its existing BVH builder.

## GPU cost of the selected skinned draws

The fresh 128-character Dalaran census found 1,713 draws per sampled frame using original shaders `d26558bb3994fc81:777239a63edea3a1`. The client archives identify the VS as `diffuse_t1.bls` variant 29. Pixel variants 0 and 4 of `combiners_opaque.bls` contain the same selected bytecode. The [earlier capture](dx9-profiling-20261202.md#draw-attribution) measured variants 89 and 7, so its 5.304 ms belongs to a different draw group.

With fused M2 capture disabled on x64, the full-scene profiler used all 8,192 spans before reaching the end of the frame. It measured 892 of the selected pair's 1,713 draws in each of four warm samples. Repeating the capture with `NORTHLIGHT_PROFILE_SHADER_SPANS=2048` and the selected pair measured all 1,713 in each sample. The time for a pair is the sum of its submitted draw intervals in the same frame. A fused draw includes its MRT outputs. In split mode the additional capture work can execute outside the selected draw intervals.

Each row below is one fresh 4K HDR background launch with 480 accepted Present intervals and the same crowd roster. Medians use only selected frames with complete GPU data. The query CPU column measures recorded CPU time spent on the profiler's query operations in those frames.

| Architecture and M2 setting | Actual routes for 1,713 draws per frame | GPU frames | Pair GPU, median (range), ms | GameScene GPU, median, ms | Query CPU, median, ms |
| --- | --- | ---: | ---: | ---: | ---: |
| x64 default | 1,713 fused | 3 | 5.723 (3.253–8.238) | 31.645 | 0.545 |
| x64 fusion disabled | 1,713 immediate | 4 | 6.156 (5.834–6.856) | 33.488 | 0.567 |
| x86 default | 1,178 native, 534 fused, 1 immediate | 4 | 5.800 (5.298–7.539) | 26.760 | 0.466 |
| x86 fusion disabled | 1,669 native, 44 immediate | 4 | 6.615 (5.307–9.568) | 25.296 | 0.448 |

Another game client was present in 32 of 45 process samples during the default x64 windows and 32 of 51 during x64 split. The x86 process sampler saw no second game client in its 41 and 43 observations. Each configuration has one launch and three or four sampled GPU frames. These runs establish complete coverage and the cost of the selected draws under the recorded load. A quiet all-frame comparison and equivalent output images would be needed to justify changing the fusion default.
