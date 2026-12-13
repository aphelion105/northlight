# Ordered GameScene and model-normal instancing on Windows DXVK

## Current policy

On `0066934e`, the combined path is experimental. Enable it with
`NORTHLIGHT_DXVK_INSTANCING=1` or add `--dxvk-instancing` to a profiled
DXVK benchmark. Omit the option for the original default. The release
build with this switch has source ID `1bb00ba7d49e`. The time series
below used development builds with the experiment selected by default.
Both measured series reduced submissions. The last series had a higher
mean p95 (17.644 vs 16.995 ms), so automatic activation is deferred.

## Scope

Base commit `73727ffa` of `aphelion105/northlight:main` includes the shared
effect helpers and the GPU test architecture selector. The control already
includes the [capture changes](draw-capture-20261213.md), replay pool and GI
atlas updates. The architecture selector commit changed no renderer inputs.

With material detail enabled, opaque draws still use the material MRT path.
The additional GameScene path accepts adjacent indexed draws separated only
by vertex constant writes. The mirror must prove that alpha testing and
depth writes are enabled and blending is disabled. The device holds its
replay gate until submission. The existing shader, geometry, palette and
state proofs still apply. The receiver mark now includes all eight stencil
states. The first experiment tracked only three, so restoring the pass
operation or comparison function emptied the queue before it could batch.

Deferred model normals can use a separate instanced draw. If the compact
program covers a short prefix, the planner tests whether moving extra
vertex constants into the instance data admits a longer run. It chooses
that program only for a strict increase. Both paths preserve draw order.
No changes to sample counts, effect settings or actor visibility are needed.

## Matched x86 stress runs

Use DXVK 3.2 and the same Quality profile for each launch. Each run has
ten visits with 128 NPCs. Change the runtime and output paths per run.

```text
python scripts/benchmark_gameplay.py --case x86-dxvk --scene stress-route --desktop interactive --resolution 1920x1080 --timeout 240 --locale enGB --runtime RUNTIME --backend DXVK_X86_DLL --output OUTPUT --stress-require-recovery --render-profile --profile-updates --shader-top 8
```

A used renderer source ID `addec888d7dd` and B used `63d9b90e2847`.
The four reports matched on graphics settings, 1× MSAA, roster hashes,
profile options and runtime hashes other than the proxy. All passed the
recovery gate with zero foreground samples. The GPU was shared. RTX 4090
utilization immediately before each launch was 78%, 73%, 82% and 66%.

Select the last STRESS_RENDER tick at or before each renderer profile frame.
Keep frames between ready and departure with a positive capture timer and
a WORLD CPU capture replay sample. GameScene is the mean of the ten visit
medians in GPU frame samples. Present percentiles use every gameplay interval
reported by the stress route. All times are in milliseconds.

| Run | Profiles | GameScene | Present p50 | p95 | p99 | Longest |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| A1 | 74 | 6.953 | 8.536 | 19.055 | 25.660 | 373.110 |
| B1 | 81 | 6.144 | 8.492 | 17.445 | 21.854 | 74.689 |
| A2 | 76 | 6.048 | 8.741 | 18.056 | 22.688 | 56.301 |
| B2 | 80 | 6.002 | 8.035 | 17.909 | 22.654 | 69.306 |

The mean of the two launch medians changed from 8.639 to 8.264 ms.
Mean p95 changed from 18.556 to 17.677 ms. The second pair changed by
only 0.046 ms in GameScene and 0.147 ms at p95. The timing differences
are small relative to background load and run-to-run variation.

## Submission counts

| Run | GameScene queued | Batches | Singles | Saved | Normal packets in groups | Normal draws for groups |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| B1 | 6,078 | 701 | 427 | 4,950 | 1,140 | 290 |
| B2 | 5,761 | 751 | 229 | 4,781 | 1,153 | 300 |

