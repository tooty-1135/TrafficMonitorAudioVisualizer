#include "Renderer.h"

#include "TemplateEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <initializer_list>
#include <optional>
#include <vector>

namespace av
{
namespace
{
int JoinWidths(const std::vector<int>& parts, int spacing)
{
    int total = 0;
    int count = 0;
    for (int p : parts)
    {
        if (p <= 0)
            continue;
        total += p;
        ++count;
    }
    return count > 1 ? total + spacing * (count - 1) : total;
}

int CoverSidePx(int heightPx, int dpi)
{
    return (std::max)(0, heightPx - 2 * ScalePx(kCoverSafeMargin96, dpi));
}

int StatusIconWidthPx(int heightPx)
{
    return (std::max)(1, static_cast<int>(heightPx * kStatusIconHeightRatio + 0.5));
}

Gdiplus::Color ToColor(COLORREF c, BYTE alpha = 255)
{
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void AddRoundRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& r, float radius)
{
    radius = (std::min)({ radius, r.Width / 2.0f, r.Height / 2.0f });
    if (radius <= 0.25f)
    {
        path.AddRectangle(r);
        return;
    }
    const float d = radius * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundRect(Gdiplus::Graphics& g, const Gdiplus::Brush& brush, const Gdiplus::RectF& r, float radius)
{
    Gdiplus::GraphicsPath path;
    AddRoundRect(path, r, radius);
    g.FillPath(&brush, &path);
}

std::unique_ptr<Gdiplus::Brush> MakeBarBrush(const Config& cfg, const ItemDrawInfo& info, float top, float bottom)
{
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return std::make_unique<Gdiplus::SolidBrush>(ToColor(cfg.solidColor));
    case SpectrumColorMode::FollowText: return std::make_unique<Gdiplus::SolidBrush>(ToColor(info.textColor));
    case SpectrumColorMode::Gradient:
    default:
        // 漸層跨整個頻譜高度：矮的長條只顯示底部色
        return std::make_unique<Gdiplus::LinearGradientBrush>(Gdiplus::PointF(0.0f, bottom + 1.0f),
                                                              Gdiplus::PointF(0.0f, top - 1.0f),
                                                              ToColor(cfg.gradientBottom), ToColor(cfg.gradientTop));
    }
}

COLORREF PeakColor(const Config& cfg, const ItemDrawInfo& info)
{
    if (cfg.peakColorMode == PeakColorMode::Custom)
        return cfg.peakColor;
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return cfg.solidColor;
    case SpectrumColorMode::FollowText: return info.textColor;
    case SpectrumColorMode::Gradient:
    default: return cfg.gradientTop;
    }
}

COLORREF StatusIconColor(const Config& cfg, const ItemDrawInfo& info)
{
    if (cfg.statusIconColor == StatusIconColorSource::Text)
        return info.textColor;
    // 跟隨頻譜主色：單色、漸層的底部色（長條大部分是這個顏色）、或文字顏色
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return cfg.solidColor;
    case SpectrumColorMode::Gradient: return cfg.gradientBottom;
    case SpectrumColorMode::FollowText:
    default: return info.textColor;
    }
}

// hDC 目前選入的字型（C.2）；取不到時使用 Segoe UI。雙行版面可依行高等比例縮小（下限 7pt）。
// 文字一律以 GDI 灰階抗鋸齒量測與繪製（與宿主的 GDI 文字一致）：GDI+ 的抗鋸齒筆畫偏細偏淡，
// 在淺色或透明工作列上看起來模糊。目標可能帶 alpha，所以不用 ClearType。
class ItemFont
{
public:
    explicit ItemFont(const ItemDrawInfo& info) : m_dpi(info.dpi > 0 ? info.dpi : 96), m_dc(CreateCompatibleDC(nullptr))
    {
        LOGFONTW lf{};
        if (info.font == nullptr || GetObjectW(info.font, sizeof(lf), &lf) <= 0)
        {
            lf = {};
            lf.lfHeight = -ScalePx(12, m_dpi);
            lf.lfWeight = FW_NORMAL;
            lf.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(lf.lfFaceName, L"Segoe UI");
        }
        lf.lfQuality = ANTIALIASED_QUALITY;
        m_base = lf;
        Select(lf);
    }
    ItemFont(const ItemFont&) = delete;
    ItemFont& operator=(const ItemFont&) = delete;
    ~ItemFont()
    {
        if (m_dc && m_oldFont != nullptr)
            SelectObject(m_dc.get(), m_oldFont);
    }

    HFONT Get() const { return m_font.get(); }
    // 版面用的行高（雙行判定、縮小字型）：字型的行距，與先前 GDI+ 的 Font::GetHeight 相同。
    // GDI 的 tmHeight 含內部行距，在 Microsoft YaHei UI 這類字型上明顯偏大，不適合拿來判斷放不放得下兩行。
    float LineHeight() const { return m_lineHeight; }
    // 文字儲存格高度：繪製時以它垂直置中
    int CellHeight() const { return m_tm.tmHeight; }
    // 跑馬燈用來判斷字型是否改變（改變就重新量測）
    float SizeKey() const { return static_cast<float>(m_current.lfHeight); }

    // 讓行高不超過 rowHeight（等比例縮小，字號下限 7pt）
    void FitTo(int rowHeight)
    {
        if (m_current.lfHeight != m_base.lfHeight)
            Select(m_base);
        const float line = LineHeight();
        if (line <= 0.0f || line <= static_cast<float>(rowHeight))
            return;
        // 字身高度 = 儲存格高度 − 內部行距
        const float em_px = static_cast<float>(m_tm.tmHeight - m_tm.tmInternalLeading);
        const float min_px = kMinDoubleLineFontPt * static_cast<float>(m_dpi) / 72.0f;
        float target = em_px * static_cast<float>(rowHeight) / line;
        if (target < min_px)
            target = min_px;
        const int px = static_cast<int>(std::lround(target));
        if (px <= 0 || px >= static_cast<int>(em_px))
            return;
        LOGFONTW lf = m_base;
        lf.lfHeight = -px;
        lf.lfWidth = 0;
        Select(lf);
    }

    int Measure(const std::wstring& text) const
    {
        SIZE sz{};
        if (!m_dc || text.empty() ||
            !GetTextExtentPoint32W(m_dc.get(), text.c_str(), static_cast<int>(text.size()), &sz))
            return 0;
        return sz.cx;
    }

private:
    struct DeleteFont
    {
        void operator()(HFONT f) const noexcept { DeleteObject(f); }
    };
    using UniqueFont = std::unique_ptr<std::remove_pointer_t<HFONT>, DeleteFont>;

    void Select(const LOGFONTW& lf)
    {
        UniqueFont font(CreateFontIndirectW(&lf));
        if (!font || !m_dc)
            return;
        const HGDIOBJ old = SelectObject(m_dc.get(), font.get());
        if (m_oldFont == nullptr)
            m_oldFont = old;
        m_font = std::move(font); // 舊字型已經選出，可以刪除
        m_current = lf;
        GetTextMetricsW(m_dc.get(), &m_tm);
        m_lineHeight = static_cast<float>(m_tm.tmHeight);
        Gdiplus::Font gf(m_dc.get(), m_font.get()); // 記憶體 DC 為 96 DPI，字型大小以像素換算
        if (gf.GetLastStatus() == Gdiplus::Ok)
        {
            const float h = gf.GetHeight(96.0f);
            if (h > 0.0f)
                m_lineHeight = h;
        }
    }

    int m_dpi;
    UniqueDc m_dc;
    HGDIOBJ m_oldFont{};
    UniqueFont m_font;
    LOGFONTW m_base{};
    LOGFONTW m_current{};
    TEXTMETRICW m_tm{};
    float m_lineHeight{};
};

// 兩端淡出：把 PARGB 圖層左右 fade px 內的像素（四個通道都是預乘值）依距離等比例縮小
void ApplyEdgeFade(Gdiplus::Bitmap& layer, int fade, bool left, bool right)
{
    const int w = static_cast<int>(layer.GetWidth());
    const int h = static_cast<int>(layer.GetHeight());
    fade = (std::min)(fade, w / 2);
    if (fade <= 0 || (!left && !right))
        return;
    Gdiplus::Rect all(0, 0, w, h);
    Gdiplus::BitmapData data{};
    if (layer.LockBits(&all, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeWrite, PixelFormat32bppPARGB, &data) !=
        Gdiplus::Ok)
        return;
    for (int y = 0; y < h; ++y)
    {
        auto* row = reinterpret_cast<BYTE*>(data.Scan0) + static_cast<ptrdiff_t>(y) * data.Stride;
        for (int i = 0; i < fade; ++i)
        {
            const float f = (static_cast<float>(i) + 0.5f) / static_cast<float>(fade);
            auto scale = [&](int x)
            {
                BYTE* px = row + x * 4;
                for (int c = 0; c < 4; ++c)
                    px[c] = static_cast<BYTE>(px[c] * f + 0.5f);
            };
            if (left)
                scale(i);
            if (right)
                scale(w - 1 - i);
        }
    }
    layer.UnlockBits(&data);
}

