# 宿主行為紀錄（規格第 1.1 節第 3 步、第 8 節）

- 閱讀的原始碼：`zhongyang219/TrafficMonitor`，tag **V1.86**，以及 master `930f175`（2026-09-27）。
- 實測環境：TrafficMonitor **1.86 x64 Lite**、Windows 11 26200。
- 探測原型：`prototype/Probe.cpp`，記錄檔寫在 `<插件設定目錄>\AudioVisualizerProbe.log`。

狀態欄位的意思：**原始碼**＝已從原始碼確認；**待實測**＝需要用探測原型實際驗證；**已實測**＝已經實際驗證（附記錄檔摘錄）。

---

## 0. 版本相容性（規格 v2 沒有考慮到）

| | V1.86（最新正式版，你目前用的版本） | master（尚未發布） |
| :--- | :--- | :--- |
| `ITMPlugin` API | **7** | 8 |
| `IPluginItem::IsDoubleLineExclusive` | **不會被呼叫** | 會呼叫 |
| `IPluginItem::DrawItemEx` | **不會被呼叫** | 會呼叫 |
| `ITrafficMonitor::GetAPIVersion()` | **0** | 1 |
| `GetMainWindowHwnd` / `GetTaskbarWindowHwnd` | **vtable 中沒有這兩個函式** | 有 |

- 用 master 的 `PluginInterface.h` 編譯的插件可以在 1.86 上載入：新函式都加在 vtable 尾端，而宿主呼叫新函式前都會檢查 `plugin->GetAPIVersion() >= N`。
- **在 1.86 上呼叫 `pApp->GetMainWindowHwnd()` 會讀到 vtable 範圍外的位址而當機。** 呼叫前必須先檢查 `pApp->GetAPIVersion() >= 1`（header 註解有要求，規格沒有寫）。
- 1.86 沒有這兩個 API 時，取得視窗控制代碼的退路：依視窗標題搜尋本行程的視窗。主視窗標題是 `TrafficMonitor`（`APP_NAME`），工作列視窗標題是 `TrafficMonitorTaskbarWindow`（`TASKBAR_WINDOW_NAME`），原始碼中工作列視窗會嘗試透過 `SetParent` 成為 `Shell_TrayWnd` 的子視窗（`TaskBarDlg.cpp:999,1017`），但 **實測在 Win11 上它是由主視窗擁有的頂層視窗**（`GetParent` 回傳主視窗），所以搜尋時頂層視窗和 `Shell_TrayWnd` 的子孫都要檢查。原型的 `FindOwnWindowByTitle` 兩者都會檢查，實測兩個視窗都找得到。
- **在 1.86 上取得雙行高度的替代方法**（不需要 API 8）：
  - 工作列項目數為奇數時，**最後一個項目會跨兩行**（V1.86 `TaskBarDlg.cpp` ShowInfo：`item_count % 2 == 1 && index == item_count - 1` → `item_rect.bottom = TASKBAR_WND_HEIGHT`），master 也保留這個行為。
  - 「水平排列」模式下，每個項目的高度都是視窗全高（工作列高度的 2/3）。

