# Vulkan layer: run world effects once per frame (handoff, 2026-12-18)

Backend: x64 Vulkan layer (`src/vklayer/`) on `WowClient64.exe` ("64wow v0.9.0"),
night in Dalaran. Read first: `.agents/docs/vulkan-layer-rules.md`,
`.agents/docs/live-client-testing.md`, `.agents/docs/testing-rules.md`, and the
earlier handoff `.agents/plans/dalaran-vanishing-shadows-handoff.md`.

## Goal

Inject the layer's world effects (`drawWorldEffects`) **once per frame, after
the frame's last world pass and before the overlay**, instead of at the end of
every world pass.

Acceptance:
1. At the Dalaran angles below, character shadows, building shadows and the moon
   stay on, including when the angle is held longer than the re-derived
   `HazeInputsHold`/`SkyHold` expiry, and at least 60 s. Report that expiry in
   seconds.
2. UI brightness does not change with camera angle.
3. `WORLDPASS shapes` shows exactly one effects injection (flush) per present in every
   frame layout seen (see "Frame layouts"), except that layout B's inline world
   tail may add a second (Phase 1 step 3). Count and report how often that
   happens.
4. Layer GPU time per frame (`GPUBUDGET sample ... layer gpu avg`) drops clearly
   from the current 6-7 ms at quality level 3. Report before/after, measured
   as in Phase 3.
5. `python scripts/run_tests.py --suite source --strict` passes; new logic has a
   unit test in `tests/vklayer_logic.cpp` written first and seen failing.

Non-goals: per-pass cost work, the far cache crop refusal, lamp shadows.

## Working tree you inherit (uncommitted)

`git diff --stat` touches `celestial_veil.inl`, `vk_layer_northlight.cpp` and
`vklayer_device_state.inl`, diagnostics only. Those three files are LF; files
this plan also edits are CRLF throughout: `src/vklayer/vklayer_logic.h`,
`tests/vklayer_logic.cpp` and `docs/x64-vulkan-layer.md`. The vanishing
shadows and moon are therefore **back** in this build.

- **Minimal overlay fix, tried and reverted.** It made a repeat pass on the
  learned pair count as world when it executed secondaries or drew the sky. It
  fixed the shadows and the moon, but **the UI brightness then changed with
  camera angle** (seen only with the fix). Main suspect: passes that got effects
  contained the floating names. The name mask can fail
  (`NAMEMASK a pass could not be recorded`, logged only once per run), so bloom
  and night brightness landed on the names. Which UI changed was never
  confirmed; ask the user. Make sure this design does not bring the regression
  back.
- **Diagnostics, to remove before commit**:
  - `MASKGATE` closed/open/stats lines in `drawWorldEffects`;
  - the `ReplayStats::noteMissing/noteBroken` fields;
  - `ReplayList::brokenWhy/primaryBrokenWhy`;
  - the `CELESTIAL body=… outcome=…` lambda in `drawCelestialBodies`;
  - `passDiag` (`WORLDPASS shapes`) and its `diag(...)` calls in `passEnded`, plus
    the `{flags}` block before `drawNightBrightness`.

  Keep `WORLDPASS shapes` until acceptance 3 is proven, then remove it.
- Do not commit without asking. Show exact git commands first (user rule).

## Evidence (layer logs, copies in the old session's scratchpad)

- The device draws 2-3 world passes per present on the same colour/depth image:
  render pass `…750` (clears; terrain/WMO, sometimes models and sky inline), then
  one or two `…2d0` passes (load). Overlay passes on `…2d0` follow, inline (no
  secondaries).
- Every injected world pass runs the full effect chain. That is about 2× GPU per
  frame and explains GPUBUDGET 6-7 ms against roughly 3.7 ms summed per-pass
  averages.
- Which pass holds the models and the sky (2 sky-layer draws) depends on the
  camera angle.

### Frame layouts

`rp:executes:decision[models/actors/sky]`:

