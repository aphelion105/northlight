# Northlight performance and correctness review

**29 December 2026 · 31 focused implementation plans · updated 30 December 2026**

**Implementation status.** Five passes addressed architecture and failure handling across the [31 workstreams](#plan-register). The register separates implemented fixes and regression coverage from measurements that still require specific scenes or equipment. The [fifth pass](#fifth-implementation-pass-on-frame-ownership-and-failure-recovery) includes offline RTX 4090 results for [GI updates](#probe-publication-and-availability), [Aurora](#aurora-capture-and-integration), [lightning](#d3d11-lightning-readback) and [directional shadows](#shared-directional-resolve-on-geforce-rtx-4090). The compact flash reduction remains opt-in and direct GPU lighting remains a prototype. Gameplay frame times and the crossover for GPU ray tracing remain open.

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

| Plan | Order | Route | Implemented and checked | Still open |
|---|---|---|---|---|
| [01 · Frame pacing, profiler attribution and adaptive quality](northlight-01-frame-pacing.PLAN.md) | First | All | Adaptive quality rejects partial and stale GPU samples. The Vulkan log splits presentation into seven stages. | Attribute live frame tails and measure profiling overhead. |
| [02 · Stock Vulkan world recognition, masks and draw replay](northlight-02-vulkan-capture.PLAN.md) | First | Layer | Map and render-area changes retire incompatible cameras and masks. | Check overlapping worlds and camera cuts on the stock client. |
| [03 · Render targets, temporal history and GPU lifetime](northlight-03-resource-history.PLAN.md) | First | Layer | History, froxel and sun state publish on accepted submits. Reset and failed-submit paths have regression tests. | Trace reuse and memory peaks with several frames in flight. |
| [04 · Shader warm-up, variants and first-use stalls](northlight-04-pipeline-startup.PLAN.md) | Next | All | Dynamic-depth and shader-registration failures release partial resources and wake waiters. | Time cold driver specialisation and the first visible draw. |
| [05 · D3D9 command stream, queries and frame latency](northlight-05-d3d9-stream.PLAN.md) | First | 9 | Failed native query issues and terminal results retain their replay epoch. | Measure queue, wake-up and device waits separately. |
| [06 · Geometry capture, model normals and crowds](northlight-06-geometry-replay.PLAN.md) | Next | 9 | Actor workers retain their inputs on timeout and fall back inline on allocation failure. | Measure actor snapshot bandwidth and transform reuse in crowds. |
| [07 · D3D11 draw interception, copies and readback](northlight-07-d3d11-host.PLAN.md) | First | 11 | D3D11 honours view identity, mip range, predicates and deferred readbacks. | Measure readback latency in a live crowd and during streaming. |
| [08 · Source-linked Vulkan frame and submission ownership](northlight-08-native-vulkan.PLAN.md) | Next | Linked | Linked timing samples retire on effective budget or profile changes. The patched client links. | Trace worker submission and presentation in the linked client. |
| [09 · World streaming, residency and publication](northlight-09-world-streaming.PLAN.md) | First | 9, shared assets | Retirement capacity is checked before mesh publication work. | Measure first usable geometry during fast travel. |
| [10 · Probe GI, acceleration structures and atlas updates](northlight-10-probe-gi.PLAN.md) | First | All | Both GI cascades honour geometry and ray changes. The atlas benchmark measures submission and availability. | Measure time to first light and the GPU tracing crossover on new transport. |
| [11 · Receiver lighting, temporal resolve and native light removal](northlight-11-world-lighting.PLAN.md) | Next | All | Vulkan prepares all receiver draws before it writes a composite. | Measure repeated work and compare baked receiver lighting on each host. |
| [12 · Sun, moon, actor, contact and blob shadows](northlight-12-directional-shadows.PLAN.md) | First | All | Terrain fallback, empty actor maps, per-source selection and submitted shadow replacement are covered. | Compare live coverage and frame tails at changing reach. |
| [13 · Catalogue, equipment, windows and particle lights](northlight-13-local-lights.PLAN.md) | Next | All | Catalogue refresh, particle retirement and pending scene changes have regression tests. | Measure dense overlap, missed emitters and window transitions. |
| [14 · Lamp shadow cubes, held lights and moving casters](northlight-14-point-shadows.PLAN.md) | First | All | Map switches cancel obsolete lamp jobs without a render-thread join. | Measure time to correct shadows and the oldest cube face. |
| [15 · Contact AO, actor correction and colour bounce](northlight-15-ambient-occlusion.PLAN.md) | Next | All | A failed post-lighting copy keeps AO from overwriting the lit scene. | Evaluate invalid neighbours and extra depth fetches. |
| [16 · Contact, wide and HDR bloom](northlight-16-bloom.PLAN.md) | Next | All | Bloom skips invalid inputs and preserves the direct-sun path. | Compare vertical tap pairing on small HDR emitters. |
| [17 · Sky, celestial bodies, clouds and horizon](northlight-17-celestial-sky.PLAN.md) | Next | All | Celestial and cloud jobs recover after missing assets and failed uploads. | Check first visible discs and visibility lag under streaming. |
| [18 · Aurora radiance and lightning](northlight-18-aurora-flash.PLAN.md) | First | 11, Layer, Linked, 9 | Aurora uses a precomputed grid. Readback is timed. The direct GPU prototype checks same-frame onset and pixel parity. | Remove the same-frame CPU dependency with competing lamps, shadows and fog. |
| [19 · Atmosphere, volumetric fog, shafts and banks](northlight-19-volume-fog.PLAN.md) | First | All | Compute barriers, field retries and froxel history pass CPU and device checks. | Profile volume integration and temporal stability in motion. |
| [20 · Spells, translucent fog and foreground protection](northlight-20-spell-fog.PLAN.md) | Next | All | Failed spell publication preserves native draws and secondary ordering. | Measure split cost and fallback duration with overlapping spells. |
| [21 · Precipitation, shelter and lens simulation](northlight-21-screen-weather.PLAN.md) | Next | All | Roof and fire queries retry independently and retain valid empty catalogues. | Measure shelter changes and lens overdraw in motion. |
| [22 · Normal generation, parallax and displacement](northlight-22-material-relief.PLAN.md) | First | 9, 11, Layer, Linked | Failed height recovery consumes one opportunity per texture revision, model and frame. | Quantify successful synchronous transfers and the reuse crossover. |
| [23 · Foliage, wet surfaces, snow and specular light](northlight-23-surface-weather.PLAN.md) | Next | Supported draws | Mip identity and terrain weather decisions follow the observed client state. | Check foliage and weather transitions on each supported draw path. |
| [24 · HDR composition, exposure, UI and presentation](northlight-24-hdr-output.PLAN.md) | First | HDR-capable paths | Nonblocking D3D9 presentation avoids synchronous staging. Vulkan handles per-chain outcomes. | Test physical display transitions, exposure and persistent device loss. |
| [25 · Regional grading, tone curves and LUT residency](northlight-25-regional-colour.PLAN.md) | Next | All | Regional grading follows the latest key and retries failed bakes. | Measure LUT upload traffic and first corrected frame at zone boundaries. |
| [26 · Settings service, live preview and overlay](northlight-26-settings-overlay.PLAN.md) | Next | All | Saving supersedes drafts and each Vulkan frame retains its settings tables. | Time preview-to-pixel changes under concurrent recording. |
| [27 · Character selection, backdrop lighting and weather](northlight-27-menu-scenes.PLAN.md) | Focused | Supported backdrops | Menu geometry, captured inputs and shelter results follow the active scene. | Measure idle work and verify shelter against real backdrops. |
| [28 · Native liquids, effect masks and heat shimmer](northlight-28-liquid-boundary.PLAN.md) | Next | All | Liquid masks restore partial state and preserve sparse attachments. Unsupported draws remain native. | Verify liquid transitions and shimmer costs independently of Tideglass shoreline changes. |
| [29 · Installer, world cache and asset preparation](northlight-29-offline-cache.PLAN.md) | Focused | Installer | Cache inventory and recovery check referenced models, light sidecars and point transmission. | Measure archive throughput and installer tail imbalance. |
| [30 · Address space, memory pressure and cache retirement](northlight-30-memory-pressure.PLAN.md) | First | 9, especially x86 | Trim completion and address-space admission require a fresh memory observation. | Measure x86 rebuild spikes and allocation peaks under sustained pressure. |
| [31 · x86 engine mode and animation scheduling](northlight-31-engine-workers.PLAN.md) | Focused | 9 x86 only | Foreign attachments and modified pose packets invalidate x86 worker reuse. | Measure native callback imbalance independently of renderer replay. |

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