### 0.1 已實測（2026-12-09，1.86 x64 Lite，Win11）
- 插件正常載入，`ITrafficMonitor::GetAPIVersion()` = **0**，`TrafficMonitor version=1.86`。
- `EI_CONFIG_DIR` 在 `OnInitialize` **之前** 送達；`GetPluginConfigDir()` 與它相同，都是 `<TrafficMonitor.exe 目錄>\plugins\`（可攜版，可以寫入）。
- **`DataRequired` 在宿主的監控背景執行緒呼叫，不是 UI 執行緒**（V1.86 `TrafficMonitorDlg.cpp`：`MonitorThreadCallback` → `DoMonitorAcquisition` → `DataRequired`），間隔約 1 秒。`OnInitialize`、`OnExtenedInfo`、`DrawItem` 則在 UI 執行緒。
  - 影響規格 §2.2：「`GetTooltipInfo` 回傳的字串只在 `DataRequired` 中更新，所以指標有效」**不成立**：UI 執行緒可能正在讀取時字串被重新配置。Tooltip 字串要改在 UI 執行緒更新（例如在 `DrawItem` 或 `GetTooltipInfo` 本身中，從快照重建），或用不會重新配置的雙緩衝。
  - `DataRequired` 中仍不能做阻塞工作，因為它會拖慢宿主取得監控資料。
- `GetDPI()` 在 `OnInitialize` 時回傳 96，幾秒後變成 120（實際的 125% 縮放）→ DPI 不能在初始化時快取，要在每次繪圖時讀取。
- 主視窗與工作列視窗的擴充樣式都是 `0x00090080`（`WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT`）。

### 0.2 第二輪實測（2026-12-09，工作列，GDI 繪圖模式、不透明背景）
- **1.86 的雙行**（使用者實測）：只有「項目數為奇數且排在最後一個」時才會跨兩行；夾在其他項目之間或項目數為偶數時沒有作用，與原始碼一致。
- **切片在工作列上也能配對**：非水平排列時，工作列把項目兩兩排成一欄（上、下）。`AVSliceTop` 排在上行、`AVSliceBottom` 緊接在它後面時，兩片會落在同一欄：實測 `top=(380,0 200x19)`、`bottom=(380,20 200x20)`，`gap=1`，寬度相同。**這是 1.86 上不受「最後一個／奇數」限制的雙行做法。**
- **工作列每次重繪都會建立新的記憶體 DC**（每幀的 hDC 都不同；`GetObjectType` = `OBJ_MEMDC`，選入的是 590x40、32 bpp 的 DDB）。配對判斷 **不能比對 hDC**。原型第一版就是因為比對 hDC，讓先畫的上片一律判定為未配對（畫出完整小圓），下片判定為已配對（畫出大圓的下半），造成圓形與掃描線不連續；已修正為只比對幾何位置與幀號，並讓同一幀的所有項目使用同一個動畫時間。
- GDI 模式下背景像素的 alpha 全為 0（`alpha[0:true ...]`），與 §2 一致。
- 文字顏色：`EI_LABEL_TEXT_COLOR` = `EI_VALUE_TEXT_COLOR` = `"16777215"`（白），hDC 的文字顏色也是 `#FFFFFF`，字型是 hDC 上的 `Microsoft YaHei UI`、`lfHeight=-13`。工作列白字時 `dark_mode=true`。
- 每次工作列繪製前都有 `EI_DRAW_TASKBAR_WND="1"`，所有繪製都被正確歸到工作列（#4 已實測）。
- `GetItemWidth` 對每個項目 **每秒呼叫一次**（#5 已實測）；切換寬度 120 → 60 → 0 → 120 後會重新排版。
- 插件命令可以從工作列項目的右鍵選單執行，`OnPluginCommand` 收到的 `hWnd` 是工作列視窗（#6 已實測）。
- **重繪頻率**（#7 部分）：沒有插件失效時，宿主本身每秒約重繪工作列 **9.2 次**。插件以 10 FPS 失效時，實際繪製變成約 **19 次/秒**：插件的 `InvalidateRect` **不會和宿主的 100 ms 計時器合併**，而是疊加上去。設定 30 FPS 那段的測量只有部分時間，60 FPS 只維持了約 2.6 秒，數字不能採用，需要重測，同時觀察 CPU。

---

### 0.3 第三輪實測（2026-12-09，工作列）
- **切片配對修正後**：工作列切片從頭到尾都維持 `PAIRED (gap=1)`，沒有再出現已配對、未配對交替的情況。使用者確認圓形跨兩片連續、紅色掃描線上下對齊。
- **重繪頻率與 CPU**（#7 已實測）。各設定穩定後的 5 秒平均：

  | 插件設定 | 插件失效次數／秒 | 實際繪製次數／秒 |
  | :--- | :--- | :--- |
  | 0（只靠宿主） | 0 | 9.2 |
  | 10 FPS | 9.9–10.0 | 18.9–19.2 |
  | 30 FPS | 29.5–29.7 | 38.3–38.9 |
  | 60 FPS | 58.3–58.6 | 66.3–67.6 |

  實際繪製次數 ≈ 宿主的 9.2 次 + 插件失效次數，再次確認兩者不會合併。高精度可等待計時器可以穩定達到 60 FPS。使用者觀察到 30、60 FPS 下 **CPU 使用量沒有明顯問題**（工作列只有 2 個切片，未量化）。
- **透明背景**：使用者確認畫面正常，沒有黑塊或鑲邊。但記錄檔顯示這段期間仍然是 **GDI 模式**（`alpha[0:true 1:false ...]`，記憶體 DC＋DDB），也就是 color key 透明（設定檔中 `task_bar_back_color = 1`、`transparent_color = 1`）。原因是 1.86 的 `disable_d2d` 預設為 `true`：只有在「任務欄設定 → 渲染設定」選擇 Direct2D，**並且**勾選背景透明、**不勾選**「根據工作列顏色自動設定背景色」時，才會使用 D2D（V1.86 `TaskBarDlg.cpp:495-507`、`TrafficMonitor.cpp:276`）。
  - 結論：GDI color key 透明模式下沒有問題（color key 是 `RGB(1,0,0)`，接近黑色，在深色工作列上看不出抗鋸齒邊緣混到 key 色）。淺色工作列下邊緣可能偏暗，有需要再測。
  - D2D 模式：見 §0.5（後來已實測通過）。

---

