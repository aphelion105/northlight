# Multi-map stress route

The gameplay benchmark runs the route in one private, loopback-only game
session. Each lap visits eleven checkpoints across Kalimdor, the Eastern
Kingdoms and Northrend. The daytime throne room is an empty control between
two crowded stops. The other ten checkpoints each spawn 128 NPCs.
The benchmark measures each transfer separately from
the stationary, left-turn and right-turn windows. The return to Ratchet
revisits the initial camera, time and weather. Two laps keep the game process,
GPU caches and Northlight workers alive until the second return.
The first return also starts the next lap, giving
21 timed visits across two laps.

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
the throne. The other fixture players stay outside the hall. The route
uses the same camera for the stationary phase of
`stormwind-throne` before the two turns. The separate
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

A native x86 run requires **both** the eleven-stop trip and a stationary Dalaran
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

### Measure the DXVK crowd in HDR

Use `--case x86-dxvk --scene crowd128 crowd512 --desktop private` with
`--effects 1 --resolution 3840x2160 --present-intervals --timeout 330`.
Add `--dxvk-hdr` for HDR on either DXVK proxy. The check requires the
renderer to activate HDR and the final DXVK swapchain to use FP16 scRGB.
The default DXVK check still requires SDR. Allow the 512-character roster
to finish loading before timing. Use `--scene crowd128 --stress-require-recovery`
for a separate check of late shadow casters, directional shadows and GI.

Keep `gxFixLag` and `--render-profile` fixed when comparing DLLs. The
client's event wait can prevent the game thread from starting the next
frame while draw commands are pending. With `gxFixLag=0`, compare the
renderer Present intervals and check that frame skipping remains off.
Run profiling separately to inspect `CSTREAM QUERYFRAME` and
`CSTREAM IDLE_GAP`. Both can overlap other work in the same frame.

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

### Checking parallel x86 model animation

The x86 proxy logs `M2 workers status` and the lane limit at startup.
On a verified build 12340, when the client has enabled threaded animation,
the caller and up to seven pool threads claim pairs of root models from
a shared queue. Each root invokes the original animation routine for its
entire attachment tree. Pool threads inherit the client property context
and floating-point controls for the job. The game thread joins them before
single-threaded animation, simulation and light selection. Scenes outside
128 through 8,192 roots and machines with limited CPU affinity keep the
client's original split. The single-threaded branch is unchanged.

For a direct launch, `NORTHLIGHT_M2_PARALLEL=0` disables the queue and
parallel geometry work. Use `NORTHLIGHT_M2_PARALLEL=audit` to alternate the
two animation paths on successive eligible scenes. Compare `meanMs` at
similar cumulative root counts and check `stale=0`. This checks the
animation frame stamp of each loaded root after the join. It cannot
establish pixel equivalence. The release path does not collect timings.

### Checking x86 M2 ordering

Build 12340 sorts opaque geometry, transparent elements and additive
particle groups. The x86 proxy logs `M2 sort status` on startup. When
both lists are large enough, the opaque and transparent sorts use separate
scratch buffers on two threads. The caller publishes both lists before
the client forms additive groups. It keeps the original heap's tie decisions. Opaque order
can be reused when the inputs to the earlier comparisons still match
and the native comparator confirms the remaining decisions. It stores
positions and numeric sort keys. It reads model data from the current
list each time and never follows an address saved from an earlier frame.

For a direct client launch, `NORTHLIGHT_M2_SORT=0` leaves the native calls
in place. With `NORTHLIGHT_M2_SORT=audit` the proxy runs both paths on the
same input, compares the full index arrays and submits the native result.
A mismatch disables the optimized path for the rest of the process.
Check `M2 sort pairs` and `M2 sort pass` for `mismatches=0`. Element counts
are cumulative. For per-pass timing use the serial path with
`NORTHLIGHT_M2_PARALLEL=0`. The candidate runs first, so the native
sort can benefit from warm data. Use ordinary runs for frame timings.
The benchmark launcher clears inherited Northlight environment overrides.

Run `python tests/test_glue_lighting_selection.py` for the CPU comparison
against the local x86 client, including repeated lists and changed keys.

### Comparing M2 material state on x86 DXVK

Material reuse is off by default. In three paired 512-NPC runs the
high reuse rate did not translate into a consistent frame time gain.
Use `--m2-material-mode dense` or `NORTHLIGHT_M2_MATERIAL_RUNS=dense`
to try the threshold on the packaged x86 DXVK Windows command stream.
Each frame enables reuse for the next one if it has at least 1,024
fused M2 draws. For compatible draws the
backend can retain nine pixel constant rows and matching stage 14
sampler values. The original bindings stay visible to the client. A different
constant bank, a state observer or an ordinary draw requires restoration.
Changing a sampler can update just the relevant slots. Meshes, poses,
textures and draw order remain independent.

