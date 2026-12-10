# TrafficMonitor Audio Visualizer 插件開發規格說明書（v3）

> **v3 修訂摘要**（相對於 v2，原版保留於 `TrafficMonitor Audio Visualizer 插件開發規格.v2.md`）
>
> v3 依據第 11 節步驟 1 的宿主行為原型實測結果改寫，證據與記錄檔摘錄見 `docs/host-behavior.md`（以下簡稱 **HB**）。
> - **最低宿主改為 TrafficMonitor 1.86**（最新正式版，插件 API 7、`ITrafficMonitor` API 0）。API 8 的功能（`IsDoubleLineExclusive`、`GetMainWindowHwnd` 等）只在執行期偵測到時才使用；**在 1.86 上直接呼叫 `GetMainWindowHwnd` 會當機**。
> - **切片組（`MediaPanelTop` / `MediaPanelBottom`）同時用於主視窗與工作列**：實測工作列會把相鄰的兩個項目排成上下一欄，切片可以在 1.86 上拼成雙行，位置不受限制。這成為工作列雙行的主要做法，雙行獨佔改為 API 8 宿主才有的選項。
> - **統一的繪圖方式**：「複製宿主背景 → 以預乘 alpha 合成 → 一次寫回」。已在工作列 GDI、工作列 D2D、主視窗 BMP 皮膚、主視窗 PNG 皮膚四種繪圖目標上驗證。**刪除 `DrawItemEx` 備用路徑**（master 宿主會在 `DrawItem` 之後「再」呼叫它）。
> - **執行緒模型修正**：1.86 的 `DataRequired` 在宿主的監控背景執行緒呼叫，不是 UI 執行緒。
> - **切片配對修正**：不能用 hDC 判斷同一次重繪（工作列每幀都換新的 DC），要排除「更換皮膚」對話框的預覽繪製，同一幀使用同一個動畫時間。
> - 重繪頻率、文字顏色格式、`dark_mode` 語意、寬度重讀時機、DPI、設定目錄、皮膚 `plugin_map` 順序等，都改成實測確認的行為。
> - 第 8 節從「需實測項目」改成「已驗證的宿主行為」與少數尚未實測的項目。

---

## 1. 專案概述與環境

開發一款 Windows 原生 C++ 插件（`.dll`），供 **TrafficMonitor** 載入，整合：

- **Windows 系統媒體控制資訊（GSMTC）**：曲目、演出者、封面、播放狀態。
- **系統音訊即時頻譜（WASAPI Loopback + FFT）**。

並以自繪方式顯示於 TrafficMonitor 主視窗與工作列視窗。

### 1.1 開發環境
- **編譯**：Visual Studio 2022 以上的 MSVC（v143 或更新；已驗證 VS Build Tools 2026、MSVC 14.51 + 內建 CMake / Ninja）、CMake ≥ 3.20、C++20。
- **Windows SDK** ≥ 10.0.19041，需含 C++/WinRT 標頭 `winrt/Windows.Media.Control.h`（已驗證 10.0.26100）。
- **官方介面**：`include/PluginInterface.h` 取自 `zhongyang219/TrafficMonitor` master（API 8），**原封不動，不可修改**。它與 1.86 宿主相容：新函式都在 vtable 尾端，宿主呼叫前會檢查插件的 `GetAPIVersion()`（HB §0）。
- **宿主原始碼**只作參考，不放進本專案。

### 1.2 建置產物
- 單一原生 DLL，C++ Runtime 靜態連結（`/MT`），不依賴任何非系統 DLL。
- 平台：`x64`（必要）、`x86`（選配）。
- 最低系統：Windows 10 1809（GSMTC 需求）。
- **目標宿主：TrafficMonitor 1.86 以上**（含 Lite 版）。API 8 宿主上額外啟用第 2.4 節列出的功能。

---

## 2. TrafficMonitor 插件介面規範

### 2.1 進入點與生命週期
```cpp
extern "C" ITMPlugin* TMPluginGetInstance();   // 以 .def 匯出
```
- 回傳全域靜態單例，宿主不會釋放。
- **初始化時機**：背景執行緒、GDI+、COM/WinRT 都在 `OnInitialize(ITrafficMonitor*)` 中（或第一次需要時）延遲啟動。**絕不可在 `DllMain` 中啟動執行緒、呼叫 `GdiplusStartup` 或初始化 COM。**
- **呼叫順序（實測）**：`OnExtenedInfo(EI_CONFIG_DIR)` → `OnInitialize` → 其餘 `OnExtenedInfo` → 開始繪製。
- **卸載與結束**：介面沒有「卸載」回呼。單例的解構函式在 `DLL_PROCESS_DETACH`（持有 loader lock）時執行，**解構函式中禁止 `join` 背景執行緒、等待 WinRT 非同步操作或呼叫 `GdiplusShutdown`**，否則會死結。做法：解構時只設定停止旗標並放手，行程結束時由系統回收。背景執行緒每次存取共享資源前都要檢查停止旗標。

### 2.2 `ITMPlugin` 實作
| 函數 | 呼叫執行緒（1.86；`DataRequired` 與 `DrawItem` / `OnExtenedInfo` / `OnInitialize` 已實測，其餘依原始碼） | 規範 |
| :--- | :--- | :--- |
| `GetAPIVersion()` | — | 不覆寫（回傳 8）。 |
| `OnInitialize(ITrafficMonitor* pApp)` | UI | 保存 `pApp` 與 `pApp->GetAPIVersion()`（下稱 **宿主介面版本**）。取得 `GetPluginConfigDir()`、`GetLanguageId()`，啟動背景執行緒。**不要在這裡快取 DPI**（此時固定回傳 96，數秒後才變成實際值）。 |
| `GetItem(int index)` | UI | `0 <= index < 6` 回傳對應 Item，否則回傳 `nullptr`。 |
| `DataRequired()` | **宿主的監控背景執行緒**（約每秒一次） | 只做低成本、非阻塞的工作：檢查設定檔是否被外部修改。**不得存取任何只屬於 UI 執行緒的狀態**，不得等待 COM/WinRT，也不得阻塞（會拖慢宿主取得監控資料）。 |
| `GetInfo(index)` | UI | 全部回傳靜態字串，無內容回傳 `L""`，絕不回傳 `nullptr`。 |
| `GetTooltipInfo()` | UI | 在這個函式內 **從最新媒體快照重建** Tooltip 字串（標題、演出者、專輯、來源 App、狀態，多行），存在成員 `std::wstring` 中並回傳它的指標；無媒體時回傳 `L""`。宿主拿到後會立刻複製。**不可在 `DataRequired` 中更新這個字串**（不同執行緒）。 |
| `ShowOptionsDialog(void* hParent)` | UI | 開啟設定視窗（第 5 節）。曾按過「確定」或「套用」→ `OR_OPTION_CHANGED`，否則 → `OR_OPTION_UNCHANGED`。 |
| `OnExtenedInfo(index, data)` | UI | 處理 `EI_DRAW_TASKBAR_WND`、`EI_VALUE_TEXT_COLOR`、`EI_LABEL_TEXT_COLOR`、`EI_CONFIG_DIR`（見 4.5、C.2）。其他 index 忽略。 |
| `GetCommandCount()` 等 | UI | 提供 1 個插件命令「音訊視覺化設定…」（見 5.1）。`IsCommandChecked` 回傳 0，`GetCommandIcon` 回傳 `nullptr` 或內嵌圖示。 |
| `GetPluginIcon()` | UI | 回傳內嵌於資源的 `HICON`。 |
| `OnMonitorInfo()` | — | 不覆寫。 |

