// 專輯封面解碼（規格 A.6）：WIC 解碼 → 32bppPBGRA → 複製像素（不保留對串流的參照）
#pragma once

#include "Common.h"
#include "MediaTypes.h"

#include <memory>

namespace av
{
// 解碼後最長邊的上限（px）：工作列與主視窗的封面都遠小於這個尺寸，先縮小可以節省記憶體與每次縮放的成本
inline constexpr int kMaxCoverDecodePx = 256;

// 呼叫端的執行緒必須已初始化 COM。失敗、尺寸為 0 時回傳 nullptr。
// 最長邊超過 maxSide 時以 Fant 縮小（保持比例）。
std::shared_ptr<const CoverImage> DecodeCoverImage(IStream* stream, int maxSide = kMaxCoverDecodePx);

// 兩張封面像素是否相同（避免同一首歌的封面重新解碼後被當成變更）
bool SameCoverPixels(const CoverImage* a, const CoverImage* b);

} // namespace av
