// 來源 App 名稱解析（規格 A.3）：AUMID → 可讀名稱
//
// 依序嘗試：
//   1. 對照表（不分大小寫的子字串比對）：先比對使用者的 [AppNames]，再比對內建表
//   2. UWP／封裝應用：AppInfo::GetFromAppUserModelId 的顯示名稱；查不到時改用「開始」功能表登記的名稱
//      （shell:AppsFolder\<AUMID>）。由媒體執行緒查詢並快取，見 MediaSession
//   3. Win32 執行檔名：AUMID 以 .exe 結尾時去掉副檔名並將首字母大寫
//   4. 原始 AUMID
// 這裡只有不需要 WinRT 的部分（純函式），在 UI 執行緒呼叫，設定變更後立即生效。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace av
{
using AppNameTable = std::vector<std::pair<std::wstring, std::wstring>>; // AUMID 子字串 → 顯示名稱

// 不分大小寫的子字串比對（只對 ASCII 與一般拉丁字母做大小寫折疊）
bool ContainsNoCase(std::wstring_view haystack, std::wstring_view needle);

// 第 1 步的內建表；chinese：介面語言為繁體中文時使用中文名稱（只有少數 App 有）
std::optional<std::wstring> LookupBuiltinAppName(std::wstring_view aumid, bool chinese);

// 第 3 步：「C:\...\foobar2000.exe」或「spotify.exe」→「Foobar2000」「Spotify」；不是 .exe 時回傳空字串
std::wstring ExeDisplayName(std::wstring_view aumid);

// 完整解析。packagedName：第 2 步的結果（可為空）
std::wstring ResolveAppName(std::wstring_view aumid, std::wstring_view packagedName, const AppNameTable& userTable,
                            bool chinese);

} // namespace av
