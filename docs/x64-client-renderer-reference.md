# WowClient64 (x64 Native Vulkan) Renderer Reference for External Layers

- **Target repository / branch:** `suprepupre/64wow`, branch `client-x64-universal`
- **Verified against source revision:** `7865424bafa16ea83de3657521a8d216f92c8526` (`WowClient64.exe` MSVC x64 C++17, `/Zp8`, `WOWDECOMP_ARCH_64=1`)
- **Cross-checks:** Every x64 byte offset and struct size below was verified directly against the C++ headers/sources and cross-checked against `WowClient64.pdb` and RTTI descriptors in the shipped x64 binary.

## Key Corrections and High-Value Findings Up Front

1. **A native 64-bit plugin ABI (`WXL`, ABI v1) is already live in `WowClient64.exe`** (`<exe_dir>\WXL\Modules\*.dll`) and unconditionally registers a `"wxl.water.v1"` C service exposing camera, matrices, viewport depth range, far clip, map ID, and lighting/fog (`WxlWaterLighting`). However, its per-frame callbacks are not wired yet, it omits weather/zone/interior-blend, and reading it from a Vulkan render thread races `gxRenderThread=1` unless snapshotted.
2. **No dynamic rendering (`vkCmdBeginRendering`) is used anywhere.** Every pass (shadow, world, upscale, FFX bloom, UI, present) uses classic `VkRenderPass`.
3. **Depth format is `VK_FORMAT_D24_UNORM_S8_UINT` (not `D32_SFLOAT_S8_UINT`), and stencil is completely unused** (`stencilLoadOp = DONT_CARE`, `stencilStoreOp = DONT_CARE`, `stencilTestEnable = VK_FALSE` everywhere).
4. **Two critical `PerDrawData` (160 B) corrections:**
   - `texIndices[4]` at `+0x80` packs **eight** 16-bit bindless heap indices (stages `0..3` in low 16 bits, stages `4..7` in high 16 bits).
   - Offset `+0x9C` (`156`, named `pad` in C++) is **live data**: it holds `shadowHighBaseOffset` (vec4 row base in Set 3 binding 1 for cascade shadow constants `c224..c255`).
5. **Two critical Set 3 binding 1 register-ring corrections:**
   - The `boneBaseOffset + N - 31` branch applies **only when `boneBaseOffset != 0`** (skinned M2). Whenever `boneBaseOffset == 0` (WMO, rigid M2, Terrain, DetailDoodad, Liquid), `N >= 31` reads `shadowBaseOffset + 17 + N`.
   - For `shadow_high` shaders (shadow-receiving M2 and WMO), `N >= 224` reads `shadowHighBaseOffset + (N - 224)`.
   - Blocks are variable-sized (`17`, `48`, `81`, up to `241`/`273` rows), not fixed at 273 rows.
6. **Camera on transports:** `CSimpleCamera::m_position` (`+0x10`) is **always world space**, even on boats, zeppelins, and vehicles. The trap is `CSimpleCamera::m_facing` (`+0x1C`): it is **parent/transport-local** whenever `CGCamera::m_relativeTo` (`+0xB8`) is non-zero! Always read orientation from `CWorldScene::viewMatrix`, `GxXform_View`, or virtual `CGCamera::Forward/Right/Up()`.
7. **Three distinct sun directions exist:** shading `DNInfo::m_light1.m_dir` (nearly fixed azimuth 225 deg, points downward), shadow-map `CShadowCache::s_sunDir` (steepened Z via `max(dir.z * 5.0, -1.2)`), and the moving visual sun disc `DayNight::g_planets.m_sun.m_position`.
8. **All `/* 00xx */` comments in decompiled headers are original 32-bit `Wow.exe` offsets**, NOT x64 offsets. Every pointer, vptr, and container shifts x64 layouts.
9. **Math / color conventions across the entire client:**
   - World coordinates: right-handed Z-up (`+X` North, `+Y` West, `+Z` Up), units = **yards**.
   - `C44Matrix` (`0x40` B): row-major 16 floats `a0..a3, b0..b3, c0..c3, d0..d3` with **row-vector multiplication (`v * M`)**. Translation is in row `d` (`+0x30..+0x38`).
   - `CImVector` (`0x04` B): `{ uint8_t b, g, r, a; }` (BGRA, `0xAARRGGBB` little-endian `uint32_t`).

---

## 1. Supported Access

### 1.1 Existing plugin, addon, scripting, or debug interfaces exposing renderer state

- **Answer:**
  1. **Built-in native 64-bit DLL module system (`WXL`, ABI v1) - live in `WowClient64.exe`:**
     - Unconditionally initialized during startup (`WoW/Source/Client.cpp:1830-1833`: `wxl::InitModules()`, `wxl::equip::Init()`, `wxl::api::RegisterWaterHost()`, `wxl::api::LoadModules()`) and unloaded in `BeginCloseGame()` (`Client.cpp:1872`).
     - `Engine/Source/WXLApi/ModuleLoader.cpp` scans `<exe_dir>\WXL\Modules\*.dll` in case-insensitive filename order, gated by `<exe_dir>\WXL\WXLSetup.ini` (`[Modules]` `Enabled=1`, `Disable=name1,name2`). It validates `IMAGE_FILE_MACHINE_AMD64` (`0x8664`), loads via `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)`, and resolves three unmangled `extern "C"` exports on the DLL:
       - `uint32_t WxlModuleAbiVersion(void)` (must return `WXL_ABI_VERSION` = `1u`)
       - `int WxlModuleInit(const WxlApi* api, WxlModuleInfo* info)` (return `0` to stay loaded)
       - `void WxlModuleShutdown(void)` (optional)
     - **Registered renderer-state service `"wxl.water.v1"` (`WXL_SERVICE_WATER`):** Registered unconditionally even when Native Vulkan is active (`Client.cpp:1832`). Fetch via `api->getService("wxl.water.v1", &size)`.
       - `WxlWaterService` (`Engine/Source/WXL/Sdk/wxl_water_api.h:88-119`, `sizeof = 0x80` on x64):
         - `+0x00` `uint32_t structSize` (+4 B pad)
         - `+0x08` `d3dDevice()` (returns `nullptr` on Native Vulkan)
         - `+0x10` `cameraInLiquid()`
         - `+0x18` `readGxMatrices(float view[16], float projection[16])`
         - `+0x20` `readSceneMatrices(float view[16], float projection[16])`
         - `+0x28` `readViewportDepthRange(float* minZ, float* maxZ)`
         - `+0x30` `readCamera(float position[3], float target[3])`
         - `+0x38` `clientFarClip()`
         - `+0x40` `mapId()`
         - `+0x48` `readLighting(WxlWaterLighting* out)`
         - `+0x50` `describeLiquid(...)`
         - `+0x58` `settingsBankIdentity(...)`
         - `+0x60` `transparentLiquidsQueued(...)`
         - `+0x68` `forEachUnitInLiquid(...)`
         - `+0x70` `clientRippleGate()`
         - `+0x78` `setCallbacks(const WxlWaterCallbacks*)`
       - `WxlWaterLighting` (`wxl_water_api.h:27-47`, `sizeof = 0x84`, all 4-byte fields, packed BGRA colors):
         - `+0x00` `float dayFraction`, `+0x04` `float sunPosition[3]`, `+0x10` `float moonPosition[3]`, `+0x1C` `float skyCenter[3]`
         - `+0x28` `float sunDayStart` (`0.2013889f`), `+0x2C` `float sunDayEnd` (`0.9236111f`)
         - `+0x30` `uint32_t fogColor`, `+0x34` `float fogStart[2]` (`[0]` exterior, `[1]` interior), `+0x3C` `float fogEnd[2]`
         - `+0x44` `uint32_t sunColor`, `+0x48` `uint32_t directColor`, `+0x4C` `uint32_t ambientColor`
         - `+0x50` `float zoneFogDistance`, `+0x54` `float stormBlend`, `+0x58` `int32_t screenEffectLightSlot`
         - `+0x5C` `uint32_t skyColors[6]`, `+0x74` `uint32_t riverColors[2]`, `+0x7C` `uint32_t oceanColors[2]`
       - **Current limitations of `"wxl.water.v1"`:**
         1. Missing fields: does NOT expose weather type/intensity (`World::s_weather`, only `stormBlend`), zone/subzone/area IDs (only `mapId`), `m_interiorFogBlend`, `m_fogInterior.m_color`, or `fogDensity` exponent.
         2. Frame/render hooks are not wired yet: `wxl::waterhooks::*` (`Engine/Source/WXL/WaterHooks.h`) have zero call sites outside `WaterHost.cpp`. `wxl::events::EmitIfAny` is currently only emitted for `OnM2SkinFinalize`, `OnModelLoadPre`, and `OnModelLoad` (`Engine/Source/Model2/M2Shared.cpp:1172,1866,1926`). `OnUpdate`, `OnEndScene`, `OnWorldEnter`, `OnWorldLeave`, `OnDeviceLost`, and `OnDeviceReset` are defined in `wxl_api.h` but not emitted yet.
         3. Threading hazard under `gxRenderThread=1` (default): `WaterHost.cpp` reads live main-thread globals directly, so calling it from Vulkan's `RenderThread` races Frame N+1 main-thread writes against Frame N command recording.
  2. **Other built-in interfaces (none expose live 3D renderer state to external code):**
     - `FrameDrawCapture` (CVar `gxVkFrameCapture`, `Engine/Source/Gx/CGxDeviceVulkan/FrameDrawCapture.h`): one-shot diagnostic text dump to `Logs/vk_frame_capture_*.txt` listing draw calls, pipelines, shaders, textures, and flags; no camera/fog/sun/weather data.
     - `AwesomeWotlk` (`WoW/Source/Ui/AwesomeWotlk/`): CVars, ActionCam, NamePlates, ChatBubbles, UI `FrameCapture.cpp` (UI PNG capture only).
     - Lua (statically linked LuaJIT `ThirdParty/LuaJIT/src/lua51.lib`): standard 3.3.5a APIs only (zone text, server `GetGameTime`, camera controls); no matrices, fog, sun, or weather intensity.
     - PE exports: `WowClient64.exe` defines no `__declspec(dllexport)` or `.def` exports.
- **Where:** `Engine/Source/WXL/Sdk/wxl_api.h`, `Engine/Source/WXL/Sdk/wxl_water_api.h`, `Engine/Source/WXLApi/ModuleLoader.cpp`, `Engine/Source/WXLApi/ApiTable.cpp`, `Engine/Source/WXLApi/WaterHost.cpp`, `WoW/Source/Client.cpp:1830-1833, 1872`.
- **Stability:** Very high for `WxlApi` / `WxlWaterService` (explicitly designed as an append-only, `structSize`-versioned plain-C ABI). Low for internal debug tools like `FrameDrawCapture`.
- **Finding it in the binary:** Search `.rdata` for `"wxl.water.v1"`, `"WxlModuleAbiVersion"`, `"WxlModuleInit"`, `"WxlModuleShutdown"`, `"WXL\\Modules"`, `"WXLSetup.ini"`. Cross-referencing `"wxl.water.v1"` lands directly on `wxl::api::RegisterWaterHost()` and the static `WxlWaterService` function-pointer table, whose tiny getter functions directly reference `CWorldScene::viewMatrix`, `CWorldScene::projMatrix`, `CWorldScene::s_activeWorldView`, `CWorldScene::camTarget`, `DayNight::g_dnInfo`, `DayNight::g_planets`, `World::s_farClip`, and `g_theGxDevicePtr`.

### 1.2 Least invasive hook point to publish a per-frame versioned state struct

- **Answer:**
  - World-frame execution order on the main thread:
    1. `ScrnPaint()` -> `CSimpleTop::PaintScreen()` -> `OnLayerRender()` -> `CGWorldFrame::RenderWorld()` (`WoW/Source/Ui/WorldFrame.cpp:2597`).
    2. `CGWorldFrame::OnWorldUpdate()` (`WorldFrame.cpp:2328`): updates `CGCamera` (`:2369`, `SetupWorldProjection :2375`), `UpdateDayNight` (`:2376`), and `CWorld::Update` (`:2566` -> `CWorldScene::LocateViewer3()`, `DayNight::Update()`, `World::s_weather->Update()`, `CMap::QueryAreaId()`).
    3. `CGWorldFrame::OnWorldRender()` (`WorldFrame.cpp:1911`): sets world viewport `[0, 0.94]` (`:1968`), calls `CWorld::Render()` (`:1986`) -> `CWorldScene::Render()` (`WoW/Source/WorldClient/CWorldSceneRender.cpp:74`).
    4. Inside `CWorldScene::Render()`:
       - Lines `200-205`: `CWorldScene::BuildViewMatrices(...)` finalizes `CWorldScene::viewMatrix`, `projMatrix`, `GxXformView`, `m_projection`, `m_projNative`, and `HiZSetPrevViewProj`.
       - Line `220`: `CShadowQuery::Update()` computes shadow cascades and records shadow maps.
       - Line `223`: `CWorldScene::ApplyFogState()` applies final exterior/interior/underwater fog.
       - Line `224+`: `ParallelReplayBegin()` and world draw submission start (`RsPop()` is not called until line `277`).
  - **Best single hook point:** **`CWorldScene::Render()` in `WoW/Source/WorldClient/CWorldSceneRender.cpp` immediately after line 223 (`CWorldScene::ApplyFogState();`)**.
    - At that exact point, every requested field is final for Frame N and not yet popped: camera world position/target/FOV/near/far, `CWorldScene::viewMatrix` & `projMatrix`, `m_projection` & `m_projNative`, viewport depth range, `DayNight::g_dnInfo` (sun/moon/sky/ambient/direct/fog/interiorFogBlend/stormBlend), `World::s_weather`, map/zone/subzone/WMO group IDs, liquid status, and shadow matrices.
    - Note: `CWorldScene::Render()` only runs when in-world (not on login/character select). If glue screens need a heartbeat, publish an `inWorld=0` flag at `CGxDeviceVulkan::ScenePresent()`.
  - **Recommended publication pattern (safe under `gxRenderThread=1`):** Snapshot the versioned POD struct (`structSize`, `version`, `frameSerial`) after line 223 into a small `kFramesInFlight`-indexed ring (or attach it to `RenderPacket` keyed by `frame::Serial()` in `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/AsyncRenderThread.hpp:123-150`) and expose a read function via a WXL service (e.g. `"wxl.frame_state.v1"`). That eliminates Frame N / Frame N+1 tearing between MainThread and Vulkan's `RenderThread`.
- **Where:** `WoW/Source/WorldClient/CWorldSceneRender.cpp:200-224`, `WoW/Source/Ui/WorldFrame.cpp:1968-1986, 2328-2570, 2597-2623`, `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/AsyncRenderThread.hpp:123-150`.
- **Stability:** Very high for `CGWorldFrame::RenderWorld` -> `CWorldScene::Render` (core stock 3.3.5a control flow). Low for `RenderPacket` internals (custom Vulkan code that changes frequently).
- **Finding it in the binary:** Locate `CGWorldFrame` vtable via MSVC RTTI `.?AVCGWorldFrame@@` -> `OnFrameRender` queues `CGWorldFrame::RenderWorld` -> calls `OnWorldRender` -> `CWorld::Render` -> `CWorldScene::Render` (identifiable by `GxSceneClear`, `CShadowQuery::Update`, and `DayNight::RenderSky`).

### 1.3 Self-integrity checks, injected DLL detection, Vulkan layers, and `version.dll` proxy

