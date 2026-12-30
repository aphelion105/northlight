The D3D9 producer captures Tideglass inputs at the World snapshot and shares them
with the matching UI boundary. Direct mode reads those inputs on the device's
calling thread. On AMD64, the adapter locates the client layout from code
signatures before reading the camera's liquid type and depth, the transport list,
and the texture identities of native magma and slime. The device owner uses
the captured positions to update wake trails and supplies the frame data
to Tideglass, with the display and world pose of each nearby transport on
the current map for owned-world reflections. Both moving ship types are read:
map-object transports and GO type 11 transports, which some servers use for
harbour ships. Each type part's Move is checked before its pose is used.
Transports the server moves have no client route and never join the transport
list, so every 500 ms the object manager's hash table (in the main thread's TLS
block) is walked for the owners nearest the camera. Both architectures share the water distance and coverage mask
and lend the resolved depth to Tideglass.
Liquid shading runs on the legacy scene before the effects copy. The core
resolves multisampled colour into its snapshot textures and keeps the game's
multisampled targets for liquid shading. A conversion at the handoff expands
the compact distance mask into the distance and coverage channels the core
expects. After liquid shading, the proxy restores premultiplied native effects
and additive light over wet pixels still in front of the final opaque depth.
Classic D3D9 with MSAA compares two GPU colour resolves and keeps the native
pixel where a later overlay changed it. The separate rain layer is applied
once. D3D11 and linked Vulkan finish ordinary water at the liquid batch.
The stock Vulkan layer protects depth-tested blended models through the effect
mask and, with the Tideglass surface on, hides the client's `WaterRipples`. D3D9 and the Vulkan layer keep a faded model's
source-over colour in front of water even when the draw writes depth.
A depth-only model prepass and its blended colour pass supply no opaque
actor material. Across all hosts, mirror coverage fades over the combined
camera-to-water and reflected path using the native fog range.

`water_fog_range.h` converts native visibility coefficients for D3D9 x64,
D3D11 and the Vulkan layer. `foreground_blend.h` classifies D3D9 and Vulkan
source-over and additive draws independently of API enum values. D3D11 and
Vulkan share ray construction, screen tracing and scene depth matching in
`water_screen_reflection.hlsli`. All mirrors use the Tideglass
`reflection_visibility.hlsli` ramp, including the linked client.

The D3D9 device advances [ground wetness](../src/water/tideglass_ground_wetness.h)
once per world frame, including frames without visible liquid. The x86 host
uses the captured ground map. The x64 host builds the shared
[terrain height field](../src/water/tideglass_ground_field.h) from the current
scene on a worker and uploads it on the device thread. Both hosts submit
`WaterHostPuddles` before deferred liquid shading and HDR decode. The core
borrows the depth, heights and foreground masks only for that draw. It
preserves scene alpha and respects the name stencil. The shared puddle
shader traces the reflected ray through scene depth, refines the crossing
and fades to the sky at the screen edge. Trees and buildings can appear
where their pixels and depth are visible in the scene copy.

The x64 D3D9 proxy, D3D11 and the Vulkan layer read the same
[liquid tiles](../src/world/water_liquid_tiles.h). The x64 D3D9 proxy
passes bed heights, liquid levels and shore distances to the core through
the optional `WaterHostGround` tail of the frame. The core owns a snapshot
of each new revision. D3D9 x64 and the layer match moving actor roots to
nearby liquid surfaces with `Contacts::sampleWindow`. D3D11 detects crossings
in the depth buffer. The x86 core samples the client directly.

The [shoreline model](../src/water/tideglass_shore_swash.hlsli) uses the same wave phase for the
retreating water, thin sheet, foam and drying sand. The fine shore map retains its two distance
channels. The other two channels carry distance from ordinary water and the local water height.
A negative distance invalidates the sample. The [ground worker](../src/water/tideglass_ground_field.h)
rejects conflicting water levels and blocks indoor liquids. Native Vulkan prepares its field on
the GPU. The x86 core derives the same inputs from its ground queries.

The stock Vulkan layer integrates retreat into the water shader and uses separate coverage for
contact shadows. D3D9, D3D11 and Native Vulkan blend the shared result over the current surface,
preserving depth and destination alpha. D3D11 compares a depth-only terrain replay with opaque
depth for each sample. Native Vulkan checks the terrain receiver in the stencil attachment. The
D3D9 host supplies foreground masks and retains support for older frame layouts. Missing inputs
leave the regular water pass intact. See the [integration notes](plans/vulkan-realistic-shoreline.md).

