# Un'Goro smoke plumes ignore fog (2026-12-11)

Capture: `D:\Wow_3.3.5a\northlight-diagnostics\session-25796-16600859-0-ungoro_fog_issue`
(D3D9 proxy, x64 client on DXVK, 2560×1440, renderer frame 5843, SpellLayer=1, SpellFog=1 by default).
Unpack it with `python scripts/capture_files.py unpack <session> <out>`. FGR header: `FGR1`, then
width, height, D3DFORMAT and bytes per pixel as u32. Format 22 is X8R8G8B8, 113 is RGBA16F and 114 is R32F.

## Symptom (what the capture shows)

- `capture-1-lighting-final-scene.fgr`: the whole scene sits under thick green volume fog. The fog
  product alpha is about 0.05 near the puffs and has a mean of 0.12, and receivers are 15–477 yd away
  (`capture-1-distance.fgr`). Dark grey-green smoke puffs over the lava vents stand out from it.
  Examples at full resolution: (56,1100) is puff RGB 113,174,109 against fog 124,190,119 next to it;
  (1876,547) is 108,130,87. These values fit low-alpha unfogged smoke over a fogged background, but
  they also fit partial fogging. They are consistent with the report and do not prove it.
- `capture-1-scene.fgr`, the proxy's scene copy fed to the composite, has no smoke.
  `lighting-final-scene` does have it. The world composite overwrites the target from that copy
  (`src/world/world_composite.h:208,226`). Its image is taken at `src/world/world_renderer.h:4696`, at
  the end of `WorldRenderer::render`. I did not establish whether the image is read back before or
  after the spell layer replays the deferred translucents (`src/proxy/spell_layer.h:1-3`: replayed
  "right after the effects at B"). Either way, the smoke is not part of the input the screen-space
  fog resolves, so the fog volume never fogs it.
- The native trace scope is `native-receiver-inputs`. It lists the game's draws in submission order.
  It does not show whether a draw was deferred or what fog state it was replayed with.

## Mechanism

Northlight's fog is a screen-space volume resolve (`src/world/world_atmospheric_fog.inl`,
`NorthlightFogVolume::composite`, `src/sky/fog_volume.h:129`). It fogs only what is in scene depth.
Translucent draws that are replayed later get fog **only** through SpellFog. SpellFog swaps the
game's own per-draw fog constants (VS `c30` ramp plus a ps_3_0 fog colour register) for a fit of
Northlight's fog (`spell_layer.h:1336-1395`, `src/sky/spell_fog.h`). Any replayed draw that SpellFog
does not fold keeps the **game's native fog**. In this scene the native fog is effectively zero:

- The game's ramp is `c30 = (-0.000505, 1.25, 1.5)`, so fog = `min(pow(max(1.25-0.000505 z,0),1.5),1)`.
  This stays at 1 (no fog) until z ≈ 495 and ends at z ≈ 2477. Every receiver here is ≤ 477 yd.
- So an unfolded smoke particle draws at full clarity over a background that is 88–95 % fog.

The question is which gate leaves the smoke unfolded. The evidence, strongest first:

### H1 (most likely): the smoke is fixed-function, so SpellFog never applies

The native trace (`capture-1-native-inputs.jsonl`) has a group of translucent particle-format draws
with **no vertex or pixel shader** (`native-trace-program present=false`):

| draw | prims | FVF | blend (src/dst, D3DBLEND values) | zwrite |
|---|---|---|---|---|
| 199 | 2 | 0x142 XYZ\|DIFFUSE\|TEX1 | ZERO / INVSRCALPHA (1/6) | 0 |
| 200 | 2 | 0x142 | SRCALPHA / INVSRCALPHA (5/6) | 0 |
| 201 | 298 | 0x42 XYZ\|DIFFUSE | SRCALPHA / ONE (5/2) | 0 |
| 202 | 372 (186 quads) | 0x142 | ZERO / INVSRCALPHA (1/6) | 0 |
| 203 | 372 | 0x142 | SRCALPHA / INVSRCALPHA (5/6) | 0 |