### 0.4 第四輪實測（2026-12-09，主視窗切片皮膚）
- **實際測到的是精簡版面 `layout_s`（間隙 0）**：設定檔中 `show_cpu_memory = false`，代表主視窗右鍵選單的「顯示更多資訊(&C)」沒有勾選，所以使用的是 `layout_s`。勾選後才會換成 `layout_l`（間隙 2）。`layout_l` 尚未測試。
- **配對**：主視窗正式繪製時一直維持 `PAIRED (gap=0)`，繪製順序固定是 SliceTop → SliceBottom，同一幀（#8 已實測）。30 FPS 時主視窗實際繪製約 30.6 次/秒（宿主本身只有約 1 次/秒）。
- **BMP 皮膚**：hDC 是 `OBJ_MEMDC`，選入 300x48、32 bpp 的 DDB，背景 alpha 全為 0（與工作列 GDI 模式相同）。
- **PNG 皮膚**：同樣是 `OBJ_MEMDC` + 32 bpp DDB，但 **背景 alpha 是皮膚的實際 alpha**：`alphaCounts[400,0,0,3200]` 正好是切片區內的完全透明帶（20 欄 × 20 列 = 400 個 alpha 0 像素），其餘是 235 或 110。確認 §2 的表格：PNG 皮膚的 DC 保有真實 alpha，`BitBlt` 複製進來的 alpha 也正確。
- **跨 DPI 螢幕**：主視窗移到 125% 螢幕時，`DrawItem` 收到的矩形依 DPI 放大（`x=7 y=5 w=225 h=25`、下片 `y=30`），配對仍然成立；移回 100% 螢幕後恢復 `180x20`。此時 `GetDPI(main)=96`、`GetDPI(taskbar)=120`，**兩個視窗的 DPI 可能不同**，要分別取得（規格 4.5 已有要求）。
- **皮膚預覽**：開啟「更換皮膚」對話框時，記錄到 `OBJ_DC`（hdcType=3）、選入 512x436 點陣圖的 DC，預覽中 `layout_s` 畫在 y=86/106、`layout_l` 畫在 y=6/28，`AVProbe` 畫在 y=50。配對狀態因此在「間隙過大」「下片不在上片下方」「已配對」之間來回切換，證實上面「預覽會汙染主視窗狀態」的推論。**可以用 `GetObjectType(hDC) == OBJ_DC` 或 hDC 所屬視窗不是主視窗，來辨識並排除預覽繪製。**
- **畫面確認**（使用者目視）：BMP 與 PNG 皮膚、精簡版面下，圓形跨兩片連續，紅色掃描線上下對齊；PNG 皮膚中文字經過完全透明帶與半透明帶時都看得到，圓形與文字邊緣沒有黑邊。結論：§2 的「複製背景 → PARGB 合成 → 寫回」在主視窗兩種皮膚上都正確，PNG 皮膚不需要另外處理 alpha。

### 0.5 工作列 D2D 模式（2026-12-09）
- 設定：`disable_d2d = false`、`taksbar_transparent_color_enable = true`、`auto_set_background_color = false`。
- 記錄：工作列 `DrawItem` 的 hDC 是 `OBJ_MEMDC`，選入的是 **DIB section**（`dib=true`，365x40 / 405x40、32 bpp），背景像素 **alpha 全為 1**（`alphaCounts[0,3800,0,0]`），與 §2 原始碼分析的 GDI 互通層完全一致。
- 畫面：使用者確認切片、文字、半透明方塊都正常，沒有黑塊或彩色鑲邊。
- 結論：「複製背景 → PARGB 合成 → 寫回」在工作列 GDI、工作列 D2D、主視窗 BMP、主視窗 PNG 四種繪圖目標上都正確。**不需要 `DrawItemEx`。**

### 0.6 正式插件步驟 3：重繪頻率與 CPU（2026-12-09）
- 環境：正式插件（6 個項目，佔位圖樣 + 即時頻譜）與探測原型同時載入，主視窗皮膚沒有放本插件的項目（主視窗 0 fps）。統計來自插件每 5 秒的除錯輸出。
- WASAPI loopback：預設裝置混音格式 48000 Hz / 2 ch / float32。
- **播放中（目標 30 FPS）**：工作列實際 37.7–38.6 fps、插件補發 29.3–29.6 次/秒，與 §0.3 的探測結果一致。
- **暫停後**：數秒內進入閒置，補發降為 0，工作列回到宿主本身的 9.0–9.2 fps（「只在需要動畫時才觸發」成立）。
- **CPU（TrafficMonitor 整個行程，單核百分比）**：無聲時約 7–9.5%，播放中約 22–27%。插件本身每幀繪製 6 個項目約 0.93 ms（其中頻譜長條約 0.12 ms，其餘大多是佔位文字的 GDI+ `DrawString`），38 fps 下約 3.5%；頻譜分析每次約 37 µs，每秒 100 次約 0.4%。**其餘增加的部分是宿主每次重繪都重畫整個工作列視窗的成本**，與插件繪製的內容無關。第 9 節長時間驗收時再以 15 / 30 / 60 FPS 量化比較。

