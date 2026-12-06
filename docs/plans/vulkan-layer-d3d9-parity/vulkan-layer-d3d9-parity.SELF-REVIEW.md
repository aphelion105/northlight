# Self-review — main → upstream/main

**Outcome** 13 findings — 11 fixed, 1 dismissed, 1 deferred — the last fix (a comment move) was not re-reviewed

**Caveat** Fixes not re-reviewed: round 4 would be needed for R3-1 (comment order in `vklayer_logic.h`, no code change). The `src/proxy/renderer.cpp` refactor (shared `readPanelConfig`, `masterHotkeyPressed`, `KeyEdge`) was reviewed statically only: `build_renderer.py --native-static` needs clang++ from a VS prompt and only ran its resource step, so that file is not compile-checked.

**Reviewed** working tree on `a910dfa3` (`main` vs `upstream/main`, merge-base diff) — unpinned — 11 files, +319 −30

**By** Claude Code (Claude Agent SDK desktop app), Sonnet 5.5 — self-review v1.3, 2026-12-04

**Verification** `python tests/test_vklayer_logic.py`: all checks passed (new checks written first and seen failing for finding 1 and R2-1). `python scripts/build_vulkan_layer.py` builds the layer after every fix. `python scripts/run_tests.py --suite vklayer --strict`: 8/8 pass (including `test_vklayer_gpu.py`) on the final state; one earlier run failed in `test_vklayer_gpu.py:363` with "Cannot replace northlight-settings.journal (read-only or locked by another program)" and passed on rerun. In-game check of Ctrl+Shift+F10/F11/F12 stated as done by the author (recorded in DECISIONS.md); not repeated after the review fixes.

<details>
<summary>Review details (3 rounds)</summary>

**Intent** Host the shared settings panel in the x64 Vulkan layer: a panel session wired into QueuePresentKHR so that, with SettingsOverlay on, Ctrl+Shift+F11 opens the panel, Ctrl+Shift+F10 toggles effects off/on and Ctrl+Shift+F12 cycles debug views (wrapping); diagnostics edits are live-only overrides; a closed panel costs no per-frame Vulkan work. (From plan step 4.3; round 2 added "code shared with the native Vulkan host goes into backend-neutral helpers", from finding 2.)

**Project rules** `.agents/docs/self-review-rules.md` not present

**Diff** `7d58ce6c6d009ca56574884693934768f81c620d`

**Metadata** `434f7f3de5c5709d55c8acce3236df229ff5a2a1` (no PR, no commits ahead of target; subjects, title, body and issues empty)

**Procedural** Untracked `scripts/build_installer_x64.ps1`, `build_native_vulkan.ps1`, `run_gameplay_benchmark_{northlight,stock}_x64.ps1` confirmed local-only by the author and excluded. The review ran on Sonnet 5.5 pinned as a general-purpose subagent (the stronger `sage` agent was blocked by the cost-routing hook); same model as the session. In round 1 the reviewer read a few plan lines it was told to exclude (by a docs grep) and did not rely on them. Reviewers wrote nothing into the repo (checked with `git status` / `git ls-files -o`). Round 3 ran on the delta only, with the full diff as reference; round 2 was full because no snapshot of round 1's state existed to diff against.

## Round 1 — working tree (diff `d5340aaa…`), 9 findings

1. `src/vklayer/settings_overlay.inl:457` — destroying any swapchain closed the panel of its window; a resize/fullscreen/vsync recreate (new swapchain created before the old is destroyed) dropped an open panel and its unsaved draft → **fixed**: close only when no remaining swapchain shows the window (`nlvk::windowStillShown`, tested)
2. `src/vklayer/layer_settings.inl:235-305` — `layerPanelFrame` copied ini read, F10 fallback and F12 edge code from `renderVulkanSettings` (`renderer.cpp`), against AGENTS.md "Keep the backends apart" and AC-18 → **fixed**: shared `src/overlay/vulkan_panel_session.h` and `src/core/key_edge.h`, used by both hosts
3. `PLAN.md` step 4.3 ticked but its "Done when" needs an in-game check that DECISIONS.md did not record → **fixed**: tick kept, DECISIONS.md line records the check as done by the author
4. `docs/x64-vulkan-layer.md` hotkey table and "Next steps" not updated for F10/F11/F12 and the panel → **dismissed**: PLAN step 5.2 / step 11 ("Update layer guide, migration plan and changelog") is the planned place and is still open
5. `layer_settings.inl:165-168` / `vk_layer_northlight.cpp:2135` — `layerDiagReset()` set the dirty flag after the poll had cleared it, so every debug.ini change rebuilt settings and logged twice → **fixed**: dirty flag no longer set there
6. `effect_host.inl:335` — `gpuBudgetLastMs` stored on every present, so it flipped to −1 despite its comment "last reading" → **fixed**: store only when `ms>=0` (see R2-1 for the follow-up)
7. `layer_settings.inl:89,155` — two comments separated from their functions by the new code → **fixed**: moved back
8. `layer_settings.inl:249` / `vklayer_logic.h` — `panelWanted(…, haveWindow)` always called with literal `true`; its test line covered an unreachable state → **fixed**: parameter and test line removed
9. `layerPanelFrame` — F10/F12 still work with `SettingsOverlay=0` (as in the native host) but wording said "with SettingsOverlay on" → **fixed**: DECISIONS.md line states it; test comment corrected

## Round 2 — working tree (diff `92543b6b…`), full (no round-1 snapshot to diff against), 3 findings

1. `effect_host.inl:335`, read at `layer_settings.inl:226,291` — after fix 6 the GPU time never expired: with effects off or on a loading screen the panel and performance monitor kept showing the last reading; the native host only reports readings under 1 s old → **fixed**: timestamp stored with the value, `gpuBudgetReadingMs()` / `nlvk::freshGpuMs` drop readings over 1 s old (tested)
2. `layer_settings.inl:220-221` — accepted-families loop duplicated the one in `layerSettingsStartup` → **fixed**: `layerAcceptedFamilies()`
3. `docs/development.md:9-11` — says F12 cycles views only "in the proxy and source-linked Vulkan client" and that views need effects on; the layer now has its own F12 cycle, which still runs the AO pass with effects off → **deferred**: note for step 11, update `docs/development.md` with the layer's F12 behaviour (not named in step 5.2)

## Round 3 — working tree (diff `5e0e62ec…`), delta of round 2 fixes, 1 finding

1. `src/vklayer/vklayer_logic.h:226-233` — `freshGpuMs` inserted between `windowStillShown` and its comment, so the comment sat on the wrong function → **fixed**: `freshGpuMs` moved below `windowStillShown` (not re-reviewed)

</details>
