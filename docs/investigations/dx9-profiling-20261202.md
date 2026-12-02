# Northlight DX9 profiling results, 2 December 2026

The largest individually identified draw group in the 128-character Dalaran fixture was an original M2 vertex shader from `diffuse_t1.bls`, variant 89, with `combiners_opaque.bls`, variant 7. Its fused native draws took a median **5.304 ms GPU** in four x64 deep-profile frames. The mesh travel experiment found a separate cost. Returning to the original area reused **335 geometry pages**, while the renderer still copied **24.42 MiB of material data**.

See the [DX9 capture guide](../dx9-profiling.md) to reproduce these measurements.

## Draw attribution

All rows below used the 4K HDR fixture on packaged DXVK 3.2 and the RTX 4090, driver 621.14.0. The x64 M2 and skinned runs selected background-mode windows. The WMO and x86 measurements selected focused windows. Each row describes a separate launch. A GPU sample is a sum of the resolved timestamp spans around the selected native draws. Work fused into those draws is included. Shader-only ALU cost is outside the scope of these spans.

| Original VS / PS | Route | Arch | Sampled frames | GPU spans per frame | GPU ms, median (range) |
| --- | --- | --- | ---: | ---: | ---: |
| `09e05d68ee332da4 / dd40e9d5fc1ef426` | M2 model, deformation unclassified, fused MRT | x64 | 4 | 1,712 | 5.304 (4.650–7.522) |
| `5f2c6b3af8c6e543 / ac008ac06cd451a9` | WMO, native | x64 | 4 | 663–671 | 0.793 (0.763–3.132) |
| `ff32338728131932 / ac008ac06cd451a9` | Skinned, native | x64 | 4 | 175–177 | 0.135 (0.056–0.154) |
| Same skinned pair | Skinned, native | x86 | 5 | 220–221 | 0.075 (0.074–0.499) |

Every attempted selected interval resolved in these samples. The M2 pair represented 19.2–21.9% of GameScene on its four measured frames. The prior census saw 6,848 calls to this bin out of 22,286 submitted logical draws on four sampled frames. A further 3,210 calls fell outside the per-frame top 16, and the 256-key table recorded zero overflow calls. The archive identity establishes the M2 family. The capture registration supplies no deformation class for this variant. The point estimate for the verified skinned pair covers that pair only.

Two x86 packaged background attempts qualified two of four and one of three requested windows. Both receipts remain INCOMPLETE. The foreground run qualified 600 intervals. The separate legacy DXVK 2.7.1 background run qualified 360. Process memory sampling during the second packaged background attempt observed peak private commit of 2,014 MiB and a minimum largest free range of 1,309 MiB. The memory figures span the observed part of that attempt and have their own PID and clock anchors.

## Mesh, GI, point shadows and fog

A separate x64 HDR run began at the Dalaran spawn, moved the player 96 yards and returned. Both stops have a server acknowledgement, a camera observation and a new build start and commit. The interval from requesting each move to its mesh commit was 3.172 and 3.119 s. Worker duration below is elapsed time. The device CPU total sums the separately instrumented staging sections over many frames. Page bytes and material bytes describe destination writes recorded by those paths.

| Publication | Generation | Worker elapsed | Device stage frames | Stage CPU total / max frame | Geometry written | Material written | Pages completed / reused |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Cold entry | 1 | 2.907 s | 43 | 44.31 / 1.98 ms | 81.79 MiB | 28.42 MiB | 349 / 0 |
| Outbound | 2 | 2.665 s | 29 | 9.93 / 2.29 ms | 19.11 MiB | 28.29 MiB | 73 / 266 |
| Return | 3 | 2.694 s | 16 | 7.58 / 2.57 ms | 3.89 MiB | 24.42 MiB | 14 / 335 |

The spatial batch index used for point-shadow candidate selection and the reuse of resident upload pages have different owners. The earlier player capture had the batch index in all 34 post-warm point-profile samples, with candidate preparation at 0.054 ms p50 and 0.182 ms p95. The travel run above measures page reuse and staging independently.

In 480 selected x64 crowd intervals, 64 GI atlas uploads delivered 446.16 MiB of recorded texture payload. All 64 serials had a recorded first use in this selection. Median request-to-first-use was 186.21 ms, worker-publication-to-first-use was 49.00 ms and upload-to-first-use was 1.80 ms. These are elapsed latencies ending at the same lighting submission. Upload bytes measure writes to the managed D3D9 resources. The profiled session reported zero drops from the sparse update-event queue.

The interior fixture had six ready point lights. In two logged 120-frame windows ending at renderer frames 6479 and 6599, each window recorded 4,320 faces in the dynamic refresh reason, 120 fog updates and zero fog reuses. The fog lighting group changed 120 times in each window and the camera group stayed stable. Group comparisons identify inputs for a replay experiment. They do not establish which individual lighting value changed or whether reusing history would produce the same image. The solo and same-position turn fixtures also passed.

## Foreground frame time and observer cost

