# SD 資源與渲染

## SD 卡檔案

以下是 Web 匯出的 SD ZIP 解壓到卡片根目錄後的路徑。

| 路徑 | 用途 |
| --- | --- |
| `/runtime.bin` | 執行契約。韌體從標頭讀取版本及 bundle ID。 |
| `/asset_manifest.txt` | Web 匯出與檢查工具使用的素材包清單。 |
| `/assets/frames0.data` | 所有動畫的索引，包含共用畫面、各物種造型與第一批影像。 |
| `/assets/frames1.data` 等 | 超過分卷容量時匯出的其餘影像。每張影格的資料都位於同一檔案。 |
| `/scenes.data` | 啟用專案選單或圖鑑時匯出的顯示清單。裝置會核對它與 `runtime.bin` 的 bundle ID。 |
| `/audio.data` | 匯出的序列音訊。 |
| `/shop.data` | 啟用商店時匯出的商店資料。 |
| `/capture.data`、`/capture_NNN.data` | 抓取遊戲的 VPCG3 場景、目標權重、群組及像素。NNN 是有專屬素材的物種槽位。 |

從較舊的韌體升級時，以相同的 Web 專案及功能組態重新匯出完整 SD ZIP，並搭配該組態的韌體。相同的邏輯專案維持原有存檔 schema fingerprint。Web 的離線工具可檢視歷史素材與執行表。

`shop.data` 使用 `SBD2` 的自訂列表欄數、反白影格與結算影格，並使用 `SCF2` 的確認畫面。執行表、商店和影像分卷須來自同一份匯出。

## 格式版本

目前 Web 匯出 `runtime.bin` v44 與 Asset Data v4。韌體讀取各影像分卷時核對 bundle ID。動畫的鈕組、畫面尺寸、間隔與全螢幕設定由匯出的記錄決定。影格使用 `PAL8_RUN_LITERAL` 或 `RGB565_RUN_LITERAL`。[跨端規格](README.md#跨端規格)

## 影格讀取

Web 預先合成版面圖片。韌體依 `SCREEN_BLOCKS` 和 `SCREEN_RULES` 選取要顯示的影格。
`BundleReader` 定位影格資料，`FrameDecoder` 以固定大小的讀取緩衝和行緩衝解碼，再分批寫入 TFT。
緩衝和解碼器分別計入韌體的 RAM 與 Flash 用量。
Web 匯出端檢查素材尺寸、格式、資料參照與完整性。韌體處理實際 SD 讀取、解碼和繪圖失敗，並記錄第一個資源錯誤。
