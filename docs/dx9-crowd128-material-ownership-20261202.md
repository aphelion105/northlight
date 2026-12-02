# D3D9 material state reuse and normal-map admission on crowd128

The study uses the private 128-actor Dalaran fixture on the x64 and stock x86 DXVK clients. All game launches use 3840 × 2160, SDR, 1× MSAA and effects enabled, except the separately labeled 1080p GPU control. The four-draw prototype used a background window on the interactive desktop. The uncapped candidate, its controls and the remaining tests ran on a separate Windows desktop that stayed inactive. Compare timings only within the same desktop mode. Timing uses complete Present intervals within the server marker. Each launch has its own output directory and binary hashes. The local study starts at `515d9f0a` in `.local/dx9-material-ownership-dec02`.

## What the x64 proxy owns

On a successful fused M2 draw the experimental path can keep nine float4 pixel constants and the stage-14 sampler states that it actually modified. The device mirror answers a known getter with the original game value. The next compatible draw claims the physical bindings under the exclusive replay gate. Vertex and pixel shaders, the normal texture, raster mask and viewport still follow the existing per-draw transaction. Poses, index ranges, draw order and the native draws are preserved.

An ordinary draw, raw-device access, a state block, an overlapping write, an unresolved overlapping read, a mirror audit or a frame/device boundary restores the pending values. A different material transaction restores its predecessor. Shader code, texture content and object addresses are never used as a substitute for matching constant bytes and sampler values. A failed restore disables future retention. The experiment is enabled explicitly with `--m2-material-runs` on the benchmark command.

## Four-draw prototype

Two independent in-window captures covered 186 frame intervals each. They recorded 2,791–2,793 successful parks, 1,964–1,969 reuses and 9,425–9,447 reused changed sampler states per frame. The four-draw cap forced 609–611 restores per frame. Material changes accounted for 199–205, ordinary draws for 12–14 and other boundaries for less than one. There were zero failed proofs or restores in these windows. This motivated a second build that keeps exact compatible settings until the next observer or incompatible draw.

## x86 measurement method

The diagnostic build observes the original material capture from entry through actual normal-map refusal. In one frame out of 19 it selects every eighth visit with a rotating offset. It probes the same negative cache result, target ownership and target/viewport dimensions before the geometry/range step, then lets the original code finish. It records both the elapsed time and the replay thread's scheduled cycles. Empty sequences calibrate clock overhead. The entry-to-refusal estimate excludes the added probe interval. The per-frame estimate expands the mean of the sampled calls by the actual refusal count of each sampled frame. General material-profiler frames are excluded.

In the first two captures, 7,194 of 7,210 sampled actual refusals were visible before the range work. A total of 293 sampled refusals handed a mesh and vertex-constant bank to subsequent consumers. Early positive tests also occurred on calls that the original code rejected for a different reason. Geometry and render-target ownership therefore matter when moving the live return.

| First-build metric | Launch 1 | Launch 2 |
|---|---:|---:|
| Refusals across sampled frames | 26,873 in 11 frames | 30,789 in 12 frames |
| Entry to refusal, calibrated elapsed time per call | 0.296 µs | 0.295 µs |
| Scheduled replay-thread cycles per call | 1,018 | 1,047 |
| Estimated elapsed time across refusals per frame | 0.722 ms | 0.758 ms |
| Portion after the proposed check per frame | 0.337 ms | 0.418 ms |
| Added read-only proof per measured refusal | 0.077 µs | 0.040 µs |

The elapsed portion after the proof is an upper bound before accounting for the proof cost and useful handoffs. The affirmative test also costs time on calls which ultimately draw. A subset classifier in the second diagnostic build checks normal-only mode, absence of the screen-size test and the range routine's preconditions for publishing a handoff.

## Uncapped x64 results

The two captures cover 248 and 279 consecutive frame intervals respectively. Both endpoints in each difference fall inside the fixture's Present window and its QPC markers.

| Events per frame | Launch 1 | Launch 2 |
|---|---:|---:|
| Material settings retained after a draw | 2,791 | 2,793 |
| Subsequent draws reusing those settings | 2,538 | 2,541 |
| Reuses on VS variant 19 / 29 | 189 / 1,525 | 188 / 1,530 |
| Changed stage-14 sampler states reused | 12,210 | 12,221 |
| Restores before incompatible sampler settings | 241 | 237 |
| Restores before ordinary draws | 11.70 | 14.78 |
| Other boundaries | 0.30 | 0.22 |
| Constant-bank mismatches, failed proofs, failed restores | 0 | 0 |

This removes approximately 5,076–5,082 pixel-bank setters and 24,420–24,442 sampler setters per frame relative to immediate bind and restore. The calculation counts one avoided restore and one avoided bind per reuse. It does not measure total driver time. The longest observed run since device creation was 371–373 draws. Every in-window material mismatch was a sampler mismatch, so the bank could potentially remain live through these transitions if sampler states are tracked independently.

## Earlier x86 check

