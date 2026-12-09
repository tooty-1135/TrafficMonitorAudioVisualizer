// TrafficMonitor Audio Visualizer — 宿主行為探測原型（規格第 11 節步驟 1）
//
// 目的：在真實的 TrafficMonitor 中記錄插件介面的實際呼叫行為，回答規格第 8 節的【需實測】項目。
// 記錄檔：<插件設定目錄>\AudioVisualizerProbe.log
//
// 提供 4 個項目：
//   AVProbe        一般項目，寬度可用插件命令切換（120 / 60 / 0），用來測 #1 #3 #4 #5 #7
//   AVProbeDouble  可切換「工作列雙行獨佔」（只有 API 8 的宿主會讀取），並測試 DrawItemEx
//   AVSliceTop     主視窗切片・上片
//   AVSliceBottom  主視窗切片・下片（兩片上下對齊時，會畫出一個跨兩片的圓與掃描線，用來測 #8 #9 #10）

#include <windows.h>
#include <objidl.h>
#include <algorithm>
namespace Gdiplus
{
using std::max;
using std::min;
} // gdiplus.h 需要 min/max，而專案定義了 NOMINMAX
#include <gdiplus.h>
#include <shellapi.h>
#include <share.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <format>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "PluginInterface.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace
{
// ---------------------------------------------------------------------------
// 共用工具
// ---------------------------------------------------------------------------
double NowMs()
{
    static const double freq = []
    {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart);
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / freq;
}

std::wstring RectStr(const RECT& r)
{
    return std::format(L"({},{} {}x{})", r.left, r.top, r.right - r.left, r.bottom - r.top);
}

std::wstring ColorStr(COLORREF c)
{
    return std::format(L"#{:02X}{:02X}{:02X}", GetRValue(c), GetGValue(c), GetBValue(c));
}

// ---------------------------------------------------------------------------
// 記錄器：設定目錄確定前先暫存在記憶體
// ---------------------------------------------------------------------------
class Logger
{
public:
    void Open(const std::wstring& path)
    {
        std::lock_guard lock(m_mutex);
        if (m_file != nullptr)
            return;
        m_file = _wfsopen(path.c_str(), L"w, ccs=UTF-8", _SH_DENYNO);
        if (m_file == nullptr)
            return;
        m_path = path;
        for (const auto& line : m_pending)
            fputws(line.c_str(), m_file);
        m_pending.clear();
        fflush(m_file);
    }

    std::wstring Path()
    {
        std::lock_guard lock(m_mutex);
        return m_path;
    }

    template <class... Args>
    void Log(std::wformat_string<Args...> fmt, Args&&... args)
    {
        std::wstring body = std::format(fmt, std::forward<Args>(args)...);
        std::wstring line = std::format(L"[{:10.1f}][T{:05}] {}\n", NowMs() - m_t0, GetCurrentThreadId(), body);
        std::lock_guard lock(m_mutex);
        if (m_file == nullptr)
        {
            if (m_pending.size() < 2000)
                m_pending.push_back(std::move(line));
            return;
        }
        fputws(line.c_str(), m_file);
        fflush(m_file);
    }

private:
    std::mutex m_mutex;
    FILE* m_file{};
    std::wstring m_path;
    std::vector<std::wstring> m_pending;
    double m_t0{ NowMs() };
};

Logger g_log;

// ---------------------------------------------------------------------------
// 視窗種類（依 EI_DRAW_TASKBAR_WND 判斷）
// ---------------------------------------------------------------------------
enum WndKind
{
    WND_MAIN = 0,
    WND_TASKBAR = 1,
    WND_UNKNOWN = 2,
    WND_COUNT = 3
};
const wchar_t* WndName(int w)
{
    switch (w)
    {
    case WND_MAIN: return L"Main";
    case WND_TASKBAR: return L"Taskbar";
    default: return L"Unknown";
    }
}

enum class Kind
{
    Probe = 0,
    ProbeDouble,
    SliceTop,
    SliceBottom,
    Count
};
constexpr int KIND_COUNT = static_cast<int>(Kind::Count);
const wchar_t* KindName(Kind k)
{
    switch (k)
    {
    case Kind::Probe: return L"Probe";
    case Kind::ProbeDouble: return L"ProbeDouble";
    case Kind::SliceTop: return L"SliceTop";
    case Kind::SliceBottom: return L"SliceBottom";
    default: return L"?";
    }
}

// ---------------------------------------------------------------------------
// 尋找宿主視窗：API ≥ 1 用 ITrafficMonitor，否則依視窗標題搜尋（TrafficMonitor 1.86 為 API 0）
// ---------------------------------------------------------------------------
struct FindCtx
{
    const wchar_t* title;
    DWORD pid;
    HWND found;
};

bool MatchOwnWindow(HWND h, const FindCtx& ctx)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != ctx.pid)
        return false;
    wchar_t buf[128]{};
    GetWindowTextW(h, buf, 128);
    return wcscmp(buf, ctx.title) == 0;
}

BOOL CALLBACK EnumChildFind(HWND h, LPARAM lp)
{
    auto* ctx = reinterpret_cast<FindCtx*>(lp);
    if (MatchOwnWindow(h, *ctx))
    {
        ctx->found = h;
        return FALSE;
    }
    return TRUE;
}