Use `--m2-material-mode rotate` with a private `x86-dxvk` crowd case
and `--effects 1`. The renderer alternates 16 ordinary frames with 16
using retention. The `m2_material_comparison` field reports complete
pairs, dropping the first three Present intervals after each switch.
The reuse counts cover only the interval between the first and last
timed `MATERIAL_RUN` samples. Compare `control_ms` with `retained_ms`.
A high reuse count alone does not establish a frame time improvement.

Use `--m2-material-mode off` for a full control run. A direct launch
accepts `NORTHLIGHT_M2_MATERIAL_RUNS=0` for the same control. Existing
x64 experiments use `--m2-material-runs` and `--m2-sampler-deltas`.

### Checking bone constants and equipment shadows

On x86 build 12340, look for `M2 palette status=active`. The client
selects the bone indices, locks its vertex constant bank and unlocks it
after the proxy has packed the current matrices into c31 onward.
`NORTHLIGHT_M2_PACK=0` keeps the original gather loop for a direct launch.
`python tests/test_glue_lighting_selection.py` compares the complete
bank to the client's loop, including guard bytes, unaligned buffers,
special float values and both denormal modes. The warm 72-bone ratio
measures only the loop, with the same input already in cache.

When no shadow quota needs ranking, the radius test determines the
decision for each body before equipment is attached. The spatial index
still considers all body samples when finding an owner. For neighbours,
the selector checks every player-group link and needs only one neighbour
outside the radius to veto an ordinary attachment. The complete search
remains available in diagnostics and when ranking is required.
`tests/test_actor_shadow_radius.cpp` compares both paths on the same
moving crowd through radius changes, missing draws and quota transitions.

For whole-frame comparisons, check `crowd_workload_samples` in
`result.json` when available. It lists `MATERIAL_M2_FUSION` samples in
the Present window with the last logged shadow radius and normal map
budget. The radius updates have no frame number. Missing budgets are
null. Identical roster hashes can yield different material workloads
across fresh launches.

### Comparing native x86 engine work in Dalaran

Use the same x86 DXVK proxy DLL, graphics profile, renderer settings and
roster for each run. Pass `--desktop private --effects 1` with
`--case x86-dxvk` and `--scene crowd512` or `--scene crowd128`.
The benchmark records Present intervals and checks the startup markers
of all six engine paths. Use a fresh output directory for each mode.

| `--m2-engine-mode` | Engine paths |
|---|---|
| `original` | Client lighting selection, animation workers, sort, palette packing, particle simulation and particle vertices. The proxy still renders all effects. |
| `step-off` | Only particle simulation stays on the client implementation. |
| `optimized` | All six accelerators are installed. Individual unsupported inputs still use client code. |
| `step-audit` | Replay the live particle loop on a copy after each eligible emission and check the results. Exclude these timings from FPS comparisons. |
| `heads-audit` | Compare live particle geometry with the client and time both head expansion loops on scratch buffers. Exclude these timings from FPS comparisons. |
| `heads-rotate` | Alternate the existing scalar list and paired head expansion every 16 producer frames. |

The default x86 path computes two head ages and key phases together
when a supported list has at least four particles, a valid lifetime,
two key segments and no trail. Atlas coordinates with no cell change
are computed once per segment. Other lists, odd last particles and the
remainder after an exceptional age use the previous code. The client
still owns particle lifetime, draw order and submission. For a direct
comparison set `NORTHLIGHT_PARTICLE_QUADS=scalar` to retain the previous
list expansion. The existing `0` setting restores the original client
implementation.

Use the same release renderer settings in both arms. With
`--m2-engine-mode heads-rotate`, `head_comparison` reports complete
32-frame Present pairs and excludes three transition intervals per arm.
The producer records elapsed time between the end of one Present and
the start of the next. The `work_ms` estimate subtracts the stream's
synchronous and backpressure waits and includes any OS preemption.
It overlaps the replay thread. Compare the estimate, the recorded
particle counts and the Present intervals separately.

For a CPU profile of the unmodified client, use `--case stock-x86`
with `--backend` pointing to the same 32-bit DXVK DLL. Omit the proxy
runtime, effects and Present flags. The fixture checks that DXVK ran
directly and Northlight was off. Without a backend this case uses system
D3D9. Only proxy runs can supply Northlight Present timings.

### Preparing M2 material and normal shaders on x86 DXVK