| Calibrated stock x86 metric | Launch 1 | Launch 2 |
|---|---:|---:|
| Sampled frames / actual refusals counted | 14 / 35,924 | 14 / 35,771 |
| Timed refusals / detectable before range | 4,477 / 4,470 | 4,460 / 4,449 |
| Elapsed µs / scheduled CPU cycles per refusal | 0.253 / 899 | 0.273 / 952 |
| Estimated elapsed ms across refusals per frame | 0.650 | 0.698 |
| Portion after the proposed check in ms/frame | 0.358 | 0.392 |
| Early check with handoff classification, µs/refusal | 0.058 | 0.053 |
| Actual mesh and constant-bank handoffs | 358 | 399 |
| Early positive with a provably empty handoff | 3,841 | 3,855 |
| Handoff conflicts in that subset | 0 | 0 |

Across both launches the cache result was already known for 8,919 of 8,937 timed refusals. The more restrictive check identified 7,696 (86.1%) as independent of geometry publication. All 757 observed mesh and bank handoffs fell outside that subset. The probe also fired on 509 calls that subsequently exited by another route. The x86 build preserves the original control flow. A release trial of an early return would need to limit it to the independent subset and measure the cost of checking successful draws as well.

## Uncapped release timing

The private-desktop release comparison used the same staged x64 DLL and assets for every launch. The benchmark explicitly enabled retention only for the two middle launches. The enabled arm includes its counters and a cumulative log line every 31 frames. General render profiling was off in both arms. The client rendered in the background for every in-window focus sample. Separate worktrees were building or running graphics fixtures on this host.

| Launch order | Retention | Present p50 / p95, ms | Complete intervals | Mean host CPU in marker |
|---|---|---:|---:|---:|
| 1 | Off | 33.08 / 36.17 | 300 | 22.7% |
| 2 | On | 38.21 / 43.28 | 260 | 48.0% |
| 3 | On | 38.52 / 45.37 | 255 | 54.3% |
| 4 | Off | 43.05 / 48.08 | 229 | 54.2% |

The two control medians span 9.97 ms and enclose both enabled medians. Reversing the comparison changes the sign. The data support the reduction in state writes, but cannot establish a frame-time improvement. Retention remains opt-in. The x86 diagnostic build leaves the real refusal and handoff in their original positions.

## Correctness

The Windows GPU fixture used the production claim/park methods on both x64 and x86 with two real shader pairs, four poses and two index ranges. Color, coverage, normals, material output and four depth-equality readbacks matched byte for byte. A midpoint observer forced two binding transactions and saw the original state. The independent mock backend covered twelve consecutive draws, mixed-range getters, foreign writes, ordinary draws, raw access, state blocks, a failed restore and a retry. The strict source suite passed all 38 tests. The timestamp and normal-refusal tests also passed.

## Earlier candidates retested

The frozen viewport and sparse-register candidates each used their own release control. Values below are Present p50 / p95 in milliseconds in launch order. Host sampling found other clients or compilers in all 16 marker windows. The viewport controls ran on the interactive desktop. The sparse x64 block used the interactive desktop and the sparse x86 block used a private desktop.

| Candidate | ABI | Order | First | Second | Third | Fourth |
|---|---|---|---:|---:|---:|---:|
| Viewport writes | x64 | A B B A | 37.50 / 44.63 | 32.35 / 34.96 | 32.81 / 37.53 | 36.47 / 41.04 |
| Viewport writes | x86 | B A A B | 37.56 / 42.09 | 41.60 / 51.54 | 50.59 / 60.22 | 43.56 / 62.14 |
| Sparse vertex registers | x64 | A B B A | 38.81 / 49.49 | 32.50 / 35.90 | 42.50 / 47.24 | 39.67 / 55.65 |
| Sparse vertex registers | x86 | B A A B | 44.04 / 89.32 | 48.69 / 55.96 | 40.00 / 44.90 | 41.51 / 44.99 |

All 45 entries in the saved test queue completed. This includes the two earlier constant-bank GPU oracles, four 4K targeted shader launches, four x86 sampler/control pairs, the affinity and register diagnostics, stack classification and a 1080p control. The instrumented and release comparisons of the new candidate ran separately.

