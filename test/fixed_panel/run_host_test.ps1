$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '../..')
try {
    & g++ -std=c++17 -DC8_FIXED_PANEL -Itest/fixed_panel -Iinclude `
        test/fixed_panel/test_main.cpp src/platform/FixedPanel.cpp -o .pio/fixed_panel_host.exe
    if ($LASTEXITCODE) { throw 'Fixed panel host build failed' }
    & .pio/fixed_panel_host.exe
    if ($LASTEXITCODE) { throw 'Fixed panel command stream mismatch' }
    foreach ($timing in 0, 1) {
        & g++ -std=c++17 -DSTM32F103xB -DARDUINO_GENERIC_F103C8TX "-DENABLE_TFT_FRAME_TIMING=$timing" `
            -Itest/fixed_panel/dma -Iinclude test/fixed_panel/dma/test_main.cpp `
            src/platform/TftDmaTransfer.cpp -o .pio/dma_wait_host.exe
        if ($LASTEXITCODE) { throw 'DMA wait host build failed' }
        & .pio/dma_wait_host.exe
        if ($LASTEXITCODE) { throw "DMA wait failed (timing=$timing)" }
    }
} finally {
    Pop-Location
}