// 一段文字畫在 (x, top, w, h) 內：先在黑底遮罩上以 GDI 畫白字，再把覆蓋率轉成預乘的文字顏色，
// 整塊貼到畫布上（超出範圍的部分自然被裁掉）。starts：文字起點（相對於 x；跑馬燈有兩個）。
struct TextRunStyle
{
    bool ellipsis{}; // 放不下時以省略號結尾
    int fadePx{};    // 兩端淡出的寬度
    bool fadeLeft{};
    bool fadeRight{};
};

void DrawGdiText(Gdiplus::Graphics& g, const ItemFont& font, const std::wstring& text, COLORREF color, int x, int top,
                 int w, int h, std::initializer_list<int> starts, const TextRunStyle& style)
{
    thread_local DibSurface mask; // 只在 UI 執行緒使用；尺寸不變時重複利用
    if (w <= 0 || h <= 0 || font.Get() == nullptr || !mask.Ensure(w, h))
        return;
    auto* px = static_cast<uint32_t*>(mask.Bits());
    std::fill_n(px, static_cast<size_t>(w) * h, 0u);

    HDC dc = mask.Dc();
    const HGDIOBJ old = SelectObject(dc, font.Get());
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    SetTextAlign(dc, TA_LEFT | TA_TOP | TA_NOUPDATECP);
    if (style.ellipsis)
    {
        RECT r{ 0, 0, w, h };
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r,
                  DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    else
    {
        const int y = (h - font.CellHeight()) / 2;
        for (int sx : starts)
            ExtTextOutW(dc, sx, y, 0, nullptr, text.c_str(), static_cast<UINT>(text.size()), nullptr);
    }
    SelectObject(dc, old);
    GdiFlush();

    // 灰階抗鋸齒：三個通道相同，取最大值當覆蓋率
    const uint32_t cr = GetRValue(color), cg = GetGValue(color), cb = GetBValue(color);
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i)
    {
        const uint32_t m = px[i];
        const uint32_t cov = (std::max)({ (m >> 16) & 0xFFu, (m >> 8) & 0xFFu, m & 0xFFu });
        px[i] = cov == 0 ? 0u
                         : (cov << 24) | (((cr * cov + 127) / 255) << 16) | (((cg * cov + 127) / 255) << 8) |
                               ((cb * cov + 127) / 255);
    }

    Gdiplus::Bitmap layer(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(px));
    if (layer.GetLastStatus() != Gdiplus::Ok)
        return;
    ApplyEdgeFade(layer, style.fadePx, style.fadeLeft, style.fadeRight);
    const auto interpolation = g.GetInterpolationMode();
    g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    g.DrawImage(&layer, Gdiplus::Rect(x, top, w, h), 0, 0, w, h, Gdiplus::UnitPixel);
    g.SetInterpolationMode(interpolation);
}

enum class Slot
{
    Cover,
    Icon,
    Text,
    Spectrum,
};

struct Element
{
    Slot slot{};
    const std::wstring* text{};
    int width{};      // 版面分配的結果
    int pref{};       // 文字：保留寬度（多段文字依此比例分配）；頻譜：寬度上限
    int marqueeRow{}; // 文字：跑馬燈狀態的索引（第一行模板 0、第二行模板 1）
};
using Row = std::vector<Element>;

// 這一列有沒有東西可畫（空字串的文字不算）
bool RowHasContent(const Row& row)
{
    for (const auto& e : row)
        if (e.slot != Slot::Text || (e.text != nullptr && !e.text->empty()))
            return true;
    return false;
}

// 一次 RenderItem 的繪製狀態：座標都在「畫布」上（未配對的項目畫布就是項目本身）
class ItemPainter
{
public:
    ItemPainter(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const RenderInputs& in)
        : m_g(g), m_info(info), m_in(in), m_cfg(in.cfg), m_dpi(info.dpi), m_font(info), m_owner(kind)
    {
        m_margin = ScalePx(kCoverSafeMargin96, m_dpi);
        UseLayout(IsSlice(kind) ? ItemKind::MediaPanelTop : kind); // 兩片切片共用上片的版面設定（與寬度計算一致）
        m_showSpectrum = m_cfg.spectrumEnabled && !SpectrumCollapsed(m_cfg, in.spectrum.idle);
        m_marquee = MakeMarqueeParams(m_cfg, m_dpi);
        m_visible = RECT{ 0, 0, info.rect.right - info.rect.left, info.rect.bottom - info.rect.top };
    }

    void UseLayout(ItemKind kind)
    {
        const ItemLayoutConfig& layout = m_cfg.Layout(kind);
        m_pad = ScalePx(layout.padding, m_dpi);
        m_spacing = ScalePx(layout.spacing, m_dpi);
    }
    // 跑馬燈狀態的擁有者（已配對的切片共用上片的狀態）
    void SetMarqueeOwner(ItemKind owner) { m_owner = owner; }
    // 這一片在畫布上實際可見的範圍：範圍外的元素不畫
    void SetVisible(const RECT& visible) { m_visible = visible; }

    float LineHeight() const { return m_font.LineHeight(); }
    RenderResult& Result() { return m_result; }

    // ---- 各種內容 ----
    Element TextElement(const std::wstring& text, int widthOverride, int marqueeRow) const
    {
        return { Slot::Text, &text, 0, TextWidthPx(m_cfg, m_dpi, widthOverride), marqueeRow };
    }
    Element SpectrumElement(int widthOverride) const
    {
        return { Slot::Spectrum, nullptr, 0, SpectrumWidthPx(m_cfg, m_dpi, widthOverride) };
    }

    Row PanelSingleRow() const
    {
        Row row;
        for (const auto& slot : m_cfg.panelElements)
        {
            if (!slot.enabled)
                continue;
            switch (slot.element)
            {
            case PanelElement::Cover:
                if (m_cfg.coverEnabled)
                    row.push_back({ Slot::Cover });
                break;
            case PanelElement::StatusIcon:
                if (m_cfg.statusIconEnabled)
                    row.push_back({ Slot::Icon });
                break;
            case PanelElement::Text:
                if (m_cfg.textEnabled)
                    row.push_back(TextElement(m_in.media.single, slot.width, 0));
                break;
            case PanelElement::Spectrum:
                if (m_showSpectrum)
                    row.push_back(SpectrumElement(slot.width));
                break;
            }
        }
        return row;
    }

    Row IconAndText(const std::wstring& text, int marqueeRow) const
    {
        Row row;
        if (m_cfg.statusIconEnabled)
            row.push_back({ Slot::Icon });
        if (m_cfg.textEnabled)
            row.push_back(TextElement(text, 0, marqueeRow));
        return row;
    }

    Row TextOnly(const std::wstring& text, int marqueeRow) const
    {
        Row row;
        if (m_cfg.textEnabled)
            row.push_back(TextElement(text, 0, marqueeRow));
        return row;
    }

    Row SpectrumOnly() const
    {
        Row row;
        if (m_showSpectrum)
            row.push_back(SpectrumElement(0));
        return row;
    }

    // 「雙行版面」中放在 placement 的元素，依清單順序（4.4）
    Row DoubleRow(DoublePlacement placement) const
    {
        Row row;
        for (const auto& slot : m_cfg.doubleElements)
        {
            if (slot.placement != placement)
                continue;
            switch (slot.element)
            {
            case DoubleElement::Cover:
                if (m_cfg.coverEnabled)
                    row.push_back({ Slot::Cover });
                break;
            case DoubleElement::StatusIcon:
                if (m_cfg.statusIconEnabled)
                    row.push_back({ Slot::Icon });
                break;
            case DoubleElement::Line1:
                if (m_cfg.textEnabled)
                    row.push_back(TextElement(m_in.media.line1, slot.width, 0));
                break;
            case DoubleElement::Line2:
                if (m_cfg.textEnabled)
                    row.push_back(TextElement(m_in.media.line2, slot.width, 1));
                break;
            case DoubleElement::Spectrum:
                if (m_showSpectrum)
                    row.push_back(SpectrumElement(slot.width));
                break;
            }
        }
        return row;
    }

    // ---- 版面 ----
    // 單行：整個畫布一列
    void DrawSingle(Row row, int canvasW, int canvasH)
    {
        LayoutRow(row, canvasW - 2 * m_pad, canvasH);
        DrawRow(row, m_pad, 0, canvasH);
    }

