# Per-pixel SpellFog for replayed D3D9 translucents (2026-12-11)

Status: **deferred.** The per-draw fold was accepted as-is for now (see
`docs/investigations/ungoro-smoke-fog-20261211.md`, Resolution). This plan is for when the residual
visibility of nearby smoke in dense fog needs to go.

Vulkan layer follow-up (2026-12-21): the stock x64 layer now samples 16 fog curves
by screen height. This adds height variation to effects on Vulkan. The D3D9 work
below still calls for sampling the screen-space fog volume at each pixel.
See the [cobweb investigation](../investigations/cobweb-unfogged-spell-fog-20261219.md).

## Problem

The spell layer replays deferred translucent M2 draws after the effects boundary B, which is after the
screen-space fog composite. Fog reaches them only through SpellFog, and SpellFog folds **one fog curve
per draw** into the game's own constants: the VS `c30` ramp and the PS fog colour register
(`src/proxy/spell_layer.h` `buildDelta`, `src/sky/spell_fog.h`). That curve:

- comes from one camera-heading ray: six samples at 6–128 yd, the far point lifted to ground+2.5
  (`world_atmosphere_frame.inl`);
- is a function of view depth only, with no per-pixel direction or height;
- is a power-law fit that holds flat past 128 yd. The fog volume itself reaches `clamp(farZ,128,4000)`.

Un'Goro evidence (2026-12-11 retest): the fit follows its target to within 0.03 to 128 yd, and the
target matches the volume within about 0.05 at 129 yd. Smoke over the lava vents at about 80–110 yd
still keeps 45–60 % visibility. With `SpellLayer=0` the same smoke is fogged by the screen composite at
the depth of the **ground behind it** (the smoke writes no depth), which is farther and more heavily
fogged. That is the look users expect.

## Goal

Each replayed translucent fragment gets Northlight's fog **per pixel**, read from the same fog volume
atlas the screen composite uses, and is drawn after B as today. The acceptance bar is
the `SpellLayer=0` look:

- At Un'Goro, from the capture viewpoint, the smoke at the vents is no more visible against the fog
  than with `SpellLayer=0`, within a few 8-bit levels on the capture's puff pixels.
- No regression in clear air: `fogT≈1` scenes are bit-identical to today's replay.
- The per-draw fold stays as the fallback for anything the per-pixel path cannot take.

Non-goals: fixed-function records (no shader to patch; they are about 1 per frame), the D3D11 add-on
(it already fogs per fragment in `d3d11_spell_fog.hlsl`), and the Vulkan layer.

## Design

### Which depth to fog at (decide first)

| Option | Fogs the smoke like | Pros | Cons |
|---|---|---|---|
| A. Fragment depth | physically correct (fog in front of the smoke only) | correct for smoke in mid-air | does **not** reproduce the `SpellLayer=0` look; the near puffs stay visible |
| B. Receiver depth (scene depth at the pixel) | `SpellLayer=0` | matches the accepted reference exactly; needs no depth from the draw | over-fogs effects in front of a far background (a spell cast at 10 yd against a 300 yd vista) |
| C. `min(fragment, receiver)` with a blend toward the receiver | between the two | tunable | one more knob |

Recommendation: **A with the depth taken at the fragment, plus an optional bias toward B behind a quality
setting**. First confirm with the user that the `SpellLayer=0` look is the target. If it is, choose B.

### How the fragment reads fog

The D3D9 replay can't change what a draw computes without changing its shaders. Use the existing
proofs:

1. **VS stays the game's.** `spell_fog_proof.h` already proves the VS writes
   `fog = min(pow(max(z*c30.x + c30.y, 0), c30.z), 1)`. For a per-pixel record, set
   `c30 = (-1/R, 1, 1)` so that `oFog = 1 - z/R` carries the **view depth** linearly (R = the volume
   range, VolumePass.x). No VS patch is needed. (Option B does not even need this.)
