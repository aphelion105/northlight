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

### Early camera queries

The next probe uses three consecutive frames in each 31-frame period.
It rotates through one in eight skinned submissions. The first frame
projects padded rectangles from the current bone palette and resident mesh
data. The second tests each rectangle in advance. The third retests the
previous candidates in groups of up to eight, with a fresh query against
that frame's depth buffer. One visible sample disqualifies the group.
Each candidate must still fit inside its rectangle in screen space and
depth. The original draw runs with a separate verification query.

| Timed sample, 11 frames per stage | Individual | Preselected groups |
| --- | ---: | ---: |
| Sampled skinned submissions | 5,363 | 5,363 |
| Rectangles tested | 3,941 | 2,086 |
| Early queries | 3,941 | 305 |
| Median early queries per sampled frame | 358 | 28 |
| Confirmed zero-sample candidates | 2,086 | 2,002 |
| Visible candidates | 0 | 0 |
| Mean CPU time issuing queries and checking poses | 0.753 ms | 0.268 ms |

Preselection and grouping together reduced the query count by 12.9×.
The grouped pass identified 37.3% of the sampled submissions. These figures
exclude the planning frame and the independent verification queries. They
measure the sampled stages only. A second run with video confirmed 1,282
of 4,382 sampled submissions in the grouped pass with zero visible candidates.

### Frame-by-frame audit

The first experimental probe stretched parts of several characters across
the screen once every 31 frames. It still submitted all camera draws.
The failure coincided with the fixed-function rectangle pass, which switched
to transformed vertices and restored a D3D9 state block. Replacing that path
with a dedicated clip-space shader, a private dynamic vertex buffer and
explicit restoration of the changed state removed the symptom. The exact
state responsible was not isolated.

The renderer captured 310 consecutive pre-Present frames per run at half
the dimensions of the 4K back buffer. For each interior frame the offline
check counted pixels whose luma changed by at least 40 from both neighbors
while the neighbors differed by less than 12. Luma used integer weights
77, 150 and 29 for red, green and blue divided by 256. The first and last
frames have only one neighbor. All comparisons used raw frames before
video encoding. These recordings are excluded from FPS comparisons.

| Pass | Renderer frames | Large flashes | Peak transient pixels |
| --- | --- | ---: | ---: |
| Original fixed-function probe | 1987–2296 | 10 | 479,490 |
| Isolated shader pass | 1956–2265 | 0 | 1,272 |
| Isolated pass with grouped queries | 1894–2203 | 0 | 1,826 |
| Experimental camera draw rejection | 1734–2043 | 0 | 1,277 |

The first two runs used the same diagnostic binary with the probe path
switched between launches. The old pass failed on video indices 4, 35, 66,
97, 128, 159, 190, 221, 252 and 283, starting at index zero. Each affected
at least 448,263 pixels. The replacement kept the same probe cadence.
The last recording skipped 161,994 camera submissions across 302 frames.
These checks cover the reported transient in the stationary view. They
cannot establish image parity during camera motion or detect every small
or persistent change.

The automated video check samples one pixel in each 8 × 8 tile. Its 5%
threshold flagged all ten frames above and no others. The three corrected
recordings peaked at 20, 29 and 23 transient samples out of 32,400.

### Cost of skipping camera draws

A separate experimental DLL tested actual rejection after geometry capture
and before camera submission. It refreshed individual proposals every 64
frames, tested groups in the intervening frames and rechecked the current
pose before rejection. Shadow and light capture stayed active. This version
did not include the independent verification queries. It is excluded from
the shipping and diagnostic paths.

Both modes used the same profiling DLL, native x86 Quality settings and
`gxFixLag=1` with video off. The order was rejection, control, rejection,
control. The second control stalled after a device reset and was repeated.
The table uses renderer intervals from the four completed runs only.

| Trial | FPS by run | Pooled FPS | Mean frame | p95 frame |
| --- | --- | ---: | ---: | ---: |
| Control | 35.58, 34.51 | 35.04 | 28.54 ms | 30.76 ms |
| Reject camera draws | 35.54, 36.47 | 36.00 | 27.78 ms | 30.07 ms |

Across 719 timed frames the experiment skipped 598,472 of 2,801,739
eligible submissions (21.4%). It issued 166 early queries per frame on
average. The first pair was essentially tied. The second favored rejection.
The pooled 0.76 ms difference is too small to establish a reliable win.
Even the faster run is far from 18.18 ms. The next comparison should
separate pose preparation from submission and reuse existing pose work
before adding more queries. Moving rejection ahead of capture would need
independent evidence that no other consumer needs the geometry.

### Moving rejection ahead of material preparation

The next experiment preserved world capture and equipment lights, but
tested the current pose before material and model-normal preparation.
It used known vertex constants directly when available, reduced query
lead from 256 to 128 submissions, halved the batch size to 384 and refreshed
the list every 128 frames. The diagnostic control submitted the original
geometry. Every thirteenth frame it measured the original draws selected
for rejection. All 28,825 sampled candidates in the timed window had zero
passing samples. Another 310-frame recording with rejection active had
no large flash and peaked at 1,749 transient pixels.

| Before material preparation | FPS by run | Pooled FPS | Mean frame | p95 frame |
| --- | --- | ---: | ---: | ---: |
| Control | 35.89, 36.90 | 36.40 | 27.48 ms | 30.21 ms |
| Reject camera draws | 34.91, 37.16 | 36.04 | 27.75 ms | 30.08 ms |

Rejection skipped 631,045 of 2,805,837 eligible calls. The number of
skipped calls overstates the savings. In the first pair, sampled material
visits fell from 5,511 to 4,477 per frame. Refusals also fell from 3,125
to 2,266. The number of fused draws stayed at 44. Most of the visits
eliminated had already taken a short path. In the other pair the visit
count fell by 756 and refusals fell by 587. A checks-only run stalled after
device resets. Its retry reached 36.03 FPS. Launch-to-launch variation
was larger than the pooled difference.

### Separating test cost from the work avoided

The final cost experiment switched modes within three launches. It used
the cheap envelope path for grouped retests. After the first 16 frames of
each 128-frame cycle, the renderer rotated four modes in seven-frame
segments. The first two intervals of each segment were excluded to reduce
queue carryover. Each matched set contained five intervals from each mode.
The table includes 31 complete sets and 155 intervals per mode.

| Mode | Mean Present interval | FPS equivalent |
| --- | ---: | ---: |
| No early work | 28.497 ms | 35.09 |
| Perform checks, draw everything | 29.575 ms | 33.81 |
| Skip material, normal and camera submission | 28.411 ms | 35.20 |
| Also exit after shadow and light collection | 28.175 ms | 35.49 |

The earliest exit skipped 154,337 of 604,034 eligible calls (25.6%).
It avoided 1.399 ms relative to checking and drawing everything. The
checks themselves added 1.077 ms relative to doing no early work. That
left 0.322 ms, with a shorter interval in 23 of 31 matched sets. Including
the first two intervals reduced the difference to 0.230 ms across 30
complete sets. The modes shared query history. Neither estimate includes
periodic refresh or establishes standalone production FPS.

Six planning frames averaged 31.87 ms and six individual test frames
averaged 31.49 ms. They also affect frame pacing. At the observed rate,
even free tests would save much less than the 10.32 ms needed to reach
55 FPS from the matched baseline. The next step is to measure expensive
shadow and lighting work independently of camera visibility.

A recording of the earliest exit skipped 71,638 calls across 306 of 310
frames during warmup and the timed run. It had no large single-frame
change and peaked at 1,481 transient pixels. The stationary view does not
test moving-camera disocclusion, small missing details or shadow parity.
This first version kept pre-material checks and independent verification
in the profiler and ran all original draws.

In a final run of the retained pre-material probe, 235 grouped queries
covered 1,571 rectangles. Of 5,357 sampled submissions, 1,514 passed
all checks and independent GPU verification. No proposed skip produced
a visible sample. None depended on a mesh captured later in that draw.
Mean grouped issue and check time was 0.189 ms per sampled frame versus
0.654 ms for individual tests. The sampled workload and the full-rate
experiment have different costs and coverage.

### Moving the decision to indexed submission

The next experiment rejected camera work on entry to
`DrawIndexedPrimitive`, before setting up the material, normal and draw
wrappers. The shadow and lighting paths still received the source.
In a separate timing run 427,477 of 1,434,067 eligible calls were
skipped. On grouped frames the renderer retained about 194 shadow
packets for 1,181 skips. Issuing queries took 0.079 ms, confirming
geometry and pose took 0.893 ms and the retained work took 0.286 ms.
Rechecking immutable mesh identity, buffer ranges and revisions reduced
the middle figure to 0.742 ms on a similar run. It did not establish
a standalone FPS increase.

A second comparison used three launches and the same four-way rotation
described above. The 32 complete sets below contain 160 intervals per
mode. The last row uses the first version of the single-index evaluator.

| Mode | Mean Present interval | FPS equivalent |
| --- | ---: | ---: |
| No early work | 28.384 ms | 35.23 |
| Checks only | 29.166 ms | 34.29 |
| Reject on entry | 28.038 ms | 35.67 |
| Reject on entry with geometry and palette reuse | 27.906 ms | 35.83 |

The last mode skipped 151,413 of 623,643 eligible submissions. It saved
0.478 ms against the control and won 27 of 32 sets. Its additional gain
against the previous entry path was uncertain at 0.132 ms and 17 wins.
Including transitions gave 0.546 ms against control across 31 sets.
Eight refresh pairs suggest another 0.053 ms per frame averaged over
the cycle. The table excludes those pairs. It is a stage comparison.

Two 310-frame recordings included 90,508 and 73,088 skips. The largest
one-frame changes were 1,866 and 1,851 pixels. Neither recording showed
the earlier geometry flash. They include warmup and are excluded from
the FPS comparison.