Use the release proxy on the private crowd route, with effects on and
`--m2-engine-mode optimized` constant. Run `--m2-receiver audit` first.
It checks the predicted vertex shader, pixel shader and render targets
1 and 3 against the ordinary device bindings immediately before drawing.
Then run `--m2-receiver verify` for the same check on combined draws.
Both modes read back device state and are unsuitable for timing.

Use `--m2-receiver rotate` for timing. Each pair alternates 16 ordinary
frames with 16 combined frames. The report drops the first three
intervals in each half and incomplete pairs. Use `--m2-receiver combined`
for a continuous run. The corresponding `NORTHLIGHT_M2_RECEIVER` values
are `audit`, `verify`, `rotate` and `1`. The experiment is off by default. Keep
DrawBatch packing, material runs and RenderProfile off.

Each indexed draw can share validated opaque raster state with actor
shadow capture and camera checks between light consumers until a state
write. Once lighting and coverage are known, the material pass can bind
the final warm normal shader pair directly. Cold shaders, occupied
normal outputs, pending normal replay and unsupported states continue
through the existing path. Geometry, pose, light lists, shadow casters
and draw order remain per submission.

In `receiver_comparison`, `shadows` and `reused` count shared checks.
`combined` counts physical draws that avoided the intermediate material
shader bindings. It does not count removed draws. The mirror can keep
the physical pair installed after a successful draw (`parked`) and use
it again for identical game and output shaders (`claimed`). The next
shader write or incompatible draw restores the game pair. Compare times
on the same camera, roster and fixed actor shadow radius. Rows with
binding failures or an incomplete audit fail the benchmark.

### Comparing replay thread work on x86 DXVK

Use a private release run of crowd128 or crowd512 with effects enabled.
Keep the engine and receiver settings fixed across runs. For example, use
`--m2-engine-mode optimized --m2-receiver combined --replay-work rotate`.
The replay thread alternates 16 control frames with 16 enabled frames.
Use `--replay-seconds 60` or `--replay-seconds 120` for more complete pairs
on the stationary camera. The default window remains ten seconds.
`replay_comparison` discards the first three intervals per half, excludes
incomplete pairs and checks both mode samples in every retained pair.
`--replay-work on` enables continuous operation. The corresponding
`NORTHLIGHT_REPLAY_WORK` values are `rotate` and `1`. The default is off.

`uploads` and `bytes` count exact stream ranges copied from a single
source into the driver mapping and the replay mirror together. Both
destinations still receive all written bytes. A lost mirror or an
unchanged range still requires the mapped driver write after a real
Lock. `hits` counts recent meshes that passed the ordinary source
identity check, and `probes` counts lookup attempts. Cache collisions
fall back to the full table. Neither counter represents a skipped draw.

Use `--replay-work shader-rotate` for the separate material shader lookup
comparison. Use `--replay-work shaders` for continuous operation. The
environment variable accepts the same two strings. Here `hits` counts
vertex or pixel shader pointer matches in the registration index and
`probes` counts queries. Both upload counters must stay at zero. Cache
misses use the original shader table. Shader lookup and the buffer
experiment never run together.

### Batching opaque model state on x86 DXVK

Use a private release crowd run with effects on and a fixed shadow
radius. Keep `--m2-engine-mode optimized` constant. First use
`--replay-work batch --m2-receiver verify`. This checks the actual
shader and target bindings for every combined draw. For continuations
it also compares the normal texture, eight sampler states and all nine
pixel constant rows against the material selected for this draw.

For timing use `--replay-work batch-rotate --replay-seconds 120` with
`--m2-receiver combined`. The control and enabled frames both use the
combined receiver. The harness selects it automatically when omitted.
For continuous use choose `--replay-work batch`. Direct process settings
are `NORTHLIGHT_M2_RECEIVER=1` and `NORTHLIGHT_REPLAY_WORK=batch` or
`batch-rotate`. Batch retention is off by default. This comparison
excludes queue packing, shader indexing and single-read uploads.

The renderer still submits each indexed range in its original order.
A batch keeps the two auxiliary targets, final shader pair, texture
stage 14 and pixel constants installed while each model supplies its
own geometry, pose, light inputs and stencil state. A different normal
texture alone needs one physical texture write. Incompatible materials,
state observation barriers and unrelated draws restore ordinary state.

In `replay_comparison`, `probes` counts eligible draws, `starts` counts
successful batch starts and `hits` counts actual continuations.
`longest` includes the first draw. `savedSets` estimates redundant bank,
sampler and texture setters avoided relative to per-draw setup and
restoration. It does not count skipped draws. `checked` must equal
`hits` during verification and zero during timing.

### Reusing the prepared material packet on x86 DXVK

