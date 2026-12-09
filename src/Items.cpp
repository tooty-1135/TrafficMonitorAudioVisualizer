#include "Items.h"

#include "Plugin.h"
#include "Renderer.h"
#include "Strings.h"
#include "resource.h"

namespace av
{
const wchar_t* VisualizerItem::GetItemName() const
{
    return Guarded<const wchar_t*>(L"", [&]
    {
        const auto lang = AudioVisualizerPlugin::Instance().Language();
        return Str(IDS_ITEM_FIRST + Index(m_kind), lang).c_str();
    });
}

int VisualizerItem::TaskbarHeightPx(int taskbarDpi) const
{
    int h = m_lastTaskbarHeightPx.load();
    int drawn_dpi = m_lastTaskbarDpi.load();
    if (h <= 0 || drawn_dpi <= 0)
        return ScalePx(kEstimatedItemHeight96, taskbarDpi);
    return drawn_dpi == taskbarDpi ? h : MulDiv(h, taskbarDpi, drawn_dpi);
}

// 96 DPI 基準的邏輯寬度。宿主只在 GetItemWidthEx 回傳 0 時使用，並以「主視窗」的 DPI 縮放。
int VisualizerItem::GetItemWidth() const
{
    return Guarded(0, [&]
    {
        auto& plugin = AudioVisualizerPlugin::Instance();
        const auto cfg = plugin.Configs().Get();
        const int dpi = plugin.QueryDpi(ITrafficMonitor::DPI_TASKBAR);
        const int h96 = MulDiv(TaskbarHeightPx(dpi), 96, dpi);
        return ComputeItemWidthPx(m_kind, *cfg, h96, 96, plugin.SpectrumIdle(), m_lastTaskbarDoubleLine.load());
    });
}

// 實際像素寬度，以工作列 DPI 計算。工作列每秒讀取一次（HB #5）；主視窗不讀取寬度（寬度由皮膚決定）。
int VisualizerItem::GetItemWidthEx(void* /*hDC*/) const
{
    return Guarded(0, [&]
    {
        auto& plugin = AudioVisualizerPlugin::Instance();
        const auto cfg = plugin.Configs().Get();
        const int dpi = plugin.QueryDpi(ITrafficMonitor::DPI_TASKBAR);
        return ComputeItemWidthPx(m_kind, *cfg, TaskbarHeightPx(dpi), dpi, plugin.SpectrumIdle(),
                                  m_lastTaskbarDoubleLine.load());
    });
}

void VisualizerItem::DrawItem(void* hDC, int x, int y, int w, int h, bool dark_mode)
{
    GuardedVoid([&] { AudioVisualizerPlugin::Instance().DrawItem(*this, static_cast<HDC>(hDC), x, y, w, h, dark_mode); });
}

void VisualizerItem::RecordTaskbarHeight(int heightPx, int dpi)
{
    m_lastTaskbarHeightPx = heightPx;
    m_lastTaskbarDpi = dpi;
}

int VisualizerItem::OnMouseEvent(MouseEventType type, int /*x*/, int /*y*/, void* hWnd, int /*flag*/)
{
    return Guarded(0, [&]
    {
        if (type != MT_DBCLICKED)
            return 0; // 保留宿主的右鍵選單、拖曳與滾輪行為
        auto& plugin = AudioVisualizerPlugin::Instance();
        if (!plugin.Configs().Get()->doubleClickOpensSettings)
            return 0;
        plugin.OpenSettings(static_cast<HWND>(hWnd));
        return 1; // 宿主不再執行自己的雙擊動作
    });
}

int VisualizerItem::IsDoubleLineExclusive() const
{
    return Guarded(0, [&]
    {
        if (IsSlice(m_kind))
            return 0;
        return AudioVisualizerPlugin::Instance().Configs().Get()->Layout(m_kind).doubleLineExclusive ? 1 : 0;
    });
}

} // namespace av
