# Plan: replace DXVK 3.1.1 with 3.2

Status: phases 1-2 done on branch `feat/dxvk-3.2`; phase 3 partly done (parity proved, in-game checks open). Written 2026-11-28 from `main` at `23c9cf0c`.

Changing the pin is the easy part. The risk is that several features only switch
on when the loaded DXVK reports exactly `v3.1.1`. If only the pin is swapped,
those features turn off without any error: slower frames and some HDR looks
change, but nothing crashes. DXVK 2.7.1 (`dxvk2`) is not affected.

## What is different in the new download

Source: `tools/dxvk-3.2.0-download/` (ignored by git).

- **Names:** the archive is `dxvk-3.2.tar.gz`, its files sit under `dxvk-3.2/`,
  and the DLL reports **`v3.2`**, not `v3.2.0`. `LICENSE` is identical to 3.1.1's.
- **Hashes:**

  | File | sha256 |
  |---|---|
  | `dxvk-3.2.tar.gz` | `17449ed21602377971289eb2984750699825ac1bac3bbfa2426b2bba0f355692` |
  | `dxvk-3.2/x32/d3d9.dll` | `6db168cd45c664e8143d69936f5f70bbb7e1f51e806537e1b95f21843bf2edfb` |
  | `dxvk-3.2/x64/d3d9.dll` | `d96bbb820d63b6a6eda58631136f16165776b2d2d6271da3f519825b27130b9d` |
  | `LICENSE` | `a5cb1a6ded7d2d7e92d550ba28edd21be2d1d4044662b399887351023e30ce64` (unchanged) |

  The tarball hash matches the GitHub release asset digest (checked in phase 1).
- **Config keys** (option names found in the x32 `d3d9.dll`):
  - removed: `dxvk.latencySleep`, `dxvk.latencyTolerance`
  - `dxvk.disableNvLowLatency2` became `dxvk.enableNvLowLatency2`
  - new: `dxvk.enablePresentTiming`, `dxvk.zeroShaderScratchMemory`,
    `d3d9.deviceLossOnFocusLoss`, `d3d9.adapterGroups`
  - still present: `d3d9.customVendorId`, `d3d9.cachedWriteOnlyBuffers`,
    `dxvk.enableDescriptorHeap`, `dxvk.enableGraphicsPipelineLibrary`,
    `d3d9.maxFrameLatency`, `dxvk.allowFse`
- **Present path:** 3.2 adds `VK_EXT_present_timing` (and
  `VK_EXT_swapchain_colorspace`). The NVIDIA present-wait workaround only hides
  the present-wait features (sTypes 1000248000 and 1000480001), so a new stall
  path through present timing is possible.

## Code that checks for exactly `v3.1.1`

All in `src/proxy/renderer_backend_windows.h`:

| Line | Feature | Why it is tied to 3.1.1 |
|---|---|---|
| 79 | NVIDIA present-wait workaround | stall seen on 3.1.1 |
| 81 | `latencyX86` paced config | uses keys 3.2 removed |
| 262 | `backendHdrExpandedMaterial` | checked for image parity |
| 263 | `backendTemporalZeroWeight` | checked for image parity |
| 265 | `materialCacheAsyncReadback` | checked on 3.1.1 |
| 267 | `dxvk311EventPayload` | depends on how 3.1.1's `GetData` writes the EVENT result (`src/stream/query_poll.h`) |

Features gated on "DXVK major >= 3" stay on with 3.2: HDR base composite,
point pipeline prewarm, the NOOVERWRITE read-back lock and the engine-name
workaround. They still rely on 3.1.1 behaviour, such as how `LockBuffer`
handles flags (`src/proxy/upload_lock.h:31`), so they need checking too.

## Phase 1: compare the DXVK source, v3.1.1 against v3.2 (done 2026-11-28)

Method: GitHub compare `v3.1.1...v3.2` (254 commits, 181 files) and both tags'
copies of the relevant files, read through `gh api` (no clone). Function bodies
were diffed one by one. This is a source-level audit only. Anything that needs a
GPU, a driver or a frame time is listed under "still to measure".

### Verdict per feature

