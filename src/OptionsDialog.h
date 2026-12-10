// 設定視窗（規格第 5 節）：Win32 原生對話框，以 Tab 控制項分頁
#pragma once

#include "Common.h"
#include "Config.h"
#include "DialogFields.h"
#include "MediaTypes.h"
#include "Strings.h"
#include "TemplateEngine.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace av
{
// 對話框需要的插件功能。全部在 UI 執行緒呼叫。
struct OptionsDialogHost
{
    std::function<std::shared_ptr<const Config>()> currentConfig;
    // 以原子方式替換目前設定、寫入設定檔並重繪；回傳是否成功寫入設定檔
    std::function<bool(Config)> apply;
    // 依設定決定介面語言（「自動」時跟隨宿主）
    std::function<UiLanguage(const Config&)> resolveLanguage;
    // 目前媒體的欄位值（模板預覽）；沒有媒體工作階段時為 nullopt
    std::function<std::optional<MediaFieldValues>(const Config&, UiLanguage)> mediaFields;
    // 目前媒體的封面（版面預覽）；沒有封面時為 nullptr
    std::function<std::shared_ptr<const CoverImage>()> mediaCover;
    // 「一般」分頁的資訊文字（版本、設定檔、診斷）
    std::function<std::wstring(UiLanguage)> infoText;
    // 「版面」分頁的切片配對狀態
    std::function<std::wstring(UiLanguage)> sliceStatus;
    std::wstring configPath;
    // ITrafficMonitor::GetAPIVersion()：≥ 1 才能使用工作列雙行獨佔
    int hostApi{};
};

// 顯示模態設定視窗（三個入口共用）。回傳使用者是否按過「確定」或「套用」。
// 對話框已經開啟時不會再開一個，而是把它帶到前景並回傳 false。
bool RunOptionsDialog(HWND parent, const OptionsDialogHost& host);

// 設定視窗目前是否開啟
bool IsOptionsDialogOpen();

} // namespace av
