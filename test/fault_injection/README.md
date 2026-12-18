# 韌體故障注入與定位測試

2026-12-18，以韌體 `9d26ccd` 為修正前基準。修正後五組均通過，結束碼為 0。測試刻意製造故障，比例不能用來推算實機故障率。

## 七項問題重測

| 問題 | 修正後的結果 |
|---|---|
| 1. 一般存檔或批次寫入無提示 | 連續 59 次失敗只提示一次，批次失敗也有提示。第 61 天恢復寫入，下一輪故障可再次提醒。 |
| 2. 單一存檔損壞被當成新局 | 兩種格式合計 3,488 個位元翻轉與 440 個截短前綴都未誤開新局。完整的異版存檔和不同 schema 仍能判為不相容。 |
| 3. RTC 暫時倒退 | 同一世代 1000 → 900 → 1001 只計入 1 秒，遊戲與模擬存檔均維持第 0 天。另通過重複倒退、世代切換、回捲與休眠補算。 |
| 4. 開檔失敗刪除備份 | 寫入 A 開檔失敗後 A 仍在。破壞 B 後仍能還原 A 的第 36 天。 |
| 5. 同步失敗後重新採用候選檔 | 首次與最後一次同步分別注入失敗，能刪與不能刪兩種情境都回到前次成功快照。重試會沿用同一序號和槽位。 |
| 6. 存檔造型和執行表錯誤混淆 | 模擬造型預覽失敗顯示 `saved outfit`，初始執行表失敗顯示 `runtime.bin`。 |
| 7. 開機動作存檔錯誤被當成素材異常 | 分別注入 A、B 槽寫入失敗，顯示 `startup save A` 或 `startup save B`。五個開機故障都有獨立且非空的提示。 |

除原有 884 個檔案切點外，新增 900 個在實際寫入函式中逐位元組中斷的案例，含新檔、舊槽重用與 4 位元組有效標記。模擬卡會立即保留已寫出的位元組。完整標記剛寫完就斷電時可能讀到完整新檔。實體卡的快取和供電行為仍需實測，詳見[存檔說明](../../docs/pet_storage.md)。

另跑 `storage-matrix` 的 16 種配置全部通過，含 12,256 個實際寫入中斷點、12,128 個模擬檔案切點及 48,000 個單一位元翻轉位置。這些合計已包含預設組的兩種格式。B 槽日常寫入失敗時會顯示 `NOT SAVED B`，在 16 位元計時值回捲時仍能維持待機提示 1,200 毫秒後重畫。

## 如何重跑

在韌體根目錄使用 PowerShell 7、Windows g++ 及配對 Web 的 Python。每次會重新編譯，僅操作記憶體內的模擬 SD 卡。遊戲案例共用既有主機測試的執行檔，請依序跑。

```powershell
../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py
../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py storage shop-storage
../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py timing game
../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py panel
../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py storage-matrix
```

第一行跑預設五組。中間三行可單獨重現。最後一行另外編譯 v19 到 v34 共 16 種存檔配置，分別驗證商店、圖鑑事件、捕捉與事件連結開關的組合。這項檢查只涵蓋存檔行為，裝置 Flash 和 RAM 上限另由韌體建置驗證。

各組的故障測試執行檔上限為 10 秒，不含編譯與既有開機測試。看第一個 `[FAIL]` 及前後的 `[TRACE]`。只要有未達標的組別、斷言、逾時或建置錯誤，總結束碼就非零。基準版有 4 組未達標，面板組通過。一般 Core 測試不會自動跑這組嚴格條件。

## 修正前的問題與定位紀錄

### 1. 遊戲持續推進，存檔失敗卻無提示

- **重現**　`game` 先存第 0 天，再禁止寫入。連續同步 60 個寵物日，另用一次跳 120 秒的批次補算對照。
- **結果**　一般路徑嘗試 59 次、批次結束嘗試 1 次，兩者的錯誤提示次數都是 0。遊戲已到第 60 天，模擬存檔仍在第 0 天。恢復寫入後第 61 天存成功，第 62 天仍是第 61 天的存檔，符合每兩天一次的正常週期。
- **定位**　[Game.cpp](../../src/controller/Game.cpp) 的 `settleMutation` 日常保存呼叫與 `synchronizeTime` 的批次結尾忽略了 `maybeSave()`、`endBatch()` 的失敗回傳值。這裡測的是未開圖鑑、未開除錯存檔顯示的設定。
- **建議**　連續失敗時顯示一次「尚未存檔」，保留最後失敗階段與槽位，成功後清除。看到這類情況時先維持供電，避免重啟丟掉 RAM 進度。