### Full-rate entry trial

The profiling DLL now provides two explicit entry modes. They share the
same geometry and camera checks. `verify` issues an independent query for
each proposed skip on every thirteenth frame. `cull` takes the early
return. The ordinary survey and the production proxy keep every camera
submission. A separate shared optimization avoids copying the 225-row
palette when shader literals touch no referenced bone. It includes
zero-weight lanes and leaves the original scheduling rules intact.

The first version counted only an inner submission callback. One frame
had 808 proposals and 723 callback results. The benchmark failed. The
replacement measures the entire indexed call, including alternate paths.
Three independent verification runs then confirmed 32,538, 27,264 and
25,101 decisions across 78 audited frames. All returned zero samples.
The other frames in those launches are unaudited. The ordinary sampled
probe independently confirmed 1,573 proposals with 238 grouped queries.

A third recording covered frames 1707–2016 with 92,353 actual skips
across 306 frames. The peak one-frame change affected 2,009 pixels in
the 1920 × 1080 copy. Inspection of the peak and both neighbors showed
a blue equipment effect. The stationary test cannot establish parity
during camera motion or rule out subtle changes to shadow coverage.

The table uses fresh ten-second launches and includes all refresh frames.
Each pair used one profiling DLL with identical settings, asset hashes,
camera, character roster, frame synchronization and Present timing. Pairs 3 and 4 used a rebuild
with stricter logging and recording guards. The only difference within
a pair was whether the camera shortcut was requested.

| Pair | Order | Control FPS | Cull FPS | Control ms | Cull ms | Eligible calls skipped |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 1 | Control first | 36.58 | 38.83 | 27.340 | 25.755 | 29.3% |
| 2 | Control first | 36.52 | 36.00 | 27.384 | 27.776 | 23.6% |
| 3 | Cull first | 36.09 | 35.85 | 27.705 | 27.892 | 24.3% |
| 4 | Cull first | 36.52 | 38.62 | 27.382 | 25.891 | 23.6% |
| Pooled | 8 launches | 36.43 | 37.33 | 27.452 | 26.791 | 25.3% |

Pooled p95 changed from 29.272 to 29.113 ms. The average saving was
0.662 ms, with only two wins in four pairs. This does not establish a
reliable improvement or meet the 18.18 ms target. The shortcut skipped
1,468,458 of 5,814,690 eligible camera calls. World capture retained
235,247 packets from these calls. Camera visibility cannot exclude
their shadows or equipment lighting.

The material profiler sampled 77 control frames and 78 culling frames.
Mean material visits fell from 5,515 to 4,511 per sampled frame. Normal
map refusals fell from 3,135 to 2,305. The drop in refusals accounts for
about 83% of the difference in visits. These counters compare frame totals and
cannot identify individual draws. The remaining work includes command recording,
animation, state changes, world capture and light-space rendering. The
producer records commands before the replay thread has current depth.
Using last frame's visibility there could drop newly visible geometry.

## Light and shadow culling

The control was the production x86 build at `6514146a`. Both experiments
kept the camera query shortcut off. All eight launches used native D3D9,
3840 × 2160, Quality, one sample, unlimited FPS, `gxFixLag=1`, effects
enabled, noon and 128 equipped actors. Only the DLL differed in the runtime
manifest. Each launch contributed ten seconds of Present intervals.

| Experiment and order | Control FPS | Candidate FPS | Pooled control ms | Pooled candidate ms | p95 ms, control / candidate |
| --- | --- | --- | ---: | ---: | ---: |
| Light bounds, binding index and shadow palette, ABBA | 36.88, 37.30 | 38.01, 35.88 | 26.964 | 27.066 | 28.240 / 28.353 |
| Also index attachment cells, BAAB | 37.74, 36.84 | 38.27, 35.59 | 26.814 | 27.075 | 29.018 / 29.545 |

The second experiment pooled 745 control frames at 37.29 FPS and 737
candidate frames at 36.93 FPS. Both experiments won one pair and lost one.
Neither establishes a frame-time improvement. Keep the work experimental.

- A light crossing the near plane can still have a one-sided screen
  bound. The same conservative test limits direct light and glow and
  can exclude a fully offscreen light before allocating its shadow cube.
  The adversarial x86 test retained 19,766,061 possible lit pixels.
- Native light slots search nearby X cells, then apply the original position,
  source, color, attenuation and uniqueness checks. In a synthetic line of
  64 sources the index visited 448 candidates instead of 28,672. There were
  6,944 comparisons against exhaustive lookup across all tested sizes.
  A missing cube still permits RGB ownership, including extra slots.
- A shader literal outside the single-bone palette and projection can leave
  the packet eligible for instancing. Projection overrides, referenced bone
  rows and cutouts keep the fallback. The GPU test compared 32 cases with
  individual draws, including six faces and 100 actors.
- When every body casts, the selector needs proximity links only to the
  player's group. In 125 indexed frames the synthetic crowd omitted 89,372
  links relative to the diagnostic grid. The full 180-frame sequence agreed
  on caster decisions, body identities and attachment state across motion,
  missing samples, radius cuts and quota changes.

The separate common-cascade prototype test failed its comparison against
the old resolve on both `6514146a` and the candidate. At shape 1, phase 1,
the measured difference was 0.000021848 against a 0.000020 limit. The
prototype comparison itself reported zero changed pixels. The threshold
is unchanged.

## What the Forever client reveals

The local Forever 1.60.1.71427 executable has SHA-256
`29f3c0aacbafc8e7d80d22776c59b21b46fb843cf17f84d7f563c613ad70e351`.
The installed graphics log reports D3D12 and SM6. The configuration
requests four 2048-pixel cascades, soft shadows, cascade blending and an
entity shadow fade scale of 40. The evidence below comes from renderer
labels and read-only inspection of local CASC packages. No live Forever
frame or matched Dalaran benchmark was obtained. No shader payloads are
included in this report.

| Area | Evidence in this build | Limit on interpretation |
| --- | --- | --- |
| Visibility | The executable exposes `sceneOcclusionEnable`, `occlusionMaxJobs` and `worldViewCullMaxJobs`, a software scene occlusion buffer, deferred occlusion mesh work and an M2 occlusion query label. | These paths exist. Their defaults, invocation order and per-character coverage are unknown. |
| Skinning | All three recovered SM6 programs in FileDataID 3166137 use groups of 64 threads, read model vertices and a shadow palette of up to 256 transforms and write a separate position buffer. | Reuse of transformed positions is possible. How often it occurs is unknown. |
| Shadows | FileDataID 2991129 yielded 33 vertex programs. 24 declare blend weights and indices, 16 declare an instance ID. The sets can overlap. Two of four programs in 2990917 sample alpha and discard. Package 2990918 has a separate shadow mask and cascade data. | Both direct skinning and instancing are available. The program inventory cannot count draws or establish which passes run. |
| Local light and fog | The fog scattering program in 6227848 uses 8 × 8 × 1 groups, clustered light data, 192-byte records and a list limit of 32. The client also contains local light, volume injection, temporal fog and particle update shaders. | The list limit applies to this fog shader. It does not establish a general limit on scene lights. |

The offline reader recovered 21 of 25 requested packages. Missing packages
are inconclusive. The [earlier fog investigation](forever-fog-renderer-investigation.md)
describes the volume stages in build 70888.

### Where to look in Northlight

The profiling control used the same view at `6514146a`. Medians below
cover three sampled replay frames and four event samples during Presents
2392–2760. Timers overlap. Profiling added an estimated 1.62 ms of clock
overhead per sampled frame. These numbers do not replace production FPS.

| Scope | Median |
| --- | ---: |
| Observed replay calls | 23,551 |
| All indexed replay calls, elapsed CPU time | 13.37 ms |
| M2 family, 4,007 indexed calls | 7.52 ms |
| Original M2 submissions inside that scope | 0.64 ms |
| Scene draw preparation across all families | 11.20 ms |
| Geometry capture across all families | 5.43 ms |
| Client event wait / queued work before replay reached the event | 14.65 / 11.61 ms |
| Near shadow replays / actor shadow GPU intervals | 0.299 / 0.264 ms |
| Local light / point shadow GPU intervals | 0.189 / 0.000 ms |

At frame 2667 every one of 1,494 skinned shadow candidates survived.
The near cascade had 173 repeated meshes and zero exact mesh-and-pose
repeats. Camera occlusion cannot safely remove their shadows. The native
light pass examined 14,940 slots, with 322 draws handing off RGB ownership
and no cube submissions. The control did not exercise active point cube
rendering. Its GPU costs cannot predict savings in a lamp-heavy scene.

The strongest lead is the repeated work surrounding M2 submission on
the replay thread. A frame needs about 8.63 ms less time to reach 55 FPS
from the second control. First split the M2 wrapper by state preparation,
material eligibility, mesh capture, pose capture and extra submissions.
Then test sharing immutable per-pose work before the draw wrappers,
with independent camera, light and shadow consumers. Preserve material,
alpha, animation and buffer-generation boundaries. A software visibility
test only helps if it runs before enough of those costs and leaves every
required shadow and light observation intact.

### Offscreen query packing and pose reuse

The x86 profiling DLL used a hidden window for the native D3D9 HAL.
The game stayed on an inactive desktop. Every launch recorded zero
foreground samples. All runs used the same DLL, assets, stationary noon
view, roster of 128 equipped actors, 3840 × 2160, Quality, one sample,
uncapped frame rates and `gxFixLag=1`. Frame interval samples reported GI,
shadows and fog enabled. Compare within this series only. A hidden
presentation target can change driver scheduling.