| Feature (line in `renderer_backend_windows.h`) | Source verdict | Still to measure |
|---|---|---|
| NOOVERWRITE read-back lock (major >= 3) | **Same.** `LockBuffer`, `UnlockBuffer`, `FlushBuffer`, `WaitForResource` are byte-identical; `d3d9_common_buffer.cpp` unchanged. The 3.1.1 line numbers in `upload_lock.h` shift slightly (`LockBuffer` 5451 -> 5443). | none |
| `dxvk311EventPayload` (267) | **Same.** `d3d9_query.cpp`/`.h`, `dxvk_gpu_event.*`, `dxvk_gpu_query.cpp` byte-identical; `ConsiderFlush`, `EmitCsChunk`, `Flush` identical. The pending-payload contract holds. | event wait latency (`dxvk_queue.cpp` and `ExecuteFlush` submission changed) |
| `materialCacheAsyncReadback` (265) | **Same for our use.** `GetRenderTargetData` now rejects MSAA sources and non-SYSTEMMEM destinations (3.1.1 forwarded a DEFAULT destination to `StretchRect`). `material_map_persistence.h` copies a non-MSAA render-target level into a SYSTEMMEM surface, so it still enqueues without waiting. | none |
| RESZ / AMD vendor ID, DF24 depth snapshot | **Same.** RESZ code in `d3d9_device.cpp` unchanged; the `d3d9_adapter.cpp` changes don't touch vendor or RESZ. | none |
| `DXVK_CONFIG` MAX_PATH buffer | **Same.** Env and config parsing unchanged. No WoW entries in `config.cpp` changed. | none |
| Descriptor-heap blank mips workaround | **Keep.** `dxvk.enableDescriptorHeap` is still read. Mip generation changed (R32G32B32A32 added, shared-memory size check), which doesn't show the bug is fixed. 3.2 also turns the heap off on AMD's Windows driver itself. | none needed while the workaround stays |
| NVIDIA present-wait workaround (79) | **Still effective.** 3.2 waits only if present wait or present wait 2 is enabled (`m_hasPresentWait`); Northlight hides both (sTypes 1000248000, 1000480001). The new timed wait uses `VK_EXT_present_timing`, which the release notes say Windows doesn't support well enough, and which on NVIDIA needs present_id2 (driver >= 595). Fallback lever: `dxvk.enablePresentTiming=False`. | covered-window stall check on NVIDIA |
| `latencyX86` paced config (81) | **Changes meaning.** DXVK's latency subsystem is gone (`dxvk_latency_*`, `BeginFrame`/`EndFrame` removed). `dxvk.latencySleep` and `latencyTolerance` aren't read, and `latencySleep=True` no longer turns on the frame limiter. `disableNvLowLatency2` became `enableNvLowLatency2` (Auto = off on 32-bit), so the old `True` is now the default. Only `maxFrameLatency=1`, GPL and the buffer and vendor keys still apply. | x86 frame pacing and latency against 3.1.1 |
| `backendHdrExpandedMaterial` (262), `backendTemporalZeroWeight` (263) | **Can't be cleared from source.** These were image-parity checks, and 3.2 changes shader code generation (`dxvk_shader_*`, `d3d9_fixed_function_frag.glsl`, `d3d9_convert_common.h`). | GPU image-parity tests |

### Other 3.2 changes that touch Northlight

- **`GetRenderTargetData`** rejects MSAA sources and non-SYSTEMMEM
  destinations. All Northlight callers pass (SYSTEMMEM staging, non-MSAA
  sources). The pass-through for the game's own call (`renderer.cpp:3330`) only
  resolves MSAA on the HDR capture path. Test an in-game screenshot with MSAA on.
- **`StretchRect` depth copies** now need identical formats and two standalone
  surfaces. Northlight copies depth through RESZ, not `StretchRect`.
- **`LockImage`** no longer resolves an MSAA render target on lock. Northlight
  doesn't lock MSAA targets.
- **`D3DPMISCCAPS_POSTBLENDSRGBCONVERT`** is now advertised only for D3D9Ex.
  Northlight doesn't read this caps bit.
- **`d3d9.adapterGroups`** (multihead) is new and on by default; caps report
  adapter groups and monitors are matched by name. Check a multi-monitor setup
  if one is supported.

### Release notes and hash

- The release asset digest is
  `sha256:17449ed21602377971289eb2984750699825ac1bac3bbfa2426b2bba0f355692`
  (18,662,088 bytes, published 2026-11-26). It matches the local tarball, so
  `sha256_source` can be "GitHub release asset digest".
- The notes say nothing new about AMD RX 5000/6000, so the `dxvk2` advice stays.
  Reflex was rewritten (driver 620.70.06 or newer recommended), and Reflex stays
  off on 32-bit.

### What phase 2 should do with these

- Switch on for `v3.2` now: async material readback, event payload.
- Switch on for `v3.2` after the named measurement passes: present-wait
  workaround, `latencyX86` (with a 3.2 paced string without `latencySleep` and
  `disableNvLowLatency2`), expanded HDR material, temporal zero weight.
