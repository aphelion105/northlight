# Regional fog strength slider

Add a **Fog strength** slider to *World & weather › Fog & contrast* (`Page::Regional`). It scales how dense
Northlight's fog is in the selected region. Every control on this page today changes colour only:
`appearance()` in `src/sky/celestial_profiles.h:74` says "Optical depth … untouched".

## Decisions

- **Key:** `fog_strength`, one value per region for all hours (like `shadow_contrast`). Range 0–4, neutral 1.
  Editing the `default` region makes the value global, so no separate global setting is needed.
- **What it scales:** the regional medium's optical depth, **ground fog and air together**, including the
  imported Forever/expansion layers. It multiplies the existing per-body `sun_/moon_fog_density`
  ("Air density", which scales air only) and does not replace it.
- **What it leaves alone:** native game fog, rain's extra air (`wx.airExtinction()` in `airFloor`), drifting
  fog banks (`FogCloudDensity`), horizon haze (`HorizonHaze` and `sun_/moon_horizon_haze`), and fog colour and
  brightness. Each of these already has its own control. The tooltip says this too.
- **Mechanism:** a live shader constant, not a field rebuild. The other option is to scale the field when it
  is built, through the `ZoneScale` / `ground_fog_*_scale` path (`src/sky/zone_tuning.h:108`,
  `world_build_pipeline.inl:148`). That would keep every consumer in agreement automatically, but it costs a
  worker rebuild on every change (throttled to about 750 ms) and that path is dev-only. A slider must respond
  at once.
- **Invariant to keep:** "One medium for the GPU, lamp glow, celestial veil and spell attenuation"
  (`world_atmosphere_frame.inl:119`). Every evaluator of the medium must apply the same multiplier.

## Steps

### 1. Profile and parsing (`src/sky/celestial_profiles.h`)
- Add `float fogStrength=1;` to `Profile`, next to `shadowContrast`.
- Blend it linearly in `blend()`.
- In `keyTarget()`: `if(key=="fog_strength"){maximum=4;return &profile.fogStrength;}`.
- In `Table::needsLiveZone()` (line 155): add `p.fogStrength!=1` to `tuned`. Without it, a region that sets
  only strength is treated as neutral, and the live zone is never looked up.
- Check that `inheritParent`, `resolveLegacyDusk` and `hasExplicitDusk` need nothing more. The key is not
  per time of day, so they should not.

### 2. Medium on the host
- **Air half:** in `world_atmosphere_frame.inl:107`, set
  `airDensity = fogDensity(volumePalette, night) * volumePalette.fogStrength`. That one change reaches c22.w,
  c32.xy, the `.0017` part of c59.w, the imported layer `p[1]`, and every CPU mirror that copies those values.
  Do the same at `d3d11_addon.cpp:1041` (`density`) and at the Vulkan host (`vk_layer_northlight.cpp`, near
  `rows[59]` / `rows[32]` at about line 2770; confirm whether it gets its rows from the D3D9 constants or
  builds them itself).
- **Ground half:** the ground term `field.y+field.z*night` comes from the field texture, so it needs its own
  constant. Pick the slot from the compiled reflection of **every** fog shader (`shaders/compiled/*.bin.asm`)
  and from the host writers. Do not trust the "free components c57.yzw / c67.zw" comment
  (`world_frame_constants.inl:127`): it is stale, because the horizon-haze code now writes both. Watch for c59
  aliasing with `LocalLightFog[8]`. D3D11 uses the same register file (`frame.world`), so the slot must also
  be unused by every D3D11 writer of `frame.world` in `d3d11_addon.cpp`. Record the chosen slot in that
  comment.

### 3. Every evaluator of the ground term
Run `git grep -n "field.y+field.z\|field.y + field.z"` and treat its output as the authoritative list. Known
sites:
- Shared HLSL, used by both D3D9 and D3D11: `shaders/world_effects_fog_atmosphere.hlsl:82`,
  `world_effects_fog_entries.hlsl:112`, `world_effects_fog_filter.hlsl:160`. The fog-clouds copy must stay
  exact so that thick ground fog still hides the clouds behind it. `fog_volume.hlsl` (the atlas path) has no
  copy of its own: it includes `world_effects.hlsl`.
