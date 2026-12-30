# HDR pipeline

This guide covers the Windows D3D9 proxies. For D3D11 and Vulkan, see [HDR by renderer](../../docs/effect-parity.md#colour-display-and-menus).

Use windowed or borderless presentation and enable HDR for the current display in Windows. The x86 proxy uses DXVK 2 or 3 with `CommandStream=1`. The x64 proxy presents directly with DXVK or system Direct3D 9. Northlight follows the display and switches SDR/scRGB output live. If the device lacks a required feature or an HDR allocation fails, Northlight selects SDR. Open **Display & engine** and check **Active color space** for the reason.

For the native x64 path, set `Backend=native` and `ExperimentalHDR=1` in
`northlight-renderer.ini`, clear any `BackendPath` override, and restart the
client. Use 1× MSAA. The proxy keeps the classic D3D9 interface so the client's
managed textures and buffers still work. Windows D3D9On12 shares the finished
FP16 texture with D3D12 for a GPU copy to the DXGI scRGB swapchain. When the
D3D9On12 factory is unavailable, the classic driver can present through a
synchronous readback and a D3D11/DXGI scRGB swapchain. The 1× scene-depth path binds an INTZ texture
and samples it into an R32F snapshot. The native HDR path can still present
when sampleable depth is unavailable.

On x64, system Direct3D 9 also uses its single-sample INTZ path in SDR on
devices that expose INTZ without RESZ. Start with **Enable HDR** off for
sRGB / Rec.709 output. With HDR enabled at startup, Direct3D9On12 can
transfer the output on the GPU. Enabling HDR from a running system D3D9
SDR session can use the native readback path until the next launch.

After HDR has been active on system D3D9, SDR frames can continue through the DXGI output window in 8-bit Rec.709. Color changes retire the outgoing D3D9On12 transfers before releasing their textures.

On the first launch of this pipeline, one atomic migration resets all earlier HDR tuning, requests HDR output, and selects Auto exposure and Auto peak. It preserves every non-HDR renderer setting. The migration marker is `HDRPipelineVersion=2`; later launches preserve the new values.

## Adjust HDR output

Press **Ctrl+Shift+F11** and open **Display & engine → HDR output**. Turn off **Enable HDR** for SDR sRGB / Rec.709 output. With HDR on, set **White point (nits)** for ordinary scene white (default 203) and **UI brightness (nits)** for interface white (default 160).

Turn on **Advanced** for the remaining controls.

- **HDR color space** selects linear Rec.709 in FP16 scRGB or Rec.2020 with PQ in a 10-bit HDR10 swapchain. Northlight converts the composed world and UI before HDR10 presentation and uses scRGB if the backend cannot present HDR10. Check **Active color space** below the controls.
- **Peak mode** defaults to **Auto**, which uses Windows calibration or display metadata and falls back to 1000 nits if the data is invalid. Choose **Manual** to use **Manual peak (nits)**. The selected peak limits both scene white and interface white.
- **Exposure mode** defaults to **Auto**, which meters world luminance before bloom and UI. Central midtones carry more weight than isolated lamps, nearly black borders and bright corners. **Exposure / compensation (EV)** offsets the automatic result. In **Manual**, the slider sets the entire adjustment.
- **Bloom strength** defaults to 1. Set it to 0 to remove the halo while preserving the light itself.
- **Emitter lighting (EV)** defaults to +1 EV, doubling the light from recognised sources such as torches and lamps. Set it to 0 for their original contribution.
- **Legacy highlight expansion (EV)** defaults to 0. Increase it by up to 2 EV to lift bright legacy SDR details. A uniform white field stays unchanged. This control cannot reconstruct clipped details or reliably distinguish a bright surface from a light source.
- **Reduce color banding** smooths gradients in sky and fog before the interface is drawn. It is on by default.

White point, UI white, Manual peak and peak mode belong to the current display's stable Windows identity (`HDR.<id>` INI section). Artistic settings remain global in `[Renderer]`. Unsaved display calibration drafts stay separate; saving the current display does not commit a hidden display's draft.

Auto exposure defaults to −2…+1 EV. With **Advanced** on, adjust **Auto exposure minimum (EV)** and **Auto exposure maximum (EV)** to change that range. **Bright adaptation T90 (s)** defaults to 0.5 seconds when reducing exposure and **Dark adaptation T90 (s)** to 2 seconds when raising it. Loading or a confirmed camera/map cut starts a fresh evaluation. Normal motion adapts smoothly. Display changes and resource recreation preserve adaptation. The authored ambient and `NightBrightness` contribute to the reference level, so night and interiors keep their darker appearance.

With HDR active, select **Show HDR calibration** where available. It generates direct scRGB signals for 80/203 nits, a test peak, a peak gradient, coloured highlights and a small/wide field comparison. The signal bypasses scene exposure, contrast, bloom and the scene peak limit. The displayed nits describe the application's signal. Measuring the panel itself requires a meter.

## Rendering contract

Legacy scene pixels are decoded once from sRGB. Northlight lighting, atmosphere, celestial sources and composition retain relative linear radiance in FP16; relative scene white is 1. Bloom reads this unclipped input. Exposure and a hue-preserving soft shoulder map the completed world to scRGB, where 1 represents 80 signal nits. Sun/moon assets are decoded before their authored emission; source gains are independent of monitor peak.

Deferred native particles with known Particle/ParticleUnlit vertex identities, a proven single-texture pixel combiner and ADD blending (ONE/ONE or SRCALPHA/ONE) retain shader RGB above 1 before exposure and bloom. RGB stays nonnegative and source alpha stays in [0,1]; authored shader saturation is preserved. This extends the existing sRGB decode, not physically calibrated emission. A separate cached transfer variant keeps UI, native sky, non-additive effects and unproven shaders on the existing bounded path. Early hazard drains and SDR rendering retain their previous behavior.

On D3D9, legacy expansion precedes Northlight additions. Material albedo is inferred from the unexpanded legacy input so expansion does not increase Northlight's lighting coefficients. On encoded FP16 inputs, expansion adds gain to the diffuse-range portion only. Interface artwork blends in the game's encoded colour space relative to UI white. The display transfer then restores linear scRGB, preserving the apparent opacity of dark translucent textures against bright backgrounds. For DISCARD swapchains, the client's 8-bit scene mirror is generated on its first logical copy/readback/partial-write request. COPY/FLIP retain the eager compatibility MRT. This mirror precedes HDR exposure, contrast and bloom. The game's logical formats, buffer count and Reset parameters stay unchanged.

HDR uses an additional FP16 swapchain and never resets the game's device merely to toggle output. Windows output state is queried separately from swapchain scRGB support. The latter can remain available while Windows HDR is off. Game-initiated Reset still recreates resources normally. HDR shaders, target sizes, samples and ownership are bounded. Diagnostics show HDR frame/output payload separately from driver allocations and residency.

## Verification

See [the agreed specification](hdr-pipeline-spec.md) and [the validation record](hdr-validation-2026-10-31.md).

Run `python tests/verify_hdr_pipeline.py --output .local/hdr-check` for the standalone build, CPU boundary checks, production composition graph and DXVK 2/3 Frame/proxy acceptance. It uses authored inputs and UI by default, requires no captured game assets, and never launches or modifies WoW. Supply explicit backend paths when the local client is not configured. Optional `--capture-prefix` imports only native scene/depth from a local capture; `--captured-ui` adds a local UI shader. The report separates GPU timestamps, CPU submission, structural draw/allocation counts and numerical output checks. Sky, expansion and stencil cases exercise the conservative fallback.

`tests/verify_hdr_lifecycle_gpu.py --cycle-hdr --proxy renderer/frd9.dll` exercises Windows HDR toggles with live resources and restores the original Windows state. Supply `--dxvk2`, `--dxvk3` and an isolated `--output` directory.

`tests/verify_hdr_integration_gpu.py` checks both Present paths, legacy buffers, captured UI shader/state restoration, graded transfer, MSAA, Reset/resize and alternating scene/UI generations. Supply the two backends, `--captured-ui` from your client, and an isolated output directory. Captured game shaders are never committed.

`tests/verify_hdr_frame_gpu.py` checks actual GPU composition, headroom, legacy expansion, adaptation timing and resource loss. Its `--benchmark` option measures post passes with GPU timestamps at 1080p/1440p/4K; it does not measure full-client FPS.

`python tests/verify_hdr_particle_gpu.py --output <isolated-output>` reads stock client particle shaders and a texture without modifying the client. It exercises the production replay callback and Color transfer with controlled sprite geometry, including eligibility, cache isolation, failed-draw state restoration, early/SDR drains, SM2/SM3, fog, MSAA and bloom. Native shader/texture data and raw results remain in the local output directory.

The 2026-11-01 particle integration passes on DXVK 2.7.1 and 3.1.1 (RTX 4090): 1,512 scalar cases, 2,304 admission/state cases, 60 native shader cases and six replay-gate cases per backend. Linear scene outputs match across backends; the maximum post-transfer difference is 0.001953125 scRGB. The controlled Mod2x scene's linear peak changes from 1.0703125 to 3.025390625 with identical alpha. Existing HDR shader binaries, including UI, remain byte-identical. Full regression also passes: CPU UI/sky boundaries, 11 composition scenarios, 2,869 Frame cases, 43 sun cases and 734 production-proxy checks per backend. The release DLL SHA-256 is `d8daabd528068be8c827f967a60a5b7a327d392d02275125a7c2bd44776f3675`.

For 64 sprites in one SM3 draw at 4K, median GPU intervals are 0.037755 to 0.039899 ms on DXVK 2 and 0.038232 to 0.038384 ms on DXVK 3; paired confidence intervals span zero. Including exposure/bloom gives 0.230560 to 0.232485 ms and 0.278366 to 0.282005 ms respectively, also within measurement variability. The transfer adds 17 D3D9 instruction slots versus the prior 24 (SM2) or 23 (SM3), with no added textures or render passes. GPU intervals can include submission stalls; these results do not measure client FPS or physical HDR display output. Evidence is retained under `.local/hdr-particle-integration-20261101`.

Publication on the current #98 branch retains byte-identical HDR test inputs. Its own fresh x86 release build and full HDR regression pass on both backends with the same 11 composition, 2,869 Frame, 43 sun and 734 proxy cases per backend. The publication DLL SHA-256 is `92982ff0f6b2dd5b5671ca2e1ba87a2fec346318243fda32b3ce7e2c3137180f`; source identity is `7abb740e97e8028bcad5b0bfe5398749bb56060d493f630dfec957329b6aa703`. Evidence is retained under `.local/hdr-particle-publication-20261101/regression`. This HDR acceptance does not recertify unrelated full-suite checks or gameplay.

Two-display movement is deferred because this workstation has one physical display. Representative in-game day/night/interior visual tuning, Alt-Tab/hotplug and full-frame performance acceptance still require a client session. Wine/Linux, macOS and exclusive fullscreen are outside this phase's verified support.
