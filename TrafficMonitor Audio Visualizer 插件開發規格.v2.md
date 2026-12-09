# TrafficMonitor Audio Visualizer 插件開發規格說明書（v2）

> **v2 修訂摘要**（相對於 v1，原版保留於 `TrafficMonitor Audio Visualizer 插件開發規格.v1-原版.md`）
> - 以官方 `PluginInterface.h`（API 版本 8）為基準，改用 `OnInitialize` / `ITrafficMonitor` 取得宿主視窗、DPI 與設定目錄，不再依賴 `WindowFromDC`。
> - 單一項目拆成 **6 個 Item**：4 個可獨立擺放的一般項目，加上 2 個主視窗專用的切片項目。
> - **雙行顯示**：工作列使用宿主的 **雙行獨佔（`IsDoubleLineExclusive`）**；主視窗使用 **切片拼接**（把一張雙行畫面切成上下兩片，分別由皮膚中上下對齊的兩個項目顯示）。兩者共用同一套「雙行版面」設定。
> - 明確定義 **設定視窗的 3 種開啟方式**。
> - 改正繪圖背景遺失、文字顏色來源、設定檔寫入權限、WASAPI 靜音無封包、DLL 卸載死結等問題。
> - Schema 模板改用 **明確的可選區段語法**，取代猜測式的「智慧空值清理」。
> - 標記為 **【需實測】** 的項目是官方文件沒有保證的宿主行為，實作時必須先驗證，並依第 8 節的退路處理。

---

## 1. 專案概述與環境

開發一款 Windows 原生 C++ 插件（`.dll`），供 **TrafficMonitor** 載入，整合：

- **Windows 系統媒體控制資訊（GSMTC）**：曲目、演出者、封面、播放狀態。
- **系統音訊即時頻譜（WASAPI Loopback + FFT）**。

並以自繪方式顯示於 TrafficMonitor 主視窗與工作列視窗。

### 1.1 開發前探索步驟
1. **確認編譯環境**：Visual Studio 2022（MSVC v143）、CMake ≥ 3.20、Windows SDK ≥ 10.0.19041（需含 C++/WinRT 標頭 `winrt/Windows.Media.Control.h`），C++20。
2. **取得官方介面**：從 `https://github.com/zhongyang219/TrafficMonitor` 取得最新 `include/PluginInterface.h`（**原封不動放入專案，不可修改**）與 `PluginDemo` 原始碼作為參考。
3. **閱讀宿主繪圖原始碼**：在動手前先閱讀 TrafficMonitor 中呼叫插件 `DrawItem` / `DrawItemEx`、`OnExtenedInfo`、`GetItemWidth`、`IsDoubleLineExclusive` 的程式碼（主視窗與工作列視窗各一處），以及主視窗皮膚中插件項目寬度的決定方式，以確認第 8 節【需實測】項目的實際行為，並把結論記錄在 `docs/host-behavior.md`。

### 1.2 建置產物
- 單一原生 DLL，C++ Runtime 靜態連結（`/MT`），無外部 DLL 相依。
- 平台：`x64`（必要）、`x86`（選配）。
- 最低系統：Windows 10 1809（GSMTC 需求）。
- 目標宿主：支援插件 API 8 的 TrafficMonitor（確切最低版本號實作時查證並寫入 README）。

---

## 2. TrafficMonitor 插件介面規範

### 2.1 進入點與生命週期
```cpp
extern "C" __declspec(dllexport) ITMPlugin* TMPluginGetInstance();
```
- 回傳全域靜態單例，框架不會釋放。
- **初始化時機**：所有背景執行緒、GDI+、COM/WinRT 皆在 `OnInitialize(ITrafficMonitor*)` 中（或第一次被呼叫時）延遲啟動，**絕不可在 `DllMain` 中啟動執行緒、呼叫 `GdiplusStartup` 或初始化 COM**。
- **卸載與結束**：介面沒有「卸載」回呼。單例的解構函式會在 `DLL_PROCESS_DETACH`（持有 loader lock）時執行，**解構函式中禁止 `join` 背景執行緒或等待 WinRT 非同步操作**，否則會死結。做法：解構時只設定停止旗標並放手；行程結束時由系統回收執行緒。背景執行緒每次存取共享資源前都要檢查停止旗標。

