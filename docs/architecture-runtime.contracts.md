The production DLL loads `northlight-assets.bin` once, outside `DllMain`, before
constructing its D3D9 factory. It checks the complete file's SHA-256 against the
identity compiled into the DLL, bounds both file and output sizes, and validates
the zlib stream before publishing immutable, aligned resource storage. Rendering
uses those resident bytes; there is no per-frame file access or decompression.
The decoded bundle occupies about 2.2 MiB of process memory. Smaller installation
files are not a claim of lower rendering memory or improved FPS.

Missing, damaged or mismatched resources leave the backend's original D3D9 factory
unwrapped and log why effects were disabled. Windows/Linux transactions install
the resource file before the DLL; macOS migration includes it in the same rollback
record. Package verification checks the DLL/resource identity as well as manifest
hashes. Canonical generated arrays remain available to independent native/GPU
oracles, including byte equality and malformed-input controls.

1. **One native submit owner.** Four `Draw*` adapters preserve their D3D9 argument
   tuples. `drawHook` owns preparation, fault boundaries and the shared tail.
   `captureGameDraw` preserves terrain-before-material ordering and the current
   material → normal → world → water sequence. Raw and wrapped callbacks have
   different consumers; UP draws retain their separate memory/lifetime rules.
2. **Potential demand and available inputs are separate phases.**
   `NorthlightFrameRequirements::make` is the shared consumer plan. Capture can
   ask for potential materials before composition knows whether they exist.
   AO-only does not acquire model normals or lighting. Fog-only owns its R32F
   distance pair through `WorldDistance`, without model normals or lighting.
   Lighting frames share that pair with WorldNormals/TemporalLight. A producer
   change invalidates history before the pair rotates; fog blur always reads the
   current dry distance and validates water independently.
   The packaged DXVK backends share one R32F water distance texture across
   consumers. Without MSAA the game water draw writes it directly. With MSAA
   the same draw writes distance and binary L8 coverage at the game target's
   sample count and quality. DXVK NONMASKABLE quality zero uses one raster
   sample and writes R32F directly. The edge shader rejects fully wet and dry
   pixels before reconstructing the exact coverage fraction.
   The R32F resolve spans the target to preserve native floating-point rounding.
   The union of the game water draws' scissor rectangles limits correction.
   Bounds covering at most a quarter of the target also limit the L8 resolve.
   Missing or disabled scissor state selects the full target. Sampled WATER
   diagnostics report the bounding area rounded up as `boundsPct` (−1 when
   the frame has no compact capture). A boundary
   pass restores the covered-sample mean at half coverage or above and clears
   smaller fractions. Fully wet and dry pixels already hold their final value.
   Mixed frames merge into the ordinary redraw mask. A busy auxiliary slot
   leaves the game binding in place and uses the existing redraw path.
   Local lamp/spell scattering is added to the current final fog after
   atmospheric history and blur: its volume has no receiver depth for surface
   reprojection. Lamp/veil density uses the shared bilinear medium sampler.
3. **Resources follow consumers.** `world_screen_resources.inl` owns screen
   groups; `world_geometry_resources.inl` owns geometry targets. Groups remain
   warm until reset, resize or pressure. Frame-local/transient sharing requires
   compatible formats and disjoint lifetimes, with one owner and safe fallback.
   Model-normal capture accepts the material pass's raw mesh or looks in the shared
   snapshot pool. On a CPU miss, single-stream draws that need no vertex data for
   culling may lease a resident upload from `scene_native_store.h`. The full tracked
   draw identity includes buffer revisions and layout. Packets hold the buffers
   through replay. A later CPU consumer can acquire its own snapshot.
   `model_normal_programs.h` owns the native shader variants used by replay.
   `model_normal_replay.inl` submits the ordered deferred batch. Consecutive
   packets can share a retained declaration when the current device mirror
   confirms the binding under the draw lock. The owning packet stays in the
   batch through submission or discard.
   `world_normals.hlsl` combines captured model normals with depth-derived normals.
   World passes share raster, depth and camera reconstruction in `world_view.hlsl`.
4. **Worker inputs are immutable.** CPU jobs consume held source generations and
   publish complete results. The D3D owner performs device calls. Reset, pressure,
   resource mutation and pointer reuse cannot retain stale poses or identities.
