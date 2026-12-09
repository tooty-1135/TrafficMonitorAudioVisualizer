#include "DrawContext.h"

#include <cerrno>
#include <cwchar>

namespace av
{
// ---------------------------------------------------------------------------
// 純函式
// ---------------------------------------------------------------------------
DrawTarget ClassifyDrawTarget(bool taskbarFlag, DWORD hdcObjectType)
{
    if (taskbarFlag)
        return DrawTarget::Taskbar;
    // 主視窗一律畫在記憶體 DC 上；「更換皮膚」對話框的預覽畫在對話框的 DC（OBJ_DC）上（HB §0.4）
    return hdcObjectType == OBJ_DC ? DrawTarget::SkinPreview : DrawTarget::MainWindow;
}

std::optional<COLORREF> ParseColorRefString(const wchar_t* s)
{
    if (s == nullptr)
        return std::nullopt;
    while (*s == L' ' || *s == L'\t')
        ++s;
    if (*s < L'0' || *s > L'9')
        return std::nullopt;
    wchar_t* end = nullptr;
    errno = 0;
    unsigned long long v = wcstoull(s, &end, 10);
    while (*end == L' ' || *end == L'\t')
        ++end;
    if (errno != 0 || *end != L'\0' || v > 0x00FFFFFFull)
        return std::nullopt;
    return static_cast<COLORREF>(v);
}

COLORREF ResolveTextColor(bool customEnabled, COLORREF custom, std::optional<COLORREF> hostValueColor,
                          COLORREF dcTextColor, bool darkMode)
{
    if (customEnabled)
        return custom;
    if (hostValueColor)
        return *hostValueColor;
    if (dcTextColor != CLR_INVALID)
        return dcTextColor;
    // dark_mode 在兩個視窗的語意不同，只能當最後退路
    return darkMode ? RGB(255, 255, 255) : RGB(0, 0, 0);
}

FrameTracker::Result FrameTracker::OnItemDrawn(int itemIndex, double nowMs)
{
    const unsigned bit = 1u << itemIndex;
    if (!m_started)
    {
        m_started = true;
        m_frameStartMs = nowMs;
    }
    else if (m_drawnMask & bit)
    {
        ++m_frame;
        m_drawnMask = 0;
        m_frameStartMs = nowMs;
    }
    m_drawnMask |= bit;
    return { m_frame, m_frameStartMs };
}

// ---------------------------------------------------------------------------
// DibSurface
// ---------------------------------------------------------------------------
bool DibSurface::Ensure(int w, int h)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return false;
    if (m_dc && w == m_w && h == m_h)
        return true;
    Reset();

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h; // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    UniqueDc dc(CreateCompatibleDC(nullptr));
    if (!dc)
        return false;
    void* bits = nullptr;
    UniqueBitmap bmp(CreateDIBSection(dc.get(), &bi, DIB_RGB_COLORS, &bits, nullptr, 0));
    if (!bmp || bits == nullptr)
        return false;
    m_oldBitmap = SelectObject(dc.get(), bmp.get());
    m_dc = std::move(dc);
    m_bitmap = std::move(bmp);
    m_bits = bits;
    m_w = w;
    m_h = h;
    return true;
}

void DibSurface::Reset()
{
    if (m_dc && m_oldBitmap != nullptr)
        SelectObject(m_dc.get(), m_oldBitmap); // 先把點陣圖選出來才能刪除
    m_bitmap.reset();
    m_dc.reset();
    m_oldBitmap = nullptr;
    m_bits = nullptr;
    m_w = m_h = 0;
}

// ---------------------------------------------------------------------------
// PargbCanvas
// ---------------------------------------------------------------------------
PargbCanvas::PargbCanvas(DibSurface& surface, HDC target, int x, int y, int w, int h)
    : m_surface(surface), m_target(target), m_x(x), m_y(y), m_w(w), m_h(h)
{
    if (target == nullptr || !m_surface.Ensure(w, h))
        return;
    if (!BitBlt(m_surface.Dc(), 0, 0, w, h, target, x, y, SRCCOPY))
        return;
    GdiFlush(); // GDI 寫入完成後 GDI+ 才能直接讀寫同一塊記憶體

    m_bitmap.emplace(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(m_surface.Bits()));
    if (m_bitmap->GetLastStatus() != Gdiplus::Ok)
    {
        m_bitmap.reset();
        return;
    }
    m_graphics.emplace(&*m_bitmap);
    if (m_graphics->GetLastStatus() != Gdiplus::Ok)
    {
        m_graphics.reset();
        m_bitmap.reset();
        return;
    }
    m_graphics->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    m_graphics->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    // 目標可能帶 alpha（D2D 互通層、PNG 皮膚）：不使用 ClearType
    m_graphics->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
}

