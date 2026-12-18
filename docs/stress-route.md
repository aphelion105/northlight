# Multi-map stress route

The gameplay benchmark runs the route in one private, loopback-only game
session. It carries a 128-NPC crowd through rapid teleports across Kalimdor,
the Eastern Kingdoms and Northrend. It measures each transfer separately from
the stationary, left-turn and right-turn windows. The return to Ratchet
revisits the initial camera, time and weather. Two laps keep the game process,
GPU caches and Northlight workers alive until the second return.

## Compare Northlight renderers

Run one backend at a time with the same client data and camera settings.
Use `--desktop private` for an inactive Windows desktop. Each run needs
a fresh output directory and binaries built together with their assets.

| Backend | Case | Runtime requirement |
| --- | --- | --- |
| System D3D9 | `x86-native`, `x64-native` | Matching `--offscreen` build for private desktop runs |
| D3D9 with DXVK | `x86-dxvk`, `x64-dxvk` | Supply the matching `--backend` DLL. Add `--dxvk2` for DXVK 2.7.1. |
| D3D11 | `x64-d3d11` | ReShade and the x64 add-on |
| Vulkan layer | `x64-vklayer` | Layer package and stock Vulkan shaders |
| Linked D3D9Ex | `native-d3d9ex` | Native client, decoder and matching asset bundle |
| Linked Vulkan | `native-vulkan` | Same native client and its own `--vulkan-shaders` |

The trip automatically records CPU arrival intervals at Present. For a
standalone scene request `--present-intervals`. D3D9 records the intervals
in the renderer log. D3D11 and both Vulkan hosts write
`northlight-present.log` only when the benchmark enables the trace. All
hosts use the same 120-interval QPC windows. Loading and transfers are
reported separately from gameplay. Check `uncovered_ms` in each phase
before interpreting results across a device or settings change.

The common recovery check matches recent GI and directional shadow samples
to each stop by map, camera position and time. Actor samples track caster
work, not the number of characters visible on screen. D3D9 additionally
reports per-effect, water and weather samples. A missing measurement is
not evidence that an effect ran. The layer captures its verification image
after the timed route. The runner keeps game screenshot requests out of
the measured trip.

## Stormwind Keep

Use `--case x86-native --desktop private --scene throne --resolution 3840x2160
--effects 1 --present-intervals --capture-frame` with the same client, graphics
file and offscreen runtime inputs as the route. The stationary camera faces
the throne. The other fixture players stay outside the hall. The separate
`stormwind` scene still uses the Trade District.

Compare `x86-native/throne/present-frame-times.csv` across alternating builds.
The client saves the screenshot after timing. Use a separate pair with
`--render-profile` to compare `PointShadow`, `POINT workload`, `POINT_OPAQUE_REUSE`
and `POINT_MIXED_BAKE` over the same measured Present ranges. Compare
`WorldCompositeMain` and `WorldCompositeRooms` to isolate the room stencil.

To measure CPU and GPU overlap, make a second copy of the input graphics
file with `SET gxFixLag "0"` and supply it with `--graphics`. Keep the
command stream enabled, two frames ahead and frame skipping off. Check
`CLIENT latency` and `CSTREAM active` in the renderer log. This mode can
increase input latency. Compare both builds at each setting separately.

## Dalaran crowd

A native x86 run requires **both** the ten-stop trip and a stationary Dalaran
measurement. The runner starts a fresh client for the second scene, so the city
has the full 32-bit address space available. It uses the regular `crowd128`
formation of 128 equipped player models facing the camera. The two workloads
exercise different costs. Travelling loads many distinct creature assets.
Dalaran keeps overlapping animated characters and their equipment in view.

The trip sets `gxFixLag=0`. Dalaran inherits the supplied graphics settings,
including the client's normal frame synchronization. To measure overlap in
Dalaran, use a copy of the graphics file with `SET gxFixLag "0"` and pass
it with `--graphics`. This can increase input latency. Keep the two settings
separate in performance comparisons.

