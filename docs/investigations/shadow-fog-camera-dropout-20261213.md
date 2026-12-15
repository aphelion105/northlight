# Fix plan: world shadows and fog drop out at some camera angles (Vulkan layer)

## Symptom
Stormwind Trade District, Vulkan/DXVK path. A small camera turn makes static sun
shadows and the rolling/atmospheric fog disappear together, and they return when
the camera turns back.

## Evidence
- `D:\Games\wow64\northlight\northlight-vklayer.log` (session 11228):
  `FRAMESTATE stats passes=68400 ... failed=0 sky=68400` (18:55:24). The camera
  and sky reads never fail, so `state.camera` and `state.sky` are not the cause.
  This does not cover `state.outdoorFog` (see below).
- Static shadows and all world fog share the local `outdoorFog`.
  `src/vklayer/vk_layer_northlight.cpp:3036-3053`:
  - `outdoorSky = ... && state.outdoorFog && state.projectionLive && ...` (line 3037)
  - `outdoorFog = outdoorSky && state.hazeInputs` (line 3038)
  - `staticSun = ... && outdoorFog && ...` (line 3041)
  - `atmosphere` (line 3049), `local` (line 3053, which feeds `regional`/`clouds` on line 3054) and the night floor (line 3077) all need `outdoorFog`.
- So there are **two** candidate gates. Note the name clash: the local
  `outdoorFog` is not the field `state.outdoorFog`.
  - `state.hazeInputs`: its only setter is `readHazeInputs`
    (`vk_layer_northlight.cpp:1742-1781`, called at line 1588).
  - `state.outdoorFog`: set in `readWorldWith` (`src/vklayer/frame_state.h:90`).
    It needs the sky's `SkyVisible==1`, the camera within 400 units of
    `SkyLightReference`, and sane ground/weather values. `requireDryFogCamera`
    (`vk_layer_northlight.cpp:1568`) also clears it when the camera is in liquid,
    and when the camera-type address is missing or cannot be read.
    The third-person camera moves when it turns, so this can change with camera
    angle, for example under an overhang in Trade District.
- How to tell them apart in game:
  - If `state.outdoorFog` drops, sky clouds and celestial effects (lines
    3051-3052, gated on `outdoorSky`) vanish too.
  - If only `state.hazeInputs` drops, those stay, but `haze` (line 3036) vanishes too.
- `state.projectionLive` is not the cause: `updateLiveProjection` (line 1450)
  keeps the last projection it read.
- `updateLiveFog` (line 1498) likewise keeps the last fog it read. It scans a
  16-entry ring (`recentModelInstances`) and prefers fogged readings. So when
  `readHazeInputs` fails, `state.fog` and `state.projection` still hold earlier
  values; what is lost is the `hazeInputs` flag and `projectionRows`.
- The `FOG` log lines switch the colour to (0,0,0) for single frames (18:55:15,
  18:55:19) while `on=1` and the ramp is unchanged. Some fog-source draws carry
  black fog colour and still pass `readHazeInputs`'s `f.on && f.y>0` check.

## Root cause (hypothesis; see "Outcome" at the end for what was proven)
Leading suspect: `readHazeInputs` is a fragile, view-dependent detector. The
alternative is `state.outdoorFog` (see Evidence); step 1 must rule it in or out.
1. For each secondary it looks only at the **last 4** "fog source" model draws
   (`ReplayList::models` ring, filled at `CmdDrawIndexed`, line 3868). Fog
   sources are any depth-writing `DrawClass::Model` pipeline (line ~1027).
2. A candidate is rejected when its per-instance record block is 0, the bytes
   cannot be read, `projectionAt` rejects row 19, or `fogFromRows` gives fog
   that is off or flat (`!f.on || !(f.y>0)`), line 1775.
3. Which models are drawn last in each secondary depends on the view (culling,
   sort order, how the work is split across secondaries). At some angles, every
   secondary's last 4 model draws are rejected candidates, for example unfogged
   models or equipment-bank draws. Then `hazeInputs=false` for that pass.
4. A failed detection immediately clears `outdoorFog`. That turns off static
   shadows and every fog effect in the same frame. Nothing keeps the last good
   `hazeInputs` flag: `updateFrameState` builds a fresh `FrameState` each pass
   (fog and projection are held separately; see Evidence).