- **Answer:**
  **There is NO general anti-injection, anti-overlay, anti-Vulkan-layer, or `version.dll` proxy detection or blocking.** Implicit Vulkan layers, `VK_INSTANCE_LAYERS`, WXL DLLs, ReShade64, and `version.dll` proxies all work. Two specific technical constraints apply:
  1. **`OsValidateFunctionPointer` (`Engine/Source/Os/Win64/System.cpp:354-364`):** Computes `WowClient64.exe`'s own `.text` bounds (`OsFindTextSectionBounds`, lines `331-351`) and calls `SErrDisplayAppFatal("Invalid function pointer: %p")` if a checked callback lies outside `.text`.
     - Actively enforced on **CVar callbacks** (`Engine/Source/ConsoleBase/ConsoleVar.cpp:408, 453, 477`) and **Console command handlers** (`WoW/Source/Console/ConsoleClient.cpp:963`).
     - *(Note: `Engine/Source/lua-5.1/src/ldo.c` references `OsValidateFunctionPointer`, but `Engine/Source/lua-5.1/CMakeLists.txt` does NOT compile `ldo.c` - it compiles only `lmemPool.cpp` and `LuaBlizzardShim.cpp` and links `ThirdParty/LuaJIT/src/lua51.lib`.)*
     - Does NOT affect Vulkan layers, `version.dll` proxies, or WXL modules unless external code registers its own function pointer directly into WoW's CVar or console tables.
  2. **`vulkan-1.dll` is pinned to System32 (`Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Loader.cpp:40-68`):**
     - Loaded via `LoadLibraryExA("vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)`. A drop-in `vulkan-1.dll` proxy placed next to `WowClient64.exe` is **ignored**.
     - Standard Vulkan layers (both implicit registry layers and `VK_INSTANCE_LAYERS`) work normally: `Loader.cpp:51-55` resolves `vkCreateInstance` and all device/instance entry points through `vkGetInstanceProcAddr`. `Vulkan/Context/Instance.cpp:48-127` only requests `VK_LAYER_KHRONOS_validation` when env var `GX_VULKAN_VALIDATION` is set; otherwise `enabledLayerCount = 0`, and it never enumerates or blocks implicit layers.
  3. **`version.dll` proxy works cleanly:**
     - `Engine/Source/Os/CMakeLists.txt:30` links `version.lib` (static PE import `VERSION.dll`), and `Engine/Source/BlizzardCore/Source/System/Version/Win64/Version.cpp:15,36,57` calls plain `LoadLibraryA("version.dll")`. There are zero calls to `SetDllDirectory*` or `SetDefaultDllDirectories`, and no signature/hash checks on `version.dll`.
  4. **Warden (`WoW/Source/Game/GameClient/Win64/WardenClient.cpp`):**
     - Emulated/spoofed for x64: `MEM_CHECK` reads from a clean 32-bit `Wow.exe` shadow image on disk (`s_shadowImage`, lines `376-558`), NOT live `WowClient64.exe` memory. `PAGE_CHECK`, `DRIVER_CHECK`, `MODULE_CHECK`, and `PROC_CHECK` return `0xE9` (`STATUS_NOT_FOUND`, lines `1699-1744`). The Warmane `1051` module-list handler (`:2778-2902`) filters out any module outside `\SysWOW64\` and any module matching `vulkan`, `vk_`, `dxgi`, `d3d11`, `d3d12`, `hook`, `inject`, `overlay`, `64`, etc.
  5. **BotCheck / SRP6 checksum / Scan.dll / Diagnostics:**
     - `WoW/Source/Win64/BotCheck.cpp` functions are no-op stubs (a 1-byte `0xE9` check on `OsValidateFunctionPointer` simply returns early).
     - Login SRP6 executable checksum (`OsVersionHash.cpp:469-578`) hashes `Wow.exe` (preferring 32-bit `Wow.exe` on disk), `DivxDecoder.dll`, and `unicows.dll` only.
     - `LogDiagnostics.cpp:121-127` and `MachineState.cpp:983` only log DLL paths for crash/session diagnostics and never block.
- **Where:** `Engine/Source/Os/Win64/System.cpp:331-364`, `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Loader.cpp:40-68`, `Vulkan/Context/Instance.cpp:48-127`, `Engine/Source/Os/CMakeLists.txt:30`, `WoW/Source/Game/GameClient/Win64/WardenClient.cpp:376-558, 1699-1744, 2778-2902`, `WoW/Source/Win64/BotCheck.cpp`.
- **Stability:** High. `OsValidateFunctionPointer` and `LOAD_LIBRARY_SEARCH_SYSTEM32` for `vulkan-1.dll` are deliberate design choices unlikely to change.
- **Finding it in the binary:** Strings `"Invalid function pointer: %p"`, `"vulkan-1.dll"`, `"vkGetInstanceProcAddr"`, `"GX_VULKAN_VALIDATION"`, `"version.dll"`; PE Import Directory lists `VERSION.dll` directly.

---

## 2. Camera and World State

### 2.1 Active camera, view matrix, and projection matrix

- **Answer:**
  **Two critical engine conventions to know before reading any matrix:**
  1. **Camera-relative Gx view matrix:** `CSimpleCamera::SetGxProjectionAndView` calls `GxuXformCreateLookAtSgCompat(C3Vector(0,0,0), this->Forward(), this->Up(), view)`. Therefore **`g_theGxDevicePtr->m_xforms[GxXform_View]` is rotation-only (`d0 = d1 = d2 = 0`)**. World draws subtract `CWorldScene::s_activeWorldView` from object transforms. In contrast, **`CWorldScene::viewMatrix`** and **`CM2Scene::m_view`** call `.Translate(-camPos)` and hold the **full world-to-view matrix**.
  2. **Save/restore around `RenderWorld`:** `CGWorldFrame::RenderWorld` saves `g_theGxDevicePtr->m_projection` and `GxXform_View` at entry and restores UI orthographic matrices at exit (`WorldFrame.cpp:2602-2621`). Outside the world pass, `CGxDevice` holds UI matrices; **`CGCamera`**, **`CGWorldFrame::m_viewProjection`**, **`CWorldScene::viewMatrix` / `projMatrix` / `s_viewProjMatrix`**, and **`CM2Scene::m_view` / `m_viewInv`** keep the world camera/matrices for the whole frame.
  3. **Projection Z range:**
     - `CGxDevice::m_projection` (`+0x1028`) and `CWorldScene::projMatrix` are produced by `GxuXformCreateProjection_Exact(FOV() * 0.6f, aspect, nearZ, farZ, proj)` -> **OpenGL NDC depth `[-1, 1]`** (`c2 = (near+far)/(far-near)`, `d2 = -2*near*far/(far-near)`, `c3 = 1`, `d3 = 0`). Vertical FOV in radians is `FOV() * 0.6f`.
     - `CGxDevice::m_projNative` (`+0x1068`) is computed in `CGxDeviceVulkan::XformSetProjection` (matching D3D9), remapping depth to **`[0, 1]`** (`c2 = far/(far-near)`, `d2 = far*near/(near-far)`). `CShaderEffect::UpdateProjMatrix()` transposes `m_projNative` into vertex constants `c2..c5`.

  **Global entry points and exact x64 layouts:**
  1. **`CGWorldFrame* CGWorldFrame::s_currentWorldFrame`** (`WoW/Source/Ui/WorldFrame.cpp:152`)
     - `CGWorldFrame : public CSimpleFrame` (`sizeof = 0x8CE8`):
       - `+0x0510` `CRect m_viewportDDC` (`0x10`)
       - `+0x0520` `CRect m_viewportNDC` (`0x10`)
       - `+0x0530` `C44Matrix m_viewProjection` (`0x40`) - rotation-only `GxXform_View * m_projection` (OpenGL `[-1,1]` Z, no `-camPos` translation)
       - `+0x8CD8` `CGCamera* m_camera` (`0x08`) - returned by `CGWorldFrame::GetActiveCamera()`
  2. **`CGCamera : public CSimpleCamera`** (`WoW/Source/UIUtil/CSimpleCamera.h`, `Camera.h`)
     - `CSimpleCamera` (`sizeof = 0x50`):
       - `+0x0000` vtable ptr (`0x08`) - slots: `[0] FOV()`, `[1] Forward()`, `[2] Right()`, `[3] Up()` (destructor is non-virtual)
       - `+0x0008` `CM2Scene* m_scene` (`0x08`) - model-camera scene only (not `World::s_m2Scene`)
       - `+0x0010` `C3Vector m_position` (`0x0C`) - **world-space camera position (yards)**
       - `+0x001C` `C33Matrix m_facing` (`0x24`) - rows: `a0..a2`=Forward, `b0..b2`=Right, `c0..c2`=Up (**parent-local when `m_relativeTo != 0`**, see 2.2)
       - `+0x0040` `float m_nearZ` (`0x04`)
       - `+0x0044` `float m_farZ` (`0x04`)
       - `+0x0048` `float m_fov` (`0x04`) - effective `CGCamera::FOV()` = `clamp(m_fov + m_targetFov, 0.0f, 3.1241393f)`
       - `+0x004C` `float m_aspect` (`0x04`)
     - `CGCamera` (`sizeof = 0x348`):
       - `+0x0050` `CM2Model* m_model` (`0x08`)
       - `+0x0060` `HOBJECT m_modelCameraHandle` (`0x08`) - `CCamera*` during cinematics/model cameras only
       - `+0x00A0` `WOWGUID m_targetGUID` (`0x08`)
       - `+0x00B0` `uint32_t m_state`, `+0x00B4` `uint32_t m_flags`
       - `+0x00B8` `WOWGUID m_relativeTo` (`0x08`) - non-zero on transports/vehicles (see 2.2)
       - `+0x0130` `float m_distance`, `+0x0134` `m_yaw`, `+0x0138` `m_pitch`, `+0x013C` `m_roll`
       - `+0x0150` `float m_targetFov` (`0x04`)
       - `+0x01DC` `C3Vector m_targetPosition` (`0x0C`)
       - `+0x02B8` `int32_t m_underwater` (`0x04`)
       - `+0x0340` `CVehicleCamera_C* m_vehicleCamera` (`0x08`)
  3. **`CGxDevice* g_theGxDevicePtr`** (`Engine/Source/Gx/CGxDevice/CGxDevice.h:466`; thread-local `CGxDevice::s_tlsDeviceOverride` is used on parallel capture worker threads)
     - `CGxDevice` (`sizeof = 0x3BA8`; `CGxDeviceVulkan` `sizeof = 0x5D68`):
       - `+0x0000` vtable ptr (`0x08`)
       - `+0x0250` `EGxApi m_api` (`0x04`; `GxApi_Vulkan = 6`)
       - `+0x1010` `CBoundingBox m_viewport` (`0x18`: `minX, maxX, minY, maxY, minZ, maxZ`)
       - `+0x1028` `C44Matrix m_projection` (`0x40`, OpenGL `[-1,1]` Z)
       - `+0x1068` `C44Matrix m_projNative` (`0x40`, Vulkan/D3D `[0,1]` Z)
       - `+0x10A8` `CGxMatrixStack m_xforms[11]` (`11 * 0x118 = 0xC08`; `World = 8` at `+0x1968`, `Projection = 9` at `+0x1A80`, `View = 10` at `+0x1B98`)
       - `+0x25E8` `CGxApiLight m_lights[4]` (`4 * 0x48 = 0x120`)
       - `+0x28B8` `uint32_t m_appMasterEnables` (`0x04`)
       - `+0x2AE0` `TSFixedArray<CGxAppRenderState> m_appRenderStates` (`0x10`)
       - `+0x3BA4` `bool m_inShadowPass` (`0x01`)
     - `CGxMatrixStack` (`Engine/Source/Gx/CGxMatrixStack.h`, `sizeof = 0x118`):
       - `+0x0000` `uint32_t m_level` (`0..3`), `+0x0004` `int8_t m_dirty` (+3 B pad)
       - `+0x0008` `C44Matrix m_mtx[4]` (`0x100`) - active matrix is at `+0x08 + 0x40 * m_level`
       - `+0x0108` `uint32_t m_flags[4]` (`0x10`, `F_Identity = 0x1`)
  4. **World-space static globals (`CWorldScene` & `World::s_m2Scene`):**
     - `C3Vector CWorldScene::s_activeWorldView` (world-space camera pos, returned by `World::GetCamPos()`)
     - `C44Matrix CWorldScene::viewMatrix` (full world-to-view including `.Translate(-s_activeWorldView)`)
     - `C44Matrix CWorldScene::projMatrix` (copy of `m_projection`, OpenGL `[-1,1]` Z)
     - `C44Matrix CWorldScene::s_viewProjMatrix` (`viewMatrix * projMatrix`)
     - `CM2Scene* World::s_m2Scene` (`sizeof = 0x640`): `+0x00D8` `C44Matrix m_view` (full world-to-view), `+0x0118` `C44Matrix m_viewInv` (view-to-world; row `d` = world camera pos), `+0x01D0` `C3Vector m_cameraPos`.
     - *(Note: `CCamera` in `Engine/Source/Services/CameraInt.h`, `sizeof = 0x2A8`, is only used for M2 cinematics and `CSimpleModel` UI scenes, not the normal player camera.)*
- **Where:** `WoW/Source/Ui/WorldFrame.h/.cpp`, `WoW/Source/UIUtil/CSimpleCamera.h/.cpp`, `WoW/Source/UIUtil/Camera.h/.cpp`, `Engine/Source/Gxu/Gxu.cpp` (`GxuXformCreateProjection_Exact`, `GxuXformCreateLookAtSgCompat`), `Engine/Source/Gx/CGxDevice/CGxDevice.h/.cpp`, `Engine/Source/Gx/CGxDeviceVulkan/CGxDeviceVulkanDraw.cpp` (`XformSetProjection`), `WoW/Source/WorldClient/World.cpp`, `Engine/Source/Model2/M2Scene.cpp:2359`.
- **Stability:** `CSimpleCamera` (`+0x00..+0x50`), `CGxMatrixStack`, `C44Matrix`, and `CWorldScene` statics have high layout stability. `CGWorldFrame::m_camera (+0x8CD8)` has medium-low stability because it sits after `CSimpleFrame` (which has received custom fields). `CGxDevice` matrix offsets (`+0x1028`, `+0x1068`, `+0x10A8`) have medium-high stability (recent fields were appended near `+0x3BA4`).
- **Finding it in the binary:**
  - MSVC RTTI is enabled: `.?AVCGWorldFrame@@`, `.?AVCGCamera@@`, `.?AVCSimpleCamera@@`, `.?AVCGxDevice@@`, `.?AVCGxDeviceVulkan@@`.
  - Single high-value string anchor: `"Invalid time of day override in Map ID %d. TOD = %d."` (`CGWorldFrame::UpdateDayNight`, `WorldFrame.cpp:1849`) loads `DayNight::g_dnInfo`, `this->m_camera (+0x8CD8)`, `m_camera->m_position (+0x10)`, `m_camera->m_farZ (+0x44)`, calls `m_camera->Forward()` (vtable `[1]`), and reads `World::s_weather` and `s_mapId`.
  - `"wxl.water.v1"` (`WaterHost.cpp`) also directly anchors `CWorldScene::viewMatrix`, `projMatrix`, `s_activeWorldView`, and `g_theGxDevicePtr`.
  - Other strings: `"time=%u dt_ms=%.1f zoom=%.3f resolved=%.3f extent=%.3f "` (`Camera.cpp:2750`), `"fovyInRadians > 0.0f && fovyInRadians < PI"` (`GxuXformCreateProjection_Exact`), `"Logs\\gx.log"`.

### 2.2 Camera representation on a transport (boat, zeppelin, vehicle)

- **Answer:**
  - **Camera position (`CGCamera::m_position` at `+0x0010` and `CWorldScene::s_activeWorldView`) is ALWAYS in world space**, never transport-local.
    - `CGCamera::CalcTargetCamera` (`Camera.cpp:2579`) -> `CGCamera::GetSafeWorldPos` transforms the player's transport-local `CPassenger::m_position` through `MovementGetTransportMtxX(m_transportGuid)` into world space (or reads `CVehicleCamera_C::m_safeCurWorldPos` at `+0x004C` on vehicles), then offsets back along world-space `this->Forward()`.
  - **CRITICAL TRAP - `CSimpleCamera::m_facing` (`+0x001C`) IS parent/transport-local when `CGCamera::m_relativeTo` (`+0x00B8`) is non-zero:**
    - On boarding a transport or vehicle, `CGCamera::MakeRelativeTo(transportGuid)` stores the transport/vehicle `WOWGUID` in `CGCamera::m_relativeTo (+0x00B8)`.
    - `CGCamera::Forward()`, `Right()`, `Up()` (`Camera.cpp:325-357`, vtable slots `[1]`, `[2]`, `[3]`) check `m_relativeTo`: if non-zero, they multiply the raw row of `m_facing` by `this->ParentToWorld()` (`C33Matrix::Rotation(facing)` around Z).
    - Because `SetGxProjectionAndView` calls virtual `Forward()`/`Up()`, **`CWorldScene::viewMatrix`, `CM2Scene::m_view`, and `GxXform_View` ALWAYS have world-space orientation**. Reading raw `m_facing (+0x1C)` directly will give the wrong orientation on turning boats/zeppelins.
  - Note: `CWorldScene::camTransportGUID` / `camTransportMtx` / `camTransportView` (`World.cpp:6777`) are only used to transform raycast hit-test endpoints into previous-frame M2 space (`Map.cpp:1521, 5660`); they do not change camera coordinates.
- **Where:** `WoW/Source/UIUtil/Camera.cpp:325-357, 921, 974, 1022, 2533, 2721`, `WoW/Source/Object/Passenger.cpp:58`, `WoW/Source/Object/ObjectClient/Movement_C.cpp:228`, `VehicleCamera_C.cpp:63, 509`, `WoW/Source/WorldClient/World.cpp:6777`.
- **Stability:** High (core 3.3.5a camera architecture). Prefer `CWorldScene::viewMatrix` / `CM2Scene::m_view` or `CGCamera` vtable slots `[1..3]` over raw `m_facing`.
- **Finding it in the binary:** `CGCamera` vtable (from `.?AVCGCamera@@`) slots `[1]`, `[2]`, `[3]` load `[this+0x1C..+0x3C]`, test `qword ptr [this+0xB8]`, and if non-zero invoke `ParentToWorld()`.

### 2.3 Current weather type and intensity, and how transitions work

- **Answer:**
  Owned by **`Weather* World::s_weather`** (`WoW/Source/WorldClient/World.cpp:234`), updated each frame by `CWorld::Update` -> `World::s_weather->Update()`.
  - **`class Weather`** (`WoW/Source/WorldClient/MapWeather.h:116`, non-virtual, `sizeof = 0x1C8`):
    - `+0x0000` `float m_targetIntensity` (target `[0, 1]` from `SMSG_WEATHER`)
    - `+0x0004` `float m_startIntensity`
    - `+0x0008` `float m_intensity` (current smoothed `[0, 1]`)
    - `+0x000C` `float m_targetFogIntensity` (`clamp(target, 0.0f, 0.25f)`)
    - `+0x0010` `float m_startFogIntensity`
    - `+0x0014` `float m_fogIntensity` (current smoothed sky/fog darkening `[0, 0.25]`)
    - `+0x0018` `uint32_t m_intensityStartTime` (`OsGetAsyncTimeMs()`)
    - `+0x001C` `uint32_t m_fogStartTime`
    - `+0x0020` `int32_t m_pendingType` (`-1` if idle; `0..3` while waiting for old precipitation particles to finish fading out)
    - `+0x0024` `uint8_t m_densityChanged`
    - `+0x0025` `uint8_t m_immediate` (**inverted name:** `1` = smooth transition from `abrupt == 0`, `0` = instant jump from `abrupt != 0`)
    - `+0x0028` `float m_densityBlend`, `+0x002C` `m_startDensityBlend`, `+0x0030` `m_targetDensityBlend` (smoothed `WeatherRec::m_transitionSkyBox` weight, default `1.0f`)
    - `+0x0034` `CImVector m_color` (BGRA tint from `WeatherRec::m_effectColor`)
    - `+0x0038` `char m_precipTexture[260]` (`0x104` B, followed by 4 B alignment pad)
    - `+0x0140` `Rain* m_rain` (`0x08`) - non-null iff current type is **1 (Rain)**
    - `+0x0148` `Snow* m_snow` (`0x08`) - non-null iff current type is **2 (Snow)**
    - `+0x0150` `Sand* m_sand` (`0x08`) - non-null iff current type is **3 (Sand)**
    - `+0x0158` `WeatherGrid* m_grid` (`0x08`)
  - **Current weather type (`Weather::GetType()`, `MapWeather.cpp:747`):** There is no stored integer current-type field. `GetType()` checks pointers in order: `m_rain != nullptr -> 1 (Rain)`, `m_snow != nullptr -> 2 (Snow)`, `m_sand != nullptr -> 3 (Sand)`, else `0 (Clear)`.
  - **Transition and ramp behavior:**
    - `SMSG_WEATHER` (`GameUI.cpp:6841`) calls `World::s_weather->SetType(rec->m_effectType, intensity, rec, abrupt == 0, rec->m_transitionSkyBox)`.
    - **Instant (`abrupt != 0`, `m_immediate == 0`):** immediately snaps `m_intensity` and `m_densityBlend`; on the next `Update()`, `Clear()` deletes the old effect and allocates the new `Rain`/`Snow`/`Sand`.
    - **Smooth (`abrupt == 0`, `m_immediate == 1`):** if type/texture changed, sets `m_pendingType = type`, sets `m_fadeOut = 1` on the old effect + its `Mists`, and ramps `m_intensity` down toward `min(m_targetIntensity, 0.25f)`. Once `CountActivePackets() == 0`, it switches to the new effect, resets `m_intensityStartTime = now` / `m_startIntensity = m_intensity`, and clears `m_pendingType = -1`.
    - **Ramp math (`MapWeather.cpp:373`):** `m_intensity` linearly interpolates over `|delta + 0.001f| * 10.0f` seconds (~10 s for `0 -> 1`).
    - **0.25 precipitation dead-zone:** Effective precipitation intensity passed to `Rain`/`Snow`/`Sand` is `max(0.0f, (m_intensity - 0.25f) * 1.3333334f)` (`0` for `m_intensity <= 0.25`, linear `0..1` over `0.25..1.0`).
    - **Sky/fog storm blend:** `DayNight::g_dnInfo.m_weatherIntensity (+0x004C)` = `m_fogIntensity * m_densityBlend`, and `DayNight::g_dnInfo.m_stormBlend (+0x00A0)` = `min(m_weatherIntensity * 4.0f, 1.0f)`.
    - CVar `weatherDensity` (`0..3`) sets `s_weatherDensity` (`0.1 / 0.33 / 0.66 / 1.0`, default `0.66`), which only scales particle spawn rates, not `m_intensity`.
- **Where:** `WoW/Source/WorldClient/MapWeather.h/.cpp`, `MapWeather_CVar.cpp`, `WoW/Source/Ui/GameUI.cpp:6841`, `WoW/Source/Ui/WorldFrame.cpp:1854`, `WoW/Source/WorldClient/World.cpp:234`.
- **Stability:** High (pure stock 3.3.5a layout; only `+0x140/+0x148/+0x150` pointer fields shift on x64).
- **Finding it in the binary:** `Weather` has NO RTTI (`WeatherGrid` has `.?AVWeatherGrid@@`). Locate `World::s_weather` via unique strings `"Weather changed to %d, intensity %f\n"` (`GameUI.cpp:6866`), `"weatherDensity"`, `"useWeatherShaders"`, `"textures\\Weather\\RainDrop01.blp"`, or via `CGWorldFrame::UpdateDayNight` (`"Invalid time of day override in Map ID %d. TOD = %d."`).

### 2.4 Current map ID, zone ID, and area ID

- **Answer:**
  1. **Map ID:**
     - `int32_t s_mapId` (`WoW/Source/WorldClient/Map.cpp:144`, `-1` when unloaded, returned by `World::QueryMapId()` in `World.cpp:7171`).
     - `int32_t DayNight::s_mapId` (`WoW/Source/WorldClient/DayNight.cpp:63`).
     - `uint32_t ObjectMgr::m_mapId` (`ObjectMgrClient.h:55`, offset `+0x017C` inside thread-local `s_curMgr`, returned by `ClntObjMgrGetMapID()`).
  2. **Zone ID and Area/Subzone ID (note the inverted-looking names):**
     - `int32_t CGGameUI::m_areaID` (`WoW/Source/Ui/GameUI.cpp:1184`) holds the **top-level Zone `AreaTable.dbc` ID** (`zone->m_id`, i.e., parent area ID when inside a subzone).
     - `int32_t CGGameUI::m_subzoneID` (`GameUI.cpp:1229`) holds the **child Subzone/Area `AreaTable.dbc` ID** (`area->m_id`), or **`0`** when in a top-level zone with no subzone.
     - `int32_t CGGameUI::m_wmoGroupID` (`GameUI.cpp:1232`) holds the active WMO group unique ID (`CMapObjGroup::m_wmoGroupId`, or `0` outdoors).
     - `const char* CGGameUI::m_zoneText`, `m_subZoneText`, `m_realZoneText`.
     - Populated in `AreaListRegisterLocation` (`AreaList.cpp:201-264`, updated for the active player entity on move) via `World::QueryAreaIdAtPosition` -> `CGGameUI::NewZoneFeedback()`.
- **Where:** `WoW/Source/WorldClient/Map.cpp:144, 5802`, `World.cpp:7171`, `DayNight.cpp:63`, `AreaList.cpp:201-264`, `WoW/Source/ObjectMgrClient/ObjectMgrClient.h:55`, `WoW/Source/Ui/GameUI.h:339`, `GameUI.cpp:1184, 1229, 1232, 4346`.
- **Stability:** High (plain `int32_t` static globals).
- **Finding it in the binary:**
  - `s_mapId`: `"Invalid time of day override in Map ID %d. TOD = %d."` calls `World::QueryMapId()`.
  - `CGGameUI::m_areaID` / `m_subzoneID`: Lua function `"GetZonePVPInfo"` (`GameUI_Scripts.cpp:2003`) reads `m_subzoneID` then falls back to `m_areaID`; `"GetZoneText"` / `"GetSubZoneText"` / `"GetRealZoneText"` anchor the text pointers.
  - `CGGameUI::m_wmoGroupID`: `"%s, Dungeon Map Info:  WMOGroupID = %d  DMapID = %d  WorldMapAreaRecID = %d  MapID = %d"` (`WorldMap.cpp:780`).

### 2.5 Sky lighting block (`DayNight::DNInfo`), units, sun directions, and color space

- **Answer:**
  Stored in global **`DayNight::DNInfo DayNight::g_dnInfo`** (`WoW/Source/WorldClient/DayNight.cpp:251`, returned by `DayNight::GetInfo()`).
  - **`struct DayNight::DNInfo`** (`WoW/Source/WorldClient/DayNight__DNInfo.h`, `sizeof = 0x250`):
    - `+0x0000` `uint32_t m_timeOfDay` (minutes since midnight `0..1439`; `0` when map has a fixed `m_timeOfDayOverride != -1`)
    - `+0x0004` `float m_dayProgression` (**authoritative normalized time of day `[0.0, 1.0)`**, `0.0` = 00:00, `0.5` = 12:00; reflects `skyLocalTime` / `skyLocalTimeHour` overrides via `DayNight::ResolveWorldClock`)
    - `+0x0008` `float m_day` (days since 2000-01-01, used for secondary moon cycle)
    - `+0x000C` `C3Vector m_playerPos`, `+0x0018` `C3Vector m_cameraPos`, `+0x0024` `C3Vector m_lightRefPos`, `+0x0030` `C3Vector m_cameraDir` (all world space, yards / unit vector)
    - `+0x003C` `float m_faceAngle` (camera yaw radians `[0, 2pi)`), `+0x0040` `float m_farClip` (yards)
    - `+0x0044` `float m_timeSec`, `+0x0048` `float m_deltaSec`, `+0x004C` `float m_weatherIntensity`
    - `+0x0050` `uint8_t m_flashBlend`, `+0x0051` `CImVector m_flashColor`, `+0x0058` `uint32_t m_overrideLightParamsId`
    - `+0x0060` `DNOverrideSky* m_skybox`, `+0x0068` `float m_skyboxWeight`, `+0x0070` `m_blendSkybox[3]`, `+0x0088` `m_blendSkyboxWeight[3]`, `+0x0094` `m_blendSkyboxFlags[3]`
    - `+0x00A0` `float m_stormBlend` (`min(m_weatherIntensity * 4.0f, 1.0f)`)
    - `+0x00A4` `DNFogInfo m_fog` (`0x10`)
    - `+0x00B4` `float m_interiorFogBlend` (`clamp(portalDist * 0.04f, 0.0f, 1.0f)`)
    - `+0x00B8` `DNFogInfo m_fogInterior` (`0x10`)
    - `+0x00C8` `DNFogInfo m_fogGroup` (`0x10`)
    - `+0x00D8` `CMapObjDef* m_interiorMapObjDef`, `+0x00E0` `TSGrowableArray<uint32_t> m_interiorGroups` (note: cleared at `DayNight.cpp:2320-2321` after `UpdateFog`)
    - `+0x00F8` `DayNight::CurrentLight m_bands` (`0x9C`, zero pointers -> exact stock layout):
      - `+0x00` `CImVector m_ambient`, `+0x04` `m_diffuse`, `+0x08` `m_shadowOpacity`
      - `+0x0C` `CImVector m_skyColors[6]` (zenith to horizon; **`m_skyColors[5]` at `DNInfo +0x0118` is the base outdoor fog color**)
      - `+0x24` `CImVector m_sunCloudColors[5]` (`[0]` sun/moon color, `[1..4]` cloud colors)
      - `+0x38` `CImVector m_waterColors[4]` (river shallow/deep, ocean shallow/deep)
      - `+0x48` `float m_fogEnd`, `+0x4C` `m_fogStartMul`, `+0x50` `m_fogRate`, `+0x54` `m_highlightSky`, `+0x58` `m_glow`, `+0x60` `m_cloudDensity`
    - `+0x0194` `DNLightState m_light0` (`0x2C`) - **do NOT use**: written before underwater/flash/glare darkening and before `SetDirection()` (its `m_dir` lags by 1 frame).
    - `+0x01C0` `DNLightState m_light1` (`0x2C`) - **authoritative final directional + ambient lighting**:
      - `+0x00` (`DNInfo +0x01C0`) `C3Vector m_dir` (unit shading light direction)
      - `+0x0C` (`DNInfo +0x01CC`) `CImVector m_diffuse` (BGRA direct sun/moon color after underwater, flash, and glare darkening)
      - `+0x10` (`DNInfo +0x01D0`) `CImVector m_ambient` (BGRA ambient color after underwater, flash, and glare darkening)
      - `+0x14` `CImVector m_mid0`, `+0x18` `CImVector m_mid1` (WMO midpoint blends)
      - `+0x1C..+0x28` `float m_desatR, m_desatG, m_desatB, m_desatA` (HSV-desaturated ambient)
    - `+0x01EC` `CImVector m_shadowColor`, `+0x01F0` `uint32_t m_showSky`, `+0x01FC` `float m_sunMoonPath`
  - **Three distinct sun directions (all world-space Z-up):**
    1. **Shading sun/moon direction (`DNInfo::m_light1.m_dir` at `+0x01C0`, copied to `CMap::s_mapLight->m_light.m_dir` at `CMapLight +0x00A0`):** Fixed azimuth `3.926991 rad (225 deg)`, elevation oscillates `127 deg <-> 110 deg`. Points **downward** (`z in [-0.602, -0.342]`, from sky toward ground; terrain shaders negate it via `-sunDir * viewRot`).
    2. **Shadow-map sun direction (`CShadowCache::s_sunDir`):** Takes `CMap::s_mapLight->m_light.m_dir`, steepens Z via `z = max(dir.z * 5.0f, -1.2f)`, and renormalizes (`ShadowQuery.cpp:215-227`). Also kept in view space at `CShadowCache::s_sunDirViewSpace` (pixel shader `c4`).
    3. **Visual sun/moon disc (`DayNight::g_planets`, `DNPlanets`, `sizeof = 0x88`):** `m_sun (+0x00)`, `m_moon (+0x28)`, `m_moon2 (+0x50)`. `DNPlanet::m_position (+0x00)` = `cameraPos + 12.0 * dirToSun` (`phi = 45 deg`, `theta` sweeps `100 deg -> 5 deg -> 100 deg` over `dayProgression 0.229..0.896`).
  - **Color space:** All `CImVector` values in `DNInfo` and `LightIntBand.dbc` are **8-bit BGRA gamma-encoded (sRGB-like perceptual)** colors. Conversions to float divide linearly by `255.0f` (`* 0.0039215689f`) with **no sRGB-to-linear decode**; all lighting, fog, and `B8G8R8A8_UNORM` output happen directly in gamma space.
- **Where:** `WoW/Source/WorldClient/DayNight__DNInfo.h`, `DayNight.h`, `DayNight.cpp:1187, 1260, 1278, 2725, 2926`, `World.cpp:1478`, `WorldFrame.cpp:1798`, `ShadowQuery.cpp:213`, `Engine/Source/ShaderEffect/ShadowCache.cpp:938`.
- **Stability:** High (`DNInfo` is a core stock 3.3.5a singleton; recent local-time commits added free functions only).
- **Finding it in the binary:** `"Invalid time of day override in Map ID %d. TOD = %d."` calls `DayNight::GetInfo()` (`&DayNight::g_dnInfo`). `"Textures\\sunCenter.blp"` / `"Textures\\moon.blp"` anchor `DayNight::g_planets` and `g_dnInfo`. `"CWorld::shadowMod"` anchors `CMap::s_mapLight`.

### 2.6 World fog computation (start, end, color, exponent) and per-object selection

- **Answer:**
  **There is not one global fog value.** `DayNight::UpdateFog` (`DayNight.cpp:2218-2370`) computes **two** active `DNFogInfo` structs (`{ CImVector m_color; float m_start; float m_end; float m_density; }`, `sizeof = 0x10`) inside `DayNight::g_dnInfo`, and each world subsystem selects between them:
  1. **Outdoor fog (`DNInfo::m_fog` at `+0x00A4`):**
     - `end = min(m_bands.m_fogEnd, m_farClip)`, `color = m_bands.m_skyColors[5]`, `start = end * m_bands.m_fogStartMul`, `density = m_bands.m_fogRate` (or override values if `s_fogOverride != 0`).
     - **Two fog modes (`World.cpp:1481-1487`):**
       - `s_fogMode == 0` (Classic maps `s_mapId < 530`): **linear** (`m_density = 1.0f`).
       - `s_fogMode == 1` (Outland/Northrend `s_mapId >= 530`): **power-curve** (`DayNight::CalcFogRate`, `m_density` in `[1.5, 7.0]`).
     - **`gxExtendOutdoorFog` CVar (`DayNightFogPolicy.h`, default `0`):** At `0`, `s_fogMode == 1` caps outdoor `m_fogEnd` at `min(farClip, 1277.0f)`. At `1`, outdoor fog stretches to `m_farClip`.
  2. **Interior fog (`DNInfo::m_fogInterior` at `+0x00B8`, raw WMO fog `DNInfo::m_fogGroup` at `+0x00C8`):**
     - `World::QueryCameraFog` checks `CWorldScene::s_viewerMapObjDef`. When inside an interior-lit group (`!(group->m_flags & 0x48)`), `m_interiorFogBlend = clamp(portalDist * 0.04f, 0.0f, 1.0f)` (full blend at `>= 25` yd from nearest exterior portal) and `SMOFog` volumes populate `m_fogGroup`.
     - **Important asymmetry (`DayNight.cpp:2325-2341`):** When inside an interior-fogged WMO, `m_fogInterior` blends all 4 fields (`start, end, density, color`) from `m_fog` toward `m_fogGroup`. Then **`m_fog` copies `m_fogInterior`'s `start`, `end`, and `density`, BUT keeps the outdoor sky color in `m_fog.m_color`** (unless underwater with `liquid->m_flags & 0x40`). Outdoors, `m_fogInterior` equals `m_fog`.
     - **Underwater boost (`DayNight.cpp:2343-2346`):** When `s_fogMode == 1 && liquidStatus != 0`, **`m_density` is doubled** (up to `14.0`) on both `m_fog` and `m_fogInterior`, and underwater `LightParams` slot `1` (or `liquid->m_lightID`) replaces `m_bands`.
  3. **Per-object-type fog selection:**
     - **Terrain & Detail Doodads:** `DNInfo::m_fog`.
     - **Low-detail horizon (`MapLowDetail.cpp:302`):** `GxRs_FogStart = 0`, `GxRs_FogEnd = 1`, `GxRs_FogColor = m_fog.m_color`.
     - **WMO batches (`SetShaderFogFromDayNight`, `MapObj.cpp:636`):** unfogged (`material & 0x2`) -> disabled; exterior (`group & 0x48` or `!s_curGroupIsInterior`) -> `m_fog`; interior -> `m_fogInterior`; additive materials (`mode & 0x4`) -> selected `start/end/density` with color forced to **black (`0xFF000000`)**.
     - **M2 Doodads & Dynamic Entities:** `m_fogInterior` if `CMapBaseObj::m_flags & 0x8000` (`MAPOBJ_FLAG_INT_FOG`), else `m_fog`.
     - **Liquids:** `m_fogInterior` if `m_interiorFog`, else `m_fog`.
     - **Sky dome, planets, clouds, glares, barriers:** fog disabled (`GxRs_Fog = 0`).
  4. **Exact GPU shader fog equation (`CShaderEffect::SetFogParams`, `ShaderEffect.cpp:490`):**
     - Vertex register `c30` (`v[30]`): `x = -1.0 / (end - start)`, `y = end / (end - start)`, `z = density`, `w = 0.0`.
     - Pixel register `c2` (`p[2]`): `(r/255, g/255, b/255, alphaRef)`.
     - Visibility factor `fog0` (`1.0` = clear, `0.0` = full fog):
       ```glsl
       float base = max(viewDist * fog.x + fog.y, 0.0); // max((end - viewDist) / (end - start), 0)
       fog0 = (base == 0.0) ? 0.0 : min(pow(base, fog.z), 1.0);
       ```
- **Where:** `WoW/Source/WorldClient/DayNight.cpp:516, 537, 679, 2218-2370`, `DayNightFogPolicy.h`, `MapEntity.cpp:175, 333`, `MapObj.cpp:636`, `MapDoodadDef.cpp:128`, `MapRenderChunk.cpp:2999`, `LiquidEnvironment.cpp:43`, `Engine/Source/ShaderEffect/ShaderEffect.cpp:490, 534`.
- **Stability:** High (`DNFogInfo` and `m_fog`/`m_fogInterior` offsets are stock-derived; `gxExtendOutdoorFog` is a custom opt-in CVar defaulting to `0`).
- **Finding it in the binary:** Read `DayNight::g_dnInfo + 0xA4` (`m_fog`) and `+0xB8` (`m_fogInterior`) via the anchors in 2.5; string `"gxExtendOutdoorFog"` directly references `s_cvExtendOutdoorFog` inside `DayNight.cpp`.

---

## 3. Frame Structure (Vulkan Backend)

### 3.1 Exact frame recording order and how settings change it

- **Answer:**
  - **Render pass API correction:** **Dynamic rendering (`vkCmdBeginRendering`) is NEVER used** (`Vulkan/Loader.hpp:198` targets Vulkan 1.0 core + selective 1.1/1.2 extensions). Every single pass (shadow, world, upscale, bloom, UI, present) uses classic **`VkRenderPass` (`vkCmdBeginRenderPass` / `vkCmdEndRenderPass`)**.
  - **Target formats:**
    - Main color (`s.scene`, `s.worldScene`, `s.sceneMsaaImage`): hardcoded `VK_FORMAT_B8G8R8A8_UNORM` (`Vulkan/Frame/Internal.hpp:77`). **No HDR render target exists** (swapchain is `B8G8R8A8_UNORM` + `SRGB_NONLINEAR`, fallback `R8G8R8A8_UNORM`).
    - Depth (`ChooseDepthFormat`, `Vulkan/Frame/Targets.cpp:13-66`): tries `{ VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM }` in order (preferring `DEPTH_STENCIL_ATTACHMENT | SAMPLED_IMAGE`). **`VK_FORMAT_D32_SFLOAT_S8_UINT` is never requested.**
    - Shadow maps (`ShadowCache.cpp:966-1026`, `CGxDeviceVulkanCaps.cpp:75-96`): **`VK_FORMAT_R32_SFLOAT`** color target + internal shadow depth buffer (`s.depthFormat`). Size is **1024x1024** for `SHADOW_LOW` (1) / `SHADOW_MEDIUM_HIGH` (3), **2048x2048** for `SHADOW_MEDIUM` (2) / `SHADOW_HIGH` (4) / `SHADOW_VERY_HIGH` (5), and disabled for `SHADOW_LOWEST` (0).

  **Exact recording order (`slot.pre` + `slot.cmd` submitted in one graphics `vkQueueSubmit`):**
  1. **`slot.pre` (pre-pass primary command buffer):** `vkCmdResetQueryPool` (timestamps + occlusion), fallback textures, optional Hi-Z async-compute acquire barrier (`gxHiZCulling=1`), GPU culling compute dispatch (`HiZCull.comp` on `graphicsQueue`, `Frame.cpp:473`), and inline staging copies (when dedicated `transferQueue` is off or graphics-only copies/mipmaps run).
  2. **Empty clear-only `VkRenderPass` on main scene (`s.scene` or `s.worldScene`):** `CWorldScene::Render()` calls `GxSceneClear(Color|Depth)` at `:197`, then `CShadowQuery::Update()` switches targets to a shadow map (`frame::SetTarget`, `Frame.cpp:808`), flushing the pending clear as a 0-draw `LOAD_OP_CLEAR` render pass. *(Merged into step 4 if `shadowMode == 0`.)*
  3. **Shadow map pass(es) (`CShadowQuery::Update`):** Optional `vkCmdCopyImage` from cached near-static WMO shadow (`gxVkNearStaticShadow=1`), followed by one or more `R32_SFLOAT` (1024x1024 or 2048x2048) `VkRenderPass`es.
  4. **World pass on main target (`s.scene` or `s.worldScene`, `LOAD_OP_LOAD`):**
     Terrain -> WMO groups -> Horizon -> Portals & Sky (`DayNight::RenderSky`) -> Entities/M2 (`M2PASS_0`) -> Detail doodads -> Liquids, Weather, Barriers, `M2PASS_1`, `M2PASS_2` (incl. **plain floating names**) -> Spell visuals, Particulates, `GxuFlushDrawList`, Sun/Moon glares + occlusion query (`DayNight::RenderGlares`).
     - Replays draw banks via **`vkCmdExecuteCommands` over worker-thread secondary command buffers (`VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS`)** when `gxMtSecondaryRecord=1` (default), draw count >= threshold, and `!frame::QueryActive()`. Small batches and occlusion-query segments record `INLINE`.
  5. **Optional World Render Scale resolve (`frame::EndWorldScale`, `Vulkan/Frame/WorldScale.cpp:387-419`):**
     - Runs ONLY when `(gxWorldRenderScale < 100 || gxWorldTargetFps > 0)` AND `MSAA == 1x` AND `gxHiZCulling == 0`.
     - Copies `s.worldScene` -> native `s.scene` via either a fullscreen-triangle sharpen `VkRenderPass` (`WorldUpscale.frag`, if `gxWorldSharpen > 0`) or `vkCmdBlitImage` (`VK_FILTER_LINEAR`, if `gxWorldSharpen == 0`). Marks native scene depth uninitialized.
  6. **Bloom / FFX Glow (`FFX::Finish()`, `Engine/Source/FFX/EffectGlow.cpp`) - ONLY if `ffx=1` AND `ffxGlow=1` (default `1`):**
     - Blit: `vkCmdBlitImage` (`VK_FILTER_NEAREST`) `s.scene` -> `FFX::s_full[0]` (native WxH `B8G8R8A8_UNORM`).
     - Downsample: `PassBox4` `VkRenderPass` into `s_quart[0]` (`floor(W/4) x floor(H/4)`, e.g. **640x360 at 2560x1440**, 480x270 at 1920x1080).
     - Blur: two `PassGauss4` `VkRenderPass`es at `W/4 x H/4` (`s_quart[0] -> s_quart[1] -> s_quart[0]`).
     - Composite: full-res `PassGlow` (or `PassGlowWave`) `VkRenderPass` onto `s.scene` (`LOAD_OP_LOAD`, `GxBlend_Opaque`).
  7. **UI pass (`CSimpleTop::OnLayerRender`) + software cursor:**
     - Recorded onto `s.scene` in a classic `VkRenderPass` (`LOAD_OP_LOAD`, `INLINE`, depth off): remaining `FRAME_STRATA_WORLD` frames (nameplates, health bars, chat bubbles) -> `FRAME_STRATA_BACKGROUND..TOOLTIP`.
  8. **Present pass (`present::Record`, `Vulkan/Present.cpp:508-555`):**
     - Fullscreen-triangle `VkRenderPass` (`Present.vert` + `Present.frag` with 256-entry gamma LUT) into either the Vulkan swapchain image (`gxDxgiPresent=0`) or a DXGI-shared `VkImage` bracketed by `VK_QUEUE_FAMILY_EXTERNAL` barriers (`gxDxgiPresent=1`, default).
  9. **Optional Hi-Z depth pyramid (`hiz::OnFrameEnd`, `Frame.cpp:489-523`):**
     - Runs ONLY when `gxHiZCulling=1` (default `0`) AND `!worldScaled`. Runs inline on iGPUs or as a separate `computeQueue` submit after graphics submit on discrete GPUs.

  **How settings alter this order:**
  - **MSAA (`gxMultisample` 2x/4x/8x):** Uses 3-attachment `VkRenderPass`es (MSAA color, MSAA depth, 1x `s.scene` resolve) and **auto-resolves on every `vkCmdEndRenderPass`** (`Targets.cpp:100-120`). Forces `gxWorldRenderScale` off.
  - **Render scale (`gxWorldRenderScale` < 100 or `gxWorldTargetFps` > 0):** Moves steps 2 & 4 to `s.worldScene`, inserts step 5 before FFX/UI, disables Hi-Z end-of-frame pyramid. Mutually exclusive with MSAA > 1x and `gxHiZCulling=1`.
  - **`ffx=0` or `ffxGlow=0`:** Removes step 6 entirely (no blit, no 640x360 bloom passes).
  - **HDR:** Not implemented (`B8G8R8A8_UNORM` only).
  - **`gxRenderThread=1` (default) / `gxDxgiPresent=1` (default) / `gxAsyncSubmit=1` / `gxAsyncPresent=1`:** Moves `vkCmd*` recording onto `RenderThread` + worker pool and `vkQueueSubmit` + DXGI D3D11 present onto `PresentThread`; GPU pass order is unchanged.
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Frame.cpp`, `Frame/Targets.cpp`, `Frame/WorldScale.cpp`, `Frame/Readback.cpp`, `Present.cpp`, `DxgiPresent.cpp`, `Engine/Source/FFX/FFX.cpp`, `EffectGlow.cpp`, `Engine/Source/ShaderEffect/ShadowCache.cpp:966-1026`.
- **Stability:** Medium (high-level order is stock 3.3.5a; Vulkan-internal pass details like `gxWorldRenderScale`, DXGI interop, and Hi-Z evolve actively).
- **Finding it in the binary:** CVars `"gxWorldRenderScale"`, `"gxWorldSharpen"`, `"gxRenderThread"`, `"gxMtSecondaryRecord"`, `"gxDxgiPresent"`, `"gxHiZCulling"`, `"ffxGlow"`. In a Vulkan layer: shadow passes have `R32_SFLOAT` 1024x1024/2048x2048 targets; FFX bloom starts with `vkCmdBlitImage(NEAREST)` from `s.scene` followed by `W/4 x H/4` passes; Present is the 3-vertex fullscreen pass with `Present.frag` into the swapchain/DXGI image.