Both results appear in `summary.json`. Read `x86-native/crowd128/result.json`
under `present_timing` for the stationary frame rate and `present-frame-times.csv`
for individual intervals. The Dalaran result stays separate from the route
average. The run fails if either scene fails, including a missed
`--stress-max-frame-ms` budget. The timeout applies to each client separately.
Every backend can run the same scene separately. Use
`--scene crowd128 --stress-require-recovery` with the same graphics file.
This enables Present timing and requires active GI, directional shadows and
actor casters near the end of the measured window. The linked Vulkan client
uses the staged settings file. Other hosts accept `--effects 1`.

The check also runs for the automatic native x86 companion when the route
requests recovery. See `crowd_recovery` in the scene report for actual
sample counts and percentages. Each sample has to match the Dalaran map
and camera. The check discards samples outside the timed interval, then
requires all three effects on the last sample within 1.5 seconds of the end.
An enabled preset alone cannot satisfy it.

### Compare automatic camera culling

Run `crowd128` twice with `--stress-require-recovery`, adding
`--disable-crowd-culling` to the baseline. Alternate runs with the same
runtime, graphics profile, clock and resolution. Outside the harness,
`NORTHLIGHT_CROWD_CULLING=0` disables the optimization at process start.
Use Present intervals for frame pacing and a separate `--render-profile`
run for the GPU breakdown. Check caster recovery in both runs.

The x86 and x64 D3D9 paths learn bounds during normal capture. In dense
scenes they issue groups of up to eight rectangles with a per-frame query
and pixel budget. Every 120 frames `CROWD_CULL` reports queries, tested
rectangles, timely results, actual skips and retained caster captures.
The renderer backs off
when tests are late or save too few submissions. It never waits for a
query. Camera visibility cannot remove a light or a shadow caster.

D3D11 and both Vulkan hosts use the GPU's current depth test to reject
hidden fragments before shading read-only materials. Draws still reach
the GPU on these hosts. A depth or stencil writer retains its original
shader so that cutouts cannot leave solid depth behind. Regenerate the
D3D11 material cache with `scripts/shaders/build_d3d11_materials.py` to
include the early-test variants. Older caches retain ordinary shading.

### Measure occlusion in Dalaran

Build with `python scripts/build_renderer.py --profile-symbols`. Stage
`renderer/frd9-profile.dll` as `d3d9.dll` beside the matching assets in a
separate runtime. Use a copy of the 4K graphics profile containing
`SET gxFixLag "1"`. Use the same client and resolution as the normal check.

```powershell
python scripts/benchmark_gameplay.py --case x86-native --scene crowd128 --desktop private --resolution 3840x2160 --effects 1 --profile-crowd-visibility --graphics D:\Bench\sync-4k.wtf --client D:\Games\335_engb_mod --runtime D:\Bench\profile-x86 --output D:\Bench\dalaran-visibility
```

The `crowd_visibility` section in `result.json` counts indexed submissions
of skinned models. A character can contribute many submissions. The probe
samples every eighth eligible draw on selected frames. It compares the
original draw against a repeat with depth always passing and color,
depth and stencil writes disabled. The `depth` count records zero passing
samples in the original and a positive count in the repeat. This can
include self-occlusion, scenery and other characters. It does not identify
the occluder. An invisible caster can still affect world lighting.

Separate frames measure query availability after a given number of eligible
draws without control repeats or a forced flush. Only use the probe for
diagnosis. Record FPS separately with the production DLL.

The same command audits early occlusion in a separate three-frame sequence.
The first frame proposes rectangles. The second tests them against its own
depth surface. The third groups up to eight previously hidden rectangles per
query and tests them again. A visible sample anywhere in the group keeps all
its members. The grouped decision runs before material and model-normal
capture. It requires a resident mesh, a cheap current-pose bound and a
completed query. Each frame still draws the original geometry. The
benchmark fails if a proposed skip has visible pixels or
lacks confirmation. Compare `crowd_visibility.early` with
`crowd_visibility.packed` for the two stages. The query count excludes
the independent verification queries. CPU timings cover issuing rectangle
queries and checking results and poses on the sampled frames only.

### Full-rate entry trial

Use the same profile build, graphics file and 4K command above. Replace
`--profile-crowd-visibility` with `--profile-crowd-entry verify` and give
each launch a new output directory. This mode considers every eligible
draw, keeps the original submissions and audits all candidates every
thirteenth frame. Each audit spans the complete indexed call, including
alternate material and normal paths. A missing result or a positive
sample fails the check. The `crowd_entry` report separates candidates,
audited submissions and actual skips.