### 2.3 `IPluginItem` 實作（6 個 Item）
所有 Item 共用以下規範：
- `GetItemName()` 回傳在地化名稱；`GetItemId()` 回傳**固定不變的純英數 ID**（皮膚的 `plugin_map` 會引用，發布後不可更改）。
- `IsCustomDraw()` 回傳 `true`；`GetItemLableText` / `GetItemValueText` / `GetItemValueSampleText` 回傳 `L""`。
- **寬度**：
  - 工作列每秒重新讀取一次寬度（HB #5），變更最多 1 秒就會生效，不需要重新啟動。
  - `GetItemWidthEx(hDC)`：回傳以 `pApp->GetDPI(DPI_TASKBAR)` 換算的實際像素寬度。宿主優先使用它；若回傳 0 才改用 `GetItemWidth()` 並以 **主視窗 DPI** 縮放，兩個螢幕 DPI 不同時會算錯（HB「其他行為」）。
  - `GetItemWidth()`：回傳 96 DPI 基準的邏輯寬度，作為後備。
  - **主視窗完全不讀取寬度**，寬度由皮膚 `width` 決定（HB #11）。
  - **回報寬度必須穩定**：只由設定決定（例如文字區固定為「文字最大寬度」），不隨曲名長短變化。
- **實際繪圖一律以 `DrawItem` 收到的 `w, h` 為準**；`w` 比預期大時，多出的空間分給文字區與頻譜區。
- `IsDoubleLineExclusive()`：只有 `MediaPanel`、`MediaInfo`、`MediaCover`、`AudioSpectrum` 依設定回傳 0 或 1；切片固定回傳 0。只有 API 8 宿主會讀取（每秒一次）。
- `DrawItemEx()`：**不覆寫**。master 宿主會在 `DrawItem` 之後「再」呼叫它，而且不看回傳值；預設實作什麼都不畫，正好符合需求（HB「其他行為」）。
- `IsDrawResourceUsageGraph()` 回傳 0；`OnKeboardEvent()` 不覆寫。
- `OnMouseEvent()`：只在「雙擊開啟設定」開啟、且事件為 `MT_DBCLICKED` 時開啟設定（父視窗為參數 `hWnd`）並回傳 `1`，宿主就不會執行自己的雙擊動作；其他事件一律回傳 `0`，保留宿主的右鍵選單、拖曳與滾輪行為。

| Item ID | 名稱 | 內容 | 寬度 |
| :--- | :--- | :--- | :--- |
| `MediaPanel` | 媒體面板（組合） | 封面 + 狀態圖示 + 文字 + 頻譜，版面可自訂（4.4） | 已啟用元素的設定寬度加總（封面依高度計算） |
| `MediaInfo` | 媒體資訊 | 狀態圖示 + 文字（支援雙行） | 文字最大寬度 + 圖示 |
| `MediaCover` | 專輯封面 | 只有封面（正方形，邊長 = 項目高度 − 安全邊距） | 依高度計算 |
| `AudioSpectrum` | 音訊頻譜 | 只有頻譜 | 長條數 × (寬 + 間距) |
| `MediaPanelTop` | 雙行面板・上片 | 「雙行版面」的上半部（4.6）；**主視窗與工作列的雙行顯示都用這組** | 左右跨兩行的元素（兩行高）+ 兩行中較寬的一行（4.4） |
| `MediaPanelBottom` | 雙行面板・下片 | 「雙行版面」的下半部（4.6） | 與上片相同 |

使用者可以只用 `MediaPanel`（一體式），也可以用 `MediaInfo` / `MediaCover` / `AudioSpectrum` 自由排列。要顯示雙行面板時，使用切片組（4.1.1）。

### 2.4 宿主版本偵測與相容
| 偵測條件 | 意義 | 啟用的功能 |
| :--- | :--- | :--- |
| `pApp->GetAPIVersion() >= 1` | 宿主為 master（插件 API 8）以上 | 使用 `GetMainWindowHwnd()` / `GetTaskbarWindowHwnd()`；設定視窗中的「工作列雙行獨佔」可用 |
| `pApp->GetAPIVersion() == 0` | 宿主為 1.86 | **不可呼叫** `GetMainWindowHwnd` / `GetTaskbarWindowHwnd`（vtable 中不存在，呼叫會當機）；改用 2.5 的標題搜尋；設定視窗中的「工作列雙行獨佔」顯示為停用並附說明 |

`ITrafficMonitor` 在 API 0 中已有、可以直接呼叫的函式：`GetAPIVersion`、`GetVersion`、`GetMonitorValue`、`GetMonitorValueString`、`ShowNotifyMessage`、`GetLanguageId`、`GetPluginConfigDir`、`GetDPI`、`GetThemeColor`、`GetStringRes`。