    // 雙行（4.4）：左右兩側的元素跨兩行（整個畫布高度），中間兩列各自排列；
    // 只有一列有內容時，它在整個畫布高度內垂直置中（4.3）
    void DrawDouble(Row left, Row row1, Row row2, Row right, int canvasW, int canvasH, int row1Top, int row1H,
                    int row2Top, int row2H)
    {
        const int row_size = (std::max)(1, (std::min)(row1H, row2H)); // 一般列高：圖示大小與字型縮放以此為準
        m_font.FitTo(row_size);

        const int content_w = canvasW - 2 * m_pad;
        for (Row* side : { &left, &right })
            for (auto& e : *side)
                e.width = e.slot == Slot::Text ? e.pref : FixedWidth(e, canvasH);

        // 中間兩列至少要放得下不能縮的圖示；跨兩行的元素依 4.4 的順序讓出空間：
        // 先壓縮文字，再縮減頻譜，最後隱藏封面（圖示不縮）
        const bool has_rows = !row1.empty() || !row2.empty();
        const int need = has_rows ? (std::max)({ 1, MinRowWidth(row1, row_size), MinRowWidth(row2, row_size) }) : 0;
        auto rows_avail = [&]
        {
            const int lw = RowWidth(left);
            const int rw = RowWidth(right);
            const int groups = (lw > 0 ? 1 : 0) + (rw > 0 ? 1 : 0) + (has_rows ? 1 : 0);
            return content_w - lw - rw - (groups > 1 ? m_spacing * (groups - 1) : 0);
        };
        for (Slot shrink : { Slot::Text, Slot::Spectrum, Slot::Cover })
            for (Row* side : { &left, &right })
                for (auto& e : *side)
                {
                    const int overflow = need - rows_avail();
                    if (overflow <= 0 || e.slot != shrink || e.width <= 0)
                        continue;
                    e.width = shrink == Slot::Cover ? 0 : e.width - (std::min)(overflow, e.width);
                }

        const int lw = RowWidth(left);
        const int rw = RowWidth(right);
        if (lw > 0)
            DrawRow(left, m_pad, 0, canvasH);
        if (rw > 0)
            DrawRow(right, m_pad + content_w - rw, 0, canvasH);
        if (!has_rows)
            return;
        const int rows_x = m_pad + (lw > 0 ? lw + m_spacing : 0);
        const int rows_w = rows_avail();

        const bool has1 = RowHasContent(row1);
        const bool has2 = RowHasContent(row2);
        if (has1 && !has2)
        {
            row1Top = 0;
            row1H = canvasH;
        }
        else if (has2 && !has1)
        {
            row2Top = 0;
            row2H = canvasH;
        }
        if (has1)
        {
            LayoutRow(row1, rows_w, row_size);
            DrawRow(row1, rows_x, row1Top, row1H);
        }
        if (has2)
        {
            LayoutRow(row2, rows_w, row_size);
            DrawRow(row2, rows_x, row2Top, row2H);
        }
    }

private:
    int FixedWidth(const Element& e, int sizeH) const
    {
        switch (e.slot)
        {
        case Slot::Cover: return CoverSidePx(sizeH, m_dpi);
        case Slot::Icon: return StatusIconWidthPx(sizeH);
        case Slot::Spectrum: return e.pref;
        case Slot::Text:
        default: return 0;
        }
    }

    // 只計算不能縮的元素（圖示）
    int MinRowWidth(const Row& row, int sizeH) const
    {
        int total = 0;
        for (const auto& e : row)
            if (e.slot == Slot::Icon)
                total += FixedWidth(e, sizeH);
        return total;
    }

    // 已分配寬度的一列總寬（含間距）
    int RowWidth(const Row& row) const
    {
        std::vector<int> widths;
        for (const auto& e : row)
            widths.push_back(e.width);
        return JoinWidths(widths, m_spacing);
    }

    // 分配寬度：封面、圖示、頻譜固定，文字分配剩下的空間。
    // 不足時依 4.4 的順序：先壓縮文字（跑馬燈），再縮減頻譜，最後隱藏封面。
    void LayoutRow(Row& row, int avail, int sizeH) const
    {
        for (auto& e : row)
            e.width = FixedWidth(e, sizeH);
        auto fixed_total = [&]
        {
            int total = 0;
            int count = 0;
            for (const auto& e : row)
            {
                if (e.slot == Slot::Text || e.width <= 0)
                    continue;
                total += e.width;
                ++count;
            }
            return total + (count > 1 ? m_spacing * (count - 1) : 0);
        };
        for (auto& e : row)
        {
            const int overflow = fixed_total() - avail;
            if (overflow > 0 && e.slot == Slot::Spectrum)
                e.width -= (std::min)(overflow, e.width);
        }
        for (auto& e : row)
        {
            if (fixed_total() > avail && e.slot == Slot::Cover)
                e.width = 0;
        }
        // 文字分配剩下的空間；同一列有多段文字時依各自的保留寬度等比例分配
        int fixed_count = 0;
        int text_count = 0;
        long long pref_sum = 0;
        for (const auto& e : row)
        {
            if (e.slot == Slot::Text)
            {
                ++text_count;
                pref_sum += (std::max)(1, e.pref);
            }
            else if (e.width > 0)
            {
                ++fixed_count;
            }
        }
        if (text_count == 0)
            return;
        const int gap = fixed_count > 0 ? m_spacing : 0;
        int rest = (std::max)(0, avail - fixed_total() - gap - m_spacing * (text_count - 1));
        long long pref_left = pref_sum;
        for (auto& e : row)
        {
            if (e.slot != Slot::Text)
                continue;
            const long long pref = (std::max)(1, e.pref);
            e.width = static_cast<int>(rest * pref / pref_left); // 最後一段拿到剩下的全部
            rest -= e.width;
            pref_left -= pref;
        }
    }

    void DrawRow(const Row& row, int x0, int top, int h)
    {
        const COLORREF icon_color = StatusIconColor(m_cfg, m_info);
        int x = x0;
        bool first = true;
        for (const auto& e : row)
        {
            if (e.width <= 0)
                continue;
            if (!first)
                x += m_spacing;
            first = false;
            if (Intersects(x, top, e.width, h))
            {
                switch (e.slot)
                {
                case Slot::Cover:
                    RenderCover(m_g, x, top + (h - e.width) / 2, e.width, m_in.media, m_cfg, m_info, m_in.covers);
                    break;
                case Slot::Icon:
                    if (m_in.media.hasSession)
                    {
                        const float s = static_cast<float>(e.width);
                        RenderStatusIcon(m_g, Gdiplus::RectF(static_cast<float>(x), top + (h - s) / 2.0f, s, s),
                                         m_in.media.status, icon_color);
                    }
                    break;
                case Slot::Spectrum:
                    RenderSpectrum(m_g,
                                   Gdiplus::RectF(static_cast<float>(x), static_cast<float>(top + m_margin),
                                                  static_cast<float>(e.width), static_cast<float>(h - 2 * m_margin)),
                                   m_in.spectrum, m_cfg, m_info, m_in.spectrogram);
                    break;
                case Slot::Text:
                    if (e.text != nullptr && !e.text->empty())
                        DrawTextRun(*e.text, x, top, e.width, h, e.marqueeRow);
                    break;
                }
            }
            x += e.width;
        }
    }

    // 一段文字：放得下就靠左畫；放不下就跑馬燈（A.5），沒有跑馬燈狀態時以省略號結尾
    void DrawTextRun(const std::wstring& text, int x, int top, int w, int h, int marqueeRow)
    {
        if (w < 1 || h < 1)
            return;
        MarqueeState* st = m_in.marquees != nullptr ? &m_in.marquees->At(m_info.target, m_owner, marqueeRow) : nullptr;
        float text_w = 0.0f;
        if (st != nullptr)
        {
            st->Update(text, m_info.frameTimeMs, m_info.frame);
            if (!st->measured || st->fontSize != m_font.SizeKey())
            {
                st->textWidth = static_cast<float>(m_font.Measure(text));
                st->fontSize = m_font.SizeKey();
                st->measured = true;
            }
            text_w = st->textWidth;
        }
        else
        {
            text_w = static_cast<float>(m_font.Measure(text));
        }

        if (text_w <= static_cast<float>(w))
        {
            if (st != nullptr)
                st->overflow = false;
            DrawGdiText(m_g, m_font, text, m_info.textColor, x, top, w, h, { 0 }, {});
            return;
        }
        if (st == nullptr)
        {
            DrawGdiText(m_g, m_font, text, m_info.textColor, x, top, w, h, { 0 }, { .ellipsis = true });
            return;
        }

        if (!st->overflow)
        {
            st->overflow = true; // 由放得下變成放不下：從起點開始
            st->startMs = m_info.frameTimeMs;
        }
        m_result.scrolling = true;
        const double offset_d =
            MarqueeOffset(m_info.frameTimeMs - st->startMs, text_w, static_cast<double>(w), m_marquee);
        const int offset = static_cast<int>(std::floor(offset_d)); // 整數像素：避免字形在格線間抖動
        const int second = static_cast<int>(text_w) + static_cast<int>(std::lround(m_marquee.gapPx));
        TextRunStyle style;
        if (m_cfg.marqueeFadeEdges)
        {
            // 停在起點時左邊是文字開頭，不淡出
            style.fadePx = ScalePx(kMarqueeFade96, m_dpi);
            style.fadeLeft = offset > 0;
            style.fadeRight = true;
        }
        DrawGdiText(m_g, m_font, text, m_info.textColor, x, top, w, h, { -offset, -offset + second }, style);
    }