The x64 proxy and Vulkan layer share the
[rain packet decoder](../src/water/tideglass_rain_packets.h). It validates
the client triangles, retains their world positions and times until the
last ring fades and bounds the number of nearby impacts. The layer draws
the slopes into a floating-point target with the shared Tideglass ring
function. Water and puddles sample the same field. Outside its reach or
when packets are unavailable, the shader uses procedural rain.

The underwater pass runs before HDR decode, or on the
completed world target in SDR, including frames without a visible liquid draw.
Frame completion closes the Tideglass session, Reset releases
default-pool resources, and teardown destroys the context on the device owner.

[Device adapter](../src/proxy/device_tideglass.inl) ·
[Snapshot ownership](../src/stream/stream_device.h) ·
[Frame effects](../src/proxy/device_frame_effects.inl)

The source-linked x64 build receives the camera, lighting, liquid material
and transport data from the client source at the points where Gx uses them.
The engine's D3D9 and D3D9Ex modes share that renderer lifecycle and settings
panel.
Per-frame source data belongs to the calling render thread and the primary
Present clears the published frame. The in-game video settings open the
Northlight panel through the client script registration.

Vulkan uses the same ImGui settings panel, window input routing and settings
service as the proxy. The Vulkan backend uploads the font atlas and records
the panel's indexed draw lists before Present. The screen paint handler applies
changes before drawing the login screen or the world. Embedded Tideglass uses
the same water settings files and Save transaction as the proxy installation.
The x86 host captures nearby transport poses from the verified 3.3.5a object
manager. The source-linked client reads transport poses from the engine on the
world thread. Vulkan prepares the nearest WMO displays from the client
archives on workers, uploads them on the device owner, and draws their current
poses into the same mirror colour and depth as static scenery.
The unit-name mask preview uses the protected text draw's stencil coverage
and blends magenta over the marked pixels after the world effects.
The Vulkan performance page uses the selected graphics adapter and the same
frame-history sampler as the proxy. The monitor records successful on-screen
presents and excludes screenshots, swapchain rebuilds and unfocused frames.
The Vulkan effect timer sums disjoint intervals on the graphics queue. Query
indices belong to the frame slot and are read after its ordinary fence
retirement. The next submission resets those indices in the pre-pass buffer.
The GPU budget uses the shared adaptive-quality controller and adjusts the
fog integration step count and spacing together.
Render profiling logs CPU submission and available GPU timestamps by effect
pass. The GPU readings use the existing frame fence. Spell tracing logs
Vulkan fog admission for translucent world draws, including fixed-function
particles, ribbons, projected model effects and lightning. Address-space snapshots
run on the memory diagnostics worker.
The draw-gates control tracks active stencil, terrain and model material,
spell fog, canopy, aurora and HDR celestial work at their draw scopes.
Vulkan diagnostic buttons record the requested targets in the live render
passes. The renderer copies them after the frame fence retires, then a worker
writes the same compact capture format as the proxy. Capture and readback
frames are excluded from the menu's FPS history. The material capture shows
the shaded opaque scene and reconstructed geometric normals.
The weather capture records the selected Tideglass light and the water
composite. Removing the capture marker before the next request allows a
private fixture to record both sides of the waterline in one session.
The menu checks the Vulkan device and the active shader manifest for controls
that need specific shader variants or hardware features.
Embedded Tideglass streams distant scenery in Standard, Short and Far. Standard
and Short share the same source geometry and each uses Tideglass's receiver
coverage curve. A worker prepares sectors from the world cache. The render
thread publishes each completed sector and stages at most 8 MiB of distant
geometry and textures per world frame. Distant UVs and normals use normalized
16-bit attributes when the UV span fits. Nearby geometry and positions use
full precision. The mirror pass culls distant draw ranges and copies the
combined depth once per reflected view.
Locally lit WMO interiors use their authored vertex colours in the mirror.
The cache stores the colours beside the model in an optional `.fgv` file.
Vulkan checks the file against the model's vertex records before using it.
The nearby-scenery control adds static doodad placements attached to buildings
from a separate local cache. The Ultra water preset enables both settings and
the fine water and slime highlights.
The native rain packet supplies timed splash positions to Tideglass. Vulkan
filters their surface heights against the existing seabed and accumulates
their signed slopes into a two-channel texture. The water shader blends
that texture with its procedural rain rings near the edge of the splash field.
The native water passes use the configured wave-moment sample count and
crest shape when filtering surface slopes.
Tideglass uses the shared sun and moon calibration for water lighting. The
reflected-sky pass reads the authored sun colour and applies weather visibility
once to the selected source.
Outdoor underwater draws use the same celestial source selection as the water
surface. The water menu can save slime-strength overrides per zone or subzone
and shows the strength inherited from the parent zone or the general setting.
With nearby scenery enabled, visible cascade materials use the live M2 bone
palette and texture transform. Waterfalls in loaded map scenery can also enter
the reflection when the main camera culls them. The mirror evaluates their
bones, material opacity and texture animation without updating emitters or
attachments. A per-device cache retains their mesh data and the regular
texture streamer supplies their images. The transparent pass depth-tests
against the reflected opaque geometry and blends its colour without writing
depth.
Vulkan shares the proxy's temporary fog, GI and shadow comparison keys.
Ctrl+Shift+F12 cycles the world views. Their passes read the current opaque
scene, cascades, probe atlas and fog targets. The final view replaces world
colour before the interface, uses the display's standard SDR transfer and
is excluded from effect timing and FPS statistics. The normals view uses
captured M2 normals where available. The SSAO view samples the same
bilaterally upsampled occlusion even when Contact AO is disabled. In the
regular scene, AO programs are selected by both method and quality.
High-quality HBAO+ and GTAO reuse the proxy's actor silhouette correction.
Skinned model draws write reserved stencil references during the opaque
pass. Lighting and materials recover the original receiver classification
through a per-frame table. AO reads ownership and depth from the same
snapshot, reuses its filter target for preparation, and replaces only the AO
alpha. The ordinary method stays active if capture, alias allocation or the
correction pass fails. In HDR the AO pass writes visibility alone. The shared
bilateral upsampler applies that visibility to the surface in linear light,
preserves the scene fog contribution and writes back to the encoded FP16 scene.
Embedded HDR and Tideglass read the settings files from the executable's
directory, where the menu saves them.
The native client's Graphics backend control is shared by its Vulkan and
Direct3D menus. It saves `NativeGraphicsApi` separately from the proxy DLL's
`Backend` setting. Startup arguments take priority, and the game setting is
used when the control is set to Auto. In Vulkan the Buffered frames control
selects one to three frame slots when the client starts.
The Vulkan character shadow budget accounts for vertex and index ranges by
character in each directional, flash or point map. A quota keeps the
nearest complete characters and their attached equipment. The live quota
invalidates cached animated point faces. Shadow lifetime diagnostics report
admission and rejection counts by map type. Capture memory bounds the
geometry, pose and material payload submitted to the dynamic GI probe
worker. The shadow replay probe compares live M2 submission with sampled
full, state-only and CPU-only repeats of the primary directional batches.
Full and state-only use a private colour and depth target. CPU-only reads
the same model and bone data without touching the render state.
The static caster cache loads geometry and material flags while seeking past
FGS2 texels. The WMO cutout pass samples textures from the game renderer.
Local occlusion results use separate query entries for the frame slots.
The backend reads a result after its fence completes and can record the
next visibility sample while an earlier one is pending. Vulkan's
ReplayJobs option runs spell and equipment light tracking and selection
alongside opaque light recording. Emitter and texture capture still run on
the device owner, and the local-light pass joins the CPU work before use.
CommandStream hands completed Vulkan command buffers to the submission
thread for ordered submits and presents. Frame slots are reused after their
submission returns and the GPU fence completes. Swapchain rebuilds drain
the submission thread before waiting on the device. Waiting for a submission
pumps synchronous window messages. StreamFrameSkip can skip a display
update when the previous present still holds the submission thread.
The scene, uploads and queries still submit, and the next visible frame
gets a presentation attempt. Presentation history takes timestamps from
completed present calls.