BOOL CALLBACK EnumTopFind(HWND h, LPARAM lp)
{
    auto* ctx = reinterpret_cast<FindCtx*>(lp);
    if (MatchOwnWindow(h, *ctx))
    {
        ctx->found = h;
        return FALSE;
    }
    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)
    {
        EnumChildWindows(h, EnumChildFind, lp); // 遞迴列舉所有子孫
        if (ctx->found != nullptr)
            return FALSE;
    }
    return TRUE;
}

HWND FindOwnWindowByTitle(const wchar_t* title)
{
    FindCtx ctx{ title, GetCurrentProcessId(), nullptr };
    EnumWindows(EnumTopFind, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

// ---------------------------------------------------------------------------
// 離屏繪圖表面（32-bit top-down DIB）
// ---------------------------------------------------------------------------
struct Surface
{
    HDC dc{};
    HBITMAP bmp{};
    HGDIOBJ old{};
    void* bits{};
    int w{}, h{};

    bool Ensure(int nw, int nh)
    {
        if (dc != nullptr && nw == w && nh == h)
            return true;
        Release();
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(nullptr);
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dc == nullptr || bmp == nullptr)
        {
            Release();
            return false;
        }
        old = SelectObject(dc, bmp);
        w = nw;
        h = nh;
        return true;
    }
    void Release()
    {
        if (dc != nullptr && old != nullptr)
            SelectObject(dc, old);
        if (bmp != nullptr)
            DeleteObject(bmp);
        if (dc != nullptr)
            DeleteDC(dc);
        *this = Surface{};
    }
};

// ---------------------------------------------------------------------------
// 插件本體
// ---------------------------------------------------------------------------
class ProbePlugin;
ProbePlugin& Plugin();

class ProbeItem final : public IPluginItem
{
public:
    explicit ProbeItem(Kind k) : m_kind(k) {}

    const wchar_t* GetItemName() const override
    {
        switch (m_kind)
        {
        case Kind::Probe: return L"AV Probe";
        case Kind::ProbeDouble: return L"AV Probe（雙行獨佔）";
        case Kind::SliceTop: return L"AV 切片・上片";
        default: return L"AV 切片・下片";
        }
    }
    const wchar_t* GetItemId() const override
    {
        switch (m_kind)
        {
        case Kind::Probe: return L"AVProbe";
        case Kind::ProbeDouble: return L"AVProbeDouble";
        case Kind::SliceTop: return L"AVSliceTop";
        default: return L"AVSliceBottom";
        }
    }
    const wchar_t* GetItemLableText() const override { return L""; }
    const wchar_t* GetItemValueText() const override { return L""; }
    const wchar_t* GetItemValueSampleText() const override { return L""; }
    bool IsCustomDraw() const override { return true; }
    int GetItemWidth() const override;
    void DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode) override;
    int OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag) override;
    bool DrawItemEx(IPluginDrawer* pDrawer, int x, int y, int w, int h, bool dark_mode) override;
    int IsDoubleLineExclusive() const override;

    Kind GetKind() const { return m_kind; }

private:
    Kind m_kind;
};

class ProbePlugin final : public ITMPlugin
{
public:
    ProbePlugin()
        : m_items{ ProbeItem(Kind::Probe), ProbeItem(Kind::ProbeDouble), ProbeItem(Kind::SliceTop), ProbeItem(Kind::SliceBottom) }
    {
        UpdateCommandNames();
    }

    // DLL_PROCESS_DETACH 時持有 loader lock：只設停止旗標，不 join、不釋放 GDI+
    ~ProbePlugin() { m_stop = true; }

    // ---- ITMPlugin ----
    IPluginItem* GetItem(int index) override
    {
        if (index >= 0 && index < KIND_COUNT)
            return &m_items[index];
        return nullptr;
    }

    void DataRequired() override;

    OptionReturn ShowOptionsDialog(void* hParent) override
    {
        g_log.Log(L"ShowOptionsDialog(hParent={})", hParent);
        std::wstring msg = std::format(
            L"Audio Visualizer 宿主行為探測原型\n\n記錄檔：\n{}\n\n"
            L"重繪幀率：{} FPS\nProbe 寬度：{}\nProbeDouble 雙行獨佔：{}\n\n"
            L"這些值可在項目上按右鍵，從插件命令切換。",
            g_log.Path(), m_fps.load(), kWidths[m_width_idx.load()], m_double_line.load() ? L"開" : L"關");
        MessageBoxW(static_cast<HWND>(hParent), msg.c_str(), L"AV Probe", MB_OK | MB_ICONINFORMATION);
        return OR_OPTION_UNCHANGED;
    }

    const wchar_t* GetInfo(PluginInfoIndex index) override
    {
        switch (index)
        {
        case TMI_NAME: return L"Audio Visualizer Probe";
        case TMI_DESCRIPTION: return L"宿主行為探測原型：記錄插件介面呼叫，供 Audio Visualizer 開發使用。";
        case TMI_AUTHOR: return L"TrafficMonitorAudioVisualizer";
        case TMI_COPYRIGHT: return L"";
        case TMI_VERSION: return L"0.1-probe";
        case TMI_URL: return L"";
        default: return L"";
        }
    }

    const wchar_t* GetTooltipInfo() override { return m_tooltip.c_str(); }

    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override;

