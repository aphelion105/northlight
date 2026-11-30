# Start the stock WowClient64.exe -vulkan with the Northlight spike layer (scripts/build_vulkan_layer.py).
#   powershell -ExecutionPolicy Bypass -File scripts/launch_vulkan_layer_spike.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/launch_vulkan_layer_spike.ps1 -CaptureAt 600 -LoaderDebug
# Nothing in the client folder is changed: the layer is enabled for this process only, through the
# Vulkan loader's environment variables. The log is <out>\vklayer\northlight-vklayer.log.
# Capture one frame in game with Ctrl+Shift+F9, or create <out>\vklayer\capture.request.
param(
    [string]$Client,                 # default: [paths] client from northlight.local.ini
    [string]$Shaders,                # GX_VULKAN_SHADERS; default: the client's own choice (VulkanShaders)
    [uint64]$CaptureAt = 0,          # capture at this present number (0: only on request)
    [switch]$LoaderDebug,            # write the Vulkan loader's layer log to <out>\vklayer\loader.log
    [switch]$Marker,                 # draw a magenta square into the world target after the world pass
    [switch]$DepthView               # draw the world depth into a quarter-size inset after the world pass
)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

if (-not $Client) { $Client = (python -c 'import northlight_paths as p; print(p.client_root())').Trim() }
$exe = Join-Path $Client 'WowClient64.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "No WowClient64.exe in $Client" }
$layerDir = Join-Path (python -c 'import northlight_paths as p; print(p.out())').Trim() 'vklayer'
if (-not (Test-Path -LiteralPath (Join-Path $layerDir 'VkLayer_northlight.json'))) {
    throw "No layer in $layerDir; run python scripts/build_vulkan_layer.py first."
}

$env:VK_ADD_LAYER_PATH = $layerDir
$env:VK_LOADER_LAYERS_ENABLE = 'VK_LAYER_NORTHLIGHT_spike'   # loader 1.3.234+
$env:VK_INSTANCE_LAYERS = 'VK_LAYER_NORTHLIGHT_spike'        # older loaders
if ($CaptureAt) { $env:NORTHLIGHT_VKLAYER_CAPTURE_AT = "$CaptureAt" } else { Remove-Item Env:NORTHLIGHT_VKLAYER_CAPTURE_AT -ErrorAction SilentlyContinue }
if ($Shaders) { $env:GX_VULKAN_SHADERS = $Shaders }
$env:NORTHLIGHT_VKLAYER_MARKER = if ($DepthView) { '2' } elseif ($Marker) { '1' } else { '0' }

$start = @{ FilePath = $exe; ArgumentList = '-vulkan'; WorkingDirectory = $Client; PassThru = $true }
if ($LoaderDebug) {
    $env:VK_LOADER_DEBUG = 'error,warn,layer'
    $start.RedirectStandardError = Join-Path $layerDir 'loader.log'
    $start.RedirectStandardOutput = Join-Path $layerDir 'loader-stdout.log'
}
$process = Start-Process @start
Write-Host "Started WowClient64.exe -vulkan (pid $($process.Id)) with VK_LAYER_NORTHLIGHT_spike."
Write-Host "Log: $(Join-Path $layerDir 'northlight-vklayer.log')"
