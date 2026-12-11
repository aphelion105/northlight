# vklayer crowd8: blurry actor shadows (2026-12-11)

Status: the cause is proven from logs (perf-5). The fix is specified below and not implemented. The working tree holds experiment code that the fix replaces (see "Current working-tree state").

## Symptom

In the x64 Vulkan layer, scene `crowd8` (Dalaran, 2560x1440, preset=Quality, sun at 12:00), the player and the 8 fixture actors cast faint, very soft shadows. They should cast crisp shadows from the actor detail map (`ActorShadowDetail=1`).

Run folders: `D:\Games\ab-runs\shadows\perf-1`, `perf-3`, `perf-4`, `perf-5` (each `x64-vklayer\crowd8\northlight-vklayer.log`).

## Cause

The game draws the player's and the fixtures' bodies with `vkCmdDrawIndexedIndirectCount`. The layer cannot place indirect actor draws in the detail map, so they are only drawn into the near cascade.

- **Map resolution.** Near cascade: 48 yd over 1024 texels, about 0.094 yd/texel. Detail map: 12 yd over 1024 texels, about 0.023 yd/texel (`src/shadows/actor_shadow_map.h`).
- **Recording.** Indirect hooks record actor ops with `instances=0, primitives=0` (`replayActorDraw(cb,0,0,0,...)` in `src/vklayer/vk_layer_northlight.cpp` and `src/vklayer/aurora_draw.inl`).
- **Selection.** `selectActorCasters` (`src/vklayer/actor_shadow_selection.inl`) skips every op with `!op.instances||!op.primitives`, so indirect ops never become candidates and never enter `selection.inside`.
- **Drawing.** The detail pass draws only ops in `selection.inside` (`replayActorProjection`, `only` argument, `src/vklayer/actor_shadow_draw.inl`). So indirect ops are drawn by the near and far cascades only.

Evidence from perf-5 (indirect logging):
- **Op counts.** `ACTORSHADOW funnel ... actorOps=41 notCast=7 noGeometry=25 ... candidates=9`. All 25 `noGeometry` ops are indirect (`indexed=1`, stride 20, with a count buffer).
- **The player is indirect.** `op=3 draw=1` (1028 tris) has its palette root at (5846.6,604.1,650.9), which is the player spawn from `server.log`.
- **The fixtures are indirect.** Their bodies (550-2100 tris per draw) have roots at x 5845-5852, y 604-614, within the detail map.
- **The host can read the commands.** The args and count buffers are host-mapped; no "not host-readable" lines appear. `firstInstance` changes from frame to frame (ring buffer), but the roots stay stable to within 0.1 yd. So the commands read on the host at selection time match the frame being drawn.
- **Ops mix near and far actors.** Each op batches 2-79 draws. Only 4 of 25 ops lie wholly inside the detail map, and the large fixture bodies are in mixed ops. **The decision must be made per draw inside an op, not per op.**

