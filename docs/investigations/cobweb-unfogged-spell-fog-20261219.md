# Cobweb drawn on top of fog (Vulkan layer)

Investigated 19 and 20 December 2026 on `WowClient64.exe` (PE timestamp `0x6b268d51`) with
the x64 Vulkan layer. Status: **open**. One real bug was found and fixed (draws recorded inline
in a primary got no fog), but the cobweb itself is still black: it is a model-class alpha draw
that the fold fogs too weakly. **Read "20 December: what was fixed, what was not, and the dead
ends" first**; it supersedes the 19 December hypotheses and next steps below. This note
separates what was observed from what is inferred.

**Leading mechanism (inferred, not yet tied to the cobweb's own pipeline):** the updated
client records some world draws straight into a *primary* command buffer. The layer only
stamps a frame and leases a fog slot for one-time *secondary* recordings, so those draws
keep the stock pipeline: masked from world fog, never given fog of their own. Observed
behaviour matches a black, crisp, unfogged cobweb.

## Symptom

- In the Elwynn-style forest road scene with world fog on, a cobweb model hangs near the
  centre of the frame. It stays pure black and crisp, with no fog tint, while the geometry
  around it and behind it is fogged blue.
- It was present before and after the lantern fixes below, so it is a separate defect.
- Evidence: the player's screenshots (fog on, 19 December), not a frame capture.

## How fog reaches translucent draws

Two mechanisms must agree for a translucent draw (cobweb, glow sprites, particles):

1. **World fog composites skip effect pixels.** `visibleFogWater()` in
   `scripts/integrations/wowdecomp/shaders/VisibleFogSurface.glsl` reads the effect mask.
   The mask is written by a replay of effect draws after the world pass
   (`createMaskVariant` in `src/vklayer/vk_layer_northlight.cpp`). A pixel the effect covers
   gets no world fog (since the ring fix, fog is scaled by `1 - coverage` instead of
   dropped).
2. **The effect folds fog into its own colour.** `spellConsumerPipeline` in
   `src/vklayer/spell_fog_consumer.inl` builds a variant of the stock pipeline whose
   fragment shader is rewritten by `nlvk::foldSpellFog`. The variant is bound at draw time
   by `spellConsumerBind` and `spellConsumerDraw`.

A draw that is effect-marked but **not** folded therefore gets no fog at all. That is the
observed cobweb behaviour: it keeps its authored colour, black.

## Which draws are effect-marked

`createMaskVariant` marks a draw when its class is in `EffectMaskClasses`
(`vklayer_logic.h`: Particle, ParticleUnlit, Ripples, Projected, Weather, FixedFunction), or
when it is a `Model` with `modelEffect`:

- depth test on, depth write off, no stencil;
- a single colour attachment with blending enabled;
- `modelOverlay(blend)`: colour writes include rgb and `foregroundBlend` is not `Other`
  (alpha or additive).

## Which draws are folded

A pipeline is folded only if all of these hold (`spell_fog_admission.h`,
`vklayer_logic.h`, `spellConsumerPipeline`):

- no `pNext`, subpass 0, two stages, no library or derivative flags, single sample;
- stages use entry point `main` with no specialisation constants;
- dynamic state limited to viewport, scissor, depth bias, blend constants;
- depth test on, depth write **off**, compare op **`LESS_OR_EQUAL`**, no stencil;
- one attachment, blending on, write mask `0xf`, add op, colour factors equal alpha factors;
- blend factors are one of: alpha (`SRC_ALPHA`, `ONE_MINUS_SRC_ALPHA`), additive
  (`SRC_ALPHA`, `ONE`), modulate (`DST_COLOR`, `ZERO`), mod2x (`DST_COLOR`, `SRC_COLOR`);
- `spellFogClassBit` accepts the class: particle, particle-unlit and projected classes take
  all four blends; `Model` takes **alpha and additive only**;
- the render pass is a simple colour plus depth pass with a `B8G8R8A8_UNORM` target;
- the fragment module has its SPIR-V words recorded and the rewriter accepts it;
- at draw time: the secondary command buffer has a stock frame stamp, no app-extended
  descriptor sets, a free lease slot, and the stock frame is still open.

## Observed in the log

From `northlight-vklayer.log` after the stock-frame fix (22:04 session):

- `SPELLFOG stock additive pipeline matched`, `stock pipeline matched blend=2`,
  `blend=4`: some pipelines pass admission.
- `SPELLFOG stock draw leased blend=2` and `stock additive draw leased`: folding works for
  at least one alpha and one additive draw.
- No `SPELLFOG rewrite refused class=... blend=...` line appeared, so the rewriter did not
  reject any admitted class and blend pair.

The log has no entry for draws that fail **admission** (the checks before the rewriter), and
the per-draw fallbacks (`exact draw retained stock reason=...`) print only with the spell
trace diagnostic on. So the log cannot say why the cobweb pipeline was not folded.

## Hypotheses, ranked

1. **Pipeline fails a pipeline-state check. Not supported by the logs (see "Evidence" item 1).** The cobweb material likely uses state the
   admission rejects: `depthCompareOp` other than `LESS_OR_EQUAL`, depth write on, or a
   blend outside the four listed. It is effect-marked (it is not fogged by the world pass),
   so the mask accepted it but the fold did not. Most likely, because the two checks use
   different rules (see "Mismatch" below).
2. **Model class with a modulate or mod2x blend.** `spellFogClassBit` returns 0 for
   `Model` with blend above additive. Such a draw is not effect-marked by the model rule
   (`modelOverlay` is false for modulate), so it would get world fog. This does not match
   the symptom unless the cobweb is also in another marked class. Low.
3. **Pipeline is folded but the draw falls back to stock. Now the leading hypothesis.** Per-draw reasons are
   `missing-frame`, `app-extended-sets`, `stale-frame`, `lease-capacity`. A web drawn in a
   secondary buffer without a frame stamp, or after the stamp advanced, would draw stock.
   Plausible for one draw class only if the cobweb is recorded differently from lanterns.
4. **Alpha-test geometry written as opaque.** If the cobweb is an alpha-tested cut-out with
   depth write on and blending off, it is not translucent at all. World fog would then
   apply normally and it would not be black. Unlikely, given the symptom.

## Mismatch worth knowing

The mask rule (`modelEffect`) and the fold rule (`spellFogBlendState` plus
`spellFogClassBit`) are independent. A `Model` pipeline can be effect-marked and still fail
the fold, for example with depth compare `LESS` or an unlisted blend factor pair. Nothing
reports it. The fix direction, once confirmed, is either to widen admission or to leave such
draws out of the mask so the world pass fogs them.

## Cheapest falsification (items 1 and 2 done, see "Evidence")

1. Add one log line per distinct pipeline that is effect-marked in `createMaskVariant` but
   has no variant after `spellConsumerPipeline`, with the class, blend factors, compare op,
   depth write flag and the first failing admission check. One line per class and reason.
2. Run the scene with `SpellTrace` on (a diagnostics setting) and read the
   `SPELLTRACE ... folded=0/1` and `exact draw retained stock reason=` lines while the
   cobweb is on screen.
3. Toggle `SpellLayerClasses` to exclude one class at a time and see whether the web
   changes; a web that never changes belongs to a class the layer does not fold.

## Evidence from the 19 December runs

All from `northlight-vklayer.log` in `D:\Games\wow64\northlight\`, with the diagnostics
added the same day (see "Diagnostics added").

1. **Unfolded effect-marked pipelines are not the cause.** Only three distinct pipelines were
   reported: two `fixedfunction` pipelines with unmatched shaders (a no-depth-test alpha draw,
   probably UI; an additive or modulate draw the class does not take) and one opaque
   depth-writing `CDiffuse_T1`/`Combiners_Mod` particle-class pipeline. The opaque one is
   fogged normally: `effectBlend` (`vklayer_logic.h`) writes zero coverage into the mask for an
   opaque draw with depth write, so the world pass fogs it. An earlier version of this note
   and an earlier reply claimed the opposite; that was wrong.
2. **Admitted pipelines fold.** `SPELLTRACE ... folded=1` for every traced bind: `model`
   alpha and additive, `particle` alpha and additive. No `folded=0` line in any run.
3. **Per-draw fallbacks exist and are all `missing-frame` on a primary buffer.** With
   `NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE=1`, 240 `retained stock` lines in one window, every one
   `reason=missing-frame secondary=0`. No `stale-frame`, `app-extended-sets` or
   `lease-capacity`. The affected pipelines are alpha and additive `model` and `particle`
   pipelines, for example `Diffuse_T1:11`/`Combiners_Mod` alpha (`blend0=1(6,7,...)`) and
   `CDiffuse_T1:0(+11)`/`Combiners_Mod` alpha. The same kinds of pipeline also fold when
   drawn from a secondary buffer in the same window (240 folded draws).
4. **Not proven:** which pipeline is the cobweb. The web is alpha-blended M2 geometry, so it is
   almost certainly one of the alpha `model` pipelines in item 3, but no log line names it.

## Mechanism

`spellConsumerBegin` (`src/vklayer/spell_fog_consumer.inl`) sets `Recording::frame` only for a
**one-time secondary** buffer with `RENDER_PASS_CONTINUE` and an inherited render pass and
framebuffer. `spellConsumerDraw` returns the stock pipeline when `frame` is 0
(`missing-frame`). The slot copy that moves fog data to the GPU (`spellConsumerCopies`) only
walks a primary's `pass.secondaries`. A draw recorded inline in a primary world pass therefore
has no frame, no lease slot and no copy.

The fixture already knows the updated client records inline: `NORTHLIGHT_TEST_WORLD_INLINE`
in `tests/vklayer_gpu.cpp` ("the updated client's world pass with its draws inline").

## Failing test

`check_spell_fog_gpu` in `tests/vklayer_fog_gpu.py` now has an inline case, run first after the
reuse case. It uses a new fixture mode `NORTHLIGHT_TEST_SPELL_FOG=consumer-layer-inline`
(`tests/vklayer_gpu.cpp`): the stock additive translucent draw is recorded directly in the
primary's world pass instead of a secondary. It asserts that the pipeline matched, that the
draw was leased, and that its pixel is darker than the unfogged control.

It **fails for the intended reason**: `SPELLFOG stock additive pipeline matched` is in the
log, `SPELLFOG stock additive draw leased` is not, and the draw is never bound to a lease.
(Run: `python scripts/run_tests.py test_vklayer_gpu --timeout 2400`, about 3 minutes, outside
the sandbox. It stops at this assertion, which comes before the unrelated line-1800 failure
in "Known test state".) The control frame and the existing reuse cases are unchanged.

## Diagnostics added (keep or drop once the fix lands)

- `spellConsumerAudit` (`spell_fog_consumer.inl`): one `SPELLFOG effect-marked pipeline not
  folded pipeline=<handle> [<shader labels>] class=... reason=...` line per class and reason,
  with the pipeline state. Called after `createMaskVariant` in `CreateGraphicsPipelines`.
- `SPELLTRACE frame=N class=... blend=... retained stock reason=... pipeline=<handle>
  secondary=<0|1>` for every fallback inside the `SpellTrace` frame window
  (`spellTraceWindow`). The handle matches the `PIPELINE <handle> ... [labels]` line.
- Both are log-only. The layer built; they were exercised by the live runs above and by the
  GPU test run (the audit line appears in its log).

## Next steps (19 December, superseded: items 1 to 3 are done, see the 20 December section)

1. **Confirm the web.** Stand with only the cobweb in view, run with
   `NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE=1` and `SpellTrace` on, and check that a
   `retained stock ... secondary=0` pipeline handle is the web (look it up in the `PIPELINE`
   lines for its shaders). If the web's pipeline never appears there, this mechanism is not the
   cause; go back to the fog composite and mask.
2. **Make the failing test pass.** Give a primary-recorded draw a frame stamp and a lease, and
   include its buffer in the slot copy and the published medium. Read first:
   `spellConsumerBegin`, `spellConsumerDraw`, `spellConsumerCopies`, the lease and
   `earlySpellStamp` handling in `spell_fog_early.inl`, and `.agents/docs/vulkan-layer-rules.md`.
   Open design question: where a primary opens the world pass (`CmdBeginRenderPass` in the
   layer) and whether its draws can share the secondaries' lease pool. Keep x86 and the other
   backends unchanged.
3. **Re-run** the new case and the existing consumer cases in the same function, then the whole
   file.

## Related fixes made the same day

These are separate from the cobweb and are recorded so they are not confused with it:

- **Stock frame proofs.** The layer reads the client's stock frame serial after verifying
  five code proofs. The proofs were pinned to the 30 November exe, so on the 19 December
  exe the serial was unavailable and no draw was ever folded. Offsets and hashes were
  updated in `src/world/stock_renderer_frame_x64.h`. Regression check:
  `python tests/test_vklayer_frame_state.py --stock-frame <WowClient64.exe>`.
- **Lantern halo (black ring).** The fog composites discarded every pixel with any effect
  coverage, so the soft edge of a glow sprite stayed unfogged. They now scale fog by
  `1 - coverage` (`effectFogWeight`). Regression check: the partial-alpha effect quad in
  `tests/test_vklayer_gpu.py` (`NORTHLIGHT_TEST_EFFECT_ALPHA`). Confirmed in game.

## Known test state: `tests/test_vklayer_gpu.py`

The test is one long script, so the first failing assertion hides everything after it. It
was run with `python scripts/run_tests.py test_vklayer_gpu --timeout 2400` (3 to 5 minutes a
run, RTX 3080). Running the file directly fails earlier: `build_vulkan_layer.py` cannot open
`out/test-output/test_vklayer_gpu/layer/generated/lens_deposit_frag.h`, so use the runner.

Failures seen, in order (each run is a separate attempt; the working tree was being edited
by other work during the session, and the runner reported `STALE ... inputs changed` for
`tests/test_vklayer_gpu.py` and the fog plan documents):

| Run | Failing assertion | Notes |
| --- | --- | --- |
| 1 | Ridge fog check, `land == seam` shape: `((96, 57, 49, 96), (93, 56, 49, 96), (100, 73, 61, 96), (118, 91, 75, 96))` | Land and seam differ by 3, 1, 0, within the 4-level tolerance the staged version of the file allows. The run used the older exact-equality form, so the file changed under the run. |
| 2 | `device lifetime changed pixels in .after-destroy` | Early in the file, before any fog change of mine is used. Not reproduced in later runs. |
| 3 | Distant-water overlay, `volume_water[139][270] == pixels[139][270]` | Expected: this assertion required a partly transparent overlay (alpha .45) to stay unfogged, which the effect fog weight change deliberately alters. Replaced with a check that the overlay now receives fog on the share it does not cover. |
| 4 | Overlay shift against open-water shift | My first replacement was wrong: the overlay sits at a different distance, so the comparison was invalid. Reduced to "colour changes, alpha unchanged". |
| 5 | Line 1800: `static shadows did not change imported scattering (0 pixels)` | Scene `static-sun-fog` with `worldfog=1`, `godrays=0` against `godrays=1`; the test counts pixels where the godray frame is at least 2 levels darker, and needs more than 20. Got 0. Current state of the file. |

What is established:

- Everything before line 1800 passes with the current shaders, including the new partial
  coverage assertion (`fog_shift` 268 on the soft pixel against 460 on uncovered ground).
- A check with the fog shaders reverted could not answer whether line 1800 predates them:
  that run stopped at the overlay assertion, which expects the new behaviour.
- `static-sun-fog` has no effect quads, so `effectFogWeight` stays 1.0 there and the
  regional composite is unchanged. The static sun composite
  (`StaticSunComposite.frag`) has its own effect-mask discard and was not edited. These make
  a link to the fog weight change unlikely, but not excluded.
- Sections after line 1800 have not run against this change.

Baseline check on 21 December: the `static-sun-fog` pair reported the same zero changed pixels
on a renderer built from a clean export of `a875ee08`. The failure predates per-row spell fog
and the effect-colour resolve below.

## 20 December: what was fixed, what was not, and the dead ends

### Fixed and verified (keep)

1. **Inline-recorded world draws now fold** (the 19 December mechanism). `inlineEarlySpellFog`
   (`spell_fog_early.inl`) gives a one-time primary a frame stamp and a lease before its inline
   world pass; `spellConsumerInlineBegin/End/Lease` and the `add` lambda in `spellConsumerCopies`
   (`spell_fog_consumer.inl`) include the primary's own slot in the published medium. The
   `consumer-layer-inline` GPU case passes. Live: every traced model and particle draw is
   `folded=1` with no `retained stock` lines.
2. **State restore.** Recording the curve before an inline pass clobbered the client's bound
   state: a black quarter of the screen and flicker for 10 s after login. Fix: replay the
   journaled `primaryState` (`RestoreState`) and refuse the inline path when that journal is
   unknown. Do not record layer commands before a client pass begins without restoring state.
3. **Previous-frame haze fallback.** At inline pass begin the haze inputs (camera, opaque register
   evidence) are not readable yet; `recordEarlySpellFog` reuses `dev->frameState` from the last
   frame. The fixture needs one extra frame (`extra_frames=1`).
4. **Unlisted model programs.** The client has M2 programs the manifest does not list (fragment
   hashes `0xadbf56eea6e0bccb`, 12180 B and `0xccbaf1a7aaafd4e0`, 13124 B; class `fixedfunction`).
   Their alpha and modulate blends over depth without writing it are now registered
   `MaskKind::Inert` (`worldAlphaUnfolded`, `unlistedModelProgram` in `vklayer_logic.h`), so the
   world pass fogs them instead of an effect mark hiding them from fog with nothing to replace it.
   This made a faint pale web (the unlisted pipelines) appear fogged. It is **not** the black web.
   An Inert variant must always be registered: a missing variant marks the mask incomplete and
   turns off fog and static shadows for the frame.

### The cobweb is a model-class alpha draw, and the fold is too weak

- `debug.ini` `hide = model` (next to the DLL, re-read twice a second) removes the black web.
  Hiding particle, particleunlit, projected or weather leaves it. Debug view 6 (effect mask)
  shows the web red, so it is effect-marked.
- With `SpellLayerClasses=15` the web is black; with `SpellLayerClasses=1` (alpha not folded)
  it is **also** black, so the fold does not help. After making the same pipelines unmarked
  the web **looks correctly fogged** (tried by routing the class-off case through world fog),
  so world fog is the right amount and the fold is the wrong one.
- Probable reason (inferred, not measured): `nlFogSpell` reads one distance-only curve
  (`recordSpellFogCurve`, 64 texels) at the draw's own depth, while the world composite also
  applies haze, fog banks, noise and rain. A black web therefore gets far less scatter than the
  surroundings. It is worse with fog banks on, as observed.
- The one traced candidate: a single indirect model draw per frame in a secondary buffer
  (`SPELLTRACE ... class=model blend=2 leased slot=N ... secondary=1 draw=indirect`). Direct and
  indexed model draws in the trace are small quads (6 or 30 indices), not meshes.

### Why "just stop marking alpha models" does not work

Making alpha models unmarked (so world fog reaches them) breaks
`tests/test_vklayer_gpu.py:748` (`surface-mixed`, `transparent overlay`): the effect mark is also
what keeps a translucent model from being replaced by the water surface. Making a draw unmarked
when its `SpellLayerClasses` bit is off breaks `check_spell_fog_gpu` line 65 ("a disabled class
kept the stock output"). Both were tried and reverted. A real fix needs a mark that tells water
and AO "this is an overlay" without telling the fog composite to skip it, or a fold that matches
the world fog.

### Options for the remaining fix (none done)

1. Make `nlFogSpell` match the world composite for alpha models: sample the same haze, banks and
   rain terms. Largest change; most correct.
2. Split the mask so fog and water/AO can be decided separately (a channel or a second mask).
3. Workaround today: `SpellLayerClasses=1` in `northlight-quality.ini` leaves alpha unfolded and
   (with the unlisted-program change) the unlisted webs fogged; model alpha webs stay black.
   Do not rely on it: it was only seen to fog webs in a build that also unmarked them.

### Debugging struggles and how to avoid them

- **Check `SpellLayerClasses` first.** The shader probe (below) looked like it proved "the fold
  never runs" for hours, but `SpellLayerClasses=1` was still set, which disables the alpha fold.
  Any "was it folded" test must log `SPELLTRACE ... folded=1` and show `SpellLayerClasses=15`.
- **The magenta shader probe is unreliable.** Forcing `nlFogSpell` to return magenta (edit the
  packed kernel in `compile_spell_fog_donor`, `scripts/build_vulkan_layer.py`) showed nothing in
  game even for draws logged as leased and folded, and made the GPU fixture fail early at
  `test_vklayer_gpu.py:478`. Treat a missing magenta as inconclusive until the fixture shows
  magenta. Revert the probe with `git checkout -- scripts/build_vulkan_layer.py`, not `sed -i`
  (it flipped the file's line endings).
- **Hide by class instead.** `debug.ini` `hide = <class>` is the fastest way to tell which draw
  class a visual belongs to, no rebuild. Classes: `unknown terrain wmo model particle particleunlit
  projected liquid ripples detail weather shadow postfx ui fixedfunction`.
- **Trace window.** `SpellTrace=N` logs N frames starting at frame 1800 (about 30 s in). A short
  session leaves no `SPELLTRACE` lines at all; stay in the scene for a minute. Pipeline handles
  change every run, so match by shader label and counts, not handle.
- **The log file grows large (hundreds of KB).** `Read` refuses it; use Python over the file.
  Useful counts: `SPELLTRACE class=... blend=... folded=` and `leased slot=... draw=... count=...`.
- **Effect-marked unfolded audit.** `SPELLFOG effect-marked pipeline not folded` lists pipelines
  the world pass will not fog and nothing replaces. Opaque, depth-writing entries with
  `blend=0` are harmless (zero coverage); the harmful ones are alpha, modulate and additive
  without a variant. A slot not published to shows as `SPELLTRACE ... not published: stamp ...`.
- **Working tree.** The edits live on branch `fix/spell-fog` (from `main` after the fog work,
  stash `fogfixes` applied, line endings normalised). `spell_fog_early.inl` is LF; the other
  vklayer files in this area are CRLF in the stash but LF on `main`: compare against
  `git cat-file blob HEAD:<file>`.

### Tests

- `test_vklayer_logic` passes (checks for `unlistedModelProgram`, `worldAlphaUnfolded`).
- `test_vklayer_gpu`: `consumer-layer-inline` passes. The suite still stops at the known
  `static shadows did not change imported scattering (0 pixels)` (about line 1000 after these
  edits). Sections after it have not run.
- There is **no failing test for the black cobweb yet**. One needs a fixture where a dark
  alpha model draw over far fog should end up close to the fog colour (matching the world
  composite). Write that before changing the fold.

### Diagnostics kept in the tree

`spellConsumerAudit` (every effect-marked unfolded pipeline, no dedup), `SPELLTRACE` lines with
`draw=<draw|indexed|indirect> count=<n>`, `not published` reasons, `spellTraceWindow` default
start frame 1800. Log-only; drop them if the log gets too noisy.

### RenderDoc cannot see the layer (20 December)

Captures taken with RenderDoc attached replay the game's own commands: the web draw had the stock fragment shader (two texture
samples, no fold), no 64-texel curve texture existed, and the replayed web was fogged blue while the live web was black. Do not use
RenderDoc for layer output. Create `shot.request` while the web is on screen: `shot-pre.bmp` is the world target before the layer's
passes (the folded web as the client drew it), `shot.bmp` is after them, and `shot-composite/aonight/worldfog/fogs.bmp` sit between.
The first file in which the web is black names the pass. A live run on 20 December: bright (36,84,121) in `shot-pre.bmp`, black
(20,14,25) in `shot.bmp`, so the fold was not the cause.

## Root cause and fix (20 December)

`shot.request` now also writes `shot-pre`, `shot-composite`, `shot-aonight`, `shot-worldfog`, `shot-fogs`, `shot-sky`, `shot-veil`,
`shot-bloom`, `shot-appear` and `shot-names` from the same frame. Bright in `shot-pre` (36,84,121) and black in `shot-composite`
(20,12,21) named the **world lighting composite**. Two struggles before that:

- The checkpoint stages were requested on every settings poll, not only when `shot.request` appeared (a missing brace), so they
  came from the first frame and the final shot from 12 seconds later. Compare shots only when the log shows one present number.
- RenderDoc, the fold, the fog passes and the post passes were all cleared by the shots; only the composite changed the web.

Cause: the composite ran with its effect-coverage input off, so it relit the web as terrain (removing the fog the web carried),
and the fog passes then skipped the web because the effect mask covers it. Switching the input on was not enough: the layer's
effect mask keeps alpha coverage in `.a` (rgb is additive light) and the D3D9 composite reads `.r`, which is about 0 for a web
(debug layer 6 maps coverage to red, which hid this). Fix: `drawWorldComposite` binds the mask and sets `EffectCoverageInfo.x`,
and `build_vulkan_layer.py` rewrites the layer's composite shader to read `.a`. Guarded by `test_vklayer_composite_coverage.py`.

The web then showed through fog too strongly. The layer temporarily squared the transmission
(`pow(T, 2.0)`, where T is the fraction of light that passes through the fog) to hide the
limits of the single centre ray.

## Vulkan follow-up: fog by screen row

The early spell-fog pass now publishes 16 distance curves along the centre column of the
viewport. The effect shader interpolates between curves using pixel height, so a draw can
pick up different amounts of fog above and below the camera. This replaces the hand-tuned
exponent. The in-game comparison of the per-row build still showed dark torch effects and
webs against blue fog.

The Vulkan imported and regional fog composites now retain background scattering under
additive light. They also use the scattered light at the visible background as a minimum
colour for dark surfaces that receive too little fog from the early curve. The effect mask
still protects the effects during lighting and water passes.

`check_spell_fog_composite` renders a warm flame and a dark web over a black background
with each fog pass. The flame should add warm light while retaining the blue fog, and
the web should pick up the blue fog colour. In-game follow-up confirmed the dark halos
were gone, while the torch cores were still too faint against the reference.

`check_spell_fog_flame` exercises a bright additive draw through the per-draw fog path
and the world fog composite. The previous build erased the whole core in dense fog.
The composite now also uses the original additive light from the effect mask as a minimum
for bright cores. It ramps in with the mask brightness so dim glow edges still fade into
fog. The mask includes the game's own fog and alpha blending. This avoids boosting ordinary
alpha effects such as webs and smoke. The user confirmed the torch visibility fix in game.
