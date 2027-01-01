# Development

Run commands from the repository root. Start with [the architecture map](architecture.md) when changing runtime ownership or pass dependencies.

The [x64 Direct3D 11 guide](x64-d3d11.md) covers the add-on build, package, hardware image test and stock client fixture.

[WowClient64 notes](wowclient64-client-notes.md) map the x64 client's backends to the Northlight route for each, list the client settings Northlight needs, and flag client features that overlap Northlight's.

## Renderer integration paths

Know which integration path a change targets before editing shared code:

- x86 D3D9 proxy (`python scripts/build_renderer.py`) for 3.3.5a `Wow.exe`.
- x64 D3D9 proxy (`python scripts/build_renderer.py --x64`, output in
  `out/x64-proxy/`) for `WowClient64.exe -d3d`, on system D3D9 or DXVK.
- x64 D3D11 ReShade add-on (`src/d3d11/`, `python scripts/build_d3d11.py`)
  for `WowClient64.exe -d3d11`.
- Vulkan layer (`src/vklayer/`): `python scripts/package_vulkan_layer.py`.
- Source-linked x64 Vulkan client (`scripts/integrations/wowdecomp/`).

Implement new visual effects across all five paths. Put the effect math and
activation rules in shared helpers. Each backend supplies the resource
bindings, projection and sampling that its graphics API requires.
For example, [`contact_shadows.hlsli`](../shaders/contact_shadows.hlsli)
defines the same trace for HLSL and GLSL. Check the host connections with
`test_shared_effect_helpers` and rebuild the embedded D3D9 shaders.