### 3.2 World viewport depth range `0..0.94`, sky/horizon bands, and depth reversal

- **Answer:**
  - **Yes, `0.94` is a stock 3.3.5a constant**, paired with two upper bands (`(0.94, 0.998046875)` is unused):
    1. **World geometry `[0.0f, 0.94f]`:** `float CWorld::s_unk_ADEEE4 = 0.94f;` (`WoW/Source/WorldClient/World.cpp:192`), set in `CGWorldFrame::OnWorldRender()` (`WorldFrame.cpp:1968`).
    2. **Low-detail horizon `[0.998046875f, 0.9990234375f]` (`1022/1024 .. 1023/1024`):** `s_horizonMinZ` / `s_horizonMaxZ` (`World.cpp:541, 544`), applied in `CWorldScene::RenderHorizon()` (`World.cpp:7475`).
    3. **Sky dome, stars, sun, moons, clouds, skybox M2, sun/moon glare & occlusion query `[0.9990234375f, 1.0f]` (`1023/1024 .. 1.0`):** `s_skyMinZ` / `s_skyMaxZ` (`DayNight.cpp:269, 272`), applied in `DayNight::RenderSky()` (`:1912`) and `DayNight::RenderGlares()` (`:3140, 3232`).
    - Shadow maps, FFX bloom, and UI use `[0.0f, 1.0f]`.
  - **Depth is NEVER reversed:** Depth clears to `1.0f` everywhere (`Vulkan/Frame.cpp:91, 367`). `GxRs_DepthFunc` defaults to `0` (`VK_COMPARE_OP_LESS_OR_EQUAL`, `Pipelines/Build.cpp:80`); the only other value used is `1` (`VK_COMPARE_OP_EQUAL`, `shadow.cpp:450`). `GREATER_OR_EQUAL` is never used.
