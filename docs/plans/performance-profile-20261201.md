# Northlight D3D9 workload, 1 December 2026

The latest recorded session spent 18.43 ms per frame at the median and 22.32 ms at p95. The largest measured GPU interval was the base game scene. On the Northlight CPU side, capturing world draws was the largest measured part of capture. The logs also exposed a smaller, independently reproducible scheduling cost and gaps in how RenderProfile attributes captured geometry to its consumers.

## Installed client

Both rotating logs identify the same Northlight 0.4.1 x64 renderer, DXVK 3.2 and source identity `2c8ccb522e29f95b72acbff64a3032c8aad910044338ff363c3b4d83fb96b60f`. Both used the Quality diagnostics profile. The latest client rendered at 3840 × 2160 with HDR and 1920 × 1080 AO. Frame intervals come from raw QPC deltas in complete, focused windows starting after 600 Presents. CPU and GPU rows are medians of sampled profile records at frame 600 and later, irrespective of focus. The earlier session excludes two partial capture windows of 14 and 34 intervals. The two play sessions contain different workloads.

| Metric | Latest | Previous |
|---|---:|---:|
| Focused Present samples | 4,200 | 1,080 |
| Frame interval p50 / p95 / p99 / max, ms | 18.434 / 22.323 / 24.003 / 53.188 | 13.924 / 16.679 / 18.400 / 19.962 |
| Frames over 16.67 ms (60 Hz) / 33.33 ms (30 Hz) | 3,215 / 6 | 55 / 0 |
| FPS from mean focused interval | 54.11 | 71.03 |
| Northlight sampled CPU total, ms | 8.855 | 7.016 |
| CPU capture / world portion, ms | 3.572 / 3.428 | 2.603 / 2.479 |
| CPU draw hooks / effects / cleanup, ms | 2.006 / 2.010 / 0.750 | 2.038 / 1.605 / 0.439 |
| GPU timestamp span / GameScene / Effects / tail, ms | 18.849 / 9.743 / 4.388 / 4.822 | 22.943 / 5.803 / 3.720 / 9.941 |
| Command stream EVENT queue drain, ms | 10.898 | 8.419 |

At 60 Hz the interval budget is 16.67 ms. In the latest session, the independently measured GPU timestamp regions included PreCelestial at 0.774 ms, main world composite at 0.645 ms, AO at 0.356 ms and fog marching at 0.198 ms. Point shadows varied from 0.098 ms at p50 to 1.191 ms at p95. The final adaptive GPU reading was 4.243 ms smoothed against a 4 ms deferred-effects budget, at level 3. The CPU budget measured deferred submission at 1.794 ms smoothed against 3 ms. Both exclude in-scene capture. Timestamp spans can include idle time, and CPU, GPU and queue-wait durations overlap.

Game frame 4826 illustrates this distinction. Of a 13.595 ms synchronous EVENT wait, 10.857 ms elapsed before replay and 2.708 ms inside replay. The queue reported 5,721 queued and 5,720 retired commands. The median handoff was 0.001 ms in the latest log and the p95 drain was 15.981 ms. Changing the query polling delay alone cannot recover the preceding queue work. Per-draw diagnostic timers on this sampled frame accounted for an estimated 0.432 ms. The material GPU probe measured 256 of 1,774 attempted intervals, so that subset cannot be extrapolated to all scene draws.

The same frame's world record (world frame 4494) showed 599 captured packets, 14 held outside the shadow selection, 20 selected local lights, zero point replay draws, and no directional cascade refresh. The old profiler labelled all 599 unused, totalling 14,180,148 logical geometry bytes. Other sampled frames reached 2,064 point replay draws. The model GPU cache reported 585 hits and zero new bytes in frame 4826. The snapshot cache recorded 707 hits, zero misses and 16,646,790 avoided read bytes. Across the latest model GPU cache records, median geometry reuse was 12,023,832 bytes and median bulk upload was zero. Treating logical geometry size as per-frame upload traffic would misidentify the bottleneck.

The material CPU trace gives concrete starting points for that frame. It spent 0.406 ms across 917 snapshot observations, 0.314 ms on 262 pose-envelope calls, 0.290 ms on 495 capture setups and 0.283 ms across 2,130 bounds/pose calls. Height reads, subdivision and geometry uploads recorded zero CPU time. The material profile included 13,839 clock reads, and native draw timing sampled at stride 16. These counters share call paths with the top-level CPU profile.