The worker experiment uses translation from the first palette matrix
to group nearby submissions with a common root. This is a hint, so
different characters may share a group. Workers operate on copied
rectangles and do not read client buffers. A nearer rectangle or an
overlapping pair can cover a farther one within the same query. The
test works on query coverage, without rasterizing character triangles
on the CPU. Late individual answers only seed future proposals. A
missing worker result falls back to the original packing.

At indexed entry a ready zero is checked before material eligibility.
The current mesh, buffer generations, projection, pose enclosure and
depth state must still match. The original order of game draws is
unchanged. Hidden casters and emitters retain their own consumers.
The shadow worker can transform an accepted view-space enclosure
instead of evaluating the same deformation again. Single-bone packets
keep their original instancing metadata.

In a separate verification run all 23,168 audited calls in 27 sampled
frames passed zero pixels. No audited answers were unknown. The audit
kept all original draws. It covers this camera and the sampled frames
only. It cannot certify image parity during camera motion.

The six timing launches ran in A, B, C, C, B, A order with verification
and recording disabled. Pooled FPS uses total renderer intervals divided
by their total duration.

| Mode | FPS by run | Pooled FPS | Mean frame | p95 frame |
| --- | --- | ---: | ---: | ---: |
| A. Control | 36.67, 35.65 | 36.16 | 27.65 ms | 30.53 ms |
| B. Entry alone | 36.12, 36.36 | 36.24 | 27.59 ms | 30.51 ms |
| C. Entry with worker planning | 35.44, 35.72 | 35.58 | 28.11 ms | 32.09 ms |

Across 711 timed frames C removed 237,745 of 874,506 query rectangles
(27.2%). It still submitted 175 queries per frame. It skipped 635,814 of
2,769,611 eligible camera draws (23.0%) and passed 112,364 validated poses
to retained packets. The replay worker converted 105,696 eligible bounds
across material and camera inputs. Each count measures submissions. One
character can generate many submissions.

B issued 161 queries and skipped 849 calls per frame. C skipped 894.
Packing saved geometry inside queries, but the larger proposal set and
the recurring refresh still required more queries. The measured mean
intervals for C were 32.53 ms on planning frames, 30.73 ms on individual
tests and 28.06 ms on grouped frames. The grouped frames alone still
missed the 18.18 ms target.

The sampled material counters explain why the number of skipped calls
overstates the benefit. A averaged 5,511 visits and 3,160 refusals per
sampled frame. C averaged 4,573 and 2,378. Of 938 fewer visits, 782
were accounted for by fewer refusals. Only about 156 fewer visits went
past that check. Material fusion also varied between launches in B.
The sample means do not measure the cost of individual calls.

There was no demonstrated speedup. The mean interval for C was 0.45 ms
longer than A, within the variation between control launches. Its p95
was also higher. Keep the experiment in the profiling build. A more
useful cost target is repeated state and capture work on the surviving
material paths, including the packets needed by shadow and light passes.

### Rejecting unavailable normal maps before state setup

The next experiment isolated material admission with camera rejection
disabled. A compiled skinned shader in normal-only mode is eligible when
the full-size scene target and diffuse binding are known, the cache
cannot build a missing normal map, and the range check has no remaining
mesh, pose or constant-bank handoff. The early return precedes the
seven raster state reads and pixel shader lookup. Native submission,
normal receivers, independent shadows and lights keep their usual paths.
The shortcut is opt-in in the x86 profiling DLL.

An initial verification launch stopped advancing during scene loading.
It was terminated before timing. A repeat on the same DLL kept every
original path over 357 timed frames. Of 824,837 predicted exits, 819,204
ended in a normal map refusal and 5,633 exited even earlier. There were
zero successful material captures or downstream handoffs among the
predictions. This is a branch audit for a stationary crowd. It does not
compare the final color or depth buffers.

Three further launches used the same private desktop setup, native
D3D9, Quality, 4K, no frame cap and `gxFixLag=1`. Every complete pair
contained 16 regular frames and 16 with early admission. Discarding
the first three intervals from each arm reduced queue carryover.

| Launch | Complete pairs | Regular | Early admission | Faster pairs |
| --- | ---: | ---: | ---: | ---: |
| 1 | 10 | 28.084 ms | 27.862 ms | 6 |
| 2 | 10 | 28.952 ms | 28.862 ms | 4 |
| 3 | 9 | 29.301 ms | 28.940 ms | 6 |
| Pooled | 29 | 28.761 ms | 28.541 ms | 16 |

Across all 525 active frames the shortcut skipped 1,187,841 material
checks, about 2,263 per frame. The matched sample included 377 intervals
per arm. The difference was 0.220 ms (34.77 to 35.04 FPS equivalent).
Keeping transition frames gave 0.205 ms. With only 16 of 29 pairs faster
and the 95th percentile moving from 31.02 to 30.58 ms, these data do
not establish a reliable production gain. The remaining gap to 55 FPS
is about 10.36 ms. Skipping unsuccessful material calls alone cannot
close that gap.

### Sharing current skin intervals with the shadow worker

The Forever M2 compute shader writes deformed positions for reuse.
For D3D9 we tested the same idea at the CPU boundary between material
admission and shadow replay. This experiment shares three view-space
intervals with their rounding errors and the exact palette range for
one draw. It does not import shader code or cache a pose across frames.
The material pass keeps its aligned bounds. The shadow worker applies
its own inverse view to the intermediate intervals, preserving the
ordinary replay projection. Transforming the final rounded material
box would produce different bounds.

The first weighted-only attempt had zero matches in 329 timed frames.
The second used the skin kernel classification and matched about one
packet per frame. Only 334 of the 14,692 received packets shared the
same mesh object. Separately retained snapshots can represent the same
draw. The final trial accepts an identical owner or the complete tracked
source key and equal vertex count. It also checks the shader, declaration,
held constant epoch and patch mode. Single-bone attachments qualify only
when a single typed group supplies the entire interval. Other inputs
take the usual worker path. The camera, hybrid material and normal passes
never consume the new intervals.

On the private desktop, the final verification ran the regular worker
for all 337 timed frames. All 96,120 comparisons matched bit for bit
across six bounds and all three palette fields. No timed reference was
missing. This checks the inputs to shadow and light culling. It does not
establish full-frame image parity.

Three launches alternated regular and reuse blocks on the same x86
profiling DLL. They used native D3D9, Quality, 3840 × 2160, one sample,
128 equipped actors, no frame cap and `gxFixLag=1`. The camera stayed
fixed. Camera rejection and early material admission were disabled.
GI, fog and shadows stayed enabled. As above, discard three transition
intervals from each 16-frame block and use only complete pairs.

| Launch | Complete pairs | Regular | Shared intervals | Faster pairs |
| --- | ---: | ---: | ---: | ---: |
| 1 | 10 | 28.836 ms | 28.714 ms | 4 |
| 2 | 9 | 28.959 ms | 28.813 ms | 5 |
| 3 | 9 | 29.273 ms | 28.859 ms | 8 |
| Pooled | 28 | 29.016 ms | 28.792 ms | 17 |

Across 518 active frames, 143,225 replay packets reused intervals
(276.5 per frame). The 364 matched intervals per arm give 34.46 and
34.73 FPS equivalent. The 95th percentile fell from 31.01 to 30.54 ms.
Keeping all transition intervals reduced the difference from 0.224 to
0.191 ms. The result is too small to enable in production. This work
mainly relieves the asynchronous bounds worker. It leaves the original
M2 submissions and their per-draw setup in place. The gap to 55 FPS
is still 10.61 ms per frame.

### Packing adjacent opaque shadow casters

The x86 profiling build can combine different single-influence meshes
into one indexed draw. It keeps triangle order and uses the existing
palette shader. Up to 16 adjacent parts share 82 bones (246 float4
rows). Only positions, rebased bone indices and triangle indices are
cached. Each draw uploads the current transforms. Unsupported casters,
cutouts, capacity limits and allocation failures retain the usual path.
The cache has a 12 MiB limit and uploads at most 1 MiB per frame.

The offscreen verification checked 158,223 packets over 315 measured
frames with no mismatches. The native x86 GPU fixture compared all R32F
shadow pixels against ordinary draws. Both disjoint and overlapping
casters matched exactly when the second render reused the geometry and
changed the transforms. This fixture covers the shadow pass only.

With the same private Dalaran setup, three 16-frame block comparisons
gave 30 complete pairs and 390 intervals per arm after trimming. The
regular path measured 28.203 ms (35.46 FPS) and batching measured
27.978 ms (35.74 FPS). Batching won 20 pairs. The p95 intervals were
31.00 and 30.49 ms. Including transitions gave a 0.199 ms difference.

The candidate combined 284,172 packets into 19,601 draws over 533 active
frames. Of these draws, 18,884 used cached geometry. The actual change
was smaller because the control already instances identical parts and
merges index ranges. Physical directional draws averaged 1,198 in the
control and 1,110 with batching. The small timing difference does not
justify a production default.

### Packing four-influence casters

The weighted path keeps the original shadow shader, 48-byte declaration,
index order and every vertex attribute except the four matrix addresses.
It remaps all four lanes, including indices with zero weight. The analyzer
distinguishes direct reads from relative reads. It reserves registers from
the first shader literal in the palette onward. One live shader defined
c247, leaving 72 available bones. A mesh referencing a reserved register
keeps its ordinary draw. Capture, culling and material order are unchanged.

The private x86 D3D9 audit verified 280,156 packet mappings in 229 frames,
including 166,937 weighted packets. The separate native GPU fixture compared
R32F images for three weighted meshes, then changed the middle mesh's pose
to overlap another mesh. Both images matched the individual draws exactly.
This tests the shadow pass on the fixture. It cannot certify every game pose.

