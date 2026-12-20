# Start the stock WowClient64.exe -vulkan with the Northlight layer from <out>\vklayer (scripts/build_vulkan_layer.py),
# for development. Players use the version.dll loader stub instead: scripts/package_vulkan_layer.py.
#   powershell -ExecutionPolicy Bypass -File scripts/launch_vulkan_layer.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/launch_vulkan_layer.ps1 -CaptureAt 600 -LoaderDebug
# Nothing in the client folder is changed: the layer is enabled for this process only, through the
# Vulkan loader's environment variables. The log is <out>\vklayer\northlight.vulkan.log.
# Effects come from northlight-quality.ini and the other shared settings files beside the client exe (Ctrl+Shift+F11 in game);
# -Evidence also runs the effect families that are not accepted yet; -Evidence AoBloom (or 'AoBloom,Sky') runs only those.
# This script sets diagnostics only.
# Capture one frame in game with Ctrl+Shift+F9, or create <out>\vklayer\capture.request.
param(
    [string]$Client,                 # default: [paths] client from northlight.local.ini
    [string]$Shaders,                # GX_VULKAN_SHADERS; default: the client's own choice (VulkanShaders)
    [uint64]$CaptureAt = 0,          # capture at this present number (0: only on request)
    [switch]$LoaderDebug,            # write the Vulkan loader's layer log to <out>\vklayer\loader.log
    [switch]$Marker,                 # draw a magenta square into the world target after the world pass
    [switch]$DepthView,              # draw the world depth into a quarter-size inset after the world pass
    [switch]$ContactAO,              # Northlight contact AO after the world pass
    [switch]$WorldGrid,              # world-space grid lines from the depth and the camera read from memory (G1 check)
    [switch]$AoDebug,                # show the AO term alone instead of multiplying the scene
    [switch]$Evidence,               # NORTHLIGHT_VKLAYER_EVIDENCE: also run effect families that are not accepted yet
    [Parameter(Position = 0)][string]$EvidenceFamily = '1',   # with -Evidence: 1 (every family) or a list such as AoBloom,Sky
    [double]$Fov = 0,                # diagonal field of view in degrees (0: 92.2, from the captured projection)
    [double]$Near = 0,               # near plane in yards (0: 0.2)
    [string]$Hide                    # draw classes to drop, e.g. 'liquid,particle' (northlight.debug.ini 'hide =' changes it live)
)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

if (-not $Client) { $Client = (python -c 'import northlight_paths as p; print(p.client_root())').Trim() }
$exe = Join-Path $Client 'WowClient64.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No WowClient64.exe in $Client" }
$layerDir = Join-Path (python -c 'import northlight_paths as p; print(p.out())').Trim() 'vklayer'
if (-not (Test-Path -LiteralPath (Join-Path $layerDir 'northlight.vulkan.manifest.json'))) {
    throw "No layer in $layerDir; run python scripts/build_vulkan_layer.py first."
}

$env:VK_ADD_LAYER_PATH = $layerDir
$env:VK_LOADER_LAYERS_ENABLE = 'VK_LAYER_NORTHLIGHT'   # loader 1.3.234+
$env:VK_INSTANCE_LAYERS = 'VK_LAYER_NORTHLIGHT'        # older loaders
$env:NORTHLIGHT_DISABLE = '1'   # an installed version.dll stub stays out, so only this build of the layer loads
if ($CaptureAt) { $env:NORTHLIGHT_VKLAYER_CAPTURE_AT = "$CaptureAt" } else { Remove-Item Env:NORTHLIGHT_VKLAYER_CAPTURE_AT -ErrorAction SilentlyContinue }
if ($Shaders) { $env:GX_VULKAN_SHADERS = $Shaders }
$env:NORTHLIGHT_VKLAYER_MARKER = if ($WorldGrid) { '4' } elseif ($ContactAO) { '3' } elseif ($DepthView) { '2' } elseif ($Marker) { '1' } else { '0' }
$aoEnv = @{ NORTHLIGHT_VKLAYER_AO_DEBUG = $(if ($AoDebug) { '1' } else { $null });
            NORTHLIGHT_VKLAYER_EVIDENCE = $(if ($Evidence) { $EvidenceFamily } else { $null });
            NORTHLIGHT_VKLAYER_FOV = $(if ($Fov -gt 0) { "$Fov" } else { $null });
            NORTHLIGHT_VKLAYER_NEAR = $(if ($Near -gt 0) { "$Near" } else { $null });
            NORTHLIGHT_VKLAYER_HIDE = $(if ($Hide) { $Hide } else { $null }) }
foreach ($name in $aoEnv.Keys) {
    if ($null -ne $aoEnv[$name]) { Set-Item "Env:$name" $aoEnv[$name] } else { Remove-Item "Env:$name" -ErrorAction SilentlyContinue }
}

$start = @{ FilePath = $exe; ArgumentList = '-vulkan'; WorkingDirectory = $Client; PassThru = $true }
if ($LoaderDebug) {
    $env:VK_LOADER_DEBUG = 'error,warn,layer'
    $start.RedirectStandardError = Join-Path $layerDir 'loader.log'
    $start.RedirectStandardOutput = Join-Path $layerDir 'loader-stdout.log'
}
$process = Start-Process @start
Write-Host "Started WowClient64.exe -vulkan (pid $($process.Id)) with VK_LAYER_NORTHLIGHT."
Write-Host "Log: $(Join-Path $layerDir 'northlight.vulkan.log')"
