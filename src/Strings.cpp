#include "Strings.h"

#include "resource.h"

#include <array>
#include <map>
#include <mutex>

namespace av
{
namespace
{
// 載入這個範圍內所有存在的字串：新增字串時不必另外登記（步驟 3 曾因漏登記而讀到空字串）
constexpr unsigned kFirstStringId = 1000;
constexpr unsigned kLastStringId = 1199;

constexpr LANGID kLangIds[2]{
    MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL),
    MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
};

// 直接讀取 RT_STRING 區塊：每個區塊 16 個字串，每個字串以 WORD 長度開頭（不含結尾 0）
std::wstring LoadStringForLanguage(unsigned id, LANGID lang)
{
    HMODULE mod = ThisModule();
    HRSRC res = FindResourceExW(mod, RT_STRING, MAKEINTRESOURCEW(id / 16 + 1), lang);
    if (res == nullptr)
        return {};
    HGLOBAL handle = LoadResource(mod, res);
    if (handle == nullptr)
        return {};
    const auto* p = static_cast<const WCHAR*>(LockResource(handle));
    if (p == nullptr)
        return {};
    const WCHAR* end = p + SizeofResource(mod, res) / sizeof(WCHAR);
    for (unsigned i = 0; i < id % 16; ++i)
    {
        if (p >= end)
            return {};
        p += 1 + *p;
    }
    if (p >= end || p + 1 + *p > end)
        return {};
    return std::wstring(p + 1, *p);
}

using Table = std::map<unsigned, std::wstring>;

const std::array<Table, 2>& Tables()
{
    static std::array<Table, 2> tables;
    static std::once_flag once;
    std::call_once(once,
                   []
                   {
                       for (unsigned id = kFirstStringId; id <= kLastStringId; ++id)
                       {
                           std::wstring en = LoadStringForLanguage(id, kLangIds[1]);
                           std::wstring zh = LoadStringForLanguage(id, kLangIds[0]);
                           if (en.empty() && zh.empty())
                               continue;
                           tables[0][id] = zh.empty() ? en : zh;
                           tables[1][id] = en.empty() ? zh : en;
                       }
                   });
    return tables;
}

} // namespace

UiLanguage ResolveUiLanguage(LanguageSetting setting, unsigned short hostLanguageId)
{
    switch (setting)
    {
    case LanguageSetting::ZhTW: return UiLanguage::ZhTW;
    case LanguageSetting::English: return UiLanguage::English;
    case LanguageSetting::Auto:
    default:
    {
        LANGID lang = hostLanguageId != 0 ? hostLanguageId : GetUserDefaultUILanguage();
        return PRIMARYLANGID(lang) == LANG_CHINESE ? UiLanguage::ZhTW : UiLanguage::English;
    }
    }
}

const std::wstring& Str(unsigned id, UiLanguage lang)
{
    static const std::wstring empty;
    const Table& table = Tables()[lang == UiLanguage::ZhTW ? 0 : 1];
    auto it = table.find(id);
    return it != table.end() ? it->second : empty;
}

} // namespace av