Each row below covers three private Dalaran launches with 128 equipped
actors, 4K Quality, MSAA 1, all effects enabled, uncapped and `gxFixLag=1`.
Within each DLL, alternate 16-frame blocks and discard the first three
intervals of each block. Draw and upload counts use the whole active arm.

| Page policy | Matched pairs | Physical draws, control / trial | Uploads per trial frame | Present ms, control / trial | Trial wins |
| --- | ---: | ---: | ---: | ---: | ---: |
| Evict oldest | 30 | 1,167 / 825 | 8.91 | 28.732 / 29.021 | 9 |
| Retain recently used pages | 28 | 1,183 / 823 | 4.39 | 28.904 / 28.951 | 10 |
| Also reuse mesh layouts by verified identity | 30 | 1,150 / 819 | 2.91 | 28.632 / 28.696 | 13 |

The last policy scanned 50,488 of 510,590 requested layouts. With 390
intervals per arm the average was **34.93 / 34.85 FPS**, p95 was
30.232 / 30.634 ms. Reducing the number of shadow submissions by 29%
did not improve the frame interval. Keep the experiment in the profiler.

### Repeated indexed state in the native client

An offscreen 4K Quality census with the x86 profiling DLL sampled five
complete frames inside Presents 2789–3134. The table shows medians.
Each observation is a pair of adjacent triangle-list calls with known,
matching vertex and pixel shader hashes. The census rejects stream
publication boundaries and any intervening commands except vertex
constant writes. It counts the second draw once, even in longer runs.

| Observation | Per frame |
| --- | ---: |
| All indexed draws | 5,652 |
| Matching neighbors | 2,232 |
| No intervening commands | 587 |
| Writes starting at c31 or above only | 830 |
| At least one write starting below c31 | 813 |
| Matching range and base vertex | 1,206 |
| At least one fused material output in the pair | 67 |
| Time in the second calls, including profiling | 4.059 ms |

These are all-scene counts. The last row includes necessary draw work.
It is an upper bound on the time available inside those calls. Shader
hashes cannot certify buffer contents, transparency or light ownership.
The low material count explains why a census of fused draws alone missed
most opportunities to share setup.

### Combining camera, material and pose admission

The private x86 profiler can now exercise the three decisions together.
An audit keeps all camera and material submissions and evaluates both pose
paths. Only the run mode takes the shortcuts. Both modes require complete
frame reports for all three stages and the query planner.

The first audit covered 319 frames. All 22,350 audited camera draws passed
zero samples. All 749,894 material proposals ended before any capture or
handoff. All 86,971 pose bounds matched the reference. These counts refer
to different stages and overlap. Adding them would overstate the saving.

A separate normal MRT experiment tried to resume the last compatible
shader pair and auxiliary attachment in one call. It handled 2,328 of
2,955 writes per frame. Thirty paired blocks across three launches gave
28.600 ms for the existing path and 28.454 ms for the shortcut. One launch
favored the existing path. The shortcut was removed.

### Query coverage and frame timing

On one planning frame, 3,408 projected boxes yielded only 2,902 queries.
The lead window accounted for 122 boxes. The first 384 proposals fell
outside the active depth band. Starting the sequence in the world viewport
yielded 3,301 issued queries from 3,301 proposals after the 128-draw lead.
The planner now clips projected bounds and their prediction margins to the
viewport. It reshuffles unsuccessful groups so a visible part need not
prevent the same seven neighbors from being rejected next frame. Every
skip still requires a current GPU result and containment of the current
pose. The client draw order stays intact.

For each row, four independent launches used a single profiling DLL with
the same runtime, settings, roster and stationary route. The control left
all experimental switches off. The candidate combined grouped camera
queries, early material admission and pose reuse. Both kept all effects
on at 4K Quality, one sample, unlimited FPS and `gxFixLag=1` on native
D3D9. These measurements used the hidden host on a private desktop.

| Trial | Order | Frames control / candidate | Pooled FPS | Mean ms | p95 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Combined | BAAB | 687 / 717 | 34.39 → 35.91 | 29.080 → 27.851 | 30.869 → 29.931 |
| World start, edge clipping and regrouping | ABBA | 694 / 709 | 34.73 → 35.50 | 28.791 → 28.170 | 30.647 → 30.656 |
| Positive support, first series | BAAB | 675 / 717 | 33.80 → 35.89 | 29.586 → 27.867 | 30.765 → 30.748 |
| Positive support, repeat | ABBA | 695 / 718 | 34.78 → 35.94 | 28.757 → 27.826 | 30.633 → 30.591 |

In the last two series, the camera envelope used only positive influences
to expand each bone's position range. Zero-weight indices still take part
in revision checks, literal handling, palette reads and arithmetic safety
checks. The camera keeps this tighter interval private. Weighted shadow
packets retain their original bounds calculation.

Across those eight launches, 1,679,724 of 5,591,949 eligible camera draws
were skipped (30.0%). Of these, 320,175 still entered the shadow capture.
The first control had a 280.11 ms frame. Including all intervals gave
34.29 → 35.91 FPS. Median frame time changed from 28.65 to 27.59 ms.
The repeat alone saved 0.93 ms. The series compare the combined treatment
against the ordinary path. They cannot isolate the effect of tighter
bounds or establish a production speedup. No production switch was changed.

The first two positive-support audits verified 31,694 and 27,628 camera
decisions with no passing samples. The worker's production budget left
10 and 8 pose references unavailable. The combined audit now retries
missing references with the original captured mesh, shader metadata and
constant bank in a separate bounded cache. These results can never
replace live worker output. Unresolved comparisons fail the combined audit.

The next 4K audit confirmed 27,391 zero-sample decisions and matched all
79,078 offered poses. No retry was needed inside that timing window.
The retry path ran during warmup and has a test for cancelled work.

A separate private run recorded 310 consecutive 1920 × 1080 frames from
the 4K back buffer. It included 93,443 camera skips. The largest one-frame
luma change that reverted in both neighbors was 34 of 32,400 grid samples.
A second pass over every pixel in the 308 interior frames peaked at 1,723
of 2,073,600 pixels (0.083%) on frame 2370. This rules out a large flash
under that test. Smaller or sustained defects and moving cameras require
further checks. Recording is excluded from FPS comparisons.

## Opaque model submission on December 15

The private x86 trial separates a common opaque model route from the
general draw dispatcher. A normal-only material with no pending work can
keep its original shader. A depth writer before the first overlay can
take the ordinary coverage path. Both decisions depend on the current
draw. The trial keeps the native light, normal and canopy operations,
the original indexed draw and the separate shadow work.

The combined audit observed the ordinary path for all 983,360 proposals,
confirmed 33,091 camera decisions and checked 41,429 pose references.
The ordinary-path check covers control flow and submission counts.
It cannot establish image equivalence on its own.

Three private 4K launches alternated 16-frame control and submission
blocks without camera culling. Trimming three frames at each end left
390 Present intervals per arm. The shortcut won 26 of 30 pairs. Mean
time fell from 29.971 to 29.322 ms, with p95 falling from 31.717 to
31.255 ms. Keeping the edges gave 29.979 and 29.353 ms respectively.

Four separate launches in candidate, control, control, candidate order
tested the combination with the camera, admission and pose pipeline.
The two controls measured 33.38 and 33.71 FPS. The candidates measured
33.52 and 34.91 FPS. Pooled throughput rose from 33.55 to 34.21 FPS
(670 and 684 intervals), with p95 of 31.714 and 31.669 ms. Camera skips
remove work that the submission shortcut would otherwise accelerate.
The two savings overlap. These are profiling results only.

A separate 310-frame recording included 846,028 direct submissions.
The largest isolated luma transient across 308 interior frames covered
1,994 of 2,073,600 pixels (0.0962%) on frame 2148. The same limitations
on small or persistent defects apply. Recording time is excluded.

## Native submission before world lighting

The x86 D3D9 command stream spends part of the client's event wait
draining queued work and another part waiting on the GPU. The two
intervals need different remedies. To keep the GPU busy during CPU
preparation of shadow draws, the replay thread can submit the completed
ambient occlusion work before entering the world pass.

The first private experiment alternated four sites in balanced 16-frame
blocks. Each group visited each site once. Three launches provided 14
complete groups and 140 central frames per site, with the combined
camera, pose, admission and opaque model trials enabled.

| Submission hint | Frame ms | Queue ms | Pending GPU ms | Hint CPU ms |
| --- | ---: | ---: | ---: | ---: |
| None | 28.064 | 8.448 | 4.953 | 0 |
| Indexed draw 3,200 | 28.121 | 8.413 | 5.007 | 0.015 |
| Before the depth resolve | 28.461 | 8.458 | 5.078 | 0.022 |
| Before world lighting | 27.117 | 8.460 | 4.067 | 0.020 |

In another 15 groups, a single hint before world lighting reduced
28.116 ms to 27.164 ms. A second hint after shadows gave 27.246 ms.
Placing it after temporal lighting gave 26.836 ms, winning 11 of 15
full-block comparisons against one hint. This variant needs another
query and more validation. The retained path uses one hint.

The native path requires a streamed x86 device, inactive HDR, at least
4,096 draws in the current frame and sustained GPU and replay waits.
It first checks the previous presentation event without a flush. Only
a completed event can be reused. A pending event or error keeps the
original pacing path. The game still waits for its own event. DXVK
keeps its existing terrain and depth boundaries.

Eight independent launches compared the retained policy with the
previous profiling DLL, using no other trial flags. Only d3d9.dll
differed in the recorded runtime manifest. The two orders were BAAB
and ABBA with B as the candidate. Averages include every measured
Present interval, including the initial ground map work.

| Series | Control FPS | Candidate FPS | Mean ms saved |
| --- | ---: | ---: | ---: |
| BAAB | 33.585 | 34.434 | 0.735 |
| ABBA | 33.444 | 35.002 | 1.331 |
| Pooled (1,338 / 1,386 intervals) | 33.514 | 34.718 | 1.035 |

