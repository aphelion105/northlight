# D3D9 crowd128 idle-host checklist

Use this list to decide which D3D9 changes to enable by default on x64 and x86. Each unchecked item needs a fresh idle-host measurement. The December 2 captures are reference data. A successful fixture receipt alone establishes neither host idleness nor a performance win.

## Current hardware and desktop evidence

The x64 material-retention path is available through `--m2-material-runs`. Its independent GPU oracle passed on x64 and x86 for both stock shader pairs. The live x64 comparison recorded genuine reuse and sampler transitions. The x86 diagnostic measured actual CPU cycles and checked which refusals can move before geometry publication. Use the private Windows desktop for future game runs and give each A/B block a control on that same desktop. The release timing gates below remain open until the host is quiet. [Game results and validation](dx9-crowd128-material-ownership-20261202.md)

- [ ] Repeat x64 material retention with `--m2-material-runs` as A and `--m2-sampler-deltas` as B. Use the same release DLL and alternate A B B A with B A A B on RTX 4090. Record p50/p95, both material variants, changed sampler tuples, ordinary draws and restore failures.
- [ ] Repeat the x86 comparison with `--m2-early-normal-refusal` as B. Verify identical positive draws, mesh and constant-bank handoffs, image/depth output, Present timing and cost on successful calls. Repeat the resident-source and equal-depth fixtures once their Vulkan instance initializes. [RTX 4090 measurements](investigations/dx9-material-rtx4090-20261203.md)

## Before the first measurement

- [ ] Use the private Dalaran `crowd128` fixture, 128 actors, stationary camera, noon, 3840×2160, SDR, 1× MSAA, DXVK 3.2 and the same adapter. Keep effects, Material detail, command streaming, quality INI, graphics configuration, roster, driver and power plan fixed. Compare DLL hashes **within** an architecture. Verify game executable, assets, backend and configuration hashes within each A/B pair.
- [ ] Use one game instance and one benchmark at a time. Close other games and pause builds, test suites, GPU captures and background jobs before measuring. Record a short CPU/GPU idle baseline and concurrent processes before each block. Record unexpected activity during the marker. Invalidate an affected launch and repeat its pair. Early trials used the interactive desktop in the background. Use `--desktop private` for both arms of each new comparison.
- [ ] Build and stage the release baseline, candidate and diagnostic DLLs **before** timing. Save their SHA-256 hashes and the source revision/diff. Use the same cache warm-up policy for each fresh launch. Give each run a new output directory. The commands below identify the original local study wrappers and payloads. Run GUI-based wrappers inside an inactive Windows desktop. The checked-in benchmark accepts `--desktop private`. The [material retention report](dx9-crowd128-material-ownership-20261202.md) gives the direct commands for the current proxy.

```powershell
Set-Location .local/dx9-mrt-runs-dec02
$study = 'out/study2'
$batch = Get-Date -Format yyyyMMddHHmmss
```

The prepared release payloads are `out/study/runtime-{x64,x86}-base` and `out/study2/candidate-{x64,x86}`. The candidate narrows model-normal vertex-constant uploads. For GPU diagnosis, both modes use the baseline replay implementation with the physical-draw profiler. Its `out/study2/pixels-x64/build.json` receipt identifies the staged DLL, assets and quality INI. To rebuild from this study checkout before measuring, run `python -B out/study2/prepare_idle_profile.py` with the local replay candidate present. The helper temporarily selects the baseline replay source, runs `scripts/build_renderer.py --profile-symbols --x64`, restores the candidate and stages the payload.

## Measurement queue