Follow the [Windows build approval rules](../AGENTS.md#windows-builds).
Inside the Windows sandbox, Zig 0.15.2 fails with
`error: Unexpected`, even for `int main(){return 0;}`.

## C++ conventions

- Prefer RAII (tying resource lifetime to an object), `std::unique_ptr`, and non-owning views such as `std::span` and `std::string_view`. Never introduce raw owning `new` or `delete` or return a view to a temporary.
- Use `#pragma once` and prefer forward declarations in headers. Keep heavy platform and API includes in `.cpp` files.
- Fix the first compiler error before chasing cascading template errors. Keep warnings visible by fixing the cause and avoiding suppression with pragmas or casts.
- Match existing naming and formatting. Preserve unrelated formatting and existing include order.
- Zero-initialize C, Win32, and Vulkan structs with `{}` and preserve their exact field layouts. Use `std::bit_cast` or `memcpy` instead of pointer casts when reinterpreting bytes.

## In-game inspection

**Performance → Cost by family** shows CPU and GPU milliseconds per family.
Expand a row for individual passes. Repeated passes with the same name in
one family add up within a sample. A fused shader has a single time for all
the work it does. **Reset** clears family and pass peaks. A pass that stops
running retains its peak until reset. HDR bloom belongs to **HDR and
presentation** on all renderers. SDR bloom stays with AO.

The shared monitor includes the frame graph, 1% and 0.1% lows, hardware
readings when available and a compact HUD. D3D11 selects the adapter by its
DXGI identifier and excludes background and capture frames. **Reset samples**
clears the frame history and the current panel's peaks.

The CPU column measures host work. GPU timestamps arrive asynchronously and
can refer to an earlier frame. `n/a` means that no measurement was available.
Do not add CPU and GPU time together. Timed GPU passes can overlap, and
their sum can differ from an elapsed GPU interval. Partial samples indicate
missing measurements. The panel groups each renderer's own passes, so the
same effect can appear in different combinations on different backends.

**Ctrl+Shift+F12** cycles through shadows, GI, fog volume, normals, SSAO, and
the regular scene in the proxy and source-linked Vulkan client. Each view
requires Northlight effects to be enabled.

- **Normals** encodes world-space XYZ in RGB, including captured M2 normals.
  The sky is black.
- **SSAO** displays the filtered occlusion factor in grayscale. White means
  unoccluded. The view runs SSAO even when Contact AO is off or another method
  is selected.

**Ctrl+Shift+F4** captures up to four textured UI draws with distinct stage-zero
textures. Reports, geometry, and shader inputs go to a session under the
client's diagnostic directory.

For world-light testing, the [catalog](world-light-catalog.md) lists decisions
and recorded checks. Use `python scripts/plan_world_light_review.py --help` to
plan capture batches and `python renderer/world_lights_builder.py --help` to
rebuild the runtime cache from the current client assets.

**Northlight → Renderer → Draw distance (yards)** previews the world far clip
on supported x86 and x64 D3D9 clients. Choose **Game default** at the left end
or select 250 to 10,000 yards in steps of 250. Save to keep the distance in
`northlight-renderer.ini`. An enabled checkbox from an older version loads as
10,000 yards.

## Layout

| Path | Contents |
|---|---|
| `src/<group>/` | DLL sources, grouped: `proxy` (the D3D9 proxy and device mirror), `vklayer` (the Vulkan layer for the stock x64 client), `core` (settings, memory, logging, profiling), `world`, `replay`, `shadows`, `gi`, `lights`, `sky`, `water`, `gamedata` (tables derived from the game's MPQs), `generated` (headers written by the generators and shader compilers; do not edit) |
| `shaders/` | `*.hlsl` and their `*-shader-build.json` manifests; `shaders/compiled/` holds the compiled `<Entry>.bin` and `.bin.asm` |
| `scripts/` | `build_renderer.py`, `build_environment.py`, `generate_*.py`, `run_tests.py`, `check_layout.py`, `pe_normalized_hash.py`; `scripts/shaders/` holds the shader compilers (`compile_*_shaders.py`, `compile_shaders.cpp`, `disassemble_*.cpp`) |
| `renderer/` | `windows-package/`, `mac-package/`, `linux-package/`, the player installer `northlight_install.py`, the pipeline and packaging tools (`world_*_builder.py`, `extract_*.py`, `migrate_mac_proxy.py`, `build_packages.py`, `package-pins.json`, ...) and the built `frd9.dll` |
| `tests/gpu/` | Python entry points for `python scripts/run_tests.py --suite gpu` |
| `tests/` | test runners (`test_*.py`), native tests (`test_*.cpp/.h`), release validators (`validate_*.py`, `verify_*.py`) |
| `tests/support/`, `tests/fixtures/` | d3d9.h/windows.h shims for native builds; the archived baselines (old sources of this project, digests) that tests compare against. Real client data (shaders, doodad placements) is read from your client by `tests/client_fixtures.py`, never stored |
| `northlight_paths.py` | the only place that knows where the client, toolchain and outputs are |
| `client-config/` | factory profile `.ini` files for packages and settings reset; personal client profiles may differ |
| `*.py` (top level) | the art layer (MPQ patch) builder `build_art_layer.py` and its steps, `mpq.py`, `client_archives.py`, `renderer_status.py` (install/uninstall on macOS) |
| `out/`, `.local/out/` | ignored build and test output. `northlight_paths.py` resolves the configured output directory |

`tools/` and `backups/` are local and untracked.

The test runner streams each test's output to one log and removes the test's
private OS temporary directory on exit. Write evidence that should outlive
the test to `fp.output_dir()`. The
[Northrend harness](northrend-baseline.md) uses a reusable client stage and
removes per-attempt caches and replay scratch by default.

For the local Forever extraction, missing import fields and preserved research
artifacts, start with [the Forever data audit](forever-data-audit.md).
For the installed build, material/shadow optimizations and old `.local` copies,
see [the integration audit](integration-audit-20261113.md).
For each installed runtime file and its delivery/generation path, see
[the release payload audit](release-payload-audit.md).
For the Northrend lighting switches, streaming gaps and GPU regressions, see
[the lighting investigation](lighting-streaming-20261114.md).
For the latest gameplay profile and image-checked shader experiments, see
[the performance investigation](performance-20261114.md).
For the subsequent CPU source-reuse change and local-session baseline, see
[material admission snapshot reuse](cpu-source-reuse-20261114.md).
For character-shadow CPU costs and removed runtime profiling experiments, see
[the shadow profiling audit](shadow-profile-cleanup-20261114.md).
For the crypt captures, authored-lighting GI blend, lamp/fog fixes and normal
snapshot handoff, see [the lighting and shadow review](lighting-shadow-review-20261114.md).
For precipitation inside the crypt and the world-space shelter field, see
[the weather roof regression](weather-roof-20261114.md).
For the later weather-toggle profile, exact roof-cell reuse and unshipped GPU
experiment, see [weather cost and shelter reuse](weather-cost-20261114.md).
The subsequent native-precipitation path and independent sky/godray controls are
described in [celestial controls and weather ownership](celestial-controls-20261114.md).
For the subsequent gameplay profile and eliminated empty HDR-sky work, see
[empty HDR sky work](empty-hdr-sky-20261114.md).
For the next capture profile and rigid-range/grass packet optimizations, see
[material CPU capture](material-cpu-20261114.md).
For the next whole-pipeline profile, warm-cache evidence and deferred state-block
comparison, see [cache and deferred work](cache-deferred-20261115.md).
For the complete offline shader inventory, unused packaged resources and the
measured GI optimization, see [the shader audit](shader-audit-20261115.md).
For the supplied town/ziggurat and Zangarmarsh logs, queue stalls and sparse
buffer caching, see [the QA performance review](qa-performance-20261115.md).
For the runtime cache inventory, remaining churn and mixed-size material upload
reuse, see [the cache inventory](cache-inventory-20261115.md).
For the subsequent focused shadow profile, terrain classification cache and
copied Forever shader evidence, see [the shadow pipeline review](shadow-pipeline-review-20261114.md).
For the supplied inn/tower captures, room lighting overrides, four-lamp blend
ownership and timing limits, see [the interior lighting review](interior-lighting-20261116.md).
For the subsequent snow/tavern captures, missing material admission, smooth
ground normals and rejected shadow geometry, see [materials and local shadows](materials-and-local-shadows-20261116.md).
For the latest effect/capture profile, RAM/GPU ownership and count-pressure
optimization, see [effects and capture cost](effects-and-capture-cost-20261117.md).
For range-based VB/IB invalidation, model/terrain capture and the controlled
capture comparison, see [range capture](range-capture-20261117.md).
For geometry-alias proofs, current-pose reuse and native-cache maintenance,
see [CPU capture stages](cpu-capture-stages-20261117.md).
For CPU/GPU ownership, GPU-owned height fields and retained CPU consumers,
see [CPU/GPU ownership](cpu-gpu-ownership-20261117.md).
For cold snapshot copies and shared declaration lookup,
see [pipeline buffers and lookup](pipeline-buffers-20261117.md).
For repeated failed-material work and exact negative-cache keys,
see [material refusal cache](cache-refusals-20261117.md).
For hardware GPU BVH/GI experiments, visible differences and device lifetime,
see [GPU BVH feasibility](gpu-bvh-prototype-20261117.md).
For the later disappearing effects and overdarkened interiors, see
[effect continuity and room fill](effect-continuity-and-room-fill-20261116.md).
For inn props darkened by probe occlusion while the walls kept their room fill,
and lantern sources left under the floor by an unpinned model variant, see
[inn props](inn-rigid-m2-room-fill-20261127.md).
For compact diagnostic sessions, lossless archive conversion and the current
buffer ownership audit, see [compact captures](compact-captures.md).
For the shared world/actor visibility filter and the remaining fine-cascade work,
see [the shared directional shadow review](shared-directional-shadows-20261114.md).
For the experimental common fine depth cascade and the complete old/new
CPU/GPU comparison, see [the common-cascade experiment](common-near-cascade-experiment-20261114.md).
For why the installer's world cache build was slow, the parallel continent parts and instance queue, the
8 GB memory measurements and the next candidates, see [world cache build speed](world-cache-build-speed-20261127.md).

## Requirements

For the rejected-probe, relight-cache and visibility-plane changes, see
[CPU GI optimization](cpu-gi-optimization-20261117.md).

- macOS on Apple Silicon is the primary development host. Windows can build the DLL with Zig
  and run Windows-native/GPU checks; other tests still need their declared host toolchains.
  Linux may work with zig, clang and Wine on `PATH`, but it is untested.
- Python 3.9 or newer; only the standard library is used.
- [zig 0.15.2](https://ziglang.org/download/) to build the C++23 renderer DLL for Windows x86 and x64.
- clang++ and c++ (Xcode command line tools) for the native tests.
- Optional:
  - a WoW 3.3.5a client (game data, world cache);
  - Microsoft's x64 `d3dcompiler_47.dll` 10.0.26100.9457, for the offline shader compilers
    (`scripts/shaders/compile_*_shaders.py`). Use `Redist\D3D\x64\d3dcompiler_47.dll` from the
    [Windows 11 SDK 10.0.26100.9457](https://learn.microsoft.com/en-us/windows/apps/windows-sdk/downloads)
    and copy it to `d3dcompiler_47-10.0.26100.9457-x64/` under `NORTHLIGHT_TOOLS` (default `tools/`).
    Alternatively, extract `fil3585cb2ea5db13cc0838f8d06b5c9679` from the
    [Microsoft SDK cabinet](https://download.microsoft.com/download/46742ab5-6592-4968-a793-129e7f3bc55a/KIT_BUNDLE_WINDOWSSDK_MEDIACREATION/Installers/61d57a7a82309cd161a854a6f4619e52.cab)
    and rename it to `d3dcompiler_47.dll`. The tools verify its SHA-256. macOS shader builds also require Wine.
    `--compatible-compiler` can use the previously accepted SDK 10.0.17134.12 DLL when the new DLL is absent.
  - StormLib, for reading MPQs;
  - the external archive and `backups/`, for differential tests against old versions.

## Build

```sh
python3 scripts/build_renderer.py           # -> renderer/frd9.dll
python3 scripts/pe_normalized_hash.py renderer/frd9.dll
```

For private desktop timing on native x86, use `python scripts/build_renderer.py --offscreen`.
Stage `renderer/frd9-offscreen.dll` and `renderer/frd9-offscreen.assets.bin` as
`d3d9.dll` and `northlight-assets.bin` in the benchmark runtime. For x64,
use `python scripts/build_renderer.py --x64 --offscreen` and stage the pair
from `out/x64-offscreen-proxy/`. The x64 D3D9 proxy resolves client fields
from the loaded EXE. The D3D11 add-on and stock Vulkan layer use the same
image inspection. None of these paths requires a client build catalog.
[Offline x64 client checks](#offline-x64-client-checks) cover all three paths.
See the [stress route](stress-route.md) for private desktop settings,
recovery checks and the separate Dalaran measurement. This variant
keeps the hidden HAL host needed by `--desktop private` and the normal
Present timing code. It omits the per-draw profiling probes. Use
`--profile-symbols` for diagnostic trials. The package check rejects both
variants. Use the same build mode for both sides of a comparison.

The default x86 tests (for example `tests/test_renderer_assets_dll.py`) load
`renderer/frd9.dll` and do not rebuild it. If one fails at startup (for example
`host.exe` exits 1 with `UNSUPPORTED BACKEND` in `northlight-renderer.log`),
first check that the DLL is current (compare the `BUILD identity built=` line in
the log with your last source change), then rerun `python3 scripts/build_renderer.py`
and the test. The `--x86-on12` and `--x64` test modes use `out/x86-on12-proxy/`
and `out/x64-proxy/` instead.

The DLL is delivered with `renderer/northlight-assets.bin`. Install both: the
resource file contains losslessly compressed shader bytecode, weather textures
with their existing mip levels, and the overlay font. The package builder refuses
a missing or mismatched pair. Developer/profile/stand variants write a separate
`<dll-stem>.assets.bin`, so they cannot replace the production resource file;
copy that file as `northlight-assets.bin` into the target game's root (the stand's
module folder). macOS keeps the resources in the game root even though its DLL
is installed under `mods/`.

To deliver the converted Forever atmosphere as well, pass
`--forever-atmosphere <path/to/forever-atmosphere.bin>` to
`python renderer/build_packages.py --platform windows --version <version>`.
The builder requires NFA2 with sky colors, records its hash/counts in BUILD-INFO,
and includes it in the ordinary install/rollback transaction. `verify_packages.py`
checks its framing, metadata and payload digest. Raw Forever research stays local;
the converted `.bin` is an explicit release input, not an implicit workstation file.
Expansion atmosphere/emissive rules and celestial profiles remain in the renderer
and packaged generators/configuration. They are not part of the map-0/1 NFA2 file.

`scripts/build_renderer_assets.py` builds the bundle and lightweight array-access
headers under the configured output directory. Original generated headers remain
the byte-for-byte reference for offline compilation and tests. The build puts its
resource headers first on the include path. No shader source, bytecode, texture
resolution, mip level or rendering quality is changed by packing.

Zig 0.15.2 does not forward GNU `--gc-sections` to its COFF linker. The build records
the pinned driver's actual link command and repeats that inexpensive link with
`/OPT:REF /OPT:NOICF`. This removes unused code while retaining the separate PDB
and distinct function addresses. Compilation remains `-O2`; global `-Os` is not
used without matched performance evidence. Link diagnostics and the map are saved
under the configured output root. The driver runs in a temporary directory there
with the caller's cache paths resolved before changing directories, so its printed
COFF inputs are absolute even when the caches live inside the checkout.

The build first runs the layout check (nothing back at a pre-move path, unique basenames). On
Windows it also compiles a minimal C++ file before starting the renderer build. Zig 0.15.2
can report `error: Unexpected` inside a restricted execution sandbox, even with fresh local
caches. Run Windows builds and native/GPU tests outside that sandbox through the normal
approval mechanism; a failed compiler check saves its diagnostics to `<out>/build-preflight.log`.

The build regenerates the forwarding headers in `src/generated/`. It checks every `shaders/*.hlsl` against its
`*-shader-build.json` and refuses to build if a shader changed without a recompile. The raw
DLL bytes depend on the build directory, because the PDB paths feed the build ID. Compare builds
with `pe_normalized_hash.py`, which zeroes only those fields.

After editing a shader, recompile it (Microsoft's compiler under Wine, natively on Windows; nothing
touches the game):

```sh
python3 scripts/shaders/compile_world_shaders.py   # or compile_shaders, compile_local_light_shaders, ...
```

After changing a shared `world_effects_*.hlsl` module, run all three affected
compilers. Their manifests record the complete local include tree.

```sh
python3 scripts/shaders/compile_world_shaders.py
python3 scripts/shaders/compile_shadow_transition_shaders.py
python3 scripts/shaders/compile_fog_volume_shaders.py
```

A compiler writes `shaders/compiled/<Entry>.bin` and `.bin.asm`, `src/generated/*_compiled_shaders.h`
and the `shaders/*-shader-build.json` manifest. Every shader uses the one toolchain in
`scripts/shaders/shader_compiler.py` (IEEE strict, O3; Wine's builtin compiler is refused).
`build_environment.py` keeps the Wine prefix outside the client folder.

### Server-spawned objects in the world cache

Shop signs, notice boards and similar decorations are gameobjects that the
server places. They are not in the map files. Without help, their sun shadow
exists only while the game draws the object, so a sign's shadow disappears when
the sign is off screen. The scene builder therefore also places these objects
from `renderer/server-spawns.tsv`. That file lists 4,799 static generic
gameobjects (type 5) on the four continents, excluding event and pooled spawns.
Each line has the guid, map, display id, position, rotation and scale. Models
come from the player's own `GameObjectDisplayInfo.dbc`.

- `install_world_cache.py` uses the shipped file by default. Players need no
  server checkout.
- `--server-spawns SOURCE` replaces it with another TSV or an AzerothCore
  checkout. Use this for a server with custom spawns. The installer passes the
  option to the scene step only.
- Regenerate the shipped file after an AzerothCore database update:

  ```sh
  python3 renderer/server_spawns.py --server-core <azerothcore-wotlk checkout>
  ```

  The file reads only the base dump in `data/sql/base/db_world`; the updates
  folder is not applied.
- The scene digest hashes the spawn rows, not the source path. A regenerated
  file with unchanged rows rebuilds nothing; changed rows rebuild the scene and
  its lights and fog.
- The data is AzerothCore's, under GPL-2.0 (`licenses/azerothcore-spawns.txt`,
  shipped in the packages).
- Inspect the result with `python3 scripts/probe_static_casters.py`, which lists
  the cache casters near a point. Server objects have uids with bit 63 set.

Background and in-game results: [sign static shadows](plans/sign-static-shadows-20261214.md).

## Settings by task

The settings catalog in `src/overlay/settings_index_catalog.h` supplies page membership,
labels and visibility for the shared panel and the ReShade host. The renderer filters
unsupported fields first. **Advanced** applies to the whole session, including search,
pins and navigation history. It adds **Performance** and **Diagnostics** when supported.
To capture an effect, select the target in **Diagnostics** and press **Capture**.

On first open, the shared panel walks through three steps.

1. Preview Performance, Balanced or Quality. **Continue** opens the next step
   without writing settings or marking setup complete.
2. Under **Sky & lighting**, pair **Default** or **Forever** with a **Colour correction**
   profile. **Default** uses the local regional settings. **Vibrant** and **Atmospheric**
   appear when their preset files are installed and valid. **Saved** restores a
   custom profile that was active when setup opened. This is the same `[Appearance]`
   `Palette` setting as **Appearance preset** in Overview. **Back** keeps the preview.
   **Save and continue** commits the quality preset, sky and profile together.
   Other overrides stay intact and disabled effects stay off. Hosts without a sky
   style control omit this step and save the quality preset on **Continue**.
3. The last screen shows the shortcut for reopening settings.

**Skip** appears on the first step only with previous custom settings in
`northlight-quality.ini` or `northlight-renderer.ini`. The shipped templates,
installer backend selection and automatic HDR defaults do not count as edits.
Skip discards the preview and goes straight to the shortcut. Closing the menu
before confirming discards the preview and leaves setup unfinished.

D3D9 and Vulkan use the settings service to preview changes at a frame boundary.
Some lighting settings, including GI distance and rays per probe, require a restart
to match the saved preset. ReShade uses the D3D11 resource reload path with an
in-memory quality profile and regional appearance table. Leaving the Northlight
tab cancels its preview.

All hosts use the same installation-local acknowledgement file,
`northlight-introduction.done`. Remove it with the client closed to replay setup.
A failed settings save leaves setup open. If the acknowledgement cannot be written,
the menu still opens and setup can appear again at the next launch.

Select an existing custom appearance and enable **Advanced** to manage it on
**Overview**. Built-in appearances are protected. Changing the quality preset on
the full panel clears quality overrides after confirmation. Resetting sun, moon
and local highlights or shadow range across all regions requires a separate choice.

For a short support trace, note the current values of **Diagnostic logging** and
**Render profiling**. Enable both in **Diagnostics**, save and follow any restart
prompt. Reproduce the issue for 30 seconds. Restore the original values and save.
Check `northlight-renderer.log` in the client directory. Effect captures are stored
separately in `northlight-diagnostics`. Enable additional tracing keys only when
the investigation needs them and restore their original values after the run.

Nine settings are reserved for explicit configuration in the Quality section or the QA
launcher. The panel leaves their stored values alone during resets and preset changes.

- Draw routing uses `FrameDrawGates` and `StreamOcclusionLocal`.
- Experimental paths use `ColdLampBounds` and `ModelNormalSampleGrid`.
- Support tracing uses `DiagReplayProbe`, `ShadowFateDiagnostics`, `MemMap` and `SpellTrace`.
- QA recording uses `QaSceneCapture`. The save action remains available while recording.

## CPU workers on Windows

The D3D9 proxies, D3D11 add-on and Vulkan layer size CPU work from the
cores available to the game. With `ReplayJobs=1`, large batches can use up
to eight helpers. D3D9 splits mesh and shadow preparation, D3D11 splits
model decoding and lamp shadow work, and the Vulkan layer splits large
groups of triangles across helpers when building lamp shadows.

All four paths and the source-linked Vulkan client use the same indirect
lighting policy. With GI and replay jobs enabled and `GIThreads` left
unset, eight or more available physical cores allow two to four solver
threads. Unknown topology keeps the conservative defaults. On Balanced
and Quality, large lighting geometry builds can also use spare cores.
An explicit `GIThreads` value disables this extra scaling. Set
`GIThreads=1` for a serial probe solve. Set `ReplayJobs=0` to opt out
of automatic scaling and parallel batch preparation. Restart after
editing these keys under `[Quality]` in `northlight-quality.ini`.

## Windows x86 client engine modes

The 3.3.5a proxy reads `EngineMode` from the `[Renderer]` section of
`northlight-renderer.ini` before the backend starts. In the overlay, go to
**Overview > Game engine > Client engine optimizations**. Save and restart the
client. The setting is specific to the 32-bit proxy.

| Value | Behavior on the next launch |
| --- | --- |
| `off` | Skip 12340 engine patches, native distance and shadow overrides, and automatic CPU placement. The D3D9 proxy, rendering effects and command stream remain available. |
| `standard` | Use the existing engine optimizations. This is the default when the key is absent. |
| `accelerated` | Compare shader constants with SSE2 and expand eligible animated particle billboards on system D3D9 and DXVK. The packaged DXVK stream can also reuse compatible opaque model state, index material shaders and prefer a shared large L3 cache on supported dual-chiplet CPUs. |

Unknown values select `off`. The loader logs `ENGINE mode=` and, when
requested, `ENGINE math constants=`. The optimized routine validates the
entire client method. Unsupported code retains the original method. No
client executable is edited on disk. Off does not unload Northlight or
certify compatibility with a server's add-on policy.

On Windows, the verified x86 client with packaged DXVK and
`EngineMode=accelerated` also requests the following paths at startup.
Each has its own guard and falls back when the necessary inputs are absent.

| Work | Accelerated path | Disable before launch |
| --- | --- | --- |
| Particle motion and geometry | Schedule independent emitter lists on workers and validate each completed snapshot before use | `NORTHLIGHT_PARTICLE_GROUPS=0` |
| Dynamic buffer writes | Read a source once for the driver mapping and retained CPU copy | `NORTHLIGHT_M2_UPLOADS=0` |
| Equipment light lookup | Test nearby candidates in original order | `NORTHLIGHT_EQUIPMENT_BINS=0` |
| Equipment light comparison | Match four slots without sorting and reject dark lights before transforms | `NORTHLIGHT_EQUIPMENT_BANKS=0` |

Set `NORTHLIGHT_CROWD_DEFAULTS=0` and restart to disable these four
defaults while retaining earlier accelerated features. Explicit overrides
still apply. Setting any of `NORTHLIGHT_REPLAY_WORK`,
`NORTHLIGHT_M2_RECEIVER`, `NORTHLIGHT_DRAW_PACKETS` or
`NORTHLIGHT_M2_PRODUCER` also suppresses the four defaults for isolated
comparisons. For an integrated run leave these variables unset and use
`--engine-mode accelerated --replay-seconds 60` on the private x86 DXVK
crowd fixture with effects enabled. Check
`crowdDefaults=1` on the emitter startup line for policy selection and
check hook status separately. The device still requires verified direct
DXVK replay for uploads and equipment lights. Packet packing, physical
instancing, geometry loans and the particle material interpreter
specialization remain separate experiments.

In accelerated mode on the verified 12340 client, paged geometry builds
can use bounded worker scratch. The direct x86 DXVK path checks the
minimum index storage before attempting a skinned shadow capture. The
check can skip work only if the existing capture would reject it without
charging bytes, even after considering the near reserve. Set
`NORTHLIGHT_M2_INDEX_BUDGET=0` before launch to disable this check.
See [the stress route](stress-route.md) for paired timings and live audits.

In `accelerated` mode, the x86 proxy computes particle material sort keys
once per entry in each nontrivial additive group. It preserves the client's
heap decisions, including ties. Lists with only singleton groups already
have their final order. The previous sort handles unsupported layouts and
lists over 16,384 entries. The startup log reports `materialKeys=1` when
the client helpers match. Set `NORTHLIGHT_M2_SORT=audit` for a diagnostic
run that compares every sorted index and draws the client's original order.

The accelerated x86 DXVK path also reuses inputs for direct M2 draws.
A fused draw takes ownership of the color and depth surfaces after capture
succeeds. Sampler addressing comes from the current draw's device guard
only when both axes are known. A bound texture can select a resident model
normal map after the original version and age checks. Misses, pending maps
and stale entries follow the owning device read. For a state audit add
`--m2-receiver verify --replay-work direct` to an accelerated DXVK run.
The extra verification calls affect timings.

For a matched test use `scripts/benchmark_gameplay.py` with
`--case x86-dxvk` or `--case x86-native`, `--scene crowd512`,
`--effects 1 --present-intervals` and `--engine-mode` set to each value.
Keep the graphics, roster, backend DLL and camera fixed. Compare the
unmodified client separately with `--case stock-x86` and the same DXVK
backend, or omit `--backend` for system D3D9.

## Experimental Windows x64 D3D9 proxy

```powershell
python scripts/build_renderer.py --x64
python tests/test_renderer_assets_dll.py --x64
```

Copy `d3d9.dll` and `northlight-assets.bin` from `out/x64-proxy/` (under
`NORTHLIGHT_OUT` if configured) beside `WowClient64.exe` in a separate client
directory. Start the client with its D3D9 launcher, for example `WowClient64.exe -d3d`.
Check the loaded path in the client log and the `NORTHLIGHT X64 D3D9` and
`CreateDevice HRESULT` lines in `northlight-renderer.log`.

The x64 build defaults to system D3D9. For DXVK, explicitly select `Backend=dxvk`
and provide an AMD64 `dxvk_d3d9.dll` at the configured backend path.
Run `python tests/test_renderer_assets_dll.py --dxvk <path-to-x86-d3d9.dll>`
for the production x86 proxy. Add `--x64` and supply the AMD64 DLL for the x64
proxy. Use `--dxvk2 <path>` to exercise the packaged DXVK 2 selection.
Both tests verify the loaded backend path, device startup, presentation
and Reset. Omit `--dxvk` to exercise system D3D9 on the same architecture.
On a host without a display, `--factory-only` checks the selected backend,
the D3D9 factory, and startup with valid, missing and corrupt assets. Run the
full device test on a display to cover rendering and presentation.
For native HDR use `Backend=native`, `ExperimentalHDR=1`, and 1× MSAA. On a
Windows HDR display, `python tests/test_renderer_assets_dll.py --x64 --hdr`
checks native scRGB presentation across Reset. The production x86 proxy
supports the same single-sample native HDR output and direct INTZ depth.
Run the same test without `--x64` for the 32-bit device. Add
`--hdr10 --gpu-transfer` to require HDR10 and GPU transfer on either architecture.
Set `ExperimentalHDR=0` to use the classic system D3D9 presentation path. `python tests/test_settings_overlay_gpu.py --x64`
checks settings-panel pixels on a private FP16 surface with system D3D9.
If the active driver lacks the capabilities required by the effects, the x64
proxy leaves the device with the backend. Explicit calls to the D3D9Ex and 9On12
exports pass through to the backend. Native Vulkan uses its own renderer.
The x64 DXVK build uses `CommandStream` from `northlight-quality.ini`. Set
`CommandStream=0` to use direct submission for comparison. Native D3D9 supports the same command-stream switch on both architectures.
Both native proxies reuse unchanged model-normal replay bindings. With the
command stream enabled, geometry capture can read exact ranges from replayed
buffer uploads, including newly uploaded grass vertices. A small miss in a large
native dynamic buffer locks only the requested range. Unknown writes, memory
pressure and Reset invalidate the cached ranges. Both native proxy architectures
use the original draw for eligible streamed model-normal
MRT writes. Set `NORTHLIGHT_NATIVE_MODEL_NORMAL_MRT=1` or `0` to compare this
path on either architecture.
On x86 and x64, native D3D9 and packaged DXVK support the optional
`ModelNormalSampleGrid=1`. It uses private stencil bits to skip the
normal texels that lighting never reads. Diagnostic views request full coverage.
The native driver runs Reset and cooperative-level queries on the device creation
thread. With native HDR, `NativeHDROn12=1` (default, in the `[Renderer]` section)
requests D3D9On12 and GPU transfer to DXGI. Set `NativeHDROn12=0` to render
through the classic D3D9 driver and copy the HDR image through system memory.
Classic output locks the final render target directly when the driver supports
it and falls back to a staging surface when required. For the Photo Mode camera
benchmark, `gxFixLag=0` permits frames to overlap. This changes input queuing.
Use the same value and `CommandStream` setting in both profiles for comparisons.
Both paths present the selected HDR10 or scRGB format. The driver and the scene
determine which path has the shorter frame time. The Tideglass combo below supports the verified AMD64 client.
DXVK CommandStream selects GameScene instancing when Material detail
(`AutoBump`) is inactive. With Material detail active, eligible opaque M2
draws use the material MRT path. With `NORTHLIGHT_DXVK_INSTANCING=1` on
Windows DXVK streams with the 3.1.1 event payload, x86 and x64 can also
instance adjacent alpha-tested depth writers with blending disabled. The device must know all three states.
A change to the receiver stencil mark splits the group. Other draws retain
the usual material path. Live settings take effect at the next frame boundary.
`NORTHLIGHT_GAME_PALETTE=0` disables GameScene instancing. Values `1` and
`2` retain the forced palette and index-range experiments, respectively.

World lighting retains its separate model-normal demand. The experimental
switch also enables model-normal palette instancing with per-instance
vertex constants. Both optimizations are opt-in because fewer submissions
did not consistently reduce frame time. Set `NORTHLIGHT_NORMAL_PALETTE=0` to disable it, `1` to
pack only bone transforms, or `2` to allow the extra rows. The compact
shader wins ties. A different texture, sampler state, raster state, or
geometry range still splits the group.
With x64 DXVK, `CommandStream` and 1× MSAA, eligible opaque skinned models
write normals in the game draw by default. Use `NORTHLIGHT_X64_M2_NORMAL_MRT=0`
to compare against replay.
`RenderProfile` logs the MRT writes and the remaining CPU replay packets.
On Windows with DXVK 3.1.1 and CommandStream, eligible single-sample M2 draws
write material detail alongside game color in SDR and HDR on x86 and x64.
HDR fusion uses the legacy scene target. When hybrid normal MRT is active on
x86 or x64, the same draw can write model normals when a separate target slot
is free and the active material shader pair can carry the normal output.
Other material draws use normal replay. Expanded model lighting can share the material draw when the renderer can
prove and compile the combined vertex shader. The renderer can retain the
auxiliary material target while eligible deferred material batches borrow the
DF24 scene depth scratch. With shared scratch, draws that qualify for deferred
capture use that batch. Set `NORTHLIGHT_GAME_M2_FUSED_CAPTURE=0`
before launch to compare replay. `NORTHLIGHT_X64_HDR_M2_FUSION=0` also remains
available for HDR comparisons.
The AMD64 proxy locates the map, camera, view stack and outdoor light in the
loaded client. The shared x64 reader checks runtime types, decodes the client
accessors and verifies that the derived references point into the expected
image sections. If the camera layout cannot be verified, a recognized
building draw can still supply projection and depth
for Contact AO on the main target. `WORLD context validated` confirms camera
admission. With diagnostics enabled, `GI activated` reports the probe result
the renderer picked up.
The shadow provider takes over once its cascades are ready and restores the
client's configured exterior shadow quality when Northlight shadows are disabled.
Windows has standard installers for x86 and x64. Each installs a D3D9 proxy
and DXVK backends that match the target game's architecture.

For an isolated 32-bit comparison, `python scripts/build_renderer.py --x86-on12`
writes a standalone proxy and assets to `out/x86-on12-proxy/`. Use
`Backend=native`, `ExperimentalHDR=1`, windowed presentation and 1× MSAA.
The regular x86 build and this isolated build both honor `CommandStream`. The HDR device test is
`python tests/test_renderer_assets_dll.py --x86-on12 --hdr --gpu-transfer`.

## Stock x64 client: Vulkan layer

`src/vklayer/` is a Vulkan layer that injects Northlight into an unmodified
`WowClient64.exe -vulkan`. The Vulkan loader loads it for one process through
environment variables or the packaged `version.dll` stub. It captures the
world target and runs masked Contact AO and Horizon Haze after the world pass.
Build and start the development layer with the following commands.

[The Vulkan layer guide](x64-vulkan-layer.md) covers the current state, the
file-driven test loop, the code map, the client's frame layout and the next
steps.

## Source-linked Windows x64 client

See [Run Northlight Native Vulkan on Windows](native-vulkan.md) for the
complete build, launch and verification procedure.

The [wowdecomp integration patch](../scripts/integrations/wowdecomp/northlight-x64.patch)
targets [STRHercules/wowdecomp at dc9d0a5](https://github.com/STRHercules/wowdecomp/tree/dc9d0a529a98ae61cc624da5eba9d12371852a33).
It links Northlight into the client executable and loads D3D9 from Windows
System32. D3D9 is the default for this 3.3.5a build. Both D3D9 and the
client's D3D9Ex mode use the Northlight renderer and add a **Northlight**
button to the in-game video settings. Both modes can present scRGB through
D3D9On12. The installed x64 client also selects `-d3d11`, `-opengl` and
`-vulkan`. These options select the corresponding engine renderer.

With `CommandStream=1`, source-linked D3D9 and D3D9Ex copy the engine's
world and sky into each frame snapshot. Liquid type changes travel with the
draws that use them. An actual D3D9Ex factory rejects managed resources
at creation time so the engine can retry vertex and index buffers in the
default pool. The runtime unit outline shader belongs to the Gx pixel shader
list so shutdown releases it before unloading D3D9. Use `CommandStream=0`
to compare the same scene directly.

In source-linked D3D9 and D3D9Ex, the engine hands off its directional maps
once Northlight's cascades are ready. The world frame reports who owns the
maps. When Northlight relinquishes them, the engine rebuilds its own maps
at the configured exterior shadow quality. Diagnostic logs identify this
handoff with `NATIVE_SHADOW_PROVIDER` and `source=engine`.

Use an x64 Visual Studio Developer Prompt with a C++23-capable clang++ on PATH
or `NORTHLIGHT_NATIVE_CLANG` set to its executable. The static renderer is
compiled in C++23 mode with the MSVC ABI and DLL CRT. The usual Zig preflight
and shader checks also run. Configure this patch from a checkout that preserves
input bytes (`git clone -c core.autocrlf=false`). The pinned wowdecomp tree
omits the x86 sources in its vendored zlib-ng 2.3.3 directory. Restore
`arch/x86` in `ThirdParty/zlib-ng` from upstream zlib-ng 2.3.3 before configuring.

```powershell
python scripts/build_renderer.py --native-static
git -C <wowdecomp> apply <Northlight>/scripts/integrations/wowdecomp/northlight-x64.patch
cmake -S <wowdecomp> -B <wowdecomp-build> -G "Visual Studio 18 2026" -A x64 -DNORTHLIGHT_SOURCE_DIR=<Northlight> -DNORTHLIGHT_STATIC_LIBRARY=<out>/x64-native/northlight-native.lib -DWOWCLIENT_OUTPUT_OVERRIDE=WowClientNorthlight64 -DWOWDECOMP_RETAIL_ASSETS=ON
cmake --build <wowdecomp-build> --config Release --target WowClient XvidDecoder
```

For embedded Tideglass 0.2.0, use the same Northlight checkout as the static
library and client patch. For a downloaded 0.4.1 kit, use `source_commit` from
`BUILD-INFO.json`. Pass `-DNORTHLIGHT_TIDEGLASS_SHADER_DIR=<Northlight>/tideglass`
when configuring CMake. Keep the shared shoreline helpers in `src/water/`.
The Vulkan shader builder verifies the released shader bytecode against
its manifest. CMake uses the same checkout for the
`water.ini` parser. For sky and atmospheric tint in reflections, include
`shaders/compiled/WaterSkyGradient.bin` and
`shaders/world-shader-build.json` from that checkout.

Place the new executable, its client runtime files and the matching
`<out>/x64-native/northlight-assets.bin` beside a 3.3.5a `Data` directory.
Copy `client-config/appearance-presets/` beside the executable for the
Vibrant and Atmospheric options in the Northlight Overview page. Both
Vulkan SDR and HDR apply the regional colour tables before the interface.
For Tideglass, include the AMD64 water core and its two INIs from the x64
combo build. Launch `WowClientNorthlight64.exe` or pass `-d3d9ex` to select
the engine's D3D9Ex mode. The ordinary Northlight world cache and quality
settings use their existing formats.

Vulkan reads the `VulkanShaders` directory beside the executable, or the path
in `GX_VULKAN_SHADERS`. Build the complete package from the same 3.3.5a assets
as the client.

```powershell
python scripts/integrations/wowdecomp/build_vulkan_retail_glow.py --engine <wowdecomp> --client <game> --glslang <glslang.exe> --out <staging>/VulkanShaders
```

Use that directory as `GX_VULKAN_SHADERS` or copy it beside the executable.
The builder checks the manifest and the SPIR-V files for extra native light
slots, spell fog, canopy, skinned normal capture, and material relief and
tessellation for walls, terrain, grass and M2. The package includes the terrain
programs for **Disable original terrain shadows** and the Retail reflection-glow
permutations. If Northlight directional shadows are requested while their maps
are unavailable, Vulkan keeps the original terrain shadows until the replacement
is ready. On devices with Vulkan tessellation
support, the material menu exposes Displacement + normals and its height,
distance and subdivision settings. **Canopy directional lighting** and **Crown
backlighting** apply in the Forever sky style. The Vulkan uploader identifies
the same foliage textures as the proxy from the upload data. The light acts on
the native material draw and retains its alpha cutout. The main view reuses resident textures and
indexed geometry and preserves shared triangle edges. Multipass terrain and
other draws without a compatible material use parallax instead. Shadow-caster
and reflection passes retain their original geometry.
Vulkan uses a linear FP16 scRGB surface when Windows HDR is active on the
game's display and the driver offers the format. The HDR world output uses
the proxy's tone mapping, exposure and bloom shaders. UI brightness has its
own control and HDR calibration patches show their requested scRGB values.
The source-linked Vulkan client records how much of the background remains
visible through the interface. It uses that fraction to substitute the graded
world in the game's encoded RGB blend before converting to scRGB. This keeps
dark panels and text at their authored opacity in gameplay and on character
screens. Translucent world layers apply the same background fraction to
highlights beyond the range of their 8-bit colour buffer.
Both renderers limit world and interface reference white to the effective
peak shown in the menu. Auto peak uses 1000 nits when display metadata is
unavailable.
Auto exposure uses the authored world ambient and the Night brightness
adjustment as its reference. Adaptation restarts after a map change, a
camera cut, a gap of at least two seconds or a return from a menu backdrop
or inspection view. All hosts use the same filtered 64 × 64 meter and two
reductions to 8 × 8 and 1 × 1. Backdrops
and inspection views use manual exposure compensation. Frames without a
captured world use the Windows SDR reference white.
Open **Northlight** in the in-game video settings or press
Ctrl+Shift+F11 to open the same panel used by the proxy. The panel uses the
same INI files, settings schema, draft preview, Save and Revert. Controls that
require a shader variant or device feature stay disabled when it is missing.
**World & weather** includes the shared region selector, appearance presets and
colour grading curves. Within a map, Vulkan keeps the last complete colour
grade active while the background worker prepares the next set of tables.
The selected region also applies to the regional slime
control when the installed Tideglass supports it. The Water page
also works with embedded Tideglass. Ctrl+Shift+F10 pauses or resumes the
world effects for the session. HDR output stays in the selected mode. The Performance
page and its HUD report native Vulkan frame intervals, FPS and the measured
CPU and GPU intervals for Northlight's shadow, lighting, fog, liquid, weather
and HDR passes. **GPU effect budget** uses completed timestamp pairs to adapt
regional and imported fog from 48 to 40 intervals under sustained GPU load.
The sampled fog distance and the cloud grid remain unchanged. Set the budget
to zero for full fog quality. Set
`NORTHLIGHT_VULKAN_SCRGB=0` before startup to force an SDR surface for diagnostics.

**Keep off-screen lights** uses the native model scene's point-light grid so
nearby lamps can keep lighting the scene when their models leave the view.
The setting takes effect after a client restart.
**Expand native light slots** enables up to eight point lights in the
compatible model, building and terrain shaders in the matching Vulkan
shader package. Restart after changing the switch. The two light limits
can be previewed in the panel. Extra light constants use a separate
uniform bank, so model animation keeps the full bone palette.

**Renderer → Draw distance (yards)** applies the selected distance on the
next game update. **Game default** restores the game's own view distance. The source-linked x64 client and the D3D9 proxy's
verified x86 and x64 client layouts support it. The higher distance can
increase terrain streaming and rendering work.

In Vulkan, **Protect unit names** draws the ordinary world-space labels after
Northlight's late world effects, with their original font and depth test.
The optional shader package also provides **Fog on spell effects** for
compatible translucent M2 combiners and fixed-function chain lightning.
A GPU curve sampled along the camera axis reuses the current regional fog and
atmosphere, and each draw samples it at the spell fragment's view depth. The
spell blend mask and depth-test option scope this fog pass.

The Vulkan build translates Northlight's compiled fullscreen shaders into
SPIR-V. Point `NORTHLIGHT_VULKAN_GLSLANG` at glslang if the Vulkan SDK or PATH
does not provide it. Contact AO and its local colour bounce run on opaque
geometry. Horizon haze then blends into the opaque world and sky. Bloom runs
after the world particles and before the game UI. The AO and `HorizonHaze*`
settings are read from `northlight-quality.ini`. `northlightVulkanContactInfo`,
`northlightVulkanHazeInfo` and `northlightVulkanBloomInfo` report the live state.
`/console northlightVulkanViewNormals 1` displays GPU-reconstructed world normals
from opaque depth. This view shows geometric normals. Set the variable to
`0` to return to the game view.

`/console northlightVulkanViewSunShadows 1` displays sun visibility resolved
from the engine's Vulkan cascades. Exterior shadow quality must be above
Medium. `/console northlightVulkanViewProbeGI 1` displays static probe
irradiance from the local `world-cache`; the solver runs on a worker and
the fragment pass interpolates the published SH coefficients and visibility
moments on the GPU. These views are disabled by default.

Enable **Sun shadows** in the Vulkan panel with Low exterior shadows.
Northlight uploads nearby opaque terrain and WMO geometry from `world-cache`,
rasterizes its own directional shadow map in Vulkan, and applies the visibility
to outdoor direct light before the water and UI. A camera orbit reuses the
resident caster geometry. `northlightVulkanStaticSunInfo` reports the pass state.
At `extShadowQuality 0`, the same option adds nearby casters for
animated M2, M2 doodads and WMO cutouts. The pass uses the engine's native
bone palettes, textures and vertex and index buffers.
`ActorShadows` enables character casters. **Detailed character shadows**
gives them their own nearby projection. In ordinary mode the GPU merges
their depths into the near cascade before filtering. `ActorShadowRadius`
controls character admission. At zero, the active projection defines
the coverage. **Minimum character triangles** filters individual animated
batches before directional and point shadow submission. **Shadow CPU budget**
adapts directional character coverage using the measured CPU submission time.
Set `northlightVulkanSunCasters` to `0` to turn off animated casters.
`northlightVulkanSunCasterInfo` reports the pass state. **Grass shadows**
adds nearby grass to the same map with alpha cutouts. It reuses the buffers
already uploaded by the regular grass draw.

Enable **Local illumination** for up to 128 lights from `world-cache/lights`.
Nearby shadow-casting fixtures use the resident opaque terrain and WMO
geometry. With **Actor shadows** enabled, the same lamps cast shadows from
animated M2 batches. `PointShadowFacesPerFrame` caps the combined per-frame
work. The interval applies to animated cubes and adaptive refresh can hold
an update for a small lamp. **Shadow refresh CPU budget** prioritizes directional
maps and can briefly reuse a finished point shadow cube. New cubes and updates
already in progress still submit faces. `northlightVulkanPointLightInfo` reports
the state.

Enable **Static probe GI (experimental)** in the panel or set
`northlightVulkanStaticProbeGI` to `1` to composite the probe irradiance into
the opaque outdoor world with Stock visuals. The probe solve includes cached
local fixtures when `LocalLights` is enabled. This pass reads the existing
`GI`, `GIStrength` and `GIBrightness` quality settings.
`northlightVulkanProbeInfo` reports the state of both the preview and the
gameplay pass.

Enable **Regional fog (experimental)** or set `northlightVulkanRegionalFog`
to `1` to use the dry outdoor ground and air volume from the regional field.
It honours `WorldFog` and requires a matching `world-cache/fog` alongside the
terrain cache. `northlightVulkanRegionalFogInfo` reports whether the field
and draw passes are active.
Enable **Sun shafts in regional fog (experimental)** with exterior shadow
quality above Medium to shade the sunlight scattered by this volume.
`northlightVulkanFogShaftInfo` reports the availability of the sun and its
shadow map. The pass honours `Godrays`.

**Sky style → Forever** reads `forever-atmosphere.bin` for Eastern Kingdoms
and Kalimdor and uses regional sky profiles in Northrend and Outland. The
native sky draw uses those sky bands. The Forever sun and moon orbits remain
active when **Atmospheric fog** is off, on maps where Forever replaces the
native orbits. The Vulkan volume pass uses imported fog layers where available
and regional wind-driven fog clouds elsewhere. It reads the regional ground
field, native weather and active directional shadow maps.
`northlightVulkanAtmosphereInfo` reports the volume pass state.

**Tideglass water, slime and magma** enables the native surface composites,
including Fel magma and its screen-space glow. It uses the engine's visible
liquid geometry, the Tideglass surface shaders and the sky palette. The
surface toggle is `northlightVulkanLiquidSurface`. The material settings
come from `water.ini` at startup and refresh when saved in the overlay.
The `Surface` setting controls water alone. Slime and magma use the separate
`Slime` and `Lava` settings.
For water viewed from above, the GPU builds a half-resolution refraction colour
and thickness map. The shared Tideglass fill passes reconstruct samples around
objects and dry edges. Unobstructed samples still read the full-resolution scene.
When Water Atmosphere is off, reflections reuse Tideglass's observed sky colours.
Vulkan updates and extends that two-by-eight map from the completed world before
the interface, and uses the fog colour until a matching sky has been observed.
When Northlight directional maps are active, Tideglass samples their visibility
at the water surface. The water shader uses it for direct light on foam and glints.
**Water → Rain puddles** controls wet ground and puddle reflections in Vulkan.
Their strength, fill time and dry time are saved in `water.ini`. The pass
uses the resident Tideglass terrain height field on opaque ground before fog
and liquids and shares the rain ring map with the water surface.
**Tideglass edge smoothing** applies the same FXAA shader as the proxy on
frames with a liquid surface or an underwater camera. It runs on world
colour before protected unit names and the UI. Saving updates
`AntiAliasing` in `water.ini`.

Enable **Tideglass underwater (experimental)** for the pre-UI view in water,
ocean and slime. The shader is generated from the reviewed
Tideglass bytecode. It reads the depth and colour before and after the
native liquid draw and uses the camera's liquid plane. The underwater
palette, visibility, window, daylight and `SharedUnderwaterFoam` settings
follow the same `water.ini` settings. **Daylight lighting underwater** selects
the above-water game palette in source-linked D3D9, D3D9Ex and Vulkan while
Tideglass still applies the underwater material. Tideglass uses the resolved
sun and moon even with enhanced sky effects turned off.
`northlightVulkanUnderwaterInfo` reports the pass state.

Enable **Rain, snow and sand on the lens** to composite the shared lens
particles, frost and dust before the UI. Roofs shelter the lens, and nearby
visible fires in the light cache melt snowflakes and frost. Native weather drives the effect
and the existing weather, lens, frost, sand and wind settings in
`northlight-quality.ini` tune it. `northlightVulkanWeatherLensInfo` reports
the active precipitation type.

Vulkan has native directional and point shadow passes, world probe GI,
celestial glare, aurora, and Tideglass wakes, ripples and scene reflections.
Point shadows read the authored coverage masks in `world-cache/lights/point-transmission`.
The Vulkan worker uploads the masks and their mesh once per resident region.
Both fixed and moving lights use nearest sampling when drawing the masked
coverage into their shadow atlas.
Full image parity is pending. The matching shader package captures terrain
and WMO detail normals for material highlights and probe irradiance. It
also captures lit M2 normals after skinning for probes and local lighting.
Older packages and unsupported devices use geometric normals reconstructed from
depth. The **Sky & weather** page controls regional sun,
moon and lamp highlights, wet stone, ice, snow and leaf transmission in
both renderers.
The native Northlight build disables Lumenveil on every backend. A saved
Lumenveil selection resolves to the stock client visuals, and the video menu
offers Stock and Azeroth Remastered.

Use D3D9 scRGB as the image reference. Compare the linear FP16 values of a
matched Present with the same resolution, camera, scene clock, assets and
effect settings. Record the effective backend and swapchain color space for
each capture. Image parity also requires the same active world effects and
their intermediate outputs.
For an inactive-desktop HDR comparison, set `NORTHLIGHT_HDR_CAPTURE_ARM` to
a marker path before launch. Create the marker after the scene is ready.
Compare `hdr-present` for the composed FP16 output and check the presentation
receipt separately for each backend. The capture can succeed on D3D9Ex while
the scRGB presentation check fails on an inactive desktop.
With world effects active, D3D9Ex captures `hdr-linear-input` before world
composition and Vulkan captures it after world effects. For a comparison
before tone mapping, pair Vulkan's capture with `hdr-before-finish` from the
same armed D3D9Ex capture. Exclude capture frames from frame-time measurements.
Set `NORTHLIGHT_WORLD_CAPTURE_ARM` to the same marker to capture the directional
shadow depth maps in that frame. Each current cascade includes a projection
sidecar with its world origin, clip rows, raster Y convention and depth direction.

## Tideglass

The optional Tideglass 0.2.0 core uses the cooperative D3D9 API. The export
under `tideglass/` comes from the upstream combo release and is checked against
its SHA-256 manifest before build or packaging. Build the 32-bit core with
CMake 3.25 or later, Ninja and the i686 LLVM-MinGW tools on PATH. The combo
command also builds the regular Northlight renderer with the pinned Zig toolchain.

```powershell
python scripts/build_combo.py --storm-source <clean-pinned-StormLib-checkout>
python renderer/build_packages.py --platform windows --version 0.4.2-tideglass-0.2.0 --water-core <out>/tideglass/water-core.dll
python tests/verify_packages.py <out>/packages/Northlight-0.4.2-tideglass-0.2.0-Windows.zip
```

Omit `--storm-source` to let CMake fetch the pinned revision. The installer
preserves both water INIs and generates the reflection archive list from the
client's archive chain. With the art layer enabled, the combo package uses
daylight lighting underwater. Water settings are under **Surfaces & water** in the
in-game overlay. Ultra selects Far reflections, nearby scenery details and fine highlights.
Changing **Use Tideglass** requires a restart. Overview also selects Default, Vibrant or Atmospheric.
**Sky & weather** edits regional fog and shadow contrast. **Colour & effects**
edits curves, vibrance and colour ranges for Day, Dusk and Night. Existing INI files
in the appearance-presets directory remain available under **Appearance preset**.
The renderer bakes regional daylight, dusk and night colour tables on a worker.

For the standalone AMD64 client, put the x86_64 LLVM-MinGW tools on PATH and
run `python scripts/build_combo.py --x64 --storm-source <clean-pinned-StormLib-checkout>`.
Copy `d3d9.dll`, `northlight-assets.bin` and `water-core.dll` from `out/x64-proxy/`
beside `WowClient64.exe`. Set `Enable=1` in the `[WaterIntegration]` section of
`water-host.ini` and select the client's D3D9 backend. When its code signatures
match the loaded AMD64 client, the adapter also supplies submerged-camera state,
moving ship samples and poses, and the native textures used to identify indoor slime and magma.

Build and verify the Windows x64 release ZIP from the combo output:

```powershell
python renderer/build_packages.py --platform windows-x64 --version 0.4.2-tideglass-0.2.0 --water-core <out>/x64-proxy/water-core.dll
python tests/verify_packages.py <out>/packages/Northlight-0.4.2-tideglass-0.2.0-Windows-x64.zip
```

Extract the x64 ZIP outside the game folder and run `Install.cmd`. Select the
folder containing `WowClient64.exe` and the 3.3.5a data archives. The installer
includes both pinned AMD64 DXVK backends, generates the world cache from the
local archives, and backs up replaced files for `Uninstall.cmd`. Both Windows packages show the
game, choices, review and installation steps. Review precedes writes to the client. Repeat installs
keep settings and prior choices. Use `--no-tideglass` to install without the water core.

Rain puddles work on both D3D9 proxies with system D3D9, DXVK and DXVK 2.
Build and install the proxy and `water-core.dll` together. Older cores cannot
draw the masked puddle pass. With Tideglass enabled, open **Water surface**
and set **Puddle strength** (0 to 2, default 1). In advanced mode, adjust
**Fill time (seconds)** (default 90 at full rain) and **Dry time (seconds)**
(default 240). Save to apply the changes.
The corresponding `[Water]` keys in `water.ini` are `Puddles`,
`PuddleFillSeconds` and `PuddleDrySeconds`. Set `Puddles=0` to disable the pass.
The first successful draw writes `TIDEGLASS puddles active` to the renderer log.
Puddles reflect visible scene geometry. The sky fills gaps where the
reflected ray leaves the screen or misses the depth buffer.

The x64 installer builds `northlight-liquids-d3d11.bin` for Tideglass.
For a manual x64 installation, run
`python scripts/build_d3d11_liquids.py --client GAME --output GAME/northlight-liquids-d3d11.bin`
using the game directory for `GAME`. The D3D9 proxy uses this archive for
liquid heights, shoreline distances and actor contacts. In a rainy scene
near water, look for `native rain impacts accepted`, `unit contacts accepted`
and `water depth and shore distances supplied` in the x64 renderer log.

After a combo build, run
`python scripts/run_tests.py --agent --strict --require client test_tideglass_puddles_gpu.py`
with `NORTHLIGHT_TEST_X64` set to 0 or 1 and matching backends in
`NORTHLIGHT_TEST_BACKEND_ROOT`. Rebuild the masked shader with
`python scripts/shaders/compile_tideglass_puddles.py`.

Tideglass runs with SDR and HDR output, including multisampled targets.
The HDR path uses the legacy scene before Northlight decodes it into linear
colour. MSAA scene snapshots resolve to single-sample textures while liquid
shading writes to the original target. During rain, the depth-scrubbed rain
mask retains streaks over the composited water. Northlight uses native water
when the DLL is disabled, missing or incompatible. The verified vendored export builds for both Windows architectures.

## Test

```sh
python3 scripts/affected_tests.py --run          # only the tests your change affects
python3 scripts/run_tests.py test_replay_*       # by name pattern
python3 scripts/run_tests.py --agent             # compact output for AI agents (non-passing tests and summary)
python3 scripts/run_tests.py --cleanup           # delete transient test artifacts, keeping results, logs, and reusable caches
python3 scripts/run_tests.py                     # full test inventory; inspect skips and requirements
```

Reports go to `<NORTHLIGHT_OUT>/test-output/<run>/<test>/`. The runner keeps the last eight
completed automatic runs per checkout. Use `--discard-passed` for routine checks to keep
reports, logs and failure artifacts while clearing passing tests' fixtures. Use `--cleanup`
as a standalone maintenance command to remove transient per-run fixtures/scratch files,
incomplete automatic runs, orphaned fixture-cache scratch dirs and direct `out/` test-artifact
folders while preserving `results.json`, `results.tsv`, `logs/`, `--record` archives and
reusable caches. Use
`--output <new-directory>` to keep a run outside automatic cleanup.
`--record <version>` instead keeps that same structure under `renderer/records/validation-<version>/<run>/` (ignored by git; no test reads from it). The test
tags (`requires=`, `slow`, `timing`, `manual`, `known-fail=`), the skip rules, `tests/discovery.txt`
and the rules for writing a test are in [tests/README.md](../tests/README.md). With no client,
toolchain or archive you can still build the DLL (given zig) and run most tests, which are pure
Python or native C++.

### Offline x64 client checks

On Windows, point the test suite at a client directory, a directory with
one client per immediate subdirectory, or a semicolon-separated list of EXEs.
Relative paths in the variable start at the repository root.
The tests map each image as data. They never run client code or write to the
EXE. Only the test suite reads this environment variable.

```powershell
$env:NORTHLIGHT_X64_CLIENTS = 'D:\clients\releases'
python scripts/run_tests.py --agent --strict --require client --suite x64-clients
Remove-Item Env:\NORTHLIGHT_X64_CLIENTS
```

An empty or missing path fails the run. With the variable unset, the suite
runs synthetic fixtures only. Each test still accepts individual EXE paths
as positional arguments.

- `test_x64_client_signatures.py` checks D3D9 camera, matrices, lighting,
  weather, shadow controls, far clip, Tideglass and failure isolation.
- `test_d3d11_spell_phase.py` checks the D3D11 device type and verifies the
  dry and submerged draws inside the same scene function.
- `test_vklayer_frame_state.py` checks the renderer frame, update clock,
  precipitation, lighting, cloud colours and density for Vulkan.

The runtime derives image addresses from PE sections, RTTI, unwind ranges,
named client settings and matching reads and writes. Instruction decoding
checks the relationships between operands and control flow. A missing or
ambiguous optional field disables its own reader. No executable fingerprint
or external address list selects a layout. In-game rendering still needs
separate verification.

Check the
[compatibility results](investigations/d3d9-x64-signatures-20261222.md)
for the additional in-game checks.

### Offline GI transport benchmark

On Windows with a hardware D3D11 adapter, compare the CPU GI solver and
experimental GPU transport variants on the same cached Northrend geometry.

```powershell
python scripts/benchmark_gi.py --output <new-output-folder>
```

The harness runs the frozen CPU reference and the current solver in ABBA order
for surface and grid probe layouts. It checks exact CPU output and equality
across GPU variants, then records timings and CPU/GPU parity per layout.
A parity rejection is retained in the report. These component results do not
establish compatibility with the production renderer or in-game FPS.

## Machine configuration

Nothing in the code names a machine path. Each setting comes from, in order, an environment
variable, then `northlight.local.ini` (copy [northlight.local.ini.example](../northlight.local.ini.example);
it is ignored by git), then a default. POSIX hosts, including WSL, ignore Windows drive
paths in the shared INI file. `python3 northlight_paths.py` prints what resolves.

| Variable | Default | Used for |
|---|---|---|
| `NORTHLIGHT_CLIENT` | the repository's parent folder, if it holds `Wow.exe` and `Data/` | client data for tests, validators and pipeline scripts, and the client `renderer_status.py` installs into |
| `NORTHLIGHT_ZIG` | `tools/zig-*/zig`, then `zig` on `PATH` (must be 0.15.2) | DLL build, generators, shader tools |
| `NORTHLIGHT_WINE` | WoWSilicon's bundled Wine, then `wine` on `PATH` | shader compilers only |
| `NORTHLIGHT_STORMLIB` | `tools/storm-build/storm.framework/storm` | `mpq.py` |
| `NORTHLIGHT_TOOLS` | `tools/` | third-party downloads (DXVK, StormLib, zig, d3dcompiler_47) |
| `NORTHLIGHT_ARCHIVE` | none | old rollbacks and runtime diagnostics (`<archive>/renderer/`) |
| `NORTHLIGHT_BACKUPS` | `backups/` | old renderer tarballs |
| `NORTHLIGHT_OUT` | `out/` | build and test output |
| `NORTHLIGHT_TEST_OUTPUT_DIR` | set by `run_tests.py` | where a test writes its report |
| `NORTHLIGHT_SHADER_CORPUS` | none | optional captured shader corpus (extra sub-cases) |
| `NORTHLIGHT_DOWNLOADS` | none (then `tools/`) | pinned runtime downloads for `renderer/build_packages.py` (`renderer/package-pins.json`) |
| `NORTHLIGHT_LIVE_CLIENT`, `NORTHLIGHT_STOCK_CLIENT`, `NORTHLIGHT_LIGHTS_STAGE`, `BASE` | none | a few specific tests; see their docstrings (`NORTHLIGHT_STOCK_CLIENT`: a stock 3.3.5a client for the identity and variant tests) |

## Conventions

- **Basenames are the include namespace.** C++ includes use bare names (`#include "world_gi.h"`),
  each `src/<group>/` is one `-I` (`northlight_paths.include_flags()`), and Python finds sources the
  same way, with `northlight_paths.src('world_gi.h')` (sources and shaders) or `tracked()` (also
  scripts and tests). Directories only group files: moving a file between groups needs no edit.
  Every basename must be unique; `scripts/check_layout.py` enforces this.
- A test starts with the tag line and these two lines, then uses `fp.src(...)`,
  `fp.test_include_flags()`, `fp.output_dir()` and so on:
  ```python
  import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
  import northlight_paths as fp
  ```
- Tests never write next to the sources. They write to `fp.output_dir()`.
- `.gitattributes` has `* -text`: hash gates compare raw bytes, so preserve each existing file's line endings (new files match siblings or use LF).
- The pre-commit hook rejects files over 5 MB and game or binary payloads, then checks
  layout, discovery and suite definitions without starting tools. Enable it in each
  clone with `git config core.hooksPath githooks`. The hook tries `python3`, then
  `python`; set `NORTHLIGHT_PYTHON` to select an explicit interpreter.
- `git clean -x` also deletes the ignored local folders (`tools/`, `backups/`, `out/`).

## Optional cleanup after a pull request merges

Run one command from a trusted checkout to enable cleanup for this clone and
its linked worktrees. On Windows use Git for Windows and a Python environment
with `psutil` (`python -m pip install psutil`). On Linux the process check uses
`/proc`. Both require Python
3.9+, Git 2.36+ and GitHub CLI (`gh`) signed in to github.com.

```powershell
python scripts/setup_auto_cleanup.py
```

On Linux use `python3 scripts/setup_auto_cleanup.py`. The installer selects
the upstream remote of `main`, or the only remote. In a clone with several
remotes, use `--remote fork` to select one explicitly. Use `--base develop`
if that is the branch your PRs target. The remote must use the standard Git
branch fetch mapping and a github.com HTTPS or SSH URL.

Installation enables pruning for that remote. It copies the cleanup code
into the common Git directory and adds a local configuration include. Git
versions with configuration-based hooks keep the existing hook path. On
older versions a private hook directory forwards existing hooks, including
`githooks/pre-commit`. An existing traditional `reference-transaction` hook
requires Git with configuration-based hooks. No other clone or GitHub setting
changes. Run setup again after disabling to refresh the installed copy.
If the earlier local `northlight-merged-pr` prototype is active, setup
disables it so that only one cleanup hook runs.

Cleanup runs when a fetch updates the remote base or prunes a branch. It
also runs after branch checkouts and merges. It checks local branches whose
same-name upstream is gone. It removes one only when GitHub confirms that the exact tip was merged
into the selected base in the same repository and the merge commit is in the
fetched base. Squash merges qualify. Keep the upstream relationship when
pushing with `git push -u <remote> <branch>`. Missing confirmation, including
an offline GitHub CLI, leaves the branch in place.

**Protect work you want to keep.** A qualifying linked worktree is removed
before its branch. Its recognized ignored files are deleted too. These
include build products and standard test reports under `out/` and
`.local/out/`, fixture objects, Zig and pytest caches and Python bytecode.
Move valuable results elsewhere or run `git worktree lock <path>` first.
Unlock with `git worktree unlock <path>`. The primary, invoking and locked
worktrees, local edits, unknown files, nested repositories, filesystem links
and ongoing Git operations prevent worktree removal. Process detection is
best effort. An editor with an open file may have a different working directory.

```text
python scripts/setup_auto_cleanup.py --dry-run
python scripts/setup_auto_cleanup.py --status
python scripts/setup_auto_cleanup.py --disable
```

The preview uses already fetched refs and can run before installation. Disabling
removes the configuration include and restores the previous pruning and hook
settings. The inactive files stay under `.git/northlight-auto-cleanup/`.
The earlier prototype stays disabled.

## Validation harness

For a private Windows 3.3.5a client run, fixed Northrend baseline and original
D3D9 trace import, see [Northrend baseline and replay](northrend-baseline.md).

For Photo Mode performance comparisons, keep the same Quality settings, effects, output mode, crowd and camera path on both sides. Compare frame times and matched camera images on x86 and x64. Record runs that remove an effect separately as diagnostic measurements.

### Windows package live gate

Run the named gate on a trusted Windows GPU runner with the private Northrend
stage and a ZIP built from the current tree. Set both environment variables to
absolute paths and choose a fresh output directory under the stage.

```powershell
$env:NORTHLIGHT_RELEASE_PACKAGE = '<Windows ZIP>'
$env:NORTHLIGHT_LIVE_STAGE = '<private stage>'
python scripts/run_tests.py --suite release-live --strict --jobs 1 --output "$env:NORTHLIGHT_LIVE_STAGE\release-candidate"
```

Set `NORTHLIGHT_RELEASE_BACKGROUND=1` for a release check on an occupied desktop. It skips foreground requests and requires a complete background Present interval for each World case. The expected package payload, camera, crowd, output mode and native capability checks still apply.

The gate runs `verify_packages.py`, then checks both the character menu and
a 128-player Dalaran scene on packaged DXVK 3, packaged DXVK 2 and
system D3D9. The DXVK cases check the active HDR target. System D3D9 requests
`ExperimentalHDR=0` in the private launch profile and checks the primary SDR
backbuffer. Each check uses the staged resolution and MSAA.

The x86 probe checks the default system D3D9 adapter for INTZ, floating-point
render targets and Shader Model 3. At 1× without RESZ, both native runs must
confirm a successful direct INTZ binding in the renderer log. At 2× MSAA,
RESZ is required. The gate never changes the sample count to pass a check.
The `native_qualification` record lists the capabilities, sample count, depth
path and missing requirements. Missing requirements mark both native cases
`UNSUPPORTED` before launch. A failed binding on a qualified device fails the run.
The two packaged DXVK backends still have to complete all their cases.
World cases turn on diagnostic logging in the packaged quality profile. The
default mode requests focus for the private window. Both modes require a
complete warm interval and published equipment and particle lights. The runner
restores the private stage payload after each case.
The receipt records the archive, actual runtime payload hashes, resolved backend,
and identity of the renderer that reached each checkpoint. Use the separate
Northrend replay workflow for image parity and performance comparisons.

Use `scripts/northrend_live_ab.py --stage <private-stage> --output <run-dir>
--package <Windows-ZIP> --feature gamescene` for one-feature live comparisons
on the exact package. The four arms alternate in both orders and reuse the
private client. Pass `--background` to use the same window mode in all four
arms without foreground requests. The receipt includes Present percentiles,
repeat spread, sampled GPU passes, submission counts and query waits.
Live DXVK uses the regular EVENT wait by default. Use
`NORTHLIGHT_EVENT_ADAPTIVE=1` to measure the short-spin mode explicitly.
The live Dalaran comparison favored the regular wait at p95 and p99.

`run_northrend_baseline.py run --return-to-menu --windows 0` extends the
World readiness smoke. The loopback fixture logs completed logout. The
runner also requires a fresh character enumeration and a new rendered
character-menu context before it accepts the transition.

On selected `--light-history-audit` frames, the shader map can read the
actual water resolve, RainScrub, sky background, HDR sky decode and late
weather bindings. The journals carry shader bytecode, render target and
texture descriptions, filters, source MSAA where applicable, and explicit
skip reasons. A resolved output can use a different sample count from its
input. Component GPU tests verify these contracts with controlled inputs.

The existing runner owns selection, prerequisites, logs and the result. Suites are
listed explicitly in [tests/suites.json](../tests/suites.json):

| Suite | Contract | Prerequisites |
|---|---|---|
| source | Layout, harness failure controls, capture wiring, generated shader consistency | Python and Git |
| architecture | Compiled frame-demand, draw-order and capture-lifetime contracts | Zig; host support declared by each test |
| hdr-smoke | HDR settings, shader wiring, draw admission, UI transfer and menu coverage without a GPU or game | Windows, Zig, Vulkan headers and NumPy |
| gpu | Hidden-device image and state oracles | Windows GPU, Zig and the configured client |
| packaging | Installer and packaging-tool regressions | Python; StormLib for client/archive entry points |

```sh
python scripts/run_tests.py --suite source --strict
python scripts/run_tests.py --suite architecture --strict --jobs 1
python scripts/run_tests.py --agent --discard-passed --suite hdr-smoke
python scripts/run_tests.py --suite gpu --list
python scripts/run_tests.py --suite gpu --strict --jobs 1
python scripts/run_tests.py --suite packaging --strict
```

The HDR smoke suite checks the shared settings contract, presentation rows
and draw routing. To exercise transactional INI migration and preview workers
after changing persistence, also run
`python scripts/run_tests.py --agent --discard-passed test_settings_service.py`.

On Windows, compilation and native/GPU execution run outside the restricted
execution sandbox through the normal approval mechanism, as described in
[AGENTS.md](../AGENTS.md). `--list` never probes or starts a compiler/device.

The default regression run omits four unshipped shadow, weather and BVH
experiments. Use `python scripts/run_tests.py --include-experiments` for all
discovered tests, or [select an experiment suite](../tests/README.md#tests).

Each run writes `results.json`, `results.tsv`, separate test outputs and UTF-8 logs.
JSON binds the exact selection and commands to HEAD, the dirty-tree status and
SHA-256 hashes of tracked/new non-ignored inputs. It distinguishes PASS, FAIL,
INCOMPLETE and STALE. Source or HEAD changes during a run invalidate it. The
input identity is a test-tree fingerprint, distinct from the DLL build identity.
Inputs are compared before and after execution; use a checkout that is not being
edited for acceptance runs.

Before relying on saved evidence, check it against the current tree:

```sh
python scripts/run_tests.py --verify-report out/verification/my-run/results.json
```

This also rejects a previously passing report after later edits, including edits
made by another task in the same working tree.

`--strict` succeeds only when every selected test passes. Missing prerequisites,
manual skips and known failures cannot satisfy a strict gate. Without it, the
legacy optional-prerequisite behavior remains available, but skipped coverage is
reported INCOMPLETE. Targeted runs still check the complete discovery inventory.
Every supplied pattern must match; a typo cannot silently narrow coverage.

Use `--output out/verification/<new-name>` to choose a run directory. Existing
directories are refused, including empty ones, so previous evidence cannot be
overwritten. `--update-discovery` updates the test inventory and exits without
running tests. `--cleanup` deletes transient test artifacts and incomplete runs
without removing results, logs, `--record` archives or reusable caches, and exits
without running tests. Add a new test to the appropriate named suite when it protects
that suite's contract.

GPU and timing tests run serially after other tests. Independent external
runners or a running game can still contaminate performance measurements; use
an otherwise idle measurement environment for comparisons.

A source/architecture PASS is evidence for those contracts. GPU checks establish
their documented image/state comparisons. Release acceptance still requires
`scripts/build_renderer.py` and `tests/verify_packages.py` on the actual packages.
A live 2–3 ms budget requires matched game runs, including capture work, CPU/GPU
intervals, cold rotation, crowds, waits and unchanged image/quality settings.

