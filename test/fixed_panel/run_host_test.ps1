$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '../..')
try {
    & g++ -std=c++17 -DC8_FIXED_PANEL -Itest/fixed_panel -Iinclude `
        test/fixed_panel/test_main.cpp src/platform/FixedPanel.cpp -o .pio/fixed_panel_host.exe
    if ($LASTEXITCODE) { throw 'Fixed panel host build failed' }
    & .pio/fixed_panel_host.exe
    if ($LASTEXITCODE) { throw 'Fixed panel command stream mismatch' }
} finally {
    Pop-Location
}