Fullscreen Glue backdrops use their animated M2 camera and current depth for
supplemental snow. The pass shares the proxy's authored climate selection,
snow atlas and precipitation shaders. After the backdrop's FFX pass, exposed
snowy backdrops use the same lens and frost passes as the world with separate
lens history. HDR grades the scene before Glue draws its interface.

Vulkan draws Northlight's contact AO, local colour bounce and horizon haze
after the opaque world, then draws bloom after particles. The haze takes the
native outdoor fog colour and range and blends in linear light before encoding
for the legacy scene target. It reuses the opaque depth copied for AO when
both passes run. Translucent world draws follow the haze pass. Regional fog
and the imported atmosphere use their own medium and shadow inputs.

The build translates Northlight's compiled fullscreen shader bytecode to
the GxEffects SPIR-V interface. The standalone haze pass uses the same CPU
policy and blend as `WorldComposite`. When the imported atmosphere does not
draw, horizon haze runs before regional fog, near atmospheric scattering and
local lamp fog. A zero optical depth skips its copy and draw. Its directional lift follows the sun's
visibility and the authored sun and halo colour bands. Moonlight retains its
own volume and shaft shading. Fog captures record the haze input and output
before local lamp fog. The diagnostic world-normal pass
reconstructs normals from opaque depth on the GPU and displays them using
the original normal-view shader. It runs only when requested. Scene copies
and half-resolution targets are renewed on resize and after device teardown.
The HDR celestial disk and glare passes copy only their screen bounds into the
scene snapshot at matching coordinates. Pixels outside the visible glow keep
their existing color. HDR bloom carries the solar highlight across geometry.
The separate solar veil draws in SDR, as in the proxy.