### 0.7 正式插件步驟 4：媒體資訊（2026-12-09）
- GSMTC 在插件自己的 WinRT MTA 執行緒上正常運作；載入宿主後沒有任何 WinRT 錯誤記錄。快照變更時喚醒重繪執行緒，靜止狀態下也會補發一次 `InvalidateRect`（統計中的 invalidate 0.2/s），文字與封面不必等宿主下一次重繪。
- 實測來源 App：`Metrolist.Desktop`。`AppInfo::GetFromAppUserModelId` 查不到，`shell:AppsFolder\Metrolist.Desktop` 查得到「Metrolist」，因此在 A.3 第 2 步加上這個退路。封面 256×256（解碼上限），沒有曲目編號（0/0）。
- **播放狀態事件不可靠**：在 Metrolist 上連續播放／暫停約 1 分鐘、38 次狀態變更中，有 3 次是事件到了但當下讀到的仍是舊狀態（例如事件後讀到 Playing，0.5 秒後才變成 Paused），之後就沒有下一個事件，圖示會停在舊狀態。因此改成有工作階段時每 500 ms 重讀一次 `GetPlaybackInfo()` 作為退路（狀態沒變不觸發重繪），使用者確認圖示都能跟上。
- **重新啟動宿主**：主視窗是隱藏的，`Process.CloseMainWindow()` 無效；`FindWindow(NULL, "TrafficMonitor")` 只比對標題，可能找到其他同名視窗（例如開在 TrafficMonitor 資料夾的檔案總管）。要把 `WM_CLOSE` 送到該行程自己的、類別名稱為 `TrafficMonitor_*` 的頂層視窗，0.06 秒內結束。已在執行時再啟動一次會出現「已在執行」的對話框。

### 0.8 步驟 7：長時間資源穩定性（2026-12-10）
- 條件：1.86 x64 Lite、工作列顯示插件項目、預設 30 FPS、單曲循環持續播放；探測原型 DLL 同時載入。22:42–23:42 每 30 秒取樣一次 TrafficMonitor 行程（120 筆）。
- **GDI 物件 128–131（開始與結束都是 128，峰值 133 不變）**、USER 物件 75–79、控制代碼 811–838（開始 813、結束 820，沒有持續增加）、執行緒 16–24、私有記憶體 70.2–72.3 MB（開始 71.7、結束 72.2）。**沒有洩漏趨勢。**
- CPU：整個行程平均約為單核的 15.5%，與 §0.6 播放中的測量一致。
- 未涵蓋：這段時間是單曲循環，沒有「頻繁切歌」，切歌情境改在情境測試中進行。
- 播放中對宿主送 `WM_CLOSE`，**103 ms 內結束**（§9 要求 2 秒內）。

### 0.9 步驟 7：頻繁切歌、來源關閉與多來源（2026-12-11）
- 工具：`tools/FakeMediaSource`（CMake 選項 `-DAV_BUILD_TOOLS=ON`）。用 `ISystemMediaTransportControlsInterop::GetForWindow` 為隱藏視窗取得 SMTC，以 `DisplayUpdater` 發布標題、演出者、專輯、專輯演出者、曲目編號、類型與封面，並設定 `PlaybackStatus`，不播放聲音。每個視窗用 `PKEY_AppUserModel_ID` 設定自己的 AUMID，所以一個行程開多個視窗，GSMTC 也會看到多個工作階段。`--scenario list` 會列出 GSMTC 目前看到的工作階段，用來驗證。
  - 測試資料長短交替：短字、需要跑馬燈的長英文和長中文、emoji（含 ZWJ 序列）、CJK 擴充 B、RTL、Tab、空字串。封面輪流使用不同顏色與尺寸的 BMP（128²、64²、256²、300×120、90×240、900×900、1×1），也有沒有封面和內容不是圖片的情況。
  - 實測：行程結束後工作階段立刻消失。行程內釋放 SMTC 並銷毀視窗後，工作階段也會消失，重新建立後再出現（churn 情境）。
- 條件：1.86 x64 Lite、工作列顯示插件項目、重繪 15 FPS（使用者設定）、沒有聲音（頻譜一直是靜止狀態）；探測原型 DLL 同時載入。測試前重新啟動宿主。03:32–04:27 每 30 秒取樣一次 TrafficMonitor 行程，並用 `SendMessageTimeout(WM_NULL, SMTO_ABORTIFHUNG, 5 s)` 量測 UI 執行緒的回應時間。測試期間沒有其他 GSMTC 來源（Metrolist 沒有執行）。

| 階段 | 時間 | 內容 | GDI | USER | 控制代碼 | 執行緒 | 私有記憶體 MB | CPU（單核） |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 基準 | 2 分 | 沒有媒體來源 | 136 | 73–82 | 818–874 | 19–30 | 71.1–73.8 | 6.3% |
| 快速切歌 | 32 分 | 每秒 5 首，每首都換文字與封面，共 9,323 次 | 136–139（開始 136、結束 137） | 78–82 | 821–841（03:41 之後 836–841） | 19–28 | 71.5–78.8（03:41 之後 74.0–74.8，只有一筆 78.8） | 18.2% |
| 狀態快速切換 | 4 分 | 每秒 8 次，在播放、暫停、停止、Changing 之間切換，共 1,676 次 | 136 | 76–80 | 817–847 | 17–24 | 72.5–74.9 | 9.8% |
| 來源關閉與重開（行程內） | 5 分 | 每秒 5 次變更，每 6 秒關閉所有 SMTC、2 秒後重建，共 37 次 | 136–139 | 80 | 842–855 | 23–25 | 73.7–75.2 | 14.6% |
| 來源強制結束 | 4 分 | 啟動來源、2–6 秒後 `TerminateProcess`、0.5–2.5 秒後再啟動，共 44 次 | 136–137 | 80–82 | 851–859 | 23–25 | 74.2–75.4 | 14.4% |
| 多個來源 | 5 分 | 3 個行程、4 個工作階段（AVTest.MultiA.1／.2、MultiB、MultiC），各自每秒 3–6 次變更 | 136–151（見下方說明） | 84–86 | 879–897 | 27–30 | 74.7–75.4 | 15.7% |
| 閒置 | 3 分 | 所有來源都結束 | 151 | 74–83 | 802–877 | 12–28 | 74.0–74.5 | 7.1% |

