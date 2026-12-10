#include "Config.h"

#include <cerrno>
#include <cmath>
#include <cwchar>
#include <span>
#include <string_view>

namespace av
{
namespace
{
// ---------------------------------------------------------------------------
// 列舉值 ↔ 設定檔字串
// ---------------------------------------------------------------------------
template <class E>
struct EnumName
{
    E value;
    const wchar_t* name;
};

constexpr EnumName<LanguageSetting> kLanguageNames[]{
    { LanguageSetting::Auto, L"auto" }, { LanguageSetting::ZhTW, L"zh-TW" }, { LanguageSetting::English, L"en" } };
constexpr EnumName<StatusIconColorSource> kIconColorNames[]{
    { StatusIconColorSource::Text, L"text" }, { StatusIconColorSource::Spectrum, L"spectrum" } };
constexpr EnumName<LayoutMode> kLayoutModeNames[]{
    { LayoutMode::Auto, L"auto" }, { LayoutMode::Single, L"single" }, { LayoutMode::Double, L"double" } };
constexpr EnumName<PanelElement> kPanelElementNames[]{ { PanelElement::Cover, L"cover" },
                                                        { PanelElement::StatusIcon, L"icon" },
                                                        { PanelElement::Text, L"text" },
                                                        { PanelElement::Spectrum, L"spectrum" } };
constexpr EnumName<DoubleElement> kDoubleElementNames[]{ { DoubleElement::Cover, L"cover" },
                                                          { DoubleElement::StatusIcon, L"icon" },
                                                          { DoubleElement::Line1, L"line1" },
                                                          { DoubleElement::Line2, L"line2" },
                                                          { DoubleElement::Spectrum, L"spectrum" } };
constexpr EnumName<DoublePlacement> kDoublePlacementNames[]{ { DoublePlacement::Row1, L"row1" },
                                                              { DoublePlacement::Row2, L"row2" },
                                                              { DoublePlacement::Left, L"left" },
                                                              { DoublePlacement::Right, L"right" },
                                                              { DoublePlacement::Hidden, L"hidden" } };

// 舊版的雙行版面設定（封面位置 + 兩行各一種內容）：只在設定檔沒有合法的 DoubleElements 時讀取並轉換
enum class LegacyCover { None, Left, Right };
enum class LegacyLine { IconAndLine1, Line2, Spectrum, None };
constexpr EnumName<LegacyCover> kLegacyCoverNames[]{
    { LegacyCover::None, L"none" }, { LegacyCover::Left, L"left" }, { LegacyCover::Right, L"right" } };
constexpr EnumName<LegacyLine> kLegacyLineNames[]{ { LegacyLine::IconAndLine1, L"icon_line1" },
                                                   { LegacyLine::Line2, L"line2" },
                                                   { LegacyLine::Spectrum, L"spectrum" },
                                                   { LegacyLine::None, L"none" } };
constexpr EnumName<SliceGapMode> kSliceGapNames[]{ { SliceGapMode::Keep, L"keep" }, { SliceGapMode::Skip, L"skip" } };
constexpr EnumName<BandValueMode> kBandValueNames[]{ { BandValueMode::Max, L"max" }, { BandValueMode::Rms, L"rms" } };
constexpr EnumName<SpectrumColorMode> kColorModeNames[]{ { SpectrumColorMode::Solid, L"solid" },
                                                          { SpectrumColorMode::Gradient, L"gradient" },
                                                          { SpectrumColorMode::FollowText, L"text" } };
constexpr EnumName<PeakColorMode> kPeakColorNames[]{ { PeakColorMode::TopColor, L"top" },
                                                      { PeakColorMode::Custom, L"custom" } };
constexpr EnumName<SpectrumStyle> kStyleNames[]{ { SpectrumStyle::Bars, L"bars" },
                                                  { SpectrumStyle::Line, L"line" },
                                                  { SpectrumStyle::Spectrogram, L"spectrogram" },
                                                  { SpectrumStyle::Waveform, L"waveform" } };
constexpr EnumName<FreqScale> kFreqScaleNames[]{
    { FreqScale::Log, L"log" }, { FreqScale::Mel, L"mel" }, { FreqScale::Linear, L"linear" } };
constexpr EnumName<ChannelLayout> kChannelNames[]{ { ChannelLayout::Mix, L"mix" },
                                                   { ChannelLayout::TopBottom, L"top_bottom" },
                                                   { ChannelLayout::LeftRight, L"left_right" } };
constexpr EnumName<BarMirror> kBarMirrorNames[]{
    { BarMirror::None, L"none" }, { BarMirror::Vertical, L"vertical" }, { BarMirror::Horizontal, L"horizontal" } };
constexpr EnumName<LineFill> kLineFillNames[]{
    { LineFill::None, L"none" }, { LineFill::Solid, L"solid" }, { LineFill::Gradient, L"gradient" } };
constexpr EnumName<SpectrogramColors> kSpectrogramColorNames[]{ { SpectrogramColors::Heat, L"heat" },
                                                                 { SpectrogramColors::Gray, L"gray" },
                                                                 { SpectrogramColors::Spectrum, L"spectrum" } };
constexpr EnumName<SpectrogramBackground> kSpectrogramBackgroundNames[]{
    { SpectrogramBackground::Transparent, L"transparent" }, { SpectrogramBackground::Opaque, L"opaque" } };
constexpr EnumName<IdleCondition> kIdleConditionNames[]{ { IdleCondition::Silence, L"silence" },
                                                          { IdleCondition::NoMedia, L"no_media" },
                                                          { IdleCondition::Both, L"both" } };
constexpr EnumName<IdleBehavior> kIdleBehaviorNames[]{ { IdleBehavior::Baseline, L"baseline" },
                                                        { IdleBehavior::Collapse, L"collapse" },
                                                        { IdleBehavior::Hide, L"hide" } };

template <class E, size_t N>
const wchar_t* EnumToName(E v, const EnumName<E> (&table)[N])
{
    for (const auto& e : table)
        if (e.value == v)
            return e.name;
    return table[0].name;
}

template <class E, size_t N>
std::optional<E> NameToEnum(std::wstring_view s, const EnumName<E> (&table)[N])
{
    if (s.empty()) // 空的 string_view 可能沒有緩衝區：_wcsnicmp 不接受 nullptr
        return std::nullopt;
    for (const auto& e : table)
        if (_wcsnicmp(s.data(), e.name, s.size()) == 0 && e.name[s.size()] == L'\0')
            return e.value;
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// 區段與鍵名
// ---------------------------------------------------------------------------
constexpr wchar_t kSecGeneral[] = L"General";
constexpr wchar_t kSecMedia[] = L"Media";
constexpr wchar_t kSecLayout[] = L"Layout";
constexpr wchar_t kSecSpectrum[] = L"Spectrum";
constexpr wchar_t kSecIdle[] = L"Idle";
constexpr wchar_t kSecAppNames[] = L"AppNames";

std::wstring ItemSection(ItemKind k)
{
    return std::wstring(L"Item.") + ItemId(k);
}

std::wstring_view Trim(std::wstring_view s)
{
    constexpr std::wstring_view ws = L" \t\r\n";
    size_t b = s.find_first_not_of(ws);
    if (b == std::wstring_view::npos)
        return {};
    size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

std::wstring StripQuotes(std::wstring_view s)
{
    if (s.size() >= 2 && ((s.front() == L'"' && s.back() == L'"') || (s.front() == L'\'' && s.back() == L'\'')))
        s = s.substr(1, s.size() - 2);
    return std::wstring(s);
}

// ---------------------------------------------------------------------------
// 讀取：每個欄位只有在值合法時才覆寫（非法 → 保留預設值）
// ---------------------------------------------------------------------------
class IniReader
{
public:
    explicit IniReader(const std::wstring& path) : m_path(path) {}

    std::optional<std::wstring> Raw(const wchar_t* sec, const wchar_t* key) const
    {
        static constexpr wchar_t kMissing[] = L"\x01<missing>\x01";
        std::vector<wchar_t> buf(256);
        for (;;)
        {
            DWORD n = GetPrivateProfileStringW(sec, key, kMissing, buf.data(), static_cast<DWORD>(buf.size()),
                                               m_path.c_str());
            if (static_cast<size_t>(n) + 1 < buf.size() || buf.size() >= 65536)
            {
                std::wstring s(buf.data(), n);
                if (s == kMissing)
                    return std::nullopt;
                return s; // GetPrivateProfileString 已去除前後空白與一對外層引號
            }
            buf.resize(buf.size() * 2);
        }
    }

    void Bool(const wchar_t* sec, const wchar_t* key, bool& out) const
    {
        auto v = Raw(sec, key);
        if (!v)
            return;
        std::wstring_view s = Trim(*v);
        if (s == L"1" || _wcsicmp(std::wstring(s).c_str(), L"true") == 0)
            out = true;
        else if (s == L"0" || _wcsicmp(std::wstring(s).c_str(), L"false") == 0)
            out = false;
    }

    void Int(const wchar_t* sec, const wchar_t* key, int& out, int lo, int hi) const
    {
        auto v = Raw(sec, key);
        if (!v)
            return;
        std::wstring s(Trim(*v));
        if (s.empty())
            return;
        wchar_t* end = nullptr;
        errno = 0;
        long n = wcstol(s.c_str(), &end, 10);
        if (errno != 0 || end == s.c_str() || *end != L'\0' || n < lo || n > hi)
            return;
        out = static_cast<int>(n);
    }

    void Double(const wchar_t* sec, const wchar_t* key, double& out, double lo, double hi) const
    {
        auto v = Raw(sec, key);
        if (!v)
            return;
        std::wstring s(Trim(*v));
        if (s.empty())
            return;
        wchar_t* end = nullptr;
        errno = 0;
        double d = wcstod(s.c_str(), &end); // 本 DLL 的 CRT 使用 "C" locale，小數點固定為 '.'
        if (errno != 0 || end == s.c_str() || *end != L'\0' || !std::isfinite(d) || d < lo || d > hi)
            return;
        out = d;
    }

    void Int(const wchar_t* sec, const wchar_t* key, int& out, IntRange r) const { Int(sec, key, out, r.lo, r.hi); }
    void Double(const wchar_t* sec, const wchar_t* key, double& out, DoubleRange r) const
    {
        Double(sec, key, out, r.lo, r.hi);
    }

    template <class E, size_t N>
    void Enum(const wchar_t* sec, const wchar_t* key, E& out, const EnumName<E> (&table)[N]) const
    {
        auto v = Raw(sec, key);
        if (!v)
            return;
        if (auto e = NameToEnum(Trim(*v), table))
            out = *e;
    }

    void Color(const wchar_t* sec, const wchar_t* key, COLORREF& out) const
    {
        auto v = Raw(sec, key);
        if (!v)
            return;
        if (auto c = ParseHexColor(Trim(*v)))
            out = *c;
    }

    void String(const wchar_t* sec, const wchar_t* key, std::wstring& out) const
    {
        if (auto v = Raw(sec, key))
            out = *v;
    }

    std::vector<std::pair<std::wstring, std::wstring>> Section(const wchar_t* sec) const
    {
        std::vector<wchar_t> buf(4096);
        DWORD n = 0;
        for (;;)
        {
            n = GetPrivateProfileSectionW(sec, buf.data(), static_cast<DWORD>(buf.size()), m_path.c_str());
            if (static_cast<size_t>(n) + 2 < buf.size() || buf.size() >= (1u << 20))
                break;
            buf.resize(buf.size() * 2);
        }
        std::vector<std::pair<std::wstring, std::wstring>> result;
        const wchar_t* p = buf.data();
        const wchar_t* end = buf.data() + n;
        while (p < end && *p != L'\0')
        {
            std::wstring_view line(p);
            p += line.size() + 1;
            line = Trim(line);
            if (line.empty() || line.front() == L';' || line.front() == L'#')
                continue;
            size_t eq = line.find(L'=');
            if (eq == std::wstring_view::npos)
                continue;
            std::wstring key = StripQuotes(Trim(line.substr(0, eq)));
            std::wstring value = StripQuotes(Trim(line.substr(eq + 1)));
            if (!key.empty() && !value.empty())
                result.emplace_back(std::move(key), std::move(value));
        }
        return result;
    }

private:
    const std::wstring& m_path;
};

// 元素清單中的一項：「名稱」後面可接「:位置」（雙行版面）與「@寬度」（文字、頻譜的寬度覆寫）
struct ElementToken
{
    std::wstring_view name;
    std::wstring_view placement; // 沒有 ':' 時為空
    int width{};                 // 沒有 '@' 時為 0
    bool disabled{};             // 前置 '-'
    bool hasPlacement{};
};

std::optional<ElementToken> ParseElementToken(std::wstring_view token)
{
    ElementToken t;
    token = Trim(token);
    if (!token.empty() && token.front() == L'-')
    {
        t.disabled = true;
        token = Trim(token.substr(1));
    }
    if (const size_t at = token.find(L'@'); at != std::wstring_view::npos)
    {
        const std::wstring num(Trim(token.substr(at + 1)));
        wchar_t* end = nullptr;
        errno = 0;
        const long n = wcstol(num.c_str(), &end, 10);
        if (num.empty() || errno != 0 || *end != L'\0' || n < limits::kElementWidth.lo || n > limits::kElementWidth.hi)
            return std::nullopt;
        t.width = static_cast<int>(n);
        token = Trim(token.substr(0, at));
    }
    if (const size_t colon = token.find(L':'); colon != std::wstring_view::npos)
    {
        t.hasPlacement = true;
        t.placement = Trim(token.substr(colon + 1));
        token = Trim(token.substr(0, colon));
    }
    t.name = token;
    return t;
}

// 以 ',' 分隔的元素清單，每個元素必須恰好出現一次；任何一項不合法就整個不採用
template <class Slot, size_t N, class Fn>
std::optional<std::array<Slot, N>> ParseElementList(std::wstring_view s, Fn&& parseOne)
{
    std::array<Slot, N> result{};
    bool seen[N]{};
    size_t count = 0;
    while (true)
    {
        const size_t comma = s.find(L',');
        const auto token = ParseElementToken(s.substr(0, comma));
        if (!token)
            return std::nullopt;
        const std::optional<Slot> slot = parseOne(*token);
        if (!slot || count >= N || seen[static_cast<int>(slot->element)])
            return std::nullopt;
        seen[static_cast<int>(slot->element)] = true;
        result[count++] = *slot;
        if (comma == std::wstring_view::npos)
            break;
        s = s.substr(comma + 1);
    }
    if (count != N)
        return std::nullopt;
    return result;
}

// 「cover,icon,-text@200,spectrum@80」：順序即顯示順序，前置 '-' 表示停用，'@' 後為寬度覆寫（只有文字、頻譜）；
// 四個元素必須各出現一次
std::optional<std::array<PanelElementSlot, kPanelElementCount>> ParsePanelElements(std::wstring_view s)
{
    return ParseElementList<PanelElementSlot, kPanelElementCount>(
        s,
        [](const ElementToken& t) -> std::optional<PanelElementSlot>
        {
            auto e = NameToEnum(t.name, kPanelElementNames);
            if (!e || t.hasPlacement)
                return std::nullopt;
            return PanelElementSlot{ *e, !t.disabled, HasWidthOverride(*e) ? t.width : 0 };
        });
}

std::wstring FormatPanelElements(const std::array<PanelElementSlot, kPanelElementCount>& slots)
{
    std::wstring s;
    for (const auto& slot : slots)
    {
        if (!s.empty())
            s += L',';
        if (!slot.enabled)
            s += L'-';
        s += EnumToName(slot.element, kPanelElementNames);
        if (slot.width > 0 && HasWidthOverride(slot.element))
            s += std::format(L"@{}", slot.width);
    }
    return s;
}

// 「cover:left,icon:row1,line1:row1@200,spectrum:row2,line2:hidden」：位置相同的元素依清單順序由左到右；
// 五個元素必須各出現一次
std::optional<std::array<DoubleElementSlot, kDoubleElementCount>> ParseDoubleElements(std::wstring_view s)
{
    return ParseElementList<DoubleElementSlot, kDoubleElementCount>(
        s,
        [](const ElementToken& t) -> std::optional<DoubleElementSlot>
        {
            auto e = NameToEnum(t.name, kDoubleElementNames);
            auto p = NameToEnum(t.placement, kDoublePlacementNames);
            if (!e || !p || t.disabled)
                return std::nullopt;
            return DoubleElementSlot{ *e, *p, HasWidthOverride(*e) ? t.width : 0 };
        });
}

std::wstring FormatDoubleElements(const std::array<DoubleElementSlot, kDoubleElementCount>& slots)
{
    std::wstring s;
    for (const auto& slot : slots)
    {
        if (!s.empty())
            s += L',';
        s += EnumToName(slot.element, kDoubleElementNames);
        s += L':';
        s += EnumToName(slot.placement, kDoublePlacementNames);
        if (slot.width > 0 && HasWidthOverride(slot.element))
            s += std::format(L"@{}", slot.width);
    }
    return s;
}

// 舊版設定 → 元素清單。同一種內容出現在兩行時只保留第一行（新版每個元素只有一個位置）。
std::array<DoubleElementSlot, kDoubleElementCount> ConvertLegacyDouble(LegacyCover cover, LegacyLine line1,
                                                                       LegacyLine line2)
{
    std::array<DoubleElementSlot, kDoubleElementCount> result{};
    size_t count = 0;
    bool used[kDoubleElementCount]{};
    auto add = [&](DoubleElement e, DoublePlacement p)
    {
        if (used[static_cast<int>(e)])
            return;
        used[static_cast<int>(e)] = true;
        result[count++] = { e, p };
    };
    if (cover != LegacyCover::None)
        add(DoubleElement::Cover, cover == LegacyCover::Left ? DoublePlacement::Left : DoublePlacement::Right);
    auto add_line = [&](LegacyLine line, DoublePlacement row)
    {
        switch (line)
        {
        case LegacyLine::IconAndLine1:
            if (used[static_cast<int>(DoubleElement::Line1)])
                return;
            add(DoubleElement::StatusIcon, row);
            add(DoubleElement::Line1, row);
            break;
        case LegacyLine::Line2: add(DoubleElement::Line2, row); break;
        case LegacyLine::Spectrum: add(DoubleElement::Spectrum, row); break;
        case LegacyLine::None:
        default: break;
        }
    };
    add_line(line1, DoublePlacement::Row1);
    add_line(line2, DoublePlacement::Row2);
    for (DoubleElement e : { DoubleElement::Cover, DoubleElement::StatusIcon, DoubleElement::Line1,
                             DoubleElement::Spectrum, DoubleElement::Line2 })
        add(e, DoublePlacement::Hidden);
    return result;
}

// ---------------------------------------------------------------------------
// 檔案工具
// ---------------------------------------------------------------------------
bool FileExists(const std::wstring& path)
{
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool WriteAll(HANDLE h, const void* data, size_t size)
{
    const auto* p = static_cast<const BYTE*>(data);
    while (size > 0)
    {
        DWORD chunk = static_cast<DWORD>((std::min)(size, static_cast<size_t>(1u << 20)));
        DWORD written = 0;
        if (!WriteFile(h, p, chunk, &written, nullptr) || written == 0)
            return false;
        p += written;
        size -= written;
    }
    return true;
}

std::optional<std::vector<BYTE>> ReadAllBytes(const std::wstring& path)
{
    UniqueHandle h = MakeUniqueHandle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h)
        return std::nullopt;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h.get(), &size) || size.QuadPart > (16 << 20))
        return std::nullopt;
    std::vector<BYTE> data(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (!data.empty() && (!ReadFile(h.get(), data.data(), static_cast<DWORD>(data.size()), &read, nullptr) ||
                          read != data.size()))
        return std::nullopt;
    return data;
}

constexpr BYTE kUtf16LeBom[2]{ 0xFF, 0xFE };

// 以 BOM + UTF-16 LE 內容寫成新檔（先寫暫存檔再取代，避免寫到一半）
bool WriteUtf16File(const std::wstring& path, std::wstring_view text)
{
    std::wstring tmp = path + L".tmp";
    {
        UniqueHandle h = MakeUniqueHandle(
            CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h)
            return false;
        if (!WriteAll(h.get(), kUtf16LeBom, sizeof(kUtf16LeBom)) ||
            !WriteAll(h.get(), text.data(), text.size() * sizeof(wchar_t)))
        {
            h.reset();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// WritePrivateProfileStringW 只有在檔案以 UTF-16 LE BOM 開頭時才會寫入 Unicode；
// 使用者若把檔案另存成 UTF-8／ANSI，在讀寫之前先轉回 UTF-16 LE。
bool NormalizeToUtf16(const std::wstring& path)
{
    auto bytes = ReadAllBytes(path);
    if (!bytes)
        return false;
    const auto& b = *bytes;
    if (b.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE)
        return true;

    std::wstring text;
    if (b.size() >= 2 && b[0] == 0xFE && b[1] == 0xFF) // UTF-16 BE
    {
        for (size_t i = 2; i + 1 < b.size(); i += 2)
            text += static_cast<wchar_t>((b[i] << 8) | b[i + 1]);
    }
    else
    {
        const char* src = reinterpret_cast<const char*>(b.data());
        int len = static_cast<int>(b.size());
        if (len >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
        {
            src += 3;
            len -= 3;
        }
        if (len > 0)
        {
            UINT cp = CP_UTF8;
            int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, src, len, nullptr, 0);
            if (n <= 0)
            {
                cp = CP_ACP;
                n = MultiByteToWideChar(CP_ACP, 0, src, len, nullptr, 0);
            }
            if (n <= 0)
                return false;
            text.resize(static_cast<size_t>(n));
            MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, src, len, text.data(), n);
        }
    }
    return WriteUtf16File(path, text);
}

constexpr wchar_t kNewFileHeader[] =
    L"; TrafficMonitor Audio Visualizer 設定檔（UTF-16 LE）\r\n"
    L"; 可以直接編輯，存檔後約 1 秒內自動套用；非法的值會改回預設值。\r\n"
    L"\r\n";

constexpr wchar_t kAppNamesTemplate[] =
    L"\r\n[AppNames]\r\n"
    L"; 來源 App 的顯示名稱：AUMID 子字串=顯示名稱（不分大小寫），優先於內建對照表。例如：\r\n"
    L"; MyPlayer.exe=My Player\r\n";

bool AppendUtf16(const std::wstring& path, std::wstring_view text)
{
    UniqueHandle h = MakeUniqueHandle(
        CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    return h && WriteAll(h.get(), text.data(), text.size() * sizeof(wchar_t));
}

class IniWriter
{
public:
    explicit IniWriter(const std::wstring& path) : m_path(path) {}

    void Raw(const wchar_t* sec, const wchar_t* key, const std::wstring& value)
    {
        if (!WritePrivateProfileStringW(sec, key, value.c_str(), m_path.c_str()))
            m_ok = false;
    }
    void Delete(const wchar_t* sec, const wchar_t* key)
    {
        // 鍵不存在時也回傳成功
        if (!WritePrivateProfileStringW(sec, key, nullptr, m_path.c_str()))
            m_ok = false;
    }
    void Bool(const wchar_t* sec, const wchar_t* key, bool v) { Raw(sec, key, v ? L"1" : L"0"); }
    void Int(const wchar_t* sec, const wchar_t* key, int v) { Raw(sec, key, std::to_wstring(v)); }
    void Double(const wchar_t* sec, const wchar_t* key, double v) { Raw(sec, key, std::format(L"{}", v)); }
    void Color(const wchar_t* sec, const wchar_t* key, COLORREF c) { Raw(sec, key, FormatHexColor(c)); }
    template <class E, size_t N>
    void Enum(const wchar_t* sec, const wchar_t* key, E v, const EnumName<E> (&table)[N])
    {
        Raw(sec, key, EnumToName(v, table));
    }
    // 字串一律加上引號：GetPrivateProfileString 會去掉前後空白，加引號才能保留
    void String(const wchar_t* sec, const wchar_t* key, const std::wstring& v)
    {
        std::wstring s;
        s.reserve(v.size() + 2);
        s += L'"';
        for (wchar_t ch : v)
            if (ch != L'\r' && ch != L'\n')
                s += ch;
        s += L'"';
        Raw(sec, key, s);
    }

    bool Ok() const { return m_ok; }

private:
    const std::wstring& m_path;
    bool m_ok{ true };
};

bool IsDirectoryWritable(const std::wstring& dir)
{
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring probe = dir + L"~AudioVisualizer.write-test";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(h);
    return true;
}

std::wstring WithTrailingSlash(std::wstring dir)
{
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/')
        dir += L'\\';
    return dir;
}

} // namespace

// ---------------------------------------------------------------------------
// 公開函式
// ---------------------------------------------------------------------------
std::optional<COLORREF> ParseHexColor(std::wstring_view s)
{
    if (s.size() != 7 || s[0] != L'#')
        return std::nullopt;
    unsigned v = 0;
    for (size_t i = 1; i < 7; ++i)
    {
        wchar_t ch = s[i];
        unsigned d = 0;
        if (ch >= L'0' && ch <= L'9')
            d = ch - L'0';
        else if (ch >= L'a' && ch <= L'f')
            d = ch - L'a' + 10;
        else if (ch >= L'A' && ch <= L'F')
            d = ch - L'A' + 10;
        else
            return std::nullopt;
        v = (v << 4) | d;
    }
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

std::wstring FormatHexColor(COLORREF c)
{
    return std::format(L"#{:02X}{:02X}{:02X}", GetRValue(c), GetGValue(c), GetBValue(c));
}

std::optional<std::uint64_t> GetFileWriteTime(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return std::nullopt;
    return (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
}

Config LoadConfig(const std::wstring& path)
{
    Config c;
    if (!FileExists(path))
        return c;
    NormalizeToUtf16(path);

    const IniReader r(path);
    // 一般
    r.Bool(kSecGeneral, L"DoubleClickOpensSettings", c.doubleClickOpensSettings);
    {
        int fps = c.fps;
        r.Int(kSecGeneral, L"Fps", fps, 15, 60);
        if (fps == 15 || fps == 30 || fps == 60)
            c.fps = fps;
    }
    r.Enum(kSecGeneral, L"Language", c.language, kLanguageNames);
    r.Bool(kSecGeneral, L"CustomTextColorEnabled", c.customTextColorEnabled);
    r.Color(kSecGeneral, L"CustomTextColor", c.customTextColor);

    // 媒體資訊
    r.Bool(kSecMedia, L"TextEnabled", c.textEnabled);
    r.String(kSecMedia, L"TemplateSingle", c.templateSingle);
    r.String(kSecMedia, L"TemplateLine1", c.templateLine1);
    r.String(kSecMedia, L"TemplateLine2", c.templateLine2);
    r.String(kSecMedia, L"NoMediaText", c.noMediaText);
    r.Int(kSecMedia, L"TextMaxWidth", c.textMaxWidth, limits::kTextMaxWidth);
    r.Int(kSecMedia, L"MarqueeSpeed", c.marqueeSpeed, limits::kMarqueeSpeed);
    r.Double(kSecMedia, L"MarqueePause", c.marqueePauseSec, limits::kMarqueePause);
    r.Int(kSecMedia, L"MarqueeGap", c.marqueeGap, limits::kMarqueeGap);
    r.Bool(kSecMedia, L"MarqueeFadeEdges", c.marqueeFadeEdges);
    r.Bool(kSecMedia, L"CoverEnabled", c.coverEnabled);
    r.Int(kSecMedia, L"CoverRadius", c.coverRadius, limits::kCoverRadius);
    r.Bool(kSecMedia, L"StatusIconEnabled", c.statusIconEnabled);
    r.Enum(kSecMedia, L"StatusIconColor", c.statusIconColor, kIconColorNames);

    // 版面
    if (auto v = r.Raw(kSecLayout, L"PanelElements"))
        if (auto slots = ParsePanelElements(*v))
            c.panelElements = *slots;
    {
        std::optional<std::array<DoubleElementSlot, kDoubleElementCount>> slots;
        if (auto v = r.Raw(kSecLayout, L"DoubleElements"))
            slots = ParseDoubleElements(*v);
        if (!slots && (r.Raw(kSecLayout, L"DoubleCover") || r.Raw(kSecLayout, L"DoubleLine1") ||
                       r.Raw(kSecLayout, L"DoubleLine2")))
        {
            // 舊版設定檔：缺少或不合法的鍵使用舊版的預設值
            LegacyCover cover = LegacyCover::Left;
            LegacyLine line1 = LegacyLine::IconAndLine1;
            LegacyLine line2 = LegacyLine::Spectrum;
            r.Enum(kSecLayout, L"DoubleCover", cover, kLegacyCoverNames);
            r.Enum(kSecLayout, L"DoubleLine1", line1, kLegacyLineNames);
            r.Enum(kSecLayout, L"DoubleLine2", line2, kLegacyLineNames);
            slots = ConvertLegacyDouble(cover, line1, line2);
        }
        if (slots)
            c.doubleElements = *slots;
    }
    r.Enum(kSecLayout, L"SliceGap", c.sliceGap, kSliceGapNames);
    for (int i = 0; i < kItemCount; ++i)
    {
        auto kind = static_cast<ItemKind>(i);
        std::wstring sec = ItemSection(kind);
        ItemLayoutConfig& item = c.items[i];
        if (!IsSlice(kind))
            r.Bool(sec.c_str(), L"DoubleLineExclusive", item.doubleLineExclusive);
        if (kind == ItemKind::MediaPanel || kind == ItemKind::MediaInfo)
            r.Enum(sec.c_str(), L"LayoutMode", item.mode, kLayoutModeNames);
        r.Int(sec.c_str(), L"Padding", item.padding, limits::kPadding);
        r.Int(sec.c_str(), L"Spacing", item.spacing, limits::kSpacing);
    }

    // 頻譜
    r.Bool(kSecSpectrum, L"Enabled", c.spectrumEnabled);
    r.Int(kSecSpectrum, L"Bands", c.bands, limits::kBands);
    r.Int(kSecSpectrum, L"BarWidth", c.barWidth, limits::kBarWidth);
    r.Int(kSecSpectrum, L"BarGap", c.barGap, limits::kBarGap);
    r.Int(kSecSpectrum, L"BarRadius", c.barRadius, limits::kBarRadius);
    r.Int(kSecSpectrum, L"MaxWidth", c.spectrumMaxWidth, limits::kSpectrumMaxWidth);
    r.Double(kSecSpectrum, L"Gain", c.gain, limits::kGain);
    r.Double(kSecSpectrum, L"NoiseFloorDb", c.noiseFloorDb, limits::kNoiseFloorDb);
    r.Int(kSecSpectrum, L"AttackMs", c.attackMs, limits::kAttackMs);
    r.Int(kSecSpectrum, L"DecayMs", c.decayMs, limits::kDecayMs);
    r.Enum(kSecSpectrum, L"BandValue", c.bandValue, kBandValueNames);
    r.Bool(kSecSpectrum, L"Peak", c.peakEnabled);
    r.Int(kSecSpectrum, L"PeakHoldMs", c.peakHoldMs, limits::kPeakHoldMs);
    r.Double(kSecSpectrum, L"PeakFallSpeed", c.peakFallSpeed, limits::kPeakFallSpeed);
    r.Enum(kSecSpectrum, L"ColorMode", c.colorMode, kColorModeNames);
    r.Color(kSecSpectrum, L"SolidColor", c.solidColor);
    r.Color(kSecSpectrum, L"BottomColor", c.gradientBottom);
    r.Color(kSecSpectrum, L"TopColor", c.gradientTop);
    r.Enum(kSecSpectrum, L"PeakColorMode", c.peakColorMode, kPeakColorNames);
    r.Color(kSecSpectrum, L"PeakColor", c.peakColor);
    r.Enum(kSecSpectrum, L"Style", c.style, kStyleNames);
    r.Int(kSecSpectrum, L"MinFreq", c.minFreqHz, limits::kMinFreqHz);
    r.Int(kSecSpectrum, L"MaxFreq", c.maxFreqHz, limits::kMaxFreqHz);
    r.Enum(kSecSpectrum, L"FreqScale", c.freqScale, kFreqScaleNames);
    r.Double(kSecSpectrum, L"MaxDb", c.maxDb, limits::kMaxDb);
    r.Enum(kSecSpectrum, L"Channels", c.channels, kChannelNames);
    r.Enum(kSecSpectrum, L"BarMirror", c.barMirror, kBarMirrorNames);
    r.Int(kSecSpectrum, L"PeakAverage", c.peakAverage, limits::kPeakAverage);
    r.Bool(kSecSpectrum, L"Led", c.ledEnabled);
    r.Int(kSecSpectrum, L"LedHeight", c.ledHeight, limits::kLedHeight);
    r.Int(kSecSpectrum, L"LedGap", c.ledGap, limits::kLedGap);
    r.Int(kSecSpectrum, L"MinBarHeight", c.minBarHeight, limits::kMinBarHeight);
    r.Bool(kSecSpectrum, L"LineMirror", c.lineMirror);
    r.Enum(kSecSpectrum, L"LineFill", c.lineFill, kLineFillNames);
    r.Int(kSecSpectrum, L"LineFillAlpha", c.lineFillAlpha, limits::kFillAlpha);
    r.Double(kSecSpectrum, L"LineWidth", c.lineWidth, limits::kLineWidth);
    r.Bool(kSecSpectrum, L"LineSmooth", c.lineSmooth);
    r.Double(kSecSpectrum, L"SpectrogramSeconds", c.spectrogramSeconds, limits::kSpectrogramSeconds);
    r.Enum(kSecSpectrum, L"SpectrogramColors", c.spectrogramColors, kSpectrogramColorNames);
    r.Double(kSecSpectrum, L"SpectrogramGamma", c.spectrogramGamma, limits::kSpectrogramGamma);
    r.Enum(kSecSpectrum, L"SpectrogramBackground", c.spectrogramBackground, kSpectrogramBackgroundNames);
    r.Double(kSecSpectrum, L"WaveLineWidth", c.waveLineWidth, limits::kLineWidth);
    r.Int(kSecSpectrum, L"WaveMs", c.waveMs, limits::kWaveMs);
    r.Bool(kSecSpectrum, L"WaveFill", c.waveFill);
    r.Int(kSecSpectrum, L"WaveFillAlpha", c.waveFillAlpha, limits::kFillAlpha);
    // 最高頻率至少要是最低頻率的兩倍：不成立時兩者都改回預設值
    if (c.maxFreqHz < 2 * c.minFreqHz)
    {
        const Config d;
        c.minFreqHz = d.minFreqHz;
        c.maxFreqHz = d.maxFreqHz;
    }

    // 閒置
    r.Enum(kSecIdle, L"Condition", c.idleCondition, kIdleConditionNames);
    r.Double(kSecIdle, L"SilenceThresholdDb", c.silenceThresholdDb, limits::kSilenceThresholdDb);
    r.Int(kSecIdle, L"DelaySec", c.idleDelaySec, limits::kIdleDelaySec);
    r.Enum(kSecIdle, L"Behavior", c.idleBehavior, kIdleBehaviorNames);

    c.appNames = r.Section(kSecAppNames);
    return c;
}

bool SaveConfig(const std::wstring& path, const Config& c)
{
    bool created = false;
    if (!FileExists(path))
    {
        if (!WriteUtf16File(path, kNewFileHeader))
            return false;
        created = true;
    }
    else if (!NormalizeToUtf16(path))
    {
        return false;
    }

    IniWriter w(path);
    w.Bool(kSecGeneral, L"DoubleClickOpensSettings", c.doubleClickOpensSettings);
    w.Int(kSecGeneral, L"Fps", c.fps);
    w.Enum(kSecGeneral, L"Language", c.language, kLanguageNames);
    w.Bool(kSecGeneral, L"CustomTextColorEnabled", c.customTextColorEnabled);
    w.Color(kSecGeneral, L"CustomTextColor", c.customTextColor);

    w.Bool(kSecMedia, L"TextEnabled", c.textEnabled);
    w.String(kSecMedia, L"TemplateSingle", c.templateSingle);
    w.String(kSecMedia, L"TemplateLine1", c.templateLine1);
    w.String(kSecMedia, L"TemplateLine2", c.templateLine2);
    w.String(kSecMedia, L"NoMediaText", c.noMediaText);
    w.Int(kSecMedia, L"TextMaxWidth", c.textMaxWidth);
    w.Int(kSecMedia, L"MarqueeSpeed", c.marqueeSpeed);
    w.Double(kSecMedia, L"MarqueePause", c.marqueePauseSec);
    w.Int(kSecMedia, L"MarqueeGap", c.marqueeGap);
    w.Bool(kSecMedia, L"MarqueeFadeEdges", c.marqueeFadeEdges);
    w.Bool(kSecMedia, L"CoverEnabled", c.coverEnabled);
    w.Int(kSecMedia, L"CoverRadius", c.coverRadius);
    w.Bool(kSecMedia, L"StatusIconEnabled", c.statusIconEnabled);
    w.Enum(kSecMedia, L"StatusIconColor", c.statusIconColor, kIconColorNames);

    w.Raw(kSecLayout, L"PanelElements", FormatPanelElements(c.panelElements));
    w.Raw(kSecLayout, L"DoubleElements", FormatDoubleElements(c.doubleElements));
    // 舊版的雙行版面鍵已由 DoubleElements 取代：刪除，避免兩者不一致
    w.Delete(kSecLayout, L"DoubleCover");
    w.Delete(kSecLayout, L"DoubleLine1");
    w.Delete(kSecLayout, L"DoubleLine2");
    w.Enum(kSecLayout, L"SliceGap", c.sliceGap, kSliceGapNames);
    for (int i = 0; i < kItemCount; ++i)
    {
        auto kind = static_cast<ItemKind>(i);
        std::wstring sec = ItemSection(kind);
        const ItemLayoutConfig& item = c.items[i];
        if (!IsSlice(kind))
            w.Bool(sec.c_str(), L"DoubleLineExclusive", item.doubleLineExclusive);
        if (kind == ItemKind::MediaPanel || kind == ItemKind::MediaInfo)
            w.Enum(sec.c_str(), L"LayoutMode", item.mode, kLayoutModeNames);
        w.Int(sec.c_str(), L"Padding", item.padding);
        w.Int(sec.c_str(), L"Spacing", item.spacing);
    }

    w.Bool(kSecSpectrum, L"Enabled", c.spectrumEnabled);
    w.Int(kSecSpectrum, L"Bands", c.bands);
    w.Int(kSecSpectrum, L"BarWidth", c.barWidth);
    w.Int(kSecSpectrum, L"BarGap", c.barGap);
    w.Int(kSecSpectrum, L"BarRadius", c.barRadius);
    w.Int(kSecSpectrum, L"MaxWidth", c.spectrumMaxWidth);
    w.Double(kSecSpectrum, L"Gain", c.gain);
    w.Double(kSecSpectrum, L"NoiseFloorDb", c.noiseFloorDb);
    w.Int(kSecSpectrum, L"AttackMs", c.attackMs);
    w.Int(kSecSpectrum, L"DecayMs", c.decayMs);
    w.Enum(kSecSpectrum, L"BandValue", c.bandValue, kBandValueNames);
    w.Bool(kSecSpectrum, L"Peak", c.peakEnabled);
    w.Int(kSecSpectrum, L"PeakHoldMs", c.peakHoldMs);
    w.Double(kSecSpectrum, L"PeakFallSpeed", c.peakFallSpeed);
    w.Enum(kSecSpectrum, L"ColorMode", c.colorMode, kColorModeNames);
    w.Color(kSecSpectrum, L"SolidColor", c.solidColor);
    w.Color(kSecSpectrum, L"BottomColor", c.gradientBottom);
    w.Color(kSecSpectrum, L"TopColor", c.gradientTop);
    w.Enum(kSecSpectrum, L"PeakColorMode", c.peakColorMode, kPeakColorNames);
    w.Color(kSecSpectrum, L"PeakColor", c.peakColor);
    w.Enum(kSecSpectrum, L"Style", c.style, kStyleNames);
    w.Int(kSecSpectrum, L"MinFreq", c.minFreqHz);
    w.Int(kSecSpectrum, L"MaxFreq", c.maxFreqHz);
    w.Enum(kSecSpectrum, L"FreqScale", c.freqScale, kFreqScaleNames);
    w.Double(kSecSpectrum, L"MaxDb", c.maxDb);
    w.Enum(kSecSpectrum, L"Channels", c.channels, kChannelNames);
    w.Enum(kSecSpectrum, L"BarMirror", c.barMirror, kBarMirrorNames);
    w.Int(kSecSpectrum, L"PeakAverage", c.peakAverage);
    w.Bool(kSecSpectrum, L"Led", c.ledEnabled);
    w.Int(kSecSpectrum, L"LedHeight", c.ledHeight);
    w.Int(kSecSpectrum, L"LedGap", c.ledGap);
    w.Int(kSecSpectrum, L"MinBarHeight", c.minBarHeight);
    w.Bool(kSecSpectrum, L"LineMirror", c.lineMirror);
    w.Enum(kSecSpectrum, L"LineFill", c.lineFill, kLineFillNames);
    w.Int(kSecSpectrum, L"LineFillAlpha", c.lineFillAlpha);
    w.Double(kSecSpectrum, L"LineWidth", c.lineWidth);
    w.Bool(kSecSpectrum, L"LineSmooth", c.lineSmooth);
    w.Double(kSecSpectrum, L"SpectrogramSeconds", c.spectrogramSeconds);
    w.Enum(kSecSpectrum, L"SpectrogramColors", c.spectrogramColors, kSpectrogramColorNames);
    w.Double(kSecSpectrum, L"SpectrogramGamma", c.spectrogramGamma);
    w.Enum(kSecSpectrum, L"SpectrogramBackground", c.spectrogramBackground, kSpectrogramBackgroundNames);
    w.Double(kSecSpectrum, L"WaveLineWidth", c.waveLineWidth);
    w.Int(kSecSpectrum, L"WaveMs", c.waveMs);
    w.Bool(kSecSpectrum, L"WaveFill", c.waveFill);
    w.Int(kSecSpectrum, L"WaveFillAlpha", c.waveFillAlpha);

    w.Enum(kSecIdle, L"Condition", c.idleCondition, kIdleConditionNames);
    w.Double(kSecIdle, L"SilenceThresholdDb", c.silenceThresholdDb);
    w.Int(kSecIdle, L"DelaySec", c.idleDelaySec);
    w.Enum(kSecIdle, L"Behavior", c.idleBehavior, kIdleBehaviorNames);

    bool ok = w.Ok();
    if (created)
    {
        // [AppNames] 放在最後並附上說明；已存在的檔案不改動這個區段
        ok = AppendUtf16(path, kAppNamesTemplate) && ok;
        for (const auto& [key, value] : c.appNames)
            w.Raw(kSecAppNames, key.c_str(), value);
        ok = w.Ok() && ok;
    }
    return ok;
}

std::wstring ResolveConfigDirectory(const std::wstring& hostConfigDir)
{
    if (!hostConfigDir.empty())
    {
        std::wstring dir = WithTrailingSlash(hostConfigDir);
        if (IsDirectoryWritable(dir))
            return dir;
    }

    wchar_t dll_path[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(ThisModule(), dll_path, static_cast<DWORD>(std::size(dll_path)));
    if (n > 0 && n < std::size(dll_path))
    {
        std::wstring dir(dll_path, n);
        size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
        {
            dir.resize(slash + 1);
            if (IsDirectoryWritable(dir))
                return dir;
        }
    }

    wchar_t local[MAX_PATH * 4]{};
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local)));
    if (n > 0 && n < std::size(local))
    {
        std::wstring dir = WithTrailingSlash(local) + L"TrafficMonitorAudioVisualizer\\";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return WithTrailingSlash(hostConfigDir);
}

// ---------------------------------------------------------------------------
// ConfigStore
// ---------------------------------------------------------------------------
void ConfigStore::Initialize(const std::wstring& path)
{
    if (m_ready.load(std::memory_order_acquire))
        return;
    Config cfg;
    if (FileExists(path))
        cfg = LoadConfig(path);
    else if (!SaveConfig(path, cfg))
        DebugLog(L"無法建立設定檔：{}", path);

    {
        std::lock_guard lock(m_mutex);
        m_config = std::make_shared<const Config>(std::move(cfg));
        m_path = path;
    }
    m_knownWriteTime = GetFileWriteTime(path).value_or(0);
    m_ready.store(true, std::memory_order_release);
}

std::shared_ptr<const Config> ConfigStore::Get() const
{
    std::lock_guard lock(m_mutex);
    return m_config;
}

bool ConfigStore::Apply(Config cfg)
{
    std::wstring path = Path();
    bool ok = path.empty() || SaveConfig(path, cfg);
    {
        std::lock_guard lock(m_mutex);
        m_config = std::make_shared<const Config>(std::move(cfg));
    }
    if (!path.empty())
        m_knownWriteTime = GetFileWriteTime(path).value_or(0);
    m_reloadPending = false;
    return ok;
}

void ConfigStore::CheckExternalChange() noexcept
{
    if (!m_ready.load(std::memory_order_acquire))
        return;
    // m_path 在 m_ready 之前寫入、之後不再改變，可以不加鎖讀取
    auto t = GetFileWriteTime(m_path);
    if (t && *t != m_knownWriteTime.load())
        m_reloadPending = true;
}

bool ConfigStore::ReloadIfChanged()
{
    if (!m_ready.load(std::memory_order_acquire) || !m_reloadPending.exchange(false))
        return false;
    Config cfg = LoadConfig(m_path);
    // 載入時可能把編碼轉成 UTF-16（會改變修改時間），所以載入之後才記錄
    m_knownWriteTime = GetFileWriteTime(m_path).value_or(0);
    std::lock_guard lock(m_mutex);
    if (cfg == *m_config)
        return false;
    m_config = std::make_shared<const Config>(std::move(cfg));
    return true;
}

std::wstring ConfigStore::Path() const
{
    std::lock_guard lock(m_mutex);
    return m_path;
}

} // namespace av
