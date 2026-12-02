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

## Texture identity

The worker records a weak reference to the immutable RGBA source of a canonical cutout. At publication, the renderer can reuse the previous GPU texture when the source owner and texel address, dimensions, encoding, content identity, GPU format and pool match. This also covers file-backed uploads and masks larger than the packed-pixel cache. The existing byte comparison covers resident packed data when source identity is unavailable. The extra references keep no scene texels alive. The cap for retained packed pixels remains 4 MiB.

The [capture and readback commands](../dx9-profiling.md) exercise this path on both architectures. The GPU stand checks an identical source across two generations alongside a changed alpha texel, 900 material slots, allocation failure and Reset. Its two storage modes cover A8 and four-byte output.

## Remaining worker cost

In the first baseline x64 return, local geometry took 984 ms, including 548 ms building the BVH. Terrain loading took 386 ms, shadow-plan preparation 555 ms and page preparation 194 ms. In one candidate x86 return the corresponding times were 1,675 ms for local geometry (857 ms BVH), 631 ms for terrain, 927 ms for the shadow plan and 394 ms for pages. These are elapsed worker phases.

A separate CPU experiment folded the root bounds pass into centroid generation in the SAH builder. On a 273,596-triangle Dalaran crop the median of six builds per arm was 132.08 → 128.40 ms on x86 and 108.51 → 109.65 ms on x64. On a 350,873-triangle synthetic scene it was 180.34 → 175.69 ms and 153.94 → 143.96 ms, respectively. The full tree and 12,000 ray/occlusion results matched for each case, including scratch-allocation refusal. The live rendering workload overlapped parts of this experiment. The production renderer keeps its existing BVH builder.
