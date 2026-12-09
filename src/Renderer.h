// 各元素的尺寸計算與繪製（規格 2.3 寬度、第 4 節版面）
//
// 步驟 2（骨架）只有寬度計算與佔位圖樣；完整渲染在第 11 節步驟 5 實作。
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"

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

// 回報給宿主的寬度（px）。只由設定與項目高度決定，不隨曲名長短變化（2.3）。
// itemHeightPx：該項目在工作列的高度；切片的畫布高度以「兩片 + 1 px 間隙」估計。
int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi);

// 骨架階段的佔位圖樣：外框、項目名稱、靜態頻譜長條（驗證情境、文字顏色、字型、DPI 與 PARGB 合成）
void RenderPlaceholder(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const Config& cfg,
                       const std::wstring& label);

} // namespace av
