# TrafficMonitor Audio Visualizer 插件開發規格說明書

## 1. 專案概述與環境探索要求
請為 Windows 系統監控軟體 **TrafficMonitor** 開發一款原生 C++ 插件（`.dll`），整合 **Windows 系統媒體控制資訊（GSMTC）** 與 **系統音訊即時頻譜分析（WASAPI Loopback）**，並透過自繪圖形介面顯示於 TrafficMonitor 的主視窗與工作列視窗中。

### 開發前環境與官方文檔探索指令
在開始撰寫程式碼前，請先執行以下探索步驟：
1. **確認編譯環境**：檢查當前工作環境中的 Visual Studio / MSVC 編譯器版本、CMake 與 Windows 10/11 SDK（需支援 C++/WinRT 與 C++17 或 C++20）。
2. **取得官方標頭檔與範例**：從 TrafficMonitor 官方 GitHub 倉庫（`https://github.com/zhongyang219/TrafficMonitor`）取得最新版本的 `include/PluginInterface.h` 標頭檔與 `PluginDemo` 原始碼作為介面定義基準，確保所有虛函數簽名與列舉值完全一致。
3. **建置產物規範**：輸出為無外部相依性的單一原生 C++ DLL（C++ Runtime 採靜態連結 `/MT`），並支援編譯為 `x64`（若環境允許亦可提供 `x86` 建置目標），編譯後可直接放入 TrafficMonitor 主程式的 `plugins/` 目錄載入。

---

## 2. TrafficMonitor 插件介面規範（強制遵守）
請嚴格遵循 TrafficMonitor 插件開發指南中的介面與生命週期規則：

1. **導出進入點與單例模式**：
   - 導出函數簽名必須為：
     ```cpp
     extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance();
     ```
   - 函數必須回傳已存在的全域靜態單例指標（`ITMPlugin` 衍生類別實例），框架不會主動釋放此物件。
2. **`ITMPlugin` 核心實作**：
   - `GetAPIVersion()`：維持介面預設實作，切勿覆寫修改返回值。
   - `GetItem(int index)`：必須嚴格檢查 `index` 邊界（`0 <= index < item_count`），超出範圍務必回傳 `nullptr`。
   - `DataRequired()`：作為低頻狀態同步與設定重載檢查點；**切勿在此函數內進行耗時的同步網路/COM查詢或阻塞操作**。
   - `GetInfo(PluginInfoIndex index)`：回傳插件名稱、作者、版本、版權與說明，**任何情況下絕不可回傳 `nullptr`**（無內容請回傳 `L""`）。
   - `GetTooltipInfo()`：若無滑鼠提示文字，必須回傳空字串 `L""`，絕不可回傳 `nullptr`。
   - `ShowOptionsDialog(void* hParent)`：實作獨立設定視窗；若使用者修改並儲存設定，回傳 `OR_OPTION_CHANGED`；若取消或未變更，回傳 `OR_OPTION_UNCHANGED`（不可回傳 `OR_OPTION_NOT_PROVIDED`）。
3. **`IPluginItem` 圖形自繪規範**：
   - `GetItemName()` 與 `GetItemId()`：回傳顯示項目名稱與純英數字唯一 ID（例如 `L"AudioVisualizer"`），絕不可回傳 `nullptr`。
   - `IsCustomDraw()`：回傳 `true` 啟用完全自繪模式（`GetItemLableText`、`GetItemValueText`、`GetItemValueSampleText` 仍須實作並回傳 `L""` 以防異常）。
   - `GetItemWidthEx(void* hDC)` 與 `GetItemWidth()`：回傳 **96 DPI（100% 縮放）基準下** 的邏輯寬度，主程式會根據系統 DPI 自動等比例放大；內部繪圖座標計算須正確處理當前 `HDC` 的實際渲染矩形 `(x, y, w, h)`。
   - `OnMouseEvent(...)`：**不需要任何滑鼠互動功能**，不覆寫此函數或直接回傳 `0`，讓 TrafficMonitor 主程式完整保留預設右鍵選單與視窗拖曳功能。

---

## 3. 核心功能模組規格

### 模組 A：Windows 媒體資訊擷取（GSMTC）
使用 C++/WinRT 呼叫 `winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager`，以**事件驅動（Event-Driven）**方式監聽 `CurrentSessionChanged`、`MediaPropertiesChanged` 與 `PlaybackInfoChanged`，將最新狀態快取於執行緒安全結構中。

