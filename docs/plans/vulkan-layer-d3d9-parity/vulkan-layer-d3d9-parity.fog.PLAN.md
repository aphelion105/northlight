# Vulkan layer: D3D9 parity — plan, slice 6 ("Fog and atmosphere" family)

## 1. Summary

Bring the stock-client Vulkan layer's (`VK_LAYER_NORTHLIGHT`, `src/vklayer/`) **Fog and atmosphere** family to parity with the x64 D3D9 proxy (`src/proxy/`, `src/world/`, benchmark case `x64-dxvk`) and accept it. In scope: `WorldFog` (imported Forever atmosphere, terrain and noise variants), regional fog, `RainFog`, `FogClouds`, `FogCloudDensity`, lamp fog, shadowed light shafts (`Godrays`, sun and moon), fog temporal history, spell fog (`SpellLayer`, `SpellLayerClasses`, `SpellFog`, `SpellTrace`) for every translucent class, and the 7 per-zone medium keys `fog_strength`, `sun_fog_density`, `moon_fog_density`, `sun_fog_gain`, `moon_fog_gain`, `sun_fog_height_scale`, `moon_fog_height_scale`. The 9 per-zone fog tint/brightness keys move to the accepted Sky family. Areas touched: two shared helpers in `src/sky/` (one reused by D3D9, one by the Native patch), `src/vklayer/` (fog gate and state, shafts, pass order, compute support in the effect host, froxel atlas, fog temporal, lamp fog, a generic spell-fog SPIR-V rewriter), layer-only `#ifdef`s in the Native-derived GLSL under `scripts/integrations/wowdecomp/shaders/`, `scripts/build_vulkan_layer.py` (which also builds a layer-only text variant of D3D9's `FogTemporal` and a spell-fog donor module), `scripts/benchmark_gameplay.py`, `tests/`, and `docs/x64-vulkan-parity.md` / `docs/x64-vulkan-layer.md`.

## 2. Conventions and overrides

### Conventions

- **Verified at** `main` = `2aa6d65a` (= `upstream/main`; dirty tree: untracked `CMakeLists.txt` and `CMakePresets.json` at the repo root, untouched by this work). There are no open PRs on `aphelion105/northlight` or `chompDev/northlight`, and no remote branch touches the files this plan edits. Line numbers are as of `2aa6d65a`. If `main` moves, find each cited site by its symbol or quoted text.
- **Read before editing `src/vklayer/`**: `.agents/docs/vulkan-layer-rules.md` (loader/dispatch, formats and limits, synchronization, masks, teardown, **SPIR-V rewriters**) and `docs/x64-vulkan-layer.md`.
- **Graphics terms used below** (short definitions for a reader new to graphics):
  - **Fog medium / scattering**: air that dims what is behind it (transmission) and adds its own light (scatter).
  - **Raymarch**: a shader that steps along each pixel's view ray and sums the fog.
  - **Light shafts (godrays)**: visible beams, made by testing each raymarch step against a shadow map.
  - **Froxel atlas**: the view volume cut into small 3D cells (frustum voxels), here 64 depth slices in 16×16-pixel tiles, stored in one 2D storage image. A **compute shader** (a GPU program that runs outside the draw pipeline) fills it. A **prefix** pass sums the slices so any depth can be read in one sample.
  - **Temporal history / reprojection**: blend this frame's fog with last frame's result, which is first moved to where those points are now. History is rejected where depth disagrees, and clamped to the current 3×3 neighbourhood so moving light leaves no trail.
  - **SPIR-V**: the binary shader format Vulkan consumes. A **rewriter** edits a stock shader's SPIR-V words at load time.
  - **Blend mode**: how a translucent draw combines with the image (additive, alpha, modulate).
- **Accepted families at baseline**: `nlvk::familyAccepted` in `src/vklayer/vklayer_logic.h:250` is `{true,true,false,true,true,true,false,true}` over the `Family` order `AoBloom, Sky, Fog, Shadows, Lights, Gi, Materials, ScreenWeather, Tideglass, Hdr, Settings`. `familyOn(f,evidence)` is at `:263`. Only `Family::Fog` (index 2) flips, in Step 15, after user sign-off on Step 14.
- **Reference contract**: the x64 D3D9 proxy defines which Fog features exist, their keys, ranges, defaults and presets, the look, and the 98 % FPS floor. The floor is: median `x64-vklayer` average FPS of 3 runs ≥ 98 % of the median `x64-dxvk` of 3 runs, at the same preset, scene, resolution and machine. The layer keeps its Native-derived GLSL as the *implementation* (see Overrides).
- **Shared-code rule**: no layer file may copy logic or shader source that exists in a shared module or another backend. Reused code lives in a shared module that every caller includes. New shared helpers go in `src/sky/`, are free of Vulkan and D3D9, and are listed in `tests/test_shared_effect_helpers.py` through `consumers(...)`. The Native patch (`scripts/integrations/wowdecomp/northlight-x64.patch`) already includes `src/sky/` headers such as `forever_atmosphere.h`, which is the precedent for Step 7.
- **Native GLSL edits**: every change to `scripts/integrations/wowdecomp/shaders/*.frag|*.glsl|*.comp` sits behind a `NORTHLIGHT_VKLAYER_*` preprocessor define that only `scripts/build_vulkan_layer.py` passes. Native Vulkan (`scripts/integrations/wowdecomp/build_vulkan_effects.py`) must compile byte-identical SPIR-V.
  - `tests/test_vklayer_switches.py` treats any other `NORTHLIGHT_VKLAYER_*` text as an environment variable. So write the new define names (`NORTHLIGHT_VKLAYER_FOG_STRENGTH`, `NORTHLIGHT_VKLAYER_ALTERNATE`, `NORTHLIGHT_VKLAYER_SHAFTS`) only as `'-DNORTHLIGHT_VKLAYER_…=1'` arguments in `build_vulkan_layer.py`, and only on preprocessor lines (`#if…`/`#define`) in source files. The checker's `env_names` skips exactly those two forms.
  - Do not use the sRGB literals `.04045`/`.0031308` in any Native or `src/vklayer` shader. `tests/test_shared_effect_helpers.py:128-133` requires the shared transfer.
  - Do not edit D3D9's `shaders/*.hlsl`. Their source hashes are pinned by `scripts/build_renderer.py:245-270`. Derive layer-only variants by text replacement inside `build_vulkan_layer.py`.
- **Gate and settings contract**:
  - All new or changed Fog behaviour hangs on `s.fogParity` (new `nlvk::AoSettings` field, `= on(Family::Fog)` in `applySharedQuality`, like `s.skyParity` at `src/vklayer/shared_quality.h:80`). Until Step 15 that means `NORTHLIGHT_VKLAYER_EVIDENCE=1` or a comma list containing `Fog`.
  - Running Fog keys (`WorldFog`, `FogClouds`, `FogCloudDensity`, `Godrays`, `RainFog`) keep exactly today's output without evidence. `tests/vklayer_golden_gpu.py` `check_gates_off` must stay golden at every step, but it draws no fog: `run()` defaults `worldfog=0` and `fogclouds=0` (`tests/test_vklayer_gpu.py:275-277`) and none of its scenes sets them. So, in Step 1 and before any fog code changes, add fog-on scenes run without evidence to `check_gates_off`, using only the running keys: imported fog with `godrays`, fog clouds, rain fog. Regional fog, lamp fog and equipment fog cannot run without evidence (`shared_quality.h:78` `s.regionalFog=on(Family::Fog)&&q.worldFog`; their test kwargs are in `GATED_TEST_FLAGS`, which turns evidence on, `tests/test_vklayer_gpu.py:139-140`, `:215-218`), so they are not golden scenes. Record the new scenes against the pre-change layer the same way as the existing ones (`NORTHLIGHT_GATES_OFF_REFERENCE_LAYER`); reference mode rewrites every checksum and the `about` text (`tests/vklayer_golden_gpu.py:58-61`), so update that text to name the new reference commit. They must stay golden through Step 14.
  - `Effects=0` (or Ctrl+Shift+F10) turns every Fog feature off, gated ones included.
  - Do not add a `debug.ini` key or a `NORTHLIGHT_VKLAYER_*` environment variable; `tests/test_vklayer_switches.py` enforces the allow-list. The existing allow-listed `NORTHLIGHT_VKLAYER_SPELL_FOG_TRACE` stays a diagnostic. Test-only knobs use `NORTHLIGHT_TEST_*` and are read only under `#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE`.
- **Safe degradation (fail-closed)**: each of these skips only the affected sub-feature, logs once, and leaves the stock image intact:
  - missing `forever-atmosphere.bin` or world cache;
  - no `VK_FORMAT_R16G16B16A16_SFLOAT` storage-image support;
  - a compute pipeline that fails to build;
  - a SPIR-V rewrite that fails validation;
  - no half-res distance for fog temporal (first frame or a failed distance pass);
  - an unadmitted pipeline.

  Release every new Vulkan object in `DestroyDevice` / `hostDeviceGone`. Static destructors must never join threads or touch Vulkan handles.
- **Log prefixes**: keep `WORLDFOG`, `REGIONALFOG`, `FOGCLOUDS`, `LOCALFOG`, `SPELLFOG`, `GATE`. New: `FOGFROXELS`, `FOGTEMPORAL`, `FOGSHAFTS`, `SPELLTRACE`. Rate-limit per-frame logs to once per state change, or every 600 presents with `Diagnostics=1`.
- **Repository rules**:
  - Every file basename must be unique (`python scripts/check_layout.py`). The new names `fog_state.h`, `fog_froxels.inl`, `fog_history.inl`, `spell_fog_spirv.h`, `imported_fog_bank.h`, `atmosphere_froxels.h` and `vklayer_fog_gpu.py` do not exist yet (checked at `2aa6d65a`).
  - Preserve each file's line endings (`.gitattributes` is `* -text`). New files use LF. After edits, compare `git diff HEAD --stat` with `git diff HEAD --stat --ignore-space-at-eol`. If any file's line endings flipped, restore them from `git cat-file blob HEAD:<file>`.
  - Use English for all UI strings, logs, docs and receipts.
- **Windows execution**: run Zig compilation, `scripts/build_vulkan_layer.py`, `scripts/package_vulkan_layer.py`, the native/GPU test runners and the `vklayer`/`gpu` suites outside the restricted sandbox, through the normal approval mechanism. Zig 0.15.2 fails inside it with `error: Unexpected`. Pure Python checks run anywhere. `tests/test_vklayer_parity_inventory.py` is not pure Python: it compiles `tests/vklayer_parity_inventory.cpp` with Zig (`# northlight-test: requires=zig`), so run it outside the sandbox too.
- **Testing approach**:
  - Pure logic (settings filter, `FogFrame`, froxel admission, SPIR-V rewriter) gets unit tests in `tests/vklayer_logic.cpp` / `tests/vklayer_settings_fields.cpp`, built by the `vklayer` suite.
  - Device behaviour gets cases in a new `tests/vklayer_fog_gpu.py`, called from `tests/test_vklayer_gpu.py` the way `vklayer_sky_gpu` is. Each case renders on a real Vulkan device and asserts pixels or log lines.
  - A change to D3D9 code must keep `source`, `architecture` and `gpu` passing bit-for-bit.
- **Validation commands** (run from the repo root):
  - `python scripts/check_layout.py`
  - `python tests/test_vklayer_switches.py`
  - `python tests/test_vklayer_parity_inventory.py`
  - `python scripts/build_vulkan_layer.py`
  - `python scripts/run_tests.py --suite vklayer --strict`
  - `python scripts/run_tests.py --suite source --strict`
  - `python scripts/run_tests.py --suite architecture --strict`
  - `python scripts/run_tests.py --suite gpu --strict`
  - `python scripts/package_vulkan_layer.py`
  - At `2aa6d65a`, `check_layout.py`, `test_vklayer_switches.py` ("vklayer switches ok") and `test_vklayer_parity_inventory.py` ("vklayer running keys: 36", "359 expected, 0 missing, 0 unexpected") pass.
  - **Before any Step 1 edit**, run the four suites once on an idle machine. Record any baseline failures in `vulkan-layer-d3d9-parity.fog.DECISIONS.md`. Earlier slices saw `test_d3d11_world_gpu` skip (no ReShade SDK headers) and a few unrelated `gpu` failures. Never add a failure.

