// 媒體快照（規格 A.1、A.2、A.6）：媒體執行緒寫入，繪圖端與 GetTooltipInfo 只複製
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace av
{
enum class PlaybackState
{
    Stopped, // 也包含 GSMTC 的 Closed / Opened / Changing
    Paused,
    Playing,
};

// 解碼後的封面：32bpp 預乘 alpha BGRA（PBGRA），top-down，stride = width × 4。建立後不再修改。
struct CoverImage
{
    int width{};
    int height{};
    std::vector<std::uint8_t> pixels;
};

struct MediaSnapshot
{
    std::uint64_t version{}; // 內容每變更一次就遞增
    bool hasSession{};       // 有目前的媒體工作階段
    bool anyPlaying{};       // 任何一個工作階段正在播放（C.5「沒有播放中的媒體工作階段」）
    std::wstring aumid;      // SourceAppUserModelId
    std::wstring packagedAppName; // AppInfo 的顯示名稱（A.3 第 2 步）；取不到時為空
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring albumArtist;
    std::wstring subtitle;
    int track{};       // 0 視為空
    int totalTracks{}; // 0 視為空
    std::vector<std::wstring> genres;
    PlaybackState status{ PlaybackState::Stopped };
    std::shared_ptr<const CoverImage> cover; // 沒有封面時為 nullptr

    // 比較 version 以外的內容（封面以指標比較）
    bool SameContent(const MediaSnapshot& o) const
    {
        return hasSession == o.hasSession && anyPlaying == o.anyPlaying && aumid == o.aumid &&
               packagedAppName == o.packagedAppName && title == o.title && artist == o.artist && album == o.album &&
               albumArtist == o.albumArtist && subtitle == o.subtitle && track == o.track &&
               totalTracks == o.totalTracks && genres == o.genres && status == o.status && cover == o.cover;
    }
};

} // namespace av