- **Where:** `WoW/Source/WorldClient/World.cpp:192, 541, 544, 7475`, `WoW/Source/Ui/WorldFrame.cpp:1968`, `WoW/Source/WorldClient/DayNight.cpp:269, 272, 1912, 3140, 3232`, `Engine/Source/Gx/CGxDeviceVulkan/CGxDeviceVulkanDraw.cpp:2466-2470`, `Vulkan/Pipelines/Build.cpp:80`.
- **Stability:** Extremely high (unchanged stock 3.3.5a constants).
- **Finding it in the binary:** IEEE-754 constants `0x3F70A3D7` (`0.94f`), `0x3F7F8000` (`0.998046875f`), `0x3F7FC000` (`0.9990234375f`), or directly from `vkCmdSetViewport` (`minDepth` / `maxDepth`) in a Vulkan layer.

### 3.3 Which pass draws nameplates/health bars vs plain floating names

- **Answer:**
  They draw in **different passes** on opposite sides of `EndWorldRender()` and `FFX::Finish()` (bloom):
  1. **Plain floating unit/player/object names (and raid target icons above heads):**
     - Drawn **INSIDE the 3D world pass, BEFORE `EndWorldRender()` and BEFORE `FFX::Finish()` (bloom)**, as `M2Element` callbacks (`m_type = 5`) inside `M2PASS_1` / `M2PASS_2` (`PLAYERNAMEDESC::RenderIfVisible` -> `GxuFontRenderBatch(s_playerNameBatch)`).
     - Uses **`GxRs_DepthTest = 1`, `GxRs_DepthWrite = 1`, `GxRs_AlphaRef = 1`, perspective projection, and world viewport `[0..0.94]`**. Plain floating names ARE affected by render scale and bloom and **do write to the world depth buffer**. (The raid-target icon quad right after draws with `Ff.vert`/`Ff.frag`, `DepthTest = 0, DepthWrite = 0`, still inside `[0..0.94]`.)
  2. **Nameplates & health bars (`CGNamePlateFrame`) and Chat Bubbles (`CGChatBubbleFrame`):**
     - Drawn in the **UI pass, AFTER `EndWorldRender()` and AFTER `FFX::Finish()` (bloom), and BEFORE regular HUD panels**.
     - `CGWorldFrame::OnWorldRender()` only updates their 2D projected screen coordinates and strata levels (`WorldFrame.cpp:2001-2012, 2097`). They are standard `CSimpleFrame` children of `CGWorldFrame` in **`FRAME_STRATA_WORLD` (stratum 0)**, rendered by `CSimpleTop::OnLayerRender()` in 2D ortho (`DepthTest = 0, DepthWrite = 0`, `[0..1]`) immediately after `CGWorldFrame::RenderWorld()` returns.
  3. **Floating combat text (`WorldTextRenderBatch`):**
     - Always drawn **after bloom**, 2D ortho (`DepthTest = 0, DepthWrite = 0`). With default `combatTextAboveNameplates = 0`, it draws at the end of `RenderWorld()` (below nameplates); with `combatTextAboveNameplates = 1`, it is deferred via `CSimpleTop::QueueWorldOverlay()` to draw right after `FRAME_STRATA_WORLD` (above nameplates, below `FRAME_STRATA_BACKGROUND` HUD).
- **Where:** `WoW/Source/Game/GameClient/PlayerName.cpp:102, 144-146, 328-493`, `Engine/Source/Model2/M2Scene.cpp:2662-2685`, `CM2SceneRender.cpp:2109`, `Engine/Source/Gxu/GxuFontMiscClasses.cpp:1263-1268`, `WoW/Source/Ui/WorldFrame.cpp:2001-2012, 2097, 2597-2633`, `WoW/Source/Ui/NamePlateFrame.cpp`, `Engine/Source/Frame/CSimpleTop.cpp:1165-1180`.
- **Stability:** High (stock 3.3.5a architecture).
- **Finding it in the binary:** Strings `"UNIT_NAME_FONT"`, `"Interface\\Tooltips\\Nameplate-Border"`, `"combatTextAboveNameplates"`, RTTI `.?AVCGNamePlateFrame@@`, `.?AVCSimpleTop@@`. See Section 5.2 for exact Vulkan stream discriminators.

### 3.4 Stencil buffer usage and per-pixel interior marking

