# Vulkan layer: D3D9 parity — plan, slice 4 ("Screen weather" family)

## 1. Summary

Bring the stock-client Vulkan layer's (`VK_LAYER_NORTHLIGHT`, `src/vklayer/`) screen weather to parity and accept the family. The family has 17 keys and 2 keyless features:
- **Keys:** `RainLens`, `RainLensSize`, `RainLensStrength`, `RainRivulets`, `SnowLens`, `SnowLensSize`, `SnowLensStrength`, `SnowFrost`, `SnowFrostStrength`, `SandLens`, `SandLensSize`, `SandLensStrength`, `WeatherWindDirection`, `WeatherWindStrength`, `WeatherCameraMotion`, `RainDropSize`, `SnowFlakeSize`.
- **Keyless features:** world rain streaks with mist suppression, and the character/menu backdrop composite (weather parts only).

The 15 lens/frost/sand/wind/camera keys already run on the layer, and so does D3D11's rain-streak blend change (applied at pipeline creation, `src/vklayer/vk_layer_northlight.cpp:965-985`, rule `nlvk::blendRain` in `src/vklayer/vklayer_logic.h:156-164`). They are kept as they are; the blend's rule moves onto the shared header. All of them are accepted by a matched run against `x64-d3d11`; `x64-dxvk` stays the FPS reference.

The rest is new on the layer:
- mist hiding
- menu backdrop recognition
- menu precipitation, sized by `RainDropSize`/`SnowFlakeSize`
- the snow lens on the backdrop

These parts do not fire on the x64 D3D9 reference. They are built from the D3D11 add-on's x64 code: the code moves into shared modules, the D3D11 add-on and the layer both use it, and these parts are judged against an `x64-d3d11` run. Areas touched: new shared headers in `src/core`, `src/sky` and `src/world`, small call-site swaps in `src/d3d11/`, the layer (`src/vklayer/`), the layer build script, tests, the gameplay benchmark, and the tracker and layer docs.

## 2. Conventions and overrides

### Conventions

**Baseline**
- Verified at `main` = `04029ed9`. Untracked `CMakeLists.txt` and `CMakePresets.json` at the repo root are not touched by this work. The foundation, AO and bloom, directional shadows, and local lights and GI slices are merged and accepted: `nlvk::familyAccepted` in `src/vklayer/vklayer_logic.h:219` is `{true,false,false,true,true,true}` over `Family` order `AoBloom, Sky, Fog, Shadows, Lights, Gi, Materials, ScreenWeather, Tideglass, Hdr, Settings` (`:218`).
- Line numbers in this plan are as of that commit and drift as `main` moves. Find each cited site by its symbol or quoted text, not by the line number alone.