The Vulkan sun-visibility diagnostic reads the three engine cascade targets
after opaque geometry and resolves receiver-plane filtering on the GPU.
The gameplay static-sun pass loads opaque terrain and WMO casters on workers
and uploads them as GPU vertex textures. Near and far cascades rasterize
reversed depth into R32F targets with MAX blending. They use separate world
cell sizes and share decoded geometry sources. A camera orbit preserves
both caster uploads and maps. Light-direction quantization and the update
intervals control when each map rerasterizes. The far cascade covers
receivers out to 288 yards from its world anchor. Surface lighting and fog
both blend the cascades across their overlap.

The regional terrain map reads `shadow-range-profiles.ini` at startup.
It keeps the same receiver range as the far cascade while loading terrain
casters out to the configured regional distance. The worker retains terrain
that can intersect a light-space sector and elevation band. The indexed
geometry stays in VRAM between map updates. Surface lighting and fog sample
the regional map for distant occluders, including over near-cascade receivers.
The shared static-cache slice control spreads Vulkan direction updates over
contiguous caster ranges. A second map accumulates their maximum depth.
Receivers keep using the previous map and projection until the update completes.
The initial raster for new resident geometry uses a single frame.
Shadow pivot correction anchors the Vulkan cascades and actor selection to
the engine's camera target. Turning it off switches to the proxy's legacy
orbit estimate for comparison. Point-light casters stay target-centred.

Northlight suspends the engine shadow maps for a world frame once it has
the map and resolve resources. Engine settings with distant shadows keep
their own maps until both Northlight cascades are ready. The saved quality
setting stays available across provider changes and device resets.

The Vulkan menu controls the native round ground decals at the engine's
decal submission. The strength slider reuses the proxy's texture and mip
generation when the directional map has character casters. Original baked terrain
shading is controlled separately. For visible chunks that change modes, the
engine refreshes packed blend textures with the same material weights and
the selected baked-shadow mask. Terrain with a separate shadow draw skips
that draw while suppression is active.