- **沒有崩潰，UI 沒有卡住**（回應時間最長 13 ms），**資源沒有持續增加的趨勢**。快速切歌 32 分鐘、9,323 次切換中，GDI 從頭到尾維持在 136–139，控制代碼與私有記憶體在前 7 分鐘略為上升後就持平。執行緒數的變動來自 GSMTC 與 WinRT 的執行緒集區，來源全部結束後降到 12。
- **GDI 136 → 151**：發生在 04:19–04:20，也就是多來源階段中第一次開啟設定視窗時（用來看診斷資訊），之後維持在 151，與切歌無關。另外開關設定視窗 4 次：開著時 212，關閉後每次都回到 151。因此這是第一次開啟時一次性建立、之後重複使用的 GDI 物件（通用控制項和佈景主題的快取），不是每次開啟都會洩漏。重新啟動宿主後回到 136。
- **CPU**：快速切歌 18.2% 比 §0.8 持續播放的 15.5% 高，因為每秒 5 次文字和封面變更都會觸發重繪，長標題也會啟動跑馬燈。狀態切換只重畫圖示，所以只有 9.8%。
- **畫面確實跟著切換**：截圖確認工作列項目會跟著換封面（不同顏色、無封面時的音符圖示、非正方形封面置中裁切）、狀態圖示（▶ ⏸ ■）和文字（長文字跑馬燈、中文、CJK 擴充 B）。來源關閉期間會變成無媒體的顯示，重建後在下一次變更時恢復。多來源時，Windows 選 `AVTest.MultiB` 作為目前工作階段，插件跟著顯示 MultiB，設定視窗「一般」分頁的診斷資訊在開著的時候也會即時更新（`Media: AVTest.MultiB · Playing · …`），所以「開啟設定對話框期間媒體變更」的情境也一併確認了。哪個工作階段是「目前工作階段」由 Windows 決定，插件只讀 `GetCurrentSession()`，不自己選。
- **結束**：測試後在來源每秒切換 2 次時送 `WM_CLOSE`，**67 ms 內結束**；4 個來源同時切換（其中一個不斷關閉、重開）時送 `WM_CLOSE`，**72 ms 內結束**。
- 觀察到但不算 bug（沒有修改）：
  - 標題中的 Tab 字元畫不出來（`Tab\tand   spaces` 顯示成 `Taband   spaces`），連續空白有保留。真實的媒體標題很少有 Tab。
  - emoji 以單色字形顯示（GDI 文字繪製不支援彩色字型），這是已知限制。
  - 來源剛關閉時，工作列項目有時會短暫只剩音符圖示，之後才縮成無媒體的寬度：項目寬度要等宿主下一次重新查詢才會更新。

## 1. 第 8 節各項結論

