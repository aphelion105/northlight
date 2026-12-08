# Vulkan layer: exploded model geometry and white HUD icons (open, 2026-12-08)

Status: **unresolved.** No code was changed to fix it. This note records what
was measured and ruled out, so another agent can continue without repeating the
bisection. Every result below came from the user running the game; none was
reproduced here.

## Symptom

With the Northlight Vulkan layer (`src/vklayer`) loaded into the stock
`WowClient64.exe -vulkan`, some models render as huge stretched triangles that
cover much of the screen. The first screenshot is from Wintergarde Keep (an
inn interior):

- A teal band of giant triangles and a black wedge fill the upper part of the
  screen. A wood-grain plane stretches across the lower left. The geometry is
  cut off by a straight horizontal edge at about 53% of screen height.
- The rest of the scene (floor, table, chairs, a player) is normal.
- The action-bar slots and the square next to the minimap render **solid
  white**.

Reported properties:

- It only occurs at particular camera angles, and the exploded shape changes
  with the angle.
- Hiding the `model` draw class (`hide = model` in `debug.ini`) removes it.
  Hiding `wmo` or other classes was not tested.
- The white HUD icons also persist wherever the explosion does (see test 14).

## Environment

- Client: `D:\Games\wow64`, launched with `Launch-Vulkan.cmd` (`-vulkan`). The
  Vulkan instance reports `engine="wowdecomp / CGxDeviceVulkan"`, so the "stock"
  client is the wowdecomp Vulkan backend (source in `C:\Users\jonre\AI\wowdecomp`,
  `Engine/Source/Gx/CGxDeviceVulkan`). That checkout has uncommitted changes.
- Layer: `D:\Games\wow64\northlight\VkLayer_northlight.dll`, log
  `D:\Games\wow64\northlight\northlight-vklayer.log`, settings in the ini files
  beside the client exe plus `northlight\debug.ini`.
- ReShade and MFGUnlocker files sit in the client folder. ReShade was disabled
  for test 13 and made no difference.
- Installed DLL caveat: the DLL there was built on 2026-12-08 10:09 from a
  temporary bisect edit (`NORTHLIGHT_DEBUG_SHADOW_PARTS`). That edit has been
  reverted in the source tree and the switch is inert when the variable is
  unset, so behaviour is the same as HEAD. An earlier DLL (2026-12-07 23:14) was
  stale: its `BLOBSHADOW` log lines had counters that exist nowhere in the
  source. Check the log line format against the source before trusting any DLL.

## Test matrix (all at the bad camera angle, Wintergarde Keep)

| # | Condition | Explosion |
| --- | --- | --- |
| 1 | Layer unloaded | **no** |
| 2 | Layer loaded, `NORTHLIGHT_VKLAYER_EVIDENCE` unset | yes |
| 3 | `EVIDENCE=Shadows` (old finding: "unset fixes it") | yes. The earlier "fixed" was a coincidence |
| 4 | `EVIDENCE=Sky`, `EVIDENCE=Hdr` | yes |
| 5 | `ActorShadows=0`, `DisableOriginalTerrainShadows=0`, `BlobShadows=0`, restarted | yes |
| 6 | Also `WorldShadows=0` and `ShadowProvider=0`, restarted | yes |
| 7 | Blob filter at `action=off` (`BlobShadows=1`, strength 100), current HEAD DLL | yes |
| 8 | Temporary mask `NORTHLIGHT_DEBUG_SHADOW_PARTS=0` (blob hooks, terrain module rewrite and terrain pipeline twins all off), then `1`, `2`, `4` | yes in all four |
| 9 | `debug.ini` `masks = 0`, restarted | yes |
| 10 | `ContactAO = 0` | yes |
| 11 | `hide = model` (live) | **no** |
| 12 | 30 Hz refresh with the layer | yes |
| 13 | ReShade disabled, layer enabled | yes |
| 14 | `NORTHLIGHT_VKLAYER_MARKER=0` (log confirms `marker=0`, no `first injection after world pass`, no effects pass); HUD icons still white | yes |
| 15 | High GPU load with the layer | yes |
| 16 | High GPU load without the layer | no |

Conclusions the matrix supports:

- The layer is required, so the cause is in the layer or in the loader dispatch
  it introduces. The client alone is fine, including at 30 Hz and under load.
- It is **not** a timing or ring-buffer-reuse race (tests 12, 15, 16).
- It is **not** a feature setting. Nothing in the user-visible settings, the
  evidence families, the shadow features, the blob filter, mask replay or
  contact AO changes it.
- Test 14 matters most. With marker mode 0 the layer does no post-world
  injection and no replay recording, and both the explosion and the white icons
  remain. What is still active is the always-on hook layer (see below) and
  the loader chain itself.
- The cause is specific to the `model` draw class. The class is decided by the
  vertex shader name (`Diffuse_*`, `Combiners_*`; `vklayer_logic.h:88`).

## What the code review found (no cause)

All in `src/vklayer`. A subagent audit used greps; it is not a proof of
absence.

