# DXVK window colour workaround on Windows

Clean Windows x86 and x64 installations with the bundled DXVK 3.2 backend set
`DxvkEngineNameWorkaround=1` in the `[Renderer]` section of `northlight-renderer.ini`.
This fixes a white game window observed on an RTX 4090 while the renderer was
producing normal frames. Ratchet window captures with 128 NPCs verified the
scene and UI in both HDR10 and SDR on x86 and x64.

The same switch now covers the bundled DXVK 2.7.1. On an RTX 4090, both
2.7.1 and 3.2 selected a linear scRGB swapchain with Windows HDR enabled.
The old 3.x-only check skipped the workaround on 2.7.1. The affected window
had clipped highlights even though the renderer reported active HDR. The
Vulkan colour space in the log alone cannot verify the displayed colours.

For an existing client or a clean `dxvk2` install, set
`DxvkEngineNameWorkaround=1` under `[Renderer]` to enable it. Set it to `0` to
opt out. Restart WoW after changing it. The setting is independent of
`ExperimentalHDR`.

Separately, the native-Windows DXVK 3.2 path disables `VK_KHR_present_wait`
and `VK_KHR_present_wait2` features on NVIDIA adapters by default. This avoids
an observed indefinitely blocked driver present wait while the game is in the
background, at the cost of changing frame pacing. Set
`DxvkPresentWaitWorkaround=0` in `[Renderer]` and restart to opt out.

See `dxvk3-engine-name.ini.example` for the installed setting.

The selected, recognised DXVK backend's `GetProcAddress` import is redirected
after loading and before its first Direct3D factory call. The redirect intercepts
Vulkan instance creation and changes `VkApplicationInfo.pEngineName` from `DXVK`
to `Northlight`. All remaining application/instance parameters are forwarded.
The original DXVK DLL on disk and the system Vulkan loader are unchanged. No
driver profile, registry setting, administrator access, or external utility is
required. Other 2.x versions, native D3D9, legacy backends and Wine skip it.
The callback's owning Northlight module is pinned until process exit before its
address is installed. WoW unloads and reloads its D3D9 probe; leaving a callback
into an unloaded DLL caused the first test build's startup crash.

When eligible, Northlight appends `dxvk.allowFse = False` to its process-local
DXVK configuration, after existing inline assignments. Keep WoW windowed or
borderless and also set `dxvk.allowFse = False` in `dxvk.conf` for the off run.
The per-backend import redirection adds no per-frame work.

Expected log entries in `northlight-renderer.log`:

```
DXVK3 engine-name requested=1 eligible=1 wine=0 backend=dxvk version=v3.2
DXVK3 engine-name FSE forced=False process-config-applied=1
DXVK compatibility import status=active-module-pinned engine-name=1 present-wait=1
DXVK3 NVIDIA present-wait feature disabled type=1000248000
DXVK3 engine-name instance original=DXVK replacement=Northlight result=0
```

For the 2.7.1 backend the expected entries are

```
DXVK2 engine-name requested=1 eligible=1 wine=0 backend=dxvk2 version=v2.7.1
DXVK compatibility import status=active-module-pinned engine-name=1 present-wait=0
DXVK2 engine-name instance original=DXVK replacement=Northlight result=0
```

Compare 0 and 1 with otherwise identical configuration, restarting each time.
Check scene/UI colours, Alt+Tab out and back, Windows Magnifier while the game
is focused, and return from minimize. Readback tests cannot establish final
monitor colour accuracy or Magnifier usability; those need an interactive test.

References:
- https://github.com/doitsujin/dxvk/blob/v3.1.1/src/vulkan/vulkan_loader.cpp
- https://github.com/doitsujin/dxvk/blob/v3.1.1/src/dxvk/dxvk_instance.cpp
- https://github.com/doitsujin/dxvk/blob/v2.7.1/src/dxvk/dxvk_instance.cpp
- https://forums.developer.nvidia.com/t/windowed-vulkan-hdr-is-presented-through-the-sdr-path-when-vkapplicationinfo-penginename-is-exactly-dxvk/382517