- **Answer:**
  - **Format:** `ChooseDepthFormat()` (`Vulkan/Frame/Targets.cpp:13-66`) picks `VK_FORMAT_D24_UNORM_S8_UINT` on virtually all desktop GPUs (fallback `D32_SFLOAT`, `D16_UNORM`). `D32_SFLOAT_S8_UINT` is never requested.
  - **Stencil is completely unused:**
    - All `VkRenderPass` variants in `CreatePass()` (`Targets.cpp:91-98`) set **`stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE`** and **`stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE`**. Stencil is undefined on pass begin and discarded on every `vkCmdEndRenderPass`.
    - `ClearInPass()` (`Frame.cpp:90`) clears only `VK_IMAGE_ASPECT_DEPTH_BIT`.
    - `Pipelines/Build.cpp:504-510` sets **`stencilTestEnable = VK_FALSE`** across all pipelines; no dynamic stencil state is ever enabled. (`VK_IMAGE_ASPECT_STENCIL_BIT` appears only in image views and layout transitions for spec validity on `D24_UNORM_S8_UINT`.)
    - **There is no per-pixel interior/indoor stencil marking.** Indoor state is tracked on CPU per camera/object/WMO group (see Section 6.4).
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Frame/Targets.cpp:13-66, 91-98, 337`, `Vulkan/Frame.cpp:90`, `Vulkan/Pipelines/Build.cpp:504-510`.
- **Stability:** High (WoW 3.3.5a has no stencil passes).
- **Finding it in the binary:** Directly observable via `vkCreateRenderPass` (`stencilLoadOp == DONT_CARE`, `stencilStoreOp == DONT_CARE`) and `vkCreateGraphicsPipelines` (`stencilTestEnable == 0`).

### 3.5 Vulkan queues, async compute, and planned queue work

- **Answer:**
  `Vulkan/Context/Logical.cpp:163-393` (`Context.hpp:82-101`) creates up to **4 Vulkan queues**:
  1. **`graphicsQueue`** (`graphicsFamily`, index `0`, always required): all render passes, **GPU culling compute (`HiZCull.comp` in `slot.pre`)**, fallback staging uploads, and iGPU inline Hi-Z compute.
  2. **`presentQueue`**: queue index `1` of `graphicsFamily` if `graphicsFamily == presentFamily` and queue count >= 2, else index `0` of `presentFamily`. Only used for `vkQueuePresentKHR` when `gxDxgiPresent=0` (or DXGI fallback); under default `gxDxgiPresent=1`, presentation runs via D3D11/DXGI Flip-Discard interop on `PresentThread`.
  3. **`transferQueue`** (dedicated transfer-only family: `TRANSFER` without `GRAPHICS|COMPUTE`, `minImageTransferGranularity == {1,1,1}`): up to 8 staging upload batches/frame (`Uploads.cpp`), synced via binary semaphores. Controlled by CVar **`gxVkTransferQueue`** (default `-1` = auto: ON for discrete GPUs, OFF for UMA integrated GPUs; `0` = off, `1` = on).
  4. **`computeQueue`** (dedicated compute-only family: `COMPUTE` without `GRAPHICS`, enabled automatically on non-integrated GPUs): used **ONLY for end-of-frame Hi-Z depth pyramid downsampling** (`Vulkan/HiZ.cpp:995-1192`), gated by CVar **`gxHiZCulling`** (default **`0`** - OFF by default).
     - Note: GPU frustum + stationary Hi-Z culling (`HiZCull.comp`, active by default via `gxWmoGpuCull=1` and `gxVkM2GpuCull=1`) executes on **`graphicsQueue`** inside `slot.pre`, NOT on `computeQueue`.
  - **Planned work (`Docs/Engineering/PERFORMANCE_ROADMAP.md:29-43`):** No new Vulkan queue types are planned. Future GPU work expands compute culling / indirect draw compaction (static opaque WMO GPU culling + indirect compaction) and a formal pass-dependency / resource-lifetime graph.
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Context/Logical.cpp:163-393`, `Vulkan/Frame/Uploads.cpp`, `Vulkan/HiZ.cpp:995-1192`, `Vulkan/Frame.cpp:473-523`, `CGxDeviceVulkan.cpp:140-328`.
- **Stability:** Medium (queue policies and `gxVkTransferQueue` have been actively tuned recently for discrete/iGPU stability; CVar names are stable).
- **Finding it in the binary:** Intercept `vkCreateDevice` (`pQueueCreateInfos`) and `vkGetDeviceQueue`; CVars `"gxVkTransferQueue"`, `"gxHiZCulling"`, `"gxWmoGpuCull"`, `"gxVkM2GpuCull"`, `"gxDxgiPresent"`, `"gxAsyncSubmit"`, `"gxAsyncPresent"`.

---

## 4. Per-Draw GPU Data

### 4.1 Per-draw SSBO record at Descriptor Set 3, Binding 0 (`PerDrawData`)

- **Answer:**
  - **Buffer:** `SlotSets::perDrawBuffer` (`STORAGE_BUFFER`, persistently host-mapped, one per in-flight slot, `kFramesInFlight = 3`), capacity `kMaxPerDrawEntries = 32768` x `160` B = **5 MiB per slot**.
  - **Indexing:** Indexed by `gl_InstanceIndex` (`firstInstance = drawIdx`), forwarded to fragment shaders as `flat out/in uint vDrawIndex` (location `11` for translated/semantic shaders, location `3` for `Ff`). Slot `0` is a zeroed sentinel ("fallback to push constants / Set 1 UBO / Set 0 samplers"); allocations start at `1`.
  - **Exact 160-byte C++ / GLSL struct** (`Vulkan/Pipelines/PerDraw.hpp:11-23`, `PerDraw.cpp:813-854`, `Tools/VulkanShaders/bls/emitter.py:639-648`):
    ```cpp
    struct alignas(16) PerDrawData { // static_assert(sizeof == 160 && alignof == 16)
        /* 0x00 (  0) */ float    xform[16];          // 64 B: Ff/FfSem = row-major W*V*ProjNative; Ui = transposed ViewProj (c0..c3)
        /* 0x40 ( 64) */ float    params[4];          // 16 B: x=alphaRef(0..255), y=texStageMask/flags, z=colorOps(s0|s1<<3|s2<<6), w=alphaOps
        /* 0x50 ( 80) */ float    tex[12];            // 48 B: Ff/FfSem = stage 0/1 2x2+trans (or horizon fog rgb); Ui = vs c222 snap / ps c222 mode
        /* 0x80 (128) */ uint32_t texIndices[4];      // 16 B: PACKS EIGHT 16-bit bindless heap indices (stages 0..7):
                                                      //       texIndices[i] = (stage_i & 0xFFFF) | ((stage_{i+4} & 0xFFFF) << 16) for i=0..3
        /* 0x90 (144) */ uint32_t flags;              //  4 B: bitmask (decoded below)
        /* 0x94 (148) */ uint32_t boneBaseOffset;     //  4 B: vec4 row base in Set 3 binding 1 for skinned M2 c31..c223 (or c31..c255), 0 = none
        /* 0x98 (152) */ uint32_t shadowBaseOffset;   //  4 B: vec4 row base in Set 3 binding 1 for [p[0..15], misc, v[0..vRows-1]], 0 = none
        /* 0x9C (156) */ uint32_t pad;                //  4 B: LIVE FIELD = shadowHighBaseOffset (vec4 row base in Set 3 binding 1 for c224..c255!)
    };
    ```
  - **Exact `flags` bit definitions** (`PerDraw.hpp:26-30`, `Pipelines.cpp:725-786`, `Engine/Source/Gx/Types.h:24-38`):
    - **Bit 0 (`0x001`, `kPerDrawUseTransformBit`):** Read `xform`, `params`, `tex`, and bindless `texIndices` from `PerDrawData` instead of push constants / Set 0.
    - **Bit 1 (`0x002`, `kPerDrawShadowPassBit`):** `draw.isShadow == true` (R32F shadow-map caster pass).
    - **Bit 2 (`0x004`, `kPerDrawTranslatedBindlessBit`):** Translated bindless MDI path (`canUseTranslatedPerDraw`). Shaders test `(flags & 5u) != 0u`.
    - **Bits 3..7 (`0x0F8`):** Unused (0).
    - **Bits 8..15 (`0xFF00`, `kPerDrawBlendMask`):** Original `EGxBlend` enum (`(blend & 0xFFu) << 8`), preserved because `CanonicalPipelineBlend` merges Opaque (0) and AlphaKey (1) into one `VkPipeline`:
      `0` = `GxBlend_Opaque`, `1` = `GxBlend_AlphaKey`, `2` = `GxBlend_Alpha`, `3` = `GxBlend_Add`, `4` = `GxBlend_Mod`, `5` = `GxBlend_Mod2x`, `6` = `GxBlend_ModAdd`, `7` = `GxBlend_InvSrcAlphaAdd`, `8` = `GxBlend_InvSrcAlphaOpaque`, `9` = `GxBlend_SrcAlphaOpaque`, `10 (0xA)` = `GxBlend_NoAlphaAdd`, `11 (0xB)` = `GxBlend_ConstantAlpha`.
    - **Bits 16..31:** Unused (0).
  - **Decoding your observed hex values:**
    - `0x000`: Sentinel slot 0, OR `!usingPerDraw` draw that allocated a slot solely to carry `boneBaseOffset`/`shadowBaseOffset`/`shadowHighBaseOffset` (`Pipelines.cpp:774-778`).
    - `0x001`: `UseTransform` + `Opaque` (non-translated 3D FFP/DepthOnly or opaque UI).
    - `0x005`: `UseTransform | TranslatedBindless` + `Opaque` (Terrain, WMO, M2 opaque).
    - `0x007`: `UseTransform | ShadowPass | TranslatedBindless` + `Opaque` (translated shadow-map caster).
    - `0x105`: `UseTransform | TranslatedBindless` + `AlphaKey (1)`.
    - `0x201`: `UseTransform` + `Alpha (2)` (non-translated FFP such as sky/glare/raid icons, or UI / nameplate alpha quad).
    - `0x205`: `UseTransform | TranslatedBindless` + `Alpha (2)` (translated alpha world draw: M2/WMO/ribbons/particles/water).
    - `0x305`: `UseTransform | TranslatedBindless` + `Add (3)` (translated additive world draw).
    - `0x705`: `UseTransform | TranslatedBindless` + `InvSrcAlphaAdd (7)`.
    - `0x905`: `UseTransform | TranslatedBindless` + `SrcAlphaOpaque (9)`.
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines/PerDraw.hpp`, `PerDraw.cpp:813-854`, `Vulkan/Pipelines.cpp:723-786`, `Tools/VulkanShaders/bls/emitter.py:639-660`.
- **Stability:** Moderately high (baked into all built-in GLSL and ~1,600 offline-translated SPIR-V shaders; unused `flags` bits 3..7 and 16..31 could be assigned later).
- **Finding it in the binary:** Intercept `vkUpdateDescriptorSets` for Set 3 binding 0 (`STORAGE_BUFFER`, range `5242880` = `0x500000`). String anchor in exe: `"vulkan: pipelines: per-draw SSBO ring initialized (Set 3, %u slots, %u draws max)"`.

### 4.2 Register ring at Set 3, Binding 1 (`ss.bones.buffer`)

- **Answer:**
  - **Buffer:** `SlotSets::bones.buffer` (`STORAGE_BUFFER`, persistently host-mapped), **8 MiB** = `524,288` `vec4` rows per slot (3 slots = 24 MiB). Cursor `nextRow` resets to `1` every frame (row `0` is the unset sentinel). Threads reserve 4,096-row slabs atomically (`ReserveRows`) and bump-allocate tightly with zero padding.
  - **Exact shader lookup rules** (`Tools/VulkanShaders/bls/emitter.py:702-736`):
    - **Pixel shader:** `pixel cN` (`0..15`) = `ring[shadowBaseOffset + N]`; `misc` (`misc.x = alphaRef / 255.0`) = `ring[shadowBaseOffset + 16]` (falls back to Set 1 `regs.p[N]`/`regs.misc` when `vDrawIndex == 0 || shadowBaseOffset == 0`).
    - **Vertex shader (`ReadVertexReg(row)`):**
      ```glsl
      // 1. Compile-time DX9 `def c#` literals win first when relative addressing is present.
      if (row < 0 || row >= 256) return vec4(0.0);
      if (gl_InstanceIndex != 0) {
          // 2. ONLY emitted on shaders with manifest `flag shadow_high` (c224..c255):
          if (row >= 224) {
              uint hBase = draws[gl_InstanceIndex].shadowHighBaseOffset; // PerDrawData offset 156 (pad)
              if (hBase != 0u) return boneRows[hBase + uint(row - 224)];
              return regs.v[row];
          }
          // 3. ONLY taken when boneBaseOffset != 0 (skinned M2):
          if (row >= 31) {
              uint bBase = draws[gl_InstanceIndex].boneBaseOffset;
              if (bBase != 0u) return boneRows[bBase + uint(row - 31)];
          }
          // 4. Primary slice for c0..c30, AND for c31..c63 (or c31..c255) whenever boneBaseOffset == 0!
          uint sBase = draws[gl_InstanceIndex].shadowBaseOffset;
          if (sBase != 0u) return boneRows[sBase + 17u + uint(row)];
      }
      return regs.v[row];
      ```
  - **Variable block sizes (NOT fixed at 273 rows):**
    - Shadow slice (`UploadShadowRegisters`, `17 + vRows` rows):
      - `17` rows: non-translated VS (`FfSem.vert`) + translated PS.
      - `48` rows (`17 + 31`): skinned M2 with `boneBaseOffset != 0`.
      - `81` rows (`17 + 64`): all `vconst=64` shaders AND all `vconst=256` shaders without `bone_palette` (including shadow-receiving WMO `MapObj*:30..69`, clamped by `ResolveLargeVertexConstantRows`).
      - `241` (`17 + 224`) or `273` (`17 + 256`) rows: `vconst=256` shaders with `bone_palette` when `boneBaseOffset == 0` (e.g. `vsLiquidProcWater`, or `gxM2BonePaletteSsbo=0`) - this `16 + 1 + 256 = 273` is where the 273-row block size comes from.
    - Bone palette slice (`UploadBonePalette`): `3 * clampedBones` rows (up to 193 rows if `shadow_high`, else 225 rows).
    - High shadow slice (`UploadShadowHighRegisters`): always 32 rows (`kShadowHighMaxRows = 32`).
  - **When blocks are shared (deduplicated) between draws:**
    1. Per-thread 32-slot capture-pointer hint cache (`CapturedRegisterHints`, O(1) hit when consecutive/repeated draws point to the same deduplicated capture-bank register snapshot).
    2. Per-thread epoch MRU + 16-way content-addressed hash + exact `memcmp` cache (`ThreadPerDrawRegCache`; 4-way for `shadowHigh`). Any draws recorded by the same thread within the last 16 distinct payloads with byte-identical contents share the same base offset.
    3. Optional cross-worker lock-free 4096-entry 4-way `PacketRegisterCache` when CVar `gxVkSharedRegCache=1` (default `"0"`).
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines/PerDraw.cpp`, `Vulkan/VertexConstantPolicy.hpp`, `Tools/VulkanShaders/bls/emitter.py:702-736`.
- **Stability:** Moderately high (`17 + row`, `31`, and `224` splits are baked into all translated `.spv` files).
- **Finding it in the binary:** Set 3 binding 1 (`STORAGE_BUFFER`, range `8388608` = `0x800000`). Strings: `"vulkan: pipelines: failed to create the frame bone palette buffer"`, `"gxM2BonePaletteSsbo"`, `"gxVkSharedRegCache"`.

### 4.3 Why the projection matrix is at `shadowBaseOffset + 19` for only ~75% of world draws

- **Answer:**
  `shadowBaseOffset + 19` is vertex constant `c2` (`17 + 2`). WoW 3.3.5a's retail DX9 shaders use **five different vertex register conventions** across subsystems, plus fixed-function draws that do not use the register ring:

  | World Subsystem | Vertex Shaders | Projection Matrix | Layout / Transpose | ModelView / WorldView |
  |---|---|---|---|---|
  | **M2, WMO (`MapObj*`), Particles, Ribbons, Projected Decals, `ShadowMap`** (~75%) | `Diffuse_*`, `CDiffuse_*`, `Color_*`, `MapObj*`, `ShadowMap` | **`c2..c5`** (`shadowBaseOffset + 19..22`) | **Transposed** `m_projNative` | **`c31..c34`** (transposed `W*V`: `shadowBaseOffset + 48..51` if `boneBaseOffset==0`, else `boneBaseOffset + 0..3`) |
  | **Terrain** (most of remaining ~25%) | `Terrain:0..127` | **`c4..c7`** (**`shadowBaseOffset + 21..24`**) | **Non-transposed** `m_projNative` | **`c0..c3`** (`shadowBaseOffset + 17..20`, non-transposed `W*V`) |
  | **Detail Doodads (Grass/Clutter)** | `DetailDoodad:0..5` | **`c4..c7`** (**`shadowBaseOffset + 21..24`**) | **Non-transposed** `m_projNative` | **`c0..c3`** (`shadowBaseOffset + 17..20`, non-transposed `W*V`) |
  | **Liquid (Water, ProcWater, Magma)** | `vsLiquidWater*`, `vsLiquidProcWater*`, `vsLiquidMagma` | **`c0..c3`** (**`shadowBaseOffset + 17..20`**) | **Non-transposed** `m_projNative` | **`c5..c8`** (`shadowBaseOffset + 22..25`, non-transposed `ModelView`; `c4` = fog) |
  | **Weather & Water Ripples** | `rain`, `patter`, `snowpoint`, `sand`, `WaterRipples` | **Combined `VP`/`WVP` only:** weather `(V*P)^T` at `c2..c5` (or `c4..c7` for `sand`) in **Set 1 `Regs`**; `WaterRipples` `W*V*P` at `c0..c3` (`shadowBaseOffset + 17..20`) | Transposed (weather) / non-transposed (`WaterRipples`) | Folded into `VP` / `WVP` |
  | **Built-in / FFP World Draws** (Sky, Sun, Clouds, Glare, Horizon, Raid Icons, Floating Names, GPU ParticleQuads) | `Ff.vert`, `Msdf.vert`, `Ui.vert`, `ParticleTranslated.vert` | **Not in register ring** (`shadowBaseOffset == 0`): combined `W*V*ProjNative` in `PerDrawData::xform` (offset 0) or push constants `pc.xform` (except `ParticleTranslated.vert` reading `c2..c5` from **Set 1 `Regs`**) | Non-transposed (`Ff.vert`) / transposed (`Ui`/`Msdf`/`ParticleTranslated`) | Combined in `xform` |