| Layout | Passes | Seen at |
|---|---|---|
| A | `750:0-3:I[0/0/0] > 2d0:4-9:I[0/0/0] > 2d0:3-6:I[30/80/2] > 2d0:0:O[4/6/0] > 2d0:0:O[0/0/0]` | most angles |
| B | `750:0:I[0/0/0] > 2d0:2:I[0/0/0] > 2d0:0:?[15/40/2] > 2d0:0:O[0/0/0]` | world tail drawn inline (bad angles) |
| C | `750:0:I[7/16/2] > 2d0:0:I[0/0/0]` | sky and models in the clearing pass; nothing on `2d0` after (looking up at the moon) |
| D | `750:0:N > 2d0:6:I > 2d0:5:I[27/74/2] > 2d0:0:O` | clearing pass draws no models |

Unknowns, settled in Phase 0:
- whether all passes of a frame are in one primary command buffer;
- the `VkSubpassContents` of each Begin;
- whether the last pass in layout C (`2d0:0:I[0/0/0]`) is really the overlay;
- the submit order of primaries.

## Code map

- `CmdBeginRenderPass*` → `passBegun` (`vk_layer_northlight.cpp`, ~4278 / ~3850).
  It is called **before** the begin is forwarded, so the layer can still record
  commands there, outside any render pass.
