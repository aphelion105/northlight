# Northlight 0.3.218.11

**Prepared changes.** These fixes shipped in [0.3.218.12](release-0.3.218.12.md). There was no separate 0.3.218.11 download.

Capture/cache optimizations and a temporal-fog fix for moving foliage.

## Changes since 0.3.218.10

- Reuse geometry captures across disjoint VB/IB writes, proven geometry aliases
  and current-pose certificates. Reduce native-cache maintenance under entry pressure.
- Keep displacement height fields in DEFAULT GPU resources and release unused
  CPU float arrays after upload. Preserve exact CPU fallback and device Reset.
- Avoid redundant initialization of cold capture buffers while preserving their
  amortized growth. Keep declaration keys compact and select LRU victims without
  scanning the cache.
- Preserve attempted-material refusal keys for the whole frame allowance.
  Pointer collisions no longer spend repeated cold turns on the same failures
  and starve unrelated valid materials.
- Reject foreground fog history when the current sample is clear sky, preventing
  fog trails around animated trees and foliage.

Component measurements and their limits are documented in
[capture stages](../investigations/cpu-capture-stages-20261117.md),
[GPU height ownership](../investigations/cpu-gpu-ownership-20261117.md),
[pipeline buffers](../investigations/pipeline-buffers-20261117.md),
[material refusals](../investigations/cache-refusals-20261117.md) and
[fog history](../plans/shadows-and-tree-history-20261117.md).
These measurements cover individual components. Gameplay FPS depends on the scene.

## Download and update

[Download 0.3.218.12](https://github.com/aphelion105/northlight/releases/tag/v0.3.218.12) for the first published packages containing these changes, or install the [current release](https://github.com/aphelion105/northlight/releases/latest).

Close the client before updating. For 0.3.218.12, run `Install.cmd` on Windows,
`Install Northlight.command` on macOS, or `install.sh` on Linux.
For a manual renderer update, replace `d3d9.dll` and `northlight-assets.bin` together.
Use `SHA256SUMS.txt` to verify the downloaded files. Compact captures still require
the complete session folder, including `.capture-blobs`.