- **Where:** `Engine/Source/ShaderEffect/ShaderEffect.cpp:321-346`, `WoW/Source/WorldClient/MapRenderChunk.h:218-243`, `MapRenderChunk.cpp:2961-2977`, `DetailDoodad.h:54-76`, `DetailDoodad.cpp:347-364`, `WoW/Source/LiquidSystem/Liquid.h:39-49`, `LiquidMaterial.cpp:55-62, 290-335`, `Rain.cpp:621`, `Snow.cpp:375`, `Sand.cpp:363`, `WaterRipple.cpp:148`.
- **Stability:** Very high (fixed by retail 3.3.5a DX9 `.bls` shader bytecode).
- **Finding it in the binary:** Match the pipeline's vertex `VkShaderModule` hash against `VulkanShaders/manifest.txt` (`Terrain:*`/`DetailDoodad:*` -> `c4..c7` non-transposed; `vsLiquid*` -> `c0..c3` non-transposed; `Diffuse_*`/`CDiffuse_*`/`Color_*`/`MapObj*` -> `c2..c5` transposed).

### 4.4 Base for vertex registers of static building (WMO / `MapObj`) draws

- **Answer:**
  Static building (WMO) draws **never** use `boneBaseOffset` (`boneBaseOffset == 0` always; none of the 117 `MapObj*` vertex shaders in `manifest.txt` carry `flag bone_palette`). They use **two** bases in Set 3 binding 1:
  1. **`c0..c63` -> `ring[shadowBaseOffset + 17 + N]`** (an **81-row** `17 + 64` block):
     - `c2..c5` (transposed `m_projNative`): `shadowBaseOffset + 19..22`
     - `c9..c12` (sun/interior lighting): `shadowBaseOffset + 26..29`
     - `c13` (specular): `shadowBaseOffset + 30`
     - `c17..c27` (`LocalLights`, 11 vec4s): `shadowBaseOffset + 34..44`
     - `c28..c29` (diffuse/emissive): `shadowBaseOffset + 45..46`
     - `c30` (fog params): `shadowBaseOffset + 47`
     - **`c31..c34` (transposed `World * View`):** **`shadowBaseOffset + 48..51`**
  2. **Cascade shadow matrices `c224..c235` on shadow-receiving WMO permutations (`MapObj*:30..39`, `:60..69`, manifest `flag shadow_high`) -> `ring[shadowHighBaseOffset + (N - 224)]`**, where `shadowHighBaseOffset = *(uint32_t*)(perDraw + 0x9C)` (`PerDrawData::pad`).
- **Where:** `WoW/Source/WorldClient/MapObj.cpp:774-775, 848-863, 956, 1236, 1256`, `Engine/Source/ShaderEffect/ShadowCache.cpp:379`, `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/VertexConstantPolicy.hpp:19-36`, `Vulkan/Pipelines/PerDraw.cpp:597-660`.
- **Stability:** Very high for register indices; moderately high for the `shadowHighBaseOffset` split (baked into translated SPIR-V).
- **Finding it in the binary:** Match `MapObj*` shaders in `VulkanShaders/manifest.txt`, confirm `boneBaseOffset == 0`, read `c0..c63` at `shadowBaseOffset + 17 + N` and `c224..c235` at `*(uint32_t*)(perDraw + 156) + (N - 224)`.

### 4.5 Terrain `vkCmdDrawIndexedIndirectCount` layout and CPU-side per-chunk copies

- **Answer:**
  All coalesced Multi-Draw Indirect (MDI) batches (Terrain, WMO, M2) share three per-frame-slot persistently host-mapped buffers (`Vulkan/Pipelines/Indirect.hpp`, `Indirect.cpp`, `Pipelines.cpp:881-1065`):
  1. **`SlotSets::indirectBuffer`** (`65,536 x 20 B = 1.25 MiB/slot`, `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | STORAGE_BUFFER_BIT`, mapped at `ss.indirectMapped`):
     - Standard 20-byte `VkDrawIndexedIndirectCommand`:
       `+0x00 uint32_t indexCount`, `+0x04 uint32_t instanceCount` (always `1`), `+0x08 uint32_t firstIndex`, `+0x0C int32_t vertexOffset` (absorbed base vertex), `+0x10 uint32_t firstInstance` (`drawIdx` into Set 3 binding 0 `PerDrawData[]`).
  2. **`SlotSets::indirectCountBuffer`** (`8,192 x 4 B = 32 KiB/slot`, mapped at `ss.indirectCountMapped`): flat `uint32_t` array.
     - **Why Terrain uses `vkCmdDrawIndexedIndirectCount` even with GPU culling OFF (`gxHiZCulling=0` default):** Whenever `hasDrawIndirectCount` is supported, `Pipelines.cpp:977-981, 1058` still allocates a count slot, writes `drawCount` directly on the CPU into `indirectCountMapped`, writes every 20-byte command directly on the CPU into `indirectMapped`, and issues `vkCmdDrawIndexedIndirectCount`. Only draws with `gpuCullFlags != 0` (opaque exterior WMO via `gxWmoGpuCull=1`, opaque root/doodad M2 via `gxVkM2GpuCull=1`, and Terrain only when `gxHiZCulling=1`) have their commands compacted on GPU by `HiZCull.comp`.
  3. **`SlotSets::cullInputBuffer`** (`32,768 x 64 B = 2 MiB/slot`, mapped at `ss.cullInputMapped`, used when `gpuCullFlags != 0`):
     ```cpp
     struct alignas(16) GpuCullItem { // static_assert(sizeof == 64)
         /* 0x00 */ float    bmin[4];        // xyz = world AABB min; w = float(flags): 1=HiZ, 2=Frustum, 4=StationaryHiZ
         /* 0x10 */ float    bmax[4];        // xyz = world AABB max; w = 0
         /* 0x20 */ uint32_t indexCount;
         /* 0x24 */ uint32_t instanceCount;  // 1
         /* 0x28 */ uint32_t firstIndex;
         /* 0x2C */ int32_t  vertexOffset;
         /* 0x30 */ uint32_t firstInstance;  // drawIdx into PerDrawData[]
         /* 0x34 */ uint32_t outCmdBase;     // base index in indirectBuffer[]
         /* 0x38 */ uint32_t countSlot;      // index in indirectCountBuffer[] (countByteOffset / 4)
         /* 0x3C */ uint32_t pad;
     };
     ```
  4. **CPU-side per-chunk copies exist at two levels:**
     - **Mapped Vulkan buffers:** Under default `gxHiZCulling=0`, Terrain `indirectMapped` and `indirectCountMapped` are already CPU-written before submit, and each command's `firstInstance` points into `perDrawMapped` -> `shadowBaseOffset` -> `bones.buffer` (terrain chunk origin `c23` is at `shadowBaseOffset + 40`, `c28..c36` = 3 point lights). For GPU-culled batches, `cullInputMapped` holds the complete pre-cull CPU list plus world AABBs.
     - **WorldClient CPU terrain objects:** `CMap::m_areaTable[4096]` (64x64 `CMapArea*`) -> `CMapArea::m_mapChunks[256]` (`CMapChunk*`: `m_bbox`, `m_sphere`, `m_topLeftCoords`, `m_height`, `m_normals`, `m_areaId`, `m_renderChunk`) -> `CMapRenderChunk` (`m_vec1` origin, `m_sphere`, `m_layers[4]`, `m_preparedLighting`). Visible chunks are also collected per frame in `CWorldScene::sortTable.m_renderChunkList[24]` and file-static `s_visibleTerrainChunks` in `World.cpp:4487`.
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines/Indirect.hpp/.cpp`, `Vulkan/Pipelines.cpp:881-1065`, `Shaders/HiZCull.comp`, `WoW/Source/WorldClient/MapRenderChunk.h/.cpp`, `World.cpp:4479-4684`.
- **Stability:** `VkDrawIndexedIndirectCommand` (20 B) is fixed by Vulkan spec; `GpuCullItem` (64 B) is coupled to embedded `HiZCull.comp`; `CMapChunk`/`CMapRenderChunk` headers are stock-derived with custom trailing fields (do not trust 32-bit `/* 00xx */` comments on x64).
- **Finding it in the binary:** Intercept `vkCmdDrawIndexedIndirectCount` and `HiZCull.comp` (`set 0 binding 0` = `InCullItems`). String anchor: `"vulkan: pipelines: Multi-Draw Indirect ring buffer initialized (%u slots, %u commands max per slot)"`.

### 4.6 Why Descriptor Set 1 `Regs { p[16], misc, v[] }` reads as zero in the world

- **Answer:**
  - **Layout** (`UNIFORM_BUFFER_DYNAMIC`, 4 MiB chunks, descriptor range `4368` B = `0x1110`):
    `+0x000` `vec4 p[16]` (256 B), `+0x100` `vec4 misc` (16 B), `+0x110` `vec4 v[64]` (1296 B total) or `vec4 v[256]` (4368 B total).
  - **Why it is all zeros for normal world draws (`Pipelines.cpp:791-794`, `Regs.cpp:232-245, 349-355`):**
    Whenever a draw's constants live in Set 3 binding 1 (`shadowBaseOffset != 0` and, if `shadow_high`, `shadowHighBaseOffset != 0`), `Pipelines.cpp` passes `shadowRegisters = true` to `RegsSlice()`. `RegsSlice()` allocates **one shared zero-filled 4368-byte "neutral" slice per thread per frame** and rebinds that exact slice for every translated world draw. Every translated SPIR-V still declares Set 1 binding 0 as its fallback, and reusing one zeroed slice avoids UBO copies, hashing, and dynamic-offset churn across MDI batches.
  - **When Set 1 `Regs` IS populated and read:**
    1. Fallback mode `gxTranslatedBindlessMdi=0` (all translated draws).
    2. Generated `ff` weather companion draws (`rain`/`patter`/`sand`/`snowpoint` + `*@ff` pixel shaders, which lack `flag shadow_regs`).
    3. GPU-instanced translated particles (`ParticleTranslated.vert`, which sets `vDrawIndex = 0u` and reads `regs.v[2..7, 30..33]` + translated PS `regs.p[]`).
    4. Fixed-function `EyeLinear` projected texgen (`FfSem.vert:76-82` reads projection planes from `regs.v[58..63]`).
    5. Ring overflow fallback (if `PerDrawBuffer` 32,768 entries or 8 MiB `bones` ring overflows).
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines/Regs.cpp`, `Vulkan/Pipelines.cpp:694-798`, `Vulkan/Pipelines/Layouts.cpp:11-30`, `Shaders/ParticleQuad.glsl:60-77`, `Shaders/FfSem.vert:76-82`.
- **Stability:** High (part of translated shader ABI).
- **Finding it in the binary:** Set 1 binding 0 (`UNIFORM_BUFFER_DYNAMIC`, range `0x1110`, buffer `0x400000`). Strings: `"vulkan: pipelines: uniform ring chunk #%u (%u KiB) made for a frame slot"`, `"gxTranslatedBindlessMdi"`.

---

## 5. Shaders and Draw Identification

### 5.1 Built-in shader programs absent from `VulkanShaders/manifest.txt`