Use a private English `crowd512` run with effects on, a stationary camera,
`--m2-engine-mode optimized` and `--present-intervals`. This trial requires
the combined receiver and opaque state batching. Keep both enabled
when isolating the cost of packet reuse.

1. Run `--replay-work direct --m2-receiver verify`. Check that
   `REPLAY_WORK direct` is positive in the timed window, `checked` equals
   `hits`, and `M2_RECEIVER failures` stays zero. This reads the actual
   shaders, both auxiliary targets, normal texture, nine pixel constant
   rows and eight sampler values. Exclude verification frames from timing.
2. Run `--replay-work direct-rotate --m2-receiver combined --replay-seconds 60`
   twice. Compare complete 32-frame pairs in `replay_comparison`. The
   first half rebuilds the material packet. The second can borrow it from
   the current batch. Drop the first three intervals of each half. The
   `direct` counter is a subset of continued draws (`hits`). Check both
   halves for comparable material, shadow and receiver counts.
3. To measure all three options together, pair `--replay-work direct-rotate`
   with `--m2-receiver rotate` instead. This compares ordinary submissions to
   the combined receiver, batching and packet reuse together. The harness
   rejects misaligned samples. Keep this result separate from the direct
   packet comparison. The receiver counters are inactive on control frames.

For a separate process use `NORTHLIGHT_M2_RECEIVER=1` and
`NORTHLIGHT_REPLAY_WORK=direct`. Leave these unset for normal play.
In accelerated mode the direct path also indexes material shaders. The
index compares the complete shader pointer. Registering a shader at a
previously missing address updates the index even while it is disabled.
Erasing a shader removes the borrowed iterator. Rehashing rebuilds the index.
The shortcut requires known raster state, a matching viewport and targets,
the same pixel constants and matching logical samplers. A write to the
retained constant range drains the batch. A changed unmodified sampler
also prevents reuse. The shader selection, light and pose updates, stencil
writes and indexed draw still execute for each model. Unknown or incompatible
state uses ordinary submission. No new client executable patch is needed.

### Grouping opaque models before DrawBatch on x86 DXVK

This opt-in experiment targets the verified 3.3.5a build 12340 shader
path in the release x86 proxy. Set `NORTHLIGHT_M2_PRODUCER=1` before
launch with the accelerated engine and packaged DXVK. Unset the variable
and restart to restore normal dispatch. No game files change. Keep the
separate DrawBatch packet and physical instancing trials off.

The native leader establishes the stream device, mesh and program.
Only consecutive compatible entries can follow. Different actors keep
their own lighting, shadow inputs, texture updates and live pose.
Matching sections of one actor may retain light and material state.
Gx still synchronizes the device. The stream can append vertex float
updates and indexed ranges to an unpublished packet. A different state
command, a publication or a full packet ends the run. The replay thread
still executes each logical draw in order. Counts of joined records do
not measure GPU draws saved.

Use a private English x86 DXVK crowd run with effects enabled, fixed
actor shadows, `--engine-mode accelerated --present-intervals` and
`--replay-work direct`. Choose one of these comparisons.

- `--m2-producer verify --m2-receiver verify` runs the reference setters
  and checks the draw range and the live c31 bone bank on every eligible
  draw. Every eighth frame also uses native Gx range conversion. A failed
  check disables grouping for the rest of the session.
- `--m2-producer rotate --m2-receiver combined --replay-seconds 120`
  alternates the original path and groups in 16-frame ABBA blocks.
  Offset 2 checks native state. Only offsets 4 through 13 of complete
  cycles contribute to timing. Compare paired `present_ms` in
  `producer_comparison.cycles`. `producer_ms` is elapsed producer time
  less stream synchronization and backpressure. It includes game work
  outside DrawBatch and overlaps `replay_ms`.

The test requires proof of actual direct submissions, joined draws and
inlined uploads. `eligible` counts opaque sections and `grouped` counts
followers. `submitted - joined` gives the number of new queue packets
for direct submissions. The unmodified path does no group accounting.

### Instancing opaque models on x86 DXVK

Use the release DXVK scene above with `--m2-engine-mode optimized`,
effects on, fixed actor shadows and `--present-intervals`. For validation,
use `--replay-work instances --m2-receiver verify`. For paired timing,
use `--replay-work instances-rotate --m2-receiver combined --replay-seconds 120`.
Both halves use opaque state batches with direct material preparation.
Only physical instancing rotates. The direct counter can be positive in
either half. The accelerated default keeps physical instancing off.
Keep the separate DrawBatch packet, material retention and alpha-tested
palette experiments off. For a continuous opt-in launch set
`NORTHLIGHT_M2_RECEIVER=1` and `NORTHLIGHT_REPLAY_WORK=instances`.