After verification, `--profile-crowd-entry cull` exercises the early return
at the start of indexed submission. It keeps shadow and light collection.
A previous rectangle only schedules work. Each skip needs a fresh zero
query and a matching current-pose enclosure. The first two frames of
each 128-frame cycle refresh proposals. Compare runs with the same DLL
and `--present-intervals` without either probe flag. Use the same
`gxFixLag=1` graphics file. Run video capture separately.

Both entry modes are limited to the isolated native x86 4K crowd benchmark
with effects enabled. Production builds omit the camera shortcut.

### Offscreen coverage planning

The x86 native profiling DLL can create a legacy D3D9 HAL on a hidden
window owned by a helper thread on the display desktop. The client and
its input stay on the inactive benchmark desktop. The helper accepts
windowed devices only. Look for `OFFSCREEN private client hidden HAL host
ready=1` in the renderer log. Compare only runs using the same host and
profile DLL. Presentation on a hidden window can have different timing.

Add `--profile-crowd-plan` to the private entry trial, first with
`verify` and then with `cull`. Workers pack related proposals into queries
and remove covered rectangles within each query. A shared translation
is a grouping hint. Every camera rejection still needs a current zero
and a current enclosed pose. The `crowd_plan` report counts logical
rectangles, redundant rectangles, adjacent matching translation hints
and completed batches. `poseTransfers` counts skipped camera calls that
handed a validated pose to a retained packet. `seededBounds` counts all
eligible material and camera bounds converted by the replay worker for
shadow and light consumers. The two populations can differ.

### Check the combined crowd path

Replace `--profile-crowd-visibility` in the private x86 command with
`--profile-crowd-pipeline verify`. This runs grouped camera queries,
material admission and pose comparison together. The benchmark checks
the four reports for the same Present window. A separate bounded cache
can rebuild a missing pose reference for comparison only. The audit
fails if any offered pose still lacks a reference.

After verification use `--profile-crowd-pipeline run` with a fresh output
directory. This enables all three shortcuts. Keep the same DLL for
controls and omit the pipeline option. Add `--profile-crowd-video` in
a separate recording run. The camera planner starts in the world depth
band and reorders only query rectangles. The `edgeBoxes` and `edgeHits`
counters describe viewport clipping and zero-sample coverage. A failed
group changes the next grouping without authorizing any draw skip.

### Check opaque model submission

Use the private native x86 4K crowd128 command with effects on and
RenderProfile off. Pass `--profile-m2-packet verify` to count predicted
shortcuts while the ordinary path runs. Each proposal must reach the
opaque coverage fallback, ordinary light submission and one indexed draw.
Inspect `m2_packet` for conflicting or missing submissions.

Streamed native x86 now takes the shortcut automatically when the
current draw meets every condition. Use `--profile-m2-packet rotate`
for alternating 16-frame control and candidate blocks on the same DLL.
`--profile-m2-packet submit` counts direct submissions for a whole run.
To include camera and pose work, pair packet `verify` with
`--profile-crowd-pipeline verify` or packet `submit` with
`--profile-crowd-pipeline run`.

For a separate visual check, combine `--profile-m2-packet rotate` with
`--profile-crowd-video`. This automatically counts crowd draws in verify
mode and preserves every camera submission. Exclude the recording from
FPS comparisons.

### Check early material admission

Use the private 4K command above with `--profile-m2-admission verify`
in place of `--profile-crowd-visibility`. This trial is independent of
camera occlusion. It predicts which skinned, normal-only material calls
cannot obtain a map and have no mesh, palette or pose to publish.
Verification keeps the complete original path and checks every prediction.
A successful material, a published handoff or a missing frame fails the run.

After verification use `--profile-m2-admission rotate` on the same DLL
to alternate the regular path and the early exit every 16 renderer
frames. Each complete pair starts on a multiple of 32. The comparison
in `m2_admission` discards the first three intervals of each block to
reduce queue carryover. The full Present CSV still contains all intervals.
Use `--profile-m2-admission skip` for a continuous trial. The native
camera draw, normal receiver and world capture remain enabled throughout.

### Check shared M2 pose intervals

