# Vulkan world and UI boundary

Apply Northlight effects once after the last world draw and before the first UI draw. Keep the minimap, text and action bars unchanged as the camera moves or glow changes.

## In scope

- Work only in the x64 Vulkan layer. Use evidence from the current frame. Keep the existing draw journal used by effects, with no new queue of client commands, GPU readback or frame delay.
- Handle separate passes and passes that mix world and UI. A render pass groups drawing commands that write to the same images.
- **Skip world effects for the entire frame if the boundary is uncertain or the split is unsafe.** Leave the game's UI untouched and log the reason. Track how often this happens because frequent skips can cause visible flicker.
- Obtain approval before writing any code, including tests and diagnostics. The steps below are proposals.

## Evidence

[FrameWorldPasses](../../src/vklayer/vklayer_logic.h#L588) predicts the role of each inline pass from its position last frame. Inline means the main command buffer records draws directly. When the order changes, effects can run too early, twice, or over the UI. The [earlier investigation](../../docs/plans/vklayer-effects-once-per-frame.md#L393) explains why counting passes fails.

| Observed path | Order of operations | Proposed injection point |
| --- | --- | --- |
| Glow enabled | World → colour image prepared for copying → scene copy → glow → UI | Before the transition to copying, only if already identified |
| Glow disabled | World → optional sky → UI → minimap → pass ends | Inside the shared pass, before the first confirmed UI draw |

The installed client exposed diagnostic messages but no Vulkan command labels. A pipeline selects shaders and drawing settings. It can be bound before or after a pass starts, so its value at the start cannot establish the pass's role. Ordinary image transitions also occur between world passes.

On 29 December 2026, two glow-disabled captures covered four frames at 2560 × 1440. In all four, the final world and UI draws shared a single pass with no recorded copy or barrier between them. Northlight ran after the UI. The third frame included a sky draw after the last model. Splitting after the model would exclude that sky draw.

The viewport maps draws to a screen region and depth range. The observed range changed from 0–0.94 for world geometry, sometimes through 1–1 for sky, to full-screen 0–1 for UI. The first candidate UI draw used shaders with fingerprints `f79e2d00f771063b` and `fa615b14d14ee601`, with depth testing, depth writes and stencil testing off. The pair recurs later. These are clues from one build, not a universal UI signature. Some draws use GPU-supplied counts, so a recorded command may draw nothing.

Local evidence is temporary. In `%TEMP%/northlight-glow-off-20261229-070708/glow-off.log`, see lines 1263–1506, 2864–3107, 4713–4999 and 6340–6622. The first full-depth transitions are at 1279, 2880, 4772 and 6395. The positive glow example is in the main checkout under `out/northlight-vulkan-ao-investigation/capture.log`, lines 916–937 and 2860–2878. The installed client's symbol file did not match its executable. Prefer these observations over assumptions from other client builds.

## Proposed implementation

### 1. Verify the detector without changing rendering

1. Follow the repository testing rules. First add a regression case to [frameWorldPasses](../../tests/vklayer_logic.cpp#L293) for a mixed pass and confirm the current logic fails. Include the intervening sky draw and alternate the order of prior frames. The same current frame must always produce the same decision.
2. Start the existing draw journal provisionally at the beginning of each plausible inline world pass, including state bound before the pass. [journalWorldPass](../../src/vklayer/vk_layer_northlight.cpp#L5122) currently waits for a known target, which [loses the first inline pass](../../src/vklayer/vk_layer_northlight.cpp#L5497). Use the provisional list only with current-frame world evidence. Discard unconfirmed lists and suppress effects if world coverage is uncertain. Keep diagnostic collection separate from rendering decisions. Track viewport, actual depth and stencil state, shader identity and world evidence per recording, independent of water settings. Evaluate before each direct or indirect draw, including count variants, after resolving dynamic state and before recording that draw in the world journal. A viewport or pipeline bind alone must never trigger the split.
3. Treat client labels and symbols as optional. Recheck label availability and the symbol file's build identifier against the executable under test before relying on either. If unavailable or unmatched, use the recorded draw order and independently labelled images. The cited logs alone cannot confirm the first UI pixel.
4. In diagnostic mode only, log the proposed boundary, reason, later scene or sky draws, missed UI and unsafe cases. Keep rendering unchanged. Compare with independent capture evidence such as the minimap viewport and screen projection. Check both glow settings, UI hidden, menus, portraits, nameplates, combat, water, indoor and outdoor scenes, camera turns and changes in resolution.

**Gate.** Review false matches and misses against labelled captures. A later world draw invalidates the proposed boundary because the layer cannot undo a split. Refine or reject the detector if a case fails. Do not promote the four-frame signature on its own.

### 2. Prove the split is safe

Use the [inlineRestart](../../../src/vklayer/water_scene_split.inl#L198) checks shared by [captureDirectWater](../../../src/vklayer/water_scene_split.inl#L258) and UI diagnostics. Keep UI detection independent of water. Check everything before ending the pass or consuming pending work.

- Initially support one inline subpass on the full world target, one colour image and one depth/stencil image, single sample, no resolve. Reject unsupported extensions, secondary execution, active queries, conditional rendering and transform feedback. Verify tracking also works with water disabled.
- Require a compatible pass on the same framebuffer and area. STORE saves colour and depth at interruption and LOAD restores them on restart. Stencil is a separate per-pixel mask. Require stencil STORE and LOAD whenever its contents must survive. DONT_CARE permits discarding the mask at a pass boundary. It says nothing about use within the pass. Allow the discard case only under the proof in task 2.1.
- Verify layout transitions and synchronization from client writes to effect reads and from effect writes to resumed UI loads and blending. Matching layouts alone do not order memory access.
- Verify that every required world draw list is available in order before interrupting the pass. [copyInlineJournal](../../src/vklayer/vk_layer_northlight.cpp#L5335) has [three slots](../../src/vklayer/vk_layer_northlight.cpp#L5129). [passEnded](../../src/vklayer/vk_layer_northlight.cpp#L5546) can count a pass even when the copy failed. Test three successful copies, a fourth required copy and a failed copy within capacity. Suppress effects on an incomplete merge, including at a later transfer.
- Check that the existing journal can restore the live pipeline, resources, buffers, shader parameters, viewport, clipping rectangle and all dynamic state. Check for state invalidated by pipeline changes. Reject incomplete state before [flushWorld](../../src/vklayer/vk_layer_northlight.cpp#L5352) removes pending work.

**Gate.** Compare a cold start, a repeat and the first frame after [framebuffer recreation](../../src/vklayer/vk_layer_northlight.cpp#L3642) on resize in GPU fixtures. A framebuffer groups the images a pass draws into. Verify coverage from the first terrain draw and matching boundary decisions for equivalent inputs. Exercise safe and rejected cases in Vulkan GPU fixtures. Require no new validation errors, preserved colour, depth and any required stencil contents, and correct UI state on the first resumed draw.

### 3. Inject once and keep the UI separate

First replace the [first-frame and repeat-frame expectations](../../tests/vklayer_logic.cpp#L318), including the [two-run case](../../tests/vklayer_logic.cpp#L336). Confirm they fail before switching paths. Require identical timing and counts on the first frame, repeats and layout changes. Before switching, update the [GPU fixtures](../../tests/vklayer_gpu.cpp#L1631) that expect effects at the [readback barrier](../../tests/vklayer_gpu.cpp#L1683), where the test prepares to copy pixels for inspection. Give each positive case a supported UI or glow boundary and retain its pixel checks. Add a separate case with only the readback transition and copy. Require zero injections and a logged reason there.

Switch all injection sites together once the checks below are in place. Only current-frame decisions may run effects. Keep the old prediction and reinjection decisions for diagnostic comparison only, with separate state.

Before changing when effects run, protect the game's sun, moon and glare. [skyDrawAction](../../src/vklayer/sky_textures.inl#L456) can discard them based on the previous replacement. The [counter](../../src/vklayer/vk_layer_northlight.cpp#L4876) advances only when effects reach the sky stage. While replacement is uncertain, forward native draws and prevent duplicate replacements. Never rely on a later split to restore discarded draws. Test a successful frame, two consecutive skips and a successful frame with visible sun or moon. Check for missing or doubled artwork on each frame.

Apply the same rule to [native rain mist](../../src/vklayer/weather_textures.inl#L116). Recent rain can hide it before the [rain effect](../../src/vklayer/vk_layer_northlight.cpp#L5088) runs. Repeat the sequence in rain and verify native mist survives both skips. Check other early draw changes for dependence on a later replacement. Preserve the original whenever that replacement is uncertain.

1. Separate world collection from [passEnded](../../src/vklayer/vk_layer_northlight.cpp#L5420). Merge earlier passes with the current journal through the last world draw, including sky. Exclude the triggering UI draw. Support an overlay-only pass following pending world work.
2. End the underlying Vulkan pass through device dispatch, run the merged effects once, resume inline with LOAD, restore client state and forward the original UI draw exactly once. Keep the client's logical pass open until its own end. Preserve state tracking for later commands.
3. For glow, identify the scene copy before the transition that prepares the world colour image for reading. Document and validate the distinguishing current-frame evidence in step 1. The [transfer hooks](../../src/vklayer/vk_layer_northlight.cpp#L5382) also match depth and [both ends of a copy](../../src/vklayer/vk_layer_northlight.cpp#L6121). A layout change alone is insufficient. Test a depth copy, a write into world colour and an intermediate colour copy followed by more world draws. None may trigger effects. If the observed commands cannot distinguish the glow path in time, suppress the frame. Mark a completed injection so later draws, transfers, pass ends and command-buffer completion cannot inject again. Confirm the observed single primary command buffer assumption and guard unsupported layouts.
4. If the boundary is uncertain or the split is unsafe, clear pending work and mark the frame suppressed before forwarding possible UI. Record the reason. Block every later injection path for that frame, including a transfer, an unrelated pass, the end of a pass or command buffer, and reinjection. Discard stale recording state on reset or free. Start the next frame with a fresh decision. A missed UI signal must never authorize an unconditional late flush.

**Gate.** Test duplicate candidates, skipped splits followed by every flush trigger, a world-only frame, reset and reuse, water followed by UI, and glow switching in both directions. Verify zero injections and a logged reason on an uncertain frame, then exactly one injection on the next supported frame.

### 4. Validate and retire prediction

Run the Vulkan logic and GPU suites with validation and synchronization checks. Follow [testing rules](../docs/testing-rules.md) and [live client guidance](../docs/live-client-testing.md). Compare matched camera views, UI pixels over a controlled background, world coverage, frame time and GPU time. Report skipped frames and any regression. Restore settings and close the test client.

Once the checks pass, remove the diagnostic comparison, `inlineTails_`, ordinal prediction and `Reinject` recovery together. Repeat the tests and update [Vulkan layer documentation](../../docs/x64-vulkan-layer.md#L1036). Keep the diagnostic evidence if a gate fails.

## Vulkan references

See [pipeline binding lifetime](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdBindPipeline.html), [render pass compatibility](https://docs.vulkan.org/spec/latest/chapters/renderpass.html#renderpass-compatibility), [pass end restrictions](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdEndRenderPass.html), [attachment operations](https://docs.vulkan.org/refpages/latest/refpages/source/VkAttachmentDescription.html) and [synchronization examples](https://docs.vulkan.org/guide/latest/synchronization_examples.html).

## Tasks

### Group 1 — Verify the boundary in diagnostics

- *Depends on* nothing
- *Try it* After implementation approval, run the x64 client in diagnostic mode. Turn the camera, toggle glow and hide the UI. Compare each proposed boundary with independently labelled captures. Rendering must stay unchanged.

- [x] **1.1 Capture world draws from the start of each candidate pass** — §1 items 1–2
  - *Done when* The mixed-pass regression fails first in `frameWorldPasses`, then the detector consistently includes intervening sky and stops before UI regardless of prior frames. Verify provisional journals capture pre-pass state, discard unconfirmed lists and flag uncertain coverage. Check resolved state before journalling each direct, indirect and count draw with water on and off. Binding state alone never triggers a decision.
  - *Commit* `Track current-frame Vulkan world draws before UI in diagnostics`

- [x] **1.2 Check UI and glow decisions against labelled captures** — §1 items 3–4 and gate, §3 item 3 evidence
  - *Done when* Record label availability and symbol build identity. Compare proposed boundaries, reasons, misses, unsafe cases and later world or sky draws against independent evidence across the full §1 scene matrix. Document whether the glow copy is identifiable before the transition and whether one primary command buffer covers the frame. Reject or refine false matches and misses before proceeding.
  - *Commit* `Verify Vulkan UI and glow boundaries against labelled captures`

### Group 2 — Prove an interrupted pass can resume safely

- *Depends on* Group 1

- [ ] **2.1 Share the water and UI safety checks** — §2 bullets 1–3
  - *Evidence* In `out/restart21/api.txt`, the 2560 × 1440 passes beginning at lines 79786 and 88251 use the same framebuffer. Their definitions (75150–75215 and 74946–75011 respectively) clear then store or load then store colour and depth. Both use `D24_UNORM_S8_UINT` with stencil load and store set to `DONT_CARE`. [waterResumePass](../../../src/vklayer/vk_layer_northlight.cpp#L5966) rejects both at its stencil STORE check and also requires stencil LOAD on restart. The capture shows client passes only.
  - *First* Add a GPU regression to `NORTHLIGHT_TEST_RESTART` with the captured `B8G8R8A8_UNORM` and `D24_UNORM_S8_UINT` formats, layouts and both dependencies. Exercise CLEAR → LOAD and LOAD → LOAD with unused stencil and water disabled. Seed known pixels before the initial LOAD and compare depth at 24-bit precision. Confirm the current check rejects the expected restart before changing it.
  - *How* Only `inlineRestart` may opt into the exception with proof from the current recording. Keep `waterResumePass` strict for callers supplying only a pass handle. Allow matching stencil `DONT_CARE` load and store operations on both passes only when no stencil value can cross the split. Track the whole logical pass from its start, including earlier water splits, client and layer draws, dynamic stencil state and attachment clears. Reject this exception on any stencil use, unknown state, incomplete tracking or effect that needs the discarded mask. A disabled stencil test on the candidate draw alone is insufficient.
  - *Done when* Both captured cases restart on the same framebuffer and area with colour and depth pixel checks. Retain the stencil STORE → LOAD pixel test and reject missing required stores or loads, mismatched operations, prior stencil use or clears and unknown state on the discard path. Test rejection without proof and after an earlier water split with incomplete history. Reject every unsupported configuration or active operation in §2 before ending the pass or consuming pending work. Verify layout compatibility, ordered GPU reads and writes in both directions and no new validation errors. Leave the effect trigger switch to 3.3.
  - *Commit* `Share Vulkan pass interruption checks across water and UI`

- [x] **2.2 Require complete world draw lists** — §2 bullet 4
  - *Done when* Tests accept three ordered journal copies, reject a fourth required copy and reject a failed copy within capacity. Only successful copies count. An incomplete merge stays ineligible through later transfers.
  - *Commit* `Reject incomplete Vulkan world journal merges`

- [x] **2.3 Verify client state before interruption** — §2 bullet 5 and gate
  - *Done when* Reject missing or invalidated state before consuming pending work. GPU fixtures verify all §2 state on the first resumed UI draw, preserved image contents and no new validation errors. Compare first-terrain coverage and equivalent decisions at cold start, on repeat and immediately after resize.
  - *Commit* `Check Vulkan client state before resuming UI drawing`

### Group 3 — Run effects once before UI

- *Depends on* Group 2

- [x] **3.1 Preserve native sky and weather when replacement is uncertain** — §3 early draw changes
  - *Done when* Test success, two consecutive skips and recovery with visible sun or moon and again in rain. Verify sun, moon, glare and mist remain visible without duplicates where expected. Check other early changes for dependence on a later replacement and preserve originals when uncertain.
  - *Commit* `Preserve native Vulkan sky and weather across skipped effects`

- [x] **3.2 Separate world collection from pass completion** — §3 item 1
  - *Done when* Tests merge earlier passes and the current journal in order through the last world draw including sky, exclude the triggering UI draw and handle a separate overlay-only pass. Existing injection timing remains unchanged until task 3.3.
  - *Commit* `Separate Vulkan world draw collection from pass completion`

- [ ] **3.3 Switch all effect triggers together** — §3 opening tests, items 2–4 and gate
  - *Done when* Confirm the revised first-frame, repeat, two-run and layout tests fail first. Give positive GPU fixtures supported boundaries and retain pixel checks. Verify one injection, a LOAD restart with restored state and one forwarded UI draw while the logical pass stays open. Check subsequent commands and client pass completion.
  - *Done when* Use only verified pre-transition glow evidence. Readback alone, depth copies, writes into world colour and intermediate copies never trigger effects. Unsupported or uncertain frames clear pending work before possible UI, log a reason and stay suppressed through every later trigger. Completed frames cannot inject again. Keep prediction and reinjection isolated for comparison.
  - *Done when* The §3 gate passes for duplicate candidates, every late trigger after rejection, world-only frames, reset, free and reuse, water followed by UI and both glow transitions. Verify zero injections on a skipped frame and exactly one on the next supported frame.
  - *Commit* `Run Vulkan world effects once at a verified current-frame boundary`

### Group 4 — Validate and retire prediction

- *Depends on* Group 3

- [ ] **4.1 Remove prediction after validation passes** — §4
  - *Done when* Run Vulkan logic and GPU suites with validation and synchronization checks. Compare matched client views, controlled UI pixels, world coverage, frame and GPU times. Report skip frequency and regressions. Restore settings and close the client. If a gate fails, retain diagnostics and evidence and stop before removal.
  - *Done when* After all gates pass, remove the comparison, `inlineTails_`, ordinal prediction and `Reinject` together. Repeat the checks and update the Vulkan layer documentation.
  - *Commit* `Retire Vulkan pass prediction and reinjection after boundary validation`