For ordinary command stream draws, the replay thread looks for at least
four identical consecutive indexed ranges with only vertex float updates
between them. It can group a retained material and normal pair or a
retained normal pair alone. The installed vertex shader must support
palette relocation. After a missing snapshot the rest of the window uses
scalar draws unless a draw supplies a verified mesh. Reusing the pending
mesh requires current vertex and index buffer revisions. A checked
mesh, exact source identity, matching stencil and an unused second stream
are required.
Each instance carries its referenced bones and varying vertex constants,
including lights. Shared constants must match bit for bit. A different
texture, material, shader or output requires a boundary. Unsupported draws
use scalar submission. All logical draws still go through caster capture,
lighting and material selection.

Read `instances` in each `replay_comparison.samples` row. The `normalOnly`
count is the subset of candidates from the retained normal path. Only the
remaining candidates belong to the material hit count. Of `queued`
logical draws, `drained` reached the backend separately. The others cost
`batches` real calls and avoided `saved` calls. Require
`queued == drained + batches + saved` and zero failures. Verification
reads the installed vertex program, declaration, stream frequencies and
packed constant bank. The `poses` and `lights` counts compare each
subsequent instance with the first in its batch. The latter covers all
lifted vertex rows. Use the GPU test with `--crowd-mrt` to compare four
color outputs and depth probes. Live binding checks alone do not prove
scene pixel identity.

### Testing producer packets with physical instancing

On the accelerated x86 DXVK path, the following switches test all three
stages together. Use a private desktop, effects enabled, fixed actor
shadows, the same camera and roster, and Present intervals.

- For validation use `--draw-packets packed --replay-work instances
  --m2-producer verify --m2-receiver verify`. Check reference setters,
  poses, light rows and receiver failures separately from timing.
- For timing use `--draw-packets rotate --replay-work instances
  --m2-producer rotate --m2-receiver combined --replay-seconds 120`.
  The control uses ordinary commands without instancing. Each packed
  block enables producer groups, compact commands and instancing
  together. This measures their combined cost.
- For a continuous trial, set `NORTHLIGHT_M2_PRODUCER=1`,
  `NORTHLIGHT_DRAW_PACKETS=1`, `NORTHLIGHT_M2_RECEIVER=1` and
  `NORTHLIGHT_REPLAY_WORK=instances` before starting the client.
  Unset the variables and restart to restore the default.

Each packet is scanned independently. Runs of at least six identical
indexed ranges may use the palette path above. Vertex float writes may
separate instances. Pixel constants, other state changes, a new range or
the end of the packet close the window. Runs can split further when
the shader bank fills or a binding changes.

`packed_instance_issues` summarizes the sampled raw D3D9 calls through
the mirrored device and the palette. These sites include extra passes
and exclude calls made elsewhere. Compare their sum between arms and
check `paletteIssues == batches + drained`. Use `mean_saved` for the
number of eliminated submissions per sampled frame. Use Present
intervals for throughput. Queue records, logical draws and submitted
GPU work have different counts.

### Comparing DrawBatch on x86 DXVK

Use a release proxy with the private crowd settings above. Keep
`--m2-engine-mode optimized` constant and add `--m2-draw-batch rotate`.
The game thread alternates 16 ordinary frames with 16 packed frames.
The report uses complete 32-frame pairs, dropping the first three
intervals of each block. Separate launches can use `original` or
`packed`. Direct launches opt in with `NORTHLIGHT_M2_DRAW_BATCH=1`.
The default is off.

Only build 12340's verified shader path can start a packet. Adjacent
draws and vertex constants stay in submission order. A state or
resource command, a published queue prefix or the size cap ends the
packet. The renderer still sees every logical draw for materials,
shadows and lighting. Only identical alpha-tested depth writers can
request instancing from this path. The replay thread independently
checks the device state, mesh, shader, stencil and palette.

In `draw_batch_comparison`, producer `joined` counts removed queue
entries for draws and `uploads` counts inline constant updates. Replay
`saved` counts actual indexed submissions avoided by the palette path.
These numbers measure different work. Check Present intervals for FPS
and compare the material workload and actor shadow radius across runs.
Profiling builds, state-block recording and incompatible backends keep
the ordinary stream.

### Checking shared geometry uploads on x86 DXVK

Use a private English crowd scene with effects enabled, `--m2-engine-mode
optimized --m2-receiver combined --replay-work batch`. Keep the camera,
frame settings, assets and backend fixed across runs.