Pooled p95 fell from 31.666 to 30.810 ms. The longest interval rose
from 34.612 to 36.959 ms. The profiling DLL hosts the private desktop.
These measurements exercise the default logic in that build.

All eight launches reported an owned water reflection preparation
failure on the generic terrain texture. The profiled view had zero
water mask draws. This comparison cannot validate reflections. A separate
Tideglass input profile showed about 1 ms of ground queries per frame
while filling the height grid. Once full, the entire sampled input work
took about 0.03 ms. The work budget and resolution are unchanged.

## Default opaque routing with native submission timing

The retained fast path accepts only a streamed native x86 draw with a
known hybrid normal shader matching the current skinned vertex shader.
Normal-only material mode, opaque depth writes, inactive coverage and
the absence of prepared replacement geometry are required. The proxy
checks the current bindings again before submitting. The verification
run agreed with the ordinary path for all 1,090,174 proposals.

Four private launches without profiling options compared the previous
DLL with the default shortcut in BAAB order. The controls averaged
35.067 FPS over 700 intervals, the candidates 35.617 over 711.
Mean time fell from 28.517 to 28.076 ms. The longest interval was
31.474 ms on the controls and 33.495 ms on the candidates.

Three same-DLL launches alternated the route every 16 frames. The
shortcut won 26 of 29 complete pairs after trimming three intervals at
the start of each arm. Mean time fell from 29.265 to 28.516 ms (377
intervals per arm). Including transitions gave 29.251 and 28.544 ms.

A separate recording kept all original camera draws. The packet
shortcut alternated every 16 frames and handled 483,148 submissions.
The mean absolute luma difference between neighboring frames was 0.969
on 19 switches and 0.991 on the other 289 comparisons (8-bit luma).
The largest isolated transient covered 1,675 of 2,073,600 pixels at
frame 2200, away from a switch. This detects abrupt changes. Small
localized differences and persistent errors still need separate checks.

A separate experiment stored up to 108 constant rows per camera slot.
Of 280,242 checked palettes, 60,574 matched exactly and all reused
bounds matched a fresh calculation. Two launches with 11 paired blocks
each showed no consistent interval saving and both had higher p95.
The cache was removed.

## Starting shadow bounds at capture

The last capture in a stable crowd is early enough to run the bounds
worker while the client is still drawing. The previous packet count
triggers a prediction. The worker takes current meshes, poses and view
data. The previous player mask supplies only a scheduling priority.
Selection can still drop actors or inject rigid props. A changed count,
view, player mask, frame number or any packet removal discards the job.
The renderer then gathers the selected list normally. In particular,
a dropped actor and an added prop cannot cancel each other out in the
count check.

Three private-desktop launches alternated 16-frame blocks on native
x86 D3D9. All 545 early jobs were accepted. The mean join wait went
from 0.5671 ms to 0.0001 ms. The timing windows covered Dalaran at noon
with 128 equipped actors, 4K Quality, MSAA 1, all switches enabled,
unlimited FPS and `gxFixLag=1`. The client still waited for its own
completion event.

| Comparison | Intervals per arm | Mean ms | P95 ms | Present FPS |
| --- | ---: | ---: | ---: | ---: |
| 30 pairs, first three intervals per block excluded | 390 | 28.267 → 27.534 | 30.214 → 29.506 | 35.38 → 36.32 |
| 30 pairs, all intervals | 480 | 28.237 → 27.542 | 30.190 → 29.495 | 35.41 → 36.31 |
| Independent launches, ABBA | 712 / 723 | 28.069 → 27.631 | 29.949 → 29.573 | 35.63 → 36.19 |

The independent launches compared the default paths at `2fd3223f` and
the guarded implementation. The profiling DLL hosted the hidden client.
Camera rejection and additional material and pose trials were off. A
second worker running actor selection on a copy of the history saved
0.575 ms including early bounds across 30 trimmed pairs. The retained
version keeps the selection on the replay thread.

A separate verification launch kept the original draws and checked
32,915 camera decisions and 87,310 pose transfers. No checked hidden
candidate was visible or unresolved and no pose conflicted.
A 310-frame recording with camera rejection enabled skipped 378,591
draws during the timing window. The largest isolated luma transient
across the 308 interior frames covered 2,011 of 2,073,600 pixels at
frame 2094. This check is sensitive to large single-frame flashes.
It cannot rule out small defects or sustained motion errors. Video
timing is excluded from all FPS figures.

## Native capture decisions for blended and opaque geometry

Equipment emitters and native shadows are observed before capture. The
streamed x86 proxy can then choose a shorter capture route when the
render thread owns known raster state. A blended draw without depth writes
has no model-normal output. It skips capture only if it cannot prepare
material geometry, initialize hybrid normals, update remembered world
props or contribute a detail shadow. Water, diagnostics, shader recovery
and ambiguous state retain the complete route.

For a skinned opaque receiver, the current full-size scene, known diffuse
texture and exhausted normal-map build allowance can prove a cache miss.
The decision also requires an already compiled normal-only variant with
no geometry, pose or constant handoff left to publish. It arms the original
normal output and sends this draw through the existing world publisher.
Both routes keep original camera submissions, coverage and local lights.

An instrumented build ran the usual path for 357 timed frames. It found
581,650 eligible blended submissions and 796,349 opaque ones. There were
zero unexpected material, normal or mesh handoffs. Three independent
launches alternating 16-frame blocks yielded 31 complete pairs. Omitting
the first three intervals per block gave 403 samples per arm, 27.798 vs
27.342 ms and 27 wins. Including transitions gave 27.763 vs 27.313 ms.
The smaller change for blended draws alone averaged 0.119 ms in 32 pairs.

The final route uses the shared world publisher. Eight private launches
compared it with the previous default (f8e9248f), without trial flags,
recording or RenderProfile. Native x86 D3D9, Quality, all effect switches,
4K, MSAA 1, uncapped, `gxFixLag=1`, stationary noon view and 128 equipped
actors were checked on both arms. Only Dalaran was run.

| Order (B = candidate) | Control FPS | Candidate FPS | Mean ms saved |
| --- | ---: | ---: | ---: |
| BAAB | 36.227 | 36.315 | 0.067 |
| ABBA | 36.033 | 36.953 | 0.692 |
| All 1,443 / 1,463 Present intervals | 36.130 | 36.634 | 0.381 |

Pooled p95 decreased from 29.600 to 29.463 ms. One of the four adjacent
comparisons went the other way. Treat this as a modest saving with
substantial run-to-run variation. These are measurements of default
logic in the private desktop profiling binary.

A separate diagnostic found a pre-existing gap in particle emission.
Equipment lighting was active. In one control, none of 128 particle
probes contributed a light. In two samples, 131 of 144 failed index reads
had exact data in the dynamic upload cache. A temporary CPU-only fallback
restored eight particle lights in a sample. Its follow-up in a separate
build increased mean frame time by 1.11 ms over ten paired blocks.
The timing comparison above excludes this experiment. Effect switches
alone cannot certify full emitter or reflection coverage.

### Spreading out camera query refreshes

A private experiment replaced the two full refresh frames every 128
frames with a rotating set of up to 32 draw positions. New proposals had
individual depth tests, separate from established groups. All 37,057
sampled proposals produced zero visible samples when the original draws
were submitted. The audit's peak query count fell from 3,279 to 259.
In a separate BAAB timing series with actual culling, the average number
of camera submissions skipped per frame changed from 1,208 to 1,232.
Mean Present FPS fell from 37.60 to 36.37. The experiment was removed.

### Overlapping actor selection with the remaining scene draws

The native x86 renderer now starts a second job when it dispatches the
early bounds calculation. The replay thread copies the current prepared
skinned draws and the selection history for the worker.
The worker runs the same radius, attachment and
budget policy as the serial path. Only the replay thread can publish its
result. It checks the frame, capture order and count, preparation serial,
eye, pivot, radius, budget and floating-point mode. A late capture or
changed input keeps the serial selection. Pressure, reset and teardown
drain the job before releasing its storage.

One audit under memory pressure took the fallback for the entire run.
In a separate run, all 361 measured frames used the worker. A serial
reference initialized with the same history agreed on 593,845 draw
decisions and 371,108 actor groups, including the player, attachment and
outside-radius classifications. An actor group is a group of draw calls.
The scene had 128 equipped characters.

Three paired timing runs alternated 16-frame blocks. With the first
three intervals of each block excluded, 31 pairs averaged 27.188 ms
serial and 27.089 ms speculative. The worker won only 13 pairs. A second
build measured the selection directly. Serial selection averaged 278 µs.
With the worker, copying the inputs took 21 µs. The worker ran for
274 µs and the join took less than 1 µs. All 181 measured jobs were
complete by the join. The larger 791 µs observation in the earlier
renderer profile included the diagnostic work.

Eight separate launches used default logic without trial switches or
RenderProfile. The private x86 client ran native D3D9 with 128 equipped
characters, 4K Quality, one sample, the effects enabled, both frame caps
at zero and `gxFixLag=1`. The control used `02fa3cab`.

| Order | Control FPS | Worker FPS | Control p95 ms | Worker p95 ms |
| --- | ---: | ---: | ---: | ---: |
| BAAB | 36.83 | 37.17 | 28.84 | 28.59 |
| ABBA | 37.074 | 37.076 | 28.74 | 28.65 |
| Pooled (1,475 / 1,484 intervals) | 36.95 | 37.12 | 28.83 | 28.62 |

The CPU work moved off the replay thread. The second series showed
almost identical throughput, so the small pooled FPS increase may be
noise. These runs remain below 55 FPS.

