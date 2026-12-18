# Profile 功能旗標

## C8 板級設定

C8 的完整設定由 Web 的 Profile Resolver 產生。這些選項只決定周邊的實作，保留各項功能的獨立旗標。

- `C8_FIXED_PANEL` 使用固定直向 ST7735，透過同一個 `Panel` 介面提供文字、線段、裁切及圖像輸出。面板命令和啟動等待由 `CalibratedST7735` 管理。GD32 的 `PLATFORM_MCU_GD32F103CBT6` 也使用此面板，無需額外 C8 編譯腳本。一般 host 替身仍使用 Adafruit 介面。SPI2 每個發送、接收和忙碌旗標最多等待 4096 次，逾時放開 CS、重設 SPI2 並恢復控制暫存器。SD 卡使用的 SPI1 不受重設影響。
- `HAL_EXTI_MODULE_DISABLED` 使用精簡 EXTI 路徑。C8 的三個按鍵預設 PA10、PA11、PA12。只需設定 `custom_c8_buttons`，建置腳本會從同一組腳位產生板級設定、EXTI 線號和 GPIO 遮罩。精簡路徑的 ButtonInput 建構子只接受冷卻時間。
- `HAL_TIM_MODULE_DISABLED` 讓 C8 直接管理背光 TIM1、音訊 TIM2 和取樣 TIM4。TIM4 僅在淡出期間啟用更新中斷。
- `PIO_FRAMEWORK_ARDUINO_SERIAL_DISABLED`、`NO_GLOBAL_SERIAL` 及 `ENABLE_ARDUINO_SERIAL=0` 同時關閉未接線的 UART 及函式庫的預設 Serial 介面。[建置腳本](../tools/c8_build.py) 排除使用 Serial 的 ST7796S 編譯單元。SD 計時和螢幕診斷仍由原開關控制。

[雙功能容量與模擬驗證](c8-pair-verification.md)

## C8 換板設定

在 Web 匯出的 INI 內，將需要的選項加到實際的 `[env:project_58]` 區段（數字依專案而定）。不填時沿用 ST7735、TIM4 和 PA10／PA11／PA12。這些選項可獨立使用，重新匯出設定時須保留本機選項。

```ini
custom_c8_sample_timer = tim3
custom_c8_buttons = PB10 PB11 PB1
```