* `--geometry-handoff audit` keeps the conventional CPU mirror alongside
  the borrowed spans. Each span is compared at release. Check both lanes
  in `GEOMETRY_SHARE` for `errors=0` and the replay lane for nonzero
  `checked` bytes. A span can be released in a later frame.
* `--geometry-handoff rotate --replay-seconds 60` compares the original
  route with the handoff in alternating 16-frame blocks. The harness
  matches producer and replay counters by Present ordinal. It discards
  partial pairs and three transition frames per block. Use the paired
  Present intervals for throughput and thread counters for CPU costs.
* For a direct launch, `NORTHLIGHT_GEOMETRY_HANDOFF=1` enables the handoff.
  Leave the variable unset for the existing behavior.

The producer can reference a dynamic default-pool vertex or index buffer
slice for DISCARD and NOOVERWRITE writes of at least 128 bytes.
`inlineSaved` counts small referenced payloads below the usual 4096-byte
threshold. Some adjacent writes could already share a queue record.
`shared` counts bytes that replace an eager copy into an incomplete replay
mirror. `restored` on both threads counts bytes materialized later.
Driver writes, draw order, resource revisions and draw calls stay in place.
These counters describe CPU work and do not measure memory bus traffic.

### Checking parallel M2 lighting on x86 DXVK

On build 12340, use the private `crowd512` fixture with `--effects 1`,
`--m2-receiver combined` and `--replay-work batch`. Keep the camera, game
settings, DXVK and assets fixed. Run two separate comparisons.

* `--m2-engine-mode lights-audit` submits every point in each checked
  cell to the native selector. It reuses the same extra bank to check
  the worker shortlist, then restores the full result. Check
  `M2_LIGHT_AUDIT` for both bank counts, order and distance equivalence
  (`mismatches=0`). Counts include warmup and end at the last report.
  Do not use this run for FPS.
* `--m2-engine-mode lights-rotate --replay-seconds 60` alternates the
  existing serial filter and parallel preparation in 16-frame blocks.
  The first three frames per block are excluded. The report requires
  complete pairs with real worker participation. `light_ms` covers the
  selection calls, including job preparation, joining and native ranking.
  `work_ms` excludes recorded stream waits. Use Present intervals for FPS.

With the variable unset, automatic preparation requires all eight
animation lanes, 256 packed quads in the current grid and at least
one million point comparisons across 64 or more eligible roots.
`M2 light workers automatic=1` records the first automatic dispatch
that sent work to another thread. For a direct launch, use
`NORTHLIGHT_CROWD_LIGHTS=serial` to retain the serial filter or
`NORTHLIGHT_CROWD_LIGHTS=parallel` for the lower experimental thresholds
used by the audit and comparison (three lanes and 100,000 comparisons).
The producer snapshots coordinates and cells after animation. Workers
only read the packed data. The producer uses the original receiver and
light order, including the first four insertions whose x87 rounding
differs from later evictions. Unsupported clients, small groups, changed
positions and dense ties keep their existing handling. Run
`python tests/test_glue_lighting_selection.py` for native comparisons.

### Checking x86 particle simulation

On build 12340, `M2 particle step status=active` indicates that the
client calls the new age and movement loop. The engine retains the
original time steps, allocation, emission and random sequence. Each
expired ID moves to the free list and the loop immediately processes
the last live ID in its place. The proxy pairs the horizontal axes using
SSE2 double operations. The vertical axis preserves the original
gravity and drag rounding. Models, nested emitters, radial termination
and unsupported floating-point modes stay on the client implementation.

For a direct launch set `NORTHLIGHT_PARTICLE_STEP=0` to disable the
optimization or `NORTHLIGHT_PARTICLE_STEP=audit` to compare against the
client. `PARTICLE_STEP` reports cumulative checked lists, particles,
expirations and mismatches, including warmup. The audit compares the
particle pool and the active portions of both ID lists. It alternates
timing order and restores client data on a mismatch. Empty lists and
lists beyond the audit scratch limit are excluded from the comparison.
The per-particle times include timer overhead and exclude emission,
snapshot capture and validation. Run `python tests/test_particle_quads.py`
for both the simulation and geometry comparisons.

### Checking particle emitter groups on x86 DXVK

Use the private 512 NPC route with a stationary view, effects on,
`--present-intervals --m2-receiver combined --replay-work batch` and
the same release DLL throughout.

* `--m2-engine-mode groups-audit` checks the parallel result against the
  existing serial path on the same live input. The serial path supplies
  the vertex stream. Motion is compared on separate particle and live-list
  snapshots. Require both hooks, nonzero worker participation
  and zero errors. Counts exclude transition frames.