The world resource log reported medians of 384.52 MiB in known default-pool resources and 17.59 MiB in known managed resources. These are logical allocations. Actual residency and x86 process address-space headroom need separate measurements. The latest log also emitted 1,330 quest-marker diagnostics across seven texture addresses (457 across five previously). Addresses can be recycled or their contents rewritten. This count establishes log volume, with no measured frame-time saving attributable to caching addresses.

## Changes and invariants

1. Skip the rotating heavy, build and cheap-retry full-list walks when all packets already have valid bounds. In the latest log, all 16 reported jobs finished with every packet valid on the cheap path, totalling 9,246 packets. The previous log showed 14 such jobs covering 5,351 packets. A 585-packet warm job can avoid up to 1,755 index visits. Each skipped phase returns the cursor a complete no-op walk would have produced. Pending cold builds still receive their reserved turn and borrowed budget. This applies to the worker and synchronous fallback. The logged median 0.516 ms worker time and 0.521 ms wait overlap. Both include work that remains necessary.
2. Record point replay consumers while the current light's face lists are still available. A subsequent light reuses those lists, and the periodic scheduling log can reset the update counter. A confirmed cached face can consume current candidates to prove reuse. Record successful flash and dedicated directional actor-map submissions, including grouped actor submissions. Sampling remains gated by RenderProfile. The resulting `unused` describes this frame's observed consumers. Future use, drawing costs and capture savings require their own measurements.
3. Keep the character-shadow quality policy independent of bounds scheduling. The coordinated investigation reconstructed the 65- and 55-triangle wrist sections and documented the separate update cadence of the local-light cube. Its Quality/Balanced threshold change retains small skinned sections. The scheduler uses validity counts and makes no decision based on model or section size. [Character-shadow evidence](character-shadow-wrists.md)
4. Preserve gameplay benchmark reports which carry the client case in the nested runtime record. A newly added D3D11 report branch accessed the top-level key unconditionally and interrupted stock x86 runtime logging. The writer now accepts both layouts. This Python-only change is independent of the production DLLs.

## Performance and compatibility checks

The warm-cache component benchmark uses the production scheduler, 585 distinct simple rigid meshes and an operation-only budget. Each run alternates reference and changed code in ABBA order for 24 blocks of 120 jobs, verifying all results on each job. Median block times were 145.142 to 142.520 µs on x86 and 122.972 to 120.945 µs on x64. This isolates a 2–3 µs saving on this synthetic workload.

The private Northrend crowd fixture ran the unmodified baseline (A) and the scheduler plus point/flash accounting change (B) in ABBA order. The dedicated actor-map accounting was added after this first experiment. Each run used 128 characters, the same camera, 3840 × 2160, 1× MSAA, HDR, and 360 post-readiness intervals. x64 used DXVK 3.2 and x86 used DXVK 2.7.1. The fixture classifies these background runs as ineligible for a foreground FPS comparison.

| Background p95, ms | A1 | B1 | B2 | A2 |
|---|---:|---:|---:|---:|
| x86 | 52.96 | 47.51 | 44.38 | 44.70 |
| x64 | 44.41 | 44.28 | 41.06 | 40.98 |

Both clients reached the crowd checkpoint and exited cleanly on every run. Baseline repeat variation was 8.26 ms on x86 and 3.43 ms on x64. A game-level speedup from the scheduler remains below the resolving power of this experiment.

The worker and synchronous fallback produced bit-identical bounds, classifications, visit counts and cursors under the deterministic test clock. Cancellation, ownership churn, early/late joins and cold completion passed. The stress harness passed ASan, UBSan and TSan. The archived CPU geometry fingerprint differed on this host even on the reference checkout. The supported same-host comparison produced identical reference and candidate bytes at both `-O0` and `-O2`. Flash shadow GPU checks passed on system D3D9 and 32-bit DXVK. The point visibility oracle matched 1,830 faces and 7,320 recovery faces on each backend. The coordinated character pass covered 252 near-shadow cases, including 60 moving-pose changes and 152 environment reuses.

The final production pair was built from character-shadow commit `d21409e5` plus the 11 changed code/test files in this investigation. Both DLLs passed the package binary checks with source identity `787e87e4802ff0721a08f91e3730ec3121c1f29cf13f6a23cd72655827d01e2f` and matching asset bundles. The shared workspace was also built during concurrent work on HDR and D3D11. Its two compilation timestamps cover different source snapshots. [Paired binary fingerprints](../.local/out/test-output/adhoc/load-profile-20261201/combined-build.json)