    bool Intersects(int x, int y, int w, int h) const
    {
        const RECT r{ x, y, x + w, y + h };
        RECT out{};
        return IntersectRect(&out, &r, &m_visible) != FALSE;
    }

    Gdiplus::Graphics& m_g;
    const ItemDrawInfo& m_info;
    const RenderInputs& m_in;
    const Config& m_cfg;
    int m_dpi;
    ItemFont m_font;
    ItemKind m_owner;
    RECT m_visible{};
    int m_margin{};
    int m_pad{};
    int m_spacing{};
    bool m_showSpectrum{};
    MarqueeParams m_marquee{};
    RenderResult m_result{};
};

} // namespace

int SpectrumWidthPx(const Config& cfg, int dpi, int widthOverride)
{
    // 線條、頻譜圖、示波器沒有長條：寬度就是總寬度上限
    if (cfg.style != SpectrumStyle::Bars)
        return ScalePx(widthOverride > 0 ? widthOverride : cfg.spectrumMaxWidth, dpi);
    const int bw = (std::max)(1, ScalePx(cfg.barWidth, dpi));
    const int gap = ScalePx(cfg.barGap, dpi);
    const int full = cfg.bands * (bw + gap) - gap;
    return (std::min)(full, ScalePx(widthOverride > 0 ? widthOverride : cfg.spectrumMaxWidth, dpi));
}

int TextWidthPx(const Config& cfg, int dpi, int widthOverride)
{
    return ScalePx(widthOverride > 0 ? widthOverride : cfg.textMaxWidth, dpi);
}

bool SpectrumCollapsed(const Config& cfg, bool idle)
{
    return idle && cfg.idleBehavior == IdleBehavior::Collapse;
}

bool ItemHidden(const Config& cfg, bool idle)
{
    return idle && cfg.idleBehavior == IdleBehavior::Hide;
}

int ComputeItemWidthPx(ItemKind kind, const Config& cfg, int itemHeightPx, int dpi, bool idle, bool doubleLine)
{
    if (ItemHidden(cfg, idle))
        return 0;
    // 兩片切片的寬度必須相同：都使用上片的版面設定（配對後也是以上片的設定繪製）
    const ItemLayoutConfig& layout = cfg.Layout(IsSlice(kind) ? ItemKind::MediaPanelTop : kind);
    const int h = (std::max)(itemHeightPx, 1);
    const int pad = ScalePx(layout.padding, dpi);
    const int spacing = ScalePx(layout.spacing, dpi);
    const int text = cfg.textEnabled ? TextWidthPx(cfg, dpi) : 0;
    const bool spectrum_on = cfg.spectrumEnabled && !SpectrumCollapsed(cfg, idle);
    const int spectrum = spectrum_on ? SpectrumWidthPx(cfg, dpi) : 0;
    auto icon_for = [&](int rowH) { return cfg.statusIconEnabled ? StatusIconWidthPx(rowH) : 0; };
    const int icon = icon_for(h);

    // 雙行版面：左側跨兩行的元素 + 兩行中較寬的一行 + 右側跨兩行的元素（4.4）
    auto double_parts = [&](int canvasH, int rowH) -> std::vector<int>
    {
        auto group = [&](DoublePlacement placement, int sizeH)
        {
            std::vector<int> widths;
            for (const auto& slot : cfg.doubleElements)
            {
                if (slot.placement != placement)
                    continue;
                switch (slot.element)
                {
                case DoubleElement::Cover: widths.push_back(cfg.coverEnabled ? CoverSidePx(sizeH, dpi) : 0); break;
                case DoubleElement::StatusIcon: widths.push_back(icon_for(sizeH)); break;
                case DoubleElement::Line1:
                case DoubleElement::Line2:
                    widths.push_back(cfg.textEnabled ? TextWidthPx(cfg, dpi, slot.width) : 0);
                    break;
                case DoubleElement::Spectrum:
                    widths.push_back(spectrum_on ? SpectrumWidthPx(cfg, dpi, slot.width) : 0);
                    break;
                }
            }
            return JoinWidths(widths, spacing);
        };
        return { group(DoublePlacement::Left, canvasH),
                 (std::max)(group(DoublePlacement::Row1, rowH), group(DoublePlacement::Row2, rowH)),
                 group(DoublePlacement::Right, canvasH) };
    };

    std::vector<int> parts;
    switch (kind)
    {
    case ItemKind::MediaPanel:
        if (doubleLine)
        {
            parts = double_parts(h, h / 2);
            break;
        }
        for (const auto& slot : cfg.panelElements)
        {
            if (!slot.enabled)
                continue;
            switch (slot.element)
            {
            case PanelElement::Cover: parts.push_back(cfg.coverEnabled ? CoverSidePx(h, dpi) : 0); break;
            case PanelElement::StatusIcon: parts.push_back(icon); break;
            case PanelElement::Text: parts.push_back(cfg.textEnabled ? TextWidthPx(cfg, dpi, slot.width) : 0); break;
            case PanelElement::Spectrum:
                parts.push_back(spectrum_on ? SpectrumWidthPx(cfg, dpi, slot.width) : 0);
                break;
            }
        }
        break;
    case ItemKind::MediaInfo: parts = { doubleLine ? icon_for(h / 2) : icon, text }; break;
    case ItemKind::MediaCover: parts = { CoverSidePx(h, dpi) }; break; // 這個項目本身就是封面，不看封面開關
    case ItemKind::AudioSpectrum: parts = { spectrum }; break;
    case ItemKind::MediaPanelTop:
    case ItemKind::MediaPanelBottom:
        // 畫布高度以「兩片 + 1 px 間隙」估計（工作列實測間隙 1 px）
        parts = double_parts(2 * h + 1, h);
        break;
    }

    const int content = JoinWidths(parts, spacing);
    return content > 0 ? content + 2 * pad : 0;
}