5. **Completion is real.** EVENT/query availability, source mutation barriers and
   resource leases are correctness contracts. Neither an optimization nor a
   fixture may treat unfinished work as completed.
   The replay thread reads the real D3D9 EVENT after a scheduler wake.
   `CSTREAM QUERYFRAME` splits the request's wall time at replay entry and
   exit. `CSTREAM EVENT_CPU` measures replay-thread cycles only inside the
   pending query loop when command-stream timing is enabled.
   `stream_proxies.h` owns shared proxy metadata, `StreamCore` and dispatch by
   interface type. `stream_buffer_locks.inl` owns VB/IB lock records, shadows
   and slices leased by command sequence. `stream_image_locks.inl` owns
   image subresources, staging and GPU-write invalidation.
   `stream_image_proxies.inl` adapts the image COM interfaces.
   `stream_query_proxy.inl` owns query results by generation and device epoch.
   `stream_proxy_lifetime.inl` owns parent and device pins and records ordered
   destruction. `replay_thread.h` dispatches those commands and retires them
   after the backend call.
6. **Native lamps have one direct-light owner.** A selected lamp can hand
   its native RGB contribution to the renderer when a fresh scene identity or
   an anonymous, proven draw-bank source agrees with its position, hue, falloff
   and selection gain. Draw witnesses expire after 100 ms and grant no shadow
   intent. A valid scene contains positive observations, not a complete inventory:
   a missing ID cannot withdraw a source. A current observation of that same ID
   supersedes its draw witness; unrelated scene entries do not. Scene/draw
   observations share stable identity and the existing 100 ms freshness / 250 ms
   expiry. An observed zero intensity or ownership claim retires the duplicate
   immediately. Required native attachments retain poses and claims for at most
   100 ms across omitted samples, then stop publishing.
   Model/WMO handoff applies to opaque, depth-writing receivers with proven
   vertex outputs and independent pixel coverage. Exact original SM1/2/3 terrain
   shaders use the separate interleaved c28..36 bank, with camera-relative world
   positions. Terrain RGB handoff also covers blended material layers when
   vertex outputs and pixel coverage are independent of the lamp RGB.
   Only the RGB rows c29/c32/c35 change; neighbouring positions, falloff and alpha
   retain their original values. `NorthlightTerrainShadowPrograms` owns the
   neutralized and far-coverage variants, including separate pixel programs
   for one or two shadow sources. These shader objects survive Reset.
   Re-registering a source erases its derived native-light proof before releasing
   the variants. Prepared displacement keeps the source shader's bank through
   its existing provenance.
   Alpha slicing ignores zero-operand NOPs inserted by shadow neutralization.
   `NorthlightNativePointSubmit` owns the temporary bank and extra-light handoff
   during the real submit. It retries restoration once and propagates persistent
   failure to the world renderer. It holds no device resources across draws or
   Reset. Unselected, ambiguous and unsupported sources retain native lighting.
   The original bank and the handoff status remain capture inputs.
   Explicit native diagnostics also record selected sources on receivers where
   handoff is unsafe, and opaque WMO receivers without a proven point bank.
   Receivers without a proven point bank share at most four of the eight image
   pairs per capture. The first four terrain point-bank draws are prioritized
   even when source matching fails. Registration logs their actual shader model.
   Four draw records and four image pairs remain available for terrain point
   banks when other native receivers arrive first.
   MSAA image pairs reuse a GPU resolve capped at 64 MiB;
   only the cropped region (at most 768 by 768) reaches system-memory staging.
   Resolving never changes the game's scene boundaries or render state.
7. **Fixture identity grants shadow intent.** An exact
   GameObjectDisplayInfo owner plus a supported authored M2 point source grants
   root-fixture shadow intent after runtime name, vertex and structure hashes
   match. Constant and animated emitters use the same proof. NLF1 v3 permits
   zero owned-shell triangles and shell sources that are a subset of the proven
   source mask; v2 retains its stricter legacy validation. Lamp geometry casts
   shadows like other geometry; the renderer does not match or exclude a
   light's own triangles. Missing shell metadata cannot disqualify an open brazier. Parent-attached sources and unmatched assets gain
   no fixture classification. See [point-light investigation](point-light-investigation.md)
   for the capture evidence and remaining live acceptance gap.
8. **Track evaluation reads only semantic dependencies.** A single-key M2
   track is constant and does not depend on timestamp memory. The reader still
   validates the descriptor, key count and value. Multi-key curves require
   readable, ordered timestamps. This distinction is necessary for existing
   client assets whose shared constant timestamp tables are relocated repeatedly;
   rejecting an unused pointer must not delete their lights.

9. **Diagnostics do not require receiver or projection admission.** An explicit
   normal-view capture traces full-size, depth-tested native submissions at the
   common Draw adapter, outside shader-family and point-bank gates. It validates
   the bound target, depth and viewport directly: `worldDepth` and
   `projectionValid` are populated too late for an unknown terrain program.
   Each submission exports its
   original programs, constants, render states and before/after thumbnails.
   The 2048-draw cap marks the export incomplete when exceeded. This is causal
   image evidence, not a full geometry replay or a performance measurement.