Replace `--profile-crowd-visibility` in the private 4K command with
`--profile-m2-pose verify`. Use the x86 profiling DLL and keep
`--effects 1`. Run camera occlusion and early admission separately.
The material pass exports the intermediate view-space intervals of
weighted bodies and single-group attachments. The worker projects them
with its own inverse view and compares all six float bounds and the
palette ranges against the ordinary shadow calculation. A missing
reference is counted as `unknown`. A mismatch, a projection failure,
missing frames or zero comparisons fail verification.

On the same DLL use `--profile-m2-pose rotate` for paired 16-frame
blocks, or `--profile-m2-pose reuse` for continuous reuse. The
`m2_pose` report uses the same transition trim as early admission.
`reused` counts replay bounds calculations avoided. A single actor can
contribute many packets. The experiment keeps the normal camera draw
and lets shadow and light passes decide visibility independently.

### Inspect neighboring indexed draws

Use the private x86-native command with the profiling DLL, `--render-profile`
and `--profile-mrt-runs`. The draw census includes a `neighbors` section for
all consecutive triangle lists with the same known shader pair and no
intervening commands except vertex constants. It includes draws without a
material MRT. A change to fixed registers may also touch the pose. A shared
index range alone cannot authorize batching. Check resource generations,
the live palette and the outputs of the effect passes before reusing data.
Exclude these timed census runs from FPS comparisons.

### Check opaque M2 shadow batching

Replace `--profile-crowd-visibility` with `--profile-m2-pages verify`
in the private 4K command. This keeps the original shadow draw and
checks the vertex, index and palette addresses for each proposed batch.
Then use `--profile-m2-pages rotate` for the paired comparison or
`--profile-m2-pages batch` for continuous use. The `m2_pages` report
counts physical directional draws in both arms. The `weighted` count is
the number of proposed packets using the four-influence program. Compare
it with `planned` before interpreting a successful audit. The renderer log
also records `skinReads` and `skinScans` to distinguish requests for a mesh
palette from full vertex scans. Existing instancing and index merging
already combine some of these draws.

### Record the crowd

For frame-by-frame inspection add `--profile-crowd-video` to the 4K command.
Allow 2.6 GB for the raw video. Recording starts after the dense crowd
appears and can include warmup. The game still renders at 3840 × 2160.
The GPU downsamples the back buffer to 1920 × 1080 before Present. The
recorder copies only this surface into system memory. The `crowd_video`
report identifies the first and last renderer frames. A check samples one
pixel per 8 × 8 tile in all 310 frames. It flags a single-frame change
affecting at least 5% of the grid when both neighbors have similar luma.
The benchmark fails with the renderer frame numbers for inspection.
This catches large geometry flashes. Smaller or sustained defects still
need visual comparison.

To play the sequence at 30 frames per second, run this command in the
`x86-native/crowd128` result directory. Playback speed is independent of
the measured game frame rate.

```powershell
ffmpeg -f rawvideo -video_size 1920x1080 -framerate 30 -pixel_format bgra -i crowd-1920x1080.bgra -c:v libx264 -crf 15 -pix_fmt yuv420p -movflags +faststart dalaran.mp4
```

## Run

Build the production x86 renderer with `python scripts/build_renderer.py` and
stage it as `d3d9.dll` alongside `northlight-assets.bin` in the runtime folder.
Include the matching Tideglass `water-core.dll`, `water.ini` and `water-host.ini`
to exercise liquid shading. Supply a local 3.3.5a client with its Northlight
world caches and a configured StormLib. The runner stages copies and links
under a fresh output directory on the same drive as the game.

```powershell
python scripts/benchmark_gameplay.py --case x86-native --scene stress-route --desktop private --resolution 3840x2160 --graphics D:\Bench\sync-4k.wtf --stress-laps 1 --stress-require-recovery --timeout 330 --client D:\Games\335_engb_mod --runtime D:\Bench\runtime-x86 --output D:\Bench\ratchet-stress-001
```