Strict validation of the combined checkout passed all 37 source checks and all 77 architecture checks without skips. The near-cascade fixture passed, and the point-terrain fixture passed on system D3D9 and the staged 32-bit DXVK. The x86 fixtures require a matching backend. The installed game's default DXVK DLL is 64-bit. The architecture run in the shared workspace ran 77 green checks but was marked stale after concurrent file edits. The frozen checkout supplies the acceptance results. [Source checks](../.local/load-profile-shadows-final/out/combined-source/results.json) · [Architecture checks](../.local/load-profile-shadows-final/out/combined-architecture/results.json) · [Point GPU checks](../.local/load-profile-shadows-final/out/combined-point-gpu/results.json)

### Cost of the coordinated character-shadow change

The second ABBA comparison used the final combined DLL throughout. The two frozen manifests for each architecture differed in one file, with one active Quality value changing from `MinSkinnedTriangles=100` to `0`. All eight runs reached the same 128-player checkpoint, collected 360 background Present intervals and exited successfully.

| Background p95, ms | 100, run 1 | 0, run 1 | 0, run 2 | 100, run 2 |
|---|---:|---:|---:|---:|
| x86 | 47.93 | 44.63 | 44.12 | 55.47 |
| x64 | 27.39 | 27.38 | 30.67 | 28.79 |

On x64, sampled accepted packets increased from 940 to 951. Two comparisons gave p95 differences of −0.01 and +1.88 ms with the zero threshold. On x86, samples with the zero threshold accepted 1,699–1,723 packets, with zero rejections by section size. The two control runs themselves accepted different numbers of packets (1,421–1,611 overall) and differed by 7.54 ms at p95. Animation and adaptive work were live. These results establish that the additional geometry reaches capture on both clients. The background intervals leave the cost in ordinary focused play unresolved. The crypt capture remains the reference for wrist silhouette quality. [All 16 runs, percentiles and capture counters](../.local/out/test-output/adhoc/load-profile-20261201/live-runs.json)

## Next refactoring decisions

| Priority | Investigation or change | Evidence required to proceed |
|---|---|---|
| 1 | Split GameScene into native terrain, WMO and model work, material interception and restoration. Sample complete, repeated windows with the same camera. | Account for the 9.743 ms median and 12.126 ms p95 with coverage and timing overhead reported. Compare identical visual output and both architectures. |
| 2 | Attribute the 3.428 ms world capture cost by candidate class and actual consumer. Separate shared immutable geometry from current pose, constants and texture state when reuse is proved. | Replay the same route with moving characters, flash lights and warm caches. Check per-consumer capture, bounded cache growth and x86 process memory. Measure p50, p95 and p99 with diagnostics off for the final comparison. |
| 3 | Trace outstanding commands before EVENT and correlate them with expensive scene or effect windows. Check the effect budget and point-face refresh spikes under motion. | Repeat both run orders and compare command depth, wall-clock intervals, shadow completeness, depth and radiance. Only modify a pass once the interval attribution supports it. |
| 4 | Narrow quest-marker invalidation if its cost is measurable. | Prove lifetime and write tracking for affected resources, including address reuse, reset and HDR overlay correctness. |

The reproducible log summaries, frozen log copies, microbenchmark sources and per-run evidence are collected in the [local evidence directory](../.local/out/test-output/adhoc/load-profile-20261201/).

## Follow-up measurements

The original log recorded 256 of 1,774 attempted intervals in a representative material-profile sample. The original 9.743 ms GameScene median cannot be divided retrospectively. The following measurements use a separate 4K HDR fixture with 128 equipped characters, a fixed camera, moving poses and the zero minimum skinned-section threshold.

With RenderProfile enabled, setting `NORTHLIGHT_PROFILE_GAME_SCENE=1` collects up to 8,192 material GPU intervals on each sampled frame. The first GameScene boundary closes collection. The report excludes incomplete coverage, overlapping timestamps and missing GameScene boundaries. Native draws outside the material hooks and time between intervals contribute to the residual. Thousands of timestamp queries on the sampled frames affect both submission and GPU timing.