* `--m2-engine-mode groups-rotate --replay-seconds 60` compares the existing
  paired SIMD path and group preparation in 16-frame blocks. The harness
  discards three intervals per half and incomplete pairs. Repeat the run.
  Inspect `group_comparison` for geometry, producer work and Present times.
* With `EngineMode=accelerated` on the supported x86 client, use
  `--m2-engine-mode pipeline-audit` to validate asynchronous geometry and
  group motion against the native inputs. `pipeline-rotate` measures them
  together against serial expansion. `NORTHLIGHT_PARTICLE_GROUPS=pipeline`
  requests this experiment at launch. Workers use private snapshots. The
  submitting thread checks the live list again before copying the result.
  A late list takes the serial path immediately. `late` counts those lists
  and `frozen` counts the input particles in submitted snapshots. Inspect
  total Present time alongside producer work and waiting time.
* `NORTHLIGHT_PARTICLE_GROUPS=1` selects the worker path in a direct launch.
  Use `NORTHLIGHT_PARTICLE_GROUPS=0` to force serial expansion even
  with the [accelerated defaults](development.md) active.

To test all CPU checks together with physical model instances, use
`--m2-engine-mode pipeline-audit --m2-capture-audit --m2-receiver verify
--replay-work instances --draw-packets packed --m2-producer verify` in
the private accelerated crowd fixture. This is a correctness run. It
requires both emitter hooks and complete live checks of index rejection
and material evaluation in the Present window. For direct replay, use
`--m2-capture-audit --m2-receiver combined --replay-work direct`.
The two CPU checks compare against the original implementation. Use
the runtime options below for timing without verification overhead.

The verified x86 accelerated direct replay path also accepts
`NORTHLIGHT_M2_INDEX_BUDGET=audit`. It counts proposed early rejections
and runs the original capture. Require nonzero `predicted`, equal
`checked`, and zero `errors` in the `M2_INDEX_BUDGET` samples. A valid
prediction fails on the original byte budget and charges zero bytes.
`rotate` alternates the same 64-frame cycles as material evaluation.
Early rejection is enabled by default on this path. Set
`NORTHLIGHT_M2_INDEX_BUDGET=0` to keep the original capture path.
This decision is local to shadow capture. It never suppresses a game
draw and cannot spend the near reserve on a distant object.

On the accelerated x86 DXVK direct path a crowded view can spend the
4 MiB near reserve on other characters before the local character appears
in draw order. After one frame with eligible roots, a further 512 KiB per
frame can cover the nearest skinned sections on the existing view ray.
All these sections share the same cumulative byte limit. The regular draw
count cap still applies. Under memory pressure and with actor shadows off
both reserves are unavailable. `NORTHLIGHT_FOREGROUND_SHADOWS=0` disables
the additional allowance. With `NORTHLIGHT_FOREGROUND_SHADOWS=audit` the
`M2_FOREGROUND` samples show the previous nearest depth, the number of near
reads completed above the normal limit, and the total capture bytes.
A missing or non-finite root cannot open the foreground allowance.

Use `--check-player-shadow` for the private daytime x86 DXVK Dalaran
`crowd512` fixture at 3840x2160 with effects on. It requests a fresh
game screenshot after timing and checks the red channel under the
character against adjacent pavement. A ratio outside 0.25 to 0.82
or a reference below 32 fails the check. The default camera, enGB
interface and Quality lighting were used to calibrate the two patches.
Inspect the image if lighting or the fixture changes. This test catches
an absent local shadow even when the global shadow pass is enabled.

To compare writing tracked dynamic geometry to a DXVK lock and its CPU
copy in one pass, use `--m2-uploads rotate --replay-work direct
--m2-receiver combined --replay-seconds 120` in the accelerated crowd
fixture. The `upload_comparison` report requires complete `M2_UPLOADS`
samples, zero copied bytes in control blocks and actual uploads in the
candidate. Each full cycle has four 16-frame blocks. The two middle
blocks enable the optimization. Compare the inner twelve intervals
of each block. `REPLAY_WORK` keeps its original batch invariants.

The verified accelerated x86 DXVK defaults request the combined write.
Use `NORTHLIGHT_M2_UPLOADS=0` to disable it, or set it to `1` explicitly
for a direct comparison with manual replay options. The AVX routine shares the
register transfer kernel. Smaller updates and CPUs without usable AVX
keep the existing SSE2 or portable routines. Lost mappings and resource
invalidation still require a write to every successful driver lock.

