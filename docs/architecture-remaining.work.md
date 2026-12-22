The imported atmosphere now uses a D3D9 slice atlas for medium/light injection,
3D temporal history, parallel column integration and depth resolve. Its ownership,
cache invalidation and raymarch fallback are documented in [Volumetric fog](fog-volume.md).

The common consumer plan and capture entry are implemented foundations. Complete
full capture-inclusive CPU/GPU budgeting, compact
hot/cold packet storage, further normal replay elimination and measured queue/wait
improvements remain separate work. `WorldRenderer` coordinates pass order,
capture admission and publication across the GPU owners.

The GPU controller includes deferred captures/effects, while in-scene capture
remains outside that interval. The CPU controller does not cover all distributed
draw-hook work. These controllers do not prove a total Northlight budget.
Component tests and worker timings cannot establish game FPS or a 2–3 ms total.
That claim needs matched live routes with identical quality, output and current poses.