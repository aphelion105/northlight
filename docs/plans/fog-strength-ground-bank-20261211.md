# Fog strength zeroes the ground fog on the GPU (2026-12-11)

**Status: fixed and verified in game (2026-12-11).** D3D9 DLL built and tested at `fog_strength` 0, 1, 3 and 4: the ground fog and the plumes follow the setting again. D3D11 got the neutral default only; it was not re-tested, and its shader pack still ignores c29.w until rebuilt. The wiring test checks the source, not the GPU readback of c29.w, so that gap remains.

Regression from `9ce81c67` (regional Fog strength). It undoes the visible effect of `60f8fdbf`
(`docs/investigations/ungoro-smoke-fog-20261211.md`).

## Root cause

`9ce81c67` multiplies the ground term in every fog shader by `FogStrength` (`LegacyDirect.w`,
c29.w). On D3D9, the value never reaches the bank that is uploaded:

- `world_atmosphere_frame.inl:108` writes `fogStrength` into `atmosphere.c[29][3]`. That is the
  CPU-side atmosphere array (`float c[33][4]`), not the GPU bank.
- The GPU bank is `ScreenFrameConstants.rows[68][4]`. It is zeroed every frame
  (`world_renderer.h:~4425`). Its row 29 is written only by `memcpy(c[29],context.direct,12)`
  (`world_frame_constants.inl:122`), which covers xyz. `prepareAtmosphereConstants`
  (`world_frame_constants.inl:56-81`) copies `atmosphere.c[31][3]`, `c[22][3]` and `c[32]` across, but
  not `c[29][3]`.
- So `bindFrameBank` (`world_screen_lighting.h:75`, PS 0..67) uploads c29.w = 0, and on the GPU
  `groundSigma = … * FogStrength` is 0. The screen fog for WorldFog*, MoonFloorFog* and FogClouds
  loses all ground fog.
- The CPU mirrors still read `atmosphere.c[29][3] = 1`. The spell fold's `March::groundStrength`
  keeps the full ground term. The 10:25 log shows this: `fogTau=…,.009,.167,.548,1.237` and the green
  `fogS`, the same as after `60f8fdbf`.

The result is that the scene and the replayed draws are fogged by two different media. The
deferred smoke gets the full ground-fog fold, and the composite behind it gets none. The smoke no
longer matches the fog around it, which is the reported "plumes ignore fog". The comment at
`world_frame_constants.inl:126-129` says the value is in the bank, but it is not.

No `fog_strength` is set in `D:\Wow_3.3.5a` (strength 1), so this happens with default settings.

### D3D11 (secondary, same class of bug)

- `frame.world` is zeroed every frame (`d3d11_addon.cpp:2481`). `world[29][3]=profile.fogStrength`
  (`:1046`) runs only inside `if(current&&frame.camera&&frame.hasSky)` and
  `if(env.fogMap&&resident.fog)`.
- On frames where those conditions fail, `d3d11_spell_fog.h:74` and `prepareLampFog`
  (`d3d11_addon.cpp:832`) read `groundStrength = 0`, so their CPU fold drops the ground term.
- The D3D11 shader pack was not rebuilt, so the D3D11 GPU still ignores c29.w. Until it is rebuilt,
  the D3D11 GPU and CPU agree only at strength 1, and only when the branch runs.

## Fix

1. **Test first (must fail on `main`).** Extend `tests/test_fog_strength_wiring.py`:
   - D3D9: `prepareAtmosphereConstants` must copy `atmosphere.c[29][3]` into the bank's `c[29][3]`.
   - D3D11: `frame.world[29][3]` must get the neutral value 1 before the conditional profile block.
   - If a C++ harness can reach `prepareAtmosphereConstants` and the published `ScreenFrameConstants`,
     prefer a behavioural check: the published row 29.w equals the profile strength (1 by default),
     and rows 29.xyz still hold `context.direct`. Run it and confirm it fails.
2. **D3D9:** in `prepareAtmosphereConstants`, next to the c22/c32 copies, add
   `c[29][3]=atmosphere.c[29][3];`. Initialise `atmosphere.c[29][3]=1` where the atmosphere array is
   declared (`world_atmosphere_frame.inl:7`), so frames before the first `atmosphereWork` stay
   neutral instead of having no ground fog. The xyz `memcpy` at `:122` does not touch w, so the
   order is safe.
3. **D3D11:** set `frame.world[29][3]=1` unconditionally before the `current&&camera&&hasSky`
   block, so that the profile write overrides it.
4. Fix the comment at `world_frame_constants.inl:126-129` to name the actual copy.
5. **Proof:**
   - Run the wiring test and `test_celestial_profiles`.
   - In game at the Un'Goro vents with `SpellTrace=1`, ground fog should be back in the composite
     and the plumes should blend with it again, as they did on `60f8fdbf`.
   - Try `fog_strength=0` and `3` to check that the screen fog and the plume fold change together.
   - A `fog_volume_gpu` or world GPU case that reads back c29.w after `bindFrameBank` would close
     the gap that let this ship.

No shader rebuild is needed for the D3D9 fix: the shaders are already correct, only the host
value is missing.