| # | 項目 | 狀態 | 結論 |
| :--- | :--- | :--- | :--- |
| 1 | `DrawItem` 的 `x, y` 是否為視窗用戶區座標 | 工作列已實測（§0.3：以項目矩形 `InvalidateRect` 確實觸發重繪） | **是。** 工作列：繪圖緩衝區涵蓋整個視窗，`draw_rect.MoveToXY(0,0)`，項目矩形就是用戶區座標（`TaskBarDlg.cpp:91-193`）。主視窗：`DrawInfo` 的矩形原點是 (0,0)，`DrawItem(…, layout_item.x, layout_item.y, …)`（`SkinFile.cpp:563,693`）。可以直接用 `InvalidateRect(hwnd, &itemRect, FALSE)`。 |
| 2 | 透明工作列下 GDI `BitBlt` 的 alpha | 已實測（§0.3–§0.5） | 見 §2。結論：沿用「複製背景 → PARGB 合成 → 寫回」，**不改用 `DrawItemEx`**。 |
| 3 | 文字顏色字串格式；hDC 是否設定文字顏色 | 工作列已實測（§0.2） | 格式是 **十進位 `COLORREF`**（`std::to_wstring(COLORREF)`，0x00BBGGRR），例如白色是 `"16777215"`。主視窗只送 `EI_VALUE_TEXT_COLOR`，並且會對 DC 呼叫 `SetTextColor(cl)` 和 `SetBkMode(TRANSPARENT)`。工作列兩種都會送；但沒有勾選「每個項目分別指定顏色」時，宿主送出的 VALUE 其實是 **label 的顏色**（`TaskBarDlg.cpp:348-353`，宿主的 bug）。 |
| 4 | 每次繪製前是否呼叫 `EI_DRAW_TASKBAR_WND` | 工作列已實測（§0.2） | **是。** 兩個視窗在畫每個插件項目之前，都會先呼叫 `OnExtenedInfo(EI_DRAW_TASKBAR_WND, "0"/"1")`（`SkinFile.cpp:681`、`TaskBarDlg.cpp:357`）。可以用它可靠地區分視窗，不需要退路。 |
| 5 | 寬度改變後何時重新排版；寬度 0 | 工作列已實測（§0.2） | 工作列：`OnTimer` **每秒**呼叫一次 `CalculateWindowSize()`，也會重新讀取 `GetItemWidth` 與 `IsDoubleLineExclusive`；視窗尺寸改變時會呼叫 `WidthChanged()` 重新定位（`TaskBarDlg.cpp:1259,948`）。因此寬度與雙行獨佔變更 **最多 1 秒就會生效，不需要重新啟動**。寬度 0 的項目仍然會佔用一個 `item_space` 間隙，非水平排列時也仍然會和另一個項目配成一欄。主視窗：**完全不使用 `GetItemWidth`**（見 #11）。 |
| 6 | 插件命令出現在哪裡 | 工作列已實測（§0.2） | 在 **本插件的項目上按右鍵** 時，命令會加到右鍵選單的「插件」子選單（主視窗 `TrafficMonitorDlg.cpp:2092`、工作列 `TaskBarDlg.cpp:1118`），插件管理對話框的右鍵選單也有（`PluginManagerDlg.cpp:228`）。在非本插件項目上按右鍵時不會出現。 |
| 7 | 高頻 `InvalidateRect` 的 CPU 佔用 | 工作列已實測（§0.3） | 宿主本身就會 **每 100 ms 失效一次工作列視窗**（`TASKBAR_TIMER`，`TrafficMonitorDlg.cpp:1180,2023`），等於基本 10 FPS。主視窗只在監控計時器觸發時重繪（預設 1 秒）。每次 `WM_PAINT` 都會 **重繪整個視窗的所有項目**，工作列 D2D 模式還要跑完整條 D3D/D2D 管線，所以每一幀的成本是「整個視窗」，不只是本插件。 |
| 8 | 主視窗所有插件項目是否同一次重繪、同一 hDC、同一座標系 | 已實測（§0.4） | **是。** `CSkinFile::DrawItemsInfo` 在一次呼叫中，用同一個記憶體 DC 依序畫完所有項目，座標都相對於視窗原點（`SkinFile.cpp:618-712`）。工作列也一樣。 |
| 9 | 是否只重繪其中一片 | 原始碼 | **不會。** 失效區域只影響最後貼到螢幕的裁切範圍；每次 `OnPaint` 都會呼叫完整的 `DrawInfo` / `ShowInfo`，重畫所有項目。上下片一定使用同一幀。 |
| 10 | 間隙處的皮膚背景是否完整 | 間隙 0 已實測（§0.4）；間隙 > 0 待實測 | 會先畫完整張背景圖（`DrawBitmap` / `DrawImage` 填滿整個版面），再畫各項目；插件不畫的地方保留背景。 |
| 11 | 主視窗寬度由誰決定 | 原始碼 | **由皮膚的 `width` 決定**（`layout_item.width`，會依 DPI 縮放，`SkinFile.cpp:29,693`）。主視窗完全不會呼叫 `GetItemWidth()`。 |

### 其他從原始碼確認的行為
- **皮膚 XML 的 `<plugin_map>` 必須寫在 `<layout>` 之前**：1.86 依文件順序解析根節點的子元素，解析 `<layout>` 時才會用 `m_plugin_map` 把節點名稱對應到插件項目 ID（V1.86 `SkinFile.cpp` `LayoutFromXmlNode`）。順序寫反時，插件項目不會出現，而且不會有任何錯誤訊息。官方皮膚教學沒有寫到 `plugin_map`。格式：`<plugin_map><節點名>插件項目ID</節點名></plugin_map>`，版面中用 `<節點名 x= y= width= align= show="1"/>`；皮膚中沒有寫到的項目預設不顯示。
- **皮膚清單只在 TrafficMonitor 啟動時掃描一次**（`CSkinManager::Init`，`TrafficMonitorDlg.cpp:1063`）：新增皮膚資料夾後要重新啟動，才會出現在清單中。
- **「更換皮膚」對話框的預覽也會呼叫插件的 `DrawItem`**，而且前面同樣送 `EI_DRAW_TASKBAR_WND="0"`（`SkinFile.cpp:522-534`，`DrawPreview`）。預覽畫在對話框的 DC 上，座標是預覽圖中的位置，還會依序畫 `layout_s` 和 `layout_l` 兩份版面。正式實作中，預覽的繪製 **不能更新主視窗的切片配對狀態和重繪矩形**；可以用「同一幀中同一項目出現兩次」或 hDC 所屬的視窗來辨識預覽。原型沒有處理這種情況，所以開著皮膚對話框時記錄檔裡的主視窗配對資訊不可信。
- **`dark_mode` 的計算方式兩個視窗不同**：工作列是「背景亮度 < 128」；主視窗是 `(R+G+B)/2 >= 128`，用的是 **文字顏色**，而且除以 2 而不是 3（宿主的 bug）。結論：`dark_mode` 只能當作最後的退路，不能當作可靠的訊號。
- **master 會先呼叫 `DrawItem`，再呼叫 `DrawItemEx`**，而且不看 `DrawItemEx` 的回傳值（`TaskBarDlg.cpp:368-391`、`SkinFile.cpp:693-695`）。header 和規格 C.1 都假設「`DrawItemEx` 回傳 `true` 時就不畫 `DrawItem`」，這是錯的：兩個都實作的話會畫兩次。
- 雙擊：`OnMouseEvent(MT_DBCLICKED)` 回傳非 0 時，宿主會跳過自己的雙擊動作（`TaskBarDlg.cpp:1218`、`TrafficMonitorDlg.cpp:2676`）。
- `DataRequired` 在監控背景執行緒呼叫（`TrafficMonitorDlg.cpp:1560`，見 §0.1，已實測）。
- 工作列的 `GetItemWidth` 縮放用的是 `theApp.DPI()`，也就是 **主視窗的 DPI**，不是工作列 DPI（`PluginManager.cpp:230`）。兩個螢幕 DPI 不同時，工作列寬度可能有誤差；可以改用 `GetItemWidthEx(hDC)` 自行計算來避開。
- 主視窗使用 PNG 皮膚時是分層視窗（`UpdateLayeredWindow`），宿主自己也是靠 `Invalidate()` → `OnPaint` → `UpdateLayeredWindow` 更新畫面，所以 `InvalidateRect` 對它有效。

