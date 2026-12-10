// 各元素的尺寸計算與繪製（規格 2.3 寬度、第 4 節版面）
//
// 寬度計算、頻譜（C.3、C.5）、媒體文字與跑馬燈（A.5）、封面（A.6）、播放狀態圖示（A.7）、
// 單行與雙行版面（4.3、4.4）、切片畫布（4.6.4）與未配對時的退路（4.6.5）。
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"
#include "Marquee.h"
#include "MediaTypes.h"
#include "SliceLayout.h"
#include "SpectrumAnalyzer.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace av
{
// 尚未在工作列畫過時，用來估計項目高度（96 DPI 基準；1.86 Win11 實測單行約 19–20 px @120 DPI）
inline constexpr int kEstimatedItemHeight96 = 20;
// 封面與項目上下邊緣的安全邊距（96 DPI 基準，上下各一份）
inline constexpr int kCoverSafeMargin96 = 2;
// 狀態圖示寬度相對於項目高度的比例
inline constexpr double kStatusIconHeightRatio = 0.5;

// 頻譜實際佔用的寬度（px）：長條數 ×（寬 + 間距）− 間距，不超過總寬度上限；
// 長條以外的顯示種類直接使用總寬度上限。
// widthOverride（96 DPI px，> 0 時）：取代總寬度上限（版面元素的寬度覆寫）。
int SpectrumWidthPx(const Config& cfg, int dpi, int widthOverride = 0);
// 文字保留的寬度（px）：widthOverride（96 DPI px，> 0 時）或「文字最大寬度」
int TextWidthPx(const Config& cfg, int dpi, int widthOverride = 0);

// 閒置時是否不畫頻譜（C.5「收合頻譜」）
bool SpectrumCollapsed(const Config& cfg, bool idle);
// 閒置時是否整個項目都不畫（C.5「完全隱藏」）
bool ItemHidden(const Config& cfg, bool idle);

// 回報給宿主的寬度（px）。只由設定、項目高度與閒置狀態決定，不隨曲名長短變化（2.3）。
// itemHeightPx：該項目在工作列的高度；切片的畫布高度以「兩片 + 1 px 間隙」估計。
// idle：閒置時「收合頻譜」扣除頻譜區塊，「完全隱藏」回報 0（工作列每秒重讀寬度）。
// doubleLine：MediaPanel / MediaInfo 最近一次在工作列是否以雙行版面繪製（由高度與字型決定，4.2）。
int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi, bool idle = false,
                       bool doubleLine = false);

// 版面模式（4.2）：自動 = 項目高度 ≥ 2 × 單行文字高度 + 上下邊距時使用雙行
bool UseDoubleLine(LayoutMode mode, int heightPx, float lineHeightPx, int dpi);

// 頻譜圖的歷史：每個繪圖情境的每個項目各一份（4.5），只在 UI 執行緒使用。
// 每次繪製加入當時的頻譜，繪製時依「經過時間」把每一欄放到對應的 x，捲動速度與幀率無關。
class SpectrogramHistory
{
public:
    struct Column
    {
        double timeMs{}; // 這一欄從此時開始，到下一欄為止
        int bands{};
        int channels{ 1 };
        std::array<std::array<float, kMaxBands>, kMaxChannels> levels{};
    };
    static constexpr size_t kMaxColumns = 4096;

    // 同一時間（同一幀）只加入一次；超過 rangeMs 的舊資料丟棄；間隔不到半個 px 的欄合併（取最大值）
    void Add(double timeMs, const SpectrumView& view, double rangeMs, int widthPx);
    void Clear();
    const std::deque<Column>& Columns() const { return m_columns; }
    std::vector<uint32_t>& Pixels() { return m_pixels; } // 繪製用的暫存

private:
    std::deque<Column> m_columns;
    std::vector<uint32_t> m_pixels;
};

// 頻譜（C.3）：依顯示種類繪製長條、線條、頻譜圖或示波器；左右聲道分開時分成上下或左右兩塊。
// 長條：area 內由下往上畫，可容納的長條比頻段少時把相鄰頻段合併（取最大值）。
// 閒置且行為是「顯示基準底線」時只畫 1–2 px 的基準線。
// history：頻譜圖的歷史（nullptr 時頻譜圖不畫內容，例如皮膚預覽）。
void RenderSpectrum(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const SpectrumView& spectrum, const Config& cfg,
                    const ItemDrawInfo& info, SpectrogramHistory* history = nullptr);

// 繪圖端使用的媒體內容：模板已展開，空的結果已換成「無媒體時的提示文字」（A.4）
struct MediaView
{
    bool hasSession{};
    PlaybackState status{ PlaybackState::Stopped };
    std::wstring single; // 單行模板
    std::wstring line1;  // 雙行第一行模板
    std::wstring line2;  // 雙行第二行模板（為空時第一行垂直置中，4.3）
    std::shared_ptr<const CoverImage> cover;
};

// appName：A.3 解析後的名稱；statusText：在地化的播放狀態
MediaView MakeMediaView(const MediaSnapshot& snapshot, const Config& cfg, std::wstring appName, std::wstring statusText);

// 封面縮放快取（A.6）：依「來源 × 邊長 × 圓角」保存縮放並套用圓角後的 PARGB 點陣圖，避免每幀高品質縮放。
// 只在 UI 執行緒使用。
class CoverCache
{
public:
    // source 為 nullptr 或 side ≤ 0 時回傳 nullptr
    Gdiplus::Bitmap* Get(const std::shared_ptr<const CoverImage>& source, int side, int radius);
    size_t Size() const { return m_entries.size(); }

private:
    struct Entry
    {
        std::shared_ptr<const CoverImage> source;
        int side{};
        int radius{};
        std::unique_ptr<Gdiplus::Bitmap> bitmap;
        std::uint64_t lastUse{};
    };
    std::vector<Entry> m_entries;
    std::uint64_t m_tick{};
};

// 播放狀態圖示（A.7）：▶ 實心三角形、⏸ 雙豎線、■ 實心方塊；box 為圖示所在的正方形
void RenderStatusIcon(Gdiplus::Graphics& g, const Gdiplus::RectF& box, PlaybackState state, COLORREF color);

// 封面（A.6）：有封面時畫快取的點陣圖，否則以文字顏色畫內建的音符圖示
void RenderCover(Gdiplus::Graphics& g, int x, int y, int side, const MediaView& media, const Config& cfg,
                 const ItemDrawInfo& info, CoverCache& covers);

// 跑馬燈兩端淡出遮罩的寬度（96 DPI 基準）
inline constexpr int kMarqueeFade96 = 10;
// 雙行版面縮小字號的下限（C.2）
inline constexpr float kMinDoubleLineFontPt = 7.0f;

struct RenderInputs
{
    const Config& cfg;
    const SpectrumView& spectrum;
    const MediaView& media;
    CoverCache& covers;
    MarqueeStore* marquees{};   // nullptr：不捲動，放不下的文字以省略號結尾（皮膚預覽）
    const SliceCanvas* slice{}; // 已配對的切片：依畫布繪製自己的那一段（4.6.4）；nullptr = 未配對
    SpectrogramHistory* spectrogram{}; // 這個項目在這個繪圖情境的頻譜圖歷史；nullptr = 不保留歷史
};

struct RenderResult
{
    bool scrolling{};  // 有文字正在跑馬燈（重繪排程的「需要動畫」條件，C.4）
    bool doubleLine{}; // MediaPanel / MediaInfo 是否使用雙行版面
};

// 畫一個項目
RenderResult RenderItem(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const RenderInputs& in);

} // namespace av
