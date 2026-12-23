# Live client testing and performance measurement

## Live client

- Each launch overwrites `northlight-renderer.log` and, with the Vulkan layer, `northlight.vulkan.log`; copy them after each run you want to compare.
- To collect Vulkan layer traces, set `Diagnostics=1` before launch ([what it adds](../../docs/x64-vulkan-layer.md)).
- Each relaunch needs a manual login, so batch changes before rebuilding.
- Close the `WowClient64.exe` test client you launched without asking when rebuilding or relaunching: stop that specific PID (`Stop-Process -Id <pid>`),
  never by process name, and report what you stopped.
- Never scan the client's mapped GPU memory from the CPU unless necessary: it is device-local and a scan can stall the client for many seconds.
- The client overwrites `northlight-renderer.log` on launch; copy it after each run you want to compare.

## Performance A/B

- Match the view: park the character, do not move the camera, alternate baseline
  and candidate runs with identical settings (including `RenderProfile`).
- Do not judge by the client's Lua FPS (floor near 8 ms). Report the renderer's
  frame interval, GPU GameScene time or replay time per draw.
- A single A/B pair differing by less than about 1 ms is noise; repeat it.