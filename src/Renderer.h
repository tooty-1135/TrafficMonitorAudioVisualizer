// 各元素的尺寸計算與繪製（規格 2.3 寬度、第 4 節版面）
//
// 步驟 4：寬度計算、即時頻譜（C.3、C.5）、媒體文字、封面（A.6）、播放狀態圖示（A.7），
// 各項目以單行方式排列；切片一律以「未配對」方式（4.6.5）繪製。
// 跑馬燈、雙行版面與切片拼接在第 11 節步驟 5 實作。
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"
#include "MediaTypes.h"
#include "SpectrumAnalyzer.h"

#include <cstdint>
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

// 頻譜實際佔用的寬度（px）：長條數 ×（寬 + 間距）− 間距，不超過總寬度上限
int SpectrumWidthPx(const Config& cfg, int dpi);

// 閒置時是否不畫頻譜（C.5「收合頻譜」）
bool SpectrumCollapsed(const Config& cfg, bool idle);
// 閒置時是否整個項目都不畫（C.5「完全隱藏」）
bool ItemHidden(const Config& cfg, bool idle);

// 回報給宿主的寬度（px）。只由設定、項目高度與閒置狀態決定，不隨曲名長短變化（2.3）。
// itemHeightPx：該項目在工作列的高度；切片的畫布高度以「兩片 + 1 px 間隙」估計。
// idle：閒置時「收合頻譜」扣除頻譜區塊，「完全隱藏」回報 0（工作列每秒重讀寬度）。
int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi, bool idle = false);

// 頻譜長條：area 內由下往上畫，可容納的長條比頻段少時把相鄰頻段合併（取最大值）。
// 閒置且行為是「顯示基準底線」時只畫 1–2 px 的基準線。
void RenderSpectrum(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const SpectrumView& spectrum, const Config& cfg,
                    const ItemDrawInfo& info);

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

// 畫一個項目（單行排列；切片以未配對方式顯示）
void RenderItem(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                const SpectrumView& spectrum, const MediaView& media, CoverCache& covers);

} // namespace av
