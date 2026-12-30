# Vulkan world and UI capture evidence

**[Task 1.2](../plans/vulkan/vulkan-world-ui-boundary.md) recheck on 30 December** — The revised detector located a candidate in all ten visible-UI frames with glow off. **Keep rendering unchanged.** No candidate passed the restart check. The original detector missed all eight visible-UI frames on 29 December. No tested rule identifies glow in time.

## Glow-off restart recheck after the blend fix, 30 December 2026

**All four outdoor UI boundaries passed the restart checks.** In the local
`out/restart-blend/final.log`, lines 2925, 3496, 4104 and 4686 report
`restart=supported reason=ok missing=0x0 stencilHistory=1 stencilUnused=yes`.
The four world passes ended with `proposed=1 unsafe=0 broken=0 stateLost=0`.
This confirms state readiness and a compatible LOAD pass with unused stencil
for this view in Azeroth at 2560 × 1440 with `ffxGlow=0`. The live check
did not interrupt drawing or switch effect timing. Glow-on detection and
other scenes remain separate questions.

The GPU case `discard-alpha` failed first with `blend-constants missing=0x10`.
It now restarts and checks the output using source-alpha blending without a
constant. The `blend-constants` case still rejects an unset constant used by
a colour factor. Recording retains the full dynamic declaration across
pipeline binds, even when a particular draw ignores the value.

## Restart rejection after tasks 2.1 and 3.2, 30 December 2026

With `ffxGlow=0`, all six outdoor frames proposed the UI shader pair and
ended with `unsafe=0 broken=0 stateLost=0`. The independent restart check
rejected all six **before checking the resume pass**. In the local
`out/restart-reason/capture2.log`, lines 5857, 6465, 9637, 10243, 10880
and 11489 report `reason=dynamic-or-buffer missing=0x10 stencilHistory=1`.
The diagnostic now names that single bit `blend-constants`.

The UI pipeline at line 5854 matches the definition at line 118. It declares
dynamic blend constants (state 4), but both colour and alpha use source
alpha and one minus source alpha (factors 6 and 7). These factors mix pixels
using the source opacity and do not read a separate constant. The restart
check requires every declared dynamic state. Its recorded state lacked only
`restart::Blend` (0x10) at that check. This does not establish whether the
client omitted the command or tracking lost it.

Stencil history was intact at each proposal. The original diagnostic's
`stencilUnused=0` was the default before that check ran. It now reports
`unchecked`. Stencil proof loss at line 6145 belongs to another pass after
the world pass ended at 6125. Later checks, including descriptor bindings
and task 2.1's compatible LOAD pass, remain unverified live. No restart
was attempted at the UI boundary.

## Live recheck on 30 December 2026

The installed executable still requested the GUID and age below. All three
adjacent PDBs were checked again and none matched. The same debug messenger
names were present, with no command label or marker names. The comparison
uses operator labels, nearby images and command order. Local evidence is in
`out/boundary-redo/monitored.log` and `scene-2.bmp` through `scene-8.bmp`.
The images were requested separately and can be a few frames later.

The detector accepts the measured 63/128 pixel offset on both axes with
exact target dimensions. Given world evidence, a full 0–1 depth range and
resolved, disabled depth tests, depth writes and stencil tests, it distinguishes
the counted indexed batch from the direct draws with the same shaders that
survive hiding the HUD. It also recognises the earlier indexed screen draw
seen in combat. An unrecognised full-screen overlay makes the list unsafe.
The sky check includes the observed 1023/1024–1 range.

The numbers in the last two columns are log lines in present order.