| Reference build, median of four complete sampled frames per architecture (ms) | x86 | x64 |
|---|---:|---:|
| GameScene | 27.917 | 22.925 |
| Terrain native draws | 0.053 | 0.093 |
| WMO native draws | 5.236 | 3.436 |
| Model native draws | 10.237 | 12.460 |
| Material capture setup | 1.868 | 0.198 |
| Material capture draws | 2.207 | 0.920 |
| Material state restoration | 2.567 | 0.110 |
| Deferred material flush | 1.295 | 0.000 |
| All tagged native and material intervals | 25.084 | 17.632 |
| Unattributed remainder | 3.262 | 4.778 |

These are medians of individual columns. Individual frame rows add up to their GameScene totals. No tagged grass draw occurred in these samples. Model drawing was the largest identified native category on both clients. [x86 frame rows](../.local/out/test-output/adhoc/scene-capture-20261201/deep-A-x86.json) · [x64 frame rows](../.local/out/test-output/adhoc/scene-capture-20261201/deep-A-x64.json)

World capture now borrows the bound pixel shader while the submitting thread holds the device mirror. A successful grass classification also supplies its later alpha check. Capture reads known U and V addressing together. Unknown state uses the existing device getters. Both execution paths apply the same alpha recipe, texture-address validation and packet admission rules. The sampled replay census records WMO, grass, skinned and other packets by actual shadow and GI use. A packet unused in one sampled frame cannot be dropped on that basis alone.

Run `python scripts/analyze_scene_profile.py <private-run-directory>` against the matching renderer log and validation receipt to reproduce the frame rows. The EVENT analysis joins the longest drain in each report to render-thread work by monotonic timestamps. Queue depth and retirement counts are totals across all EVENT trips in that report. A producer can be waiting on an earlier renderer frame. The pass overlaps measure wall-clock submission on the render thread, while GPU durations come from separate asynchronous D3D9 queries.

The first paired trace measured median CPU world capture of **10.912 → 10.074 ms on x86** and **4.8455 → 4.9415 ms on x64**. On x64 the four sampled frames served 951–954 shader borrows per frame and made zero fallback pixel-shader gets. The x86 process was large-address-aware. External memory walks covered the full 4 GiB range every two seconds across the private run. Reference and candidate peak private commit were 1,951 and 1,898 MiB. Minimum total free address space was 1,419 and 1,458 MiB, and the smallest observed largest free block was 1,344 and 1,331 MiB respectively. These observations cover the short crowd route. [x86 candidate](../.local/out/test-output/adhoc/scene-capture-20261201/deep-B-x86.json) · [x64 candidate](../.local/out/test-output/adhoc/scene-capture-20261201/deep-B-x64.json) · [Reference memory samples](../.local/out/test-output/adhoc/scene-capture-20261201/memory-x86-A1.json) · [Candidate memory samples](../.local/out/test-output/adhoc/scene-capture-20261201/memory-x86-B1.json)

### Gameplay with diagnostics disabled

The four runs on each client used reference, candidate, candidate and reference DLLs in that order. Each met the benchmark's roster, scene, resolution and sampled foreground checks. Diagnostics and RenderProfile were both zero. The table gives p50 / p95 / p99 in milliseconds from the add-on's OnUpdate samples, using nearest ranks. The resumed x86 reference run completed the eight-run series.

| Client | Reference 1 | Candidate 1 | Candidate 2 | Reference 2 |
|---|---|---|---|---|
| x86 | 38.47 / 41.47 / 52.74 | 38.03 / 40.50 / 43.66 | 38.57 / 40.66 / 41.77 | 40.52 / 42.76 / 44.85 |
| x64 | 24.25 / 26.43 / 27.57 | 24.84 / 27.31 / 30.55 | 24.93 / 27.28 / 29.15 | 23.70 / 26.00 / 27.89 |

An independent Windows foreground-event hook confirmed continuous foreground ownership for the last x86 reference window. It recorded focus changes or lacked continuous confirmation in the other seven windows. Some transitions were shorter than the benchmark's roughly 100 ms observation interval. Separate trials with explicit raw Present timing also rejected mixed-focus windows. The apparent x86 p95 reduction and x64 p95 increase therefore have limited value for predicting focused gameplay. [Eight runs and foreground audit](../.local/out/test-output/adhoc/scene-capture-20261201/quiet-series.json)

The repeat confirmed uninterrupted foreground for an x64 reference window (p95 26.02 ms) and an x86 candidate window (p95 55.74 ms). Those are different architectures and cannot form a pair. The event observer saw Windows desktop-manager ghost windows during other runs. [Repeat results and rejected windows](../.local/out/test-output/adhoc/scene-capture-20261201/focus-audit.json)