PargbCanvas::~PargbCanvas()
{
    if (!m_graphics)
        return; // 沒有成功建立就沒有改動，不寫回
    m_graphics->Flush(Gdiplus::FlushIntentionSync);
    m_graphics.reset();
    m_bitmap.reset();
    GdiFlush();
    BitBlt(m_target, m_x, m_y, m_w, m_h, m_surface.Dc(), 0, 0, SRCCOPY);
}

// ---------------------------------------------------------------------------
// DrawContextManager
// ---------------------------------------------------------------------------
void DrawContextManager::OnDrawTaskbarWnd(const wchar_t* data)
{
    m_taskbarFlag = data != nullptr && data[0] == L'1' && data[1] == L'\0';
}

void DrawContextManager::OnTextColor(bool isValue, const wchar_t* data)
{
    auto color = ParseColorRefString(data);
    if (!color)
        return;
    (isValue ? m_pendingValueColor : m_pendingLabelColor) = color;
}

ItemDrawInfo DrawContextManager::BeginItem(ItemKind kind, HDC hdc, int x, int y, int w, int h, bool darkMode,
                                           const Config& cfg, ITrafficMonitor* app)
{
    ItemDrawInfo info;
    info.target = ClassifyDrawTarget(m_taskbarFlag, GetObjectType(hdc));
    info.hdc = hdc;
    info.rect = RECT{ x, y, x + (std::max)(w, 0), y + (std::max)(h, 0) };
    info.darkMode = darkMode;

    TargetState& st = m_targets[Index(info.target)];
    if (m_pendingValueColor)
    {
        st.valueColor = m_pendingValueColor;
        m_pendingValueColor.reset();
    }
    if (m_pendingLabelColor)
    {
        st.labelColor = m_pendingLabelColor;
        m_pendingLabelColor.reset();
    }

    const auto fr = st.frames.OnItemDrawn(Index(kind), NowMs());
    info.frame = fr.frame;
    info.frameTimeMs = fr.frameStartMs;
    st.records[Index(kind)] = { info.rect, fr.frame };

    if (info.target != DrawTarget::SkinPreview)
    {
        // 已經不再顯示的項目（兩幀以上沒畫）不列入重繪範圍
        RECT u{};
        for (const auto& rec : st.records)
            if (rec.frame >= fr.frame - 1 && !IsRectEmpty(&rec.rect))
                UnionRect(&u, &u, &rec.rect);
        std::lock_guard lock(m_repaintMutex);
        m_repaintRects[Index(info.target)] = u;
    }

    int dpi = 96;
    if (app != nullptr)
        dpi = app->GetDPI(info.target == DrawTarget::Taskbar ? ITrafficMonitor::DPI_TASKBAR
                                                             : ITrafficMonitor::DPI_MAIN_WND);
    info.dpi = dpi > 0 ? dpi : 96;
    info.font = static_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
    info.textColor = ResolveTextColor(cfg.customTextColorEnabled, cfg.customTextColor, st.valueColor,
                                      GetTextColor(hdc), darkMode);
    return info;
}

DibSurface& DrawContextManager::Surface(DrawTarget target, ItemKind kind)
{
    return m_targets[Index(target)].surfaces[Index(kind)];
}

ItemDrawRecord DrawContextManager::LastRecord(DrawTarget target, ItemKind kind) const
{
    return m_targets[Index(target)].records[Index(kind)];
}

RECT DrawContextManager::RepaintRect(DrawTarget target) const
{
    if (target == DrawTarget::SkinPreview)
        return {};
    std::lock_guard lock(m_repaintMutex);
    return m_repaintRects[Index(target)];
}

} // namespace av