Each emitter is drawn in **two passes over the same geometry**. The first is a darkening pass,
`dest·(1−a)` (ZERO/INVSRCALPHA). The second is a normal alpha pass (SRCALPHA/INVSRCALPHA). The
darkening pass is the likely reason the plumes read *dark*. Reading these draws as the plumes is an
inference: XYZ|DIFFUSE|TEX1 quads with zwrite off match the M2 particle vertex layout, and no other
translucent draws in the frame have that shape. Nothing in the capture ties them to the plume
pixels directly. The spell layer records fixed-function
draws (`fixed=!vs&&!ps`, `spell_layer.h:1563`) and replays their native FF fog render states
(FOGENABLE/FOGCOLOR/FOGSTART/FOGEND, `spell_layer.h:432-436`). SpellFog is gated off for them
outright: `fogUse=!fixed&&...` at `spell_layer.h:1340`. No other code folds Northlight's fog into FF
fog states. The pipeline audit already notes "no universal native-fog producer disable"
(`docs/investigations/pipeline-audit-20261114.md:40`). So FF smoke always gets the game's distant
native fog, which is none at this range.

The trace does not record the FF fog render states (states 28/34–38/140 are not in its state list).
That means it cannot show the FF fog mode/start/end the game set for these draws.

### H2: programmable translucent draws that are refused or unproven

These also keep native fog:

- **draws 694–701** (FVF 0x252, vs_3_0/ps_3_0, SRCALPHA/INVSRCALPHA, zwrite 0, 400–900 prims, near the
  end of the frame): `c30 = (0,1,0,0)`, so the game turned fog off for them (power 0). `emitFog` refuses
  this constant: it is neither "flat" (needs 0.05 < power ≤ 16) nor a falling ramp (needs x < -1e-7)
  (`spell_fog.h:157-168`). It counts as `fogRefused` and stays unfogged. If these are the plumes
  (the large primitive counts make that possible), this is the gate to fix. The game's green fog
  colour (0.29,0.525,0.329) still sits in their PS c4.
- **draws 716/717** (vs_3_0/ps_3_0, SRCALPHA/INVSRCALPHA, 1231 prims) and 346–348 (additive): these carry
  the world ramp, and the fog colour is in PS c2 for 716. They fold only if the VS passes
  `spell_fog_proof.h` (exact dp4 c33 / mad c30.xy / pow c30.z / min-1 shape) and the PS is ps_3_0 with a
  proven fog colour register (`legacy_fog.h:31`). Otherwise they count as
  `fogUnproven`/`fogNoRead`/`fogNoPsReg`.
- **Blend gap, which applies to any programmable plume too:** `fogTarget` (`spell_layer.h:52-59`) has no
  entry for ZERO/INVSRCALPHA (`fogTarget(1,6)` returns `None`). A programmable darkening pass would
  therefore count as `fogOtherBlend` and never fold. A colour fold could not fix it anyway, because the
  source colour is multiplied by ZERO.

### H3: even a successful fold under-fogs this scene (secondary, makes the plumes look wrong even once folded)

- The fit target is one **camera-heading** transmittance curve: 6 samples at 6–128 yd, rays lifted to
  ground+2.5 at the far point, built from the previous frame (`world_atmosphere_frame.inl:172-196`,
  `spell_fog.h:18-31`). It is a function of view depth only, with no height term. The camera here is high
  and looks down into a low, dense layer, so the heading curve does not match the per-pixel fog behind
  each puff. Past 128 yd the fit is extrapolated.
- The fold's in-scatter colour is a single neutral `max(ambient,0)*0.35` (`world_renderer.h:4455`,
  `spell_fog.h:278-288`), not the volume's green in-scatter. Folded alpha-blended smoke converges to
  that colour, not to the fog colour around it.

## The original log is gone

`D:\Wow_3.3.5a\northlight-renderer.log` was overwritten by a later Northrend session (22:09). The
`SPELLLAYER` counters for pid 25796 are lost: `fixed=`, `fogEntries/fogRefused/fogUnproven/fogNoRead/fogNoPsReg`,
`fogFit=`, `fogT=` (format at `src/proxy/renderer.cpp:3419`). The game client log
`Logs\wow_client_2026-12-10_17-22-26_483_25796_0.log` is the game's own log, not Northlight's.