Use `x86-native-hdr` to add HDR10 output over system D3D9 without DXVK. The same route also
accepts the `x86-dxvk` and `x64-dxvk` proxy cases with their matching backend DLLs.
For both x64 proxy cases, include `northlight-client-builds.json` in the runtime folder
when the client needs a build entry for directional shadow control. The runner
copies the supplied catalog beside the proxy and records its SHA-256.
The route requires enabled effects. The inactive desktop keeps the test
window off the user's screen. The staged
Quality profile enables scene lighting, shadows, fog, material detail, weather
and the listed camera effects. It preserves the user's procedural sky-cloud
setting, which is off in the factory profile. The x86 route renders every
frame and uses a 128 MiB game texture cache.
On native Windows D3D9, a 32-bit process with low or fragmented address
space temporarily caps the effective native draw distance at 800 yards. The
client's saved distance is preserved and restored after sustained recovery.
The renderer logs transitions of this cap as `MEMORY native view-distance`.
Add `--stress-laps 2 --timeout 340` for repeated streaming and memory pressure.
Use `--stress-texture-cache-mib 0` to test the client default. Run a separate trial
with `--render-profile` for a deeper pass breakdown. For a hardware-specific
gate, pass `--stress-max-frame-ms` with the maximum permitted interval and
`--stress-require-recovery` to require a late positive GI and directional
shadow witness wherever the route expects both. If the destination has no
active directional light, the gate requires the destination's complete shadow
geometry and Northlight ownership instead.

For x86 or x64 Windows DXVK runs with `--render-profile`, add
`--dxvk-instancing` to test ordered alpha-tested GameScene and model-normal
instancing together. Leave it out for the control. Use `--normal-palette 0`,
`1` or `2` to select scalar replay, bone transforms only, or bone transforms
plus per-instance rows. Omit the option for the device default. The report
stores explicit overrides under `profile_options`. Compare the packets and
draws in `MODEL_NORMALS palette instances` separately from the native game
draws in `GAME_INDEXED_PAIR`. Both counters cover sampled frames.

## Checkpoints

| Checkpoint | Clock | Weather | Workload |
| --- | --- | --- | --- |
| Ratchet road | 12:00 | Clear | Crowded actors, sun cascades, model materials, GI and AO |
| Ratchet harbour | 16:00 | Heavy rain | Open water, wet materials, reflections, rain, fog and lens |
| Ratchet dive | 16:00 | Rain | Submerged camera, liquid colour and depth |
| Felwood river | 05:30 | Clear | Regional fog and haze, local lighting, river style and GI |
| Elwynn canopy | 06:30 | Clear | Dawn, foliage transmission, tree shadows, fog shafts and grass |
| Stormwind street | 23:00 | Rain | Night lighting, enclosed WMO fog, lamps, point shadows and protected names |
| Searing Gorge | 14:00 | Sandstorm | Magma shading, dust and sand lens |
| Valgarde | 18:00 | Heavy rain | Cliff silhouettes, fog, coast, translucent effects and reflections |
| Icecrown | 23:00 | Heavy snow | Aurora, moonlight, fog banks, snowfall and lens frost |
| Ratchet return | 12:00 | Clear | Reappearance of the original scene after map changes |

A checkpoint waits briefly after arrival, then holds for 1.5 seconds and
turns the camera left and right for four seconds each. Each turn starts a
burst of native spell visuals and animations on a distributed subset of the
crowd. Nearby hops exercise the in-world streaming path. Long hops and map
changes use the world-port loading path and wait for the client's acknowledgement
before publishing the new roster, clock and weather. Cold and warm visits use the same local game assets.

Each NPC has a distinct body M2 and a distinct weapon M2. Body candidates
must expose a right-hand attachment. Baked armour variants take priority
where the client supplies them. The 3.3.5a creature model pool also includes
bodies with baked clothing or anatomy and a separate equipped weapon. The
test preserves the individual asset paths and IDs in `stress-roster.json`.
Each checkpoint records the digest of the actual spawn packets and how many
unique NPC names the client requested.

## Evidence

- `result.json` gives the per-stop roster digest, transfer time, frame p50,
  p95, p99, p99.9, p99.99, maximum, counts above 33.3, 50 and 100 ms, and uncovered timing.
  The `gameplay` summaries pool intervals with both endpoints between ready
  and depart at the same stop. Route `timing` also includes transfers.
  The 1%, 0.1% and 0.01% lows divide 1000 by the mean duration in milliseconds
  of the slowest corresponding fraction of frames, rounding the count up.
  Percentiles use nearest rank above p50. With fewer than 10,000 frames
  the 0.01% low depends on one frame.
  Frame-time phases use observed renderer Presents. Loading time is the
  interval from the teleport dispatch to the server's receipt of the client
  acknowledgement. It can overlap a long Present.
