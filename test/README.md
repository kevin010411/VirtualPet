# 韌體 host 測試

[統一驗證入口](../docs/verification.md)可自動選測、產生常用 Web fixture 並輸出 JSON。

使用 PowerShell 7 和可從 PATH 執行的 Windows MinGW-w64 `g++`（C++17）。測試在
韌體根目錄的 `.pio/` 產生並執行 Windows 測試程式。同一 checkout 的 runner 共用輸出路徑，請依序執行。
執行結束後會列出通過與失敗案例。任一失敗都會傳回非零退出碼。

需要 Web fixture 時，使用配對的 [Web checkout](../docs/README.md#跨端規格)。
預設位置為韌體的 `../../web`。產生 fixture 須安裝 Web 的 Python 環境，並通過
Web 的 `scripts/preflight.ps1 -BackendOnly`。

```powershell
.\test\run_host_tests.ps1 -List
.\test\run_host_tests.ps1 -Core
.\test\run_host_tests.ps1 -Case pet-behavior,stat-event-rules
.\test\run_host_tests.ps1 -Case startup -RunnerOptions @{ EvolutionOnly = $true }
.\test\run_host_tests.ps1 -Case shop -RunnerOptions @{ FixtureRoot = '../path/to/shop/list/card' }
```

`fixed-panel` 核對 C8 與 GD32 共用的 SPI 命令、視窗邊界、裁切、文字換行、斜線和喚醒命令，並模擬 TXE、RXNE 和 BSY 卡住後再次傳輸。
`event-recovery` 使用記憶體內的事件表，覆蓋開機動作寫入失敗及重開、選項阻擋補算、先處理完成分支再換日，以及低電量啟動後選物種。

另有[故障注入與定位測試](fault_injection/README.md)。從韌體根目錄執行
`../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py`。
這套測試獨立於 Core，會對尚未處理的故障回傳非零結束碼。

`-Core` 執行不需要 Web fixture 的案例，涵蓋啟動、寵物規則、數值事件規則、交易、存檔、SD 和電源。
用 `-Case` 單獨驗證需讀取 Web 匯出資料的功能。兩款 MCU 的 Flash 門檻使用[容量驗收](../docs/development-workflow.md#驗證與尺寸)。

`-RunnerOptions` 傳遞單一案例的原有 PowerShell 參數。下表列出常用入口，
完整名稱及對應腳本以 `-List` 為準。腳本的 `param` 列出可用旗標。

| 功能 | `-Case` | 選項或資料 |
| --- | --- | --- |
| 寵物規則、存檔、每日結算 | `pet-behavior`, `pet-persistence`, `runtime-contract` | 內建測試資料 |
| 啟動、狀態、進化、死亡 | `startup` | `StatusOnly`、`EvolutionOnly`、`DeathOnly`、`DeathEnabled` |
| Runtime Table 與 Web 資源 | `runtime-table`, `animation`, `custom-layout`, `layout-media` | Web 已追蹤與下方可再生的 fixture。Runtime Table 可用 `WebFixturesRoot` 覆寫根目錄 |
| 圖鑑、卡片、猜物、手動日結算 | `collection`, `collection-cards`, `guess`, `manual-day` | `collection` 預設使用 RTC，並讀 Web 的 `collection_catalog_v10/valid`。特殊案例使用 `FixtureRoot`。基本圖鑑額外支援容量、恢復與啟用案例 |
| 商店與交易 | `shop`, `transactions` | 商店分別跑 `single` 和 `list` fixture。交易案例使用內建資料 |
| 抓取遊戲 | `capture` | 下方由現行 Web 匯出器產生的抓取遊戲套件，含首次捕獲圖卡和逆序圖鑑依賴 |
| 專案選單 | `project-menus` | 下方由現行 Web 匯出器產生的專案選單套件，含卡片、圖鑑和巢狀選單 |
| 數值事件 | `stat-event-rules`, `stat-events` | 規則案例使用內建資料。整合案例需要符合韌體案例資料的兵兵役期 SD 套件 |
| 口令反應、動畫音訊 | `instruction-response`, `sequence-audio` | 使用 Web 的 `instruction_response_v23`、`sequence_audio` fixture。口令反應可單獨跑內建規則 |
| 按鍵、硬體時鐘、電源、SD 與繪圖 | `button-input`, `rtc-clock`, `rtc-power`, `storage-sd`, `bundle-reader`, `startup-error-rendering` | Host 替身。依需求使用 `Gd32Dma`、`ProjectMenus` 等選項 |

數值事件整合測試使用 37 筆圖鑑、13 次日結算後的退伍分支及第 3 天分發條件。
請提供該版本的解壓 SD 套件。此案例同時啟用專案選單，以載入該套件的選單區段。
測試所用的按鈕、數值槽位與結局素材見[兵兵數值事件案例](collection_catalog/test_stat_events.cpp)。
圖鑑、商店、抓取、專案選單與數值事件的整合執行均沿用
[`collection_catalog` runner](collection_catalog/run_host_test.ps1)，商店、抓取與數值事件各有測試來源檔。

## 取得可重跑的 Web fixture

在 Web repo 根目錄執行所需指令。使用同一個配對 checkout 產生和檢查資料。

```powershell
# Runtime Table、口令反應、版面與素材包
pwsh -NoProfile -NonInteractive -File scripts/generate_screen_layout_fixtures.ps1

# 動畫配樂，產生至 tests/fixtures/sequence_audio。
.\backend\.venv\Scripts\python.exe -m scripts.generate_sequence_audio_fixtures

# 共用入口與獨立指令反應入口在同一物種的 Runtime Table。
$env:DREAMOLI_MIXED_INSTRUCTION_FIXTURE = Join-Path $PWD '.verification/firmware-host/mixed-instruction'
try {
    .\scripts\verify.ps1 -BackendOnly -TestGroup instruction-response
} finally {
    Remove-Item Env:DREAMOLI_MIXED_INSTRUCTION_FIXTURE
}

# 圖鑑卡片。其他案例可用產生器的 --help 查詢模式。
.\backend\.venv\Scripts\python.exe -m scripts.generate_collection_catalog_fixtures --cards --output .verification/firmware-host/cards

# 抓取、專案選單
.\backend\.venv\Scripts\python.exe -m scripts.generate_firmware_integration_fixtures capture .verification/firmware-host/capture
.\backend\.venv\Scripts\python.exe -m scripts.generate_firmware_integration_fixtures project-menus .verification/firmware-host/project-menus

# 商店單項與列表
$env:DREAMOLI_SHOP_TEST_FIXTURE = Join-Path $PWD '.verification/firmware-host/shop'
try {
    .\backend\.venv\Scripts\python.exe -m unittest tests.pet_editor.test_shop.ShopTests.test_sd_export_carries_shop_commands_native_art_and_transactions
} finally {
    Remove-Item Env:DREAMOLI_SHOP_TEST_FIXTURE
}
foreach ($presentation in 'single', 'list') {
    $shopFixture = ".verification/firmware-host/shop/$presentation"
    Expand-Archive "$shopFixture/sd-card.zip" "$shopFixture/card" -Force
}
```

回到韌體 repo，將解壓套件目錄交給案例。商店指定 `shop/single/card` 或 `shop/list/card`。

```powershell
$fixtures = '../../web/.verification/firmware-host'
.\test\run_host_tests.ps1 -Case capture -RunnerOptions @{ FixtureRoot = "$fixtures/capture" }
.\test\run_host_tests.ps1 -Case project-menus -RunnerOptions @{ FixtureRoot = "$fixtures/project-menus" }
.\test\run_host_tests.ps1 -Case instruction-response -RunnerOptions @{ FixtureRoot = "$fixtures/mixed-instruction"; FixtureKind = 'mixed' }
```

硬體驗收步驟見[開發流程](../docs/development-workflow.md)。
