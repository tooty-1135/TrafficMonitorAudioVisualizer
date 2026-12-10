// 切片配對判定與虛擬畫布幾何（規格 4.6.2–4.6.4）
#pragma once

#include "Common.h"
#include "Config.h"
#include "DrawContext.h"
#include "ItemKind.h"

#include <optional>

namespace av
{
// 配對狀態（設定視窗「版面」分頁與診斷資訊顯示，4.6.5）
enum class SliceStatus
{
    Unused,      // 兩片都沒有在這個情境中畫過
    Paired,
    OnlyTop,     // 只有上片（或下片已經兩幀以上沒畫）
    OnlyBottom,
    Misaligned,  // x 或寬度不同（工作列上兩片不在同一欄）
    NotBelow,    // 下片不在上片下方
    GapTooLarge, // 間隙超過一個項目高度
    Preview,     // 皮膚預覽：一律不配對
};

struct SlicePairing
{
    SliceStatus status{ SliceStatus::Unused };
    int gap{}; // 下片頂端 − 上片底端（px）
    bool Paired() const { return status == SliceStatus::Paired; }
};

// 依兩片最近一次的矩形與幀號判定（4.6.2、4.6.3）。currentFrame：正在繪製的那一片所在的幀。
// 幀號比 currentFrame − 1 舊的片視為缺片。
SlicePairing EvaluateSlicePair(const ItemDrawRecord& top, const ItemDrawRecord& bottom, long long currentFrame);

// 一片在虛擬畫布中的位置（4.6.4）。座標都以畫布左上角為原點。
struct SliceCanvas
{
    int width{};   // 畫布寬度 = 上片寬度
    int height{};  // 保留間隙：Top.h + gap + Bottom.h；跳過間隙：Top.h + Bottom.h
    int offsetX{}; // 這一片的左上角在畫布中的位置（繪製時平移 −offset）
    int offsetY{};
    int row1Top{}, row1Height{}; // 第一行 = 上片所在的範圍
    int row2Top{}, row2Height{}; // 第二行 = 下片所在的範圍
};

// 已配對時，計算 kind（上片或下片）的畫布幾何
SliceCanvas MakeSliceCanvas(ItemKind kind, const RECT& top, const RECT& bottom, int gap, SliceGapMode mode);

// 繪製一個項目時是否改畫切片畫布（4.5、4.6.3）：只有切片、非皮膚預覽且已配對時才有值。
// top / bottom：該繪圖情境中兩片最近一次的記錄；currentFrame：正在繪製的這一片所在的幀。
std::optional<SliceCanvas> ResolveSliceCanvas(ItemKind kind, DrawTarget target, const ItemDrawRecord& top,
                                              const ItemDrawRecord& bottom, long long currentFrame, SliceGapMode mode);

} // namespace av
