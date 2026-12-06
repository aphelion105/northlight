# Self-review — main → upstream/main (docs changeset)

**Outcome** 16 findings — 15 fixed, 1 dismissed (two fixed ones carry a deferred or dismissed part) — the last two fixes were not re-reviewed

**Caveat** Fixes not re-reviewed: R3-1 (`docs/x64-vulkan-parity.md:472`, a file that joined the changeset after round 3's diff) and R3-2 (`docs/x64-vulkan-layer.md` "When changes apply", terrain-weather wording). Round 3 was the cap. Not read by the reviewers: guide sections not tied to a change (about lines 330-480 and 600-940 only sampled), `tests/vklayer_parity_inventory.cpp`, the other `src/vklayer/*.inl` effect files.

**Reviewed** working tree on `9c4f77bb` (`main` == `upstream/main`, merge-base diff) — unpinned — 7 files, +243 −110

**By** Claude Code (Claude Agent SDK desktop app), Sonnet 5.5 — self-review v1.3, 2026-12-05

**Verification** `python tests/test_vklayer_parity_inventory.py`: all checks passed (run after R3-1, before R3-2); `python scripts/check_layout.py`: layout ok. Doc claims were checked by the reviewers against `src/vklayer`, `src/settings` and `src/overlay`. Other suites (`--suite vklayer/source/architecture/gpu`) not run: documentation-only change.

<details>
<summary>Review details (3 rounds, numbered on from the earlier report)</summary>

**Intent** Document that the x64 stock-client Vulkan layer now reads the same player settings files and hotkeys as the x64 D3D9 proxy, with the D3D9 proxy as its reference: update the layer guide, migration plan and changelog (plan step 5.2) and tick the matching plan entries. (Derived from the diff and plan step 5.2's title; no PR or commits exist.)

**Project rules** `.agents/docs/self-review-rules.md` not present; `AGENTS.md` run as the governing-docs checklist.

**Diff** `e24406b5dad0b3774bd701fb5c4cd211158145d2` (the state round 3 reviewed; the final tree is `5810a64fc3610a9b487dd4c2dec16757e0c83aec`)

**Metadata** `434f7f3de5c5709d55c8acce3236df229ff5a2a1` (no PR, no commits ahead of target; subjects, title, body and issues empty)

**Procedural** `main` equals `upstream/main`, so the author chose the uncommitted work against HEAD as the changeset. The four untracked `scripts/*.ps1` files were confirmed local-only and excluded. The `docs/plans/vulkan-layer-d3d9-parity/*.REQUIREMENTS.md` and both `SELF-REVIEW*.md` files were excluded from the reviewers. Reviewers ran as general-purpose Sonnet 5.5 subagents, the same model as the session (the stronger `sage` agent is blocked by the cost-routing hook). Repo baseline: `find` timed out, so `git ls-files -o -m` and `git status` were snapshotted instead; status was unchanged after round 1 and showed only the author's edits after round 2. Files were staged by something other than the review mid-walk, so round 2's delta was the author's own list of edits, not `git diff`. `docs/x64-vulkan-layer.md` and `docs/plans/x64-vulkan-layer-migration.md` are CRLF in the base, against AGENTS.md's LF rule; left as is (converting rewrites whole files), and the edits keep each file's own endings. Rounds 2 and 3 ran on the delta only, with the full diff as reference.

## Round 4 — working tree (diff `5fafe582…`), full (first round of this report), 10 findings

1. `docs/x64-vulkan-layer.md:131-135` — env-var list names `GPU_FIXTURE` and `POINT_ATLAS`, which are build macros, not read via `getenv` → **fixed**: moved to a build-time-macro sentence
2. `docs/x64-vulkan-layer.md:564` — file table gives the `GPUBUDGET` frame step to `layer_settings.inl`; it is in `effect_host.inl:347` → **fixed**: phrase removed
3. `docs/x64-vulkan-layer.md:33-35` — "created with the D3D9 factory content" is true only for the quality file; a missing renderer file gets the HDR defaults from `migrateHdr` → **fixed**: First start bullet reworded. Part deferred: `layer_settings.inl:59` logs `SETTINGS created <file>` even when recovery or migration failed and nothing was written; author files a code follow-up
4. `DECISIONS.md` 5.2 line — says the guide names the six removed keys (`fogterrain`, `fognoise`, `hazeedge`, `hazesolar`, `aoactor`, `staticshadowfar`); the guide never does → **fixed**: sentence added to the Diagnostics bullet
5. `docs/x64-vulkan-layer.md:46-53` — "Every other effect is gated" list omits regional appearance (Sky, `shared_quality.h:21`) → **fixed**: added to the list and the "lose" sentence
6. `docs/x64-vulkan-layer.md:64-65` — says unused keys are hidden; only the fixed `hidden()` set is hidden, the rest is greyed → **fixed**: reworded
7. `docs/changelog.md:5-22` — gated-effects bullet vague and "off in the layer's own settings" confusing; `GpuBudgetMs` claim overstated (only the 48→40 march cut); `debug.ini` key list misses `equipmentfogtrace` and `tideglassmagmabracket` → **fixed**: all three rewritten
8. `docs/x64-vulkan-layer.md:43-45` — "panel changes apply live" ignores `liveQuality` restart-only keys → **fixed**: exception added
9. Stale counterparts: migration plan G4 (`:171-180`, `:626`) and the guide's Next steps item 1 still call the panel future work; `docs/architecture.md:16-34` and the guide's Tests section omit the new owners and three tests; release notes keep "keep your debug.ini" → **fixed**: G4 marked done, Next steps updated, architecture.md and Tests section extended. Release notes part **dismissed**: they are history, and the changelog now states the `debug.ini` change
10. `docs/x64-vulkan-layer.md` — `settings_ui.vert/.frag` listed in two tables → **dismissed**: both listings are correct and serve different tables; no reader is misled

## Round 5 — working tree (diff `f70468c1…`), round 4 fixes, 4 findings

R2-1. `docs/x64-vulkan-layer.md:43-47` — restart-only exception misses `AutoCavity` and `ActorShadows`, read once at startup (`vk_layer_northlight.cpp:4063,4066`) → **fixed**: both named
R2-2. `docs/x64-vulkan-layer.md:89-97` — `MAGMA_RECEIVER_VIEW` and `SKYCLOUD_VOLUME_UNAVAILABLE` are read only under `NORTHLIGHT_VKLAYER_GPU_FIXTURE` but listed as read by the layer → **fixed**: moved to the fixture-only sentence
R2-3. `docs/plans/x64-vulkan-layer-migration.md:183-186` — G4 marked done while the Status paragraph excluded the performance monitor, which the layer feeds (`layer_settings.inl:285-298`) → **fixed**: states the monitor is fed from the present path
R2-4. `docs/x64-vulkan-layer.md:66-68` — hidden-key list incomplete (`DepthFuncAware`, `MemMap`, `CaptureBudgetMiB`, …, and `[WaterIntegration] Enable`) → **fixed**: points at `hidden()` with an example

## Round 6 — working tree (diff `e24406b5…`), round 5 fixes, 2 findings — cap reached

R3-1. `docs/x64-vulkan-parity.md:472` — Next-step cell still says "Port the in-game settings panel and GPU budget controls", against the guide, changelog and plan G4 → **fixed**: clause replaced (tracker joins the changeset; not re-reviewed)
R3-2. `docs/x64-vulkan-layer.md:45-48` — startup-only list omits the terrain-weather part of `Weather` (and the actor mirror, already covered in the Tideglass bullet) → **fixed**: "for example" and terrain weather added (not re-reviewed)

</details>