- C8 固定使用直向 128×160 ST7735。舊測試設定請移除 `custom_c8_panel` 及 `custom_c8_drivers` 中的 `panel`。
- 音訊取樣可選 `tim4` 或 `tim3`，依 [ST RM0008 第 13.3.7 節](https://www.st.com/resource/en/reference_manual/cd00171190.pdf#page=281) 分別配對 DMA1 通道 7 或 3。TIM3 模式不得同時開 SPI1 TX DMA。現有 SD 使用輪詢。背光仍用 TIM1，音訊輸出仍用 TIM2。未開音訊的專案不啟用取樣計時器。
- 按鈕依序為上一項、確認、下一項，使用上拉和下降沿。可用 PA1、PA10～12、PB1、PB5～11。三個接腳的數字必須不同，避免共用 EXTI 線。換腳位前另確認 PCB 沒有接其他周邊。
- 開發時可用 `custom_c8_drivers = buttons, timer` 選回 STM32duino 的 attachInterrupt 與 HardwareTimer。另有 `adc`（analogRead）、`serial`（恢復編譯支援，不會自動啟動 UART）。依需要單獨啟用。UART1 預設接腳與背光和按鍵重疊。這些選項不會修改 GD32 匯出檔。
- 用 `python test/c8_build/test_drivers.py` 驗證選項。實際交付請用同一份功能配置先建置預設版，再建置換板版。完整 `firmware.bin` 必須小於 65,536 bytes 且不超過預設版的 108%。高用量配置未必容得下所有通用庫。不要藉由刪除遊戲功能來騰空間。

## 功能與診斷開關

`include/common/AppProfile.h` 是所有 `ENABLE_*` fallback 的唯一來源。
14 個可選功能旗標預設 `0`；診斷開關 `ENABLE_DAILY_POST_PROCESSING` 預設 `1`。
正式功能由 Web `backend/services/feature_sets/profile_resolver.py` 產生完整 ini 開啟，
每日後處理使用 header 的正常預設，resolver 不輸出此診斷開關。
實際覆寫以本次產生的 `platformio.ini` 為準。

| Flag | Resolver 的開啟依據／用途 |
| --- | --- |
| `ENABLE_DAILY_POST_PROCESSING` | 預設 `1` 保留每日解鎖、圖鑑結算、定期保存與自動進化；resolver 不輸出，診斷／尺寸比較才覆寫 `0` |
| `ENABLE_GUESS_GAME` | Project 的 `guess_game` 功能 |
| `ENABLE_GUESS_GAME_SINGLE_ROUND` | Guess Game 的單回合設定 |
| `ENABLE_GUESS_GAME_PLAYER_CHOICE_RESULT` | Guess Game 的 `player_choice` 結果模式 |
| `ENABLE_STARTUP_ANIMATION` | Project 的 `startup` 功能 |
| `ENABLE_FIRST_START_ANIMATION` | 有效的 FirstStart 設定；須同時開啟 startup |
| `ENABLE_COMMAND_OUTFIT` | Project 的 `change_outfit` 功能 |
| `ENABLE_APPEARANCE_SELECTION` | 同一 `change_outfit` 功能；不再隨 command 巨集自動開啟 |
| `ENABLE_COLLECTION_CATALOG` | Project 的 `collection_catalog` 功能，包含 Action 次數追蹤 |
| `ENABLE_DEATH` | Project 的 `death.enabled` |
| `ENABLE_SEQUENCE_AUDIO` | 實際使用的播放序列音訊；只開啟付費功能但沒有使用音訊時仍為 `0` |
| `ENABLE_SEQUENTIAL_STATUS_SET_SELECTION` | Status Set 的 `sequential` 模式；`0` 使用隨機選擇 |
| `ENABLE_COMMAND_PREDICT` | 現行 resolver 固定 `0` |
| `ENABLE_OUTFIT_CHOOSE_ANIMATION` | 現行 resolver 未輸出，保持 `0` |
| `ENABLE_SD_BENCHMARK` | Resolver 預設 `0`；啟用按鍵組合開機的 SD 測速 |
| `ENABLE_BOOT_WAKE_TIMING` | Resolver 預設 `0`；啟用開機與喚醒計時寫檔 |
| `ENABLE_TFT_FRAME_TIMING` | Resolver 預設 `0`；抽樣記錄影格完整讀取／繪製與 TFT 傳輸耗時 |
| `ENABLE_STARTUP_ERROR_DETAIL` | Resolver 預設 `0`；畫面顯示啟動失敗階段及資源名稱 |
| `ENABLE_ASSET_ERROR_DETAIL` | Resolver 預設 `0`；畫面顯示素材讀取錯誤及發生位置 |
| `ENABLE_SAVE_STATUS_DISPLAY` | Resolver 預設 `0`；畫面顯示保存結果、槽位和序號 |
| `ENABLE_READ_ONLY_SAVE_RECOVERY` | Resolver 預設 `0`；移除失敗時嘗試解除裝置自有存檔的唯讀屬性，再移除或重建，適合用備份卡測試 |

原先使用 `ENABLE_DEBUG=1` 的設定，請改用表中實際需要的個別旗標。

每日後處理關閉時，日數與 Pet Stat Daily Change 仍推進，但不做上述每日後處理。
手動外觀選擇關閉不移除 Evolution／圖鑑共用的外觀切換路徑。
圖鑑關閉保留固定存檔欄位；死亡關閉仍接受已死亡存檔的按鍵新局，見[死亡執行](death_runtime.md)。

`APP_MAX_PET_STATS` 與 `APP_MAX_SCREEN_RULES` 是容量，不是功能旗標，不能設成 `0`。
Resolver 目前輸出 Stats=12、Screen Rules=已套用版面需要的數量（至少 1）。
其他固定容量由對應模組管理。開換裝時必須同時開外觀選擇；header 保留編譯期相依檢查。

現有 `ENABLE_ACTION_PLAYBACK_SEQUENCE`／`ENABLE_NUMERIC_SCREEN_LAYOUT` 只是[評估提案](flash-feature-audit.md)，
尚未實作，不能在 ini 中使用。新增 flag 時同步更新 resolver 與開／關驗證。