- No change: the major >= 3 gates, RESZ/DF24, `enableDescriptorHeap=False`.

## Phase 2: code changes

### Status (branch `feat/dxvk-3.2`)

Done:
- Pin moved to 3.2; `build_packages.dxvk_files` extracts both members and they
  report `v3.2`.
- `backend_policy.h`: `auditedDxvk3()` (v3.1.1, v3.2) and
  `parityVerifiedDxvk3()` (v3.1.1 only). Exact strings, so an unknown 3.x stays
  off.
- On for `v3.2`: async material readback, event payload, NVIDIA present-wait
  workaround, x86 pacing. Present-wait and pacing are on now, not after the
  measurement: turning them off would bring back the known 3.1.1 stall and the
  unpaced config, and phase 3 has to measure them switched on anyway.
  `DxvkPresentWaitWorkaround=0` still switches the workaround off.
- x86 pacing on 3.2 uses a shorter string without `dxvk.latencySleep` and
  `dxvk.disableNvLowLatency2` (`config(..., latencySleep=false)`).
- Expanded HDR material and temporal zero weight: first left off for `v3.2`,
  then turned on after the phase 3 parity results below.
- Installer messages, READMEs, release template, `README.md`,
  `docs/architecture.md`, the log banner and the tests updated.

Not done:
- Phase 3 (GPU, frame pacing, image parity) has not been run.

- **Pin:** in `renderer/package-pins.json`, the `dxvk` entry: `version` `3.2`,
  `file` `dxvk-3.2.0-download/dxvk-3.2.tar.gz`, `url`
  `https://github.com/doitsujin/dxvk/releases/download/v3.2/dxvk-3.2.tar.gz`,
  `sha256`, `member` `dxvk-3.2/x32/d3d9.dll`, `member_sha256`,
  `x64_member_sha256`, `license_file` `dxvk-3.2.0-download/LICENSE`.
- **Version checks:** add one helper in `src/proxy/backend_policy.h`, for
  example `isAuditedDxvk3(version)`, and point the six `=="v3.1.1"` checks at
  it. Each feature only goes on for `v3.2` if phase 1 cleared it. Consider
  renaming `dxvk311EventPayload`.
- **Config:** in `src/proxy/dxvk_compatibility.h`, drop the dead
  `dxvk.latencySleep` and `dxvk.disableNvLowLatency2` keys (they take space in
  the MAX_PATH buffer and do nothing). Replace them with whatever phase 1 shows
  reproduces the pacing, if anything.
- **Present-wait workaround:** in `src/proxy/dxvk_engine_name.h`, also hide
  the present-timing feature if 3.2 still stalls on NVIDIA when the window is
  covered.
- **Text:** update the version wording in
  - installer messages and `--backend` help in `renderer/northlight_install.py`
  - the docstring in `renderer/build_packages.py`
  - `renderer/windows-package/README.txt`, `renderer/linux-package/README.txt`
  - `renderer/release-notes-template.md`, `README.md`, `docs/architecture.md`

  Leave the dated measurement docs alone; they record results taken on 3.1.1.
- **Tests:**
  - `v3.1.1` fixtures in `test_northlight_install.py`,
    `test_windows_installer.py`, `test_backend_loader.cpp`,
    `test_gameplay_benchmark.py`, `test_release_live_contract.py`
  - source-text checks in `test_backend_proxy.py`
  - the table in `test_backend_work_policy.py` has a `v3.2.0` row; the real
    string is `v3.2`
  - the backend sha pin in `validate_native_retrace_positive.py`
  - re-check the lock model in `test_dxvk3_lock_flags.cpp` against 3.2's
    `LockBuffer`

## Phase 3: verification

### Results so far (2026-11-28, RTX 3080, NVIDIA 621.01)

The client folder was not changed. 3.2 ran from an extracted copy of
`dxvk-3.2/x32/d3d9.dll`; 3.1.1 is the client's
`renderer-backends/dxvk/dxvk_d3d9.dll`.

- **Temporal zero weight: parity proved.** `test_world_temporal_merge_gpu.py`,
  run through a wrapper with backends 3.2 and 3.1.1, passes on both. Its
  reference, merged and zero-weight images (261 + 201 + 201) are
  **byte-identical** between 3.2 and 3.1.1.
- **Expanded HDR material: parity proved.** `scripts/probe_hdr_material_merge.py`
  (authored inputs, five cases including 4K/MSAA2 and expansion 2 EV at MSAA4)
  passes on 3.2. `max_abs`, alpha, non-finite and out-of-tolerance counts are
  identical to 3.1.1.
