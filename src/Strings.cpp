#include "Strings.h"

#include "resource.h"

#include <array>
#include <map>
#include <mutex>

namespace av
{
namespace
{
// 載入這個範圍內所有存在的字串：新增字串時不必另外登記（步驟 3 曾因漏登記而讀到空字串）。
// 1000–1199：一般字串；2000–2999：設定視窗的控制項文字（字串 ID = 控制項 ID）。
constexpr unsigned kFirstStringId = 1000;
constexpr unsigned kLastStringId = 2999;

constexpr LANGID kLangIds[2]{
    MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL),
    MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US),
};

using Table = std::map<unsigned, std::wstring>;

// 直接讀取 RT_STRING 區塊：每個區塊 16 個字串，每個字串以 WORD 長度開頭（不含結尾 0）
void LoadBlock(unsigned block, LANGID lang, Table& out)
{
    HMODULE mod = ThisModule();
    HRSRC res = FindResourceExW(mod, RT_STRING, MAKEINTRESOURCEW(block + 1), lang);
    if (res == nullptr)
        return;
    HGLOBAL handle = LoadResource(mod, res);
    if (handle == nullptr)
        return;
    const auto* p = static_cast<const WCHAR*>(LockResource(handle));
    if (p == nullptr)
        return;
    const WCHAR* end = p + SizeofResource(mod, res) / sizeof(WCHAR);
    for (unsigned i = 0; i < 16 && p < end; ++i)
    {
        const unsigned len = *p;
        if (p + 1 + len > end)
            return;
        if (len > 0)
            out[block * 16 + i] = std::wstring(p + 1, len);
        p += 1 + len;
    }
}

const std::array<Table, 2>& Tables()
{
    static std::array<Table, 2> tables;
    static std::once_flag once;
    std::call_once(once,
                   []
                   {
                       Table zh, en;
                       for (unsigned block = kFirstStringId / 16; block <= kLastStringId / 16; ++block)
                       {
                           LoadBlock(block, kLangIds[0], zh);
                           LoadBlock(block, kLangIds[1], en);
                       }
                       // 只有一種語言有的字串，另一種語言也使用它
                       tables[0] = zh;
                       tables[1] = en;
                       for (const auto& [id, text] : en)
                           tables[0].try_emplace(id, text);
                       for (const auto& [id, text] : zh)
                           tables[1].try_emplace(id, text);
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