A separate private recording enabled the combined camera, material and
pose trial. It skipped 439,499 camera submissions during the timed window.
Across 310 downsampled 1920 × 1080 frames the peak transient count was
1,832 pixels in frame 2266. The busiest region in frames 2265–2267 showed
animated equipment and moving glow with intact character silhouettes.
This stationary-camera check cannot exclude small or sustained errors.

### Rejecting unchanged local light work

The eight-light shader was already bound for the measured model draws.
During 369 measured frames, about 3,085 extra-bank handoffs per frame
reached the lighting check. Only 267 of them changed constants on average.
There were no vertex shader swaps to combine with normal output.

The streamed native x86 path now tests a full model bank when none of the
base lights match. The existing owner calculation supplies both the test
and any replacement RGB values. Reuse requires identical c236–246, view
and camera bits within one binding generation. A hit avoids the receiver
and raster checks only if ownership leaves the RGB values intact. Limited
banks, terrain, private materials, missing mirror rows, nested ownership
and diagnostic draws retain the full path. Equipment emitters, shadows
and the original draw are independent of this decision.

An instrumented run compared 3,342,549 predicted unchanged handoffs with
the normal submission across the launch, with zero disagreements.
The timed window averaged 2,574 confirmed handoffs per frame. In three
further launches, alternating 16-frame blocks yielded 31 complete pairs.
Excluding the first three frames per block left 403 intervals per arm.
The shortcut won 21 pairs and reduced mean time from 27.562 to 27.386 ms.

Four separate private launches compared the default path with `73bb7352`
in candidate, control, control, candidate order. All used native x86 D3D9,
3840 × 2160, Quality, one sample, unlimited FPS, `gxFixLag=1`, effects
enabled, the stationary noon camera and 128 equipped actors. No recording,
RenderProfile or camera culling trial was active.

| Version | Present intervals | FPS | Mean ms | Median ms | p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control | 738 | 36.994 | 27.032 | 26.795 | 28.620 |
| Shared light decision | 750 | 37.538 | 26.639 | 26.508 | 28.419 |

Both experiments favored the shortcut. Their different effect sizes
make the exact gain uncertain. Neither result reaches 55 FPS.

### Routing opaque world triangles after capture

The x86 native stream can classify a triangle list once after geometry
capture and sky composition. A known world viewport excludes sky layers
and sky flashes. Both blob actions need blending, and Tideglass needs a
strip or a pending surface. Particle routing must separately prove that
the blend state rejects emission. Unknown state, weather, pending water,
HDR and diagnostics keep the ordinary checks. World markers, spell
hazards, stencil marks, actor AO and the native submission still run.

A diagnostic build followed the full route for all 4,753,394 proposals
and found no unexpected claims, sky captures, particles or water work.
During the 363 measured frames it proposed 3,439 calls per frame and
3,409 of those still required a stencil mask. Three private launches
alternating 16-frame blocks yielded 31 pairs, with 23 wins and 403
central Present intervals per arm. Mean time fell from 27.271 to 26.970 ms.

The independent builds used the same private 4K native x86 Quality
conditions as the local light comparison, with no experimental switches.
In control, candidate, candidate, control order the runs measured
37.42, 38.01, 37.89 and 36.74 FPS.

| Version | Present intervals | FPS | Mean ms | Median ms | p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Control (`c8bf2319`) | 741 | 37.084 | 26.966 | 26.640 | 29.276 |
| Opaque world route | 758 | 37.950 | 26.350 | 26.169 | 28.058 |

Both orders favored the new route. The control builds varied between
launches, so the two adjacent experiments cannot be added together.

### Retaining the active model programs and normal target

The opaque indexed route can reuse a pair of shaders that Northlight has
already installed for color and normals. The x86 device must own the
mirror exclusively, with the same depth, color, viewport, slot-one
target and shader identities. The light variant must already support all
eight slots. A material operation, pending normal work, canopy override,
unsupported depth or alpha state, or extra receiver work keeps the full
submission path. The permission is consumed once. Each draw still uses
the current pose, light constants, stencil and geometry.

A diagnostic build checked the real vertex shader, pixel shader and
slot-one target at 2,246,400 proposed submissions. All matched. In
three private launches with alternating 16-frame blocks, 31 of 34
pairs favored the shortcut. The 442 central intervals per arm averaged
25.897 and 25.339 ms. Two subsequent draws with changed skin poses in
the native D3D9 fixture reproduced the original color and normal bytes.
The fixture also rejects an incompatible depth or alpha state.

Four independent launches in candidate, control, control, candidate
order gave 39.37, 38.29, 38.15 and 40.41 FPS. The pooled result moved
from 38.218 to 39.891 FPS. After making the permission single-use and
fixing spell accounting, we reversed the order and repeated the test.
Both series used the default path on the private desktop, with 128
equipped actors, 3840 × 2160, Quality, one sample, native x86 D3D9,
`gxFixLag=1`, effects enabled and no cap or experimental switches.

| Series | Control / candidate intervals | FPS | Mean ms | p95 ms |
| --- | ---: | ---: | ---: | ---: |
| First, BAAB | 763 / 797 | 38.218 → 39.891 | 26.166 → 25.068 | 29.655 → 27.246 |
| Single-use guard, ABBA | 568 / 586 | 28.412 → 29.333 | 35.197 → 34.092 | 41.417 → 39.900 |

The second series measured 29.10, 29.84, 28.83 and 27.72 FPS.
System-wide CPU usage samples reached 67–73% during this repeat.
Both adjacent pairs favored the candidate. Keep the two series separate
because the control slowed substantially between them.

### Deferred spells during camera visibility checks

An initial video run failed its diagnostic check. An individual sample
proposed 114 rejections, but only 104 had a physical draw in that
transaction. The spell layer had queued some of the work. The probe now
records an explicitly deferred spell separately and withdraws its
proposal, including any rectangle prepared for the packed query. It
still requires a completed zero-sample witness for every remaining
candidate. The full-rate trial excludes possible read-only spell draws
before rejection.

A disposable build shortened the probe period from 31 to 9 frames to
force overlap. The timed window contained 16 deferred individual and
11 deferred packed proposals. All 4,597 individual and 4,286 packed
candidates completed with zero visible samples and zero errors. The
normal period remains 31 frames.

Two further private recordings each covered 310 frames at 1920 × 1080
from the 4K scene. The full-rate audit verified 26,170 proposals with
zero visible, unknown or failed results. The largest one-frame luma
transient in this recording covered 2,601 pixels (0.125%). Adjacent
frames showed equipment glow and armor motion. No large transient
deformation was observed in this stationary view. Video runs are
excluded from timing comparisons.

### Follow-up tests with the retained shaders

These private trials used the same Dalaran scene and settings. The
first two changes were removed. Both microbenchmarks compare the inner
13 Presents of alternating 16-frame blocks. They do not measure release
throughput.

* A shorter route through the name stencil checked 3.2 million draws
  against physical D3D9 state. The previous stencil delta was sufficient
  for 2,092,559 calls. No state mismatch was observed. It won 14 of
  23 pairs. The mean advantage was 0.53 ms under high CPU load and the
  last launch was effectively tied.
* A copy census found about 27.7 MiB per frame in calls of 64 bytes or
  more from frequently used sites. The replay-side range cache copied
  about 4 MiB. A trial reserved contiguous storage for dynamic uploads,
  recording only written intervals after DISCARD. In the first design a
  warmup-dependent admission test rarely admitted the busy buffers.
  Revised admission kept the cache size stable through about 1,190 writes
  per frame. A separate audit compared the bytes with the command source.
  Mean time moved from 24.858 to 24.780 ms, with 16 wins in 36 pairs.
  The extra retained memory was hard to justify.

A second diagnostic measured command submission and the camera trial
together. The baseline uses the default renderer and the candidate enables
only the entry test and query planner. Both record the same timing marks.

| Path | Intervals | Mean FPS | Median ms | p95 ms |
| --- | ---: | ---: | ---: | ---: |
| Baseline | 793 | 39.694 | 25.040 | 27.235 |
| Camera trial | 795 | 39.811 | 24.734 | 29.198 |

The two candidate runs skipped 886,596 of the eligible calls, averaging
1,115 of 3,898 per frame. They retained 154,537 shadow captures. The
early test improved the median but the tail got slower. The worst frame
took 34.47 ms compared with 29.80 ms in the control. This is insufficient
evidence to enable the trial by default.

### Read-only overlays

Classifying the default indexed commands in the same scene showed
about 1,135 blended WMO and 661 blended model calls per frame. With the
camera trial enabled only 99 blended calls per frame were hidden in the
sampled windows. The opaque model path and the overlay path need
different proofs.

On streamed native x86, the capture planner already knows when a
read-only blended layer needs no material or world capture. Wall parallax
materials 3, 5 and 6 require depth writes. Normal-only models have no
parallax or displacement to prepare. The device checks the original
vertex program and depth state again after spell processing. It keeps
effect coverage, scene tracing, lighting and the final material and
canopy submission. A pending material, a private shader, a change in
ownership or an unrecognized draw falls back to the full route.

A read-only non-terrain layer cannot own the native local light bank.
After refreshing the current light bindings, the renderer can omit the
bank match when no shadow cube is active. Terrain, private materials,
nested owners and lighting diagnostics keep the original path.

A diagnostic build retained the complete path while checking 2,550,000
material submissions and 800,000 final light ownership decisions. No
unexpected shader substitutions or ownership changes were observed.
Three private launches alternated the shortcut in 16-frame blocks.
The inner 13 intervals averaged 24.816 ms before and 24.591 ms after
(468 intervals per arm, 24 wins in 36 pairs). All three trials favored
the shortcut on average.