- `CmdEndRenderPass` → `passEnded` (~3942). It holds the world-pass decision:
  - `proven` (≥4 secondaries);
  - learned pairs in `dev->worldPasses`;
  - the overlay rule, inline (~4031): a learned pair already seen this frame
    (`i->second.frame==frameNow`) is the overlay;
  - the inline pre-pass (`prepassInjects`, `PrepassClaims`, `prepassKey` journal copy);
  - `RestoreState` (rebinds the primary's state after injection);
  - the `InlineJournal` destructor (clears inline journals at pass end).

  It ends with `updateFrameState` + `drawWorldEffects`.
- `drawWorldEffects(cb, dev, pass, state, settings)` (~3385) consumes
  `OpenPass::secondaries` for masks, haze inputs, actor replay and sky layers.
- `worldFrame()` = presents (+ fixture submits): the frame counter for "seen this
  frame".
- Per-pass counters that become per-frame once this lands:
  - `skyTextures.worldPasses`, which drives `canSuppressBillboard`'s
    `lastCelestialFrame + 1 == current`;
  - `HazeInputsHold::HoldPasses = 3600`;
  - `FrameState.serial`, which also drives `SkyHold::HoldPasses = 3600`
    (`frame_state.h`);
  - `flashFrameNow` in `drawWorldEffects` (`skyTextures.worldPasses + 1`);
  - `HostTimer::frames` behind `EFFECTS gpu ms per pass (… world passes)`
    (`effect_host.inl`).
- `EndCommandBuffer` is only resolved (`X(EndCommandBuffer)` in
  `NL_DEVICE_EXTRA`, ~308), not intercepted: flush (b) must add the hook.
- `CmdBeginRenderPass2`/`2KHR` call `passBegun` without the subpass contents;
  only the legacy Begin passes it. Read `VkSubpassBeginInfo::contents` there.
- Per-command-buffer state is forgotten in `BeginCommandBuffer`,
  `ResetCommandBuffer`, `ResetCommandPool` and `FreeCommandBuffers` (~4181-4265).
- `vklayer_logic.h` (above `PrepassClaims`) records that the client spreads its
  frames over its primaries in no fixed order.

## Plan

### Phase 0: confirm the frame structure (diagnostic only, one live run)

Extend `passDiag` tokens with:
- the primary `cb` (last 3 hex digits);
- the begin's `VkSubpassContents` (`i` inline / `s` secondaries);
- whether the pass is followed by another pass on the world fb **in the same
  primary**.

Also log the primary order per `QueueSubmit`, `QueueSubmit2` and
`QueueSubmit2KHR` for one present every second.

`passDiag` logs only passes on the world framebuffer (`if(diagWorldFb)`), and
logs no barriers or copies. Flush rule (a) triggers on non-world passes and
rule (c) on barriers and copies, including between two world passes of a frame,
so also capture one frame per
angle with the existing capture mode (Ctrl+Shift+F9 or a `capture.request`
file in the layer directory): it dumps every pass, barrier and copy per primary
at `QueueSubmit`.

Ask the user for one run: a good angle, the bad shadow angle and the bad moon
angle, each held 20 s, with timestamps.

Decide from the data:
- **D1:** do all world passes and the overlay of a frame sit in one primary, in
  that order? If yes, use Phase 1 design A. If not, use design B. The
  `PrepassClaims` comment (Code map) suggests frames are spread over primaries,
  so do not assume A.
- **D2:** is the overlay always inline and free of models/sky? And is every
  inline world tail detectable only at its end (because sky/models are seen only
  while it records)?
- **D3:** which commands sit between the last world pass and the flush point
  (state binds, barriers, copies on the world image), and how often? Does a
  barrier, copy or non-world pass ever sit between two world passes of a frame
  (`750` and `2d0`)? If so, rules (a)/(c) flush early and the frame injects
  twice: stop and ask before Phase 1. Also count how often the primary state
  journal breaks between a world pass and the flush point.
- **Layout C:** if its last pass (`2d0:0:I[0/0/0]`) is the overlay, no flush
  rule fires before it (its pair had no world pass this frame). Stop and ask
  before Phase 1, with a proposed extension of rule (a).

### Phase 1: deferred injection

Write Phase 2's tests first and see them fail before any Phase 1 code.

Design A (if D1 says yes):
1. **Accumulate the frame's world passes per primary.**
   - At `passEnded` of a world pass, stop injecting.
   - Append the pass to a per-primary `PendingWorld`: its secondaries in order;
     for inline passes, a journal copy (because `InlineJournal` clears the
     original) under its own key per pending pass: `prepassKey` gives one slot
     per primary, and layout C has two inline passes in one primary; the rp/fb.
   - Clear `PendingWorld` and its journal copies wherever the layer forgets
     per-command-buffer state (Code map).
   - Remove `PrepassClaims` and its skip logic, and its test `prepassClaims` in
     `tests/vklayer_logic.cpp` (and its call in the test list), keeping its
     `prepassInjects` checks: `prepassInjects` stays in use (`passEnded`
     ~4027). With deferral, a pre-pass no longer takes the effects early.
2. **Flush points**, in order:
   - **(a)** In `passBegun`, when a pending primary begins a pass that **cannot
     be world**: Begin with `VK_SUBPASS_CONTENTS_INLINE` on a learned pair that
     already had a world pass this frame (the overlay candidate), or any non-world
     framebuffer. Call `drawWorldEffects` once with the merged pending passes
     **before** forwarding the begin.
   - **(b)** If no such pass comes, flush at `EndCommandBuffer` of that primary
     (hook it; see Code map). An ended primary cannot be recorded into, so there
     is no later fallback inside it.
   - **(c)** A barrier or copy on the world image while world passes are
     pending (`CmdPipelineBarrier`/`2`/`2KHR`, `CmdCopyImage`,
     `CmdCopyImageToBuffer`, `CmdBlitImage`, `CmdResolveImage`, which the layer
     already hooks for capture) flushes before it is forwarded, so the
     effects see the render pass's `finalLayout` that `hostWorld` assumes.
   - At every flush point, restore the primary's state as of that point
     (`primaryState`), not the ops saved at the pass's End: the client may have
     bound pipelines or set viewports since. If that journal is broken
     (`primaryBroken`, which clears `primaryState`), skip the injection for
     that frame and count it in the log; never let the client's next commands
     run on the layer's state.
3. **Inline world tail (layout B).** The flush at (a) runs before a pass that
   later turns out to be world (it draws sky/models inline). At its end, inject
   effects again for that pass only, and only when it drew sky-layer draws (B's
   tail `[15/40/2]` draws 2). `passEnded` classes such a repeat on the learned
   pair as the overlay, so that decision cannot be the trigger; and the layout A
   overlay `2d0:0:O[4/6/0]` draws models and actors too, so models alone must not
   trigger it. Phase 0 (D2) confirms the overlay never draws sky at any angle. That double cost stays in this one layout,
   but it stays correct, and it is still fewer runs than today.
   - Only if Phase 0 shows this layout is common: consider deferring further,
     to the next Begin/End of the primary after that pass.
4. **Merged inputs.**
   - Build one `OpenPass` with all pending secondaries in execution order and the
     last pass's rp/fb/area. OR the per-pass flags (`legacySecondary`,
     `waterCaptured`, `waterBlocked`, `earlySpellSplit`, `magmaBracket`,
     `magmaColourBracket`); keep the latest `earlySpellStamp`.
   - Other per-pass work in `passEnded`: `updateFrameState` moves to the flush
     and runs on the merged pass (so `serial` and `readHazeCandidate` become per
     frame). For the rest (`recordTerrainWeatherWorld`, `terrainAutoWorld`, the
     aurora calls, the water capture-plan record, the marker modes): anything
     that reads `OpenPass` secondaries or flags, or draws into the world image,
     moves with the flush; the rest stays per pass.
   - Check every consumer handles lists from both render passes:
     `replayMasks`, `readHazeCandidate`, the actor replay
     (`drawExactDepthMask`, `replayActorProjection`, which take only journals with
     an inherited pass), `drawSkyLayersAndForeverDome`, the water/tideglass
     capture paths, and `RestoreState`.
   - Render-pass compatibility: masks and actors replay into the layer's own
     passes, so `…750` vs `…2d0` should not matter. Verify that the pipeline mask
     variants are keyed per pipeline, not per render pass.
