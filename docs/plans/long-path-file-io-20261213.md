# Long-path file I/O (past MAX_PATH)

Status: plan only, nothing implemented. Date: 2026-12-13.

## Problem

The renderer opens files with `_wfopen`, `CreateDirectoryW` and `std::filesystem` using ordinary
paths. Windows rejects those once the full path reaches about 260 characters (directories fail
at about 248), because the host process is `Wow.exe` or `WowClient64.exe` and is not long-path aware.
We cannot change its manifest, and `LongPathsEnabled` is a machine setting we cannot rely on.

A diagnostic capture adds about 170 characters below its root (`northlight-diagnostics/session-<pid>-<tick>-0/.capture-blobs/<64 hex>.tmp`).
A deep install folder, worktree or output folder therefore loses files silently.

Evidence (2026-12-13, `test_world_temporal_merge_gpu`): about 3 of 4 runs lost 21 to 51 capture files.
All 108 logged failures were `save errno 2` when opening `<sha256>.tmp`. Temp paths were 258 characters
in the failing runs and 257 in the passing one; the length moves with the digits in pid and tick.
The test now passes 5 of 5 after routing its working folder through `fp.short_path`,
which confirms the cause. The product still fails for any user with a long path.

Nothing reports the failure to the user. The caller only sees `saved=0`, and the capture journal
can then be incomplete.

## Goal and acceptance

- A diagnostic capture under a root of 300+ characters writes every file, on x86 and x64.
- Paths shorter than the threshold behave exactly as today (same strings, same calls).
- Log lines, journals and returned UTF-8 strings never show the `\\?\` prefix.
- Non-Windows branches are untouched.

Non-goals: a long-path-aware manifest, registry changes, vendored imgui/stb code, fixed-name files
beside the install (`renderer_log.h`, `settings_store.h`) unless the audit in step 4 finds a real risk.

## Design

Put the rule in one place, `src/core/utf8_path.h` (`NorthlightFiles`), which already owns UTF-8 to path
conversion and `open`. Windows only, behind the existing `_WIN32` guards.

1. `extended(path)`: if the path is not already `\\?\` or `\\.\`, make it absolute
   (`std::filesystem::absolute`), `lexically_normal()` it (the prefix disables `.` and `..` handling),
   convert `/` to `\`, and prefix `\\?\` (`\\?\UNC\` for `\\server\share`). Return the input unchanged if its
   absolute form is shorter than the threshold (proposed 240, below the 248 directory limit).
   Drive-relative (`C:foo`) paths are left alone.
2. `pathFromUtf8` returns `extended(...)`. `open(const path&, mode)` also applies it, so paths that were
   joined to a long path after conversion are covered. It is idempotent.
3. `pathUtf8` strips `\\?\` and `\\?\UNC\` before encoding, so the 31 call sites that log or persist
   paths see the ordinary form.
4. Callers that bypass the helper: `std::filesystem` calls in `src/core/diagnostic_files.h` take paths
   derived from `pathFromUtf8`, so they inherit the prefix. `CreateDirectoryW` in `src/world/world_diagnostics.h:32,34`
   also takes `pathFromUtf8(...)`. The remaining raw hits (about 95 in 46 files, mostly vendored or fixed-name)
   get a short audit; fix only paths that can sit under a capture or output root
   (`native_capture_windows.h`, `world_renderer.h`, `vulkan_effect_cache.h`, `material_disk_cache.h`).

Alternative considered: shorter session and blob names. It saves about 40 characters and only moves
the cliff. Rejected as the fix, though it is cheap and could ship alongside.

## Steps (test first, per project rule)

1. Red tests, no production change:
   - `tests/diagnostic_files.cpp`: build a root of 300+ characters with `\\?\` in the test setup, then call
     `enable`, `image`, `bytes` and `streamImage` with the ordinary UTF-8 string. Assert success and read
     the files back through the prefixed path. Fails today with errno 2.
   - `tests/test_utf8_paths.cpp`: assert `pathUtf8(pathFromUtf8(long))` round-trips without the prefix, and that a
     short path is returned byte for byte unchanged.
   - Keep both headers as they are (`requires=zig`); the long-path case is Windows only and is guarded
     by `_WIN32` inside the test, not by a new requirement.
2. Implement `extended`, `pathFromUtf8`, `open`, `pathUtf8` in `utf8_path.h`.
3. Re-run `test_diagnostic_files`, `test_utf8_paths`, `test_world_lighting_capture`,
   `test_world_screen_effects_gpu`, `test_world_temporal_merge_gpu` (one GPU test at a time, `-j 1`).
4. Audit the bypass list above, then fix only what the audit justifies.
5. Remove the `fp.short_path` workaround from the tests that need it only for this
   (`test_world_temporal_merge_gpu.py`, `test_world_lighting_capture.py`, `test_world_screen_effects_gpu.py`)
   and keep one of them running with a deliberately deep output folder as the integration proof.

## Risks

- `\\?\` skips Win32 normalization: forward slashes, `.`/`..`, and trailing dots or spaces all break.
  Step 1 normalizes them; the unit test covers mixed separators and `..`.
- `absolute()` resolves against the process working directory at call time, same as the OS would.
  A caller that relied on the game changing its working directory later already had that behavior.
- `pathUtf8` must strip the prefix on every path it returns, or journals and parity files will
  contain unusable names.
- `std::filesystem` on the mingw target must accept the prefixed paths. The new test checks this
  on both x86 and x64 before anything else is built on it.
- Any code that compares paths as strings (for example by prefix) must compare the stripped form.
  The audit looks for this in the 18 files that call `pathUtf8`.

## Open questions

- Is 240 the right threshold, or should every absolute path be extended? Extending everything is
  simpler but changes the path string handed to every API, including in logs of short paths.
- Should a failed capture write raise a visible diagnostic (an error line in the capture journal)
  independent of this fix? Today it is silent.
