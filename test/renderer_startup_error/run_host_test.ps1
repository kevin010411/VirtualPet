[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$outputPath = Join-Path $repoRoot '.pio\renderer_startup_error_host.exe'

Push-Location $repoRoot
try {
    foreach ($flag in @('ENABLE_STARTUP_ERROR_DETAIL', 'ENABLE_ASSET_ERROR_DETAIL')) {
        & g++ -std=c++17 "-D${flag}=1" `
            -Itest/renderer_startup_error -Itest/host_stubs -Iinclude `
            test/renderer_startup_error/test_main.cpp `
            src/resources/BundleReader.cpp `
            src/common/CopyResourceName.cpp `
            src/display/FrameDecoder.cpp `
            src/resources/AssetResources.cpp `
            src/display/Renderer.cpp `
            src/display/TftDebugDisplay.cpp `
            -o $outputPath
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
        & $outputPath
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
}
finally {
    Pop-Location
}
