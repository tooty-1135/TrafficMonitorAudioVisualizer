#include "SliceLayout.h"

#include <cstdlib>

namespace av
{
SlicePairing EvaluateSlicePair(const ItemDrawRecord& top, const ItemDrawRecord& bottom, long long currentFrame)
{
    // 兩片的幀號都必須是本幀或上一幀（相差 > 1 視為缺片）
    const bool has_top = top.frame >= currentFrame - 1 && !IsRectEmpty(&top.rect);
    const bool has_bottom = bottom.frame >= currentFrame - 1 && !IsRectEmpty(&bottom.rect);
    if (!has_top && !has_bottom)
        return { SliceStatus::Unused };
    if (!has_bottom)
        return { SliceStatus::OnlyTop };
    if (!has_top)
        return { SliceStatus::OnlyBottom };

    constexpr int kTolerance = 1;
    const int top_w = top.rect.right - top.rect.left;
    const int bottom_w = bottom.rect.right - bottom.rect.left;
    if (std::abs(top.rect.left - bottom.rect.left) > kTolerance || std::abs(top_w - bottom_w) > kTolerance)
        return { SliceStatus::Misaligned };

    const int gap = bottom.rect.top - top.rect.bottom;
    if (gap < 0)
        return { SliceStatus::NotBelow, gap };
    if (gap > top.rect.bottom - top.rect.top)
        return { SliceStatus::GapTooLarge, gap };
    return { SliceStatus::Paired, gap };
}

SliceCanvas MakeSliceCanvas(ItemKind kind, const RECT& top, const RECT& bottom, int gap, SliceGapMode mode)
{
    const int used_gap = mode == SliceGapMode::Keep ? (std::max)(gap, 0) : 0;
    SliceCanvas c;
    c.width = top.right - top.left;
    c.row1Top = 0;
    c.row1Height = top.bottom - top.top;
    c.row2Top = c.row1Height + used_gap;
    c.row2Height = bottom.bottom - bottom.top;
    c.height = c.row2Top + c.row2Height;
    if (kind == ItemKind::MediaPanelBottom)
    {
        c.offsetX = bottom.left - top.left;
        c.offsetY = c.row2Top;
    }
    return c;
}

std::optional<SliceCanvas> ResolveSliceCanvas(ItemKind kind, DrawTarget target, const ItemDrawRecord& top,
                                              const ItemDrawRecord& bottom, long long currentFrame, SliceGapMode mode)
{
    if (!IsSlice(kind) || target == DrawTarget::SkinPreview)
        return std::nullopt;
    const SlicePairing pairing = EvaluateSlicePair(top, bottom, currentFrame);
    if (!pairing.Paired())
        return std::nullopt;
    return MakeSliceCanvas(kind, top.rect, bottom.rect, pairing.gap, mode);
}

} // namespace av
