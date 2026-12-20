# F103 故障恢復與驗收

## 玩家操作

- 出現錯誤時先放開所有按鍵，按確認鍵會重啟並重新讀取卡片。這會捨棄尚未提交的記憶體進度。
- 讀不到某一份存檔時，畫面可顯示其他相容存檔的第幾天。此模式禁止寫入，先備份整張卡，再檢查接點或更換卡片。
- 只有沒有可用進度、確認有壞檔且還有兩個空槽時，才顯示左右鍵同按三秒的另開提示。原檔保留。請先備份。若四個槽都被占用，需要在電腦上備份並整理存檔。
- 遊戲中若反覆出現 NOT SAVED，應停止遊玩並檢查 SD。第一次及其後每三次失敗提醒一次，成功後重新計數。

## 故障畫面與操作限制

| 顯示 | 意義與處理 |
|---|---|
| E1 | SPI 超時後重啟。檢查卡片及接點，再按確認。 |
| E2 | 看門狗重啟。記錄發生時正在執行的操作，按確認後若重現，保留卡片供檢查。 |
| E3 | 未掛載 SD。開機低電壓時略過掛載並顯示 LOW BATTERY，供電穩定後再按確認重試。 |
| E4 | 存檔保護。若顯示 full，先在電腦備份整張卡，再整理 A 到 D，勿直接刪檔。 |
| E5 | 已掛載但無法繼續。配合上方資源或存檔訊息判斷，不代表一定是素材錯誤。 |

救援畫面閒置 120 秒會關閉背光。側鍵可喚亮，確認鍵仍會重啟。
開檔及發布存檔標記前會重測電壓，兩次檢查之間突然斷電仍須靠備份槽恢復。
C8 精簡 GPIO 驅動每 16 毫秒採樣，主迴圈合併同一輪的按鍵。多鍵不合成單鍵，沒有無限長的事件佇列。
GD32 同樣以 SysTick 採樣，請配合新版匯出的 INI。玩法的按鍵冷卻及播放限制保留。
遊戲主循環見 src/controller/Game.cpp，小遊戲的更新、結算和退出見 GameForeground.cpp 的 updateMinigame。

## 四槽救援

1. 關機，將卡片完整備份到電腦。在備份目錄上執行以下作業，輸出選在另一個全新目錄。
2. 在韌體根目錄執行 `python tools/rescue_slots.py D:/backup D:/inspection`。工具複製並核對 A 到 D 的所有現存檔案，損壞的也保留。查看 `slots.json` 的版本、序號、schema 及天數。`null` 表示無法確認格式或完整性。
3. 例如要救回 C 槽，執行 `python tools/rescue_slots.py D:/backup D:/recovered --slot C`。輸出目錄若已存在會拒絕執行。工具檢查檔頭及 CRC，不會替玩家決定跨專案的進度，也不會修復壞檔。
4. 在另一張卡放入匹配該進度的完整匯出包，確認沒有其他存檔，複製 `recovered/restore/state_a.bin` 到根目錄。保留原卡和 `original` 直到重開機及再次存檔都確認成功。若完全沒有有效槽，使用另一張無存檔的卡重新開始。

## 程式維護導覽

| 要改什麼 | 入口與約束 |
|---|---|
| 控制器故障 | src/platform/Recovery.cpp 管理重啟、監督與救援鍵。主迴圈負責更新進度，SysTick 只能在 12 秒期限內維持 C8 WWDG。進入 STOP 時 APB1 停止。需實板確認時鐘及重啟旗標。 |
| 讀卡 | tools/sd_build.py 由 C8 建置入口和新版 GD32 匯出設定共用，只在 build 目錄產生受保護的 SPI 與 SdFat 編譯單元。更新函式庫時若比對失敗，檢視上游傳輸和錯誤回傳。禁止直接修改全域 framework。 |
| 完整性 | 每個 512-byte 讀取檢查卡片送出的 CRC16。CMD18 讀取失敗先停止再從原磁區重讀一次。這不涵蓋無聲寫錯、卡片儲存前就已損壞的資料或應用層資料驗證。 |
| 存檔 | src/pet/PetStorage.cpp 先檢查可讀性和 schema，再依序號決定進度。通常在 state_a.bin 與 state_b.bin 輪替。state_c.bin 與 state_d.bin 是保留槽。不同 schema、受損及無法辨識的檔案均保留。只有開檔失敗可以改派下一次寫入到空槽。 |
| 兼容性 | 存檔結構與版本不變。降級到只搜尋 A/B 的版本可能看不到 C/D 進度，請備份四份。 |
| 狀態 | Game::isReady() 是執行期判斷。g_gameReady 是模擬器探針，失敗後由主迴圈清除。Previous 對應畫面往右，Next 對應畫面往左，保留現有按鍵行為。 |
| 組態 | platformio.ini 的 project_38 走網站 C8 精簡建置。test/verification/core.ini.example 的 project_58 是驗證基準。實際功能由 Web 匯出的 INI 決定。C8 內建診斷字型限可列印 ASCII，英文字母統一大寫，其他字元顯示問號。遊戲圖文走 SD。 |