Static shadows depend on fog-row detection. They do read the fog values:
`drawStaticSunVisibility` writes `state.fog` into rows 23/24
(`src/vklayer/static_sun.inl:257-261`). It tolerates `fog.on==false` (the rows
stay zero), so it would still draw without fog fade.

Other consumers that also drop with `hazeInputs`: actor shadows
(`actor_shadow_draw.inl:178`), equipment fog (`equipment_fog.inl:25,80`), equipment
lights (`equipment_lights.inl:6`), spell fog (`spell_fog_early.inl:60`), the magma
receiver (`tideglass_magma_receiver.inl:85,126`) and the actor mirror
(`tideglass_actor_mirror.inl:14`).

Not yet proven: which gate drops, and, if it is `hazeInputs`, which rejection
branch fires in the user's scene. Step 1 instruments this before the fix lands.

Ruled out:
- `renderer/docs/shadow-camera-flicker-20261031.md`: that was grass caster
  precision, which is per-texel and does not affect fog.
- `STATICSUN cascade ... reason=invalid` log lines (90 in session 11228): a
  cascade problem would not remove fog. Still check whether they line up with
  the dropouts; the log has no dropout timestamps yet.

## Plan

### 1. Instrument (confirm the cause)
- In `readHazeInputs`, count candidates and rejections per reason: no list or
  inactive or broken, set missing, bindings missing, record bytes null,
  `block==0`, row bytes null, projection rejected, fog rows invalid, fog off/flat.
  Store the counts on `Device` (like `frameStats`). Also log the accepted
  candidate's fog colour, to catch the black-colour readings.
- In `updateFrameState`, log `HAZEINPUTS lost/regained` when `hazeInputs`
  changes. Rate-limit it like `FRAMESTATE` and include the reason counts from
  the failing pass.