### Overrides

- **Native GLSL kept as the implementation (user decision)**: requirement 5 asks for D3D9 parity and prefers shared code. The layer already runs Native-derived fog GLSL (`AtmosphereVolume*`, `AtmosphereComposite*`, `RegionalFog*`, `LocalFog*`) instead of D3D9's HLSL (`world_effects_fog_*.hlsl`). The user chose to keep and tune those passes, matching D3D9's *inputs* (profile medium, per-source rows, pass order) rather than porting D3D9's shaders. The one D3D9 shader compiled for the layer is `FogTemporal` (Step 8).
- **Froxel atlas from Native, not D3D9's `VolumeInject*` (user decision)**: for imported (Forever) regions, the layer ports Native's froxel atlas (`AtmosphereFroxelCompute`, `…InjectCompute`, `…ReprojectCompute`, `…PrefixCompute`, `AtmosphereFroxelResolve`) with its history. D3D9's own volume atlas (`shaders/fog_volume.hlsl`) is not ported. Like D3D9's `volumeAtlas` case (`src/world/world_fog_screen.h:86-89`), screen-space fog temporal is skipped when the atlas draws.
- **Quest markers stay in Materials (user decision)**: requirement 10 lists quest markers under Fog. They stay in `Materials and surface weather` (tracker row `docs/x64-vulkan-parity.md:400`, unchanged).
- **Spell layer Approximated, no deferral (user decision)**: D3D9 defers translucent draws (`src/proxy/spell_layer.h`). The layer folds fog into every admitted translucent fragment at draw time, for the classes `SpellLayerClasses` selects. The bits are 1 additive, 2 alpha, 4 modulate/mod2x; 8 "other" is never folded, as in D3D9. The layer admits only today's four blend pairs (`spell_fog_admission.h`: `SRC_ALPHA/ONE_MINUS_SRC_ALPHA`, `SRC_ALPHA/ONE`, `DST_COLOR/ZERO`, `DST_COLOR/SRC_COLOR`). D3D9's `fogTarget` (`src/proxy/spell_layer.h`) also folds any `dst=ONE`, premultiplied `ONE/INV_SRC_ALPHA` and `ZERO/SRC_COLOR`; the layer leaves those draws unfogged, a signed-off difference. Blended models with modulate blends (`DST_COLOR/ZERO`, `DST_COLOR/SRC_COLOR`) are not folded either, because the layer has no effect mask for them (Step 11); also signed off. The existing effect mask still keeps world fog off translucent pixels. `SpellTrace` logs the layer's fold decisions. `SpellLayerClasses` applies live on the layer, while D3D9 reads it once at device creation (`src/core/quality_settings.h:142`, "Creation-time keys"); Step 14 compares it after a client restart on both. Tracker: `SpellLayer`, `SpellLayerClasses`, `SpellFog` and `SpellTrace` are Approximated, with these differences written down and signed off.
- **Cloud shadows on fog light are a camera estimate (user decision)**: D3D9 darkens fog light by the sky-cloud shadow at every sample (`shaders/fog_volume.hlsl:49`, `shaders/world_effects_fog_atmosphere.hlsl:109`, `shaders/world_effects_fog_filter.hlsl:189`); the Native GLSL the layer keeps has no cloud term. Under `fogParity` every fog light path (froxel atlas, raymarch fallback, regional shafts, fog clouds) multiplies the direct light by the Sky slice's `NorthlightMoonClouds` camera transmission instead. `WorldFog`, `Godrays` and `FogClouds` are Approximated: "cloud shadows on fog light use one camera estimate; D3D9 samples them per point".
- **No temporal history for fog clouds (user decision)**: D3D9 draws fog clouds into the raw fog buffer before its history resolve (`world_atmospheric_fog.inl`, `drawClouds` then `resolveHistory`). The layer gives fog clouds no temporal pass (Step 8). `FogClouds` is Approximated: "no temporal accumulation".
- **Shared moon anisotropy (user decision)**: Native has one anisotropy row `c46` for both lights (`AtmosphereVolume.frag:79-83`); D3D9 gives each source its own (`world_atmospheric_fog.inl:183-184`, differs only for the clock-only sun). When the moon is the alternate light it uses the sun's `g`; a moon-only night puts the moon in the primary slot with its own. Recorded in DECISIONS and in the `WorldFog`/`Godrays` notes.
- **Backdrop fog recorded as a gap (user decision)**: the layer gets no character/menu backdrop fog path. The `Character/menu backdrop composite` row (`docs/x64-vulkan-parity.md:402`, family Screen weather, accepted) gains a note that backdrop fog is a signed-off Fog gap.
- **9 tint/brightness keys move to Sky (user decision)**: `day_/dusk_/night_fog_tint`, `…_fog_tint_strength` and `…_fog_brightness` already drive the layer through `NorthlightHorizonHaze::applyAppearance(haze, skyFrame.appearance)` (`src/vklayer/vk_layer_northlight.cpp:3269`), as in D3D9 (`src/world/world_frame_constants.inl:140`). They become Sky keys: running and Matched under the Sky receipts, shown on the panel now. The other 7 per-zone fog keys stay in Fog.
- **Fog shafts snap at a direction step (user decision)**: no crossfade is added. `Godrays` is Approximated: "fog shafts snap at a `ShadowDirectionSteps` step; D3D9 crossfades its whole fog". The `ShadowDirectionSteps` row (`:166`) already says this.
- **No client code patches**: Fog needs no code-page writes in `WowClient64.exe`. `## Client code patches` stays unchanged.

## 3. Steps

### Step 1: Add the Fog gate flag and fix the settings filter and the tracker key rows

- **What**: Add `fogParity`, make the 7 Fog per-zone keys and `SpellLayerClasses`/`SpellTrace` gated, and move the 9 tint/brightness keys to Sky.
- **Where**:
  - `src/vklayer/vklayer_logic.h` (`AoSettings`, near `skyParity` at `:332`)
  - `src/vklayer/shared_quality.h` (`applySharedQuality`, `:80`)
  - `src/vklayer/layer_settings_fields.h` (`gated()` `:25-45`, `isSkyCelestialKey` `:59`, `availableLayerSetting` `:76`)
  - `src/vklayer/layer_settings.inl`
  - `tests/vklayer_settings_fields.cpp`
  - `tests/vklayer_logic.cpp`
  - `tests/vklayer_golden_gpu.py` (`check_gates_off`: the fog-on no-evidence scenes from Conventions)
  - `docs/x64-vulkan-parity.md` (key rows at `:185-186`, `:219-221`, `:268-270`, `:304`, `:309-311`, `:334-336`, `:374-376`)
- **How**:
  - Add `bool fogParity=false;` to `nlvk::AoSettings` and set `s.fogParity=on(Family::Fog);` in `applySharedQuality`. Add `bool fogFamilyOn()` in `layer_settings.inl`, shaped like `skyFamilyOn()`.
  - In `layer_settings_fields.h`, split the 16-key fog set in `isSkyCelestialKey`:
    - The 9 tint/brightness keys leave the excluded set, so they become Sky keys.
    - Add `isFogCelestialKey(k)` for `fog_strength`, `sun_fog_density`, `moon_fog_density`, `sun_fog_gain`, `moon_fog_gain`, `sun_fog_height_scale`, `moon_fog_height_scale`.
    - In `availableLayerSetting`, the `f.file==2u` branch returns `familyOn(Family::Fog,evidence)` for Fog keys and today's Sky rule for the rest. The 8 Materials keys stay unavailable.
  - Add `{"SpellLayerClasses",F::Fog},{"SpellTrace",F::Fog}` to `gated()`. Read both keys into `AoSettings` as `unsigned spellClasses=15, spellTrace=0`, from the shared quality struct, like `spellLayer`/`spellFog` (`shared_quality.h:21`).
  - In the tracker:
    - The 9 tint/brightness rows: Family → `Sky, haze, celestial and colour`, Layer today → `running`, Status → `Matched`. Copy the note text from the `day_curve` row (`:215`).
    - The 7 Fog per-zone rows and `SpellLayerClasses`/`SpellTrace`: Layer today → `gated`, with the standard gated note.
  - Tests:
    - `vklayer_settings_fields.cpp`: `day_fog_tint` is available without evidence. `fog_strength`, `sun_fog_gain` and `SpellLayerClasses` are unavailable without evidence and available with `Fog` evidence. `sun_terrain_snow` stays unavailable with `Evidence::all()`.
    - `vklayer_logic.cpp`: `fogParity` follows `Fog` evidence. Update the `familyAccepted` assertion only in Step 15.
- **Depends on**: —

### Step 2: Extract the D3D9 imported-fog bank into a shared helper

- **What**: Move D3D9's profile scaling and per-source imported-fog constants into `src/sky/imported_fog_bank.h`. Switch D3D9 to it with bit-identical output.
- **Where**:
  - `src/sky/imported_fog_bank.h` (new, LF)
  - `src/world/world_atmosphere_frame.inl:102-115`
  - `src/world/world_atmospheric_fog.inl:159-206`
  - `tests/test_shared_effect_helpers.py`
  - Source tests that pin the D3D9 text this step moves: `tests/test_weather_effects_wiring.py:44` (the same `airFloor` string) and `:48` (`worldMedium(c,airFloor);`, if its call site moves), `tests/test_weather_wiring.py:173-179` (`importedBase[9][layer]*=shadowGain`, `importedConstants[11][3]*=transmission`, `importedConstants[9][layer]*=transmission`), `tests/test_fog_strength_wiring.py:17-18` (`fogDensity(volumePalette,c[31][3])*volumePalette.fogStrength;`, the `airFloor` line), `tests/test_fog_clouds_wiring.py:160`, `tests/test_solar_volume.py:266`
- **How**:
  - Namespace `NorthlightImportedFog`, header-only. It depends only on `forever_atmosphere.h`, `celestial_profiles.h` and `regional_fog`/`atmosphere` helpers already in `src/sky/` or `src/world/` shared headers. Functions:
    - `Medium medium(const NorthlightCelestialProfiles::Profile&, float night)` → `{airDensity = fogDensity(p,night)*p.fogStrength, heightScale = fogHeightScale(p,night), fogStrength = p.fogStrength}` (`world_atmosphere_frame.inl:103-105`).
    - `void scaleLayers(NorthlightForever::Frame&, const Medium&)` (`:110-115`).
    - `void base(const NorthlightForever::Frame&, float farZ, float sourceWeight, float rain, float ground, float shadowGain, bool noise, float (&bank)[38][4])`. It calls `constants(...)` with `clamp(farZ,128,4000)` and `sourceWeight`, then `rainAmbient`, `bank[0][3]=ground`, `bank[9][0..2]*=shadowGain`, and zeroes `bank[34]` without noise (`world_atmospheric_fog.inl:162-167`). D3D9 passes `sourceWeight=0.f`; the per-source step overwrites `[11][3]` anyway.
    - `void source(const NorthlightForever::Frame&, const Profile&, unsigned source, bool clockOnly, bool godrays, float sourceWeight, float underwaterScale, float transmission, float (&bank)[38][4])`: the anisotropy rows `[6][i]`, `[11][3]` strength, the luminance-preserving glow tint over rows 12-14, the clock-only moon `*.06f`, and transmission on `[11][3]` and `[9][0..2]` (`:183-206`).
  - D3D9 keeps its own `moonClouds.transmission` factor and passes the product in as `transmission`.
  - Add a `consumers("NorthlightImportedFog::", "world_atmospheric_fog.inl", "world_atmosphere_frame.inl")` line now. Step 3 adds the layer consumer.
  - Move each pinned anchor in the five source tests above to the text that now carries it (the helper body in `imported_fog_bank.h`, or the D3D9 call site), keeping what each check proves. Do not drop a check.
  - Proof: the `source` suite passes with only those anchors moved; `python tests/test_fog_strength_wiring.py`, `python tests/test_solar_volume.py` and `python tests/test_weather_effects_wiring.py` pass when run directly (they are in no suite in `tests/suites.json`, only in `tests/discovery.txt`); and the `gpu` suite (D3D9 fog GPU tests) passes unchanged.