---

## 2. 繪圖目標的 alpha 語意（#2 詳細）

| 視窗／模式 | `DrawItem` 收到的 hDC | 背景像素的 alpha | 宿主如何使用 alpha |
| :--- | :--- | :--- | :--- |
| 工作列 GDI（`RenderType::DEFAULT`） | 整個視窗大小的雙緩衝記憶體 DC，已用 `back_color` 填滿 | 通常是 0（GDI 寫入） | 忽略 alpha。透明工作列在這個模式下靠 color key 實現 → **抗鋸齒邊緣可能帶有 key 色的鑲邊**（待實測） |
| 工作列 D2D（`D2D1` / `D2D1_WITH_DCOMPOSITION`，Win10/11 透明） | GDI 互通層：整個視窗大小的 32-bit DIB，**預先填成 `0x01000000`（alpha = 1）** | 1 | 合成前先經過著色器：alpha == 1/255 → 完全透明（插件沒畫到的地方）；alpha == 0 → 視為不透明（GDI 畫的）；其他值 → 當作預乘 alpha 直接使用。另外 `DrawText*` 被掛鉤改成 D2D 繪製（`TaskBarDlgDrawCommon.cpp:392-419,1903-1930`） |
| 主視窗 BMP 皮膚 | 雙緩衝記憶體 DC，已畫好背景圖 | 不定 | 忽略 alpha |
| 主視窗 PNG 皮膚 | 32-bit 相容點陣圖，已用 GDI+ 畫好背景 | 背景圖的實際 alpha | `UpdateLayeredWindow(ULW_ALPHA)`；宿主會把「畫項目前不透明、畫完後變透明」的像素修正回不透明（`DrawCommonHelper::FixBitmapTextAlpha`） |

**採用的繪圖方式（原型已實作）**：`BitBlt` 把目標區域複製到自己的 32-bit DIB → 用 `Gdiplus::Bitmap(PixelFormat32bppPARGB)` 包住同一塊記憶體，以 GDI+ 預乘 alpha 合成 → 一次 `BitBlt` 寫回。
- D2D 模式：沒畫到的像素保持 alpha = 1（透明），畫到的像素帶有正確的預乘 alpha → 抗鋸齒邊緣能和真正的工作列背景正確混合。
- **絕對不能把要透明的像素寫成 alpha = 0**（例如先清成 0 再畫）：著色器會把 alpha = 0 當成不透明，結果變成黑塊。
- PNG 皮膚：保留並正確更新 alpha，畫在皮膚透明區上的內容也看得到。
- 規格 C.1 原本寫的「`Graphics` 直接建立在 hDC 上」無法控制 alpha，應改成上面這個做法。

---

## 3. 對規格 v2 的修訂建議

