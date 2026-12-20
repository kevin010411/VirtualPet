# 韌體驗證入口

在韌體根目錄用 PowerShell 7 執行。使用配對的 Web checkout（../../web）及其 backend/.venv、Windows g++、PlatformIO 和 ARM 工具鏈。腳本只在開發機執行。不要在同一 checkout 同時跑多次，既有 host runner 共用 .pio 執行檔。

| 指令 | 適用時機 |
| --- | --- |
| `./tools/verify.ps1 -Changed -Plan` | 只列預計檢查，不編譯。預設比較 HEAD，含暫存、未暫存與新檔。可指定 -Base。 |
| `./tools/verify.ps1 -Changed` | 按韌體檔名與路徑選測，未知程式碼回退 Core 與 Contract。純 Markdown 改動請人工檢查連結。Web 變更需另選 Contract 或 Matrix。 |
| `./tools/verify.ps1 -Feature shop` | 單一案例。可重複指定 -Feature。商店會跑單品和列表。需手動指定套件的 manual-day、stat-events 請走原有 [host 索引](../test/README.md)。 |
| `./tools/verify.ps1 -Core -Drivers -Tooling` | 核心行為、硬體組態與驗證工具自測。無參數只跑 Core。 |
| `./tools/verify.ps1 -Contract` | Web 與韌體整合。動畫用已追蹤資料，Runtime Table v8 與版面由 Web 產生至原有的 Git 忽略目錄。其餘案例在本次目錄產生。event-links 會匯出 v47 選項與開機互動，驗證選項分支、時段推進及重啟後的存檔。音訊涵蓋動畫配樂、靜音與停用功能。 |
| `./tools/verify.ps1 -Size` | C8 Core 及基準中最大的配對。搭配 -Feature 或 -Changed 時，依 extra_profiles_for 加測相應功能的配對。只供快速回饋，新版最大者須跑 Matrix 才知道。 |
| `./tools/verify.ps1 -Matrix` | Web Resolver 重新產生整份雙擴充清單，依 INI 去重後逐一建置，另驗 Core。 |
| `./tools/verify.ps1 -Performance` | 建立 C8 模擬用韌體，執行下列兩個 Renode 場景。 |
| `./tools/verify.ps1 -Release` | 執行 Core、Contract、Drivers、Matrix、Performance 和 Tooling。適用 C8 完整檢查。GD32、特殊素材、實機測試仍依[開發流程](development-workflow.md)。 |

每次執行會印出 .pio/verify/run-*/report.json 路徑。先讀摘要與失敗案例的同名 log。任一檢查失敗會回傳非零，未跑完的報告不可當作通過。已完成的配對寫入 sizes.jsonl，同一輪的 profiles 子目錄保留該次設定，避免新版 INI 覆蓋歷史資料。每個建置目錄由 PlatformIO/SCons 追蹤相依、共用 .pio/verify/cache。不同次測試重新產生 Web 資料，不共用舊匯出物或成功判定。

## 容量

Core 使用[固定基準輸入](../test/verification/core.ini.example)，配對使用 [Web 產生器與容量條件](c8-pair-verification.md)。清單需對得上[每組基準](c8-pair-sizes.csv)。Flash 取 ELF text + data，核對 bin 長度，嚴格小於 65,536 bytes，相對同組基準最多增加 8%。靜態 RAM 不得增加，加上 linker 的 heap 與 stack 預留區不得超過 20 KiB。Game 的常駐控制器現在由 Game 直接持有，已計入靜態 RAM。其他執行期配置和實際堆疊高水位仍須實測。報告含 bin SHA-256，純工具修改可直接跟同組先前建置比對。

### 更新匯出前容量表

日常規劃先讀[功能增量](c8-feature-costs.md)，單一專案以管理員匯出預覽為準。若改變架構、工具鏈、旗標或容量，先跑完整 `./tools/verify.ps1 -Matrix`，檢視每組差異，再用同一輪的 sizes.jsonl 與 profiles 產出三份檔案。下例請把 run-XXXX 換成該次輸出目錄。

```powershell
../../web/backend/.venv/Scripts/python.exe tools/report_c8_features.py .pio/verify/run-XXXX/sizes.jsonl --output docs/c8-feature-costs.md --backend ../../web/backend/services/feature_sets/c8_sizes.py --pairs docs/c8-pair-sizes.csv
```

`--pairs` 會更新後續驗證的預算，只在確認差異可接受後使用。Web 端執行 `./scripts/verify.ps1 -TestGroup export,admin -Completion`，一起審查後端容量表與兩份韌體報表。匯出服務不依賴韌體目錄或編譯器。

## 效能與畫面

需要配對的 ../../renode/scripts、相鄰 examples/project-38/sd-card.zip、.pio/renode-1.17.1/renode.exe。可設定 RENODE_SCRIPTS 和 RENODE_EXE。固定 72 MIPS、SD 讀取延遲 830 µs。兩次獨立開機各使用新 SD 映像。

- 互動場景使用原 ELF。大視窗依 Web 解碼結果檢查素材。模擬器暫存探針同時收集小按鈕視窗。檢查 26 次繪圖，逐張比對完整 DMA 視窗和當下全螢幕的 RGB565 雜湊，以及視窗位置和尺寸。檢查繪圖中位數、P95、指令數、按鍵處理及其後首次繪圖完成時間、SD 輪詢和讀取區塊。下一次繪圖未必是按鍵的視覺效果。
- 休眠場景只在第二個模擬器的記憶體替換 RTC 讀值，將最後互動時間往前調，檢查進入休眠、250 ms 休眠期間指令數、一次按鍵喚醒、喚醒後有重繪且按鍵未派發為遊戲操作，以及喚醒區段指令數。實機 RTC、背光與電流須另外實測。
- 對照[固定場景基準](../test/verification/render.json)。比較值增加、畫面改變、工具或符號不相容都要查明原因。先看該次的 render.json、renode.log 及 capture 目錄。基準不會自動更新。

## 快速故障驗收

參閱[玩家救援、程式入口和十分鐘驗收](recovery.md)。
