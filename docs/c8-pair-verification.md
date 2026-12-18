# C8 雙擴充功能驗證

2026-12-18，以韌體 `463c100` 和 Web `30a67486` 為修改前基準。使用 STM32F103C8、GCC 12.3.1、`-Os -flto`。韌體與 Web 的修改需搭配使用，請從新版 Web 重新匯出 C8 的 `platformio.ini`，保留韌體的 [PlatformIO 腳本](../tools/c8_build.py)。本次沒有變更 SD 格式或存檔結構。

## 本輪完整重建

同一版原始碼透過 PlatformIO 建置 105 份相異 INI，核對 ELF、BIN 長度及 SHA-256，涵蓋 [210 組配對](c8-pair-sizes.csv)。[各功能增量表](c8-feature-costs.md) 與 Web 後端查表資料同步產生。更新步驟見[驗證指南](verification.md)。

| 設定 | Flash B | 剩餘 Flash B | 靜態 RAM B |
| --- | ---: | ---: | ---: |
| 精簡 Core | 50,528 | 15,008 | 8,740 |
| 配對容量，關閉擴充 | 50,608 | 14,928 | 9,460 |
| 最大 Flash，商店與故事編輯器 | 64,164 | 1,372 | 10,112 |
| 最大靜態 RAM，捕捉遊戲與音訊 | 59,484 | 6,052 | 12,444 |

相較下方初版，每組 Flash 變化介於 −288 與 +104 B。Game 的控制器改由物件直接持有，靜態 RAM 因此上升。按舊版各組 ARM 物件大小補回先前常駐 heap 配置後，每組省下 16～40 B，未計配置器額外開銷。含 linker 預留後最高 13,984 B，執行期堆疊峰值仍需上板量測。

## 初版最佳化歷史紀錄

下方數字與雜湊對應第一次最佳化，現行預算請查上方資料。

### 容量口徑

以完整 `firmware.bin` 的位元組數判定，必須小於 65,536。ELF 的 text + data 與二進位檔長度交叉核對。此環境的 PlatformIO Flash 摘要少算了 296 bytes。靜態 RAM 採 .data + .bss，未包含堆疊峰值與執行期配置。

| C8 設定 | 修改前 Flash | 修改後 Flash | 修改後可用 Flash |
| --- | ---: | ---: | ---: |
| 專案 58 的 Core，關閉擴充 | 61,884 | 50,884 | 14,652 |
| 商店與劇情編輯器 | 未量測 | 64,332 | 1,204 |

[各組合的完整數字](c8-pair-sizes.csv) 依 Flash 用量降序排列。Web 的 19 個功能兩兩搭配有 171 組，另納入死亡和開機選物種，共 21 選 2 即 210 組。有些功能由資料決定行為，會產生完全相同的 INI。表中的 profile 是該設定第一個出現的檔名。測試用的 58 是環境名稱，配對資料由產生器建構。

- Core 的寵物數值、畫面規則、動作、結果、效果容量依序為 12、1、5、5、1。配對測試提高到 12、16、8、24、12。產生器會建立選單入口、音訊、訓練等資料，讓解析器依功能開關選擇旗標。
- 共 105 份不同的設定。批次建置沿用 PlatformIO 的編譯與連結命令，按來源、相依標頭和相關旗標快取物件檔，每個設定各自以 64 KiB 上限連結。另以 PlatformIO 直接建置最大組合，二進位檔 SHA-256 為 `9876afbf8acc1c41fb04ca5f51664e23a4eda98d273cf7049a9e416471b0cf24`，與批次建置一致。
- 額外以 PlatformIO 重編商店與音訊組合，61,188 bytes，與批次結果逐位元組相同。最高靜態 RAM 用量為音訊搭配猜遊戲的 11,696 bytes。
- 提高商店與劇情編輯器的畫面規則、動作、結果到 64、16、48 後為 64,412 bytes。商店搭配猜遊戲時，切換單回合與玩家選擇結果的四種設定為 60,084 到 60,128 bytes。Core 加上七個診斷選項為 59,552 bytes。
- 專案實際內容可能改變容量、子模式及相依旗標。表格涵蓋上述測試條件，其他工具鏈、額外診斷或不同資料容量需重編確認。

## 重建方式

從 Web 根目錄執行下列 PowerShell。產生器使用後端環境和正式的 Profile Resolver，只寫入編譯設定及配對索引。使用新的空目錄方便比對。

```powershell
backend/.venv/Scripts/python.exe -m scripts.generate_c8_pair_profiles ../main/code/.pio/exported-pairs
```

切到韌體根目錄後可用 `pio run -c .pio/exported-pairs/shop+story_editor.ini` 單獨檢查最大組合。以下步驟可透過 PlatformIO 逐一重建所有不同設定。全部使用同一個環境名稱，每次重編前先清除該次測試的建置目錄，保留平常使用的建置結果。