In the 161 B profiles, GAME_INDEXED_PAIR recorded 11,839 eligible calls
and 2,108 submissions including singles (5.62× fewer calls). All 9,731
saved calls were alpha-tested. The same samples contained 189,763 logical
game draws. The savings represent 5.13% of that count. MODEL_NORMALS
palette instances recorded 2,293 packets in 590 draws (3.89× fewer calls
within those groups). The entire normal replay submitted 21,427 draws.
Neither path logged an instancing failure. The control reported zero palette batches.
These ratios measure submission counts. They do not predict frame rate.

## Final implementation and validation

The x86 and AMD64 validation build used source ID `1f5e9d1f378f`. After the timed x86
experiment, the device gained one Windows DXVK eligibility flag for both
process architectures. The mirror now explicitly checks gate ownership.
Rejected constant-only windows run on the ordinary path and skip redundant
lookahead until the end of the window. An express request ends the window.
The table above describes the measured x86 build before those refinements.

Run `test_model_normal_palette_gpu.py` with the matching DXVK DLL via
`--backend`, adding `--x64` for AMD64. The x86 and AMD64 fixtures matched
the scalar pixels for the four-pose prefix, separate index range, alpha
test, stencil operation changes and setup failures. Unknown raster states
and a recording state block reject the new automatic path. The native
model tests with `--crowd-mrt` and `--material-ownership` also passed on
both architectures with the stock crowd shader pairs. The crowd fixture
checks four targets and four depth probes. Independent live gameplay runs
have different animation phases and cannot establish pixel identity.

The AMD64 route needs a separate lighting check. In previous runs of both
the control and the optimized proxy with the default celestial profile,
the Felwood 05:30 sample reported shadowGeometry=1, shadowLight=0 and
shadowOwner=0. This fails the late shadow recovery check. A separate
AMD64 run with `CelestialStyle=1` in the staged runtime exercises that
checkpoint under an active light. Keep these profiles separate and leave
the installed settings unchanged. The Vulkan layer does not use this
D3D9 command stream.

## Repeat after the window changes and main update

The comparison below uses the validation build with the gate ownership
check and the fast rejection of repeated suffixes. The settings and
sampling rules match the first experiment. B4 failed the focus check
with 36 foreground samples out of 1,316 and was repeated as B5. The
accepted launches had zero foreground samples. The GPU was shared.

| Run | Profiles | GameScene ms | Present p50 ms | p95 ms | p99 ms | Longest ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| B3 | 77 | 5.605 | 8.693 | 17.345 | 22.551 | 54.472 |
| A3 | 80 | 5.919 | 8.671 | 17.135 | 21.611 | 63.986 |
| A4 | 81 | 6.089 | 7.881 | 16.854 | 21.325 | 63.412 |
| B5 | 81 | 6.089 | 8.180 | 17.943 | 23.062 | 65.646 |

The two B runs recorded 9,278 eligible GameScene calls in 158 profiles.
They submitted 1,197 batches and 710 singles (4.87× fewer calls). The 7,371
saved calls represent 3.88% of 190,067 logical game draws. Grouped model
normals took 576 submissions for 2,272 packets (3.94× fewer calls).
No palette or GameScene instancing failure was recorded. The averages
of run medians were 8.276 ms for A and 8.436 ms for B. These measurements
do not establish a repeatable frame rate improvement.

The subsequent main commits `9878d988` and `0066934e` updated GPU test
compilation, the test runner and the Vulkan client catalog. No proxy C++
or shader input changed. The new source ID `97c8707fc8db` includes the
updated paths module and client catalog. The measured DLLs above were
built before these two changes.

## Integration on main at `2ae4e954`

The additional instancing path stays opt-in. The submission counts above
describe the x86 route before the final shared-helper refactor. The
x64 DXVK compatibility check used a staged client build registration and
`CelestialStyle=1`. The default setup failed shadow recovery without the
registration. With the registration alone, the default celestial style
missed the Felwood dawn check on both the control and candidate. This is
a compatibility run with adjusted settings. It cannot establish stock
x64 recovery or a speedup.
