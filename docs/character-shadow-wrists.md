# Character shadow gaps in the crypt

## Captured pose

Northlight diagnostic session `session-36124-28954000-0`, capture 1, shows
the character beneath a wall lamp at renderer frame 2712. The 1024 × 1024
directional actor depth image already has gaps at both wrists, the waist
and the boots. Session `session-17472-23995906-0`, capture 5, has a closer
view of the character and the same sequence of character draw sizes.

The native draw journal records shaders, declarations, primitive counts and
vertex constants. To recover the wrist geometry for frame 2712, match draws
40 and 41 to the two sections of geoset 401 in the installed
`Character/Scourge/Male/ScourgeMale01.skin`. Use the section's index range,
SKIN vertex lookup and palette indices with the positions and weights in
`ScourgeMale.m2`. Apply each draw's saved bone-to-view rows starting at c31.
The first lighting pass supplies the inverse view at c3 and the actor map
matrix at c68. The captured vertex shader uses four weighted bone indices.

| Native draw | Triangles | Bones used | Projected actor-map texels | Previously empty texels covered |
| --- | ---: | ---: | ---: | ---: |
| 40 | 65 | 6 | 26 | 15 |
| 41 | 55 | 4 | 30 | 9 |

These are two-sided CPU rasterizations over the recorded depth image. As
projection controls, all 219 covered texels of draw 34 and all 228 of draw
46 already contain recorded caster depth. Adding the missing wrist sections
connects the hands in the directional silhouette.

The saved local-light cube for slot 7 is usable and 234 ms old. Its source
is approximately 0.95 yards from the centre of draw 40. On its negative-Z
face, draws 40 and 41 cover 164 and 358 texels respectively with a projected
depth at least 0.0001 closer than the recorded depth. The cube has its own
update cadence. This comparison reconstructs the captured character pose
and does not establish a per-draw submission history for the older cube.

## Caster selection

The previous Quality threshold was 100 triangles per draw. In the D3D9
capture path, a proven single-bone section can bypass it. An articulated
wrist section can therefore disappear while its rigid weapon survives.
Both directional and local lights consume the selected replay geometry.
Increasing map resolution or changing the receiver filter leaves missing
triangles out of both projections.

Quality and Balanced now default to a zero section threshold. The existing
radius, capture budget, actor budget and material eligibility still apply.
The shared setting also reaches the source-linked Vulkan model gather,
including attached models. Performance retains its 180-triangle threshold.
Explicit overrides remain available.

## Installed Forever build

The local installation identifies build **1.60.1.71139**. Its configuration
requests four 2048-pixel cascades, cascade blending and soft shadows. The
graphics log records the SM6 shader family. Three shadow packages from the
installed CASC storage matched content hashes in this build's root and
matched the previously examined package bytes.

| FileDataID | SM6 package | Observed in the disassembly |
| --- | --- | --- |
| 2991129 | `shadowmap.bls`, vertex | Rigid and skinned input signatures, indexed transform loads, space for 256 three-row transforms. |
| 2990918 | `shadowmask.bls`, pixel | Cascade and virtual-shadow-map constants, comparison sampling of a texture array. |
| 3670277 | `lightbufferomnishadow.bls`, compute | An acceleration-structure input and a ray-traced shadow contract. |

Northlight already projects the current animated mesh into light space.
Restoring section eligibility uses that path for the wrists. The Forever
packages leave its CPU admission thresholds, active local-light branch and
in-game timings unknown. The earlier Northlight crowd fixture measured a
cost for retaining more sections. A same-route game comparison is needed
to quantify it on the current renderer. [Prior crowd measurements](shadows-and-tree-history-20261117.md#character-shadow-performance-gate-remains-open)
