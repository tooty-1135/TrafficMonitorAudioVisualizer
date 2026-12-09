// 共用標頭：Windows / GDI+ 引入順序、RAII 包裝、小工具
#pragma once

#include <windows.h>
#include <objidl.h>

#include <algorithm>
namespace Gdiplus
{
using std::max;
using std::min;
} // gdiplus.h 需要 min/max，而專案定義了 NOMINMAX
#include <gdiplus.h>

#include <format>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace av
{
// 本模組（插件 DLL；在單元測試中是測試執行檔）的 HINSTANCE
inline HMODULE ThisModule()
{
    return reinterpret_cast<HMODULE>(&__ImageBase);
}

// 單調時間（毫秒），以 QueryPerformanceCounter 為準
double NowMs();

// 除錯輸出（以 DebugView 等工具檢視）
template <class... Args>
void DebugLog(std::wformat_string<Args...> fmt, Args&&... args) noexcept
{
    try
    {
        std::wstring line = L"[AudioVisualizer] " + std::format(fmt, std::forward<Args>(args)...) + L"\n";
        OutputDebugStringW(line.c_str());
    }
    catch (...)
    {
    }
}

// 宿主呼叫的進入點不可讓例外流回宿主：包住函式本體，失敗時回傳 fallback
template <class R, class F>
R Guarded(R fallback, F&& f) noexcept
{
    try
    {
        return std::forward<F>(f)();
    }
    catch (...)
    {
        return fallback;
    }
}

template <class F>
void GuardedVoid(F&& f) noexcept
{
    try
    {
        std::forward<F>(f)();
    }
    catch (...)
    {
    }
}

// ---------------------------------------------------------------------------
// RAII
// ---------------------------------------------------------------------------
struct DeleteGdiObject
{
    void operator()(void* h) const noexcept
    {
        if (h != nullptr)
            ::DeleteObject(static_cast<HGDIOBJ>(h));
    }
};
struct DeleteDcFn
{
    void operator()(HDC h) const noexcept
    {
        if (h != nullptr)
            ::DeleteDC(h);
    }
};
struct CloseHandleFn
{
    void operator()(HANDLE h) const noexcept
    {
        if (h != nullptr && h != INVALID_HANDLE_VALUE)
            ::CloseHandle(h);
    }
};

using UniqueBitmap = std::unique_ptr<std::remove_pointer_t<HBITMAP>, DeleteGdiObject>;
using UniqueDc = std::unique_ptr<std::remove_pointer_t<HDC>, DeleteDcFn>;
using UniqueHandle = std::unique_ptr<void, CloseHandleFn>;

inline UniqueHandle MakeUniqueHandle(HANDLE h)
{
    return UniqueHandle(h == INVALID_HANDLE_VALUE ? nullptr : h);
}

// 96 DPI 基準的邏輯長度 → 實際像素
inline int ScalePx(double logical, int dpi)
{
    return static_cast<int>(logical * dpi / 96.0 + (logical >= 0 ? 0.5 : -0.5));
}

} // namespace av