| Done | Priority | Test | Runs and evidence |
|---|---|---|---|
| [ ] | 1 | Release before/after, x64 | Baseline A, sparse constant uploads B. Start with **A B B A**. Record per-launch Present p50/p95 in ms, complete frame count and average FPS. |
| [ ] | 1 | Release before/after, x86 | Same binaries by role, same scene and metrics. Start with **B A A B**. Run a second block if the direction changes or the difference is comparable to the spread of repeated A launches. |
| [ ] | 2 | Physical GPU draws, x64 | Run the target pair with timestamps only, then with passing-sample counts, twice each in alternating order. Match original VS `bc62083b7435826c` (`Diffuse_T1` variant 19) and PS `777239a63edea3a1`. Record every complete in-window native group with its frame, draw ordinal, vertices, index start, triangles, before/draw/after GPU time and CPU call time. Record fused/immediate counts alongside it. |
| [ ] | 2 | Resolve the historical **32–33 native draws** | Look for a fresh in-window frame with the same native count and triangle population. Record the two slowest draws, their share of native GPU time, and passing samples when available. `samplesKnown=0` means unavailable. If only 16–17 native draws recur, report them separately and retain the original 32–33 as unresolved at individual-draw granularity. If spikes persist, repeat the timestamps at 1920×1080 with otherwise identical settings and inspect matching geometry. A separate PID/swapchain-filtered GPU trace can check competing work or queue gaps. |
| [ ] | 2 | Engine phases, stock x86 | Sample only the fixture client's game thread for eight seconds inside the ten-second marker. Use low-frequency sampling and at least four baseline launches. Report visibility, animation, and draw-list construction separately. Keep lighting setup separate. For animation retain serial update, parallel-branch setup and worker-wait attribution. Save unidentified/other samples. Report sample counts, total seconds and estimated ms per complete Present, including the frame-count bracket. Compare each sampled run to an adjacent unsampled release control to quantify sampler overhead. |
| [ ] | 3 | CPU placement, x64 | On the 9950X3D, compare stock process affinity A to the 96 MiB L3 group B, A B B A. Use the **baseline release DLL** throughout. Verify the actual client PID/mask after world entry, before the marker and through its end. Archive `placement.json`. |
| [ ] | 3 | CPU placement, x86 | Repeat A B B A, with identical validation. Sample matched A/B phases separately if a quiet placement benefit repeats. Keep a process-placement result distinct from a renderer DLL improvement. |
| [ ] | 3 | Cost of vertex-constant uploads, both ABIs | In separate diagnostic launches run `diagbase` and `diagcandidate` on each ABI. Compare the same in-marker workload using `MODEL_NORMALS replay work` (`vertexWrites`, `vertexRows`) and `MODEL_NORMALS CPU phases` (`replaySubmitMs`). Record the extra driver-call count as well as rows saved. |

### Release measurements

```powershell
$orders = @{ x64 = @('baseline','candidate','candidate','baseline')
             x86 = @('candidate','baseline','baseline','candidate') }
foreach ($arch in 'x64','x86') {
    $i = 0
    foreach ($arm in $orders[$arch]) {
        $i++
        python -B "$study/run_trial.py" $arch $arm "sparse-$arch-$arm-$batch-$i"
        if ($LASTEXITCODE) { throw "Failed release trial $arch $arm $i" }
    }
}
```

### Diagnostic and placement commands

Run these blocks serially. The local wrappers use the prepared architecture-matched backend, a private fixture client, and a fresh output directory for each label.

```powershell
$i = 0
foreach ($mode in 'timed','pixels','pixels','timed') {
    $i++
    python -B "$study/run_trial.py" x64 $mode "split-x64-$mode-$batch-$i"
    if ($LASTEXITCODE) { throw "Failed x64 GPU capture $i" }
}
```

For the conditional resolution check, run `python -B "$study/run_trial.py" x64 timed "split-x64-timed-1080-$batch" 1920x1080`. Preserve the 4K control and compare frames with matched route populations.

For the x86 phase block, interleave low-rate samples with unsampled controls. The wrapper selects Very Sleepy's 32-bit main-thread sampler, sets its low polling rate for the capture, and restores its previous setting on exit. The stock executable SHA-256 for the address map is `99155d4d6ed4937a5ab1f5972d11e8605b986561b9f08686ab66af2c582194ec`. A different binary requires a verified address map.

```powershell
$labels = @()
foreach ($i in 1..4) {
    python -B "$study/run_trial.py" x86 baseline "sparse-x86-sampler-control-$batch-$i"
    if ($LASTEXITCODE) { throw "Failed x86 sampler control $i" }
    $token = "x86-A-s$batch$i"
    python -B "$study/low_sample.py" $token
    if ($LASTEXITCODE) { throw "Failed x86 sample $i" }
    $labels += "cache-$token"
}
python -B "$study/phases.py" @labels
if ($LASTEXITCODE) { throw 'Failed to classify sampled stacks' }
```