Northlight gathers nearby doodads, WMO cutouts and animated character casters
after world animation. The detailed path uses the engine's buffers and cutout
materials to rasterize a second directional map with a tighter projection.
The ordinary path rasterizes the same casters in the cached near cascade's
projection. A GPU pass merges their depth with the environment so surface
lighting and fog share the same occlusion. The cached environment stays
available across frames. The shared shadow controls set strength, contact
filter size and blocker-dependent softness.
Local fixtures reuse the static terrain and WMO caster upload for an atlas of
six point-shadow faces per light. A face budget spreads rasterization over
frames. The receiver pass samples an atlas row once all six faces are ready.
Detailed unit casting reuses the native M2 skinning and cutout shadow draws
with a separate atlas for animated actors. Actor tiles use the remaining face
budget after static map updates. Each receiver combines static and actor
visibility at the same four filter taps.
Transient flashes use separate 48- and 192-yard cascades in Vulkan. They
reuse the resident static caster geometry and merge native WMO and animated
casters on the GPU. Visibility applies to the matching flash contribution.
The Vulkan Equipment lights control samples the closest queued unlit additive
M2 particle emitters, ribbons and model batches. Particles use their live pose
and active texture cell. Ribbon samples use the current strip vertices, colour
and UVs. Model samples use the native bone transforms and the original
combiner's proven one- or two-texture emission. Texture mips come from the
Vulkan upload cache or the bounded CPU texture provider. A frame samples up to
32 sources and 128 points, then uses the proxy's clustering and lifetime rules
to produce at most eight lights. It rejects matching native or cached
fixtures. The resulting lights share the opaque local-light budget and use a
reused parameter image. They do not invalidate the static probe atlas or
point-shadow maps. Retail reflection-glow batches contribute the third,
alpha-weighted glow texture when the active Vulkan shader set includes that
program. The sampler uses the model's authored UV and both texture transforms.
For stock additive unlit M2 materials, the sampler uses the original spherical
vertex coordinates and the matching mask or additive combiner when selected by
the client. Opaque reflection remains on the model. Optimized draws follow
the same ordered visible source sections as the engine's index builder. Samples
use the source skin indices and the optimized draw's material, without a GPU
readback. Visible storm-sky batches contribute clouds' lightning and meteor
flashes from their animated geometry and sampled texture colour. The same
world-space cloud height and bounded transient light and shadow selection as
the proxy apply. Directional sky samples vanish when their animation stops
emitting.

The moving native point-light pass selects nearby lights from the animated
model-scene grid after scene animation. On a supported opaque draw, the
renderer compares those light identities with the draw's actual terrain,
WMO or M2 bank, including its extra slots. The draw's stencil reference
preserves the original material and actor classifications and carries the
missing-light mask over the same depth and cutout coverage. The local-light
resolve adds each native light only on receivers where the bank omitted it.
The existing native lighting remains in the original draw. When the mask or
resolve is unavailable, the supplemental lights contribute no colour. The
native lights already used for fog retain their separate fog path.
Moving point shadows use live root M2 sources matched against authored FGA1
lamp records by their placement, source ordinal, anchor and colour. The
reader corrects the transposed native anchor and emitter offset in v2 caches
on load. The builder now writes those rows in v3 using the FGL1 transform.
Each matched lamp can use the available point-shadow slots and the same per-frame
face budget as fixed lamps. A second GPU bank receives the six new faces
before it becomes visible. A new transmission-mask revision restarts the
pending bank and keeps the previous complete cube available for sampling.
The resolve samples the published bank at its
capture position and fades it over a small motion interval. Static terrain
and WMO use the resident caster geometry. Animated casters use the same
character and refresh budgets as fixed lights. These maps modulate the
supplemental direct-light contribution on the marked surfaces.

The Vulkan opaque fog pass also scatters light from cached fixtures, sampled
effect emitters and nearby animated M2 point lights. It evaluates the proxy's
analytical lamp glow in the current regional fog medium, accumulates it at half
resolution and adds it in linear light using depth-aware upsampling. Native
point lights keep their original surface illumination.

The shared Night brightness control restores a fraction of the art layer's
outdoor ambient using the same solar elevation ramp as the proxy. Vulkan
adds the light in linear colour in the opaque shadow or GI resolve. A
dedicated variant runs when both are inactive. Fog transmission bounds the
contribution and authored receiver marks preserve baked room lighting.

The native Vulkan material path generates optional fragment variants for
walls and floors, terrain layers, native detail doodads and lit M2 materials. Normal detail,
relief mapping, cavity shading and texture self-shadowing run in the stock
draw. Terrain permutations identify each diffuse layer from the engine's
shader selection. Blend, baked-shadow and directional-shadow inputs stay
with the stock combiner. Grass keeps its original alpha and distance fade.
The variants sample resident diffuse textures and reconstruct the projected
fragment basis once per pixel. Lit M2 draws use their original skinning,
combiner, directional light and ambient bank. A mip-based high-pass keeps broad painted lighting out of the
height estimate. The minimum model size uses the view-space skin-section
bound and retains close-range parallax and cavity effects. Multi-instance
draws keep their detail when an individual bound is unavailable. The Vulkan
main view uses tessellation stages for supported geometry displacement and
reuses the game vertex and index buffers. Shadow casters and reflections use
the base geometry.