**Parity contract**
- The parity is in features, not implementation. The x64 D3D9 proxy (`WowClient64.exe -d3d9`, benchmark case `x64-dxvk`) is the FPS reference only.
- All 17 keys (the lens, frost, sand, wind and camera keys included), the rain-streak blend, mist hiding, menu backdrop recognition, menu precipitation, `RainDropSize`, `SnowFlakeSize` and the backdrop snow lens are judged against the D3D11 add-on (`WowClient64.exe -d3d11`, benchmark case `x64-d3d11`; rain and sand lens at `src/d3d11/d3d11_addon.cpp:402-406`).
- Since `c183801` (PR #64), the x64 D3D9, D3D11 and Vulkan integrations share one weather object reader, `src/world/weather_x64.h` (`readWeatherObject`, `readWorldWeather`). It checks two references to the weather global, the precipitation fields and the storm intensity conversion. An unknown layout or an inconsistent sample leaves native draw detection in charge. A verified clear sample overrides stale draws. `WeatherMemory=0` turns the read off (the layer carries it as `AoSettings::weatherMemory`, set in `src/vklayer/shared_quality.h:56` as `weather&&q.weatherMemory`).
  - **Lens on the layer:** `lensWeather` (`src/vklayer/lens_weather.inl:5-16`) replaces only the rain, snow and sand lens input with the verified sample. Rain and snow need sampled colour; sand does not. Fog and terrain keep their own recording proofs. When the read fails or `WeatherMemory=0`, the native draw counts still drive the lens. The lens skips the sample below the water surface.
  - **Lens on D3D9 and D3D11:** x64 D3D9 reads the sample with the camera and sky (`src/proxy/renderer.cpp:4518-4519`, `NorthlightX64World::readWeather`). D3D11 samples once per scene (`d3d11_addon.cpp:787-796`).
  - **So on x64 D3D9 the lens keys now fire** with stock art, through the memory read. The texture detector is only the fallback. The `x64-dxvk` run therefore shows a lens, and the 15 lens/frost/sand/wind/camera keys are no longer D3D11-only features. `x64-d3d11` stays the judged reference (see Overrides).
- On x64 D3D9 the other parts still never fire:
  - D3D9's menu hook (`src/proxy/glue_lighting_selection.h:17,91-93`) returns `"requires-x86"`, so there is no menu backdrop recognition, menu precipitation or backdrop snow lens.
  - The texture detector (`src/sky/weather_detect.h:37-46`) only classifies Rain and Snow, and expects A8R8G8B8 rain art 16× taller than wide and snow art twice as tall as wide. The x64 stock rain art is DXT3/DXT5/BGRA and 8× taller, and the snow art is square (`src/d3d11/d3d11_weather.h:41-53`). Sand is never classified. The texture detector is therefore only a fallback for the lens.

**Gating (requirement 4a)**
- The 15 running keys keep running for players, unchanged, until acceptance (`src/vklayer/shared_quality.h:53-69`, classified running in `src/vklayer/layer_settings_fields.h:18-21`). So does the rain-streak blend, with its current condition `worldRainBlendEnabled()` (`vk_layer_northlight.cpp:1313-1316`); it is not gated until acceptance (with `Effects=0` it already stops, since strength, haze and `rainLens` are then 0, `shared_quality.h:29,34,41,55`). At the step-11 flip its condition becomes `Weather` alone, as D3D9 (`rainBlendSetting()`, `src/world/world_renderer.h:2561`: `quality.weather!=0`) and D3D11 (`setting(L"Weather",1)`, `d3d11_addon.cpp:398`) have it: `markerMode==3&&aoSettings.weather`, with a new `AoSettings::weather` field set in `applySharedQuality` to the existing `weather` local (`active&&q.weather`, `shared_quality.h:32`). The AO-strength, haze and `rainLens` terms are dropped then, so `Weather=1` with Contact AO, Horizon Haze and `RainLens` all off still blends the streaks, as on both references. The rewrite stays at pipeline creation, as on D3D11, which also reads `Weather` once.
- Every new feature in this plan is off for players until `familyAccepted[ScreenWeather]` flips. It is on only with `NORTHLIGHT_VKLAYER_EVIDENCE=ScreenWeather` (or `=1`), the family token being `ScreenWeather` (`vklayer_logic.h:236`). Test the gate with `nlvk::familyOn(Family::ScreenWeather, evidence)` (`vklayer_logic.h:232`).
- All weather features, new and old, except the running rain-streak blend before acceptance, also need the `Weather` key, as the lens does today (`shared_quality.h:31`) and as D3D11 does (`src/d3d11/d3d11_addon.cpp:397`). They also need `Effects`.

**GPU budget (requirement 12)**
- `GpuBudgetMs` does not change weather work on D3D9 (no `gpuBudgetLevel` use in its weather or surface-effects code). The new passes must not read `gpuBudgetLevel` either: requirement 12 is met by matching.

**Code reuse (requirement 5a)**
- Pure logic that the D3D11 add-on has inline moves into shared headers. D3D11 then calls those headers, with byte-identical behaviour.
- The layer never copies D3D11, D3D9 or shared code.
- Shaders: menu precipitation is D3D9's own `shaders/surface_effects.hlsl` entries (`RainQuality`, `SnowQuality`, `RainPerformance`, `SnowPerformance`, `:77-80`). D3D11 compiles the same file (`src/d3d11/d3d11_weather.hlsl` is `#include "surface_effects.hlsl"`).
- Compile them the way the existing D3D9-HLSL layer passes are built (e.g. the directional shadow entries, `build_vulkan_layer.py:517-554`): expand includes with `inline_hlsl_includes` (`:451`), move the registers into the layer's ABI with `rebind_source` (`:479`; `c` registers into `cbuffer Regs` at binding 16 at their D3D9 row numbers, samplers to the bindings of a name table, unlisted samplers parked at 32+), then `compile_hlsl_fragment` (`:149`). Raw `register(cN)`/`register(sN)` globals would not land on the host's binding 16 and sampler bindings (`src/vklayer/effect_host.inl:8-11,48-52`), so the pass would compile but read the wrong data. `compile_hlsl_fragment` needs no include path.
- Verified at planning time: the four precipitation entries, plus `FrostVignette` and `SandLens`, compile with glslang's flags in that helper (`-D -V -S frag -e main --hlsl-dx9-compatible --target-env vulkan1.2 -Os --spirv-val`) using `tools/glslang-16.7.0`. That check did not cover bindings; the step-10 GPU case does.

**Shared-code safety**
After any edit under `src/d3d11`, `src/core`, `src/sky` or `src/world`:
- `python scripts/run_tests.py --suite gpu --strict` must show no new failures against a baseline run taken before step 2. The gpu suite has known failures; record the baseline counts in the DECISIONS file.
- The D3D11 weather tests in `tests/d3d11_contact_gpu.cpp` (`testWeather`, from `:945`) must still pass. They run only inside `test_d3d11_world_gpu`, which is already a baseline gpu failure (umbrella DECISIONS 5.2), so the suite count cannot show a weather regression. Run `python scripts/build_d3d11.py --out <scratch dir> --gpu-test` and the built `d3d11_contact_gpu` directly, before step 2 and after each of steps 2–4, and record in the DECISIONS file whether the `testWeather` checks (`:1005-1053`, including the `rainMist` checks at `:1046-1053`) run and pass. If the binary fails before reaching them, step 3's unit tests are the D3D11 signal; say so in the DECISIONS file.

**Validation per step**
- `python scripts/run_tests.py --suite vklayer --strict`, `--suite source --strict`, `--suite architecture --strict`.
- `python scripts/build_vulkan_layer.py`.
- `python scripts/package_vulkan_layer.py`.
- New C++ unit tests follow `tests/test_weather_lens.py` (a `.py` driver that builds a `.cpp` with zig c++). List each in `tests/discovery.txt` (the runner refuses unlisted tests under `--strict`) and in the `vklayer` suite in `tests/suites.json`.
- `tests/test_vklayer_gpu.py` is not hermetic. Stale files in `out/test-output/test_vklayer_gpu` from an earlier run fail cases, so delete that directory before each run (slice-1 decision 4.2).

**Parallel work and rebases**
- `upstream/codex/d3d11-parity` (1 commit, `febd34e1`, 79 files, +12,549/−2,500 lines) changes `src/d3d11/d3d11_weather.h`, `d3d11_menu_scene.h`, `d3d11_addon.cpp` and `scripts/benchmark_gameplay.py`. Steps 3, 4 and 10 keep their edits in those files to moving the named functions out verbatim and swapping call sites, so a rebase is a move, not a merge of logic.
- `upstream/codex/vulkan-stock-hdr-lab` changes `src/vklayer/vk_layer_northlight.cpp`. Steps 5–9 put new code in new `.inl` files and keep their edits in `vk_layer_northlight.cpp` to include lines and one call per hook.
- Other family slices also edit `familyAccepted`, `gated()` and the tracker. Steps 1 and 11 edit only Screen weather entries and rows.

**Logs**
- New one-shot or rate-limited log tags, at most one line per 600 presents: `RAINBLEND`, `MISTSKIP`, `MENUBACKDROP`, `MENUWEATHER`.
- Keep the existing `RAINLENS`, `FROST`, `SANDLENS` lines and the `settings:` lines unchanged.

**D3D9 key values** (`src/core/quality_settings.h:276-292`; every preset equals the default)

| Key | Range | Default |
| --- | --- | --- |
| `RainLens`, `SnowLens`, `RainRivulets`, `SnowFrost`, `SandLens`, `WeatherCameraMotion` | 0..1 | 1 |
| `RainLensStrength`, `SnowLensStrength`, `SandLensStrength` | 0..100 | 60 |
| `SnowFrostStrength` | 0..100 | 70 |
| `RainDropSize`, `SnowFlakeSize`, `RainLensSize`, `SnowLensSize`, `SandLensSize` | 25..300 | 100 |
| `WeatherWindDirection` | 0..360 | 360 |
| `WeatherWindStrength` | 0..300 | 100 |

**Evidence**
- Receipts go to `.local/vulkan-parity/screen-weather-<scene>.json`: 3 runs per case, `--effects 1`, `--evidence-family ScreenWeather` on `x64-vklayer`.
- Each receipt records client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution and settings.

### Overrides

- **Reference for the menu and rain-streak parts.** The requirements make the x64 D3D9 proxy the reference for everything (requirement 2). For the parts that don't run on x64 D3D9 (listed under Conventions), the reference is the D3D11 add-on on x64 (`x64-d3d11`). Reason: the user decided to build these for x64 even though x64 D3D9 lacks them, and D3D11 is the only x64 implementation to match. The lens, frost, sand, wind and camera keys also keep `x64-d3d11` as their reference, the user's choice. The original reason (x64 D3D9 classified no rain, snow or sand from stock art, so `x64-dxvk` showed no lens) no longer holds: since `c183801` x64 D3D9 drives the lens from the verified weather read (Conventions, Parity contract). The reference stays `x64-d3d11` because the layer and D3D11 now share that reader and the lens code, so the two are directly comparable; an `x64-dxvk` run may be used as a secondary look at the lens keys only, not for acceptance. `x64-dxvk` remains the FPS reference (requirement 11).
- **No client patch for the menu.** D3D9 finds the menu backdrop through a client call-site patch, which only exists for x86. The layer uses D3D11's patch-free route instead: it recognises backdrop textures by content hash. No requirement-5b patch row is added. Reason: D3D11 already proves the route on x64, and it avoids new reverse-engineering and Warden exposure.
- **Lens GLSL kept (requirement 5a).** `src/vklayer/lens_rain.frag`, `lens_grit.frag`, `lens_deposit.frag` and `lens_material.glsl` are about 60 lines of GLSL glue. They repeat the entry composition of `shaders/surface_effects.hlsl` (`RainLens`, `SnowLens`, `WeatherLensParticle`, `FrostVignette`, `SandLens`), but all their glass, frost and sand maths comes from the shared `shaders/rain_lens.hlsli`, `snow_lens.hlsli` and `lens_coatings.hlsli`. They stay. Reason: the user's decision ("feature parity, keep where equivalent"). Fallback: if the matched run shows a visible lens difference, step 12 replaces them.
- **Backdrop composite scope.** D3D11's backdrop composite also does contact AO, fog, menu lighting and shadows, and HDR (`d3d11_addon.cpp:1650-1737`). This plan builds only the weather parts: recognition, precipitation and the snow lens. Of the other parts, backdrop fog goes to the Fog and atmosphere family and backdrop HDR to the HDR and presentation family, both still pending, as tracker notes on those families. Contact AO, menu lighting and shadows belong to families already accepted (AO and bloom, Local lights, GI, Directional shadows), so no slice is planned for them: they stay recorded gaps in this row's note. The keyless "Character/menu backdrop composite" row ends **Approximated** with that note. Reason: the user's decision.
- **Meaning of Matched.** The tracker's "Status and acceptance" defines Matched as a user-judged `x64-dxvk` vs `x64-vklayer` run. Step 11 widens that sentence: Matched is a user-judged run against the row's reference, which is `x64-dxvk` unless the row's Notes name `x64-d3d11`. Every Screen weather key row and both keyless rows name `x64-d3d11`. Receipts keep their headers; the Settings cell names the reference case. The inventory test needs no change: it checks only that the family is accepted and has a Receipts row (`tests/vklayer_parity_inventory.cpp:142-143,170`). Reason: this follows from the user's choice of `x64-d3d11` as the reference for these parts.
- **No rain mask.** 32-bit D3D9 writes a rain mask MRT (`shaders/rain_mask.hlsl`) for its world compositor and Tideglass. D3D11 on x64 has none, and the layer gets none. Tracker note only.

## 3. Steps

### Step 1 — Gate the new keys and set up the tracker rows

- **What:** Make `RainDropSize` and `SnowFlakeSize` gated Screen weather keys, and add the gated features' notes to the tracker.
- **Where:** `src/vklayer/layer_settings_fields.h` (`gated()` map, `:25-40`); `tests/vklayer_settings_fields.cpp`; `docs/x64-vulkan-parity.md` (Settings keys rows for the 17 keys; Keyless families rows "Character/menu backdrop composite" and "World rain streaks with mist suppression").
- **How:**
  - Add both keys to `gated()` under `Family::ScreenWeather`, following the Shadows entries. The 15 running keys stay in `running()`.
  - In the tracker, set `Layer today` for the two keys to `gated` (the inventory test `tests/test_vklayer_parity_inventory.py` compares this column with the panel filter). Keep status `Pending`.
  - Write the two keyless rows' Notes from the Overrides section, naming `x64-d3d11` as the reference. The "World rain streaks with mist suppression" row today says "Not built on the layer." (`docs/x64-vulkan-parity.md:398`), which is wrong: say the rain-streak blend runs on the layer, ungated, and mist suppression is gated.
  - Name `x64-d3d11` as the reference in the Notes of all 17 key rows.
  - Add a `tests/vklayer_settings_fields.cpp` case: with `Evidence{}` both keys are unavailable; with the `ScreenWeather` evidence they are available; `RainLens` is available either way.
- **Depends on:** —

### Step 2 — Shared texture identity

- **What:** Move D3D11's texture identity (mip pick, FNV-1a64, format code) into a shared header.
- **Where:**
  - New `src/core/texture_identity.h`, namespace `NorthlightTextureIdentity`.
  - `src/d3d11/d3d11_sky_emission.h:57-87` (`SkyEmission::identify` keeps its staging readback and calls the shared code).
  - New `tests/test_texture_identity.py` + `.cpp`.
- **How:** Extract the pure parts of `identify`:
  - mip choice: starting at mip `first` (D3D11 passes the view's `MostDetailedMip`, `d3d11_sky_emission.h:66`; the layer passes 0, since it hashes per image at upload, before any view exists), the first mip with `max(w,h)<=32`, else the last; reject `w` or `h > 128`;
  - FNV-1a64 (offset `14695981039346656037`, prime `1099511628211`) over the logical bytes, with B8G8R8A8/R8G8B8A8 hashed as BGRA and also as RGBA into `rgba`;
  - the D3D9-style format codes: `0x31545844` DXT1/BC1, `0x33545844` DXT3/BC2, `0x35545844` DXT5/BC3, `21` A8R8G8B8 for either 8-bit layout. BC blocks are hashed raw.

  The D3D11 readback stays in `d3d11_sky_emission.h`. The unit test pins one known catalog entry's hash from bytes the test builds, plus the mip-pick and reject rules.
- **Snippet:**
  ```cpp
  namespace NorthlightTextureIdentity {
  enum : unsigned { DXT1=0x31545844u, DXT3=0x33545844u, DXT5=0x35545844u, A8R8G8B8=21u };
  struct Identity { std::uint64_t hash=0, rgba=0; unsigned format=0, w=0, h=0; };
  int pickMip(unsigned w, unsigned h, unsigned levels, unsigned first); // -1 = reject
  Identity identify(const std::uint8_t* bytes, std::size_t size, unsigned format,
                    unsigned w, unsigned h, bool bgraOrder);       // bytes of the picked mip
  }
  ```
- **Depends on:** —

### Step 3 — Shared stock weather art and rain blend rule

- **What:** Move D3D11's stock rain/snow/mist recognition and its rain blend rewrite into a shared header.
- **Where:**
  - New `src/sky/stock_weather_art.h`, namespace `NorthlightStockWeather`. Don't use `NorthlightWeatherArt`: `src/generated/weather_texture_data.h` already owns that name.
  - `src/d3d11/d3d11_weather.h:41-65` (`stockRainArt`, `stockSnowArt`, `rainMist`) and `:184-212` (`drawNativeRain`'s rule).
  - `src/vklayer/vklayer_logic.h:156-164` (`nlvk::blendRain`).
  - New `tests/test_stock_weather_art.py` + `.cpp`.
- **How:**
  - Move the three predicates as pure functions over `(hash, format, w, h)`. `rainMist` keeps its non-hash conditions (`!backdrop`, kind Rain) as parameters. `Weather::stockRainArt`, `stockSnowArt` and `rainMist` stay in `d3d11_weather.h` as one-line wrappers over the shared functions, so `tests/d3d11_contact_gpu.cpp` `testWeather` (`:1005-1053`) compiles unchanged.
  - Express the blend rule over an API-neutral struct (factor enum `{DestColor, SrcColor, SrcAlpha, InvSrcAlpha, DestAlpha, Other}`, op `{Add, Other}`):
    - Apply only when colour is `Add`, `DestColor`/`SrcColor`.
    - Colour becomes `SrcAlpha`/`InvSrcAlpha`.
    - Alpha becomes `SrcAlpha`/`InvSrcAlpha` only when it was `Add`, `DestAlpha`/`SrcAlpha`; otherwise alpha is kept.
    - Return `false` when the rule does not apply.
  - `d3d11_weather.h` maps its `D3D11_BLEND` values onto the struct and back.
  - The layer's `nlvk::blendRain` (`src/vklayer/vklayer_logic.h:156-164`) is the same rule. Replace its body with a call to the shared rule, mapping Vulkan factors onto the struct: in the alpha slot, Vulkan `DST_COLOR`/`SRC_COLOR` map to `DestAlpha`/`SrcAlpha` and Vulkan `DST_ALPHA`/`SRC_ALPHA` map to `Other` (the layer's coupled-alpha test is `srcAlpha==DstColor&&dstAlpha==SrcColor`, so a `DST_ALPHA`/`SRC_ALPHA` alpha pair stays unchanged, as today). The shared struct has no enable flag, so the layer wrapper keeps its `!state.enable` early return. `tests/vklayer_logic.cpp:254-259` must keep passing unchanged.
  - The unit tests mirror `tests/d3d11_contact_gpu.cpp` `testWeather` (positives/negatives of the art predicates, exact blend rewrite, alpha kept when not coupled).
  - Rebase note: `upstream/codex/d3d11-parity` changes `d3d11_weather.h` by about 170 lines. Move these function bodies verbatim and leave the rest of the file untouched.
- **Snippet:**
  ```cpp
  namespace NorthlightStockWeather {
  enum class Factor { DestColor, SrcColor, SrcAlpha, InvSrcAlpha, DestAlpha, Other };
  enum class Op { Add, Other };
  struct Blend { Factor src, dst; Op op; Factor srcAlpha, dstAlpha; Op opAlpha; };
  bool stockRainArt(std::uint64_t hash, unsigned format, unsigned w, unsigned h);
  bool stockSnowArt(std::uint64_t hash, unsigned format, unsigned w, unsigned h);
  bool rainMist(std::uint64_t hash, unsigned format, unsigned w, unsigned h, bool raining, bool backdrop);
  bool rainBlend(const Blend& in, Blend& out);   // false: leave the draw's blend alone
  }
  ```
- **Depends on:** —

### Step 4 — Shared menu backdrop maths

- **What:** Move the D3D11 backdrop lighting and camera maths into a shared header.
- **Where:**
  - New `src/world/menu_backdrop.h`, namespace `NorthlightMenuBackdrop`.
  - `src/d3d11/d3d11_menu_scene.h:25-45` (`MenuFrame::lighting`, `projection`).
  - New `tests/test_menu_backdrop.py` + `.cpp` (`vklayer` suite, listed in `tests/discovery.txt`).
- **How:**
  - `lighting(const float (&native)[31][4], Light&)` keeps D3D11's proof:
    - `native[10][3]==native[11][0]` and `native[11][3]==native[12][0]` (±.001);
    - `|dir|` in (0.98, 1.02);
    - direct in [0,1], ambient in [0,4].

    It returns the local direction `(-x, z, -y)/|dir|`, direct and ambient.
  - `viewRows()` returns D3D11's fixed view `{1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1}`.
  - `MenuFrame` keeps its D3D11 fields and calls these functions.
  - Tests: the proof's accept and reject cases, and the local-direction swizzle.
  - Rebase note: `upstream/codex/d3d11-parity` also edits `d3d11_menu_scene.h`. Move the two bodies verbatim.
  - Backdrop identity stays in the existing shared generated `src/generated/d3d11_menu_weather_catalog.h` (`NorthlightMenu::backdropMatch`). Don't rename it: `scripts/build_d3d11_menu_weather.py` generates it. Climate stays in `src/sky/menu_weather.h:7` (`backdropWeather`).
- **Depends on:** —

### Step 5 — Layer: tag uploaded weather and backdrop textures

- **What:** Identify uploaded images on the layer with the shared identity, and track which tagged images a draw samples.
- **Where:**
  - `src/vklayer/vk_layer_northlight.cpp` (the `CmdCopyBufferToImage` hook, `:3888-3894`; the `vkCreateImage` hook, `:1174-1184`; the `UpdateDescriptorSets` hook).
  - New `src/vklayer/weather_textures.inl`, included next to `blob_shadow.inl`.
  - Per-device state in `src/vklayer/lens_weather_state.h`.
- **How:**
  - Follow the blob decal upload reader (`src/vklayer/blob_shadow.inl:49-70`) and its descriptor tracking (`:77-98`, the `dev->views` map).
  - At image creation, note `w`, `h`, `levels` and the VkFormat → code mapping:
    - `BC1_*` → DXT1, `BC2_*` → DXT3, `BC3_*` → DXT5;
    - `B8G8R8A8_*` → 21 with BGRA order;
    - `R8G8B8A8_*` → 21 with RGBA order (hash it as BGRA, as Step 2 says).

    Other formats are untagged.
  - On a copy into the picked mip (`pickMip`), hash the staged bytes with `identify` and store the tag:
    - `MistCandidate` (A8R8G8B8, `h==4w`, `w` 8/16/32);
    - `Backdrop` with scene and `Mood` (`backdropMatch(...).kind!=Texture::Other`).

    No stock rain or snow tag: the layer finds rain draws by vertex-shader name, and no later step reads one. The step-3 art predicates stay in the shared header for D3D11.
  - Map image views to images through the existing view map. A draw's tagged images come from two routes, as the blob filter found for stock textures (`blob_shadow.inl:6`, "reached by a bindless index (set 2 binding 0 slot, held in the draw's per-draw record at +128)"):
    - the sets it binds, except the bindless array set 2, plus push descriptors and update templates (`blobInlineDecal`, `:255-272`; tracking `:116-135`);
    - the bindless slots named by its per-draw record (set 3 binding 0, `firstInstance*160+128`, two 16-bit slots per component) looked up in set 2 (`blobRecordDecal`, `:286-307`).

    Generalise those two helpers to take a tag predicate rather than copying them. Never treat "binds set 2" as sampling a tagged image: set 2 holds every bindless texture, so that would match most world draws. Set 0 is shared too: blob found that "matching on 'set holds the decal' alone hid every object" (`blob-shadow-filter.KNOWN-LIMITS.md:8`), so blob also requires a modulate-blend pipeline. Likewise a bound-set hit counts for the mist only on a pipeline with D3D9's mist shape, an alpha blend `SrcAlpha`/`InvSrcAlpha` (`src/sky/weather_detect.h:17-21`); a bound-set hit on another pipeline is only logged. D3D11 checks only the draw's pixel-shader slot 0 (`d3d11_addon.cpp:1983`); the per-draw record is the layer's nearest equivalent.
  - Tag only when `familyOn(ScreenWeather)` is true, so players pay nothing before acceptance. Don't check `Weather` or `Effects` here; steps 6–9 check them at draw time, so turning `Weather` on mid-session still finds images uploaded earlier.
  - A missing or unreadable upload leaves the image untagged; that is the requirement-5 skip.
  - On the first glue frame (`WorldRead::Scene`) where no sampled image matches the catalog, log the identities (hash, format, size) of up to 8 sampled images once under `MENUBACKDROP`. Step 8 relies on this if the Vulkan client's uploads hash differently from D3D11's.
- **Depends on:** 2, 3, 4

### Step 6 — Layer: D3D11's rain-streak blend

- **What:** Keep the layer's running rain-streak blend and make it reportable. The layer already draws the game's rain streaks with D3D11's source-alpha blend: the `CreateGraphicsPipelines` hook rewrites the blend of `rain` vertex-shader pipelines in place when `worldRainBlendEnabled()` holds (`src/vklayer/vk_layer_northlight.cpp:965-985`, `:1313-1316`). It stays running and ungated until acceptance (requirement 4a); step 3 moves its rule onto the shared header.
- **Where:** `src/vklayer/vk_layer_northlight.cpp` (`:965-988`).
- **How:**
  - No new pass, twin pipeline or draw-time swap.
  - The rewrite has no log of its own today (only the generic `PIPELINE` line, `:1034-1035`). Log `RAINBLEND` once with the original and new factors, like D3D11's `"native rain streaks"` line (`d3d11_addon.cpp:2044`).
  - Rain counting for the lens tracker (`:1607-1619`, `:1806-1808`) is unchanged.
- **Depends on:** 3

### Step 7 — Layer: hide the rain mist

- **What:** Skip the game's mist draws while it rains, as D3D11 does.
- **Where:** `src/vklayer/vk_layer_northlight.cpp` draw gate (`:3750-3780`); `src/vklayer/weather_textures.inl`.
- **How:**
  - Follow blob's `Action::Skip` (`blob_shadow.inl:330-338`, honoured at `:3757,3777`).
  - Skip a draw when all of these hold:
    - the gate is on (`familyOn(ScreenWeather)`, `Weather`, `Effects`);
    - it is raining, by a weather state taken every world frame whatever the fog keys: the verified `readWorldWeather` sample, falling back to the native draw counts, as `lensWeather` (`src/vklayer/lens_weather.inl:5-16`) does. D3D11's tracker likewise takes the memory sample (`observeScene`). Don't use `outdoorWeather()`: it is updated only when a fog-type consumer runs (`trackedWeather`, `vk_layer_northlight.cpp:3103-3104`), reads draw counts only, and is empty outside outdoor-fog frames, so with `WorldFog=0` the mist would never be hidden;
    - the frame is not a backdrop frame;
    - the draw targets the world colour and depth;
    - the draw samples an image tagged `MistCandidate` (through either of step 5's routes) with `NorthlightStockWeather::rainMist(...)` true.

    This mirrors D3D11's `beforeDraw` conditions (`d3d11_addon.cpp:1955-1972`).
  - Log `MISTSKIP` once per weather change.
- **Depends on:** 3, 5

### Step 8 — Layer: recognise the menu backdrop

- **What:** Detect a character/menu backdrop frame and its scene, camera and lighting.
- **Where:**
  - New `src/vklayer/menu_backdrop.inl`; `src/vklayer/vk_layer_northlight.cpp` (frame start/readWorld `:1558-1585`, draw hooks).
  - Per-device state next to `LensWeatherState`.
- **How:** Mirror D3D11's proof path (`d3d11_addon.cpp:1812-1876`, `finishBackdrop` `:1612-1627`).
  - First confirm on the real client that the layer's world-pass hook (`vk_layer_northlight.cpp:3352-3377`) and `readWorld` run on glue frames; steps 8–9 rely on it. If they don't, stop and report before adding another frame path.
  - A frame is a backdrop candidate when `readWorld` reports `WorldRead::Scene` (no world camera; `frame_state.h:43,62`).
  - It is proven as D3D11 proves it (`d3d11_addon.cpp:1835`, the `frame.lensChecked` block, then the texture block that compares targets with `frame.backdropModel`), in two parts:
    - the first full-viewport (viewport `0,0,W,H`, depth `0..1`) model or actor draw on the glue frame gives the camera and the backdrop's colour and depth targets; an actor draw gives the lighting;
    - a draw that samples an image tagged `Backdrop` gives the scene key, and counts only when its colour and depth targets are that model draw's targets. The textured draw carries no perspective projection, so never read the camera from it.
  - Key `"Menu:"+scene`, `Mood` from the catalog, climate `NorthlightMenu::backdropWeather(key)`.
  - Camera: read the model draw's projection row with the layer's existing uniform reader (`vk_layer_northlight.cpp:1436-1448`: set-3 binding 0 per-instance record, binding 1 rows, through `bufferBytes`), then `nlvk::projectionAt` (`vklayer_logic.h:32`). Combine it with `NorthlightMenuBackdrop::viewRows()`.
  - Lighting: D3D11 passes the actor draw's vertex constants `c0..c30` (`model.lighting(rows.c)`, `d3d11_addon.cpp:1852-1861`), and the proof reads `c10..c12`. On the Vulkan client vertex register `cN` is block row `17+N` (`src/vklayer/equipment_fog.h:12`, "ReadVertexReg(c) reads shadowBase + 17 + c"; `ProjectionRow=19` is `c2`). So read block rows 17–47 (vertex `c0..c30`; the proof uses rows 27–29) the same way and pass them to `NorthlightMenuBackdrop::lighting`.
  - Without a proven projection or lighting, the frame is not a backdrop (requirement 5 skip; log the reason once in `MENUBACKDROP`).
  - Gate everything on `familyOn(ScreenWeather)` and `Weather`.
  - When a backdrop scene starts or changes, reset the lens, sand and motion state, as D3D11's `setBackdrop`/`setBackdropScene` do (`d3d11_weather.h:74-88`).
  - If the dwarf backdrop (`--menu-backdrop dwarf`) never matches on the Vulkan client, step 5's identity log shows the hashes the client actually uploads. In that case stop the run and report those hashes and the closest catalog entries. Don't extend or regenerate the catalog: that changes D3D11's data and is the user's call.
  - Keep the edits in `vk_layer_northlight.cpp` to an include and hook calls (rebase with `upstream/codex/vulkan-stock-hdr-lab`).
- **Depends on:** 4, 5

### Step 9 — Layer: menu precipitation and the backdrop snow lens

- **What:** Draw D3D9's precipitation entries on a proven backdrop, sized by `RainDropSize`/`SnowFlakeSize`, then the snow lens.
- **Where:**
  - `scripts/build_vulkan_layer.py` (`inline_hlsl_includes` + `rebind_source` with a precipitation sampler table, then `compile_hlsl_fragment`, for four new outputs `menu_rain_quality`, `menu_snow_quality`, `menu_rain_performance`, `menu_snow_performance`).
  - New `src/vklayer/menu_weather.inl` and `src/vklayer/menu_geometry.inl`; `src/vklayer/shared_quality.h` (new fields).
  - `src/vklayer/lens_weather.inl`; `src/vklayer/vk_layer_northlight.cpp` (lens point `:3232-3235`).
- **How:**
  - Map `q.rainDropSize*.01f` and `q.snowFlakeSize*.01f` into new `AoSettings` fields in `applySharedQuality`, only when the gate and `Weather` are on.
  - Pick the variant once from `q.preset==NorthlightQuality::Preset::Performance` (D3D11 `d3d11_addon.cpp:410`).
  - Fill the registers as D3D11's `drawPrecipitation` does (`d3d11_weather.h:242-264`), against `surface_effects.hlsl:2-16`:

    | Register | Value |
    | --- | --- |
    | `c0` | viewport/inverse size, near, far |
    | `c1` | projection scale and time |
    | `c2` | depth range |
    | `c3` | `blend*(.35+.65*intensity)`, snow flag, `particleSize-1` |
    | `c4-c7` | inverse view |
    | `c8` | ambient |
    | `c9` | direct |
    | `c12` | `RoofMap`, `.w=0` (no roof map on menus) |

  - Samplers:
    - `s3` FinalDepth: a depth copy of the backdrop target. The pre-AO scene copy (`vk_layer_northlight.cpp:3134`) has no world-camera gate, but it runs only when AO or bloom is on and `hostWorld` succeeds (`:2957`). So step 9 makes its own depth copy, with the same host helper the AO path uses for depth, whenever a backdrop is proven. If `hostWorld` fails on backdrop frames, skip precipitation, log the reason once under `MENUWEATHER`, and report it. Don't add a second target-recognition path.
    - `s2` SnowMaterial: an image uploaded from `NorthlightWeatherArt` (`src/generated/weather_texture_data.h`), as D3D11's `loadArt` does (`d3d11_weather.h:131-149`). The layer's existing `WeatherArt` storage buffer at binding 17 (`effect_host.inl:232-261`) feeds only the GLSL lens and stays.
    - `s5` WeatherRoof: a 1×1 neutral image.
    - These three are all the precipitation entries read (`surface_effects.hlsl`, `precipitation()` and the helpers it calls); `FrostMaterial` and `WeatherNoise` stay parked.
  - Blend: premultiplied alpha, `ONE`/`ONE_MINUS_SRC_ALPHA` with D3D11's colour write mask, as D3D11's `premultiplied` state (`d3d11_weather.h:123-124`, used at `:259`). The host's existing blends (`hostBlendAlpha`, `hostBlendScaleDestination`, `vklayer_device_state.inl:190-197`) are not it, so add this one beside them.
  - Draw only on a proven backdrop that D3D11's `backdropExposed` (`d3d11_weather.h:234-240`) would accept: climate kind Rain or Snow with `blend>0`, backdrop geometry present, and the shared shelter query `NorthlightWeatherShelter::Worker::sample(geometry, eye, map, now)` (`src/sky/weather_shelter.h:19-31`) reporting the camera exposed. D3D9 gates the same way (`src/proxy/renderer.cpp:1571-1573`, `exposed=(cameraWanted||menuWeather)&&world->supplementalWeatherOutdoors()`, else `skip("camera-sheltered")`).
  - Backdrop geometry, as D3D11 builds it (`ActorGeometry`, `src/d3d11/d3d11_actor_geometry.h`; fed at `d3d11_addon.cpp:2087-2093`, read through `sceneFor(proof.key)` at `:1633` once the proof is lit): on a proven backdrop frame, capture the actor-vertex-shader draws that are single-instance triangle lists with a vertex count divisible by 3 (`ActorGeometry::capture`, `:122`), and build a `NorthlightGI::BVH` off the render thread (`src/gi/world_gi.h:276`, `build(WorldScene&&, error, fast)`), keyed by the backdrop key, as `probe_gi.inl:85-92` already builds one from captured actors on its solver thread. The frame must match D3D11's: stock Model2 supplies view-space vertices (`d3d11_menu_scene.h:41`), and D3D11 un-projects them with the backdrop's inverse view (`d3d11_actor_geometry.h:138`); the shelter query's eye and the BVH must use that same frame. The closest existing code is the Lights evidence probe in `src/vklayer/light_probe.inl`: it records bound sets, vertex buffers and the index buffer per command buffer (`sets`, `vertex`, `indices`, `:48-62`) and each pipeline's position offset, stride and binding from `pVertexInputState` (`pipeline`, `:72-92`). It is not a player path: it runs only under `NORTHLIGHT_VKLAYER_EVIDENCE=Lights` (`on()`, `:25`, the evidence switch, not `familyOn`), keeps only Wmo/Model/particle pipelines, and stores vertex-input data only at pipeline creation. So, reusing its pure parts (move them to a shared helper both include) rather than copying them, `src/vklayer/menu_geometry.inl`:
    - at pipeline creation, whenever `familyOn(ScreenWeather)` holds, records the position attribute's format, offset, stride and binding for every pipeline (glue pipelines are created before any backdrop is proven, so this cannot wait for the proof);
    - records bound vertex and index buffers per command buffer under the same gate;
    - on a proven backdrop frame only, captures the actor draws: those `skinnedActor` (`vk_layer_northlight.cpp:2232`) classifies as actors, the layer's equivalent of D3D11's `Shader::Actor` (`DrawClass` has no actor class), reading positions through `bufferBytes` and the per-draw instance rows. D3D11's stream output captures skinned poses; this route places each mesh by its instance transform only, so skinned meshes stay in bind pose. Record that difference in the DECISIONS file and the tracker's backdrop-composite note. Move any pure part of `ActorGeometry::build` (`d3d11_actor_geometry.h:28-59`) that the layer needs into a shared header first, with D3D11 calling it. Eye: the inverse of `NorthlightMenuBackdrop::viewRows()` combined with the proven camera.
  - `bufferBytes` returns null for memory that is not host-mapped, so a buffer the client keeps device-local cannot be read this way.
  - Stop rule: on the real client, if the backdrop's vertex or index buffers are not host-visible, or its per-draw rows cannot be read, stop and report which (with the `MENUWEATHER` log), as step 8 does for an unmatched catalog. Don't add a GPU copy or transform-feedback path without the user's decision.
  - Without a BVH for the current key the backdrop counts as sheltered and draws no precipitation, as D3D11 does when `!geometry`; log the reason once under `MENUWEATHER`.
  - Afterwards run the existing lens path for the climate with heat 0 (D3D11 `renderBackdrop`/`drawLens`, `:266-282`), before the HUD.
  - Log `MENUWEATHER` once per scene with the scene, kind, variant and particle size.
- **Depends on:** 1, 8

### Step 10 — Tests, tools and docs for the family

- **What:** Cover the new passes in the `vklayer` GPU suite, and make the benchmark, launcher and docs know the family.
- **Where:**
  - `tests/vklayer_gpu.cpp`, `tests/test_vklayer_gpu.py` (`KWARG_FAMILIES` `:92-147`, weather cases `~:1367-1464`).
  - `scripts/benchmark_gameplay.py` (`--menu-weather`/`--menu-backdrop` `:1107-1109,1764,1851-1856`, effects checks).
  - `tests/test_gameplay_benchmark.py`.
  - `docs/x64-vulkan-layer.md`, `docs/x64-vulkan-parity.md`.
- **How:** GPU fixture cases, using fixture-only `NORTHLIGHT_TEST_*` knobs under the GPU-fixture macro, as slices 1–3 did:
  - **Rain blend:** a pipeline whose vertex shader is classified `rain` and whose blend is `DestColor/SrcColor` draws with the source-alpha result, with `NORTHLIGHT_VKLAYER_EVIDENCE` unset (it is a running feature). No layer fixture covers it today.
  - **Mist skip:** a synthetic 8×32 B8G8R8A8 upload, following the blob upload fixture `tests/vklayer_blob_gpu.inl:11-90`. The repo has no stock mist art to rebuild the catalogued hash from, so a fixture-only `NORTHLIGHT_TEST_MIST_HASH=<hex>` makes the layer also accept the synthetic image's hash in its `rainMist` check. The exact stock hashes stay covered by step 3's unit tests. The draw is skipped only with rain active, also with `WorldFog=0`. An opaque draw that binds the same set is not skipped.
  - **Menu precipitation:** a fixture-only `NORTHLIGHT_TEST_MENU_BACKDROP=<scene>` forces a proven, exposed backdrop with a fixed projection and lighting. Every catalogued climate is Snow or none (`src/sky/menu_weather.h:7-14`) and the shader reads only `particleSize[snow]` (`d3d11_weather.h:251`), so a fixture-only `NORTHLIGHT_TEST_MENU_CLIMATE=rain|snow` overrides the climate. Check that `RainDropSize=300` changes the pixels compared with `100` under the rain climate, that `SnowFlakeSize=300` does so under the snow climate, and that the snow climate selects the snow entry.
  - **Backdrop recognition:** the menu-precipitation case forces the proof, so recognition needs its own case. A glue frame (no world camera) with a full-viewport draw that samples a synthetic upload, accepted as a backdrop through a fixture-only `NORTHLIGHT_TEST_BACKDROP_HASH=<hex>` (as the mist case does), and fixed projection and lighting rows in the per-draw block. Check that it is proven (precipitation drawn) and that a draw that is not full-viewport, or rows that fail the lighting proof, leave it unproven (no change).
  - **Backdrop snow lens:** on a proven glue frame with the snow climate, the snow lens runs (pixels change against `SnowLens=0`).

  Benchmark and docs:
  - Benchmark: allow `--menu-backdrop` for `x64-vklayer` and `x64-dxvk` as well as `x64-d3d11`, and `--menu-weather` for `x64-vklayer` and `x64-d3d11` (only the argparse checks at `scripts/benchmark_gameplay.py:1851-1856` tie them to D3D11; the fixture side, `--menu-race` at `:1107-1110,1138-1139`, is case-independent). The `x64-dxvk` menu run is for FPS only. Rebase note: `upstream/codex/d3d11-parity` also edits this file, so keep the edits to the argparse checks, the menu phase and the vklayer log expectations. Leave `GAME_SCREENSHOT_CASES` (`:66`) as it is: `--capture-frame` defaults on for `x64-d3d11`, so adding it there would switch every D3D11 run to in-game TGA screenshots on top of D3D11's own frame capture (`NORTHLIGHT_D3D11_FRAME_CAPTURE`). With `--evidence-family ScreenWeather` expect `MENUBACKDROP`/`MENUWEATHER` on menu runs and `RAINBLEND` on `--weather rain` runs.
  - Menu measurement: the benchmark leaves the menu 12 s after `CHAR_LIST` (`benchmark_gameplay.py:1313-1314,1351`) and takes its FPS window and screenshot in-world (`:1420-1425`), so no menu FPS or menu image exists today. With `--menu-backdrop` or `--menu-weather`, add a menu-phase FPS window and a menu image taken on the backdrop before entering the world, reported separately from the in-world numbers. Step 11's menu runs use them.
    - For `x64-vklayer` and `x64-dxvk` the menu image is an in-game TGA. `game_screenshot` demands exactly one fresh TGA (`:456-458`, "Expected one fresh in-game screenshot"), so move the menu TGA into its own folder before the in-world capture.
    - For `x64-d3d11` the menu image comes from D3D11's own frame capture, taken during the menu phase; its in-world capture path stays unchanged.
    - Cover the menu flags (argparse checks per case, the menu-phase report fields, and the menu TGA moved aside) in `tests/test_gameplay_benchmark.py`.
  - Docs: describe the D3D11-shared parts, the gate and the kept lens GLSL in the layer guide and tracker.
- **Depends on:** 1, 5, 6, 7, 8, 9

### Step 11 — Evidence, review and acceptance

- **What:** Record receipts, get the user's verdict, flip the family.
- **Where:** `.local/vulkan-parity/`; `docs/x64-vulkan-parity.md` (Receipts, Accepted families, row statuses); `src/vklayer/vklayer_logic.h:212`; `docs/changelog.md`.
- **How:**
  - Before the matched runs, confirm from `x64-d3d11` logs that D3D11 draws the snow frost and applies wind and camera motion on x64; for any it doesn't, stop and ask the user for that key's reference.
  - Also check whether x64 D3D9 hides the mist: D3D9's mist skip has no x86 guard (it arms on the x64 weather read and `Weather`, `src/proxy/renderer.cpp:4666`, `weatherDetect.mistArmed=...`), but finds mist by shape only (A8R8G8B8, `w` 32/64/128, `h==4w`, `src/sky/weather_detect.h:51-52`), and the x64 stock mist art is 8–32 wide. Run `x64-dxvk --weather rain` and read the `WEATHER kind=` log line's `mistArmed`/`mistSkips`. If mist skips fire, stop and ask the user which reference mist hiding is judged against, and record the answer in Overrides.
  - **In-game A/B** with `NORTHLIGHT_VKLAYER_EVIDENCE=ScreenWeather` vs unset, same pose. Force weather with the fixture's `.photo weather rain|snow|sand 80` (`scripts/northrend_fixture_server.py:352,591-597`) or the benchmark's `--weather`.
  - **Matched runs**, 3 each at 2560×1440 and the Quality preset:
    - `x64-d3d11` vs `x64-vklayer` on `ratchet --weather rain` (rain lens, rivulets, streaks, mist), `--weather snow` (snow lens, frost) and `--weather sand` (sand lens), wind and camera motion in all three;
    - `x64-d3d11` vs `x64-vklayer` with `--menu-weather` (dwarf backdrop: precipitation, snow lens), judged on step 10's menu-phase screenshots.
  - **FPS:** for every matched run, with `x64-dxvk` runs for FPS only (3 per `ratchet` weather, and `x64-dxvk --menu-backdrop dwarf`, 3 runs, compared on step 10's menu-phase FPS window), the median `x64-vklayer` FPS must be ≥98% of the `x64-dxvk` median (requirement 11).
  - Present the side-by-sides. If the lens is judged different, run step 12, then repeat the lens comparison before sign-off.
  - **After sign-off:**
    - set the `familyAccepted` entry for `Family::ScreenWeather` to `true`, located by the enumerator, not by position (other slices may add or split families before this one merges);
    - change the rain-streak blend's condition (`worldRainBlendEnabled()`, `vk_layer_northlight.cpp:1333-1336`) to `markerMode==3&&aoSettings.weather`, adding the `AoSettings::weather` field as Gating says, with a unit case beside the existing `applySharedQuality` tests: `Weather=1` with Contact AO, haze and `RainLens` off gives `weather` true; `Effects=0` or `Weather=0` gives false;
    - set `Layer today` of `RainDropSize`/`SnowFlakeSize` back to `running` and drop the gated wording from their Notes, as the shadows flip did (`shadows.PLAN.md:179`); the inventory test compares that column with the panel filter (`tests/vklayer_parity_inventory.cpp:27,191-192`);
    - list the family under Accepted families;
    - widen the "Status and acceptance" sentence on Matched as the Meaning-of-Matched Override says, and name the reference case in each receipt's Settings cell;
    - set statuses: the 15 running keys `Matched`, `RainDropSize`/`SnowFlakeSize` `Matched` (reference `x64-d3d11`; `RainDropSize`'s note says it changes nothing on any stock backdrop, the reference included, because every catalogued climate is snow, and that the GPU fixture covers it), "World rain streaks with mist suppression" `Matched`, "Character/menu backdrop composite" `Approximated` with the backdrop-composite Override's note;
    - add Receipts rows;
    - move tests that expect the family off (`tests/vklayer_settings_fields.cpp`, `tests/vklayer_logic.cpp`, `tests/vklayer_parity_inventory.cpp`, as the shadows flip did);
    - add a changelog entry.
- **Depends on:** 10

### Step 12 — Lens fallback (only if the matched run shows a lens difference)

- **What:** Replace the layer's lens GLSL with D3D9's compiled entries, if needed.
- **Where:** `scripts/build_vulkan_layer.py`; `src/vklayer/lens_weather.inl`; `src/vklayer/lens_rain.frag`, `lens_grit.frag`, `lens_deposit.frag`, `lens_material.glsl`.
- **How:**
  - Run this step only when step 11's `x64-d3d11` lens comparisons are judged not equivalent. Otherwise record "not needed" in the DECISIONS file and skip it.
  - If needed:
    - Compile `FrostVignette` and `SandLens` (verified to compile) and `RainLens`/`SnowLens` with `compile_hlsl_fragment`.
    - `WeatherLensParticle` takes extra varyings (`TEXCOORD1-3`), so it needs a wrapper with matching vertex outputs.
    - Run them as a second path behind `familyOn(ScreenWeather)`.
    - Re-run the comparison.
    - After sign-off, delete the GLSL files and any helper they alone used (search for each name first), and remove the Override.
- **Depends on:** 11

## 3a. Status and findings (15 December 2026)

Detail for each deviation is in `vulkan-layer-d3d9-parity.screen-weather.DECISIONS.md`.

**Status**
- Steps 1–7 are implemented and validated (`vklayer`, `architecture`, `source` suites; `gpu` suite shows only baseline failures). The D3D11 edits of steps 2–4 are uncompiled: the ReShade SDK is not installed here, so `testWeather` could not be run.
- Step 8 is coded and fixture-tested, but inert on the real client (see below). Steps 9–12 are not started. Step 10 is partly done (rain-blend, mist-skip and backdrop-recognition fixture cases only).
- AC-11 to AC-13 and AC-15 stay pending (manual or after sign-off).

**Findings that change the plan**
- **Step 8 stop rule reached.** On the real client (`x64-vklayer --menu-backdrop dwarf`, 4 runs) every glue pass is inline and returns early in `passEnded`, so the world-pass hook and `readWorld` never run on glue frames. At draw time the proof inputs do exist: Model draws gave a projection and lighting in 1340 and 1339 of the first 4000 draws, and 2479 full-viewport draws sampled a `Backdrop`-tagged image, so the catalogue hashes match the Vulkan client. Only the frame-end verdict (`menuBackdropFrame`, called from `updateFrameState`) never runs. It needs a per-glue-frame hook, for example from present. **Decision needed from the user** before step 9, which depends on a proven backdrop.
- **Viewport origin.** The client's viewports have a 0.4921875 origin offset, so the full-viewport test allows half a pixel.
- **Dynamic world render scale** (`docs/investigations/wowclient64-pdb-20261215.md`, section 3). The client may draw the world smaller than the window. Not yet checked in the layer. Check before relying on "target size = window size" in step 8's full-viewport test (probably moot on glue frames), step 9's backdrop depth copy and precipitation sizing, and step 7's world-target test.
- **Projection is not at `+19` for every draw** (PDB doc, 4.3; consistent with 1340 of 4000 above). Step 8 reads the camera per draw and is best-effort. A fixed-RVA read of `CWorldScene::projMatrix` (0x01FF0770) or `CGxDevice::m_projection` is an alternative; unchecked on glue frames. Players lack the PDB, so any RVA use is dev-time verification recorded in `northlight-client-builds.json`.
- **Indirect draws** (PDB doc, 4.5: terrain and WMOs may use GPU-culled indirect draws). Step 7's mist skip handles only direct draws. Whether mist is direct needs the `Weather::Render` (0x008C3E10) / `RenderWeather` disassembly.
- **Confirmed by the PDB:** the weather offsets, `PerDrawData` (160 bytes, `texIndices` at +128, matching the bindless route of steps 5 and 7), and that inert draws are `colourMask==0` with no depth write.
- **Deviations already taken:** `AoSettings::weather` added in step 7 rather than step 11; the "not a backdrop frame" condition of step 7 now stops on a proven backdrop; the layer has no actor class, so step 8's lighting proof picks the draw itself; the `MENUBACKDROP` identity log is implemented in step 8.
- **Benchmark runs:** `--desktop private` fails with "Failed to find a suitable display device", so real-client runs used `--desktop interactive`. `D:\nl-bench-scratch` holds leftover test clients and needs manual cleanup.

## 4. Acceptance criteria

- [ ] AC-1: No new backend module. Code changes are in `src/vklayer/` and shared modules (`src/core`, `src/sky`, `src/world`, with call-site swaps in `src/d3d11`), plus tools, tests and docs. The package from `python scripts/package_vulkan_layer.py` still contains `version.dll` and `northlight/VkLayer_northlight.dll|.json` and loads through the stub. → steps 2–10
- [ ] AC-2: All 17 Screen weather key rows and both Screen weather keyless rows name their family and a status of Matched, Approximated or Dropped (signed off). `tests/test_vklayer_parity_inventory.py` passes. → steps 1, 11
- [ ] AC-3: Every Approximated row in this family has a written reason, and nothing is Dropped. → step 11
- [ ] AC-4: Changing any of the 17 keys in `northlight-quality.ini` or the panel changes the layer's output as on the reference, `x64-d3d11`,, with the D3D9 range and default. → steps 1, 9, 11
- [ ] AC-5: Until acceptance, mist hiding, menu recognition, menu precipitation, the backdrop snow lens and the two size keys do nothing for players in any preset. `NORTHLIGHT_VKLAYER_EVIDENCE=ScreenWeather` or `=1` turns them on. Lens, frost, sand and the rain-streak blend keep running as today. → steps 1, 5–9
- [ ] AC-6: With `Effects=0`, none of the family's features run. With `Weather=0`, none run except, before acceptance, the rain-streak blend; before acceptance the rain-streak blend keeps its current condition, after it the blend's condition is `Weather` (with `Effects`) alone, as on D3D9 and D3D11. → steps 7–9, 11
- [ ] AC-7: A missing or unreadable upload, an unproven backdrop (no projection or lighting), no backdrop geometry, or an unknown backdrop texture: the client renders, the affected part is skipped, and a reason is logged. → steps 5, 8
- [ ] AC-8: No layer file copies logic or shader source from another backend or a shared module (except the recorded lens Override). Texture identity, stock art predicates, the rain blend rule and backdrop maths live in shared headers that D3D11 also calls. Menu precipitation is `shaders/surface_effects.hlsl` compiled for the layer. → steps 2–4, 9
- [ ] AC-9: D3D11 behaviour is unchanged: `tests/d3d11_contact_gpu.cpp` `testWeather` passes, and `--suite gpu --strict` shows no failure beyond the baseline recorded before step 2. → steps 2–4
- [ ] AC-10: GPU fixture cases cover the rain blend, mist skip, backdrop recognition, menu precipitation (including `RainDropSize` and `SnowFlakeSize` changing pixels) and the backdrop snow lens, and pass in `--suite vklayer --strict`. → step 10
- [ ] AC-11 (manual — leave unticked, report as pending): In-game A/B, family on vs off at the same pose, shows the intended change and no change outside it. → step 11
- [ ] AC-12 (manual — leave unticked, report as pending): Matched runs judged visually equivalent by the user and recorded in Receipts: `x64-d3d11` for the lens, frost, sand, rain streaks and mist on `ratchet` and for the dwarf menu backdrop. → step 11
- [ ] AC-13 (manual — leave unticked, report as pending): For each matched run (the `ratchet` weather runs and the dwarf menu backdrop), the median `x64-vklayer` FPS of 3 runs is ≥98% of the `x64-dxvk` median. → step 11
- [ ] AC-14: Each receipt records client SHA-256, layer DLL hash, shader manifest hash, GPU/driver, scene, resolution and settings. → step 11
- [ ] AC-15: `familyAccepted[ScreenWeather]` is `true` and the family is listed under Accepted families, only after the user's sign-off. → step 11
- [ ] AC-16: `python scripts/run_tests.py --suite vklayer --strict`, `--suite source --strict` and `--suite architecture --strict` pass after every step. → steps 1–12
- [ ] AC-17: `docs/x64-vulkan-layer.md` and `docs/x64-vulkan-parity.md` describe the shared D3D11 route, the `x64-d3d11` reference for the menu and rain-streak parts, the kept lens GLSL, the backdrop-composite gaps for other families, and no rain mask. There is a changelog entry. → steps 10, 11

## 5. Decisions log

When a settled decision deviates from or extends this plan, append one line (the decision and its why) to `vulkan-layer-d3d9-parity.screen-weather.DECISIONS.md` beside this plan, the moment it's settled.
