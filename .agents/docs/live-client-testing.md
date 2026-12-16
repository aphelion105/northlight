# Live client testing and performance measurement

## Live client

- The client overwrites `northlight-renderer.log` on launch; copy it after each
  run you want to compare.
- Each relaunch needs a manual login, so batch changes before rebuilding.
- Never scan the client's mapped GPU memory from the CPU unless necessary: it is
  device-local and a scan can stall the client for many seconds.

## Performance A/B

- Match the view: park the character, do not move the camera, alternate baseline
  and candidate runs with identical settings (including `RenderProfile`).
- Do not judge by the client's Lua FPS (floor near 8 ms). Report the renderer's
  frame interval, GPU GameScene time or replay time per draw.
- A single A/B pair differing by less than about 1 ms is noise; repeat it.