Directional shadows retain the player-centred near map in flight. Above 128
units of terrain clearance, the far map follows authored ground height and grows
in 96-unit steps, up to radius 768. Its static caster request uses the same
shifted volume; shadow-only terrain loads retain ground below the camera.
The committed mesh carries the ground height and admitted terrain reach, so
memory fallback limits the far scale to supported geometry.

All renderers use `NorthlightQuality::contactShadowWork` to gate contact
shadows and `nlContactTrace` in `shaders/contact_shadows.hlsli` to test
nearby blockers. Each backend supplies projection and depth sampling for
its own buffers. The trace limits sun and moon visibility for the current
frame only. Local lamps and baked lighting keep their own visibility.

Prelit WMO receivers keep their authored illumination and receive celestial
light as a separate additive term. The directional pass publishes its shadowed
irradiance into a lazy half-resolution FP16 MRT; the prelit compositor uses the
same depth/colour-guided upsample and bounded material estimate as local lamps.
It does not subtract outdoor ambient or apply a solar mask to baked RGB. Roofs
and off-camera casters use the existing camera-independent geometry path; actor
visibility also gates this daylight. Missing coverage/resources retain authored
lighting. GI replaces outdoor ambient on ordinary lit receivers, clamping its
correction before the probe residency fade. Measured probe occlusion can also
attenuate transported baked RGB without subtracting the outdoor light bank.
A rigid prop or posed M2 carrying a normalized room lightmap shares
the WMO's `GIRoomLightRetention` setting. Both native terms must carry the
same tint, with ambient capped at 96 and either that cap or the client's
directional floor of 112 or 168 present in the byte values. Mixed banks
on posed actors keep their native fill. Clearing `GIPreserveRigidRoomLight`
also admits other rigid banks, using the existing stencil grades for their
ambient share. A matching regional sun direction and proportional direct
colour identify outdoor models even while their ambient colour interpolates.
The shared `modelRoomReceiver` handler expects M2 direct at c10 and ambient
at c11, opposite the WMO order. It returns -1 for outdoor lighting, 0 to
protect a distinct native bank and a positive room grade otherwise. In D3D9
and Vulkan, draw ownership selects the corresponding room grade. D3D11
replays a normalized room tint into the same mask as a baked WMO. For mixed
banks it weights the second replay by the retained fraction and the lighting
shader recovers that fraction for each covered sample. Each backend excludes
self-lit layers before applying the M2 room rule.
D3D11 also checks the translated WMO sunlight operation and compares its
ambient and direct bank with the regional sky. A distinct bank receives
the same room grade on opaque draws and on the two depth-writing passes
of a complementary WMO blend. A constant-only material sum on an actor's
primary colour output marks self illumination. Its negative replay in the
existing floating-point mask excludes relighting while retaining scene fog.
See the [earlier inn investigation](investigations/inn-rigid-m2-room-fill-20261127.md).
The prelit compositor handles only the grades present in the frame. GI brightness controls
added indirect radiance independently of measured occlusion; current local and
directional light remain separate. Missing probes and zero prelit mix preserve
authored illumination.
Receiver registration accepts either a known WMO identity or the same rigid
coordinate proof used by world capture, followed by an independent baked-RGB
dependency proof. A material edit must not remove the prelit mask while its
geometry remains admitted. Normal/global-light dependencies still reject prelit
classification, and known self-lit M2 receivers retain their separate mask.
The sampled `NAMEMASK` record includes prelit and unlit draw counts.

The world light cache applies reviewed WMO point omissions and native M2 range
overrides to exact map placements with matching asset hashes. Model-level range
caps cover the primary asset and its pinned variants. The reviewed Drak'Tharon
bonfire combines the adjacent glow and flame doodads into one shadowed light.
Its intensity pulses while its position stays fixed, so the animation can reuse
the point-shadow cube.

The world environment validates coherent sky samples in their own origin frame.
A source witnessed near the camera may continue during a continuous same-map
walk into an interior whose sky origin stops updating. Colours and celestial
records are reread, not extrapolated. Map changes, camera jumps over 40 units,
invalid cameras and observation gaps over 500 ms revoke that permission. The
strict standalone sky decoders and shorter coherent-light fallback remain.

Sky background composition closes before the first native foreground draw.
That draw may not establish world context: the read-only background camera
path then uses the current validated sky-phase basis and a same-map held
projection/palette. It must not mark world capture valid, depend on celestial
disc visibility, or retry past the foreground/scene-grading boundary.

Expanded-HDR world/material composition may use the existing fused shader only
on a verified loaded DXVK v3.1.1 or v3.2 runtime; DXVK 2 and unknown runtimes retain their
expanded-input guard. Caps, diagnostics and receiver masks retain their existing
fallbacks. See [HDR material fusion](hdr-material-fusion-20261114.md).