    int GetCommandCount() override { return 4; }
    const wchar_t* GetCommandName(int i) override
    {
        if (i >= 0 && i < 4)
            return m_cmd_names[i].c_str();
        return nullptr;
    }
    void OnPluginCommand(int i, void* hWnd, void* para) override;
    int IsCommandChecked(int i) override { return (i == 2 && m_double_line) ? 1 : 0; }

    void OnInitialize(ITrafficMonitor* pApp) override;

    // ---- 給項目使用 ----
    int ItemWidth(Kind k) const
    {
        ++m_width_calls[static_cast<int>(k)];
        switch (k)
        {
        case Kind::Probe: return kWidths[m_width_idx.load()];
        case Kind::ProbeDouble: return 140;
        default: return 160;
        }
    }
    int DoubleLine(Kind k) const
    {
        ++m_dbl_calls;
        return (k == Kind::ProbeDouble && m_double_line) ? 1 : 0;
    }
    void Draw(Kind k, HDC hdc, int x, int y, int w, int h, bool dark);
    bool DrawEx(Kind k, IPluginDrawer* d, int x, int y, int w, int h, bool dark);
    int Mouse(Kind k, IPluginItem::MouseEventType type, int x, int y, void* hWnd, int flag);

private:
    static constexpr std::array<int, 3> kWidths{ 120, 60, 0 };
    static constexpr std::array<int, 4> kFpsSteps{ 0, 10, 30, 60 };

    struct SliceRec
    {
        RECT rc{};
        HDC hdc{};
        long long frame{ -100 };
        double t{};
    };

    struct WndState
    {
        // 「同一次重繪」偵測：同一項目被畫第二次 → 新的一幀
        unsigned drawn_mask{};
        long long frame{};
        double frame_t{};              // 這一幀開始的時間：同一幀的所有項目用同一個動畫時間
        std::wstring frame_order;
        SliceRec slices[2];
        bool paired{};
        std::wstring pair_reason;
        RECT rect_union{};             // 此視窗中本插件所有項目的聯集（用於 InvalidateRect）
        RECT item_rects[KIND_COUNT]{};
        std::wstring ei_value_color, ei_label_color;
        // 統計
        int draws_in_period[KIND_COUNT]{};
        std::wstring last_sig[KIND_COUNT];
        Surface surf[KIND_COUNT];
    };

    void UpdateCommandNames()
    {
        m_cmd_names[0] = std::format(L"AV Probe：切換重繪幀率（目前 {} FPS）", m_fps.load());
        m_cmd_names[1] = std::format(L"AV Probe：切換 Probe 寬度（目前 {}）", kWidths[m_width_idx.load()]);
        m_cmd_names[2] = L"AV Probe：ProbeDouble 雙行獨佔";
        m_cmd_names[3] = L"AV Probe：開啟記錄檔";
    }

    void ResolveHostWindows(bool log_compare);
    void RepaintLoop();
    void UpdatePairing(WndState& ws, int wnd);
    COLORREF PickTextColor(const WndState& ws, HDC hdc, bool dark) const;

    std::array<ProbeItem, KIND_COUNT> m_items;
    ITrafficMonitor* m_app{};
    int m_app_api{ -1 };
    std::atomic<bool> m_stop{ false };
    std::atomic<int> m_fps{ 0 };
    std::atomic<int> m_width_idx{ 0 };
    std::atomic<bool> m_double_line{ true };
    std::atomic<int> m_cur_wnd{ WND_UNKNOWN };
    mutable std::atomic<int> m_width_calls[KIND_COUNT]{};
    mutable std::atomic<int> m_dbl_calls{};
    std::atomic<int> m_invalidations{};
    std::atomic<int> m_drawex_calls{};
    std::array<std::wstring, 4> m_cmd_names;
    // DataRequired 在宿主的監控背景執行緒呼叫，而 GetTooltipInfo 在 UI 執行緒呼叫：字串保持不變，避免競爭
    const std::wstring m_tooltip{ L"AV Probe\n第二行" };

    // 宿主視窗（解析後存成原子值，重繪執行緒讀取）
    std::atomic<HWND> m_hwnd[2]{};

    std::mutex m_rect_mutex; // 保護 WndState 中會被其他執行緒讀取的欄位（rect_union、統計、配對狀態）
    WndState m_ws[WND_COUNT];

    int m_ei_log_count{};
    std::map<int, std::wstring> m_ei_last;
    int m_draw_log_count{};
    int m_frame_log_count[WND_COUNT]{};
    double m_last_data_required{};
    double m_period_start{};
    int m_data_required_calls{};
    double m_dr_interval_min{ 1e9 }, m_dr_interval_max{};
    bool m_gdiplus_ok{};
    ULONG_PTR m_gdiplus_token{};
};

ProbePlugin& Plugin()
{
    static ProbePlugin instance;
    return instance;
}

// ---- ProbeItem 轉發 ----
int ProbeItem::GetItemWidth() const { return Plugin().ItemWidth(m_kind); }
void ProbeItem::DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)
{
    Plugin().Draw(m_kind, static_cast<HDC>(hDC), x, y, w, h, dark_mode);
}
int ProbeItem::OnMouseEvent(MouseEventType type, int x, int y, void* hWnd, int flag)
{
    return Plugin().Mouse(m_kind, type, x, y, hWnd, flag);
}
bool ProbeItem::DrawItemEx(IPluginDrawer* pDrawer, int x, int y, int w, int h, bool dark_mode)
{
    return Plugin().DrawEx(m_kind, pDrawer, x, y, w, h, dark_mode);
}
int ProbeItem::IsDoubleLineExclusive() const { return Plugin().DoubleLine(m_kind); }