- Both gates are now on for `v3.2` (`parityVerifiedDxvk3`).
- **GPU suite, the 15 tests that take `NORTHLIGHT_TEST_D3D9`:**
  - Pass on 3.2 (6): range capture, shadow history state, near shadow interval,
    sky planets, celestial composition, fog volume.
  - Fail on 3.2 (9), and each fails identically on 3.1.1, so none are 3.2
    regressions:
    - world screen effects, world lighting capture: diagnostic capture
      `saved=0`, then the `capture_file_reader.h` assert
    - GI fallback: tolerance assert at `gi_fallback_gpu.cpp:184`
    - material receiver stencil, shadow transition, effect coverage:
      `d3dcompiler_47.dll` hash mismatch in `tools/`
    - shadow lamp constants, celestial controls: `world_screen_effects_gpu.cpp`
      no longer compiles (`cloudNoise`, `meshStore`)
    - height GPU ownership: child test exits non-zero

    These are being fixed in a separate session from `main`.
  - Up to the point where it fails, world screen effects matches across
    versions (identical image digest `16846260127490483037`).

- **GPU suite, the 35 tests that load the client's backend:** the client's
  `renderer-backends/dxvk/dxvk_d3d9.dll` was swapped to 3.2 (3.1.1 backed up in
  `out/dxvk-client-backup-20261128/`) and restored afterwards (hash checked).
  - Pass on 3.2 (16): temporal merge (above), water distance, world lighting
    GI, local fog, model normal palette, prelit receiver, native local light,
    native more lights, point shadow stutter, flash shadow, sky environment,
    rain MRT target change, point shadow spatial, fog temporal disocclusion,
    HDR empty sky, reset world refs.
  - Fail on 3.2 (17), and each fails identically on 3.1.1:
    - 8 more with the `d3dcompiler_47.dll` hash mismatch
    - world composite inputs: the same `max_abs` 1.3359375 and 4,521,030
      out-of-tolerance values on both versions
    - point palette: `pass<127` assert
    - M2 lamp self shadow: `Variant.origin` AttributeError
    - M2 material admission and preflight, material admission source,
      imported fog sparse, removal temporal merge: child processes fail the
      same way
    - captured lamp actor: no `world-cache/Azeroth` on this machine

    These were passed to the separate fix session.
  - Not runnable directly (2): draw orchestration and model normal native
    require command-line arguments.

### Results after the rebase (2026-11-29, branch at `a90637fe` on `5eb1922c`)

The branch was rebased onto `main` and the GPU-test fixes branch
(`fix/broken-gpu-tests`) merged in. The client folder was not changed: the
verifiers ran from isolated folders with 3.2 copied in.

- **Full suite (`scripts/run_tests.py`):** 425 pass, 62 fail, 234 skip. The
  same 62 tests fail on `main` (`5eb1922c`, run in a temporary worktree), with
  the same error for each: stale shader baselines, missing client data
  (`world-cache`, `celestial-profiles.ini`), source-text checks that no longer
  match, a cross-drive move, harness compile errors. None is a 3.2 regression.
- **Packages:** `build_packages.py --platform windows` and `windows-x64` build,
  and `tests/verify_packages.py` passes on both. The Windows package ships 3.2
  x32 (`6db168cd…`) as `dxvk`, the x64 package 3.2 x64 (`d96bbb82…`);
  `BUILD-INFO.json` names DXVK 3.2 with the release URL and tarball hash. Linux
  and macOS packages were not built (no runtime downloads in `tools/`).
- **Engine-name tests:** `verify_dxvk_engine_name_gpu.py` (SDR cases) passes on
  3.2; `verify_dxvk_engine_name_reload.py` passes from a short output path (from
  a long path no renderer log is written, on 3.1.1 as well). The `--with-hdr`
  cases fail on 3.2 and 3.1.1 alike: the display is not in HDR mode, so nothing
  presents in an HDR colour space.
- **Log check (production `frd9.dll` on 3.2):** `BACKEND selected=...
  runtime=v3.2 rules=dxvk fallback=0`; `BACKEND_WORK hdrBaseComposite=1
  pointPipelinePrewarm=1 asyncMaterialReadback=1 expandedHdrMaterial=1
  temporalZeroWeight=1`; `DXVK x86 pacing defaults applied=1`;
  `DXVK3 NVIDIA present-wait feature disabled` for both feature types.