### 2. 只有一份存檔時，部分損壞會走到新局流程

- **重現**　`storage`、`shop-storage` 對現行存檔逐一翻轉單一位元，另測所有短於完整長度的前綴。每次使用獨立記憶體卡。
- **結果**　兩種格式的版本欄位各有 16 個單一位元翻轉被判為 `Incompatible`，都集中在偏移 4、5。136 與 304 位元組格式分別有 136、304 個截短前綴也被判為不相容。這裡量到還原狀態。新局行為由現有呼叫路徑及不相容測試核對。未量到真卡資料被刪除。
- **定位**　[PetStorage.cpp](../../src/pet/PetStorage.cpp) 的 `readSlot` 先比版本才檢查 CRC，長度不匹配也回傳不相容。[PetSession.cpp](../../src/pet/PetSession.cpp) 的 `prepare` 對不相容狀態會建立新局。這和「檔案長度正確但讀取短少」的 I/O 重試是兩條不同路徑。
- **建議**　分開處理能確認的舊格式與疑似破損的現行存檔。只有一份且無法判定時優先保留，提示先備份兩個 state 檔。若使用者已看到意外新局，避免繼續寫入原卡。

### 3. 時鐘短暫倒退，恢復時把錯誤天數寫入存檔

- **重現**　`timing` 及 `game` 固定計時器世代，在 0、100、1000 毫秒輸入 RTC 讀值 1000、900、1001。遊戲組接著以相同時間排空補算。
- **結果**　實際只過 1 秒，SessionClock 算出 101 秒。每 2 秒為一個寵物日，遊戲和模擬存檔都到第 50 天，沒有提示。這是注入異常讀值的結果，未確認實際 RTC 會自行產生這組讀值。
- **定位**　[SessionClock.h](../../include/platform/SessionClock.h) 的 `update` 拒絕本次負差值，仍以較小的讀值更新 `lastRtc`。下一次便計入 101 秒。
- **建議**　同一世代的可疑倒退先保留可信基準並重採樣。分開驗證正常計數器回捲、RTC 重建與長時間休眠。

### 4. 存檔失敗後，清理可能刪掉舊備份，也可能留下未確認的新檔

- **重現 A**　A 是第 36 天，B 是第 37 天。讓下一次寫入 A 在開檔時就失敗，但仍允許刪檔。A 消失，B 仍能還原第 37 天。接著破壞 B 就無法回復第 36 天。
- **重現 B**　A 是第 36 天。完整寫入 B 第 37 天後讓同步失敗。可刪除 B 時重開回到第 36 天。若刪除也失敗，而且寫出的位元組仍可讀，雖然 `save()` 回傳失敗，重開卻採用第 37 天。真卡同步失敗時留下哪些位元組取決於硬體。
- **定位**　[PetStorage.cpp](../../src/pet/PetStorage.cpp) 的 `save` 在 `writeStateSlot` 失敗後直接呼叫 `remove`，未區分是否開始改檔，也未檢查移除結果。
- **建議**　開檔失敗時保留未動過的備份。分辨寫入、同步、清理與提交狀態，對無法確認的交易明確告警。兩份檔案都先備份，再比較序號與 CRC。

### 5. 故障能停止流程，但畫面未必能指出原因

`game` 攔截傳給 Renderer 的資源名稱。下表為關閉詳細除錯資訊的測試設定。空名稱的畫面文字依 [FrameDecoder.cpp](../../src/display/FrameDecoder.cpp) 的預設值判讀。

| 注入位置 | 傳給顯示層的資訊 | 先查哪裡 |
|---|---|---|
| 還原存檔失敗 | `pet state` | A、B 兩槽讀取與 CRC，先保留兩份檔案 |
| 新局首次寫入失敗 | `state_a.bin` | A 槽寫入權限、空間與同步結果 |
| 存檔造型預覽讀不到 | `runtime.bin` | 存檔指定的物種、造型與素材配套 |
| 初始執行表讀不到 | `runtime.bin` | SD 卡上的 runtime.bin 與匯出版本 |
| 首次開機動作寫入失敗 | 空字串，預設顯示 `asset data` | 開機動作的存檔步驟與最後成功游標 |

