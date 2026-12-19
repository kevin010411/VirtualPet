# 開發、匯出與驗證

## 建置 repo 基準

從韌體 repo 根目錄操作。安裝 PlatformIO Core 6.2.0，確認 `pio` 在 PATH 上。
首次建置需要下載平台、工具鏈及函式庫。
[`platformio.ini`](../platformio.ini) 固定基準的平台、編譯工具鏈和函式庫版本，
並沿用已簽入的 `project_59` 功能及容量組合。

```powershell
pio --version
pio run
```

成功後可在 `.pio/build/project_59/` 找到 `firmware.elf` 與 `firmware.bin`。
此組態供 checkout 建置和比較使用。交付裝置時使用下方的 Web 專案產物。

## 匯出與建置 Web 專案

1. 在 Web 儲存專案變更並套用版面。
2. 從管理後台為同一專案快照取得 `platformio.ini` 與「SD 卡素材包」。在「查看 platformio.ini」中依實際裝置選擇 MCU 與靜音設定，可複製內容或下載檔案。
3. 將 `platformio.ini` 存到獨立目錄。若使用批次匯出的設定 ZIP，先解壓其中的 `platformio.ini`。確認 `default_envs` 指向本次要建置的 `project_<id>`。
4. 把 SD 卡素材包解壓至 SD 卡根目錄，保留 `assets/` 路徑和各功能資料檔。
   更新執行契約時，重新匯出完整套件。[SD 檔案配置](renderer_asset_formats.md)
5. 在韌體根目錄使用 `-c` 建置完整的 Resolver ini，將路徑換成步驟 3 的檔案。

```powershell
pio run -c 'path/to/exported/platformio.ini'
```

