#include "TemplateEngine.h"

#include <cwctype>

namespace av
{
namespace
{
bool IsEscapable(wchar_t c)
{
    return c == L'[' || c == L']' || c == L'{' || c == L'}' || c == L'\\';
}

struct Segment
{
    std::wstring text;
    bool hasEmptyField{}; // 本層（不含巢狀子區段）有空的佔位符
};

// 從 i 開始解析到區段結尾（inSection 時遇到 ']' 結束並吃掉它）或模板結尾
Segment ParseSequence(std::wstring_view t, size_t& i, bool inSection, const FieldLookup& lookup)
{
    Segment out;
    while (i < t.size())
    {
        const wchar_t c = t[i];
        if (c == L'\\' && i + 1 < t.size() && IsEscapable(t[i + 1]))
        {
            out.text += t[i + 1];
            i += 2;
            continue;
        }
        if (c == L'[')
        {
            ++i;
            Segment sub = ParseSequence(t, i, true, lookup);
            if (!sub.hasEmptyField)
                out.text += sub.text;
            continue;
        }
        if (c == L']')
        {
            ++i;
            if (inSection)
                return out;
            out.text += c;
            continue;
        }
        if (c == L'{')
        {
            const size_t close = t.find(L'}', i + 1);
            if (close == std::wstring_view::npos)
            {
                out.text += c;
                ++i;
                continue;
            }
            const std::wstring_view name = t.substr(i + 1, close - i - 1);
            std::optional<std::wstring> value = lookup ? lookup(name) : std::nullopt;
            if (!value)
            {
                out.text += L'{';
                out.text += name;
                out.text += L'}';
            }
            else
            {
                if (value->empty())
                    out.hasEmptyField = true;
                out.text += *value;
            }
            i = close + 1;
            continue;
        }
        out.text += c;
        ++i;
    }
    return out;
}

std::wstring NumberOrEmpty(int n)
{
    return n > 0 ? std::to_wstring(n) : std::wstring();
}

} // namespace

std::wstring ExpandTemplate(std::wstring_view tmpl, const FieldLookup& lookup)
{
    // 最上層沒有「整段移除」：只取文字，多出來的 ']' 在最上層當作字面字元
    size_t i = 0;
    return ParseSequence(tmpl, i, false, lookup).text;
}

std::wstring TrimWhitespace(std::wstring_view s)
{
    auto is_space = [](wchar_t c) { return std::iswspace(c) != 0 || c == L'　'; };
    size_t b = 0;
    size_t e = s.size();
    while (b < e && is_space(s[b]))
        ++b;
    while (e > b && is_space(s[e - 1]))
        --e;
    return std::wstring(s.substr(b, e - b));
}

MediaFieldValues MakeMediaFieldValues(const MediaSnapshot& s, std::wstring appName, std::wstring statusText)
{
    MediaFieldValues v;
    if (!s.hasSession)
        return v;
    v.title = s.title;
    v.artist = s.artist;
    v.album = s.album;
    v.albumArtist = s.albumArtist;
    v.subtitle = s.subtitle;
    v.track = NumberOrEmpty(s.track);
    v.totalTracks = NumberOrEmpty(s.totalTracks);
    for (const auto& g : s.genres)
    {
        if (g.empty())
            continue;
        if (!v.genres.empty())
            v.genres += L", ";
        v.genres += g;
    }
    v.app = std::move(appName);
    v.status = std::move(statusText);
    return v;
}

std::optional<std::wstring> LookupMediaField(const MediaFieldValues& v, std::wstring_view name)
{
    if (name == L"title") return v.title;
    if (name == L"artist") return v.artist;
    if (name == L"album") return v.album;
    if (name == L"album_artist") return v.albumArtist;
    if (name == L"subtitle") return v.subtitle;
    if (name == L"track") return v.track;
    if (name == L"total_tracks") return v.totalTracks;
    if (name == L"genres") return v.genres;
    if (name == L"app") return v.app;
    if (name == L"status") return v.status;
    return std::nullopt;
}

std::wstring ExpandMediaTemplate(std::wstring_view tmpl, const MediaFieldValues& values)
{
    return TrimWhitespace(ExpandTemplate(tmpl, [&](std::wstring_view name) { return LookupMediaField(values, name); }));
}

} // namespace av