### 2.2 `ITMPlugin` 實作
| 函數 | 規範 |
| :--- | :--- |
| `GetAPIVersion()` | 不覆寫。 |
| `OnInitialize(ITrafficMonitor* pApp)` | 保存 `pApp`。取得 `GetPluginConfigDir()`、`GetLanguageId()`，啟動背景執行緒。 |
| `GetItem(int index)` | `0 <= index < 6` 回傳對應 Item，否則回傳 `nullptr`。 |
| `DataRequired()` | 只做低成本工作：從快取複製最新媒體快照、更新 Tooltip 字串、檢查設定是否被外部修改。不得阻塞、不得等待 COM/WinRT。 |
| `GetInfo(index)` | 全部回傳靜態字串，無內容回傳 `L""`，絕不回傳 `nullptr`。`TMI_URL` 填專案網址或 `L""`。 |
| `GetTooltipInfo()` | 回傳完整媒體資訊（標題、演出者、專輯、來源 App、狀態，多行），無媒體時回傳 `L""`。回傳的是成員 `std::wstring` 的指標，**只在 `DataRequired()`（宿主執行緒）中更新**，確保指標在宿主使用期間有效。 |
| `ShowOptionsDialog(void* hParent)` | 開啟設定視窗（第 5 節）。曾按過「確定」或「套用」→ `OR_OPTION_CHANGED`；否則 → `OR_OPTION_UNCHANGED`。 |
| `OnExtenedInfo(index, data)` | 接收 `EI_LABEL_TEXT_COLOR`、`EI_VALUE_TEXT_COLOR`、`EI_DRAW_TASKBAR_WND`、`EI_CONFIG_DIR` 等資訊（見 C.2、4.5）。未知的 index 忽略。 |
| `GetCommandCount()` 等 | 提供 1 個插件命令「音訊視覺化設定…」（見 5.1）。`IsCommandChecked` 回傳 0，`GetCommandIcon` 回傳 `nullptr` 或內嵌圖示。 |
| `GetPluginIcon()` | 回傳內嵌於資源的 `HICON`（插件管理清單中顯示）。 |
| `OnMonitorInfo()` | 不使用，不覆寫。 |

### 2.3 `IPluginItem` 實作（6 個 Item）
所有 Item 共用以下規範：
- `GetItemName()` 回傳在地化名稱；`GetItemId()` 回傳**固定不變的純英數 ID**（皮膚的 `plugin_map` 會引用，發布後不可更改）。
- `IsCustomDraw()` 回傳 `true`；`GetItemLableText` / `GetItemValueText` / `GetItemValueSampleText` 回傳 `L""`。
- `GetItemWidth()` 回傳 96 DPI 基準的邏輯寬度；`GetItemWidthEx()` 回傳 `0`（交由宿主依 DPI 縮放 `GetItemWidth()`）。
- **回報寬度必須穩定**：寬度只由設定決定（例如文字區固定為「文字最大寬度」），不隨曲名長短變化，避免每次換歌整排項目跳動。
- **實際繪圖一律以 `DrawItem` 收到的 `w, h` 為準**，不使用自己回報的寬度。header 註明 `GetItemWidth` 只是最小值，主視窗的寬度也可能由皮膚的 `width` 決定（【需實測 #11】）；`w` 比預期大時，多出的空間分給文字區與頻譜區。
- `IsDoubleLineExclusive()` 依該 Item 的設定回傳 0 或 1（只影響工作列）；切片項目固定回傳 0。
- `IsDrawResourceUsageGraph()` 回傳 0。
- `OnKeboardEvent()` 不覆寫。
- `OnMouseEvent()`：只在「雙擊開啟設定」開啟且事件為 `MT_DBCLICKED` 時開啟設定（父視窗為參數中的 `hWnd`）並回傳 `1`；其他所有事件回傳 `0`，保留宿主的右鍵選單、拖曳與滾輪行為。

| Item ID | 名稱 | 內容 | 預設寬度 |
| :--- | :--- | :--- | :--- |
| `MediaPanel` | 媒體面板（組合） | 封面 + 狀態圖示 + 文字 + 頻譜，版面可自訂（第 4.4 節）；**工作列雙行顯示用這個** | 已啟用元素的設定寬度加總（封面依高度計算） |
| `MediaInfo` | 媒體資訊 | 狀態圖示 + 文字（支援雙行） | 文字最大寬度 + 圖示 |
| `MediaCover` | 專輯封面 | 只有封面（正方形，邊長 = 項目高度 − 安全邊距） | 依高度計算 |
| `AudioSpectrum` | 音訊頻譜 | 只有頻譜 | 依長條數 × (寬 + 間距) |
| `MediaPanelTop` | 媒體面板・上片 | 雙行版面的上半部（第 4.6 節）；**主視窗雙行顯示用這組** | 封面寬度（兩行高）+ max(文字最大寬度, 頻譜總寬度上限) |
| `MediaPanelBottom` | 媒體面板・下片 | 雙行版面的下半部（第 4.6 節） | 與上片相同 |

使用者可以只啟用 `MediaPanel`（一體式），也可以停用它，改用 `MediaInfo` / `MediaCover` / `AudioSpectrum` 在 TrafficMonitor 的「顯示項目」設定或皮膚中自由排列。主視窗要顯示雙行面板時，在皮膚中上下對齊擺放 `MediaPanelTop` 與 `MediaPanelBottom`。

---

## 3. 核心功能模組

### 模組 A：媒體資訊（GSMTC）