// ---------------------------------------------------------------------------
// 初始化
// ---------------------------------------------------------------------------
void ProbePlugin::OnInitialize(ITrafficMonitor* pApp)
{
    m_app = pApp;
    if (pApp == nullptr)
    {
        g_log.Log(L"OnInitialize(nullptr)");
        return;
    }
    m_app_api = pApp->GetAPIVersion();
    std::wstring cfg_dir = pApp->GetPluginConfigDir() ? pApp->GetPluginConfigDir() : L"";

    std::wstring log_dir = cfg_dir;
    if (log_dir.empty())
    {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        log_dir = tmp;
    }
    if (!log_dir.empty() && log_dir.back() != L'\\' && log_dir.back() != L'/')
        log_dir += L'\\';
    CreateDirectoryW(log_dir.c_str(), nullptr);
    g_log.Open(log_dir + L"AudioVisualizerProbe.log");

    wchar_t dll_path[MAX_PATH]{};
    GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), dll_path, MAX_PATH);

    g_log.Log(L"=== OnInitialize ===");
    g_log.Log(L"TrafficMonitor version={} ITrafficMonitor::GetAPIVersion()={} (plugin API={})",
              pApp->GetVersion() ? pApp->GetVersion() : L"(null)", m_app_api, GetAPIVersion());
    g_log.Log(L"GetPluginConfigDir()='{}'", cfg_dir);
    g_log.Log(L"DLL path='{}'", dll_path);
    g_log.Log(L"GetLanguageId()=0x{:04X}", pApp->GetLanguageId());
    g_log.Log(L"GetDPI(main)={} GetDPI(taskbar)={}", pApp->GetDPI(ITrafficMonitor::DPI_MAIN_WND),
              pApp->GetDPI(ITrafficMonitor::DPI_TASKBAR));
    g_log.Log(L"GetThemeColor()={}", ColorStr(pApp->GetThemeColor()));
    g_log.Log(L"UI thread id={}", GetCurrentThreadId());

    Gdiplus::GdiplusStartupInput gsi;
    m_gdiplus_ok = Gdiplus::GdiplusStartup(&m_gdiplus_token, &gsi, nullptr) == Gdiplus::Ok;
    g_log.Log(L"GdiplusStartup ok={}", m_gdiplus_ok);

    ResolveHostWindows(true);

    m_period_start = NowMs();
    std::thread([this] { RepaintLoop(); }).detach();
}

// 由 OnInitialize（UI 執行緒）與 DataRequired（監控執行緒）呼叫；只用 Win32 列舉與原子值
void ProbePlugin::ResolveHostWindows(bool log_compare)
{
    HWND api_main{}, api_taskbar{};
    if (m_app != nullptr && m_app_api >= 1) // GetMainWindowHwnd/GetTaskbarWindowHwnd 是 ITrafficMonitor API 1 才有的
    {
        api_main = static_cast<HWND>(m_app->GetMainWindowHwnd());
        api_taskbar = static_cast<HWND>(m_app->GetTaskbarWindowHwnd());
    }
    HWND cur_main = m_hwnd[WND_MAIN].load();
    HWND cur_taskbar = m_hwnd[WND_TASKBAR].load();
    bool need_search = log_compare || api_main == nullptr || cur_main == nullptr || !IsWindow(cur_main) ||
                       cur_taskbar == nullptr || !IsWindow(cur_taskbar);
    HWND found_main{}, found_taskbar{};
    if (need_search)
    {
        found_main = FindOwnWindowByTitle(L"TrafficMonitor");
        found_taskbar = FindOwnWindowByTitle(L"TrafficMonitorTaskbarWindow");
    }
    HWND new_main = api_main ? api_main : (need_search ? found_main : cur_main);
    HWND new_taskbar = (m_app_api >= 1) ? api_taskbar : (need_search ? found_taskbar : cur_taskbar);

    if (log_compare || new_main != cur_main || new_taskbar != cur_taskbar)
    {
        HWND parent = new_taskbar ? GetParent(new_taskbar) : nullptr;
        wchar_t parent_cls[64]{};
        if (parent)
            GetClassNameW(parent, parent_cls, 64);
        g_log.Log(L"Host windows: api(main={}, taskbar={}) title-search(main={}, taskbar={}) -> use main={} taskbar={} "
                  L"taskbar.parent={} '{}' taskbar.exstyle=0x{:08X}",
                  static_cast<void*>(api_main), static_cast<void*>(api_taskbar), static_cast<void*>(found_main),
                  static_cast<void*>(found_taskbar), static_cast<void*>(new_main), static_cast<void*>(new_taskbar),
                  static_cast<void*>(parent), parent_cls,
                  new_taskbar ? static_cast<unsigned>(GetWindowLongPtrW(new_taskbar, GWL_EXSTYLE)) : 0u);
        if (new_main)
        {
            RECT wr{}, cr{};
            GetWindowRect(new_main, &wr);
            GetClientRect(new_main, &cr);
            g_log.Log(L"  main: window={} client={} exstyle=0x{:08X}", RectStr(wr), RectStr(cr),
                      static_cast<unsigned>(GetWindowLongPtrW(new_main, GWL_EXSTYLE)));
        }
        if (new_taskbar)
        {
            RECT wr{}, cr{};
            GetWindowRect(new_taskbar, &wr);
            GetClientRect(new_taskbar, &cr);
            g_log.Log(L"  taskbar: window={} client={}", RectStr(wr), RectStr(cr));
        }
    }
    m_hwnd[WND_MAIN] = new_main;
    m_hwnd[WND_TASKBAR] = new_taskbar;
}

