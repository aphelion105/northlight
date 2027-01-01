# D3D11 draw interception, copies and readback

**2026-12-29 · Review plan 07 of 31** · [Scope, priorities and measurement protocol](northlight-performance-review-20261229.md)

**[1 January 2027](northlight-performance-review-20261229.md#eighth-implementation-pass-on-rendering-and-streaming) · Implemented.** Single-sample D3D11 shares one opaque input between contact lighting, raw water and quest-marker restoration. Multisample reads retain their own paths.

**Open.** Measure live crowd and streaming readback latency.

x64 D3D11 ReShade add-on. Verify view identity and native state restoration before reducing copies. Include the immediate context, MSAA, world-to-UI boundary and capture failures.

> Before fixing a suspected defect, reproduce it in a failing test. Measure the baseline before optimizing.

## Phase 1 — Reproduce two state hazards

1. **View-sensitive identity.** [d3d11_sky_emission.h:33–75](../../../src/d3d11/d3d11_sky_emission.h#L33) returns a resource/version hit before examining the current view. Mip selection uses `MostDetailedMip` at [texture_identity.h:13–18](../../../src/core/texture_identity.h#L13). Bind two legal SRVs with different first mips that select distinct source data in both orders. Use a 256×256 full mip chain with different pixel data at levels 3 and 4. First levels 0 and 4 select 32×32 and 16×16 respectively. Compare each warm result to a cold view and include an unsupported dimension. If they differ, validate the view first and include effective mip, format and interpretation alongside the resource generation. Retain mutation invalidation at [d3d11_addon.cpp:822–832](../../../src/d3d11/d3d11_addon.cpp#L822).
2. [d3d11_angular_sky.h:103–134](../../../src/d3d11/d3d11_angular_sky.h#L103) records a batch before eligibility and saves one render target. Use an otherwise complete Aurora family with one rejected blend and an extra active MRT. Capture all bindings before and after. If incomplete emission publishes or a target is lost, gate unsupported output state or restore every affected slot. Separate observed membership from successful capture.

## Phase 2 — Eliminate immediate readback where safe

[d3d11_sky_emission.h:79–92](../../../src/d3d11/d3d11_sky_emission.h#L79) and [d3d11_planets.h:39–83](../../../src/d3d11/d3d11_planets.h#L39) copy a mip for CPU recognition. Measure copy issue and blocking Map separately. Prefer versioned bytes from known uploads, then a small bounded staging ring with nonblocking polling and native rendering until the correct result arrives. Track misses during texture churn. [d3d11_liquid_surface.h:55–108](../../../src/d3d11/d3d11_liquid_surface.h#L55) already declines busy work. Check whether more slots improve time to classification. Leave same-frame lightning to [Aurora radiance and lightning](northlight-18-aurora-flash.PLAN.md).

## Phase 3 — Simplify colour ownership

[d3d11_contact.h:570–619](../../../src/d3d11/d3d11_contact.h#L570) copies the initial colour for multiple consumers. At 1× try sharing one immutable original between pre-fog water and quest restore when both are eligible and no intervening write exists. Keep mutable scene targets separate. Preserve MSAA original samples and restore at [d3d11_contact.h:1045–1059](../../../src/d3d11/d3d11_contact.h#L1045). GPU resolves pixels, CPU owns callback order and format checks.

## Verification and release decision

Run the [D3D11 hardware fixture](../../x64-d3d11.md) and x64-d3d11 gameplay with `--profile-d3d11-color-chain --no-capture-frame` for timing. Vary sample count, resizing, sky-only views and quest markers. Require identical post-callback state, fewer transferred bytes and lower p99 Map or GPU colour time.

Start with [test_d3d11_actor_coverage](../../../tests/test_d3d11_actor_coverage.py), [test_d3d11_spell_phase](../../../tests/test_d3d11_spell_phase.py), [test_d3d11_liquid_cache](../../../tests/test_d3d11_liquid_cache.py). Apply the [shared verification gates](northlight-performance-review-20261229.md#verification) for each affected route.
