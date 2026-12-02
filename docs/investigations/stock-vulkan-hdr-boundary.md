# Stock Vulkan UI recording boundary

This analysis uses a private copy of `WowClient64.exe` with SHA-256
`da1acf00a2960ceb40678d843c04c54b0db3f222fbe1e300b4a6e4397f200965`.
All addresses below are image-relative. The C++ source supplies the domain names.
The checks confirm the corresponding control flow in the copied executable.

## Game callbacks and renderer ownership

| Scope | Stock evidence | Observed behavior in the file |
| --- | --- | --- |
| Screen layer | `0x1004c9`, `0x1004eb`, `0x103ed0`, `0x103430` | The `CSimpleTop` constructor installs `PaintScreen`. It updates the layer and enters rendering, which sets phase 10, enumerates nine strata, and sets phase 11 on return. |
| World | RTTI vtable `0xdb4368`, callback registration `0x67adb0`, callback `0x67d760` | `CGWorldFrame::OnFrameRender` registers the world callback for layer 0. The callback emits phase 3, runs the world render, draws world text, restores projection and view, and emits phase 13. |
| Glue | RTTI vtable `0xd90be8`, callback registration `0x47bee0`, callback `0x47bf60` | `CSimpleModelFFX::OnFrameRender` registers the model callback for layer 2. That callback brackets the model with FFX start and finish. Glue's 3D model callback does not emit a corresponding phase 13. |
| Shared game queue | `0xf30e0`, `0xde1fa` | The batch queue stores a callback pointer at node offset `0x10` and object at `0x18`. Its shared consumer invokes the same pointer with the object after ordinary batch and font work. |
| Deferred dispatch | `0x156480`, `0x9de429`, `0xa0ee94`, `0xa0eda5` | The Vulkan phase method puts marker IDs in packet type 10 at offset `0x9c`. That packet's switch entry loads the ID and invokes the same marker routine used by inline recording. |
| Vulkan query | `0xa2f400`–`0xa2f47b`, dispatch registration `0xa54a0f`–`0xa54a23` | The routine selects the open frame's primary command buffer and query pool. It flushes queued drawing before calling `vkCmdWriteTimestamp` at `VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT` with the phase ID as the index. The bitmask suppresses a repeated phase in the same slot. |

In the world callback, the actual FFX finish call occurs at `0x67cb7c`
within the world render called by `0x67d872`. The call for the subsequent
world-text batch is at `0x67d896`. The phase-13 call at `0x67d8e2` follows
both and follows projection/view restoration. Phase 10 starts the outer UI
layer before the nested world callback. Phase 11 closes the outer UI layer.
The Vulkan `ScenePresent` routine still invokes the cursor draw before final
present-related work. A compositor needs to account for that later drawing.

## What the boundary supports

Phase 13 is a candidate for a world HDR snapshot before the remaining UI
draws. Admission requires that the phase sequence appear on the same live
primary and native render-frame serial. The capture must verify the actual
attachment, render-pass state, and first subsequent UI draw. A query position
inside a render pass requires an independently verified Vulkan split or copy
path. It cannot itself create a readable image. The logger creates no images
and changes no command parameters.

The Glue phase 10–11 envelope also covers the 3D model callback. The model's
FFX finish is the same stock function called by the world render. Those
facts rule out treating the whole Glue screen-layer interval, or every FFX
finish, as its post-model UI boundary. An independent Glue boundary needs
verified model-callback provenance at the queued renderer operation.

The stock `frameProfile` CVar is registered at `0x2cba91`. The frame driver
reads the nonzero CVar and passes it to the TLS profiling setter at
`0x2cb30b`. The original phase method and query writer both consult that
profiling path. The diagnostic runner sets `frameProfile=1` in its temporary
private launch configuration. It does not configure the installed game.

## Experiment controls

The laboratory layer exposes these opt-in environment variables.

- `NORTHLIGHT_VKLAYER_EXPERIMENTAL_SCRGB=1` selects the experimental stock presentation transport.
- `NORTHLIGHT_VKLAYER_EXPERIMENTAL_PRE_UI=visible` or `hidden` enables the paired color readback.
- `NORTHLIGHT_VKLAYER_HDR_UI_TIMESTAMPS=1` observes stock GPU phase timestamps in a capture. Enable `frameProfile` in the fixture configuration.

Separate runs on the inactive desktop verified SDR and FP16 scRGB presentation. The transport decodes the final stock SDR image and presents it at reference white. The same-frame color readback observed a byte-identical hidden-HUD control and visible changes confined to the tested HUD regions. The fingerprint-based readback and phase logger are separate diagnostics. A phase-owned HDR scene and independently exposed interface still require implementation and validation.