## Next steps for the fixing agent

1. **Decide between H1 and H2 first.** Stand at the same Un'Goro lava vents with `SpellTrace=1` and
   read the `SPELLTRACE` lines (`renderer.cpp:3346`, they carry `fixed=`, `vs=`, `ps=`, src/dst) and the
   `SPELLLAYER` counters. If the smoke is `fixed=1`, H1. If it is programmable with
   `fogRefused`/`fogNoPsReg`/`fogUnproven` rising, H2. A quick visual check: set `SpellLayer=0`. The
   smoke is then drawn in the game's order before the world composite, so the screen volume should fog it.
2. **H1 fix:** a fixed-function equivalent of the SpellFog fold. Each blend pass needs different treatment:
   - **SRCALPHA/INVSRCALPHA pass (200/203):** fog the colour toward the in-scatter colour. FF fog can do
     this. On replay after B, set FOGVERTEXMODE (linear, or the game's mode) with FOGSTART/FOGEND/FOGCOLOR
     derived from the same `NorthlightSpellFog::Frame` fit and colour that `emitFog`/`emitColor` give
     shader draws. Then restore the game's states. The FfRec already records these states.
   - **ZERO/INVSRCALPHA darkening pass (199/202):** fog cannot act on colour here. The pass has to fade its
     **alpha** toward 0 with fog distance, so it stops darkening fogged pixels. FF fog states cannot
     express this. Options: scale alpha through TFACTOR/an extra texture stage driven by a per-draw
     transmittance estimate, or replay the record with a small replacement shader that computes
     transmittance per vertex from the Frame curve. Also add ZERO/INVSRCALPHA to `fogTarget` as an
     alpha-attenuation class, so programmable darkening passes are covered as well.
   - SRCALPHA/ONE additive (201) needs the same alpha or colour attenuation toward 0 (the Black target).
   - Add a counter (for example `fogFixed`) next to `fogEntries` so `SPELLLAYER` shows the coverage.
3. **H2 fix, if the plumes are 694–701:** treat a power-0/`y≥1` constant as "the game has fog off". Decide
   on purpose whether such draws should receive Northlight fog. Other code depends on `flatConstant`, so
   do not just widen it. Check what else uses `c30=(0,1,0,0)` first.
4. H3 is a known limit of the per-draw fold and is out of scope for this bug. Mention it in the fix notes
   if plumes still look too dark or grey after 2/3.
5. Per the project rule, write the failing test first. There are SpellFog unit tests to extend (search
   `tests/` for `spell_fog`/`SpellFog`). For H1, add a case in which a fixed-function record replayed after B
   gets folded FF fog states.

## Resolution (2026-12-11)

`SpellTrace=1` at the vents settled the hypotheses. H2 is out: every refusal counter was 0. H1 is out:
there was one fixed-function record per frame, and the fixed-function draws in the trace are
`ignore`/`hazard`, so they are drawn in place. Every programmable record was folded
(`fogEntries = replayed − fixed`). The cause was H3.

- **The colour was wrong (fixed).** The fold's in-scatter was `ambient×0.35`, about (0.14,0.14,0.105)
  grey, while the volume converges to the authored fill colour. `NorthlightForever::ambientScatter`
  now gives the density-weighted fill of the authored layers (`src/sky/forever_atmosphere.h`), and
  `world_renderer.h` uses it for `spellRaw.scatter`, encoded with `displayEncode` for the LDR target.
  The D3D11 add-on uses the same fill, kept linear because its shader encodes. `SPELLLAYER` now logs
  `fogTau=` and `fogS=`.
- **The strength is a design limit (accepted as-is).** Offline on the logged
  `fogTau=0,0,.009,.168,.546,1.274`, the fit tracks its target within 0.03 to 128 yd and reaches 0
  past about 175 yd. The target matches the volume within about 0.05 at 129 yd. Nearby smoke (80–110 yd)
  keeps 45–60 % visibility because the fold fogs it at its own depth. `SpellLayer=0` fogs it at the
  depth of the ground behind it. Matching that needs per-pixel fog for replayed draws; see
  `docs/plans/spell-fog-per-pixel-20261211.md` (deferred).
