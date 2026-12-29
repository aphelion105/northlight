# Northlight performance and correctness review

**29 December 2026 · 31 focused implementation plans**

Start with [frame attribution](northlight-01-frame-pacing.PLAN.md). In parallel, test four suspected failure modes involving [terrain reach loss](northlight-12-directional-shadows.PLAN.md), [lamp job waits on map changes](northlight-14-point-shadows.PLAN.md), [wrong-generation probe data](northlight-10-probe-gi.PLAN.md) and [fog compute input hazards](northlight-19-volume-fog.PLAN.md). The first GPU prototype should target the six-face synchronous lightning readback on D3D11. To test whether indirect lighting can catch up faster after a map change, benchmark large batches of new GI rays on a resident Vulkan scene.

**Evidence boundary.** This is a source review of the local `codex/hdr-world-radiance` checkout based on `27eb5c184533470bf57417b8535034ad54a11af0`, including concurrent working-tree changes to HDR, Aurora, the benchmark and linked integration. The [Tideglass review at 9d613f8](https://github.com/chompDev/northlight/blob/9d613f83556f0912d500d3bcae9d9477af30263e/docs/plans/tideglass-performance-review-20261229.PLAN.md) supplies the review structure. Its water renderer remains a separate workstream. Plan 28 covers the surrounding Northlight contracts. Source links point to the corresponding code on `main` at `1b00bcda`. The HDR working tree also contains changes that have not landed on that baseline. Recheck the named functions and the availability of branch-specific tests before implementation. No new gameplay benchmarks, GPU captures or failure reproductions were run for this review.

**Bug-fix rule for every plan.** Write the smallest reproducing test first. Observe the expected failure on the target path before editing production code. Fix one cause, rerun the failing test and its negative control, then run the affected gates. If the test already passes, document the protecting invariant or revise the hypothesis. A code observation establishes what a branch does. It does not establish a crash, visible artifact or speedup.

## Where to start

| Symptom | First comparison | Decision |
|---|---|---|
| A long frame while teleporting or turning | [Outstanding lamp futures](northlight-14-point-shadows.PLAN.md), [mesh publication](northlight-09-world-streaming.PLAN.md) and [memory trim](northlight-30-memory-pressure.PLAN.md) in the same trace | Fix waits on obsolete work before reducing shading. |
| High CPU load in a crowd | [Animation finish](northlight-31-engine-workers.PLAN.md), [capture and replay](northlight-06-geometry-replay.PLAN.md) and [time to EVENT](northlight-05-d3d9-stream.PLAN.md) | Locate which queue prevents progress. A late GPU query can begin with a late CPU submission. |
| Fast frames with stale lighting | [Probe publication](northlight-10-probe-gi.PLAN.md), [emitter selection](northlight-13-local-lights.PLAN.md), [face refresh](northlight-14-point-shadows.PLAN.md) and [angular capture](northlight-18-aurora-flash.PLAN.md) | Optimize age at first correct visible use, then check frame tails. |
| Cost grows with display resolution | [copies](northlight-03-resource-history.PLAN.md), [AO](northlight-15-ambient-occlusion.PLAN.md), [bloom](northlight-16-bloom.PLAN.md), [fog](northlight-19-volume-fog.PLAN.md) and [output](northlight-24-hdr-output.PLAN.md) | Compare 1080p and 4K at the same camera and quality. Separate shaded pixels, transfer bytes and CPU waits. |
| Spike after enabling an effect | [pipeline creation](northlight-04-pipeline-startup.PLAN.md), [sky assets](northlight-17-celestial-sky.PLAN.md), [height recovery](northlight-22-material-relief.PLAN.md) and [LUT upload](northlight-25-regional-colour.PLAN.md) | Split cold creation, repeat use, cache miss and failed retry. |
| Hitch while changing settings or display | [service and panel](northlight-26-settings-overlay.PLAN.md) plus [WSI and exposure](northlight-24-hdr-output.PLAN.md) | Attribute the wait inside Present before changing VSync or queue depth. |

## Plan register

**First** means an attribution gap, a correctness risk or a credible blocking operation worth reproducing early. **Next** means optimize after the relevant baseline exists. **Focused** means use a separate scenario. A demonstrated defect takes priority in every row. The route column identifies which hosts to check. Availability varies by feature, preset, capability and host.

| Plan | Order | Route | First question to resolve |
|---|---|---|---|
| [01 · Frame pacing, profiler attribution and adaptive quality](northlight-01-frame-pacing.PLAN.md) | First | All | Separate measurement bias from an actual hitch. |
| [02 · Stock Vulkan world recognition, masks and draw replay](northlight-02-vulkan-capture.PLAN.md) | First | Layer | Check that one world frame produces one complete injection. |
| [03 · Render targets, temporal history and GPU lifetime](northlight-03-resource-history.PLAN.md) | First | Layer | Discard a history writer and test the next reader. |
| [04 · Shader warm-up, variants and first-use stalls](northlight-04-pipeline-startup.PLAN.md) | Next | All | Attribute slow startup, driver specialization and first draw. |
| [05 · D3D9 command stream, queries and frame latency](northlight-05-d3d9-stream.PLAN.md) | First | 9 | Distinguish queued replay, native readiness and wake-up delay. |
| [06 · Geometry capture, model normals and crowds](northlight-06-geometry-replay.PLAN.md) | Next | 9 | Count snapshot bytes, worker joins and duplicated actor transforms. |
| [07 · D3D11 draw interception, copies and readback](northlight-07-d3d11-host.PLAN.md) | First | 11 | Probe view-dependent identity and immediate Map stalls. |
| [08 · Source-linked Vulkan frame and submission ownership](northlight-08-native-vulkan.PLAN.md) | Next | Linked | Join submission serials with worker and light-preparation waits. |
| [09 · World streaming, residency and publication](northlight-09-world-streaming.PLAN.md) | First | 9, shared assets | Track publication retries and the first usable region. |
| [10 · Probe GI, acceleration structures and atlas updates](northlight-10-probe-gi.PLAN.md) | First | All | Prevent wrong-map GI and find the GPU tracing crossover. |
| [11 · Receiver lighting, temporal resolve and native light removal](northlight-11-world-lighting.PLAN.md) | Next | All | Preserve baked light and count repeated receiver work. |
| [12 · Sun, moon, actor, contact and blob shadows](northlight-12-directional-shadows.PLAN.md) | First | All | Exercise extended terrain rejection before tuning filters. |
| [13 · Catalogue, equipment, windows and particle lights](northlight-13-local-lights.PLAN.md) | Next | All | Track dark windows, stale emitters and overlap per batch. |
| [14 · Lamp shadow cubes, held lights and moving casters](northlight-14-point-shadows.PLAN.md) | First | All | Measure map-switch waits and oldest face age. |
| [15 · Contact AO, actor correction and colour bounce](northlight-15-ambient-occlusion.PLAN.md) | Next | All | Test invalid neighbours before spending a second depth fetch. |
| [16 · Contact, wide and HDR bloom](northlight-16-bloom.PLAN.md) | Next | All | Pair only linear vertical taps and check tiny emitters. |
| [17 · Sky, celestial bodies, clouds and horizon](northlight-17-celestial-sky.PLAN.md) | Next | All | Separate first-use sky assets, cloud fill and visibility lag. |
| [18 · Aurora radiance and lightning](northlight-18-aurora-flash.PLAN.md) | First | 11, Layer, Linked, 9 | Check same-frame readback and delayed light publication. |
| [19 · Atmosphere, volumetric fog, shafts and banks](northlight-19-volume-fog.PLAN.md) | First | All | Validate transfer-to-compute dependencies and field recovery. |
| [20 · Spells, translucent fog and foreground protection](northlight-20-spell-fog.PLAN.md) | Next | All | Measure split costs and fallback duration while preserving order. |
| [21 · Precipitation, shelter and lens simulation](northlight-21-screen-weather.PLAN.md) | Next | All | Explain roof crossings, simulation time and lens overdraw. |
| [22 · Normal generation, parallax and displacement](northlight-22-material-relief.PLAN.md) | First | 9, 11, Layer, Linked | Reproduce height data returning synchronously to CPU. |
| [23 · Foliage, wet surfaces, snow and specular light](northlight-23-surface-weather.PLAN.md) | Next | Supported draws | Preserve foliage state and weather observation identity. |
| [24 · HDR composition, exposure, UI and presentation](northlight-24-hdr-output.PLAN.md) | First | HDR-capable paths | Separate CPU transport, exposure and display waits. |
| [25 · Regional grading, tone curves and LUT residency](northlight-25-regional-colour.PLAN.md) | Next | All | Verify repeated LUT copies and latest-key responsiveness. |
| [26 · Settings service, live preview and overlay](northlight-26-settings-overlay.PLAN.md) | Next | All | Time draft-to-pixel and test partial publication. |
| [27 · Character selection, backdrop lighting and weather](northlight-27-menu-scenes.PLAN.md) | Focused | Supported backdrops | Detect stale scene geometry and idle rebuilds. |
| [28 · Native liquids, effect masks and heat shimmer](northlight-28-liquid-boundary.PLAN.md) | Next | All | Retain native liquid masks and bound fire shimmer work. |
| [29 · Installer, world cache and asset preparation](northlight-29-offline-cache.PLAN.md) | Focused | Installer | Measure worker gaps, archive traffic and tail imbalance. |
| [30 · Address space, memory pressure and cache retirement](northlight-30-memory-pressure.PLAN.md) | First | 9, especially x86 | Separate memory admission, trim and rebuild spikes. |
| [31 · x86 engine mode and animation scheduling](northlight-31-engine-workers.PLAN.md) | Focused | 9 x86 only | Measure engine callback imbalance independently of replay. |

## Architecture and dependencies

The [integration map](../../development.md#renderer-integration-paths), [ownership guide](../../architecture.md) and [feature matrix](../../effect-parity.md) define the initial route boundaries. Validate the running feature flags and pixels against the checkout. The parity matrix and experimental HDR or material paths can differ. The [layer gates](../../../src/vklayer/vklayer_logic.h#L328) are distinct from driver capability, actual runtime activation and visual acceptance.

| Route | Frame ownership | Performance boundary |
|---|---|---|
| **9 x86** | D3D9 proxy, optional verified engine acceleration, direct or streamed submission | Game hooks, producer copies and replay waits can precede the effect timer. Include address-space pressure. |
| **9 x64** | D3D9 proxy with x64 world inputs | Measure native and DXVK separately. Exclude x86 engine work. |
| **11** | D3D11 add-on and ReShade callbacks | Attribute immediate-context state, readbacks, MSAA copies and callback order. |
| **Layer** | Stock x64 Vulkan, journals, world injection and present wrapper | Track primary and secondary generation, actual queue execution and presentation. Check the [DXGI routing requirement](../../x64-vulkan-layer.md#dxgi-presentation-on-the-stock-x64-client). |
| **Linked** | Source-linked x64 Vulkan, explicit frame slots and worker submission | Use the [tracked patch](../../../scripts/integrations/wowdecomp/northlight-x64.patch). Validate linked D3D9Ex separately when touching shared scheduling. |

### Follow the data through a frame

1. **Demand and capture.** [Effective requirements](../../../src/core/frame_requirements.h#L14) decide when geometry, normals, distance, probes and water coverage are needed on the proxy. Capture can precede final material availability. Distinguish a cold disabled feature from a [warm comparison toggle](../../../src/core/effect_switches.h#L3). Verify scene admission and the camera belonging to the actual draws.
2. **Off-thread producers.** Archive-derived terrain, models and lights feed streaming, shadow casters, roof queries and GI. Settings revisions, sky art, LUTs and probe snapshots can finish at different times. Record source map, revision, request serial, completion, upload and first use. Never join these parallel stages into a sum of milliseconds.
3. **Stock Vulkan reference order.** [World recording](../../../src/vklayer/vk_layer_northlight.cpp#L4538) gathers masks, original names and conditional liquid captures. Sky and shadow preparation precede [pre-AO colour, lighting, history, local lights and composite](../../../src/vklayer/vk_layer_northlight.cpp#L4900). Bloom can sample early. AO, night adjustment, surface and atmosphere work follow. [Late composition](../../../src/vklayer/vk_layer_northlight.cpp#L5046) includes underwater and veil when eligible, bloom, appearance, shimmer, name restoration and screen weather. Inline spell handling and HDR branches alter resource ownership. Label every snapshot by its preceding writer.
4. **Submission and display.** A recorded operation may never execute. Join actual submits, waits, timestamp availability, completed slot, UI, output conversion and present result. Compare same-world/changed-output and same-output/changed-world separately. Report input-to-present as a proxy unless display scan-out was measured.

Keep backend-specific resources local. Share only neutral math, immutable data contracts and tests. Validate the [Vulkan rules](../../../.agents/docs/vulkan-layer-rules.md) for lifetimes, feature negotiation, mask ownership, barriers and pipeline restoration. Keep x64-only work isolated and preserve fallback on unsupported devices.

## CPU and GPU decisions

| Priority and work | Experiment | Keep or reject |
|---|---|---|
| 1 · [D3D11 lightning](northlight-18-aurora-flash.PLAN.md) | Reduce faces and consume the resulting light on GPU in the same frame. | Keep if blocking Map time disappears with the same first illuminated frame. Reject a smaller synchronous readback that still stalls. |
| 2 · [New probe transport](northlight-10-probe-gi.PLAN.md) | Compare CPU BVH, GPU traversal and optional ray queries over actual dirty batch sizes. | Use the fastest measured range per device with warm resident geometry. Keep cached relights and small batches on CPU. |
| 3 · [Mixed height data](northlight-22-material-relief.PLAN.md) and [output transfer](northlight-24-hdr-output.PLAN.md) | Avoid GPU → CPU → GPU traffic through proven reuse, an owned CPU source or the existing GPU output route. | Count both synchronization and memory. Retain the compatible fallback. |
| 4 · [Dense local lights](northlight-13-local-lights.PLAN.md), [face references](northlight-14-point-shadows.PLAN.md) and [caster ranges](northlight-12-directional-shadows.PLAN.md) | Compare GPU tile lists and ordered compaction against CPU rejection, cached faces and scissors. | Require resident inputs, deterministic overflow handling, no per-draw readback and a win in dense scenes. |
| 5 · [Actor transforms](northlight-06-geometry-replay.PLAN.md) and [particle expansion](northlight-21-screen-weather.PLAN.md) | Upload a compact pose or instance record and reuse it across GPU consumers. | Retain CPU work needed by callbacks, collision and BVHs. Count duplicated transforms. |
| Already on GPU · [AO](northlight-15-ambient-occlusion.PLAN.md), [bloom](northlight-16-bloom.PLAN.md), [volume integration](northlight-19-volume-fog.PLAN.md) and [surface lobes](northlight-23-surface-weather.PLAN.md) | Reduce texture reads, intermediate bytes or repeated dispatches. | Inspect compiled shader variants. Reject worse edge quality, register pressure or higher p99. |
| CPU by default · [settings](northlight-26-settings-overlay.PLAN.md), [archive preparation](northlight-29-offline-cache.PLAN.md), [memory admission](northlight-30-memory-pressure.PLAN.md) and [engine callbacks](northlight-31-engine-workers.PLAN.md) | Reduce critical sections, redundant reads, queue imbalance and stale jobs. | Moving a decision to GPU is unattractive when the next operation immediately needs the answer on CPU. |

The [December GPU feasibility review](../../investigations/hardware-ray-tracing-20261228.md) reports a large-batch crossover in an isolated D3D11 experiment. It does not establish a hardware ray-query win. Compare end-to-end availability under real concurrent rendering. For each experiment log upload, build, dispatch, synchronization, readback if any, CPU work eliminated, extra resident bytes and the observed change on the critical path. Use paired measurements instead of adding overlapping spans.

## Latency register

These are source-defined windows, maxima or policies. An entry of 250 ms here does not imply a 250 ms blocked frame. Measure the actual wait, age and reason independently.

| Boundary | Existing behaviour to test | Observable |
|---|---|---|
| [Startup](northlight-04-pipeline-startup.PLAN.md) | 3 ms checked between creation jobs on several hosts | Longest job, deadline overrun and first useful frame |
| [EVENT and stream](northlight-05-d3d9-stream.PLAN.md) | 16 ms EVENT/FLUSH polling window, separate queue backpressure and pumped waits | Enqueue → replay reaches event → GPU ready → caller wakes |
| [Camera and fog inputs](northlight-02-vulkan-capture.PLAN.md) | Up to 1,800 held frames, potentially longer near the last sample | Age of draw-matched projection and invalidation on a camera change |
| [World pages](northlight-09-world-streaming.PLAN.md) | Soft upload allowances and 1 s mesh retry after certain failures | Admission → first drawable page → full replacement |
| [GI](northlight-10-probe-gi.PLAN.md) | 200 ms actor-root sampling, 250 ms partial publication gate, 300/450 ms blending, separate retries | First correct sample and time to full weight |
| [Point shadows](northlight-14-point-shadows.PLAN.md) | 1–6 faces per eligible update on reusable cubes, plus refresh and hold policy | Oldest face, actor age and full cycle duration |
| [Sky](northlight-17-celestial-sky.PLAN.md) and [emission](northlight-18-aurora-flash.PLAN.md) | 60/140 ms edge constants, Aurora 250 ms capture and 1,500 ms expiry, stock flash acceptance up to two frames | Source age, readback readiness and response after a cut |
| [Spell deferral](northlight-20-spell-fog.PLAN.md) | Capacity cooldown can grow from 30 to 120 frames with additional pressure pauses | Hazard → flush → first eligible deferred frame |
| [Shelter](northlight-21-screen-weather.PLAN.md) and [menu geometry](northlight-27-menu-scenes.PLAN.md) | 250 ms refresh policies with distinct motion and validity rules | Roof crossing → last new drop, backdrop change → correct BVH |
| [Adaptive quality](northlight-01-frame-pacing.PLAN.md) | 0.3 s smoothing, 0.5 s down pressure, 0.25 s settling and 2–32 s recovery | Sample age, valid fraction, transitions and level dwell |
| [Presentation](northlight-24-hdr-output.PLAN.md) and [overlay](northlight-26-settings-overlay.PLAN.md) | Blocking HDR slot reuse, overlay 2 s exceptional timeout, downstream present | CPU fence wait, queue dependency, conversion, driver block and present result |
| [Memory](northlight-30-memory-pressure.PLAN.md) and [installer](northlight-29-offline-cache.PLAN.md) | 1/3 s guard sampling, 10 s recovery hold, 0.5 s child polling on the applicable path | Observation lag, trim and rebuild p99, idle worker gaps |

## Verification

### Establish an attributable baseline

1. Record commit, local diff and shader/asset identity, client build, architecture, route, driver, GPU, CPU, display mode, resolution, VSync, frame cap, worker settings, `RenderProfile`, quality, adaptive level, cache status and scene. Verify feature activation with an isolated reference image or counters. A native fallback is a different cohort.
2. Run an optimized build with the same camera and settings in alternating A/B/B/A order. Start with two blocks and at least 1,200 steady presents per run where feasible. Repeat noisy results, especially single-pair differences below 1 ms. Keep loading, cold activation, warm steady state and transitions in distinct cohorts. Use captures for correctness separately from timing. Save logs before relaunch.
3. Reuse [benchmark cases and scenes](../../../scripts/benchmark_gameplay.py#L32) such as `x86-native`, `x86-dxvk`, `x64-native`, `x64-dxvk`, `x64-d3d11`, `x64-vklayer` and `native-vulkan`. Choose supported combinations. Use `crowd8`, `crowd128` and `crowd512` for scaling, `ratchet` and `valgarde` for motion, `aurora`, `canopy`, `quest`, `goldshire_inn`, `underwater` and `magma` for isolated effects. Use dedicated failure fixtures for abandoned work, memory pressure and timing faults.
4. Measure renderer frame interval, CPU busy versus blocked time, worker queue and execution, GPU pass timestamps and first-visible age. Keep query reads asynchronous. Only compare timestamps within a common or calibrated clock domain. Report missing, disjoint, partial and late results. Preserve overlap and spanning flags. Do not equate Lua FPS, one component speedup or the sum of family timings with end-to-end gain.
5. Use paired per-run medians and p95/p99, worst transition, hitch count per 1,000 presents above the chosen refresh budget and missed or dropped frames. At 60 Hz one interval is 16.67 ms, at 120 Hz it is 8.33 ms. Report variation across launches. Measure both the frame intervals and the freshness of the effect.

### Run gates in implementation order

Follow the [test rules](../../../.agents/docs/testing-rules.md) and [live measurement guidance](../../../.agents/docs/live-client-testing.md). From the repository root, select the tests linked in the relevant plan. The commands below illustrate the progression. Replace the example with the affected names. These are future implementation checks.

```powershell
python scripts/run_tests.py --agent --list
python scripts/run_tests.py --agent --discard-passed test_gpu_budget
python scripts/run_tests.py --agent --discard-passed --suite architecture
python scripts/check_layout.py
python scripts/run_tests.py --agent --strict --require client
```

Run native and GPU checks, builds and package verification outside the restricted Windows sandbox. Run each new or previously failing GPU case alone first. Check source, architecture, shader freshness, relevant GPU or packaging suites as appropriate. Rebuild generated artifacts through their owners. Use the full suite once at final acceptance. Keep the final report for the exact reviewed tree. A stale report, skip or missing client leaves that coverage open. Preserve English UI and artifacts.

### Decide and record

| Record per change | Required evidence |
|---|---|
| Cause | Failing case and negative control for a fix, or baseline showing measurable cost for an optimization |
| Before and after | Scene, settings, serials, CPU busy/wait, GPU time, frame p50/p95/p99, first-visible age, peak CPU/GPU bytes and active work counts |
| Correctness | State restoration, pixel/geometry reference, temporal sequence, fallback, resource teardown and affected host coverage |
| Decision | Keep a fix when the failing case passes without creating a regression. Keep an optimization when the target improves beyond observed noise and no quality, latency or memory regression remains unexplained. Otherwise retain the baseline and record why. |

Measure one change per comparison. For a risky GPU path keep a capability-gated fallback and a way to reproduce the original path. Record which workloads benefit, where the crossover lies and which routes remain unverified.