**必須完整提取以下所有可用媒體資訊欄位：**
| Schema 佔位符 | 對應資料來源 | 說明 |
| :--- | :--- | :--- |
| `{title}` | `Title` | 曲目標題 |
| `{artist}` | `Artist` | 演出者 / 歌手名稱 |
| `{album}` | `AlbumTitle` | 專輯名稱 |
| `{album_artist}` | `AlbumArtist` | 專輯演出者 |
| `{subtitle}` | `Subtitle` | 副標題 |
| `{track}` | `TrackNumber` | 曲目編號（無資料時為空） |
| `{total_tracks}` | `AlbumTrackCount` | 專輯總曲目數（無資料時為空） |
| `{genres}` | `Genres` | 音樂風格列表（多項以 `, ` 串接） |
| `{app}` | `SourceAppUserModelId` | 播放來源應用程式名稱（需將 AUMID 轉換為可讀名稱，如 `Spotify`、`Chrome`、`Edge`、`Apple Music` 等） |
| `{status}` | `PlaybackStatus` | 播放狀態文字（`Playing`、`Paused`、`Stopped`） |

**Schema 自訂格式化引擎：**
- 支援使用者輸入任意組合模板，例如：`{title} - {artist}`、`[{app}] {artist} - {title} ({album})`。
- **智慧空值清理**：當模板中的某個佔位符為空字串時，自動修剪相鄰的多餘分隔符（如 ` - `、`()`、`[]`），避免出現 `" - 未知歌曲"` 或 `"()"` 等殘缺字樣。
- **文字捲動（跑馬燈）**：當格式化後的文字寬度超過設定的最大文字顯示寬度時，支援平滑水平循環捲動（可設定捲動速度與停頓時間）。

**專輯封面（Thumbnail）處理：**
- 非同步讀取 `Thumbnail` (`IRandomAccessStreamReference`)，透過 Windows Imaging Component (`WIC`) 解碼為 `Gdiplus::Bitmap` 並快取於記憶體中（僅在曲目變更時重新解碼）。
- 封面顯示為正方形（邊長自動適配顯示區域高度，並保留上下安全邊距），支援圓角裁切與預設音樂圖示佔位（當來源未提供封面時）。

**播放狀態圖示：**
- 使用 GDI+ 抗鋸齒向量繪製播放狀態圖示：**播放中（實心三角形 `▶`）**、**暫停中（雙豎線 `⏸`）**、**已停止（實心方塊 `■`）**。
- 圖示可透過設定開關獨立控制是否顯示。

---

### 模組 B：系統音訊即時擷取與頻譜分析（WASAPI Loopback）
- **獨立背景音訊執行緒**：
  - 使用 WASAPI Loopback 模式（`AUDCLNT_STREAMFLAGS_LOOPBACK`）擷取系統預設音訊輸出裝置的 PCM 浮點資料。
  - 實作 `IMMNotificationClient` 監聽 `OnDefaultDeviceChanged`，確保使用者切換耳機、喇叭或藍牙音訊裝置時自動無縫重連，絕不崩潰或卡死。
- **DSP 頻譜運算管線**：
  1. 內嵌輕量級單標頭檔 FFT（如 KissFFT），對擷取的音訊幀套用 Hanning 窗函數後進行 FFT 轉換。
  2. 將頻率區間（約 30 Hz – 16 kHz）依 **對數刻度（Logarithmic Scale）** 映射為 $N$ 個頻段（$N$ 由使用者設定，支援 4 至 64 條）。
  3. 套用靈敏度增益（Gain）與非對稱時間平滑濾波（快速上升 Attack、平滑衰減 Decay），使頻譜跳動自然不閃爍。
  4. 使用無鎖雙緩衝區或 `std::mutex` 將計算結果安全傳遞至繪圖執行緒。

---

### 模組 C：自繪渲染管線與高幀率更新（GDI+）
- **雙緩衝抗鋸齒繪圖**：
  - 在 `DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)` 中建立記憶體相容 `HDC` / `Gdiplus::Graphics`（開啟 `SmoothingModeAntiAlias` 與 `TextRenderingHintClearTypeGridFit`），繪製完成後一次性 `BitBlt` 至目標 `hDC`，徹底消除畫面閃爍。
- **顏色規範（關鍵要求）**：
  - **文字顏色**：**必須直接繼承 TrafficMonitor 主程式的文字顏色設定**。在 `DrawItem` 中透過 `GetTextColor((HDC)hDC)` 取得主程式已綁定在 `hDC` 上的文字顏色，並使用 `hDC` 當前選入的字型（或依高度等比例微調字號），切勿硬編碼黑白文字顏色。
  - **狀態圖示顏色**：預設跟隨上述繼承的文字顏色，亦可選擇跟隨頻譜主色。
  - **音訊頻譜顏色**：完全由使用者在設定視窗自定，支援：
    1. **單色模式**（自選 RGB 顏色）
    2. **雙色垂直漸層模式**（底部顏色漸變至頂部峰值顏色）
    3. **跟隨系統／文字顏色模式**