5. **Per-frame counters.** Once injection runs once per frame:
   - the sky suppression counter now steps by 1 per frame (check
     `canSuppressBillboard`);
   - re-derive `HazeInputsHold::HoldPasses` and `SkyHold::HoldPasses` as
     frames, and check the other per-pass counters in the Code map;
   - the GPU budget per-frame sample is now exact.

Design B (passes spread over several primaries): flush at `QueueSubmit` by
inserting a layer-owned primary after the one holding the last world pass. Only
valid if the overlay is in a later primary than the last world pass; Phase 0
answers that. This is more work (layer command pools, semaphores and the fence
already handled in `QueueSubmit`). Stop and ask the user before starting it.

### Phase 2: tests (write first, see fail)

Put the decision logic in a pure helper in `src/vklayer/vklayer_logic.h` (no
Vulkan types; handles as integers), for example
`FrameWorldPasses::onBegin(...)` / `onEnd(...)` returning `Flush` / `Defer` /
`ReinjectTail`. Test it in `tests/vklayer_logic.cpp` with layouts A-D above:
- layout A → one flush, before `2d0:0:O`;
- layout B → flush before the inline tail, then reinject at its end;
- layout C → one flush: before `2d0:0:I[0/0/0]` if Phase 0 shows it is the
  overlay, otherwise at the end of the primary;
- layout D → one flush.

Also test that a frame with no overlay flushes at the end of the primary, and
that a barrier or copy on the world image after the last world pass flushes
before it.

Run `python tests/test_vklayer_logic.py`, then the source suite. The logic test
needs Zig, so run it outside the sandbox.

Affected GPU tests: `tests/test_vklayer_gpu.py` (the `vklayer` suite in
`tests/suites.json`, not part of `source`). Its fixtures in
`tests/vklayer_gpu.cpp` assume injection at End (`// the layer injects its
passes here`, ~1027 and ~1042). The default fixture reads the image back
(barrier + `vkCmdCopyImageToBuffer`) after the world pass and before
`vkEndCommandBuffer`; the `NORTHLIGHT_TEST_WORLD_INLINE` fixture's overlay uses
another render pass (`overlayPass`) on the world framebuffer, which flush rule
(a) does not match. Move that overlay onto the world render pass (the learned
pair), as the client's layout A does, and keep its check that the layer leaves
the overlay's state as it was and puts no effects on it. Update the default
fixture to the new flush points too, and
run `python scripts/run_tests.py --suite vklayer` outside the sandbox.

