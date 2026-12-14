# Vulkan lighting and native D3D9 compatibility on December 14

This check compares the [earlier Windows package](https://github.com/aphelion105/northlight/commit/fb9851daadfd342ce0b785ef808c3a9e6021b6e9) with the new 0.4.1 builds. The [package manifest](https://github.com/aphelion105/northlight/releases/download/v0.4.1/packages.json) identifies [`4dd7c6cf`](https://github.com/aphelion105/northlight/commit/4dd7c6cf165ea2087a65d5ad355151dcccc21f7c) as the source for all seven archives.

## Native D3D9 at 4K

The [stress route](../stress-route.md) visits ten scenes with 128 NPCs each. The 32-bit enGB client ran uncapped on system Direct3D 9 at 3840 × 2160, standard Quality and 1× sampling, on a Ryzen 9 9950X3D and GeForce RTX 4090. Each run used a separate staging folder, a background window, the same graphics settings and crowd roster, and no RenderProfile. The graphics and roster SHA-256 prefixes were `bfad74700766` and `86e6f0af8056`.

Gameplay FPS divides the frame count by the combined time in the ten gameplay windows. Route FPS includes loading and travel. Frame times come from the renderer. The recovery check requires a positive sample late in each applicable scene.

| Run | Gameplay frames | Gameplay FPS | Route FPS | P95 ms | P99 ms | Recovery |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Previous ZIP A | 16,047 | 168.82 | 141.34 | 11.52 | 29.20 | FAIL |
| Updated renderer A | 16,469 | 173.31 | 144.72 | 11.81 | 18.65 | PASS |
| Previous ZIP B | 15,504 | 163.11 | 134.47 | 12.50 | 22.82 | PASS |
| Final ZIP B | 16,074 | 169.12 | 143.26 | 12.12 | 19.79 | PASS |

Both previous runs used the ZIP from `fb9851da`. Previous A missed late shadow recovery at Elwynn and is excluded from a speed comparison. Both previous runs logged one world preparation failure. The two updated runs logged none.

Updated A used the Windows package built at `7f1434b0`. The final ZIP includes the Vulkan fixes and the test runner update. Both x86 DLLs have the same executable code (SHA-256 of the `.text` section begins `a97d211aa19b`). The read-only data differences are the source identity and build time. The seven other x86 payload inputs matched the previous ZIP byte for byte.

Across 32,543 gameplay frames the updated runs averaged **171.22 FPS**. In pair B, mean frame time changed from 6.13 to 5.91 ms. This 0.22 ms difference is within normal variation, and the timing of the memory guard also differed. These runs establish compatibility. They do not establish a speedup or meet the 240 FPS target.

### What the final Windows ZIP drew

Each effect column counts positive log samples in the gameplay window. A positive count establishes that the effect ran during the visit. It cannot establish continuous coverage. The guard column counts samples under the 32-bit memory limit. Point shadows and Forever fog depend on the scene.

| Stop | FPS | GI | AO | Shadows | Actors | Materials | Point shadows | Forever fog | Water draws | Underwater | Reflections | Guard |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| ratchet-sun | 91.5 | 109 | 109 | 109 | 109 | 109 | 109 | 109 | 104 | 0 | 98 | 0 |
| ratchet-rain | 152.9 | 181 | 181 | 181 | 181 | 181 | 119 | 181 | 181 | 0 | 181 | 0 |
| ratchet-dive | 182.5 | 217 | 217 | 217 | 217 | 217 | 0 | 217 | 217 | 217 | 217 | 0 |
| felwood-haze | 157.0 | 187 | 187 | 187 | 187 | 187 | 0 | 187 | 158 | 0 | 103 | 0 |
| elwynn-dawn | 77.7 | 87 | 92 | 84 | 84 | 92 | 84 | 92 | 0 | 0 | 0 | 92 |
| stormwind-night | 178.6 | 197 | 213 | 194 | 194 | 213 | 194 | 213 | 0 | 0 | 0 | 213 |
| searing-gorge-dust | 270.0 | 321 | 321 | 321 | 321 | 321 | 0 | 321 | 0 | 0 | 0 | 321 |
| valgarde-storm | 108.9 | 130 | 130 | 127 | 127 | 130 | 128 | 130 | 0 | 0 | 0 | 130 |
| icecrown-snow | 374.9 | 445 | 445 | 445 | 445 | 445 | 0 | 0 | 0 | 0 | 0 | 445 |
| ratchet-return | 97.4 | 116 | 116 | 115 | 115 | 116 | 116 | 116 | 0 | 0 | 0 | 116 |

The final run captured water draws and reflections at Ratchet and Felwood, including 217 underwater samples on the dive. In this run, 32-bit memory protection paused Tideglass in Elwynn and kept it paused through the return to Ratchet. The guard first reported 356 MiB of available address space with a largest free block of 251 MiB. The first trim queued 19.5 MiB for retirement. The renderer reported no unavailable water shaders. [Earlier water investigation](native-d3d9-effects-20261214.md)

## Stock x64 Vulkan in Dalaran

The `crowd8` fixture ran at 1280 × 720 with the experimental `Lights,Gi` switches and client shadow quality 0. On [`7f1434b0`](https://github.com/aphelion105/northlight/commit/7f1434b0a35a52ccd4da262e81a0d70983acb56b) the client exited before timing twice. A diagnostic build traced the access violation to point-shadow workers mutating the same scene cache. A worker could erase a piece while another worker was updating the tree.

[PR #85](https://github.com/aphelion105/northlight/pull/85) keeps a single 8 MiB cache per device and serialises its build step. Workers discover tiles and pack independent snapshots outside the lock. The GPU test verifies two different crops with four and two triangles and compares the final image with a serial run.

The packaged layer completed the scene. The log recorded 128 actor roots, 650 catalogue lights for bounce, 6 point-shadow slots and 424 valid probes on the first positive upload. Four caster requests exceeded the byte budget and one exceeded the triangle budget. Those lamps did not get new shadow maps. The first upload can be empty, so the activity message now waits for valid probes. Actor capture shows that the solver received their positions. The separate GPU fixture checks the effect of reflected light on pixels. Both lighting families remain opt-in.

## Image checks and limits

All 1,008 captures from the temporal merge test matched the earlier optimised reference byte for byte after decompression. The test compares 252 captures in each of two native D3D9 modes, DXVK and DXVK 2. Four Vulkan scenes with the experimental switches off also matched their reference images. These checks cover the tested scenes and render paths.

The strict runs passed 44 source tests, 89 architecture tests, 59 GPU tests, nine Vulkan layer tests, ten packaging checks and three installer checks. The architecture and Vulkan runs used the identical source tree at the head of PR #85. The shared probe worker preserved exact data for 2,744 probes over three windows.

We upgraded temporary installations from the previous 0.4.1 ZIPs. Both D3D9 installers retained edited Quality and water settings and a customised Vibrant preset. Restoring each backup recovered the original DLL. The stock Vulkan installer preserved its debug settings. The Windows ZIP also passed the live menu and Dalaran checks with both DXVK and DXVK 2. The Linux smoke test ran under Ubuntu on WSL. The macOS archive and launcher syntax were checked without running a Mac client.

Forcing the 32-bit system DLL for the separate shadow-transition check reproduced 48 deviations in the interior of the transition. Both endpoints passed. All three logs from the previous release, the Chomp update and the final build have the same SHA-256 prefix, `2bbf5be77e97`. The tolerances are unchanged. This extra native check remains open.
