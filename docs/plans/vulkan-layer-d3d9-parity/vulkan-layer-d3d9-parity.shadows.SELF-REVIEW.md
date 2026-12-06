# Self-review — commits 1739296, 2bc6fd9, b78b525, 1ed7669 (as one group) → 6498245c

**Outcome** 3 findings — 2 fixed, 1 fixed then reverted and deferred — round 2 found the finding-1 fix broken

**Fixes not re-reviewed** the round-2 revert of the finding-1 test edit (comment and print text only), and no GPU test was run on any fix

**Reviewed** `17392965` plus unpinned working-tree fixes (3 files; group diff 14 files, +275 −94)

**By** Claude Code (Agent SDK), Sonnet 5.5 — self-review v(unversioned), 2026-12-06; review by Sonnet 5.5 (first attempt on Fable 5.2 failed on usage credits)

<details>
<summary>Review details (2 rounds)</summary>

**Intent** Carry the client's directional shadow settings into the Vulkan layer behind the Shadows gate, apply layer sun shadows after the pre-AO copy as D3D9 does, and apply them only while the client's own shadow quality is 0.

**Project rules** `.agents/docs/self-review-rules.md` not present

**Diff** `c3cf9e46d32acdc1cfefc4b574efc3a3af16538b` (`git diff 6498245c 17392965`; base is the group's parent because `upstream/main` already contains the commits)

**Metadata** `a48d686178627e9f65b96bb9086f13cd5d4e9d31` (commit subjects only, no PR)

Procedural: untracked `CMakeLists.txt` and `CMakePresets.json` are outside the group and excluded.

## Round 1 — `17392965`, 3 findings

1. `tests/test_vklayer_gpu.py:1450` — ordering check uses first `scene copy`, so the apply running before the pre-AO copy still passes → **fixed, then reopened in round 2**
2. `src/vklayer/native_shadow_state.h:5` — `nativeShadowOwned` is true when the layer may draw; name and comment read inverted → **fixed** (comment reworded; name kept to avoid churn in log string and tests)
3. `docs/x64-vulkan-layer.md:231` — static sun entry omits the client-shadow-quality gate and the silent no-op → **fixed**

## Round 2 — working tree on `17392965`, round 1 fixes (delta)

1. `tests/test_vklayer_gpu.py:1452` — the finding-1 fix counted `scene copy` entries, but timings merge passes by name, so it always fails; the log cannot show pass order → **reverted; ordering guard deferred**: author follows up by giving the apply's scene-copy pass its own name (`effect_host.inl:643`, `static_sun.inl:126`) so a test can pin the order. The test comment and print now state only what is checked (actor map first, AO last).

Hunks (b) and (c) held.

</details>
