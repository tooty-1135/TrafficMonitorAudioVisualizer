// 宿主視窗控制代碼（規格 2.5）
#pragma once

#include "Common.h"

#include <atomic>

#include "PluginInterface.h"

namespace av
{
enum class HostWindow : int
{
    Main = 0,
    Taskbar = 1,
};

// 依標題搜尋本行程的視窗：頂層視窗，以及 Shell_TrayWnd / Shell_SecondaryTrayWnd 的子孫
// （Win11 上工作列視窗是主視窗擁有的頂層視窗；舊版可能是 Shell_TrayWnd 的子視窗，HB §0）
HWND FindOwnWindowByTitle(const wchar_t* title);

class HostWindows
{
public:
    // UI 執行緒（OnInitialize）
    void SetHost(ITrafficMonitor* app, int hostApiVersion);

    // UI 執行緒：宿主介面版本 ≥ 1 時向宿主查詢（最多每秒一次）。
    // 1.86（介面版本 0）的 vtable 沒有 GetMainWindowHwnd / GetTaskbarWindowHwnd，呼叫會當機。
    void RefreshFromHost();

    // 任何執行緒：快取的控制代碼，以 IsWindow 驗證；失效時依標題重新搜尋（最多每秒一次）
    HWND Get(HostWindow which);

private:
    ITrafficMonitor* m_app{};
    int m_hostApi{ -1 };
    std::atomic<HWND> m_cache[2]{};
    std::atomic<ULONGLONG> m_lastSearchTick[2]{};
    ULONGLONG m_lastHostQueryTick{};
};

} // namespace av