### Phase 3: build and live check

```
python scripts/build_vulkan_layer.py
```

Run it outside the sandbox. The user copies
`out\vklayer\VkLayer_northlight.dll` to
`D:\Games\wow64\northlight\VkLayer_northlight.dll`.

Live test (user):
- the good angle, then the bad shadow angle and the bad moon angle, each held
  as acceptance 1 requires;
- watch the UI brightness while turning.

Check in the log (`D:\Games\wow64\northlight\northlight-vklayer.log`,
overwritten every run, so copy it first):
- one effects injection per present in `WORLDPASS shapes`, counted by a token
  logged at each flush (each `drawWorldEffects` call). The existing `{…}` token
  is logged near the end of `drawWorldEffects`, so its early returns (e.g.
  `if(!hostWorld(dev,pass,world))return;`) hide injections;
- `{samhl/c2}` on the merged injection;
- `GPUBUDGET` before and after, measured per `live-client-testing.md`
  "Performance A/B": character parked, camera still, baseline (HEAD plus the
  diagnostics) and candidate alternated with identical settings; repeat any
  pair that differs by less than about 1 ms.

### Phase 4: clean up and hand back

- Remove all diagnostics listed above.
- Update `docs/x64-vulkan-layer.md` if it describes per-pass injection.
- Check EOLs: `git diff HEAD --stat` against `--ignore-space-at-eol`.
- Propose a commit message; commit only on the user's go-ahead.

## Risks

- Merged replay across two render passes: a list recorded for `…750` that
  depends on that pass's state or subpass may not replay into the layer's
  mask pass. Look for `MASKS secondary … left out` and `MASKGATE closed`.
- Effects recorded at a Begin or End that is not in the same primary as the depth
  writes they read: Phase 0 D1 rules this out for design A.
- The reverted minimal fix also counted a repeat pass that drew the sky as
  world, and the UI brightness then changed. The layout B reinject uses the same
  sky signal: watch the UI brightness at the B angles.
- The inline world tail (layout B) gets a second injection by design. It should
  be rare; measure it (acceptance 3).
- Shared code: `src/lights/point_light_shadow.h` and other shared helpers belong
  to D3D9 too. Keep this change inside `src/vklayer/` and
  `src/vklayer/vklayer_logic.h`.

## Phase 0 results (live run 2026-12-18 14:02-14:05, 14162 frames after 14:03)

Log copy: session scratchpad `phase0.log`. Angles: good moon 14:03:50, bad moon 14:04:23, bad shadow 14:04:47.
UI that changed brightness with the reverted fix: action bar (bottom), minimap (top right), player HP bar (top left).

- **D1: yes, design A.** Every world pass and overlay of every frame is in one primary (`8d0`); the only other
  primary (`0d0`) is submitted before it. No frame mixes primaries.
- **Contents split the passes cleanly.** Every pass begun with secondaries (`s`) is world. The current bug: the
  world tail `2d0 s:N:O[models/actors/2 sky]` is classed as the overlay and gets no effects in 7539 of 14162
  frames (shadows and moon drop). Non-first inline (`i`) passes are the overlays, except the rare inline tail below.
- **Layout C overlay confirmed.** `750i:0:I[M/A/2] > 2d0i:0:I[0/0/0]` (4741 frames, mostly the good-moon angle): the
  last pass matches the final overlay of every other layout (`2d0i:0:O[0/0/0]`, always last). Today it gets effects
  at its End, i.e. over the UI. Rule (a) as written misses it (its pair had no world pass this frame).
  Proposed rule (a): flush before **any inline Begin on the world framebuffer while the primary has pending world
  passes**, and before any Begin on a non-world framebuffer.