#### A.1 執行緒模型
- 專用背景執行緒，執行 `winrt::init_apartment(winrt::apartment_type::multi_threaded)`。**不可在宿主 UI 執行緒初始化或呼叫任何 WinRT API**（宿主為 MFC/STA，在 STA 上 `.get()` 會拋出例外）。
- 在該執行緒上 `RequestAsync()` 取得 `GlobalSystemMediaTransportControlsSessionManager`，訂閱 `CurrentSessionChanged`、`SessionsChanged`，並對目前工作階段訂閱 `MediaPropertiesChanged`、`PlaybackInfoChanged`、`TimelinePropertiesChanged`（可選）。
- 切換工作階段時**先解除舊工作階段的事件訂閱**（保存 `event_token`），再訂閱新的。
- 所有 WinRT 呼叫包在 `try/catch (winrt::hresult_error const&)` 中；失敗時清空快取並在 5 秒後重試，不得拋出到執行緒外。
- 結果寫入受 `std::mutex` 保護的 `MediaSnapshot`（含遞增的 `version` 欄位），繪圖端只複製快照。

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
2. **UWP / 封裝應用**：`AppInfo::GetFromAppUserModelId()`（Windows 10 2004+，以 `ApiInformation` 檢查是否可用）取 `DisplayInfo().DisplayName()`。
3. **Win32 執行檔名**：AUMID 以 `.exe` 結尾時，去掉副檔名並將首字母大寫。
4. 都失敗時顯示原始 AUMID。
- 對照表可由使用者在 ini 的 `[AppNames]` 區段擴充（`AUMID子字串=顯示名稱`）。
- 解析結果依 AUMID 快取，不重複查詢。

#### A.4 Schema 模板引擎
語法：
| 語法 | 意義 |
| :--- | :--- |
| `{field}` | 插入欄位值 |
| `[ ... ]` | **可選區段**：區段內（不含巢狀子區段）任何一個佔位符為空，整段移除；區段可巢狀 |
| `\[` `\]` `\{` `\}` `\\` | 跳脫字元，輸出字面符號 |

範例：
| 模板 | 有專輯時 | 無演出者、無專輯時 |
| :--- | :--- | :--- |
| `{title}[ - {artist}]` | `Song - Singer` | `Song` |
| `[\[{app}\] ][{artist} - ]{title}[ ({album})]` | `[Spotify] Singer - Song (Album)` | `[Spotify] Song` |
| `{title}[ #{track}[/{total_tracks}]]` | `Song #3/12` | `Song`（無 track）或 `Song #3`（無 total） |

- 共有 **3 組模板**：「單行模板」（單行版面使用）、「雙行第一行模板」與「雙行第二行模板」（雙行版面使用）。預設值見第 10 節。
- 輸出結果最後只做前後空白修剪，不做其他猜測式清理。
- 結果為空（例如完全沒有媒體）時顯示「無媒體時的提示文字」設定值（可為空）。
- 模板解析結果快取，只在模板或快照 `version` 變更時重算。
- 引擎為純函式，附單元測試。

#### A.5 文字跑馬燈
- 文字寬度超過該行可用寬度時啟用。
- 參數：速度（px/秒，以 96 DPI 為基準並依 DPI 縮放）、起點停頓時間（秒）、循環間距（px）。
- 以**經過時間**計算偏移（與幀率無關）；內容變更時重置到起點。
- 主視窗與工作列**各自獨立的捲動狀態**（見 4.5）。
- 繪製時以裁切區域限制在文字範圍內，兩端可選擇淡出遮罩。

#### A.6 專輯封面
- 在 GSMTC 執行緒上：`Thumbnail().OpenReadAsync()` → `CreateStreamOverRandomAccessStream` 取得 `IStream` → WIC 解碼 → 轉換為 `32bppPBGRA` → **複製像素**建立 `Gdiplus::Bitmap`（不保留對串流的參照）。
- 快取鍵：`AUMID + Title + Artist + Album`；只在鍵改變時重新解碼。
- 解碼後預先縮放到最近一次繪製尺寸並快取縮放結果，避免每幀高品質縮放。
- 解碼失敗、無封面或尺寸為 0 時使用內建向量音符圖示（以文字顏色繪製）。
- 支援圓角半徑設定（0 = 直角）。

#### A.7 播放狀態圖示
- GDI+ 抗鋸齒向量繪製：播放中 ▶ 實心三角形、暫停 ⏸ 雙豎線、停止 ■ 實心方塊。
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
2. 每次分析取最新 **N = 4096** 點（48 kHz 下頻率解析度約 11.7 Hz，足以分辨 30 Hz 頻段），套用 Hann 窗。分析在音訊執行緒上以固定節奏進行（每累積約 10 ms 新資料，或等待逾時時各一次），**與繪圖幀率解耦**；即使重繪已停止，靜音判定仍持續運作。
3. 實數 FFT：使用 KissFFT（`kiss_fft.c/.h` + `kiss_fftr.c/.h`，BSD-3-Clause，授權檔一併附上）。
4. 對數頻段映射：在 30 Hz–16 kHz 之間依對數刻度切出 `bands` 個頻段（4–64）。一個頻段內有多個 bin 時取最大值（或 RMS，可設定）；**頻段內沒有任何 bin 時（低頻常見），以頻段中心頻率在相鄰 bin 間插值**，避免出現永遠為 0 的長條。
5. 轉換為 dB，將 `[底噪 dB, 0 dB]`（底噪預設 −70 dB，可設定）線性映射到 0–1，再乘上增益並截斷到 [0, 1]。
6. 時間平滑以經過時間計算係數（與幀率無關）：上升 `attack`（毫秒）、下降 `decay`（毫秒）。
7. 峰值點（可開關）：保持時間（毫秒）後以固定速度下落。
8. 同時計算整體 RMS（dBFS），用於靜音判定。
9. 結果以 `std::mutex` 保護的雙緩衝交給繪圖端；繪圖端只複製陣列，持鎖時間不超過微秒等級。