### 2.5 取得宿主視窗控制代碼（重繪用）
1. 宿主介面版本 ≥ 1：`GetMainWindowHwnd()` / `GetTaskbarWindowHwnd()`（工作列未顯示時為 `nullptr`）。
2. 否則依視窗標題搜尋 **本行程** 的視窗：主視窗標題 `TrafficMonitor`，工作列視窗標題 `TrafficMonitorTaskbarWindow`。要同時檢查頂層視窗與 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd` 的子孫：Win11 上工作列視窗是由主視窗擁有的頂層視窗，舊版可能是 `Shell_TrayWnd` 的子視窗（HB §0）。
3. 結果快取；使用前以 `IsWindow` 驗證，失效時重新搜尋（最多每秒一次）。搜尋只用 Win32 列舉 API，可在任何執行緒進行。
4. **不使用 `WindowFromDC`**：工作列 D2D 模式下 hDC 是沒有視窗的記憶體 DC。

---

## 3. 核心功能模組

### 模組 A：媒體資訊（GSMTC）

#### A.1 執行緒模型
- 專用背景執行緒，執行 `winrt::init_apartment(winrt::apartment_type::multi_threaded)`。**不可在宿主 UI 執行緒或監控執行緒上初始化或呼叫任何 WinRT API**（宿主 UI 為 MFC/STA，在 STA 上 `.get()` 會拋出例外）。
- 在該執行緒上 `RequestAsync()` 取得 `GlobalSystemMediaTransportControlsSessionManager`，訂閱 `CurrentSessionChanged`、`SessionsChanged`，並對目前工作階段訂閱 `MediaPropertiesChanged`、`PlaybackInfoChanged`、`TimelinePropertiesChanged`（可選）。
- **`PlaybackInfoChanged` 不可靠**（HB §0.7：事件到時狀態可能還沒更新，之後不再送事件）：有工作階段時每 500 ms 重讀一次播放狀態作為退路，狀態沒變不更新快照。
- 切換工作階段時**先解除舊工作階段的事件訂閱**（保存 `event_token`），再訂閱新的。
- 所有 WinRT 呼叫包在 `try/catch (winrt::hresult_error const&)` 中；失敗時清空快取並在 5 秒後重試，不得拋出到執行緒外。
- 結果寫入受 `std::mutex` 保護的 `MediaSnapshot`（含遞增的 `version` 欄位），繪圖端與 `GetTooltipInfo` 只複製快照。

#### A.2 欄位
| 佔位符 | 來源 | 說明 |
| :--- | :--- | :--- |
| `{title}` | `Title` | 曲目標題 |
| `{artist}` | `Artist` | 演出者 |
| `{album}` | `AlbumTitle` | 專輯 |
| `{album_artist}` | `AlbumArtist` | 專輯演出者 |
| `{subtitle}` | `Subtitle` | 副標題 |
| `{track}` | `TrackNumber` | 0 視為空 |
| `{total_tracks}` | `AlbumTrackCount` | 0 視為空 |
| `{genres}` | `Genres` | 以 `, ` 串接 |
| `{app}` | `SourceAppUserModelId` | 轉為可讀名稱（A.3） |
| `{status}` | `PlaybackStatus` | `Playing` / `Paused` / `Stopped`（依介面語言可在地化） |

#### A.3 來源 App 名稱解析（`{app}`）
AUMID 沒有統一格式（例如 `Spotify.exe`、`Chrome`、`MSEdge`、Firefox 的雜湊值、UWP 的 `PackageFamilyName!App`），依序嘗試：
1. **內建對照表**（不分大小寫、可做子字串比對）：Spotify、Chrome、Edge、Firefox、Apple Music、iTunes、foobar2000、AIMP、MusicBee、VLC、PotPlayer、網易雲音樂、QQ 音樂、KKBOX、YouTube Music（PWA）等。
2. **UWP / 封裝應用**：`AppInfo::GetFromAppUserModelId()`（Windows 10 2004+，以 `ApiInformation` 檢查是否可用）取 `DisplayInfo().DisplayName()`。查不到時改用「開始」功能表登記的名稱：`SHCreateItemFromParsingName("shell:AppsFolder\<AUMID>")` 的 `SIGDN_NORMALDISPLAY`（自訂 AUMID 的桌面 App，例如實測的 `Metrolist.Desktop` → `Metrolist`）。
3. **Win32 執行檔名**：AUMID 以 `.exe` 結尾時，去掉副檔名並將首字母大寫。
4. 都失敗時顯示原始 AUMID。
- 對照表可由使用者在 ini 的 `[AppNames]` 區段擴充（`AUMID子字串=顯示名稱`）。
- 解析結果依 AUMID 快取，不重複查詢。

#### A.4 Schema 模板引擎
| 語法 | 意義 |
| :--- | :--- |
| `{field}` | 插入欄位值 |
| `[ ... ]` | **可選區段**：區段內（不含巢狀子區段）任何一個佔位符為空，整段移除；區段可巢狀 |
| `\[` `\]` `\{` `\}` `\\` | 跳脫字元，輸出字面符號 |

| 模板 | 有專輯時 | 無演出者、無專輯時 |
| :--- | :--- | :--- |
| `{title}[ - {artist}]` | `Song - Singer` | `Song` |
| `[\[{app}\] ][{artist} - ]{title}[ ({album})]` | `[Spotify] Singer - Song (Album)` | `[Spotify] Song` |
| `{title}[ #{track}[/{total_tracks}]]` | `Song #3/12` | `Song`（無 track）或 `Song #3`（無 total） |

- 共有 **3 組模板**：「單行模板」「雙行第一行模板」「雙行第二行模板」。預設值見第 10 節。
- 輸出結果只做前後空白修剪，不做其他猜測式清理。
- 容錯：不認得的佔位符（例如打錯字的 `{titel}`）原樣輸出且不算空值；沒有對應 `}` 的 `{`、多出來的 `]`、其他字元前的 `\` 都當作一般字元；沒有對應 `]` 的 `[` 視為延伸到結尾的區段。
- 結果為空時顯示「無媒體時的提示文字」設定值（可為空）。
- 模板解析結果快取，只在模板或快照 `version` 變更時重算。
- 引擎為純函式，附單元測試。

#### A.5 文字跑馬燈
- 文字寬度超過該行可用寬度時啟用。
- 參數：速度（px/秒，以 96 DPI 為基準並依 DPI 縮放）、起點停頓時間（秒）、循環間距（px）。
- 以**經過時間**計算偏移（與幀率無關），時間取 **該幀開始的時間**（C.1）；內容變更時重置到起點。
- 每個繪圖情境（4.5）有各自獨立的捲動狀態。
- 繪製時以裁切區域限制在文字範圍內，兩端可選擇淡出遮罩。

#### A.6 專輯封面
- 在 GSMTC 執行緒上：`Thumbnail().OpenReadAsync()` → `CreateStreamOverRandomAccessStream` 取得 `IStream` → WIC 解碼 → 轉換為 `32bppPBGRA` → **複製像素**建立點陣圖（不保留對串流的參照）。
- 快取鍵：`AUMID + Title + Artist + Album`。鍵改變時一定重新解碼；鍵相同時，收到 `MediaPropertiesChanged` 也重新解碼一次（許多 App 的封面比標題晚送達），像素相同就沿用舊的點陣圖（快照 `version` 不變），取不到封面時保留舊的。
- 解碼後預先縮放到最近一次繪製尺寸並快取縮放結果，避免每幀高品質縮放。
- 解碼失敗、無封面或尺寸為 0 時，使用內建向量音符圖示（以文字顏色繪製）。
- 支援圓角半徑設定（0 = 直角）。

#### A.7 播放狀態圖示
- 抗鋸齒向量繪製：播放中 ▶ 實心三角形、暫停 ⏸ 雙豎線、停止 ■ 實心方塊。
- 尺寸依項目高度比例計算；顏色可選「跟隨文字顏色」或「跟隨頻譜主色」。

---

### 模組 B：音訊擷取與頻譜分析（WASAPI Loopback）

#### B.1 擷取執行緒
- 專用執行緒，`CoInitializeEx(nullptr, COINIT_MULTITHREADED)`。
- 預設輸出裝置（`eRender, eConsole`）以 `AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK` 開啟，使用 `GetMixFormat()` 的格式（通常為 32-bit float；若為 PCM 整數須轉換）。
- **系統無聲時 Loopback 不會送出任何封包，事件也不會觸發**：`WaitForSingleObject` 必須設定逾時（50 ms），逾時就送入一幀靜音，確保頻譜衰減與靜音判定正常運作。
- 處理 `AUDCLNT_BUFFERFLAGS_SILENT`（視為全零）與 `AUDCLNT_E_DEVICE_INVALIDATED`（觸發重連）。

#### B.2 裝置切換
- 實作 `IMMNotificationClient::OnDefaultDeviceChanged`（只處理 `eRender` + `eConsole`）。**回呼中只設定旗標並 `SetEvent`**，不得在回呼中釋放或建立音訊用戶端。
- 擷取執行緒偵測到旗標後：停止 → 釋放 → 重新取得預設裝置 → 重新初始化。
- 找不到任何輸出裝置時進入等待狀態（每 2 秒重試），頻譜視為靜音，不崩潰。

#### B.3 DSP 管線
1. 多聲道降混為單聲道，寫入環形緩衝。
2. 每次分析取最新 **N = 4096** 點（48 kHz 下頻率解析度約 11.7 Hz），套用 Hann 窗。分析在音訊執行緒上以固定節奏進行（每累積約 10 ms 新資料，或等待逾時時各一次），**與繪圖幀率解耦**。
3. 實數 FFT：KissFFT（`kiss_fft.c/.h` + `kiss_fftr.c/.h`，BSD-3-Clause，授權檔一併附上）。
4. 對數頻段映射：在 30 Hz–16 kHz 之間依對數刻度切出 `bands` 個頻段（4–64）。一個頻段內有多個 bin 時取最大值（或 RMS，可設定）；**頻段內沒有任何 bin 時，以頻段中心頻率在相鄰 bin 間插值**。
5. 轉換為 dB，將 `[底噪 dB, 0 dB]`（底噪預設 −70 dB）線性映射到 0–1，乘上增益並截斷到 [0, 1]。
6. 時間平滑以經過時間計算係數（與幀率無關）：上升 `attack`（毫秒）、下降 `decay`（毫秒）。
7. 峰值點（可開關）：保持時間（毫秒）後以固定速度下落。
8. 同時計算整體 RMS（dBFS），用於靜音判定。
9. 結果以 `std::mutex` 保護的雙緩衝交給繪圖端；繪圖端只複製陣列，持鎖時間不超過微秒等級。

---

### 模組 C：渲染與重繪

#### C.1 繪圖路徑（唯一路徑：`DrawItem`）
宿主交給 `DrawItem` 的 hDC 有四種（HB §2、§0.2–§0.5，全部已實測）：

| 繪圖目標 | hDC | 背景像素的 alpha | 宿主如何使用 alpha |
| :--- | :--- | :--- | :--- |
| 工作列 GDI 模式 | 整個視窗大小的記憶體 DC，32 bpp DDB，**每幀都是新的 DC** | 0 | 忽略；透明工作列靠 color key `RGB(1,0,0)` |
| 工作列 D2D 模式（背景透明 + 渲染設定選 Direct2D） | GDI 互通層：32 bpp **DIB section**，預先填成 `0x01000000` | **1** | 著色器：alpha = 1/255 → 透明；alpha = 0 → 不透明；其他 → 當作預乘 alpha |
| 主視窗 BMP 皮膚 | 雙緩衝記憶體 DC，32 bpp DDB | 0 | 忽略 |
| 主視窗 PNG 皮膚 | 記憶體 DC，32 bpp DDB，已畫好 PNG 背景 | 皮膚的實際 alpha | `UpdateLayeredWindow(ULW_ALPHA)` |

**統一的繪圖步驟：**
1. 以繪圖情境（4.5）與 `w × h` 為鍵，快取一個 32-bit top-down DIB section 與記憶體 DC；尺寸改變時才重建。所有 GDI 物件以 RAII 包裝。
2. `BitBlt` 把目標 hDC 上 `(x, y, w, h)` 的內容複製進 DIB（保留宿主已畫好的背景與它的 alpha）。
3. 以 `Gdiplus::Bitmap(w, h, stride, PixelFormat32bppPARGB, bits)` 包住同一塊記憶體，用 GDI+ 以 **預乘 alpha** 合成所有內容：`SmoothingModeAntiAlias`，文字一律 `TextRenderingHintAntiAliasGridFit`（不使用 ClearType，因為目標可能帶 alpha）。
4. 刪除 `Graphics` / `Bitmap` 物件後 `GdiFlush()`，再一次 `BitBlt` 寫回目標 hDC。

規則：
- **永遠不要把應該透明的像素寫成 alpha = 0**（例如先清成 0 再畫）：D2D 模式的著色器會把 alpha = 0 當成不透明，變成黑塊。只在複製來的背景上疊加。
- 不使用 `Graphics(hDC)` 直接畫在目標上（無法控制 alpha）。
- 不覆寫 `DrawItemEx`（2.3）。
- 每幀的動畫時間（頻譜插值、跑馬燈、峰值下落）取 **該繪圖情境這一幀開始的時間**，讓同一幀的所有項目一致（切片上下才不會錯開）。

#### C.2 文字顏色與字型（依序採用）
1. 使用者在設定中指定的「自訂文字顏色」（預設關閉）。
2. 宿主透過 `OnExtenedInfo(EI_VALUE_TEXT_COLOR, data)` 提供的顏色，依繪圖情境分別記錄。格式為 **十進位 `COLORREF` 字串**（`0x00BBGGRR`，白色是 `"16777215"`），以 `wcstoul(data, nullptr, 10)` 解析。
   - 主視窗只送 `EI_VALUE_TEXT_COLOR`。
   - 工作列兩種都送；但沒有勾選「每個項目分別指定顏色」時，宿主送出的 VALUE 其實是 label 的顏色（宿主的 bug）。仍採用 VALUE。
3. `GetTextColor(hDC)`：兩個視窗都會在呼叫 `DrawItem` 前設定 DC 的文字顏色。
4. 退路：依 `dark_mode` 使用白色或黑色。**`dark_mode` 在兩個視窗的語意不同**（工作列是「背景亮度 < 128」，主視窗是「文字顏色 (R+G+B)/2 ≥ 128」），只能當作最後退路。

字型：使用 `hDC` 目前選入的字型（`GetCurrentObject(hDC, OBJ_FONT)`，以 `Gdiplus::Font(hDC, hFont)` 建立）；雙行版面時依行高等比例縮小字號（下限 7pt）。

#### C.3 頻譜顏色
1. 單色（自選 RGB）。
2. 雙色垂直漸層（底部色 → 頂部色），漸層筆刷依項目高度快取。
3. 跟隨文字顏色。

長條支援圓角半徑；峰值點使用頂部色或獨立色。

#### C.4 高幀率重繪
- **宿主本身的重繪頻率**（HB §0.3、§0.4）：工作列約每秒 **9.2 次**（宿主 100 ms 計時器）；主視窗約每秒 **1 次**（監控計時器）。每次重繪都會重畫整個視窗的所有項目。
- **插件的 `InvalidateRect` 會疊加在宿主的重繪上，不會合併**。實測（工作列，兩個切片）：

  | 插件目標 FPS | 工作列實際繪製／秒 | 主視窗實際繪製／秒 |
  | :--- | :--- | :--- |
  | 0 | 9.2 | ≈ 1 |
  | 10 | ≈ 19 | — |
  | 30 | ≈ 38.6 | ≈ 30.6 |
  | 60 | ≈ 67 | — |

- 重繪排程執行緒以設定的幀率（15 / 30 / 60 FPS，預設 30）對每個視窗呼叫 `InvalidateRect(hwnd, &rect, FALSE)`。`rect` 是本插件在該視窗中所有項目矩形的聯集（`DrawItem` 的 `x, y` 就是視窗用戶區座標，HB #1）。
  - 工作列：目標 FPS ≤ 10 時不補發（宿主的重繪已足夠）。
  - 主視窗：一律依目標 FPS 補發。
- **只在需要動畫時才觸發**：頻譜非靜止，或跑馬燈正在捲動，或峰值點正在下落。完全靜止時停止計時，回到宿主自身的更新頻率。
- **喚醒**：重繪執行緒停止後，由音訊執行緒（偵測到非靜音）或媒體執行緒（快照 `version` 變更）透過事件物件喚醒。
- 計時使用 `CreateWaitableTimerExW(..., CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, ...)`（已驗證可穩定達到 60 FPS），不支援時退回一般可等待計時器；不使用 `timeBeginPeriod`。
- 視窗控制代碼依 2.5 取得。`InvalidateRect` 可以從重繪執行緒呼叫。
- 30 / 60 FPS 下目視 CPU 使用量沒有明顯問題（未量化）；60 FPS 在設定中仍標示為「較耗電」。

#### C.5 靜音 / 閒置處理
- **閒置判定**（可選）：音訊 RMS 低於門檻（預設 −60 dBFS）／沒有播放中的媒體工作階段／兩者同時成立；持續超過延遲時間（預設 2 秒）才進入閒置，恢復時立即退出。
- **閒置時的行為**（可選）：
  1. **顯示基準底線**：頻譜歸零並畫 1–2 px 基準線；媒體資訊照常顯示，或顯示提示文字。
  2. **收合頻譜**：不畫頻譜，工作列回報寬度扣除頻譜區塊（每秒重讀寬度，最多 1 秒生效）。
  3. **完全隱藏**：工作列回報寬度 0 且不繪製。注意：寬度 0 的項目仍然佔用一個項目間距，非水平排列時也仍然和另一個項目配成一欄（HB #5）。
- 主視窗的寬度由皮膚決定，「收合」與「完全隱藏」在主視窗只會不繪製，不會改變佔位寬度。
- 「僅顯示媒體資訊」不是閒置行為，而是頻譜分頁中的「啟用頻譜」開關。

---

## 4. 版面配置

### 4.1 宿主限制（不可改變）
- **插件只能決定寬度，高度由宿主決定**，而且只能決定工作列的寬度。
- **主視窗**：項目位置與寬度由皮膚 XML 決定（x、y、width），高度是皮膚的 `text_height`，所有項目同高；插件無法自行指定位置。
- **工作列**：
  - 非水平排列時，項目依序 **兩兩排成上下一欄**，同一欄的兩個項目寬度取兩者的最大值。
  - 項目數為奇數時，**最後一個項目跨兩行**（1.86 與 master 都是）。
  - 水平排列時，每個項目都是全高。
  - API 8 宿主上，`IsDoubleLineExclusive()` 回傳 1 的項目會獨佔一欄、跨兩行。

### 4.1.1 雙行顯示策略
| | 工作列 | 主視窗 |
| :--- | :--- | :--- |
| **主要做法** | **切片組**：在「顯示項目」順序中讓 `MediaPanelTop` 落在上行、`MediaPanelBottom` 緊接在後，兩片會被排進同一欄（1.86 實測可用，位置不受限制） | **切片組**：在皮膚中上下對齊擺放兩片 |
| 替代做法 | API 8 宿主：`MediaPanel` 開啟雙行獨佔。1.86：把 `MediaPanel` 排在最後一個且項目數為奇數，或使用水平排列 | — |
| 版面設定來源 | 共用「雙行版面」設定（4.4） | 共用「雙行版面」設定（4.4） |
| 是否需要自訂皮膚 | 否 | 是（`layout_l` 與 `layout_s` 都要擺放兩片） |
| 不符合條件時 | 切片未配對時各自顯示單行內容（4.6.5）；`MediaPanel` 高度不足時退回單行 | 同左 |

### 4.2 每個 Item 的版面設定
| 設定 | 說明 |
| :--- | :--- |
| 工作列雙行獨佔（`MediaPanel`、`MediaInfo`、`MediaCover`、`AudioSpectrum`） | 只在 API 8 宿主上有效（2.4）；1.86 上顯示為停用並附說明。變更最多 1 秒生效，不需要重新啟動 |
| 版面模式（僅 `MediaInfo`、`MediaPanel`） | 自動 / 強制單行 / 強制雙行。**自動**：項目高度 ≥ 2 × 單行文字高度 + 邊距時使用雙行，否則單行 |
| 左右內距、元素間距 | px（96 DPI 基準） |

`MediaCover`、`AudioSpectrum` 沒有雙行版面；跨兩行時只是可用高度變大（封面變大、頻譜變高）。

### 4.3 `MediaInfo` 的雙行版面
- 單行：`[狀態圖示] [單行模板]`
- 雙行：第一行 `[狀態圖示] [雙行第一行模板]`，第二行 `[雙行第二行模板]`（第二行的輸出為空時，第一行垂直置中顯示）。
- 兩行各自獨立跑馬燈。

### 4.4 `MediaPanel` 的版面與共用「雙行版面」
- **單行模式**：元素順序可自訂（設定視窗中以清單 + 上移／下移按鈕調整），可用元素：封面、狀態圖示、文字、頻譜；每個元素可單獨開關。文字與頻譜可以各自覆寫寬度。
- **雙行模式（「雙行版面」設定，`MediaPanel` 與切片組共用）**：一份元素清單，五個元素各出現一次：封面、狀態圖示、雙行第一行模板、雙行第二行模板、頻譜。每個元素有：
  - **位置**：第一行／第二行／左側跨兩行／右側跨兩行／不顯示。
  - **順序**：位置相同的元素依清單順序由左到右排列（例如左側跨兩行放「封面、頻譜」就是封面在最左邊）。
  - **寬度**（只有兩段文字與頻譜）：覆寫全域的「文字最大寬度」「頻譜總寬度上限」，0 表示沿用全域設定。封面與狀態圖示的大小由高度決定。
  - 畫面由左到右是：左側跨兩行的元素、兩行（各自排列）、右側跨兩行的元素。跨兩行的元素以整個畫布高度計算（封面邊長 = 畫布高度 − 安全邊距、頻譜長條為整個高度、圖示 = 畫布高度 × 0.5）；兩行中的元素以行高計算。右側跨兩行的元素靠右對齊。
  - 範例（預設值）：封面左側跨兩行，第一行顯示 `▶ 標題`，第二行顯示頻譜。也可以把頻譜放在右側跨兩行，第二行改放「雙行第二行模板」。
  - 同一行有兩段文字時，剩餘寬度依兩者的設定寬度等比例分配，各自獨立跑馬燈。跑馬燈狀態依模板區分（第一行模板、第二行模板），與所在位置無關。
- 版面不足時的優先順序：先壓縮文字寬度（啟用跑馬燈），再縮減頻譜長條數，最後隱藏封面。雙行模式中，兩行至少要保留不能縮的狀態圖示寬度；不足時跨兩行的元素依同樣的順序讓出空間（文字 → 頻譜 → 封面），兩行內的元素再各自依此順序分配。
- **寬度計算**（2.3）：單行 = 已啟用元素的寬度加總；雙行 = 左側跨兩行的元素 + max(第一行, 第二行) + 右側跨兩行的元素，元素之間加上元素間距、兩端加上內距。只由設定與高度決定，不隨內容變化。
- **設定檔**（`[Layout]` 區段）：
  - `PanelElements=cover,icon,text@200,-spectrum@80`：順序即顯示順序，前置 `-` 表示停用，`@` 後為寬度覆寫（px，0–600，0 或省略 = 預設）。
  - `DoubleElements=cover:left,icon:row1,line1:row1,spectrum:row2,line2:hidden`：`名稱:位置[@寬度]`，名稱為 `cover`／`icon`／`line1`／`line2`／`spectrum`，位置為 `row1`／`row2`／`left`／`right`／`hidden`。
  - 兩者都要求每個元素恰好出現一次；任何一項不合法時整個清單使用預設值。
  - **向下相容**：設定檔沒有合法的 `DoubleElements` 但有舊版的 `DoubleCover`／`DoubleLine1`／`DoubleLine2` 時，依舊設定轉換（封面位置 → 左／右側跨兩行；「狀態圖示 + 第一行模板」→ 圖示與第一行模板放在該行；同一種內容出現在兩行時只保留第一行），外觀與舊版相同。存檔時寫入 `DoubleElements` 並刪除舊鍵。

### 4.5 繪圖情境與狀態分離
同一個 Item 可能畫在不同地方，各自的 DPI、顏色、高度、跑馬燈位置、切片配對、重繪矩形都要分開保存。**繪圖情境**有三種：

| 情境 | 判斷方式 |
| :--- | :--- |
| 工作列 | 最近一次 `OnExtenedInfo(EI_DRAW_TASKBAR_WND)` 為 `"1"` |
| 主視窗 | 最近一次為 `"0"`，且 `GetObjectType(hDC) == OBJ_MEMDC` |
| 皮膚預覽 | 最近一次為 `"0"`，但 `GetObjectType(hDC) == OBJ_DC`（「更換皮膚」對話框的預覽，HB §0.4） |

- 宿主在畫每個插件項目之前都會送 `EI_DRAW_TASKBAR_WND`（已實測）。
- **皮膚預覽** 會在同一次繪製中依序畫 `layout_s` 與 `layout_l` 兩份版面：不得更新主視窗的配對狀態、重繪矩形與跑馬燈狀態；預覽中切片一律以未配對（4.6.5）方式畫靜態內容，也不排入重繪。
- DPI：每次繪製時以 `pApp->GetDPI(DPI_MAIN_WND / DPI_TASKBAR)` 讀取，不快取。**兩個視窗的 DPI 可能不同**（實測主視窗 96、工作列 120）。

### 4.6 切片拼接（`MediaPanelTop` / `MediaPanelBottom`）

#### 4.6.1 原理
插件依「雙行版面」設定畫出一張完整的雙行畫布，切成上下兩段，分別由上片與下片顯示。兩片上下對齊時，看起來就是一個跨兩行的面板，其他項目維持原本高度。主視窗與工作列使用同一套機制（已在兩者實測）。

#### 4.6.2 配對條件
- 兩片 `x` 相同、`w` 相同（容差 ±1 px），下片在上片下方：`gap = Bottom.y − (Top.y + Top.h) ≥ 0`。
- `gap` 上限為一個項目高度，超過視為未配對。
- 主視窗：使用者在皮膚中擺放（`layout_l` 與 `layout_s` 都要）。工作列：由宿主排成同一欄，實測 `gap = 1`、寬度自動相同。

#### 4.6.3 幀偵測與配對判定
- **新的一幀** = 同一個項目在同一繪圖情境中被畫第二次。記錄該幀開始的時間，作為這一幀所有項目的動畫時間（C.1）。
- **不可以用 hDC 判斷是否為同一次重繪**：工作列每幀都換新的記憶體 DC（HB §0.2）。
- 每個情境各自記錄兩片最近一次的矩形與幀號。某片繪製時，用另一片 **最近一次（本幀或上一幀）** 的矩形判斷 4.6.2 的條件；兩片幀號相差 > 1 視為缺片。
- 主視窗每次重繪都會依序畫完所有項目（HB #8、#9），工作列也是，所以先畫的那一片使用另一片上一幀的矩形是安全的；版面改變（切換 `layout_l` / `layout_s`、換皮膚、DPI 改變）後最多一幀就會重新判定正確。

#### 4.6.4 畫布渲染
- **虛擬畫布**：寬度 = 切片寬度；高度依「間隙處理」設定：
  - **保留間隙**（預設）：`Top.h + gap + Bottom.h`，間隙所在的那段畫布不顯示，幾何比例正確。
  - **跳過間隙**：`Top.h + Bottom.h`，上下內容直接相接，但版面會略微壓縮。間隙為 0 時兩者相同。
- 每片依 C.1 複製自己的背景，再把畫布中屬於自己的那一段合成上去。實作上可以讓每片直接以「畫布座標減去自己的偏移」繪製（原型做法），不需要另外配置整張畫布點陣圖。
- 同一幀的兩片使用同一個動畫時間（C.1），因此不論宿主先畫哪一片，上下都不會錯開（已實測）。
- **重繪**：C.4 的 `InvalidateRect` 以兩片矩形的聯集為範圍（含間隙）。
- 跑馬燈、字型縮放、封面尺寸都以整張畫布為準計算，例如封面邊長 = 畫布高度 − 安全邊距。

#### 4.6.5 未配對時的退路
- 只擺放其中一片、兩片未對齊、間隙過大、工作列上兩片不在同一欄，或在皮膚預覽中：
  - 上片：以單行方式依序顯示「雙行版面」左側跨兩行的元素、第一行的內容、右側跨兩行的元素（例如小封面）。
  - 下片：以單行方式顯示「雙行版面」第二行的內容。
- 設定視窗的「版面」分頁分別顯示主視窗與工作列目前的配對狀態（已配對／未配對與原因），方便使用者調整皮膚或項目順序。

---

## 5. 設定視窗（Win32 原生對話框）

### 5.1 開啟方式
| 入口 | 操作 | 備註 |
| :--- | :--- | :--- |
| 插件管理 | 右鍵主視窗 →「其他功能」→「插件管理」→ 選擇本插件 →「選項」；或「選項設定」→「常規設定」→「插件管理」 | 呼叫 `ShowOptionsDialog` |
| 插件命令 | 在 **本插件的任一項目上** 按右鍵 → 右鍵選單的「插件」子選單 →「音訊視覺化設定…」 | 在其他項目上按右鍵時不會出現（HB #6，工作列已實測）；插件管理對話框的右鍵選單也有 |
| 雙擊項目 | 在任一本插件項目上雙擊 | 可在設定中關閉（預設開啟）；開啟時會取代 TrafficMonitor 在該項目上的雙擊動作 |

- 三個入口共用同一個對話框；對話框已開啟時再次觸發只會將它帶到前景。
- 從「插件命令」或「雙擊」開啟並變更設定時，宿主不會收到 `OR_OPTION_CHANGED`，插件需自行觸發重繪。寬度變更由工作列每秒重讀自動生效。

### 5.2 對話框結構
- `DialogBoxParamW` 載入 DLL 自身資源（以 `__ImageBase` 取得 `HINSTANCE`），父視窗為 `hParent`，支援 Per-Monitor DPI。
- 以 Tab 控制項分頁，底部「確定」「取消」「套用」按鈕。
- **套用**：立即以原子方式替換目前設定（`std::shared_ptr<const Config>` 交換）並重繪，同時寫入設定檔。

| 分頁 | 內容 |
| :--- | :--- |
| **一般** | 雙擊開啟設定、重繪幀率、介面語言（自動／繁中／English）、自訂文字顏色（開關 + `ChooseColor`）；顯示偵測到的宿主版本 |
| **媒體資訊** | 啟用文字；單行模板、雙行第一行模板、雙行第二行模板（每個編輯框旁有「插入佔位符」選單按鈕）；即時預覽；無媒體提示文字；文字最大寬度；跑馬燈速度、停頓時間；封面開關與圓角半徑；狀態圖示開關與顏色來源 |
| **版面** | 選擇要設定的 Item；工作列雙行獨佔（API 8 宿主才可用）；版面模式；`MediaPanel` 單行元素清單（順序、開關、文字與頻譜的寬度）；「雙行版面」元素清單（順序、位置、文字與頻譜的寬度，4.4）；即時預覽（以目前設定實際繪製單行與雙行的媒體面板，有媒體時使用目前的曲目與封面，方框為回報給宿主的寬度）；切片的間隙處理（保留／跳過）；主視窗與工作列目前的切片配對狀態；內距與間距；工作列雙行的使用說明（切片順序） |
| **頻譜** | 啟用頻譜；長條數（4–64）、寬度、間距、圓角、總寬度上限；增益、底噪 dB、Attack（ms）、Decay（ms）、頻段取值（最大值／RMS）；峰值點開關、保持時間、下落速度；色彩模式與顏色按鈕 |
| **閒置行為** | 閒置判定條件、靜音門檻（dBFS）、延遲秒數、閒置時的行為 |

### 5.3 設定檔
- 路徑：`pApp->GetPluginConfigDir()`（與 `EI_CONFIG_DIR` 相同，且早於 `OnInitialize` 送達）下的 `AudioVisualizer.ini`。可攜版實測為 `<TrafficMonitor.exe 目錄>\plugins\`。兩者都取不到時才退回 DLL 所在目錄；該目錄無法寫入時（例如安裝在 Program Files）再退回 `%LOCALAPPDATA%\TrafficMonitorAudioVisualizer\`。**不可假設 DLL 目錄可寫入**。
- 檔案編碼 UTF-16 LE 含 BOM。`WritePrivateProfileStringW` 只有在檔案**已存在且有 BOM** 時才會寫入 Unicode，因此建立新檔時要先自行寫入 BOM（`0xFF 0xFE`），再寫入設定值。
- 不存在時以預設值建立；讀取時所有數值做範圍檢查，非法值改回預設。
- 包含 `[AppNames]` 區段供使用者擴充 App 名稱對照。
- `DataRequired`（監控執行緒）檢查檔案修改時間；發現外部修改時只設定旗標，實際重新載入在 UI 執行緒進行（下一次 `DrawItem` 時）。

### 5.4 皮膚撰寫注意事項（寫入 README）
- `plugin_map` 的格式：`<plugin_map><節點名>項目ID</節點名></plugin_map>`，版面中用 `<節點名 x="" y="" width="" align="0" show="1"/>`。
- **`<plugin_map>` 必須寫在 `<layout>` 之前**：寫在後面時插件項目不會出現，也沒有錯誤訊息（HB「其他行為」）。
- 皮膚中沒有寫到的項目預設不顯示。
- 新增皮膚資料夾後要重新啟動 TrafficMonitor，才會出現在皮膚清單。
- 主視窗的「顯示更多資訊」勾選時使用 `layout_l`，未勾選時使用 `layout_s`，兩者都要擺放切片。

---

## 6. 執行緒總覽

| 執行緒 | 公寓模型 | 職責 | 與其他執行緒的交換方式 |
| :--- | :--- | :--- | :--- |
| 宿主 UI 執行緒 | 宿主決定（STA） | `DrawItem`、`OnExtenedInfo`、`GetTooltipInfo`、滑鼠事件、插件命令、設定對話框 | 只讀快照，不呼叫 WinRT/WASAPI |
| 宿主監控執行緒 | 宿主決定 | `DataRequired`（約每秒一次） | 只讀寫原子值與受鎖保護的小型旗標；不碰 UI 狀態 |
| 媒體執行緒 | WinRT MTA | GSMTC 事件、封面解碼、App 名稱解析 | `mutex` + `MediaSnapshot` |
| 音訊執行緒 | COM MTA | WASAPI 擷取、FFT、平滑 | `mutex` + 雙緩衝 |
| 重繪執行緒 | 無 | 依幀率 `InvalidateRect`；必要時搜尋宿主視窗（2.5） | 原子值；重繪矩形受鎖保護 |

- 鎖的順序固定；UI 執行緒持鎖期間不得呼叫任何可能回呼或阻塞的 API。
- 所有背景執行緒的頂層都有 `try/catch(...)`，例外只記錄、不外拋。
- 會被多個執行緒讀寫的 `std::wstring` 等非原子物件一律受鎖保護（原型曾因此出現競爭）。

---

## 7. 交付物

### 7.1 專案結構
```
TrafficMonitorAudioVisualizer/
├─ CMakeLists.txt
├─ include/PluginInterface.h        # 官方原檔（master，API 8），不修改
├─ src/
│  ├─ AudioVisualizer.def
│  ├─ DllMain.cpp
│  ├─ Plugin.h / .cpp               # ITMPlugin 單例、宿主版本偵測
│  ├─ HostWindows.h / .cpp          # 宿主視窗控制代碼（2.5）
│  ├─ Items.h / .cpp                # 6 個 IPluginItem
│  ├─ DrawContext.h / .cpp          # 繪圖情境判斷、幀偵測、背景複製與 PARGB 合成（C.1、4.5）
│  ├─ SliceCompositor.h / .cpp      # 切片配對與畫布分段
│  ├─ Config.h / .cpp               # 設定載入、儲存、驗證
│  ├─ MediaSession.h / .cpp         # GSMTC
│  ├─ AppNameResolver.h / .cpp
│  ├─ TemplateEngine.h / .cpp
│  ├─ AudioCapture.h / .cpp         # WASAPI + 裝置通知
│  ├─ SpectrumAnalyzer.h / .cpp     # FFT 與頻段映射
│  ├─ Renderer.h / .cpp             # 各元素繪製、版面計算
│  ├─ RepaintScheduler.h / .cpp
│  ├─ OptionsDialog.h / .cpp
│  ├─ resource.h
│  └─ AudioVisualizer.rc            # 對話框、圖示、字串表、版本資訊
├─ third_party/kissfft/             # 含 LICENSE
├─ tests/                           # 單元測試（第 9 節）
├─ prototype/                       # 宿主行為探測原型（保留作為回歸測試工具）
│  ├─ Probe.cpp / Probe.def
│  └─ skins/make_skins.py           # 主視窗切片測試皮膚產生器
├─ docs/host-behavior.md            # 宿主行為實測紀錄
└─ README.md                        # 建置、安裝、使用說明
```

### 7.2 程式碼要求
- 所有模組完整實作，不得以 `TODO` 省略核心邏輯。
- 所有 Win32 / GDI / COM 資源以 RAII 包裝（`wil` 或自寫小型包裝，不引入大型相依）。

### 7.3 README 內容
- CMake 設定、建置指令（x64 / x86）、產出 DLL 路徑。
- 安裝：放入 TrafficMonitor 的 `plugins\` 資料夾 → 重新啟動 → 在「顯示設定」／「任務欄設定 → 顯示項目」或皮膚中啟用 Item。
- **雙行顯示說明**：
  - 工作列：在顯示項目順序中讓 `MediaPanelTop` 落在上行、`MediaPanelBottom` 緊接在後（附截圖）；API 8 宿主也可用 `MediaPanel` + 雙行獨佔。
  - 主視窗：皮膚範例。
- 皮膚 `plugin_map` 完整範例（6 個 Item ID，含 `layout_l` / `layout_s` 兩份切片擺放）與 5.4 的注意事項。
- 設定視窗的三種開啟方式。
- 宿主版本差異（1.86 與 API 8 宿主）。

---

## 8. 已驗證的宿主行為與尚未實測項目

### 8.1 已驗證（1.86 x64 Lite、Windows 11，詳見 HB）
| 項目 | 結論 | 規格中的對應 |
| :--- | :--- | :--- |
| `DrawItem` 座標 | 等於視窗用戶區座標，可直接用於 `InvalidateRect` | C.4 |
| 四種繪圖目標的 alpha | 見 C.1 表格；「複製 → PARGB 合成 → 寫回」全部正確，無黑塊或鑲邊 | C.1 |
| 文字顏色 | 十進位 `COLORREF`；DC 也已設定文字顏色 | C.2 |
| 視窗判斷 | 每次繪製前都會送 `EI_DRAW_TASKBAR_WND`；皮膚預覽也送 `"0"` | 4.5 |
| 寬度重讀 | 工作列每秒一次；主視窗不讀 | 2.3、C.5 |
| 插件命令位置 | 在本插件項目上按右鍵時的「插件」子選單 | 5.1 |
| 重繪頻率與 CPU | 見 C.4 表格；疊加不合併；60 FPS 可達、目視 CPU 無明顯問題 | C.4 |
| 主視窗同一幀 | 所有項目同一次重繪、同一 DC、同一座標系；不會只畫一片 | 4.6.3 |
| 工作列切片配對 | 相鄰兩片排在同一欄，`gap = 1`，可拼成雙行 | 4.1.1、4.6 |
| 主視窗切片 | BMP / PNG 皮膚、間隙 0 下圓形與掃描線連續 | 4.6 |
| 主視窗寬度 | 由皮膚 `width` 決定 | 2.3 |
| 執行緒 | `DataRequired` 在監控執行緒；`GetTooltipInfo`、`DrawItem` 在 UI 執行緒 | 2.2、6 |
| DPI | 初始化時為 96；兩個視窗可能不同；跨螢幕時矩形依 DPI 縮放、配對維持 | 2.2、4.5 |
| 1.86 雙行 | 只有「最後一個且項目數為奇數」會跨兩行 | 4.1 |

### 8.2 尚未實測
| 項目 | 驗證方式 | 不成立時的處理 |
| :--- | :--- | :--- |
| 主視窗切片在間隙 > 0 時，間隙處的皮膚背景是否完整 | 用 `AV切片測試-*` 皮膚，勾選「顯示更多資訊」（`layout_l`，間隙 2 px） | 依原始碼分析應該成立；不成立時預設改為「跳過間隙」 |
| 淺色工作列 + GDI color key 透明時，抗鋸齒邊緣是否偏暗 | 淺色桌布、GDI 渲染、背景透明 | 在說明中建議使用 Direct2D 渲染 |
| API 8 宿主上的 `IsDoubleLineExclusive` 與 `DrawItemEx` 呼叫行為 | 等 TrafficMonitor 發布 API 8 版本後，用探測原型重測 | 原始碼分析已確認行為；只需確認沒有回歸 |
| 長時間（1 小時）資源穩定性 | 第 9 節 | 持續播放 1 小時已通過（HB §0.8）；頻繁切歌待測 |

---

## 9. 品質與穩定性驗收

- **COM / WinRT**：UI 與監控執行緒不初始化、不呼叫 WinRT；背景執行緒各自初始化。
- **資源洩漏**：連續執行 1 小時並頻繁切歌，工作管理員中宿主的 GDI 物件數與記憶體保持穩定。
- **情境測試**（皆不得崩潰、死結或卡住 UI）：
  - 沒有任何播放軟體／沒有音訊輸出裝置。
  - 播放中拔除耳機、切換藍牙裝置、在音效設定中變更預設裝置。
  - 快速連續切歌（每秒數次）、來源 App 關閉、多個播放來源同時存在。
  - 主視窗與工作列同時顯示；切換深色／淺色模式；在不同 DPI 的螢幕間移動主視窗。
  - 工作列四種組合：GDI／D2D × 不透明／透明。
  - 主視窗 BMP／PNG 皮膚。
  - 切片：主視窗正確對齊、只放一片、x 或寬度不一致、間隙 0 與大於 0、切換 `layout_l` / `layout_s`、更換皮膚（含開著皮膚對話框預覽時）；工作列兩片相鄰／不相鄰／順序顛倒。確認配對與退路都正確，動畫上下不錯位。
  - API 8 宿主：工作列 `MediaPanel` 開關雙行獨佔，最多 1 秒內版面切換。
  - 1.86 宿主：不呼叫任何 API 1 函式（以探測原型的記錄方式確認）。
  - 開啟設定對話框期間音訊裝置變更、媒體變更。
  - 關閉 TrafficMonitor（`WM_CLOSE`）時能在 2 秒內正常結束。
- **單元測試**：模板引擎（含巢狀、跳脫、空值）、頻段邊界計算、設定範圍驗證、切片配對判定（含先畫的一片使用上一幀矩形、幀號相差 > 1、皮膚預覽排除）與畫布分段計算（保留／跳過間隙）、`COLORREF` 字串解析。

---

## 10. 預設值

| 類別 | 設定 | 預設值 | 範圍 |
| :--- | :--- | :--- | :--- |
| 一般 | 雙擊開啟設定 | 開啟 | — |
| | 重繪幀率 | 30 FPS | 15 / 30 / 60 |
| | 自訂文字顏色 | 關閉 | — |
| 模板 | 單行模板 | `{title}[ - {artist}]` | — |
| | 雙行第一行模板 | `{title}` | — |
| | 雙行第二行模板 | `{artist}[ - {album}]` | — |
| | 無媒體提示文字 | 空 | — |
| 文字 | 文字最大寬度 | 160 px | 40–600 |
| | 跑馬燈速度 / 起點停頓 / 循環間距 | 20 px/秒 / 1.5 秒 / 24 px | 5–200 / 0–10 / 0–200 |
| 封面與圖示 | 封面 / 圓角 | 開啟 / 3 px | 0–20 |
| | 狀態圖示 / 顏色來源 | 開啟 / 跟隨文字顏色 | — |
| 版面 | 版面模式 | 自動 | — |
| | 單行元素 | 封面、狀態圖示、文字、頻譜，全部開啟，寬度沿用全域設定 | 寬度 0–600 px（0 = 預設） |
| | 雙行版面 | 封面左側跨兩行；第一行「狀態圖示 + 雙行第一行模板」；第二行「頻譜」；雙行第二行模板不顯示；寬度沿用全域設定 | 寬度 0–600 px（0 = 預設） |
| | 切片間隙處理 | 保留間隙 | — |
| | 左右內距 / 元素間距 | 2 px / 4 px | 0–20 |
| | 工作列雙行獨佔 | 全部關閉（且只在 API 8 宿主可用） | — |
| 頻譜 | 啟用 / 長條數 | 開啟 / 24 | 4–64 |
| | 長條寬度 / 間距 / 圓角 | 3 / 1 / 1 px | 1–20 / 0–10 / 0–10 |
| | 頻譜總寬度上限 | 120 px | 20–600 |
| | 增益 / 底噪 | 1.0 / −70 dB | 0.1–10 / −100–−30 |
| | Attack / Decay | 30 ms / 300 ms | 0–500 / 20–3000 |
| | 頻段取值 | 最大值 | 最大值 / RMS |
| | 峰值點 / 保持 / 下落速度 | 開啟 / 500 ms / 每秒下落 1.5 倍頻譜高度 | — / 0–3000 / 0.1–10 |
| | 色彩模式 | 雙色漸層：底部 `#3FA9F5`、頂部 `#B44CFF` | — |
| 閒置 | 判定條件 | 音訊靜音 | 靜音 / 無播放中媒體 / 兩者皆是 |
| | 靜音門檻 / 延遲 | −60 dBFS / 2 秒 | −90–−20 / 0–30 |
| | 閒置時行為 | 顯示基準底線 | — |

---

## 11. 實作順序

1. ~~**宿主行為原型**~~：**已完成**（`prototype/`、`docs/host-behavior.md`）。原型保留作為回歸測試工具；宿主發布新版本時重跑一次。
2. ~~**骨架**~~：**已完成**（`4688a36`）。CMake、`.def`、`.rc`、`ITMPlugin` 與 6 個 Item、宿主版本偵測（2.4）、宿主視窗（2.5）、繪圖情境與 PARGB 合成（C.1、4.5）、設定檔載入／儲存。
3. ~~**模組 B**~~：**已完成**（`106328f`）。音訊擷取與頻譜分析，先以固定顏色繪製頻譜，驗證高幀率重繪與閒置停止。
4. ~~**模組 A**~~：**已完成**（`a6de121`）。GSMTC、模板引擎（附單元測試）、App 名稱解析、封面。
5. ~~**模組 C 與第 4 節**~~：**已完成**（`f89e451`）。完整渲染、單行與雙行版面、切片拼接（主視窗與工作列）、API 8 雙行獨佔。
6. ~~**第 5 節**~~：**已完成**。設定對話框與三種開啟方式。
7. **第 9 節**：穩定性與情境驗收、8.2 的剩餘實測、README。