1. **§1.2 / §2**：目標宿主改寫成「1.86（API 7）為最低版本，API 8 功能依執行期偵測啟用」。所有 `ITrafficMonitor` 的 API 1 函式都要先檢查 `pApp->GetAPIVersion() >= 1`；不符合時用 §0 的標題搜尋退路。
2. **§4.1.1 工作列雙行**：API 8 用 `IsDoubleLineExclusive`。1.86 有兩種做法：(a) **切片組**（`MediaPanelTop` 排在上行、`MediaPanelBottom` 緊接在後，見 §0.2，位置不受限制，建議作為主要做法）；(b) `MediaPanel` 排在最後一個且項目數為奇數，或使用水平排列。規格原本寫「切片放在工作列時一律以單行模式顯示」要刪掉，改成工作列也做配對偵測。版面模式「自動」本來就依實際高度判斷，不需要另外處理。
3. **§C.1 備用路徑**：刪除「`DrawItemEx` 回傳 `true` 就取代 `DrawItem`」的設計，`DrawItemEx` 不覆寫（或固定回傳 `false` 且不畫任何東西）。alpha 改用 §2 的 PARGB 合成。
4. **§C.2 文字顏色**：明確寫出格式是十進位 `COLORREF`；工作列優先使用 `EI_VALUE_TEXT_COLOR`，但要知道沒有分別指定顏色時它其實是 label 色；`dark_mode` 的語意在兩個視窗不同，只能作為最後退路。
5. **§C.4**：工作列宿主已經有約 9–10 FPS 的基本重繪，而且插件的失效會疊加上去，不會合併（§0.2）。目標 ≤ 10 FPS 時不要補發；目標 > 10 FPS 時，補發的頻率可以扣掉宿主的部分。預設 30 FPS 的成本要以 #7 的實測為準。
6. **§4.6.3 切片配對**：#8、#9 已由原始碼確認，第 8 節 #8、#9 的退路可以刪除；幀偵測用「同一項目在同一視窗被畫第二次就是新的一幀」即可（原型已實作）。**不可以用 hDC 判斷是否為同一次重繪**（工作列每幀都換新的 DC，§0.2）；先畫的那一片要用另一片上一幀的矩形來判斷配對，同一幀的動畫時間取幀開始的時間。
7. **§4.2 / §5.1**：工作列寬度與雙行獨佔最多 1 秒就會重新讀取，不需要提示使用者重新啟動。
8. **§2.3 `GetItemWidth`**：工作列的 DPI 縮放用的是主視窗 DPI；建議實作 `GetItemWidthEx(hDC)`，以 hDC 字型與 `GetDPI(DPI_TASKBAR)` 自行計算。
9. **§2.2 / §6 執行緒**：`DataRequired` 不在 UI 執行緒（§0.1），Tooltip 字串的更新位置與第 6 節執行緒總覽要修正。

---

## 4. 實測清單（用探測原型）

安裝：把 `build/x64/prototype/AudioVisualizerProbe.dll` 放到 `TrafficMonitor.exe` 旁邊的 `plugins\` 資料夾，然後重新啟動 TrafficMonitor。在「顯示設定」或「任務欄設定 → 顯示項目」中勾選 `AV Probe`、`AV Probe（雙行獨佔）`。主視窗切片需要自訂皮膚（`plugin_map` 加入 `AVSliceTop` / `AVSliceBottom`）。

**主視窗切片測試皮膚**：由 `prototype/skins/make_skins.py` 產生（只用標準函式庫），並複製到 `TrafficMonitor\skins\`：

| 皮膚 | 背景 | 主視窗繪圖路徑 |
| :--- | :--- | :--- |
| `AV切片測試-BMP` | 24-bit BMP 斜紋 | GDI 雙緩衝 |
| `AV切片測試-PNG` | 32-bit PNG 圓角面板；切片區內有完全透明帶（x 130–149）與半透明帶（x 150–185） | `UpdateLayeredWindow` + alpha |

兩個皮膚的版面相同：
- `layout_l`（詳細）：上片 y=6、下片 y=28 → **間隙 2 px**；下方另有一個 `AVProbe`；右側有內建的上傳／下載項目作為對照。
- `layout_s`（精簡）：上片 y=4、下片 y=24 → **間隙 0 px**。

在主視窗右鍵 →「顯示更多資訊」可以切換兩種版面。

插件命令（在 AV 項目上按右鍵 →「插件」子選單）：切換重繪幀率 0/10/30/60、切換 `AVProbe` 寬度 120/60/0、切換 `AVProbeDouble` 雙行獨佔、開啟記錄檔。

| # | 操作 | 看記錄檔／畫面的什麼地方 |
| :--- | :--- | :--- |
| 0 | 啟動 | `OnInitialize` 的 `ITrafficMonitor::GetAPIVersion()` 應為 0；`Host windows:` 的 title-search 應找到兩個視窗 |
| 1 | 幀率切到 30 | 移動的漸層長條應平順；summary 的 `invalidations` ≈ 30/s，`draws/s` 也跟著上升 |
| 2 | 切換工作列透明（以及 Win11 樣式） | `DrawItem` 行的 `alpha[...]`：D2D 模式應為 `1:true` 為主；畫面上的半透明藍色方塊與文字邊緣不應出現黑塊或彩色鑲邊 |
| 3 | 改變工作列／主視窗文字顏色 | `OnExtenedInfo(index=1, ...)` 的值與 `dcText=` |
| 5 | 寬度切到 0 和 60 | 1 秒內工作列重新排版；寬度 0 是否留下間隙 |
| 6 | 在 AV 項目和其他項目上分別按右鍵 | 插件命令的顯示位置 |
| 7 | 10/30/60 FPS 各觀察 30 秒 | 工作管理員中 TrafficMonitor 的 CPU 使用率 |
| 10 | 主視窗切片（BMP 與 PNG 皮膚） | `slice pairing -> PAIRED`；圓與紅色掃描線在兩片之間連續、不錯位 |
| — | 雙擊 AV 項目 | `OnMouseEvent(... DBCLICKED ...)`，宿主不執行自己的雙擊動作 |
| — | 1.86：工作列項目數為奇數，AV Probe 排最後 | 最後一個項目的 `h` 應約等於工作列全高 |

實測完成後，把結論與記錄檔摘錄補到 §1 的表格中（狀態改成「已實測」）。
