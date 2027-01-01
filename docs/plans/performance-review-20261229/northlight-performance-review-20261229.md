# Northlight performance and correctness review

**29 December 2026 · 31 focused implementation plans · updated 1 January 2027**

**Implementation status.** The [eighth pass](#eighth-implementation-pass-on-rendering-and-streaming) covers shared renderer work, backend-specific submission costs and world streaming. The [register](#plan-register) lists the implemented scope and remaining checks for each plan. The [seventh pass](#seventh-implementation-pass-on-crowd-shadows) traces the Dalaran workload to particular emitters and separates light from shadow cost. The [sixth pass](#sixth-implementation-pass-on-queries-memory-and-lamp-shadows) covers D3D9 query order, memory recovery and Vulkan resources. The [fifth pass](#fifth-implementation-pass-on-frame-ownership-and-failure-recovery) includes offline RTX 4090 results for [GI updates](#probe-publication-and-availability), [Aurora](#aurora-capture-and-integration), [lightning](#d3d11-lightning-readback) and [directional shadows](#shared-directional-resolve-on-geforce-rtx-4090). The compact flash reduction remains opt-in and direct GPU lighting remains a prototype. The Dalaran figures cover the stationary x86 DXVK case. Moving-camera comparisons and the crossover for GPU ray tracing remain open.

**Scope and baseline.** The original review covered the local `codex/hdr-world-radiance` checkout at `27eb5c184533470bf57417b8535034ad54a11af0` with concurrent HDR, Aurora, benchmark and integration edits. The original source links refer to `1b00bcda`. The implementation was integrated against `092780aa`. The [Tideglass review at 9d613f8](https://github.com/chompDev/northlight/blob/9d613f83556f0912d500d3bcae9d9477af30263e/docs/plans/tideglass-performance-review-20261229.PLAN.md) supplied the review structure. The [Tideglass renderer](../tideglass-performance-review-20261229.PLAN.md) remains a separate workstream. Plan 28 covers the surrounding Northlight contracts.

**Bug-fix rule for every plan.** Write the smallest reproducing test first. Observe the expected failure on the target path before editing production code. Fix one cause, rerun the failing test and its negative control, then run the affected gates. If the test already passes, document the protecting invariant or revise the hypothesis. A code observation establishes what a branch does. It does not establish a crash, visible artifact or speedup.

## First implementation pass on stock x64 Vulkan

The initial CPU regressions exercise production code. The fifth pass adds device checks and synchronization validation.

| Plan | Corrected behaviour | Regression |
|---|---|---|
| 01 | Partial GPU samples hold adaptive quality and stay out of profile averages. A busy timer ring cannot repeat a previous sum as a fresh reading. | [Budget replay](../../../tests/test_event_budget.py) |
| 10 | An atlas from another map stays hidden. A transfer needs its own completion signal before it can serve as a patch base. A timed-out upload can use one spare set of images and staging buffers. | [Asynchronous pack and simulated device](../../../tests/vklayer_probe_upload.cpp) |
| 12 | Extended terrain requests retain their location and reach on rejection. Geometry, packed size and device range limits trigger a base-reach retry. Stale completions cannot lower the new region's reach. | [Terrain worker and scheduler](../../../tests/test_static_sun_rejection.cpp) |
| 14 | A map change cancels old lamp loads without joining them during recording. Obsolete held-light crops skip upload. A failed request delays only its own key. | [Blocked loaders and upload counter](../../../tests/test_lamp_arrivals.cpp) |
| 19 | Terrain and noise upload barriers cover compute reads on supported queues, including repeated uploads. Graphics-only queues use the fragment fallback. | [Recorded stage masks](../../../tests/vklayer_fog_barriers.cpp) |

The later Vulkan device checks cover repeated uploads and fog history. Lamp and terrain coverage after teleports, frame tails and time to the first correct frame still need a live comparison.

## Second implementation pass on cache identity and settings

| Plan | Corrected behaviour | Regression |
|---|---|---|
| 07 | D3D11 sky emission caches identity on the shader resource view. Each lookup respects its format and mip range. A resource write invalidates every view. | [Two views in both orders](../../../tests/d3d11_sky_identity_cases.h) |
| 13 | A Vulkan worker checks the light catalogue and its metadata separately. A stationary camera can recover a missing file or see a metadata-only edit. | [Real FGL and FGM files with controlled completion](../../../tests/vklayer_region_refresh.cpp) |
| 19 | A failed fog launch, missing central tile or failed field build can retry. A valid empty field clears obsolete ground and stays cached. | [Fog retry and teleport controls](../../../tests/vklayer_region_refresh.cpp) |
| 25 | The regional grading worker receives the newest requested key immediately. A failed launch or bake retries after 250 ms, doubling to a maximum of 4 s. | [Controlled failures and asynchronous worker](../../../tests/vklayer_grade_requests.cpp) |
| 26 | Saving supersedes queued drafts. Vulkan stages the settings change before acknowledgement and each frame retains its own celestial table. | [Queue ordering](../../../tests/test_settings_service.cpp) and [frame publication](../../../tests/vklayer_water_settings.cpp) |

Light file checks compare size and modification time. Replacing bytes while preserving both can evade detection. The fifth pass adds hardware D3D11 view checks. Region transitions at dusk and concurrent settings changes still need live coverage. The water reader retains its last valid values if the file is absent or invalid.

## Third implementation pass on publication and readbacks

| Plan | Corrected behaviour | Regression |
|---|---|---|
| 09 | The device thread checks retirement slots and bytes before preparing a world mesh commit. Four denied commits now make zero copies of the counted metadata and allocate zero material pixel tables. The current mesh stays available. | [Commit gate with a full queue](../../../tests/test_mesh_buffer_store.cpp) |
| 18 | Vulkan keeps a readback slot busy if the copy succeeds and its fence submit fails. A later submit on the same queue fences the lost sample for retirement. The Aurora source for new GI requests expires 1,500 ms after capture. Flash direction uses the capture camera and old or duplicate results are dropped. | [Simulated queues, camera turns and selection changes](../../../tests/vklayer_sky_readbacks.cpp) |
| 18 | The D3D11 lightning accumulator compares unclamped peaks across all six faces before limiting the emitted sample. A peak of 18 can no longer replace a peak of 24. | [Both face orders](../../../tests/test_aurora_source.cpp) |
| 27 | Vulkan menu geometry and shelter results follow the current scene generation and vertex revision. Incomplete captures of confirmed actors keep precipitation off. An unchanged vertex packet reuses the previous build. | [Delayed A to B to A, changed pose and failed captures](../../../tests/vklayer_menu_geometry.cpp) |
| 30 | A walk started before or on the trim completion tick cannot resume surfaces or start the recovery hold. A fresh observation is required, including across tick wrap. | [Memory recovery and surface admission](../../../tests/test_surface_memory_admission.py) |

The fifth pass adds Vulkan lifetime checks on a device and D3D11 lightning comparisons. Menu shelter rays still need a live check. D3D11 staging readback remains synchronous. Queue preflight relies on single-threaded device ownership.

## Fourth implementation pass on temporal history and recovery

| Plan | Corrected behaviour | Regression |
|---|---|---|
| 03 | Vulkan publishes the light, distance and fog slots with their camera on successful submit. Reset, failed recording and handle reuse discard provisional state. Another primary can still produce its own current frame. The fifth pass extends the lifetime of the last submitted history across target recreation. | [Both submit APIs, discarded writes and recycled handles](../../../tests/vklayer_temporal_publication.cpp) |
| 04 | Failed dynamic depth creation wakes waiters and releases temporary modules and pipelines. A registration failure releases derived shaders across eight tables and leaves the game's original module usable. | [Factory failures, concurrent retirement and shader hooks](../../../tests/vklayer_dynamic_depth_lifetime.cpp) |
| 06 | The actor preparation worker starts only when the renderer can retain its inputs after a timeout. Allocation failure selects inline preparation. The timeout path no longer waits again for the worker. Shader registration reserves retirement space before publishing program pointers. Pressure releases the idle spare even when skinned captures stop. | [Stalled worker, shader registration and allocation failure](../../../tests/prepare_watchdog.cpp) |
| 17 | Each celestial body has one background job for reading, decoding and generating mip levels. A pending or missing disc keeps the native billboard visible. A failed upload can reuse a finished bake. Cloud noise jobs retain the successful half of a pair. | [Delayed jobs, missing artwork and independent retries](../../../tests/vklayer_cloud_recovery.cpp) |
| 19 | The froxel atlas now shares submission and lifetime rules with screen-space histories. A failed prefix can use the current build. Failed image, layout and compute pipeline allocations can recover. Noise and its quantiles stay together through an upload retry. | [Froxel history and compute failures](../../../tests/vklayer_froxel_history_cases.inl) and [noise recovery and barriers](../../../tests/vklayer_fog_barriers.cpp) |
| 21 | A stationary camera can retry a failed roof or fire lookup independently. A completed empty catalogue remains cached. A larger heat query cannot reuse a smaller shelter region. | [Slow workers, regions and cached empty results](../../../tests/vklayer_lens_region.cpp) |
| 29 | Reuse checks cover tiles, referenced models, light sidecars and point transmission. A non-dry run saves validated legacy inventories. Replaying a swap preserves staged manifest rows. An ambiguous legacy swap rebuilds the affected lighting while retaining verified geometry. | [Installer repair and migration](../../../tests/test_install_world_cache.py) and [interrupted swaps](../../../tests/test_point_transmission_install.py) |

In 200 alternating passes, the simulated device created 12 light, distance and regional fog images across two live sizes (previously 1,200). A separate 640×480 and 641×481 test needed six froxel images (previously 600). These counts measure creation calls. The fifth pass checks reuse on a device. Peak GPU memory and live frame times remain open. Check how often stock recordings qualify for reuse, especially with several graphics queues and frames in flight. Validate the first visible celestial disc during a slow load. The stock visible cloud volume remains disabled. Installer inventories detect missing paths and changed coverage. They do not authenticate the contents of a file under the same name.

## Fifth implementation pass on frame ownership and failure recovery

| Plan | Corrected behaviour | Regression |
|---|---|---|
| 01 | A missing Vulkan timer event or interleaved command buffer invalidates partial GPU sums even on delayed harvest. Panel, ordering, fence, recording, submit and driver times retain the inclusive present interval. The summary excludes overlapping and spanning frames from residuals and keeps them in percentiles. | [Budget faults](../../../tests/test_event_budget.py), [injected WSI timings](../../../tests/vklayer_hdr_publication.cpp) and [600-frame windows](../../../tests/vklayer_logic.cpp) |
| 02 | A new map or render area invalidates held projection candidates. A matched camera change cannot inherit incompatible haze rows. Releasing a command pool also retires its synthetic replay keys. | [Projection and fog](../../../tests/vklayer_projection_history.cpp), [draw camera](../../../tests/vklayer_frame_state.cpp) and [command journals](../../../tests/vklayer_temporal_publication.cpp) |
| 03, 19 | Destroying the sources of an unsubmitted recording releases its history, timers and readback slots. A submitted history survives destruction of every source view and command pool. At most one idle image set survives. A successful extent change releases the old idle set immediately. Both submit APIs keep the old set on failure. An early fence signal and command reset cannot replace the snapshot while the submit call is returning. | [Recreated targets, 4K replacement and retries](../../../tests/vklayer_temporal_publication.cpp) and [on-device fog](../../../tests/test_vklayer_gpu_atmosphere.py) |
| 05 | An ordered read observes the native failure in its replay epoch, even for an end issued during a pumped reset wait. A failed begin remains failed through the matching end. Status-only polls and wrapped generations cannot expose earlier data. | [Native issue faults](../../../tests/query_issue.cpp) and [terminal reuse](../../../tests/test_event_terminal_reuse.py) |
| 07, 10, 13 | A busy D3D11 map keeps the posed vertices, coverage and draw list together. A scene change invalidates pending geometry and both particle slots. Later client predicates cannot cancel copies. Failed timer and coverage queries release their slots without publishing results. | [Moving geometry](../../../tests/d3d11_lighting_cases.inl), [particle order](../../../tests/d3d11_particle_readback_cases.inl) and [query recovery](../../../tests/d3d11_gpu_timers.cpp) |
| 08 | A linked-client budget, preset or effective render-profile change retires queued timing samples before gameplay rearms the timer. | [Timing and frame ownership in the integration patch](../../../tests/linked_frame_contract.cpp) |
| 10 | D3D11 scopes the five-second retry to failed inputs and publishes geometry with its atlas. The linked Vulkan host retries a failed job after one second or reuses the completed solve on an upload retry. Generation-bound uploads can recover immediately when the map or device changes. | [D3D11 acquisition](../../../tests/d3d11_probe_retry.cpp), [hardware atlas checks](../../../tests/d3d11_probe_updates.inl) and [linked cascades and detail](../../../tests/linked_probe_contract.cpp) |
| 10 | The Vulkan worker invalidates both grids on ray-count changes or new geometry. A failed worker start, light preparation or actor replacement can recover. The 200 ms actor cache belongs to one device and map and clears on disable. | [Solver and publication](../../../tests/vklayer_probe_worker.cpp) and [actor roots](../../../tests/vklayer_actor_probe_roots.cpp) |
| 10 | Both Vulkan cascades discard the activation time and previous colour of a superseded pack. A recording that can no longer execute releases its staging slot. A late signal from a retired recording never seeds a patch. The detail texture can recover without a new solve. | [Upload and reset](../../../tests/vklayer_probe_upload.cpp), [image failures](../../../tests/vklayer_probe_images.cpp) and [command pool lifetime](../../../tests/vklayer_temporal_publication.cpp) |
| 11 | A marked world composite prepares every required receiver draw before writing the scene. The fallback can still apply the sun once if preparation fails. | [SDR, seeded HDR, fused HDR and individual room levels](../../../tests/vklayer_world_composite.cpp) |
| 12 | Explicit zero softness selects the uniform D3D11 actor filter for the sun and moon. Unbound tuning rows keep the legacy default. The shared directional benchmark drains the queue after at most 16 draws, with separate timestamps per chunk. | [R32 edges and R16 visibility](../../../tests/d3d11_contact_gpu.cpp) and [D3D9 comparison](../../../tests/shared_directional_gpu.cpp) |
| 12 | D3D9 skips empty actor maps. Vulkan tracks sun, moon and lamp selection separately, charges only actor work to the CPU budget and restores near coverage when detail allocation fails. Static depth maps and fades follow accepted submissions. | [D3D9 empty, mixed and failed passes](../../../tests/world_screen_effects_gpu.cpp), [selection and timing](../../../tests/vklayer_actor_detail.cpp), [cascade lifetime](../../../tests/vklayer_sun_publication.cpp) and [GPU recovery](../../../tests/test_vklayer_gpu_lighting.py) |
| 12 | Automatic terrain and decal replacement needs a successfully submitted visibility result. A models-only far map keeps the configured terrain policy. Descriptors and decal identity follow their device, recording and successful uploads, including staged rewrites and secondary execution. Failed buffer or template tracking leaves missing observations unknown and cannot propagate an allocation exception into the application. | [Descriptor and upload lifetimes](../../../tests/vklayer_blob_lifetime.cpp), [rendered decals](../../../tests/vklayer_blob_gpu.py) and [stock terrain](../../../tests/vklayer_terrain_weather_gpu.py) |
| 15, 16 | A failed post-lighting copy skips destructive AO and any bloom that needs the missing copy. Direct sun bloom retains its independent input. | [Exact RGBA comparisons for direct sun, deferred sun and lamps](../../../tests/test_vklayer_gpu_lighting.py) |
| 17, 18, 23, 28 | D3D11 uses the finest catalogued mip visible to the view. Sky capture preserves extra render targets, UAVs and predicates. Predicated first reads cannot cache a sky, planet or liquid identity. Liquid readback rejects a changed texture revision. Aurora requires the same complete asset family and expires from capture time. Lightning uses a same-frame peak reduction. | [Mip and texture identity](../../../tests/d3d11_sky_identity_cases.h), [native sky](../../../tests/d3d11_sky_cases.inl), [output bindings](../../../tests/d3d11_sky_targets.inl) and [flash parity](../../../tests/d3d11_flash_readback.inl) |
| 20 | A failed early spell curve publication leaves the inline draw native. A split secondary resumes once even when publication fails. | [Failed storage and curve updates](../../../tests/vklayer_spell_fog_publication.cpp) |
| 22 | A failed CPU height recovery uses one read opportunity per texture revision, model and frame. Other materials can still recover. The next frame can retry. | [Height ownership and injected failures](../../../tests/height_gpu_ownership.cpp) |
| 24 | D3D9 nonblocking presentation refuses synchronous staging. Vulkan resolves mixed batch results per swapchain and obtains wait storage before submitting conversions. The HDR fixture supplies all eight sampled inputs. | [Native retries](../../../tests/hdr_native_nonblocking.cpp), [mixed batches and allocation failures](../../../tests/vklayer_hdr_publication.cpp) and [stock resolve](../../../tests/vklayer_hdr_gpu.inl) |
| 28 | D3D9 water capture and both resolves stop on failed sampler reads or incomplete target detachment. They restore partial state and honour the device's MRT limit. Vulkan represents missing fragment outputs explicitly while keeping the framebuffer compact. | [D3D9 mask and resolve](../../../tests/test_water_mask_state.cpp) and [Vulkan colour outputs](../../../tests/vklayer_color_outputs.cpp) |
| 31 | The x86 worker rejects foreign attachments and checks the previous immutable packet before reusing a bone palette. A larger palette or changed combination requires fresh preparation. | [M2 worker guards](../../../tests/m2_worker_guards.cpp) |

The deterministic [presentation test](../../../tests/vklayer_hdr_publication.cpp) attributes 62 ms of simulated time to 11 ms of panel work, 3 ms of queue ordering, 7 ms of fence waits, 17 ms of HDR recording, 5 ms of submission and 19 ms of downstream presentation. Failed conversion charges no downstream time. These injected values check the [log fields](../../x64-vulkan-layer.md#frame-pacing-lines).

The [D3D9 binding fixture](../../../tests/test_pipeline_bindings_cpu.py) missed its [queue wake threshold](../../../tests/command_stream_scenarios.h#L1666) once while other fixtures were compiling. The same executable passed three isolated runs and a clean rebuild passed. Compilation can still overlap other builds. The runner now measures binding costs and wake latency in its serial phase. The middle sample of 100 wakes must remain under 700 µs and the maximum under 500 ms. The fixture logs both values.

The stock Vulkan atmosphere test exposed four consecutive frames without froxel reuse when it recreated all targets. The corrected test reuses history and rejects a 41-yard camera jump. The CPU fixture recreates the source targets eight times with six light, distance and fog image allocations. Device tests also exposed a missing HDR descriptor range and unused fragment output warnings. The water, depth, lighting, atmosphere and core fixtures were exercised with Khronos synchronization validation enabled.

### Probe publication and availability

The [D3D11 test](../../../tests/d3d11_probe_updates.inl) compares every channel of both 22³ layers, including previous SH, with an independent full CPU publication. It covers invalidated keys, a skipped base and a map change. Consecutive slots in the same row now use one box per affected plane. Runs stop at row and slice boundaries. Each layer accepts up to 16 runs, then repacks the affected channels. A dense repack reuses the same-map layout. A stale nonzero base requires fresh textures.

On the Ryzen 9 9950X3D and RTX 4090, driver 621.47, five ABBA blocks gave ten process launches per version. Each launch discarded five iterations and measured 61 per pattern. The table shows medians of the ten launch percentiles in microseconds, before → after. Submission includes CPU publication and D3D11 updates. Availability ends at a flushed GPU event. Both exclude input preparation, worker comparison and the readback used for verification.

| Changed slots | Update calls | Bytes submitted | Submit p50 | Available p50 | Available p95 |
|---|---:|---:|---:|---:|---:|
| 2 adjacent | 24 → 12 | 384 → 384 | 126.7 → 119.9 | 180.8 → 170.2 | 231.5 → 221.7 |
| 3 adjacent | 19 → 12 | 1,022,496 → 576 | 317.8 → 123.2 | 393.6 → 175.1 | 533.0 → 222.1 |
| 16 adjacent | 50 → 12 | 1,534,080 → 3,072 | 373.8 → 119.2 | 508.4 → 171.1 | 645.0 → 219.3 |
| 3 across a slice boundary | 19 → 24 | 1,022,496 → 576 | 284.6 → 126.7 | 382.5 → 182.5 | 508.7 → 228.8 |
| 3 scattered | 19 → 36 | 1,022,496 → 576 | 299.1 → 132.9 | 385.1 → 198.9 | 515.8 → 260.8 |
| 16 scattered | 50 → 192 | 1,534,080 → 3,072 | 356.2 → 240.1 | 492.2 → 372.3 | 619.7 → 437.7 |
| 17 scattered | 5 → 5 | 2,044,416 → 2,044,416 | 365.4 → 360.3 | 498.9 → 494.6 | 648.6 → 589.5 |
| Dense | 12 → 12 | 4,429,568 → 4,429,568 | 724.5 → 693.0 | 957.0 → 921.3 | 1,100.0 → 1,039.5 |

The higher call count for scattered changes is a trade-off. The worst case is now 208 calls per layer when all 13 planes change. A separate six-launch comparison limited multi-plane updates to five runs. At 16 scattered slots its median availability was 534 µs against 424 µs with the 16-run limit. Recheck driver overhead before generalising to other hardware. The test stops at availability and does not include solving, the first visible frame or the 300 ms blend.

The [Vulkan worker fixture](../../../tests/vklayer_probe_worker.cpp) loads two tiny scenes with different ground heights. Changing 16 rays to 64 previously returned the cached 16-ray near result. A failed light setup after replacing geometry could also expose the previous map's coefficients on retry. Both cascades now use the new generation. A different pending world prevents an interrupted solve from evicting the displayed one.

In the Vulkan upload fixture, an A → B → A map change used to start a 300 ms blend against coefficients from a discarded A pack. A pack without a published base now clears both mirrors on the worker. Map name allocation also completes before any copy is recorded. An unsignalled transfer remains protected until the recording becomes invalid. A completed transfer survives a later reset. The fixture injects ten allocation failures into both the required and optional paths, including failures that overwrite a handle. The detail texture is allocated on demand and a failed allocation retries after 30 presents. A successful retry on an unchanged serial copies only that texture.

The worker now pins the immutable previous snapshot under the request mutex and copies the fine fallback outside it. A second thread acquired the mutex during the copy. A CPU microbenchmark instrumented the same fallback block with uncontended lock timing. Six launches per version used 25 warmups and 401 copies per size. Median lock p95 at 16³, 22³, 32³ and 42³ went from 8.8, 25.1, 81.5 and 223.5 µs to 0.1 µs at the timer's resolution. Total 42³ fallback p95 remained about 270 µs. A live render-thread wait under contention remains unmeasured.

### Aurora capture and integration

The [sector table](../../../src/sky/aurora_angular_integrate.h) stores 13,312 bytes of sector indices and solid-angle weights for 32×32 captures. Other sizes and the reference retain direct integration. The [CPU test](../../../tests/test_aurora_source.cpp) compares all sums, weights and final sectors bit for bit. The [Vulkan readback test](../../../tests/vklayer_sky_readbacks.cpp) overwrites the original mapping during integration and interleaves newer, black, expired, different-device and A→B→A captures.

Run `python tests/test_aurora_source.py --benchmark-radiance` for the [native comparison](../../../tests/aurora_radiance_bench.cpp). Six launches on the same CPU used 40 warmups and 1,200 iterations per input and mode. Median p50 in microseconds for direct integration → private 48 KiB copy plus table integration was 81.25 → 4.5 on empty input, 81.7 → 4.6 on sparse input and 86.05 → 8.8 on dense input. First use of the table took 60.6–68.0 µs. The warm comparison excludes GPU completion, the mutex and downstream probe work.

### D3D11 lightning readback

The [hardware comparison](../../../tests/d3d11_flash_readback.inl) uses six 64×64 RGBA16F faces and one capture group. Run `d3d11_contact_gpu.exe --flash-readback` after the [D3D11 hardware build](../../x64-d3d11.md#angular-sky-and-lightning). Six launches on a Ryzen 9 9950X3D and GeForce RTX 4090, driver 621.47, used the working tree based on `3a2f8d6a`. Each launch alternated forward and reverse order, discarded 20 warmups and measured 1,200 samples per input and route.

These are medians of the six per-launch host percentiles in microseconds. The interval starts before submitting a copy or reduction and ends after reading and unmapping the result. It excludes drawing the source, lamp selection and the rest of the frame.

| Input | Readback | p50 | p95 | p99 |
|---|---|---:|---:|---:|
| Sparse | Six maps and sector integration | 580.0 | 704.1 | 938.7 |
| Sparse | Five maps and CPU peak search | 80.8 | 207.6 | 592.5 |
| Sparse | One map after GPU reduction | 43.6 | 99.3 | 455.2 |
| Dense | Six maps and sector integration | 577.8 | 713.8 | 949.9 |
| Dense | Five maps and CPU peak search | 74.2 | 178.5 | 379.9 |
| Dense | One map after GPU reduction | 40.2 | 72.4 | 364.4 |

The default CPU peak search copies all groups before the first map. With no lamp capacity it skips flash projection. With no matching region at the world boundary it skips readback. The optional compute route reduced p50 and p95 on both inputs in every run. Its p99 exceeded the CPU peak search in one launch for each input. A synchronous wait remains. The compact path therefore stays opt-in with `NORTHLIGHT_D3D11_FLASH_REDUCTION=1`. It copies 80 bytes per group, down from 192 KiB, and maps all groups once. It matched the reference on empty, sparse, dense, tied, nonfinite and multi-group inputs.

A [direct GPU prototype](../../../tests/d3d11_direct_flash.inl) queues the reduction, lamp constants and the real receiver before reading any pixels. All 24,576 RGBA pixels across six frames matched exactly on the RTX 4090, including onset, ties and retirement. This fixture has a single unshadowed source without competing lamps or local fog. Production still requires the current flash for CPU merging, lamp selection, shadow assignment and fog. The full same-frame stall removal remains open.

### Shared directional resolve on GeForce RTX 4090

The [directional fixture](../../../tests/gpu/test_shared_directional_gpu.py) recorded the NVIDIA adapter and driver 621.47 was active for all three backends. All 60 output comparisons per backend matched the separate FP16 reference exactly. Each of three launches timed five 1920×1080 scenes in an ABBA order. A block comprises 32 separately timed groups of eight iterations. Each group finishes before the next starts. Timing excludes the queue drains and the comparison-only combine draw. The grouped workload differs from older continuous benchmarks.

The table gives GPU microseconds per iteration for separate passes → shared resolve. Each entry is the median of three launch medians, with six measured blocks per mode per launch after warmup.

| Synthetic input | Native D3D9 | DXVK 2 | DXVK 3 |
|---|---:|---:|---:|
| 0, clear | 53.2 → 45.0 | 61.9 → 57.1 | 50.2 → 45.6 |
| 1, all maps blocked | 131.4 → 73.9 | 139.6 → 102.0 | 118.8 → 75.7 |
| 2, empty actor map and striped world | 76.6 → 68.0 | 85.0 → 93.6 | 72.3 → 70.9 |
| 4, actor bands and world edge | 85.8 → 63.0 | 92.6 → 81.3 | 78.2 → 62.6 |
| 7, sloped depth | 61.9 → 42.2 | 69.4 → 51.7 | 56.9 → 41.8 |

DXVK 2 took longer with the shared resolve on input 2 in all three launches. The fixture supplies an active actor map containing only clear depth. The D3D9 scheduler now omits empty actor maps, including their tile and shared filter draws. The device fixture checks mixed sources, both sources empty and failure on the second source at 1× and 2× MSAA. The x86 stress fixture uses a large-address-aware test executable to match the client while keeping the explicit address-space admission checks. These results cover the filters alone and give no estimate of frame rate in a live scene.

### Integration limits

The [CPU-only Vulkan logic](../../../tests/test_vklayer_logic.py) and [GI worker](../../../tests/test_vklayer_probe_worker.py) also run on Linux. Only Win32 builds use the client memory readers and Windows thread pool for geometry. Ship reflections depend on the shared reflection object. A [tool selection test](../../../tests/test_project_harness.py) covers shared Windows and WSL checkouts. CPU fixtures that compile shaders declare glslang separately from the headers. Neither check requires a Vulkan device. On Linux the layer build prefers native SDK and project compilers, then searches PATH for glslang or glslangValidator.

The [source-linked build](../../native-vulkan.md) compiled the patched Vulkan effects and linked `WowClientNorthlight64.exe` and `XvidDecoder.dll` against the pinned engine revision in an isolated tree. Runtime validation of that client remains open.

Remaining limits include live camera changes without new draw evidence, real display transitions and persistent device loss. A D3D9 caller restricted to nonblocking retries can remain busy on a staging-only device. The device tests use offline scenes. They do not measure gameplay FPS.

## Sixth implementation pass on queries, memory and lamp shadows

The reproductions started at `ac26b4a8`. The integrated checks include the C++23 Vulkan build at `487542b7` and the Dalaran shadow changes at `2a7d3409`. These cases measure driver calls, retained objects and refresh eligibility. They do not measure gameplay FPS.

| Route | Observed failure | Change and regression coverage |
|---|---|---|
| D3D9 timing | A late 1 ms interval reached the budget after a newer 6 ms interval. If closing the previous interval failed, the next begin could allocate fresh queries on a disabled timer. | [The timer](../../../src/core/gpu_frame_timer.h) advances its reported serial across polls. [Tests](../../../tests/test_gpu_budget.py) retain late data for its own frame, protect newer history entries and verify release and reset. |
| D3D9 EVENT | Three malformed reads caused two waits and a median of 645 native calls with a pending driver. The exact poll count depends on scheduling. | [The stream](../../../src/stream/stream_query_proxy.inl) forwards each malformed request once with its original flags. [The replay fixture](../../../tests/query_issue.cpp) checks three calls, zero waits, and a real wait for a valid pending FLUSH. Terminal results still belong to one END and device epoch. |
| D3D9 address space | A healthy sample taken during deferred retirement reopened water and weather surfaces before the batch drained. | [The guard](../../../src/core/memory_guard.h) waits for a new walk started after retirement. [Admission tests](../../../tests/test_surface_memory_admission.py) include tick wrap and a sudden shortage during a demand-only trim. The x86 native view cap still tightens immediately when the largest region falls from 120 to 95 MiB. Its 12-second recovery hold starts after the drain. |
| D3D9 held lights | Editing `AttachedShadowInner` from 0 to 100 left 109,736 depth samples out of date across six 256×256 faces. A skipped capture published the old cube. | [The cache](../../../src/world/world_point_rendering.inl) records the exclusion radius after drawing. An edit cancels a partial cycle and bypasses the small-motion hold. [Native D3D9 and DXVK checks](../../../tests/point_terrain_coverage_gpu.cpp) require zero differences against a full rebuild of each static and animated reference. Fixed lamps keep their cached faces. |
| D3D9 shared shadow targets | A failed scratch texture caused 64 creation attempts for 64 lamps and put every lamp on a one-second delay. Checking once per selection still caused eight failures over eight short frames. | The pool tries once per selection and allows one immediate retry on the next selection. A second failure starts the one-second delay for the pool. Native D3D9 and DXVK both recover all 64 lamps on the next pass after a transient fault, make two attempts in the eight-frame case, and retain 63 lamps on failure of one private cube. |
| Vulkan lamp refresh | With ten discarded primaries and a long refresh interval, only two of eleven required full draws were recorded. A one-face cycle measured its age from the last group. | [The layer](../../../src/vklayer/point_shadow_cubes.inl) publishes lamp updates on accepted submissions. [The GPU test](../../../tests/test_vklayer_gpu_lighting.py) records all eleven draws, then reuses the submitted cube. With 50 ms steps and a 100 ms interval a cycle started at 100 ms and completed at 350 ms is eligible at 400 ms. Its six static faces remain reusable. |
| Vulkan held lights | Changing `AttachedShadowInner` from 0 to 150 at the last frame left 3,054 receiver pixels different from the reference under a 100 ms deadline and 344 during a one-face cycle. | The effective exclusion radius now participates in the cache key before the refresh decision. Both 320×180 fixtures redraw all six faces on the edit and match the reference exactly. |
| Vulkan gameplay benchmark | The `Lights` and `Gi` profiles excluded held-light shadows during the period when Quality enabled them. The seventh pass restores the light-only default across these paths. | [Staging](../../../scripts/benchmark_gameplay.py) uses the Quality value. [Tests](../../../tests/test_gameplay_benchmark.py) compare every light and GI override against the shipped template and check that other evidence modes retain their inputs. Re-run older timings with matching flags before comparing costs. |
| Vulkan creation | A late pipeline failure for 64 lamps retained 848 cube-owned objects in the mock device. The R32F image alone represents 96 MiB of texels. A separate failure binding the effect register buffer retained six objects and disabled all effects. | [Allocation tests](../../../tests/test_vklayer_point_resources.py) inject failures, including invalid driver outputs and an exception registering the descriptor pool. Partial allocations now release their objects immediately. Memory failures retry after 1, 2, 4 and then 8 seconds. Unsupported formats remain disabled. |
| Vulkan actor shadows | Preparing the merge for 64 lamps created 384 framebuffers before the first actor draw. A failed pipeline left 386 objects allocated. A failed depth target could suppress all later updates. | [The merge](../../../src/vklayer/lamp_actor_shadow.inl) creates a framebuffer on the first use of a face. Failed setup releases partial state and transient failures can retry. [Four-lamp tests](../../../tests/vklayer_lamp_shadow_gpu.py) force a merge pipeline failure and compare the fallback and recovered receiver pixels with the dedicated path. |
| Vulkan descriptor allocation | One persistent out-of-memory or device-lost result led to 32 allocation attempts and 32 retained pools. A weather upload also tried to free an undefined handle. | Only a fragmented or exhausted pool allows a search for another one. One request may create at most one new pool, which is released immediately on failure. [Cache tests](../../../tests/vklayer_color_outputs.cpp) also force host allocation failure during registration of three render passes, a shader module, a pipeline and descriptor sets. The host now reserves storage first and can retry the same keys. |
| Vulkan texture uploads | Four failed calls left invalid handles for cleanup. A failed initial allocation blocked the next liquid upload and all three [menu weather textures](../../../src/vklayer/menu_weather.inl). | The [upload path](../../../src/vklayer/effect_host.inl) records only successful handles. Each texture retains its own retry deadline across cleanup. [Fault injection](../../../tests/vklayer_point_resources.cpp) covers all ten dispatch steps, delayed retry, new contents for an existing image and reuse of all three menu textures. |
| Liquid archive and streaming | A failed background job could disable the archive, one tile window or a Vulkan height grid for the rest of the request. Invalid coordinates left old cells visible. Returning before a queued load was polled discarded the resident window. | D3D9 and Vulkan share [archive opening](../../../src/world/water_liquid_tiles.h) and all three hosts share tile lookup. A [deterministic test](../../../tests/liquid_archive_jobs.cpp) checks launch failures, allocation exceptions, 1/2/4/8 second retries, missing optional files, late completion and map changes. A failed grid refresh preserves the last good grid only on the same map. |

The EVENT comparison used the production queue and replay thread with portable waits and the synthetic driver in `query_issue.cpp` on Windows x64, Zig C++17 `-O2` with assertions. Two A/B/B/A blocks compared `487542b7` with the changed stream headers. Each process discarded five warm-ups and timed 50 triplets. Across 200 observations per version the median for the three malformed calls fell from 32.0300 to 0.0047 ms and p99 from 34.0454 to 0.0157 ms. The valid pending FLUSH control still took a median 16.0103 and 16.0123 ms respectively. These are elapsed times for the boundary case with a driver returning `S_FALSE` before validation.

Before removing the unused queued EVENT poll, both queue counters stayed at zero through immediate polls, reissue while pending, invalid calls, status-only reads, reset and device loss. The active paths are local reads, the bounded pumped wait and an ordered native fallback. The capture log retains both retired fields at zero. No speedup is attributed to removing unreachable code.

The [historical pool comparison](../../../tests/gpu/test_point_shadow_stutter_gpu.py) with `--benchmark-preparation-from 487542b7` imports only the selection method and retains the old per-lamp checks. DXVK 3.2 produced identical pixels with 0, 1, 4, 16 and 64 selected lamps and no warm GPU submissions. The comparison also runs the overlap, sparse terrain and material bounds checks.

[Submission tests](../../../tests/vklayer_temporal_publication.cpp) cover failure, retry and discard for both Vulkan submit APIs. [Face tests](../../../tests/test_lamp_actor_casters.cpp) cover multiple passes in one primary, dropped merges and repeated abandonment. The offscreen RTX 4090 checks compare receiver pixels, including actors leaving the cube and a reusable primary followed by one-time primaries. Live crowd timing, sustained memory pressure, device loss and the Duskwood camera path remain separate measurements.

### Liquid archive opening

The shared reader keeps one contiguous directory and a buffer for map names. The writer emits map, X and Y order. The reader also accepts unsorted archives and rejects duplicate keys, truncated names and trailing bytes before publishing the replacement. The 4,096-entry fixture took three C++ allocations with short names and four at the 63-byte limit. The old tree took 4,098 allocations with short names. A cached miss for a 47-byte name went from 256 allocations in 256 samples to zero.

The Windows comparison opened the same NLLIQ12 archive with 2,751 entries and a 76,398-byte directory. Four A/B/B/A blocks per toolchain compared `487542b7` with the revised reader. Each launch discarded five warm-ups and timed 200 calls to `LiquidTiles::open` on new instances. Each column covers 1,600 warm opens per build with a counter on C++ allocation. A separate game session was active. The measurements exclude tile decoding, drawing and archive destruction.

| Toolchain | Median µs, before → after | p95 µs, before → after | p99 µs, before → after | Median allocations, before → after |
|---|---:|---:|---:|---:|
| MSVC x64 /O2 | 1,183.45 → 327.85 | 1,576.4 → 489.9 | 2,316.8 → 748.2 | 2,839 → 5 |
| Zig C++ x86 -O2 | 1,196.30 → 216.55 | 1,542.3 → 323.9 | 2,035.9 → 470.6 | 3,363 → 4 |
| Zig C++ x64 -O2 | 1,001.90 → 224.70 | 1,379.9 → 328.0 | 1,965.2 → 465.9 | 2,757 → 4 |

D3D11 retains synchronous archive availability at initialization. D3D9 and Vulkan open the same directory on workers. Measure first usable water separately on a cold game start.

### Liquid tiles across a boundary

The [shared reader](../../../src/world/water_liquid_tiles.h) now reuses the overlap with the resident 3×3 window on the same map and open archive. A one-tile step decodes three tiles, a diagonal step five and a distant move nine. A stationary sample decodes none. Each load opens one stream on the first uncached tile. A short read enters the existing retry path. [Tests](../../../tests/liquid_archive_jobs.cpp) retain an older window through a move, release it and check that departed tiles expire. Reopening the archive starts a fresh window even at the same coordinates.

The comparison isolates overlap reuse from the directory change above. Both versions use the compact directory. The two routes cross between adjacent full windows in the same NLLIQ12 archive. The Azeroth pair (X 26 and 27, Y 25) is near the median of 1,200 pairs by raw size. The Northrend pair (X 18 and 19, Y 16) has the largest raw size. Median decompressed bytes per move fell from 1,417,416 to 471,240 and from 1,442,080 to 473,088 respectively. The 47×47 sample grid matched across all runs.

Four A/B/B/A blocks per route and compiler gave 640 timed steps per version. Each process discarded six warm-ups and timed 80 crossings. Elapsed time includes worker dispatch, decoding and polling until the window became available. Background CPU work varied between blocks.

| Toolchain | Route | Median µs, before → after | p95 µs, before → after | p99 µs, before → after |
|---|---|---:|---:|---:|
| MSVC x64 /O2 | Azeroth | 2,525.15 → 977.65 | 2,930.8 → 1,174.3 | 3,181.9 → 1,234.0 |
| MSVC x64 /O2 | Northrend | 1,427.85 → 445.60 | 1,868.6 → 551.6 | 2,464.6 → 658.3 |
| Zig C++ x86 -O2 | Azeroth | 2,551.95 → 1,029.75 | 2,941.3 → 1,241.2 | 3,141.5 → 1,346.2 |
| Zig C++ x86 -O2 | Northrend | 1,724.30 → 528.30 | 1,943.8 → 633.5 | 2,052.5 → 686.4 |
| Zig C++ x64 -O2 | Azeroth | 2,509.10 → 1,040.25 | 2,985.7 → 1,314.8 | 3,320.3 → 1,438.8 |
| Zig C++ x64 -O2 | Northrend | 1,534.55 → 514.85 | 2,018.2 → 633.4 | 2,311.5 → 711.3 |

### Dalaran queue and lamp cost

A private x86 DXVK 3.2 run used client 12340, enGB, SDR, 1920×1080, MSAA 1, accelerated mode, all preset effects, no Tideglass and a stationary crowd of 128 equipped actors on a GeForce RTX 4090. At this point Quality included `AttachedLightShadows=1` from `6a156593`. The next pass measures the two settings independently. This diagnostic sample used the first 35-file revision of this pass, with `RenderProfile=1` and concurrent build activity. Use the sample for attribution only.

All 81 Present intervals from 807 through 887 have matching queue and point-pass records. Median EVENT wait was 103.283 ms. The queue held 20,749 commands at the median. Drain took 100.793 ms, handoff 0.004 ms and device replay of the query 2.343 ms. The median point-shadow CPU submission and GPU span were 72.453 and 72.522 ms. Their intervals overlap. Of 4,900 cube records, 4,745 reported a changed light, 87 reached the age limit and 68 were incomplete. Per-frame medians were 61 cubes, 360 rebuilt static faces, 82,628 replay draws and 62,735,772 total caster triangles.

The valid EVENT polling cadence is unchanged. The next comparison holds the source model, camera and roster fixed and varies only the held shadow setting.

## Seventh implementation pass on crowd shadows

### Quality and the in-game switch

[Quality](../../../src/core/quality_settings.h) keeps `EquipmentLights=1` and now starts with `AttachedLightShadows=0`. In **Advanced → Light & shadows → Local light shadows**, enable **Held light shadows** to opt in. An explicit `[Quality]` entry of `AttachedLightShadows=1` still takes effect. No migration rewrites a player's existing file. Sun, moon and ordinary point lights can still cast shadows from equipment geometry. Weapon light can reach through an obstacle when its own shadow is off. Range, colour, power, scene attachments and the other shadow switches remain independent.

[The tracker](../../../src/lights/equipment_lights.h) retains emitter provenance separately from the current permission to build a shadow. Re-evaluating that permission at publication covers missed scene reads. D3D9 and Vulkan clear the shadow bit in the fading selection as soon as the switch turns off. The D3D11 selector rebuilds its list on each call. The [GPU fixture](../../../tests/vklayer_lamp_shadow_gpu.py) compared Vulkan receivers under the default and explicit off settings. Pixels matched exactly. Turning the light off darkened the receiver, and explicit shadows darkened the occluded region. Existing controls for ordinary lamps and caster geometry remain active.

Three short, instrumented Dalaran runs used the same staged x86 build on top of `0a586082`. The two off runs recorded 366 and 367 Present intervals. Each off run recorded three point-pass samples during the window. All six had zero selected cubes and zero caster draws. The tracker still supplied 108 to 125 candidate lights per sample under the default and 106 to 113 under explicit off. All 674 emitter records in those samples had a range of 12 yards. Direct lighting has its own cap of 64. These periodic counters do not cover every frame. World lamps still received updates earlier during loading. Enabling only the held shadow switch yielded 206 intervals with a median of 62 selected lights, 28,656.5 replay draws and 27,246,154 caster triangles. The average cost per updated cube was 889.6 draws and 848,319 triangles. Measurements of actual frame intervals below use separate runs without render profiling.

### Why the crowd amplifies held-light work

In a 166-frame trace before the rigid-bound fixes, the selector made 10,241 decisions. No frame selected the same source ID twice. All the selected records had the held-light flags and a 12-yard radius. At the median there were 45 identified lights on only 13 model instances plus 16 draw-only sources. The trace cannot assign those anonymous sources to a specific item. Multiple lamps of the same colour on a single model had different bone positions. Median distances for the closest repeated pairs were 0.082–0.292 yards. The emitter moved only 0.015 yards at the median. Of 9,835 small movements, 3,795 received a motion hold, 3,790 needed an update after a hold and 1,929 had already reached the 66 ms limit. The [D3D9 refresh log](../../../src/world/world_point_rendering.inl) now distinguishes motion due to age from large displacements. The deadline and the hold policy are unchanged.

The installed enGB model chain contains several added point emitters per item. The 128-actor [fixture](../../../scripts/northrend_fixture_server.py) repeats eight outfits. In one of them the weapon (item 50603) has five sources above the bridge threshold. Two more come from the helm on display 30883. Two patch archives contain the same model but the archive chain resolves a single copy. The renderer fits the native attenuation coefficients, which are independent of the model's nominal range tracks. It does not merge separate bones.

For each of those 10,241 decisions, a horizontal distance check against the 128 fixture spawn points put an average of 81.59 actors inside the 12-yard circle, with a median of 82 and a range of 40 to 124. This estimates overlap in plan view. Height, body extent, pose, face clipping and depth can change actual coverage. No two selected emitters in a frame had identical logged positions. The median number of pairs within 0.1 yards was six. Merging nearby emitters or shrinking their range would change the illumination.

Changing one input at a time in private diagnostic copies gave the following results. This first set used `4c65ba1b` plus the index, palette and rigid box changes. The caster counts include replayed and static triangles, divided by the number of actual cube updates across the run. Selection counts are medians. Wall time varied with simultaneous builds.

| Input | Selected cubes | Triangles per update |
|---|---:|---:|
| Original crowd, 1920×1080 | 62 | 961,975 |
| Same crowd, 1280×720 | 62 | 960,947 |
| Same gear without weapon enchants | 63 | 960,786 |
| Replace only item 50603 | 55 | 815,834 |
| Also replace the outfit on display 30883 | 43 | 669,415 |
| Remove weapons, leave armour | 41 | 658,131 |

A second set used commit `0a586082`, which already includes the separate skinned page batching work from PR #197. It also included the tighter rigid bounds and cluster tests below. A private instrumentation build switched caster classes for attached lights only. The skinned group includes equipment. The rigid group can include rigid props worn by characters.

| Casters retained | Replay draws per update | Triangles per update |
|---|---:|---:|
| All | 896.8 | 853,358 |
| Skinned replays only | 841.1 | 719,169 |
| Everything except skinned replays | 58.4 | 136,702 |

Independent runs have different poses and update sets. Removing all non-skinned casters left 94% of replay draws. Limiting the radius to four yards in a separate experiment reduced the cost to 507.5 draws and 394,638 triangles per update at the cost of a shorter reach and changed selection. None of the caster, radius or roster changes are part of the renderer.

### Rigid shadow bounds

A thin 0.2-yard wall grew to 153.8 yards in the test after expanding to camera axes and back. The verified rigid position kernel now composes the inverse view before taking extrema, using the same rounding enclosure as the single-influence path. The resulting box is 0.2032 yards across. Five redundant face draws disappeared from a D3D9 test with an out-of-range wall.

A single box still allows a light between disconnected pieces of a building to see a caster in every direction. For a registered, immutable indexed rigid mesh at least 24 yards across, [the point pass](../../../src/shadows/point_rigid_clusters.h) partitions triangles into up to 64 cells by centroid. Each occupied cell encloses all three vertices of every assigned triangle. If any cell reaches a face, the original geometry is eligible there. The cache holds at most 128 source descriptions with weak ownership. Construction visits at most 32,768 indices and 16,384 vertices per capture. The projected list is capped at 4,096 boxes. A failed proof, missing data or exhausted allowance keeps the wider classification.

[The device test](../../../tests/point_shadow_stutter_gpu.cpp) removed three redundant submissions between distant pillars. A continuous wall crossing the light remained present. With four camera poses, all six depth faces on native D3D9 and DXVK 3.2 matched the unconditional replay. Replacing the registered shader keeps old captured draws on their original path.

### Repeated index batches and pose uploads

A directional pass can touch all 256 entries once before the held lights request the same missing batches on dozens of faces. In the [pressure test](../../../tests/test_replay_gpu_batches.cpp) none of the last 16,384 such requests hit. All 16,384 now hit without a new upload in those eight frames. One isolated burst leaves all 256 entries in place. Two 1,024-byte counter arrays estimate repeated misses. The cache reserves up to eight slots between frames after sustained demand. A collision can affect admission only. A hit still requires the exact ordered key and live mesh owners. The limits remain 256 buffers, 4 MiB resident and eight builds or 256 KiB of uploads per frame.

The 4 MiB limit can also deny a batch with slots still free. Filling 128 entries with 32,760 bytes each left just 1,024 free bytes. None of the last 16,384 requests for other large pairs hit. [Admission](../../../src/shadows/point_replay_indices.h) now plans the required bytes as well as the slots before releasing cold entries. It fits small requests first and retains every extra buffer considered for a request that cannot fit. This restored 16,384 hits with no further uploads over eight frames. In a separate mixed-size test it retained 127 entries instead of 121. Both the 256-entry and 512-entry configurations passed the four CPU test modes including address and undefined behavior checks. These are pressure tests. The Dalaran sample below was limited by entries.

[Device checks](../../../tests/point_shadow_stutter_gpu.cpp) compare all six faces on native D3D9 and DXVK 3.2 before promotion, on promotion and after warm reuse. All texels matched. The following diagnostic runs on `2a7d3409` plus this pass use the Dalaran scene above. Simultaneous builds make the samples suitable for counting work only. Each column gives the median over complete frames, except for the frame counts. Per-cube values divide each frame's total by its own cube count.

| Index admission | Frames | Frames with an upload | Resident buffers | Resident bytes | Point hits | Replay draws per cube | Caster triangles per cube |
|---|---:|---:|---:|---:|---:|---:|---:|
| Original | 113 | 0 | 256 | 1,898,154 | 6,993 | 1,337.2 | 1,041,538 |
| Repeat | 105 | 0 | 256 | 1,885,722 | 6,751 | 1,350.8 | 1,044,455 |
| Experimental cap of 1,024 | 93 | 0 | 534 | 4,194,264 | 14,462 | 1,114.8 | 1,038,567 |
| Frequency at the original cap | 139 | 0 | 256 | 1,657,482 | 13,718 | 1,132.4 | 1,040,286 |

The higher cap consumed almost the entire byte budget. The selected policy saved 15–16% of replay draws per cube relative to the two controls. Geometry state calls per frame rose from 55,846 and 54,421 to 60,734. Count these calls and measure the complete frame when judging this tradeoff.

A separate [pose test](../../../tests/test_replay_pose_groups.cpp) now keeps the wider uploaded palette while a smaller request fits inside it in the same capture group and projection. A projection change, an external write or a larger range forces preparation. The 1,024 nested requests behind one wide request used to require 997 preparations in total. They now require one. A CPU replay of 87,376 requests modeled two recorded face lists with synthetic palettes and all compatible batches resident. Preparations fell from 84,340 to 76,256. Both versions wrote 8,300,456 registers in 76,256 calls and produced identical requested rows.

### Draws and triangles with held shadows on

The reference already includes the actor page changes in PR #197. Both runs enabled held shadows and agreed on all 149 effective quality values. The IDs of updated lights belonged to equipment. The complete sets of poses and selected lights differ across launches. Counts exclude the cost of the ambient, directional and other effects.

| Diagnostic run | Profiled frames | Mean updates per frame | Replay draws per update | Caster triangles per update | Fully rebuilt cubes |
|---|---:|---:|---:|---:|---:|
| `0a586082` | 116 | 62.35 | 964.95 | 1,036,897 | 7,013 |
| Same base with index, pose and rigid geometry changes | 206 | 32.45 | 889.65 | 848,319 | 6,544 |

This comparison predates the sparse palette adjustment below. Replay draws per update fell by 7.8% and caster triangles by 18.2%. Restricting the comparison to updates that rebuilt all six static faces gave 965.40 → 890.44 draws and 1,037,145 → 848,838 triangles. The runs had 0 versus 5,995 scheduled holds, so comparing only totals per frame would overstate the culling gain. Each per-frame sum reconciled with the point pass. A selected cold source deferred before submission does not count as an update.

### Weighted caster coverage

The [D3D9 shadow evaluator](../../../src/replay/replay_envelopes.inl) visits the occupied entries of a 75-bone palette. Its cost model still charged a scan of all 75 entries plus the row cost for every referenced bone. It now charges the number of lookups the evaluator performs, including the zero-weight indices the shader reads. Both evaluation paths share the calculation. The clock, operation cap, build limits and material policy are unchanged.

The [CPU regression](../../../tests/test_shadow_crowd.cpp) uses 1,722 weighted packets with two sparse palettes and a moving transform. Under the original 262,144-operation limit the old model produced 928 bounds. The revised model produced all 1,722 in 249,492 operations, with byte-identical bounds to the independent requests. With the larger palette on every packet, the cap still stopped the pass at 1,186 valid bounds. The test also checks an allowance one unit short and each verification mode.

In earlier Dalaran runs, disabling held shadows removed the extra allowance for a large set of point lights. Without the sparse accounting fix, 11 warm diagnostic samples with at least 1,700 packets and no new source scans had a median of 147 missing bounds. There were no time-budget refusals in these samples. Of 1,385 frames in dense actor selection windows, 587 switched at least one matched caster between detail levels. A second run with the switch explicitly disabled had 136 missing at the median and 796 switch frames out of 1,355. These are selection events. They do not measure visible flicker.

The follow-up on `4c65ba1b` plus the shared D3D9 changes used the same conditions for warm samples. Default Quality had 10 samples with 1,703–1,723 packets, and explicit off had eight with 1,715–1,722. None of the 18 samples missed a bound or hit the clock limit. The largest operation count was 254,478. Over dense actor windows the two runs had seven switch frames out of 1,247 and 27 out of 1,259. With held shadows explicitly enabled the three warm samples were also complete. The off runs still published moving emitters with the original 12-yard range. The 149 effective settings agreed except for the explicit opt-in.

### Cost of the switch in the crowd fixture

The first uninterrupted block used four 120-second windows on x86 DXVK in Dalaran at 1920 × 1080 with the same 128 actors and the same Quality settings apart from `AttachedLightShadows`. The two configurations used the same renderer, including PR #197 and the rigid culling changes above. This block predates the sparse palette adjustment. The intervals are elapsed time between presents.

| Order | Held shadows | Intervals | p50 ms | p95 ms | p99 ms | Maximum ms |
|---:|:---:|---:|---:|---:|---:|---:|
| 1 | On | 2,299 | 49.06 | 91.87 | 106.08 | 139.14 |
| 2 | Off | 4,560 | 25.34 | 33.13 | 39.80 | 73.80 |
| 3 | Off | 4,902 | 24.15 | 27.54 | 30.67 | 40.86 |
| 4 | On | 1,913 | 58.44 | 98.04 | 123.72 | 164.35 |

The two paired median reductions were 23.72 and 34.30 ms. The benefit includes dropping the shadows cast by held lights. It does not isolate a culling change and does not predict the frame rate in other scenes. A subsequent block overlapped another game process and was excluded in full. Concurrent runs below contribute work counts or pixel checks only.

### Repeated static writes by moving lights

In the last 160 profiled frames of the earlier optimized crowd run, 30,114 of 30,468 rebuilt static faces were due to a change in light position. The reference had 57,084 moved faces in 57,606 rebuilds. In these windows, 98% of the cube updates that reached submission rebuilt all six static faces. A single 256 × 256 R32F cube uses 1.5 MiB. A separate static base for all six faces costs another 1.5 MiB per light.

On both D3D9 architectures with paired targets and MIN blending available, a new or moving attached light can draw static geometry directly into its final face when there is no separate texture yet. Dynamic geometry still starts with a cleared depth buffer and blends with the static result. Each nonempty face records whether the only copy of the static contribution is in the cube. That state prevents both the all-white shortcut and reuse of the face as a separate base after retirement. A scheduled hold still uses the complete image. When an unchanged light needs a dynamic refresh, the renderer builds the missing static base for the selected faces. It keeps existing textures through subsequent motion to avoid allocation churn. Static-only faces can still reuse the final image.

The [terrain fixture](../../../tests/point_terrain_coverage_gpu.cpp) initially allocated five static faces for a moving lamp above a square and bound the five extra targets. After the change, no separate face was allocated during four positions either with or without a replay. The full six-face R32F images matched ordinary paired rendering bit for bit on system D3D9 and DXVK. The independent halves test used one static triangle and one animated triangle. It checked the retry after an allocation failure, changing the available blend and target capabilities, a six-step refresh while stopped and the removal of the dynamic triangle. The reference and test lights used the same effective exclusion radius. These checks cover resource use and output. They cannot establish a frame time saving.

An instrumented Dalaran pair measured the resident cube, scratch, depth and static textures at 256 × 256. At 61 selected and ready cubes with three retained static entries, the reference held 384 separate static faces and the direct path held 42. The texel totals were 188.0 and 102.5 MiB. This is a single matched observation. Three of the four reference samples were still filling the pool. Of the six complete candidate samples, five had a different slot count. The totals exclude driver overhead and do not measure total process memory.

### Rotated animated meshes

A narrow strip offered a second control for the excess faces. The animation uses the client's four-weight shader with three moving rows and a fourth, distant zero-weight input. A captured view-space box transformed back to a world-aligned box covered the lamp at two camera angles even though the entire strip lay outside its range. Once warm, the first distant pose still issued three draws for 512 triangles each. The cleared faces and the rendered faces were identical.

The optional [point-light projection](../../../src/replay/replay_skin_envelope.inl) composes the inverse view and the bone rows before taking extrema. It discards zero-weight rows from the extrema after validating all palette inputs. Clipping takes the intersection with the existing conservative box. Only cached D3D9 triangle lists with at least 512 triangles qualify. The work shares the existing operation and preparation limits and runs at most once per packet per captured list. Exhausted budgets and changes in shader identity keep the original box. A source build can close the budget for that frame. The first cold fallback is tested separately from reuse. The directional classifier still sees its original box.

The [GPU test](../../../tests/point_shadow_stutter_gpu.cpp) ran on system D3D9 and DXVK 3.2. The warm far poses issued zero draws. Both near poses issued three draws and matched fully unbounded rendering on all six faces. With no spare preparation budget the cold pose still issued all three conservative draws and also matched. A separate [CPU test](../../../tests/test_shadow_crowd.cpp) checks 256 rotations, translations and changing bone transforms, including non-unit sums and invalid palette rows.

### Matched Dalaran submissions

The local x86 client used DXVK 3.2 at 1920 × 1080 and 1× MSAA, enGB, SDR, the accelerated engine, the same stationary crowd of 128 and world minute 720. The reference and candidate used identical quality files and assets and agreed on all 149 effective settings. This diagnostic explicitly enabled held shadows and set `ShadowRefreshCpuMs=0` to remove budget holds. This override only applies to the comparison. Regular Quality keeps its refresh budget. An external client or other GPU work overlapped some runs. The table reports counters and makes no inference about frame time.

For each base, launch in reference, candidate, candidate, reference order. Check that the sum of the updated lights' draws, triangles and rebuilt faces agrees with the frame counters. Include only frames with complete caster bounds, all sources from equipment, no scheduled holds and no deferred submissions. For each combination of updated lights and rebuilt static faces shared by both arms, take the mean of each counter and weight both sides by the smaller frame count in that combination. Every accepted frame belongs to one combination. Poses and the exact list of moving sources can differ. This table isolates the first set of culling changes, before the second partition below. The replay counter includes both captured characters and rigid props. Total draws add static geometry, terrain, live terrain and union passes.

| Source baseline | Shared groups | Matched weight | Mean updates | Replay draws per frame | Total draws per frame | Caster triangles per frame |
|---|---:|---:|---:|---:|---:|---:|
| `4c65ba1b` | 16 | 96 | 62.39 | 84,530 → 65,717 | 90,032 → 71,203 | 65,025,961 → 52,828,204 |
| `86525b9c` including PRs #197 and #200 | 12 | 32 | 62.41 | 57,228 → 51,288 | 62,797 → 56,780 | 65,019,435 → 52,976,107 |

On the local baseline, replay draws fell 22.26%, total draws 20.91% and triangles 18.76%. Both counters fell in all 16 groups. The average number of captured packets was 1,719.81 versus 1,720.86. Matching on scheduled base rebuilds before the extra stationary refills produced reductions of 22.28% in replays and 18.77% in triangles across 18 groups. Adding the exact packet count to that second match reduced the weight to seven and still gave reductions of 21.12% and 18.46%. The two candidate runs wrote an average of 344 and 342 faces directly and refilled 3.87 and 3.55 faces per frame. The reported pool estimates in their active windows had medians of 101.75 and 105.5 MiB. The baseline did not log a pool sample during those windows.

The newer baseline already batches compatible pages, so the two rows describe separate comparisons. The incremental reduction over that baseline was 10.38% in replays, 9.58% in total shadow draws and 18.52% in triangles. All 12 groups improved. Matching on scheduled rebuilds gave reductions of 10.37% and 18.53% in replays and triangles over 13 groups. The extra packet-count condition left a weight of only two.

### Two checks for large rigid draws

An early experiment recorded the first and last triangle of each occupied cell. On a two-pillar test, trimming the ends of an isolated draw cut four submitted triangles to two in both near poses. All six faces matched on D3D9 and DXVK 3.2. In Dalaran most opportunities disappeared when several packets shared a draw. Across 94 profiled frames only 288 of 946 eligible draws per frame had shorter ranges, saving 24,252 triangles per frame out of more than 50 million. This experiment was dropped.

A separate diagnostic transformed the captured vertices on the CPU for 40 full light updates over two frames. All 1,374 packets per light in the sample had a known transform. Their transformed vertices fit their bounds. For rigid packets with at least 512 triangles, the spatial grid alone admitted about 112,200 triangles per light. Requiring at least one group of 32 consecutive triangles to reach the same face would have admitted about 53,594 in these samples. These estimates precede batching and describe a hypothetical partition.

The [reproduction](../../../tests/test_shadow_crowd.cpp) adds a distant wing to a model with two pillars. Both pillars then fall in the same grid cell, and their combined box contains the light in the open space between them. The updated [rigid classifier](../../../src/shadows/point_rigid_clusters.h) also bounds consecutive triangles while reading the same immutable indices. It merges adjacent runs to fit the spare cells in the original 64-box allocation. Each triangle lies inside both a spatial box and an ordered box. A face must intersect both sets of boxes to keep the packet. Interleaved geometry still benefits from the original grid. The renderer keeps the complete index ranges of the surviving packets, their order, and all existing batch eligibility rules.

The second partition was tested separately on top of `86525b9c`. With 126 matched observations across 17 shared groups, replay submissions were 51,617 → 51,241 and triangles were 52.924 → 52.884 million. The packet count also fell 0.54%, and only nine groups submitted fewer triangles. These runs do not establish an incremental gain from the ordered boxes. The two-pillar test isolates the effect from natural pose variation.

### Spending the rigid mesh budget on nearby geometry

A diagnostic over 56 light updates in two captures found all 128 source slots occupied and 4,095 of 4,096 transformed boxes in use. Three unclassified meshes accounted for about 47,000 triangles per light even though their individual triangle groups missed the light. This exposed two problems. The renderer spent its budget on the whole room before testing any light, and retaining old meshes in the world cache could prevent admission indefinitely.

The [candidate loop](../../../src/world/world_point_rendering.inl) now requests the finer bounds only after the existing broad box reaches a shadow face. The submitting thread records one attempt per packet per capture, including failures. When the source table is full, a mesh unused throughout the preceding and current captures can yield its slot. The [room change test](../../../tests/test_shadow_crowd.cpp) keeps all 128 old meshes alive and 64 active. The new building initially passed all six faces indefinitely. It now rejects all six after one intervening capture and needs no further index scans. The index, vertex and box limits are unchanged.

### Shared D3D9 checks

On x64 the moving-lamp case still allocated five extra textures before the paired target change reached both D3D9 builds. The updated case needed none. On both architectures the native D3D9 and DXVK 3.2 runs matched the reference on all six faces for the rigid pillars, the distant wing and the weighted strip. The moving lamp, first stationary refresh, allocation failure and retry also passed on both implementations. The pressure test exercises the compiled index table capacity, including the 512-entry configuration tested with PR #201.

The follow-up on `4c65ba1b` using the shared implementation had only eight matched observations in six groups. It gave 81,994 → 64,959 replays and 63,823,439 → 52,233,454 triangles. One of the two reference launches yielded no observations passing every condition. Treat this as a check of direction, with the larger comparison above as the primary estimate.

A separate run by the author of PR #201 combined that change with the shared D3D9 patch on `86525b9c` at the regular `ShadowRefreshCpuMs=3` setting. Across 15 matched groups, shadow submissions fell from 62,337 to 54,507 and caster triangles from 64.43 to 51.95 million. **Whole-frame** medians in the 699-frame on/off comparison were 61,781 calls and 54.01 million triangles with held shadows, compared with 7,824 and 2.96 million for equipment light alone. These counters include the rest of the scene. The combined result includes a separate change to skinned page batching.

### Vulkan actor shadow recording

[Placement matching](../../../src/vklayer/lamp_actor_casters.h) reuses the result for consecutive parts with the same root and axes within one lamp. Any change of root recomputes face coverage. A rotation at the same point triggers a new placement check. With 128 bodies, 12 parts per body and 64 placements, comparisons fell from 98,304 to 8,192. All 1,536 masks matched separate single-body evaluations. A placed instance still rejects the entire instanced draw.

The [lamp pass](../../../src/vklayer/lamp_actor_shadow.inl) keeps one scratch mask per participating indirect command for the current recording. Each face starts with an empty command list. A command gets a fresh mask on its first match for that face. With 128 commands over 48 faces and two participating commands, mask allocations fell from 6,144 to two. The [test](../../../tests/vklayer_actor_detail.cpp) alternates two complementary masks with empty faces.

Split [depth passes](../../../src/vklayer/actor_shadow_draw.inl) record contiguous indirect ranges in source order. The application must have enabled `multiDrawIndirect`. The physical device's `maxDrawIndirectCount` caps each range. A vertex module that may use `DrawIndex` retains single draws. The device stores the count limit once. A flag fits in the original 40-byte command on x64. The CPU trace checks both command types, offsets above 4 GiB, padding, gaps, complementary selections, disabled batching and small device limits. A synthetic dense case used 48 API calls for the same 3,072 draw records. These counts describe recording work. The triangle count is unchanged.

### Cube allocations under memory pressure

The stock Vulkan layer could allocate a 64-slot pool when equipment provided light alone. On a fresh device the [instrumented allocation test](../../../tests/vklayer_point_resources.cpp) counted 856 calls and 849 live objects. The 384 R32F faces alone would occupy 96 MiB of texels. [First allocation](../../../src/vklayer/point_shadow_cubes.inl) now waits for an eligible shadow source in the frame or the current map's catalogue. The same test recorded zero calls and zero objects. A later opt-in still created the array. Existing pools keep their normal lifetime. The check leaves catalogue lookahead intact.

In D3D11, forcing a failure on the last depth view during growth from eight to 64 cubes retried the entire allocation on each of eight consecutive frames. [Static](../../../src/d3d11/d3d11_shadows.h) and [actor](../../../src/d3d11/d3d11_actor.h) arrays now use independent clocks with the same [bounded retry policy](../../../src/core/resource_retry.h). A smaller request can proceed immediately. The delay starts at the end of the failed allocation. Losing a wide alpha group leaves the ordinary eight-light groups usable.

| [Test device](../../../tests/d3d11_shadow_growth.cpp), eight frames | Attempts before → after | Creation calls before → after |
|---|---:|---:|
| Static cubes | 8 → 1 | 3,088 → 386 |
| Actor cubes | 8 → 1 | 136 → 17 |

The tests also exercise a 1.5-second failure, successful recovery, working smaller arrays and incomplete allocations. These are counts from injected failures. They measure neither normal frame time nor the driver's internal memory overhead.

## Eighth implementation pass on rendering and streaming

The 1 January 2027 comparison uses `b0046bb4` as the integrated baseline. The [register](#plan-register) and the dated entry in each plan separate this pass from earlier fixes. **Implemented** means the named change landed with targeted checks. **Partial** means only an adjacent path benefited. **Measured** records evidence with no scheduling or rendering change for that item. **Unchanged** means this pass did not address it. Every row still has a follow-up question.

### Dalaran and the scope of the measurements

The live fixture uses the private desktop, the English client, the same 128 actors at noon, Quality, 1920 × 1080 and 1× MSAA. Equipment lights are enabled with their shadows off. The x86 client runs in accelerated mode on DXVK 3.2. The earlier opt-in held-shadow results above describe a different workload.

The uninstrumented comparison used four 60-second stationary windows in **main, branch, branch, main** order. Frame rates and nearest-rank percentiles use complete CPU Present intervals. They measure application cadence on the private desktop. No scan-out measurement was taken. The game, roster, graphics settings, 40-yard actor shadow radius and 256 MiB normal budget matched. Material counts still varied with scene state.

| Build and order | Intervals | FPS | p50 ms | p95 ms | p99 ms | Worst ms | Median fused materials |
|---|---:|---:|---:|---:|---:|---:|---:|
| Main 1 | 2,455 | 40.92 | 23.41 | 30.57 | 35.30 | 44.82 | 2,265 |
| Branch 1 | 2,638 | 43.97 | 22.33 | 25.48 | 29.36 | 44.70 | 2,549 |
| Branch 2 (overlap) | 2,402 | 40.03 | 24.40 | 30.55 | 34.78 | 83.48 | 2,053 |
| Main 2 (overlap) | 1,930 | 32.17 | 30.73 | 36.06 | 41.96 | 52.24 | 2,343.5 |

A separate game client started at 19:11:54 UTC during setup for the third run. The third and fourth windows therefore serve only as observations under concurrent load. The third window includes one 83.48 ms interval. Excluding those two windows leaves one pair of 5,093 intervals in total. The first pair showed 40.92 → 43.97 FPS and p99 of 35.30 → 29.36 ms. With only one pair and different material counts, a repeatable frame-rate improvement remains unproven.

In four separate instrumented x86 runs, per-shader totals matched device calls and triangles for all 76 sampled frames. The 1,530 measured intervals after the first Present of each run had no draw errors. Per-run medians ranged from 7,394 to 7,684 draws and from 2.62 to 2.92 million triangles. The dynamic scene changed enough to reverse the direction of the difference between pairs. Do not infer frame-wide draw savings from the isolated shadow results below.

The x64 Vulkan sample used the stock layer and the same scene. A replay entry fell from 384 to 336 bytes. The last 64 sampled frames with more than 600 coverage draws in each run had medians of 362 and 365 two-buffer bindings per frame. Those bindings now own their arrays inline. Selected coverage draws stayed near 1,220. Total CPU cycles replaying the measured masks fell from 2.66 to 2.22 million in this pair. This diagnostic sample is too small to isolate a frame-rate change.

### Work removed in controlled checks

These comparisons isolate one path at a time. Baselines are the prior implementation of the named path. CPU measurements use thread cycles for isolated functions and process cycles for parallel region builds. Driver timing, frame pacing and CPU work are distinct measures.

| Plan | Comparison | Result and guard |
|---|---|---|
| 03 | Vulkan history on two alternating extents, 641 × 481 and 3840 × 2160 | Six images instead of twelve for the two first writes. Repeated writes to a fixed extent still populate both slots. Discard, failed allocation and retry are covered. |
| 04 | Warm-up on new devices, alternating order | Median longest creation slice on DXVK x86 fell from 14.61 to 4.82 ms and D3D11 from 11.14 to 3.14 ms. Completion took more batches. One driver call can overrun the 3 ms budget. |
| 07, 15 | D3D11 single-sample contact input and neutral views | Sharing the opaque scene avoids up to two 7.91 MiB RGBA8 copies at 1080p. A neutral pass can also omit two half-size FP16 buffers. Quest-marker, MSAA, re-enable and allocation-failure cases passed. |
| 09, 30 | Nine Northrend files, 816 models, 4,464 placements and 1,622,922 triangles | Incremental storage accounting and verified texture indexing together took 7.33 → 5.96 billion process cycles on x86 and 6.38 → 5.77 billion on x64. Tree signatures and reported peaks matched. Cancellation after model 40 stopped at 42 without publishing a partial region. |
| 10 | Three separated changes in two 22³ Vulkan banks | Requested copies shrank from 8,596,952 to 2,568 bytes. The fixture reapplied the copies and compared the full destination. Dense and fragmented inputs retain bounded fallbacks. |
| 11, 19, 25 | Repeat the same completed Vulkan inputs | Four neutral draws became three initial clears and no repeat work after confirmation. The grading fixture avoided 150 uploads over 100 repeats. A reused terrain field avoids one 64 KiB update. Only a matching owner and confirmed completion allow reuse. |
| 12 | Dalaran static directional redraw, six directions | D3D11 near and far maps averaged 124,118 → 8,251 draws and 4,663,436 → 1,759,315 primitives. Vulkan near, far and terrain stayed at three draws and fell from 5,379,836 to 3,335,986 primitives. All 120 D3D11 and 360 Vulkan depth images matched. These are full map updates. The in-game cost depends on how often each layer refreshes. |
| 16 | Shared vertical wide bloom | Sixteen bilinear samples per component. Native D3D9 and DXVK 2 each passed 536 cases with the original error limits. The tested radius remained 56. |
| 17, 23 | Celestial discs and canopy texture matching | Disc decisions matched over 14,404 game mip views and 16 positive references. Canopy identification covered 6,817 views including padding and byte changes. Upload CPU cycles fell by 28% on D3D9 x86 and 30% on x64. |
| 20, 22, 28 | D3D9 sampler and material state | Fully known masks needed zero of sixteen device reads. A single missing identity needed one read. In the sampled Dalaran frames scissor writes fell to 36 per frame from more than 1,100, retaining all six actual transitions. |
| 21 | Shared lens geometry | Indexed D3D9 quads use 268 instead of 384 bytes, D3D11 instances use 96 and a Vulkan batch holds 98 instead of 81 quads. All 76 comparison frames per tested D3D9 path and 320 D3D11 frames matched byte for byte. |
| 26 | Replacing a settings panel with both packaged palettes | Median render-thread work dropped from 165 to 26 million cycles on x86 and 212 to 22 million on x64. Snapshot contents, page order, flags and preview identity matched. Final release runs on the worker. |
| 29 | Six short Windows child processes in one slot | Two runs dropped from about 3.05 s each to 0.31 and 0.29 s. This isolates the scheduler wake-up delay. A full archive installation remains unmeasured. |

The performance counters and paired microbenchmarks were local diagnostics. The repository retains correctness checks for [command ownership](../../../tests/vklayer_temporal_publication.cpp), [probe copies](../../../tests/vklayer_probe_upload.cpp), [directional coverage](../../../tests/test_static_sun_cascades.cpp), [weather](../../../tests/test_weather_lens.cpp) and [snapshot retirement](../../../tests/test_settings_service.cpp).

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

The original priority is retained for follow-up work. **First** marks an attribution gap, a correctness risk or a credible blocking operation. **Next** means optimize after the relevant baseline exists. **Focused** means use a separate scenario. The route column identifies the hosts to inspect. Each result applies to the specific paths covered in the pass tables above.

| Plan | Order | Route | 1 Jan | Implemented and checked | Still open |
|---|---|---|---|---|---|
| [01 · Frame pacing, profiler attribution and adaptive quality](northlight-01-frame-pacing.PLAN.md) | First | All | Measured | Adaptive quality rejects partial and stale GPU samples. The Vulkan log splits presentation into seven stages. Diagnostic shader counts reconcile with D3D9 device totals. | Attribute long frames during travel and camera turns. Measure profiler overhead on each host. |
| [02 · Stock Vulkan world recognition, masks and draw replay](northlight-02-vulkan-capture.PLAN.md) | First | Layer | Implemented | Map and render-area changes retire incompatible cameras and masks. Common commands carry inline data. | Check overlapping worlds, camera cuts and the cost of the remaining state replay. |
| [03 · Render targets, temporal history and GPU lifetime](northlight-03-resource-history.PLAN.md) | First | 9, 11, Layer | Implemented | History, froxel and sun state publish on accepted submits. Reset and failed-submit paths have regression tests. Unwritten D3D11 and Vulkan slots can stay unallocated. | Trace memory peaks and retirement with several frames in flight. |
| [04 · Shader warm-up, variants and first-use stalls](northlight-04-pipeline-startup.PLAN.md) | Next | All | Implemented | Dynamic-depth and shader-registration failures release partial resources and wake waiters. A shared clock bounds new starts between batches. D3D9 reuses first-use shaders. | Measure cold driver specialisation, first visible use and cache writes. A single driver call can still exceed the budget. |
| [05 · D3D9 command stream, queries and frame latency](northlight-05-d3d9-stream.PLAN.md) | First | 9 | Measured | Malformed requests make one native call. Dalaran traces separate queue drain, wake-up and device time. | Measure input age and tail latency across queue depths. |
| [06 · Geometry capture, model normals and crowds](northlight-06-geometry-replay.PLAN.md) | Next | 9 | Measured | Actor workers retain their inputs on timeout and fall back inline on allocation failure. A counted sample needed six extra normal packets. | Measure snapshot bandwidth and transform reuse across more poses and camera angles. |
| [07 · D3D11 draw interception, copies and readback](northlight-07-d3d11-host.PLAN.md) | First | 11 | Implemented | D3D11 honours view identity, mip range, predicates and deferred readbacks. The 1× path shares the opaque input. | Measure live crowd and streaming readback latency. |
| [08 · Source-linked Vulkan frame and submission ownership](northlight-08-native-vulkan.PLAN.md) | Next | Linked | Partial | Linked timing samples retire on effective budget or profile changes. The patched client links. Wide bloom and lens data follow the shared shaders. | Trace worker submission, presentation and frame ownership in the linked client. |
| [09 · World streaming, residency and publication](northlight-09-world-streaming.PLAN.md) | First | Shared assets, 9, 11, Layer | Implemented | Retirement capacity is checked before mesh publication work. A late liquid window no longer evicts a requested resident one. Superseded builds stop early. FGS3 records are read in blocks. | Measure the first usable geometry during fast travel, including cold storage and repeated boundary crossings. |
| [10 · Probe GI, acceleration structures and atlas updates](northlight-10-probe-gi.PLAN.md) | First | All | Implemented | Both GI cascades honour geometry and ray changes. The atlas benchmark measures submission and availability. Exact sparse comparisons and bounded row copies cover partial updates. | Measure time to first light after travel and the crossover for GPU ray tracing. |
| [11 · Receiver lighting, temporal resolve and native light removal](northlight-11-world-lighting.PLAN.md) | Next | All | Implemented | Vulkan prepares all receiver draws before it writes a composite. Confirmed neutral inputs can be reused. | Compare baked receiver lighting and repeated resolve costs on each host. |
| [12 · Sun, moon, actor, contact and blob shadows](northlight-12-directional-shadows.PLAN.md) | First | All | Implemented | Terrain fallback, empty maps, per-source selection and submitted shadow replacement are covered. The x86 shadow evaluator charges only visited palette entries. Static directionals reject invisible pages and preserve exact depth. | Compare coverage and long frames while changing reach and moving the camera. |
| [13 · Catalogue, equipment, windows and particle lights](northlight-13-local-lights.PLAN.md) | Next | All | Unchanged | Quality keeps equipment lighting without requiring its shadows. Tests cover publication, fading selections and explicit opt-in. Emitter ranking is unchanged. | Measure overlapping lights, off-screen influence, missing emitters and window transitions. |
| [14 · Lamp shadow cubes, held lights and moving casters](northlight-14-point-shadows.PLAN.md) | First | All | Measured | Map switches cancel obsolete jobs. Vulkan publishes on submit and measures age from the first group. D3D9 shares allocation retries. Both invalidate cubes on a changed holder exclusion radius. D3D9 rejects more empty faces and promotes frequently reused index batches. The Dalaran preset test now checks for valid bounds before comparing cube depths. | Measure time to the first correct cube during camera turns and check whether late model bounds cause visible self-shadowing in live play. |
| [15 · Contact AO, actor correction and colour bounce](northlight-15-ambient-occlusion.PLAN.md) | Next | All | Implemented | A failed post-lighting copy keeps AO from overwriting the lit scene. Neutral views avoid unused buffers and filters. | Evaluate invalid neighbours and extra depth fetches on active views. |
| [16 · Contact, wide and HDR bloom](northlight-16-bloom.PLAN.md) | Next | All | Implemented | Bloom skips invalid inputs and preserves the direct-sun path. The vertical filter pairs rows within existing phase and radius bounds. | Check moving subpixel highlights and frame cost across resolutions and drivers. |
| [17 · Sky, celestial bodies, clouds and horizon](northlight-17-celestial-sky.PLAN.md) | Next | All | Implemented | Celestial and cloud jobs recover after missing assets and failed uploads. Disc comparisons work directly on mip rows. | Check first visible discs and visibility lag under streaming. |
| [18 · Aurora radiance and lightning](northlight-18-aurora-flash.PLAN.md) | First | 11, Layer, Linked, 9 | Unchanged | Aurora uses a precomputed grid. Readback is timed. The direct GPU prototype checks same-frame onset and pixel parity. | Resolve competing lamps, shadows and fog before replacing the synchronous lightning readback. |
| [19 · Atmosphere, volumetric fog, shafts and banks](northlight-19-volume-fog.PLAN.md) | First | All | Implemented | Compute barriers, field retries and froxel history pass CPU and device checks. Confirmed field uploads survive same-owner reuse. | Measure volume integration and temporal stability in motion. |
| [20 · Spells, translucent fog and foreground protection](northlight-20-spell-fog.PLAN.md) | Next | All | Partial | Failed spell publication preserves native draws and secondary ordering. Known D3D9 feedback bindings skip device reads. | Measure split cost and fallback duration with overlapping spells. |
| [21 · Precipitation, shelter and lens simulation](northlight-21-screen-weather.PLAN.md) | Next | All | Implemented | Roof and fire queries retry independently and retain valid empty catalogues. The shared simulation and compact geometry passed particle and image comparisons. | Measure shelter transitions and lens overdraw in motion. |
| [22 · Normal generation, parallax and displacement](northlight-22-material-relief.PLAN.md) | First | 9, 11, Layer, Linked | Implemented | Failed height recovery consumes one opportunity per texture revision, model and frame. D3D9 skips exhausted searches and redundant scissor writes. | Quantify successful synchronous transfers and the reuse crossover. |
| [23 · Foliage, wet surfaces, snow and specular light](northlight-23-surface-weather.PLAN.md) | Next | Supported draws | Implemented | Mip identity and terrain weather decisions follow the observed client state. Canopy matching filters layouts before comparing pixels. | Check foliage and weather transitions on each supported draw path. |
| [24 · HDR composition, exposure, UI and presentation](northlight-24-hdr-output.PLAN.md) | First | HDR-capable paths | Unchanged | Nonblocking D3D9 presentation avoids synchronous staging. Vulkan handles per-chain outcomes. | Test physical display transitions, exposure and persistent device loss. |
| [25 · Regional grading, tone curves and LUT residency](northlight-25-regional-colour.PLAN.md) | Next | All | Implemented | Regional grading follows the latest key and retries failed bakes. Identical curves reuse volumes after publication. | Measure upload traffic and the first corrected frame at zone boundaries. |
| [26 · Settings service, live preview and overlay](northlight-26-settings-overlay.PLAN.md) | Next | All | Implemented | Saving supersedes drafts and each Vulkan frame retains its settings tables. Service and panel reuse indices and defer old snapshot release. | Measure preview-to-pixel latency under concurrent recording. |
| [27 · Character selection, backdrop lighting and weather](northlight-27-menu-scenes.PLAN.md) | Focused | Supported backdrops | Partial | Menu geometry, captured inputs and shelter results follow the active scene. | Measure idle work and verify shelter against real backdrops. |
| [28 · Native liquids, effect masks and heat shimmer](northlight-28-liquid-boundary.PLAN.md) | Next | All | Partial | Liquid masks restore partial state and preserve sparse attachments. Unsupported draws remain native. D3D9 reuses known sampler identities. | Verify liquid transitions and shimmer costs independently of Tideglass shoreline changes. |
| [29 · Installer, world cache and asset preparation](northlight-29-offline-cache.PLAN.md) | Focused | Installer | Implemented | Cache inventory and recovery check referenced models, light sidecars and point transmission. Windows dispatch responds immediately to completed workers. | Measure complete archive throughput and the slowest jobs under memory limits. |
| [30 · Address space, memory pressure and cache retirement](northlight-30-memory-pressure.PLAN.md) | First | 9, especially x86 | Implemented | Trim completion and address-space admission require a fresh memory observation. Scene accounting is incremental and texture indexing still checks complete pixels. | Measure x86 rebuild stalls and allocation peaks under sustained pressure. |
| [31 · x86 engine mode and animation scheduling](northlight-31-engine-workers.PLAN.md) | Focused | 9 x86 only | Unchanged | Foreign attachments and modified pose packets invalidate x86 worker reuse. | Measure native callback imbalance independently of renderer replay. |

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

Follow the [test rules](../../../.agents/docs/testing-rules.md) and [live measurement guidance](../../../.agents/docs/live-client-testing.md). From the repository root, select the tests linked in the relevant plan. The commands below illustrate the progression. Replace the example with the affected names. Use the per-pass tables above to locate regression coverage.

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
