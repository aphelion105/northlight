# Decisions: Tideglass scenery search layout

- 1.1: The actors-off runs used the harbour benchmark through a wrapper that adds `NORTHLIGHT_TEST_TIDEGLASS_ACTOR_MIRROR=0` to the client environment (`out/scenery-search/run.py --actors-off`), not a direct client launch on a lake view. Same view and settings as the other runs, and no manual login.
- 1.3: Speed was judged on ten alternated harbour runs per build, not three, because the saving was close to 0.3 ms. The log has no build time, so the node conversion was timed alone on generated triangles (`out/scenery-search/timing/t.cpp`).
- 2.1: Layout B removed: 0.04 ms over A across 25 alternated rounds (faster in 13). A stays: 0.40 ms saved, ratio ranges separate, though not above the raw run spread. User asked to remove B and to skip rerunning tests (sources equal commit a662126e). The planned 2.1 commit subject no longer applies.
