// 6 個顯示項目的種類與固定 ID（規格 2.3）
#pragma once

#include <array>

namespace av
{
enum class ItemKind : int
{
    MediaPanel = 0,
    MediaInfo,
    MediaCover,
    AudioSpectrum,
    MediaPanelTop,
    MediaPanelBottom,
};

inline constexpr int kItemCount = 6;

constexpr int Index(ItemKind k)
{
    return static_cast<int>(k);
}

// 皮膚的 plugin_map 會引用這些 ID：發布後不可更改
inline constexpr std::array<const wchar_t*, kItemCount> kItemIds{
    L"MediaPanel", L"MediaInfo", L"MediaCover", L"AudioSpectrum", L"MediaPanelTop", L"MediaPanelBottom",
};

constexpr const wchar_t* ItemId(ItemKind k)
{
    return kItemIds[Index(k)];
}

constexpr bool IsSlice(ItemKind k)
{
    return k == ItemKind::MediaPanelTop || k == ItemKind::MediaPanelBottom;
}

} // namespace av