---

### 模組 C：渲染與重繪

#### C.1 繪圖路徑
- **主路徑：`DrawItem(hDC, x, y, w, h, dark_mode)`**
  1. 建立相容記憶體 DC 與 `w × h` 的 32-bit DIB。
  2. **先將目標 `hDC` 上 `(x, y, w, h)` 的內容 `BitBlt` 複製到記憶體 DC**，保留宿主已畫好的背景（皮膚圖、背景色、透明工作列）。
  3. 以 `Gdiplus::Graphics` 在記憶體 DC 上繪製：`SmoothingModeAntiAlias`；文字渲染在不透明背景用 `ClearTypeGridFit`，透明工作列模式改用 `AntiAliasGridFit`（避免彩色鋸齒）。
  4. 一次 `BitBlt` 回目標 `hDC`。
  5. 記憶體 DC / DIB 依尺寸快取重用；尺寸改變時才重建。所有 GDI 物件以 RAII 包裝。
- **備用路徑：`DrawItemEx(IPluginDrawer*, ...)`**：若【需實測 #2】證實工作列透明模式下 GDI 路徑的 alpha 有問題，改用 `IPluginDrawer`（`FillRect` / `DrawRectOutLine` / `DrawWindowText` / `DrawBitmap` 皆有 alpha 參數）繪製並回傳 `true`；否則回傳 `false`，交由 `DrawItem` 處理。

#### C.2 文字顏色與字型（依序採用）
1. 使用者在設定中指定的「自訂文字顏色」（預設關閉）。
2. 宿主透過 `OnExtenedInfo(EI_VALUE_TEXT_COLOR / EI_LABEL_TEXT_COLOR, data)` 提供的顏色，**主視窗與工作列分別記錄**（字串格式【需實測 #3】）。
3. `GetTextColor(hDC)` 的結果（【需實測 #3】確認宿主是否有設定）。
4. 退路：依 `dark_mode` 使用白色或黑色。

字型：使用 `hDC` 目前選入的字型（`GetCurrentObject(hDC, OBJ_FONT)`）；雙行模式時依行高等比例縮小字號（下限 7pt）。

#### C.3 頻譜顏色
1. 單色（自選 RGB）。
2. 雙色垂直漸層（底部色 → 頂部色），漸層筆刷依項目高度快取。
3. 跟隨文字顏色。

長條支援圓角半徑；峰值點使用頂部色或獨立色。

#### C.4 高幀率重繪
- 宿主視窗：`pApp->GetMainWindowHwnd()` 與 `pApp->GetTaskbarWindowHwnd()`（工作列視窗未顯示時為 `nullptr`，每次使用前重新取得）。**不使用 `WindowFromDC`**。
- 每次 `DrawItem` 記錄該視窗中項目的矩形（`x, y, w, h`；座標是否等於視窗用戶區座標【需實測 #1】）。
- 主視窗切片已配對時，失效範圍為上下兩片矩形的聯集（第 4.6.4 節）。
- 重繪排程執行緒以設定的幀率（15 / 30 / 60 FPS，預設 30）呼叫 `InvalidateRect(hwnd, &itemRect, FALSE)`。
- **只在需要動畫時才觸發**：頻譜非靜止，或跑馬燈正在捲動，或峰值點正在下落。完全靜止時停止計時，回到宿主自身的更新頻率。
- **喚醒**：重繪執行緒停止後，由音訊執行緒（偵測到非靜音）或媒體執行緒（快照 `version` 變更）透過事件物件喚醒。
- 使用 `timeBeginPeriod` 以外的方式計時（`CreateWaitableTimerEx` + `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`，不支援時退回一般計時器），避免影響全系統計時精度。

#### C.5 靜音 / 閒置處理
- **閒置判定**（可選）：音訊 RMS 低於門檻（預設 −60 dBFS）／沒有播放中的媒體工作階段／兩者同時成立；持續超過延遲時間（預設 2 秒）才進入閒置，恢復時立即退出。
- **閒置時的行為**（可選）：
  1. **顯示基準底線**：頻譜歸零並畫 1–2 px 基準線；媒體資訊照常顯示，或顯示提示文字。
  2. **收合頻譜**：不畫頻譜，回報寬度扣除頻譜區塊（【需實測 #5】）。
  3. **完全隱藏**：回報寬度 0 且不繪製（【需實測 #5】；退路：保持原寬度但不繪製任何內容）。
- 「僅顯示媒體資訊」不是閒置行為，而是頻譜分頁中的「啟用頻譜」開關（關閉即永久不畫頻譜）。
- 主視窗的寬度若由皮膚決定（【需實測 #11】），「收合」與「完全隱藏」在主視窗只會不繪製、不會改變佔位寬度；實際收合效果主要出現在工作列。

---

## 4. 版面配置

### 4.1 宿主限制（不可改變）
- **插件只能決定寬度，高度由宿主決定。**主視窗高度由皮膚的 `text_height` 決定，且所有項目同高；工作列預設排成上下兩行，每個項目佔一行。
- **工作列**：Item 的 `IsDoubleLineExclusive()` 回傳 1 時，該項目獨佔上下兩行的高度。
- **主視窗**：項目位置由皮膚 XML 的 `plugin_map`（x、y、width）決定，插件無法自行指定；**單一項目不能比其他項目高**。

