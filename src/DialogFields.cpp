#include "DialogFields.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <format>

namespace av
{
namespace
{
std::wstring TrimField(std::wstring_view s)
{
    auto is_space = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\u3000'; };
    while (!s.empty() && is_space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && is_space(s.back()))
        s.remove_suffix(1);
    std::wstring out(s);
    // 使用者可能從說明文字複製「−」（U+2212）
    for (wchar_t& c : out)
        if (c == L'\u2212')
            c = L'-';
    return out;
}

constexpr int kFpsChoices[] = { 15, 30, 60 };
} // namespace

std::vector<std::wstring> SplitComboItems(std::wstring_view s)
{
    std::vector<std::wstring> items;
    if (s.empty())
        return items;
    size_t start = 0;
    for (;;)
    {
        size_t bar = s.find(L'|', start);
        items.emplace_back(s.substr(start, bar == std::wstring_view::npos ? std::wstring_view::npos : bar - start));
        if (bar == std::wstring_view::npos)
            break;
        start = bar + 1;
    }
    return items;
}

std::optional<int> ParseIntField(std::wstring_view s, IntRange range)
{
    const std::wstring t = TrimField(s);
    if (t.empty())
        return std::nullopt;
    wchar_t* end = nullptr;
    errno = 0;
    long n = wcstol(t.c_str(), &end, 10);
    if (errno != 0 || end == t.c_str() || *end != L'\0' || n < range.lo || n > range.hi)
        return std::nullopt;
    return static_cast<int>(n);
}

std::optional<double> ParseDoubleField(std::wstring_view s, DoubleRange range)
{
    const std::wstring t = TrimField(s);
    if (t.empty())
        return std::nullopt;
    wchar_t* end = nullptr;
    errno = 0;
    double d = wcstod(t.c_str(), &end); // 本 DLL 的 CRT 使用 "C" locale，小數點固定為 '.'
    if (errno != 0 || end == t.c_str() || *end != L'\0' || !std::isfinite(d))
        return std::nullopt;
    // 顯示時四捨五入到兩位小數，比較範圍時容許同樣的誤差
    constexpr double kEps = 1e-9;
    if (d < range.lo - kEps || d > range.hi + kEps)
        return std::nullopt;
    return std::clamp(d, range.lo, range.hi);
}

std::wstring FormatDoubleField(double v)
{
    std::wstring s = std::format(L"{:.2f}", v);
    while (!s.empty() && s.back() == L'0')
        s.pop_back();
    if (!s.empty() && s.back() == L'.')
        s.pop_back();
    if (s == L"-0")
        s = L"0";
    return s;
}

int FpsToIndex(int fps)
{
    for (int i = 0; i < static_cast<int>(std::size(kFpsChoices)); ++i)
        if (kFpsChoices[i] == fps)
            return i;
    return 1;
}

int IndexToFps(int index)
{
    if (index < 0 || index >= static_cast<int>(std::size(kFpsChoices)))
        return 30;
    return kFpsChoices[index];
}

} // namespace av