- D3D11 has no separate ground term. `src/d3d11/d3d11_fog.hlsl` includes `world_effects.hlsl`, and
  `d3d11_froxel.hlsl` includes `fog_volume.hlsl`. `scripts/shaders/d3d11_shader_sources.py` builds them for
  SM5 by mapping every D3D9 `register(cN)` to `nlRegisters[N]` in cbuffer `b0`, which the host fills from
  `frame.world` rows. So the shader edits above cover D3D11 too. The host only has to write the new constant
  into the same `frame.world` row and component (`d3d11_addon.cpp`, near lines 1041–1050, where c22, c31,
  c32 and c59 are written). Rebuild the pack with `scripts/shaders/build_d3d11_shader_pack.py`.
- Vulkan: `scripts/integrations/wowdecomp/shaders/RegionalField.glsl:46` (its own GLSL, not built from the
  shared HLSL).
- CPU mirrors: `NorthlightSpellFog::sigma` (`src/sky/spell_fog_march.h:60`), the `sigmaAt` lambda
  (`world_atmosphere_frame.inl:147`), `d3d11_addon.cpp:841`, `src/vklayer/catalogue_fog.inl:39`. Add the
  multiplier to `NorthlightSpellFog::March` so these mirrors share one source.
- Regenerate the compiled shader headers and SPIR-V.

### 4. Settings plumbing
- `src/settings/appearance_presets.h:27`: add `fog_strength` to the key list (this feeds `AppearanceKeys`).
- `settings_panel.cpp:59`: label `{"fog_strength","Fog strength"}`. Add a tooltip next to `fog_density`
  (line 291), for example: "Density of this region's fog: 1 is normal, 0 removes it, higher values hide more
  scenery. Scales ground fog and air together. Air density, rain, fog banks and horizon haze keep their own
  controls."
- Fog & contrast page (`settings_panel.cpp:1498`): add the row to the `fog` table, above the per-time rows,
  because it applies to every hour. Use `row()`, not `regionalRow()`: when you switch `regionalRow` from Off
  to Tuned it seeds 0.5, which is wrong for a multiplier whose neutral value is 1. If an Off mode is wanted
  later, change `regionalRow` to seed the field's default.
- Update the page hint (line 1505) to mention strength.
- Decide on the pin list at line 764: leave `fog_strength` out (it is a multiplier, so it can inherit).
- Vulkan: confirm `D::blocked` exposes the field when the backend supports it. Update
  `tests/test_vklayer_settings_fields.py` and `tests/vklayer_settings_fields.cpp`.

### 5. Tests (write first; confirm they fail)
- `tests/test_celestial_profiles.cpp`: parse `fog_strength`; reject values outside 0–4; blend; inherit from
  the parent zone; `needsLiveZone()` is true when only strength is set.
- Wiring assertion in the style of `tests/test_weather_effects_wiring.py`: `airDensity` includes
  `fogStrength`, and each ground-term site above reads the new constant.
- `tests/fog_volume_gpu.cpp`: strength 0 gives zero fog opacity, 1 matches the current baseline, 2 gives more
  opacity.
- `tests/test_settings_overlay.*` / `settings_overlay_gpu.cpp`: the row appears under Fog & contrast.

### 6. Verify in game
Duskwood (thick ground fog) and an open zone. Check 0, 1 and 3 on D3D9, D3D11 and Vulkan. Check that lamp
glow and spell attenuation follow the fog (the medium stays shared). Check that 1 looks identical to the
current build.

## Non-goals
Native fog, weather, fog banks, horizon haze, per-time-of-day strength, and preset value changes.

## Follow-up
The first build zeroed the ground fog on D3D9: c29.w never reached the uploaded bank. Fixed, see `fog-strength-ground-bank-20261211.md`. Verified in game on D3D9 at strength 0, 1, 3 and 4.
