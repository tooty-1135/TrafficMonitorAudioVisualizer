// 各元素的尺寸計算與繪製（規格 2.3 寬度、第 4 節版面）
//
// 步驟 3：寬度計算、即時頻譜長條（C.3、C.5），其他元素仍是佔位圖樣；完整渲染在第 11 節步驟 5 實作。
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"
#include "SpectrumAnalyzer.h"

#include <string>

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

// 佔位圖樣：外框、項目名稱、即時頻譜（驗證情境、文字顏色、字型、DPI、PARGB 合成與頻譜動畫）
void RenderPlaceholder(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                       const std::wstring& label, const SpectrumView& spectrum);

} // namespace av