### Work submitted during EVENT drains

| Candidate trace | Longest drain with named effect passes | Scene submission | Effects submission | Largest overlapping named effect intervals |
|---|---:|---:|---:|---|
| x64, game frame 2668, renderer frame 2667 | 18.115 ms | 15.666 ms | 2.053 ms | PointShadow 0.906 ms, WorldUpload 0.538 ms, WorldNormals 0.201 ms |
| x86, game frame 636, renderer frame 635 | 34.591 ms | 21.660 ms | 12.626 ms | WorldUpload 2.881 ms, SunNearReplays 2.599 ms, SunFar 1.421 ms |

The x64 trace had 10 warm drain reports. Three intersected named effect timestamps. The overall 19.294 ms peak fell outside the detailed effect samples. On x86, four of 402 warm drain reports intersected named effect timestamps, including the overall peak. Most of the longest resolved drain on each client overlapped GameScene submission. On x86, upload and directional replay also occupied several milliseconds. The overlaps locate work already ahead of the query. They do not establish that disabling an individual shadow pass would recover its wall time. [x64 trace](../.local/out/test-output/adhoc/scene-capture-20261201/deep-C-x64-1.json) · [x86 trace](../.local/out/test-output/adhoc/scene-capture-20261201/deep-C-x86-1.json)

### Measurement cost and run order

| Median on the final candidate (ms) | x86 ordinary profile | x86 deep profile | x64 ordinary profile | x64 deep profile |
|---|---:|---:|---:|---:|
| Material profiler CPU time issuing queries | 0.128 | 2.123 | 0.079 | 1.536 |
| GPU GameScene | 27.563 | 30.079 | 20.365 | 22.996 |
| CPU world capture | 10.915 | 11.790 | 4.918 | 4.897 |

In the reverse-order deep comparison, the final candidate and subsequent reference measured **11.790 vs 11.446 ms** of world capture on x86 and **4.897 vs 5.487 ms** on x64. Both results reverse the direction of the first comparison. The count of device reads avoided is reproducible. The magnitude and direction of the whole-capture time change depend on the run. On x86, the final candidate peaked at 1,885 MiB private commit with ordinary profiling and 1,926 MiB with deep profiling. The minimum largest free block was 1,387 and 1,337 MiB respectively. All reported memory walks reached the 4 GiB limit. [Six validated runs and binary fingerprints](../.local/out/test-output/adhoc/scene-capture-20261201/final-profiles.json) · [Ordinary x86 memory](../.local/out/test-output/adhoc/scene-capture-20261201/memory-control-x86-C1.json) · [Deep x86 memory](../.local/out/test-output/adhoc/scene-capture-20261201/memory-deep-x86-C1.json)

### Shadow and lighting checks

The moving-caster fixture passed 252 near-shadow cases, including 60 pose changes and 152 environment reuses. The point-light visibility oracle matched 1,830 faces and 7,320 recovery faces on each of system D3D9 and 32-bit DXVK. The flash fixture covered partial allocation, retry and D3D reset. The lighting fixture checked the merged GI output against separate production shaders, including occluded receivers and partially lit materials. [Point-shadow oracle](../.local/scene-profile-dec01/out/scene-point-visibility/validation.json) · [Lighting and GI pixels](../.local/scene-profile-dec01/out/scene-lighting-gi/validation.json)

The state-read fixture compared the two capture paths on the matching DXVK backend for each client. Every warmed frame captured 512 rigid packets. All 20 pairs per architecture produced identical packet bytes and identical pixels on all six point-shadow faces. Each table entry is the median of four run medians in milliseconds per batch, direct getters first and mirrored reads second. The paired run order alternated.

| Capture case | x86 direct / mirrored | x64 direct / mirrored |
|---|---:|---:|
| Opaque shadow | 0.14815 / 0.14293 | 0.13165 / 0.12685 |
| Fixed alpha test | 0.16828 / 0.15995 | 0.15588 / 0.15488 |
| GI update due | 0.16643 / 0.16098 | 0.14890 / 0.14885 |
| Floating-point alpha texture | 0.16175 / 0.15728 | 0.14743 / 0.14683 |
| GI update deferred | 0.14870 / 0.14333 | 0.13318 / 0.13148 |