五種情境都可停止。後三項的提示容易誤導。建議在 [GameStartup.cpp](../../src/controller/GameStartup.cpp) 與 [Game.cpp](../../src/controller/Game.cpp) 保留首次錯誤的步驟、槽位、失敗操作，避免只靠檔名判斷。

## 通過的壓力測試

| 情境 | 結果 |
|---|---|
| 有有效備份，寫入途中斷電 | 136 與 304 位元組格式共 884 個切點，含新檔與沿用舊尾端，皆恢復完整快照 |
| 有有效備份，較新槽單一位元損壞 | CRC 覆蓋區及 CRC 本身共 3,488 個位置，皆回到第 36 天。未計入結構尾端填充位元 |
| 兩槽各自連續讀取失敗 0 至 2 次 | 每種格式 9 組，短暫失敗可重試，持續失敗停止且保留兩檔 |
| 存檔序號跨越 32 位元上限 | 每種格式 8 組，選到最新存檔，下一次寫入另一槽 |
| 低電量與恢復反覆發生 | 300 次，立即成功、重試成功、兩次都失敗各 100 次。兩次失敗會通知 |
| 電壓與計時器 | 10,001 個低電壓視窗與 100,000 步固定種子的整秒 RTC／備援計時序列通過。剛好在計數器 0 開始時沿用 5,100 毫秒的既有例外 |
| 螢幕傳輸中途卡住 | 416 個旗標與位元組位置組合，均釋放片選、重設 SPI2，下一筆命令和像素序列完整相符 |

## 證據範圍

[存檔測試](storage.cpp) 使用真正的 PetStorage 和記憶體 SdFat。[遊戲測試](game.inc) 使用真正的 Game、PetSession、事件與時鐘邏輯，替換存檔介面和顯示層。[面板測試](panel.cpp) 使用真正的 FixedPanel 配合模擬暫存器。[計時測試](timing.cpp) 以固定序列重現。面板的下一筆成功不代表中斷的畫面已自動重畫。實機斷電、FAT 目錄損壞、真實電壓與匯流排波形仍需實測。

## 修正後的整合檢查

新增存檔同步步驟後，Renode 固定場景最初讀了 586 個 SD 區塊，超過原本 584 的上限。調整 [RuntimeContractLoader](../../src/resources/RuntimeContractLoader.cpp) 後，同次載入的執行表檔頭和目錄共用一次開檔，仍會核對檔頭與身分。圖鑑整合測試檢查開檔次數。重跑 Renode 得到 584 個區塊、484,244 次輪詢、97,243,200 條指令，26 次畫面比對及休眠喚醒均通過，未調整驗收門檻。

C8 核心建置使用 51,104 bytes Flash，商店加故事編輯器使用 65,008 bytes，剩餘 528 bytes。GD32 預設 project_58 編譯通過。這次沒有跑全部 C8 功能配對或實機測試。

## 修正前的執行紀錄

韌體根目錄執行 `../../web/backend/.venv/Scripts/python.exe test/fault_injection/run.py` 得到結束碼 1。下列為此次重跑的關鍵輸出節錄。前四行取自 136 位元組組別。

```text
[FAIL] single-slot bit errors allowing fresh start: 16/1088 (version offset=4)
[FAIL] single-slot truncated prefixes classified incompatible: 136/136
[FAIL] failed open A, A exists=0, intact B day=37, fallback after B damage=unavailable
[FAIL] sync failed, remove=blocked, candidate=B seq=2, reboot day=37 (expected 36)
[FAIL] distinct, nonempty hints for five injected faults
[FAIL] periodic save, RAM day=60, disk day=0, failed writes=59, warnings=0
[FAIL] batch save, RAM day=60, disk day=0, failed writes=1, warnings=0
[FAIL] 1 s including transient RTC rollback: game day=50, saved day=50, warnings=0
```

同輪執行 `./tools/verify.ps1 -Core -Drivers -Contract -Performance -Tooling`，Core 15/15、跨端、驅動及工具測試通過。首次 Performance 受 PlatformIO 的鎖檔權限阻擋，單獨重跑 `./tools/verify.ps1 -Performance` 通過，含 Renode 的 26 次繪圖比對及休眠喚醒。未執行全部功能配對或實機測試。