// ---------------------------------------------------------------------------
// 每次 DataRequired（V1.86：宿主的監控背景執行緒，不是 UI 執行緒）
// ---------------------------------------------------------------------------
void ProbePlugin::DataRequired()
{
    double now = NowMs();
    if (m_last_data_required > 0)
    {
        double d = now - m_last_data_required;
        m_dr_interval_min = (std::min)(m_dr_interval_min, d);
        m_dr_interval_max = (std::max)(m_dr_interval_max, d);
    }
    m_last_data_required = now;
    ++m_data_required_calls;

    if (now - m_period_start < 5000.0)
        return;

    // 每 5 秒輸出一次摘要
    double secs = (now - m_period_start) / 1000.0;
    ResolveHostWindows(false);
    g_log.Log(L"--- summary {:.1f}s: DataRequired calls={} interval[min={:.0f} max={:.0f}]ms, invalidations={} ({:.1f}/s), "
              L"IsDoubleLineExclusive calls={}, DrawItemEx calls={}, fps setting={}",
              secs, m_data_required_calls, m_dr_interval_min, m_dr_interval_max, m_invalidations.load(),
              m_invalidations.load() / secs, m_dbl_calls.load(), m_drawex_calls.load(), m_fps.load());
    g_log.Log(L"    GetItemWidth calls: Probe={} ProbeDouble={} SliceTop={} SliceBottom={}", m_width_calls[0].load(),
              m_width_calls[1].load(), m_width_calls[2].load(), m_width_calls[3].load());
    if (m_app != nullptr)
        g_log.Log(L"    GetDPI(main)={} GetDPI(taskbar)={}", m_app->GetDPI(ITrafficMonitor::DPI_MAIN_WND),
                  m_app->GetDPI(ITrafficMonitor::DPI_TASKBAR));
    std::lock_guard lock(m_rect_mutex);
    for (int w = 0; w < WND_COUNT; ++w)
    {
        auto& ws = m_ws[w];
        int total = 0;
        for (int k = 0; k < KIND_COUNT; ++k)
            total += ws.draws_in_period[k];
        if (total == 0)
            continue;
        g_log.Log(L"    {}: draws/s Probe={:.1f} ProbeDouble={:.1f} SliceTop={:.1f} SliceBottom={:.1f}; frames={} paired={} {}",
                  WndName(w), ws.draws_in_period[0] / secs, ws.draws_in_period[1] / secs, ws.draws_in_period[2] / secs,
                  ws.draws_in_period[3] / secs, ws.frame, ws.paired, ws.pair_reason);
        for (auto& c : ws.draws_in_period)
            c = 0;
    }
    m_period_start = now;
    m_data_required_calls = 0;
    m_dr_interval_min = 1e9;
    m_dr_interval_max = 0;
    m_invalidations = 0;
    m_dbl_calls = 0;
    m_drawex_calls = 0;
    for (auto& c : m_width_calls)
        c = 0;
}

// ---------------------------------------------------------------------------
// OnExtenedInfo
// ---------------------------------------------------------------------------
void ProbePlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    std::wstring value = data ? data : L"(null)";
    if (index == EI_DRAW_TASKBAR_WND)
        m_cur_wnd = (value == L"1") ? WND_TASKBAR : WND_MAIN;

    int wnd = m_cur_wnd.load();
    if (index == EI_VALUE_TEXT_COLOR)
        m_ws[wnd].ei_value_color = value;
    else if (index == EI_LABEL_TEXT_COLOR)
        m_ws[wnd].ei_label_color = value;

    // 記錄前 150 筆；之後只記錄值有變化的（以 index + 目前視窗為鍵）
    int key = static_cast<int>(index) * 4 + wnd;
    auto it = m_ei_last.find(key);
    bool changed = (it == m_ei_last.end() || it->second != value);
    if (m_ei_log_count < 150 || changed)
    {
        ++m_ei_log_count;
        g_log.Log(L"OnExtenedInfo(index={}, data='{}') curWnd={}{}", static_cast<int>(index), value, WndName(wnd),
                  changed ? L"" : L" (same)");
    }
    m_ei_last[key] = value;
    if (index == EI_CONFIG_DIR && !value.empty())
    {
        std::wstring dir = value;
        if (dir.back() != L'\\' && dir.back() != L'/')
            dir += L'\\';
        g_log.Open(dir + L"AudioVisualizerProbe.log"); // 若 OnInitialize 尚未開檔
    }
}

