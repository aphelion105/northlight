# D3D9 model replay storage on the stress route

## What changed

An exploratory x86 DXVK 3.2 profile on `5b6befcc` reached 1,426 model
replay packets in a sampled frame. Across 111 reports, 52,432 packets
used 33,560 distinct float banks.
Each bank holds 4 KiB of vertex shader constants. The model capture path
shares identical banks between consecutive packets.

The old pool returned packets in draw order and handed them back in reverse
order. A bank survived on the last borrower. The next frame could discard
that allocation on a shared draw and allocate a new one for a writer. The
renderer now retires each completed list in reverse so a repeating group
gets its writable bank back on the first draw. Submission order is unchanged.
Changes in visibility, selection or order can still cause allocations.

The pool also remembers how many idle packets have already released their
geometry and declaration storage. Any push clamps that count to the stack
size before appending. This includes rejected captures and packets released
after a worker settles. Each frame still enforces the current byte limit
over the entire pool, including idle float banks and record headers.

## How to reproduce

Use `aphelion105/northlight` main commit `5c5e6ef32d0cae590634224e5a4b102bb29e6476`
for the baseline (renderer source ID `7b878e0a33c5`) and add the replay pool
change for the candidate (source ID `597761a4d237`). Both include the shared
point shadow scheduler and the wide bloom changes from PR #75. The only
renderer source difference is in `src/world/world_renderer.h`.
Build the production proxy with `python scripts/build_renderer.py` for x86
or add `--x64` for the standalone AMD64 proxy. Keep each DLL with its own
asset bundle. Follow the [stress route](../stress-route.md) using
`--case x86-dxvk` or `--case x64-dxvk`, the matching packaged DXVK 3.2
backend, Tideglass, `--desktop interactive --resolution 1920x1080 --locale enGB
--stress-require-recovery --timeout 240`. The initial x86 diagnostic run
used `--render-profile --profile-updates --shader-top 8` in place of
`--stress-require-recovery`. All gameplay timings from the earlier revision
are excluded from the comparison.

Run `python tests/test_model_replay_pool.py --zig --benchmark` for the x86
component comparison. Add `--x64` for AMD64. The reference uses the prior
full scan and forward retirement on the same packet implementation. Each
arm starts with 1,400 free records, runs 128 frames with a fixed grouping
and checks the sum of the first float in each submitted bank. Exclude pair
zero and take the median of eight pairs with alternating order. These
measurements cover pool operations and synthetic constant writes only.

## Component results

| Active packets | x86 before / after, µs per frame | x64 before / after, µs per frame | Float bank allocations per 128 frames, both architectures |
|---|---:|---:|---:|
| 1,400 | 81.77 / 46.00 | 64.12 / 35.70 | 40,320 / 950 |
| 320 | 28.07 / 9.73 | 24.76 / 7.01 | 10,248 / 215 |
| 0 | 11.89 / 0.16 | 12.73 / 0.12 | 0 / 0 |

Both architectures produced the same checksums. With fixed grouping, the
updated pool allocated all the necessary float banks in the first frame.
The tests also cover rejected packets, a bank with a quarantined borrower,
a reduced byte cap, and a complete stack clear between trims.

## x86 gameplay

Four launches ran on a GeForce RTX 4090 with 128 NPCs, Quality, SDR,
1× MSAA, Tideglass enabled and frame skipping disabled. All used
background windows in ABBA order. All ten checkpoints passed the
recovery gate in each. The graphics hash, per-stop rosters and all
hashed runtime inputs except `d3d9.dll` matched. The table uses renderer
Present intervals with both endpoints in one checkpoint between ready and
departure. The uncovered column sums uncovered time in the individual
stationary and turn windows.

| Launch | Frames | p50 ms | p95 ms | p99 ms | Over 33.3 ms | Uncovered ms | Peak commit MiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| A1 baseline | 9,922 | 8.69 | 17.85 | 22.65 | 4 | 136 | 2,892 |
| B1 updated | 9,903 | 8.74 | 17.43 | 23.23 | 7 | 120 | 2,853 |
| B2 updated | 9,877 | 8.82 | 17.54 | 22.78 | 5 | 116 | 2,855 |
| A2 baseline | 10,099 | 8.53 | 17.24 | 21.72 | 3 | 118 | 2,865 |

Using unrounded values, p95 fell by 0.41 ms in the first pair and rose by
0.29 ms in the second. Baseline p95 varied by 0.60 ms. The candidate had
a higher p99 in both pairs, with 12 intervals over 33.3 ms in total versus
7 for the baseline. Elwynn was the slowest stop at p95 in every run.
The component saved about 36 µs per synthetic crowded frame on x86.
The full route did not demonstrate a consistent frame time improvement.

## x64 validation

The standalone x64 D3D9 proxy used the same updated renderer source as
x86. The local client had PE timestamp `0x6b0dd6ba` and SHA-256
`da1acf00a2960ceb40678d843c04c54b0db3f222fbe1e300b4a6e4397f200965`.
An exploratory run on `5b6befcc` had no matching build entry. GI recovered, but nine
stops lacked a directional shadow witness. The proxy logged
`known=0 readable=0`.

For the remaining runs, use `scripts/find_client_shadow_fields.py` with
the local executable and `--merge src/vklayer/northlight-client-builds.json`.
Save its JSON output as UTF-8 without a BOM under the same filename in
the x64 runtime. The local entry contained six code proofs. The benchmark
staged and hashed the supplied file. The proxy verified the build and
reported `known=1 readable=1`. The shipped catalog was unchanged.

On `5c5e6ef3` the Default sky run completed all ten stops. The strict
recovery gate failed at Felwood at 05:30. GI recovered 922 ms after
arrival. The final sample had `shadowGeometry=1 shadowLight=0 shadowOwner=0`.
When neither light is active, `nativeShadowReplacementReady()` returns
false. The renderer restored the client's configured shadow quality of 5.
The unlit route check still requires Northlight ownership. The same
failure occurred in both control and updated runs on `5b6befcc`.
The recovery check is unchanged.

With `CelestialStyle=1` (Forever) in a separate runtime copy, all ten
stops passed the same strict gate. At Felwood the first directional
shadow witness arrived after 1,032 ms. The graphics hash matched Default
and only `northlight-quality.ini` differed among the hashed inputs.
These are functional checks. No x64 gameplay speedup is inferred.

The source-linked x64 static library also built with the candidate
source ID. The source-linked game was not run. The Vulkan layer and
D3D11 renderer do not use the D3D9 model replay pool.
