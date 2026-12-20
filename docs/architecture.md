# Architecture and ownership

Northlight runs as a D3D9 proxy on x86 and x64, a Direct3D 11 add-on on x64,
a Vulkan layer for the stock x64 client, and a source-linked x64 client. This map describes
the implemented boundaries. Historical investigations and release reports remain
in `renderer/docs/`; they do not replace the current contracts or prove current performance.

## Distant terrain and night lighting

With World Fog and the Forever sky active, the final atmosphere pass blends
native terrain fog into the distant WDL mesh. The normal viewport ends at
0.94. Only the WDL interval from 1022/1024 to 1023/1024 identifies a ridge.
A clear depth sample can receive a narrow glow at the world horizon. Stars
above it retain the original sky colour. The sky material catalogue keeps
standalone star textures in the foreground.

[Horizon constants](../src/sky/horizon_haze.h) combine the lower sky palette,
weather, camera height and visible sun and moon. D3D9 on x86 and x64,
including DXVK, and D3D11 share the HLSL response. Both Vulkan hosts use
`AtmosphereComposite.frag` after the volume filter. Its ridge parameters use
c8 through c12 and c29 through c30, leaving the engine shadow matrix intact.
The local medium attenuates the corrected background once. Invalid profiles
or depth ranges leave the existing haze path in control.

When both discs set, the native directional light can still cast surface
shadows. Keep this light separate from probe bounce and fog illumination.
Preserve ambient and local lamp contributions. D3D9 releases native shadows
only after a live source and both replacement cascades are ready. The x86
client reports skybox coverage directly. Clock-only clients use the validated
sky and world clock to detect the interval between sunset and moonrise.

## Screen weather

The stock x64 D3D9, D3D11 and Vulkan integrations share the weather object
reader in [weather_x64.h](../src/world/weather_x64.h). The layout resolver
checks two references to the same global, the precipitation fields and the
storm intensity conversion. An unknown layout or inconsistent sample leaves
native draw detection in charge. A verified clear sample overrides stale draws.
D3D9 records these reads with the camera and sky for command stream playback.
D3D11 samples once with the world scene. The Vulkan layer uses the sample for
the lens only, keeping its separate recording checks for terrain and clouds.
The source-linked client supplies precipitation directly from the engine.

[Weather motion](../src/sky/weather_motion.h) projects consecutive camera
poses into screen heights per second for rain, snow and sand. Rotation moves
the image opposite the turn. Translation uses an eight-yard reference plane,
including radial motion on forward travel. Camera cuts, invalid views and
long gaps restart the history. `WeatherCameraMotion=0` leaves wind and
ordinary settling active.

Loose crystals, running drops and grit follow the projected velocity with
drag. Pinned drops flex around their contact point. Dried trails, edge frost
and the deposited dust pattern stay on the glass. The airborne veil follows
both wind and camera displacement. The [lens frame](../src/sky/weather_lens_frame.h)
defines the particle attributes and the two shader constant rows shared by
D3D9, D3D11 and both Vulkan hosts.

## x64 Direct3D 11

