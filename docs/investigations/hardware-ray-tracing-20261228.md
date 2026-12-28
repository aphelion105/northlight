# Can hardware ray tracing speed up Northlight?

**28 December 2026 · Feasibility review**  
This review uses existing code and measurements. No new benchmarks were run.

**Investigate large global illumination updates on x64 Vulkan first.** Keep
small updates on the CPU until measurements establish when the GPU becomes
faster. The most promising outcome is a shorter wait for lighting to catch
up after entering a new area. The effect on gameplay frame rate is unknown.

## Which work can move to dedicated hardware?

A ray query asks which surface a line hits first, or whether anything blocks
it before a given distance. Northlight's [CPU tracer](../../src/gi/world_gi.cpp#L1692)
uses a bounding volume hierarchy (BVH), a tree of boxes that lets each ray
skip large groups of triangles. NVIDIA RT Cores and AMD Ray Accelerators
speed up the search for intersections. Preparing geometry, evaluating
materials and filtering images still cost time.

Global illumination (GI) estimates light bouncing between surfaces.
Northlight [traces rays from probes](../../src/gi/world_gi.cpp#L2247),
points in the world that sample incoming light. This is a direct match for
hardware ray queries. The [background workers](../architecture.md#cpu-work-across-renderers)
can compute lighting while the game draws frames, so a faster solve may
improve lighting responsiveness without changing frame time.

## What the existing experiment measured

The [standalone D3D11 prototype](gpu-bvh-prototype-20261117.md) ran on an
RTX 4090. Ordinary GPU programs searched the tree in software. **The
experiment did not measure dedicated RT hardware.**

| Northrend sun and sky workload | CPU | GPU, including polling |
| --- | ---: | ---: |
| 512 probes | ~25 ms on four threads | ~5 ms |
| 8 probes | ~0.3 ms | Several ms |

The fivefold gain applied to the larger batch. [Production prefetch](../../src/gi/gi_solve_pool.h#L154)
handles up to eight probes at a time and can skip cached results. Sending
each group to the GPU separately risks slowing down the common case.

Building the GPU tree took 0.4–0.5 ms in isolation, against about 200 ms
for a flat CPU build. Initial packing and upload added 35–40 ms and device
setup took about 150 ms once. Decoding and assembling the world remained
CPU work. Result transfer back to the CPU was timed separately.

The prototype ran without concurrent gameplay. Real-scene previews matched
at 8-bit precision, but stricter checks found differences in surface
orientation and synthetic textures with transparent cutouts. Both matter
for lighting, especially when rays pass through leaves.

## Other effects

| Effect | Assessment |
| --- | --- |
| Point-light shadows | Second candidate. A ray towards a lamp could replace some of the work of drawing six depth images around it. Moving characters still need geometry updates. |
| Sun and moon shadows | Lower priority. Existing [shadow maps](../architecture-tideglsss.md#L428) reuse geometry across distance ranges. Compare against that reuse before replacing them. |
| [Water and puddles](../architecture-tideglsss.md#L34) | Mainly a quality opportunity. World rays could find objects outside the visible image. Computing their reflected colour adds work. |
| [Ambient occlusion](../architecture-tideglsss.md#L159) | Crevice darkening currently uses visible depth. Switching to triangle queries would change the algorithm. |
| [Volumetric fog](../fog-volume.md#L23), clouds and screen effects | Little direct benefit. Sampling density, lighting or image pixels does not require triangle intersections. |

The [Duskwood Vulkan measurements](../plans/vulkan/vulkan-point-lights-performance.PLAN.md#L59)
put median frame time near 11.8 ms. Point shadows took about 1.65 ms of CPU
time, including 0.95 ms reading character positions and poses. GPU times
were about 0.36 ms for the six-sided maps, 0.48 ms for actors and 0.50 ms
for lighting. CPU and GPU work can overlap. Adding these times would
overstate the potential savings. A useful first comparison would trace
static scenery while retaining the existing character shadows.

## Integration options

On supported NVIDIA and AMD devices, [Vulkan ray queries](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html)
let ordinary GPU programs trace rays. Check and enable the required device
features and dependencies at device creation. Use
`VK_KHR_acceleration_structure` to build a GPU-specific spatial index
from Northlight's geometry and `VK_KHR_ray_query` to search it. The CPU
tree cannot be uploaded directly as the driver's index.

Keep static terrain and buildings in GPU memory while a region is active.
Update moving objects separately. If GI proves worthwhile, shadows and
reflections could share the same index. Measure memory use and update
costs alongside tracing time.

D3D9 and D3D11 lack native ray queries. A separate Vulkan or
[Direct3D 12](https://learn.microsoft.com/en-us/windows/pix/gpu-captures/directx-raytracing)
device would add data transfer and coordination costs. Running through
DXVK alone does not convert Northlight's CPU queries into hardware rays.
Keep the existing paths for unsupported devices and 32-bit clients.

## What would establish a speedup?

1. Compare the CPU solver, software GPU prototype and Vulkan hardware
   queries on identical geometry, ray directions and lighting. Include
   eight and 512 probes, intermediate sizes and actual cache misses.
   Check transparent cutouts and surface orientation before timing.
2. Measure first entry and revisits separately on NVIDIA and AMD cards.
   Time the full path from requesting probes to displaying updated light,
   including index construction, uploads, waiting and result transfer.
3. Repeat the same gameplay route at equal visual quality. Record CPU
   worker time, GPU memory, median frame time and the slowest 5% and 1%
   of frames. Include a busy town and a region boundary.

Prefer GPU batches only where lighting arrives sooner without worsening
slow frames or image accuracy. Report frame-rate gains separately and
only when repeated gameplay measurements exceed run-to-run variation.

Vendor guidance covers [AMD Vulkan support](https://gpuopen.com/news/vulkan-ray-tracing-extensions/)
and [NVIDIA geometry and update costs](https://developer.nvidia.com/blog/?p=14120).
