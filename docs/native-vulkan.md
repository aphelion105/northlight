# Run Northlight Native Vulkan on Windows

Native Vulkan runs in the source-linked Windows x64 client. Launch
`WowClientNorthlight64.exe -vulkan` from a client directory containing the
matching Northlight assets and Vulkan shaders.

## Use an existing installation

Run the supplied `Launch-Native-Vulkan.cmd` or `Launch-Northlight-Vulkan.cmd`
from the game directory. The launcher opens the dedicated Northlight Vulkan client and sets
`GX_VULKAN_SHADERS` to its matching shader package. The client uses its own
`WTF` directory for settings. Use the launcher as supplied with that
installation so the executable and shader package stay paired.

In game, open **Video Options → Northlight** or press **Ctrl+Shift+F11**.
See [Verify the run](#verify-the-run) to confirm the active backend and
presentation mode.

With Northlight world shadows enabled, set `ContactShadows=1` under
`[Quality]` in `northlight-quality.ini` for short sun and moon shadows from
visible surfaces. The default is off. Rebuild the client with the matching
shader package and patch to use the feature.

For visibility bitmask ambient occlusion, set `AOMethod=5` under `[Quality]`
or choose **VBAO** in the panel. The December 30 kit includes all three
quality levels. Rebuild the client with the matching patch and shaders.

### Update an existing native installation

Close the client and use the build kit that matches your newly linked executable.
Extract the kit outside the game folder. Run **Install.cmd** from the kit and
select the folder with `WowClientNorthlight64.exe`. This installs the paired
renderer assets and refreshes the world, your selected instances and the
enabled art layer. Linked game archives stay read-only. In that case the
installer builds the emission catalogue locally. It adds missing celestial
profiles and the Vibrant and Atmospheric presets. Existing settings, edited
presets and other graphics backends stay in place.

## Build from source

The **Windows x64 Native Vulkan Build Kit** in the [0.4.2 pre-release](https://github.com/aphelion105/northlight/releases/tag/v0.4.2)
contains the prebuilt Northlight static library, its matching renderer assets
and the wowdecomp patch. When using the kit, check out Northlight at the
source commit recorded in its `BUILD-INFO.json`. Follow step 1 with that
checkout. In step 2, replace the renderer build and the `$nativeOut`
assignment with `$nativeOut = (Resolve-Path 'C:\path\to\extracted-kit').Path`,
then continue from `$nativeLib`. The client build and shader generation
still use the pinned engine and your local game data.

### Prerequisites

- A Windows x64 machine with a GPU driver that supports Vulkan.
- A WoW 3.3.5a client with its original `Data` archives and matching runtime files.
  The default engine build checks the interface signature at startup. If
  `Logs\GlueXML.log` reports `GlueXML is modified or corrupt`, stage the
  original archives for the same client locale.
- Git, Python 3.9 or newer, Zig **0.15.2**, CMake, Visual Studio 18 2026
  with C++ build tools, and LLVM `clang++`. Run the build in an x64 Visual
  Studio Developer PowerShell. Set `NORTHLIGHT_ZIG` or
  `NORTHLIGHT_NATIVE_CLANG` if the executables are outside `PATH`.
- `glslang.exe` or `glslangValidator.exe` from the Vulkan SDK or another
  glslang installation. The build and shader packaging commands below use
  the same executable.

### 1. Check out the sources

Run these commands in a directory where you want the two checkouts. Set
`$baseClient` and `$glslang` to match your machine.

```powershell
git clone --branch main https://github.com/aphelion105/northlight.git Northlight
git clone -c core.autocrlf=false https://github.com/STRHercules/wowdecomp.git wowdecomp
$northlight = (Resolve-Path .\Northlight).Path
$engine = (Resolve-Path .\wowdecomp).Path
$engineBuild = Join-Path $PWD 'wowdecomp-build'
$stage = Join-Path $PWD 'Northlight-Vulkan'
$baseClient = 'D:\Games\World of Warcraft 335a enGB Clean'
$glslang = 'C:\path\to\glslang.exe'

git -C $engine checkout --detach dc9d0a529a98ae61cc624da5eba9d12371852a33
# The upstream M3 generator checks these two inputs against their LF byte hashes.
git -C $engine -c core.eol=lf checkout-index --force -- Extensions/ASECM3/data/animation_id_overrides.json Extensions/ASECM3/shaders/StandardSurface.hlsl
$patch = Join-Path $northlight 'scripts/integrations/wowdecomp/northlight-x64.patch'
git -C $engine apply --check $patch
git -C $engine apply $patch
```

Use a clean wowdecomp checkout at that revision. Preserve the source line
endings so the patch applies. The pinned tree omits
`ThirdParty/zlib-ng/arch/x86`. Copy the `arch/x86` directory from upstream
zlib-ng **2.3.3** into `$engine\ThirdParty\zlib-ng\arch\` before running CMake.

### 2. Build the renderer and x64 client

```powershell
Set-Location $northlight
python scripts/build_renderer.py --native-static
$nativeOut = Join-Path (python -c 'import northlight_paths as p; print(p.out())') 'x64-native'
$nativeLib = Join-Path $nativeOut 'northlight-native.lib'

$cmakeArgs = @(
    '-S', $engine, '-B', $engineBuild,
    '-G', 'Visual Studio 18 2026', '-A', 'x64',
    "-DNORTHLIGHT_SOURCE_DIR=$northlight",
    "-DNORTHLIGHT_STATIC_LIBRARY=$nativeLib",
    "-DNORTHLIGHT_VULKAN_GLSLANG=$glslang",
    '-DWOWCLIENT_OUTPUT_OVERRIDE=WowClientNorthlight64',
    '-DWOWDECOMP_RETAIL_ASSETS=ON'
)
cmake @cmakeArgs
cmake --build $engineBuild --config Release --target WowClient XvidDecoder
```

The static build writes `northlight-native.lib` and `northlight-assets.bin`
under `x64-native` in the configured Northlight output directory. Keep those
files from the same build. The CMake build produces
`WowClientNorthlight64.exe` and `XvidDecoder.dll` in `$engine\bin\Win`.

For embedded Tideglass, add `"-DNORTHLIGHT_TIDEGLASS_SHADER_DIR=$northlight/tideglass"`
to `$cmakeArgs` before configuring the client. Check out the Northlight revision
listed as `source_commit` in the kit's `BUILD-INFO.json`. Use its `tideglass/`,
`src/water/` and `shaders/` together so the shoreline code matches the library. See
[Tideglass build inputs](development.md#source-linked-windows-x64-client)
for the required manifest and optional sky-gradient bytecode. Stage the
AMD64 `water-core.dll`, `water.ini`, and `water-host.ini` from the x64 combo
build when testing Tideglass.

### 3. Stage the client and build the shader package

Use a separate directory for the new runtime. Copy or link the base client's
3.3.5a `Data` directory into the stage. Include the matching runtime
dependencies from your x64 client distribution, such as `Battle.net.dll`,
`DivxDecoder.dll`, `msvcr80.dll`, and `Microsoft.VC80.CRT.manifest`, where
required by that distribution. Keep any existing `world-cache` and settings
in place for the installer. To use an existing realm, copy its `WTF\Config.wtf` and any realm
configuration required by that client.

With the stage prepared, run these commands from the Northlight checkout.
The `VulkanShaders` output path must be absent before the shader build.

```powershell
New-Item -ItemType Directory -Path $stage -Force | Out-Null
$engineBin = Join-Path $engine 'bin/Win'
Copy-Item -LiteralPath (Join-Path $engineBin 'WowClientNorthlight64.exe') -Destination $stage
Copy-Item -LiteralPath (Join-Path $engineBin 'XvidDecoder.dll') -Destination $stage
if (Test-Path (Join-Path $nativeOut 'Install.cmd')) {
    & (Join-Path $nativeOut 'Install.cmd') $stage
} else {
    python scripts/install_x64_backend.py --native $nativeOut $stage
}
if ($LASTEXITCODE) { throw 'Northlight installation failed.' }

$vulkanShaders = Join-Path $stage 'VulkanShaders'
python scripts/integrations/wowdecomp/build_vulkan_retail_glow.py `
    --engine $engine --client $baseClient --glslang $glslang --out $vulkanShaders
```

Use the same 3.3.5a assets for shader generation and the staged client. The
output has `manifest.txt`, `index.txt`, and the `vertex` and `pixel`
SPIR-V directories. Keep the complete package together.

### 4. Launch Vulkan

Start with SDR for the first smoke check.

```powershell
Set-Location $stage
$env:GX_VULKAN_SHADERS = $vulkanShaders
$env:NORTHLIGHT_VULKAN_SCRGB = '0'
.\WowClientNorthlight64.exe -vulkan
```

If your package is named `VulkanShaders` and sits beside the executable,
the client can find it with `GX_VULKAN_SHADERS` unset.

For HDR, turn on Windows HDR for the game's display. Press **Ctrl+Shift+F11**
and check **Enable HDR** under **Display & engine → HDR output**. Save any
changes and close the game. In the same PowerShell window, clear the example's
SDR override with `Remove-Item Env:NORTHLIGHT_VULKAN_SCRGB -ErrorAction SilentlyContinue`
and launch the client again. The current source supports scRGB and HDR10. With HDR enabled,
`HDRColorSpace=1` selects an advertised 10-bit ST 2084 surface when available.
The client tries linear FP16 scRGB if that pair is unavailable. Use
`HDRColorSpace=0` to request scRGB directly. Keep the matching presentation
and translated material shaders with the executable.

## Verify the run

1. Check `Logs\vulkan.log` in the runtime directory. Look for the chosen
   adapter, Vulkan device creation, and `swapchain created` from the
   current run. Use `Logs\gx.log` for additional graphics startup detail.
2. Enter the world. Open **Northlight** and check **Active color space**
   under **Display & engine**. Turn on **Advanced** and open **Performance**
   to check the reported adapter.
3. Preview an effect or change **Display & engine → Renderer & distance → Draw distance (yards)**.
   Use **Revert** to discard a preview or **Save** to keep it. Controls
   that require a missing shader variant or device feature are disabled.

If the game opens using D3D9, verify the executable and the `-vulkan`
argument. If shader packages fail to load, check that `GX_VULKAN_SHADERS`
points to the directory containing `manifest.txt` and that the package was
generated from the staged client's assets. If the binary fails to link
after source changes, rebuild the static library before rebuilding the
client so both use the same Northlight headers.

For a repeatable benchmark that checks the Vulkan swapchain and a completed
Present, use the `native-vulkan` or `native-vulkan-hdr` case in the
[gameplay benchmark guide](investigations/gameplay-benchmarks.md).