Separate x86 DLLs then ran on the private desktop without trial switches.
In both launch orders A is the retained shader build and B adds read-only
overlays. All eight runs kept the same 128 equipped actors, 4K Quality,
one sample, native D3D9, no caps and gxFixLag enabled.

| Launch order | A FPS | B FPS | A intervals | B intervals |
| --- | ---: | ---: | ---: | ---: |
| BAAB | 40.142 | 40.371 | 802 | 806 |
| ABBA | 40.158 | 41.075 | 802 | 820 |
| Pooled | 40.150 | 40.723 | 1,604 | 1,626 |

Pooled mean Present time moved from 24.907 to 24.556 ms. The median
moved from 24.834 to 24.529 ms and p95 from 26.913 to 26.357 ms.
The maximum increased from 33.342 to 34.338 ms. Individual runs overlap.
The measured reduction is small and the scene still needs another
6.37 ms per frame to average 55 FPS.

### Timing without per-draw probes

The stock release DLL could not create a display device on the inactive
desktop. The x86 profile DLL supplies a hidden HAL host. A separate
`--offscreen` build now compiles that host with the regular optimized draw
path and no profiling probes. The release build and the package checks
stay separate. A first launch at the same settings produced 403 Present
intervals at 40.333 FPS. This is a timing control. Cross-build differences
from a single launch do not establish an optimization.

### Repeating model light and stencil state

A trial reused a previous decision only after proving that the base and
extra model light banks were unchanged, using write serials for c17–27
and c236–246. Any clock reset, binding rebuild or camera change discarded
the proof. The model still captured its equipment emitters and shadow
geometry, and the original draw still ran. Of three million passive
submissions on the main path, 2,092,824 had unchanged light inputs.
Tracking whole 16-register blocks would have found 1,651,410. A write
to c31, the first palette register, touches the same block as c17.

No prediction disagreed with the reference. In three private launches,
the inner 13 intervals of each 16-frame block gave 25.342 vs 25.238 ms.
Only 18 of 34 pairs favored the shortcut. The median paired advantage
was 0.019 ms. The interval based on resampling pairs spanned both
signs. This did not justify adding a separate serial to the production
constant clock.

The next experiment combined the light check with a shorter path for
opaque model draws that reused the name stencil. A current unmark run
already contains the logical and physical stencil values. After the draw,
only an unchanged device with exactly one successful native submission
can reuse those differences. Other successful submissions recompute
them, and failures restore the earlier state. A private audit checked
3,500,000 submissions with no errors and found 2,232,879 reusable
deltas. The combined trial won 25 of 35 pairs over three launches.
The inner 13 intervals averaged 24.622 vs 24.322 ms, with a median
advantage of 0.347 ms per pair. Keeping all 16 yielded 24.634 vs
24.333 ms. The two paths shared the same optimized offscreen binary.

The independent candidate used the existing 16-register clock blocks
instead of adding a new register clock. Each extra invalidation sends a
draw through the original light lookup. The check is restricted to the
native streamed model path with eight light slots. It does not apply to
terrain, private programs, nested ownership, coverage substitutions or
diagnostic submissions.

For the independent comparison A is the offscreen control and B adds
both changes. The first ABBA attempt measured 41.211 vs 42.278 FPS.
Its first control entered memory pressure at frame 1556 with 392 MiB
of available virtual address space. The guard still limited memory at
the start of the timed interval. The whole set was repeated. Neither
of the following sets logged a guard transition.

| Launch order | A FPS | B FPS | A intervals | B intervals |
| --- | ---: | ---: | ---: | ---: |
| BAAB | 41.812 | 42.340 | 836 | 846 |
| ABBA repeat | 40.181 | 41.396 | 803 | 827 |
| Pooled | 40.996 | 41.868 | 1,639 | 1,673 |

Mean time moved from 24.392 to 23.885 ms, median from 24.215 to
23.703 ms and p95 from 26.602 to 25.769 ms. The two sets differ in
absolute performance, so the useful result is the within-set direction.
The measurement leaves a gap of 5.70 ms per frame to reach 55 FPS.

### Deferring geometry work for refused materials

On native x86, many opaque character sections reached the normal map
generation limit with no cached map. The material still looked up a mesh
and evaluated the pose in case a later pass could use them. Roughly half
of these sections were already beyond the shadow admission cut.

The normal-only path now leaves these reads to the actual consumers.
The material must have a compiled shader, a stable scene target and a
confirmed map miss after the budget runs out. The current shader, layout,
vertex stream and index binding must be known under the device gate.
World capture still runs. It checks shadow admission before acquiring
geometry. The game draw still writes normals through MRT or goes through
normal replay. Unknown bindings keep the previous handoff policy.

In the initial trial 32 of 36 pairs of 16-frame blocks favored deferral.
A second trial used the binding checks above. All 426 measured frames
had the same ordered hash of skinned source identities and primitive
counts, 1,492 accepted skinned packets, 575,555 triangles, 3,329 normal
attempts and 2,955 MRT writes. Neither arm queued CPU normal packets.
The number of completed point shadow bounds varied with the frame.
No measured packet used a material bound to fill a missing result.
These checks do not compare final pixels.

Independent launches used the private x86 host with no per-draw probes
or trial flags. A is the parent revision and B includes deferral.
Both used the stationary 128-actor view, native D3D9, Quality, 3840 ×
2160, one sample, effects enabled, `gxFixLag=1` and no caps.

| Order | A / B intervals | Mean FPS | Mean ms | p95 ms |
| --- | ---: | ---: | ---: | ---: |
| BAAB | 851 / 883 | 42.614 → 44.217 | 23.466 → 22.616 | 25.150 → 24.565 |
| ABBA | 839 / 883 | 42.019 → 44.160 | 23.799 → 22.645 | 26.047 → 24.375 |
| Pooled | 1,690 / 1,766 | 42.316 → 44.188 | 23.631 → 22.631 | 25.708 → 24.515 |

### Nested D3D9 state reads

The same render thread repeatedly enters the device guard for shader,
texture, depth and state checks during one draw. Keep the existing TLS
comparison inline and put outer entry and exit in separate functions.
Foreign entry, reentry through another device, the owner decision and
the recorded exit mode are unchanged. The mirror concurrency tests
passed, including the deliberate synchronization failures.

The stationary offscreen x86 configuration above was unchanged. Each
row uses separate process launches with the deferred geometry code
enabled in both arms. The control uses the previous candidate DLL.

| Order | Control / candidate intervals | FPS | Mean ms | p95 ms |
| --- | ---: | ---: | ---: | ---: |
| BAAB | 866 / 884 | 43.319 → 44.272 | 23.084 → 22.588 | 25.112 → 24.384 |
| ABBA | 870 / 874 | 43.523 → 43.722 | 22.976 → 22.872 | 24.879 → 24.621 |
| Pooled | 1,736 / 1,758 | 43.421 → 43.997 | 23.030 → 22.729 | 24.996 → 24.574 |

All four adjacent pairs favored the split, though the closest pair
was almost tied at 44.32 and 44.34 FPS. Compare the paired results
within each series. Different process runs can move by more than this
change, even with the same renderer.

Adding another GPU submission hint after temporal lighting won only
19 of 38 matched 16-frame pairs across three launches. It moved mean
frame time from 22.621 to 22.568 ms. Keep the existing single hint.
An earlier launch timed out while loading, before either hint ran.

Retaining the coverage pixel shader across translucent layers also
failed to improve throughput. A separate audit checked four million
transitions with no shader mismatch. Only 1,205,775 of 2,794,225
retained bindings were reused. The trial won 15 of 37 matched pairs,
with mean time moving from 22.587 to 22.616 ms. The coverage path
still restores its shader after each draw.

### Preparing camera bounds on the command producer

A private x86 experiment moved skinned bounds and projection to the
producer, where the client's current vertex constants are already
available. An ordinal proposed a job. Replay still checked the mesh,
program, declaration, indexed range, viewport and exact constant bytes
before accepting it. A busy or unmatched slot used the original
calculation. Only a current depth query could reject a camera draw.

In the verification launch 1,159,976 accepted results matched the
ordinary computation. Another 1,594 attempts missed the cache. All
91,898 audited candidates produced zero passing samples on the original
draw. These are counts across the logged verification run, including
warmup.

With the query trial enabled in both arms, preparing the bounds and
projection on the producer reduced mean time from 23.364 to 23.097 ms
across 37 matched pairs of 16-frame blocks. The first three frames of
each block were excluded. The candidate won 27 pairs, but p95 was
25.616 and 25.641 ms and the resampled interval included zero.

Four independent launches with the same profiling DLL then compared
the complete camera trial to regular drawing in candidate, control,
control, candidate order.

| Camera path | Present intervals | FPS | Mean ms | p95 ms |
| --- | ---: | ---: | ---: | ---: |
| Regular drawing | 881 | 44.105 | 22.673 | 24.583 |
| Producer bounds and grouped queries | 871 | 43.593 | 22.940 | 25.221 |

The candidate skipped 1,106,078 of 3,393,524 eligible sections and
retained 200,425 shadow captures on the skipped path. The whole
visibility pass still cost more than it saved in this comparison.
The producer experiment was removed. Camera culling remains optional
in profiling builds.

### Following the command stream to the first model

A separate instrumented launch tracked both threads in 415 complete
frames. The median replay time to the first indexed triangle call was
6.790 ms, including 6.777 ms waiting for commands. The client reached
the same call 6.697 ms after its previous Present returned. These times
overlap. The median delay from recording to replay was 0.566 ms for
the first indexed call, 1.680 ms after 1,000 calls, 3.785 ms after
3,000 and 4.620 ms after 5,000.