- **Answer:**
  The Vulkan backend embeds **18** precompiled SPIR-V modules directly in `.rdata` via C++ `.inc` arrays (`Engine/Source/Gx/CGxDeviceVulkan/Shaders/Compile.py`).
  - **12 draw-pipeline modules** created in this exact deterministic order in `Vulkan/Pipelines/Programs.cpp:38-56` during `pipelines::Init()` (before any manifest `.spv` loads):

    | Order | Enum | GLSL Source | SPIR-V Size | What Draws With It |
    |---:|---|---|---:|---|
    | 1 | `VertexProgram::FixedFunction` | `Ff.vert` | 5,048 B | 3D/2D FFP without VS/PS: sky dome, clouds, sun/moon, sun glare & occlusion query, low-detail horizon, floating raid-target icons, world-text PvP icons, minimap mask. |
    | 2 | `VertexProgram::Ui` | `Ui.vert` | 5,488 B | **Intercepted by name** (`"UI"`, `"UI:0"`, `"UI:1"`) in `OwnProgramOf()` BEFORE `manifest::ByMd5` (so the manifest's `UI` entries are never loaded!). Draws all `CSimpleRender` UI quads, **nameplate bars/borders/icons/glow**, cursor, bitmap text. |
    | 3 | `VertexProgram::FixedFunctionSemantic` | `FfSem.vert` | 7,780 B | FFP VS paired with translated PS (`GxRs_VertexShader == nullptr`): **ALL `FFX` bloom/post-process passes** (`FFXBox4`, `FFXGauss4`, `FFXGlow`, `FFXDeath`), EyeLinear projected decals, non-translated shadow casters. |
    | 4 | `FragmentProgram::FixedFunction` | `Ff.frag` | 12,180 B | 2-stage D3D9 FFP combiner paired with `Ff.vert` or `ParticlePulling.vert`. |
    | 5 | `FragmentProgram::Ui` | `Ui.frag` | 4,212 B | Intercepted by name `"UI"`. Draws UI quads, **nameplate bars/borders/icons**, bitmap fonts (`MSDFMode=0`), cursor. |
    | 6 | `FragmentProgram::Desaturate` | `Desaturate.frag` | 2,964 B | Intercepted by name `"Desaturate"`. Paired with `Ui.vert` for desaturated UI icons. |
    | 7 | `FragmentProgram::FixedFunctionTranslated` | `FfTranslated.frag` | 13,124 B | 3-stage FFP combiner in translated varying interface (translated VS with no PS, or EyeLinear decals with `FfSem.vert`). |
    | 8 | `VertexProgram::Msdf` | `Msdf.vert` | 3,172 B | Default `MSDFMode=1`: draws **ALL MSDF text** - **3D floating unit names (`PlayerName`)**, combat text (`WorldText`), **nameplate text**, and all 2D UI text. |
    | 9 | `FragmentProgram::Msdf` | `Msdf.frag` | 7,112 B | Multi-channel SDF text shader (`set 0` binding `0` + bindings `12..15`, `samplerMask = 0xF001`). |
    | 10 | `FragmentProgram::ShadowR32f` | `ShadowR32f.frag` | 3,892 B | R32F shadow-map depth writer when no translated PS is bound. (`DepthOnly` has no fragment stage.) |
    | 11 | `VertexProgram::ParticleQuads` | `ParticlePulling.vert` | 4,156 B | Instanced FFP billboard particle quads (`TRIANGLE_STRIP`, 4 verts, 32 B/instance). |
    | 12 | `VertexProgram::ParticleQuadsTranslated` | `ParticleTranslated.vert` | 5,368 B | Instanced translated billboard particle quads (`DrawParticleQuads`, paired with translated `Combiners_*`). |

  - **3 present / upscale modules** (`Vulkan/Present.cpp:292-321`): `Present.vert` (1,148 B), `Present.frag` (1,732 B, swapchain gamma LUT pass), `WorldUpscale.frag` (1,964 B, sharpen upscale when `gxWorldRenderScale < 100`).
  - **3 compute modules** (`Vulkan/HiZ.cpp:361, 435, 450`): `HiZDownsample.comp` (3,152 B), `HiZDownsampleMS.comp` (3,772 B), `HiZCull.comp` (9,652 B).
  - **Mapping to the 4 programs you observed:**
    - "the names" -> **`Msdf.vert` + `Msdf.frag`** (or `Ui` when `MSDFMode=0`), plus `Ff.vert` + `Ff.frag` for raid-target icons above names.
    - "the UI" AND "name plates" -> **Nameplates do NOT have a dedicated shader.** Both use **`Ui.vert` + `Ui.frag`** (+ `Desaturate.frag` + `Msdf.vert`/`Msdf.frag`). The extra world built-in pair you saw is `Ff.vert` + `Ff.frag` (sky/glare/horizon/raid icons) and/or `ParticleTranslated.vert`.
    - "screen-space program" -> **`FfSem.vert`** (for FFX bloom `FFXBox4`/`FFXGauss4`/`FFXGlow`) and **`Present.vert` + `Present.frag`**.
  - **Could they be given manifest names?** Not directly inside `manifest.txt` as-is (because `manifest::ByMd5` keys strictly on retail DX9 `.bls` MD5s). The cleanest way for WowClient64 to expose them to layers would be calling `vkSetDebugUtilsObjectNameEXT` with the exact strings already passed to `CreateModule(..., what)` (`"Ff.vert"`, `"Ui.vert"`, `"Msdf.vert"`, `"FfSem.vert"`, `"Present.vert"`, etc.) whenever `VK_EXT_debug_utils` is available (currently `VK_EXT_debug_utils` is only enabled when validation is requested and `vkSetDebugUtilsObjectNameEXT` is never called).
- **Where:** `Engine/Source/Gx/CGxDeviceVulkan/Shaders/Compile.py`, `Vulkan/Pipelines/Programs.cpp`, `Vulkan/Present.cpp`, `Vulkan/HiZ.cpp`, `CGxDeviceVulkanShader.cpp:37-89, 343-355`.
- **Stability:** Creation order in `Programs.cpp:40-54` is stable unless a new built-in enum is added; SPIR-V byte sizes change whenever `.vert`/`.frag` sources are edited.
- **Finding it in the binary:** Record the first 12 `vkCreateShaderModule` calls during device init (or identify by descriptor bindings: `Msdf.frag` uniquely binds `set 0` bindings `0, 12, 13, 14, 15`; `Ui.frag` binds `set 0` binding `0` + `set 2` binding `0`; `Present.frag` binds `set 0` binding `0` + binding `1` UBO). In the exe, search `.rdata` for `"Ff.vert"`, `"Ui.vert"`, `"FfSem.vert"`, `"Msdf.vert"`, `"ShadowR32f.frag"`, `"ParticleTranslated.vert"`.

### 5.2 Telling world floating names apart from screen UI, and nameplates from ribbons/trails

- **Answer:**
  **A. World floating names (`PlayerName`) vs Screen UI / Nameplate text / Combat text (`WorldText`):**

  | Signal | World Floating Name (`s_playerNameBatch`) | Screen UI / Nameplate Text / `WorldText` |
  |---|---|---|
  | **Pass timing** | **Inside world pass**, BEFORE `FFX::Finish()` (bloom) | **After `FFX::Finish()`**, in `CSimpleTop::OnLayerRender()` |
  | **Viewport `maxDepth`** | **`0.94f`** | **`1.0f`** |
  | **Pipeline depth state** | **`depthTestEnable = VK_TRUE`, `depthWriteEnable = VK_TRUE`** | **`depthTestEnable = VK_FALSE`, `depthWriteEnable = VK_FALSE`** |
  | **Push constant `pc.params.x` (`alphaRef`)** | **`1.0f`** | **`0.0f`** |
  | **MSDF push constant `pc.tex[0].x` (byte offset 80)** *(when `MSDFMode != 0`)* | **`1.0f`** (`is3dVal`, `pc.tex[0].y == 0.0f`) | **`0.0f`** (`pc.tex[0].y` = 0/1/2 outline hint) |
  | **Matrix (`pc.xform` for `Msdf`, `PerDrawData::xform` for `Ui`)** | 3D **perspective** `ViewProj^T` (`xform[3] != (0,0,0,1)`) | 2D **ortho** (`xform[3] == (0,0,0,1)`) |
  | **Raid-target icon above name** | World pass (`maxDepth = 0.94`), `Ff.vert`+`Ff.frag` (`flags = 0x201`), `depthTest = 0`, 1 quad | UI raid icons: after bloom (`maxDepth = 1.0`), `Ui.vert`+`Ui.frag` |

  *(Note: `Msdf` never uses `PerDrawData`; `firstInstance == 0` and all control/xform data are in the 128-byte push constants.)*

  **B. Nameplates (`CGNamePlateFrame`) vs Ribbons/Trails (`CRibbonEmitter`) and Particles (`CParticleEmitter2`):**

  | Signal | Nameplate (`CGNamePlateFrame`) | Ribbon / Trail (`CRibbonEmitter`) | Particle (`CParticleEmitter2`) |
  |---|---|---|---|
  | **Pass timing** | **UI pass (`FRAME_STRATA_WORLD = 0`)**, **AFTER `FFX::Finish()`**, before HUD | **World pass**, **BEFORE `FFX::Finish()`** | **World pass**, **BEFORE `FFX::Finish()`** |
  | **Viewport `maxDepth`** | **`1.0f`** | **`0.94f`** | **`0.94f`** |
  | **Shaders** | Built-in `Ui.vert`/`Ui.frag` + `Msdf.vert`/`Msdf.frag` | Translated `Color_T1`/`CDiffuse_T1` + `Combiners_*` | CPU: translated `Color_T1`+`Combiners_*`; GPU: `ParticleTranslated.vert` + translated PS |
  | **`PerDrawData::flags`** | Bit 2 (`0x4`) = **0** (`0x201`/`0x301`), `shadowBaseOffset == 0` | Bit 2 (`0x4`) = **1** (`0x205`/`0x305`/`0x005`), `shadowBaseOffset != 0` | CPU: bit 2 = **1**, `shadowBaseOffset != 0`; GPU: `firstInstance == 0` (Set 1 `Regs`) |
  | **Depth test** | **`depthTestEnable = VK_FALSE`**, `depthWriteEnable = VK_FALSE` | **`depthTestEnable = VK_TRUE`** | **`depthTestEnable = VK_TRUE`** |
  | **Geometry** | `GxVBF_PCT` (stride 24), `TRIANGLE_LIST`, 2D ortho | `GxVBF_PCT` (stride 24), `TRIANGLE_LIST`, 3D world | CPU: `TRIANGLE_LIST`; GPU: **`TRIANGLE_STRIP` 4 verts x `instanceCount`**, stride 32 |

  *(Nameplates vs regular HUD UI share shaders and state; their distinguishing feature on the Vulkan stream is order: all `FRAME_STRATA_WORLD` nameplates draw immediately after `FFX::Finish()` and before all `FRAME_STRATA_BACKGROUND..TOOLTIP` HUD frames.)*
- **Where:** `WoW/Source/Game/GameClient/PlayerName.cpp:102, 145, 328-477`, `Engine/Source/Gxu/GxuFontMiscClasses.cpp:1012-1039, 1236-1322`, `WoW/Source/Ui/WorldFrame.cpp:1968, 2098, 2597-2623`, `WoW/Source/Ui/NamePlateFrame.cpp:531-664`, `Engine/Source/Frame/CSimpleTop.cpp:1165-1185`, `Engine/Source/Model2/CM2SceneRender.cpp:1377-1418, 1950-2045`.
- **Stability:** Very high (core 3.3.5a pass separation, `0.94f` depth band, and depth test/write flags).
- **Finding it in the binary:** Directly observable from Vulkan calls (`VkViewport::maxDepth`, `depthTestEnable`/`depthWriteEnable`, push constant offset 80, `PerDrawData::flags` bit 2, shader identity).

### 5.3 Object culling pipeline and whether culled objects still draw into shadows

- **Answer:**
  1. **Main-pass culling happens in two stages:**
     - **Stage 1 - CPU traversal & culling** (runs FIRST in `CWorldScene::Render`, lines `75-176`, before `CShadowQuery::Update` at `:220`):
       - Distance/far-clip/fade culling (`World::s_farClip`, `s_fadeDistMinSqr[fadeLevel]`, `UpdateObjectFadeouts`).
       - Frustum & WMO portal culling across 64 front-to-back distance buckets (`CWorldScene::sortTable`).
       - CPU software occlusion: 1D 384-column horizon clip buffer (`CWorldScene::s_clipBuffer[384]`, culls objects at `view.z >= 50.0` yd below the horizon curve) + convex occluder polygons (`CWorldOcclusion::QueryVolumes`). *(Optional CPU Hi-Z readback requires both `gxHiZCulling=1` and `gxHiZReadback=1`, both default `0`.)*
       - Hardware occlusion queries are **never** used for object culling.
     - **Stage 2 - GPU compute culling (`Shaders/HiZCull.comp`):** Dispatched in `slot.pre` before the world pass (never on shadow passes: `Pipelines.cpp:883` checks `!draw.isShadow`). Enabled by default for opaque exterior WMO spans (`gxWmoGpuCull=1`) and opaque root/doodad M2 chunks (`gxVkM2GpuCull=1`) using `kCullFrustum | kCullStationaryHiZ` (frustum every frame, Hi-Z only when camera is stationary). Full-time Hi-Z (`gxHiZCulling`) defaults to `0`.
  2. **Are culled objects still drawn into the shadow pass? YES.**
     `CShadowQuery::Update()` (`ShadowQuery.cpp:213-1390`) runs an **independent spatial gather** directly over `CMap::entityList`, `CMap::QueryWmoCandidatesBoxXY`, and terrain chunk `m_doodadDefLinkList`. It **never checks** `m_culled`, `sortTable`, horizon occlusion, or GPU Hi-Z, so objects behind the camera or occluded by hills/buildings still cast shadows into view. Shadow casters are filtered only by:
     - Sun-space orthographic cascade frustums (`m_bandFrustums[0..2]`).
     - Projected camera-frustum tightening & scissor (`shadowCull=1`, `shadowScissor=1`) - intentionally skipped for far static tiles (`queryFlags == 8`) and cached near-static WMO shadows (`CachedWmo`).
     - Sun-space occlusion volumes (`CWorldOcclusion::QueryVolumes` on terrain chunks).
     - Doodad fade distance (`IsBeyondFadeDistance` - faded-out doodads are skipped in shadows too).
     - Radius thresholds (`minRadius = {0.25, 2.0, 10.0}` yd per band, `gxShadowCullSmall=1` skipping `radius < 1.0` yd beyond `45` yd) and hidden entities (`m_staticFlags & 0x4`).
- **Where:** `WoW/Source/WorldClient/CWorldSceneRender.cpp:74-260`, `CWorldOcclusion.cpp:522-655`, `ShadowQuery.cpp:67-108, 213-1390`, `Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines.cpp:881-895`, `Shaders/HiZCull.comp`.
- **Stability:** High for CPU culling and `CShadowQuery`; medium for GPU compute culling CVars/heuristics.
- **Finding it in the binary:** Shadow draws have `PerDrawData::flags & 2` and `R32_SFLOAT` target. CVars: `"shadowCull"`, `"shadowScissor"`, `"gxShadowCullSmall"`, `"gxHiZCulling"`, `"gxWmoGpuCull"`, `"gxVkM2GpuCull"`.

### 5.4 Occlusion query draws (`colourMask == 0 && depthWrite == 0`)

- **Answer:**
  - **There is only ONE occlusion query draw in the entire client:** **`DayNight::DNGlare::GetQueryOcclusion()`** (`WoW/Source/WorldClient/DayNight.cpp:3197-3282`, gated by CVar `occlusion`), which counts visible sun/planet pixels for lens-flare fade.
  - **Is `colourMask == 0 && depthWrite == 0` always true of it (and exclusive in release)? YES:**
    - `GetQueryOcclusion()` unconditionally sets `GxRs_ColorWrite = 0`, `GxRs_DepthWrite = 0`, viewport depth `[0.9990234375, 1.0]`, `VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP`, and `Ff.vert` + `Ff.frag`.
    - Every other `GxRs_ColorWrite = 0` draw in release builds (PCF shadow depth, transparent M2 depth-prepass `m_curElement->m_flags & 1`) has **`depthWrite == 1`**.
  - **Explicit Vulkan marker: YES - `vkCmdBeginQuery` / `vkCmdEndQuery`!**
    - Strictly bracketed by `vkCmdBeginQuery(cmd, pool, queryIndex, ...)` and `vkCmdEndQuery(cmd, pool, queryIndex)` on a `VK_QUERY_TYPE_OCCLUSION` pool (`kMaxQueries = 64`).
    - `QueryBegin` flushes parallel replay and `Frame.cpp:1050, 1065` flushes pending MDI batches before both begin and end, so the occlusion draw is **always recorded directly on the primary command buffer** (never inside secondary buffers or MDI) and is the sole draw inside the query bracket. Track `vkCmdBeginQuery`/`vkCmdEndQuery` directly in your layer.
- **Where:** `WoW/Source/WorldClient/DayNight.cpp:269-272, 3197-3282`, `DayNightRender.cpp:258`, `Engine/Source/Gx/CGxDeviceVulkan/CGxDeviceVulkanQuery.cpp`, `Vulkan/Queries.cpp`, `Vulkan/Frame.cpp:1045-1072`.
- **Stability:** Very high (standard Vulkan 1.0 API + unchanged stock `DNGlare`).
- **Finding it in the binary:** Intercept `vkCreateQueryPool` (`VK_QUERY_TYPE_OCCLUSION`, `queryCount == 64`), `vkCmdBeginQuery`, and `vkCmdEndQuery`. String anchor: `"vulkan: queries: %u occlusion queries, %s"`.

---

## 6. Lighting

### 6.1 Local (point) light assignment and CPU readability

- **Answer:**
  **All active runtime point lights in the world live in ONE CPU-readable spatial hash grid on `World::s_m2Scene`:**
  - **`CM2Scene* World::s_m2Scene`** (`sizeof = 0x640`):
    - `+0x0030` `CM2Light* m_lightList` (directional lights; usually empty because global sun `CMap::s_mapLight` is added explicitly per receiver)
    - `+0x0038` `M2PointLightGrid<CM2Light>* m_lightGrid` (64x64 toroidal grid, **20-yard cells**: `cell = floor(coord * 0.05f) & 63`)
    - `+0x0040` `uint32_t m_lightTopologyEpoch`
  - **`M2PointLightGrid<CM2Light>`** (`Engine/Source/Model2/M2PointLightGrid.h`, `sizeof = 0x8208`):
    - `+0x0000` `CM2Light* m_heads[4096]` (`0x8000` B, indexed `[x * 64 + y]`) - intrusive list via `CM2Light::m_lightNext (+0x70)`
    - `+0x8000` `uint64_t m_rows[64]` (`0x200` B) - occupied `y` bitmask per column `x`
    - `+0x8200` `uint64_t m_columns` (`0x08` B) - occupied `x` column bitmask
    - Walk set bits in `m_columns` -> `m_rows[x]` -> `m_heads[x*64+y]` -> `m_lightNext` to enumerate **every active point light in the scene** directly from CPU memory.
  - **`class CM2Light`** (`Engine/Source/Model2/M2Light.h`, `sizeof = 0x78`):
    - `+0x0000` `CM2Scene* m_scene`, `+0x0008` `uint32_t m_stamp`, `+0x000C` `M2LIGHTTYPE m_type` (`0` = direct, `1` = point)
    - `+0x0010` `C3Vector m_pos` (**live world-space position, yards**)
    - `+0x001C` `C3Vector m_viewPos` (lazily cached view-space pos), `+0x0028` `C3Vector m_dir`
    - `+0x0034` `C3Vector m_ambColor`, `+0x0040` `C3Vector m_dirColor` (**point light RGB * intensity * model alpha**), `+0x004C` `C3Vector m_specColor`
    - `+0x0058` `float m_constantAttenuation` (`0.0f`), `+0x005C` `float m_linearAttenuation` (`0.7f`), `+0x0060` `float m_quadraticAttenuation` (`0.03f`)
    - `+0x0064` `uint32_t m_visible`, `+0x0068` `CM2Light** m_lightPrev`, `+0x0070` `CM2Light* m_lightNext`
  - **Per-receiver assignment (`CM2Scene::SelectPointLights`, `M2Scene.cpp:1254`):**
    Scans cells overlapping `[center - r, center + r]` expanded by `+/-0.5` cells (`+/-10` yd) and keeps the **4 closest** point lights by squared distance in `CM2Lighting` (`sizeof = 0xE8`: `m_lights[4]` at `+0x88`, `m_lightDist[4]` at `+0xA8`, `m_lightCount` at `+0xB8`).
    - **M2 Models:** Persistent on CPU at `CM2Model::m_lighting (+0x0278)`; uploaded to vertex regs `c17..c27` (`LocalLights`: `m_color[4]` at `c17..c20`, view-space `m_position[4]` at `c21..c24`, constant/linear/quadratic attenuation at `c25..c27`).
    - **Terrain Chunks:** Persistent for current frame at `CMapRenderChunk::m_preparedLighting (+0x0178, sizeof = 0xA8)` holding the **first 3** point lights (camera-relative `pos = light->m_pos - s_activeWorldView`), uploaded to terrain `c28..c36`.
    - **WMO Groups:** Transient per frame in static vector `s_prepItems` inside `CWorldScene::RenderMapObjDefGroups` (`World.cpp:3465`), uploaded to `c17..c27`. **Important fact:** Static WMO `MOLT` lights are **NOT instantiated as runtime `CMapLight`s in 3.3.5a** (`Map.cpp:2419` leaves `m_lightsArray` all `nullptr`; static WMO lighting is baked in `MOCV` vertex colors). Dynamic point lights on WMOs come solely from `World::s_m2Scene->m_lightGrid`.
    - **Liquids:** Transient stack `CM2Lighting` during draw (`LiquidEnvironment.cpp:77`).
    - **`CGxDevice::m_lights[4] (+0x25E8)`:** Fixed-function path only (not populated on Vulkan shader draws).
- **Where:** `Engine/Source/Model2/M2PointLightGrid.h`, `M2Light.h/.cpp`, `M2Scene.h/.cpp:1243-1278`, `M2Model.cpp:7231`, `Engine/Source/ShaderEffect/ShaderEffect.cpp:216, 737`, `WoW/Source/WorldClient/MapRenderChunk.h/.cpp:3017, 3340`, `World.cpp:3454-3485`, `Map.cpp:2419`.
- **Stability:** High for `CM2Light`, `CM2Lighting`, and `CM2Scene::m_lightList (+0x30)` / `m_lightGrid (+0x38)`. `M2PointLightGrid` is a WowClient64 optimization keeping `m_heads[4096]` at `+0x0000` and appending bitmasks `m_rows[64]` / `m_columns` at `+0x8000` / `+0x8200`.
- **Finding it in the binary:** `World::s_m2Scene` is referenced directly in `CGWorldFrame::OnWorldRender` and `CWorldScene::Render`; dereference `*(M2PointLightGrid<CM2Light>**)(s_m2Scene + 0x38)`. `CMap::s_mapLight` has RTTI `.?AVCMapLight@@` and heap tag `"WLIGHT"` (`Map.cpp:813`), with `m_light` at `+0x0078`.

### 6.2 Live world positions of lights attached to moving models

- **Answer:**
  **YES.** Every visible light attached to any moving/animated M2 (held torches, spells, missiles, creatures, campfires) has a **live world-space position** updated every frame on CPU:
  - Owned inside `CM2Model::m_lights (+0x0270)` (`M2ModelLight` array, `sizeof = 0xE0`, embedding `CM2Light m_light` at `+0x0068`, so `m_pos` is at `M2ModelLight +0x0078` = `CM2Light +0x0010`), AND automatically linked/re-linked into **`World::s_m2Scene->m_lightGrid (+0x0038)`** via `CM2Light::SetPosition`.
  - Updated in `CM2Model::AnimateSTCore` (`M2Model.cpp:2649-2675`):
    `light->m_light.SetPosition(lightData->m_position * this->m_boneMatrices[lightData->m_bone] * this->m_scene->m_viewInv);`
    (converting animated bone view-space back to world space).
  - Animated color (`m_diffuseColorTrack * m_diffuseIntensityTrack * m_effectiveAlpha`) is written to `m_light.m_dirColor (+0x40)` (`M2Model.cpp:6527-6529`).
  - **Thread-safety detail:** Any M2 with `data->m_lights.m_count > 0` is explicitly excluded from parallel worker animation (`M2Scene.cpp:414, 2270, 2285`) and always animates on the main thread, so `m_lightGrid` is race-free once `CM2Scene::Animate` completes (before Terrain/WMO/M2 draws).
  - **3.3.5a quirk:** M2 attenuation tracks are never animated/applied; all M2 point lights keep the default `(constant = 0.0f, linear = 0.7f, quadratic = 0.03f)`.
- **Where:** `Engine/Source/Model2/M2ModelLight.h`, `M2Model.cpp:2648-2675, 6481-6531, 8259-8272`, `M2Scene.cpp:414, 2270, 2285`, `M2Light.cpp:89-91, 481`.
- **Stability:** High.
- **Finding it in the binary:** Walk `World::s_m2Scene->m_lightGrid` (see 6.1); every live `CM2Light*` gives world pos (`+0x10`), color (`+0x40`), attenuation (`+0x58/+0x5C/+0x60`), and `m_visible` (`+0x64`).

### 6.3 Native light limits, light lifetime, and configuration CVars

- **Answer:**
  - **Native limits:**
    - Total active point lights in `M2PointLightGrid`: **unlimited** (intrusive lists across 4096 cells).
    - Per-receiver `CM2Lighting::m_lights[4]` and M2/WMO vertex shaders (`LocalLights`, `c17..c27`): **4** point lights + 1 directional.
    - Terrain chunks (`CMapRenderChunk::PreparedLighting`, `c28..c36`): **3** point lights + 1 directional.
    - Fixed-function `CGxDevice::m_lights[4]`: 4 total (slot 0 = directional sun, slots 1..3 = up to 3 point lights).
  - **Lifetime:**
    - Global sun `CMap::s_mapLight`: created in `CMap::Load`, updated in `DayNight::Update`, destroyed in `CMap::Unload`.
    - M2 point lights: allocated inline in `CM2Model::InitializeLoaded`, linked into `m_lightGrid` when `m_enabled && visibilityTrack != 0`, unlinked when visibility becomes `0`, disabled, detached from `CM2Scene`, or model released.
    - **Subtlety:** An M2 that stops animating (e.g. frustum-culled or past fade distance) remains in `m_lightGrid` at its last animated world position until hidden, detached, unloaded, or re-animated (`m_visible` is not cleared solely by frustum culling).
  - **Configurable CVars? NONE.** CVar `MaxLights` (`WorldParam_CVar.cpp:158, 633`, default `"4"`, range `1..8`, writes `CWorld::maxLights`) is **dead / unused** - nothing in the codebase reads `CWorld::maxLights`. The 4-light (M2/WMO) and 3-light (terrain) caps are compile-time shader register limits.
- **Where:** `Engine/Source/Model2/M2Light.h:59`, `M2Light.cpp:272, 427`, `Engine/Source/ShaderEffect/ShaderEffect.cpp:745, 781`, `WoW/Source/WorldClient/MapRenderChunk.h:163, 242`, `WorldParam_CVar.cpp:158, 633`.
- **Stability:** Very high (hard-coded into shader constant layouts).
- **Finding it in the binary:** `"MaxLights"` / `"MaxLights must be in range 1 - %i."` locates dead `CWorld::maxLights`.

### 6.4 How "indoors" (inside a WMO group) is decided for camera and objects

- **Answer:**
  **Crucial flag correction:** `0x2000` (`SMOGroup::FLAG_INDOOR` in wiki docs) is **NEVER checked anywhere in WowClient64**. Instead, the client checks two bits on `CMapObjGroup::m_flags (+0x0050)` / `SMOGroupInfo::m_flags`:
  - **`0x08` (`EXTERIOR`):** `!(m_flags & 0x08)` = **geometrically inside a WMO** (portal culling, `QueryInterior()`, default `QueryOutdoors() == 0`).
  - **`0x40` (`EXTERIOR_LIT`):** Open courtyard/doorway interior group lit/fogged by outdoor sun/sky.
  - **`0x48` (`0x08 | 0x40`):** `!(m_flags & 0x48)` = **interior-lit, interior-shadowed, and interior-fogged**.

  **A. Camera (`CWorldScene::LocateViewer3`, `World.cpp:3310`, every frame before `DayNight::Update`):**
  1. Casts a downward **1760-yard** vertical ray from `CWorldScene::s_activeWorldView` against terrain and WMO triangles/portals (`CMap::LocateViewerMapObjs`, `Map.cpp:4615`). If the closest hit closer than terrain has `group->m_flags & 0x08`, clears the hit (camera is NOT inside a WMO).
  2. Stores the result in globals `CMapObjDef* CWorldScene::s_viewerMapObjDef` and `TSGrowableArray<uint32_t> CWorldScene::s_viewerMapObjGroups` (plus `s_viewerMovedMapObjDef` / `Groups` for movable/transport WMOs).
  3. Derived camera-indoor signals:
     - Geometrically inside a WMO: `s_viewerMapObjDef != nullptr`.
     - Inside an interior-lit/interior-fogged group: `s_viewerMapObjDef != nullptr` AND at least one group in `s_viewerMapObjGroups` has `!(group->m_flags & 0x48)` -> drives **`DayNight::g_dnInfo.m_interiorFogBlend (+0x00B4) > 0.0f`**.
     - Fully enclosed (no visible sky / exterior portals): `CWorldScene::s_unk_ADF570.m_maxViewDepth < 0.0f` (skips `DayNight::RenderSky` and clears main target to `m_fogInterior.m_color`).

  **B. Per object (`CMapEntity` / `CMapDoodadDef` / `CMapObjDefGroup` / `CM2Model`):**
  1. **Spatial linking (`CMap::LinkStaticEntity`, `Map.cpp:4226-4497`):** Casts a 1000-yd downward ray (fallback 1000-yd upward) against terrain and WMO groups; links to the winning `CMapObjDefGroup` (`MAPOBJ_FLAG_IN_MAPOBJ = 0x200`).
  2. **Lighting & shadow interior (`CMapBaseObj::m_flags` at `+0x0010`):**
     - Sets **`MAPOBJ_FLAG_INTERIOR (0x02)`** iff `group != nullptr && !(group->m_flags & 0x48)`, else `MAPOBJ_FLAG_EXTERIOR (0x04)`.
     - Propagates to **`CM2Lighting::m_flags |= 0x08`** (`CM2Model +0x0290`).
     - On GPU draws with shadows enabled (`SHADOW_LOW`+), `CShadowCache::SetShadowMapGenericInterior(1)` (`ShadowCache.cpp:393`) binds `s_intDynShadow` to texture stage 4 and uploads `CShadowCache::s_cutoffPlane` (instead of `s_cutoffPlaneDefault = (0,0,0,-10000)`) to **pixel shader register `c3`**!
  3. **Per-frame interior fog (`MAPOBJ_FLAG_INT_FOG = 0x8000` on `CMapBaseObj::m_flags`):** Set dynamically during portal traversal whenever an object/group is reached through an interior group (`s_curGroupIsInterior != 0`, cleared upon entering any `group->m_flags & 0x48` group); selects `DNInfo::m_fogInterior` vs `DNInfo::m_fog`.
  4. **Gameplay/sound/mount queries:** `CMapEntity::QueryInterior()` checks `!(group->m_flags & 0x08)`; `World::QueryOutdoors()` additionally applies `WMOAreaTableRec::m_flags` (`0x04` force outdoors, `0x02` force indoors) and `AreaTableRec::m_flags` (`0x4000000` / `0x2000000`).
- **Where:** `WoW/Source/WorldClient/World.cpp:3310, 7751`, `Map.cpp:3072, 3917-3962, 4226-4615`, `MapEntity.cpp:175, 496, 664`, `MapObj.cpp:2099, 2268`, `CWorldSceneRender.cpp:128, 186, 230`, `Engine/Source/ShaderEffect/ShadowCache.cpp:393-416`.
- **Stability:** High (stock 3.3.5a WMO/world flag semantics).
- **Finding it in the binary:**
  - Camera indoors: `DayNight::g_dnInfo.m_interiorFogBlend` (`DNInfo +0x00B4`, `> 0.0f` when inside an interior-fogged WMO). `CMapEntity::QueryCameraFog` (called from `DayNight::UpdateFog` right beside `"gxExtendOutdoorFog"`) reads `CWorldScene::s_viewerMapObjDef` on its first instruction.
  - Per-draw GPU signal (when shadows enabled): pixel register `c3` holds `s_cutoffPlane` instead of `(0, 0, 0, -10000)` and stage 4 binds `s_intDynShadow`.

---

## 7. Build Identification

### 7.1 Build number or version string readable at runtime

- **Answer:**
  1. **Stock 3.3.5a version strings are hardcoded and NEVER change between WowClient64 builds** (do not use them to distinguish builds):
     - Lua `GetBuildInfo()`: `"3.3.5"`, `"12340"`, `"Jun 24 2010"`, `30300`.
     - Console `ver`: `"WoW [Release] Build 12340 (Jun 24 2010)"`.
     - `VkApplicationInfo`: `pApplicationName = "World of Warcraft 3.3.5a (12340)"`, `pEngineName = "wowdecomp / CGxDeviceVulkan"`, `engineVersion = 0.0.1`.
     - **PE Resources (`Tools/WowClient/WowClient.rc`):** Only embeds `RT_MANIFEST` - **there is NO `VS_VERSION_INFO` resource** in `WowClient64.exe`.
  2. **Authoritative WowClient64 build revision - `WOW_SOURCE_REVISION` / `LogGetBuildRevision()`:**
     - Generated on every build by `Tools/CMake/WriteBuildInfo.cmake` (`git rev-parse --short=12 HEAD`, appending `+dirty` if tracked files are modified, e.g. `"7865424bafa1"`).
     - *(Note: root `CMakeLists.txt` defines `-DWOW_GIT_COMMIT=...`, which is dead/unreferenced in compiled code.)*
     - Compiled into `Engine/Source/Os/Win64/LogDiagnostics.cpp:10-15, 53-55, 81-88`:
       - `const char* LogGetBuildRevision()` returns the `.rdata` string `WOW_SOURCE_REVISION`.
       - `LogDumpDiagnostics` logs at startup to `Logs/wow_client_*.log`:
         `"reason=%s source=%s compiled=%s %s pointer_bits=%u pid=%lu pe_timestamp=%08lX image_size=%lu"`
         where `source=%s` is `WOW_SOURCE_REVISION`, `compiled=%s %s` is `__DATE__` + `__TIME__`, and `pe_timestamp` / `image_size` come from `IMAGE_NT_HEADERS64`.
       - Active backend is logged separately (`Gx.cpp:275`): `"effective_backend=%s api=%u windowed=%d size=%dx%d refresh=%u"`.
- **Where:** `Tools/CMake/WriteBuildInfo.cmake`, `Engine/Source/Os/CMakeLists.txt:12-19`, `Engine/Source/Os/Win64/LogDiagnostics.cpp:10-88`, `Tools/WowClient/crash_log.cpp:227`, `Engine/Source/Gx/Gx.cpp:275`, `Tools/WowClient/WowClient.rc`.
- **Stability:** High (used by all build verification scripts and tester log tooling).
- **Finding it in the binary (no symbols needed):**
  1. Scan `.rdata` of `GetModuleHandleW(nullptr)` for `"reason=%s source=%s compiled=%s %s pointer_bits=%u pid=%lu pe_timestamp=%08lX image_size=%lu"`.
  2. Follow its single `.text` XREF (`LogDumpDiagnostics`): the `lea r8, [rip+disp]` (`source=%s` argument) points directly to the NUL-terminated 12-hex-char `[+dirty]` revision string, and the adjacent arguments point to `__DATE__` and `__TIME__`.
  3. Alternatively, XREF `"source=%s pid=%lu exception records below are first-chance (may be handled)\n"` in `crash_log.cpp` to find the direct call to `LogGetBuildRevision()` (2-instruction leaf: `lea rax, [rip+rev]; ret`).
  4. Combine with `IMAGE_NT_HEADERS64::FileHeader.TimeDateStamp` + `OptionalHeader.SizeOfImage` (or RSDS CodeView PDB GUID/Age) for instant binary fingerprinting.

### 7.2 Which structures are data-driven / shared with stock 3.3.5a and most likely to stay stable

- **Answer:**
  **Critical x64 rule:** Inline `/* 00xx */` offset comments in decompiled headers (`WorldFrame.h`, `Camera.h`, `CSimpleCamera.h`, `DayNight__DNInfo.h`, `MapWeather.h`, `CGxDevice.h`, `MapChunk.h`, `MapRenderChunk.h`) are **original 32-bit `Wow.exe` offsets**, NOT x64 offsets. Every vptr (`8` vs `4`), pointer (`8` vs `4`), and `TS*` container shifts subsequent fields on x64.

  **Stability tiers (most stable -> least stable):**
  1. **Explicitly ABI-stable custom C interfaces (HIGHEST stability):**
     - **`WXL` SDK (`Engine/Source/WXL/Sdk/wxl_api.h`, `wxl_water_api.h`):** `structSize`-versioned, append-only plain-C ABI (`WxlApi`, `WxlWaterService`, `WxlWaterLighting`). Purpose-built so external 64-bit DLLs do not break on C++ layout changes.
  2. **Pure POD math, DBC schemas, and stock scalar data blocks (VERY HIGH stability):**
     - Tempest primitives (`C2Vector`, `C3Vector` = 12 B, `C4Vector` = 16 B, `C33Matrix` = 36 B, `C44Matrix` = 64 B, `CImVector` = 4 B, `CRect` = 16 B, `CAaBox` = 24 B): exact byte-for-byte match with stock 3.3.5a.
     - DBC row records (`WoW/Source/DB/Rec/*`): fixed 3.3.5a `12340` schema (pointers widen to 8 B; numeric rows stay identical).
     - `DayNight::CurrentLight` (`0x9C`, zero pointers -> exact stock layout), `DNFogInfo` (`0x10`), `DNLightState` (`0x2C`), `DayNight::DNInfo` (`0x250`, stock-derived, rarely touched), `Weather` (`0x1C8`, stock-derived), `CSimpleCamera` (`0x50`, stock-derived), `CM2Light` (`0x78`), `CM2Lighting` (`0xE8`).
     - Retail DX9 `.bls` shader constant register assignments (`c2..c5` for M2/WMO, `c4..c7` for Terrain/DetailDoodad, `c0..c3` for Liquid, `c17..c27` for `LocalLights`, `c30` for fog).
  3. **Vulkan GPU shader-ABI structs (MODERATE-HIGH stability):**
     - `VkDrawIndexedIndirectCommand` (20 B, Vulkan spec).
     - `PerDrawData` (160 B), Set 3 binding 1 `17 + row` / `31` / `224` register-ring layout, Set 1 `Regs` (4368 B), `GpuCullItem` (64 B): coupled to ~1,600 offline-translated SPIR-V modules + embedded GLSL, so they only change on explicit shader-ABI revisions.
  4. **Extended stock engine classes (MEDIUM / MEDIUM-LOW stability):**
     - `CGxDevice` (`0x3BA8`) and `CGWorldFrame` (`0x8CE8`) / `CSimpleFrame` (`0x468`): custom virtual methods and member fields have been added over time, so **vtable slot indices and tail offsets shift across builds**.
     - `CM2Scene`: top fields (`m_lightList +0x30`, `m_lightGrid +0x38`) are stable; trailing modern C++ task-pipeline fields after `+0x1D0` evolve frequently.
  5. **Private Native Vulkan C++ internals (LOW stability - never hardcode offsets):**
     - `CGxDeviceVulkan`, `gxvk::vk::frame::detail::State`, `FrameSlot`, `gxvk::vk::context::detail::State`, `RenderPacket`, `RenderCmd`, `CapturedDrawCmd` change frequently across optimization cycles.
- **Where:** Stock-derived headers under `Engine/Source/Tempest/`, `WoW/Source/DB/Rec/`, `WoW/Source/UIUtil/`, `WoW/Source/WorldClient/`; custom Vulkan internals under `Engine/Source/Gx/CGxDeviceVulkan/`; stable C ABI under `Engine/Source/WXL/Sdk/`.
- **Stability:** See tiers above.
- **Finding it in the binary:** Never rely on stock 32-bit offsets or hardcoded `CGxDevice` vtable indices. Anchor dynamically using MSVC RTTI (`.?AVCGxDeviceVulkan@@`, `.?AVCGWorldFrame@@`, `.?AVCGCamera@@`, `.?AVCSimpleTop@@`), `"wxl.water.v1"` (`WaterHost.cpp`), `"Invalid time of day override in Map ID %d. TOD = %d."` (`UpdateDayNight`), and Vulkan API interception.
