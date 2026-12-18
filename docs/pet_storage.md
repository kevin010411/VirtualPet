# 寵物存檔

`PetStorage` 在 SD 的 `/state_a.bin`、`/state_b.bin` 交替寫入。
`PersistedPetState` 版本與大小依韌體 Profile 而定，實際結構見 `include/pet/Pet.h`。

內容包含 magic／version／sequence、Web 產生的 schema fingerprint、stage_days、
flowFlags、Outfit 解鎖遮罩、12 個 Pet Stat slots、Species／Outfit slot 文字、
圖鑑 fingerprint／mask、追蹤 Action fingerprint／8 個 counters，以及 CRC32。
FirstStart 完成位元為 `0x2`，Dead 為 `0x4`；Daily Change 暫停計數與 RTC 時間基準不保存。

載入檢查存檔大小、magic、version、CRC，選有效且 sequence 最新的一筆。
Schema／Project 不符時依 Session 政策開始新局，不做遷移；
Fingerprint 的輸入見[跨端規格](README.md#跨端規格)中的持久化身分。
圖鑑與追蹤 counters 的相容性另由各自 fingerprint 決定。

抓取遊戲啟用時，存檔含目標 fingerprint 與首次捕獲位元。回合正常結算時，這些位元與數值、圖鑑進度一起提交。上一版相容存檔會保留既有進度，首次捕獲欄位以空白紀錄開始。

下一次保存寫入另一個 slot，成功後才切換目標與 sequence。成功存檔沿用原有格式。
寫入前按正式 magic 計算 CRC，再把 magic 暫設為零寫入整份資料。第一次同步成功後才回到檔頭，補上 4 位元組 magic 並再同步。寫入中斷時，沒有完整標記的候選檔不會被選為有效存檔。
如果最後一次同步回報失敗，韌體嘗試將 magic 清零並清理候選槽。開檔失敗不刪除舊備份。若卡片在標記寫出後立刻斷電、拒絕所有後續操作，實際留下的資料仍取決於卡片。
存檔 CRC 屬韌體自身持久化完整性，不是匯出資料的全檔掃描。

## 故障與恢復

- 還原階段只讀取 A/B。確定沒有存檔，或完整存檔的格式、專案不相容時才開新局。不相容時先寫另一槽。版本判斷前先檢查 CRC。其他大小的存檔以分段方式核對識別碼、版本與 CRC，截短或無法辨識的資料視為損壞。
- 已存在的檔案無法開啟、讀取長度不足或卡片回報 I/O 錯誤時，針對該槽重試一次。仍然失敗就停止啟動，避免用舊槽覆蓋可能較新的進度。
- CRC 或 magic 損壞而另一槽有效時使用另一槽。沒有有效槽時保留檔案並顯示錯誤。讀不到存檔所指的造型時也會停止。請先備份兩個檔案，檢查卡片和配套素材後再開機。
- 低電量保存不等待 RTC 批次結束，寫入及同步都成功才算完成。失敗時電力恢復後再試一次，同步前斷電仍可能失去最後的變更。
- 首次開機互動將步驟進度和數值效果或待播動作一起寫入。寫入失敗時停止，重新開機可從最後一次成功的步驟接續。

## 畫面提示

| 提示 | 意義與排查 |
|---|---|
| `NOT SAVED A` 或 `NOT SAVED B` | 平時存檔或補算結束時寫入失敗。維持供電，等待重試。持續失敗只提醒一次，成功後若再次失敗會重新提醒。 |
| `pet state` | 無法還原進度或低電量恢復後仍寫入失敗。保留兩份存檔，檢查 SD 卡。 |
| `saved outfit` | 還原造型失敗。核對專案、物種與造型，若讀取器有具體檔名會優先顯示。 |
| `runtime.bin` | 初始執行表無法載入，檢查匯出套件。 |
| `startup save A` 或 `startup save B` | 首次開機動作寫入指定槽失敗。停止動作，保留上一個成功步驟。 |

可用[故障注入測試](../test/fault_injection/README.md)重現各階段故障。