namespace
{
// ---------------------------------------------------------------------------
// 頻譜的各種顯示方式（C.3）
// ---------------------------------------------------------------------------

// 一個聲道或一個鏡像半邊的繪製區域。內容一律以「正常方向」繪製（底部為基線、左側為低頻），
// flipX / flipY 以變換把它鏡像到實際位置。
struct Pane
{
    Gdiplus::RectF rect;
    bool flipX{};
    bool flipY{};
};

// 把 parent 內的子區域（以未鏡像的座標表示）換算成實際位置與鏡像方向
Pane ComposePane(const Pane& parent, Gdiplus::RectF child, bool flipX, bool flipY)
{
    if (parent.flipX)
        child.X = 2.0f * parent.rect.X + parent.rect.Width - child.X - child.Width;
    if (parent.flipY)
        child.Y = 2.0f * parent.rect.Y + parent.rect.Height - child.Y - child.Height;
    return { child, flipX != parent.flipX, flipY != parent.flipY };
}

// 在 pane 的鏡像變換下繪製（沒有鏡像時不碰變換，與原本的繪製路徑完全相同）
template <class Fn>
void WithPane(Gdiplus::Graphics& g, const Pane& pane, Fn&& draw)
{
    if (!pane.flipX && !pane.flipY)
    {
        draw();
        return;
    }
    const Gdiplus::GraphicsState state = g.Save();
    const Gdiplus::RectF& r = pane.rect;
    Gdiplus::Matrix m(pane.flipX ? -1.0f : 1.0f, 0.0f, 0.0f, pane.flipY ? -1.0f : 1.0f,
                      pane.flipX ? 2.0f * r.X + r.Width : 0.0f, pane.flipY ? 2.0f * r.Y + r.Height : 0.0f);
    g.MultiplyTransform(&m, Gdiplus::MatrixOrderPrepend);
    draw();
    g.Restore(state);
}

struct ChannelPane
{
    Pane pane;
    int channel{};
};

// 左右聲道分開：上下（左聲道在上、右聲道在下，都由中線向外）或左右各半
std::vector<ChannelPane> SplitChannels(const Gdiplus::RectF& area, ChannelLayout layout, int channels, int sepPx)
{
    if (channels < 2 || layout == ChannelLayout::Mix)
        return { { { area }, 0 } };
    if (layout == ChannelLayout::TopBottom)
    {
        const float half = std::floor(area.Height / 2.0f);
        return { { { Gdiplus::RectF(area.X, area.Y, area.Width, half) }, 0 },
                 { { Gdiplus::RectF(area.X, area.Y + area.Height - half, area.Width, half), false, true }, 1 } };
    }
    const float half = std::floor((area.Width - static_cast<float>(sepPx)) / 2.0f);
    return { { { Gdiplus::RectF(area.X, area.Y, half, area.Height) }, 0 },
             { { Gdiplus::RectF(area.X + area.Width - half, area.Y, half, area.Height) }, 1 } };
}

// 鏡像模式：上下對稱（兩半在中線重疊 1 px 以內，避免奇數高度時中間留下空隙）或左右對稱（低頻在中間）
std::vector<Pane> MirrorPanes(const Pane& parent, bool vertical, bool horizontal, int gapPx)
{
    const Gdiplus::RectF& r = parent.rect;
    if (vertical)
    {
        const float half = std::ceil(r.Height / 2.0f);
        return { ComposePane(parent, Gdiplus::RectF(r.X, r.Y, r.Width, half), false, false),
                 ComposePane(parent, Gdiplus::RectF(r.X, r.Y + r.Height - half, r.Width, half), false, true) };
    }
    if (horizontal)
    {
        const float half = std::floor((r.Width - static_cast<float>(gapPx)) / 2.0f);
        return { ComposePane(parent, Gdiplus::RectF(r.X + r.Width - half, r.Y, half, r.Height), false, false),
                 ComposePane(parent, Gdiplus::RectF(r.X, r.Y, half, r.Height), true, false) };
    }
    return { parent };
}

// 相鄰頻段合併成 count 個（取最大值）
void MergeBands(const std::array<float, kMaxBands>& in, int bands, int count, std::vector<float>& out)
{
    out.assign(static_cast<size_t>((std::max)(count, 0)), 0.0f);
    for (int i = 0; i < count; ++i)
    {
        const int first = i * bands / count;
        const int last = (std::max)(first, (i + 1) * bands / count - 1);
        float v = 0.0f;
        for (int b = first; b <= last; ++b)
            v = (std::max)(v, in[b]);
        out[static_cast<size_t>(i)] = std::clamp(v, 0.0f, 1.0f);
    }
}

COLORREF LerpColor(COLORREF a, COLORREF b, double t)
{
    auto mix = [t](int x, int y) { return static_cast<BYTE>(std::lround(x + (y - x) * t)); };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}

// 頻譜的主色（單色、跟隨文字）或漸層兩端
struct SpectrumColors
{
    bool gradient{};
    COLORREF bottom{};
    COLORREF top{};
};

SpectrumColors ResolveSpectrumColors(const Config& cfg, const ItemDrawInfo& info)
{
    switch (cfg.colorMode)
    {
    case SpectrumColorMode::Solid: return { false, cfg.solidColor, cfg.solidColor };
    case SpectrumColorMode::FollowText: return { false, info.textColor, info.textColor };
    case SpectrumColorMode::Gradient:
    default: return { true, cfg.gradientBottom, cfg.gradientTop };
    }
}

// 頻譜筆刷，兩端可以有不同的 alpha（線條的漸層填充）。symmetric：中間是底部色、上下兩端是頂部色（示波器）。
std::unique_ptr<Gdiplus::Brush> MakeSpectrumBrush(const Config& cfg, const ItemDrawInfo& info, float top, float bottom,
                                                  BYTE alphaTop, BYTE alphaBottom, bool symmetric = false)
{
    const SpectrumColors c = ResolveSpectrumColors(cfg, info);
    if (!c.gradient && alphaTop == alphaBottom)
        return std::make_unique<Gdiplus::SolidBrush>(ToColor(c.bottom, alphaTop));
    auto brush = std::make_unique<Gdiplus::LinearGradientBrush>(Gdiplus::PointF(0.0f, bottom + 1.0f),
                                                                Gdiplus::PointF(0.0f, top - 1.0f),
                                                                ToColor(c.bottom, alphaBottom), ToColor(c.top, alphaTop));
    if (symmetric)
    {
        const Gdiplus::Color colors[]{ ToColor(c.top, alphaTop), ToColor(c.bottom, alphaBottom),
                                       ToColor(c.top, alphaTop) };
        const Gdiplus::REAL positions[]{ 0.0f, 0.5f, 1.0f };
        brush->SetInterpolationColors(colors, positions, 3);
    }
    return brush;
}

BYTE PercentAlpha(int percent)
{
    return static_cast<BYTE>(std::lround(std::clamp(percent, 0, 100) * 2.55));
}

// 閒置時的基準底線：1–2 px，寬度 lineW
void DrawBaseline(Gdiplus::Graphics& g, const Config& cfg, const ItemDrawInfo& info, const Gdiplus::RectF& r,
                  float lineW, float y)
{
    const float line_h = static_cast<float>(std::clamp(ScalePx(1.5, info.dpi), 1, 2));
    auto brush = MakeBarBrush(cfg, info, r.Y, r.Y + r.Height);
    g.FillRectangle(brush.get(), Gdiplus::RectF(r.X, y - line_h, lineW, line_h));
}

// ---- 長條 ----
// extendBelow：上下鏡像時長條往基線下方延伸圓角半徑，兩半接起來時中間不會出現圓角缺口
void DrawBarsPane(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const std::array<float, kMaxBands>& levels,
                  const std::array<float, kMaxBands>& peaks, int bands, bool baseline, const Config& cfg,
                  const ItemDrawInfo& info, float extendBelow)
{
    const int dpi = info.dpi;
    const int bw = (std::max)(1, ScalePx(cfg.barWidth, dpi));
    const int gap = ScalePx(cfg.barGap, dpi);
    const float top = area.Y;
    const float bottom = area.Y + area.Height;
    const float span = bottom - top;
    const int capacity = static_cast<int>((area.Width + gap) / (bw + gap));
    if (span < 2.0f || capacity <= 0)
        return;

    if (baseline)
    {
        // 基準底線：1–2 px，寬度與長條區相同
        const int count = (std::min)(bands > 0 ? bands : cfg.bands, capacity);
        DrawBaseline(g, cfg, info, area, static_cast<float>(count * (bw + gap) - gap), bottom);
        return;
    }
    if (bands <= 0)
        return;

    const int count = (std::min)(bands, capacity);
    auto brush = MakeBarBrush(cfg, info, top, bottom + extendBelow);
    std::optional<Gdiplus::SolidBrush> peak_brush;
    if (cfg.peakEnabled)
        peak_brush.emplace(ToColor(PeakColor(cfg, info)));
    const float radius = static_cast<float>(ScalePx(cfg.barRadius, dpi));
    const float peak_h = static_cast<float>((std::max)(1, ScalePx(1, dpi)));
    const float min_h = static_cast<float>(ScalePx(cfg.minBarHeight, dpi));
    const float cell = static_cast<float>((std::max)(1, ScalePx(cfg.ledHeight, dpi)));
    const float cell_gap = static_cast<float>(ScalePx(cfg.ledGap, dpi));
    const float step = cell + cell_gap;
    const int max_cells = static_cast<int>((span + cell_gap) / step);

    for (int i = 0; i < count; ++i)
    {
        // 可容納的長條比頻段少時，把相鄰頻段合併（取最大值）
        const int first = i * bands / count;
        const int last = (std::max)(first, (i + 1) * bands / count - 1);
        float level = 0.0f;
        float peak = 0.0f;
        for (int b = first; b <= last; ++b)
        {
            level = (std::max)(level, levels[b]);
            peak = (std::max)(peak, peaks[b]);
        }

        const float x = area.X + static_cast<float>(i * (bw + gap));
        float bh = std::clamp(level, 0.0f, 1.0f) * span;
        if (min_h > 0.0f)
            bh = (std::max)(bh, (std::min)(min_h, span));

        if (cfg.ledEnabled)
        {
            // LED 分段：由下往上一格一格點亮；峰值點是長條上方的一格
            const int lit = (std::min)(max_cells, static_cast<int>(std::lround(bh / step)));
            const float cell_radius = (std::min)(radius, cell / 2.0f);
            for (int k = 0; k < lit; ++k)
                FillRoundRect(g, *brush, Gdiplus::RectF(x, bottom - k * step - cell, static_cast<float>(bw), cell),
                              cell_radius);
            if (peak_brush && peak > 0.0f && max_cells > 0)
            {
                const int k = (std::min)(max_cells - 1,
                                         (std::max)(lit, static_cast<int>(std::lround(peak * span / step))));
                g.FillRectangle(&*peak_brush, Gdiplus::RectF(x, bottom - k * step - cell, static_cast<float>(bw), cell));
            }
            continue;
        }

        if (bh >= 0.5f)
            FillRoundRect(g, *brush, Gdiplus::RectF(x, bottom - bh, static_cast<float>(bw), bh + extendBelow), radius);
        if (peak_brush && peak > 0.0f)
        {
            // 峰值點畫在長條上方；與長條重疊時貼在長條頂端
            const float py = (std::max)(top, bottom - std::clamp(peak, 0.0f, 1.0f) * span - peak_h);
            g.FillRectangle(&*peak_brush, Gdiplus::RectF(x, py, static_cast<float>(bw), peak_h));
        }
    }
}

// ---- 線條 ----
void AddPolyline(Gdiplus::GraphicsPath& path, const std::vector<Gdiplus::PointF>& pts, bool smooth)
{
    if (smooth && pts.size() > 2)
        path.AddCurve(pts.data(), static_cast<INT>(pts.size()), 0.5f);
    else
        path.AddLines(pts.data(), static_cast<INT>(pts.size()));
}

void DrawLinePane(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const std::array<float, kMaxBands>& levels,
                  const std::array<float, kMaxBands>& peaks, int bands, const Config& cfg, const ItemDrawInfo& info)
{
    const float top = area.Y;
    const float bottom = area.Y + area.Height;
    const float lw = static_cast<float>((std::max)(0.5, cfg.lineWidth * info.dpi / 96.0));
    const float span = area.Height - lw;
    if (area.Height < 2.0f || area.Width < 2.0f || bands <= 0)
        return;

    // 點數 = 長條數；比寬度（px）多時合併相鄰頻段
    const int count = (std::max)(2, (std::min)(bands, static_cast<int>(area.Width)));
    thread_local std::vector<float> merged;
    auto points = [&](const std::array<float, kMaxBands>& values)
    {
        MergeBands(values, bands, count, merged);
        std::vector<Gdiplus::PointF> pts(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
            pts[static_cast<size_t>(i)] = Gdiplus::PointF(area.X + area.Width * i / (count - 1),
                                                          bottom - lw / 2.0f - merged[static_cast<size_t>(i)] * span);
        return pts;
    };

    // 平滑曲線可能超出範圍：裁切到這一塊
    const Gdiplus::GraphicsState state = g.Save();
    g.IntersectClip(area);

    const std::vector<Gdiplus::PointF> pts = points(levels);
    if (cfg.lineFill != LineFill::None)
    {
        Gdiplus::GraphicsPath fill;
        AddPolyline(fill, pts, cfg.lineSmooth);
        fill.AddLine(pts.back(), Gdiplus::PointF(pts.back().X, bottom));
        fill.AddLine(Gdiplus::PointF(pts.back().X, bottom), Gdiplus::PointF(pts.front().X, bottom));
        fill.CloseFigure();
        const BYTE alpha = PercentAlpha(cfg.lineFillAlpha);
        auto brush = MakeSpectrumBrush(cfg, info, top, bottom, alpha, cfg.lineFill == LineFill::Gradient ? 0 : alpha);
        g.FillPath(brush.get(), &fill);
    }

    auto stroke = [&](const std::vector<Gdiplus::PointF>& line, const Gdiplus::Brush& brush)
    {
        Gdiplus::Pen pen(&brush, lw);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::GraphicsPath path;
        AddPolyline(path, line, cfg.lineSmooth);
        g.DrawPath(&pen, &path);
    };
    if (cfg.peakEnabled)
    {
        // 峰值線：淡色的第二條線
        Gdiplus::SolidBrush peak_brush(ToColor(PeakColor(cfg, info), 128));
        stroke(points(peaks), peak_brush);
    }
    auto brush = MakeBarBrush(cfg, info, top, bottom);
    stroke(pts, *brush);
    g.Restore(state);
}

// ---- 示波器 ----
void DrawWaveform(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const std::array<float, kWavePoints>& samples,
                  int points, const Config& cfg, const ItemDrawInfo& info)
{
    if (points < 2 || area.Height < 2.0f || area.Width < 2.0f)
        return;
    const float lw = static_cast<float>((std::max)(0.5, cfg.waveLineWidth * info.dpi / 96.0));
    const float center = area.Y + area.Height / 2.0f;
    const float amp = (area.Height - lw) / 2.0f;
    std::vector<Gdiplus::PointF> pts(static_cast<size_t>(points));
    for (int i = 0; i < points; ++i)
        pts[static_cast<size_t>(i)] =
            Gdiplus::PointF(area.X + area.Width * i / (points - 1), center - samples[static_cast<size_t>(i)] * amp);

    const Gdiplus::GraphicsState state = g.Save();
    g.IntersectClip(area);
    const float top = area.Y;
    const float bottom = area.Y + area.Height;
    if (cfg.waveFill)
    {
        Gdiplus::GraphicsPath fill;
        fill.AddLines(pts.data(), static_cast<INT>(pts.size()));
        fill.AddLine(pts.back(), Gdiplus::PointF(pts.back().X, center));
        fill.AddLine(Gdiplus::PointF(pts.back().X, center), Gdiplus::PointF(pts.front().X, center));
        fill.CloseFigure();
        const BYTE alpha = PercentAlpha(cfg.waveFillAlpha);
        auto brush = MakeSpectrumBrush(cfg, info, top, bottom, alpha, alpha, true);
        g.FillPath(brush.get(), &fill);
    }
    auto brush = MakeSpectrumBrush(cfg, info, top, bottom, 255, 255, true);
    Gdiplus::Pen pen(brush.get(), lw);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawLines(&pen, pts.data(), static_cast<INT>(pts.size()));
    g.Restore(state);
}

// ---- 頻譜圖 ----
// 強度（0–1，已套用亮度曲線）→ 預乘 alpha 的 BGRA
std::array<uint32_t, 256> SpectrogramPalette(const Config& cfg, const ItemDrawInfo& info)
{
    struct Stop
    {
        double pos;
        COLORREF color;
    };
    static constexpr Stop kHeat[]{ { 0.0, RGB(0, 0, 0) },        { 0.3, RGB(0x8B, 0x00, 0x00) },
                                   { 0.55, RGB(0xFF, 0x30, 0x00) }, { 0.8, RGB(0xFF, 0xC0, 0x00) },
                                   { 1.0, RGB(0xFF, 0xFF, 0xFF) } };
    const SpectrumColors sc = ResolveSpectrumColors(cfg, info);
    const bool opaque = cfg.spectrogramBackground == SpectrogramBackground::Opaque;
    std::array<uint32_t, 256> lut{};
    for (int i = 0; i < 256; ++i)
    {
        const double v = std::pow(i / 255.0, cfg.spectrogramGamma);
        COLORREF c{};
        bool dark_at_zero = true; // 熱度圖與灰階本身在低音量時就是黑色
        switch (cfg.spectrogramColors)
        {
        case SpectrogramColors::Heat:
        {
            size_t k = 1;
            while (k + 1 < std::size(kHeat) && v > kHeat[k].pos)
                ++k;
            const Stop& a = kHeat[k - 1];
            const Stop& b = kHeat[k];
            c = LerpColor(a.color, b.color, std::clamp((v - a.pos) / (b.pos - a.pos), 0.0, 1.0));
            break;
        }
        case SpectrogramColors::Gray:
        {
            const auto g = static_cast<BYTE>(std::lround(v * 255.0));
            c = RGB(g, g, g);
            break;
        }
        case SpectrogramColors::Spectrum:
        default:
            c = sc.gradient ? LerpColor(sc.bottom, sc.top, v) : sc.bottom;
            dark_at_zero = false;
            break;
        }
        // 透明背景：音量越小越透明。不透明背景：疊在黑色上（熱度圖、灰階本身已經是由黑開始）
        double alpha = std::sqrt(v);
        double scale = alpha;
        if (opaque)
        {
            scale = dark_at_zero ? 1.0 : alpha;
            alpha = 1.0;
        }
        auto ch = [&](int x) { return static_cast<uint32_t>(std::lround(x * scale)); };
        lut[static_cast<size_t>(i)] = static_cast<uint32_t>(std::lround(alpha * 255.0)) << 24 | ch(GetRValue(c)) << 16 |
                                      ch(GetGValue(c)) << 8 | ch(GetBValue(c));
    }
    return lut;
}

void DrawSpectrogram(Gdiplus::Graphics& g, const Pane& pane, int channel, const SpectrogramHistory& history,
                     double nowMs, const std::array<uint32_t, 256>& lut, double rangeMs, std::vector<uint32_t>& pixels)
{
    const int x0 = static_cast<int>(std::lround(pane.rect.X));
    const int y0 = static_cast<int>(std::lround(pane.rect.Y));
    const int w = static_cast<int>(std::lround(pane.rect.Width));
    const int h = static_cast<int>(std::lround(pane.rect.Height));
    if (w <= 0 || h <= 0 || rangeMs <= 0.0)
        return;
    pixels.assign(static_cast<size_t>(w) * h, lut[0]);

    const auto& columns = history.Columns();
    size_t idx = 0;
    for (int x = 0; x < w; ++x)
    {
        // 最右邊是現在，往左每 px 往前 rangeMs / w
        const double t = nowMs - (w - 1 - x) * rangeMs / w;
        while (idx + 1 < columns.size() && columns[idx + 1].timeMs <= t)
            ++idx;
        if (columns.empty() || columns[idx].timeMs > t)
            continue;
        const SpectrogramHistory::Column& col = columns[idx];
        const auto& levels = col.levels[static_cast<size_t>(channel < col.channels ? channel : 0)];
        for (int row = 0; row < h; ++row)
        {
            // row 0 是最低頻；一列涵蓋多個頻段時取最大值
            const int first = row * col.bands / h;
            const int last = (std::max)(first, (row + 1) * col.bands / h - 1);
            float v = 0.0f;
            for (int b = first; b <= last; ++b)
                v = (std::max)(v, levels[b]);
            const int y = pane.flipY ? row : h - 1 - row;
            pixels[static_cast<size_t>(y) * w + x] = lut[static_cast<size_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L))];
        }
    }

