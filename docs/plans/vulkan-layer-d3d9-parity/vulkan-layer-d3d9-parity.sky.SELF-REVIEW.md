# Self-review — c72e3500 → 2cb12502

**Outcome** 4 findings — 4 fixed — final round clean

**Reviewed** working tree on `c72e3500` (unpinned; base `2cb12502` — 12 files, +504 −46)

**By** Antigravity, Gemini 4 Neon (Medium) — self-review v1.3, 2026-12-17

<details>
<summary>Review details (3 rounds)</summary>

**Intent** Extract shared sky-flash lobe sampling into `src/sky/native_sky_flash_sample.h` for both D3D9 and the Vulkan layer, capture sky-band lightning draws in the Vulkan layer, and wire them into `LocalFlash` on the next frame (failing closed safely when `northlight-emission.bin` is absent), with logic and GPU tests covering lobe extraction and next-frame `LocalFlash` triggering.

**Project rules** `.agents/docs/self-review-rules.md` not present

**Diff** `4a560c61476c3ada9eecf15ebfcaa1fd3e6bc137` (`git diff 2cb12502`; base is `c72e3500~1` because `upstream/main` already contains `c72e3500`)

**Metadata** `6dca20ab356736bba04070ec3fa3867d2a053ad5` (commit subject only, no PR)

## Round 1 — `c72e3500`, 2 findings

1. `src/vklayer/sky_flash.inl:35` — `SkyFlashSlot::image` lacked `VK_IMAGE_USAGE_SAMPLED_BIT` while transitioning to/from `SHADER_READ_ONLY_OPTIMAL` via `skyLayersRenderPass`, plus redundant `toRead` barrier → **fixed**
2. `src/vklayer/sky_flash.inl:93` — `VkEvent`/`vkGetEventStatus` used for host readback (violates `.agents/docs/vulkan-layer-rules.md:36`) and recording-time `pending` latch could wedge slots on unsubmitted command buffers → **fixed**

## Round 2 — working tree on `c72e3500`, round 1 fixes (delta), 2 findings

1. `src/vklayer/sky_flash.inl:136` — `slot.pending = true` published before `dev->QueueSubmit(..., slot.fence)`, allowing concurrent `WaitForFences` on the same `VkFence` → **fixed**
2. `src/vklayer/sky_flash.inl:213` — same-CB slot reuse (`candidate.recordedCb == cb`) after removing `toRead` created WAR on `slot->image` and WAW on `slot->staging` → **fixed**

## Round 3 — working tree on `c72e3500`, round 2 fixes (delta), clean

</details>