| Operator label | Presents | Proposed cut | Independent checks |
| --- | --- | --- | --- |
| Login | 60–61 | None, no world evidence | Screen projection 617/876, no minimap |
| Water, portraits, glow off | 10828–10829 | Counted batch 18001/19092 | Screen projection 18015/19106, minimap 18045/19136 |
| Same water, glow on | 13829–13830 | No cut before copy. Reject late proposals 24859/25501 | Source transition 24830/25472, copy 24832/25474, ambiguous composite 24854/25496, minimap 24903/25545 |
| Camera turn, glow off | 20261–20262 | Counted batch 33680/34298 | Screen projection 33694/34312, minimap 33704/34322 |
| UI hidden | 22058–22059 | None, ambiguous direct draws 37301/37863 | No screen projection or minimap |
| Dummy, combat text and nameplate | 29282–29283 | Direct indexed draw 52450/53086 | Screen projection 52447/53083 immediately before the draw, minimap 52528/53164 |
| Indoors after resize to 1024 × 768 | 34853–34854 | Counted batch 63179/63648 | Screen projection 63193/63662, minimap 63203/63672 |
| Indoor Escape menu | 37395–37396 | Counted batch 67562/68083 | Screen projection 67576/68097, minimap 67586/68107 |

All ten glow-off proposals were at the first full-depth draw in the
corresponding world pass. No later world or sky draw was found. The terrain
lists printed at 18301 and 18319 were executed at 17337, before 18001.
The traces cannot establish which command first produced a visible UI pixel.
The glow copy still lacks a distinguishing signal before its source transition.
Suppress that path even if a later UI batch matches.

Thirteen in-world presents used three primary command buffers. Present 29282
used four, with an extra buffer upload at 52232. The relevant draws stayed
together in one primary, the third in that case and the second otherwise.
Both login presents used two primaries.

### Remaining blockers for task 3.3

- Eight of ten glow-off candidates had an unsafe journal. All eight had
  sky-band draws before the cut. For example, the draw at 17801 precedes
  the first unsafe report at 17804. Check coverage of sky draws in the
  active journal before changing effect timing. The two clean lists
  (34854 and 37396) had no such sky draw.
- **All ten** failed the independent restart check, including the clean
  lists at 63647 and 68082. The shared water path reported no compatible
  LOAD pass at 2587, before the first outdoor capture. LOAD preserves the
  existing image when drawing resumes. The trace does not identify which
  restart condition failed. Recheck live pass compatibility and state
  restoration without relaxing the preservation checks.
- The operator reported stock water and flickering shadows. At both glow
  settings the trace recorded caustic bounce without a Tideglass surface
  pass. The shadow passes alone cannot explain or exclude visible flicker.
  This run changed diagnostic decisions only and did not test a rendering fix.

## Client identity

On 29 December the installed `D:\Games\wow64\WowClient64.exe` had PE timestamp
`0x4a9c986e` and requested `WowClient64.pdb` with GUID
`5eeeb07f-6ed2-33c2-f3ac-c1844aa08bb2`, age 22. The adjacent symbol file
reported `b55394e0-cd79-44d6-ac4f-5f306587f54d`, age 321. Neither other
PDB matched. No symbol names from those files were used.

The executable contains the Vulkan debug messenger entry points but no
command label or marker entry point names. The capture layer does not trace
label calls. No independent client labels were available for this comparison.
This check cannot exclude dynamically constructed names.

## Historical observations at 2560 × 1440