    Gdiplus::Bitmap bitmap(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(pixels.data()));
    if (bitmap.GetLastStatus() != Gdiplus::Ok)
        return;
    const auto interpolation = g.GetInterpolationMode();
    const auto offset = g.GetPixelOffsetMode();
    g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.DrawImage(&bitmap, Gdiplus::Rect(x0, y0, w, h), 0, 0, w, h, Gdiplus::UnitPixel);
    g.SetPixelOffsetMode(offset);
    g.SetInterpolationMode(interpolation);
}
} // namespace

// ---------------------------------------------------------------------------
// SpectrogramHistory
// ---------------------------------------------------------------------------
void SpectrogramHistory::Add(double timeMs, const SpectrumView& view, double rangeMs, int widthPx)
{
    if (!m_columns.empty() && timeMs <= m_columns.back().timeMs)
        return; // 同一幀（或時間倒退）
    // 丟掉已經捲出畫面的資料（保留一欄在範圍起點之前，最左邊的 px 才有資料）
    while (m_columns.size() > 1 && m_columns[1].timeMs <= timeMs - rangeMs)
        m_columns.pop_front();

    const int bands = std::clamp(view.bands, 0, kMaxBands);
    const int channels = std::clamp(view.channels, 1, kMaxChannels);
    // 新的一欄距離上一欄不到半個 px 時合併（取最大值），歷史的欄數不超過寬度的兩倍左右
    const double min_interval = rangeMs / (2.0 * (std::max)(widthPx, 1));
    const bool merge = !m_columns.empty() && timeMs - m_columns.back().timeMs < min_interval &&
                       m_columns.back().bands == bands && m_columns.back().channels == channels;
    if (!merge)
    {
        if (m_columns.size() >= kMaxColumns)
            m_columns.pop_front();
        Column c;
        c.timeMs = timeMs;
        c.bands = bands;
        c.channels = channels;
        m_columns.push_back(c);
    }
    Column& c = m_columns.back();
    if (view.idle)
    {
        if (!merge)
            for (auto& l : c.levels)
                l.fill(0.0f);
        return;
    }
    for (int ch = 0; ch < channels; ++ch)
    {
        const auto& src = view.Levels(ch);
        auto& dst = c.levels[static_cast<size_t>(ch)];
        for (int b = 0; b < bands; ++b)
            dst[b] = merge ? (std::max)(dst[b], src[b]) : src[b];
    }
}

