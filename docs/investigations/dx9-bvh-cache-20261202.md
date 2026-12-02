# Geometry retained in the 16 MiB DX9 BVH cache

On the Dalaran round trip, the median time spent rebuilding local acceleration for both moves fell from 1,249 to 1,153 ms on x64 and from 1,666 to 1,499 ms on x86. Groups of repeated models with affordable shared materials made the most effective use of the 16 MiB cache on this route.

## What fits in Dalaran

At the fixed Dalaran start position (5846.67, 604.13, 657), the cropped local scene contained 4,414 WMO doodad placements with 1,159,750 triangles, one cropped WMO with 414,273 triangles and three terrain placements with 7,974 triangles. The doodads fit completely inside the crop. The WMO's material bank alone required about 33.4 MiB. The budget for local geometry and its retained material banks is 16 MiB, including leases held by earlier publications.

The following x64 screen holds the previous generation alive, moves 96 yards along X and returns. Each policy gets the same foreground geometry in the same order. The outbound column counts triangles in reused placement and terrain acceleration structures. All candidates produced matching scene and ray fingerprints on the three fixed positions.

| What the cache admits | Triangles reused outbound |
| --- | ---: |
| Existing first-fit policy | 35,656 |
| WMO groups only | 0 |
| Terrain chunks only | 5,632 |
| Complete non-terrain placements with at least 256 triangles, plus eligible terrain chunks | 69,817 |
| Groups with up to 64 bytes of material storage per source triangle across selected placements | 149,554 |
| Same screen with up to 16 bytes per triangle | 152,958 |

The candidate applies the restriction only when acquiring a new immutable material bank. Each placement gets the larger of its equal share of the cache and the size of its source triangle records. Instances of the same model pool this allowance because they share one bank. The equal share lets small scenes keep a material-rich model that fits comfortably. Existing charges still govern each bank, placement BVH and terrain chunk. All geometry remains available to the fallback tree.

## Measurement

The reference was `8ed6953b`. Each arm used its optimized production DLL, paired with the same renderer assets and per-architecture client, graphics settings and DXVK 3.2 backend. The [mesh travel fixture](../dx9-profiling.md) ran in 4K HDR on an RTX 4090. A fresh client loaded the starting scene, moved 96 yards through Dalaran and returned. The fixture required server acknowledgement, a camera at the expected stop and a new mesh publication on both legs.

The measured phase is the worker's `WORLD local incremental` / `bvhMs` for the committed build ID. It covers the local region acceleration, including the tree for triangles outside the shared cache. The full local build and the complete worker have separate elapsed-time counters. Each launch supplies one warm round-trip observation, calculated by adding its outbound and return phases. The offline replay used fixed coordinates, the production source, the same cache limits and the previous generation's live ownership. It checked the flat mesh and material contents, closest-hit results, plane hits and occlusion with 8,192 deterministic rays per publication.

## Results

Each architecture ran four baseline and four candidate launches in balanced order (ABBA then BAAB, reversed for x86). The offline replay repeated the same order. Times below are medians in milliseconds. The round-trip column takes the median of sums within launches. The individual leg medians can therefore sum to a different value.

| Environment | Cold BVH, before → after | Outbound BVH | Return BVH | Warm round trip | Reduction |
| --- | ---: | ---: | ---: | ---: | ---: |
| x64 game | 606 → 613 | 582 → 564 | 647 → 594 | 1,249 → 1,153 | 7.7% |
| x86 game | 853 → 745 | 832 → 709 | 824 → 770 | 1,666 → 1,499 | 10.0% |
| x64 fixed-coordinate replay | 549 → 497 | 529 → 479 | 606 → 531 | 1,139 → 1,008 | 11.5% |
| x86 fixed-coordinate replay | 700 → 643 | 672 → 614 | 770 → 697 | 1,430 → 1,324 | 7.5% |

Across both game moves, the median number of triangles served by reused acceleration rose from 51,638 to 216,976 on x64 and from 50,986 to 234,532 on x86. The full local geometry phase fell from 2,297 to 2,244 ms on x64 and from 3,263 to 3,053 ms on x86. The entire mesh worker took 4,799 → 4,867 ms and 6,964 → 6,632 ms, respectively. On the fixed-coordinate replay each of the four adjacent comparisons per architecture favored the candidate for warm BVH rebuild time. All three geometry and ray fingerprints matched within each architecture. The replay's warm batch of ray queries took 41 → 42 ms on x64 and 45 → 42 ms on x86.

All 16 live receipts passed, with three committed mesh generations each and zero dropped update records. The DLL architecture, input hashes, renderer assets and source log hashes were checked against the receipts. Camera movement during entry varies slightly in game. Some live warm builds also overlapped another game process. Three of the four adjacent live comparisons favored the candidate on each architecture. The fixed-coordinate replay controls the crop and scene contents. These measurements describe the geometry worker, with steady-state frame rate outside the scope of the experiment.

Run `python scripts/run_tests.py test_shared_scene test_shared_scene_chunks test_shared_scene_memory test_shared_scene_ties --strict` to exercise material-bank admission, scene and ray equivalence, chunk ownership, global triangle ties and retained generations under allocation pressure. The material-bank fixture uses the same textured model once and then 19 times alongside a cheaper model, and checks its admission and the resulting scene against a flat reference.

## Live runs with a single game client

The same build and route ran additional old/new pairs. Across the original and additional runs, 36 launches passed the route and input checks. A pair qualified for this comparison when every process sample from worker start to ready on both warm legs of both launches showed only the fixture client. Samples were taken every 500 ms. One original x64 pair also qualified, so the two live tables overlap.

| Architecture | Qualified pairs | Warm BVH round trip, before → after | Median time reduction | Pairs faster |
| --- | ---: | ---: | ---: | ---: |
| x64 | 3 | 1,253 → 1,175 ms | 6.3% | 2 of 3 |
| x86 | 4 | 1,462 → 1,356 ms | 7.3% | 2 of 4 |

Other host tasks could still affect elapsed time. The slowest x86 baseline took 4,130 ms and recorded 100% median system CPU utilization on both legs. Its candidate took 1,299 ms at about 20% utilization. Removing this pair yields 1,455 → 1,386 ms across the remaining three pairs (4.7% lower), with one individually faster candidate. The fixed-coordinate replay above gives the most consistent estimate of the change in BVH build cost.
