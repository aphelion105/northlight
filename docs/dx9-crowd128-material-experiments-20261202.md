# Two D3D9 material optimizations on crowd128

The viewport candidate removes thousands of repeat setters on x64, but its estimated CPU saving is only about 0.04 ms per frame. A second experiment keeps material bindings across consecutive indexed draws. It has a larger x64 opportunity and gave a repeatable reduction in CPU submission time on a real-shader fixture on both architectures. Whole-game A/B timing on an idle host is pending.

## Reuse the material bindings across different index ranges

Replayed the draw-order census from five validated 4K Dalaran sessions. Each row represents a pair of adjacent fused, single-sample indexed draws with the same original shaders, patched material state, attachments, viewport, scissor and nine material constant rows. Only vertex-float writes were allowed between the draws. Shader, texture, geometry binding, sampler/raster, pixel constants, target, miscellaneous and queue-publication barriers ended the run. The indexed arguments can change. Game vertex constants must still take effect before the corresponding draw.

| Per complete in-marker census frame | x64, 13 frames | x86, 7 frames |
|---|---:|---:|
| Eligible neighboring pairs | 1,202–1,226 | 141–175 |
| Of these, different index or vertex ranges | 1,103–1,104 | 5–7 |
| Of these, dominant VS variant 29 | 1,073–1,075 | 5–7 |
| Potential bind/restore sequences saved with a four-draw cap | 1,116–1,134 | 113–138 |

The GPU fixture replayed four ordered 64-triangle draws on two sections of the stock human mesh, with four poses. It used the archived VS hashes `d26558bb3994fc81` and `bc62083b7435826c` with PS `777239a63edea3a1`, transformed by the production material, coverage and model-normal shader code. The baseline bound and restored the material attachment, viewport, shaders, normal map and pixel constants for every draw. The candidate performed those operations once for all four. An observer after draw two forced two bind/restore sequences and saw the original pixel shader, missing auxiliary attachment and original constants. The four rendered targets and four depth-equality probes matched byte for byte in all cases. Collapsing the four poses changed the coverage image.

| CPU submission for four draws, µs | Separate bindings | Held bindings | Median paired saving | Faster pairs |
|---|---:|---:|---:|---:|
| x64 variant 29 | 12.028 | 11.363 | 0.729 | 8/8 |
| x64 variant 19 | 12.191 | 11.600 | 0.573 | 8/8 |
| x86 variant 29 | 12.360 | 11.664 | 0.697 | 7/8 |
| x86 variant 19 | 12.495 | 11.760 | 0.845 | 8/8 |

The DXVK fixture alternated order, warmed up for two pairs and measured eight pairs of 64 groups per arm. The CPU interval covered vertex-constant updates, binding changes and draw submissions. Target allocation, readback and pixel comparison were outside the interval. Draw order and draw count stayed identical. The archived adjacency count cannot establish whether an internal proxy callback requires the original state before the next game command. A production prototype needs to drain before such observers and restore on failure. The released game path still binds each material separately.

## Skip redundant viewport writes in the fused M2 draw

Built independent release DLLs at `515d9f0a` with the viewport change only. The optimization is confined to the single-sample material path using the Windows DXVK command stream. With the device gate held, it checks that the mirrored viewport matches all six fields. It repeats that check after the draw callback. Unknown state, an active indexed batch, recording, raw work and in-flight target or viewport setters use the existing setter path. DXVK 3.2 resets the viewport when setting render target zero. The material attachment uses slots 1–3. [DXVK 3.2 device implementation](https://github.com/doitsujin/dxvk/blob/v3.2/src/d3d9/d3d9_device.cpp#L1535-L1585)

| Four 4K diagnostic launches, same quality and roster, 128 actors | x64 | x86 |
|---|---:|---:|
| In-window log frames across two launches per ABI | 3 | 3 |
| Fused draws per sampled frame | 2,791 | 278–732 |
| Viewport writes skipped per sampled frame | 5,582 | 556–1,464 |
| Median paired CPU saving per eligible setter in isolation | 7.46 ns | 12.45 ns |
| Count × isolated per-setter saving | 0.042 ms | 0.007–0.018 ms |

All six samples skipped both setters on every fused draw and recorded zero fusion fallbacks. The multiplication is an estimate of local CPU cost. It does not measure a frame-time change. The DXVK readback fixture compared full and cropped viewports, all three auxiliary slots, a callback changing the viewport, a primary target rebind and a raw-state mutation. The reference made 48 viewport writes. The guarded version made 18 and skipped 30, preserved all six fields and produced the expected bytes on both surfaces in 24 cases on each ABI. The existing mirror mock also checked recording, indexed barriers and reentrant writes.

## Next x86 measurement

The older x86 profile recorded 2,624 and 2,623 early normal-map admission refusals in two in-window frames. Its normal cache reported a 96 MiB budget. Count unique textures and repeated refused draws, measure CPU spent **before** the refusal, and track which subsequent shadow/normal passes consume the geometry or pose already prepared for that draw. This determines whether an earlier rejection or a different admission order can save work without losing a downstream capture.

The strict source suite passed all 38 tests. Both release builds, the mirror mock, the two GPU oracles and all four diagnostic fixture launches completed successfully. The viewport runtime, fixture sources, per-launch receipts and raw measurements are in `.local/dx9-mrt-viewport-dec02/out/viewport`. The two independent comparisons and their acceptance criteria are in the [idle-host checklist](dx9-crowd128-idle-checklist.md).