The isolated savings on x86 were approximately 4.5–8.3 microseconds per 512 captures. Some x64 differences were below one microsecond per batch. These timings include geometry handoff and packet recycling. The live scene additionally performs animation, world capture and rendering. [x86 packet, face and timing evidence](../.local/scene-profile-dec01/out/scene-final-state-x86/validation.json) · [x64 packet, face and timing evidence](../.local/scene-profile-dec01/out/scene-final-state-x64/validation.json)

The frozen candidate passed all 38 source and 77 architecture checks without skips. The four targeted GPU checks, three Windows probe checks and two POSIX checks also passed. The frozen production pair carries source identity `8e8bb06273aad1a6e9a9cac8014d152636d5252ba5a009cd4948ba6374b8e2b2`. Both DLLs built from the shared working tree carry identity `7bf6f0a7845db764c99ebb3ee3ebb89f316505c74127cce1c087cbdc6f5b5845` and passed the release binary checks with identical asset bundles. [Source](../.local/scene-profile-dec01/out/scene-source-accepted/results.json) · [Architecture](../.local/scene-profile-dec01/out/scene-architecture-accepted/results.json) · [Shadow GPU checks](../.local/scene-profile-dec01/out/scene-shadow-accepted/results.json) · [Windows probes](../.local/scene-profile-dec01/out/scene-windows-probes/results.json) · [POSIX probes](../.local/scene-profile-dec01/out/scene-posix-accepted/results.json) · [Shared working-tree binaries](../.local/out/test-output/adhoc/scene-capture-20261201/integrated-build.json)

The standalone diagnostics inventory still fails on the same 47 unclassified log sites in the reference and candidate. Each tree ran its own audit. The candidate inventory accounts for the two new opt-in log sites. The remaining site names match after removing line numbers. An unclassified site needs a review of its callers before its cost with diagnostics disabled can be inferred. [Audit comparison](../.local/out/test-output/adhoc/scene-capture-20261201/diagnostics-delta.json)

## Follow-up on animated model submissions

The x86 crowd sample at renderer frame 762 submitted 279,415 vertex constant rows across 1,687 writes. Most of the skinned palette can change between characters. A previous same-packet comparison on the 128-character route found that retaining the last register bank produced the same upload counts. The new change targets the CPU work that decides whether two queued draws can merge. It caches the contiguous register ranges read by each compiled vertex shader. All possible rows of a relative palette read remain in the comparison. Two draws that differ only in unused lighting registers can merge. [Same-packet register counts](../.local/out/crowd128-normal-registers/same-frame-audit.json)

