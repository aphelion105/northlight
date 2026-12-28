# GPU cost of the Tideglass scenery search

**28 December 2026 · Baseline for the [new search data layout](../plans/tideglass-scenery-search-layout.PLAN.md)**

In the Ratchet harbour, searching the world scenery for reflections costs about **1.7 ms** of GPU time per frame.
Reflecting characters and creatures costs about 0.14 ms more. The plan stops if the scenery search costs less than
1 ms, so the work can continue.

## Results

GPU time in ms of the pass that traces the reflection rays, three runs per setting:

| Setting | Layer build | Run 1 | Run 2 | Run 3 | Mean | Max minus min |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Reflection source "World" | player | 2.456 | 2.731 | 2.666 | 2.617 | 0.275 |
| On-screen reflections only (`ReflectionProducer=0`) | player | 0.509 | 0.491 | 0.496 | 0.499 | 0.017 |
| Reflection source "World" | test | 2.348 | 2.341 | 2.367 | 2.352 | 0.026 |
| "World" without character reflections | test | 2.256 | 2.223 | 2.167 | 2.215 | 0.089 |

The log calls this pass `Tideglass actor reflection` with character reflections, `Tideglass static mirror`
without them and `Tideglass screen reflection` for on-screen reflections only.

GPU time of all Northlight passes together:

| Setting | Layer build | Mean ms | Range |
| --- | --- | ---: | --- |
| Reflection source "World" | player | 7.424 | 7.182 to 7.616 |
| On-screen reflections only | player | 5.208 | 5.042 to 5.346 |
| Reflection source "World" | test | 6.931 | 6.863 to 7.018 |
| "World" without character reflections | test | 6.731 | 6.591 to 6.878 |

How the ray pass time splits:

| Part | ms | Calculated from |
| --- | ---: | --- |
| On-screen trace | 0.50 | measured directly |
| Scenery search | 1.72 | "World" without character reflections (test build) minus on-screen reflections only (player build) |
| Character reflections in the ray pass | 0.14 | the two test build settings |

Drawing the characters for the reflection is a separate pass, `Tideglass actor mirror`. It costs 0.05 ms.
The scenery part also contains the check for ships, but the view has no ship.

## What this means for the next measurements

The plan keeps a new layout only if it saves at least 0.3 ms and more than the spread between runs. The player build
varied by 0.275 ms between runs with identical files, which is almost as much. Its mean was also 0.27 ms above the
test build's mean with the same settings. The cause is not known. Use more than three runs if a saving is close to
0.3 ms.

This view is cheaper than the Azeroth lake view in the plan, where the ray pass took 3.7 ms. The harbour has 327,071
boxes in its search data and the lake had 767,725.

## How it was measured

- Source: commit `a6f85b80`. GPU: RTX 3080, driver 621.01. Resolution: 2560x1440.
- Command: `scripts/benchmark_gameplay.py --case x64-vklayer --scene harbour --resolution 2560x1440 --render-profile
  --desktop private --effects 1 --evidence-family none --shared-settings <dir>`, plus the paths of the client, the layer
  package and the private adapter. The camera does not move. The runs went one at a time, with the settings alternated.
- Settings: `ReflectionResolution=75`, `ReflectionSceneryDetails=1`, `ReflectionProducer=3` for "World".
- The logs of the "World" runs show `source=world` and an active static mirror with `bytes=59374512` and
  `reach=528 of 528`.
- Only a layer built with `NORTHLIGHT_VKLAYER_GPU_FIXTURE` can turn off character reflections. That is the test build,
  compiled at `-O2`. A small wrapper around the benchmark script set `NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR=0` for the
  client, because the script removes `NORTHLIGHT_*` variables that are set outside it.

## Images for the before and after comparison

262 images of the reflection test cases were saved from the same commit: scenery, sources, fog clouds, sampling, slime,
actors, ships, underwater and budget. A second capture gave identical bytes for every image, so any difference
after a layout change comes from that change. The images are local files in `out/scenery-search/images-before`, with their
hashes in `images-before.json`. `out/scenery-search/capture_images.py <label>` makes a new set. Git ignores this folder.

## Result with two boxes per node (layout A)

The new layout gives the same images and a faster ray pass. In these first runs the saving did not clearly pass the
plan's rule, so the triangle data split (layout B) was measured on top of it before deciding.

Ten runs per build, old and new alternated, in the same harbour view with the player build. GPU time in ms:

| Ray pass | Old layout | New layout |
| --- | ---: | ---: |
| Mean | 2.402 | 2.103 |
| Median | 2.359 | 2.106 |
| Fastest to slowest run | 2.219 to 2.659 | 1.891 to 2.290 |

- The mean saving is 0.299 ms. The plan asks for at least 0.3 ms, and more than the spread between runs. The spread is
  about 0.44 ms.
- The saving is still not just noise. Some runs are slower in every pass, not only in the ray pass. Dividing the ray pass
  time by the time of all other passes in the same run removes most of that. The result is 0.496 to 0.554 with the old
  layout and 0.423 to 0.486 with the new one. The two ranges do not overlap, and the mean is 13% lower.
- All 262 images are identical before and after.
- The search data went from 59,374,512 to 58,066,224 bytes, and the reach stayed at 528 yards. 327,071 boxes became
  163,535 nodes.
- Building the new nodes takes about 12 ms for 650,000 boxes, on the background thread. This was timed on a generated
  set of triangles, because the log does not record the build time.
- The log never reported a tree deeper than the search stack.
- The logic tests and the `vklayer` test suite pass. The `gpu_vulkan` suite was not run.

## Result with the triangle data split (layout B)

Layout B stored vertex positions apart from normals and texture coordinates, so that the search read less memory. It
did not make the ray pass measurably faster, so it was removed. **Layout A stays.**

Ray pass in ms, same harbour view and player build, builds alternated:

| Build | Rounds | Mean | Fastest to slowest run |
| --- | ---: | ---: | ---: |
| Old layout | 10 | 2.482 | 2.232 to 2.650 |
| Layout A | 10 | 2.079 | 1.842 to 2.345 |
| Layouts A and B | 10 | 1.965 | 1.875 to 2.181 |

A second set of 15 rounds compared only A with A and B. Over all 25 rounds:

| Build | Mean | Fastest to slowest run |
| --- | ---: | ---: |
| Layout A | 2.057 | 1.842 to 2.345 |
| Layouts A and B | 2.021 | 1.875 to 2.235 |

- B was faster than A in 13 of 25 rounds, and by 0.04 ms on average. In the last 15 rounds alone it was not faster.
- A saved 0.40 ms against the old layout, more than the 0.3 ms the plan asks for. Single runs differ by up to 0.5 ms,
  so the saving is not larger than the spread. Dividing the ray pass time by the time of all other passes in the same
  run gives 0.502 to 0.554 for the old layout and 0.422 to 0.488 for A. These ranges do not overlap.
- With layout B, all 262 images were identical to the old ones, and the logic tests and the `vklayer` suite passed.
- No tests were run again after removing B. The source files are the same as in the commit with layout A.
- An earlier set of 30 runs is not counted, because another game was using the GPU during it.