- **版面配置順序（由左至右，各區塊可獨立開關與調整間距）**：
  `[ 專輯封面 ]` → `[ 播放狀態圖示 ]` → `[ Schema 媒體資訊文字 ]` → `[ 音訊頻譜視覺化 ]`
- **流暢動畫重繪機制**：
  - 由於 TrafficMonitor 預設每秒僅觸發一次 `DataRequired()`，插件需透過 `WindowFromDC((HDC)hDC)` 記錄宿主視窗（區分主視窗與工作列視窗），並由獨立計時器執行緒在音訊活躍時以 **30–60 FPS** 頻率呼叫 `InvalidateRect` 觸發局部重繪。
- **靜音 / 無音樂時的處理模式（使用者可於設定視窗選擇）**：
  1. **顯示基準底線**：頻譜歸零並維持 1–2px 高的靜止基準橫線，媒體資訊維持顯示（若有暫停媒體）或顯示預設提示文字。
  2. **隱藏頻譜區塊**：無音訊輸出時自動隱藏頻譜並動態收合項目寬度，僅顯示封面、狀態圖示與媒體資訊。
  3. **僅顯示媒體資訊**：完全停用頻譜繪製，作為純媒體資訊元件運行。
  4. **完全隱藏項目**：無音樂播放（或靜音）時，將回報寬度設為 `0` 且不繪製任何內容。

---

## 4. 獨立設定視窗規格（Win32 Native Dialog）
實作 `ITMPlugin::ShowOptionsDialog(void* hParent)`，使用純 Win32 API 對話框（不依賴 MFC 或大型第三方 UI 庫）提供直覺的分組設定介面，包含「確定」、「取消」、「套用」按鈕：

1. **媒體資訊與 Schema 設定區**：
   - 啟用／停用媒體資訊文字顯示。
   - **Schema 模板編輯框**（附帶可用佔位符提示按鈕或說明標籤，方便一鍵插入 `{title}`、`{artist}`、`{album}` 等標籤）。
   - 文字最大顯示寬度（px）與過長跑馬燈捲動速度設定。
   - 顯示／隱藏 **專輯封面圖片** 開關與封面圓角半徑設定。
   - 顯示／隱藏 **播放／暫停狀態圖示** 開關。
2. **音訊頻譜外觀設定區**：
   - 啟用／停用音訊頻譜顯示。
   - **頻譜長條參數**：長條數量（4–64）、單條寬度（px）、長條間距（px）、長條圓角半徑（px）、頻譜總寬度上限。
   - **動態靈敏度參數**：增益倍率（Sensitivity / Gain）、上升平滑度、下降衰減速度、是否顯示頂部峰值點（Peak Hold）。
   - **頻譜配色設定**：色彩模式下拉選單（自定單色 / 雙色垂直漸層 / 跟隨文字顏色）與 Windows 原生色彩選擇器（`ChooseColor`）按鈕。
3. **靜音與無音樂行為設定區**：
   - 下拉選單選擇處理方式（顯示基準底線 / 隱藏頻譜區塊 / 僅顯示媒體資訊 / 完全隱藏項目）。
   - 靜音判定閾值與無聲延遲時間（例如靜音持續 2 秒後觸發收合，避免歌曲換首間隔閃爍）。
4. **設定檔持久化**：
   - 將所有設定儲存為 `AudioVisualizer.ini`（或 JSON），放置於插件 DLL 所在目錄下；啟動時自動載入，無設定檔時自動生成合理預設值。

---

## 5. 交付物與驗證標準
請提供完整、可直接編譯的專案檔案與原始碼，包含：
1. **完整專案目錄結構**（含 `CMakeLists.txt` 或 `.vcxproj` 專案檔、`.rc` 資源檔與 `.def` 模組定義檔）。
2. **完整的 C++ 標頭檔與實作檔**（嚴禁使用 `// TODO: 在此實作` 省略核心邏輯，所有 GSMTC、WASAPI、FFT、GDI+ 雙緩衝繪圖與 Win32 設定對話框皆須完整實作）。
3. **建置與安裝說明**：說明編譯指令、產出 DLL 路徑，以及如何放入 TrafficMonitor `plugins/` 資料夾啟用。
4. **品質與穩定性檢查**：
   - 確保 COM 與 WinRT 執行緒模型初始化正確（`RoInitialize` / `CoInitializeEx`），不與 TrafficMonitor 主執行緒衝突。
   - 確保無 GDI/GDI+ 物件洩漏（所有 `HBITMAP`、`HPEN`、`HBRUSH`、`HDC` 正確釋放）。
   - 確保在無任何播放軟體開啟、無音訊輸出裝置、或頻繁切換歌曲與音訊輸出裝置時不會發生崩潰或死鎖。