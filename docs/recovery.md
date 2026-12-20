# C8 故障恢復與驗收

## 玩家操作

- 出現錯誤時先放開所有按鍵，按確認鍵會重啟並重新讀取卡片。這會捨棄尚未提交的記憶體進度。
- 讀不到某一份存檔時，畫面可顯示其他相容存檔的第幾天。此模式禁止寫入，先備份整張卡，再檢查接點或更換卡片。
- 只有沒有可用進度、確認有壞檔且還有兩個空槽時，才顯示左右鍵同按三秒的另開提示。原檔保留。請先備份。若四個槽都被占用，需要在電腦上備份並整理存檔。
- 遊戲中若反覆出現 NOT SAVED，應停止遊玩並檢查 SD。第一次及其後每三次失敗提醒一次，成功後重新計數。

## 程式維護導覽

| 要改什麼 | 入口與約束 |
|---|---|
| 控制器故障 | src/platform/Recovery.cpp 管理重啟、監督與救援鍵。主迴圈負責更新進度，SysTick 只能在 12 秒期限內維持 C8 WWDG。進入 STOP 時 APB1 停止。需實板確認時鐘及重啟旗標。 |
| 讀卡 | tools/c8_build.py 只在 build 目錄產生受保護的 SPI 與 SdFat 編譯單元。更新函式庫時若比對失敗，檢視上游傳輸和錯誤回傳。禁止直接修改全域 framework。 |
| 完整性 | 每個 512-byte 讀取檢查卡片送出的 CRC16。CMD18 讀取失敗先停止再從原磁區重讀一次。這不涵蓋無聲寫錯、卡片儲存前就已損壞的資料或應用層資料驗證。 |
| 存檔 | src/pet/PetStorage.cpp 先檢查可讀性和 schema，再依序號決定進度。通常在 state_a.bin 與 state_b.bin 輪替。state_c.bin 與 state_d.bin 是保留槽。不同 schema、受損及無法辨識的檔案均保留。只有開檔失敗可以改派下一次寫入到空槽。 |
| 兼容性 | 存檔結構與版本不變。降級到只搜尋 A/B 的版本可能看不到 C/D 進度，請備份四份。 |
| 狀態 | Game::isReady() 是執行期判斷。g_gameReady 是模擬器探針，失敗後由主迴圈清除。Previous 對應畫面往右，Next 對應畫面往左，保留現有按鍵行為。 |
| 組態 | platformio.ini 的 project_38 走網站 C8 精簡建置。test/verification/core.ini.example 的 project_58 是驗證基準。實際功能由 Web 匯出的 INI 決定。C8 內建診斷字型限可列印 ASCII，其他字元顯示問號。遊戲圖文走 SD。 |

## 十分鐘內驗收

在韌體根目錄執行 `../../web/backend/.venv/Scripts/python.exe -B tools/verify_recovery.py`。限 Windows。計時包含建置與測試，580 秒停止啟動新工作，逾時停止該次子程序樹，回傳失敗。避免與其他驗證共用同一 checkout。

流程包含 C8 預設建置、一般及商店存檔中斷、Core、Drivers、Tooling、Size、Renode 故障注入及 Performance。故障測試使用原 ELF 及每次新建的模擬 SD，先在 SD 裝置模型注入錯誤，再比對回呼和畫面。stack 每 128 bytes 取一個哨兵值，檢查固定場景的堆疊使用下界。不可用它推斷所有功能組態的最大堆疊。

這組快速驗收不涵蓋完整 Matrix、24 小時燒機、實體斷電、真實 WWDG 和 RTC。故障模擬與實機驗證分開記錄。性能門檻沿用 test/verification/render.json，修改後若退步，需保留原始數據。