### 4.1.1 雙行顯示策略
| | 工作列 | 主視窗 |
| :--- | :--- | :--- |
| 採用方式 | `MediaPanel` 開啟 **雙行獨佔**，在單一項目內畫雙行版面 | **切片拼接**：`MediaPanelTop` + `MediaPanelBottom` 在皮膚中上下對齊，合起來顯示一張雙行版面（第 4.6 節） |
| 版面設定來源 | 共用「雙行版面」設定（第 4.4 節） | 共用「雙行版面」設定（第 4.4 節） |
| 是否需要自訂皮膚 | 否 | 是（需在 `layout_l` 與 `layout_s` 中擺放兩個切片） |
| 不符合條件時 | 高度不足時退回單行 | 切片未對齊或缺一片時，各切片獨立顯示單行內容（第 4.6.5 節） |

`MediaInfo`、`MediaCover`、`AudioSpectrum` 在工作列也可以各自開啟雙行獨佔；切片項目只為主視窗設計，放在工作列時一律以獨立單行模式顯示。

### 4.2 每個 Item 的版面設定
| 設定 | 說明 |
| :--- | :--- |
| 工作列雙行獨佔 | 開啟時 `IsDoubleLineExclusive()` 回傳 1（宿主何時重新讀取此值【需實測 #5】，必要時提示使用者重新啟動 TrafficMonitor） |
| 版面模式（僅 `MediaInfo`、`MediaPanel`） | 自動 / 強制單行 / 強制雙行。**自動**：項目高度 ≥ 2 × 單行文字高度 + 邊距時使用雙行，否則單行 |

`MediaCover`、`AudioSpectrum` 沒有雙行版面；開啟雙行獨佔時只是可用高度變大（封面變大、頻譜變高）。
| 左右內距、元素間距 | px（96 DPI 基準） |

### 4.3 `MediaInfo` 的雙行版面
- 單行：`[狀態圖示] [單行模板]`
- 雙行：第一行 `[狀態圖示] [雙行第一行模板]`，第二行 `[雙行第二行模板]`（第二行的輸出為空時，第一行垂直置中顯示）。
- 兩行各自獨立跑馬燈。

### 4.4 `MediaPanel` 的版面與共用「雙行版面」
- **單行模式**：元素順序可自訂（設定視窗中以清單 + 上移／下移按鈕調整），可用元素：封面、狀態圖示、文字、頻譜；每個元素可單獨開關。
- **雙行模式（「雙行版面」設定，`MediaPanel` 與切片組共用）**：
  - 封面：不顯示／左側跨兩行／右側跨兩行。
  - 第一行內容、第二行內容：各自從「狀態圖示 + 雙行第一行模板」「雙行第二行模板」「頻譜」「無」中選擇。
  - 範例：封面在左跨兩行，第一行顯示 `▶ 標題`，第二行顯示頻譜。
- 版面不足時的優先順序：先壓縮文字寬度（啟用跑馬燈），再縮減頻譜長條數，最後隱藏封面。

### 4.5 主視窗與工作列的狀態分離
同一個 Item 可能同時繪製於主視窗與工作列，兩者的 DPI、顏色、高度、跑馬燈位置都要分開保存：
- 以 `OnExtenedInfo(EI_DRAW_TASKBAR_WND, ...)` 判斷接下來繪製的是哪個視窗（【需實測 #4】確認宿主在每次繪製前都會呼叫）。
- DPI 以 `pApp->GetDPI(DPI_MAIN_WND / DPI_TASKBAR)` 取得。

### 4.6 主視窗切片拼接（`MediaPanelTop` / `MediaPanelBottom`）

#### 4.6.1 原理
插件依「雙行版面」設定繪製一張完整的雙行畫布，切成上下兩段，分別由上片與下片兩個項目顯示。使用者在皮膚中把兩片上下對齊擺放，看起來就是一個跨兩行的面板（例如封面在左側跨兩行、上行顯示標題、下行顯示頻譜），而主視窗其他監控項目維持原本高度。

#### 4.6.2 皮膚擺放要求
- 兩片的 `x` 相同、`width` 相同（容差 ±1 px），下片位於上片正下方：`Bottom.y ≥ Top.y + Top.h`。
- 兩片之間的間隙 `gap = Bottom.y − (Top.y + Top.h)`，上限為一個項目高度；超過上限視為未配對。
- `layout_l`（詳細模式）與 `layout_s`（精簡模式）都要各自擺放；README 附皮膚 XML 範例。

#### 4.6.3 配對偵測
- 宿主在同一次重繪中以同一個 `hDC` 繪製所有項目，因此各切片 `DrawItem` 收到的 `x, y, w, h` 可以互相比較（只需要相對位置，不依賴【需實測 #1】）。
- 每個視窗各自記錄兩片最近一次的矩形；兩片都在同一次重繪中被繪製且符合 4.6.2 條件時，判定為「已配對」。
- 配對狀態在每次重繪時重新判定，因此切換 `layout_l` / `layout_s`、更換皮膚或調整 DPI 都會自動更新。

