#include "HostWindows.h"

#include <cwchar>

namespace av
{
namespace
{
constexpr const wchar_t* kWindowTitles[2]{
    L"TrafficMonitor",              // APP_NAME
    L"TrafficMonitorTaskbarWindow", // TASKBAR_WINDOW_NAME
};
constexpr ULONGLONG kSearchIntervalMs = 1000;

struct FindContext
{
    const wchar_t* title;
    DWORD pid;
    HWND found;
};

bool IsOwnWindowWithTitle(HWND h, const FindContext& ctx)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != ctx.pid)
        return false;
    wchar_t buf[128]{};
    GetWindowTextW(h, buf, static_cast<int>(std::size(buf)));
    return wcscmp(buf, ctx.title) == 0;
}

BOOL CALLBACK EnumChildProc(HWND h, LPARAM lp)
{
    auto* ctx = reinterpret_cast<FindContext*>(lp);
    if (IsOwnWindowWithTitle(h, *ctx))
    {
        ctx->found = h;
        return FALSE;
    }
    return TRUE;
}

BOOL CALLBACK EnumTopProc(HWND h, LPARAM lp)
{
    auto* ctx = reinterpret_cast<FindContext*>(lp);
    if (IsOwnWindowWithTitle(h, *ctx))
    {
        ctx->found = h;
        return FALSE;
    }
    wchar_t cls[64]{};
    GetClassNameW(h, cls, static_cast<int>(std::size(cls)));
    if (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)
    {
        EnumChildWindows(h, EnumChildProc, lp); // 會遞迴列舉所有子孫
        if (ctx->found != nullptr)
            return FALSE;
    }
    return TRUE;
}

bool IsValidOwnWindow(HWND h)
{
    if (h == nullptr || !IsWindow(h))
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

} // namespace

HWND FindOwnWindowByTitle(const wchar_t* title)
{
    FindContext ctx{ title, GetCurrentProcessId(), nullptr };
    EnumWindows(EnumTopProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

void HostWindows::SetHost(ITrafficMonitor* app, int hostApiVersion)
{
    m_app = app;
    m_hostApi = hostApiVersion;
    m_lastHostQueryTick = 0;
    RefreshFromHost();
}

void HostWindows::RefreshFromHost()
{
    if (m_app == nullptr || m_hostApi < 1)
        return;
    ULONGLONG now = GetTickCount64();
    if (m_lastHostQueryTick != 0 && now - m_lastHostQueryTick < kSearchIntervalMs)
        return;
    m_lastHostQueryTick = now;
    m_cache[0] = static_cast<HWND>(m_app->GetMainWindowHwnd());
    m_cache[1] = static_cast<HWND>(m_app->GetTaskbarWindowHwnd()); // 工作列未顯示時為 nullptr
}

HWND HostWindows::Get(HostWindow which)
{
    const int i = static_cast<int>(which);
    HWND h = m_cache[i].load();
    if (IsValidOwnWindow(h))
        return h;

    ULONGLONG now = GetTickCount64();
    ULONGLONG last = m_lastSearchTick[i].load();
    if (last != 0 && now - last < kSearchIntervalMs)
        return nullptr;
    if (!m_lastSearchTick[i].compare_exchange_strong(last, now))
        return nullptr; // 另一個執行緒正在搜尋

    h = FindOwnWindowByTitle(kWindowTitles[i]);
    m_cache[i] = h;
    return h;
}

} // namespace av
