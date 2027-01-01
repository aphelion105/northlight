# HDR composition, exposure, UI and presentation

**2026-12-29 · Review plan 24 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Unchanged.** HDR rendering remains in the regression checks. No change was made to presentation or display configuration.

**Open.** Test physical display transitions, exposure and persistent device loss.

D3D9 native and translated presentation, D3D11 scRGB, experimental stock Vulkan HDR and source-linked output. Distinguish world radiance, input transfer, exposure, bloom, UI and transport capabilities per host.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Prove ownership and failure semantics

1. [stock_hdr_world.inl:120–132](../../../src/vklayer/stock_hdr_world.inl#L120) retains the bounded pre-interface reference and a private linear scene. [stock_hdr_output.frag:14–32](../../../src/vklayer/stock_hdr_output.frag#L14) compares the presented proxy against the bounded reference with a 1/255 threshold. Test a bright sky with no UI, white glyph, black veil, two coloured translucent layers, names and cursor. Measure error against known coverage. The colour delta estimates translucent coverage. Do not use stock alpha as a universal transmission mask.
2. [stock_hdr_world.inl:199–241](../../../src/vklayer/stock_hdr_world.inl#L199) measures, adapts, blooms and grades. [stock_hdr_world.inl:255–266](../../../src/vklayer/stock_hdr_world.inl#L255) commits pending exposure on a successful or suboptimal present. Compare with the generation check in the HDR working tree. Inject failed conversion, failed submit, swapchain recreation between record and present, display change and stale generation. Require no double advance, previous-image leakage or display of unconverted content. Check scRGB and HDR10 only where supported.
3. **Immediate mode risk.** [hdr_output_native.h:246–282](../../../src/proxy/hdr_output_native.h#L246) passes the nonblocking flag to a lockable surface but can fall through to synchronous `GetRenderTargetData` and update on another device. Force a non-lockable path with queued GPU work and `D3DPRESENT_DONOTWAIT`. Compare returned status and wall time to the supported contract. If it blocks, gate on proven completion or return the appropriate busy result without presenting stale data.

4. **In-progress radiance path.** In the HDR working tree, the fused world pass in `stock_hdr_world.inl` can reuse material storage and avoid a base copy. Exercise marked and unmarked pixels with expansion zero and positive. Check two overlapping sparks under a translucent layer against the additive mask response in `shaders/hdr_additive_mask.hlsli`, `src/vklayer/stock_hdr_resolve.frag` and `shaders/world_effects_composite.hlsl`. Require one surviving excess term after attenuation and no reuse before the final reader. Recheck these working-tree paths before implementation.

## Phase 2 — Prefer GPU transport where supported

Compare the existing GPU route at [hdr_output_native.h:73–139](../../../src/proxy/hdr_output_native.h#L73) against CPU transfer for compatible configurations. Track fallback reasons, format negotiation, fence age, bytes copied, CPU scheduling and whole-frame latency. One 4K FP16 image is about 63.3 MiB before a return transfer. Avoid a new interop device solely for a small effect. Retain the compatible CPU path. Separate reset-only exposure preservation at [hdr_frame.h:176–182](../../../src/proxy/hdr_frame.h#L176) from normal frames.

## Phase 3 — Break down presentation latency

Measure order lock, image-slot fence ([hdr_wsi.inl:259–268](../../../src/vklayer/hdr_wsi.inl#L259)), cross-queue timeline dependency, conversion and driver present ([hdr_wsi.inl:322–411](../../../src/vklayer/hdr_wsi.inl#L322)). A submitted GPU wait differs from CPU blocking. Keep dependencies intact. Compare a fused grade/output pass only at matching extents, correct sample positions and identical UI reference. Keep exposure statistics and independent HDR bloom. Separate [encoded-scene metering](../../../src/vklayer/stock_hdr_world.inl#L40) for legacy expansion from linear adaptation. Equal target sizes alone do not make those statistics interchangeable. Compare D3D11 original-sample copies at [d3d11_hdr.h:103–198](../../../src/d3d11/d3d11_hdr.h#L103).

## Verification and release decision

Check SDR fallback, dark-to-day ramp, bright additive effects, UI white and a window moved between displays. Record linear pixel values, exposure settling, blocked Present p99 and GPU output time. A screenshot cannot validate physical HDR output. Require supported-display evidence before a display claim.

Start with [test_hdr_boundary](../../../tests/test_hdr_boundary.py), [test_hdr_reset](../../../tests/test_hdr_reset.py), [test_hdr_ui_patch](../../../tests/test_hdr_ui_patch.py), [test_hdr_color_lifetime](../../../tests/test_hdr_color_lifetime.py), [test_hdr_sky_storage_gpu](../../../tests/test_hdr_sky_storage_gpu.py), [the Vulkan HDR fixture](../../../tests/vklayer_hdr_fixture.py) and, on the HDR working tree, `tests/test_vklayer_hdr_sky_gpu.py`. Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