#### 4.6.4 畫布渲染與同步
- **虛擬畫布**：寬度 = 切片寬度；高度依「間隙處理」設定：
  - **保留間隙**（預設）：`Top.h + gap + Bottom.h`，間隙所在的那段畫布不顯示，幾何比例正確（封面中間會出現一條細縫）。
  - **跳過間隙**：`Top.h + Bottom.h`，上下內容直接相接，看不出縫，但版面會略微壓縮。皮膚間隙為 0 時兩者相同。
- 畫布為帶透明度的 32-bit ARGB 點陣圖，背景全透明。每個切片先複製自己的宿主背景（C.1 第 2 步），再把畫布中屬於自己的那一段 alpha 混合上去。
- 畫布背景透明，文字一律使用 `AntiAliasGridFit`（灰階抗鋸齒），**不可使用 ClearType**，否則混合後會出現彩色鑲邊。
- **同一幀共用一張畫布**：每個視窗維護「本張畫布已被哪些切片使用」的集合。切片繪製時，若自己已在集合中（代表進入新的一次重繪）或幾何改變，就重新渲染畫布並清空集合；之後把自己加入集合。這樣不論宿主先畫上片還是下片，兩片都使用同一幀的頻譜與跑馬燈位置，不會上下錯開。
- **重繪**：C.4 的 `InvalidateRect` 以兩片矩形的聯集為範圍（含間隙）。
- 跑馬燈、字型縮放、封面尺寸都以整張畫布為準計算，例如封面邊長 = 畫布高度 − 安全邊距。

#### 4.6.5 未配對時的退路
- 只擺放其中一片、兩片未對齊、間隙過大，或切片被放在工作列時：
  - 上片：以單行方式顯示「雙行版面」第一行的內容（含小封面，若封面有開啟）。
  - 下片：以單行方式顯示「雙行版面」第二行的內容。
- 設定視窗的「版面」分頁顯示目前的配對狀態（已配對／未配對與原因），方便使用者調整皮膚。

---

## 5. 設定視窗（Win32 原生對話框）

### 5.1 開啟方式
| 入口 | 操作 | 備註 |
| :--- | :--- | :--- |
| 插件管理 | 右鍵主視窗 →「其他功能」→「插件管理」→ 選擇本插件 →「選項」；或「選項設定」→「常規設定」→「插件管理」 | 官方標準入口，呼叫 `ShowOptionsDialog` |
| 插件命令 | 右鍵選單中的「音訊視覺化設定…」 | 透過 `GetCommandCount` / `OnPluginCommand` 註冊；顯示位置【需實測 #6】 |
| 雙擊項目 | 在任一本插件 Item 上雙擊 | 可在設定中關閉（預設開啟）；開啟時會取代 TrafficMonitor 在該項目上的雙擊動作 |

- 三個入口共用同一個對話框；對話框已開啟時再次觸發只會將它帶到前景，不會重複開啟。
- 從「插件命令」或「雙擊」開啟並變更設定時，宿主不會收到 `OR_OPTION_CHANGED`。插件需自行觸發重繪；若寬度改變，宿主是否重新排版見【需實測 #5】。

### 5.2 對話框結構
- `DialogBoxParamW` 載入 DLL 自身資源（以 `__ImageBase` 取得 `HINSTANCE`），父視窗為 `hParent`，支援 Per-Monitor DPI。
- 以 Tab 控制項分頁，底部「確定」「取消」「套用」按鈕。
- **套用**：立即以原子方式替換目前設定（`std::shared_ptr<const Config>` 交換）並重繪，同時寫入設定檔。

| 分頁 | 內容 |
| :--- | :--- |
| **一般** | 雙擊開啟設定、重繪幀率、介面語言（自動／繁中／English）、自訂文字顏色（開關 + `ChooseColor`） |
| **媒體資訊** | 啟用文字；單行模板、雙行第一行模板、雙行第二行模板（每個編輯框旁有「插入佔位符」選單按鈕，點選即插入 `{title}` 等）；即時預覽（以目前媒體或範例資料套用模板）；無媒體提示文字；文字最大寬度；跑馬燈速度、停頓時間；封面開關與圓角半徑；狀態圖示開關與顏色來源 |
| **版面** | 選擇要設定的 Item；工作列雙行獨佔；版面模式；`MediaPanel` 單行元素順序與開關；「雙行版面」（封面位置、第一行／第二行內容分配，工作列與主視窗切片共用）；主視窗切片的間隙處理（保留／跳過）與目前配對狀態；內距與間距 |
| **頻譜** | 啟用頻譜；長條數（4–64）、寬度、間距、圓角、總寬度上限；增益、底噪 dB、Attack（ms）、Decay（ms）、頻段取值（最大值/RMS）；峰值點開關、保持時間、下落速度；色彩模式與顏色按鈕 |
| **閒置行為** | 閒置判定條件、靜音門檻（dBFS）、延遲秒數、閒置時的行為 |

### 5.3 設定檔
- 路徑：`pApp->GetPluginConfigDir()`（或 `EI_CONFIG_DIR`）下的 `AudioVisualizer.ini`；兩者都取不到時才退回 DLL 所在目錄。**不可假設 DLL 目錄可寫入**（TrafficMonitor 可能安裝在 Program Files）。
- 檔案編碼 UTF-16 LE 含 BOM。`WritePrivateProfileStringW` 只有在檔案**已存在且有 BOM** 時才會寫入 Unicode，因此建立新檔時要先自行寫入 BOM（`0xFF 0xFE`），再寫入設定值，中文模板才不會變成問號。
- 不存在時以預設值建立；讀取時所有數值做範圍檢查，非法值改回預設。
- 包含 `[AppNames]` 區段供使用者擴充 App 名稱對照。

