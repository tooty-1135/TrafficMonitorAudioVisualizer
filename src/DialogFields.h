// 設定視窗中與 Win32 無關的欄位轉換（可單元測試）
#pragma once

#include "Config.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace av
{
// 「a|b|c」→ {"a","b","c"}（下拉選單項目的字串格式）
std::vector<std::wstring> SplitComboItems(std::wstring_view s);

// 數值編輯框的解析：去除前後空白；不是數字、有多餘字元或超出範圍時回傳 nullopt
std::optional<int> ParseIntField(std::wstring_view s, IntRange range);
std::optional<double> ParseDoubleField(std::wstring_view s, DoubleRange range);

// 顯示用：最多兩位小數，去掉多餘的 0（1.50 → "1.5"、2.00 → "2"、-70 → "-70"）
std::wstring FormatDoubleField(double v);

// 重繪幀率下拉選單：索引 ↔ FPS（15 / 30 / 60）
int FpsToIndex(int fps);
int IndexToFps(int index);

} // namespace av
