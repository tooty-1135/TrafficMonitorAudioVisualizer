// 介面語言與字串表（AudioVisualizer.rc）
#pragma once

#include "Common.h"
#include "Config.h"

#include <string>

namespace av
{
enum class UiLanguage : int
{
    ZhTW = 0,
    English = 1,
};

// 自動：宿主介面語言為中文時使用繁體中文，其他使用英文
UiLanguage ResolveUiLanguage(LanguageSetting setting, unsigned short hostLanguageId);

// 第一次使用時載入兩種語言的所有字串，之後不再改變：回傳的參照在行程結束前都有效，
// 因此可以把 c_str() 直接交給宿主（GetItemName、GetInfo、GetCommandName）。
const std::wstring& Str(unsigned id, UiLanguage lang);

} // namespace av