The native opaque lighting pass adds solar highlights on tagged terrain and
outdoor stone, with profile controls for rain, ice and snow. It also adds
the profile's lunar terrain sheen. The stock material draw writes the
receiver class into the existing stencil. With a matching shader package
and independent attachment blending, the same opaque draw writes one
detail normal from its first active diffuse layer into a BGRA8 attachment.
Solar, lunar and lamp highlights and the probe irradiance basis use that
normal. Receiver-plane bias and probe visibility offsets use geometric
normals reconstructed from depth. The caster and receiver share directional
occlusion when the active cascade follows the light.

For supported lit M2 shaders a paired vertex module passes the normalized
skinned vector already used by the game's lighting. The paired fragment
module writes it after the material's alpha test. Tessellation interpolates
the same varying and material relief perturbs it in the skinned tangent
frame. A stencil receiver variant keeps all authored room and fog grades
while marking fragments with a captured normal. Probe irradiance and local
diffuse lighting use that normal. Other draws keep depth-derived normals.

The D3D9 renderer subdivides material meshes on the CPU and caches the resulting
vertex and index buffers. On supported shader and device combinations, its
vertex shader samples the height field. DXVK 3.1.1 exposes no D3D9 patch draw
support. With `RenderProfile` enabled, `geometryPrepare` covers cache lookup
and buffer budget checks, `subdivide` covers CPU mesh construction, and
`geometryUpload` records completed vertex and index buffer bytes.

Static probe GI uses the existing world-cache loader and probe solver on a
worker. It publishes SH radiance and a separate RGBA16F atlas of 9×9
octahedral visibility tiles using the same plane builder as D3D9. The
gameplay pass samples both atlases at half resolution and applies
irradiance to the opaque world with depth- and normal-aware upsampling.
GPU atlas updates blend across publications. Lighting-only and animated
actor updates reuse resident static visibility. Vulkan uses the configured
proxy probe grid at eight-yard spacing. A coarse geometry anchor follows
the camera target independently of probe motion. The worker retains its
BVH, shifts overlapping solved cells and visibility tiles by world coordinate,
and traces newly exposed cells. Aurora colour changes reuse the directional
transport of those cells. The worker uses the same cached fixture selection
as direct lighting. Receiver visibility uses reconstructed geometric normals.
The static 32-yard cascade uses the D3D9 coarse transport solver and
64-yard visibility tiles. A separate worker reads the same immutable BVH,
retains overlapping probe data, and builds a replacement without delaying
near publication. On the GPU it fills only the part of the receiver
uncovered by near probes. Occupied, occluded near probes retain ownership.

The probe solver and opaque resolve use the same normalized ambient light
coefficients as D3D9. Changes in sky ambient and directional light refresh
probe radiance while retaining static geometry and visibility. The resolve
decodes scene texels separately, recovers the
surface term with the legacy world or model fog exponent, and bounds combined
outdoor shadow and probe darkening against that unmodified surface. The GPU
computes signed outdoor correction and baked-surface bounce and occlusion at
half resolution before the four-tap depth and scene luminance filter. The
outdoor fallback stays active while the probe atlas builds. Thin receivers
keep the best matching sample when the tent rejects all four taps.

The probe solve receives separate sun and moon directions and linear
radiance from the same sky state as the frame. It uses the shared 256-yard
transport range and the selected Forever palette's ambient radiance when
that palette supplies the sky. Ambient changes relight the probes while
retaining geometry and static visibility. At twilight, the two sources
share the resident caster geometry and use independent cascade maps and
current model depths. Surface lighting and atmospheric scattering evaluate
each source against its own visibility. The original client lighting
supplies the uncovered part of the authored directional light. Daylight on
materials keeps the game's authored angle. Shadow projection, shafts and
horizon haze use the resolved direction of the celestial body. The opaque
resolve replaces the moon's share of the authored light, including frames
without ready shadow maps. Changing which body owns the primary cascade
keeps the authored material angle stable. The surface resolve also applies
the shared twilight fill and rain ambient lift. Rain
and snow soften the outdoor directional correction while retaining caster
visibility for the baked receiver and local light passes.