With the verified accelerated x86 DXVK direct path, the optional
`NORTHLIGHT_PARTICLE_MATERIAL=1` uses recognized color and UV instructions
for CPU sampling of particle lights. It does not change the GPU shader.
Leave it unset for the interpreter. At launch `audit` compares both paths
on live vertices and uses the reference on a mismatch. Require nonzero
`planned`, equal `checked` and zero `errors` in the `PARTICLE_MATERIAL`
samples. Use `rotate` for repeated 64-frame cycles with the two middle
16-frame blocks as the control. Exclude transition frames and incomplete
cycles. The harness strips ambient Northlight variables, so use an explicit
private fixture override when testing these launch options.

`PARTICLE_GROUPS` counts supported particle inputs in `eligible`, accepted
inputs in `prepared` and the subset prepared outside the submitting thread
in `offloaded`. `geometryNs` measures wall time inside supported vertex
callbacks including dispatch, joining, checks, publication and serial
fallback. It excludes simulation, client setup, unsupported native lists
and draw submission. `animationNs` measures the entire root AnimateST loop,
including the motion join. It also covers lights, ribbons, camera updates and
attachments. `motionWorkers` is the subset of grouped particle steps
(`motion`) processed outside the producer. Only compare timings with audit
disabled.

### Checking x86 particle vertices

Build 12340 can expand simple particle lists in the proxy. The game still
owns the live list, depth queue, bounds transform and draw
submission. The optimized loop reads live IDs in order and prefetches up
to six particles ahead. It requires matching code, vertex layout and
floating-point mode. Depth-sorted lists stay in the native loop.

With `EngineMode=accelerated`, `fullTracks=1` in the particle startup
log indicates support for head-only lists with independent scale tracks.
The client still interpolates the keys and computes random variations.
Northlight applies the two scales separately during vertex expansion.
Full-track emitters with tails, special projections, model particles or
an unrecognized interpolation routine stay on the original path.

For a direct launch set `NORTHLIGHT_PARTICLE_QUADS=0` to disable the path
or `NORTHLIGHT_PARTICLE_QUADS=audit` to build a second stream in scratch
memory. Audit leaves the original output on screen. Check `M2 particles`
for coverage (`supported` versus `calls`) and `mismatches=0`. The counters
cover completed reporting intervals. Sampled times include instrumentation
and the native call runs second. Compare regular Present intervals for FPS.
Use `python tests/test_particle_quads.py` for the x86 differential tests.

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
Add `--stress-laps 2 --timeout 420` for repeated streaming and memory pressure.
Use `--stress-texture-cache-mib 0` to test the client default. Run a separate trial
with `--render-profile` for a deeper pass breakdown. For a hardware-specific
gate, pass `--stress-max-frame-ms` with the maximum permitted interval and
`--stress-require-recovery` to require a late positive GI and directional
shadow witness wherever the route expects both. If the destination has no
active directional light, the gate requires the destination's complete shadow
geometry and Northlight ownership instead. All eleven stops require both
checks, including the dive. A late recovery also fails if consecutive negative
samples span more than one second of timed gameplay. The report records
the duration in `longest_gameplay_absence_ms` and the initial delay from the
first matching world sample in `first_after_world_ms`. Gaps up to the next
positive observation do not extend a measured absence.

The x86 SDR D3D9 runs on Windows and DXVK also require a confirmed water
surface draw in Ratchet harbour and an underwater draw on each dive. The
water host must report the draw in the same frame as the world sample.
Cache reductions can outlast a transfer. The renderer suspends water and
lens effects below 192 MiB of free address space or a 30 MiB largest gap.
They can resume with at least 256 MiB available and a 40 MiB gap even while
cache limits remain reduced.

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
| Stormwind Keep | 12:00 | Clear | Throne room, no crowd or spell bursts, GI, shadows and lamps |
| Searing Gorge | 14:00 | Sandstorm | Magma shading, dust and sand lens |
| Valgarde | 18:00 | Heavy rain | Cliff silhouettes, fog, coast, translucent effects and reflections |
| Icecrown | 23:00 | Heavy snow | Aurora, moonlight, fog banks, snowfall and lens frost |
| Ratchet return | 12:00 | Clear | Reappearance of the original scene after map changes |

A checkpoint waits briefly after arrival, then holds for 1.5 seconds and
turns the camera left and right for four seconds each. At crowded stops
each turn starts a burst of native spell visuals and animations on a distributed subset of the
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
  between samples. Short gaps can still pass the recovery gate.
- `gameplay_replay` reports the increase in dropped shadow packets and
  denied buffer growth requests between the first and last sampled world
  frames of each gameplay window. A retry can succeed after a denial.
  With `--stress-require-recovery`, a positive `dropped_packets` count fails
  the visit even when the shadow composite stays active. A denied buffer
  growth can recover through reuse without a drop. The counters exclude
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