// ---------------------------------------------------------------------------
// 插件命令與滑鼠
// ---------------------------------------------------------------------------
void ProbePlugin::OnPluginCommand(int i, void* hWnd, void* para)
{
    g_log.Log(L"OnPluginCommand(index={}, hWnd={}, para={})", i, hWnd, para);
    switch (i)
    {
    case 0:
    {
        int cur = m_fps.load();
        size_t idx = 0;
        for (size_t n = 0; n < kFpsSteps.size(); ++n)
            if (kFpsSteps[n] == cur)
                idx = n;
        m_fps = kFpsSteps[(idx + 1) % kFpsSteps.size()];
        g_log.Log(L"  fps -> {}", m_fps.load());
        break;
    }
    case 1:
        m_width_idx = (m_width_idx.load() + 1) % static_cast<int>(kWidths.size());
        g_log.Log(L"  Probe width -> {}", kWidths[m_width_idx.load()]);
        break;
    case 2:
        m_double_line = !m_double_line.load();
        g_log.Log(L"  ProbeDouble IsDoubleLineExclusive -> {}", m_double_line.load() ? 1 : 0);
        break;
    case 3:
    {
        std::wstring path = g_log.Path();
        if (!path.empty())
            ShellExecuteW(static_cast<HWND>(hWnd), L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    default: break;
    }
    UpdateCommandNames();
}

int ProbePlugin::Mouse(Kind k, IPluginItem::MouseEventType type, int x, int y, void* hWnd, int flag)
{
    static const wchar_t* names[] = { L"LCLICKED", L"RCLICKED", L"DBCLICKED", L"WHEEL_UP", L"WHEEL_DOWN" };
    const wchar_t* n = (type >= 0 && type < 5) ? names[type] : L"?";
    g_log.Log(L"OnMouseEvent(item={}, type={}, x={}, y={}, hWnd={}, flag={})", KindName(k), n, x, y, hWnd, flag);
    // 雙擊回傳 1：驗證可以攔截宿主的雙擊動作；其他事件交還宿主
    return type == IPluginItem::MT_DBCLICKED ? 1 : 0;
}

// ---------------------------------------------------------------------------
// 重繪執行緒
// ---------------------------------------------------------------------------
void ProbePlugin::RepaintLoop()
{
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    bool high_res = timer != nullptr;
    if (timer == nullptr)
        timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    g_log.Log(L"RepaintLoop started, high-resolution timer={}", high_res);

    while (!m_stop)
    {
        int fps = m_fps.load();
        if (fps <= 0 || timer == nullptr)
        {
            Sleep(200);
            continue;
        }
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(10'000'000 / fps);
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(timer, 1000);
        if (m_stop)
            break;
        for (int w : { WND_MAIN, WND_TASKBAR })
        {
            HWND hwnd = m_hwnd[w].load();
            RECT rc{};
            {
                std::lock_guard lock(m_rect_mutex);
                rc = m_ws[w].rect_union;
            }
            if (hwnd != nullptr && !IsRectEmpty(&rc))
            {
                InvalidateRect(hwnd, &rc, FALSE);
                ++m_invalidations;
            }
        }
    }
    // 行程結束時由系統回收；不關閉 timer 以避免在 loader lock 下做任何事
}

// ---------------------------------------------------------------------------
// 切片配對
// ---------------------------------------------------------------------------
void ProbePlugin::UpdatePairing(WndState& ws, int wnd)
{
    const SliceRec& top = ws.slices[0];
    const SliceRec& bot = ws.slices[1];
    std::wstring reason;
    bool paired = false;
    if (top.frame < 0 || bot.frame < 0)
        reason = L"缺少其中一片";
    else if (std::llabs(top.frame - bot.frame) > 1)
        reason = std::format(L"不在同一次重繪（frame {} vs {}）", top.frame, bot.frame);
    // 不比對 hDC：工作列每次重繪都會建立新的記憶體 DC，先畫的那一片只能看到另一片「上一幀」的記錄
    else
    {
        int tw = top.rc.right - top.rc.left, bw = bot.rc.right - bot.rc.left;
        int th = top.rc.bottom - top.rc.top;
        int gap = bot.rc.top - top.rc.bottom;
        if (std::abs(top.rc.left - bot.rc.left) > 1)
            reason = std::format(L"x 不同（{} vs {}）", top.rc.left, bot.rc.left);
        else if (std::abs(tw - bw) > 1)
            reason = std::format(L"寬度不同（{} vs {}）", tw, bw);
        else if (gap < 0)
            reason = std::format(L"下片不在上片下方（gap={}）", gap);
        else if (gap > th)
            reason = std::format(L"間隙過大（gap={} > h={}）", gap, th);
        else
        {
            paired = true;
            reason = std::format(L"gap={}", gap);
        }
    }
    if (paired != ws.paired || reason != ws.pair_reason)
        g_log.Log(L"[{}] slice pairing -> {} ({}) top={} bottom={}", WndName(wnd), paired ? L"PAIRED" : L"unpaired", reason,
                  RectStr(top.rc), RectStr(bot.rc));
    ws.paired = paired;
    ws.pair_reason = reason;
}

COLORREF ProbePlugin::PickTextColor(const WndState& ws, HDC hdc, bool dark) const
{
    if (!ws.ei_value_color.empty())
        return static_cast<COLORREF>(wcstoul(ws.ei_value_color.c_str(), nullptr, 10));
    COLORREF c = GetTextColor(hdc);
    if (c != CLR_INVALID)
        return c;
    return dark ? RGB(255, 255, 255) : RGB(0, 0, 0);
}

Gdiplus::Color ToColor(COLORREF c, BYTE a = 255)
{
    return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

// ---------------------------------------------------------------------------
// DrawItem：記錄 + 以「複製宿主背景 → PARGB 合成 → 寫回」方式繪製測試圖樣
// ---------------------------------------------------------------------------
void ProbePlugin::Draw(Kind k, HDC hdc, int x, int y, int w, int h, bool dark)
{
    const int wnd = m_cur_wnd.load();
    const int ki = static_cast<int>(k);
    WndState& ws = m_ws[wnd];
    const double now = NowMs();

    // ---- 幀偵測 ----
    unsigned bit = 1u << ki;
    if (ws.drawn_mask & bit)
    {
        if (m_frame_log_count[wnd] < 30)
        {
            ++m_frame_log_count[wnd];
            g_log.Log(L"[{}] frame {} draw order: {}", WndName(wnd), ws.frame, ws.frame_order);
        }
        ++ws.frame;
        ws.drawn_mask = 0;
        ws.frame_order.clear();
        ws.frame_t = now;
    }
    if (ws.frame_t == 0)
        ws.frame_t = now;
    ws.drawn_mask |= bit;
    ws.frame_order += std::format(L"{}{} ", KindName(k), RectStr(RECT{ x, y, x + w, y + h }));

    RECT rc{ x, y, x + w, y + h };
    {
        std::lock_guard lock(m_rect_mutex);
        ++ws.draws_in_period[ki];
        ws.item_rects[ki] = rc;
        RECT u{};
        for (const auto& r : ws.item_rects)
            if (!IsRectEmpty(&r))
                UnionRect(&u, &u, &r);
        ws.rect_union = u;
    }

    if (k == Kind::SliceTop || k == Kind::SliceBottom)
    {
        auto& s = ws.slices[k == Kind::SliceTop ? 0 : 1];
        s.rc = rc;
        s.hdc = hdc;
        s.frame = ws.frame;
        s.t = now;
        std::lock_guard lock(m_rect_mutex);
        UpdatePairing(ws, wnd);
    }

    // ---- 目標 DC 資訊 ----
    DWORD obj_type = GetObjectType(hdc);
    BITMAP bm{};
    HGDIOBJ cur_bmp = GetCurrentObject(hdc, OBJ_BITMAP);
    if (cur_bmp)
        GetObjectW(cur_bmp, sizeof(bm), &bm);
    LOGFONTW lf{};
    HFONT hfont = static_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
    if (hfont)
        GetObjectW(hfont, sizeof(lf), &lf);
    RECT clip{};
    int clip_type = GetClipBox(hdc, &clip);
    POINT vorg{}, worg{};
    GetViewportOrgEx(hdc, &vorg);
    GetWindowOrgEx(hdc, &worg);
    COLORREF dc_text = GetTextColor(hdc);
    int dc_bkmode = GetBkMode(hdc);

    if (w <= 0 || h <= 0)
    {
        if (m_draw_log_count++ < 300)
            g_log.Log(L"DrawItem({}, wnd={}) empty rect x={} y={} w={} h={}", KindName(k), WndName(wnd), x, y, w, h);
        return;
    }

    Surface& surf = ws.surf[ki];
    if (!surf.Ensure(w, h))
        return;

    // 1) 複製宿主已畫好的背景
    BOOL blt_in = BitBlt(surf.dc, 0, 0, w, h, hdc, x, y, SRCCOPY);
    GdiFlush();

    // alpha 統計：判斷宿主緩衝區的 alpha 意義（GDI=0、D2D 互通層=1、PNG 皮膚=實際 alpha）
    int a0 = 0, a1 = 0, a255 = 0, aother = 0;
    const auto* px = static_cast<const uint32_t*>(surf.bits);
    for (int i = 0; i < w * h; ++i)
    {
        unsigned a = px[i] >> 24;
        if (a == 0)
            ++a0;
        else if (a == 1)
            ++a1;
        else if (a == 255)
            ++a255;
        else
            ++aother;
    }
    uint32_t sample = px[(h / 2) * w + w / 2];

    std::wstring sig = std::format(
        L"x={} y={} w={} h={} dark={} hdcType={} bmp={}x{}@{}bpp dib={} font='{}' h={} dcText={} bk={} "
        L"EIvalue='{}' EIlabel='{}' clip={}:{} vorg=({},{}) worg=({},{}) alpha[0:{} 1:{} 255:{} other:{}]",
        x, y, w, h, dark, obj_type, bm.bmWidth, bm.bmHeight, bm.bmBitsPixel, bm.bmBits != nullptr, lf.lfFaceName,
        lf.lfHeight, ColorStr(dc_text), dc_bkmode, ws.ei_value_color, ws.ei_label_color, clip_type, RectStr(clip), vorg.x,
        vorg.y, worg.x, worg.y, a0 > 0, a1 > 0, a255 > 0, aother > 0);
    if (m_draw_log_count < 300 || sig != ws.last_sig[ki])
    {
        ++m_draw_log_count;
        g_log.Log(L"DrawItem({}, wnd={}, hdc={}) {} bitblt_in={} centerPixel=0x{:08X} alphaCounts[{},{},{},{}]", KindName(k),
                  WndName(wnd), static_cast<void*>(hdc), sig, blt_in, sample, a0, a1, a255, aother);
        ws.last_sig[ki] = sig;
    }

    // 2) GDI+ 以 PARGB 直接畫在 DIB 上（保留正確 alpha）
    if (m_gdiplus_ok)
    {
        Gdiplus::Bitmap canvas(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(surf.bits));
        Gdiplus::Graphics g(&canvas);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

        COLORREF text_color = PickTextColor(ws, hdc, dark);
        Gdiplus::Color tc = ToColor(text_color);
        const float t = static_cast<float>(ws.frame_t / 1000.0);

        if (k == Kind::Probe || k == Kind::ProbeDouble)
        {
            // 外框：顯示實際繪圖矩形
            Gdiplus::Pen outline(ToColor(text_color, 160), 1.0f);
            g.DrawRectangle(&outline, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);
            // 半透明方塊：檢查 alpha 混合
            Gdiplus::SolidBrush semi(Gdiplus::Color(96, 63, 169, 245));
            g.FillRectangle(&semi, 2, 2, (std::min)(18, w - 4), h - 4);
            // 移動的漸層長條：目視幀率
            float bar_w = 6.0f;
            float bx = std::fmod(t * 60.0f, static_cast<float>((std::max)(w, 1)));
            Gdiplus::LinearGradientBrush grad(Gdiplus::PointF(0, static_cast<float>(h)), Gdiplus::PointF(0, 0),
                                              Gdiplus::Color(255, 63, 169, 245), Gdiplus::Color(255, 180, 76, 255));
            g.FillRectangle(&grad, bx, 2.0f, bar_w, static_cast<float>(h) - 4.0f);
            // 文字
            std::wstring text = std::format(L"{} {}x{}", wnd == WND_TASKBAR ? L"T" : (wnd == WND_MAIN ? L"M" : L"?"), w, h);
            if (k == Kind::ProbeDouble)
                text += L" DL";
            Gdiplus::Font font(hdc, hfont);
            Gdiplus::SolidBrush tb(tc);
            Gdiplus::StringFormat sf;
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            Gdiplus::RectF tr(22.0f, 0.0f, static_cast<float>(w) - 24.0f, static_cast<float>(h));
            if (font.GetLastStatus() == Gdiplus::Ok)
                g.DrawString(text.c_str(), -1, &font, tr, &sf, &tb);
        }
        else
        {
            // 切片：在「整張畫布」座標中畫一個圓 + 垂直掃動的水平線，畫布 = 上片頂端到下片底端
            const bool is_top = (k == Kind::SliceTop);
            RECT canvas_rc = rc;
            if (ws.paired)
            {
                canvas_rc.left = ws.slices[0].rc.left;
                canvas_rc.top = ws.slices[0].rc.top;
                canvas_rc.right = ws.slices[0].rc.right;
                canvas_rc.bottom = ws.slices[1].rc.bottom;
            }
            float ox = static_cast<float>(canvas_rc.left - rc.left);
            float oy = static_cast<float>(canvas_rc.top - rc.top);
            float cw = static_cast<float>(canvas_rc.right - canvas_rc.left);
            float ch = static_cast<float>(canvas_rc.bottom - canvas_rc.top);

            float d = (std::min)(cw, ch) - 2.0f;
            Gdiplus::LinearGradientBrush grad(Gdiplus::PointF(0, oy + ch), Gdiplus::PointF(0, oy),
                                              Gdiplus::Color(255, 63, 169, 245), Gdiplus::Color(255, 180, 76, 255));
            g.FillEllipse(&grad, ox + 1.0f, oy + 1.0f, d, d);

            float sweep_y = oy + std::fmod(t * 20.0f, ch);
            Gdiplus::Pen sweep(Gdiplus::Color(255, 255, 80, 80), 2.0f);
            g.DrawLine(&sweep, ox, sweep_y, ox + cw, sweep_y);

            std::wstring text = std::format(L"{} {}", is_top ? L"TOP" : L"BOT", ws.paired ? L"paired" : L"single");
            Gdiplus::Font font(hdc, hfont);
            Gdiplus::SolidBrush tb(tc);
            Gdiplus::StringFormat sf;
            sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            Gdiplus::RectF tr(ox + d + 4.0f, 0.0f, static_cast<float>(w) - (ox + d + 4.0f), static_cast<float>(h));
            if (font.GetLastStatus() == Gdiplus::Ok && tr.Width > 0)
                g.DrawString(text.c_str(), -1, &font, tr, &sf, &tb);
        }
        g.Flush(Gdiplus::FlushIntentionSync);
    }

    // 3) 一次寫回
    BitBlt(hdc, x, y, w, h, surf.dc, 0, 0, SRCCOPY);
}

// DrawItemEx（只有 API 8 宿主會呼叫；master 會在 DrawItem 之後「再」呼叫一次，不看回傳值）
bool ProbePlugin::DrawEx(Kind k, IPluginDrawer* d, int x, int y, int w, int h, bool dark)
{
    int n = ++m_drawex_calls;
    if (n <= 20)
        g_log.Log(L"DrawItemEx({}, wnd={}, drawer={} api={}) x={} y={} w={} h={} dark={}", KindName(k),
                  WndName(m_cur_wnd.load()), static_cast<void*>(d), d ? d->GetAPIVersion() : -1, x, y, w, h, dark);
    if (d != nullptr && k == Kind::ProbeDouble && h > 4)
        d->FillRect(x, y + h - 3, w, 3, RGB(0, 200, 0), 128); // 底部綠色半透明條 = DrawItemEx 有效
    return true;
}

} // namespace

extern "C" ITMPlugin* TMPluginGetInstance() // 由 Probe.def 匯出
{
    return &Plugin();
}

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID)
{
    return TRUE; // 不在 DllMain 做任何初始化
}
