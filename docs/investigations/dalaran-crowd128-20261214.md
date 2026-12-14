# Dalaran with 128 equipped characters

## Why Dalaran costs more

A dense formation keeps many animated bodies, materials and equipment pieces
in view at once. In the same camera at noon the indexed draw count grew
4.6 times between 8 and 128 characters. Frame submission took longer on
both sides of the command stream. With client frame synchronization enabled,
the game also waited for the replay thread to reach the event query.

| Profile sample | 8 characters | 128 characters |
| --- | ---: | ---: |
| Renderer FPS with profiling | 119.2 | 33.1 |
| Indexed draws per sampled frame | 1,234 | 5,679 |
| Recorded calls observed on replay | 5,997 | 23,529 |
| CPU geometry capture | 1.88 ms | 5.32 ms |
| CPU effect submission | 1.88 ms | 4.14 ms |
| Event wait | 5.82 ms | 14.37 ms |
| Portion before replay reached the event | 4.26 ms | 11.57 ms |

The timings are medians of sampled frames during the measured window
(10 samples for 8 characters, 3 for 128). The wait overlaps other work.
Adding these rows would double-count time. The 128-character control with
Northlight effects off reached 59.4 FPS on the reference DLL. It is excluded
from the Quality comparison.

## What changed

- When the radius includes every body and the quota keeps all of them,
  a confirmed attachment can find its previous body by identity. The
  lookup still tests position, distance, camera motion and deterministic
  tie order. Nearby player-group points remain eligible. The full grid
  handles misses, quota cuts and diagnostics.
- The additional native lighting bank now uses the active owners of the
  current binding generation. Consecutive identical inputs reuse the
  exact output. The cache compares the entire bank, view and camera
  and resets when bindings change. The base bank keeps all ambiguity
  witnesses.

An x86 differential run against the original selector covered 2,400 frames,
2,689,320 draws and 890,488 attachment decisions. Mean selector time fell
from 534.4 to 245.9 microseconds in this synthetic dense workload.
The in-tree test also compares the indexed and diagnostic grid paths while
the camera moves, samples disappear and the radius and quota change.

## Game measurements

Ryzen 9 9950X3D, GeForce RTX 4090, Windows, 32-bit client, native D3D9,
3840 × 2160, Quality, one sample, unlimited FPS. Reference DLL from
0.4.1 at `4dd7c6cf`. Both versions used the same executable, roster,
renderer settings and assets. Each fresh launch contributed ten seconds
of renderer Present intervals. Pooled FPS is the number of frames divided
by their combined duration. The benchmark records the client in the
background on the interactive desktop.

All four Quality runs used the default GI, directional shadows and fog settings.
The corresponding hotkey flags stayed on in every logged interval overlapping
the measurement. They do not prove that each pass ran on every frame. The
existing x86 memory guard applied its 800-yard view-distance cap on both
builds. Both also reported capture budget refusals.

| Build with `gxFixLag=1` | FPS by run | Pooled FPS | Mean frame | p95 frame |
| --- | --- | ---: | ---: | ---: |
| 0.4.1 | 35.74, 35.41 | 35.57 | 28.11 ms | 29.54 ms |
| Candidate | 36.85, 35.84 | 36.35 | 27.51 ms | 30.49 ms |

The order was candidate, reference, candidate, reference. Frame skipping
was off. The difference is small and the candidate's tail was worse.
These two pairs do not establish a reliable game speedup. Reaching 55 FPS
would require 18.18 ms per frame.

### Diagnostic controls

One change at a time on the candidate, with `gxFixLag=1` and the same
character formation. These single runs include changes to capture demand
and submission. The deltas overlap and cannot be summed.

| Disabled for diagnosis | FPS | Mean frame |
| --- | ---: | ---: |
| Actor shadows | 43.58 | 22.94 ms |
| Material detail | 40.62 | 24.62 ms |
| Local lights, equipment lights and point shadows | 40.25 | 24.84 ms |

A separate control requested all three changes together with world shadows
and GI disabled. The first launch experienced device resets and timed out.
A retry measured 45.02 FPS (22.21 ms). The startup quality log confirmed
the overrides, but the Present interval log still showed the GI and shadow
hotkey flags enabled. No diagnostic control counts toward the Quality target.

## Why visibility is worth measuring

The optional profiling DLL samples one in eight skinned indexed submissions.
It repeats each sampled draw with depth always passing and writes disabled.
This only measures the difference made by depth. It cannot separate a
nearer actor from the model's own earlier parts, terrain or a building.
It does not count distinct NPCs. Profile runs are excluded from FPS results.

In the final diagnostic build 3,541 of 5,852 paired submissions (60.5%)
produced no passing samples until depth comparison was relaxed. A further
118 produced none in either pass. The 12 sampled frames had no missing
results and no control count below the original. Three earlier diagnostic
runs measured 60.6%, 60.1% and 61.7% depth rejection.

| Draw state | Fully rejected by depth | Paired submissions |
| --- | ---: | ---: |
| Opaque | 2,400 | 4,181 |
| Alpha tested | 361 | 677 |
| Blended or depth writes off | 780 | 994 |

Only two of these 5,852 submissions had valid pose bounds in the hybrid
normal handoff at submission. The later shadow worker has additional
information which arrives after the camera draw.

| Later skinned submissions | Ready without flushing | Checks |
| ---: | ---: | ---: |
| 64 | 2,944 | 6,237 |
| 256 | 5,357 | 5,925 |
| 1,024 | 4,677 | 4,677 |
| 2,048 | 3,013 | 3,013 |

Availability was measured on separate frames without control repeats.
A query started around the original draw can inform later work. It arrives
too late to avoid submitting the original draw itself.

The probe leaves silhouettes, lights, shadow casters and original draw order
intact. Its counters never suppress draws. An occluded part can still cast a
visible shadow, supply light or participate in a later translucent pass.
Any future early rejection needs a conservative current-pose bound and
a valid current-frame depth test. An old zero-pixel result alone cannot
guarantee that a moving model remains hidden.

The next experiment should test groups of parts before their camera draws.
Use previous positions only to schedule conservative boxes for testing.
Before skipping a draw, verify that the current pose still fits inside the
tested box, the same depth surface remains valid, and the query has already
returned zero. Fall back to the original draw on a clear, a depth change
that can uncover the object, missing bounds or an unfinished query. Keep
shadow and light collection independent. Measure the cost of the tests
and compare silhouettes during camera motion before enabling any rejection.

## Stress coverage

The [stress command](../stress-route.md) runs Dalaran in a separate
process and requires both results. A different experiment transported
128 distinct creature and weapon models into the city in the same x86
process. On the reference build that failed in `M2Shared.cpp` after
Icecrown (6,714,256-byte allocation) and after Searing Gorge (5,853,616
bytes). The renderer had logged a largest free block of only 8 MiB near
both arrivals. The separate measurement covers the equipped formation.
It does not establish that the in-session city transfer is safe.