- **Depends on**: —

### Step 3: Add `nlvk::FogFrame` and feed the profile medium into the layer's fog passes

- **What**: Add a pure per-frame resolver for the fog medium, and use it, under `fogParity`, in imported fog, regional fog, fog clouds and lamp fog.
- **Where**:
  - `src/vklayer/fog_state.h` (new, pure, no Vulkan)
  - `src/vklayer/spell_fog_curve.inl:27-31` (`fogVolumeBank`)
  - `src/vklayer/vk_layer_northlight.cpp` (`drawWorldFog` `:3070-3140`, `drawRegionalFog` `:3180-3216`, frame assembly in `drawWorldEffects` `:3397-3800`)
  - `src/vklayer/fog_clouds.inl`
  - `scripts/integrations/wowdecomp/shaders/RegionalField.glsl`
  - `scripts/build_vulkan_layer.py` (`compile_shaders` `:77-160`)
  - `tests/vklayer_logic.cpp`
- **How**:
  - `nlvk::FogFrame` holds:
    - `NorthlightImportedFog::Medium medium`, `float night`, `float denseDamp`;
    - `float sourceWeights[2]`, `bool sourceActive[2]`, `float transmission[2]`, `bool clockOnly`, `bool valid`.
  - `resolveFogFrame(const SkyFrame&, const FrameState&, float denseZone)`:
    - takes the smoothed `SkyFrame::profile` (Sky is accepted);
    - `night = NorthlightRegionalFog::nightFactor(state.dayFraction)`;
    - `denseDamp = NorthlightFogClouds::denseZoneDamp(denseZone)`. Today `dev->fogCloudDense`/`fogCloudLush` are smoothed only inside `drawFogClouds` (`fog_clouds.inl:16-22`), which runs only when `s.fogClouds&&s.fogCloudDensity` (`vk_layer_northlight.cpp:3475`). D3D9 smooths `cloudDenseZone` every frame (`world_atmosphere_frame.inl:97-100`). Under `fogParity`, move that smoothing into the per-frame fog update so it runs whether or not fog clouds draw, and have `drawFogClouds` read the smoothed values instead of smoothing again. Without `fogParity`, keep today's smoothing inside `drawFogClouds`. Keep one smoother;
    - sources from `SkyFrame::sourceWeights/sourceActive`, and `transmission[i] = SkyFrame::nativeSkyVisibility[i]` (`src/vklayer/sky_state.h:59`).
  - Under `s.fogParity`, apply it in each pass:
    - **Imported fog**: `fogVolumeBank` scales a copy of `profile` with `scaleLayers`, then calls `NorthlightImportedFog::base(..., sourceWeight=1.f, rain=climate rain, ground, shadowGain = s.godrays ? 1-climate.shadowSoften() : 0, noise)` and `source(..., 0, ...)` for the sun.
      - Without `fogParity`, keep today's exact `NorthlightForever::constants(profile,bank,clamp(farZ),1.f)` path, so `check_gates_off` stays golden.
      - The raymarch fallback (no froxel atlas) also multiplies transmission by the Sky slice's `NorthlightMoonClouds` camera transmission, which WorldLighting's 2D cloud shadows already hold, as D3D9 does at `world_atmospheric_fog.inl:204`. The froxel path (Step 7), regional shafts and fog clouds (Step 4) apply the same camera factor to their direct light, since the layer's GLSL cannot sample cloud shadows per point (see Overrides).
    - **Regional fog**: replace `NorthlightAtmosphere::air(night,1,1,…)` (`:3192`) with `air(night, medium.airDensity, medium.heightScale, rows[32], rows[111][0], climate.airExtinction()*denseDamp)` (D3D9 `world_atmosphere_frame.inl:106`).
      - Write `rows[111][2]=medium.fogStrength`. In `RegionalField.glsl`, under a new `#ifdef NORTHLIGHT_VKLAYER_FOG_STRENGTH`, multiply the result of `regionalGroundDensity` (`:41`) by `regs.c[111].z`. This is D3D9's `FogStrength` (`c[29][3]`), which multiplies the ground term only, in every fog shader including the clouds (`shaders/world_effects_fog_filter.hlsl:160`). `regionalDensity` (`:57`) and the clouds' `regionalGroundDensity` call (`AtmosphereVolume.frag:222`) both pick it up.
      - Pass `-DNORTHLIGHT_VKLAYER_FOG_STRENGTH=1` for every layer variant that includes `RegionalField.glsl`, `AtmosphereVolumeClouds` included. Every pass that draws such a variant writes `c111.z`: `medium.fogStrength` under `fogParity`, `1.f` without it. This includes `drawFogClouds`, whose rows start zeroed (`fog_clouds.inl:40`, `float rows[112][4]{};`), so a missing write would erase the cloud ground fog even without evidence.
    - **Fog clouds**: the layer already draws no clouds when an imported profile is valid (`vk_layer_northlight.cpp:3478`, as D3D9 `world_atmosphere_frame.inl:125`) and already scales `FogCloudDensity` by the damp (`fog_clouds.inl:33-34`). Under `fogParity`, give the clouds pass the profile medium too: its `rows[59][3]=NorthlightAtmosphere::air(night,1,1,…)` (`fog_clouds.inl:56`) becomes `air(night, medium.airDensity, medium.heightScale, …)` like regional fog.
    - **Lamp fog**: `rows[59][3]` alone does not carry the medium to the lamps.
      - Imported zones: the lamp path receives `lampProfile=&atmosphere` (`vk_layer_northlight.cpp:3739`), the unscaled profile, and `catalogue_fog.inl` evaluates `NorthlightForever::sigma` on it. Under `fogParity`, pass the `scaleLayers`-scaled copy instead (D3D9 scales `a.imported.layer` in place, `world_atmosphere_frame.inl:107-112`).
      - Regional zones: `mediumFromRows(rows,rows[111][0],rows[59][3])` (`drawRegionalFog`) leaves `ground=1.f` (`src/sky/spell_fog_march.h:23`). Under `fogParity`, pass `medium.fogStrength` as the 4th argument, as D3D9 passes `rows[29][3]` (`spell_fog_march.h:33`).
  - Unit tests in `vklayer_logic.cpp`:
    - `fog_strength=2` doubles `airDensity`;
    - `sun_fog_height_scale` divides `p[3]/p[6]`;
    - `moon_fog_gain` scales `[11][3]` for the moon only;
    - a clock-only moon gets `.06`;
    - `nativeSkyVisibility=.5` halves `[11][3]` and `[9]`.
  - Add `consumers("NorthlightImportedFog::", "spell_fog_curve.inl")` to `tests/test_shared_effect_helpers.py`.
- **Depends on**: 1, 2

### Step 4: Shadowed shafts — moon in imported fog and fog clouds, sun and moon in regional fog

- **What**: Give moon light its own shadowed shafts, and add shadowed shafts to regional fog and fog clouds, all under `fogParity && s.godrays`.
- **Where**:
  - `scripts/integrations/wowdecomp/shaders/AtmosphereShadows.glsl`, `AtmosphereVolume.frag`, `RegionalFog.frag`, `RegionalFogComposite.frag`
  - `scripts/build_vulkan_layer.py`
  - `src/vklayer/vk_layer_northlight.cpp` (`drawWorldFog` `:3083-3101`, `drawRegionalFog`)
  - `src/vklayer/fog_clouds.inl`
  - `src/vklayer/static_sun.inl` (`StaticSunFrame::sources[1]`)