2. **PS gets a patched variant.** `legacy_fog.h` already locates the ps_3_0 fog-colour register and
   the `lerp(cF, X, fog)` mix. Build a variant of the game PS (cached by PS hash, like the D3D11
   SpellFog variants) that replaces the final mix with:
   - `z = (1 - fog) * R` (option A) or the depth from a bound depth texture at `vPos` (option B);
   - an atlas lookup that mirrors `VolumeResolve` (`shaders/fog_volume.hlsl`): slice from `z`, two
     `volumeAt` taps, Beer–Lambert interpolation, which gives `T` and in-scatter `L`;
   - the output by blend class, the same targets `fogTarget` uses: Scatter `X*T + L` (alpha unchanged);
     Black (additive or premultiplied) `X*T`; White and Grey `lerp(neutral, X, T)`;
   - the game's own fog `g` multiplied in, so the native fog still applies far out;
   - LDR targets: `worldHdrEncode(decode(X)*T + L)`; HDR targets stay linear (see `displayEncode`).
3. **Bindings at replay after B.** Bind the atlas (`NorthlightFogVolume::texture[result]`) and, for B,
   the scene depth, on a sampler the game PS does not read. Set VolumeGrid, VolumePass and the
   projection constants on registers the game PS does not read (the read set is in
   `shader_read_set.h`). Restore all of it through the existing minimal-restore undo log.

### Where it plugs in

- `src/proxy/spell_layer.h`: a record classified as per-pixel stores the variant PS pointer instead of
  the folded `c30`/fog-colour rows. Keep the existing invariant: the substituted slots are never
  marked synced (see the `fogVs`/`fogPs` handling), and early drains (`!afterEffects`) use the
  game's own PS and constants, as `nativeFog` does today.
- A new `src/proxy/spell_fog_variants.h`: the PS patcher plus a hash→variant cache. Patching happens at
  `CreatePixelShader` time or lazily on first record. Never compile on the record path; on a cache miss
  the record falls back to today's fold.
- `src/world/world_renderer.h`: publishes the atlas handle, range and validity for the frame, next to
  `spellFogFrame()`. It must not publish when `volumeFog` is off (raymarch fallback) or the atlas was
  not updated (`volumeReuse` is fine, `refused` is not).
- Counters in `SPELLLAYER`: `fogPixel` (records on the per-pixel path), `fogPixelMiss` (no variant
  yet), `fogPixelRefused` (PS shape not provable).

## Steps

1. **Decide the depth option with the user.** Option B is a small spike: one test draw in the GPU
   harness, fogged by receiver depth.
2. **PS patcher with proofs.** Unit-test against the captured game PS blobs in the Un'Goro capture
   (`capture-1-native-draw-*-ps.bin`, both alpha and additive classes). The patched bytecode must
   validate (D3D9 debug runtime or DXVK `d3d9.shaderValidation`) and stay within the ps_3_0 limits
   (temporaries, instruction slots, samplers).
3. **CPU mirror of `VolumeResolve`**, to test atlas maths against the GPU resolve
   (`tests/fog_volume_gpu.cpp` pattern): render the resolve and a patched draw at the same pixels
   and compare `T` and `L`.
4. **Spell layer wiring**, behind `SpellFogPixel=0/1` (default 0 until validated). Write the failing
   test first in `tests/test_spell_layer.cpp`: a record with a variant available stores the variant
   PS and the identity `c30`, an early drain uses the native PS, and the restore puts the game PS back.
   Note: `test_spell_layer.py` did not compile on this toolchain on 2026-12-11 (llvm-mingw Windows
   typedef clashes). Fix that first.
5. **GPU harness:** the replay path draws a fogged alpha card and an additive card over a fogged
   background. Compare with the same card drawn before the composite (the `SpellLayer=0` reference).
6. **Live check** at the Un'Goro vents with `SpellLayer=1 SpellFogPixel=1` against `SpellLayer=0`,
   plus a clear-air zone (Elwynn) for the bit-identity check, and a spell-heavy scene for cost
   (`cpuRecordUs`, GPU frame time).

## Risks

- **PS patching coverage:** the M2 PS set is small but has variants. Anything not provably shaped
  falls back to the fold and is counted, never guessed.
- **ps_3_0 limits:** two atlas taps plus the resolve maths add about 25 instructions and one sampler.
  Check the worst-case game PS slot count.
- **Sampler and constant collisions** with game reads: use only slots outside the record's read set,
  and refuse the record otherwise.
- **Cost:** fill-rate-heavy particles now do two extra texture taps per fragment. Measure in a raid
  scene.
- **Option A vs B is a look decision,** not a correctness one. Get it signed off before step 2.
