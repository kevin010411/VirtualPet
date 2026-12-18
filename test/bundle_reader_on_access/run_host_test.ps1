[CmdletBinding()]
param([switch]$Gd32Dma, [string]$WebFixture)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../device_fixtures.ps1')

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$outputPath = Join-Path $repoRoot '.pio\bundle_reader_on_access_host.exe'
$defines = @('-DENABLE_ASSET_ERROR_DETAIL=1')
if ($Gd32Dma) {
    $outputPath = Join-Path $repoRoot '.pio\bundle_reader_gd32_dma_host.exe'
    $defines = @('-DSTM32F103xB')
}

Push-Location $repoRoot
try {
    New-Item -ItemType Directory -Force (Split-Path $outputPath) | Out-Null
    $rendererSources = @()
    if ($Gd32Dma) { $rendererSources = @('src/display/Renderer.cpp') }
    & g++ -std=c++17 @defines -Itest/bundle_reader_on_access -Itest/host_stubs -Iinclude `
        test/bundle_reader_on_access/test_main.cpp `
        src/resources/AssetResources.cpp `
        src/resources/BundleReader.cpp `
        src/common/CopyResourceName.cpp `
        src/display/FrameDecoder.cpp `
        src/display/AnimationStream.cpp @rendererSources `
        -o $outputPath
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
    if ($WebFixture) { & $outputPath (Get-DeviceFixture $WebFixture) }
    else { & $outputPath }
    exit $LASTEXITCODE
}
finally {
    Clear-DeviceFixtures
    Pop-Location
}