void SpectrogramHistory::Clear()
{
    m_columns.clear();
}

// ---------------------------------------------------------------------------
// RenderSpectrum
// ---------------------------------------------------------------------------
void RenderSpectrum(Gdiplus::Graphics& g, const Gdiplus::RectF& area, const SpectrumView& spectrum, const Config& cfg,
                    const ItemDrawInfo& info, SpectrogramHistory* history)
{
    if (area.Width < 1.0f || area.Height < 2.0f)
        return;
    const bool baseline = spectrum.idle && cfg.idleBehavior == IdleBehavior::Baseline;
    if (cfg.style == SpectrumStyle::Spectrogram && history != nullptr)
        history->Add(info.frameTimeMs, spectrum, cfg.spectrogramSeconds * 1000.0, static_cast<int>(area.Width));
    if (spectrum.idle && !baseline)
        return; // 收合／隱藏：呼叫端已經不保留頻譜區塊

    const int gap = ScalePx(cfg.barGap, info.dpi);
    int channels = cfg.style == SpectrumStyle::Waveform ? spectrum.wave.channels : spectrum.channels;
    if (baseline || cfg.channels == ChannelLayout::Mix)
        channels = 1;
    const std::vector<ChannelPane> panes =
        SplitChannels(area, cfg.channels, channels, cfg.style == SpectrumStyle::Bars ? (std::max)(1, gap) : 1);

    for (const ChannelPane& cp : panes)
    {
        switch (cfg.style)
        {
        case SpectrumStyle::Bars:
        default:
        {
            const bool vertical = cfg.barMirror == BarMirror::Vertical;
            const float extend = vertical ? static_cast<float>(ScalePx(cfg.barRadius, info.dpi)) : 0.0f;
            for (const Pane& p : MirrorPanes(cp.pane, vertical, cfg.barMirror == BarMirror::Horizontal, gap))
                WithPane(g, p,
                         [&]
                         {
                             DrawBarsPane(g, p.rect, spectrum.Levels(cp.channel), spectrum.Peaks(cp.channel),
                                          spectrum.bands, baseline, cfg, info, extend);
                         });
            break;
        }
        case SpectrumStyle::Line:
            for (const Pane& p : MirrorPanes(cp.pane, cfg.lineMirror, false, 0))
                WithPane(g, p,
                         [&]
                         {
                             if (baseline)
                                 DrawBaseline(g, cfg, info, p.rect, p.rect.Width, p.rect.Y + p.rect.Height);
                             else
                                 DrawLinePane(g, p.rect, spectrum.Levels(cp.channel), spectrum.Peaks(cp.channel),
                                              spectrum.bands, cfg, info);
                         });
            break;
        case SpectrumStyle::Spectrogram:
            if (baseline)
            {
                WithPane(g, cp.pane,
                         [&] { DrawBaseline(g, cfg, info, cp.pane.rect, cp.pane.rect.Width,
                                            cp.pane.rect.Y + cp.pane.rect.Height); });
            }
            else if (history != nullptr)
            {
                DrawSpectrogram(g, cp.pane, cp.channel, *history, info.frameTimeMs, SpectrogramPalette(cfg, info),
                                cfg.spectrogramSeconds * 1000.0, history->Pixels());
            }
            break;
        case SpectrumStyle::Waveform:
        {
            // 示波器不鏡像：每個聲道在自己的區域內以中線為零點
            const Gdiplus::RectF& r = cp.pane.rect;
            if (baseline)
            {
                const float line_h = static_cast<float>(std::clamp(ScalePx(1.5, info.dpi), 1, 2));
                DrawBaseline(g, cfg, info, r, r.Width, std::round(r.Y + (r.Height + line_h) / 2.0f));
            }
            else
            {
                const int ch = (std::min)(cp.channel, (std::max)(spectrum.wave.channels, 1) - 1);
                DrawWaveform(g, r, spectrum.wave.samples[static_cast<size_t>(ch)], spectrum.wave.points, cfg, info);
            }
            break;
        }
        }
    }
}

MediaView MakeMediaView(const MediaSnapshot& snapshot, const Config& cfg, std::wstring appName, std::wstring statusText)
{
    MediaView v;
    v.hasSession = snapshot.hasSession;
    v.status = snapshot.status;
    v.cover = snapshot.cover;
    const MediaFieldValues values = MakeMediaFieldValues(snapshot, std::move(appName), std::move(statusText));
    v.single = ExpandMediaTemplate(cfg.templateSingle, values);
    v.line1 = ExpandMediaTemplate(cfg.templateLine1, values);
    v.line2 = ExpandMediaTemplate(cfg.templateLine2, values);
    // 結果為空時顯示「無媒體時的提示文字」（A.4）；雙行時只有兩行都空才換，第二行空時第一行置中（4.3）
    if (v.single.empty())
        v.single = cfg.noMediaText;
    if (v.line1.empty() && v.line2.empty())
        v.line1 = cfg.noMediaText;
    return v;
}

