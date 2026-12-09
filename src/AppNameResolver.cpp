#include "AppNameResolver.h"

#include <cwctype>

namespace av
{
namespace
{
struct BuiltinAppName
{
    const wchar_t* pattern; // AUMID 子字串
    const wchar_t* english;
    const wchar_t* chinese; // nullptr = 與英文相同
};

// 由上往下比對，較特定的樣式放在前面（例如 Chrome PWA 的 YouTube Music 要排在 Chrome 之前）
constexpr BuiltinAppName kBuiltinAppNames[]{
    // PWA：Chromium 系瀏覽器的 AUMID 是「瀏覽器._crx_<App ID>」，App ID 由網址決定，各瀏覽器相同
    { L"cinhimbnkkaeohfgghhklpknlkffjgod", L"YouTube Music", nullptr },
    { L"music.youtube.com", L"YouTube Music", nullptr },
    { L"Spotify", L"Spotify", nullptr },
    { L"AppleInc.AppleMusic", L"Apple Music", nullptr },
    { L"AppleMusic", L"Apple Music", nullptr },
    { L"iTunes", L"iTunes", nullptr },
    { L"foobar2000", L"foobar2000", nullptr },
    { L"AIMP", L"AIMP", nullptr },
    { L"MusicBee", L"MusicBee", nullptr },
    { L"VLC", L"VLC", nullptr },
    { L"PotPlayer", L"PotPlayer", nullptr },
    { L"cloudmusic", L"NetEase Cloud Music", L"網易雲音樂" },
    { L"NetEase", L"NetEase Cloud Music", L"網易雲音樂" },
    { L"QQMusic", L"QQ Music", L"QQ 音樂" },
    { L"KKBOX", L"KKBOX", nullptr },
    { L"TIDAL", L"TIDAL", nullptr },
    { L"Deezer", L"Deezer", nullptr },
    { L"AmazonMusic", L"Amazon Music", nullptr },
    { L"Amazon Music", L"Amazon Music", nullptr },
    { L"Microsoft.ZuneMusic", L"Media Player", L"媒體播放器" },
    { L"Microsoft.ZuneVideo", L"Movies & TV", L"電影與電視" },
    { L"wmplayer", L"Windows Media Player", nullptr },
    { L"MSEdge", L"Microsoft Edge", nullptr },
    { L"MicrosoftEdge", L"Microsoft Edge", nullptr },
    { L"Chrome", L"Google Chrome", nullptr },
    { L"Firefox", L"Firefox", nullptr },
    { L"308046B0AF4A39CB", L"Firefox", nullptr }, // 預設安裝路徑的 Firefox AUMID（安裝路徑的雜湊值）
    { L"Opera", L"Opera", nullptr },
    { L"Brave", L"Brave", nullptr },
    { L"Vivaldi", L"Vivaldi", nullptr },
};

wchar_t FoldCase(wchar_t c)
{
    return static_cast<wchar_t>(std::towlower(c));
}

} // namespace

bool ContainsNoCase(std::wstring_view haystack, std::wstring_view needle)
{
    if (needle.empty())
        return false;
    if (needle.size() > haystack.size())
        return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i)
    {
        size_t j = 0;
        while (j < needle.size() && FoldCase(haystack[i + j]) == FoldCase(needle[j]))
            ++j;
        if (j == needle.size())
            return true;
    }
    return false;
}

std::optional<std::wstring> LookupBuiltinAppName(std::wstring_view aumid, bool chinese)
{
    for (const auto& entry : kBuiltinAppNames)
    {
        if (ContainsNoCase(aumid, entry.pattern))
            return std::wstring(chinese && entry.chinese != nullptr ? entry.chinese : entry.english);
    }
    return std::nullopt;
}

std::wstring ExeDisplayName(std::wstring_view aumid)
{
    constexpr std::wstring_view kExe = L".exe";
    if (aumid.size() <= kExe.size())
        return {};
    std::wstring_view ext = aumid.substr(aumid.size() - kExe.size());
    for (size_t i = 0; i < kExe.size(); ++i)
    {
        if (FoldCase(ext[i]) != kExe[i])
            return {};
    }
    std::wstring_view name = aumid.substr(0, aumid.size() - kExe.size());
    const size_t slash = name.find_last_of(L"\\/");
    if (slash != std::wstring_view::npos)
        name = name.substr(slash + 1);
    if (name.empty())
        return {};
    std::wstring result(name);
    result[0] = static_cast<wchar_t>(std::towupper(result[0]));
    return result;
}

std::wstring ResolveAppName(std::wstring_view aumid, std::wstring_view packagedName, const AppNameTable& userTable,
                            bool chinese)
{
    if (aumid.empty())
        return {};
    for (const auto& [pattern, name] : userTable)
    {
        if (!name.empty() && ContainsNoCase(aumid, pattern))
            return name;
    }
    if (auto builtin = LookupBuiltinAppName(aumid, chinese))
        return *builtin;
    if (!packagedName.empty())
        return std::wstring(packagedName);
    if (std::wstring exe = ExeDisplayName(aumid); !exe.empty())
        return exe;
    return std::wstring(aumid);
}

} // namespace av
