# Dalaran crowd128 physical draws and game-thread phases

## x64 GPU timestamps

Three private 4K sessions measured physical backend submissions inside each original shader-route interval. The target was skinned `Diffuse_T1` variant 19, VS `bc62083b7435826c`, PS `777239a63edea3a1`. All five rows passed the fixture and query coverage checks inside the ten-second marker. Totals are milliseconds.

| Launch/frame | Native calls / triangles | Before / physical / after (GPU) | Physical CPU | Slowest two physical draws (GPU) |
|---|---:|---:|---:|---:|
| 1 / 1397 | 16 / 960 | 0 / 0.0553 / 0.0010 | 0.0119 | 0.0092 / 0.0041 |
| 2 / 2032 | 17 / 964 | 0 / 0.0584 / 0 | 0.0086 | 0.0041 / 0.0041 |
| 2 / 2159 | 17 / 964 | 0 / 0.7096 / 0 | 0.0445 | 0.6318 / 0.0133 |
| 3 / 2159 | 16 / 960 | 0 / 2.8375 / 0.0010 | 0.0306 | 1.2472 / 0.8571 |
| 3 / 2286 | 17 / 964 | 0 / 2.1299 / 0 | 0.0202 | 1.2534 / 0.8243 |

On frame 2286, ordinals 4619 and 5065 accounted for 97.5% of the physical GPU interval. Both drew 60 triangles from index zero with 42 vertices. The median native draw took 0.0031 ms. The spikes are inside the backend GPU timestamps. Passing samples and queue evidence are needed to distinguish fragment work, synchronization and scheduling.

The original frame 2032 had 33 native draws (1,868 triangles), two immediate draws (eight triangles) and 236 fused draws. Frame 2286 above had 17 native draws (964 triangles), 16 immediate draws (904 triangles) and 236 fused draws. The original 32/33-draw captures retained only route totals. The five rows quantify a reproducible spike in a different native population. Preserve both populations when testing on the idle host.

## Stock x86 game thread

The private process used stock `Wow.exe` SHA-256 `99155d4d6ed4937a5ab1f5972d11e8605b986561b9f08686ab66af2c582194ec`. The external sampler recorded the main thread. Windows of complete Presents were joined to the sampler's bounded start time. Visibility covers the mapped world visibility/culling block. Animation and draw-list construction use separate sections of the M2 scene call. Lighting setup has its own row. Sampling a waiting main thread measures elapsed time and can include worker waits.

| Phase | Default placement, two low-rate captures, estimated ms/frame | 96 MiB L3 group, two low-rate captures, estimated ms/frame | Three high-rate captures, % sampled wall time |
|---|---:|---:|---:|
| Visibility | 0.74–0.75 | 0.71–0.72 | 1.3–1.5 |
| Animation | 2.98–3.02 | 3.20–3.24 | 20.0–24.0 |
| Draw-list construction | 2.63–2.66 | 1.44–1.45 | 6.5–7.8 |
| Lighting setup | 4.47–4.53 | 2.15–2.17 | 7.7–8.6 |

Default placement yielded 150 samples across 285–289 complete Presents in 16.19 seconds. Restricted placement yielded 153 across 294–297 Presents in 16.17 seconds. The narrow ranges reflect uncertainty about the **number of frames only**. Sampling variability is much larger. Animation ranged from 1.4% to 9.4% between the two low-rate default launches. The three high-rate captures yielded 1,615 samples and only 17–28 complete Presents per five-second capture. These establish stock execution paths but perturb pacing substantially. Animation runs inside the client. A D3D9 proxy change to constant uploads acts on downstream replay.

## Release experiments before idle-host replication

The constant-upload candidate splits dirty vertex-constant rows across a sufficiently large unused register gap. A D3D9 GPU fixture compiled from the candidate replay source passed 40 cases with byte-exact banks and pixels on each architecture. The two measured frame-time columns are successive game launches of the same ABI (ms).

| Experiment and ABI | Baseline p50 / p95 | Candidate p50 / p95 |
|---|---:|---:|
| Replay constant uploads, x64, second pair | 44.26 / 56.57 | 42.63 / 50.65 |
| Replay constant uploads, x86, second pair | 52.57 / 59.31 | 51.57 / 59.49 |
| CPU placement, x86, both masks verified through marker | 51.58 / 61.19 | 49.59 / 55.63 |
| CPU placement, x64 | Pending verified pair | Pending verified pair |

Three earlier register trials coincided with the architecture suite. Earlier placement observations lacked a full-marker mask check. Neither set contributes a before/after pair. The current evidence does not establish a repeatable frame-time win on both architectures. The experimental release DLLs, GPU receipts, phase captures, rejected-run reasons and a patch for the replay change are under `out/study2`. The next measurement block is recorded in `docs/dx9-crowd128-idle-checklist.md` in the primary checkout.