Gdiplus::Bitmap* CoverCache::Get(const std::shared_ptr<const CoverImage>& source, int side, int radius)
{
    constexpr size_t kMaxEntries = 6; // 封面 × 少數幾種尺寸（工作列、主視窗、切片、MediaCover）
    if (!source || side <= 0 || source->width <= 0 || source->height <= 0 ||
        source->pixels.size() < static_cast<size_t>(source->width) * source->height * 4)
        return nullptr;
    ++m_tick;
    for (auto& e : m_entries)
    {
        if (e.source == source && e.side == side && e.radius == radius)
        {
            e.lastUse = m_tick;
            return e.bitmap.get();
        }
    }

    auto bitmap = std::make_unique<Gdiplus::Bitmap>(side, side, PixelFormat32bppPARGB);
    if (bitmap->GetLastStatus() != Gdiplus::Ok)
        return nullptr;
    {
        Gdiplus::Bitmap src(source->width, source->height, source->width * 4, PixelFormat32bppPARGB,
                            const_cast<BYTE*>(source->pixels.data()));
        // 非正方形的封面（例如影片縮圖）置中裁成正方形
        const int crop = (std::min)(source->width, source->height);
        const int sx = (source->width - crop) / 2;
        const int sy = (source->height - crop) / 2;
        Gdiplus::Bitmap scaled(side, side, PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics sg(&scaled);
            sg.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            sg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            sg.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            Gdiplus::ImageAttributes attr;
            attr.SetWrapMode(Gdiplus::WrapModeTileFlipXY); // 邊緣不混入外圍的透明像素
            sg.DrawImage(&src, Gdiplus::Rect(0, 0, side, side), sx, sy, crop, crop, Gdiplus::UnitPixel, &attr);
        }
        // 以材質筆刷填滿圓角矩形：圓角邊緣也有抗鋸齒（裁切區域沒有）
        Gdiplus::Graphics g(bitmap.get());
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::TextureBrush brush(&scaled);
        FillRoundRect(g, brush, Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(side), static_cast<float>(side)),
                      static_cast<float>(radius));
    }

    if (m_entries.size() >= kMaxEntries)
    {
        auto oldest = std::min_element(m_entries.begin(), m_entries.end(),
                                       [](const Entry& a, const Entry& b) { return a.lastUse < b.lastUse; });
        m_entries.erase(oldest);
    }
    m_entries.push_back(Entry{ source, side, radius, std::move(bitmap), m_tick });
    return m_entries.back().bitmap.get();
}

void RenderStatusIcon(Gdiplus::Graphics& g, const Gdiplus::RectF& box, PlaybackState state, COLORREF color)
{
    const float s = (std::min)(box.Width, box.Height);
    if (s < 2.0f)
        return;
    const float x = box.X + (box.Width - s) / 2.0f;
    const float y = box.Y + (box.Height - s) / 2.0f;
    Gdiplus::SolidBrush brush(ToColor(color));
    switch (state)
    {
    case PlaybackState::Playing:
    {
        const Gdiplus::PointF tri[3]{ { x + 0.22f * s, y + 0.14f * s },
                                      { x + 0.22f * s, y + 0.86f * s },
                                      { x + 0.86f * s, y + 0.50f * s } };
        g.FillPolygon(&brush, tri, 3);
        break;
    }
    case PlaybackState::Paused:
    {
        const float bw = 0.24f * s;
        g.FillRectangle(&brush, Gdiplus::RectF(x + 0.18f * s, y + 0.16f * s, bw, 0.68f * s));
        g.FillRectangle(&brush, Gdiplus::RectF(x + 0.58f * s, y + 0.16f * s, bw, 0.68f * s));
        break;
    }
    case PlaybackState::Stopped:
    default: g.FillRectangle(&brush, Gdiplus::RectF(x + 0.2f * s, y + 0.2f * s, 0.6f * s, 0.6f * s)); break;
    }
}

void RenderCover(Gdiplus::Graphics& g, int x, int y, int side, const MediaView& media, const Config& cfg,
                 const ItemDrawInfo& info, CoverCache& covers)
{
    if (side <= 0)
        return;
    const int radius = ScalePx(cfg.coverRadius, info.dpi);
    if (Gdiplus::Bitmap* bmp = covers.Get(media.cover, side, radius))
    {
        // 已經是目標尺寸：1:1 複製，不重新取樣
        const auto interpolation = g.GetInterpolationMode();
        const auto offset = g.GetPixelOffsetMode();
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.DrawImage(bmp, Gdiplus::Rect(x, y, side, side), 0, 0, side, side, Gdiplus::UnitPixel);
        g.SetInterpolationMode(interpolation);
        g.SetPixelOffsetMode(offset);
        return;
    }

    // 沒有封面：以文字顏色畫內建的音符圖示（A.6）
    const float s = static_cast<float>(side);
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    Gdiplus::SolidBrush background(ToColor(info.textColor, 40));
    FillRoundRect(g, background, Gdiplus::RectF(fx, fy, s, s), static_cast<float>(radius));
    Gdiplus::SolidBrush note(ToColor(info.textColor, 210));
    g.FillEllipse(&note, Gdiplus::RectF(fx + 0.24f * s, fy + 0.60f * s, 0.30f * s, 0.22f * s));
    g.FillRectangle(&note, Gdiplus::RectF(fx + 0.47f * s, fy + 0.18f * s, (std::max)(1.0f, 0.07f * s), 0.54f * s));
    const Gdiplus::PointF flag[4]{ { fx + 0.50f * s, fy + 0.18f * s },
                                   { fx + 0.76f * s, fy + 0.30f * s },
                                   { fx + 0.76f * s, fy + 0.42f * s },
                                   { fx + 0.50f * s, fy + 0.31f * s } };
    g.FillPolygon(&note, flag, 4);
}

bool UseDoubleLine(LayoutMode mode, int heightPx, float lineHeightPx, int dpi)
{
    switch (mode)
    {
    case LayoutMode::Single: return false;
    case LayoutMode::Double: return true;
    case LayoutMode::Auto:
    default: return lineHeightPx > 0.0f && heightPx >= 2.0f * lineHeightPx + 2 * ScalePx(kCoverSafeMargin96, dpi);
    }
}

RenderResult RenderItem(Gdiplus::Graphics& g, ItemKind kind, const ItemDrawInfo& info, const RenderInputs& in)
{
    const int w = info.rect.right - info.rect.left;
    const int h = info.rect.bottom - info.rect.top;
    if (w <= 2 || h <= 2)
        return {};
    const Config& cfg = in.cfg;
    ItemPainter p(g, kind, info, in);
    const int half = h / 2;

    switch (kind)
    {
    case ItemKind::MediaPanel:
        if (UseDoubleLine(cfg.Layout(kind).mode, h, p.LineHeight(), info.dpi))
        {
            p.Result().doubleLine = true;
            p.DrawDouble(p.DoubleRow(DoublePlacement::Left), p.DoubleRow(DoublePlacement::Row1),
                         p.DoubleRow(DoublePlacement::Row2), p.DoubleRow(DoublePlacement::Right), w, h, 0, half, half,
                         h - half);
        }
        else
        {
            p.DrawSingle(p.PanelSingleRow(), w, h);
        }
        break;
    case ItemKind::MediaInfo:
        if (UseDoubleLine(cfg.Layout(kind).mode, h, p.LineHeight(), info.dpi))
        {
            // 第一行：狀態圖示 + 雙行第一行模板；第二行：雙行第二行模板（4.3）
            p.Result().doubleLine = true;
            p.DrawDouble({}, p.IconAndText(in.media.line1, 0), p.TextOnly(in.media.line2, 1), {}, w, h, 0, half, half,
                         h - half);
        }
        else
        {
            p.DrawSingle(p.IconAndText(in.media.single, 0), w, h);
        }
        break;
    case ItemKind::MediaCover: p.DrawSingle(Row{ { Slot::Cover } }, w, h); break; // 這個項目本身就是封面，不看封面開關
    case ItemKind::AudioSpectrum: p.DrawSingle(p.SpectrumOnly(), w, h); break;
    case ItemKind::MediaPanelTop:
    case ItemKind::MediaPanelBottom:
        if (in.slice != nullptr)
        {
            // 已配對：兩片都以上片的版面設定與跑馬燈狀態，畫同一張虛擬畫布中屬於自己的那一段（4.6.4）
            const SliceCanvas& c = *in.slice;
            p.SetMarqueeOwner(ItemKind::MediaPanelTop);
            p.SetVisible(RECT{ c.offsetX, c.offsetY, c.offsetX + w, c.offsetY + h });
            const Gdiplus::GraphicsState state = g.Save();
            g.TranslateTransform(static_cast<float>(-c.offsetX), static_cast<float>(-c.offsetY));
            p.DrawDouble(p.DoubleRow(DoublePlacement::Left), p.DoubleRow(DoublePlacement::Row1),
                         p.DoubleRow(DoublePlacement::Row2), p.DoubleRow(DoublePlacement::Right), c.width, c.height,
                         c.row1Top, c.row1Height, c.row2Top, c.row2Height);
            g.Restore(state);
        }
        else if (kind == ItemKind::MediaPanelTop)
        {
            // 未配對的上片：單行顯示左側跨兩行的元素、第一行、右側跨兩行的元素（例如小封面，4.6.5）
            Row row = p.DoubleRow(DoublePlacement::Left);
            for (Row part : { p.DoubleRow(DoublePlacement::Row1), p.DoubleRow(DoublePlacement::Right) })
                row.insert(row.end(), part.begin(), part.end());
            p.DrawSingle(std::move(row), w, h);
        }
        else
        {
            p.DrawSingle(p.DoubleRow(DoublePlacement::Row2), w, h); // 未配對的下片：單行顯示第二行的內容
        }
        break;
    }
    return p.Result();
}

} // namespace av