```powershell
$previousBuildDir = $env:PLATFORMIO_BUILD_DIR
$env:PLATFORMIO_BUILD_DIR = ".pio/check-c8-pairs"
try {
    $configs = Import-Csv .pio/exported-pairs/pairs.csv | Select-Object -ExpandProperty profile -Unique
    foreach ($config in $configs) {
        pio run -c ".pio/exported-pairs/$config" -t clean
        if ($LASTEXITCODE) { throw $config }
        pio run -c ".pio/exported-pairs/$config"
        if ($LASTEXITCODE) { throw $config }
        $size = (Get-Item "$env:PLATFORMIO_BUILD_DIR/project_58/firmware.bin" -ErrorAction Stop).Length
        "$config $size"
        if ($size -ge 65536) { throw $config }
    }
} finally {
    $env:PLATFORMIO_BUILD_DIR = $previousBuildDir
}
```

## 功能回歸

- 韌體 `test/run_host_tests.ps1 -Core` 通過 14 項，包含固定面板的 SPI 命令、邊界裁切、文字、斜線與喚醒命令。另測動畫、指令反應、版面媒體和自訂版面。
- 用 Web 產生的測試資料驗證音訊、捕捉遊戲、專案選單、單品及清單商店。GD32 108 MHz 的完整功能組態也已編譯。
- Web 後端 690 項測試通過。匯出測試檢查 C8 專屬建置選項不會套到 GD32。

Web 前端完整執行有 714／716 項通過。模擬器測試超過 15 秒，單獨重跑該檔 57／57 通過，正式版建置成功。另一項唯讀音樂面板測試重跑仍失敗，既有測試尋找「編輯 BGM」，唯讀元件顯示「音樂片段」。本次未修改前端。

## 畫面和操作

在 Renode 1.17.1 使用專案 38 的同一份 SD 內容。兩版均啟用開機動畫，容量依序為 12、1、5、5、11。SD APB 模型為 64 MHz，每區塊延遲 830 µs。繪圖取 `Renderer::ShowAnimationFrame` 進出點的模擬時間和累計指令數差值。每個按鍵依序按下 120 ms，放開 250 ms，從按下算到進入處理函式，確認鍵包含等待放開的時間。

| 72 MIPS 模擬項目 | 舊版 | 新版 |
| --- | ---: | ---: |
| 128×160 首張，1 次 | 120.955 ms | 120.935 ms |
| 128×96 動畫，15 次中位數 | 34.076 ms | 34.030 ms |
| 128×96 每幀指令中位數 | 2,453,494 | 2,162,872 |
| 32×32，10 次中位數 | 6.587 ms | 6.580 ms |
| 32×32 每幀指令中位數 | 474,244 | 430,083.5 |
| 上一項，1 次 | 7.125 µs | 5.125 µs |
| 下一項，1 次 | 7.375 µs | 5.125 µs |
| 確認，1 次 | 133.147 ms | 133.079 ms |

- 9 秒播放的 20 張 RGB565 畫面及對應的 20 張完整螢幕逐一比對一致。兩版均完成 879 批 DMA，沒有未完成的視窗。三種模擬速度下，三個按鍵操作後的截圖也都相同。
- 3.512 秒的 72 MIPS 按鍵測試中，兩版讀取 584 個區塊，順序相同，寫入各 5 次。等待 SD 的輪詢由 484,247 增至 484,249 次。
- 64 MIPS 的相同 3.512 秒操作從啟動到結束總共執行 92,877,894 與 87,256,734 條指令，減少 6.05%。128×96 每幀中位數從 34.346 ms 降至 34.293 ms，三次按鍵後截圖一致。SD 區塊順序相同，輪詢由 484,202 增至 484,241 次。
- 100 MIPS 對照下，128×96 動畫中位數由 33.273 ms 降至 33.247 ms，每幀指令由 3,327,304 降至 2,917,619。讀取區塊和寫入次數不變，但 SD 輪詢由 485,119 增至 928,796 次。實機需量測 SPI 活動及電流，無法由模擬指令數推定耗電。
- 另以測試替身固定 RTC 秒數及 epoch，將最近操作時間調到超過休眠門檻，讓開機動畫自然結束。新舊版都進入休眠，PA10 喚醒中斷計數各增加一次，沒有觸發上一項操作。按下至喚醒重繪第一張 128×160 背景完成，從 113.443 ms 降至 108.300 ms，操作後截圖相同。此測試未驗證 RTC 硬體、走時或電流。
- 以配對表中的 `shop+story_editor` 搭配 Web 清單商店資料、`menus+collection_catalog` 搭配專案選單資料，均成功初始化 SD 和遊戲。前者執行 6 次按鍵，檢查確認、取消、移動後返回原項目的畫面一致性。後者執行 13 次按鍵並觀察到選單重繪。兩次皆無 HardFault。商店測試資料未演練劇情分支。
- 模擬涵蓋上述場景。尚未逐一操作全部配對，實機仍需驗證 PA0 的 ADC 取樣、按鍵 STOP 喚醒、背光、音效淡出、面板與不同 SD 卡的時序及耗電。