In Expansion01, the authored skyboxes keep their planets and the renderer
uses the native solar orbit. An opaque, drawable skybox hides the solar
billboard while retaining solar illumination. The Azeroth moon contributes
neither a billboard nor irradiance to probes. For a visible alternate source
whose shadow map is pending, the outdoor surface uses its real incidence
without shadowing. Baked receivers still require proven shadow coverage
before that source adds daylight.

When a drawable Azeroth skybox suppresses the original billboards, Vulkan
draws the resolved sun and moon after opaque geometry. The disc shader
checks native depth and adds its radiance before the fog pass. The later
glare uses the existing depth and liquid tests. Frames that rendered a
native billboard keep that billboard and its ordinary glare.

The WMO opaque passes identify baked vertex lighting and authored room
ambient at material submission. Vulkan stamps those draws into the world
depth attachment's stencil aspect. Later opaque depth writers erase the mark
using the same fragment coverage and depth test. The compositor samples both
aspects of the copied depth image, without replaying geometry. Baked WMO
pixels use resident-probe occlusion and positive indirect light, scaled by
the shared baked-lighting blend setting. The Vulkan sun resolve adds
shadowed direct light on marked pixels when the near or far cascade covers
the receiver. The regional terrain and animated caster maps can block that
light. The indoor resolve keeps the game's own directional shadows for
ordinary receivers. The mask requires D24S8. A missing mask keeps the
ordinary outdoor GI path.

The original M2 draw shares the stencil capture. Vulkan checks the selected
vertex program once per translated shader and compares the live ambient and
direct constants with the world light bank. A proven override uses the
proxy's room grades. They allow probe occlusion to affect only the supported
share of the original light, capped at 80% for a shared tint. Proven self-lit
materials bypass both the probe correction and sun subtraction. The stencil
also indexes the model's fog parameters so the probe compositor can isolate
transported surface colour. Up to 14 distinct fog banks are copied to the
constant buffer. Overflow uses the interior fog parameters. When sun maps
and probe irradiance are both ready, a single full-resolution resolve reads
the original scene snapshot. Probe occlusion acts on the authored light
already in that snapshot. Added daylight stays separate, even when the
baked-lighting blend is set to zero.

With `GIDynamicProbes` enabled, Vulkan samples the nearest animated units and
their attachments after the opaque model pass. The render thread copies the
current bone transforms and visible opaque sections. Immutable model data is
cached separately. The probe worker skins the selected sections and reuses
the proxy's moving-probe budget and recorded static ray paths. It overlays
nearby radiance corrections on the static atlas and keeps the static occlusion
moments. The selected diffuse mip comes from the Vulkan texture upload's CPU
bytes or a bounded capture from the engine's texture provider. The worker
decodes the mips and uses each stage's UV set, texture transform and wrap mode.
Two-stage diffuse and cutout materials filter the layers separately before
applying the original alpha combiner and cutoff. The worker evaluates bounded
linear reflectance from the same texture stages. Both texture revisions and
their sampler state can invalidate nearby corrections even when the model
stays in place. Sphere-mapped shader inputs use the vertex reflection coordinates
of the captured view. The reflective and reflective-glow combiners retain their
coverage and diffuse contribution in GI. The raster material still renders the
specular and glow components. Atlas subrects still require a probe material source.

The optional regional fog pass reads the same ground, density, and indoor
exclusion field as D3D9. A worker builds it from `.fg3` and `.frf` world-cache
tiles. Vulkan keeps the published field on the device, marches the dry
outdoor ground and air medium at half resolution, and composites in linear
light with a depth-aware upscale. The fog and atmosphere marchers share
directional visibility from the engine's far cascade, the Northlight static
map and the animated caster map when those inputs are available.
The atmosphere option reuses the Forever import, the expansion profiles and
their profile transition. Native sky vertices consume the sampled gradient
and light tints. The Northlight orbits drive the native solar and lunar
billboards and the principal direct-light direction. A depth-aware Vulkan
volume pass integrates the imported layers, with the regional terrain field
for relative heights and the shared tileable 3D noise. Imported noise follows
elapsed animation time or the fixed parity clock. The imported layers supply
separate scattering for the active solar and lunar directions. Maps without an
imported medium can draw the moving fog banks using the same regional field,
noise and weather coefficients. The banks use the proxy's ground and air
attenuation and the same HDR radiance cap.
The standalone horizon haze and celestial glare share the same apparent
horizon as D3D9. They use the smoothed angle from the camera to the regional
ground or water surface, so the haze follows the visible horizon from above.