---

## 6. 執行緒總覽

| 執行緒 | 公寓模型 | 職責 | 與 UI 的交換方式 |
| :--- | :--- | :--- | :--- |
| 宿主 UI 執行緒 | 宿主決定（STA） | `DrawItem`、`DataRequired`、設定對話框 | 只讀快照，不呼叫 WinRT/WASAPI |
| 媒體執行緒 | WinRT MTA | GSMTC 事件、封面解碼、App 名稱解析 | `mutex` + `MediaSnapshot` |
| 音訊執行緒 | COM MTA | WASAPI 擷取、FFT、平滑 | `mutex` + 雙緩衝 |
| 重繪執行緒 | 無 | 依幀率 `InvalidateRect` | 原子旗標 |

- 鎖的順序固定，UI 執行緒持鎖期間不得呼叫任何可能回呼或阻塞的 API。
- 所有背景執行緒的頂層都有 `try/catch(...)`，例外只記錄、不外拋。

---

## 7. 交付物

### 7.1 專案結構
```
TrafficMonitorAudioVisualizer/
├─ CMakeLists.txt
├─ AudioVisualizer.def
├─ include/PluginInterface.h        # 官方原檔，不修改
├─ src/
│  ├─ DllMain.cpp
│  ├─ Plugin.h / .cpp               # ITMPlugin 單例
│  ├─ Items.h / .cpp                # 6 個 IPluginItem
│  ├─ SliceCompositor.h / .cpp      # 主視窗切片配對偵測與共用畫布
│  ├─ Config.h / .cpp               # 設定載入、儲存、驗證
│  ├─ MediaSession.h / .cpp         # GSMTC
│  ├─ AppNameResolver.h / .cpp
│  ├─ TemplateEngine.h / .cpp
│  ├─ AudioCapture.h / .cpp         # WASAPI + 裝置通知
│  ├─ SpectrumAnalyzer.h / .cpp     # FFT 與頻段映射
│  ├─ Renderer.h / .cpp             # 雙緩衝繪圖、版面計算
│  ├─ RepaintScheduler.h / .cpp
│  ├─ OptionsDialog.h / .cpp
│  ├─ resource.h
│  └─ AudioVisualizer.rc            # 對話框、圖示、字串表、版本資訊
├─ third_party/kissfft/             # 含 LICENSE
├─ tests/                           # 模板引擎、頻段映射、設定驗證的單元測試
├─ docs/host-behavior.md            # 第 1.1 節第 3 步與第 8 節的實測結論
└─ README.md                        # 建置、安裝、使用說明
```

### 7.2 程式碼要求
- 所有模組完整實作，不得以 `TODO` 省略核心邏輯。
- 所有 Win32 / GDI / COM 資源以 RAII 包裝（`wil` 或自寫小型包裝，不引入大型相依）。

### 7.3 建置與安裝說明（README）
- CMake 設定、建置指令（x64 / x86）、產出 DLL 路徑。
- 放入 TrafficMonitor 的 `plugins/` 資料夾 → 重新啟動 → 在「顯示項目」或皮膚中啟用 Item。
- 皮膚 `plugin_map` 使用範例（6 個 Item ID），包含主視窗切片 `MediaPanelTop` / `MediaPanelBottom` 上下對齊擺放的完整 `layout_l` / `layout_s` 範例。
- 雙行顯示說明：工作列用 `MediaPanel` + 雙行獨佔；主視窗用切片組。
- 設定視窗的三種開啟方式。

---

## 8. 需實測項目與退路

以下行為官方 header 與 wiki 沒有保證，實作初期必須先以最小原型驗證，結論寫入 `docs/host-behavior.md`。

