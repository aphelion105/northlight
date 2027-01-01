#!/usr/bin/env python3
# northlight-test:
"""Diagnostics=0 source audit (0.3.141). Every production logf() is either behind a
diagnostics gate (sampled()/diagnostics()/NorthlightDiagnostics::enabled()/captureSampled,
itself false when Diagnostics=0) or in the labelled allow-list below (start-up,
settings, errors/warnings, capped first-N rejects, one-off events, user-triggered,
or reachable only from a gated caller). A new ungated periodic line fails this test.
Also checks the non-log diagnostic work is gated and the functional mirror audit is
not. Prints the full inventory. Static source analysis only; nothing is run."""

from source_units import source_text
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from pathlib import Path
import re,sys
HERE=Path(__file__).resolve().parent
FILES=['renderer.cpp','world_renderer.h','world_atmosphere_frame.inl','world_frame_constants.inl','world_shadow_experiment.inl','world_point_rendering.inl','world_shadow_bounds.inl','celestial_disc_renderer.h',
       'shadow_blob_filter.h','water_renderer.h','gpu_profile.h','gpu_frame_timer.h','world_diagnostics.h','world_replay_probe.inl','world_replay_upload.inl','world_rigid_memory.inl','point_shadow_statistics.h']
# 0.3.149: profiling()/profileSampled() = RenderProfile, which requires Diagnostics=1 (NorthlightQuality::renderProfile).
GATES=('NorthlightDiagnostics::enabled()','diagnostics()','sampled()','captureSampled','if(diagnostics)','shadowFate.active()','sampledFrame','profiling()','profileSampled()','if(lightingClock)','profile->recording()','materialProfile->recording()','if(profileThisBuild)','if(resetProfile)')
# Only the positive guards count. The outer Vulkan eligibility condition
# also admits memory snapshots when renderer diagnostics are off.
GATES+=('if(sampledDrawTimers()&&','if(session.diagnostics&&','if(session.profile&&')
# Ungated lines that stay with Diagnostics=0: format prefix -> label.
KEEP={
 'CPU SIMD available=':'startup CPU dispatch selection',
 'STRESS_SHADOW_REQUEST frame=':'explicit stress route, replacement changed',
 'STRESS_SHADOW_OWNER frame=':'explicit stress route, native owner changed',
 'STRESS_SHADOW_READY frame=':'only called from the replacement transition',
 'STRESS_RENDER frame=':'explicit stress route, every eighth frame',
 'STRESS_LENS frame=':'explicit stress route, sampled game weather draws',
 'STRESS_WATER frame=':'explicit stress route, sampled SDR water draws',
 'WEATHER_PARITY present=':'requested late-weather parity capture',
 'GI_PARITY_FAILURE present=':'fixed GI checkpoint timed out',
 'QA_SCENE unavailable reason=':'recording initialization or capture error',
 'QA_SCENE saved first=':'completed QA recording',
 'TIDEGLASS water-core.dll is missing':'water integration startup failure',
 'TIDEGLASS x64 layout preflight cpuMs=':'water integration startup',
 'TIDEGLASS cooperative integration active.':'water integration startup',
 'NATIVE_DIRECT shader warmup ms=':'device shader policy',
 'NATIVE_DIRECT native shader warmup ms=':'native device shader policy',
 'NATIVE more lights replay active=':'replay device startup',
 'SCENE_SHADER_CLOCK device=':'explicit shader clock calibration',
 'SDR native DXGI create failed status=':'native output creation error',
 'SDR native DXGI Present failed status=':'native presentation error',
 'SDR native DXGI Present frame=':'first successful SDR presentation',
 'HDR native DXGI Present frame=':'first successful HDR presentation',
 'HDR native DXGI Occluded frame=':'first occluded HDR presentation',
 'SHADER_WARMUP create failed shader=':'shader creation error',
 'SHADER_WARMUP completed=':'shader warmup completed',
 'HDR_PRESENT_CAPTURE frame=':'explicit HDR capture request',
 'MEMORY native view-distance pressure=':'native view distance limit changed',
 'MEMORY surfaces suspended=':'warning on water and weather suspension or recovery after a low address-space sample',
 'X64 D3D9 passthrough: required effect':'missing device capabilities',
 'DXVK x86 GPU priority previous=':'device startup priority verdict',
 'X64 camera layout %s':'device startup layout verdict',
 'CreateDevice: Northlight allocation failed':'device allocation error',
 'CreateDevice: Northlight initialization failed':'device initialization error',
 'OFFSCREEN private client hidden HAL host ready=':'private test builds only, once per private desktop factory creation',
 'Northlight Outland planet model=':'model initialization',
 'VULKAN_DIAGNOSTICS logging=':'debug settings changed',
 'VULKAN_MEMMAP could not queue':'explicit memory sampler queue error',
 'NORTHLIGHT private desktop: %s factory':'device factory startup',
 'NORTHLIGHT native client: D3D9 factory attached':'device factory startup',
 'Native graphics settings: could not read':'startup settings error',
 'Vulkan appearance preset unavailable':'preset error',
 'Vulkan celestial profiles: %s':'profile parse error',
 'Vulkan terrain shadow profiles: %s':'profile parse error',
 'Vulkan settings: could not load startup':'startup settings error',
 'Vulkan settings: %s':'settings exception',
 'Vulkan settings: unknown error':'settings exception',
 'NORTHLIGHT Vulkan components GI=':'component hotkey',
 'NORTHLIGHT Vulkan effects %s':'master hotkey',
 'VULKAN_GPU_CAPTURE frame=':'explicit GPU capture completed',
 'VULKAN_GPU_CAPTURE failed frame=':'explicit GPU capture failed',
 'VULKAN_GPU_CAPTURE could not start writer':'capture writer error',
 'HDR native D3D9On12 factory=':'device factory startup',
 'X64 Direct3DCreate9 factory=created':'device factory startup',
 'WORLD shadow projection unavailable frame=':'diagnostic capture write error',
 'CELESTIAL clock artwork replaced index=':'once per clock texture identity',
 'M2_FOREGROUND frame=':'explicit NORTHLIGHT_FOREGROUND_SHADOWS view-ray reserve audit',
 'M2_UPLOADS frame=':'explicit NORTHLIGHT_M2_UPLOADS combined write measurement on the accelerated path',
 'M2_INSTANCES frame=':'explicit NORTHLIGHT_REPLAY_WORK instances comparison, physical submissions and failures',
 'M2_INSTANCE_BREAK frame=':'explicit instances comparison, sampled barriers that ended a single draw',
 'REPLAY_WORK frame=':'explicit NORTHLIGHT_REPLAY_WORK replay thread comparison',
 'M2_LIGHT_GRID frame=':'explicit NORTHLIGHT_EQUIPMENT_BINS alternating draw-light filter measurement',
 'M2_INDEX_BUDGET frame=':'explicit NORTHLIGHT_M2_INDEX_BUDGET audit or alternating zero-charge rejection trial',
 'PARTICLE_MATERIAL frame=':'explicit NORTHLIGHT_PARTICLE_MATERIAL audit or alternating CPU evaluation trial',
 'M2_RECEIVER frame=':'explicit NORTHLIGHT_M2_RECEIVER comparison and draw-time binding audit',
 'DRAW_BATCH_REPLAY frame=':'explicit NORTHLIGHT_M2_DRAW_BATCH benchmark, sampled replay counts and failures',
 'NATIVE_M2 client12340=':'start-up: one build signature verdict',
 'NATIVE_ADT_COVERAGE ':'sampled native ADT metadata carried by the draw command',
 'NATIVE_ADT_EXTENTS ':'sampled native ADT metadata mismatch',
 'WORLD geometry unavailable:':'worker error: a geometry build failed to publish',
 'WORLD reset rebuild reused local BVH':'reset recovery: the worker restored a previous local BVH',
 'WORLD upload staging uses temporary storage':'worker admission: a new mesh plan requires file-backed staging',
 'MENU context rejected reason=':'capped: one report per reason and trigger/reject pair',
 'WORLD AO HDR compositor unavailable':'one-off per resource lifetime: aoBaseTried_ latches the creation attempt',
 'NATIVE light stay status=':'start-up: one native lighting hook verdict',
 'NATIVE more lights status=':'start-up: one native light count hook verdict',
 'NORTHLIGHT PROFILING BUILD ':'start-up: profiling build identity',
 'RESOURCES ':'start-up: one checked asset bundle load',
 'Northlight effects disabled:':'error: required asset bundle could not be loaded',
 'PROFILE effective diagnostics=':'device initialization or explicit live settings update',
 'FOREVER atmosphere loaded=':'device initialization: one atmosphere catalog load per WorldRenderer',
 'CAPTURE_BATCH_POLICY ':'device initialization: reports the selected capture ownership contract',
 'CAPTURE_WORK_DRAW ':'stand replay only, explicit one-frame capture-work request',
 'CAPTURE_WORK_FRAME ':'stand replay only, explicit audit frame excluded from frame timings',
 'CAPTURE_WORK_BUFFER ':'stand replay only, callback installed for the one selected audit frame',
 'REPLAY COPY memory ':'stand replay only, memory sampled by the explicit capture-work audit',
 'REPLAY COPY policy ':'stand replay only, command-stream device initialization',
 'REPLAY_GEOMETRY_STAGING ':'stand replay only, bounded staging at the recorded geometry checkpoint',
 'REPLAY_GEOMETRY_CHECKPOINT ':'stand replay only, verification at the recorded geometry checkpoint',
 'STATIC_PARITY_FAILURE ':'explicit fixed-static-shadow parity run',
 'STATIC_PARITY ':'explicit fixed-static-shadow parity run',
 'SHADOW_CAPTURE_PROJECTION policy ':'stand replay only, one selected projection policy per process',
 'SHADOW_CAPTURE_PACKET_BANK policy ':'stand replay only, one selected pose bank policy per process',
 'LOCAL_INPUTS ':'explicit local-light input audit',
 'MODEL_PREPARE ':'indirect: logPrepareProfile is called only with profileSampled()',
 'MODEL replay banks ':'indirect: logReplayConstantStorage is called only with captureSampled',
 'SHADOW alpha target deferred ':'warning: once per second during alpha-target creation backoff',
 'WORLD directional shadows deferred ':'warning: alpha-target failure starts the one-second directional retry backoff',
 'BACKEND_WORK ':'start-up: selected loaded-runtime work policy',
 'STAND_PROFILE ':'start-up: fixed-work mode receipt in the replay build',
 'PARTICLE_ROUTE ':'indirect: logDrawGate runs on render-profile sample frames',
 'MATERIAL_VIEW_SYNC ':'indirect: logDrawGate runs on render-profile sample frames',
 'CSTREAM EVENT wait=':'start-up: bounded wait policy configuration',
 'CSTREAM surface lock refused':'bounded warning: first four failed large x86 DXVK surface reservations',
 'POINT pipeline prewarm state/scene restoration failed':'error: startup prewarm failed to restore state',
 'NATIVE_DIRECT cold ':'capped: native local-light factory emits at most 128 cold pair traces',
 'WORLD base HDR compositor unavailable':'one-off per resource lifetime: optional shader failure is latched',
 'HDR_LAYER_TEXTURE ':'indirect: hdrLayerDiagnostic exits without Diagnostics and after 12 reports',
 'SKYLAYERS capture failed':'capped: first sixteen sky-mask capture failures',
 'EMISSION catalog loaded=':'device initialization: one catalog load per wrapped device',
 'ART INPUTS status=':'start-up: art-input verification result',
 'GLUE lighting selection status=':'start-up: native lighting hook installation result',
 'WEATHER capture ':'explicit user-requested weather/effect capture; consumeRequest checks the Weather request, fallback caller checks its scopes',
 'POINT PCSS unavailable':'one-off per GPU resource lifetime: softTried_ is set before optional shader creation',
 'STENCIL depth upgrade unavailable':'one-off per process: unavailableLogged latch',
 'STENCIL depth upgraded':'one-off per process: upgradedLogged latch',
 'AO actor shaders unavailable':'one-off per resource reset: aoActorShaderFailed latch',
 'HDR_LAYER_STATE ':'indirect: hdrLayerDiagnostic exits without Diagnostics and after 12 reports',
 'HDR_LAYER_SOURCE ':'indirect: same hdrLayerDiagnostic gate and 12-report limit',
 'HDR_LAYER_SHADER ':'indirect: same hdrLayerDiagnostic gate and 12-report limit',
 'HDR_LAYER_STAGE ':'indirect: same hdrLayerDiagnostic gate and bounded stages',
 'HDR legacy compatibility layer ':'capped warning: first eight newly rejected shader patches',
 'UI_TRIAGE ':'indirect: traceUiDraw requires diagnostics, a sampled frame, and fewer than 64 entries',
 'HDR native scene storage=':'lifecycle event: native scene format chosen during HDR target initialization, used for client validation',
 'HDR additional target ':'lifecycle event: additional HDR target initialization or display/settings transition',
 'HDR fallback: CommandStream startup failed':'CreateDevice-only fallback warning',
 'WORLD HDR material combinedAvailable=':'one-off per world renderer: combined capability report latch',
 'UNLIT receiver shader unavailable':'one-off per device: optional shader refusal is latched until GPU resources reset',
 'DXVK compatibility import':'start-up: optional Vulkan compatibility hook',
 'EFFECT_GPU_CAPTURE ':'explicit menu request only: captureEffectDiagnostics returns before device/file access without a request',
 'WORLD GPU skipped ':'explicit capture fallback only: effects remain disabled, empty images are exported',
 'PROJECTED_VISIBILITY ':'indirect: results of Diagnostics/RenderProfile sampled queries only; pending queries drain after toggling diagnostics',
 'WORLD MEMORY scope=':'indirect: the only callers are gated builder and GI worker footprint samplers',
 'WORLD MEMORY admission ':'indirect: the builder sampler returns unless its Diagnostics-dependent 10-second gate is active',
 'WORLD MEMORY probes ':'indirect: the GI sampler returns unless Diagnostics is enabled and its 10-second interval expires',
 'WORLD MEMORY cache-ledgers ':'indirect: profileResourceMemory returns unless Diagnostics is enabled and its 10-second interval expires',
 'WORLD MEMORY resources ':'indirect: same profileResourceMemory gate',
 'FOG STATE ':'indirect: same profileResourceMemory gate',
 'FOG FIELD deferred ':'warning: bounded worker retry after admission or allocation failure; prior field is retained',
 'WORLD fog clouds %s:':'warning/error: OOM retries at most once per second and logs at most once per minute; unsupported volume disables once',
 'WORLD scene targets deferred:':'warning: partial scene resources released and retried once per second, logged at most once per minute',
 'WORLD screen resources deferred:':'warning: partial screen resources released and retried once per second, logged at most once per minute',
 'WORLD regional fog deferred:':'warning: fog upload retried once per second, logged at most once per minute',
 'WORLD actor fog integration ':'one-off: resource creation reports the supported shader variant',
 'WORLD GPU_DIAGNOSTIC_FRAME':'explicit diagnostic capture only; excluded from FPS',
 'NATIVE_SHADOW observe':'bounded diagnostic/profiling limiter',
 'FRAME interval':'requires diagnostics or explicit benchmark intervals',
 'M2_POSE frame=':'explicit private desktop pose trial in the x86 profiling build',
 'M2_PAGE frame=':'explicit private desktop M2 batch trial in the x86 profiling build',
 'EFFECT_SUBMISSION ':'sampled GPU profile with the explicit deep scene submission clock',
 'REPLAY_CONSUMERS ':'emitted by logRenderProfile() only for a sampled RenderProfile frame',
 'WORLD normal GPU capture request':'explicit Alt+Ctrl+Shift+F12 request',
 'NATIVE capture active=':'explicit process capture request at device creation',
 'NORTHLIGHT STAND REPLAY BUILD:':'private stand variant startup/refusal',
 'LOCAL_SOURCE ':'bounded source trace or explicit diagnostic capture',
 'WORLD GPU_CAPTURE_ATTEMPT':'explicit diagnostic request, capped at four captures',
 'MEMORY policy terrain=':'start-up: identifies the terrain pressure policy once per backend initialization',
 'WORLD entry reclaim':'warning: optional cache reclaim only when the unchanged geometry entry budget refuses admission',
 'BUILD identity':'start-up: exact renderer source fingerprint',
 'BLP mip guard status=':'start-up: one bounded runtime guard verdict per backend initialization',
 'MATERIAL_VARIANT_COLD':'rare event: first-use displacement shader creation, including its cost',
 'CAPTURE shared sources: join failed':'constructor-only warning: private caches remain active when the shared pool cannot join',
 'DXVK%d engine-name FSE':'start-up: optional process compatibility configuration',
 'DXVK%d engine-name requested':'start-up: backend and Wine eligibility decision',
 'TERRAIN SHADOW farCoverage':'capped: first eight shader-patch registrations',
 'AO method=':'start-up: loaded AO settings',
 'AO live ':'settings event: committed live revision',
 'CELESTIAL cloudOrder=':'one-off: first phase composition',
 'SETTINGS unavailable:':'one-off initialization error',
 'WATER GPU diagnostic frame=':'user-triggered: a new diagnostic capture serial',
 'WATER material geometry mask lookup=':'capped: material-mask size verdict',
 'WEATHER supplemental shelter worker unavailable':'one-off: worker creation failure',
 'HDR boundary deferred':'capped: first eight boundary deferrals',
 'HDR boundary frame=':'capped: first verified boundaries',
 'HDR conversion failed':'capped: first eight conversion failures',
 'HDR native UI resolve failed':'capped: shares the first eight HDR failures with conversion and UI transfer warnings',
 'HDR unconverted UI draw':'capped: first eight rejected UI conversions',
 'HDR logical copy after UI':'gated and capped: helper returns unless diagnostics() is on, first eight logical copies after the UI boundary',
 'HDR legacy target ':'one-off per legacy target creation/reset',
 'HDR experimental requested=':'start-up: experimental HDR configuration',
 'SDR primary target ':'device output status, emitted together with the HDR configuration verdict',
 'HDR experimental device creation refused:':'start-up: command-stream creation failure',
 'SETTINGS startup recovery incomplete:':'one-off: a crash-interrupted settings commit could not be finished at start-up',
 'SETTINGS frame %s revision=':'settings event: a preview or saved config reached the frame boundary (user action)',
 'CELESTIAL skybox signatures unverified':'one-off: the skybox field signatures failed, once per renderer; late discs for the session',

 'Depth snapshot DF24 refused':'one-off: depth format changes to INTZ for the rest of the session',
 'GAME thread priority':'start-up: successful device creation',
 'TUNING ':'developer build only: file-change, debounced rebuild or settings event',
 'STATIC SHADOW recovery paused=0':'transition: resume only after geometry becomes ready',
 'WORLD expired mesh released':'retirement event: the expired mesh is released once',
 'WORLD expired scene targets released':'retirement event: inactive scene resources are released once under pressure or demand',
 'WORLD expired publication released':'retirement event: the expired publication is released once',
 'REPLAY COPIES refused':'indirect: logLockMeter is called by the Diagnostics-gated endFrame block',
 'WORLD mesh pool trimmed':'rare event: at most once per 3 consecutive staged commits with >16 MiB idle pool surplus (mesh_pool_trim.h), task 42',
 'WORLD elided page missed':'rare warning: an elided page had no buffer at staging; capped at 12 a session, the generation is rebuilt without elision, 0.3.216 issue #66',
 'WORLD mesh upload payload':'rare, per lost GPU mesh: the freed upload payload forces a generation rebuild after Reset/resize/recover, once per generation, 0.3.214 task 42',
 'NAMEMASK depth upgrade':'one-off: the depth format upgrade (or why not), once per session, 0.3.212 task 32','NAMEMASK disabled':'one-off: the name mask switched itself off (game stencil, no stencil in the format, failed clear), once per session','NAMEMASK world depth format':'one-off: the world depth format verdict, once per surface',
 'WORLD fog clouds noise':'one-off: the noise volume generated (worker) and uploaded, 0.3.199','WORLD fog clouds disabled':'error: shader or volume creation failed, once per device, 0.3.199','WORLD actor shadow map disabled':'error: shader creation failed, once per device, 0.3.209','WORLD fog temporal disabled':'error: shader creation failed, once per device, 0.3.199','CSTREAM GPU latency limit unavailable':'error: event query creation failed, once per device, 0.3.200 (pipeline)','FRAMEMARKERS on':'one-off: the frame marker file exists at device creation, 0.3.200 (frame markers)','GPUBUDGET timer disabled':'error: query failure, once per device, 0.3.200 (gpu budget)',
 'JOBS workers':'start-up one-off: the replay job pool started (0.3.200 jobs)','JOBS unavailable':'start-up one-off: no job worker could start (0.3.200 jobs)',
 'WEATHER memory %s':'sticky-state: the game weather memory read became valid or invalid (a change of state only, not per frame; weather_memory.h)','WEATHER memory and texture detector disagree':'one-off per sort: a lasting memory/texture disagreement, at most once per sort per session (CrossCheck)',
 'LOGGER intervalMs':'indirect: reportLogCost() runs only in the gated MIRROR block',
 'EXTENSION fault':'error','DISABLED:':'error','Resources ':'one-off: resource (re)creation',
 'LOCK METER':'one-off startup line and ProcessVertices warning; the interval line runs only from the Diagnostics-gated block of WorldRenderer::endFrame (0.3.192)',
 'VIEWPORT GATE':'capped: first 8','WORLD skipped frame':'capped: first 8 (periodic tail gated)',
 'WORLD skip episode':'capped: first 32 runs of skipped world frames (tail gated; 0.3.169)','WORLD coverage hold':'capped: first 32 hold/retire episodes (tail gated; 0.3.169)',
 'FIRST EFFECT FRAME':'one-off','EFFECT boundary fallback':'one-off/sticky-state: active, lost (relearning), disarmed (only after it collected) and no candidate (with its top candidates), 0.3.203 task 17','EFFECT boundary frame=%u draw=%u kind=ui-fallback':'sampled: sampled() frames only, like the kind=ui and kind=rain boundary lines','GI probe blend texture unavailable':'one-off warning: the 0.3.197 blend texture failed to allocate (static once flag)','MIRROR mismatch':'error (the audit itself is functional and ungated)',
 'WORLD non-caster draw rejected':'capped: first 4 (periodic tail gated)','Projection rejected':'capped: first',
 'D3D9 device wrapped':'start-up','MEMORY async sampler':'error','MEMMAP skipped':'rare warning (task 42): an in-world MEMMAP point dropped because the sampler still had one queued (points are minutes apart)','MEMORY guard':'warning: low address space (pressure/trim/after-trim/recovery, cooldown-limited)',
 'LOG previous session':'start-up: previous log rotation result','DEVICE lifetime':'one-off: device create/destroy',
 'Reset HRESULT':'one-off: Reset','Effects components':'user-triggered: Ctrl+Shift+F7..F9','Effects %s':'user-triggered: Ctrl+Shift+F10',
 'World debug':'user-triggered: Ctrl+Shift+F12', 'UI_DRAW diagnostic':'bounded capture requested by Ctrl+Shift+F4',
 'CLIENT latency':'indirect: logClientLatency() is called only from the diagnostics()-gated 600-frame block and the queryCaller lambda, which returns unless NorthlightDiagnostics::enabled()',
 'CSTREAM EVENT caller':'gated: the queryCaller lambda returns first unless NorthlightDiagnostics::enabled()',
 'FRAME slow':'gated: presented() logs it only when PresentTicks::on, i.e. profiling() (RenderProfile, which needs Diagnostics)','MEMORY frame':'gated: diagnostics() in the same condition','MEMORY sample failed':'gated: diagnostics() in the same condition',
 'Effects retry':'user-triggered','MIRROR fallback':'one-off error','SHADOWBLOB draw signature':'capped: first 4',
 'Backend capabilities':'start-up','UNSUPPORTED BACKEND':'error','CreateDevice HRESULT':'start-up','DXVK compatibility':'start-up',
 'Northlight renderer':'start-up version line','Direct3D9Ex requested':'start-up',
 'BACKEND candidate':'start-up: one line per backend load attempt','BACKEND selected':'start-up: loaded backend','BACKEND SELF-LOAD REFUSED':'start-up error',
 'BACKEND RECURSION':'one-off: first re-entered export','HOST exe':'start-up: wow.exe identity','PROXY module':'start-up: proxy location',
 'PROXY WARNING':'start-up warning','GAME d3d9.dll':'start-up: game-folder d3d9.dll identity','GAME WARNING':'start-up warning',
 'WORLD shadow cache VERIFY MISMATCH':'error (debug verify)','GEOMETRY MEMORY':'warning: allocation deferral',
 'STATIC SHADOW request deferred':'warning: allocation failure','STATIC SHADOW upload deferred':'warning: allocation failure',
 'WEATHER rain mask disabled':'error: the mask target, its depth snapshot texture or shaders could not be created, or the device lacks MRT / independent write masks / separate alpha blend / ps_2_0, once per session (0.3.202 rain)','WEATHER rain mask resolve failed':'error: the MSAA mask could not be resolved into its texture or the depth scrub pass failed, once per session (0.3.202 rain)','WEATHER rain mask skip:':'one-off: the first rain draw the MRT mask could not take, with the reason bits and the game state read (0.3.202 rain mask MRT)','WEATHER rain mask skipped':'one-off: the bound render target is not the effect size or its multisampling differs from the depth, once per session (0.3.202 rain)','WEATHER detect=off':'one-off: the mirror is disabled (0.3.198 rain)','WEATHER probe':'gated: RenderProfile sample frames only, like DRAWGATE (0.3.198 rain)','WEATHER draw states':'gated: RenderProfile sample frames only, first 4 detected weather draws per session (0.3.199)','WEATHER mist draw':'one-off: the first 4 skipped rain mist draws per session (0.3.199)',
 'CSTREAM active':'start-up one-off: the replay thread runs (0.3.192)','CSTREAM disabled':'start-up one-off: why the command stream is off (0.3.192)',
 'SPELLFOG estimate':'one-off error: a non-finite fog estimate reset the hold (once per session), task 34',
 'SPELLLAYER config':'start-up: SpellLayer configuration (task 34)','SPELLLAYER first hazard':'one-off: the session\'s first spell layer hazard (task 34)','SPELLTRACE':'gated: only frames of the SpellTrace window, which needs diagnostics() (task 34)','SPELLHAZARD':'capped: first 64 a session, gated by diagnostics() (task 34)','SPELLGLOW':'capped: first 8 a session, gated by diagnostics() (task 34)','SPELLFOG':'capped: the first 16 entries per sub-class and session, gated by diagnostics() (task 34)','SPELLDIRTY':'one-off: the first synced-bit mismatch of a session, gated by diagnostics() (task 34)',
 'QUALITY':'settings','WORLD replacement deferred':'warning','WORLD pending mesh released':'event: orphaned staged upload released (0.3.156), at most once per geometry snapshot','WORLD cache absent map=':'one-off: once per entry into a map without world-cache tiles (issue #40); the end line is Diagnostics-gated','WORLD geometry stalled':'warning: once per generation-admission stall episode (0.3.156 watchdog)','WORLD terrain allocation requestMiB':'warning: allocation deferred',
 'WORLD shadow terrain reach':'warning: terrain shadow reach reduced/restored under address-space pressure (0.3.190), at most one pair per 30 s backoff','WORLD geometry memory stall':'warning: one begin/end pair per geometry-memory stall episode (0.3.190)','WORLD geometry entry raised':'warning: a memory refusal after stage entry raised the next entry floor; at most one per refused build, and the raise holds the next attempt off for up to 30 s',
 'GI actor BVH rejected':'warning','WORLD DISABLED':'error','WORLD streaming retry':'capped: first 12','SHADOW experiment':'settings / error',
 'CELESTIAL profiles loaded':'start-up settings','SHADOW regional terrain loaded':'start-up settings','WORLD explicit recovery':'user-triggered',
 'WORLD worker stopped':'error','WORLD context validated':'one-off','WORLD cache: %s':'worker error message, deduplicated: once per distinct message (repeats until a successful build re-arms it)',
 'TERRAIN SHADOW patched':'capped: first 4','TERRAIN UP snapshot rejected':'capped: first 12','TERRAIN snapshot rejected':'capped: first 12',
 'TERRAIN projection':'capped: first 12','STATIC SHADOW draw retry':'capped: first 8','MODEL snapshot rejected':'capped: first 12',
 'WORLD GPU diagnostic':'user-triggered GPU capture (F12 debug)','WORLD slow submission':'capped: first 12','POINT pass skipped':'capped: first 12',
 'CELESTIAL disabled':'error','CELESTIAL native texture identity':'error','CELESTIAL early draw skipped':'capped: first 4',
 'SHADOWBLOB candidate':'capped: first 4','SHADOWBLOB identified':'capped: first 8','SHADOWBLOB draw states':'capped: first 2','SHADOWBLOB faint texture unavailable':'capped: first 3 failures (the creation is retried every 600 frames)','WATER disabled':'error','WATER explicit recovery':'user-triggered',
 'PREPARE worker':'warning/error: the prepare worker watchdog (at most 5 a session), its re-arm (at most 4) or a record exception (first 4); 0.3.177', 'WATER registered':'one-off: shader registration','WATER mask patch skipped':'capped: first 8 (patch rejected or patched hash mismatch; that shader only)','WATER mask MRT targets':'one-off per (re)creation of the targets: a resolution or multisampling change (0.3.214 water MRT)','WATER MRT pixel variant skipped':'capped: first 8 (0.3.214 water MRT: the MRT variant was refused or failed its check against the proven mask variant; that shader keeps the second draw)','WATER mask MRT disabled':'one-off per device or session: caps missing, or a resource, clear, resolve or decode step failed (0.3.214 water MRT; the second-draw pass is used)','WATER mask MRT fallback':'capped: one line per reason bit, at most 6 (0.3.214 water MRT: a planned draw made as a second draw)','WATER mask MRT skipped':'one-off: the game target and depth multisampling differ (0.3.214 water MRT)','GPU profile':'gated: no sample opens when off (beginFrame/poll gated)','%s':'gpu_profile report: gated as above; 0.3.176 flushDeferredLogs(): lines formatted at their gated deferLogf sites',
}
def conditions(s,pos):
    out=[];j=max(s.rfind(';',0,pos),s.rfind('{',0,pos),s.rfind('}',0,pos));out.append(s[j+1:pos])
    depth=0;k=pos
    while k>0 and len(out)<6:
        open_i=s.rfind('{',0,k);close_i=s.rfind('}',0,k)
        if open_i<0 and close_i<0:break
        if close_i>open_i:depth+=1;k=close_i
        else:
            k=open_i
            if depth==0:j=max(s.rfind(';',0,k),s.rfind('{',0,k),s.rfind('}',0,k));out.append(s[j+1:k])
            else:depth-=1
    return out