The Vulkan world lighting update consumes the same Sun & moon profile edits
as the proxy, including previews. It samples the regional tables at the
camera with the shared boundary transition. Native geometry and Tideglass
retain the authored light coefficients. The opaque compositor subtracts the
replaced share of authored direct light and adds the profiled sun and moon
contributions once. Surface light and in-volume glow have independent colour
and strength. Regional air height, density and haze use the same day and night
controls. The enhanced sky switch controls the billboards and sky composition.
Directional shadows and probe lighting continue to use the resolved light
sources when the native sky is shown.

The optional Tideglass underwater pass translates the reviewed fallback
pixel shader to SPIR-V. It captures colour and depth immediately before the
native liquid draws and samples them with the completed world. The client
provides the camera depth beneath the liquid plane and honours
`UnderwaterDaylight` for water and ocean. The underwater material also
supports slime. Water can use the separate Tideglass foam pass.

For the surface pass the engine replays its liquid batches with their native
vertex programs. A fragment program writes device depth and liquid type into
an RG32F target with its own depth attachment. The main depth buffer survives
the replay. The water, slime and magma composites compare the surface with
the depth captured before the native liquids and sample the corresponding
scene colour. Slime keeps those captures until the late world pass. A second
depth sample at composition time rejects surfaces behind later opaque draws.
The surface graph bakes Tideglass noise, foam and magma
patterns in Vulkan. Magma lighting uses a reduced-resolution halo and its
mip chain. Its surface samples a persistent GPU field driven by intersections
with opaque scene depth and moving units. The field follows a snapped world
grid, fades over time and rejects history from a different liquid height.
Native mover positions and ship tracks drive the water ripple grid and wakes.
The reflected scene uses a separate colour and depth render target.

The rain and snow lens pass shares the D3D9 particle simulation, including
rivulets and frost coverage. The host uploads per-particle parameters and
the Vulkan vertex program expands them into triangles. The translated
particle and frost shaders draw over the finished world before the UI.
Native weather owns world precipitation. Rain streaks retain the original
2x modulation, with encoded UNORM blending in HDR. Northlight's atmospheric
scattering supplies rain mist. The stock mist simulation continues without
building its draw buffers.
Vulkan shares the proxy's lens weather fade, suppresses lens effects beneath
terrain or roofs, and melts lens snow near visible classified flames in the
local light cache. **Read native weather state** selects the client's weather
state or counts from the original rain and snow draws.

In scRGB mode the world boundary takes an encoded colour snapshot before
interface drawing. The translated proxy shaders decode that snapshot, meter
exposure on the GPU, adapt it across frames, apply HDR bloom and grade the
world into FP16. In this mode the HDR bloom pass supplies the scene glow.
During interface drawing the scene alpha tracks how much of
the original world remains under the UI. The composite recovers the UI
contribution, applies its own white level and submits a linear FP16 image to
Present. Calibration patches draw directly into that output in scRGB units.

The two D3D9 proxies, D3D11 and source-linked Vulkan use
`src/core/hdr_pipeline.h` for the meter sizes, camera cuts, adaptation and
display constants. Only legacy highlight recovery meters an encoded snapshot.
Automatic exposure meters the linear world before bloom and UI. The first
valid view, a new map or a camera jump over 40 yards resets adaptation.
`src/sky/night_floor.h` supplies reference grey from ambient light and the
night adjustment. The hosts own the clock, textures and draw submission.
The stock Vulkan layer keeps its SDR output. Its offscreen HDR test uses the
same grading constants and checks the highlight shoulder.

`src/sky/horizon_haze.h` computes the haze parameters and packs the shared
registers. D3D9 defers the colour in c34 until composition. The shader helpers
in `shaders/world_effects_haze.hlsl` compute distance, elevation, sun lift and
scattering for HLSL and GLSL. The passes own depth reconstruction and coverage.
`shaders/world_effects_transfer.hlsl` defines the common linear/sRGB transfer
for HDR and haze, preserving values above one.