- **D2: inline world tail exists, rare.** `2d0i` drawing models + 2 sky draws after pending world passes: 261 frames
  (1.8%), all at 14:03 while turning. Flush before it, reinject at its End when it drew sky (Phase 1 step 3).
  The overlay `2d0i:0:O[2/4/0]` draws models/actors but never sky.
- **D3: not answered.** No capture was taken (Ctrl+Shift+F9 / `capture.request`).
- **Captures** (second run, log copy `phase0-captures.log` in the session scratchpad; capture1 working moon = layout C,
  capture2 broken moon, capture3 broken shadows, capture4 very broken shadows; 2-4 are the same 5-pass layout).
  World colour image `…418d0`, world fb `…c10`. Each frame sits in one primary; the client alternates two
  primaries (`8d0`/`0d0`) across presents.
  Frame order, every capture:
  `750 (clear, world)` › [`2d0 s` world] › [`2d0 s` world tail: models + sky, today classed O] › [`2d0 i [0/2/0]`] ›
  barrier world colour 5→6 + BLIT world colour → `…96cd0` › three 640x360 passes on other fbs (`fd0`, `190`) ›
  `2d0 i [0/0/0]` on the world fb › swapchain pass (rp `fd0`, fb `5d0/710/850`, load don't-care).
  So layout C's last world-fb pass comes after the client's own scene copy and small passes (looks like a glow
  composite); the UI is drawn in the swapchain pass, which never gets effects.
- **D3: yes, a barrier sits between every pair of world passes.** Before every Begin on the world fb the client
  records a barrier pair on the world colour image, `5→2` then `2→5` (BOTTOM_OF_PIPE→TOP_OF_PIPE), including
  between `750` and `2d0`. Rule (c) as written would flush after the first world pass in every frame. No copy,
  blit or non-world pass ever sits between two world passes.
  Proposed rule (c): flush before a barrier that moves the world colour/depth image to a layout other than
  COLOR/DEPTH_ATTACHMENT or the pass's finalLayout (here 5→6 before the BLIT), and before a copy/blit/resolve
  that touches it. With that, layout C flushes at the 5→6 barrier and layouts A/B at the inline Begin (rule a).
- **UI pass (correction):** the minimap viewport is drawn in the last inline `2d0` pass on the world fb, after the
  client's glow passes, not in the swapchain pass. Layout C today injects after that pass, i.e. over the UI.

## Phase 1/2 status (2026-12-18)

Implemented (design A, narrowed rules a and c): `nlvk::FrameWorldPasses` + `leavesWorldLayout` in `vklayer_logic.h`
with `frameWorldPasses` tests (seen failing first); `passEnded` defers, `flushWorld` / `injectWorld` /
`flushOnWorldImage` / `EndCommandBuffer` hook; `PrepassClaims` removed; holds now 1800 frames (`HoldFrames`).
GPU fixture: `layouts`/`area` priming passes submitted as their own frame. Source + vklayer suites pass.
Next: Phase 3 live run (baseline = Phase 0 DLL), then Phase 4 cleanup + docs.

## Phase 3 live run 1 (2026-12-18 15:02-15:06, new DLL)

User: UI brightness fixed; good-moon angle shows no moon (sometimes one frame); bad moon 15:02:33; bad shadow
15:03:50 "buildings not as dark as before". 15:05:06-15:05:51 = user cycling `LAYER debug view` (all `{/c0}`): ignore.
- One `!` per present in every layout; no `!x-`, no `EFFECTS skipped`, no `!b`. Layout C flushes at the 5->6 barrier
  (`!c{samhl/c2}`), layout A at the inline Begin (`!a{samhl/c2}`).
- Layout B (`... > !a{mhl/c2} > 2d0i:R[S]{samhl/c2}`) is ~20% of frames (15:04:46-15:05:06, 15:05:59-15:06:23), not
  1.8%: the full effects run twice there (stacked lighting/bloom, GPUBUDGET 4.0-4.5 ms vs C 3.05, A 2.39).
- Moon: every C/A flush draws the lunar glare over sky layers (c2), yet it is not visible. Phase 0 capture1 shows the
  working moon came from the second, post-UI injection (`NORTHLIGHT_LUNAR_GLARE_PASS` after the UI pass, no sky layers,
  "drawn as disc"): the same injection that brightened the UI. The pre-glow over-sky-layers draw was likely never
  visible at that angle. Suspects (shader `CelestialDiscPS` sky-composition branch + `protectedCelestialPixel`):
  sky-layer transmission (layers.a) from the replayed sky draws, the effect mask (effect=55 draws in layout C), the
  strict far-depth gate. Do not fix by drawing after the UI pass.

## Layout B fix (2026-12-18)

Captures 2-4: the pre-barrier `2d0i` pass draws 62-163 models + particles (the world's inline tail), in layouts A and B;
the `[0/2/0]` tokens undercount (modelCount = fog-source models only). So rule (a)'s inline-Begin-on-world-fb flush put
the effects before world content every frame (A) and ran them twice (B, Reinject). Fix: `FrameWorldPasses` learns from
the last inline world-fb pass begun with passes held (a probe) whether it drew scene (`sceneDrawClass`: terrain, WMO,
model, particles, liquid; counted per journal as `sceneDraws`); if so the next one is held (Defer) and the flush is at the
5->6 barrier (rule c). A held probe that draws no scene flushes after itself (`F`, `!e`, one frame); an unheld one that
drew sky still reinjects (first frame / layout change only). Without glow the UI pass is a probe with no scene: flushed
before, every frame. Tests written first and seen failing.

## Moon investigation (2026-12-18)

Run 3 (15:48-15:50): one `!c` per frame in every layout, no `R`/`F`: layout B fixed. GPUBUDGET 8-9 ms there, mostly
static moon maps (far 6.0 ms/run, far terrain 4.6, near 2.4; phase 0 ~0.4 each); they draw the cached static mirror,
not the merged lists, so likely the spot. Same-spot A/B still owed.
Moon: lunar glare over sky layers (`CelestialDiscPS`, DiscSkyComposition.x=1) returns 0 when the strict far-depth gate
fails, is discarded by `protectedCelestialPixel` (water mask r>0 or any effect mask channel >0), or is scaled by the sky
layers' alpha (transmission). Effect mask = particles, projected, ripples, weather and fixed-function draws
(EffectMaskClasses); layout C replays ~55 effect draws incl. fixed-function world-space quads (capture1 line 3986,
alpha-blended, marks a). Asked the user for live debug.ini checks at the good-moon angle: masks=0, then
hide=fixedfunction / hide=particle.
User: masks=0 does not bring the moon back -> not the masks. Phase 0's post-UI disc draw shared the same depth gate and
worked, so the remaining difference is the sky-layers branch: contribution scaled by layers.a (sky-layer transmission).
Added diagnostic `SKYLAYERSDIAG` (sky_textures.inl, remove in Phase 4): per second, lists / replayed / missing sky-layer
draws by role (bg, opaqueBg, fg) and the 1x1 transmission readback per body.
Run 4 (16:12:09 good moon, layout C `750i:D[2/14/2] > !c{samhl/c2}`): SKYLAYERSDIAG transmission 1.000, bg=1 fg=1
replayed, none missing, Forever dome active -> transmission ruled out. Disc branch vs sky-layers branch: terrain policy
x=0 in both. Added `MOONDIAG` (celestial_veil.inl, remove in Phase 4): the sky-layers glare pass inputs per second.
Run 5 (16:30): MOONDIAG inputs all healthy (edge ~1, weather 1, opacity 1, emission 1.1, r49=(1 1.1 1 1), r10.w=1,
LOD 0); drawn=1 every second. User: moon visible < 1 s while panning up, then gone. So the glare draw has sane inputs
and something after it (or its own output) loses the moon. Added `MOONPROBE` (sky_textures.inl + calls in passEnded +
pixel set in celestial_veil.inl, remove in Phase 4): world colour at the moon centre, read back after each stage
(0 sky layers/dome, 1 moon, 2 static sun/composite, 3 AO/night, 4 fog/haze, 5 sky clouds, 6 end). vklayer suite PASS=12.
Run 6 (16:44-16:45, good moon angle, moon not visible): MOONPROBE stage 1 (after moon) == stage 0 (before) at the moon
centre in every sample; no later stage changes it. So the lunar glare pass adds exactly 0: the shader returns 0 at the
moon. Inputs are healthy, masks ruled out, transmission 1 -> prime suspect the strict depth gate
(`rawDepth<1-2^-24 return 0`, rows[10][3]=1): the sky depth before the glow composite is likely just under 1 (sky dome
far geometry), while after the UI (Phase 0 visible disc draw) the depth was 1. Added debug.ini `moongate` (default 1,
diagnostic, remove in Phase 4): 0 turns the gate off.
Run 7 (16:50-16:53, moongate=0): moon now drawn, but only over scenery (towers), not over sky pixels (screenshot).
So two zeroes: (1) the depth gate rejects sky pixels (sky depth < 1-2^-24 before the glow pass), (2) with the gate off,
sky pixels still get nothing: suspects layers.a (sky-layer transmission) = 0 on sky pixels, or the effect/water mask set
on sky pixels. The SKYLAYERSDIAG 1x1 readback (1.0) may not sample the same thing. Extended MOONPROBE: stages 7/8/9
read the sky-layers target, effect mask and water mask at the moon centre.
Run 8 (16:57:40, moongate=0, moon over open sky): sky layers a=255 (transmission 1), water mask 0, but the EFFECT
MASK at the moon centre is set (a up to 255, rgb up to 23, drifting over ~10 s). Capture1: the Dalaran skybox models
(class=model, alpha 81700d0 and additive 81300d0/959c0d0, viewport depth 1..1, mostly DRAW_INDEXED_INDIRECT_COUNT, so
skyDrawAction never sees them) are model overlays -> replayed into the effect mask -> `protectedCelestialPixel` discards
the moon wherever a skybox cloud crosses it. masks=0 test was invalid (outdoorSky requires masks: no celestial at all).
The depth gate was not the cause (towers failing it is correct).
FIX: `nlvk::maskDraw(cls, modelEffect, skyBand)` (vklayer_logic.h), used by replayDraw: sky-band draws (viewport depth
1..1) never go into the water/effect masks. Test `maskDraws` written first, failed (4 checks), then passes. moongate
removed (test_vklayer_switches allow-list). vklayer logic + switches pass; vklayer suite PASS=11 before (switches only
fail, fixed); source --strict PASS=45. Diagnostics MOONPROBE/MOONDIAG/SKYLAYERSDIAG still in (Phase 4).

## Phase 4 (2026-12-18 17:30)
User: moon visible and correct with the maskDraw fix. Removed diagnostics: MOONPROBE, MOONDIAG, SKYLAYERSDIAG
(sky_textures.inl reverted to HEAD: it was clean at session start), moongate, MASKGATE, ReplayStats
noteMissing/noteBroken, brokenWhy/primaryBrokenWhy, passDiag/WORLDPASS, diagContents, SUBMITORDER, flushWorld's
reason char. Kept: the CELESTIAL outcome logger in celestial_veil.inl (uncommitted before this session, not ours; keep
it out of the commit). Docs: x64-vulkan-layer.md (once-per-frame injection, sky-band mask rule, timing wording).
EOL stats match. Build OK; logic pass; vklayer PASS=12; source --strict PASS=45.
Open: final DLL not run live; 60 s hold and bad-shadow angle not re-checked; GPU A/B skipped (run 2 budget 8-9 ms vs
Phase 0 ~3 ms, static moon maps 6 ms/run vs 0.4, cause unknown); Dalaran skybox clouds/stars now get haze/sky
clouds/solar glare (no longer effect-masked): compare visually.