## 十分鐘內驗收

只驗收拔卡和慢卡時，執行 `../../web/backend/.venv/Scripts/python.exe -B tools/verify_recovery.py --card`。此模式共用相同時限，包含 C8 project_38、按鍵、口令、工具及 mount_tap、remove、absent、slow 四個 Renode 情境。

在韌體根目錄執行 `../../web/backend/.venv/Scripts/python.exe -B tools/verify_recovery.py`。限 Windows。計時包含建置與測試，主機測試、Renode 與編譯共用計時器，580 秒停止啟動新工作，逾時停止該次子程序樹，回傳失敗。避免與其他驗證共用同一 checkout。

工具若回報逾時或失敗，不得視為完整通過。測試輸出保存在 `.pio/verify/accept-*/`。`timeout` 和 `skipped` 都不算通過。tools/product_sizes.py 讀取 Web Resolver，抽測 GD32、C8 基準、捕捉、故事、商店加圖鑑、音訊加口令。結果 sizes.jsonl 分開存放，不能取代完整 Matrix。

流程包含 C8 預設建置、一般及商店存檔中斷、Core、Drivers、Tooling、Size、Renode 故障注入及 Performance。故障測試使用原 ELF 及每次新建的模擬 SD，先在 SD 裝置模型注入錯誤，再比對回呼和畫面。stack 每 128 bytes 取一個哨兵值，檢查固定場景的堆疊使用下界。不可用它推斷所有功能組態的最大堆疊。

這組快速驗收不涵蓋完整 Matrix、24 小時燒機、實體斷電、真實 WWDG 和 RTC。故障模擬與實機驗證分開記錄。性能門檻沿用 test/verification/render.json，修改後若退步，需保留原始數據。

## 缺卡時按確認

缺卡開機時，CMD0 持續收到 0xFF 的等待上限為每次約 250 ms。首次掛載失敗後等 100 ms，再以 8 MHz 設定重試。卡片若已有回應，保留 SdFat 原有 2 秒初始化期限。兩次掛載都失敗時才執行等待期間記下的確認短按，成功則不把這次短按帶進遊戲。開機時已按住的按鍵與多鍵組合不會排入重試。

固定接線的 C8 精簡建置只使用預設 SPI1、SPI2 腳位，選用 custom_c8_drivers 時保留框架的完整腳位對應。功能配對的 Size 和 Matrix 驗收預留至少 256 bytes 供維護使用。這個門檻不改變晶片容量或匯出功能。

## 個別量測

- `tools/recovery_probe.py mount_tap` 從缺卡開機，於 700 ms 確認已有 SD 流量後短按 45 ms。在 1.445 秒前須恰好重啟一次，之後插卡，檢查新讀取、遊戲就緒、繪圖完成且無誤觸。

- `tools/stack_capture.py` 使用 `-Size` 產生的 capture_game+story_editor ELF 與臨時 Web 捕捉專案。需先確認同一份原始碼的 `-Size` 成功。這只量到固定操作的堆疊下界。
- `tools/recovery_probe.py slow` 保留 10 ms 磁區延遲與 45 ms 短按。等待資料 token 跨過兩個毫秒刻度後會在輪詢間等待中斷，原先的 SD 逾時仍生效。三鍵各須按順序觸發一次，固定場景從按下至回呼的上限為 300 ms，並檢查沒有未完成的 DMA 視窗。這個門檻不包含回呼後整幅畫面的完成時間。
- `tools/recovery_probe.py remove` 在資料傳輸中讓卡片停止回應，檢查救援畫面、確認重啟與重新掛載。卡片維持離線，直到測試在按確認前明確插回同一張卡。重啟後必須讀到新區塊、回到遊戲並回應方向鍵及完成繪圖。`absent` 先在缺卡時重試一次，在首次重試後放開按鍵 1.6 秒，確認沒有自動重啟，再插回並重試。測試不能證明真實熱插拔或寫入中斷後的 FAT 狀態。
- `tools/verify.py -Performance` 的 `interaction.json` 只記錄互動場景，完整比較另含休眠喚醒。原始門檻在 `test/verification/render.json`。
- `GameStartup.cpp` 的 `resumeLinkedEvent` 每次處理一個已保存的選項、開機步驟或換日事件。`Game::synchronizeTime` 保留分段結算。休眠前才查卡片忙碌狀態，查完再次檢查按鍵。