The quiet launches used x64 DXVK 3.2, 3840 × 2160 SDR, 1× MSAA, enabled effects, no stream frame skipping and `Diagnostics=0 RenderProfile=0 DiagReplayProbe=0`. Runtime inputs, including the graphics preset, quality file, backend and roster, matched across accepted arms apart from the candidate DLL and its paired resource bundle. Arm A uses the existing 0.4.1 release build and B the new profiling build with its probes off. Each accepted ten-second sample has continuous OS foreground ownership and a complete Present stream. Each launch has equal weight.

| Run | Arm | Present intervals | p50 ms | p95 ms | p99 ms | Worst ms | Over 16.67 / 33.33 ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | A | Rejected after a foreground change | | | | | |
| 2 | A | 364 | 27.245 | 30.619 | 33.136 | 37.060 | 364 / 3 |
| 3 | A | 413 | 23.971 | 26.083 | 27.228 | 28.931 | 413 / 0 |
| 4 | B | 381 | 25.904 | 28.073 | 29.377 | 29.656 | 381 / 0 |
| 5 | B | 347 | 28.370 | 31.782 | 33.834 | 360.680 | 347 / 8 |
| 6 | A | 411 | 24.044 | 26.173 | 27.412 | 28.767 | 411 / 0 |

The accepted A launch medians span 23.971–27.245 ms, B spans 25.904–28.370 ms. The series establishes baseline spread and a single large outlier. It establishes no FPS improvement. The game's own frame clock also recorded that outlier (360.797 ms). An additional quiet candidate run used an ETW PresentMon session filtered to the private client PID. Within the ten-second markers, 348 full external intervals had p50/p95/max of 28.653/31.331/38.832 ms. The renderer reported a maximum of 38.910 ms. At the longest external interval PresentMon reported 31.460 ms GPU busy and 7.209 ms GPU wait in its composed copy presentation path. Its maximum displayed time was 41.678 ms. The 361 ms outlier did not recur in the external recording and its cause is open. The first PresentMon provider invocation on x86 exited without data. External metrics here come from the successful x64 capture.

| Candidate profiling mode, x64 SDR | Present p50 / p95 ms | Median CPU cost of query calls per sampled frame |
| --- | ---: | ---: |
| Ordinary, first launch | 23.634 / 25.623 | 0.076 ms |
| Updates and top-16 census | 31.561 / 34.416 | 0.085 ms |
| Updates and targeted skinned native pair | 23.781 / 26.137 | 0.041 ms |
| Updates and full GameScene spans for the M2 pair | 23.210 / 25.267 | 1.480 ms |
| Ordinary, repeat launch | 25.139 / 29.967 | 0.081 ms |

All five profiled launches retained foreground ownership. Query-call CPU is measured directly in 3–4 sampled frames per launch. The price of logging, hashing and other CPU scopes is outside that counter. Between-launch variation prevents interpreting the spread in Present percentiles as the isolated cost of a probe. Use the census to select bins, then spend the GPU query budget on a selected bin.

## Historical data and validation

The analyzer reproduced all 4,200 and 1,080 complete focused player intervals and verified the complete frame IDs and each native domain/mode bin in all eight archived deep captures. The 2 December fixtures use different content and focus modes from the archived player sessions. The earlier 53.19 ms player interval at frame 673 has no same-frame GameScene GPU sample. Its 38.14 ms tail and 35.59 ms query-pending span overlap. The new archive cannot supply a missing GPU sample for that old frame.

Both production binaries were built from 0.4.1 commit `7e7fa6bb` with the DX9 profiling changes isolated from concurrent rendering development. Their source identity is `88d4807425b8336b5411e221e5d0ea9c4fa01f3445d5e34c9211a26a84217b42`. The source suite passed 39/39 on a frozen full-workspace snapshot, the architecture suite passed 78/78 on the isolated DX9 tree, and the focused graphics/material group passed 3/3. Each architecture's native GPU fixture passed 12,189 cases, including exact color and normals and whole-frame fallback. Device fixtures cover those contracts. The live FPS comparison is the independent series above. The ZIP verification checks both PE architectures, asset pairing, file hashes and two analyses run with the extracted Python tools.

## Next experiments

1. Replay the same M2 variant 89 / opaque variant 7 at the same pose and camera. Compare fused MRT and the equivalent split path, including total GameScene, time to produce material outputs, native color, normals and depth. The measured 5.304 ms is the entire draw group's current cost. A [follow-up census and pair-only capture](dx9-material-reuse-20261202.md#gpu-cost-of-the-selected-skinned-draws) measured the skinned variant active in a later replay.
2. The follow-up [x86 and x64 material reuse experiment](dx9-material-reuse-20261202.md) measured the 96-yard round trip with resident texture reuse and recorded the remaining worker cost.
3. For the GI workload, compare partial and complete serials from the same request, including which atlas channels actually changed. Measure upload bytes and first-use latency together. For the interior fixture, compare fixed-light and fixed-caster replays and use a face-by-face image check before changing point or fog refresh policy.
4. If the long quiet outlier recurs, capture the same run with thread scheduling and GPU queues around its QPC interval. The external recording here provides a reproducible frame/display measurement and the exact clocks for that experiment.