Sampling one command in 19 attributed about 1.58 ms per frame to
3,471 vertex float uploads from the game. A second probe separated
the device call and mirror bookkeeping. Calls larger than 120 float4
registers averaged 218.6 registers. Across 384 frames they took about
1.13 ms per frame inside D3D9, plus 0.15 ms updating the mirror.
Aligned and unaligned inputs measured 682 and 683 ns per device call.
Probe timings include clock overhead.

Two smaller experiments were removed. Both alternated 16-frame
blocks, dropping the first three frames of each block.

* Reading the parked coverage surfaces and write masks in place
  matched 2,694,700 direct device checks. Mean time across 39 pairs
  changed from 22.656 to 22.666 ms.
* Prefetching the published command payload about 1 KiB ahead changed
  mean time from 23.374 to 23.453 ms in 37 pairs.

### Skipping the unchanged middle of a vertex palette

The producer already trims unchanged ends of a vertex constant upload.
In 384 frames the remaining large writes (at least 64 float4 rows)
averaged 363,962 rows per frame. Only 137,334 actually differed. About
1,098 writes per frame still had a contiguous interior gap of at least
24 unchanged rows.

On native x86 the producer now checks the center of a trimmed upload
of at least 96 rows. A matching center expands in both directions
through full 16-row chunks and then individual registers. At 48
unchanged rows or more, two ordinary ordered uploads carry both ends.
This limits the extra call to cases saving at least 768 bytes. It
preserves the original constant values and the normal replay path.
The comparison uses all bits, including signed zeros and NaN payloads.
Recording state blocks, unknown rows, invalid ranges, missing hardware
limits and disabled filtering keep the prior behavior.

A private verification build read back the complete trimmed range from
the physical D3D9 device immediately after the second write. All
1,777,006 checks across the logged launch matched the client input,
including 455,732 checks in 13 complete measurement blocks. No reads
failed. The release code carries neither the readback nor its payload.

In three offscreen launches with alternating 16-frame blocks, the new
path won 34 of 38 pairs after excluding each block's first three frames.
Mean time fell from 23.206 to 22.639 ms, with 494 intervals per arm.
The 95% resampled interval for the mean saving was 0.41 to 0.72 ms.
Keeping all frames gave 23.221 and 22.622 ms respectively.

Eight independent launches compared the optimized offscreen builds
on the same private desktop configuration. All 18 effect settings were
enabled. Only the renderer DLL changed in the runtime manifest.
The scene does not exercise every enabled effect.

| Order | Control FPS | Split FPS |
| --- | ---: | ---: |
| Split then control | 43.25 | 43.81 |
| Control then split | 42.74 | 43.76 |
| Control then split | 42.09 | 43.77 |
| Split then control | 37.75 | 43.06 |

The pooled result was 41.456 to 43.601 FPS (1,656 and 1,742 Present
intervals). The last control was unusually slow. Omitting that whole
pair gives 42.691 to 43.781 FPS and 23.424 to 22.841 ms, close to the
within-launch estimate. Use roughly 0.57 ms as the estimated saving.

### Separating physical vertex uploads from logical writes

In the same offscreen crowd, 749 of 1,215 single vertex writes per
frame had a published neighbor on the same dynamic buffer. The bytes
were contiguous and the one intervening indexed draw stayed within
the current write. Both writes used NOOVERWRITE. The survey stopped at
unknown commands and chunk boundaries.

A first prototype gathered up to 12 ranges or 48 KiB. It preserved draw
order and joined about 725 writes per frame. A separate run checked the
source bytes and reported no differences. This version also coalesced
metadata writes. A second version kept the original notifications, CPU
copies, particle inputs, range revision updates and unlock order. Only
the physical D3D9 locks were shared. Neither version read the mapped GPU
destination. Each comparison used three launches and the inner 13 of
every 16 alternating frames.

| Prototype | Pairs won | Present ms, control / trial | Mean saving in ms, resampled 95% interval |
| --- | ---: | ---: | ---: |
| Shared write | 29 / 38 | 22.824 / 22.641 | 0.080 to 0.286 |
| Shared physical lock | 25 / 38 | 22.824 / 22.707 | 0.019 to 0.211 |

The second result corresponds to 43.81 and 44.04 FPS. Neither prototype
ships. Early physical writes also require a proof for deferred material
reads, stream aliases and failure recovery. These results put a low
value on building that machinery for this scene alone.

Across 433 samples, preparing the scene snapshot on the producer took
0.450 ms on average, including 0.058 ms validating page hints and
0.346 ms refreshing previously discovered native emitters. All samples
contained 128 native light records. This is a separate count from the
128 equipped actors, with no one-to-one relationship assumed.

### Measuring the last part of the frame

In a separate timing build, 416 frames had a median 3.777 ms between
replaying the last query issue and entering Present. This includes
driver and client synchronization. The slowest command in that region
was always an indexed draw at the effects boundary. Its median CPU
time was 1.476 ms, including 1.328 ms in world rendering.

An independent GPU timestamp run sampled 47 effects frames. GPU and
CPU work overlap, so the columns cannot be added. Totals include
passes absent from the table. The composite and fog groups include
their individual subpasses.

| Stage | Median GPU ms | Median CPU submission ms |
| --- | ---: | ---: |
| Effects | 4.454 | |
| Contact AO | 0.435 | 0.004 |
| AO blur | 0.196 | 0.001 |
| World upload | 0.013 | 0.296 |
| Near sun replay | 0.388 | 0.482 |
| Sun actor pass | 0.169 | 0.273 |
| Local lights | 0.317 | 0.006 |
| Volume fog march | 0.627 | |
| World composite | 0.651 | |
| Material detail | 0.370 | 0.003 |
| Tideglass | 0.168 | 0.042 |

The existing submission before lighting fired in all 27 sampled
decisions. An experiment with additional nonblocking submissions after
world upload, point shadows, normals and temporal lighting changed
23.308 to 23.339 ms in 12 matched pairs. The prototype was discarded.
No change to EVENT completion, the pacing wait or the effects budget
was made.

A second trial shared ownership of the original and shadow vertex
programs and input layout across skinned draws. Checking 2,252,268
bindings against the original getter and shader identities found no
differences. Five entries covered about 1,502 hits per measured frame.
The three alternating trials gave 22.897 versus 22.888 ms over 39 pairs
(resampled 95% interval for time saved −0.104 to 0.115 ms). The
additional resource lifetime machinery was removed.

### Grouping command replay and model lighting

One prototype tried to recognize a retained normal pass and passive
lighting before entering the full draw path. Although a prediction
check matched 1,154,063 draws, repeating the guards cost more than
entering the existing path. In 13 paired samples of 32 frames the
specialized path took 380 ns per call versus 372 ns for the existing
branch and lost every pair.

A separate queue experiment grouped consecutive published state
commands under one mirror guard and deferred intermediate progress
notifications. It handled about 23,272 commands in 1,828 groups per
frame. Three offscreen trials alternated both switches independently
every 16 frames. Grouping reduced the mean time through draw 3,500 by
0.260 ms and the next 1,500 draws by 0.209 ms. Only 14 of 26 pairs
improved the whole frame. The mean interval saving was 0.598 ms with
a standard error of 0.441 ms. Other GPU activity was present throughout
these runs. These are exploratory timings, excluded from the standalone
FPS comparison. Neither prototype is enabled.

Two shader variants tried to select the matching material normal with
an unrolled search or an early center check. Median stage times moved
from 0.193 to 0.192 ms and from 0.195 to 0.190 ms respectively. Both
increased shader length and neither was retained.

### Keeping the native mirror across adjacent commands

The follow-up keeps the original retirement and wake-up protocol.
On native x86 Windows, the exclusive replay owner can now hold the
device mirror for up to 24 consecutive published draw and state
commands. The generated D3D9 dispatch, its HRESULT checks, draw count
and snapshot age sampling are shared with normal replay. Every command
retires separately. No commands are reordered, fused or omitted.

The group ends on failed submission, a competing mirror caller, an
eligible express task, a publication boundary, or the first command
outside the small allowlist. The ordinary loop handles queries, uploads,
resource lifetime, state blocks, waits and presentation. Recording,
frame skip, diagnostics, replay profiling and draw pairing bypass
grouping. A queue test checks the first eligible callback between
writes two and three, the size limit and the EndScene boundary.

Separate DLLs ran in candidate, control, control, candidate order.
Across 932 control and 937 candidate intervals, mean Present time
changed from 21.453 to 21.330 ms (46.61 to 46.88 FPS). The individual
launches were 46.75, 46.81, 46.42 and 47.01 FPS. The first pair was
slightly slower with grouping. Background GPU use was variable.
All four used the private desktop, 128 equipped actors, the same
stationary 4K Quality view, 1× sampling, gxFixLag enabled, native
D3D9, no caps and all 18 effect flags enabled.

Three additional launches alternated 16-frame blocks in one binary.
Each block omitted its first three intervals. The counter resets on
every Present and includes both indexed and non-indexed scene draws.
About 23,270 commands formed 1,828 groups per candidate frame. The
first-to-5,000th draw interval improved in 39 of 40 pairs, from 9.101
to 8.843 ms. Mean Present interval improved in 31 pairs, from 21.845
to 21.495 ms. Resampling paired blocks gave 95% intervals of 0.208 to
0.312 ms saved in scene submission and 0.193 to 0.509 ms saved across
the frame. The trial switch and counters were removed. The standalone
comparison remains the estimate for the production change.

## Stress coverage

The [stress command](../stress-route.md) runs Dalaran in a separate
process and requires both results. A different experiment transported
128 distinct creature and weapon models into the city in the same x86
process. On the reference build that failed in `M2Shared.cpp` after
Icecrown (6,714,256-byte allocation) and after Searing Gorge (5,853,616
bytes). The renderer had logged a largest free block of only 8 MiB near
both arrivals. The separate measurement covers the equipped formation.
It does not establish that the in-session city transfer is safe.