def indirect_gate(file,source,position,fmt):
    if file=='renderer.cpp' and fmt.startswith('CSTREAM preferred L3 mask='):
        # Only the original client also reports placement in Accelerated mode.
        block=source[source.rfind('#ifdef _WIN64',0,position):position]
        x64,_,x86=block.partition('#else')
        return (block.rstrip().endswith('if(mask&&reportPlacement)') and
                'const bool reportPlacement=NorthlightDiagnostics::enabled();' in x64 and
                'const bool reportPlacement=NorthlightDiagnostics::enabled()||NorthlightEngine::accelerated();' in x86)
    if file=='renderer.cpp' and fmt.startswith('EFFECT_COVERAGE_REJECT frame='):
        return 'void logCoverageRejection(bool replay){\n        if(!diagnostics()||(coverageRejectLogs>=8&&!sampled()))return;' in source[:position]
    if file=='renderer.cpp' and fmt.startswith('FRAME present detail frame='):
        return 'void reportPresent(const PresentTicks& t){\n        if(!t.on||!diagnostics()||cpuFrequency.QuadPart<=0){lastSubmission={};return;}' in source[:position]
    if file=='gpu_profile.h' and fmt.startswith(('GPU detail frame=','GPU cube frame=')):
        renderer=fp.src('renderer.cpp').read_text()
        return ('profile->watchSlowFrames(t.on&&diagnostics());' in renderer
                and 'if(watchSlow_&&timing()&&detailClock_)startDetail(slots_[active_].detail,pass);' in source
                and 'if(watchSlow_&&timing()&&detailClock_)startDetail(slots_[active_].localDetails,"LocalLights");' in source
                and 'if(source<2&&watchSlow_&&timing()&&detailClock_)\n            startDetail(slots_[active_].farDetails[source]' in source
                and 'if(!a.complete||!a.count)return;' in source
                and 'if(gpuMs<4&&cpuMs<4)return;' in source
                and 'if(!s.pending||s.undecided)continue;' in source)

    if file=='renderer.cpp' and fmt.startswith('logf(format,args...);});'):
        site='#if !defined(_WIN64)\n            modelPackets.report(frame,[](const char* format,auto... args){'
        if source[:position].endswith(site):
            trial=fp.src('model_packet_trial.h').read_text()
            return (source[:position].split('#ifdef NORTHLIGHT_PROFILE_BUILD\n')[-1].startswith('        if(diagnostics())crowdVisibility.poll(')
                    and 'std::getenv("NORTHLIGHT_MODEL_PACKET")' in trial
                    and 'if(!mode||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return Off;' in trial
                    and 'const Mode mode=requested();' in trial
                    and 'if(mode==Off)return;\n        log("M2_PACKET frame=' in trial)
    if file=='renderer.cpp' and fmt.startswith('VULKAN_SPELLTRACE frame='):
        patch=(fp.SCRIPTS/'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
        # Both initial configuration and live updates close the trace when diagnostics are off.
        calls=re.findall(r'^\+\s*GxEffects::ConfigureSpellTrace\((.*)\);',patch,re.M)
        assert calls==['quality.diagnostics ? quality.spellTrace : 0']*2
        assert 'if (!g_spellTrace.remaining && !capture) return;' in patch
        assert 'g_spellTrace.configured && DiagnosticsRequested(NorthlightDiagnosticCapture::Fog)' in patch
        return True
    if file=='world_renderer.h' and fmt.startswith('WORLD memory scan '):
        probe=source[source.rindex('NorthlightGeometryMemory::Sample probeGeometry(',0,position):position]
        assert 'const bool measure=sizeof(void*)==4&&NorthlightDiagnostics::enabled();' in probe
        assert any('if(measure&&admissionProbe.stats().fullScans!=before.fullScans)' in cond
                   for cond in conditions(source,position))
        return True
    if file=='world_renderer.h' and fmt.startswith('WORLD live terrain slow '):
        upload=source[source.rindex('NorthlightLiveTerrainGPU::DriverTiming driverTiming;',0,position):position]
        assert 'struct DriverTiming {double createMs=0,lockMs=0,copyMs=0,unlockMs=0;};' in fp.src('live_terrain_gpu.h').read_text()
        assert 'NorthlightDiagnostics::enabled()?&driverTiming:nullptr' in upload
        assert upload.rstrip().endswith('if(driverTiming.createMs+driverTiming.lockMs+driverTiming.copyMs+driverTiming.unlockMs>8)')
        return True
    return False

def terrain_callback(source,position):
    # These lambdas forward the program cache's messages. Check both the caller
    # and the producer so a new, unbounded log cannot reuse the same callback.
    prefix=source[source.rfind('\n    }',0,position):position]
    if not any('terrainShadowPrograms.'+name+'(' in prefix for name in ('neutral','coverage')):
        return None
    programs=fp.src('terrain_shadow_programs.h').read_text()
    assert programs.count('log(')==2
    assert re.search(r'if\(replacement.value&&neutralReports_\+\+<4\)\s*log\("TERRAIN SHADOW patched ',programs)
    assert re.search(r'if\(coverageReports_\+\+<8\)\s*log\("TERRAIN SHADOW farCoverage=',programs)
    return 'terrain shader registration reports capped at four and eight'

gated,kept,unknown=[],[],[]
for f in FILES:
    s=fp.src(f).read_text()
    for m in re.finditer(r'\b(?:logf|deferLogf)\(',s):
        if re.search(r'(void|Include after the renderer\'s|Include after)\s*$',s[max(0,m.start()-40):m.start()]):continue
        fmt=re.match(r'(?:logf|deferLogf)\("([^"]{0,60})',s[m.start():]);fmt=fmt.group(1) if fmt else s[m.start():m.start()+30].replace('\n',' ')
        if fmt.startswith('const char*'):continue # comment text
        where=f'{f}:{s.count(chr(10),0,m.start())+1}'
        if any(g in c for c in conditions(s,m.start()) for g in GATES) or indirect_gate(f,s,m.start(),fmt):
            gated.append((where,fmt));continue
        label=next((v for k,v in KEEP.items() if fmt.startswith(k)),None)
        # Shadow statistics are an independent, explicit benchmark request.
        # Verify the opt-in at each site instead of allowing an entire prefix.
        if f=='renderer.cpp' and fmt.startswith('SHADOW_GPU backend=EmbeddedVulkan pass=point '):
            assert any('if(eligible&&NorthlightShadowCounters::enabled()&&effects.serial&&' in c
                       for c in conditions(s,m.start()))
            label='requested embedded Vulkan local shadow timer'
        if f=='point_shadow_statistics.h' and fmt.startswith('SHADOW_GPU backend=D3D9 '):
            begin=s.index('bool start(IDirect3DDevice9* device){')
            assert begin<m.start()<s.index('public:',begin)
            assert s[begin:m.start()].split('{',1)[1].lstrip().startswith(
                'if(!NorthlightShadowCounters::enabled()||disabled)return false;')
            label='requested D3D9 local shadow counters'
        if f=='world_renderer.h' and fmt.startswith('logf(format,args...);});'):
            begin=s.index('    bool ensureCloudNoise(){')
            end=s.index('    unsigned localDirectCount=',begin)
            if begin<m.start()<end and 'regionalFogGpu.ensureNoise(' in s[begin:end]:
                noise=fp.src('world_regional_fog_gpu.h').read_text()
                assert 'if(noiseFailed_||report)' in noise and 'DWORD(now-noiseReportAt_)>=60000' in noise
                assert noise.count('log("WORLD fog clouds ')==2
                label='cloud upload: one successful allocation or bounded failure per volume'
            else:
                label=terrain_callback(s,m.start())
        (kept if label else unknown).append((where,fmt,label))
print(f'GATED (off with Diagnostics=0): {len(gated)} log sites');[print('  LOG ',w,f) for w,f in gated]
print(f'KEPT with Diagnostics=0: {len(kept)}');[print('  ',w,f,'--',l) for w,f,l in kept]
assert not unknown,'ungated, unlabelled log sites:\n'+'\n'.join(f'{w} {f}' for w,f,_ in unknown)
# Non-log diagnostic work (MEASUREMENT / COUNTER) must be gated; functional work must not be.
bank=fp.src('world_frame_constants.inl').read_text()
r=source_text(fp.src('renderer.cpp'));w=source_text(fp.src('world_renderer.h'));mp=fp.src('material_profile.h').read_text()
upload_gate = r.index('if(fusedUploads!=ReplayWork::Off){')
assert 'logf("M2_UPLOADS frame=' in r[upload_gate:r.index('\n                }', upload_gate)]
assert 'fusedUploads=ReplayWork::Off;' in r
assert 'std::getenv("NORTHLIGHT_M2_UPLOADS")' in r
foreground_gate = w.index('if(auditForeground){')
assert 'logf("M2_FOREGROUND frame=' in w[foreground_gate:w.index('\n        }',foreground_gate)]
assert 'world->configureForeground(std::getenv("NORTHLIGHT_FOREGROUND_SHADOWS"))' in r
grid_gate = w.index('if(rotateDrawBins){')
assert 'logf("M2_LIGHT_GRID frame=' in w[grid_gate:w.index('\n        }',grid_gate)]
assert 'rotateDrawBins=setting&&!std::strcmp(setting,"rotate");' in w
assert 'world->configureDrawBins(NorthlightCrowd::setting(std::getenv("NORTHLIGHT_EQUIPMENT_BINS")))' in r
index_gate = w.index('if(auditIndices||rotateIndices){')
assert 'logf("M2_INDEX_BUDGET frame=' in w[index_gate:w.index('\n        }',index_gate)]
assert 'world->configureIndexBudget(std::getenv("NORTHLIGHT_M2_INDEX_BUDGET"))' in r
material_gate = r.index('if(particleCapture.rotatePlan||particleCapture.auditPlan){')
material_end = r.index('\n        }',material_gate)
assert 'logf("PARTICLE_MATERIAL frame=' in r[material_gate:material_end]
assert 'particleCapture.configureMaterial(std::getenv("NORTHLIGHT_PARTICLE_MATERIAL"))' in r
constructor=r[r.index('Device(IDirect3DDevice9* d,'):r.index('~Device() {')]
def cpu_scopes_sampled(source):
    # Hybrid draws return before both clocks on unsampled frames. Only
    # exempt these scopes in that block, not similarly named clocks elsewhere.
    hybrid=source.index('if(!sampledDrawTimers())return modelNormals->hybridDraw(draw,original,prove,written,terrain);')
    submit=source.index('result=modelNormals->hybridDraw(timedDraw,original,prove,written,terrain);',hybrid)
    window=source[hybrid:submit]
    assert 'CpuScope elapsed(&hybridTime);' in window and 'CpuScope submit(&submitTime);' in window
    assert 'bool sampledDrawTimers()const{return NorthlightRenderThreadProbe::profiling()&&sampled();}' in source
    assert 'const bool cleanupSample=sampled()&&NorthlightRenderThreadProbe::profiling();' in source
    assert 'spellSampleOn=sampled();}return spellSampleOn;' in source
    spell=source.index('const bool timed=sampledOnce();',source.index('bool spellDrawImpl('))
    spell_end=source.index('\n    }',spell)
    assert 'const bool wasSampled=sampled();' in source
    direct=('sampled()','sampledDrawTimers()','sampledHookTimer()','sampledOnce()',
            'sampledHdr?','sampledTimed?','sampledFrame?','cleanupSample?','diagnostics()',
            '!sampled()&&NorthlightRenderThreadProbe::profiling()?')
    for m in re.finditer(r'\bCpuScope \w+\s*\([^;]+;',source):
        scope=m.group()
        if hybrid<m.start()<submit and scope in ('CpuScope elapsed(&hybridTime);','CpuScope submit(&submitTime);'):
            continue
        if scope=='CpuScope cost(profile?&cpuNormalCapture:nullptr);':
            if not source[:m.start()].rstrip().endswith('const bool profile=sampledDrawTimers();'):
                return False
            continue
        if spell<m.start()<spell_end and scope in ('CpuScope flush(timed?&spellFlushTicks:nullptr);',
                                                 'CpuScope record(timed?&spellRecordTicks:nullptr);'):
            continue
        if scope=='CpuScope probe(&sink);' and any('if(wasSampled&&diagnostics())' in c for c in conditions(source,m.start())):
            continue
        if not scope.split('(',1)[1].startswith(direct):
            print('Unexpected CPU timing scope',scope)
            return False
    return True

contact=fp.src('contact_ao_pass.h').read_text()
pose_handoff=fp.src('pose_bounds_handoff.h').read_text()
page_trial=fp.src('m2_shadow_page.h').read_text()
checks={
 'HDR native scene storage is reported only when initializing HDR targets':
   r.count('logf("HDR native scene storage=')==1 and
   r.index('HRESULT initHdrTargets(){')<r.index('logf("HDR native scene storage=')<r.index('void refreshHdrOutput(){'),
 'M2 batch reporting requires a private profiling run and an explicit mode':
   'std::getenv("NORTHLIGHT_M2_PAGES")' in page_trial
   and 'if(!value||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return Mode::Off;' in page_trial
   and w.count('logf("M2_PAGE frame=')==1
   and 'if(mode!=NorthlightM2Pages::Mode::Off)' in
       w[w.index('void reportPoseTrial('):w.index('logf("M2_PAGE frame=')],
 'M2 pose logging requires a private profiling run and an explicit mode':
   '#if defined(NORTHLIGHT_PROFILE_BUILD) && !defined(_WIN64)\nenum class PoseTrial' in pose_handoff
   and 'std::getenv("NORTHLIGHT_M2_POSE")' in pose_handoff
   and 'if(!value||!std::getenv("NORTHLIGHT_TEST_PRIVATE_DESKTOP"))return PoseTrial::Off;' in pose_handoff
   and w.count('logf("M2_POSE frame=')==1
   and 'if(NorthlightPoseBounds::trial()==NorthlightPoseBounds::PoseTrial::Off)return;' in
       w[w.index('void reportPoseTrial('):w.index('logf("M2_POSE frame=')],
 'Vulkan sampling flags follow the diagnostic and profile settings':
   'const bool diagnostic=quality.diagnostics!=0;' in r and 'session.diagnostics=diagnostic;' in r
   and 'const bool profile=NorthlightQuality::renderProfile(quality);' in r and 'session.profile=profile;' in r,
 'stress logging requires the explicit route and shadow handoffs are transitions':
   'static const bool stress=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;' in r
   and 'if(traceShadowHandoff()&&lastShadowRequest!=int(replace))' in r
   and 'if(traceShadowHandoff()&&lastShadowOwner!=int(owned))' in r
   and r.count('world->traceShadowReadiness(')==1
   and 'static const bool stressRoute=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;' in w
   and 'if(stressRoute&&rendererFrame%8==0)' in w,
 'stress water and lens draws are scoped to the explicit route':
   'static const bool stressRoute=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;' in r
   and 'const bool sampleLens=stressRoute&&frame%8==0&&!menuScene;' in r
   and 'if(sampleLens)logf("STRESS_LENS ' in r
   and 'static const bool stressWater=std::getenv("NORTHLIGHT_STRESS_ROUTE")!=nullptr;' in r
   and 'const bool sampleWater=stressWater&&!hdr.active&&frame%8==0;' in r
   and re.search(r'if\(sampleWater\)\{.{0,500}?logf\("STRESS_WATER ',r,re.S),
 'shader clock reads require explicit DXVK calibration':
   'const char* calibration = std::getenv("NORTHLIGHT_PROFILE_SHADER_CLOCK");' in r
   and 'if (calibration && std::strcmp(calibration, "1") == 0)' in r
   and 'shaderClockReady = presentation.dxvk && shaderClock.initialize(d);' in r
   and 'if (shaderClockReady && frame % 16 == 0)' in r,
 'HDR captures consume requests and presentation messages are latched':
   'const bool hdrCapture=implicitChain&&(pending().load(std::memory_order_relaxed)&Hdr)&&take(Hdr);' in r
   and 'if(hdrCapture)extensionWork("HDR diagnostic capture"' in r
   and r.count('==S_OK&&!nativeHdrPresented)')==2 and r.count('nativeHdrPresented=true;')==2
   and '==DXGI_STATUS_OCCLUDED&&!nativeHdrOccluded)' in r and 'nativeHdrOccluded=true;' in r,
 'clock artwork emits only the first replacement per index':
   re.search(r'if\(!\(clockArtworkReported&\(1u<<index\)\)\)\{\s*logf\("CELESTIAL clock artwork replaced index=%d",index\);clockArtworkReported\|=1u<<index;',
             fp.src('celestial_disc_renderer.h').read_text()),
 'weather capture is explicit and point PCSS warnings are latched':
   'if(consumeRequest&&!NorthlightDiagnosticCapture::take(NorthlightDiagnosticCapture::Weather))return;' in r
   and 'if(scopes&Weather)captureWeatherDiagnostics(' in r
   and 'if(!softTried_){\n            softTried_=true;' in fp.src('world_point_lighting.h').read_text(),
 'HDR CPU timers require the latched diagnostic sample without A/B scheduling':
   'mirrorState.rawCounting=sampled()&&NorthlightRenderThreadProbe::profiling();' in r
   and 'gateFrame=mirrorState.rawCounting;' in r
   and all(name not in r for name in ('gateUntimed','gateBench','GateBenchIters'))
   and r.count('const bool sampledHdr=gateFrame;')==3
   and 'CpuScope boundaryTimer(sampledHdr?&cpuHdrBoundary:nullptr);' in r
   and 'if(gateFrame&&hdr.active)logf("CPU HDR frame=' in r,
 'HDR layer-state diagnostics require Diagnostics and stop after twelve reports':
   'void hdrLayerDiagnostic(const char* path="ui"){\n        if(hdrLayerStateLogs>=12||!diagnostics())return;\n        ++hdrLayerStateLogs;' in r,
    'effect captures require an explicit request and exclude the captured frame':'if(!scopes&&!fallback)return;' in r[r.index('void captureEffectDiagnostics()'):r.index('void releaseResources(bool preserveCaptureSources=false)')]
   and 'captureEffectDiagnostics();' in r[r.index('void finishFrameImpl()'):r.index('bool diagnosticFrame=')],
 'draw capture work is available only on the stand and outside frame timings':
   '#ifdef NORTHLIGHT_REPLAY_STAND\n        const bool audit=NorthlightCaptureWork::selected(frame);' in r
   and 'if(audit)logCaptureWork(' in r
   and '#ifdef NORTHLIGHT_REPLAY_STAND\n        if(NorthlightCaptureWork::selected(frame)){\n            diagnosticFrame=true;' in r,
 'reset clock and stage lines require Diagnostics':'const bool resetProfile=diagnostics()&&cpuFrequency.QuadPart>0;' in r,
 'projected visibility queries require a trace window, Diagnostics and RenderProfile':'if(count>256||!spellTraceFrame||!diagnostics()||!world||!NorthlightQuality::renderProfile(world->surfaceSettings())||' in r
   and '!projectedAudit.canSample(frame)||' in r and 'spellTraceWindow=spellTraceLeft&&diagnostics()&&frame+1>=300;' in r,
 'footprint log helper has only the three gated callers':w.count('logCpuFootprint(')==4
   and 'if(!NorthlightDiagnostics::enabled())return;' in w[w.index('void profileResourceMemory()'):w.index('logCpuFootprint("probe-upload-mirror"')]
   and 'const bool profileThisBuild=NorthlightDiagnostics::enabled()&&(!memoryFootprintReportAt||started-memoryFootprintReportAt>=10000);' in w
   and 'auto profileMemory=[&]' in w and 'if(!profileThisBuild)return;' in w[w.index('auto profileMemory=[&]'):w.index('auto publishError=')]
   and 'if(!NorthlightDiagnostics::enabled())return;' in w[w.index('auto profileGiMemory=[&]'):w.index('logCpuFootprint("gi-worker-reachable"')]
   and 'now-giMemoryProfileAt<10000' in w,
 'resource inventory and fog state require Diagnostics and a 10-second interval':
   'if(!NorthlightDiagnostics::enabled())return;' in w[w.index('void profileResourceMemory()'):w.index('using namespace NorthlightResourceMemory;',w.index('void profileResourceMemory()'))]
   and 'now-resourceMemoryProfileAt<10000' in w,
 'partial windows require diagnostics or explicit benchmark intervals':'if(!frameIntervalsEnabled()||!have)return;' in r[r.index('void flushFrameIntervals('):r.index('void finishFrameImpl()')],
 'native shadow observations require the diagnostic/profiling limiter':'if(!vc.nativeShadow||!nativeShadowLimiter.take(diagnostics(),NorthlightRenderThreadProbe::profiling(),frame,*vc.nativeShadow))return;' in r,
 'source logs require admission and a bounded budget':'if(!trace.enabled)return;' in w[w.index('void reportLocalSources('):w.index('IDirect3DVertexBuffer9* vertices=nullptr;',w.index('void reportLocalSources('))] and 'localSourceTraces<32&&frames%127==0' in fp.src('local_light_trace.h').read_text() and 'NorthlightLocalLightTrace::scheduled(localSourceTraces,frames)||captureSampled' in bank and 'sourceTrace.begin(NorthlightDiagnostics::enabled()&&NorthlightQuality::renderProfile(quality)&&' in bank,
 'normal GPU diagnostics consume explicit requests and automatic shadow captures stop at four':'gpuDiagnosticCaptures==~0u||gpuNormalDiagnosticRequested' in w and 'normalDiagnosticCapture=debug==0&&gpuNormalDiagnosticRequested;' in w and 'if(normalDiagnosticCapture)gpuNormalDiagnosticRequested=false;' in w and 'debug==1&&gpuDiagnosticArmed&&gpuDiagnosticCaptures<4' in w and 'if(world->diagnosticCaptureInLastRender()){' in r,
 'capture activation is creation-only':r.count('logf("NATIVE capture active=')==1 and 'if(captureReason){\n            target->setNativeCaptureDiagnostic(true);' in r,
 'canonical source membership is established at construction, with no silent private fallback':
   'world=std::make_unique<WorldRenderer>(ext,gpuScene,(sizeof(void*)==4&&native)||dxvkX86);' in constructor and 'autoBump=std::make_unique<NorthlightAutoBump>(ext,gpuScene);' in constructor
   and w.count('gpuScene->attach(replaySnapshots)')==1 and 'throw std::runtime_error("Cannot join world capture sources")' in w
   and fp.src('auto_bump_renderer.h').read_text().count('gpuScene->attach(deferredSnapshots)')==1
   and 'throw std::runtime_error("Cannot join material capture sources")' in fp.src('auto_bump_renderer.h').read_text(),
 'material recording requires the sampled Diagnostics-dependent RenderProfile gate':r.count('materialProfile->beginFrame(')==1
   and 'const bool profiling=world&&NorthlightQuality::renderProfile(world->surfaceSettings());' in r
   and 'materialProfile->beginFrame(frame,profiling&&NorthlightRenderThreadProbe::sampleFrame(frame),profiling);' in r
   and 'bool recording()const{return active;}' in mp and 'endFrame();if(fullScene&&timeline)' in mp
   and 'if(!sample)return;active=true;' in mp and 'active=false;parent=nullptr;' in mp,
 'lighting clock only samples with diagnostics':'int64_t lightingClock=profileSampled()&&captureFrequency.QuadPart>0?QpcClock::now():0;' in w,
 'CpuScope timings use sampled()':cpu_scopes_sampled(r),
 'AO blur scope predicate requires an active sampled GPU profile':
   contact.count('const bool timeAOBlur=gpuProfile->recording()&&cpuClockAvailable;')==1
   and re.findall(r'CpuScope timing\(([^;]+)\);',contact)==['timeAOBlur?&aoBlurSetup:nullptr','timeAOBlur?&aoBlurSubmit:nullptr']
   and '{width,height,ssaoView?0u:aoMethod,ssaoView||contactAO,linearHdr,fold,cpuFrequency.QuadPart>0,contact[1][3],contact[2][0]}' in r
   and 'bool recording()const {return timing()&&!slots_[active_].candidate;}' in fp.src('gpu_profile.h').read_text(),
 'world capture: raw sample frame in, diagnostics gated inside':(lambda route:
   len(re.findall(r'world->capture(?:UP)?\([^;]+;',route))==2
   and route.count('inline constexpr bool constantCheckFrame(unsigned frame){return frame%120==0;}')==1
   and all(re.search(r',vs,constantCheckFrame\(frame\),NorthlightRenderThreadProbe::sampleFrame\(frame\)(?:,bounds,&source\.mesh,source\.declaration,&source\.pose,&source\.bank)?\);$',call) for call in re.findall(r'world->capture(?:UP)?\([^;]+;',route))
   and route.count(',vs,constantCheckFrame(frame),NorthlightRenderThreadProbe::sampleFrame(frame),bounds,&source.mesh,source.declaration,&source.pose,&source.bank);')==1
   and w.count('constantSelfCheck=selfCheck;sample=sample&&NorthlightDiagnostics::enabled();')==2)(fp.src('draw_capture_route.h').read_text()),
 'constant self-check keeps its own cadence and samples profile counters independently':
   '},readFloatRows,sample?&constantEpochProfile:nullptr,constantSelfCheck,constantSelfCheckState,readFloatRows,borrowFloatRows))' in w,
 'GPU timestamp queries only when on':'if(diagnostics())gpuProfile->beginFrame(frame,NorthlightRenderThreadProbe::sampleFrame(frame))' in r and 'if(diagnostics()){gpuProfile->poll();if(gpuSceneProfile)gpuSceneProfile->poll();}' in r and 'if(gpuSceneProfile&&diagnostics())gpuSceneProfile->beginFrame(frame,' in r,
 'async memory sampler always on (memory guard), periodic line only when on':'try{memoryDiagnostics=std::make_unique<NorthlightMemoryDiagnostics::Sampler>(&queryAddressSpace);}' in r and 'if(diagnostics())try{memoryDiagnostics=' not in r and 'if(decision.report&&diagnostics())logf("MEMORY frame=' in r and 'else if(diagnostics())logf("MEMORY sample failed' in r,
 'frame interval sampling uses the explicit gate and excludes diagnostic frames':'if(!diagnosticFrame&&frameIntervalsEnabled()&&QueryPerformanceCounter(&intervalTick)&&frameIntervals.sample(' in r,
 'benchmark interval opt-in does not enable render diagnostics': 'return diagnostics()||intervalOnly;' in r and 'std::getenv("NORTHLIGHT_FRAME_INTERVALS")' in r,
 'mirror audit stays functional (ungated)':'mirrorAuditSchedule.afterWorldCapture(frame,' in r and not re.search(r'diagnostics\(\)[^;]*mirrorAuditSchedule',r),
 'command stream: the periodic CSTREAM line and the state audit only when on; the other CSTREAM lines are capped errors (via the options.log lambda, whose logf is labelled %s)':(lambda t:
    'if(audit&&diag&&frames%sampleEvery==1)runAudit();' in t and 'if(diag&&log&&frames%sampleEvery==0)cstreamLine(frames);' in t and t.count('cstreamLine(')==2
    and 'const bool diag=diagnostics&&diagnostics();' in t and 'options.diagnostics=&NorthlightDiagnostics::enabled;' in r and 'deadLogged_<8' in t and 'AttachThreadInput(' not in t)(fp.src('replay_thread.h').read_text()),
 'Diagnostics read once at quality load':'NorthlightDiagnostics::configure(quality.diagnostics!=0);' in w,
 'fate tracker: Diagnostics=0 wins':'shadowFateDiagnostics=NorthlightQuality::shadowFate(quality);' in w,
 'streaming phase clocks gated':'const bool on=NorthlightDiagnostics::enabled();' in fp.src('streaming_phase_profile.h').read_text(),
 'no PERSISTENT lines left (the persistent casters retired in 0.3.172)':all('PERSISTENT' not in fp.src(f).read_text() for f in FILES),
 'RenderProfile needs Diagnostics (its log gates count as diagnostics gates)':'inline bool renderProfile(const Settings& s){return s.diagnostics&&s.renderProfile;}' in fp.src('quality_settings.h').read_text(),
 'near capture reserve counters only on the sampled MODEL frame capture line':(lambda t:t.count('nearAdmitted=%u nearBytes=%zu nearRefused=%u nearSelf=%d nearReserve=%zu')==1
   and 'if(captureSampled)logf("MODEL frame capture skinnedCandidates=' in t[t.rindex('\n',0,t.index('nearAdmitted=%u')):t.index('nearAdmitted=%u')])(w),
 'RIGID event lines (0.3.173): Diagnostics only, rate-limited and capped; recording off otherwise':(lambda t:t.count('deferLogf("RIGID event ')==1
   and 'if(NorthlightDiagnostics::enabled()){rigidMemory.takeEvents(rigidEvents);' in t and 'rigidMemory.events(NorthlightDiagnostics::enabled());' in t
   and 'if(!rigidEventTokens||rigidEventLines>=RigidEventLines){++rigidEventSuppressed;continue;}' in t)(fp.src('world_rigid_memory.inl').read_text()),
 'celestial mask counters (0.3.175): on the gated CELESTIAL line, the clock only with RenderProfile':(lambda t:'const int64_t started=NorthlightRenderThreadProbe::profiling()?QpcClock::now():0;' in t
   and 'if(NorthlightDiagnostics::enabled()&&(!m.lastLog||now-m.lastLog>=10000)){m.lastLog=now;' in t)(w),
 'point/envelope diagnostics gated and sampled once per rendered frame':(lambda t:t.count('const bool diagnostics=replayBoundsDiagnosticSample();')==2 and 'bool pointDiagnosticFrame()const{return frames==0||frames%120==0;}' in t and 'if(!NorthlightDiagnostics::enabled()||!pointDiagnosticFrame()||(replayBoundsLogSeen&&replayBoundsLogFrame==frames))return false;' in t)(fp.src('world_shadow_bounds.inl').read_text()),
}
for name,ok in checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(checks.values()),[name for name,ok in checks.items() if not ok]
print('PASS Diagnostics=0 audit of periodic logs, explicit probes and bounded events')

# 0.3.176 (U0/S0): no log write inside the selection and upload effects buckets. From the start of
# WorldRenderer::render() to its Upload mark (the selection span, then the upload span), every
# function reachable by an unqualified call (member functions of the world renderer's files; calls on
# other objects and namespaces excluded) is searched for logf(. Early exits (blocks ending in
# return false) are excluded: they never reach the Upload mark, so their time rolls into a later
# bucket. Allow errors, one-off events and explicitly checked diagnostic probes. The sampled lines (MODEL GPU
# cache/bulk/policy/clears, MODEL shadow actors/selection, RIGID memory/event, WORLD actor packets)
# are deferLogf, written by flushDeferredLogs() from endFrame(). Counterfactual: with deferLogf
# turned back into logf the audit must find those lines.
SPAN_FILES=['world_renderer.h','world_shadow_experiment.inl','world_point_rendering.inl','world_shadow_bounds.inl','world_replay_probe.inl','world_replay_upload.inl','world_rigid_memory.inl','world_diagnostics.h']
SPAN_ALLOWED={'JOBS workers':'start-up: the replay worker pool starts once','JOBS unavailable':'start-up: the failed worker startup is latched','WORLD elided page missed':'capped error: first 12 staging misses per session, rebuild without page elision','PREPARE worker':'0.3.177: watchdog (at most 5 a session) / record exception (first 4)','WORLD DISABLED':'error (check())','GEOMETRY MEMORY':'warning: allocation deferral','WORLD pending mesh released':'event (0.3.156)',
 'GI_ACTOR_CAPTURE present=':'diagnostics gated parity capture',
 'GI_ACTOR_REQUEST present=':'diagnostics gated fixed-clock request',
 'WORLD native replay provision vertexMiB=':'diagnostics gated buffer allocation',
 'WORLD live terrain slow tick=':'slow upload warning with diagnostic driver timing',
 'WEATHER supplemental shelter worker unavailable':KEEP['WEATHER supplemental shelter worker unavailable'],
 'REPLAY_GEOMETRY_STAGING ':KEEP['REPLAY_GEOMETRY_STAGING '],
 'REPLAY_GEOMETRY_CHECKPOINT ':KEEP['REPLAY_GEOMETRY_CHECKPOINT '],
 'WORLD HDR material combinedAvailable=':'one-off capability event: combineTried_ is set before shader creation',
 'WORLD scene targets deferred:':'warning: partial scene allocation rolled back, logged at most once per minute',
 'WORLD screen resources deferred:':'warning: partial screen allocation rolled back, logged at most once per minute',
 'WORLD regional fog deferred:':'warning: fog upload rolled back, logged at most once per minute',
 'WORLD actor fog integration ':'one-off per resource creation: supported fog shader variant',
 'WORLD GPU diagnostic directory=':'explicit diagnostic capture only; excluded from FPS and capped at four',
 'WORLD GPU_CAPTURE_ATTEMPT ':'explicit diagnostic capture only; excluded from FPS and capped at four',
 'SHADOW experiment selection allocation failed':'error','WORLD streaming retry':'capped error','WORLD staged mesh committed':'event: one per commit','WORLD mesh pool trimmed':'rare event: after 3 consecutive commits with >16 MiB idle pool surplus',
 'WORLD fog clouds disabled':'one-off error per device (0.3.199): optional shader creation failed','WORLD fog temporal disabled':'one-off error per device (0.3.199): optional shader creation failed','WORLD actor shadow map disabled':'one-off error per device (0.3.209): optional shader creation failed',
 'WORLD pressure reset replay fence retry':'capped error: diagnostics only, first three Reset fence failures',
 'GI probe blend texture unavailable':'one-off warning (0.3.197: static once flag)'}
SPAN_DEFERRED=['MODEL GPU cache','MODEL bulk sharing','MODEL GPU policy','MODEL GPU clears','MODEL shadow actors','MODEL shadow selection','RIGID memory','RIGID event','WORLD actor packets']
KEYWORDS={'if','for','while','switch','return','catch','sizeof','defined','decltype','static_assert','alignof','noexcept','do','else','try','new','delete'}
def uncomment(t):return re.sub(r'/\*.*?\*/','',re.sub(r'//[^\n]*','',t),flags=re.S)
def span_logs(texts):
    defs={}
    for t in texts:
        for m in re.finditer(r'\b([A-Za-z_]\w*)\s*\(([^;{}()]*(?:\([^;{}()]*\)[^;{}()]*)*)\)\s*(?:const\s*)?(?:noexcept\s*)?(?:->\s*[\w:<>*&\s]+)?\{',t):
            pre=t[max(0,m.start()-200):m.start()]
            if m.group(1) in KEYWORDS or not re.search(r'[\w>*&]\s*$',pre) or re.search(r'(=|return|,|\()\s*$',pre):continue
            i=m.end()-1;depth=0
            for k in range(i,len(t)):
                depth+=(t[k]=='{')-(t[k]=='}')
                if depth==0:break
            defs.setdefault(m.group(1),[]).append(t[i:k+1])
    w=texts[0];a=w.index('{',w.index('bool render(IDirect3DSurface9* targetSurface'));b=w.index('bucket(NorthlightEffectsBuckets::Upload);',a)
    root=re.sub(r'\{[^{}]*return false;\s*\}','{}',w[a:b])
    seen=set();stack=[root];logs=set()
    while stack:
        body=stack.pop()
        logs.update(re.findall(r'\blogf\(\s*"([^"]{0,60})',body))
        for m in re.finditer(r'(?<![\w.>:])([A-Za-z_]\w*)\s*\(',body):
            if m.group(1) in defs and m.group(1) not in seen:seen.add(m.group(1));stack.extend(defs[m.group(1)])
    return logs,seen
texts=[uncomment(fp.src(f).read_text()) for f in SPAN_FILES]
logs,reached=span_logs(texts)
print(f'U0/S0 span audit: {len(reached)} functions reachable in the selection and upload spans')
for fmt in sorted(logs):print('  SPAN LOG',fmt,'--',next((v for k,v in SPAN_ALLOWED.items() if fmt.startswith(k)),'NOT ALLOWED'))
bad=[fmt for fmt in logs if not any(fmt.startswith(k) for k in SPAN_ALLOWED)]
counter,_=span_logs([t.replace('deferLogf(','logf(') for t in texts])
missed=[k for k in SPAN_DEFERRED if not any(fmt.startswith(k) for fmt in counter)]
ra=source_text(fp.src('renderer.cpp'));ao=ra.index('NorthlightContactAO::render<CpuScope>')
end_start=w.index('void endFrame(bool retainPool=true,unsigned rendererFrame=0){')
before_flush=w[end_start:w.index('flushDeferredLogs();',end_start)]
span_checks={
 'lighting clock only samples with diagnostics':'int64_t lightingClock=profileSampled()&&captureFrequency.QuadPart>0?QpcClock::now():0;' in w,
 'U0/S0: no unclassified log calls in the selection and upload spans':not bad,
 'U0/S0: parity probes and buffer allocation require diagnostics':
   re.search(r'if\(NorthlightFrameParityClock::enabled\(\)&&NorthlightDiagnostics::enabled\(\)\)\s*logf\("GI_ACTOR_CAPTURE ',w)
   and re.search(r'if\(fixedGiActorClock&&NorthlightDiagnostics::enabled\(\)\)\s*logf\("GI_ACTOR_REQUEST ',w)
   and 'if(NorthlightDiagnostics::enabled())logf("WORLD native replay provision ' in w,
 'U0/S0: weather worker failure is latched':
   'if(weatherShelterUnavailable)return false;' in w
   and 'weatherShelterUnavailable=true;logf("WEATHER supplemental shelter worker unavailable' in w,
 'U0/S0 counterfactual: the sampled lines are reachable there when not deferred':not missed and {'selectShadowReplays','uploadReplay','rigidMemoryInject','finishActorScene','uploadLiveTerrain'}<=reached,
 'U0/S0: the proxy has no log line from the AO mark to world->render()':('logf(' not in contact[contact.index('effectsBuckets.mark(Bucket::AO);'):]
    and 'logf(' not in ra[ao:ra.index('world->render(',ao)]),
 'U0/S0: deferred lines follow only frame and equipment bookkeeping':
   before_flush.replace('        skyBackgroundDrawn=false;\n','').rstrip()=="""void endFrame(bool retainPool=true,unsigned rendererFrame=0){
        if(updateFrame){
            if(!updateFrame->n[Updates::Stage])updateFrame->build=committedBuildId;
            updateFrame->generation=meshGeneration;
            updateFrame->request=active?active->requestId:0;updateFrame->serial=uploadedSerial;
            updateProfile->finish();updateFrame=nullptr;
        }
        gpuDiagnosticFrame=false;
        equipmentBankAudit={};equipmentDrawAudit={};
        if(equipmentLightsOn()){equipmentLights.nextFrame();equipmentCapture.nextFrame();particleLights.nextFrame();NorthlightParticleUploads::cache().nextFrame();}""",
}
for name,ok in span_checks.items():print(('PASS ' if ok else 'FAIL ')+name)
assert all(span_checks.values()),(bad,missed)


# Recovery errors remain bounded even when the Reset fence never succeeds.
assert 'NorthlightDiagnostics::enabled()&&resetReplayFailures<=3' in source_text(fp.src('world_renderer.h'))