Resolver 根據專案功能、MCU 與容量產生完整設定，並有自己的相依宣告。
要重跑同一交付版本，保留 `platformio.ini`、SD 卡素材包 ZIP、韌體 Git revision 和實際解析的套件版本。
舊式單一 env 的 `profile.ini` 片段需搭配該片段原本的基底。
[契約與 Resolver 來源](README.md#跨端規格) · [韌體功能旗標](profile_feature_flags.md)

## 驗證與尺寸

### 在裝置上比較 SD 卡

複製該板對應的匯出 `platformio.ini`，把 `[env:profile_base]` 裡的 `-DENABLE_SD_BENCHMARK=0` 改為 `1`。用 `pio run -c 'path/to/sd-benchmark.ini'` 建置後，依平常的 ST-Link 流程燒錄該專案的 `firmware.bin`。

1. 插入可掛載且至少有 1 MiB 加上少量報告空間的 SD 卡。可以使用空白卡。
2. 按住「上一個」與「確認」開機，看見 `SD benchmark` 後放開。測試中保持供電。
3. 記下螢幕結果，或讀取卡片根目錄這次產生的 `SDBEN00.CSV` 到 `SDBEN99.CSV`，檔名會顯示在裝置上。重開即可離開，換卡前先關機。

固定使用同一台裝置、同一版本韌體和相近的卡片使用狀態。每張跑三次，先確認每次的 `status` 都是 `PASS`。依需求比較三次的中位數和最差一筆。

| 欄位 | 如何比較 |
| --- | --- |
| `random_p95_us`、`random_max_us` | 越低越好。模擬動畫資源的跳位讀取，包含定位與讀取 512 B。 |
| `save_p95_us`、`save_max_us` | 越低越好。模擬小存檔，包含定位、寫入 512 B 與同步。 |
| `read_kib_s`、`write_kib_s` | 越高越好。以 512 B 區塊循序測 1 MiB，寫入速度計入最後的同步時間。 |
| `init_us`、`bulk_sync_us` | 越低越好。分別是 SD 初始化和循序寫入後的同步時間。 |
| `status`、`bad_blocks` | 失敗階段與讀回內容不符的區塊次數。讀回驗證涵蓋循序資料、固定的 128 次隨機讀取和 32 次模擬存檔。 |

比較動畫流暢度時優先看隨機讀取延遲，存檔卡頓則先看小寫入同步延遲。量測反映裝置使用 SdFat 檔案操作的表現，資料產生、比對和螢幕更新在計時之外。測試涵蓋專用的 1 MiB 檔案。

測試會排他建立 `SDBENCH.TMP`，結束時清除這一次建立的檔案。若斷電後留下該檔，先確認它來自中斷的測試，再手動移除。每份 CSV 使用尚未存在的檔名，保留之前的紀錄。若顯示 `SD init error` 或 `CSV not saved`，以當次螢幕提示為準。

### 記錄開機與喚醒時間

複製該專案匯出的 `platformio.ini`，把 `[env:profile_base]` 裡的 `-DENABLE_BOOT_WAKE_TIMING=0` 改為 `1`，用 `pio run -c 'path/to/timing.ini'` 建置。64 KiB 板建議每次只啟用要測的[個別項目](profile_feature_flags.md)，並確認各版的 Flash 用量。

插入放有配套素材的測試卡，不按鍵正常開機。SD 根目錄的 `boot_timing.txt` 記錄開機分段耗時與韌體回報的 `core_clock_hz`。每次成功寫入會覆寫前一筆，若要收集多次開機結果，每次關機後先複製該檔。

在首頁無操作直到螢幕關閉，短按任一鍵喚醒，等亮度穩定後再操作或關機。`wake_timing.csv` 在漸亮完成且遊戲閒置後追加一列。開始新的一組測試前，先把舊 CSV 移出卡片，避免混入不同韌體或板子。各板固定素材與存檔，至少交替跑五次並記下每次是否成功。

| CSV 欄位 | 意義 |
| --- | --- |
| `display_on_ms` | 從程式辨識到最後一次有效喚醒按鍵，到送出 TFT 顯示開啟命令。起點在 MCU 恢復時鐘後。 |
| `first_pwm_ms`、`target_pwm_ms` | 同一起點到第一次寫入非零背光 PWM，以及到達當時目標值。 |
| `target_pwm` | 到達目標時的 PWM 設定值，範圍 0–255。比較漸亮時間時使用相同的目標值。 |
| `non_button_returns`、`button_attempts` | 每次黑屏期間，休眠呼叫返回時無按鍵跡象的次數，以及辨識到按鍵的嘗試次數。 |

CSV 記錄完成的喚醒，故障或關機太早可能缺列，測試表仍需手記每次按鍵和結果。用手機錄影補足從實際按鍵到肉眼可見畫面的時間。PWM 設定值與休眠返回計數不等於實測亮度、電壓或電流。

### 韌體建置驗證

依功能選擇 host 案例和相符的 Web 匯出 fixture。
受旗標控制的行為應驗證適用的開啟和關閉組態。[Host 測試清單](../test/README.md)

```powershell
pwsh -NoProfile -NonInteractive -File test/run_host_tests.ps1 -Core
python tools/profile_size_report.py --check-capacity
```

容量驗收使用 PlatformIO 建置下列組態，從本次 ELF 的 `text + data` 計算 Flash。
建置失敗或超出任一門檻都會回傳非零退出碼。

| 組態 | 功能 | Flash 驗收 |
| --- | --- | --- |
| `stm32_base` | STM32F103C8T6。關閉可選功能與按鍵音，保留日結算、存檔與基本播放。 | 嚴格低於 64 KiB 的 90%，最多 58,982 bytes。 |
| `gd32_full` | GD32F103CBT6 108 MHz。啟用目前所有可選遊戲與產品功能，含音訊及兩代口令玩法。關閉除錯輸出。 | 不超過 128 KiB。 |

`gd32_full` 使用 12 個 Pet Stat、16 條版面數值規則、3 個 Action、8 個 Outcome 與 12 筆常駐 Action Effect。
新增可選功能時，在 `gd32_full` 開啟對應旗標。`stm32_base` 使用 `AppProfile.h` 的關閉預設。
交付時用該專案匯出的 `platformio.ini` 建置，確認實際資料容量所需的空間。
同 checkout 若需平行建置，為每個程序指定不同的 `PLATFORMIO_BUILD_DIR`。

用 `arm-none-eabi-size -A` 檢查 ELF 的 `.data` 和 `.bss` 可核對靜態 RAM。
工具鏈的 Berkeley `bss` 總計可能包含 linker 預留的 heap 與 stack。實際 heap 與 stack 峰值須另量測。
同組態比較須固定板型、工具鏈、儲存容量與其餘旗標。

實機需另驗收 SD／TFT／按鍵、RTC／STOP、低電壓及音訊輸出。
驗收 STM32 在喚醒和低電壓切換後的背光亮度，以及 GD32 連續動畫配樂的 DMA 補樣。
軟體通過不表示上述設備行為已通過。未完成需求集中在[功能待辦](bingbing-development-todo.md)。

### v47 專案事件

帶有 `ENABLE_EVENT_LINKS` 的專案需重新匯出配對的 SD 與韌體設定。
韌體直接使用 Web 預先計算的選項、結尾路線與進化觸發標記。v46 的 runtime.bin 必須換成 v47。
同一專案只更換編碼時，v46 的存檔格式、時段、選項、事件經歷及 fingerprint 都會保留。
可用 `./tools/verify.ps1 -Feature event-links -Feature event-recovery` 重新匯出測試資料並驗證中斷復原。
可用 `test/collection_catalog/run_host_test.ps1 -EventLinks -FixtureRoot <匯出資料夾>`
執行 Web 的自動換日獎勵或手動雙選項案例，涵蓋按鍵、數值及重新啟動。