- `present-frame-times.csv` preserves the absolute QPC interval endpoints and
  device and frame IDs. No interval is inferred across a missing timing
  window. Inspect `uncovered_ms` alongside the percentile values.
- Process-memory samples track private commit, peak commit and working set
  once per second in process-memory.csv. An allocation crash records the
  failed allocation and last route event in result.json. The runner reports
  the completed checkpoint prefix and marks it incomplete after an early exit.
- The current renderer emits sampled stress-route witnesses after successful
  world composition. The report filters them by the checkpoint's world and
  camera position. For GI, it requires an active probe grid in the composite,
  a matching world and a current probe serial. For directional shadows, it
  uses the composed shadow state. The report gives time to first observation,
  sampled losses after activation and any missing tail of scene evidence.
  It records the current shadow geometry, light and ownership so a twilight
  scene with resident geometry can be distinguished from an incomplete upload.
  The D3D9 proxy also logs changes in the requested provider
  (`STRESS_SHADOW_REQUEST`) and observed ownership (`STRESS_SHADOW_OWNER`).
  Match `STRESS_SHADOW_READY` to the request by renderer frame. The source,
  texture and working fields are bit masks indexed by source or cascade slot.
  A request can precede the corresponding observation by several frames
  when the command stream is active. Neither event proves pixel coverage.
  The `recovery_issues` list names visits without a late positive witness.
  It also records camera yaw, ambient colour, sun elevation, fog range and
  haze optical depth. In newer renderer logs, `environment[].farZ` gives the
  far plane from the active projection in yards. Check this value alongside
  the configured view distance. The x86 memory guard can shorten the view
  before the first gameplay window.
- `gameplay_effects` counts positive world samples between `ready` (inclusive)
  and `depart` (exclusive) for each effect. `active_pct` is the share of those
  samples, with equal weight per sample. `first_after_ready_ms` shows how
  long the first positive observation took and stays null if none appeared.
  An empty object means there were no matching samples. These counters
  describe pass activity. They cannot establish pixel coverage or visibility
  between samples. A late recovery can still pass the recovery gate.
- `gameplay_replay` reports the increase in dropped shadow packets and
  denied buffer growth requests between the first and last sampled world
  frames of each gameplay window. A retry can succeed after a denial.
  Check `dropped_packets` even when shadows recover. The counters exclude
  unsampled window edges. Missing, reset or single-sample counters leave
  the corresponding field absent.
- In SDR, `gameplay_tideglass` matches water samples to world composites by
  frame during gameplay. `world_samples` and `water_samples` give the two
  sample counts. The remaining counts show when the water host was current
  (`current`), when it confirmed surface shading (`shaded`), when its final
  pass reported an on-screen draw (`finalDraw`) and when the memory guard
  halved cache limits (`halfCaps`). When supported, `drawStatus` counts host
  replies. Within those replies, `underwater` counts successful underwater
  draws and `reflection` counts frames that drew owned scenery triangles.
  The final draw may be FXAA alone. A water mask does not establish surface
  shading or an underwater view. Older logs
  without water samples leave these counts unspecified. When water-core.log
  is available, `water_diagnostics` lists unavailable shaders and counts
  failed world preparations across the run. Its optional `last_summary`
  contains cumulative counters through the last periodic Tideglass report.
  This may precede the end of the run and includes travel between stops.
- `gameplay_weather_lens` counts sampled supplemental weather passes and
  successful lens draws by kind. A missing lens sample gives no evidence
  about native precipitation. The `fog clouds` witness covers the separate
  drifting banks. The Forever atmosphere replaces those banks with its own
  medium. `Forever fog` and `fog atlas` report that medium and its atlas path
  separately. These observations do not change the recovery criteria.
- The workload column lists targeted passes. Runtime feature fields and log
  witnesses carry the observed evidence separately. A targeted effect can
  be absent due to the client build, the local data, the backend or the
  current scene. An x86 D3D9 route covers the proxy's world scene. Character
  selection, Vulkan-only passes and D3D11-only passes have their own fixtures.