- Layer does not alter device creation. `CreateDevice` forwards the client's
  request unchanged (`vk_layer_northlight.cpp:671`).
- Vertex- and index-buffer binds forward every argument unchanged
  (`:4002-4030`). Viewport, scissor, push constants and descriptor-set binds
  also forward unchanged (`:3628-3682`, `:3989`).
- No layer write to the client's per-draw buffer (set 3 binding 0, stride 160),
  rows/bone-palette buffer (set 3 binding 1) or vertex/index memory was found.
  `CmdUpdateBuffer` and `CmdCopyBuffer` hooks only log and forward (`:4058`).
- The only vertex-stage SPIR-V rewrites are the actor-shadow variants
  (`actor_shadow_spirv.h`, `actor_shadow_device.inl`). They create *derived*
  modules and pipelines used for private depth passes. The client's own
  modules and pipelines are not replaced. The user's `ActorShadows` was
  startup-latched off, and the log shows no `ACTORSHADOW` or `STATICSUN` lines.
- The queue submit, present, fence and memory hooks do not change client
  semantics (`:4216-4320`, `aurora_mask.inl:159-194`, `settings_overlay.inl:501-551`).
  The layer adds submits only for aurora, magma and the overlay.
- `createStockSurfacePipeline` (`material_relief.inl:126`) replaces the client's
  pipeline, but only for WMO cavity or the terrain weather terrain pipeline. Not
  models.
- The capture dump from `Ctrl+Shift+F9` (log lines 552-4498) showed model and
  WMO draws with sane index counts and vertex offsets (about 11,700 to 3,000,000;
  max first index about 16.6M). Nothing stood out. It cannot show the bad
  frame by itself because there is no "good" frame to compare.
- Dispatch behaviour that has **not** been audited: which functions the layer's
  `vkGetDeviceProcAddr` intercepts compared with what the client calls, and
  descriptor update paths (`UpdateDescriptorSets`, template updates, bindless
  array writes). The white icons suggest broken descriptors or per-draw
  records, which the vertex explosion could share. This is the leading
  unexplored area.

## Next steps, in order

1. **Pure pass-through build.** Add a debug environment switch (for example
   `NORTHLIGHT_DEBUG_PASSTHROUGH=1`) that makes the layer's
   `vkGetDeviceProcAddr` and the device-level part of `vkGetInstanceProcAddr`
   return the next layer's pointer for every command, keeping only what is
   needed for device create and destroy. Then:
   - Still broken: the cause is the layer's presence in the loader chain (the
     manifest, `vkCreateInstance` and `vkCreateDevice` handling, or extension
     and version negotiation). Compare the instance and device create infos
     the client sends with and without the layer. Check
     `VkLayer_northlight.json`.
   - Fixed: one of the intercepted commands is wrong. Go to step 2.
2. **Hook-group bisect** inside the layer, each as a forward-only switch:
   draw commands (`CmdDraw*`, `CmdDrawIndexed*`, indirects), `CmdBindPipeline`,
   descriptor and push-constant binds, `UpdateDescriptorSets` and templates, and
   the `CreateGraphicsPipelines` post-processing (class registration, mask,
   actor and blob variants). Remember this is a model-class-only fault, so look
   first at what the hooks do differently per class.
3. **Run the Khronos validation layer** together with the Northlight layer
   (`VK_LAYER_KHRONOS_validation`; `Logs\gx.log` currently says "validation off").
   Any misuse by the layer's hooks should show as errors.
4. **Capture the same bad frame with and without the layer** in RenderDoc or an
   equivalent tool and diff the model draws' bound descriptor contents (rows
   buffer bone palette, per-draw record) and vertex input. Pick a draw that
   explodes and compare its inputs.
5. **Investigate the white HUD icons** as a possibly related symptom. The
   layer's blob filter and descriptor tracking read every image and descriptor
   update (`blob_shadow.inl`). Check textures bound for the white icons in the
   capture dump.
6. **Write the failing test first** before any fix, as the project's global
   rule requires. The GPU fixture `test_vklayer_gpu` (defines
   `NORTHLIGHT_VKLAYER_GPU_FIXTURE`) is the place to reproduce a command
   sequence through the layer.

## Useful knobs and files

- `D:\Games\wow64\northlight\debug.ini`: `masks`, `hide =` (live), `live`.
- Environment: `NORTHLIGHT_VKLAYER_MARKER` (0 disables injection and replay),
  `NORTHLIGHT_VKLAYER_EVIDENCE`, `NORTHLIGHT_VKLAYER_SCAN_PROJECTION`.
- `Ctrl+Shift+F9`: dumps the next two frames' command streams into the log.
- `Ctrl+Shift+F11`: in-game settings. `ActorShadows` and some others are
  startup-only (see `docs/x64-vulkan-layer.md`, "When changes apply").
- Build: `python scripts/build_vulkan_layer.py` writes
  `out/vklayer/VkLayer_northlight.dll`. Back up the installed DLL before
  replacing it.
- Layer docs: `docs/x64-vulkan-layer.md`. Layer source map: `src/vklayer/`.
