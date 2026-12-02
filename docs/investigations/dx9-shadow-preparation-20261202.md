# DX9 shadow mesh preparation under cache pressure

The DX9 worker caches the triangle order, batch bounds and shadow records for each identifiable piece of a region. A build borrows the prepared pieces while assembling the complete shadow mesh. The 8 MiB preparation budget counts a piece until its last owner releases it.

Previously, a new piece that did not fit could evict entries still borrowed by the build. Removing their keys freed none of the charged bytes. On a sufficiently large scene the worker emptied the index and had to prepare every piece again on the next visit.

The worker now marks resident pieces needed by the incoming region before processing the first miss. Under pressure it evicts older, unneeded pieces whose charge it can release. Borrowed and current pieces stay indexed. When no eligible entry can make room, the worker finishes the new piece as temporary build data. Source identity, triangle-count and material checks still run on lookup.

## Dalaran travel

The comparison uses production DX9 proxies built against `2d4c8aa4` and the cache fix. The packaged DXVK 3.2 clients run the private 4K HDR solo fixture. Each fresh launch builds the initial region, moves 96 yards along X and returns. Each leg requires a server acknowledgement, a camera at the expected stop and a new mesh commit. The phase measured is `WORLD geometry phases / shadowPlanMs` for that commit.

Four adjacent before/after pairs per architecture alternated which version ran first. All 16 launches passed with three committed generations each and zero dropped update events. Within each architecture the client, backend, assets and graphics settings matched. The comparison verified the DLL machine type and digest, normalized the per-launch loopback endpoint and verified the runtime inputs and saved log digest. Sampling every 500 ms observed a single game client throughout the warm workers.

| Median shadow preparation, ms | x64 before → after | x86 before → after |
| --- | ---: | ---: |
| Cold entry | 505 → 515 | 758 → 755 |
| Outbound | 514 → 469 | 731 → 658 |
| Return | 558 → 491 | 738 → 658 |
| Warm round trip | **1,084 → 992 (−8.4%)** | **1,488 → 1,317 (−11.5%)** |

The round-trip statistic takes the median of each launch's outbound and return sum. All four paired warm round trips were faster on each architecture. The original had zero preparation hits on all 16 warm legs. On the return leg the candidate reused a median of 750,724 of 4.16 million triangles on x64 and 882,495 of 4.08 million on x86. Warm page-memo hits remained zero. The initial build still prepared all 4,158,691 triangles.

The complete worker's warm round trip took 4,297 → 4,275 ms on x64 and 5,758 → 5,511 ms on x86. This timing includes local BVH construction, terrain loading and page building. The experiment measured worker latency. Frame rate was outside its scope.

## Fixed-coordinate check

The client camera settles slightly differently across launches. A separate replay held the coordinates at (5846.67, 604.13, 657) and (5942.67, 604.13, 657), then returned to the first point. It loaded real tiles and model data, kept the previous local BVH alive and applied the altitude-dependent shadow coverage. The resulting 1,600-yard full-coverage radius and 2,048-yard outer reach selected 54 tiles. The shadow plan contained 4,155,875 triangles on entry and return and 4,095,949 outbound.

Across four more pairs per architecture, median warm round-trip plan time fell from 916 to 853 ms on x64 (6.9%) and from 1,446 to 1,302 ms on x86 (9.9%). The candidate was faster in each pair. The fixed replay times the shadow builder call directly and omits the game worker's memory admission probes.

All 48 fixed-coordinate builds produced matching output fingerprints for their respective positions across both versions and architectures. The fingerprints cover ordered page content keys, draw batches and bounds, point-light subranges, fixed terrain chunks, material pixels and local shadow records. Entry and return produced 349 pages and 9,731 fixed chunks. Outbound produced 343 pages and 9,743 fixed chunks.

## Correctness and reproduction

The pressure regression first fills a two-piece budget, then puts a miss ahead of its two resident hits. A second case holds a published plan, makes a newer piece evictable and checks that a miss can pass the pinned piece to reclaim the newer one. It verifies both subsequent hits, index output against a flat reference and charge release after the final owner drops the plan.

In a separate 12,000-piece stress test the original cache retained zero indexed entries after either build. The fixed cache reused 6,043 pieces on x64 at 8,387,684 charged bytes and 7,989 pieces on x86 at 8,388,450 bytes. The cap was 8,388,608 bytes in all runs. Four pieces still give four hits when the entire scene fits.

Run `python scripts/run_tests.py test_world_mesh_plan test_world_mesh_pages --strict` on a host with native Clang and sanitizers. With Windows, Zig and the installed Northrend world cache, run `python tests/test_shared_mesh_preparation.py --arch x64 --output out/mesh-oracle-x64` and repeat with `--arch x86 --output out/mesh-oracle-x86`. The latter test compares ordered geometry, material pixels, shadow records and upload pages with a frozen reference from `ac966ce`. Each architecture passed 138,396 checks.

The [DX9 profiling guide](../dx9-profiling.md) describes the live `--mesh-travel` fixture and `NORTHLIGHT_PROFILE_UPDATES=1`. Each result can be checked against its `validation.json`, the runtime input hashes and the saved renderer log.
