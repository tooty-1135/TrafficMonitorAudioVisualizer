# TrafficMonitor Audio Visualizer

[TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 的插件。在主視窗和工作列顯示目前播放的曲目資訊、專輯封面和系統音訊的即時頻譜。

- **媒體資訊**：從 Windows 系統媒體控制（GSMTC）取得曲目、演出者、專輯、來源 App、播放狀態和封面。適用 Spotify、瀏覽器、Apple Music、foobar2000 等會向系統回報的播放軟體。
- **音訊頻譜**：以 WASAPI Loopback 擷取預設輸出裝置的聲音，畫成頻譜長條、線條、頻譜圖（Spectrogram）或示波器波形，可以左右聲道分開顯示。
- **雙行顯示**：工作列和主視窗都可以顯示上下兩行，例如第一行顯示歌名、第二行顯示頻譜。
- 文字太長時以跑馬燈捲動，並可用模板自訂顯示格式。
- 介面有繁體中文和英文兩種語言。

## 系統需求

- Windows 10 1809 以上。
- TrafficMonitor 1.86 以上，含 Lite 版。
- 64 位元的 TrafficMonitor 用 x64 DLL，32 位元的用 x86 DLL。

## 安裝

1. 把 `AudioVisualizer.dll` 放進 `TrafficMonitor.exe` 所在資料夾的 `plugins\` 子資料夾。資料夾不存在就自己建立。
2. 重新啟動 TrafficMonitor。
3. 啟用顯示項目：
   - **工作列**：右鍵工作列上的 TrafficMonitor →「任務欄設定」→「顯示項目」，勾選要用的項目。
   - **主視窗**：要使用支援本插件的皮膚（見下方的「皮膚」）。

設定檔是 `plugins\AudioVisualizer.ini`，第一次執行時會自動建立。

### 顯示項目

| 項目 ID | 中文名稱 | 內容 |
| :--- | :--- | :--- |
| `MediaPanel` | 媒體面板 | 封面、狀態圖示、文字、頻譜組合在一起。高度足夠時自動改成雙行 |
| `MediaInfo` | 媒體資訊 | 只有文字 |
| `MediaCover` | 專輯封面 | 只有封面 |
| `AudioSpectrum` | 音訊頻譜 | 只有頻譜 |
| `MediaPanelTop` | 雙行面板・上片 | 雙行面板的上半部，要和下片一起用 |
| `MediaPanelBottom` | 雙行面板・下片 | 雙行面板的下半部 |

項目 ID 用在皮膚的 `plugin_map` 中，之後的版本不會更改。

## 設定

有三種方式可以開啟設定視窗，開的都是同一個視窗。視窗已經開著時，再開一次只會把它帶到前景。

1. **插件管理**：右鍵主視窗 →「其他功能」→「插件管理」→ 選擇「音訊視覺化」→「選項」。
2. **右鍵選單**：在本插件的任一項目上按右鍵 →「插件」子選單 →「音訊視覺化設定…」。在其他項目上按右鍵時不會出現這個命令。
3. **雙擊**：在本插件的任一項目上雙擊。可以在設定的「一般」分頁關閉這個行為。

設定視窗的分頁：

- **一般**：雙擊開啟設定、重繪幀率（15／30／60 FPS）、介面語言、自訂文字顏色。下方顯示版本、設定檔路徑和診斷資訊。
- **媒體資訊**：顯示模板、無媒體時的提示文字、文字最大寬度、跑馬燈、封面和狀態圖示。
- **版面**：每個項目的版面模式和內距，媒體面板單行與雙行的元素排列（見下方「自訂媒體面板的排版」），即時預覽，切片的配對狀態。
- **頻譜**：顯示種類、共用設定（數量、增益、dB 範圍、反應速度、頻率範圍與刻度、聲道、色彩、峰值），以及目前顯示種類自己的設定。見下方「頻譜的顯示種類」。
- **閒置行為**：什麼情況算閒置（靜音或沒有播放中的媒體），以及閒置時頻譜要怎麼顯示。

按「套用」後立刻生效，不需要重新啟動 TrafficMonitor。

### 顯示模板

| 語法 | 意義 |
| :--- | :--- |
| `{title}` | 插入欄位。可用的欄位：`{title}` `{artist}` `{album}` `{album_artist}` `{subtitle}` `{track}` `{total_tracks}` `{genres}` `{app}` `{status}` |
| `[ ... ]` | 可選區段：區段裡任何一個欄位是空的，整段就不顯示。可以巢狀 |
| `\[` `\]` `\{` `\}` `\\` | 顯示字面上的符號 |

範例：

| 模板 | 結果 | 沒有演出者和專輯時 |
| :--- | :--- | :--- |
| `{title}[ - {artist}]` | `Song - Singer` | `Song` |
| `[\[{app}\] ][{artist} - ]{title}[ ({album})]` | `[Spotify] Singer - Song (Album)` | `[Spotify] Song` |

設定視窗中每個模板旁邊都有「插入」選單，下方會用目前播放的曲目即時預覽。

`{app}` 會把來源程式的識別碼換成可讀的名稱。內建對照表找不到時，可以在 `AudioVisualizer.ini` 的 `[AppNames]` 區段自行加入，格式是 `識別碼的一部分=顯示名稱`：

```ini
[AppNames]
MyPlayer.exe=我的播放器
```

### 頻譜的顯示種類

「頻譜」分頁上方選擇顯示種類，下方的群組只顯示該種類的設定。

| 種類 | 說明 | 專屬設定 |
| :--- | :--- | :--- |
| 長條 | 預設。每個頻段一條 | 寬度、間距、圓角、最小高度；鏡像（上下對稱、左右對稱且低頻在中間）；峰值平均（峰值點取最近 N 次分析的平均，跳動比較慢）；LED 分段（格高、格距） |
| 線條 | 點數等於長條數，把各頻段連成一條線 | 線寬、折線或平滑曲線、填充（半透明或漸層）與不透明度、上下對稱。開啟峰值時多畫一條淡色的峰值線 |
| 頻譜圖 | 橫軸是時間，由右往左捲動；縱軸是頻率（低頻在下），顏色代表音量。頻率解析度等於長條數 | 時間範圍、色彩對應（熱度圖、灰階、沿用頻譜色彩）、亮度曲線（gamma）、背景（透明：音量越小越透明；不透明） |
| 示波器 | 最近一小段時間的原始波形，會對齊上升零交越點，畫面不會左右晃動 | 線寬、時間長度、填充與不透明度 |

所有種類共用：

- **頻率範圍與刻度**：最低、最高頻率（Hz），刻度可選對數、Mel 或線性。
- **底噪與上限（dB）**：介於兩者之間的音量線性對應到 0–100% 高度。上限調低，小聲的音樂也能長滿。
- **聲道**：混合；左右分開（上下）時上半是左聲道、下半是右聲道，都由中線向外長；左右分開（左右）時左右各半。
- 長條以外的種類，項目寬度直接使用「總寬度上限」。

示波器不做頻譜分析，所以頻段、dB 範圍、反應速度和頻率範圍對它沒有作用，設定視窗會把它們停用。

## 雙行顯示

### 工作列

**方法一：切片（1.86 可用，建議）**

到「任務欄設定」→「顯示項目」，同時勾選「雙行面板・上片」和「雙行面板・下片」，再調整順序，讓**上片排在上行、下片緊接在它後面**。工作列會把相鄰的兩個項目排進同一欄，兩片就會拼成一個雙行面板。

- 工作列是兩兩一欄，依序先上後下排列。所以上片前面的項目數必須是偶數，上片才會落在上行。
- 設定視窗「版面」分頁下方會顯示工作列目前的配對狀態，例如「已配對（間隙 1 px）」，或是沒有配對的原因。
- 沒有配對時，兩片會各自顯示單行內容，不會出錯。
- 工作列設成水平排列時，每個項目都是全高，切片不會配對。這種情況請直接用「媒體面板」。

**方法二：媒體面板獨佔兩行**

- **新版 TrafficMonitor（插件 API 8）**：在設定的「版面」分頁選「媒體面板」，勾選「工作列雙行獨佔」。媒體面板會獨佔一欄、跨兩行，最多 1 秒內生效。
- **1.86**：沒有這個選項，設定視窗中會顯示為停用。可以把媒體面板排在**最後一個**，並讓項目總數為**奇數**，最後一個項目就會跨兩行。

### 主視窗

主視窗的項目位置由皮膚決定，所以要用支援本插件的皮膚。在皮膚中把兩片**上下對齊**擺放：x 和寬度相同，下片緊接在上片下方。兩片中間的間隙不能超過一個項目的高度。

雙行的內容在設定的「版面」分頁設定，工作列和主視窗用的是同一份設定，見下一節。

### 自訂媒體面板的排版

設定的「版面」分頁有兩份元素清單，下方的預覽會以目前的設定實際畫出媒體面板（上面是單行，下面是雙行，灰框是佔用的寬度）。

**單行元素**：封面、狀態圖示、文字、頻譜。勾選代表顯示，用「上移」「下移」調整順序。選取文字或頻譜時，可以在「寬度」填入這個元素要佔的寬度（px），0 表示沿用「媒體資訊」分頁的文字最大寬度或「頻譜」分頁的總寬度上限。

**雙行版面**（媒體面板和切片組共用）：封面、狀態圖示、第一行模板、第二行模板、頻譜，每個元素可以選擇位置：

- **第一行**、**第二行**：放在該行，同一行的元素依清單順序由左到右排列。
- **左側跨兩行**、**右側跨兩行**：佔滿兩行的高度，放在最左邊或最右邊。封面跨兩行時會變大，頻譜跨兩行時長條會變高。
- **不顯示**。

第一行模板、第二行模板和頻譜同樣可以設定寬度。預設是封面在左側跨兩行，第一行是狀態圖示和標題，第二行是頻譜。例如想把頻譜改到右邊、第二行顯示演出者，就把頻譜改成「右側跨兩行」、第二行模板改成「第二行」：

```
┌──────┬──────────┬──────┐
│      │ ▶ 標題    │ ▃▅▇ │
│ 封面 ├──────────┤ ▅▇▅ │
│      │ 演出者    │ 頻譜 │
└──────┴──────────┴──────┘
```

空間不夠時，先讓文字捲動，再縮短頻譜，最後才隱藏封面。

這兩份清單存在 `AudioVisualizer.ini` 的 `[Layout]` 區段，也可以直接編輯：

```ini
[Layout]
; 單行：順序即顯示順序，前面加 - 表示不顯示，@ 後面是寬度
PanelElements=cover,icon,text@200,spectrum
; 雙行：名稱:位置[@寬度]，位置是 row1、row2、left、right、hidden
DoubleElements=cover:left,icon:row1,line1:row1,line2:row2,spectrum:right@60
```

舊版設定檔的 `DoubleCover`、`DoubleLine1`、`DoubleLine2` 仍然可以讀取，外觀不變；在設定視窗按「套用」後會改存成 `DoubleElements`。

## 皮膚

`skins\` 資料夾有兩套示範皮膚，`AudioVisualizer-深色` 用 BMP 背景，`AudioVisualizer-半透明` 用 PNG 背景。把整個皮膚資料夾複製到 TrafficMonitor 的 `skins\` 資料夾並重新啟動，再從主視窗右鍵 →「更換皮膚」選擇。皮膚由 `skins\make_skins.py` 產生，可以改尺寸後重新產生。

自己寫皮膚時，在 `skin.xml` 中用 `<plugin_map>` 把自訂的節點名稱對應到上面的項目 ID，再到 `<layout>` 中擺放。

下面是完整範例：一個 220 x 48 的精簡版面，和一個 220 x 72 的詳細版面。兩個版面都放了雙行面板，詳細版面另外在下方放了音訊頻譜。

```xml
<root>
	<skin>
		<text_color>16777215</text_color>
		<specify_each_item_color>0</specify_each_item_color>
		<skin_author>Your Name</skin_author>
		<font name="Microsoft JhengHei UI" size="9" style="0"/>
	</skin>
	<!-- plugin_map 必須寫在 layout 之前 -->
	<plugin_map>
		<av_panel>MediaPanel</av_panel>
		<av_info>MediaInfo</av_info>
		<av_cover>MediaCover</av_cover>
		<av_spectrum>AudioSpectrum</av_spectrum>
		<av_top>MediaPanelTop</av_top>
		<av_bottom>MediaPanelBottom</av_bottom>
	</plugin_map>
	<layout text_height="20" no_label="0">
		<!-- 勾選「顯示更多資訊」時使用 -->
		<layout_l width="220" height="72">
			<av_top x="4" y="4" width="212" align="0" show="1"/>
			<av_bottom x="4" y="24" width="212" align="0" show="1"/>
			<av_spectrum x="4" y="48" width="212" align="0" show="1"/>
		</layout_l>
		<!-- 未勾選「顯示更多資訊」時使用 -->
		<layout_s width="220" height="48">
			<av_top x="4" y="4" width="212" align="0" show="1"/>
			<av_bottom x="4" y="24" width="212" align="0" show="1"/>
		</layout_s>
	</layout>
	<preview width="230" height="128">
		<l x="0" y="0"/>
		<s x="0" y="80"/>
	</preview>
</root>
```

注意事項：

- **`<plugin_map>` 必須寫在 `<layout>` 之前。** 寫在後面時，插件項目不會出現，也不會有任何錯誤訊息。
- 皮膚中沒有寫到的項目不會顯示。上例沒有用到 `av_panel`、`av_info`、`av_cover`，所以它們不會出現。
- 主視窗右鍵選單的「顯示更多資訊」勾選時使用 `layout_l`，沒勾選時使用 `layout_s`。**兩個版面都要擺放切片**，否則切換時雙行會退回單行。
- 兩片之間建議不留間隙（下片的 y = 上片的 y + `text_height`）。有間隙時，設定的「版面」分頁可以選擇「保留間隙」或「跳過間隙」。
- 新增皮膚資料夾後，要重新啟動 TrafficMonitor，新皮膚才會出現在「更換皮膚」清單中。
- 「更換皮膚」對話框的預覽只會畫出單行的靜態內容，這是正常的。

## TrafficMonitor 版本差異

| | 1.86 | 新版（插件 API 8） |
| :--- | :--- | :--- |
| 所有顯示項目、切片雙行、設定視窗 | 可用 | 可用 |
| 工作列雙行獨佔 | 不支援（設定中顯示為停用） | 可用 |
| 找到主視窗和工作列視窗的方式 | 依視窗標題搜尋 | 由宿主直接提供 |

插件會在啟動時自動偵測宿主版本，不需要另外設定。

## 建置

需求：

- Visual Studio 2022 以上的 MSVC，或 VS Build Tools（含「使用 C++ 的桌面開發」）。
- Windows SDK 10.0.19041 以上，需要包含 C++/WinRT 標頭。
- CMake 3.20 以上、Ninja。VS 內建的 CMake 和 Ninja 就可以用。

在 **x64 Native Tools Command Prompt** 中執行：

```bat
cmake -S . -B build\x64 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build\x64
ctest --test-dir build\x64 --output-on-failure
```

32 位元版改用 **x86 Native Tools Command Prompt**，並把 `build\x64` 換成 `build\x86`。

產出：

- 插件：`build\x64\bin\AudioVisualizer.dll`（或 `build\x86\bin\…`）。C++ Runtime 是靜態連結，不需要另外安裝 VC++ 可轉散發套件。
- 單元測試：`build\x64\bin\AudioVisualizerTests.exe`。
- 宿主行為探測原型：`build\x64\prototype\AudioVisualizerProbe.dll`，開發用，不需要安裝。

CMake 選項：

- `-DAV_BUILD_TESTS=OFF`：不建置單元測試。
- `-DAV_BUILD_PROTOTYPE=OFF`：不建置探測原型。
- `-DAV_BUILD_TOOLS=ON`：另外建置 `build\x64\bin\FakeMediaSource.exe`。這是測試用的假媒體來源，會向系統媒體控制發布快速變化的曲目資訊，不播放聲音。用法見 `FakeMediaSource --help`，測試結果見 `docs/host-behavior.md` §0.9。

## 專案結構

| 路徑 | 內容 |
| :--- | :--- |
| `include/PluginInterface.h` | TrafficMonitor 官方插件介面（API 8），未修改 |
| `src/` | 插件原始碼。與宿主無關的部分編成 `AudioVisualizerCore` 靜態程式庫，給 DLL 和測試共用 |
| `tests/` | 單元測試 |
| `skins/` | 主視窗示範皮膚和它的產生器 |
| `prototype/` | 宿主行為探測原型和切片測試皮膚產生器 |
| `tools/FakeMediaSource/` | 假的媒體來源（SMTC），用於切歌、來源關閉與多來源的情境測試 |
| `docs/host-behavior.md` | TrafficMonitor 1.86 的宿主行為實測紀錄 |
| `third_party/kissfft/` | KissFFT 131.1.0 |
| `TrafficMonitor Audio Visualizer 插件開發規格.md` | 開發規格 |

## 授權

第三方元件：[KissFFT](https://github.com/mborgerding/kissfft)（BSD-3-Clause），授權條款見 `third_party/kissfft/COPYING` 與 `third_party/kissfft/LICENSES/`。