Line numbers refer to the [plan's local logs](../plans/vulkan/vulkan-world-ui-boundary.md#evidence).
The candidate column gives the first matching draw command. Its count comes
from the GPU and may be zero. The screen projection maps pixels into drawing
coordinates with scale factors 2/2560 and 2/1440. The minimap uses a
236 × 236 region at (2295, 37). Both clues occur **after** the candidate.

| Glow | Present | Candidate | Screen projection | Minimap | Pass end |
| --- | ---: | ---: | ---: | ---: | ---: |
| Off | 1860 | 1281 | 1292 | 1319 | 1505 |
| Off | 1861 | 2882 | 2893 | 2920 | 3106 |
| Off | 4440 | 4774 | 4785 | 4812 | 4998 |
| Off | 4441 | 6397 | 6408 | 6435 | 6621 |
| On | 3540 | 938 | 947 | 971 | 1127 |
| On | 3541 | 2882 | 2891 | 2915 | 3071 |

With glow off, the depth range changes to 1–1 at line 4768 and a sky draw
follows at 4770. A cut at the preceding model would lose it. No later
scene-class draw or sky range appears between these candidates and pass end.
This does not rule out misclassified draws.

### Glow

At lines 916 and 2860 a barrier prepares the colour image for a transfer
read. A barrier orders image access and can change how the image will be
used. The destination preparation, image copy (918 and 2862) and glow
filters follow. No unique glow intent was established before the source
transition. A readback or intermediate copy can start the same way. Reject
the transition alone as a trigger and suppress an ambiguous frame when
switching to current-frame decisions.

### Command buffers

Each present has **three primary command buffers** across two submissions.
The first prepares resources, the second contains the world and UI sequence
and calls secondary lists, and the third contains further work. For example,
see glow off lines 971, 990 and 2517 and glow on lines 542, 561 and 2428.
Only the narrower assumption that one primary contains the relevant draws
holds in these samples. Do not treat completion of any primary as frame end.

## Live comparison

Local evidence is in `out/boundary-1.2/`. Each row covers two consecutive
presents. The English scene labels come from the operator and nearby images,
independently of the shader match. The image and trace requests can complete
on different frames. A pre-effect image can omit UI when the client composites
it later. The minimap and screen projection corroborate visible UI in the
command stream. Neither gives an exact first-pixel label.

| Scene and local image folder | Presents in first-run.log | Observation |
| --- | --- | --- |
| Before entering the world | 300–301 | Shader pair present, no world evidence or proposal. |
| Stormwind canal, glow on, world1 | 3420–3421 | Copy at 1803/3442, then glow and minimap at 1866/3505. No proposal. The pre-effect image excludes the HUD. |
| Same canal, glow off, world2 | 7560–7561 | Portrait, bars and minimap visible. Sky at 5648 before candidate 5652. Minimap at 5690/7282. Both missed. |
| Camera turned, UI hidden, hidden | 14100–14101 | No minimap or proposal. The pair persists at 9558/10559 with full depth and tests off. Direct draws at 9561/9563 survive hiding the UI. |
| Indoors after resize to 1024 × 768, menu | 29220–29221 | Building geometry at 12251, minimap at 12392/12829. Both summaries report no world evidence. |
| Indoor Escape menu, escape | 43980–43981 | Menu, portrait and minimap visible. Minimap at 13609/14095. Again no world evidence or proposal. |

All ten in-world frames used three primaries each. None logged an unsafe
decision or a proposal. Consequently there was no proposed cut to check
for later scene or sky draws. The two hidden frames rule out treating
the pair and rounded depth settings as proof of a visible HUD. The six
glow-off frames with visible UI were all missed. No rendering decisions
were changed.

The installed layer provided an independent combat reference in
`combat/northlight.vulkan.log`, presents 9000–9001. The image shows a
training dummy, nameplate, combat text and portraits. The minimap is at
2228/2759. This build did not emit detector decisions.

### Why the combat case fails

The second diagnostic build records the exact viewport, resolved tests,
shader identities and rejection reason before each observed draw.
In `second-run.log`, presents 4740–4741 (`dummy`, glow off), the player
attacked the same dummy. The image shows the nameplate, combat text and
portraits. Minimap regions at 1230 and 1870 corroborate the HUD.

- The viewport origin is **(0.4921875, 0.4921875)** for a 2560 × 1440
  viewport on a 2560 × 1440 target (970, 1152, 1162). The old log rounded
  this to (0, 0). The exact origin check in `BoundaryPipeline::beforeDraw`
  reports `full=0` for both building geometry and UI. The pass therefore
  ends with `world=0 proposed=0 unsafe=0` at 1513 and 2153. A zero unsafe
  flag alone cannot certify coverage.
- A screen projection at 1150 precedes a direct draw at 1153 using
  `e120ca3e3ec4864a/dc13e2c02ff42deb`. The expected pair is rejected
  at 1162, before an indirect draw. Accepting a subpixel offset alone
  would still risk placing effects after screen content. The trace cannot
  attribute a specific visible pixel to either command.
- With glow restored (`dummy-glow`, presents 22440–22441), the source
  transitions at 3005/3637 precede copies at 3007/3639, glow at 3028/3660
  and minimaps at 3119/3751. Again, no distinguishing pre-transition
  evidence was established. All four combat presents used three primaries,
  with the relevant draws in the second. No proposal or unsafe flag fired.

The scene matrix includes two different camera orientations, without
frame-by-frame labels during continuous motion. These observations support
rejection. They cannot validate a replacement or justify changing effect timing.