- In the same place, log `OUTDOORFOG lost/regained` when `state.outdoorFog`
  changes. Include which check failed: `SkyVisible`, the 400-unit reference
  distance, ground/weather, or `requireDryFogCamera` (report "camera type
  unreadable" and "in liquid" separately).
- Ask the user to reproduce in Trade District and read the log. Also ask
  whether sky clouds and celestial effects vanish with the shadows and fog.
  - `hazeInputs` flips to 0 at each dropout: continue with steps 2-4.
  - `state.outdoorFog` flips instead: the hold in step 3 does not apply. Fix
    the outdoor test in `readWorldWith`/`requireDryFogCamera` instead.
  - Neither flips: stop and re-investigate. The cascade `invalid` lines are the
    next suspect.

### 2. Test first (must fail before the fix)
Move the selection and hold logic into a pure helper in
`src/vklayer/vklayer_logic.h` (no Vulkan types). Suggested name:
`nlvk::HazeInputsHold`. Its inputs:
- this pass's best candidate (`std::optional<{Projection, Fog, rows[16]}>`)
- `camera`, `sky`, the map name and the pass serial

It returns the haze inputs to use for this pass.

Add tests in `tests/vklayer_logic.cpp`, which tests `vklayer_logic.h`
(`tests/vklayer_frame_state.cpp` covers `frame_state.h`):
- Pass N has a valid candidate and pass N+1 has none (same map, camera read):
  pass N+1 still has `hazeInputs` true, with N's fog and projection.
  **This fails on current behaviour.**
- More than `HoldPasses` passes without a candidate: the result is false.
- A map change, or `camera`/`sky` false: no hold, so the result is false at once.
- A fresh valid candidate always replaces the held one.

Also add a test for the decoupling in step 4, as a pure predicate if it is
pulled out. For example, `staticSunAllowed(outdoorSky, lightZ, underwater,
nativeOwned, ...)` must not depend on `hazeInputs`.

### 3. Fix detection robustness (root fix)
- Keep a short hold of the last accepted haze inputs (projection, fog,
  projectionRows) on `Device`. Reuse them when the current pass finds no valid
  candidate and the map is unchanged. Suggested limit: about 30 passes.
  `updateLiveProjection` and `updateLiveFog` already hold the last projection
  and fog with no limit, so the new hold mainly covers the `hazeInputs` flag
  and `projectionRows`. The
  comment at line 1740-1741 already allows the AO fallback to retain previous
  values, so this matches the design.
- Held `projectionRows` can go stale when the camera moves.
  `equipment_fog.inl:60` compares them byte for byte with the current draws, so
  during a hold it will reject those draws. Accept that, or skip the hold for
  equipment fog.
- Also widen the search so it fails less often:
  - Skip candidates that will be rejected cheaply. Equipment-bank draws
    (`boundEquipmentBank`) use a different light bank, so check whether their
    rows 19/47/2 match.
  - Record only draws whose pipeline gives usable rows, or grow the ring from
    4 to a small fixed number such as 16 (as `updateLiveFog`'s ring already
    is). Keep it bounded, because this runs at
    every world-pass end under `replayLock`+`objectLock`.
- Pick the change the step-1 counts point to. If the rejections are "fog flat",
  the hold plus a larger ring is enough. If they are "bytes null", look at why
  `bufferBytes` cannot read the buffer.

### 4. Decouple static shadows from fog detection
Optional; decide after step 3. `drawStaticSunVisibility` reads `state.fog`
(`static_sun.inl:257-261`), so by the original rule the gate stays and step 3
carries the fix. Decoupling is still possible: gate `staticSun`
(`vk_layer_northlight.cpp:3041`) on `outdoorSky` instead of `outdoorFog`. The
shadows would then draw without fog fade while fog inputs are missing. That is
a visual choice, not a free change.

The D3D9 host's static-shadow gate is not yet located, so parity is
unconfirmed. Find it before changing this gate.

### 5. Verify
- New unit tests pass, and the existing `tests/vklayer_logic.cpp` and
  `tests/vklayer_frame_state.cpp` tests pass.
- Build the layer (CMake preset; not yet confirmed, as `CMakeLists.txt` and
  `CMakePresets.json` are untracked). Run the vklayer shadow and fog GPU tests
  through `scripts/run_tests.py`. Do not use `test_shared_directional_gpu.py`:
  it does not cover the layer, and commit 2ae4e954 marked it `manual` because
  it hung the display driver.
- In game, in Trade District, sweep the camera slowly through 360 degrees.
  Shadows and fog must stay on. `HAZEINPUTS lost` may still log briefly, but
  must not cause visible dropouts.

## Files
- `src/vklayer/vk_layer_northlight.cpp`: `readHazeInputs` (1742), `updateFrameState` (1577), `requireDryFogCamera` (1568), `updateLiveFog` (1498), effect gates (3036-3054), model ring fill (3868), fog-source registration (~1027)
- `src/vklayer/frame_state.h`: `FrameState::hazeInputs` (34), `state.outdoorFog` setter in `readWorldWith` (90)
- `src/vklayer/static_sun.inl`: fog rows in `drawStaticSunVisibility` (257)
- `src/vklayer/vklayer_logic.h`: `projectionAt` (33), `fogFromRows` (365), new hold helper
- `tests/vklayer_logic.cpp`, `tests/vklayer_frame_state.cpp`

Preserve each file's line endings (CRLF/LF) and check `git diff --stat` for
whole-file rewrites.

## Outcome (13 Dec 2026)
Three separate causes, each fixed test-first. In-game results come from the user's
sessions (GM account, flying, fast movement); the GPU tests were not run.

1. **Angle-dependent loss: `hazeInputs`.** A world pass that draws no usable
   model (camera onto sky or empty ground) reads no haze inputs, and that cleared
   the local `outdoorFog` and everything gated on it. Fix: `nlvk::HazeInputsHold`
   in `vklayer_logic.h` (3600 passes, same map, camera and sky read), wired in
   `updateFrameState` through `readHazeCandidate`/`useHazeInputs`. A build without
   the hold lost the shadows at the bad angle again; with it they stayed.
2. **Intermittent loss: `state.outdoorFog` via a failed sky read.** One log caught
   `OUTDOORFOG lost reason=sky not read` for about 2.7 s, with camera and map read
   fine. All sky-gated effects switch off with it. Not yet known which part of the
   sky read fails (torn double read, the block's camera copy more than 40 units
   from the camera, or an out-of-range day fraction or sun direction). Fix:
   `nlvk::SkyHold` in `frame_state.h` keeps the last good sky for 3600 passes
   under the same conditions, applied before `requireDryFogCamera` so the liquid
   check still wins. A later run held 2 and 6 failed reads with no visible dropout.
3. **Shadow flicker: static mirror coverage.** `Location::covers` was a hard
   48 units while the crop is 160, so past 48 units `staticMirrorScene` returned
   null until the rebuild finished and the sun shadows went out for a moment.
   Fix: `StaticMirrorRange` (`vklayer_logic.h`): rebuild past 48, keep serving the
   old mirror out to 96. The water reflection consumer also receives the stale
   mirror in that window.

Ruled out: GPU raster (an occlusion-query readback never flipped to zero during a
dropout), the missing mask variant on the `fixedfunction` pipeline, GPUBUDGET
levels, and the `STATICSUN cascade ... reason=invalid` lines.

Rebuilds: a GM flying at speed rebuilt the static mirror 24 times in about 100 s,
which is expected (one per 48 units moved). Not changed; rebuild cost unmeasured.

Not done: step 4 (decoupling static shadows from fog detection) and the wider
candidate search in step 3. The temporary diagnostics (`EFFECTGATES`, `MASKGATE`,
`EFFECTRUN`, `MASKSAMPLES`, `HAZEINPUTS`/`OUTDOORFOG` transition logs) were
removed after the cause was found. If a dropout comes back, re-add the gate and
`EFFECTRUN` logging first; the diff that held them is not kept in the repo.

## Follow-up (14 Dec 2026): two more causes

The dropouts came back after the 13 Dec fixes, at some camera angles at first and
later with only the player and shop-sign shadows (the replayed actor casters)
dropping. There were two separate causes.

1. **Occlusion-query pipeline had no mask variant (corrects "Ruled out" above).**
   The client's occlusion queries use a `fixedfunction` pipeline that writes no
   colour and no depth. `createMaskVariant` made no variant for it ("blend leaves
   no effect mark"). So whenever such a draw was in the world pass, the replay
   counted `missing`, and every static-sun and fog pass was skipped for that pass.
   A temporary `MASKGAP` log tied every gap to this one pipeline. Fix:
   `nlvk::maskInert` (`vklayer_logic.h`). A draw that writes neither colour (any
   attachment) nor depth gets `MaskKind::Inert`, and `replayMasks` skips it rather
   than counting it as missing. After this fix the angle-dependent dropouts
   stopped.

2. **Models drawn inline in the pass that clears the world framebuffer.** Each
   frame the client first runs a pass on the world framebuffer with another
   render pass (load = clear). That pass is inline and draws terrain and WMOs.
   Then comes the learned world pass (load = load). When much of the view is
   empty, the client draws the models inline in the first pass as well. The
   world pass then holds only a few commands of its own (occlusion queries and
   one draw) and runs no worker secondaries. The layer injected after the world
   pass and read only its journal, so it found no models: no haze inputs, an
   empty mask (debug view 6), and no actor casters (player and signs). Facing
   direction decides the layout, so this looked like angle- and
   movement-dependent shadow loss.

   First attempt, abandoned: carrying the first pass's journal to the world pass.
   In this layout the client spreads frames over its three primaries in no fixed
   order. Sometimes the world pass is in the same recording as the clearing pass,
   sometimes in the next recording of that primary, and sometimes a primary gets
   two of one and none of the other. A carried journal could belong to another
   frame. Debug view 9 then showed speckled or missing actor shapes, because the
   replay no longer matched the depth.

   Fix: the effects go in at the end of the clearing pass when it drew models or
   actors inline (`nlvk::prepassInjects`). There its depth and its draws' data are
   that frame's. Its journal is copied under `prepassKey` with the world pass's
   inheritance, because the actor shadow paths take only journals with an
   inherited render pass. Each injecting pre-pass claims the next world pass
   without secondaries, which is then skipped (`nlvk::PrepassClaims`, at most 3
   held). A world pass with secondaries drops the claims. `passBegun` now journals
   any pass on a learned world framebuffer (`journalWorldPass`). In the next run,
   injections and skipped world passes matched exactly, view 9 was solid in both
   directions, and the player shadow stayed on.

**Known limit (not a bug):** actor casters exist only for models the client drew
this frame. A shop sign far outside the view is culled by the client, so its
shadow disappears even when the shadow would fall inside the view. A fix would
need sign casters built from the map data, as the static casters are.

Tests: `maskInert` and `prepassClaims` (`PrepassClaims`, `prepassInjects`,
`worldFramebuffer`) in `tests/vklayer_logic.cpp`; both failed before the code
existed. The temporary `MASKGAP`, `GATES`, haze-reject, `SUNAPPLY`, `CARRY` and
`PREPASS` logging was removed.