- **x64 physical GPU intervals.** The 4K captures yielded 21 complete in-window native groups with 16–18 calls. With 18 calls and 968 triangles, two timing-only groups measured 0.07 and 3.12 ms inside the physical draws. The largest interval sum in any group was 4.51 ms. Two draws contributed 1.355 and 1.330 ms to that sum. All 283 individual draws from the passing-sample runs had `samplesKnown=0`. The profiler disables its own occlusion queries once the game creates an occlusion query. Pixel counts therefore provide no evidence for the spikes. The 1080p control gave 0.09 and 1.56 ms for two groups of 16 calls and 960 triangles. The historical 32–33-call group remains unresolved at draw granularity.
- **Stock x86 phases.** All four main-thread captures were verified inside the server marker. They contained 296 stack samples total. Animation occupied 8.2–23.2% of sampled wall time, draw-list assembly 4.1–6.7% and visibility 0–2.7%. The four captures covered 119–125, 168–170, 120–122 and 190–192 complete Present intervals respectively. These proportions include waits attributed to the sampled stack.
- **CPU placement.** The stock 32-logical-processor mask and the 16-logical-processor 96 MiB L3 mask were verified through the end marker for all eight launches. With the same baseline DLL, x86 p50 was 50.61 and 47.40 ms on the stock mask versus 37.09 and 34.02 ms on the smaller mask. On x64 the smaller mask reduced p50 to 41.11–44.15 ms from 45.66–46.09 ms, while p95 rose to 51.68–61.78 ms from 49.71–50.57 ms. Host contention limits transfer to an idle machine.
- **Vertex uploads.** The two x64 diagnostic frames in each arm issued 2,549 writes. The baseline uploaded 285,432–285,453 rows and the sparse candidate uploaded 284,802–284,816. Submission ranged from 2.58 to 2.77 ms for the baseline and 2.48 to 4.60 ms for the candidate. On x86 the sampled workloads differed (390 versus 423 writes), which prevents a matched cost-per-frame comparison.
- **Material submission fixture.** On x64 the production bank/sampler implementation saved a median paired 0.239 µs per group of four variant-29 draws and 0.182 µs for variant 19 (8/8 and 7/8 faster pairs). The corresponding x86 component differences were 0.041 and 0.031 µs (6/8 and 5/8). The x86 gameplay optimization remains disabled. The fixture measures CPU submission to DXVK with fixed geometry and verifies the resulting images after every arm.

## Reproduction files

The final strict architecture run passed all 80 tests with zero skips, including the Windows prepare-worker watchdog and renderer-assets DLL checks. The first run passed 79 but skipped the assets check because only the x86 profiling DLL was staged. The full suite was rerun after building the release x86 DLL. The complete device-mirror harness also passed its optimized, ASan/UBSan, TSan and counterfactual checks.

The study's `out/study` directory contains the cleanly applicable patch, raw per-launch results and captured configuration hashes. `unlimited/material-results.json` contains the uncapped comparison. `checklist-results.json` contains the earlier candidates, per-draw GPU timings, affinity records and sampled x86 phases. The application test verified the patch against the clean base index and reversed it against the measured files. Source identity for the final builds is `6c536f99b3f497154839e311f4678b2fc0d74727b82e3098116b7ed8b41c32ba`.

For the x64 release comparison, the benchmark matched all 25 staged file hashes across the four launches, including the executable, proxy, DXVK, assets, INIs and fixture add-on. The graphics configuration and roster hashes also matched. The same check matched all 23 staged files in each paired stock x86 capture.

The [crowd128 measurement data](investigations/evidence/dx9-crowd128-20261202) contain the launch summaries, input hashes, marker-bounded Present intervals and renderer counters. `material-four-draw.json` describes the four-draw prototype and `material-uncapped.json` records the uncapped proxy. The draw censuses, phase records and viewport results cover the earlier comparisons. In `present-intervals.csv` the capture column identifies the study, launch and scene for every interval. Host process lists are reduced to executable names.

To repeat the x64 comparison, set `$client`, `$runtime64` and `$dxvk64` to the fixture client, staged release runtime and matching backend. Launch from the repository root with a fresh output directory for each arm. Omit `--m2-material-runs` for the control. Use a staged profiling DLL and add `--render-profile` for a separate diagnostic capture.

```powershell
python scripts/benchmark_gameplay.py --case x64-dxvk --scene crowd128 --effects 1 --resolution 3840x2160 --desktop private --present-intervals --m2-material-runs --runtime $runtime64 --backend $dxvk64 --client $client --timeout 140 --output out/repeat-x64-on-01
```

For the independent output check, set `$humanFixture` to the directory containing the prepared stock `human-0.mesh`. Run with each architecture's backend.

```powershell
python tests/test_model_normal_native_gpu.py --material-ownership --x64 --fixture $humanFixture --backend $dxvk64 --output out/ownership-x64
python tests/test_model_normal_native_gpu.py --material-ownership --fixture $humanFixture --backend $dxvk32 --output out/ownership-x86
```

## Verification on the integrated proxy

The viewport guard, material state changes and physical-draw profiler were built together at `d3564931`. Each architecture ran the 4K DXVK scene with 128 actors and zero foreground samples on a private Windows desktop. Both runs used the same graphics and roster hashes.

| Build | Observation inside the scene marker |
|---|---|
| x64 release, retention enabled | 471,882 reuses in 186 frames, or 2,537 per frame. All 44,826 material mismatches involved sampler changes. Restore failures were zero. |
| x86 profiling | 2,849 timed refusals in nine sampled frames. The early probe identified 2,844 of them. Of the timed refusals, 2,486 satisfied the independent early-refusal condition, with zero observed handoff conflicts. The MRT census captured three frames. |

Both standalone GPU checks matched all four render targets and the depth probes for variants 19 and 29. The separate viewport check reproduced the same pixels with 18 setters in place of 48 on each architecture. These integration runs used concurrent host work. The release timing comparison still needs an idle-host A/B. The [integration record](investigations/evidence/dx9-crowd128-20261202/integration.json) contains the proxy hashes, marker bounds and counters.