```powershell
foreach ($arch in 'x64','x86') {
    python -B "$study/cache_trial.py" "$arch-A-${batch}1" "$arch-B-${batch}1" "$arch-B-${batch}2" "$arch-A-${batch}2"
    if ($LASTEXITCODE) { throw "Failed placement trial for $arch" }
    foreach ($mode in 'diagbase','diagcandidate') {
        python -B "$study/run_trial.py" $arch $mode "registers-$arch-$mode-$batch"
        if ($LASTEXITCODE) { throw "Failed register diagnostics for $arch" }
    }
}
python -B "$study/results.py"
```

## Additional material experiments

- [ ] **Viewport writes on both architectures.** Compare the release baseline against the independently built viewport candidate at `515d9f0a`. Run from `.local/dx9-mrt-viewport-dec02`. Use `python -B out/viewport/study.py quiet x64 baseline idle01` and `python -B out/viewport/study.py quiet x64 candidate idle02`, then reverse the order with fresh labels. Repeat for x86. Use the same input and marker checks as the first release comparison. In separate diagnostic runs, extract `viewportWritesSkipped` and `fused` from `MATERIAL_M2_FUSION`. The two candidates (viewport writes and sparse registers) have separate payloads and controls.
- [ ] **Reusing material bindings between different index ranges.** The game-path candidate retains the pixel bank and changed stage-14 sampler settings. The GPU and mock checks passed and gameplay counters identified real reuses on variants 19 and 29. Repeat the release comparison on a quiet private desktop with the off/on controls above. Compare each release candidate with its own baseline payload.

## After the last measurement

- [ ] Require `result.json` with `status=PASS`, 128 actors, the expected focus and matching identities. Use only complete Present intervals between the fixture's start and done QPC markers. Require complete query coverage and reconcile the native span sum for GPU attribution. For stacks, check the exact executable/PID, sampler exit, interval inside the marker and frame bounds. For placement, also require the expected mask unchanged through the done marker. A wrapper exit code alone is insufficient.
- [ ] Archive per-launch `result.json`, `server.log`, `present-frame-times.csv`, relevant renderer log records, `world.sleepy`/`sampling.json`/`phases.json`, `placement.json`, load notes, input hashes and exclusions. Compare launch-level p50 and p95 in actual run order. Report each architecture separately. Require a repeatable frame-time improvement on both and inspect any p95 regression before enabling a candidate by default.
- [ ] Run correctness checks on the final candidate tree outside all timing windows. Run the constant-bank GPU output oracle on x86 and x64, the shader timestamp/coverage unit test, the source suite and the architecture suite. Check the Windows prepare-worker test explicitly if its earlier failure recurs. Keep PASS receipts against the final source tree.

```powershell
python -B "$study/verify_normals.py" x86 "$study/gpu-x86-$batch"
python -B "$study/verify_normals.py" x64 "$study/gpu-x64-$batch"
python tests/test_material_profile.py
python scripts/run_tests.py --suite source --strict --output "$study/source-$batch"
python scripts/run_tests.py --suite architecture --strict --jobs 1 --output "$study/architecture-$batch"
```

## Why these repeats matter

The archived x64 frames contained 32–33 native calls and 2.106–2.530 ms of GPU intervals. A later 4K frame contained 17 native calls. Two 60-triangle calls took 1.253 and 0.824 ms of the 2.130 ms physical total. Host time in all 17 calls summed to 0.020 ms. Other repeats moved draws to the immediate route. A GPU interval can include scheduling and dependency waits.

On stock x86, high-rate sampling placed 20–24% of sampled wall time in animation and substantially slowed the client. Two low-rate baseline captures had 150 samples combined and animation ranged from 1.4% to 9.4%. The existing placement-controlled release pair on x86 moved p50/p95 from 51.58/61.19 to 49.59/55.63 ms. One pair is insufficient to separate placement from run variation.

Three early register-upload launches overlapped the architecture suite: `sparse-x64-baseline-1`, `sparse-x64-candidate-1` and `sparse-x86-candidate-1`. Exclude them. Also exclude old placement runs without a verified mask through the done marker, captures missing their Present anchor, and the previous STALE architecture receipt. The constant-bank GPU oracle subsequently passed 40 cases with exact banks and pixels on each ABI. Repeat it against the final source revision if the candidate changes.