The stock x64 Direct3D 11 client uses a separate add-on in `src/d3d11`. It owns its GPU resources and observes the immediate graphics context through ReShade. It shares world geometry, the GI solver, weather and appearance logic, and shader sources with the D3D9 renderer. See [the D3D11 coverage table](x64-d3d11.md#coverage) for the implemented families.

On compatible x64 clients the add-on can start the world composite at the first verified early M2 SpellFog draw. The resolver identifies the pre- and post-liquid calls from the native code and matches the current unwind return address. Water retains its native submission order. SpellFog consumes the published world fog medium after the composite. Menu contact effects use a separate full-viewport model projection and a verified backdrop texture on the same render targets. The menu inputs expire at the frame boundary.

The world fog pass owns its history at the primary swap chain. Resizing the targets or missing a world frame drops that history. The primary world camera and its opaque distance validate the next fog resolve. The optional authored fog atlas publishes through the same screen target before local lamp scattering, with its own lifetime and input validation.

## Stock x64 Vulkan layer

The stock x64 Vulkan layer in `src/vklayer` has its own device-owned effect
host. It runs Contact AO and Horizon Haze after the recognized world pass and
before bloom and UI. Haze uses the source-linked client's shared GLSL and
CPU constants. Its projection and native fog rows must come from a recognized
opaque draw in the current world pass, alongside a validated camera and sky.
The scene copy is refreshed after AO. The water and effect masks protect
already-composited transparent surfaces, and the haze pass preserves world
alpha. Tideglass surface copies, intermediate images and uniform data belong
to the primary recording. Its static mirror and near sun cascade (gated until
their family is accepted) pin
the shared world-cache caster buffer through the recording's lifetime. A
separate worker publishes a bounded far caster buffer with compact cutout
alpha, leaving the mirror's region unchanged. The sun cascades write reversed
depth and use the source-linked opaque shadow resolve with stock water and
effect masks. Aurora repairs the local authored
mask when necessary and records its authenticated sky draw after the world
pass against the completed depth. The layer reads the same settings files as
the D3D9 proxy through the shared settings service, and draws the shared
settings panel in a present-time overlay on 8-bit swapchains. An effect family
that is not yet accepted in the parity tracker stays off unless the evidence
switch is set. The layer's current capabilities and migration work are tracked in
[the Vulkan layer guide](x64-vulkan-layer.md).

## Tideglass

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
The stock Vulkan layer protects depth-tested blended models and ripples
through the effect mask. Across all hosts, mirror coverage fades over the
combined camera-to-water and reflected path using the native fog range.

`water_fog_range.h` converts native visibility coefficients for D3D9 x64,
D3D11 and the Vulkan layer. `foreground_blend.h` classifies D3D9 and Vulkan
source-over and additive draws independently of API enum values. D3D11 and
Vulkan share ray construction, screen tracing and scene depth matching in
`water_screen_reflection.hlsli`. All mirrors use the Tideglass
`reflection_visibility.hlsli` ramp, including the linked client.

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

### Shared effect parameters

The host supplies the frame clock, camera, scene data, available textures
and pass flags. The following modules own common calculations for the
passes that use them.

| Effect | Shared code | Host-specific work |
| --- | --- | --- |
| Contact AO and indirect bounce | `src/core/effect_registers.h` | Probe availability, menu and debug policy |
| Actor draw classification | `src/core/actor_draw_policy.h` | Confirm depth and blend state, shader family, targets and grass fade before admitting a draw |
| Menu and weather texture identity | `src/core/texture_identity.h` | D3D11 stages the selected mip. The Vulkan layer reads submitted upload ranges and can reject unlikely menu textures from a single block. |
| Directional shadows | `src/core/directional_shadow_parameters.h` | Cascade selection, contact filtering and the fourth tuning component |
| Air, light shafts and lamp fog | `src/sky/atmosphere_parameters.h`, `src/sky/spell_fog_march.h` | Direct3D uses c22.w for forest extinction. Vulkan reserves c20–22 for shadows and uses c111.x. |
| Fog banks and projected clouds | `src/sky/regional_fog.h`, `src/sky/fog_clouds.h`, `src/sky/moon_cloud_field.h` | Field acquisition, clock history and native cloud visibility |
| Sun and moon glare | `src/sky/celestial_disc.h`, `src/sky/celestial_glow.h`, `shaders/celestial_glare_profile.hlsli` | D3D11 captures the native billboard. Fullscreen passes upload the disc basis. |
| Normal maps, parallax, cavity and displacement | `src/core/material_relief_parameters.h` | Material classification, mesh caches and feature support |
| Underwater lighting and remembered sky | `tideglass/src/render/underwater_lighting.h` | Camera medium, weather identity and capture lifetime |

`src/core/color_transfer.h` converts CPU colour samples for lighting,
sky, aurora and particles. The caller chooses whether to clamp an input
to the artwork range. The shaders use `world_effects_transfer.hlsl` for
the corresponding HDR conversions. Both Vulkan paths use its
`NORTHLIGHT_GLSL` mode for atmosphere, direct and indirect lighting,
material relief and grading. Generated SM3 programs inline the same
source because they compile outside the normal shader include path.

Rebuild the celestial shader set with
`python scripts/shaders/compile_celestial_disc_shaders.py` after editing
the shared glare profile. Its manifest covers the include and entry file.

### Probe uploads and draw reuse

All hosts use `src/gi/probe_texels.h` for the RGB spherical harmonic
planes. The wrapped grids also share `probe_atlas_delta.h` and
`probe_atlas_patch.h`. The worker compares immutable banks. A host may
apply the changed slots only to the matching map, dimensions and upload
serial. It computes blend and activation times on the display clock.

| Host | How the host publishes changes | Draw capture and replay |
| --- | --- | --- |
| x86 and x64 D3D9 proxies, source-linked D3D9 | Update retained managed textures and mark changed rectangles. | Share mesh lookups, captured constant banks and the replay pool. The Windows DXVK command stream can opt into additional instancing. |
| x64 D3D11 | Keep the last uploaded CPU banks for the worker. Use bounded texture boxes or a full layer. | The host consumes the client's D3D11 commands directly. |
| Stock x64 Vulkan layer | Update persistent staging after the prior upload event completes. Preserve the existing image outside each copy. | The client owns the Vulkan draw buffers. |
| Source-linked x64 Vulkan | Pack three colour planes and a validity plane. Reuse an immutable radiance image when the CPU texels match. Keep the two cascade origins and transition bindings. | The engine owns the draw lists and image lifetime. |

D3D9 uses `draw_snapshot.h`, `replay_capture_constants.h` and the
`WorldRenderer` pool for shared capture. The material and normal passes
use `model_normal_palette.h` to select an ordered prefix. GameScene uses
the same register capacity calculation. The optional Windows DXVK mode
requires a compatible stream and `NORTHLIGHT_DXVK_INSTANCING=1`.
D3D11 and Vulkan have no D3D9 packet pool, register bank or stream gate.

### Crowd submission and static depth

The D3D9 proxies, linked renderer, D3D11 add-on and Vulkan layer classify
known depth writes and blending with `NorthlightActorDraw::surface`. This
is one input to each host's draw checks. A blended model can still emit
light. An actor outside the camera view can still cast a visible shadow.
Camera visibility never decides whether to remove a light or a caster.

| Host | Work shared across passes |
| --- | --- |
| D3D9 | The current pose and immutable mesh feed the bounds worker. Streamed submissions group already published commands until a synchronization, query or resource boundary. Linked D3D9Ex keeps direct draws on the owner of the current frame. |
| D3D11 | An original draw supplies one state check. Verified depth programs emit only the alpha information they use. The full shader path handles unknown programs. |
| Vulkan layer | Actor replay resolves the captured direct and indirect records once per pass. The layer builds separate depth and reflection data. Near, far and terrain projections use `loadDepthCasters` and `caster_coverage.h`. The point pass shares the position and UV layout. |
| Linked Vulkan | The engine owns its draw lists. `caster_texture_layout.h` checks the padded position and reference images against the upload budget, including the alpha atlas. |

Depth-only projections keep the original geometry, texture coordinates
and test thresholds. A nearest-sampled mask stores one bit per texel
while the source model is resident. Filtered materials, reflection rays
and probe transport keep their original texture data.

### Bloom

All wide bloom paths share `shaders/wide_bloom.hlsl` and the target sizes
and register layout in `src/core/wide_bloom_layout.h`. The HDR paths extract
linear highlights. The stock Vulkan layer uses the SDR bright transfer and
white ceiling. Both extract highlights before reducing each axis by up to 16.
The reduced texture stores a normalized Gaussian blur. The output shader
reconstructs the halo at each screen pixel with a cubic B-spline, then adds it
to the scene before grading. D3D9, D3D11 and both Vulkan paths
pass the actual reduced dimensions in `c2.zw` only after a successful wide
resolve. Compact bloom, including fallback after an allocation or draw failure,
uses zero dimensions and a single linear sample.

The engine uses a floating-point encoded colour target when the Vulkan
device supports HDR scene headroom. After opaque geometry, the world depth
range bounds the native colour to the D3D9 scene range before Northlight's
lighting passes. The sky and horizon keep their floating-point colour.
Transparent world M2 passes use a shared
UNORM colour layer and the existing scene depth. Vulkan applies the original
blend modes in that layer, tracks transmission in alpha and restores the
underlying HDR contribution in linear light. The presentation pass can also convert
an SDR image to scRGB when the frame has no captured HDR world.

[Client interface](../src/proxy/native_client.h) ·
[wowdecomp integration](../scripts/integrations/wowdecomp/northlight-x64.patch)

## Shader startup

The renderer build compiles authored shader sources into bytecode. The
startup overlay reports device preparation, with a count of the entries
processed and any creation failures. Settings input can remain disabled.

- D3D9 creates the shader objects in the current renderer asset catalog and
  retains them for the extension's renderers. The native runtime and DXVK
  follow the same catalog.
- D3D11 creates the FXC catalog in device-owned batches during startup.
  The catalog is generated from the same CMake declarations that compile the
  shipping shader entry points. The overlay uses the ReShade frame callback.
- The standalone Vulkan layer creates the declared full-screen pipelines on
  startup. Layer-owned graphics pipeline creation uses a driver cache keyed
  by the compiled shader and layer signature, pipeline cache UUID, and driver
  version. Pipelines derived from a stock pipeline use the cache when the
  client provides the compatible layout and state.

Shader object creation does not guarantee that a Direct3D driver has
compiled every state specialization. GPU rendering and asset streaming
continue during gameplay. Driver-specific and client-derived first-use
work must be measured independently of the startup progress indicator.

## Shader and resource navigation

The pipeline map follows M2 sections and ADT terrain through material capture,
model normals, scene depth, world lighting, temporal history and HDR output.
It also traces M2, WMO and ADT caster admission through static and live
directional depth, actor maps and point shadow cubes. The atmosphere routes
cover fog history and volume integration, water distance, native rain and
menu weather, sky composition, particles and the HDR UI boundary.
[Pipeline registry](../scripts/shader_pipeline_map.json)

```powershell
python scripts/audit_shaders.py
python scripts/audit_shaders.py --query WorldCompositeHdr
python scripts/audit_shaders.py --query 'M2 section'
python scripts/audit_shaders.py --query ADT
python scripts/audit_shaders.py --query WMO
python scripts/audit_shaders.py --query ShadowUnion
python scripts/audit_shaders.py --query LocalLightingPcss --replay <validated-shadow-audit-replay>
python scripts/audit_shaders.py --query FogBlur
python scripts/audit_shaders.py --query Water
python scripts/audit_shaders.py --query Weather
python scripts/audit_shaders.py --query Sky
python scripts/audit_shaders.py --query 'fog-only'
python scripts/audit_shaders.py --query '2x MSAA'
```

The audit writes `pipeline.json`, `pipeline.md` and `pipeline.mmd` under its
output directory. `--query` also writes `query.json`. Entry queries start from
that shader's ASM sampler table.
Object queries follow downstream consumers and include admission and fallback.
Mode queries for `AO-only`, `fog-only`, `Menu` and `2x MSAA` show selected
producer routes and their conditions.
The report links C++ selectors, HLSL definitions, manifests, include hashes,
registers, resource lifetimes and test entry points. Each use of a shared
entry has its own bindings and inputs. For example, `ShadowUnion` can read
directional scratch or point face scratch on s0, depending on the pass.

`--replay` adds exported products for the renderer source and payload
identified by the replay. The audit checks the trace join and hashes the
near/far depth, current local light, committed point cube faces, fog and
receiver distance at the selected Presents. The report records missing
observations for products outside the export. The binding and fallback routes
in the map come from C++ and ASM.

`world_effects.hlsl` includes the pass modules and shared colour and haze helpers in declaration order.
Geometry reconstructs view distance and normals. Shadow sampling, directional
and actor lighting, and local lighting each own their helpers. Temporal
history, fog and atmosphere, fog filtering, composition, shadow-caster entry
points and fog entry points live in separate files. The transition and
volume compilers use the same world sources.

`NorthlightDrawCapture::capture` owns the first handoff. The `Device` adapter
provides the render-state predicate and normal and water calls at the draw
boundary. Active buffered indexed
terrain publishes bounds before material work. The other draws visit material,
model normals and world capture in that order, followed by water. `CaptureSource`
retains its declaration for the duration of the draw. A mesh reuse requires the
current declaration, draw range and source version. Normals accept the material
bank only when the requested registers are covered by a matching device write
generation. The range proof borrows rows directly from a same-draw material
bank under the mirror gate. It requires coverage through c33 for rigid programs
or c255 for one-bone programs, and falls back to stamped mirror reads when
coverage or the generation check fails. Queued packets keep their own storage.
For buffered indexed draws, the normal recorder can recover an existing mesh
from the mirror's current shader, declaration and buffer bindings. Tracked
vertex and index revisions must match the stored draw's range. Unknown bindings
and source misses use the ordinary snapshot reader.
On x86 and x64 DXVK with CommandStream, a completed frame with at least 4,096 normal
packets enables the mirrored lookup and raises the material cache allowance to
64 MiB within the shared 96 MiB scene limit. The renderer returns to the regular
path below 3,072 packets. Memory pressure restores the 32 MiB material limit.
Buffered model capture for shadows also borrows its four projection rows from
the material bank under the held mirror gate. The projection check consumes
the rows immediately and falls back to the device getter when the loan is
absent, incomplete or stale.
On a diagnostic frame the verified 12340 command producer carries the original
M2 section's resolved draw range and a digest from independently checked palette
rows. The model-normal recorder compares the range and opaque raster state with
the active draw, then checks the digest against the constants of an accepted
packet. It counts packets with a retained, versioned geometry source separately.
The section identifiers are diagnostic values. The renderer continues to hold
geometry and palette data through the existing packet owners.
[M2 producer](../src/stream/m2_draw_12340.h) · [Normal consumer](../src/proxy/model_normal_renderer.h)
UP draws retain the material guard and the original caller memory contract.
[Draw handoff](../src/proxy/draw_capture_route.h) · [Geometry alias test](../tests/test_capture_handoff.py) · [Normal consumer test](../tests/test_model_normal_consumers.py)

Native overlay coverage and additive emission write auxiliary targets alongside
the game draw. On x86 and x64 DXVK with CommandStream, the device mirror can
retain a coverage attachment after restoring the logical slot to empty. The
next compatible draw reuses that binding. Other draws, target and depth
changes, clears, state blocks and raw access materialize outstanding detaches.
[Coverage planes](../src/proxy/effect_coverage.h) · [Device state](../src/proxy/device_mirror.h)

AutoBump submits adjacent opaque material packets together when their resident
geometry and material state match. The shared palette shader proof keeps each
instance's captured bones and the original packet order. A failed instancing
bind restores the ordinary vertex state before scalar replay resumes.
Set `NORTHLIGHT_MATERIAL_INSTANCE_ROWS=1` to let compatible packets also
carry verified varying vertex constants per instance. `MATERIAL_PALETTE`
reports the additional draws removed in `liftedSaved`.
[Material replay](../src/water/material_palette_replay.inl)

Replay `--capture-work-frame` audits one certified renderer frame. The
draw log joins material, model-normal and world capture work by device,
Reset epoch, frame and renderer draw ordinal. It records the native
draw range, the published geometry fingerprint and per-consumer capture
counters. The snapshot byte count is budget charged, which can include
cache hits. The normal bank counters record float4 requests and handoffs
separately for the range proof and the queued packet. Capture scopes around
the three consumers record VB/IB reads routed through `ReplayCopies::Reader`.
Each event identifies the buffer within the run, the byte range and the path
used by the reader. Direct locks and whole-buffer fills are D3D9 lock attempts.
A successful lock reports its span. A copy view reports the requested span
served by replay-owned CPU memory, including after a fill.
The final frame row proves both export counts. The replay writes
`capture-work.json` and excludes this diagnostic from timing.
[Audit parser](../scripts/northrend_capture_work.py)

The command stream owns VB/IB CPU copies at the replay position. A regular
buffer larger than 64 KiB earns a whole-buffer copy for partial reads after
requests in two recent frames and cumulative requested spans of at least
one quarter of its length. A quiet gap or eviction clears that demand.
Small buffers and full regular-buffer requests qualify immediately. The
separate large-buffer allowance keeps its existing backoff and pressure
checks. [Replay copies](../src/proxy/replay_copies.h)

The optional [emitter group path](../src/proxy/particle_emitter_groups.h)
scopes scratch buffers to one verified 12340 M2 draw pass. The producer
advances the sorted element list in bounded waves. Workers read stable
particle lists and compute camera transforms, tracks, corners, texture
coordinates and bounds into disjoint regions. They never submit commands
or update emitter state. Every wave joins before the client resumes.
The producer rechecks particle IDs and bytes, emitter parameters, keys,
projection, normal and color format before publishing a result in draw
order. A changed input falls back to serial expansion.

The optional [motion queue](../src/proxy/particle_motion_groups.h) covers the
root AnimateST loop on the threaded client path. The owner performs allocation
and emission in order. Only independent single-step sprites with no child
emitters, model particles, inherited velocity update or destruction callback
can defer motion and expiration. A job owns an emitter and its particle, free
and live lists. The queue drains on reuse, capacity and before lighting. The
owner keeps depth queues, burst substeps and all fallback processing.
[Validation and timing](stress-route.md#checking-particle-emitter-groups-on-x86-dxvk)

The optional x86 DXVK [geometry handoff](../src/stream/geometry_handoff.h)
keeps dynamic VB/IB data in the producer's CPU slice. The usual queue
fence protects unretired ranges. After replay, a partial mirror can still
borrow disjoint spans already submitted from that slice. The replay store
mutex protects the link, its covered intervals and each direct read.
Gaps always use the mirror. A pinned read, conflicting rewrite, staged
patch or slice release materializes the outstanding bytes before they
can change. DISCARD and invalidation can drop obsolete spans. No caller
retains a pointer into game memory. The driver receives the original
uploads in order. Complete mirrors retain their existing equality proof.
[Benchmark and verification](stress-route.md#checking-shared-geometry-uploads-on-x86-dxvk)

On the native x86 D3D9 stream, the replay owner can bind the original
vertex and index buffers for a shadow draw. The snapshot retains immutable
CPU data and two lookup keys. Under the device gate the registry rechecks
both identities, ranges, write generations, lock state and backing storage
before retaining the pair. Rotating buffers and unverified layouts use the
existing upload path. The upload cache gives tracked dynamic index ranges
priority within its byte limit. A mapped read is still a fallback.
[Snapshot identity](../src/world/draw_snapshot.h) ·
[Registry](../src/proxy/tracked_buffers.h) ·
[Binding](../src/world/world_replay_upload.inl)

The native x86 producer shares a scoped reader for existing game inputs
with the cooperative Tideglass core. It revalidates page hints at the start
of each capture and reads fresh values on every request. A checked copy handles changes to page
access during a read. Other platforms and older cores keep their existing
input paths. On Windows hosts with unequal L3 caches the stream can set a
soft CPU preference for the larger cache when the process has no custom CPU
selection. Set `NORTHLIGHT_CACHE_PLACEMENT=0` before launch to opt out.
[Input reader](../src/core/client_snapshot_read.h) ·
[CPU preference](../src/stream/stream_cache_placement.h)

For eligible streamed x86 and x64 D3D9 draws the game shader writes normals into an
additional render target during the original depth test. The shader keeps
the game's colour and alpha. Terrain uses its own distance range. A cold
shader pair, unverified state or unavailable target takes the replay path.
[Normal capture](../src/proxy/model_normal_renderer.h) ·
[4K measurements](investigations/native-d3d9-4k-20261214.md)

For ordered D3D9 draws, the capture planner checks the current state
after equipment light observation. Blended draws with depth writes off
can bypass empty capture stages. Opaque skinned draws with a proven
normal-map miss still arm hybrid normals and publish world geometry for
shadows. Both paths preserve the original draw and coverage. Unknown
state, material overlays, water and diagnostic draws retain the general
route. See the [Dalaran comparison](investigations/dalaran-crowd128-20261214.md#native-capture-decisions-for-blended-and-opaque-geometry).

For large D3D9 crowds the early bounds job can also start actor
selection from the joined preparation records. The worker runs the
existing shadow policy on its own history. The render thread publishes
its decisions only if the capture list and camera still match and
preparation required no resynchronization. Settings changes, interrupted
captures and reset discard pending work. The next frame always observes
the last committed history.
[Selection job](../src/replay/crowd_shadow_choice.h) ·
[Policy](../src/shadows/actor_shadow_selection.h)

On x64 DXVK, the producer captures the verified client's camera, view stack,
sky lighting and native shadow state at the existing draw triggers. The replay
owner reads those fields from the matching snapshot, which expires at Present
or Reset. Missing reads use the renderer's ordinary unavailable-input paths.
[Snapshot capture](../src/stream/game_snapshot.h)

World shadow replay packets hold a reference to their vertex float bank.
Packets share the bank after a matching epoch or a certified block comparison.
The prepared worker and held replay packets keep the same bank alive until
their last reference drops. A self-check correction makes a private copy before
writing. Boolean and integer rows stay in each packet. The idle packet pool
charges retained float storage against its byte limit and releases it under
pressure. [Constant capture](../src/replay/replay_capture_constants.h) ·
[Replay owner](../src/world/world_renderer.h)

[Emitter ownership](../src/lights/point_shadow_ownership.h) indexes nonzero
source IDs for D3D9 batches, D3D11 placement and material pairs, and Vulkan
layer materials. Only the owner can omit its own tagged geometry. D3D9 replay
and source-linked Vulkan use the same interval subtraction for triangle or
vertex ranges. Culling and GPU submission stay with the host.

For live models, [native fixture matching](../src/lights/native_fixture_shadow.h)
indexes triangles by minimum local X before testing vertex permutations and
the current rigid transform. Shared immutable meshes have separate caches
for prepared matches and rejected geometry. A rejected mesh retains only
weak identities and layout metadata. A pose failure never becomes a local
geometry rejection. Compare `nativeChecks`, `nativeRejectedHits` and
`nativeMs` on the same view in `POINT_SHELL`.

D3D9 point shadows reuse exact placed-lamp matches across frames. A compact
mesh and shell tag filters lookups. A hit still requires live identities,
the same program, vertex layout, topology, relevant constants and camera
basis. Replacement prefers entries unused for two frames. With ReplayJobs
enabled, groups of six or more uncached world-space meshes for one lamp
can share the replay pool. Each job reads frozen inputs and writes a
distinct geometry slot. The owner joins before matching triangles, updating
the cache and submitting the six ordered face lists. Attached meshes and
memory pressure retain the serial path. In the render profile, compare
POINT_PHASE candidatesMs across modes because the deferred transforms
are timed separately from placedMs.
[Placed lamp matching](../src/world/world_point_lamp_shells.inl)

The [range helper](../src/core/parallel_ranges.h) joins all lanes and
retries only failed ranges on the caller. D3D9 uses its existing replay
pool. D3D11 shares the helper when classifying at least 2,048 static or
transmission placements for a dirty point cube. Its shadow owner lazily
starts up to two CPU workers on machines with at least four logical cores.
Mask destinations are disjoint, and the graphics context stays on the owner.
The Vulkan layer already prepares static casters asynchronously per lamp.
Its upload library uses the same [tag lookup](../src/lights/point_shadow_tags.h)
as D3D9 with a light ID filter and an exact map, source and pose check.

Image parity can use a fixed 60 Hz visual clock tied to the renderer Present
ordinal. The device advances it once per frame. Local light and probe fades,
cloud drift, atmosphere transitions, the directional cascade anchor and
transitions, and HDR adaptation consume it when the parity runner enables it.
Job scheduling, resource
retries and profiling use the process clocks. Parity exports the ordered
local-light inputs and clock evidence for each selected Present.
[Parity clock](../src/core/frame_parity_clock.h) · [Parity runner](northrend-baseline.md#compare-resolved-color-and-depth-at-2-msaa)

`NorthlightContactAO::render` submits contact AO, optional actor preparation
and bilateral blur between scene copy and composition. The Device owns the
saved state, target and shader lifetime, and folded-versus-legacy composition.
Actor preparation borrows the denoised destination until the raw AO draw
unbinds it. Blur reads the raw AO in s0 and s2, then restores scene color in s0.
Folded HDR can use the world's neutral AO texture when contact AO is disabled.
The legacy fallback materializes that neutral clear before sampling the target.
The screen fallback owner supplies the solid AO, white and zero textures, plus
the signed blue-noise tile used by the SDR composite. The shadow reset releases
white with the shadow maps. The screen reset releases the remaining textures.
Missing zero or dither textures use the existing composite fallback.
[Screen fallback resources](../src/world/world_screen_fallbacks.h)
[AO submission](../src/proxy/contact_ao_pass.h) · [AO variants and resources](../scripts/shader_pipeline_map.json)

`NorthlightSceneDepth::copy` owns the RESZ command sequence and its state
restoration for both the scene and rain depth snapshots. The Device unbinds the
rain MRT before the copy and keeps the per-frame `captured` and early-resolve
latches. Scene-copy failures can disable effects. Rain-copy failures discard
only the rain snapshot. Native D3D9 uses a write-disabled point draw before
the trigger. On native x86 and x64 D3D9, a 1× scene with automatic depth
can use an INTZ depth attachment directly. This path handles SDR on drivers
without RESZ and windowed native HDR. At each snapshot boundary the renderer
unbinds the attachment, samples it into R32F and restores it before the game
resumes. A single-sample INTZ texture cannot replace a multisampled depth
surface. The native MSAA path still needs RESZ.
[Depth copy](../src/proxy/scene_depth_resolve.h) · [State and failure checks](../tests/test_saved_state.cpp)

The proxy resolves the private or game root before loading its backend and
external shader bundle. Its logger owns rotation, synchronization, batching
and timing. The Device keeps COM entry points, scene boundaries and Reset.
Draw preparation shares one lazy set of render-state reads across receivers,
early depth resolve and census. Draw submission coordinates capture and native
submission. Frame effects schedule the depth, AO and composition passes and
use the Device's shared effect targets.
[Backend startup](../src/proxy/renderer_backend_windows.h) · [Logger](../src/proxy/renderer_log.h) · [Draw preparation](../src/proxy/device_draw_preparation.inl) · [Draw submission](../src/proxy/device_draw_submission.inl) · [Frame effects](../src/proxy/device_frame_effects.inl)

The device mirror tracks blend states that rule out particle light capture.
For draws that clear this check, the capture router classifies the bound
shaders once per known binding and sends candidates to the draw-local proof.
An invalid mirror, an in-flight state change or an unknown shader binding
allows the original D3D9 state reads. The proof still checks the current draw,
including fixed-function geometry and emissive M2 passes.
When ordinary probes reach the frame budget, a bound texture with a decoded
mip can rule out another probe if none of the sampled textures can contribute
to a world or sky flash. The route falls back to capture for unknown textures
and gives possible flashes their separate budget.
[Mirrored state](../src/proxy/particle_draw_state.h) · [Particle capture](../src/proxy/particle_light_capture.h)

Recognized native sky flash draws can also render into a small emission
target. This route evaluates both native textures and the animated opacity on
the GPU. A completed sample locates the brightest flash and publishes a
transient world-space point light through the existing direct and volume light
passes. Frames without a light sample leave no flash in the probe atlas.
[Native sky flash capture](../src/sky/native_sky_flash.h)

The world publication state owns the worker request IDs, wake-up, cancellation
and published snapshot. The geometry builder prepares immutable BVH and page
data. The GI worker adopts the geometry result, can publish it before solving
probes, and assigns a probe serial to each accepted atlas. The render thread
admits and stages missed GPU pages and material textures under one budget. It
swaps the drawable page table only after staging and commit preparation are
complete. The previous drawable mesh stays available while a replacement is
deferred. The probe atlas has a separate upload and readiness check.
[Publication state](../src/world/world_publication.h) · [Worker pipeline](../src/world/world_build_pipeline.inl) · [Region build](../src/world/world_region_build.inl) · [Mesh staging and commit](../src/world/world_mesh_publication.inl)

`NorthlightWorldActorShadows` owns the per-source depth and tile targets,
shared reduction scratch, visibility target and optional shaders. Geometry
prewarm stages targets through the shared budget. Pressure trim releases the
textures, and a change to actor settings also releases the shaders. The
renderer schedules depth replay with the near cascade, tile generation before
lighting, and the separate actor mask when the shared resolve is unavailable.
The near cascade prepares the projection once and selects each axis's two
extremal corners against the same inset and depth planes. It hands off its
ordered omissions to the actor depth pass. The actor pass publishes the map and
fog coverage after submission succeeds. Use `--legacy-actor-inset` and
`--no-legacy-actor-inset` on the same replay to capture the actor depth map for
both projection paths.
[Actor shadow resources](../src/world/world_actor_shadows.h) · [Actor depth pass](../src/world/world_directional_actor_draw.inl)

The actor map keeps short histories for casters near its inset and for
recently valid bounds. Primitive and snapshot vertex counts determine the
bounded probe windows. Owner identity still controls which caster can reuse
an entry. Replaying the same draw at a different heap address leaves its
probe windows unchanged. [Actor shadow history](../src/shadows/actor_side_hold.h)

`NorthlightWorldDirectionalTargets` owns the four final maps, four static
caches, two depth stencils, shared dynamic scratch and optional near
environment maps. Staged allocation retains completed targets under the
geometry budget. The owner assembles static and dynamic depth and holds the
optional readback used to verify static cache updates. `renderDirectional`
prepares static and live terrain, schedules cascade and actor replays, and
publishes the maps. `NorthlightDirectionalShadow::GpuPass` borrows the depth
buffer, binds and clears the cascade and actor targets, batches terrain draws
and restores the near caster target after assembly of the environment map.
Its cache pass also binds the oversized static target and shared depth, clears
dirty rectangles before enabling scissor, and disables scissor at scope exit.
The coordinator supplies ordered meshes and publishes a cache key after the
draws complete.
`WorldRenderer::render` starts the pass after geometry
upload and atmosphere submission. It consumes the result for point-shadow
budgeting and profiling. The pass joins its terrain, culling and static
workers on early return, and resets unfinished directional transitions.
[Directional resources](../src/world/world_directional_targets.h) · [Directional raster pass](../src/shadows/directional_gpu_pass.h)

`NorthlightWorldShadowPrograms` owns the caster, replay, cache and union
shaders and both world-mesh declarations. Directional, point and flash
passes borrow those programs. Device warmup can create the union shader and
world declaration ahead of screen initialization, which reuses both handles.
The owner selects the cache shader and binds the declaration, vertex stream
and index buffer in that order. Reset releases the programs. A failed
optional cache shader leaves the ordinary depth shader available.
[Shared shadow programs](../src/world/world_shadow_programs.h)

`NorthlightShadowReplay::Pass` tracks the vertex streams, indices, material
and projected constant banks for animated shadow draws. Cascades, actor maps,
flash shadows, point cubes and the replay probe use the same setters and
draw dispatch. The point cube can retain known geometry across faces and
rebinds its material for each face. Palette draws invalidate both banks.
A refused packed index bind retries with the packet's original index buffer.
The callers still choose caster lists, grouping, and publication.
[Replay submission](../src/shadows/shadow_replay_submit.h) · [Recording device test](../tests/test_shadow_replay_submit.py)

The diagnostic replay probe owns its private R32F target, D24S8 depth and
saved device state. The directional pass supplies the recorded packets and
probe mode after sun-near replay and before the shadow union. Failed
allocation or setup ends that probe run. Reset releases its private targets.
[Replay probe pass](../src/world/world_replay_probe_pass.h)

At a recorded World checkpoint with fixed static streaming, the replay stand
can finish pending mesh pages and material textures under one 32 MiB upload
budget. The sealed payload bounds the number of texture creations. A page
upload that cannot fit another complete vertex yields with its cursor intact.
The stand still requires complete publication and resource admission on the
recorded Present. `REPLAY_GEOMETRY_STAGING` records work and remaining cursors.
[Mesh publication](../src/world/world_mesh_publication.inl)

`NorthlightWorldMeshPool` owns the page table and VB/IB resources in the
device scene. It samples current address-space headroom before a driver
allocation, grows only a page claimed by staging, and owns buffer locking,
conversion to the compact caster format, and preload. The coordinator
publishes the complete table after upload. A failed allocation drops partial
COM results and leaves active pages available. On Reset the coordinator
cancels staging, trims idle pages and chooses whether to replay a lost
DEFAULT generation. [Mesh page pool](../src/world/world_mesh_pool.h)

`NorthlightWorldMeshPublication::MaterialUpload` owns an unfinished cutout
texture, its staging reference and the next row. It advances the cursor
after a complete row copy and unlock, releases both references on
cancellation, and transfers the texture after the final upload. The mesh coordinator
accounts for bytes, reuses complete textures and publishes the material
table with the geometry. [Material upload owner](../src/world/world_mesh_material_upload.h)

`NorthlightWorldProbeAtlas` owns the managed GI textures and their upload
mirrors. The geometry coordinator grants an allocation budget and publishes a
serial only after all required uploads succeed. Reset retains compatible
managed textures. The owner validates the dimensions, format and pool before
reusing a retained texture, and uploads again when history is reset. OOM defers
admission. A device that refuses the optional previous coefficients can still
use current GI. [GI atlas owner](../src/world/world_probe_atlas.h)

The local visibility mirror keeps immutable near and coarse probe references
in GPU slot order. Radiance-only updates skip the visibility lock and mixed
updates touch only the affected tiles. [Probe visibility upload](../src/gi/probe_texture_upload.h)

The two coefficient mirrors retain the current RGB and previous blend
coefficients by slot. Publication reuses their GPU textures when the packed
coefficients match. The moment and activation uploads still publish their own
state. A failed texture upload leaves its mirror dirty for retry. A recreated
texture or a mirror reset requires a fresh upload. [Coefficient mirror](../src/gi/probe_blend.h)

The CPU atmosphere pass prepares the selected light list, fog bounds and
spell transmittance from the frame's frozen world inputs. The coordinator joins
the worker before publishing shader constants. SpellFog selects the imported
or regional integration once per ray and computes profiles only when the
current frame has a spell consumer. Lamp extinction and the sky veil use the
same prepared medium.
[CPU atmosphere pass](../src/world/world_atmosphere_frame.inl)

The replay buffer owner holds four vertex rings and one index ring. Their
capacity drives admission and their spans borrow the frame's shared EVENT
fence. After residency admission, a fully resident frame skips bulk layout
and binding. A mixed frame lays out nonresident packets in draw order and
passes that list to the owner for copies and binding publication. Publication
starts after every copy succeeds. Pressure and admission retries rebuild the
list from the packets they will actually draw.
[Replay upload](../src/world/world_replay_upload.inl) · [Buffer owner](../src/world/world_replay_buffers.h)

The static-cache cost estimate and redraw share the ordered batch indices
prepared at mesh publication. The estimate runs on the render thread or its
plan worker while the committed mesh and fixed terrain set are immutable. The
redraw clips those batches against the cascade and dirty rects in draw order.
If the current generation has no index, both paths apply the original filter
to the committed batches.
[Batch selection](../src/shadows/directional_cache_mesh.h) · [Redraw planning](../src/world/world_directional_cache_plan.inl) · [Cache submission](../src/world/world_directional_cache_draw.inl)

After the normals pass, the coordinator builds actor tiles and chooses the
shared resolve or the separate actor mask. `NorthlightWorldDirectionalVisibility`
owns the half-resolution target, paired filter and lighting shaders, allocation
retry, and the visibility draws for each source and shadow epoch. It binds the
shared actor inputs and restores the samplers borrowed by transitions. If the shared
draw fails, the coordinator rebuilds the separate actor mask before lighting.
Lighting selects its shader from the resolve result, and fog can reuse the tiles.
[Visibility owner](../src/world/world_directional_visibility.h) · [Pass order](../src/world/world_soft_shadows.inl)

`NorthlightWorldShadowTransition` owns the previous static crop, current
dynamic targets, and the shader variants for both lighting epochs and fog.
The coordinator chooses when to preserve a cache and supplies its crop
offset, source matrices, and memory admission. The owner records the crop
only after draw and state restoration succeed. Reset and pressure release
the optional targets. Allocation failure cancels active fades and leaves
the ordinary cascade schedule available.
[Transition owner](../src/world/world_shadow_transition.h) · [GPU crop and Reset test](../tests/test_shadow_history_state_gpu.py)

`NorthlightWorldNormalsPass` owns the half-resolution normal target and
shader variants. The coordinator passes the pending distance surface from
lighting history when removal smoothing needs it. After visibility resolve,
`NorthlightWorldScreenLighting` writes raw directional light and the baseline,
adds GI, and fills the optional prelit daylight target. It owns the targets and
the directional and GI shader variants. It binds the shared frame constants,
textures and sampler states before the screen passes. It restores the probe
and fog bindings before temporal resolve and leaves the baseline bound for
subsequent readers.
[Screen-space normals](../src/world/world_normals_pass.h) · [Screen-space lighting](../src/world/world_screen_lighting.h)

`NorthlightWorldLightHistory` allocates and publishes paired half-resolution
lighting and distance images. `WorldNormals` writes distance on RT1 when
directional removal needs it early. Otherwise `TemporalLight` writes it on
RT1 in the lighting path, or `WorldDistance` writes it on RT0 in the fog-only
path. A successful resolve advances the pair together. Reprojection requires a
compatible lighting mode, map and camera. Fog reads the previous distance and
can borrow the old light image after temporal resolve finishes. The raw
lighting target becomes the local-light target.

`NorthlightWorldLocalLighting` owns the lamp shader variants and the
profiling split target. It draws direct lamp batches into the raw light
target after temporal resolve. After atmospheric history and blur, it
borrows the previous light slot as an accumulator and caps the summed
glow once. Both passes receive the frame's light selection and precomputed
screen rectangles. The lamp owner applies the scissor and records sampled
viewport and rectangle state at submission. Its scissor state also accounts
for skipped and clipped point corrections. The coordinator schedules point and flash draws. The local
surface pass binds the recycled target and restores the shared world constants
and texture bindings before fog.
[Lamp pass owner](../src/world/world_local_lighting.h) · [Frame scheduling](../src/world/world_local_lighting.inl)

The lamp, flash, actor visibility, directional visibility and shadow merge
passes submit their screen draws directly. Each pass sets the viewport at
submission using the shared D3D9 screen triangle. The coordinator supplies
the frame's selected resources and retains pass order.
[Screen draw](../src/core/screen_quad.h)

`NorthlightWorldPointLighting` owns the hard and PCSS shaders and the
screen-space correction for each published shadow cube. The frame prepares
the per-light constants and supplies the view and capture observer. The pass
binds the cube and screen inputs, clips the projected light sphere, and disables
scissor after the draw. Successive corrections may share their screen-input
bindings. A failed PCSS allocation is held until Reset and uses hard shadows.
[Point correction](../src/world/world_point_lighting.h)

The correction shader checks range before looking up water. It tests the
geometric normal against the cube origin before decoding material detail
unless the pass also computes a reflection or uses resolved visibility.
Each PCF footprint snaps the major axis once. Interior taps already land
at texel centers, while taps beyond the face still select the neighboring
face and share corner weights. The PCSS blocker search retains all 16
samples and evaluates the penumbra contribution only for blockers.
[Local shadow filter](../shaders/point_shadow_filter.hlsli)

`NorthlightPointShadow::MixedFaceCache` owns up to 64 R32F images for the
proven rigid opaque contribution of mixed cube faces. Its proof compares
source geometry, readable pose rows, projection and the static base.
`FacePass` copies a hit and blends the remaining draw into the cube face
on the static-base route that already uses MIN blending.
Allocation or bake failure leaves the finished cube face available.
A refused copy refreshes the face with all current casters. Reset and
memory trimming release the cached images.
[Mixed point faces](../src/shadows/point_mixed_face_cache.h) · [GPU checks](../tests/test_point_palette_gpu.py)
[Lighting history owner](../src/world/world_light_history.h) · [GPU temporal oracle](../tests/test_world_temporal_merge_gpu.py)

`NorthlightWorldFlashShadows` owns both cascades for each active flash, the
correction shader, and retries after partial allocation. It borrows the
directional depth surface and caster programs. Its cascade commands bind
world materials and mesh pages, submit live terrain, and bind the pixel
shader for actor replay. `WorldRenderer` selects caster ranges and requests
current-pose bounds after resources are ready.
Local lighting consumes a pair only after both cascades finish. Geometry
trim and Reset release the owned resources.
[Flash pass owner](../src/world/world_flash_shadows.h) · [Flash GPU oracle](../tests/test_flash_shadow_gpu.py)

`NorthlightWorldFogField` uploads the published regional field to a managed
density texture and derives a second texture of height bounds. The atmospheric
pass receives density on s13 and height bounds on s12 in that order. If height
bounds are unavailable, the raymarch uses the density texture alone. Required
texture memory failures release both textures and defer retry for one second.
Reset releases the textures and the uploaded field reference. The coordinator
chooses the publication and invalidates moon-floor inputs when it changes.
[Field owner](../src/world/world_fog_field.h) · [Recording device test](../tests/test_world_fog_field.py)

`NorthlightFogScreen` owns the raw, scratch and history images at half
resolution. Lighting borrows scratch for removal smoothing before fog.
Directional shadows admit that shader and scratch image. Fog can create
the same scratch image independently. Both reuse the allocation until
the screen resources reset. A fresh lighting-only frame uses raw light
for temporal resolve and can run without either smoothing resource.
The screen pass rotates the history texture and its surface together after
a successful resolve, then filters into the current fog image.
`renderAtmosphericFog` admits both sources before writing the volume atlas,
reuses an eligible settled atlas, or raymarches directly when admission fails.
`NorthlightAtmosphereCommands` submits the source bindings and cloud draw and
restores the borrowed lighting state after the base medium and clouds. The
coordinator resolves screen history where needed, adds lamp fog after blur,
and returns the current image and history flags to composition and diagnostics.
[Screen fog owner](../src/world/world_fog_screen.h) · [Atmospheric commands](../src/world/world_atmosphere_commands.h) · [Atmospheric scheduling](../src/world/world_atmospheric_fog.inl)

`NorthlightRegionalFogGpu` owns the base, actor and ambient fog and cloud
shader variants and the managed cloud-noise volume. Optional actor shaders
publish as a pair. Reset releases the shaders and texture and clears optional
shader refusals. The noise backoff and format refusal remain in effect across
screen resource resets. The coordinator still selects the regional field and
checks available address space before admitting the noise upload.
[Regional fog GPU resources](../src/world/world_regional_fog_gpu.h)

The frame shader bank prepares the shared pixel constants, including the
previous view, measured fog hold and horizon haze. The render coordinator
finalizes cloud availability before starting spell-fog work, publishes
c0–c67 once alongside the base texture bindings, and passes the same rows
to the lighting and fog stages for their partial restores.
[Frame shader bank](../src/world/world_frame_constants.inl)

Reset, resize and screen allocation rollback enter through
`WorldRenderer::releaseGPU`. The coordinator drains workers and orders
release. Screen lighting, normals, local lighting, fog and shadow modules
release their own GPU objects. Geometry pressure uses the narrower target
release path and preserves the active screen images. Full device reset
also releases the shadow programs and clears history.
[Reset coordinator](../src/world/world_renderer.h) · [Geometry targets](../src/world/world_geometry_resources.inl)

The scene targets, screen passes and composite scratch allocate render
textures through `NorthlightWorldRenderTarget`. A texture and its level-zero
surface publish together. A failed call releases both temporary references.
Prewarm and memory admission still govern each request before creation.
[Render target allocation](../src/world/world_render_target.h)

The shadow module sets the initial MRT and depth state. The compositor
sets the shared screen quad state. Screen lighting sets additive blending,
admits the optional prelit target and binds the receiver constants.
Lighting history submits its smoothing, temporal and distance quads.
Screen lighting binds the neutral baseline and AO input after distance-only
resolve. It binds the celestial maps and constants used by both lighting
and fog. The atmospheric pass binds the current source's actor maps within
that sequence. The
composite returns its borrowed regional-fog sampler after success or a
draw failure. An active caller snapshot covers game-state restoration
only for its own device. Standalone world and weather calls capture their
own state when the supplied snapshot has already restored.
[Saved state](../src/proxy/saved_state.h) · [Composite bindings](../src/world/world_composite.h)

`NorthlightWorldComposite` owns the composite shaders, the full-size color
scratch and the scene copy when the caller supplies no folded scene. It consumes
the frame stencil masks and restores the temporary sampler bindings used by
the world and material draws. It also clears the diagnostic target when
geometry or the shadow pass is unavailable. `WorldRenderer` supplies the resolved fog
and lighting textures and owns the enclosing device state. Changes to the
scratch allocation invalidate that owner's cached state blocks.
[World composite owner](../src/world/world_composite.h)

With native D3D9 or DXVK on x86 or x64, a separate SDR material draw and a full-size
single-sample room stencil, the main world draw can skip the pixels that
the material draw will reject. The same stencil stays bound across both
targets. Room and self-lit shaders write directly to the destination.
The material shader reads the corresponding intermediate texel with point
sampling so that no neighboring masked color leaks into an edge. Lighting
captures keep the full intermediate image.

On dry SDR frames with fog and local lighting, the room shader can read
the four neighboring view distances from this frame's half-resolution R32F
grid on s15. Receiver depth and the color guide stay at full resolution.
HDR, water masks, diagnostic captures, missing inputs and shader or texture
setup failures keep the regular room shader. The GPU profile reports
`roomDistance=1` when the room draw uses the grid.

The Vulkan layer also uses the [distance selection helper](../src/world/composite_distance.h).
It binds the current light history distance to the main and marked-room
composites. The room SPIR-V variant keeps the local light gate and skips
fog reads because the layer draws fog separately. D3D11 and the source-linked
client have different lighting pipelines and use no D3D9 sampler slots.

For native-versus-Northlight work ownership, current pass dependencies and
measured optimization priorities, see the [2026-11-14 pipeline audit](pipeline-audit-20261114.md).
For the next gameplay log, zero-weight lighting-filter optimization and separate
HDR stage timings, see the [2026-11-15 follow-up](pipeline-20261115.md).
For local-light shadow costs and exact reuse of unchanged cube preparation, see
the [2026-11-17 investigation](local-light-performance-20261117.md).

Directional world and character shadows share a visibility resolve. The fine
character map covers 24 yards at 1024² and the near world cascade covers 96
yards at 1024². Directional maps take priority in the screen's shadow refresh
budget. `ShadowRefreshCpuMs` measures elapsed CPU submission time for cascades
and lamp cubes together. Once spent, a stationary lamp can carry a complete
animated cube across one due refresh if its map, projection, static content,
mesh and live terrain still match. A cube older than its refresh period plus
33 ms must update. Required work may exceed the target. `SHADOW_REFRESH` logs
directional submission time and the number of cubes held on sampled frames.

The static directional cache batches consecutive index ranges within a mesh
page. The pixel shader, alpha coverage and scissor govern when a draw closes.
The dynamic directional terrain pass uses the same range checks for cached
chunks left out of the live terrain draw. It keeps the current material
binding across consecutive ranges with that material and flushes before the
live terrain submission.
Directional and character map replays collect casters after per-map selection.
The submission loop combines adjacent triangle-list ranges with identical
state and shares native alpha targets across compatible draws. Opaque
single-influence casters with the same geometry share the point-shadow palette
submission. A caster can cross an intervening draw only when their padded
raster footprints are disjoint. Alpha casters and unknown bounds keep their
original order. Projection and fog bounds remain per map.

`NorthlightShadowPalettePass` owns the shader, vertex declaration, instance
buffer and allocation retry shared by point, directional and actor shadows.
The map passes select compatible packets and account for their own work.
The palette pass binds the instance data, submits the draws and restores both
stream frequencies. Geometry-only release keeps the shader and declaration
and drops the instance buffer. Full device release drops all three resources.
[Shadow palette pass](../src/shadows/shadow_palette_pass.h)

`ReplayAlpha` owns the native-format scratch surfaces and their allocation
retry. A frame begins a new refusal scope. Reset clears the pool and retry
state, while a memory trim frees the surfaces and retains the current retry.
The frame coordinator withholds incomplete directional maps and invalidates
lighting and fog histories when fallback changes.
[Replay alpha owner](../src/shadows/shadow_alpha_replay.h)

Lamp cube faces use the same page-range and device primitive-limit checks.
`NorthlightWorldPointTargets` owns the active cubes, retained static faces,
shared R32F scratch, D24S8 depth, neutral texture and caster shader pair.
Warmup and frame rendering reuse the shader pair, including across Reset.
Full device release drops both shader handles. The owner reports the
attachments to the GPU memory inventory. `WorldRenderer` schedules updates, submits the selected casters and
publishes a complete cube. `NorthlightPointShadow::FacePass` borrows the targets
for a single submission and owns their binding order, clears, material state,
min blending and explicit depth union. An unfinished paired render target is
detached when the pass exits.
[Point target owner](../src/world/world_point_targets.h) · [Face pass](../src/shadows/point_shadow_face_pass.h)

The face pass submits the ordered static and cached-terrain ranges. It owns
the alpha-mask sampler changes and material bindings for those ranges.
For live terrain it binds the compact geometry, marks the index-ring slice
as used before the first draw, and restores the static declaration after
the final draw. The coordinator supplies the candidate lists and page
bindings, updates the counters and publishes the completed face.

`NorthlightLiveTerrainIndices` owns the dynamic INDEX32 buffer and the current
slice base. It writes the complete and directional index lists under one lock
and publishes the base after Unlock. Directional, flash and point passes use
that slice and touch the shared EVENT before drawing. Reset releases the ring
and buffer. Growth refusal leaves the cached terrain available.
[Terrain index owner](../src/world/live_terrain_indices.h)

The optional device-initialization warmup uses borrowed point targets and
shaders to submit the opaque, cutout and union pipelines. The warmup restores
the original attachments, viewport and all shader constant banks before its
one EVENT submission kick. The frame pass publishes later cube contents.
[Point pipeline warmup](../src/world/point_pipeline_warmup.h)

On a static face rebuild, a second R32F render target can receive the same
depth as the working cube. The cache detaches before dynamic casters draw.
The working face keeps its colour and resets its depth buffer. On devices
without a compatible second target, the existing cache copy and union paths
remain available. The workload record counts successful paired face writes.

For dynamic lamp shadows, `point_shadow_clip.h` classifies world-space caster
bounds against the six cube faces. Sparse planes use precomputed support
corners. Cases close to a clip boundary use the full floating-point margin.
`point_replay_casters.h` prepares the current frame's ordered caster bounds and
optional group bounds after the pose worker joins. Each lamp reuses those boxes
with its own sphere and face matrices. Unknown bounds keep their original
fail-open behaviour and the face lists retain the chosen draw order.
D3D9, D3D11, the Vulkan layer and the source-linked Vulkan caster blocks
all use the same compact plane data. The six common sparse tests share a
contiguous array. Prepared bounds store the low and high corners in the
order those tests read, while dense projections, near-boundary boxes and
overflow cases retain the full per-plane checks.

The experimental `NORTHLIGHT_POINT_BOUNDS_OPERATIONS=1` applies the existing
crowd operation allowance when the same map had at least one selected lamp.
The renderer keeps the existing time and cold-source budgets.

Each point cube omits its source's tagged luminous surface from static mesh
submission. A live copy must match those world triangles, or match a native
fixture catalog and put its authored anchor at the observed source with one
rigid transform. The other triangles still cast. An excluded static range
blocks index-gap coalescing. Filtered packets always draw their current
triangle ranges. They cannot enter the opaque subset of a mixed face.

`PointShadowAdaptiveRefresh=1` alternates due updates for lamps whose projected
influence covers at most a quarter of the viewport. It keeps the complete
previous cubemap for one extra update while the map, committed geometry and
live terrain are current. Stationary lamps require a cube under 200 ms old.
For small movements of the same native emitter at a fixed range, the usual
age limit is 66–100 ms, depending on the refresh interval. When at least 256
caster packets are active and the shadow CPU budget is exhausted, a visible
moving emitter can use the alternate slot even if it covers more than a quarter
of the viewport. Its previous complete cube must be younger than 150 ms at the
refresh decision. The hold keeps the previous cube origin for sampling. The
option uses the whole-cube path and is disabled by default.
`world_point_replays.inl` owns point-caster ordering, palette instancing and
indexed draw coalescing. Compatible ranges from different capture groups can
share a draw after comparing the captured pose. Within a run of identical
opaque instanced geometry, equal consecutive bone palettes draw once. Logical
packet counts still drive the partial-face scheduler. `POINT workload` reports
the two reductions in `crossGroupMerged` and `duplicateInstances`.

Adjacent rigid opaque triangle ranges can also share a draw when their captured
banks agree on every float register read by the patched vertex shader. Shader
registration records those reads from the bytecode sent to the device. Cube
projection supplies c2–c5 independently. The draw path still requires a single
geometry and shader binding and preserves the original triangle order. The
stand reports these merges in `POINT_EFFECTIVE_POSE`. Use
`--point-effective-pose` and `--no-point-effective-pose` for the paired replay.
[Point rigid pose rows](../src/shadows/point_rigid_pose_rows.h)

The x86 and x64 D3D9 proxies reuse stationary point-shadow work by default
on both native D3D9 and DXVK. The [admission policy](../src/lights/point_shadow_reuse.h)
limits work before the proxy checks individual faces.
The proxy bypasses reuse when the camera or light moves, memory is under pressure,
or the frame has at least 256 replay packets. Both projections, the light
and its inner exclusion radius, the static image, the ordered immutable
caster ranges and every float register read by the patched rigid shader
must match. Cube replacement, release and failed draws invalidate the token.

An unchanged opaque face can stay in its cube. A mixed face with a static
base and MIN blending can cache the rigid opaque casters with that base.
The remaining casters still draw on every scheduled refresh. The proxy
builds at most one extra image per frame. Up to 64 mixed images share a
16 MiB limit across lights. The pressure trim releases images and proofs.
`POINT_OPAQUE_REUSE` and `POINT_MIXED_BAKE` report the saved work.
Set `NORTHLIGHT_POINT_OPAQUE_REUSE` or `NORTHLIGHT_POINT_MIXED_REUSE` to
`0` to disable either path or `1` to enable it.
The replay equivalents are `NORTHLIGHT_RETRACE_POINT_OPAQUE_REUSE` and
`NORTHLIGHT_RETRACE_POINT_MIXED_SUBSET`.
[Completed-face proof](../src/shadows/point_opaque_face_cache.h)
· [Mixed faces](../src/shadows/point_mixed_face_cache.h)

D3D9, the stock Vulkan layer and D3D11 share the
[point filter](../shaders/point_shadow_filter.hlsli). Each host supplies its
depth lookup. Interior PCF taps reuse the face axis and only border taps
select a neighboring face. D3D9 and Vulkan share receiver constants and
room stencil references. D3D11 reserves matching static cubes before
allocating misses, so changing the order of lights alone costs no redraws.
A change to the light, geometry or transmission revision still triggers
the ordinary update budget. Posed casters keep their own bindings.

Adjacent opaque casters with the same captured pose, vertex streams and
coverage can share a draw across disjoint index ranges. Point, directional
and character maps can pack up to four ranges in packet order. A batch must
cross at least one gap and leaves overlaps and any following contiguous run
to the ordinary draw path. All three passes share the index-buffer cache and
its upload budget.
Each submission checks the current vertex page and pose. Entries expire
with their mesh owners and clear under memory pressure or on device release.
`POINT_INDEX_PAIRS` reports pair submissions and combined cache usage for
the point pass. `POINT_INDEX_BATCHES` reports point batches of three or four
ranges. `WORLD directional index pairs` reports pair and batch submissions,
packet counts and uploads for the directional passes.

Point replay submission lives in `world_point_replays.inl`. Within one cube,
successive actor-only faces can reuse vertex bindings. Each face starts with
its own projection, vertex constant bank and material tracking. Static or
terrain binds, palette instancing and the union quad invalidate the retained
bindings.

`world_shadow_bounds.inl` schedules the common current-pose bounds job for
directional, point and flash shadows. The first consumer joins it.

On streamed D3D9 and linked D3D9Ex, a previous selection of at least 1,024 packets can
predict the last capture. The renderer joins actor preparation and starts
bounds work with the current meshes, poses and inverse view. Selection
continues on the render thread. Only the previous count and player priority
bits pass between frames. The frame number, inverse view, packet count,
removals and player priority must agree before the job can be used. On
a mismatch the renderer cancels the job and gathers the selected list
again. Removed packets stay alive through cancellation. A missed prediction
pauses early scheduling for eight selections. Memory pressure disables
early submission.

The committed-mesh path in `world_point_mesh.inl` owns per-light terrain masks
and uses the same validated mesh boxes for every cube in a mesh generation.
The optional CPU box cache is capped at 2 MiB. Oversized meshes and failed
allocations use the raw bounds, with the same masks and submission order.

`point_cube_cache.h` owns cube and static-face allocation lifetimes, including
partial creation retries, static-face retention and GPU teardown. The render
pass supplies the current map, selected lights and spare capacity. Its budget
and retry policy remain at the call site.

For geometry capture reuse, pose certificates and range-bank transfer, see
the [capture acceleration investigation](capture-acceleration-20261117.md).
For the current cost of M2 capture and the data the installed game has before
D3D9 submission, see the [native M2 capture investigation](native-m2-capture-20261118.md).

On sampled frames in build 12340, the game's command producer checks WMO
group membership, prepared ranges and group-local bounds, and ADT prepared
ranges and source chunk bounds. The producer reads these records synchronously
from the verified game caller. The shader identity and the caller must agree
on the object class. The audit compares native Gx pool offsets with the
D3D9 arguments before accepting a record. For ADT it recomputes terrain
height extrema from MCVT, then sends an owned box on the same draw command.
Terrain capture checks that box against the exact submitted geometry after
validating the camera basis. The exact D3D9 snapshot remains the geometry
source for the shadow and material passes. [World batch decoder](../src/stream/world_batch_12340.h)

Buffered terrain capture validates its view and projection directly against
the current camera rows when the device mirror knows them under the draw
gate. Missing rows use the original getter. ModelNormals copies known rows
into its existing owned packet bank and retains the independent reread for
its epoch self-check. No borrowed pointer outlives the draw.

For skinned material range checks, `material_skin_bounds.h` owns the envelope and
last world and view bounds of each immutable mesh section. It can reuse both
bounds when the section's active bone rows, camera basis and floating-point mode
match. `material_view_bounds.h` owns camera validation, projection and depth limits.
The capture coordinator shares the resulting bounds with downstream consumers and
reports section-local reuse and evaluations in `MATERIAL_LOCAL_POSE`.

Independent sky/fog controls, the AO-only HDR specialization and current native
precipitation ownership are documented in
[celestial controls and weather ownership](celestial-controls-20261114.md).
Late solar glare and the diffuse veil scale with the visible fraction of
the sun. All hosts use the same 16 paired disc samples and raw depth test
from `celestial_halo_visibility.h` and `celestial_glare_profile.hlsli`.
D3D9 and both Vulkan hosts measure coverage once per frame in a single
texel. D3D11 projects the samples from the captured native billboard in
the glare vertex shader. No host reads visibility back or carries light
from a previous frame. The disc itself still uses per-pixel occlusion.

The celestial renderer owns the terrain-mask target, shaders and Reset.
The terrain pass culls and submits indexed ranges. World supplies the committed
mesh generation and binds each page through the shared page store. A current
terrain list merges contiguous ranges on the same page. A stale list draws the
accepted batches in their original order.
[Terrain-mask submission](../src/sky/celestial_terrain_pass.h)

The command producer and renderer share `NorthlightWorldDrawDomain::mainWorldDraw`
when admitting a rigid shader as the first world draw. Coordinate proof alone also
accepts client sky and shadow-map programs. The World snapshot therefore requires
known depth-test state and the client main-world viewport band (0..0.94); sky,
horizon, auxiliary and depth-off draws cannot consume its once-per-frame trigger.
Missing cached state after a target/state-block change is recovered through the
ordered device Get path; a failed read cannot grant world admission.
The renderer repeats this admission before reading WMO camera context, alongside
its full-viewport and projection checks. Camera matrix validation remains strict.

Full-screen menu models have a separate scene domain: a proven lit model shader,
perspective projection, depth test, 0..1 viewport and actual backbuffer. The audited
native lighting hook publishes the UI backdrop identity; the producer validates
its loaded model, scene generation and inverse camera pair. The current Gx view
must be identity during M2 drawing: native M2 Update stores the scene camera at
`scene+0x84/+0xc4`, then M2 Render temporarily replaces the device view because
the model vertices/bones already carry the camera transform. The hook verifies
both native code paths; scene and device matrices must not be compared for equality.
The Menu trigger owns camera matrices and local lights in the queued snapshot
(archive version 5), independently of the World trigger and CWorld globals.
Offscreen ModelFFX glow passes and partial UI previews are excluded.

An admitted menu runs the material, GI, directional/local shadow, AO, bloom and HDR
passes before the UI. Current model replays provide GPU casters; bounded posed
geometry supplies the CPU BVH for probes and weather shelter. No terrain or WMO
cache is loaded for a menu identity, and menu shadows do not acquire the native
world shadow provider. Native backdrop ambient/direct light remains the baseline;
its measured key-light direction and energy also drive menu shadows and GI.
The decorative celestial orbit cannot rotate that authored lighting rig.
Backdrop-specific atmosphere profiles supply sky, fog, celestial bodies and weather
without inheriting the last map's clock, underwater state or weather. Menu sky
fill runs before native scene draws, using live per-sample depth. Late backdrop
artwork without depth writes remains intact. HDR menu fill writes absolute linear
colour rather than subtracting a resolved scene at MSAA edges. World precipitation
remains native.
Changing the backdrop or returning to the world clears scene-dependent captures,
probes, lighting and atmosphere history. Main-world admission stays at 0..0.94.

Native point sources retain their original position for draw-slot ownership.
Optional eight-light compatibility retains public shader identity and uses
scoped private variants. Proven no-extra-light draws keep the original shader;
resource caches are bounded independently of source capability metadata.
See [native light performance](native-light-performance.md) for image-checked
A/B measurements, cache ownership and remaining costs.
An independently resolved emitter position feeds direct light, fog and point
shadows. Per-installation NLF1 v4 profiles are computed from actual fixture
geometry and emission evidence without writing MPQs; unsupported profiles retain
the original point. See [point-light-resolution.md](point-light-resolution.md)
for placement bounds, cache compatibility and acceptance requirements.

## Repository map

| Path | Responsibility |
|---|---|
| `src/proxy/` | D3D9 adapters, mirrored state, native draw admission and capture orchestration |
| `src/stream/` | Ordered command transport, replay thread and real completion/query semantics |
| `src/core/`, `src/settings/` | Frame requirements, budgets, profiling and settings policy |
| `src/replay/` | Immutable source snapshots, geometry identity, residency and lifetime |
| `src/world/` | World context, consumer planning, resource ownership and owned pass execution |
| `src/shadows/`, `src/lights/` | Directional/local shadow selection, maps, light identity and scheduling |
| `src/gi/` | CPU acceleration, probe work and immutable publication |
| `src/sky/`, `src/water/` | Sky, weather, fog and water producers/consumers |
| `src/overlay/` | Shared Index navigation (`settings_index.h`), labels, groups and search (`settings_index_catalog.h`), and public ImGui widgets (`settings_index_ui.h`). The proxies, Vulkan layer and source-linked client use `settings_panel.cpp` for preview and commit. The ReShade adapter in `src/d3d11/d3d11_settings.h` selects supported controls and owns D3D11 reloads. |
| `src/generated/`, `src/gamedata/` | Generated headers and derived tables; retain their producer/freshness checks |
| `src/imgui/` | Vendored UI dependency |
| `shaders/` | Shader sources/manifests; bytecode and assembly in `compiled/` |
| `scripts/` | Development commands; shader tools in `shaders/`, tuning tools in `dev_tuning/` |
| `renderer/` | Installer, client-data pipeline, package payloads and release packaging |
| `tests/` | Python drivers and native fixtures; shared shims in `support/`, frozen inputs in `fixtures/` |
| `docs/` | Current architecture, plans, investigation outcomes and development instructions |
| `.github/workflows/` | Automated source-contract checks |
| configured output root | Private build/test artifacts, separated by run; never source inputs |

Root Python modules are existing installer entry points/imports and
`northlight_paths.py`. New development commands belong in `scripts/`.
`check_layout.py` rejects stray root source files, including ignored copies.
Source basenames form the existing include namespace and must stay unique.

## Runtime contracts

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
Posed M2 receivers with a proven room override use the baked receiver path when
the native ambient and directional terms carry the same room tint. This lets
probe occlusion affect both terms, with removal capped at 80% of the native
room light so materials remain legible where probes measure very little bounce.
Different-coloured terms limit probe occlusion to the native ambient share.
The original draw marks that share using the existing stencil bits, rounded
down to one quarter, one third or two thirds across RGB. Rigid M2 doodads and
the WMO around them preserve their baked room light. The diffuse room term in
the probes adds indirect light without representing the full baked room bank.
[Inn props](inn-rigid-m2-room-fill-20261127.md)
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

## Evidence for a change

World shader admission is shared between command recording and renderer
registration (`shader_tags.h`, `world_shader_contract.h`). An exact known
identity or a complete rigid WMO coordinate proof grants the world camera and
geometry path. The proof follows position input through c31..33 model-view and
c2..5 projection to the final clip output, rejecting later position rewrites,
relative addressing and control flow. Material instruction changes alone must
not remove world admission. Fog, native point-bank layout, RGB-only ownership,
pixel alpha and the current main-target/projection checks remain independent.
Dynamic coordinate admission does not grant c10..12 lighting fallback or a
material replacement. Unknown capabilities retain native rendering.

The producer must run the same proof before the first draw snapshot; accepting
a program only on the replay thread is too late to record its current camera
and native light scene. Admission is computed at shader creation, not per draw.

| Boundary changed | Required checks |
|---|---|
| Frame demand/resource ownership | `architecture` suite; isolated AO/fog/GI/shadow/material combinations |
| Draw/capture orchestration | Four-adapter oracle, draw gates, capture handoff and terrain bounds |
| Shader/pass/state behavior | `gpu` suite plus the affected shader-specific oracle and freshness gate |
| Installer/public Python paths | `packaging` suite and verification of the actual produced archives |
| Harness, layout or selection | `source` suite, including intentional failure controls |

Run the affected tests as well as the named contracts. Named suites are focused
gates, not the full test inventory. Commands and report semantics are in
[development.md](development.md#validation-harness).

A passing report belongs to its recorded source tree. Changed inputs or HEAD
invalidate it. An INCOMPLETE run does not establish missing coverage. Use
`--strict` for acceptance and keep the generated JSON with the reviewed change.

## Remaining architectural work

The imported atmosphere now uses a D3D9 slice atlas for medium/light injection,
3D temporal history, parallel column integration and depth resolve. Its ownership,
cache invalidation and raymarch fallback are documented in [Volumetric fog](fog-volume.md).

The common consumer plan and capture entry are implemented foundations. Complete
full capture-inclusive CPU/GPU budgeting, compact
hot/cold packet storage, further normal replay elimination and measured queue/wait
improvements remain separate work. `WorldRenderer` coordinates pass order,
capture admission and publication across the GPU owners.

The GPU controller includes deferred captures/effects, while in-scene capture
remains outside that interval. The CPU controller does not cover all distributed
draw-hook work. These controllers do not prove a total Northlight budget.
Component tests and worker timings cannot establish game FPS or a 2–3 ms total.
That claim needs matched live routes with identical quality, output and current poses.