The sampled native M2 audit also hashed each selected bone matrix twice, once on the x86 producer and once on the render thread. Its new 64-bit fingerprint uses pairs of 32-bit words. Both sides include every matrix byte. The hash is local to the command stream. The x64 D3D9 client uses the same normal replay implementation and has no native M2 producer hook. [MurmurHash64B reference implementation](https://github.com/aappleby/smhasher/blob/master/src/MurmurHash2.cpp)

The component fixture used the stock skinned model shader, two independently stored constant banks, and the same GPU draw sequence in both builds. Each cell gives reference and candidate nanoseconds per call. Each value is the mean of two run medians in an ABBA sequence, with nine timed blocks per run.

| CPU operation | x86 reference → candidate | x64 reference → candidate |
|---|---:|---:|
| Compare packets differing only in an unread row | 250.74 → 57.12 | 128.69 → 49.74 |
| Compare packets differing in the last read row | 304.05 → 55.54 | 172.49 → 49.02 |
| Compare packets differing in the first read row | 9.07 → 11.02 | 6.77 → 5.54 |
| Compare equal banks at distinct addresses | 65.75 → 57.71 | 55.39 → 50.23 |
| Fingerprint 32 bones | 1,451.43 → 156.38 | 1,112.51 → 154.25 |

Flipping one sign bit in each register confirmed that only a used row split the draw run. All eight GPU runs produced bit-identical receiver pixels when 16 adjacent draws were merged into one. Mutating each of the 3,600 bytes in a maximum-sized palette changed the full fingerprint. The short-palette test also checked that bytes beyond its last bone could change independently. [Component timings](../.local/model-work-dec01/out/test-output/probe/micro.json) · [Native pose tests](../.local/model-work-dec01/out/accepted-pose/results.json)

The private 4K HDR crowd route ran four times per architecture in background mode, with 128 characters and four measurement windows per run. Each table entry is the median of two run medians in milliseconds. Concurrent host work and changing crowd animation limit the precision of small differences. The x86 client submitted about 2,060 replay draws per sampled frame and the x64 client submitted 45. Compare each client against its own reference. [Run medians](../.local/model-work-dec01/out/test-output/live_model/summary.json) · [Frame samples and receipts](../.local/model-work-dec01/out/test-output/live_model/measurements.json)

| Live stage | x86 reference → candidate (ms) | x64 reference → candidate (ms) |
|---|---:|---:|
| CPU native M2 audit | 0.420 → 0.189 | No native producer |
| CPU model normals capture | 3.672 → 3.401 | 0.426 → 0.424 |
| CPU world capture | 9.948 → 9.752 | 4.863 → 4.865 |
| CPU model replay submission | 1.466 → 1.397 | 0.058 → 0.058 |
| GPU GameScene | 24.002 → 24.085 | 20.580 → 20.172 |

The live x86 audit took 2.22 times less CPU time at comparable volume (150.5 versus 151 sampled palette checks per frame). The receipts record zero pose mismatches and zero failed model submissions. Whole-scene GPU time on x86 stayed near 24 ms. These background samples do not establish a foreground FPS gain. The next GPU measurement should split the native skinned draw time by shader and material output, using the same character pose and camera for each comparison.

On x86 the first four runs reported a minimum largest free block of 1,518–1,523 MiB for the reference and 1,374–1,390 MiB for the candidate. A separate candidate-first pair reversed the result. External walks of the full 4 GiB address space found minima of 1,318 MiB for the reference and 1,518 MiB for the candidate. Peak private commit in that pair was 1,939 and 1,871 MiB respectively. The short route shows substantial between-launch variation and gives no consistent direction for memory use. [Reference memory walks](../.local/model-work-dec01/out/test-output/memory_model/reference.json) · [Candidate memory walks](../.local/model-work-dec01/out/test-output/memory_model/candidate.json)

The two production DLLs tested here were built from commit `3cfc2d4e` with the animated-model changes applied in isolation. They share source identity `b576b644110a8c383848cbffc4224d00c2a972c0179a7909542c312a48ab437f` and identical asset bundles. The particle image fixture now compares the alpha plane against its own draw count while also checking the pixels. It passed on x86 DXVK 2.7.1 and 3.1.1. [Release binary checks](../.local/model-work-dec01/out/test-output/finish_model/artifacts.json) · [DXVK 2.7.1](../.local/model-work-dec01/out/test-output/finish_model/x86.log) · [DXVK 3.1.1](../.local/model-work-dec01/out/test-output/finish_model/x86-311.log) · [Architecture suite](../.local/model-work-dec01/out/accepted-architecture/results.json) · [Shadow checks](../.local/model-work-dec01/out/accepted-shadows-x86/results.json) · [Shared-tree source suite](../.local/out/test-output/adhoc/model-merge-source-r2/results.json)

## Remaining GameScene work in the 0.4.1 release

The deep 4K traces attribute 10.237 ms on x86 and 12.460 ms on x64 to native model draws. World-object draws account for another 5.236 and 3.436 ms. The native model time includes material output when the renderer draws it alongside the game color. On x64 the crowd log recorded 3,188 successful combined draws in a single frame. In the sampled x86 frame 762 the renderer instead queued 549 material replays and seeded depth 11 times. The two clients exercise different paths even with the same camera and roster.

The combined draw now validates its retained color and depth surfaces and viewport in a single mirror snapshot and reads the eight sampler fields in a second snapshot. An unknown field keeps the existing device-read path. The pixel shader writes zero material data for fragments beyond the configured distance before sampling the normal map or encoding the output. The four screen derivatives execute before the range branch, including at a triangle that crosses the boundary.

The GPU fixture compared full floating-point outputs at 256 × 256 for near, far, boundary-crossing and exact-cutoff geometry. All 16 combinations of architecture, storage format and distance case matched bit for bit. On a 1920 × 1080 far surface the packed x86 shader took 0.0188 ms against 0.0220 ms in the reference. The unpacked x86 shader and both x64 shaders were within 0.0002 ms of their references for that far surface. The draw still writes its render target at every covered pixel. The four-window private gameplay receipts measure the entire pass separately. [GPU fixture timings](../.local/gamescene-release-041/out/release/material-probe/results.json) · [Paired gameplay samples](../.local/gamescene-release-041/out/release/live.json)