- **HDR verifiers (`dxvk3` = 3.2):**
  - Pass: `verify_hdr_frame_gpu` (2,910 cases, legacy alpha oracle 84 cases),
    `verify_hdr_sun_gpu` (57 cases).
  - Fail identically on 3.1.1: `verify_hdr_present_gpu` (`state.active&&target`,
    no HDR display), `verify_hdr_lifecycle_gpu` (stops after
    `create-additional-fp16`).
  - Fail before any DXVK code runs: `verify_hdr_particle_gpu` (harness compile
    error, `hdr_ui_patch.h` redefinitions), `verify_hdr_pipeline` (stale
    source-text assert).

### In game, x64 client (2026-11-29, `WowClient64.exe`, RTX 3080)

The packaged x64 renderer (`7f5ae073…`) with DXVK 3.2 x64 (`d96bbb82…`).

- **Log check:** `runtime=v3.2 fallback=0`, all five `BACKEND_WORK` features
  on, NVIDIA present-wait workaround active, read-back lock with NOOVERWRITE.
  Steady ~64 fps at 1280x720 with no resets, lost devices or long stalls.
- **World-cache errors (not DXVK):** 223 `WORLD geometry unavailable: Invalid
  FGS2 room diffuse`. `src/gi/world_gi.cpp` reads the version-3 room-diffuse
  block twice (the second loop came with upstream merge `399cdf47`). Separate
  fix.
- **Switching to MSAA 2x in fullscreen freezes the game, on 3.2 and on 3.1.1
  alike** (9,445 resets on 3.1.1, 7,783 on 3.2; every `Reset` returns `S_OK`,
  no DXVK errors). The game recurses through its own reset path:
  its device check (`WowClient64.exe+0x14c950`) resets when its pending-resize
  flag (`+0x1000`) is set, the post-reset restore (`+0x14e340`) always calls the
  check again, and its fullscreen `WM_SIZE` handler (`+0x1494e0`) sets the flag
  again. DXVK re-applies the fullscreen mode on every `Reset`
  (`Setting display mode` twice each). Not a 3.2 regression; it does not block
  the migration.

### In game, x86 client (2026-11-29, `Wow.exe`, windowed 2560x1440 @ 144 Hz)

The packaged x86 renderer (`d840f4e3…`) with DXVK 3.2 x32 (`6db168cd…`).
Logged in to a character; the device was destroyed cleanly on exit.

- **Log check:** `runtime=v3.2 fallback=0`, all five `BACKEND_WORK` features
  on, `DXVK x86 pacing defaults applied=1`, NVIDIA present-wait workaround
  active, read-back lock with NOOVERWRITE. No resets or lost devices.
- **DXVK log:** the 3.2 pacing string arrives as written
  (`...;d3d9.maxFrameLatency=1;`, no `dxvk.latencySleep`), with no
  unknown-option warnings; effective `d3d9.maxFrameLatency = 1`.
  `presentWait`/`presentWait2` = 0, `nvLowLatency2` = 0 (3.2's Auto is off on
  32-bit), present timing disabled. The old 3.1.1 pipeline cache was discarded
  once, as expected.
- The same `Invalid FGS2 room diffuse` world-cache errors as on x64 (160).
- Not measured: this log has no frame-interval lines, so x86 pacing against
  3.1.1 was not compared.

### NVIDIA covered-window stall (2026-11-29, x64 client, exclusive fullscreen)

- **Workaround off** (`DxvkPresentWaitWorkaround=0`, the harder case): DXVK 3.2
  enabled `presentWait2` (`presentWait` stays 0 without `presentId`); the
  driver offers `VK_EXT_present_timing`, but every presenter reports `Present
  timing disabled`. The window was covered and restored, and the swapchain was
  recreated three times, with **no stall**.
- **Workaround on** (default): the present-wait features stay hidden, so there
  is no present wait left to block; the x64 and x86 sessions above ran this way
  without stalls.
- Verdict: no covered-window stall on 3.2. The workaround stays on by default.
  3.2 may no longer need it, but it is the known-safe setting; revisit
  separately if the pacing cost matters.

Skipped by decision (2026-11-29): x86 frame pacing numbers against 3.1.1, and
the in-game MSAA screenshot.

Phase 3 is complete.
- **Performance:** compare 3.1.1 and 3.2 from the same view, against baseline
  `ccfb55ee`.
- **HDR on an HDR display:** the HDR engine-name, present and lifecycle cases.
- **Caches:** the material cache is keyed to the backend DLL's hash, so expect
  one cold-cache run.

## Phase 4: cleanup

Keep `tools/dxvk-3.1.1-download` until the comparison is finished.

Status (2026-11-29): no tracked code uses `tools/dxvk-3.1.1-download` any more.
It is kept for now (decision): perf comparisons against baseline `ccfb55ee`
still run on 3.1.1, so it stays useful for A/B runs. Delete it once 3.1.1 comparisons are no longer needed.