- **How**:
  - Today `drawWorldFog` binds only `sun.sources[0]` near/far maps: rows `20-23`, `28`, `34-39`; samplers 5/7. Actors are already merged into those maps, so shafts get actor shadows. The stale doc line "Shaft shadows remain pending" is fixed in Step 15.
  - **Moon (alternate light)**: add a layer define `NORTHLIGHT_VKLAYER_ALTERNATE`. Under `NORTHLIGHT_VKLAYER_ATMOSPHERE && NORTHLIGHT_VKLAYER_ALTERNATE`, `alternateVisibility` in `AtmosphereShadows.glsl` mirrors the layer's `atmosphereStaticVisibility`:
    - samplers 9 (near) and 10 (far) instead of Native's 9-12;
    - moon rows packed inside `c85..c103`, mirroring the sun's near rows/offset/strength/fade/far rows. Record the chosen row map in a comment and in the DECISIONS file;
    - Native's existing runtime switches are unchanged: `c100.w` two lights, `c106` alternate direction, `c107`/`c108+i` alternate colours.

    Compile it into every `AtmosphereVolume*` layer variant, including `Clouds`. Samplers 9 and 10 are statically used, so they must always hold a valid view. When there is no moon near or far map, bind the sun near map, or else the depth view, as a placeholder. This is the same pattern as `pass.textures[5]=pass.textures[1]` in `drawAtmospherePass` (`:3055-3056`).
    - The host writes `c100.w=0` unless `fogParity && godrays && SkyFrame::sourceActive[1] && moon weight>0` and the sun holds the primary slot (see "Primary slot" below), so output without evidence does not change. The moon's in-scatter does **not** depend on a moon shadow map: D3D9 draws the moon source whenever godrays and the source are active, and treats missing or disabled shadow maps as neutral visibility (`src/world/world_renderer.h:4929`, "must not turn off sunlight, moonlight or their atmospheric aureoles").
    - Pack a moon-map-present flag in the moon rows. When it is 0 (no `sources[1].nearMap`, or `WorldShadows=0`), `alternateVisibility` returns 1, so the placeholder views are never read as moon shadows. Record the flag's row in the same comment and DECISIONS line as the row map.
    - Fill the moon rows from `sun.sources[1]` exactly as the sun block does (`:3086-3100`). The direction comes from `SkyFrame::sourceDirections[1]`.
    - **Per-source gain (moon)**: Native's `AtmosphereVolume.frag:79-80` uses one anisotropy `c46` and one strength `c51.xyz*c51.w` for both lights; the only moon-specific input is the colour `c108+i` (`:133`). Build the moon bank with `NorthlightImportedFog::source(...,1,...)` (gain × glow strength, glow tint, clock-only `.06`, moon transmission) so `moon_fog_gain`, the moon glow and moon visibility change the moon's in-scatter as in D3D9 (`world_atmospheric_fog.inl:186-205`).
      - **Primary slot follows D3D9's `firstSource`** (`world_atmospheric_fog.inl:173`): the sun when it is active, otherwise the moon. At night the sun's `[11][3]` is 0, and Native's moon term is `importedPhase(...) * strength` with the sun strength `c51` (`AtmosphereVolume.frag:80-83`), so a moon in the alternate slot would be black. When only the moon is active, put the moon in the primary slot: its bank in `c51`/`c46`, its direction in `c16`, its maps on samplers 5/7, and `c100.w=0`.
      - When both are active, the moon stays the alternate: fold the moon's `[11][3]` and glow tint, relative to the sun bank in `c51` (non-zero in this case), into `c108+i` (base colour `SkyFrame::sourceColors[1]`).
      - Record the exact packing in DECISIONS.
  - **Regional shafts**: add `NORTHLIGHT_VKLAYER_SHAFTS`. Under it, `RegionalFog.frag` keeps its `sunActive`/`alternate` shaft loop (today removed by `#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE`, `:105-111`) with near/far static maps on samplers 5/7 and 9/10, the rows above, and no Native engine/model/regional bindings 4-8.
    - Shader side: `AtmosphereShadows.glsl` defines `sunVisibility`/`alternateVisibility` only under `#ifndef NORTHLIGHT_VKLAYER_ATMOSPHERE` (`:26-76`), and `RegionalFog.frag` drops its shadow sampler declarations and includes under the same define (`:7-13`, `:20-23`). Under `NORTHLIGHT_VKLAYER_SHAFTS`, declare samplers 5/7/9/10 and add a layer `sunVisibility` built on the layer's `atmosphereStaticVisibility` (`AtmosphereShadows.glsl:9`), next to the layer `alternateVisibility` above.
    - Host side: the loop is gated by `sunActive = regs.c[16].w > 0.0` (`RegionalFog.frag:95`) and phases with `c16.xyz` and `c106.xyz` (`:115-116`); `drawRegionalFog` writes neither row today. Under `fogParity && godrays`, write the primary source (D3D9's `firstSource`, as for imported fog) into `c16.xyz` with `c16.w=1`, and the moon direction into `c106.xyz` only when both sources are active. The alternate is gathered only inside `if (sunActive && extinction > 0.0)` (`RegionalFog.frag:106`), so a moon-only night must use the primary slot (moon maps on 5/7, `c100.w=0`) or it gets no shafts. Without `fogParity`, `c16.w=0`.
    - Runtime switch: `c28.y` for the sun, `c100.w` for the moon (same rule as imported fog, including neutral visibility when a map is missing), both 0 without `fogParity`. Use the same placeholder rule for samplers 5/7/9/10 when a map is missing.
    - `RegionalFogComposite.frag` already turns `(opacity,direct,additional)` into light with `c17`/`c107`/`c29`. Fill those rows in `drawRegionalFog` from `SkyFrame` the way D3D9 builds its fog direct colour (`src/world/world_renderer.h:4923-4935`): the source's glow colour × `underwaterFade` scale × `nativeSkyVisibility[source]` (the `keep` factor), the sun glow hue (`NorthlightSunHue::fogDirect`) for the sun only, and the gain `NorthlightAtmosphere::ShaftGain * fogGain[source] * climate.shaftGain()` (`fogGainFor`), so `sun_fog_gain`/`moon_fog_gain`, sky visibility and the glow hue reach regional shafts. Reuse the Step 3 `FogFrame::transmission` for sky visibility.
  - **Fog clouds**: `fog_clouds.inl` draws `AtmosphereVolumeClouds`. D3D9 lights the clouds with the first source only, ambient once (`world_atmospheric_fog.inl:239-247`, `bindSource(firstSource,true)`), shadowed when `Godrays` is on, and uses the ambient-only `FogCloudsAmbient` shader when `Godrays=0` (`:253`). Under `fogParity`:
    - bind only the primary source's maps (samplers 5/7) and rows; the clouds get no alternate light. Today `fog_clouds.inl:44-51` writes `c16=state.lightDirection` and `c17=state.direct*climate.shaftGain()`, the game's light. Under `fogParity`, `c16.xyz` is the primary source's direction and `c17` its fog direct colour, built exactly as for regional fog above (glow × `keep` × sun hue × fog gain), as D3D9's `bindSource(firstSource,true)` (`world_atmospheric_fog.inl:247`);
    - binding alone changes nothing: the layer's clouds branch adds `sunlight += scatter;` with no visibility test (`AtmosphereVolume.frag:209-210`, `#ifdef NORTHLIGHT_VKLAYER_FOG_CLOUDS`). Under `NORTHLIGHT_VKLAYER_SHAFTS` in that branch, multiply by the layer `sunVisibility` (defined under `SHAFTS` above) and compile `AtmosphereVolumeClouds` with `SHAFTS`;
    - with `Godrays=0`, write `rows[16][3]=0` so the direct term (`regs.c[16].w > 0.0`, `:207`) is off, as D3D9's ambient-only clouds. Today `fog_clouds.inl:44-50` always writes `rows[16][3]=1.f`; keep that without `fogParity`.
  - Factor the sun/moon map binding into one helper, `bindFogShadowSources(pass, rows, sun, sky, s)` in `vk_layer_northlight.cpp`, used by the three passes.
  - Log `FOGSHAFTS sources=%u map=%s` once per change.
- **Depends on**: 3

### Step 5: Match D3D9's horizon haze under imported fog

- **What**: Under `fogParity`, draw no conventional horizon haze while an imported profile is valid, as D3D9 does. The ridge gradient stays.
- **Where**: `src/vklayer/vk_layer_northlight.cpp` (`drawWorldEffects` `:3397-3800`, `drawHorizonHaze` `:3219`, its `NorthlightHorizonHaze::constants(...,true,...)` call `:3269`, the haze call site `:3745`).
- **How**:
  - D3D9 passes `fogOn = effects.fog && !atmosphere.imported.valid` to `NorthlightHorizonHaze::constants` (`src/world/world_frame_constants.inl:138`): "The conventional haze is off for imported skies" (`:147`). In imported zones only the ridge gradient is used (`:149-157`), which the layer already applies inside `drawWorldFog` (`ridgeApplied`). In regional-only zones the layer already draws `drawHorizonHaze` before `drawRegionalFog`, which matches D3D9's `color = hazed*fog.a + fog.rgb*coverageTransmission`.
  - The gap: the layer always passes `fogOn=true` (`:3269`), so when an imported profile is valid but the ridge is not applied, it draws conventional haze and D3D9 does not.
  - Under `fogParity`, pass `fogOn = s.worldFog && !atmosphere.valid` (the same imported-profile validity `drawWorldFog` uses). Without `fogParity`, keep `true`. Keep the draw order unchanged.
  - GPU test (Step 13): with haze on and a valid imported profile whose ridge is not applied, the layer draws no conventional haze under evidence, and does without it; in a regional-only scene, haze is still drawn before regional fog.
- **Depends on**: 3

### Step 6: Add compute dispatch and storage images to the effect host

- **What**: Add `hostDispatch` and storage-image targets, which the froxel atlas needs.
- **Where**:
  - `src/vklayer/effect_host.inl` (`hostDraw` `:777`, render pass begin/end `:760-773`, `hostDeviceTarget` `:321`, image helper `:235`)
  - `src/vklayer/vklayer_device_state.inl` (`HostTextures=16`, `RegsBinding=16`, `WeatherArtBinding=17`; `HostPass` `:169`; `HostTarget` `:99`)
- **How**:
  - Add `struct HostCompute {const char* name; const uint32_t* code; size_t bytes; const float (*rows)[4]; size_t rowCount; HostTexture textures[HostTextures]; const HostTarget* image; uint32_t groups[3];}`.
  - Add a second descriptor set layout for compute (stage `VK_SHADER_STAGE_COMPUTE_BIT`): combined image samplers 0-15, the Regs UBO at 16, a `STORAGE_IMAGE` at 17. Use a separate pipeline layout, and cache compute pipelines by code pointer like graphics pipelines.
  - `hostDispatch(dev, cb, frame, const HostCompute&)`:
    - runs between host render passes (`hostDraw` opens and closes its own pass);
    - moves `image` to `VK_IMAGE_LAYOUT_GENERAL` with a barrier from fragment/compute reads to compute writes;
    - dispatches, then barriers compute writes → fragment/compute reads and moves the image to `SHADER_READ_ONLY_OPTIMAL`.
  - Device-level storage targets: extend `hostDeviceTarget` with a `VkImageUsageFlags` argument; pass `STORAGE|SAMPLED` and do not add `COLOR_ATTACHMENT`.
  - Check `vkGetPhysicalDeviceFormatProperties(RGBA16F).optimalTilingFeatures & STORAGE_IMAGE_BIT` once per device. Without it, `hostDispatch` returns false and logs `FOGFROXELS storage images unavailable` once.
  - Descriptors: the shared pool has no storage-image entries (`effect_host.inl:54`, sizes for combined image samplers, uniform and storage buffers, `poolSizeCount=3`). Add `VK_DESCRIPTOR_TYPE_STORAGE_IMAGE` sizes (or a separate compute pool). `hostSet` caches sets keyed on the 16 textures and the weather-art flag only (`effect_host.inl:374`); compute sets need their own cache whose key includes the storage image view.
  - First use: the storage targets have no `COLOR_ATTACHMENT`, so the light-history clear-on-create (`lightHistoryClear`, `light_history.inl:7-14`) does not apply. Transition each new image from `UNDEFINED` (with `vkCmdClearColorImage` in `GENERAL` where its contents are read before being written) in the same command buffer that first dispatches to it, tracked per image on the device, not by a recording-time flag (`.agents/docs/vulkan-layer-rules.md`, synchronization).
  - Free the layouts, pools and pipelines in `hostDeviceGone`.
- **Depends on**: —

### Step 7: Froxel atlas with history for imported regions

- **What**: Port Native's froxel atlas, its history and its resolve. Share the history admission and reprojection rows with the Native patch.
- **Where**:
  - `src/sky/atmosphere_froxels.h` (new, LF)
  - `src/vklayer/fog_froxels.inl` (new, LF; included next to `spell_fog_curve.inl`)
  - `src/vklayer/vk_layer_northlight.cpp` (`drawWorldFog`, `drawAtmospherePass` `:3044-3066`)
  - `scripts/build_vulkan_layer.py`
  - `scripts/integrations/wowdecomp/northlight-x64.patch` (`IntegrateAtmosphereHistory`, patch lines `16553-16638`, inside the `VulkanEffects.cpp` new-file hunk `@@ -0,0 +1,6310 @@` at patch line `14627`)
  - `tests/test_shared_effect_helpers.py`
  - `tests/vklayer_logic.cpp`
- **How**:
  - **Shared helper** `NorthlightAtmosphereFroxels`:
    - `struct History {float camera[3][4]; float projection[2]; float range; uint64_t frame; int32_t map; uintptr_t region; unsigned lightingMode; bool valid;}`.
    - `bool admit(History& h, const float (*camera)[4], uint64_t frame, int32_t map, uintptr_t region, unsigned lightingMode, float (&displacement)[3])`. It mirrors patch `:16572-16580`: exchange `valid`, require `frame-h.frame==1`, the same map, region and lightingMode, and `|displacement|² ≤ 40²`.
    - `void reprojectRows(const History&, const float (*camera)[4], const float (&displacement)[3], float (&rows)[7][4])` (`:16588-16600`).
    - `void record(History&, const float (*camera)[4], uint64_t frame, int32_t map, uintptr_t region, unsigned lightingMode)` (`:16624-16631`).
    - Grid helpers `columns(w)=(w+15)/16`, `rows(h)=(h+15)/16`, atlas `columns*8 × rows*8`.
  - **Native consumer**: edit the patch's `IntegrateAtmosphereHistory` to `#include "atmosphere_froxels.h"` and call `admit`/`reprojectRows`/`record`. Keep its Gx calls. Update the hunk's `+1,6310` count to the new line total. Check that `git apply --check` still succeeds against a clean tree at the pinned base (`STRHercules/wowdecomp` `dc9d0a5`, `docs/development.md:404`), e.g. a temporary `git worktree` of it. The local `../wowdecomp` checkout already has the patch applied plus local changes, so `apply --check` fails there even with the unchanged patch. If no clean base is available, record that the patch was not checked. Add `consumers("NorthlightAtmosphereFroxels::", "VulkanEffects.cpp", "fog_froxels.inl")`.
  - **Layer shaders**: compile, from the Native sources with the layer defines (`NORTHLIGHT_VKLAYER_ATMOSPHERE` plus the Step 3/4 defines), exactly as `build_vulkan_effects.py:406-416` derives them:
    - `AtmosphereFroxelCompute` (+`ATMOSPHERE_FROXEL`) and `…InjectCompute` (+`ATMOSPHERE_COEFFICIENTS`). Native builds only the plain variant (`build_vulkan_effects.py:408-411`); the layer adds Terrain, Noise and TerrainNoise variants, matching its existing `AtmosphereVolume*` variants;
    - `AtmosphereFroxelReprojectCompute` (`AtmosphereFroxelHistory.comp`) and `…PrefixCompute` (+`ATMOSPHERE_PREFIX`);
    - `AtmosphereFroxelResolve.frag`.

    Remap the compute storage image to the host's binding 17, under a layer define if the Native binding differs.
    The layer's compile loop takes the stage from the file extension and names outputs `<stem>_<ext>` with no `-S` (`build_vulkan_layer.py:128-146`). The compute entries compile `AtmosphereVolume.frag` with `ATMOSPHERE_FROXEL`/`ATMOSPHERE_COEFFICIENTS` (`local_size` layout and image stores, `AtmosphereVolume.frag:5-7`) and `AtmosphereFroxelHistory.comp` with and without `ATMOSPHERE_PREFIX` (`build_vulkan_effects.py:412-414`), so pass `-S comp` for them and give each its own output name (as `build_vulkan_effects.py` does).
  - **Host** (`fog_froxels.inl`, `drawImportedFroxels`), used by `drawWorldFog` when `s.fogParity` and the device supports storage images. It follows `DrawImportedAtmosphereFroxels` (`:16640-16675`):
    - Keep three device-level RGBA16F storage targets (`prefix`, `injected`, `history`) in `dev->host`, rebuilt on a size change.
    - While the history resources exist, every frame injects first (as Native's `IntegrateAtmosphereHistory` always dispatches `injection`):
      - history admitted: inject → reproject (`groupsZ=64`) → swap → prefix → `record`;
      - not admitted (first frame, gap, map/region/mode change, large move): inject → `swap(injected, history)` → prefix → `record`. This seeds the history, so the next still frame is admitted.
    - Only when history is unavailable (budget level ≥ 3, or a history resource or pipeline failed): one build dispatch into `prefix`, and invalidate history. This mirrors `DrawImportedAtmosphereFroxels`'s `!allowHistory || atlas.historyUnavailable || !IntegrateAtmosphereHistory(...)` branch.
    - Then draw `AtmosphereFroxelResolve` into the half-res "atmosphere volume" target, followed by the existing depth filter and `AtmosphereComposite`.
    - `lightingMode = (sun shafts on ? 1 : 0) | (static shadows on ? 2 : 0)`. `region` = the terrain field view handle cast to `uintptr_t`.
    - Any failure falls back to today's raymarch for the frame and invalidates history.
  - Respect `GpuBudgetMs`: at budget level ≥ 3, skip history (build only). Record this in DECISIONS as the froxel analogue of `fogSteps`.
  - Log `FOGFROXELS active map=%s history=%d` on change.
  - Unit tests: `admit` rejects a gap frame, a map change, a region change and a 41-unit move; `reprojectRows` matches a hand-computed case.
- **Depends on**: 3, 4, 6

### Step 8: Screen-space fog temporal from D3D9's `FogTemporal`

- **What**: Accumulate the half-res fog over frames, for regional fog and for the imported raymarch fallback.
- **Where**:
  - `shaders/world_effects_fog_filter.hlsl:209-262` (`FogTemporal`, read only)
  - `scripts/build_vulkan_layer.py` (`compile_world_lighting_stage` `:790`, `rebind_source` `:548`)
  - `src/vklayer/fog_history.inl` (new, LF)
  - `src/vklayer/vk_layer_northlight.cpp`
  - `src/vklayer/light_history.inl` (`dev->host.lightHistory.distance[]`)
- **How**:
  - Compile D3D9's `FogTemporal` entry for the layer through the existing HLSL→SPIR-V pass-table machinery, the way `compile_world_lighting` builds `TemporalLight`. Bindings: `FogBuffer` s9, `FogHistory` s14 linear-clamp, `DepthHistory` s15 point, `PreviousView` c53..c56, `FogTemporalInfo` c64.
  - Regional fog stores view z in `.a` (`RegionalFog.frag`: `fog = vec4(opacity, direct, additional, z)`), and the composite needs the current z. Build a second layer-only variant, `FogTemporalKeepAlpha`, by patching the HLSL *text* inside `scripts/build_vulkan_layer.py` with a `replace_once`-style helper (precedent: `compile_matched_ao_bloom` `:386-388`, `compile_spell_fog` `:207-208`). The helper raises `SystemExit` if the anchor text changes. The variant returns `float4(<result>.rgb, current.a)` on every return path.
    - **Do not edit `shaders/world_effects_fog_filter.hlsl`.** It belongs to D3D9's world shader set, whose source hashes are pinned by `scripts/build_renderer.py:245` (`source_hashes`) against `src/generated/world_compiled_shaders.h`. D3D9 fog temporal tests (`tests/test_fog_temporal_wiring.py`, `tests/fog_temporal_*_gpu.cpp`) also read it.
    - Imported raymarch output is `(scatter, opacity)` like D3D9's and uses the unpatched `FogTemporal`.
  - **History**: device-level RGBA16F ping-pong per fog kind (regional, imported), in `dev->host`.
    - `DepthHistory`: reuse the light history's previous-frame half-res distance (`dev->host.lightHistory.distance[previous]`). D3D9 does the same: it passes the light history's `history.pending().distance.texture` as `previousDistance` (`src/world/world_atmospheric_fog.inl:299-301`), and `DepthHistory` is shared with `TemporalLight` (`shaders/world_effects_geometry.hlsl:85`).
    - The layer runs light history only when Lights or GI is on (`vk_layer_northlight.cpp:3471` `worldLighting=(s.lights.on||s.gi.on)&&...`), while D3D9 builds the distance whenever fog is on (`src/core/frame_requirements.h:20` `p.distance=p.lighting||p.fog;`). Under `fogParity`, when fog temporal runs and `worldLighting` does not, produce the half-res distance into `dev->host.lightHistory.distance[]` with the same pass and rotation the light history uses, without the lighting passes.
    - If the distance still did not exist last frame (first frame, failure), or its size differs from the fog volume, pass weight 0 (pass-through) and log `FOGTEMPORAL no depth history` once.
    - Weight is `.85` (`world_fog_screen.h:92`). D3D9 drops it to `.5` when fog clouds draw because its clouds share the history; the layer's clouds have no history, so the regional history keeps `.85`.
    - Invalidate on a size change, map change, `Effects` toggle, a GPU budget level change (D3D9 `setGpuBudgetLevel`, `src/world/world_renderer.h:2588`), or when the froxel atlas drew (D3D9 `volumeAtlas`, `:86-89`).
    - `PreviousView` is last frame's view matrix, kept on the device.
  - Insert the pass on the raw half-res fog, before any blur, only under `fogParity`: in `drawAtmospherePass` after the volume `hostDraw` and **before** `filterAtmosphereDepth` (the depth-aware blur, `:3059`), and in `drawRegionalFog` after the volume draw and before `RegionalFogComposite` (it has no blur today). D3D9 resolves history first and blurs afterwards (`world_atmospheric_fog.inl:302` `resolveHistory`, then `:307` `blur`); feeding blurred fog into history would compound the blur.
    - `drawAtmospherePass` is also called by fog clouds (`fog_clouds.inl:63`). Run the temporal pass only for the imported call from `drawWorldFog` (an explicit history-kind argument, none for clouds); fog clouds get no temporal pass and no history slot (a signed-off difference, see Overrides).
- **Depends on**: 3, 7

### Step 9: Lift the lamp fog cap to `LocalLightLimit`

- **What**: Lamp fog takes every selected lamp, up to `LocalLightLimit` (≤128), as D3D9 does.
- **Where**:
  - `src/vklayer/vk_layer_northlight.cpp:3486-3492` (the clamp and its "Fog family lifts this" comment)
  - `src/vklayer/catalogue_fog.inl` (packs rows `128+i`, `192+i`)
  - `src/vklayer/catalogue_lamps_state.h:19-21` (`Capacity=64`, shared by the fog and probe paths)
- **How**:
  - Under `fogParity`, `drawCatalogueFog` walks the selection in chunks of `CatalogueLamps::Capacity` (64). Each chunk packs rows `128..191`/`192..255` as today and draws additively into the same scatter target. The second and later chunks use additive blend, and transmission is applied once.
  - Keep the `Capacity` clamp for the probe GI consumer of `selectedLamps`. Lamp fog itself needs the Fog family (`shared_quality.h:133` `s.catalogueFog=lights&&worldFog&&on(Family::Fog)`), the same condition as `fogParity`, so the fog path always sees the full count.
  - D3D9 reference: `FogBatchSize=4`, capacity 128 (`src/lights/local_light_selection.h:12`).
  - GPU test: 100 lamps under evidence light lamps 65-100 in the fog. Without evidence there is no lamp fog at all; assert that.
- **Depends on**: 1

### Step 10: Write the generic spell-fog SPIR-V rewriter as a pure, tested header

- **What**: Add `nlvk::foldSpellFog`, which wraps the Location-0 colour output of any stock translucent fragment shader with Native's `nlFogSpell`. The function is imported from a donor module compiled from the shared `SpellFog.glsl`, so its math is never written a second time in C++.
- **Where**:
  - `src/vklayer/spell_fog_spirv.h` (new, LF)
  - `scripts/build_vulkan_layer.py` (`compile_spell_fog` `:196-256`)
  - `tests/vklayer_logic.cpp`
  - `tests/test_vklayer_logic.py` (builds `vklayer_logic.cpp` with Zig only, `:25-28`: no glslang step and no generated include directory)
  - Prior art: `src/vklayer/actor_shadow_spirv.h`, `terrain_shadow_spirv.h`, `actor_mask_spirv.h`; `.agents/docs/vulkan-layer-rules.md` § SPIR-V rewriters
- **How**:
  - **Donor module** (build): `compile_spell_fog` already derives the packed-curve `SpellFog.glsl` text (`packed_kernel`, `:225-238`, set 4 binding 0 `SpellMedium`). Wrap it in a minimal donor fragment shader, `SpellFogDonor`, whose `main` calls `nlFogSpell(rgb, blend)` on a `Private` input and writes the result. This keeps the function, its types, constants and globals.
    - Compile it **without `-Os`**, so glslang's optimizer does not inline `nlFogSpell`. Use `--spirv-val`, and the target environment and SPIR-V version the stock shaders use (read `code[1]` of a stock module in a fixture; record it in DECISIONS).
    - Emit `SpellFogDonor_frag.h` with `--vn SpellFogDonor_frag_spv`.
    - Raise `SystemExit` if the donor lacks an `OpFunction` named `nlFogSpell(vf3;f1;` in its `OpName`s.
  - **Rewriter** `bool foldSpellFog(const uint32_t* code, size_t words, const uint32_t* donor, size_t donorWords, unsigned blend, std::vector<uint32_t>& out)`. On any unsupported construct it returns false, and the caller keeps the original module.
    1. In the stock module, find the single `Fragment` entry point and its `Output` variable decorated `Location 0` (type `vec4`). Add a `Private` `vec4` shadow and redirect every `OpStore`/`OpAccessChain` on the output to it. Rewrite only ID operands, matching Result Type and Result ID.
    2. Import from the donor `nlFogSpell` and everything it references: types, constants, `GLSL.std.450` import, `FragCoord` built-in input, the set 4 binding 0 `SpellMedium` buffer and their decorations. Remap every donor ID: structurally equal `OpType*`/`OpConstant*` map to the stock module's existing IDs (SPIR-V forbids duplicate non-aggregate types); everything else gets a fresh ID above the stock bound. Reuse an existing `FragCoord` input if the stock shader has one.
    3. Before every `OpReturn` of the entry function, load the shadow, `OpFunctionCall` the imported `nlFogSpell(shadow.rgb, float(blend))`, and store `vec4(result, shadow.a)` to the real output. `OpKill`/`OpTerminateInvocation` paths need nothing.
    4. Append the new globals to `OpEntryPoint`'s interface (all storage classes when `code[1] ≥ 0x00010400`), raise the ID bound, and refuse a stock module whose SPIR-V version is older than the donor's.
  - Unit tests: rewrite a small translucent fixture fragment shader for blends 2, 3, 4 and 5. Write it as `tests/vklayer_spell_fold_fixture.glsl`, shaped like the Combiners_Mod stock shader: texture × vertex colour, alpha test, `fog0` legacy fog, Location-0 `vec4` output. Compile it to words at test-build time with the same `glslang` the layer build uses: extend `tests/test_vklayer_logic.py` to compile the fixture and the `SpellFogDonor` header (through `build_vulkan_layer.py`'s `glslang()`/`compile_spell_fog` helpers) into a directory under the test output dir, and add that directory as `-I` to the Zig command. Do not reuse `stock_spell_additive.glsl`: Step 11 deletes it. Check that the rewriter succeeds, the output passes a structural self-check (one entry point, IDs < bound, interface list contains the new variables), and a module with two Location-0 outputs or no `OpReturn` is refused. GPU equivalence is tested in Step 11.
- **Depends on**: —

### Step 11: Use the rewriter for every admitted translucent class and retire the hand-written kernel

- **What**: Spell fog covers particles, unlit particles, projected textures and blended models, filtered by `SpellLayerClasses`, with `SpellTrace` logging.
- **Where**:
  - `src/vklayer/spell_fog_consumer.inl` (`spellConsumerPipeline` `:82-137`, layout `:58-70`)
  - `src/vklayer/spell_fog_admission.h`
  - `src/vklayer/spell_fog_consumer_state.h`
  - `src/vklayer/vk_layer_northlight.cpp` (CreateShaderModule/DestroyShaderModule hooks, `moduleClasses` `:407`)
  - `src/vklayer/vklayer_device_state.inl:7-12` (`ModuleClass`)
  - `src/vklayer/shared_quality.h:16-21` (`GatedExtras::spellFog`)
  - `scripts/build_vulkan_layer.py` (`compile_spell_fog` `:196-256`)
  - `tests/test_vklayer_gpu.py` (spell-fog consumer case `:424-454`), `tests/vklayer_spell_fog_consumer.inl`
  - `tests/vklayer_gpu.cpp:416-434`: asserts `spellFogBlend(gp,SpellAdditiveVertex,SpellAdditiveFragment^1u)` is refused ("SpellFog admitted the wrong shader identity") and calls `spellFogBlend` with shader hashes. Rewrite these checks for `spellFogBlendState` plus the class check.
- **How**:
  - **Keep SPIR-V**: while `spellFogConsumerEnabled()`, the CreateShaderModule hook stores a copy of each fragment module's words in `ModuleClass` (`std::shared_ptr<const std::vector<uint32_t>> words`). Only `DrawClass` Particle, ParticleUnlit, Projected or Model modules are kept, to bound memory. They are dropped on DestroyShaderModule.
  - **Admission**:
    - Split `spellFogBlend` into `spellFogBlendState(info)`, which holds today's blend/depth/dynamic-state rules (`spell_fog_admission.h:26-55`), and a class check on the draw's class `nlvk::pipelineClass(vertexClass, vertexListed, pixelClass, pixelListed)` (`vklayer_logic.h:118`, the vertex shader decides first; a stock particle pairs a `CDiffuse_T1` vertex shader with a `Combiners_*` pixel shader, `:90`, `:93`) ∈ {Particle, ParticleUnlit, Projected, Model}. The model class is admitted only for blends 2 (alpha) and 3 (additive): model draws get the effect mask only through `nlvk::modelOverlay`, which needs a foreground blend (`vklayer_logic.h:224-226`, `src/core/foreground_blend.h:12`; unmasked model draws return at `vk_layer_northlight.cpp:2297`), so a folded modulate model would also be fogged again by the world composites.
    - Keep the render-pass shape checks in `spellConsumerPipeline` (`:101-104`).
    - Map blend → class bit: 3 → 1 (additive), 2 → 2 (alpha), 4/5 → 4 (modulate/mod2x). Build variants for every admitted blend. At bind time, use the variant only if `s.spellClasses & bit`, so a `SpellLayerClasses` change applies live without rebuilding pipelines.
  - **Variant**: run `foldSpellFog(words.data(), words.size(), SpellFogDonor_frag_spv, std::size(SpellFogDonor_frag_spv), blend, out)` and create the module from `out` with the existing 5-set layout (`spellConsumerLayout`). If the rewrite or pipeline build fails, keep the original pipeline and log `SPELLFOG rewrite refused class=%s blend=%u` once per class/blend.
  - **Retire the hand-written route**: delete `src/vklayer/stock_spell_additive.glsl` and the `StockSpellAdditive`/`StockSpellAdditivePacked` outputs in `compile_spell_fog`, together with the `#include "StockSpellAdditivePacked_frag.h"`.
    - `stock_spell_additive.glsl` is also the template for every non-fixture `compile_spell_fog` build, including `consumer=True` (`build_vulkan_layer.py:214-219`). So the `SpellFogConsumer`/`SpellFogStockFallback` outputs go too: port their GPU test (`tests/test_vklayer_gpu.py:424-454`, which calls `compile_spell_fog(..., consumer=True)`, and its use in `tests/vklayer_spell_fog_consumer.inl:88-89`) to the rewritten module in `tests/vklayer_fog_gpu.py`, keeping what it asserts, then delete those outputs and the `consumer` path.
    - Before deleting, search `scripts/`, `tests/`, `docs/` and `.agents/` for `StockSpellAdditive`, `stock_spell_additive`, `StockSpellAdditivePacked`, `SpellFogConsumer`, `SpellFogStockFallback` and `spellFogBlend`. Move any other test that checks behaviour the rewriter still provides (blend math, alpha test, legacy fog) onto the rewritten module in `tests/vklayer_fog_gpu.py`.
    - Keep the `SpellFogFixture` output (built from `tests/vklayer_spell_fog_fixture.glsl`, not the deleted template) if a test still uses it. Keep `SpellAdditiveVertex`/`SpellAdditiveFragment` only if a test fixture still uses them.
  - **SpellTrace**: follow D3D9's gate (`src/proxy/renderer.cpp:1092`, `:1126`, `:3313`): only with `Diagnostics` and `RenderProfile` on, for `s.spellTrace` frames starting at the first world frame at or after frame 300, log `SPELLTRACE frame=%u class=%s blend=%u folded=%d` once per pipeline bind (D3D9 `SpellTrace` range 0..16; settings dependency `{"SpellTrace",{"SpellLayer","Diagnostics"}}`, `src/overlay/settings_draft.h:165`).
  - **GPU fixture classes**: draw classes come from the shader manifest by SPIR-V hash (`vk_layer_northlight.cpp:1064-1067`, `spirvClasses.find(h)`). The GPU fixture manifest (`tests/test_vklayer_gpu.py:86-105`) has no entry for the spell fixture shaders, so once hash-identity admission is gone they are Unknown and refused. Add manifest records for the spell fixture vertex/fragment SPIR-V (a Particle `CDiffuse_T1:0` vertex, a `Combiners_Mod:0` pixel, and a Projected name) and port the stock-pixel lease test (`tests/test_vklayer_gpu.py:1119-1150`) with the others.
  - **Effect mask**: confirm that rewritten draws still write the effect mask the fog composites read (`effect` target, binding 5). The mask is written by pipeline state the rewrite does not change. Add a GPU assertion.
- **Depends on**: 1, 3, 10

### Step 12: Draw the spell-fog curve from regional fog when there is no imported profile

- **What**: Spell fog works in regional-fog zones too, in both the normal and the early curve path.
- **Where**:
  - `scripts/integrations/wowdecomp/shaders/RegionalFog.frag` (`#ifdef SPELL_FOG_CURVE` `:52`, `:67`, `:117`; read only)
  - `scripts/build_vulkan_layer.py` (spell-curve entries `:117`)
  - `src/vklayer/vk_layer_northlight.cpp` (`drawRegionalFog` `:3180-3216`)
  - `src/vklayer/spell_fog_curve.inl` (`recordSpellFogCurve` `:67`)
  - `src/vklayer/spell_fog_early.inl:64`
- **How**:
  - Compile `RegionalFogSpellCurve` and `RegionalFogEarlySpellCurve`: `RegionalFog.frag` + `SPELL_FOG_CURVE` (as Native's `build_vulkan_effects.py:423-424`), with the layer defines. The early variant adds `-DNORTHLIGHT_VKLAYER_EARLY_SPELL_FOG=1`, like the `AtmosphereVolume` early curves at `:117`, and omits `NORTHLIGHT_VKLAYER_SHAFTS`: the early path has no descriptor for world depth or the later light/shadow maps (`spell_fog_curve.inl:64-65`), and `RegionalFog.frag` has no early-curve guard, so the Step 4 shaft samplers 5/7/9/10 must not be compiled in.
  - Extract the row setup of `drawRegionalFog` (`:3184-3194`, including the Step 3 medium and `c111.z`) into `regionalFogRows(...)`, shared by the regional volume pass and the regional curve.
  - Under `fogParity`, when no imported profile is valid but a regional field exists, `recordSpellFogCurve` draws the regional curve into the same 64-texel curve target. In the early path, `reject(6,"current atmosphere profile unavailable")` (`spell_fog_early.inl:64`) becomes a fallback to the regional curve. It still rejects when there is no field.
  - GPU test (Step 13): in a regional-only fixture, an additive spell draw behind fog is dimmed. Without evidence it is not.
- **Depends on**: 3, 11

### Step 13: Fog GPU tests, benchmark wiring, and the full automated suite

- **What**: Cover every new Fog path on a real device, wire the benchmark, and pass all suites.
- **Where**:
  - `tests/vklayer_fog_gpu.py` (new, LF)
  - `tests/test_vklayer_gpu.py` (`KWARG_FAMILIES` `:147`, `run(...)` `:246`, the module import pattern of `vklayer_sky_gpu`)
  - `tests/test_vklayer_switches.py` (`OTHER_FILES` `:20`)
  - `tests/discovery.txt` (only if a new top-level test file is added)
  - `scripts/benchmark_gameplay.py` (`:1294-1300`)
  - `tests/test_gameplay_benchmark.py`
- **How**:
  - `vklayer_fog_gpu.py` cases (each with evidence `Fog`, plus one evidence-off case proving no change):
    - profile medium keys (Step 3);
    - FogStrength on the regional ground term;
    - moon shafts darken behind an occluder at night, and regional/cloud shafts appear (Step 4);
    - no conventional haze under a valid imported profile, haze before regional fog (Step 5);
    - froxel atlas resolve equals the raymarch within tolerance, history admitted on a still camera and rejected after a 41-unit jump (Step 7);
    - fog temporal converges on a still camera and does not ghost after a depth change, with lamps and GI off (the `run()` defaults), so the fog-only distance path is exercised (Step 8);
    - 100 lamps (Step 9);
    - equipment-light fog (`s.equipmentFog`, `shared_quality.h:134`, which needs `Family::Fog` and is turned on by Step 15): an equipment light adds fog glow under evidence. For the "without evidence" half here and in other gated cases, set the fixture knob directly (e.g. `env['NORTHLIGHT_TEST_EQUIPMENT_FOG']`) without the gated kwarg, so `shared_settings` leaves evidence off;
    - rewritten particle / projected / model spell draws per blend mode match the expected fold, `SpellLayerClasses=1` folds only additive, `SpellTrace=2` with `Diagnostics=1` and `RenderProfile=1` logs exactly 2 frames from frame 300 on and logs nothing without `Diagnostics` (the fixture renders extra frames only with `NORTHLIGHT_TEST_EXTRA_FRAMES`, 50 ms each, `tests/vklayer_gpu.cpp:1236-1240`; add a fixture-only `NORTHLIGHT_TEST_SPELL_TRACE_START`, read only under `NORTHLIGHT_VKLAYER_GPU_FIXTURE`, to move the start frame, and run 3 extra frames), and the regional curve is used without an imported profile (Steps 11, 12).

    Use the existing fixtures (`NORTHLIGHT_TEST_HAZE_SCENE`, `NORTHLIGHT_TEST_SPELL_FOG_*`).
  - Add `tests/vklayer_fog_gpu.py` to `OTHER_FILES`.
  - Test kwargs: `KWARG_FAMILIES` only adds the evidence family. `shared_settings` turns a kwarg into an ini key only if it is in `QUALITY_KEYS`/`GATED_QUALITY_KEYS`/`TEST_FLAGS`; anything else becomes a `NORTHLIGHT_VKLAYER_<NAME>` environment variable that nothing reads (`tests/test_vklayer_gpu.py:302`). So:
    - add `'spellclasses':'SpellLayerClasses'` and `'spelltrace':'SpellTrace'` to `GATED_QUALITY_KEYS`, and both kwargs as `'Fog'` in `KWARG_FAMILIES`;
    - the 7 per-zone keys (`fog_strength`, `sun_fog_gain`, …) live in `celestial-profiles.ini`, not `[Quality]`. In `shared_settings`, pop their kwargs, write them into a test `celestial-profiles.ini` the way the appearance case does (`tests/test_vklayer_gpu.py:1164-1169`), and set `evidence=True` (only gated keys, gated flags and `regional_appearance` set it today, and `NORTHLIGHT_VKLAYER_EVIDENCE` is exported only then). Add the kwargs as `'Fog'` in `KWARG_FAMILIES`. With evidence on, `NORTHLIGHT_TEST_REGIONAL_FOG` defaults to `'0'`, so the FogStrength case also passes `regionalfog=1`.
  - Existing GPU cases that already put Fog in evidence (`regionalfog=`, `catalogue_fog=`, `equipment_fog=`, `regional_appearance=`, `spell_fog_layer=` through `KWARG_FAMILIES`) run with `fogParity` from Step 3 on, and every `worldfog=1` case does after Step 15. Re-run them at each step that changes fog output; for each changed expectation, update it only when the new value is D3D9's, and add one DECISIONS line naming the case and why.
  - Benchmark: the `regionalfog=` expectation must read Fog as on when `GATE … accepted=` lists the Fog token (`layer_settings.inl:112`), not only when `'Fog' in gate`. `forever-atmosphere.bin`, `celestial-profiles.ini` and the world cache are already staged for `x64-vklayer` (`scripts/benchmark_gameplay.py:614` `uses_cache`, `:693` asset list); confirm, do not add a second staging path. Cover the `accepted=` read in `test_gameplay_benchmark.py`.
  - Run every validation command in Conventions. Compare with the baseline in DECISIONS.
- **Depends on**: 1-12

### Step 14: Live A/B and matched acceptance runs (manual, user sign-off)

- **What**: In-game on/off pairs and matched 3× `x64-dxvk` vs 3× `x64-vklayer` runs, judged by the user.
- **Where**: `scripts/benchmark_gameplay.py` (`--case`, `--scene`, `--evidence-family Fog`, `--effects`, `--rain`, `--stock-spell-fog`, `--capture-frame`). Receipts go in `.local/vulkan-parity/fog-*.json` (gitignored).
- **How**:
  - Read `.agents/docs/live-client-testing.md` first.
  - Scenes:
    - `felwood` or `canopy`: imported/regional fog, shafts, fog clouds;
    - `harbour --rain`: rain fog and lamp fog;
    - `ratchet --stock-spell-fog`: spell fog;
    - one night scene: moon shafts;
    - one scene with a player carrying an equipment light (torch/lantern): equipment-light fog. Before the run, compare the layer's equipment-fog lamp cap (read limit 16 for lamp fog, `vulkan-layer-d3d9-parity.lights-gi.DECISIONS.md` Step 10) with D3D9's and record the result in DECISIONS.
  - Use 2560×1440 and the same preset on both cases.
  - Every receipt records: client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution, settings.
  - Check live ImGui edits of `fog_strength`, `sun_fog_gain` and `Godrays`, and `--effects 0`. Compare `SpellLayerClasses` after a client restart on both cases (D3D9 reads it at device creation only).
  - Show the user side-by-side captures, noting the signed-off differences (spell deferral, backdrop fog gap, shaft snap). Do not continue to Step 15 without explicit sign-off.
- **Depends on**: 13

### Step 15: Accept the Fog family and update docs

- **What**: Flip `familyAccepted[Fog]`, update the tracker and the layer guide, and run final verification.
- **Where**:
  - `src/vklayer/vklayer_logic.h:250`, `tests/vklayer_logic.cpp` (the `familyAccepted` assertion near `:754`, and the other Fog-off assertions listed below), `tests/vklayer_settings_fields.cpp`
  - `docs/x64-vulkan-parity.md` (Accepted families `:13`, Receipts `:439`, Fog rows, `:166`, `:402`, Delivery order `:462`)
  - `docs/x64-vulkan-layer.md` (`:277` "Shaft shadows remain pending." and the fog sections)
  - `tests/vklayer_golden_gpu.py`
- **How**:
  - Set index 2 to `true`. Update every assertion that expects Fog not accepted, found by content (line numbers at `9cfa09ad`):
    - `tests/vklayer_logic.cpp`: the `familyAccepted` check (`:754`); `!nlvk::familyOn(nlvk::Family::Fog,nlvk::Evidence{})` (`:711`); `!settings.regionalFog` (`:651`); `!s.catalogueFog&&!s.equipmentFog` (`:729`, `:735`, "lamp fog also needs the Fog family"); `!s.regionalFog` (`:877`, `:881`); and any `!gatedExtras(...,Evidence{}).spellFog` check;
    - `tests/vklayer_settings_fields.cpp`: Step 1's "`fog_strength`, `sun_fog_gain` and `SpellLayerClasses` are unavailable without evidence" becomes available without evidence.
    Then search both files for `Family::Fog`, `regionalFog`, `catalogueFog`, `equipmentFog` and `spellFog` for any other no-evidence-means-off check.
  - Tracker rows:
    - The 16 Fog rows (`WorldFog`, `FogClouds`, `FogCloudDensity`, `Godrays`, `RainFog`, `SpellLayer`, `SpellLayerClasses`, `SpellFog`, `SpellTrace` and the 7 per-zone keys): Layer today → `running`; Status → `Matched`, or `Approximated` with the stated difference.
      - `Godrays`: "fog shafts snap at a direction step; cloud shadows on fog light use one camera estimate; the alternate moon shares the sun's anisotropy".
      - `WorldFog`: "cloud shadows on fog light use one camera estimate; the alternate moon shares the sun's anisotropy".
      - `FogClouds`: "cloud shadows on fog light use one camera estimate; no temporal accumulation".
      - `SpellLayer`/`SpellLayerClasses`/`SpellFog`/`SpellTrace`: "`SpellLayerClasses` applies live (D3D9: at device creation); folded at draw time, no deferral; only the four Gx blend pairs `SRC_ALPHA/INV_SRC_ALPHA`, `SRC_ALPHA/ONE`, `DST_COLOR/ZERO`, `DST_COLOR/SRC_COLOR` are folded (D3D9 also folds other `dst=ONE`, premultiplied alpha and `ZERO/SRC_COLOR`); blended models fold only for alpha and additive blends; class 8 is never folded; `SpellTrace` logs fold decisions".
    - Add the backdrop-fog gap note to `:402`. Add a Receipts row for the Fog family from Step 14. Add Fog under Accepted families.
  - Layer guide: replace the stale shaft sentence. Describe the froxel atlas, fog temporal, the spell rewriter and their fail-closed behaviour.
  - `check_gates_off`: the fog-on scenes added in Step 1 run `worldfog=1`, which now gets `fogParity`, so their checksums change for certain. Remove those scenes from `check_gates_off` (Fog is no longer gated), and update any other expected state that asserts Fog-off behaviour, as the Sky slice did; when re-recording, update the `about` text.
  - Run all validation commands and `scripts/package_vulkan_layer.py`.
- **Depends on**: 14

## 4. Acceptance criteria

- [ ] **AC-1** — No new backend module exists. Production changes are in `src/vklayer/` and shared modules (`src/sky/`, the layer-defined Native GLSL, the D3D9 call-site swap in `src/world/`, and the Native patch consumer swap; `shaders/*.hlsl` is unchanged). `python scripts/package_vulkan_layer.py` produces `version.dll`, `northlight/VkLayer_northlight.dll` and `northlight/VkLayer_northlight.json`, which load through the stub with no launcher. → Steps 2-12, 15
- [ ] **AC-2** — In `docs/x64-vulkan-parity.md`:
  - every Fog key row (`WorldFog`, `FogClouds`, `FogCloudDensity`, `Godrays`, `RainFog`, `SpellLayer`, `SpellLayerClasses`, `SpellFog`, `SpellTrace`, `fog_strength`, `sun/moon_fog_density`, `sun/moon_fog_gain`, `sun/moon_fog_height_scale`) is `running` with `Matched`, or `Approximated` with a stated difference;
  - the 9 tint/brightness rows are Sky, `running`, `Matched`.

  `python tests/test_vklayer_parity_inventory.py` passes. → Steps 1, 15
- [ ] **AC-3** — Changing any in-scope Fog key in `northlight-quality.ini` or `celestial-profiles.ini`, or live in the ImGui panel, changes the layer's output the way it changes D3D9's, with the same range and default. `Effects=0` disables all of them. *(manual — leave unticked, report as pending)* → Steps 1, 3, 4, 9, 11, 12, 14
- [ ] **AC-4** — No `debug.ini` key and no `NORTHLIGHT_VKLAYER_*` variable outside the diagnostic allow-list controls a Fog feature. `python tests/test_vklayer_switches.py` exits 0, with `tests/vklayer_fog_gpu.py` in `OTHER_FILES`. → Steps 1, 13
- [ ] **AC-5** — Before Step 15, every new or changed Fog behaviour stays off without `NORTHLIGHT_VKLAYER_EVIDENCE=Fog` (or `=1`), and the running Fog keys keep today's output (`check_gates_off` golden). After Step 15, Fog follows D3D9 defaults and presets. → Steps 1, 3-12, 15
- [x] **AC-6** — The profile medium (density, height scale, `fog_strength` on air and ground, per-source gain/glow tint, sky visibility, dense-zone damp) matches D3D9's constants through the shared `NorthlightImportedFog` helper. Unit tests cover each key. → Steps 2, 3
- [ ] **AC-7** — Sun and moon shafts are shadowed by the static sun/moon maps (actors included) in imported fog, regional fog and fog clouds. Horizon haze follows D3D9: no conventional haze under a valid imported profile, and fog added over hazed surfaces in regional zones. GPU tests cover both. → Steps 4, 5
- [ ] **AC-8** — Imported regions use the froxel atlas with history (shared admission helper used by the layer and the Native patch), and other fog uses D3D9's `FogTemporal`. Both fall back cleanly without storage images or depth history. → Steps 6, 7, 8
- [x] **AC-9** — Lamp fog takes up to `LocalLightLimit` lamps under Fog. → Step 9
- [ ] **AC-10** — Spell fog folds into particle, unlit particle and projected draws for every blend class `SpellLayerClasses` selects, and into blended model draws for the alpha and additive classes, in imported and regional zones. `SpellTrace` logs `SPELLTRACE` lines. A refused rewrite keeps the stock pipeline. → Steps 10, 11, 12
- [ ] **AC-11** — No layer file copies logic or shader source that exists elsewhere. `tests/test_shared_effect_helpers.py` checks `NorthlightImportedFog::` (D3D9 and layer) and `NorthlightAtmosphereFroxels::` (Native patch and layer). The spell fold is imported from the donor module compiled from the shared `SpellFog.glsl`, and layer-only `FogTemporal` text is derived from D3D9's source at build time. → Steps 2, 3, 7, 8, 10
- [x] **AC-12** — With `GpuBudgetMs` below the layer's fog cost, the layer reduces fog work: `fogSteps` as today, and no froxel history at level ≥ 3. → Step 7
- [ ] **AC-13** — Missing `forever-atmosphere.bin`/world cache, no RGBA16F storage images, a failed compute pipeline, a failed rewrite or missing depth history skip only the affected sub-feature, log once, and the client renders normally. → Steps 6-8, 11
- [ ] **AC-14** — `tests/vklayer_fog_gpu.py` (run by `tests/test_vklayer_gpu.py`) covers every new Fog path. `python scripts/run_tests.py --suite vklayer --strict`, `--suite source --strict`, `--suite architecture --strict` and `--suite gpu --strict` pass with no new failure against the recorded baseline. → Steps 13, 15
- [ ] **AC-15** — `scripts/benchmark_gameplay.py --case x64-vklayer --effects 0` and `--effects 1` set Fog through the shared settings files (and through the evidence switch before acceptance). Its log check reads the `accepted=` list. → Step 13
- [ ] **AC-16** — In-game on/off A/B pairs and matched 3× `x64-dxvk` vs 3× `x64-vklayer` runs on the Step 14 scenes are judged visually equivalent by the user, noting the signed-off differences. They meet the ≥ 98 % median FPS bar, and each receipt records client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution and settings. *(manual — leave unticked, report as pending)* → Step 14
- [ ] **AC-17** — `nlvk::familyAccepted[Fog]` is `true`. The tracker lists Fog under Accepted families with a Receipts row. The backdrop row carries the Fog gap note. `## Client code patches` is unchanged. → Step 15
- [ ] **AC-18** — No stale Native Vulkan reference wording and no stale "Shaft shadows remain pending". `grep -niE "serves as the reference|supplies the comparison contract|against Native Vulkan" docs/x64-vulkan-parity.md docs/x64-vulkan-layer.md` returns 0 hits (0 at `2aa6d65a`). `grep -n "Shaft shadows remain pending" docs/x64-vulkan-layer.md` returns 0 hits; at `2aa6d65a` it finds 1, at `:277`. → Step 15
- [x] **AC-19** — The hand-written spell kernel is gone. `git grep -nE "StockSpellAdditive|stock_spell_additive" -- src scripts tests docs .agents ':!docs/plans'` returns 0 hits (`docs/plans` holds this plan and its DECISIONS, which name the deleted file); this substring search also catches the `…Packed`, `_frag.h` and `_frag_spv` forms. Allow-list: none. Hits at `2aa6d65a`: `scripts/build_vulkan_layer.py:216-218,240-241`, `src/vklayer/spell_fog_consumer.inl:1,112`, `src/vklayer/stock_spell_additive.glsl` (the file). → Step 11

## 5. Decisions log

When a settled decision deviates from or extends this plan, append one line — the decision and its why — to `vulkan-layer-d3d9-parity.fog.DECISIONS.md` beside this plan, the moment it's settled.

## Tasks

### Group 1 — Fog gate and profile medium

- *Depends on* nothing
- *Try it* `python scripts/build_vulkan_layer.py`, then run the client on `x64-vklayer` with `NORTHLIGHT_VKLAYER_EVIDENCE=Fog` (e.g. `scripts/benchmark_gameplay.py --case x64-vklayer --evidence-family Fog --scene felwood`) and change `fog_strength` / `sun_fog_gain` live in the ImGui panel: imported and regional fog thicken and thin. Without evidence the image is unchanged, and the 9 tint/brightness keys now show under Sky.

- [x] **1.1 Add the Fog gate flag, gate the Fog keys and move the tint keys to Sky** — step 1
  - *Done when* the four suites' baseline is recorded in `vulkan-layer-d3d9-parity.fog.DECISIONS.md` before any edit; the fog-on no-evidence scenes are recorded in `check_gates_off` against the pre-change layer; `check_layout.py`, `test_vklayer_switches.py`, `test_vklayer_parity_inventory.py` and `--suite vklayer --strict` pass with the new settings-field and `fogParity` tests
  - *Satisfies* AC-2, AC-3, AC-4, AC-5
  - *Commit* `Gate the Fog per-zone keys behind fogParity and move fog tint keys to Sky`
- [x] **1.2 Extract the D3D9 imported-fog bank into a shared helper** — step 2
  - *Done when* `src/sky/imported_fog_bank.h` exists with a `consumers(...)` line; `--suite source --strict` passes with only the moved anchors; `test_fog_strength_wiring.py`, `test_solar_volume.py`, `test_weather_effects_wiring.py` pass when run directly; `--suite gpu --strict` passes unchanged
  - *Satisfies* AC-1, AC-6, AC-11
  - *Commit* `Share the D3D9 imported fog bank through NorthlightImportedFog`
- [x] **1.3 Feed the profile medium into the layer's fog passes through FogFrame** — step 3
  - *Done when* the `FogFrame` unit tests in `vklayer_logic.cpp` pass; `build_vulkan_layer.py` builds with `NORTHLIGHT_VKLAYER_FOG_STRENGTH`; `check_gates_off` stays golden; the evidence-on GPU cases still pass or each changed expectation has a DECISIONS line
  - *Satisfies* AC-1, AC-3, AC-5, AC-6, AC-11
  - *Commit* `Drive layer fog from the profile medium under fogParity`

### Group 2 — Shadowed shafts, horizon haze and lamp fog cap

- *Depends on* Group 1

- [x] **2.1 Add moon, regional and fog-cloud shadowed shafts** — step 4
  - *Done when* `build_vulkan_layer.py` builds with `NORTHLIGHT_VKLAYER_ALTERNATE` and `NORTHLIGHT_VKLAYER_SHAFTS`; the moon row map and primary-slot packing are in DECISIONS; `check_gates_off` stays golden; `--suite vklayer --strict` passes
  - *Satisfies* AC-1, AC-3, AC-5, AC-7
  - *Commit* `Shadow moon, regional and fog cloud shafts under fogParity`
- [x] **2.2 Drop conventional horizon haze under a valid imported profile** — step 5
  - *Done when* `drawHorizonHaze` passes `fogOn = s.worldFog && !atmosphere.valid` only under `fogParity`; `check_gates_off` stays golden; `--suite vklayer --strict` passes
  - *Satisfies* AC-1, AC-5, AC-7
  - *Commit* `Match D3D9 horizon haze under imported fog`
- [x] **2.3 Lift the lamp fog cap to LocalLightLimit** — step 9
  - *Done when* `drawCatalogueFog` draws chunks of 64 up to `LocalLightLimit`; the probe GI path keeps the `Capacity` clamp; `--suite vklayer --strict` passes
  - *Satisfies* AC-1, AC-3, AC-5, AC-9
  - *Commit* `Draw lamp fog for every selected lamp up to LocalLightLimit`

### Group 3 — Froxel atlas and fog temporal

- *Depends on* Groups 1 and 2

- [x] **3.1 Add compute dispatch to the effect host and the imported-fog froxel atlas** — steps 6–7
  - *Done when* `hostDispatch` and storage targets exist and are freed in `hostDeviceGone`; `src/sky/atmosphere_froxels.h` is used by `fog_froxels.inl` and the Native patch (`git apply --check` result, or "not checked", in DECISIONS); `admit`/`reprojectRows` unit tests pass; the budget-level-3 rule is in DECISIONS; `test_shared_effect_helpers.py` and `--suite vklayer --strict` pass
  - *Satisfies* AC-1, AC-5, AC-8, AC-11, AC-12, AC-13
  - *Commit* `Add compute dispatch and a froxel fog atlas with history to the layer`
- [ ] **3.2 Add screen-space fog temporal from D3D9's FogTemporal** — step 8
  - *Done when* `build_vulkan_layer.py` builds `FogTemporal` and `FogTemporalKeepAlpha` with `shaders/world_effects_fog_filter.hlsl` unchanged; the pass runs before the depth blur under `fogParity` only; `check_gates_off` stays golden; `--suite vklayer --strict` and `--suite gpu --strict` pass
  - *Satisfies* AC-1, AC-5, AC-8, AC-11, AC-13
  - *Commit* `Accumulate regional and raymarched fog with D3D9 FogTemporal`

### Group 4 — Spell fog for every translucent class

- *Depends on* Group 1 (and Group 2's `NORTHLIGHT_VKLAYER_SHAFTS` define, which 4.3 leaves out of the early curve)

- [x] **4.1 Write the spell-fog SPIR-V rewriter and its donor module** — step 10
  - *Done when* `build_vulkan_layer.py` emits `SpellFogDonor_frag.h` (target env recorded in DECISIONS); `test_vklayer_logic.py` compiles the fixture and donor and the `foldSpellFog` tests pass for blends 2–5 and refuse the two bad modules
  - *Satisfies* AC-1, AC-10, AC-11
  - *Commit* `Add a SPIR-V rewriter that folds spell fog into translucent shaders`
- [x] **4.2 Fold spell fog into every admitted class and retire the hand-written kernel** — step 11
  - *Done when* the AC-19 `git grep` returns 0 hits; the ported consumer and stock-pixel lease tests pass in `tests/vklayer_fog_gpu.py`; `vklayer_gpu.cpp` checks use `spellFogBlendState` plus the class check; `--suite vklayer --strict` and `--suite gpu --strict` pass
  - *Satisfies* AC-1, AC-3, AC-5, AC-10, AC-13, AC-19
  - *Commit* `Fold spell fog for all SpellLayerClasses through the SPIR-V rewriter`
- [ ] **4.3 Draw the spell-fog curve from regional fog** — step 12
  - *Done when* `RegionalFogSpellCurve` and `RegionalFogEarlySpellCurve` build (early without `SHAFTS`); `regionalFogRows` is shared by the volume pass and the curve; `--suite vklayer --strict` passes
  - *Satisfies* AC-1, AC-3, AC-5, AC-10
  - *Commit* `Use the regional fog curve for spell fog without an imported profile`

### Group 5 — Fog GPU tests, benchmark wiring and full suites

- *Depends on* Groups 1–4

- [ ] **5.1 Cover every Fog path on a device and wire the benchmark** — step 13
  - *Done when* every Step 13 case in `tests/vklayer_fog_gpu.py` passes and it is in `OTHER_FILES`; `test_gameplay_benchmark.py` covers the `accepted=` read; every Conventions validation command passes with no new failure against the DECISIONS baseline
  - *Satisfies* AC-4, AC-14, AC-15
  - *Commit* `Add Fog GPU tests and read accepted families in the benchmark`

### Group 6 — Fog acceptance

- *Depends on* Group 5

- [ ] **6.1 Run live A/B and matched acceptance runs** — step 14 (manual)
  - *Done when* receipts for every Step 14 scene are in `.local/vulkan-parity/fog-*.json`, the equipment-fog cap comparison is in DECISIONS, and the user has signed off explicitly
  - *Satisfies* AC-3, AC-16
  - *Commit* `Record Fog acceptance runs in the decisions log`
- [ ] **6.2 Accept the Fog family and update the docs** — step 15
  - *Done when* `familyAccepted[Fog]` is `true` with every Fog-off assertion updated; tracker rows, Accepted families, Receipts and the backdrop note are in place; both AC-18 greps return 0 hits; `check_gates_off` fog scenes removed and re-recorded; all validation commands and `package_vulkan_layer.py` pass
  - *Satisfies* AC-1, AC-2, AC-5, AC-14, AC-17, AC-18
  - *Commit* `Accept the Vulkan layer Fog family`