Ruled out: shadow softness (`perf-softness-on` and `perf-softness-off` look the same) and palette-root math (the player's root is correct).

## Fix specification

### Goal

Every draw inside an indirect actor op (a "sub-draw") whose palette root lies inside the detail map is drawn into the detail map. The near cascade does not draw it. All other sub-draws are drawn exactly as today.

### Non-goals (do not change)

- Indirect sub-draws do not enter the budget/radius selector (`nlvk::actor_selection::Selector`). They stay "always kept", as today.
- `DetailRootMargin` (2 yd), `Inset`, `Stay`, the near/far cascade sizes, and the far cascade pass stay as they are. The far cascade keeps replaying whole indirect ops with `op.run`.
- Direct actor ops behave exactly as today.
- D3D9 code: no change.

### Definitions

- **Indirect op**: a `ReplayOp` with `kind==ReplayOp::Actor` and `indirect.args!=VK_NULL_HANDLE`.
- **Draw count `n`**: `indirect.max`. If `indirect.count` is set, `n=min(max, uint32 read at count+countOffset)`.
- **Command size**: 20 bytes if `indexed`, else 16. The stride is `indirect.stride`, or the command size when the stride is 0.
- **Sub-draw `i`** (`i<n`): the command at `argsOffset+i*stride`. Read `instanceCount` at +4, and `firstInstance` at +16 (indexed) or +12 (non-indexed).
- **Instance root**: the record is at `(firstInstance+k)*160` in binding 0 of `op.actor.set` (from `actorRows`). `bone` is the uint32 at record+148. The root is `nlvk::actor_selection::paletteRoot(rows at bone*16, 48 bytes, state.inverseView)`. This is the same read as for direct ops.
- **Sub-draw inside**: `1<=instanceCount<=64`, and every instance has `bone!=0`, a readable root, and passes the detail test. The detail test is the current one at `actor_shadow_selection.inl` (clip transform, `max(|x|,|y|) <= (stay?Stay:Inset) - DetailRootMargin/Radius`, `0<z<1`). `stay` is true when the first instance's `bone` is in `device.inDetail`.

### Changes

1. **`src/vklayer/vklayer_device_state.inl`**: keep `ReplayIndirect` and `ReplayOp::indirect`. Remove the `EXPERIMENT` wording from their comments.
2. **`src/vklayer/vk_layer_northlight.cpp`, `src/vklayer/aurora_draw.inl`**: keep the `ReplayIndirect` argument on `replayActorDraw` and its 7 call sites as they are now.
3. **`src/vklayer/actor_selection.h`**: add pure helpers so they can be tested without Vulkan. Include `../shadows/actor_shadow_map.h`.
   - Move `DetailRootMargin` here from `actor_shadow_selection.inl`.
   - `struct IndirectCommand {std::uint32_t instances=0,firstInstance=0;};`
   - `inline IndirectCommand indirectCommand(const unsigned char* bytes,bool indexed)`: reads +4 and +16 (or +12).
   - `inline bool detailInside(const float root[3],const float* detailMatrix,bool stay)`: the detail test above.
   - Make the existing direct-op test in `selectActorCasters` call `detailInside`.
4. **`src/vklayer/actor_shadow_selection.inl`**, in `selectActorCasters`:
   - Add `std::unordered_map<const ReplayOp*,std::vector<char>> split;` to `ActorSelection`. Its value has one flag per sub-draw `i<n`: 1 means detail map.
   - In the op loop, before the `!op.instances||!op.primitives` check, handle indirect ops. Process only when all of these hold: `detailMatrix!=nullptr`, `cast`, the op's variant has `indirect!=VK_NULL_HANDLE`, and `list->inheritedPass==world.rp`. These are the same gates the draw path uses. Collect the op for after the selector runs, because `device.inDetail` is read under `hostLock`.
   - After `device.selector.select(...)`, under `hostLock`, for each collected op: take `objectLock`, read `n` and each sub-draw, and compute the flags.
     - Add the op to `split` only if at least one flag is 1.
     - If any host read fails (count, args, records, rows), leave the op out of `split`. It then replays whole as today.
     - Insert the first-instance `bone` of each inside sub-draw into `now`, the `inDetail` hysteresis set.
   - Lock order: this code takes `objectLock` while holding `hostLock`. Check that no path takes `hostLock` while holding `objectLock`. If one does, do the reads before taking `hostLock`, and only apply `stay` afterwards (store roots, decide flags under `hostLock`).
   - The function currently returns early on `candidates.empty()`. Change this so indirect ops are still processed when there are no direct candidates.
   - Logging: remove the `ACTORSHADOW detail candidate=` lines, `logIndirectActor` and its throttle statics. Keep the `ACTORSHADOW funnel` line and add `indirectOps=%u splitOps=%u detailDraws=%u` to it.
5. **`src/vklayer/actor_shadow_draw.inl`**:
   - Remove `indirectDetailExperiment()` and the `NORTHLIGHT_VKLAYER_INDIRECT_DETAIL` check.
   - Add `enum class SplitPass {Whole,Near,Detail};`. Add the parameters `const std::unordered_map<const ReplayOp*,std::vector<char>>* split` and `SplitPass pass` to `replayActorProjection` and `drawActorMap`.
   - For an indirect op found in `split`:
     - `Near`: draw the sub-draws with flag 0. `Detail`: draw the sub-draws with flag 1. `Whole`: draw `op.run` as today.
     - Each sub-draw is `dev->CmdDrawIndexedIndirect(cb,args,argsOffset+i*stride,1,stride)`, or `CmdDrawIndirect` if not indexed. Use the `variant.indirect` pipeline and the same descriptor, viewport and scissor binds as now. Bind once per op, and only if at least one sub-draw is drawn.
     - Count `++draws.indirect` once per op that drew at least one sub-draw.
   - For an indirect op not in `split`: `Near` and `Whole` draw `op.run` as today. `Detail` skips it (today's behaviour through `only`).
   - `drawSunActors`: the near call uses `SplitPass::Near`, the far call `SplitPass::Whole`, the detail call `SplitPass::Detail`, all with `&selection.split`.
   - The detail map must also be produced when `selection.inside` is empty but `split` has detail sub-draws. `drawActorMap` already returns null only when nothing was drawn, so check that nothing earlier short-circuits.
   - Extend the `ACTORSHADOW detail map inside=%zu dropped=%zu` log line with `split=%zu`.
6. **Docs**: in `docs/plans/vulkan-layer-d3d9-parity/vulkan-layer-d3d9-parity.shadows.DECISIONS.md`, add an entry: "indirect actor draws are split per sub-draw for the detail map; host-read args; they are not budgeted".

### Why sub-draw replay is safe

- The indirect actor pipeline (`variant.indirect`, `src/vklayer/actor_shadow_spirv.h`) takes its record index from `gl_InstanceIndex`. That comes from the command's `firstInstance`, which a one-draw `CmdDrawIndexedIndirect` at the same offset still supplies. The shader-side projection and record guards still run.
- `gl_DrawID` is not used by the actor shadow variant: `DrawIndex` does not occur in `src/vklayer/actor_shadow_spirv.h` (checked 2026-12-11).
- Sub-draws `i>=n` are not replayed. This matches the GPU count. The existing GPU test "zero valid count cast a shadow" (`tests/test_vklayer_gpu.py`, indirect actor section) must still pass.

## Tests (write first, confirm they fail, then implement)

1. **`tests/vklayer_logic.cpp`**, run by `python tests/test_vklayer_logic.py`. Extend `actorSelection()` or add a function next to it:
   - `indirectCommand`: build a 20-byte indexed command and a 16-byte non-indexed command, and check that `instances` and `firstInstance` come from +4 and +16/+12.
   - `detailInside`, with an identity-like matrix (clip = root):
     - x = `Inset - margin - 0.001` is inside;
     - x = `Inset - margin + 0.001` is outside when `stay=false` and inside when `stay=true`;
     - z = 0 and z = 1 are outside.
2. **`tests/test_vklayer_gpu.py`**, in the ActorShadowDetail section. Use the indirect scene `haze_scene='static-sun-actor-indirect-indexed'` with `actor_detail=1` and `actor_in_detail=1`. Check that `tests/vklayer_gpu.cpp` applies `actor_in_detail` to the indirect scenes, and extend the fixture if it does not.
   - The log contains `ACTORSHADOW detail map` with `split=1`.
   - The frame differs from the same scene at `actor_detail=0`, and both cast: `shadow_darkness > 400`.
   - The `actor_in_detail=0` frame equals the `actor_detail=0` frame (the actor is outside the map and the near cascade keeps it).
3. **Mixed-op test** (`tests/test_vklayer_gpu.py`, same section). One indirect command buffer with 2 draws, one actor inside the detail map and one outside. Both actors must still cast (`shadow_darkness > 400` at each actor's shadow), and the log shows `split=1`. This guards against an outside sub-draw being lost from the near cascade. If the fixture cannot place two actors, add a scene to `tests/vklayer_gpu.cpp` next to `static-sun-actor-indirect-*`.
4. **Run the existing suites unchanged:** `python tests/test_vklayer_logic.py` and `python tests/test_vklayer_gpu.py`.

## Acceptance in game (user runs)

- **Run.** crowd8 as in perf-5.
- **Log.** The funnel shows `splitOps>0 detailDraws>0`, and `ACTORSHADOW detail map ... split=` is above 0.
- **Screenshot.** The player and fixture shadows are visibly sharper than in perf-5 (`D:\Games\ab-runs\shadows\perf-5\x64-vklayer\crowd8\game-screenshot.png`).
- **No regression.** There are no missing shadows on actors outside the detail map, for example those at about (5904,625) and (5920,692).
- **Known limit, not a failure.** A few fixture parts sit at clip 0.66-0.68, just past `Inset - margin` (0.633). They enter the map only once `Stay` holds them, so they may stay soft on the first frames.

## Current working-tree state (uncommitted)

- **Kept by the fix.** `ReplayIndirect` on `ReplayOp`, and its use in the 7 `replayActorDraw` call sites.
- **To remove, as listed in Changes.** `indirectDetailExperiment()`, the `NORTHLIGHT_VKLAYER_INDIRECT_DETAIL` env switch, `logIndirectActor`, and the `ACTORSHADOW detail candidate=` and `ACTORSHADOW indirect` log lines.
- **Kept and extended.** The `ACTORSHADOW funnel` log line.

## Still unverified

- Visual A/B with the experiment switch on. perf-5 ran with `indirectDetail=0`. The fix's own acceptance run replaces this check.
- Lock order of `hostLock` and `objectLock` (see Changes, step 4).
- Whether the softness override took effect in the earlier A/B runs. It is not needed for this fix.