| # | 需確認的行為 | 驗證方式 | 不成立時的退路 |
| :--- | :--- | :--- | :--- |
| 1 | `DrawItem` 的 `x, y` 是否等於宿主視窗用戶區座標（`InvalidateRect` 需要） | 在 `DrawItem` 中記錄座標，與視窗實際位置比對 | 改為 `InvalidateRect(hwnd, nullptr, FALSE)` 整窗重繪，並降低預設幀率 |
| 2 | 工作列透明／Win11 模式下，GDI `BitBlt` 結果是否正確顯示（alpha 是否遺失） | 開啟工作列透明，觀察項目是否出現黑塊或消失 | 改用 `DrawItemEx` + `IPluginDrawer` 繪製 |
| 3 | `EI_*_TEXT_COLOR` 的字串格式；宿主是否在 `hDC` 上設定文字顏色 | 記錄 `OnExtenedInfo` 收到的字串與 `GetTextColor(hDC)` 的值 | 依 C.2 節的優先順序退回 `dark_mode` |
| 4 | 宿主是否在每次繪製前呼叫 `OnExtenedInfo(EI_DRAW_TASKBAR_WND)` | 同時顯示主視窗與工作列，記錄呼叫順序 | 以 `DrawItem` 的高度、`dark_mode` 與最近一次 `InvalidateRect` 的目標視窗推斷；仍無法區分時兩視窗共用狀態 |
| 5 | 寬度改變後宿主何時重新呼叫 `GetItemWidth` 並重新排版；寬度 0 是否留下空隙 | 執行時切換寬度，觀察版面 | 「收合」與「完全隱藏」改為保持寬度、只是不繪製，並在設定中說明 |
| 6 | 插件命令是否出現在右鍵選單、出現在哪個子選單 | 實際右鍵查看 | 只保留「插件管理」與「雙擊」兩種入口，並在 README 說明 |
| 7 | 宿主在高頻 `InvalidateRect` 下的 CPU 佔用 | 30/60 FPS 下觀察工作管理員 | 預設降為 30 FPS，60 FPS 標示為「高耗能」 |
| 8 | 主視窗的所有插件項目是否在同一次重繪中、以同一個 `hDC` 和同一座標系繪製（切片配對的前提） | 在兩片的 `DrawItem` 中記錄 `hDC`、矩形與時間戳 | 改由使用者在設定中手動填寫兩片的間隙值，配對只檢查兩片是否都有被繪製 |
| 9 | 宿主是否會只重繪其中一片（例如局部失效），導致上下片使用不同幀 | 觀察切片在動畫中是否出現上下錯位 | 重繪時一律失效兩片的聯集矩形（已是預設）；仍錯位時在單片重繪時沿用上一張畫布，不重新渲染 |
| 10 | 主視窗的皮膚背景圖在切片間隙處是否完整顯示（不被插件項目覆蓋） | 用有背景圖的皮膚測試「保留間隙」模式 | 無需退路，僅記錄結果 |
| 11 | 主視窗插件項目的寬度由皮膚的 `width` 還是 `GetItemWidth()` 決定 | 改變 `GetItemWidth()` 回傳值，觀察主視窗的 `w` 是否改變 | 本來就以 `DrawItem` 的 `w` 為準，只需在 README 說明主視窗寬度要在皮膚中調整 |

---

## 9. 品質與穩定性驗收

- **COM / WinRT**：UI 執行緒不初始化、不呼叫 WinRT；背景執行緒各自初始化。
- **資源洩漏**：連續執行 1 小時並頻繁切歌，工作管理員中宿主的 GDI 物件數與記憶體保持穩定。
- **情境測試**（皆不得崩潰、死結或卡住 UI）：
  - 沒有任何播放軟體／沒有音訊輸出裝置。
  - 播放中拔除耳機、切換藍牙裝置、在音效設定中變更預設裝置。
  - 快速連續切歌（每秒數次）、來源 App 關閉、多個播放來源同時存在。
  - 主視窗與工作列同時顯示；切換深色／淺色模式；在不同 DPI 的螢幕間移動。
  - 主視窗切片：正確對齊、只放一片、x 或寬度不一致、間隙為 0 與大於 0、切換 `layout_l` / `layout_s`、更換皮膚；確認配對與退路都正確，動畫上下不錯位。
  - 工作列 `MediaPanel` 開關雙行獨佔，版面即時切換。
  - 開啟設定對話框期間音訊裝置變更、媒體變更。
  - 關閉 TrafficMonitor 時能在 2 秒內正常結束（不因插件卡住）。
- **單元測試**：模板引擎（含巢狀、跳脫、空值）、頻段邊界計算、設定範圍驗證、切片配對判定與畫布分段計算（保留／跳過間隙）。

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
| | 跑馬燈速度 / 起點停頓 / 循環間距 | 30 px/秒 / 1.5 秒 / 24 px | 5–200 / 0–10 / 0–200 |
| 封面與圖示 | 封面 / 圓角 | 開啟 / 3 px | 0–20 |
| | 狀態圖示 / 顏色來源 | 開啟 / 跟隨文字顏色 | — |
| 版面 | 版面模式 | 自動 | — |
| | 雙行版面 | 封面左側跨兩行；第一行「狀態圖示 + 雙行第一行模板」；第二行「頻譜」 | — |
| | 切片間隙處理 | 保留間隙 | — |
| | 左右內距 / 元素間距 | 2 px / 4 px | 0–20 |
| | 工作列雙行獨佔 | 全部關閉 | — |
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

## 11. 建議實作順序

1. **宿主行為原型**：最小 DLL，一個會記錄 `DrawItem` 參數、`OnExtenedInfo` 呼叫和時間戳的 Item，外加切片兩片。完成第 8 節全部實測，寫入 `docs/host-behavior.md`，並依結果調整本規格。
2. **骨架**：CMake、`.def`、`.rc`、`ITMPlugin` 與 6 個 Item、設定檔載入／儲存。
3. **模組 B**：音訊擷取與頻譜分析，先以固定顏色繪製頻譜，驗證高幀率重繪。
4. **模組 A**：GSMTC、模板引擎（附單元測試）、App 名稱解析、封面。
5. **模組 C 與第 4 節**：完整渲染、單行與雙行版面、工作列雙行獨佔、主視窗切片拼接。
6. **第 5 節**：設定對話框與三種開啟方式。
7. **第 9 節**：穩定性與情境驗收、README。
