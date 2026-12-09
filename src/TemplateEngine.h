// Schema 模板引擎（規格 A.2、A.4）：純函式，與 WinRT／宿主無關
//
// 語法：
//   {field}            插入欄位值
//   [ ... ]            可選區段：區段內（不含巢狀子區段）任何一個佔位符為空，整段移除；可巢狀
//   \[ \] \{ \} \\     跳脫字元，輸出字面符號
// 容錯：
//   不認得的佔位符（例如打錯字的 {titel}）原樣輸出且不算空值，方便使用者發現錯誤；
//   沒有對應 '}' 的 '{'、多出來的 ']'、其他字元前的 '\' 都當作一般字元；
//   沒有對應 ']' 的 '[' 視為延伸到模板結尾的區段。
#pragma once

#include "MediaTypes.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace av
{
// 回傳欄位值；nullopt 表示不認得這個佔位符
using FieldLookup = std::function<std::optional<std::wstring>(std::wstring_view name)>;

// 展開模板（不修剪空白）
std::wstring ExpandTemplate(std::wstring_view tmpl, const FieldLookup& lookup);

// 修剪前後空白（A.4：只做這個，不做其他猜測式清理）
std::wstring TrimWhitespace(std::wstring_view s);

// A.2 的 10 個欄位（已轉成文字）
struct MediaFieldValues
{
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring albumArtist;
    std::wstring subtitle;
    std::wstring track;       // 0 → 空
    std::wstring totalTracks; // 0 → 空
    std::wstring genres;      // 以 ", " 串接
    std::wstring app;         // 可讀的 App 名稱（A.3）
    std::wstring status;      // 在地化的播放狀態
};

// appName、statusText 由呼叫端依設定與介面語言決定。沒有工作階段時所有欄位都是空的。
MediaFieldValues MakeMediaFieldValues(const MediaSnapshot& snapshot, std::wstring appName, std::wstring statusText);

std::optional<std::wstring> LookupMediaField(const MediaFieldValues& values, std::wstring_view name);

// 展開並修剪前後空白
std::wstring ExpandMediaTemplate(std::wstring_view tmpl, const MediaFieldValues& values);

} // namespace av
